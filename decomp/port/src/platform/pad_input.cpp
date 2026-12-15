// See pad_input.hpp. (Bindings as the Splinter Cell port's, Q:\Claude\CT\decomp\port\src\platform\pad_input.cpp.)
#include "platform/pad_input.hpp"
#include "platform/overlay.hpp"

#include "platform/pc_frame.hpp"
#include "platform/route_test.hpp"

#include <aurora/pad.hpp>

#include <SDL3/SDL_scancode.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace lsw {

namespace {

bool g_init = false;
long g_reads = 0;

struct TestPress {
  long frame;
  unsigned short buttons;
  long to = 0;  // (<frame>-<to>: held over those reads; else pressed for 2 reads)
  int port = 0;  // (<buttons>@2: the second pad)
};
std::vector<TestPress> g_test;

struct TestStick {
  long from, to;
  float x, y;
};
std::vector<TestStick> g_stick;

void parse_stick() {  // LSW_STICK_TEST="<from>-<to>:<x>,<y>[;...]"
  const char* v = std::getenv("LSW_STICK_TEST");
  if (!v) return;
  const std::string all(v);
  std::size_t at = 0;
  while (at < all.size()) {
    std::size_t end = all.find(';', at);
    if (end == std::string::npos) end = all.size();
    TestStick t{};
    if (std::sscanf(all.substr(at, end - at).c_str(), "%ld-%ld:%f,%f", &t.from, &t.to, &t.x, &t.y) == 4) g_stick.push_back(t);
    at = end + 1;
  }
}

unsigned short parse_buttons(const std::string& s) {
  if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) return (unsigned short)std::strtoul(s.c_str(), nullptr, 16);
  static const struct { const char* name; unsigned short mask; } kNames[] = {
      {"A", PAD_BUTTON_A},       {"B", PAD_BUTTON_B},       {"X", PAD_BUTTON_X},         {"Y", PAD_BUTTON_Y},
      {"Z", PAD_TRIGGER_Z},      {"START", PAD_BUTTON_START}, {"UP", PAD_BUTTON_UP},     {"DOWN", PAD_BUTTON_DOWN},
      {"LEFT", PAD_BUTTON_LEFT}, {"RIGHT", PAD_BUTTON_RIGHT}, {"L", PAD_TRIGGER_L},       {"R", PAD_TRIGGER_R}};
  unsigned short m = 0;
  std::size_t at = 0;
  while (at <= s.size()) {
    std::size_t end = s.find('+', at);
    if (end == std::string::npos) end = s.size();
    const std::string part = s.substr(at, end - at);
    bool found = false;
    for (const auto& n : kNames)
      if (part == n.name) m |= n.mask, found = true;
    if (!found && !part.empty()) std::fprintf(stderr, "[pad] LSW_PAD_TEST: unknown button '%s'\n", part.c_str());
    at = end + 1;
  }
  return m;
}

void parse_test() {
  const char* v = std::getenv("LSW_PAD_TEST");
  if (!v) return;
  const std::string all(v);
  std::size_t at = 0;
  while (at < all.size()) {
    std::size_t end = all.find(',', at);
    if (end == std::string::npos) end = all.size();
    const std::string item = all.substr(at, end - at);
    at = end + 1;
    const std::size_t colon = item.find(':');
    if (colon == std::string::npos) continue;
    std::string buttons = item.substr(colon + 1);
    int port = 0;
    if (const std::size_t atp = buttons.find('@'); atp != std::string::npos) {
      port = std::atoi(buttons.c_str() + atp + 1) - 1;
      if (port < 0 || port >= PAD_CHANMAX) port = 0;
      buttons.resize(atp);
    }
    TestPress t{std::atol(item.c_str()), parse_buttons(buttons)};
    t.port = port;
    const std::size_t dash = item.find('-');
    t.to = (dash != std::string::npos && dash < colon) ? std::atol(item.c_str() + dash + 1) : t.frame + 2;
    g_test.push_back(t);
  }
}

// LSW_MONKEY=<seed>[:<start read>] (test hook, not in the original): seeded random play on pad 1 for coverage sweeps.
// The stick turns to a new direction (or rests) every 20..140 reads; A / B / X / Y are tapped or held at random; Z,
// L and R now and then; START never (the pause menu would stall the run). LSW_MONKEY_P2=<read>: pad 2 presses START
// at that read (a second player joining) and then plays the same way with its own stream.
struct Monkey {
  std::uint32_t rng = 1;
  long next_stick = 0, start = 0;
  float x = 0.0f, y = 0.0f;
  struct Hold { unsigned short mask; long until; };
  std::vector<Hold> holds;
  std::uint32_t rnd() { rng = rng * 1664525u + 1013904223u; return rng >> 8; }
  float frnd() { return float(rnd() & 0xFFFF) / 65535.0f; }
  void step(long read, PADStatus& o) {
    if (read < start) return;
    if (read >= next_stick) {
      next_stick = read + 20 + long(rnd() % 121);
      if (rnd() % 6 == 0) {
        x = y = 0.0f;
      } else {
        const float a = frnd() * 6.2831853f;
        x = std::cos(a), y = std::sin(a);
      }
    }
    o.err = PAD_ERR_NONE;
    o.stickX = static_cast<s8>(x * 52.0f);
    o.stickY = static_cast<s8>(y * 52.0f);
    static const unsigned short kTap[] = {PAD_BUTTON_A, PAD_BUTTON_B, PAD_BUTTON_X, PAD_BUTTON_Y};
    if (rnd() % 25 == 0) holds.push_back({kTap[rnd() % 4], read + 2 + long(rnd() % 4)});  // taps
    if (rnd() % 400 == 0) holds.push_back({kTap[rnd() % 4], read + 30 + long(rnd() % 150)});  // holds (Force, charge)
    if (rnd() % 600 == 0) {
      static const unsigned short kRare[] = {PAD_TRIGGER_Z, PAD_TRIGGER_L, PAD_TRIGGER_R};
      holds.push_back({kRare[rnd() % 3], read + 2 + long(rnd() % 30)});
    }
    for (std::size_t i = 0; i < holds.size();) {
      if (read >= holds[i].until) {
        holds[i] = holds.back();
        holds.pop_back();
        continue;
      }
      o.button |= holds[i].mask;
      if (holds[i].mask & PAD_TRIGGER_L) o.triggerLeft = 255;
      if (holds[i].mask & PAD_TRIGGER_R) o.triggerRight = 255;
      ++i;
    }
  }
};
Monkey g_monkey[2];
bool g_monkey_on[2] = {false, false};
long g_monkey_join = -1;

void parse_monkey() {
  if (const char* v = std::getenv("LSW_MONKEY")) {
    g_monkey_on[0] = true;
    g_monkey[0].rng = std::uint32_t(std::strtoul(v, nullptr, 10)) * 2654435761u + 1u;
    if (const char* c = std::strchr(v, ':')) g_monkey[0].start = std::atol(c + 1);
    std::fprintf(stderr, "[pad] LSW_MONKEY: seed %s, from read %ld\n", v, g_monkey[0].start);
  }
  if (const char* v = std::getenv("LSW_MONKEY_P2")) {
    g_monkey_join = std::atol(v);
    g_monkey_on[1] = true;
    g_monkey[1].rng = g_monkey[0].rng ^ 0x9E3779B9u;
    g_monkey[1].start = g_monkey_join + 10;
  }
}

}  // namespace

void PcPadInit() {
  if (g_init) return;
  g_init = true;
  PADInit();
  using aurora::binding::Binding;
  using aurora::binding::PhysicalInput;
  const aurora::pad::Controls& c = aurora::pad::controls();
  std::vector<Binding> keys;
  auto key = [&](aurora::binding::ControlId target, SDL_Scancode sc, float scale = 1.f) {
    keys.push_back({.input = {.control = PhysicalInput::Key{sc}}, .target = target, .scale = scale});
  };
  key(c.leftY, SDL_SCANCODE_W, 1.f);
  key(c.leftY, SDL_SCANCODE_S, -1.f);
  key(c.leftX, SDL_SCANCODE_D, 1.f);
  key(c.leftX, SDL_SCANCODE_A, -1.f);
  key(c.rightY, SDL_SCANCODE_I, 1.f);
  key(c.rightY, SDL_SCANCODE_K, -1.f);
  key(c.rightX, SDL_SCANCODE_L, 1.f);
  key(c.rightX, SDL_SCANCODE_J, -1.f);
  key(c.up, SDL_SCANCODE_UP);
  key(c.down, SDL_SCANCODE_DOWN);
  key(c.left, SDL_SCANCODE_LEFT);
  key(c.right, SDL_SCANCODE_RIGHT);
  key(c.a, SDL_SCANCODE_SPACE);
  key(c.a, SDL_SCANCODE_RETURN);
  key(c.b, SDL_SCANCODE_BACKSPACE);
  key(c.x, SDL_SCANCODE_E);
  key(c.y, SDL_SCANCODE_R);
  key(c.z, SDL_SCANCODE_TAB);
  key(c.start, SDL_SCANCODE_ESCAPE);
  key(c.l, SDL_SCANCODE_Q);
  key(c.triggerL, SDL_SCANCODE_Q);
  key(c.r, SDL_SCANCODE_F);
  key(c.triggerR, SDL_SCANCODE_F);
  aurora::pad::set_default_keyboard_bindings(0, std::move(keys));
}

void PcPadRead(PADStatus out[4]) {
  static const bool parsed = (parse_test(), parse_stick(), parse_monkey(), true);
  (void)parsed;
  std::memset(out, 0, sizeof(PADStatus) * PAD_CHANMAX);
  if (g_init && !PcHeadless()) {
    PADRead(out);
    PADClamp(out);
    // PC: the F1 overlay holds the pads at rest while open, and after it closes until every button and trigger is
    // up (the key that closed it must not reach the game).
    if (PcOverlayBlocksPads()) {
      bool any = false;
      for (int i = 0; i < PAD_CHANMAX; ++i) {
        any |= out[i].button != 0 || out[i].triggerLeft > 10 || out[i].triggerRight > 10;
        const s8 err = out[i].err;
        out[i] = PADStatus{};
        out[i].err = err;
      }
      if (!any) PcOverlayPadsReleased();
    }
  } else {
    for (int i = 0; i < PAD_CHANMAX; ++i) out[i].err = PAD_ERR_NO_CONTROLLER;
  }
  for (const TestPress& t : g_test)
    if (g_reads >= t.frame && g_reads < t.to) {
      PADStatus& o = out[t.port];
      o.err = PAD_ERR_NONE;
      o.button |= t.buttons;
      if (t.buttons & PAD_TRIGGER_L) o.triggerLeft = 255;  // (the game reads the triggers' analog values)
      if (t.buttons & PAD_TRIGGER_R) o.triggerRight = 255;
      if (g_reads == t.frame)
        std::fprintf(stderr, "[pad] LSW_PAD_TEST: read %ld, pad %d, buttons 0x%04X\n", g_reads, t.port + 1, t.buttons);
    }
  for (const TestStick& t : g_stick)
    if (g_reads >= t.from && g_reads < t.to) {  // (52 = full: nupad's v = stick x 1.25 / 65)
      out[0].err = PAD_ERR_NONE;
      out[0].stickX = static_cast<s8>(t.x * 52.0f);
      out[0].stickY = static_cast<s8>(t.y * 52.0f);
      if (g_reads == t.from) std::fprintf(stderr, "[pad] LSW_STICK_TEST: read %ld, stick %.2f %.2f\n", g_reads, t.x, t.y);
    }
  for (int p = 0; p < 2; ++p)
    if (g_monkey_on[p]) g_monkey[p].step(g_reads, out[p]);
  RouteStep(g_reads, out[0]);  // LSW_ROUTE (port test tooling)
  if (g_monkey_join >= 0 && g_reads >= g_monkey_join && g_reads < g_monkey_join + 2) {
    out[1].err = PAD_ERR_NONE;
    out[1].button |= PAD_BUTTON_START;
    if (g_reads == g_monkey_join) std::fprintf(stderr, "[pad] LSW_MONKEY_P2: pad 2 START at read %ld\n", g_reads);
  }
  // (Headless with a test: port 1 counts as connected from the start, as a plugged-in pad would.)
  if ((!g_test.empty() || !g_stick.empty() || g_monkey_on[0] || RouteActive()) && out[0].err == PAD_ERR_NO_CONTROLLER) out[0].err = PAD_ERR_NONE;
  ++g_reads;
}

unsigned short PadParseButtons(const std::string& s) { return parse_buttons(s); }

}  // namespace lsw
