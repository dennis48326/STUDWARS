// See route_test.hpp. (Port test tooling, not in the original.)
#include "platform/route_test.hpp"

#include "game/camera.hpp"
#include "game/character.hpp"
#include "game/creature.hpp"
#include "game/level.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace lsw {

unsigned short PadParseButtons(const std::string& s);  // pad_input.cpp

namespace {

struct Step {
  enum Kind { Walk, Press, Wait, Level, Stick, List, Chase, Fight, Clear } kind = Walk;
  float x = 0, z = 0, r = 0.3f;  // Walk: target, arrival radius
  unsigned short buttons = 0;   // Press: held for n reads
  long n = 2;                   // Press / Wait / Stick: reads; Walk: give-up reads
  int level = -1;               // Level: wait for it (and player 1)
  float sx = 0, sy = 0;         // Stick: raw stick for n reads
  bool jump = false;            // Walk: tap A (jump) on the way ('^' in the step)
  bool fight = false;           // Walk: tap B (attack) on the way ('!' in the step)
  std::string text;
};

std::vector<Step> g_steps;
std::size_t g_at = 0;
long g_start = 0, g_step_read = -1;
bool g_parsed = false, g_done_logged = false;

void parse() {
  g_parsed = true;
  const char* v = std::getenv("LSW_ROUTE");
  if (!v) return;
  std::string all(v);
  std::size_t at = 0;
  bool first = true;
  while (at <= all.size()) {
    std::size_t end = all.find(';', at);
    if (end == std::string::npos) end = all.size();
    std::string it = all.substr(at, end - at);
    at = end + 1;
    if (it.empty()) continue;
    if (first) {  // the read to start from
      first = false;
      g_start = std::atol(it.c_str());
      continue;
    }
    Step s;
    s.text = it;
    if (it[0] == '@') {  // @BUTTONS[:n]
      s.kind = Step::Press;
      const std::size_t c = it.find(':');
      s.buttons = PadParseButtons(it.substr(1, c == std::string::npos ? std::string::npos : c - 1));
      if (c != std::string::npos) s.n = std::atol(it.c_str() + c + 1);
    } else if (it[0] == 'c') {  // c<creature>[,giveup]: walk at it tapping Y until player 1 is it
      s.kind = Step::Chase, s.n = 900;
      std::sscanf(it.c_str() + 1, "%d,%ld", &s.level, &s.n);
    } else if (it[0] == 'a') {  // aR[,giveup]: attack the nearest live non-party creature within R until none is left
      s.kind = Step::Clear, s.n = 1800;
      std::sscanf(it.c_str() + 1, "%f,%ld", &s.r, &s.n);
    } else if (it[0] == 'k') {  // kN: stand and attack (tap B) for N reads
      s.kind = Step::Fight, s.n = std::atol(it.c_str() + 1);
    } else if (it[0] == '?') {  // ?: list the live creatures
      s.kind = Step::List;
    } else if (it[0] == 'w') {  // wN
      s.kind = Step::Wait, s.n = std::atol(it.c_str() + 1);
    } else if (it[0] == 'L') {  // L<level>
      s.kind = Step::Level, s.level = std::atoi(it.c_str() + 1);
    } else if (it[0] == 's') {  // s<x>,<y>:<n>
      s.kind = Step::Stick;
      std::sscanf(it.c_str() + 1, "%f,%f:%ld", &s.sx, &s.sy, &s.n);
    } else {  // x,z[,r[,giveup]]
      s.kind = Step::Walk, s.n = 900;
      std::sscanf(it.c_str(), "%f,%f,%f,%ld", &s.x, &s.z, &s.r, &s.n);
      s.fight = it.find('!') != std::string::npos;
      s.jump = it.find('^') != std::string::npos;
    }
    g_steps.push_back(s);
  }
  std::fprintf(stderr, "[route] %zu steps from read %ld\n", g_steps.size(), g_start);
}

void next(long read, const char* why) {
  const Creature* p = g_players[0];
  const LevelWorld* w = CurrentWorld();
  std::fprintf(stderr, "[route] read %ld: step %zu '%s' %s, level %d, player (%.2f %.2f %.2f) hp %d\n", read, g_at,
               g_steps[g_at].text.c_str(), why, w ? w->level : -1, p ? p->pos[0] : 0.0f, p ? p->pos[1] : 0.0f,
               p ? p->pos[2] : 0.0f, p ? int(p->x1085) : -1);
  ++g_at;
  g_step_read = -1;
}

}  // namespace

bool RouteActive() {
  if (!g_parsed) parse();
  return !g_steps.empty();
}

void RouteStep(long read, PADStatus& o) {
  if (!RouteActive() || read < g_start) return;
  o.err = PAD_ERR_NONE;
  if (g_at >= g_steps.size()) {
    if (!g_done_logged) g_done_logged = true, std::fprintf(stderr, "[route] read %ld: done\n", read);
    return;
  }
  const Step& s = g_steps[g_at];
  if (g_step_read < 0) g_step_read = read;
  const long in = read - g_step_read;
  const Creature* p = g_players[0];
  const LevelWorld* w = CurrentWorld();
  static int last_hp = -1000;
  if (p && int(p->x1085) != last_hp) {
    last_hp = int(p->x1085);
    std::fprintf(stderr, "[route] read %ld: player 1 hp %d at (%.2f %.2f %.2f)\n", read, last_hp, p->pos[0], p->pos[1], p->pos[2]);
  }
  switch (s.kind) {
    case Step::Press:
      o.button |= s.buttons;
      if (s.buttons & PAD_TRIGGER_L) o.triggerLeft = 255;
      if (s.buttons & PAD_TRIGGER_R) o.triggerRight = 255;
      if (in + 1 >= s.n) next(read, "pressed");
      break;
    case Step::List:
      for (int i = 0, n = CreatureCount(); i < n; ++i) {
        const Creature* c = CreatureAt(i);
        if (!c || !(c->f20c & 0x80000000u)) continue;
        std::fprintf(stderr, "[route]   creature %d type %d %s at (%.2f %.2f %.2f) hp %d dead %d%s\n", i, c->type,
                     c->chr && c->chr->file ? c->chr->file : "?", c->pos[0], c->pos[1], c->pos[2], int(c->x1085),
                     int(c->dead), c == p ? " (player 1)" : "");
      }
      next(read, "listed");
      break;
    case Step::Fight:
      if ((in % 8) == 0) o.button |= PAD_BUTTON_B;
      if (in + 1 >= s.n) next(read, "fought");
      break;
    case Step::Wait:
      if (in + 1 >= s.n) next(read, "waited");
      break;
    case Step::Stick:
      o.stickX = static_cast<s8>(s.sx * 52.0f), o.stickY = static_cast<s8>(s.sy * 52.0f);
      if (in + 1 >= s.n) next(read, "stick");
      break;
    case Step::Level:
      if (w && w->level == s.level && p) next(read, "level reached");
      break;
    case Step::Clear:
    case Step::Chase:
    case Step::Walk: {
      if (!p) break;
      float tx = s.x, tz = s.z;
      if (s.kind == Step::Clear) {
        const Creature* best = nullptr;
        float bd = s.r * s.r;
        for (int i = 0, n = CreatureCount(); i < n; ++i) {
          const Creature* t = CreatureAt(i);
          if (!t || !(t->f20c & 0x80000000u) || t->dead || t->x1085 <= 0) continue;
          bool party = false;
          for (const Creature* q : g_players) party = party || q == t;
          if (party) continue;
          const float ex = t->pos[0] - p->pos[0], ez = t->pos[2] - p->pos[2], ey = t->pos[1] - p->pos[1];
          if (std::fabs(ey) > 0.6f) continue;
          if (ex * ex + ez * ez < bd) bd = ex * ex + ez * ez, best = t;
        }
        if (!best) {
          next(read, "cleared");
          break;
        }
        if (in >= s.n) {
          next(read, "GAVE UP");
          break;
        }
        tx = best->pos[0], tz = best->pos[2];
        if ((in % 6) == 0) o.button |= PAD_BUTTON_B;
        if (bd < 0.3f * 0.3f) break;  // close enough: swing in place
      }
      if (s.kind == Step::Chase) {
        const Creature* t = CreatureAt(s.level);
        if (!t) break;
        if (t == p) {
          next(read, "switched");
          break;
        }
        if (in >= s.n) {
          next(read, "GAVE UP");
          break;
        }
        tx = t->pos[0], tz = t->pos[2];
        if ((in % 8) == 0) o.button |= PAD_BUTTON_Y;
      }
      if (s.fight && (in % 8) == 0) o.button |= PAD_BUTTON_B;
      if (s.jump && (in % 20) < 6) o.button |= PAD_BUTTON_A;
      const float dx = tx - p->pos[0], dz = tz - p->pos[2];
      const float d = std::sqrt(dx * dx + dz * dz);
      if (s.kind == Step::Walk && d < s.r) {
        next(read, "arrived");
        break;
      }
      if (in >= s.n) {
        next(read, "GAVE UP");
        break;
      }
      // The camera's right (row 0) and forward (row 2) flattened: the stick is screen-relative.
      const auto& m = GameCameraApplied().mtx;
      float fx = m[2][0], fz = m[2][2], rx = m[0][0], rz = m[0][2];
      const float fl = std::sqrt(fx * fx + fz * fz), rl = std::sqrt(rx * rx + rz * rz);
      if (fl < 1e-4f || rl < 1e-4f) break;
      fx /= fl, fz /= fl, rx /= rl, rz /= rl;
      float sx = (dx * rx + dz * rz) / d, sy = (dx * fx + dz * fz) / d;
      static const float sign_x = std::getenv("LSW_ROUTE_FLIPX") ? -1.0f : 1.0f;
      const float speed = d < 0.6f && s.kind == Step::Walk ? 0.5f : 1.0f;
      o.stickX = static_cast<s8>(sign_x * sx * 52.0f * speed);
      o.stickY = static_cast<s8>(sy * 52.0f * speed);
      break;
    }
  }
}

}  // namespace lsw
