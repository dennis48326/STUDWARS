// See status.hpp.
#include "game/frame_end.hpp"
#include "game/status.hpp"
#include "game/sfx.hpp"

#include "game/apisave.hpp"
#include "game/character.hpp"
#include "game/camera.hpp"
#include "game/creature.hpp"
#include "game/debris.hpp"
#include "game/force.hpp"
#include "game/gamemenu.hpp"
#include "game/gamepad.hpp"
#include "nu2/nupad.hpp"
#include "game/gametext.hpp"
#include "game/gcmem.hpp"
#include "game/hints.hpp"
#include "game/hud.hpp"
#include "game/level.hpp"
#include "game/main.hpp"
#include "game/parts.hpp"
#include "game/pickups.hpp"
#include "lsw/port.hpp"
#include "nu2/numath.hpp"
#include "nu2/nuspecial.hpp"
#include "platform/scene_view.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace lsw {

int g_status_story = 0;  // DAT_80409378

namespace {

// 801DCFC8 / 801DCFDC: a player's rumble record (0x14 bytes; cleared by 800ABF60, aged by 800ABF7C).
struct Rumble {
  float strength = 0;  // +0x00
  float time = 0;      // +0x04 (counts down)
  float dur = 0;       // +0x08
  float buzz = 0;      // +0x0C (counts down)
  std::uint8_t pulses = 0;  // +0x10 (counts down a frame each)
};

// 801DCF5C (0x94 bytes, cleared by 800D9BB8).
struct Status {
  std::uint8_t active = 0;      // +0x00 (2 with both players, else 0: the screen does nothing)
  std::uint8_t done = 0;        // +0x01 (the studs counters finished)
  std::uint8_t free_play = 0;   // +0x02 (DAT_804091F8)
  std::uint8_t jedi = 0;        // +0x03 (DAT_8040B1A8: the true-jedi studs reached)
  std::uint8_t next_ok = 0;     // +0x04 (a next chapter that isn't the episode's last)
  std::int8_t area = -1;        // +0x05
  std::int8_t next_area = -1;   // +0x06
  std::uint8_t kits_have = 0;   // +0x07 (the area's minikits found, at most its total)
  std::uint8_t kits_total = 0;  // +0x08 (area record +0x33)
  std::int8_t episode = -1;     // +0x09 (area record +0x3B)
  std::int8_t chapter = -1;     // +0x0A (area record +0x3C)
  std::uint8_t nsteps = 0;      // +0x0B
  std::int16_t ptype[2] = {};   // +0x0C / +0x0E: the players' types (-1 none)
  std::int16_t x10 = 0;         // +0x10 (0xFF)
  int studs[2] = {};            // +0x18 / +0x1C: the players' studs (AI +0x140), counted down into the total
  int studs0[2] = {};           // +0x20 / +0x24: their first values
  float clock = 0;              // +0x2C (DAT_803EAB70)
  std::uint8_t steps[0x14] = {};  // +0x30 (0xFF ends)
  float t = 0, limit = 0;       // +0x44 / +0x48
  std::uint8_t human[2] = {};   // +0x4C / +0x4D: the player is on a pad (+0x20C 0x1000000)
  std::uint8_t step = 0;        // +0x4E
  std::uint8_t sub = 0;         // +0x4F
  std::uint8_t param = 0;       // +0x50
  std::uint8_t save = 0;        // +0x51 (0, 1 saving, 3 done)
  std::uint8_t choice = 0;      // +0x52 (0 story, 1 free play)
  std::uint8_t kits_award = 0;  // +0x53 (all the area's minikits: the award won now)
  float studs_sum = 0;          // +0x54
  float target = 0;             // +0x58 (the true-jedi studs: record +0x18, +0x1C in free play)
  float bar = 0;                // +0x5C (the true-jedi bar, 0..100)
  int kits_level = 0;           // +0x60 (DAT_8040B1A4)
  std::uint8_t first = 0;       // +0x68 (the chapter's story done for the first time)
  Rumble rumble[2];             // +0x6C / +0x80
};
Status g_st;

std::uint8_t g_shown[0x11] = {};  // 802E0C80: a step's panel shown (read by the draw 800DD1C8)
std::uint8_t g_unlock[8] = {0xFF};  // 8040A6CC: the characters to unlock (0xFF ends, up to 7)
float g_a6c8 = 0;                   // DAT_8040A6C8 (zeroed when the bricks / minikits panels end; read by the draw)
int g_started = 0;                  // DAT_8040A6D4 (the studs count began)
int g_cursor = 0;                   // DAT_8040A6D8 (the choice's cursor)
int g_attract_cursor = 0;           // DAT_8040962C (the attract mode's Yes / No)
int g_kits_shown = 0;               // DAT_8040B1E8
int g_kits_add = 0;                 // DAT_8040B1EC
int g_bricks_shown = 0;             // DAT_8040B1F0
int g_bricks_add = 0;               // DAT_8040B1F4
float g_anim = 0;                   // DAT_8040B1F8 (the counters' pop, 1 -> 0)
float g_tick = 0;                   // DAT_80409630 (the next bar value with a sound)
int g_all_done = 0;                 // DAT_804093E0
int g_attract = 0;                  // DAT_80408FE0 (the attract / demo mode: never set in this build)
constexpr float kPop = 0.1f;        // DAT_804095A8
constexpr float kPopLen = 0.25f;    // DAT_804095AC

bool trace() {
  static const bool on = std::getenv("LSW_TRACE_STATUS") != nullptr;
  return on;
}
void sound(const char* name) {  // 8006DCD4(name, 0)
  if (trace()) std::fprintf(stderr, "[status] sound %s\n", name);
  SfxPlayName(name, nullptr);
}

// The area record 801DC074 + area x 0x68 (static DOL data); the fields 800B3D88 fills at start-up are computed.
std::uint32_t rec(int area) {
  if (area < 0 || area >= kAreaCount || !gc::InitMemory()) return 0;
  return 0x801DC074u + std::uint32_t(area) * 0x68u;
}
std::uint8_t* progress(int area) { return &g_progress[0x110 + area * 8]; }  // 803E03A8 + area x 8 (record +0x40)
// 801DC9C8 + e x 0x10: an episode's areas (0xFF ends, at most 8); +8 their count (800B3D88).
int ep_area(int e, int i) { return std::int8_t(gc::load<std::uint8_t>(0x801DC9C8u + std::uint32_t(e) * 0x10u + std::uint32_t(i))); }
int ep_count(int e) {
  int n = 0;
  while (n < 8 && ep_area(e, n) != -1) ++n;
  return n;
}
// Record +0x3B / +0x3C (800B3D88): the episode holding the area and its index there, else -1.
void area_place(int area, int& ep, int& idx) {
  ep = idx = -1;
  for (int e = 0; e < 3 && ep == -1; ++e)
    for (int i = 0; i < ep_count(e); ++i)
      if (ep_area(e, i) == area) {
        ep = e, idx = i;
        break;
      }
}

void add_step(int code) { g_st.steps[g_st.nsteps++] = std::uint8_t(code); }

// The rumble kick the screen inlines (800ABFCC's pattern): strength s over s seconds, buzz b, and the pulse
// count's odd rule (with its start 0 it never changes).
void rumble(float s, float b, int pulse = 0) {
  for (int i = 0; i < 2; ++i) {
    if (!g_st.human[i]) continue;
    Rumble& r = g_st.rumble[i];
    if (0.0f < s && (r.time <= 0.0f || r.strength * (r.time / r.dur) < s)) r.strength = r.dur = r.time = s;
    if (r.buzz < b) r.buzz = b;
    if (0 < pulse && ++pulse > int(r.pulses)) r.pulses = std::uint8_t(pulse);
  }
}
// 80039CB0(Nu pad, buzz, level 0..255): the motor held at level / 255, else full (255) with buzz, else off
// (80034A9C).
void pad_level(const NuPad* p, bool buzz, int level) {
  if (!p) return;
  NuPadRumbleLevel(level ? float(level) / 255.0f : buzz ? 255.0f : 0.0f, p->port);  // DAT_80192DB8
}
// 800D9AB0: each player's rumble aged (800ABF7C) and sent to the pad (80039CB0): off unless the options' vibration
// (803E029C byte 0) is on and the player is human; buzz while +0x0C > 0 or pulses; level = strength x time x 255 /
// dur (DAT_801A55A8) while time > 0.
void rumble_apply() {
  const float dt = g_frame_dt;
  for (int i = 0; i < 2; ++i) {
    Rumble& r = g_st.rumble[i];
    if (0.0f < r.buzz) r.buzz -= dt;
    if (0.0f < r.time) r.time -= dt;
    if (r.pulses) --r.pulses;
    const NuPad* p = GamePadRecord(i).pad;  // (803D9A58 + i x 0x5C)
    if (!g_progress[4] || !g_st.human[i]) {
      pad_level(p, false, 0);
    } else {
      const bool buzz = 0.0f < r.buzz || r.pulses;
      const int level = r.time <= 0.0f ? 0 : int(r.strength * r.time * 255.0f / r.dur);
      pad_level(p, buzz, level);
    }
  }
}

void show_step(int k) { g_shown[g_st.steps[k]] = 1; }

// 800DF0D0(go_hub): the players' picks (800AB428(1, ..)), then the next level: after the bonus area the credits
// (0x7D, DAT_80408F1C / 18 = 1) or, in free play, the hub; else the hub, or with go_hub 0 the next chapter's first
// level (DAT_804093FC = 1, or DAT_80408F2C = 1 when its area has flag 4: not ported). 80044FD4 (the rumble stopped).
void exit_screen(int go_hub) {
  CharPickPlayers(true, g_st.ptype[0], g_st.ptype[1], 0);
  int next = kLevelMap;
  if (g_st.area == 0x14) {
    if (!g_st.free_play) next = kLevelCredits;
  } else if (go_hub == 0 && g_st.next_area != -1) {
    next = gc::load<std::int16_t>(gc::load<std::uint32_t>(rec(g_st.next_area)));
  }
  NuPadRumbleStopAll();  // 80044FD4
  GameSetNextLevel(next);
  if (trace()) std::fprintf(stderr, "[status] exit (%d): next level 0x%X\n", go_hub, next);
}

// 800DF25C(st): the minikits counter's step: past the timer, one more shown (pop 1); in the pop window the pop.
int kits_tick() {
  if (g_st.limit < g_st.t) {
    g_st.t = 0.0f;
    ++g_kits_shown;
    g_anim = 1.0f;
    return 1;
  }
  if (g_st.limit - kPop - kPopLen < g_st.t && g_st.t <= g_st.limit - kPop)
    g_anim = (g_st.limit - g_st.t - kPop) / kPopLen;
  return 0;
}
// 800DF2D4(st): the gold bricks counter's: 1 once it shows the progress block's count.
int bricks_tick() {
  if (g_bricks_shown == g_progress[2]) return 1;
  if (g_st.t <= g_st.limit) {
    if (g_st.limit - kPop - kPopLen < g_st.t && g_st.t <= g_st.limit - kPop)
      g_anim = (g_st.limit - g_st.t - kPop) / kPopLen;
  } else {
    ++g_bricks_shown;
    g_st.t = 0.0f;
    g_anim = 1.0f;
  }
  return 0;
}

bool pressed(int i, std::uint32_t bit) { return (GamePadRecord(i).pressed & bit) != 0; }
bool pushed(int i, std::uint32_t bit) { return (GamePadRecord(i).dirs_new & bit) || (GamePadRecord(i).pressed & bit); }

// 800DA478's first part, the attract mode (DAT_80408FE0 != 0: never in this build): Yes / No, Yes = free play with
// every character.
void attract_update() {
  if (WipeValue() != -0.1f || GameNextLevel() != -1 || g_attract != 1) return;  // (DAT_801A5690)
  bool sel = false, up = false, down = false;
  for (int i = 0; i < 2; ++i) {
    if (g_st.human[i]) {
      if (pressed(i, 0x20)) sel = true;
      else if (pushed(i, 1)) up = true;
      else if (pushed(i, 2)) down = true;
    }
    if (sel || up || down) break;
  }
  if (sel) {
    sound("MenuSelect");
    if (g_attract_cursor != 0) return;
    // DAT_804090E0 = 1, DAT_804091FC / F8 = 1 (free play): not ported.
    GameSetNextLevel(2);
    g_attract = 2;
    CharUnlockRange(0, CharHubCount() - 2);  // 800AC444(0, DAT_8040B054 - 2)
    CharUnlock(2);
    CharUnlock(0x12);
    return;
  }
  if (up) {
    if (g_attract_cursor < 1) return;
    --g_attract_cursor;
  } else if (down) {
    if (0 < g_attract_cursor) return;
    ++g_attract_cursor;
  } else {
    return;
  }
  sound("MenuMove");
}

// 800DA478's skip: a select press (not on the first chapter's first completion) finishes the current step at once.
bool skip_step() {
  if (g_st.first && g_st.area == 0) return false;
  if (!((g_st.human[0] && pressed(0, 0x20)) || (g_st.human[1] && pressed(1, 0x20)))) return false;
  const int c = g_st.steps[g_st.step];
  auto reset = [] {
    g_st.done = 0;
    g_st.t = g_st.limit = 0.0f;
    g_st.sub = 0;
    g_cursor = 0;
  };
  switch (c) {
    case 5: {
      if (g_st.sub == 0) g_st.sub = 1;
      g_attract = 0;
      for (; g_unlock[g_st.sub - 1] != 0xFF; ++g_st.sub) CharUnlock(g_unlock[g_st.sub - 1]);
      const int k = g_st.step;
      show_step(k);
      g_st.step = std::uint8_t(g_st.step + 2);
      show_step(k + 1);
      reset();
      return true;
    }
    case 2: case 7: case 8: case 0xE: case 0xF: case 0x10:
      show_step(g_st.step);
      ++g_st.step;
      reset();
      return true;
    case 1:
      ++g_st.step;
      reset();
      g_bricks_shown += g_bricks_add;
      g_shown[1] = 1;
      return true;
    case 3:
      ProgressStudsAdd(g_st.studs[0] + g_st.studs[1]);
      g_st.studs[0] = g_st.studs[1] = 0;
      show_step(g_st.step);
      ++g_st.step;
      reset();
      return true;
    case 4:
      g_kits_shown += g_kits_add;
      if (g_st.kits_award && (g_st.sub != 6 || g_st.t < g_st.limit)) ProgressStudsAdd(50000);
      show_step(g_st.step);
      ++g_st.step;
      reset();
      return true;
    default:
      return false;
  }
}

// The common end of a step: the next one, its panel shown, the timers / cursor / sub-step reset.
void next_step() {
  show_step(g_st.step);
  ++g_st.step;
  g_st.sub = 0;
  g_cursor = 0;
  g_st.done = 0;
  g_st.t = g_st.limit = 0.0f;
}
void start_sub(float limit) {  // LAB_800DBD5C
  g_st.sub = 1;
  g_st.t = 0.0f;
  g_st.limit = limit;
}
bool timer() {  // t += dt; true once it reaches the limit
  g_st.t += g_frame_dt;
  return g_st.limit <= g_st.t;
}
void pop_start() {  // LAB_800DB41C: the counter's pop (0.4 s, DAT_804095B0) with "Jp_Ana_Jump"
  g_st.limit = 0.4f;
  g_st.t = 0.0f;
  sound("Jp_Ana_Jump");
}

void step_studs() {  // 3
  switch (g_st.sub) {
    case 0:
      g_st.sub = 1, g_st.t = 0.0f, g_st.limit = 1.0f;
      g_started = 1;
      break;
    case 1:
      if (timer()) g_st.sub = 2;
      break;
    case 2: {
      g_st.done = 0;
      for (int k = 0; k < 2; ++k) {
        const int v = g_st.studs[k];
        if (v < 1) {
          ++g_st.done;
          continue;
        }
        const int rate = v >= 10000 ? 30000 : v >= 1000 ? 3000 : v >= 100 ? 300 : 30;
        const int n = int(float(rate) * g_frame_dt);
        int amt = v;
        if (n <= v) amt = n < 1 ? 1 : n;
        g_st.studs[k] -= amt;
        ProgressStudsAdd(amt);
        if (g_st.studs[k] == 0) ++g_st.done;
      }
      sound("PickupCoin");
      if (g_st.done == 2) {
        g_st.sub = 3, g_st.t = 0.0f, g_st.limit = 1.0f;
        sound(g_st.studs0[0] + g_st.studs0[1] == 0 ? "MenuNoEntry" : "Shop_BuyCheat");
      }
      break;
    }
    case 3:
      if (timer()) next_step();
      break;
    default: break;
  }
}

void step_jedi(int c) {  // 1 (the gold brick) / 2 (not reached)
  switch (g_st.sub) {
    case 0: start_sub(1.0f); break;
    case 1:
      if (timer()) {
        g_st.sub = 2;
        g_st.limit = 3.0f;
        g_st.bar = 0.0f;
        g_tick = 5.0f;
        g_st.t = 0.0f;
      }
      break;
    case 2: {
      float cap = 100.0f;
      if (!g_st.jedi && 99.0f < (cap = g_st.studs_sum * 100.0f / g_st.target)) cap = 99.0f;
      g_st.t += g_frame_dt;
      float bar = g_frame_dt * (100.0f / g_st.limit) + g_st.bar;
      if (bar <= cap) {
        cap = bar;
        if (g_tick <= bar) {
          sound("Status_GoldBarDec");
          g_tick += 10.0f;
        }
      }
      g_st.bar = cap;
      if (g_st.t <= g_st.limit) break;
      g_st.t = 0.0f;
      g_st.limit = 1.0f;
      if (c == 2) {
        g_st.sub = 6;
        sound("Kam_DiscoFFieldOff");
      } else {
        g_st.sub = 3;
        sound("Kam_TurretOn");
      }
      break;
    }
    case 3:
      if (timer()) {
        g_st.t = 0.0f;
        if (g_bricks_add == 0) {
          g_st.sub = 6, g_st.limit = 1.0f;
          g_a6c8 = 0.0f;
        } else {
          g_st.sub = 4, g_anim = 1.0f, g_st.limit = 1.0f;
        }
      }
      break;
    case 4:
      if (timer()) {
        g_st.sub = 5;
        pop_start();
      }
      break;
    case 5: {
      float limit = 3.0f;
      if (0 < g_bricks_add) {
        const bool before = g_st.t < g_st.limit - kPop;
        g_st.t += g_frame_dt;
        if (before && g_st.limit - kPop <= g_st.t) {
          rumble(0.0f, 0.1f);
          sound("MK-Panel");
        }
        if (bricks_tick() != 1) break;
        limit = 1.0f;
      }
      g_st.t = 0.0f;
      g_st.sub = 6;
      g_st.limit = limit;
      break;
    }
    case 6:
      if (timer()) next_step();
      break;
    default: break;
  }
}

void step_chars() {  // 5
  if (g_st.sub != 0) {
    if (!timer()) return;
    CharUnlock(g_unlock[g_st.sub - 1]);  // 800AAE44
    sound("LegoClicks");
    g_st.t = 0.0f;
    ++g_st.sub;
    g_st.limit = 3.0f;
    if (g_unlock[g_st.sub - 1] == 0xFF) next_step();
    return;
  }
  g_st.limit = 1.0f;
  if (!timer()) return;
  g_st.sub = 1;
  if (g_unlock[0] != 0xFF) {
    g_st.t = 0.0f;
    g_st.limit = 3.0f;
    return;
  }
  sound("MenuNoEntry");
  rumble(0.6f, 0.0f);
  next_step();
}

void bricks_burst();  // 800DCB80 (below)

void step_kits() {  // 4
  switch (g_st.sub) {
    case 0:
      g_kits_add = g_st.kits_level;
      g_kits_shown = progress(g_st.area)[4] - (g_st.kits_level < 1 ? 0 : g_st.kits_level);
      g_st.t = 0.0f, g_st.limit = 1.0f, g_st.sub = 1;
      break;
    case 1:
      if (timer()) {
        g_st.t = 0.0f;
        if (g_kits_add == 0) {
          sound("Kam_DiscoFFieldOff");
          g_st.sub = 4, g_st.limit = 1.0f;
          g_a6c8 = 0.0f;
        } else {
          g_st.limit = 0.5f, g_st.sub = 2;
          g_anim = 1.0f;
        }
      }
      break;
    case 2:
      if (timer()) {
        g_st.sub = 3;
        pop_start();
      }
      break;
    case 3: {
      float limit = 3.0f;
      bool to4 = false;
      if (g_kits_add < 1) {
        to4 = true;
      } else {
        const bool before = g_st.t < g_st.limit - kPop;
        g_st.t += g_frame_dt;
        if (before && g_st.limit - kPop <= g_st.t) {
          rumble(0.0f, 0.1f);
          sound("MK-Panel");
        }
        if (kits_tick() == 1) {
          limit = 1.0f;
          if (g_st.kits_have <= g_kits_shown) {
            to4 = true;
          } else {
            g_st.limit = 0.5f, g_st.t = 0.0f, g_st.sub = 2;
          }
        }
      }
      if (to4) {
        g_st.sub = 4;
        g_a6c8 = 0.0f;
        g_st.t = 0.0f;
        g_st.limit = limit;
      }
      if (g_st.sub == 4) {
        if (!g_st.kits_award) {
          sound("Kam_DiscoFFieldOff");
        } else {
          g_st.sub = 6;
          g_st.limit = 1.0f;
        }
      }
      break;
    }
    case 4:
      if (timer()) next_step();
      break;
    case 6: {  // the award: the bricks burst (800DCB80), their studs fly to the counters, then on
      const float t = g_st.t + g_frame_dt;
      if (t < g_st.limit) {
        g_st.t = t;
        if (g_mode_frames % 6 < 3 && 2 < (g_mode_frames - 1) % 6) rumble(0.0f, 0.0f, 2);
      } else if (g_st.limit <= g_st.t) {
        g_st.t = t;
        if (!HudFlyersOfKind(5, false)) {
          sound("Shop_BuyCheat");
          next_step();
        }
      } else {
        g_st.t = t;
        // 800DCB80: the award's pieces (records 802E0C94, placed by the last draw) burst into fly-to studs (5 x 1000
        // each, kind 5) toward the players' counters.
        bricks_burst();
        rumble(1.0f, 0.1f);
        sound("Explode1");
      }
      break;
    }
    default: break;
  }
}

void step_choice() {  // 10 (story / free play)
  g_st.t += g_frame_dt;
  if (g_st.t < 0.5f) return;
  bool sel = false;
  for (int i = 0; i < 2 && !sel; ++i) {
    if (!g_st.human[i]) continue;
    if (pressed(i, 0x20)) {
      sel = true;
    } else if (!g_st.free_play && g_st.next_ok) {
      if (g_cursor < 1) {
        if (pushed(i, 2)) sound("MenuMove"), ++g_cursor;
      } else if (pushed(i, 1)) {
        sound("MenuMove"), --g_cursor;
      }
    }
  }
  if (!sel) return;
  g_st.choice = std::uint8_t(g_cursor);
  next_step();
  sound("MenuSelect");
  g_st.limit = 1.0f;
  if (trace()) std::fprintf(stderr, "[status] choice %d\n", g_st.choice);
}

void step_save() {  // 12
  if (g_st.save != 3) {
    if (g_st.save == 0) {
      g_st.save = 1;
      if (ApiSaveAuto() == 0) {  // 8007AC44: no autosave
        g_st.save = 3;
        MenuSet(1000, -1);  // 80075D00(1000, -1, -1)
      }
    } else if (!g_save.autosave_icon) {  // DAT_80408BEC
      g_st.save = 3;
    }
    return;
  }
  if (!timer()) return;
  if (g_st.choice == 0 && !g_st.free_play) {
    exit_screen(0);
    return;
  }
  next_step();
}

// 7, 8, 14, 15, 16: a panel for 4 s with "StatusAward" at 0.5 s; 9 (the bonus area) 5 s with "VaderBreathe5sF".
void step_panel(float len, const char* start_sound, const char* award) {
  if (g_st.sub == 0) {
    start_sub(len);
    if (start_sound) sound(start_sound);
    return;
  }
  if (g_st.sub != 1) return;
  const float t = g_st.t + g_frame_dt;
  if (t < g_st.limit) {
    const bool before = g_st.t < 0.5f;
    g_st.t = t;
    if (award && before && 0.5f <= t) {
      sound(award);
      rumble(0.6f, 0.0f);
    }
    return;
  }
  next_step();  // (802E0C80[step] = the sub-step, 1)
}

}  // namespace

int StatusChapterCount() {  // DAT_8040B0FC (800B3D88)
  int n = 0;
  if (!gc::InitMemory()) return 0;
  for (int e = 0; e < 3; ++e)
    for (int i = 0; i < ep_count(e); ++i)
      if (!(gc::load<std::uint8_t>(rec(ep_area(e, i)) + 0x32) & 4)) ++n;
  return n;
}

void StatusAllDoneClear() { g_all_done = 0; }  // (800B43F0)

void StatusEpisodesCheck() {  // 800CC8BC
  g_all_done = 1;
  for (int e = 0; e < 3; ++e)
    for (int i = 0; i < ep_count(e) - 1; ++i)
      if (progress(ep_area(e, i))[1] == 0) {
        g_all_done = 0;
        return;
      }
}

namespace {
bool episode_done(int e) {  // 800CC764: every chapter but the last done
  for (int i = 0; i < ep_count(e) - 1; ++i)
    if (progress(ep_area(e, i))[1] == 0) return false;
  return true;
}
}  // namespace

void StatusExitFade(float& a) {  // 800B4A88's part
  if (g_st.steps[g_st.step] != 13) return;  // (801DCF8C[DAT_801DCFAA])
  a = g_st.t < 0.5f ? 1.0f - (g_st.t + g_st.t) : 0.0f;  // (DAT_801DCFA0)
}

bool StatusCarry(int type[2], std::uint8_t human[2]) {
  if (!g_st.active) return false;
  for (int i = 0; i < 2; ++i) type[i] = g_st.ptype[i], human[i] = g_st.human[i];
  return true;
}

void StatusSetup(int area, int param) {  // 800D9BB8
  g_kits_shown = g_kits_add = 0;
  g_st = Status{};
  g_st.param = std::uint8_t(param);
  std::memset(g_shown, 0, sizeof g_shown);
  for (int i = 0; i < 2; ++i) {
    const Creature* c = g_players[i];  // 801D5338 / 801D533C
    if (!c) {
      g_st.ptype[i] = -1;
      continue;
    }
    g_st.ptype[i] = std::int16_t(c->type);  // +0x1074
    g_st.human[i] = std::uint8_t((c->f20c >> 24) & 1);
    g_st.studs[i] = c->ai.x140;
    ++g_st.active;
  }
  if (g_st.active != 2) {
    g_st.active = 0;
    if (trace()) std::fprintf(stderr, "[status] set-up: no two players, inactive\n");
    return;
  }
  const std::uint32_t r = rec(area);
  g_st.nsteps = 0;
  g_st.free_play = 0;  // DAT_804091F8 (free play: not ported)
  g_st.next_area = -1;
  int ep = -1, idx = -1;
  if (r) area_place(area, ep, idx);
  g_st.episode = std::int8_t(ep);
  g_st.chapter = std::int8_t(idx);
  if (area != -1 && r) {
    if (HudJediDone()) g_st.jedi = 1;  // DAT_8040B1A8
    g_st.kits_total = gc::load<std::uint8_t>(r + 0x33);
    g_st.kits_have = progress(area)[4];
    if (g_st.kits_total < g_st.kits_have) g_st.kits_have = g_st.kits_total;
  }
  g_st.clock = g_area_clock.time;  // DAT_801DCF88 = DAT_803EAB70 (the area clock)
  g_st.next_ok = 0;
  g_st.studs_sum = float(g_st.studs[0] + g_st.studs[1]);
  g_st.x10 = 0xFF;
  g_st.done = 0;
  g_st.target = r ? float(gc::load<std::uint32_t>(r + (g_st.free_play ? 0x1C : 0x18))) : 1.0f;
  g_st.first = 0;
  int ep_award = 0;
  if (!g_st.jedi) {
    g_st.bar = g_st.studs_sum * 100.0f / g_st.target;
    if (99.0f < g_st.bar) g_st.bar = 99.0f;
  } else {
    g_st.bar = 100.0f;
  }
  g_st.studs0[0] = g_st.studs[0];
  g_st.studs0[1] = g_st.studs[1];
  if (area != -1 && !g_st.free_play && ep != -1) {
    const int n = ep_count(ep);
    if (idx < n - 1) {
      g_st.next_area = std::int8_t(ep_area(ep, idx + 1));
      if (idx < n - 2) g_st.next_ok = 1;
    }
  }
  g_started = 0;
  g_st.area = std::int8_t(area);
  if (!r) return;  // (the original reads the record whatever the area)
  // The area's levels' minikits taken (the level state records' +0x70) into the progress block's +0x10 shorts.
  const std::uint32_t levels = gc::load<std::uint32_t>(r);
  for (int i = 0; i < 0x12; ++i) {
    const int lv = gc::load<std::int16_t>(levels + std::uint32_t(i) * 2);
    if (lv == -1) break;
    const std::uint16_t kits = PickupsLevelKits(i);
    g_progress[0x10 + lv * 2] = std::uint8_t(kits >> 8);
    g_progress[0x11 + lv * 2] = std::uint8_t(kits);
  }
  if (!g_st.free_play && progress(area)[1] == 0) {  // the story done for the first time
    progress(area)[1] = 1;
    g_st.first = 1;
    StatusEpisodesCheck();
    if (ep == 0 && episode_done(0)) ep_award = 1;
    else if (ep == 1 && episode_done(1)) ep_award = 2;
    else if (ep == 2 && episode_done(2)) ep_award = 3;
    if (area == 0) {  // the first chapter opens the other episodes' first chapters
      progress(ep_area(1, 0))[0] = 1;
      progress(ep_area(2, 0))[0] = 1;
    }
    if (g_st.next_ok) progress(g_st.next_area)[0] = 1;
  }
  if (g_st.first && area == 0) {
    g_status_story = 1;
    add_step(7);
  }
  if (area == 0x14) add_step(9);
  if (ep_award) add_step(0xD + ep_award);  // 0xE / 0xF / 0x10
  if (!(gc::load<std::uint8_t>(r + 0x32) & 1)) {
    int n = 0;
    const std::uint32_t chars = gc::load<std::uint32_t>(r + 0xC);
    if (g_st.first && chars) {
      for (int i = 0; n < 7; ++i) {
        const int t = gc::load<std::uint8_t>(chars + std::uint32_t(i));
        if (t == 0xFF) break;
        if (!CharUnlocked(t)) g_unlock[n++] = std::uint8_t(t);
      }
    }
    if (0 < n) {
      add_step(5);
      g_unlock[n] = 0xFF;
      add_step(6);
      CharPickPlayers(true, g_st.ptype[0], g_st.ptype[1], 0);
    }
  }
  if (area != 0x14) {
    g_bricks_shown = g_progress[2];  // the gold bricks
    int brick_step = -1;
    if (!g_st.jedi) {
      if (progress(area)[2] == 0 && 0.0f < g_st.studs_sum) {
        brick_step = 2;
        g_bricks_add = 0;
      }
    } else if (progress(area)[2] == 0) {
      progress(area)[2] = 1;
      add_step(1);
      const int total = StatusChapterCount();
      if (g_progress[2] < total) {
        ++g_progress[2];
        g_bricks_add = 1;
        if (g_progress[2] == total) {  // every chapter's true jedi: the super story
          brick_step = 8;
          g_progress[0x1B0] = 1;  // DAT_803E0448
          g_status_story = 2;
        }
      }
    }
    if (brick_step != -1) add_step(brick_step);
  }
  add_step(3);
  if (area != 0x14 && g_st.kits_total != 0) {
    g_st.kits_level = HudKitsLevel();  // DAT_8040B1A4
    // LSW_STATUS_KITS=<n> (not in the original): n minikits taken as picked up on the level just left, the area's
    // found count raised by them (up to its minikits), so the minikits step (and with all of them the award) runs.
    if (const char* e = std::getenv("LSW_STATUS_KITS")) {
      const int n = std::atoi(e);
      g_st.kits_level = n;
      std::uint8_t& found = progress(area)[4];
      found = std::uint8_t(found + n < g_st.kits_total ? found + n : g_st.kits_total);
      g_st.kits_have = found;  // (+0x07, read above before the hook)
    }
    if (progress(area)[3] == 0 && 0 < g_st.kits_level && g_st.kits_total <= progress(area)[4]) {
      progress(area)[3] = 1;
      g_st.kits_award = 1;
    }
    add_step(4);
  }
  add_step(10);
  g_st.t = 0.0f;
  add_step(11);
  g_cursor = 0;
  add_step(12);
  add_step(13);
  g_st.steps[g_st.nsteps] = 0xFF;
  g_st.limit = g_st.t;
  g_st.sub = 0;
  g_shown[0] = 1;  // 802E0C80[DAT_801DD08B (0)]
  g_st.step = 0;
  g_st.done = 0;
  if (trace()) {
    std::fprintf(stderr, "[status] set-up: area %d (episode %d chapter %d, next %d), studs %d + %d, target %.0f, "
                 "jedi %d, kits %d/%d (+%d), first %d, steps", area, ep, idx, g_st.next_area, g_st.studs[0],
                 g_st.studs[1], g_st.target, g_st.jedi, g_st.kits_have, g_st.kits_total, g_st.kits_level, g_st.first);
    for (int i = 0; g_st.steps[i] != 0xFF; ++i) std::fprintf(stderr, " %d", g_st.steps[i]);
    std::fprintf(stderr, "\n");
  }
}

// ---- The draw 800DD1C8 (menu 27's, 800B3754) ----
namespace {

// 802E0C94 (10 x 0x48 bytes, cleared by each draw): the minikit vehicle's first ten pieces as last drawn (800DC454),
// for the award's burst (800DCB80): the matrix (+0x00, position +0x30), the piece (+0x40), shown (+0x44).
struct KitRecord {
  float m[4][4];
  const LevelWorld::StatusPiece* piece;
  int shown;
};
KitRecord g_records[10] = {};
int g_phase = 1;          // the port's 2D phase: 0 the specials, 1 the text
int g_snd_hit = 0;        // DAT_80409654
int g_snd_light = 0;      // DAT_80409658

void text(float x, float y, float z, float s, const char* t, unsigned flags, unsigned r, unsigned g, unsigned b,
          unsigned a) {  // 8007AC80 (8007BE20: alpha 0x80)
  if (g_phase == 1) GameTextDraw(x, y, z, s, s, t, flags, r, g, b, a);
}
void text_id(float x, float y, float z, float s, int id, unsigned r, unsigned g, unsigned b, unsigned a) {
  text(x, y, z, s, GameText(id), 0, r, g, b, a);
}
void text_lines(float x, float y, float z, float s, float width, const char* t, unsigned flags, unsigned r,
                unsigned g, unsigned b, unsigned a) {  // 8007B298(.., maxlines 1, 0, 0, a)
  if (g_phase == 1) GameTextDrawLines(x, y, z, s, s, width, t, flags, r, g, b, 1, a);
}
unsigned alpha128(float a) { return unsigned(int(a * 128.0f)) & 0xFF; }  // DAT_801A57F0
float ease(float s) { return 1.0f - (NuCos(std::uint32_t(int(s * 32768.0f))) + 1.0f) * 0.5f; }  // DAT_801A57E8, 57D8
float sin_q(float s) { return NuSin(std::uint32_t(int(s * 16384.0f))); }                       // DAT_801A57EC
// The "?" pulse: 1.2 x ((1 - |cos(c x 32768)|) + 1), c = the mode clock 803E04B0 (0 past 0.25).
float pulse_scale() {
  float c = g_mode_clock;
  if (0.25f < c) c = 0.0f;  // DAT_801A57F8
  return 1.2f * ((1.0f - std::fabs(NuCos(std::uint32_t(int(c * 32768.0f))))) + 1.0f);  // DAT_80409614
}

// 800DBDE0 (the gold-brick runner, world +0x214) / 800DC454 (the minikit vehicle, +0x208)(x, y, z, have, grow, pop,
// count, st): the first `count` pieces (kits: also no more than the model's and none when the area has no minikits);
// pieces before `shown` (DAT_8040B1F0 / DAT_8040B1E8) at scale `have`, the others at `grow`, pushed out along their
// side by (order x 0.025 + 0.25) x cos(d x 16384 + 49152) (d: the shown one's pop DAT_8040B1F8, the rest 1); up to
// the shown one all moved by 0.035 x sin(pop x 32768) along the shown piece's side. Then the model turns: y once in
// 2 s, z by sin over 2.24 s x 2730, x by sin over 1.87 s x 2730 - 5461 (mode time 803E04A8), and is placed at (x x
// DAT_8040B098, y x DAT_8040B094, z) in the camera's frame (800D94D0). The kits' first ten are kept (802E0C94).
constexpr float kScaleX = 640.0f / 1222.0f;          // DAT_8040B098
constexpr float kScaleY = 224.0f / (1145.0f * 0.5f);  // DAT_8040B094
void model_draw(const LevelWorld::StatusModel& model, bool kits, float x, float y, float z, float have, float grow,
                float pop, int count, int shown) {
  if (!model.scene) return;
  const int n = int(model.pieces.size());
  float base[3] = {0.0f, 0.0f, 0.0f};  // 801D5964
  if (shown < n) {  // (the original reads the record past the end too)
    const float amt = 0.035f * NuSin(std::uint32_t(int(pop * 32768.0f)));  // DAT_80409644, DAT_801A56C8
    switch (model.pieces[std::size_t(shown)].side) {
      case 0: base[0] += amt; break;
      case 1: base[0] -= amt; break;
      case 2: base[1] += amt; break;
      case 3: base[1] -= amt; break;
      case 4: base[2] -= amt; break;
      case 5: base[2] += amt; break;
      default: break;
    }
  }
  if (kits && g_st.kits_total == 0) return;
  for (int i = 0; i < n && i < count; ++i) {
    const LevelWorld::StatusPiece& p = model.pieces[std::size_t(i)];
    float m[4][4];
    std::memcpy(m, p.mtx, sizeof m);
    const float s = i < shown ? have : grow;
    for (int r = 0; r < 4; ++r) m[r][0] *= s, m[r][1] *= s, m[r][2] *= s;  // 8000DFB8
    if (i >= shown) {
      const float d = i == shown ? g_anim : 1.0f;  // DAT_801A56CC
      const float c = NuCos(std::uint32_t(int(d * 16384.0f + 49152.0f)));  // DAT_801A56D0 / D4
      const float off = float(double(float(float(p.order) * 0.025f + 0.25f)) * double(c));  // DAT_801A56E0 / E4
      switch (p.side) {
        case 0: m[3][0] -= off; break;
        case 1: m[3][0] += off; break;
        case 2: m[3][1] -= off; break;
        case 3: m[3][1] += off; break;
        case 4: m[3][2] += off; break;
        case 5: m[3][2] -= off; break;
        default: break;
      }
    }
    if (i <= shown) m[3][0] += base[0], m[3][1] += base[1], m[3][2] += base[2];
    const float t = g_mode_time;
    NuMtxRotateY(m, std::uint32_t(int(float(float(std::fmod(t, 2.0f)) * 0.5f) * 65536.0f)));  // DAT_801A56E8 / EC
    NuMtxRotateZ(m, std::uint32_t(int(double(NuSin(std::uint32_t(int(float(std::fmod(t, 2.24f)) / 2.24f * 65536.0f)))) *
                                      2730.0)));  // DAT_801A56F4 / F8
    NuMtxRotateX(m, std::uint32_t(int(double(NuSin(std::uint32_t(int(float(std::fmod(t, 1.87f)) / 1.87f * 65536.0f)))) *
                                          2730.0 - 5461.0)));  // DAT_801A56FC / 5700
    m[3][2] += z;
    m[3][0] = float(double(x) * kScaleX + m[3][0]);
    m[3][1] = float(double(y) * kScaleY + m[3][1]);
    if (kits && i < 10) {
      std::memcpy(g_records[i].m, m, sizeof m);
      g_records[i].shown = 1;
      g_records[i].piece = &p;
    }
    if (g_phase == 0 && NuSpecialExists(&p.sp)) {  // 800D94D0: m x the frame camera, 80013070
      float t2[4][4];
      const float (*c)[4] = GameCamera().mtx;
      for (int r = 0; r < 4; ++r)
        for (int k = 0; k < 4; ++k) t2[r][k] = m[r][0] * c[0][k] + m[r][1] * c[1][k] + m[r][2] * c[2][k] + m[r][3] * c[3][k];
      NuSpecialDraw(p.sp, t2);
    }
  }
}
void bricks_draw(float x, float y, float z, float have, float grow, float pop, int count) {
  if (const LevelWorld* w = CurrentWorld()) model_draw(w->brick_model, false, x, y, z, have, grow, pop, count, g_bricks_shown);
}
void kits_draw(float x, float y, float z, float have, float grow, float pop, int count) {
  if (const LevelWorld* w = CurrentWorld()) model_draw(w->kit_model, true, x, y, z, have, grow, pop, count, g_kits_shown);
}

// The menu colours (DAT_80408A88..90): plain blue; the cursor purple, cyan on the flash (DAT_8040AF10).
void menu_rgb(bool cur, unsigned& r, unsigned& g, unsigned& b) {
  r = 0x00, g = 0x7F, b = 0xFF;
  if (cur) {
    if (std::fmod(MenuFlashClock(), 0.2f) < 0.1f) r = 0x00, g = 0xFF, b = 0xFF;
    else r = 0x7F, g = 0x00, b = 0xFF;
  }
}

// 800DCFC4(alpha, st, cursor): the choice: story (text 0x39) and free play (0x37) when a next chapter is open, else
// one of them (free play only in free play); lines 0.7, at most 1.7 wide, -0.2 apart from 0.125 (0.39 on the
// first chapter's first completion, with the hint panel 0x2AA: 800D9878 / 800D8B70).
void choice_box(float alpha, bool cursor) {
  int ids[2] = {g_st.free_play ? 0x37 : 0x39, -1};
  if (!g_st.free_play && g_st.next_ok) ids[1] = 0x37;
  const float dy = -0.2f;  // DAT_80409650
  int n = 1;
  float y = 0.125f;  // DAT_80409648
  if (ids[1] != -1) {
    if (g_st.first && g_st.area == 0) {
      // 800D9878(0x2AA) and its panel 800D8B70 at this alpha (DAT_80409570 / DAT_80409578 set around it).
      if (const LevelWorld* w = CurrentWorld()) HintDrawRecord(*w, 0x2AA, alpha, g_phase);
      y = 0.39f;  // DAT_8040964C
    }
    n = 2;
    y -= dy * 0.5f;  // DAT_801A576C
  }
  for (int k = 0; k < n; ++k) {
    unsigned r, g, b;
    menu_rgb(cursor && g_cursor == k, r, g, b);
    text_lines(0.0f, y, 1.0f, 0.7f, 1.7f, GameText(ids[k]), 0, r, g, b, alpha128(alpha));  // DAT_801A5778 / 577C
    y += dy;
  }
}

// 8009CD4C: a button name ([TAG] / [TRIANGLE] / [T], [ACTION] / [SQUARE] / [S], [SPECIAL] / [CIRCLE] / [O], [JUMP] /
// [CROSS] / [X], [TOGGLELEFT], [TOGGLERIGHT]) as its font glyph run, else nothing.
const char* button_text(const char* name) {
  struct B { const char* n[3]; const char* out; };
  static const B kB[] = {{{"[TAG]", "[TRIANGLE]", "[T]"}, "~0\xC3\xBF~~"},
                         {{"[ACTION]", "[SQUARE]", "[S]"}, "~0\xC3\xBB~~"},
                         {{"[SPECIAL]", "[CIRCLE]", "[O]"}, "~0\xC3\xBE~~"},
                         {{"[JUMP]", "[CROSS]", "[X]"}, "~0\xC3\xBD~~"},
                         {{"[TOGGLELEFT]", nullptr, nullptr}, "L"},
                         {{"[TOGGLERIGHT]", nullptr, nullptr}, "R"}};
  for (const B& b : kB)
    for (const char* n : b.n)
      if (n && std::strcmp(name, n) == 0) return b.out;
  return nullptr;
}

// 800D6C50(a0, a1, show0, a_text0, b_text0, c_text0, show1, ...): each shown player's prompts beside the top row
// (left -0.65 / right 0.65, text at -/+0.61 aligned away from the edge, 0.275 wide): "[X]" + its text (green, a x 128)
// and "[T]" + its text above (red, 0x80); the row moves down 0.1 x 1.5 / 0.5 with three / two texts. (Nothing during a
// screen wipe: DAT_80408F00 != -0.1.)
void prompts(const float a[2], const bool show[2], const int ta[2], const int tb[2], const int tc[2]) {
  if (WipeValue() != -0.1f) return;  // 800D6C50: only with no wipe (DAT_801A5374)
  for (int i = 0; i < 2; ++i) {
    float y = 0.745f;  // DAT_804094D0
    const int cnt = (ta[i] != -1) + (tb[i] != -1) + (tc[i] != -1);
    if (cnt == 3) y += -0.1f * 1.5f;  // DAT_804094F4, DAT_801A5378
    else if (cnt == 2) y += -0.1f * 0.5f;  // DAT_801A537C
    const unsigned flags = i == 0 ? 2 : 8;
    const float x = i == 0 ? -0.65f : 0.65f, xt = i == 0 ? -0.61f : 0.61f;  // DAT_804094F0 / F8
    if (!show[i]) continue;
    y += -0.1f;
    if (ta[i] != -1) {
      y -= -0.1f;
      text(x, y, 1.0f, 0.425f, button_text("[X]"), 0, 0, 0, 0, alpha128(a[i]));  // DAT_801A5388
      text_lines(xt, y, 1.0f, 0.4f, 0.275f, GameText(ta[i]), flags, 0, 0xFF, 0, alpha128(a[i]));  // DAT_801A538C, DAT_804094FC
    }
    if (tc[i] != -1) {
      text(x, y + 0.1f, 1.0f, 0.425f, button_text("[T]"), 0, 0, 0, 0, 0x80);
      text_lines(xt, y + 0.1f, 1.0f, 0.4f, 0.275f, GameText(tc[i]), flags, 0xFF, 0, 0, 0x80);
    }
  }
}

void draw(const LevelWorld& w) {
  std::memset(g_records, 0, sizeof g_records);  // FUN_80155D54(802E0C94, 0, 0x2D0)
  if (-0.1f < WipeValue()) return;  // (DAT_801A57D4 < DAT_80408F00: a screen wipe)
  if (g_attract != 0) {
    if (g_attract != 1) return;
    // The attract mode's Yes (0x338) / No (0x2C5), from -0.75 - (-0.10664 x 0.5) down by 0.10664, scale 0.5.
    const int ids[2] = {0x338, 0x2C5};
    float y = -0.75f - -0.10664f * 0.5f;  // DAT_801A57DC, DAT_80408A84
    for (int i = 0; i < 2; ++i) {
      unsigned r, g, b;
      menu_rgb(i == g_attract_cursor, r, g, b);
      text_id(0.0f, y, 1.0f, 0.5f, ids[i], r, g, b, 0x80);
      y += -0.10664f;
    }
    return;
  }
  if (g_st.active == 0) {
    // The clock left (6 - mode time, at least 0) as 800B3774's "%i" seconds, at 0.01 x (sin, sin) of the mode time's
    // turns (fmod 0.432 x 65536 / 0.5 x 2 x 65536), orange.
    float left = 6.0f - g_mode_time;  // DAT_80409598
    if (left < 0.0f) left = 0.0f;
    char buf[32];
    std::snprintf(buf, sizeof buf, "%i", int(left));  // 800B3774(left, 0, 0, 0): "%i"
    const float a = float(std::fmod(g_mode_time, 0.432f));
    const float xs = NuSin(std::uint32_t(int(float(a / 0.432f) * 65536.0f)));  // DAT_801A5818 / 581C
    const float b = float(std::fmod(g_mode_time, 0.5f));
    const float ys = NuSin(std::uint32_t(int(float(b + b) * 65536.0f)));
    text(xs * 0.01f, ys * 0.01f, 1.0f, 1.0f, buf, 0, 0xFF, 0xBF, 0, 0x80);  // DAT_801A5820 (8007BE20(x, y, 1, 1, 1, 1))
    return;
  }
  const float t = g_st.t, L = g_st.limit;
  const int sub = g_st.sub;
  const int c = g_st.steps[g_st.step];
  float icons_y = 0.745f;  // DAT_804094D0: the players' icons (step 3 slides them in)
  float a = 1.0f;          // the step's title alpha
  int title = -1;          // LAB_800DEAD0's text
  auto kits_have = [&](bool pop) {  // the count shown: DAT_8040B1E8, or the area's found count before any this level
    int v = g_kits_shown;
    if (g_st.kits_level < 1) v = progress(g_st.area)[4];
    if (pop) ++v;
    return v < 0 ? 0 : v;
  };
  switch (c) {
    case 3: {  // the studs
      float y_row = 0.0f, y_total = 0.0f, s_total = 0.0f;
      bool on = true;
      if (sub == 1) {
        a = t;
        const float s = ease(t / L);  // (the cos turn, 1 - (cos + 1) / 2)
        const float s2 = sin_q(t / L);
        y_row = (0.745f - 1.255f) * s + 1.255f;     // DAT_804094D0 / D4
        icons_y = (0.745f - 1.255f) * s2 + 1.255f;
        y_total = (0.3f - 1.255f) * s + 1.255f;      // DAT_8040961C
        s_total = 2.0f;                              // DAT_80409620
      } else if (sub == 0) {
        a = 0.0f;
        on = false;
      } else if (sub == 2) {
        y_total = 0.3f, s_total = 2.0f, y_row = 0.745f;
      } else if (sub == 3) {
        const float s = ease(1.0f - t / L);
        s_total = (2.0f - HudStudsScale()) * s + HudStudsScale();  // DAT_8040B1D8
        y_total = (0.3f - 0.745f) * s + 0.745f;
        a = 1.0f - t;
        y_row = (0.745f - 1.255f) * s + 1.255f;
      } else {
        on = false;  // (other subs keep the last frame's registers: not reached)
      }
      if (on) {
        for (int i = 0; i < 2; ++i) {
          const float al = g_st.human[i] ? 1.0f : 0.25f;  // DAT_804094A8
          const float xs = i == 0 ? -0.65f : 0.65f, xt = i == 0 ? -0.61f : 0.61f;  // DAT_804094AC / B4
          const int v = g_st.studs[i];
          const int idx = v < 1000 ? (99 < v ? 0xDA : 0xD9) : 0xDB;
          if (g_phase == 0 && w.specials[idx].inst) HudSpecialAt(w, idx, xs, y_row, 1.0f, 0.35f, 0.35f, 0.35f, al);  // DAT_804094B8
          char num[32], shown[48];
          std::snprintf(num, sizeof num, "%i", v);
          HudCommas(num, shown);  // 800E33CC
          text(xt, y_row, 1.0f, 0.375f, shown, i == 0 ? 2 : 8, 0xFF, 0xBF, 0, alpha128(al));  // DAT_804094BC
        }
        HudStudsTotal(w, y_total, s_total, 1.0f, int(ProgressStuds()), true, g_phase);  // 800D6F58(.., *DAT_801DCF84, 1)
      }
      title = 0x354;
      break;
    }
    case 1:
    case 2: {  // the true-jedi bar and the gold brick
      const int bar = int(g_st.bar);
      if (sub == 4) {
        float g = 0.275f;  // DAT_804095F4
        if (t < L - 0.25f) g = NuCos(std::uint32_t(int(t / (L - 0.25f) * 16384.0f + 49152.0f))) * 0.275f;
        bricks_draw(0.0f, 0.0f, 1.1f, 0.275f, g, 0.0f, g_progress[2]);  // DAT_80409600 / 04
        if (g_phase == 0) HudJediBar(w, 0.0f, 0.7f, 1.0f, 1.75f, bar, 100);  // DAT_804095B8 / B4
      } else if (sub == 5) {
        float p = 0.0f;
        if (L - 0.1f < t) p = (t - (L - 0.1f)) / 0.1f;  // DAT_804095A8
        bricks_draw(0.0f, 0.0f, 1.1f, 0.275f, 0.275f, p, g_progress[2]);
        if (g_phase == 0) HudJediBar(w, 0.0f, 0.7f, 1.0f, 1.75f, bar, 100);
      } else if (sub == 1) {
        a = t;
        const float s = ease(t / L);
        const float s2 = sin_q(s);
        if (g_phase == 0) HudJediBar(w, 0.0f, (0.7f - 1.255f) * s2 + 1.255f, 1.0f, (1.75f - 1.0f) * s + 1.0f, 0, 100);
      } else if (sub == 0) {
        a = 0.0f;
      } else if (sub == 2) {
        const float f = ease(t < 1.0f ? t : 1.0f);
        const float y = (-0.5f - -1.75f) * f + -1.75f;  // DAT_80409610 / 0C
        if (g_bricks_shown < 1) text(0.0f, y + -0.1f, 1.1f, pulse_scale(), "?", 0, 0xFF, 0xFF, 0xFF, 0x80);  // DAT_80409618
        else bricks_draw(0.0f, y, 1.1f, 0.15f, 0.0f, 0.0f, g_bricks_shown);  // DAT_804095F8
        char buf[32];
        std::snprintf(buf, sizeof buf, "%i / %i", g_bricks_shown, StatusChapterCount());
        text(0.0f, y + -0.3f, 1.0f, 0.5f, buf, 0, 0xFF, 0, 0x7F, 0x80);  // DAT_804095EC / F0
        if (g_phase == 0) HudJediBar(w, 0.0f, 0.7f, 1.0f, 1.75f, bar, 100);
        std::snprintf(buf, sizeof buf, "%i%%", bar);
        text(0.0f, 0.3f, 1.0f, 0.8f, buf, 0, 0xFF, 0xBF, 0, alpha128(f));  // DAT_804095C8 / C4
      } else if (sub == 3) {
        const float s = ease(t < 1.0f ? t : 1.0f);
        if (s < 1.0f) {  // "100%" doubling outwards and fading
          const float h = s * 0.5f;
          const unsigned al = unsigned(int((1.0f - s) * 64.0f)) & 0xFF;  // DAT_801A5800
          text(0.0f, 0.3f, 1.0f, 0.8f * (h + 1.0f), "100%", 0, 0xFF, 0xBF, 0, al);
          text(0.0f, 0.3f, 1.0f, 0.8f * (1.0f - h), "100%", 0, 0xFF, 0xBF, 0, al);
        }
        if (L < t) bricks_draw(0.0f, 0.0f, 1.1f, 0.275f, 0.0f, 0.0f, g_progress[2]);
        else bricks_draw(0.0f, (0.0f - -0.5f) * s + -0.5f, 1.1f, (0.275f - 0.15f) * s + 0.15f, 0.0f, 0.0f, g_bricks_shown);
        if (g_phase == 0) HudJediBar(w, 0.0f, 0.7f, 1.0f, 1.75f, bar, 100);
      } else if (sub == 6) {
        const float fade = 1.0f - t;
        if (c == 2 && 0.0f < fade) {
          char buf[32];
          std::snprintf(buf, sizeof buf, "%i%%", bar);
          text(0.0f, 0.3f, 1.0f, 0.8f, buf, 0, 0xFF, 0xBF, 0, alpha128(fade));
        }
        const float f = ease(t / L);
        const float x = (0.6f - 0.0f) * f + 0.0f;  // DAT_80409608 / 804095FC
        float s = 0.15f, y = -0.5f;
        if (c != 2) s = (0.15f - 0.275f) * f + 0.275f, y = (-0.5f - 0.0f) * f + 0.0f;
        if (g_progress[2] == 0) text(x, y + -0.1f, 1.1f, pulse_scale(), "?", 0, 0xFF, 0xFF, 0xFF, 0x80);
        else bricks_draw(x, y, 1.1f, s, 1.0f, 0.0f, g_progress[2]);
        const float q = t < 1.0f ? 1.0f - t : 0.0f;
        const float e = ease(q);
        if (g_phase == 0) HudJediBar(w, 0.0f, (0.7f - 1.255f) * sin_q(e) + 1.255f, 1.0f, (1.75f - 1.0f) * e + 1.0f, bar, 100);
        a = fade;
      }
      title = 0x352;
      break;
    }
    case 5: {  // a character unlocked: the grid, the new one's icon growing in, then flying to its place
      if (sub == 0) {
        const float from = -((1.0f - 0.55f) + 1.0f);  // -((1 - |DAT_80409060|) + 1)
        if (g_phase == 0) HudCharGrid(w, (-0.55f - from) * sin_q(t / L) + from, 0.675f, 1.0f);  // DAT_8040906C
        break;
      }
      const int type = g_unlock[sub - 1];
      if (type == 0xFF) break;
      if (g_phase == 0) HudCharGrid(w, -0.55f, 0.675f, 1.0f);
      float x = 0.0f, y = 0.5f, scale = 0.4f, al, name_a;  // DAT_8040959C, DAT_801A5804
      if (t < 0.5f) {
        if (g_phase == 1 && 0.25f < t && !g_snd_hit) {  // (the port draws twice: the text pass plays it)
          sound("PodX_PurpCrysHit");
          g_snd_hit = 1;
        }
        name_a = sin_q(t + t);
        al = t + t;
      } else if (t < 2.0f) {  // DAT_801A5808
        name_a = 1.0f, al = 1.0f;
        g_snd_light = g_snd_hit = 0;
      } else {
        const float f = t - 2.0f;
        al = 1.0f;
        name_a = 1.0f - sin_q(f);
        if (g_phase == 1 && !g_snd_light) {
          sound("Ep1_5_WallLightOn");
          g_snd_light = 1;
        }
        const float s = ease(f);
        float gx, gy;
        int idx = -1;
        for (int i = 0; kHubChars[i] != 0xFF; ++i)  // 800AC340: the hub table's index
          if (kHubChars[i] == type) {
            idx = i;
            break;
          }
        if (idx != -1 && HudGridPlace(idx, gx, gy)) {
          scale = (0.16f * 0.675f - 0.4f) * s + 0.4f;  // DAT_804094D8
          x = (gx - 0.0f) * s + 0.0f;
          y = (gy - 0.5f) * s + 0.5f;
        }
      }
      if (g_phase == 0) HudIcon(w, x, y, 0.0f, scale, al, al, type, 0xCA, true);
      const std::uint8_t* raw = Char(type).raw;  // +0x00: the name's text id
      const int id = int((std::uint32_t(raw[0]) << 24) | (raw[1] << 16) | (raw[2] << 8) | raw[3]);
      text_lines(0.0f, 0.025f, 1.0f, 0.6f, 1.7f, GameText(id), 0, 0xFF, 0xBF, 0x00, alpha128(name_a));  // DAT_804095A0..A4, DAT_80409393..9B
      break;
    }
    case 4: {  // the minikits
      const int total = g_st.kits_total;
      if (sub == 3) {
        float p = 0.0f;
        if (L - 0.1f < t) p = (t - (L - 0.1f)) / 0.1f;
        kits_draw(0.0f, 0.0f, 1.1f, 0.333f, 0.333f, p, g_kits_shown + 1);  // DAT_804095D4..DC, CC
        float c2 = g_mode_clock;
        if (0.25f < c2) c2 = 0.0f;
        const float r = std::fabs(NuCos(std::uint32_t(int(c2 * 32768.0f))));
        HudKitsDraw(w, 1.0f, (1.0f - r) * 0.25f + 1.0f, kits_have(0.5f <= p), total, g_phase);
      } else if (sub == 1) {
        a = t;
        const float s = ease(t < 1.0f ? t : 1.0f);
        if (L < t) kits_draw(0.0f, 0.0f, 1.1f, 0.333f, 0.0f, 0.0f, g_kits_shown);
        else kits_draw(0.0f, (0.0f - 1.4f) * s + 1.4f, 1.1f, 0.333f, 0.0f, 0.0f, g_kits_shown);  // DAT_804095E4
        HudKitsDraw(w, s, 1.0f, kits_have(false), total, g_phase);
      } else if (sub == 0) {
        a = 0.0f;
      } else if (sub == 2) {
        float g = 0.333f;
        if (t < L - 0.25f) g = NuCos(std::uint32_t(int(t / (L - 0.25f) * 16384.0f + 49152.0f))) * 0.333f;
        kits_draw(0.0f, 0.0f, 1.1f, 0.333f, g, 0.0f, g_kits_shown + 1);
        HudKitsDraw(w, 1.0f, 1.0f, kits_have(false), total, g_phase);
      } else if (sub == 4) {
        const float f = ease(t / L);
        const int found = progress(g_st.area)[4];
        kits_draw((-0.6f - 0.0f) * f + 0.0f, (-0.5f - 0.0f) * f + 0.0f, 1.1f, (0.15f - 0.333f) * f + 0.333f, 1.0f, 0.0f,
                  found);  // DAT_804095E0 / E8 / D0
        const float q = t < 1.0f ? 1.0f - t : 0.0f;
        HudKitsDraw(w, ease(q), 1.0f, found, total, g_phase);
        a = 1.0f - t;
      } else if (sub == 6) {
        const float q = t < 1.0f ? 1.0f - t : 0.0f;
        a = 1.0f - t;
        if (t < L) {
          const int found = progress(g_st.area)[4];
          HudKitsDraw(w, ease(q), 1.0f, found, total, g_phase);
          kits_draw(0.0f, 0.0f, 1.1f, 0.333f, 1.0f, 0.0f, found);
        }
      }
      title = 0x353;
      break;
    }
    case 6:  // the grid fades out
      if (g_phase == 0) HudCharGrid(w, -0.55f, 0.675f, sub != 0 ? 1.0f - t / L : 1.0f);
      break;
    case 7: case 8: case 0xE: case 0xF: case 0x10: case 9:
      if (sub != 0) {
        const float hold = c == 9 ? 4.5f : 3.5f;  // DAT_801A5814 / 5810
        float v = t < 0.5f ? t + t : (t < hold ? 1.0f : 1.0f - ((t - hold) + (t - hold)));
        if (0.0f < v) {
          const unsigned al = alpha128(v);
          if (c == 7) {
            text_id(0.0f, 0.1f, 1.0f, 0.7f, 0x33C, 0xFF, 0xBF, 0x00, al);  // DAT_80409634 / 3C
            text_id(0.0f, -0.1f, 1.0f, 0.7f, 0x33D, 0xFF, 0xBF, 0x00, al);  // DAT_80409638
          } else {
            const int id = c == 0xE ? 0x23D : c == 0xF ? 0x23E : c == 0x10 ? 0x23F : c == 9 ? 0x35 : 0x34E;
            text_id(0.0f, 0.0f, 1.0f, 0.7f, id, 0xFF, 0xBF, 0x00, al);  // (9: DAT_80409640)
          }
        }
      }
      break;
    case 0xB:
      if (t < 0.5f) choice_box(1.0f - (t + t), false);
      break;
    case 0xA:
      if (0.5f <= t) {
        choice_box(1.0f, true);
        const float pa[2] = {1.0f, 1.0f};
        const bool show[2] = {g_st.human[0] != 0, g_st.human[1] != 0};
        const int ta[2] = {0x2D6, 0x2D6}, none[2] = {-1, -1};
        prompts(pa, show, ta, none, none);  // 800D6C50(1, 1, human0, 0x2D6, -1, -1, human1, 0x2D6, -1, -1)
      } else {
        choice_box(sin_q(t + t), false);
      }
      break;
    default: break;
  }
  if (title != -1) {
    if (a < 0.0f) a = 0.0f;
    if (1.0f < a) a = 1.0f;
    text_id(0.0f, 0.5f, 1.0f, 0.5f, title, 0xFF, 0xFF, 0xFF, alpha128(a));  // DAT_804095C0 / BC (LAB_800DEAD0)
  }
  // The panels of the steps done (802E0C80) and the players' icons, fading out on 11 (a pause) and gone on 13.
  if (c == 0xC) return;
  float fade = 1.0f;
  if (c == 0xD) fade = 0.0f;
  else if (c == 0xB) fade = t < 1.0f ? 1.0f - t : 0.0f;
  if (0.0f < fade) {
    for (int i = 0; i < 0x11; ++i) {
      if (!g_shown[i]) continue;
      const float sv = sin_q(fade);
      const unsigned al = alpha128(fade);
      const float ps = pulse_scale();
      if (i == 3) {
        HudStudsTotal(w, (0.745f - 1.255f) * sv + 1.255f, HudStudsScale(), 1.0f, int(ProgressStuds()), true, g_phase);
      } else if (i == 1 || i == 2) {
        if (g_progress[2] == 0) text(0.6f, -0.5f + -0.1f, 1.1f, ps, "?", 0, 0xFF, 0xFF, 0xFF, al);
        else bricks_draw(0.6f, -0.5f, 1.1f, 0.15f * sv, 1.0f, 0.0f, g_progress[2]);
        if (g_progress[2] == StatusChapterCount()) {
          text(0.6f, -0.5f + -0.2f, 1.0f, 0.8f, "$", 0, 0xFF, 0, 0x7F, al);  // DAT_80409628 / 24
        } else {
          char buf[32];
          std::snprintf(buf, sizeof buf, "%i/%i", g_progress[2], StatusChapterCount());
          text(0.6f, -0.5f + -0.3f, 1.0f, 0.5f, buf, 0, 0xFF, 0, 0x7F, al);
        }
      } else if (i == 4) {
        const int found = progress(g_st.area)[4];
        if (found == 0) text(-0.6f, -0.5f + -0.1f, 1.1f, ps, "?", 0, 0xFF, 0xFF, 0xFF, al);
        else kits_draw(-0.6f, -0.5f, 1.1f, 0.15f * sv, 1.0f, 0.0f, found);
        if (found == g_st.kits_total) {
          text(-0.6f, -0.5f + -0.2f, 1.0f, 0.8f, "$", 0, 0xFF, 0, 0x7F, al);
        } else {
          char buf[32];
          std::snprintf(buf, sizeof buf, "%i/%i", found, int(g_st.kits_total));
          text(-0.6f, -0.5f + -0.3f, 1.0f, 0.5f, buf, 0, 0xFF, 0, 0x7F, al);
        }
      }
    }
  }
  if (g_started && g_phase == 0) {
    for (int i = 0; i < 2; ++i) {
      const float al = g_st.human[i] ? fade : fade * 0.25f;
      HudIcon(w, i == 0 ? -0.775f : 0.775f, icons_y, 0.0f, 0.16f, al, al, g_st.ptype[i], i == 0 ? 200 : 0xC9, true);  // DAT_804094DC
    }
  }
}

// 800DCB80: the minikit award's burst: each kept piece (802E0C94) becomes a part (80072410, template 801BB478: the
// piece's special at its matrix, flags 0x480, no gravity, a velocity of 0.25..0.5 up turned about z at random; the
// part lights 803FFBE0 from 801E1720: not ported) and five 1000-stud fly-to items (special 0xE4, value 1000 (801E166C /
// 70), kind 5, to a random player's studs x (DAT_80409518) at the top row, 0.75 -> 0.5 over 1 s, flags 0x112D) 0.1 s
// apart over all the pieces; the first one kicks the pads (800DF1AC's pattern: a pulse) and plays effect 0x39 there.
// Then 8013FB08 (the default lights).
void bricks_burst() {
  const LevelWorld* w = CurrentWorld();
  float delay = 0.0f;
  for (int i = 0; i < 10; ++i) {
    KitRecord& r = g_records[i];
    if (!r.shown) continue;
    float v[3] = {0.0f, float(float(int(GameRand())) * 1.5259022e-05f * 0.25f + 0.25f), 0.0f};  // DAT_801A5758 / 575C
    {  // 8000C934: about z by a random angle
      const std::uint32_t ang = GameRand();
      const float c = NuCos(ang), s = NuSin(ang);
      const float x0 = v[0];
      v[0] = x0 * c - v[1] * s;
      v[1] = x0 * s + v[1] * c;
    }
    PartDesc d;  // the template 801BB478
    d.mtx = r.m;
    d.vel = v;
    d.gravity = 0.0f;
    d.special = r.piece ? &r.piece->sp : nullptr;
    d.x28 = 0;
    d.flags = 0x480;
    d.fade = g_frame_dt;  // DAT_80408E9C
    PartAdd(d);
    for (int k = 0; k < 5; ++k) {
      HudFlyerNext& n = HudFlyerArgs();
      n.special = 0xE4;  // 801E1670 (s16)
      n.value = 1000;    // 801E166C
      n.delay = delay;   // DAT_8040B1D4
      int pl = int(GameRand());
      if (pl < 0) pl += 0x7FFF;
      n.player = pl >> 15;
      const float to[3] = {HudPlayerTargetX(n.player), 0.745f, 1.0f};  // DAT_804094D0, DAT_801A5748
      if (HudFlyer* f = HudFlyerAdd(0.75f, 0.5f, 1.0f, nullptr, r.m[3], to, 0, 0, 0, 0x112D)) f->x93 = 5;  // DAT_801A5760, 80409504, 80409A0C
      if (delay == 0.0f) {
        rumble(0.0f, 0.0f, 1);
        if (w) EffectAt(LevelEffects(*w), 0x39, r.m[3]);  // 800958F8(world +0x1B8, 0x39, pos)
      }
      delay += 0.1f;  // DAT_801A5764
    }
  }
  SceneViewDefaultLights();  // 8013FB08
  if (trace()) std::fprintf(stderr, "[status] bricks burst: %d flyers\n", int(delay / 0.1f + 0.5f));
}

}  // namespace

const char* GameTextButton(const char* name) { return button_text(name); }

void HudPrompts(float a0, float a1, bool show0, int ta0, int tb0, int tc0, bool show1, int ta1, int tb1, int tc1) {
  const int keep = g_phase;
  g_phase = 1;
  const float a[2] = {a0, a1};
  const bool show[2] = {show0, show1};
  const int ta[2] = {ta0, ta1}, tb[2] = {tb0, tb1}, tc[2] = {tc0, tc1};
  prompts(a, show, ta, tb, tc);
  g_phase = keep;
}

void StatusDraw(MenuRecord*) {  // 800B3754 -> 800DD1C8 (the text phase)
  if (const LevelWorld* w = CurrentWorld()) {
    g_phase = 1;
    draw(*w);
  }
}
void StatusDraw3D(const LevelWorld& w) {  // 800DD1C8's specials (the port's phase 0)
  static int calls = 0;
  if (trace() && calls++ == 0) std::fprintf(stderr, "[status] first specials pass\n");
  g_phase = 0;
  draw(w);
  g_phase = 1;
}
void StatusRumbleKick(float s, float b, int player, int pulse) {  // 800DF1AC (player -1: both)
  for (int i = 0; i < 2; ++i) {
    if (!g_st.human[i] || (player != -1 && i != player)) continue;
    Rumble& r = g_st.rumble[i];
    if (0.0f < s && (r.time <= 0.0f || r.strength * (r.time / r.dur) < s)) r.strength = r.dur = r.time = s;
    if (r.buzz < b) r.buzz = b;
    if (0 < pulse && ++pulse > int(r.pulses)) r.pulses = std::uint8_t(pulse);
  }
}

void StatusUpdate(MenuRecord*) {  // 800B3734 -> 800DA478
  if (g_attract != 0) {
    attract_update();
    return;
  }
  if (skip_step()) return;
  if (g_st.active != 0) {
    const int before = g_st.step;
    const int c = g_st.steps[g_st.step];
    switch (c) {
      case 1: case 2: step_jedi(c); break;
      case 3: step_studs(); break;
      case 4: step_kits(); break;
      case 5: step_chars(); break;
      case 6:
        if (g_st.sub == 0) start_sub(1.0f);
        else if (g_st.sub == 1 && timer()) next_step();
        break;
      case 7: case 8: case 0xE: case 0xF: case 0x10: step_panel(4.0f, nullptr, "StatusAward"); break;
      case 9: step_panel(5.0f, "VaderBreathe5sF", nullptr); break;
      case 0xA: step_choice(); break;
      case 0xB:
        if (timer()) {
          next_step();
          g_st.limit = 0.1f;
        }
        break;
      case 0xC: step_save(); break;
      case 0xD:
        if (g_st.sub == 0) start_sub(0.6f);
        else if (g_st.sub == 1 && timer()) exit_screen(g_st.choice);
        break;
      default: break;
    }
    if (trace() && g_st.step != before)
      std::fprintf(stderr, "[status] step %d done (studs total %u, bricks %d, kits shown %d)\n", c,
                   unsigned(ProgressStuds()), g_progress[2], g_kits_shown);
  }
  rumble_apply();  // 800D9AB0
  if (g_st.active == 0 && 5.0f <= g_mode_time) exit_screen(0);
}

bool EpisodeDone(int e) { return episode_done(e); }  // 800CC764

}  // namespace lsw
