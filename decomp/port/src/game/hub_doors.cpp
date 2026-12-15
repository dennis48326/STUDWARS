// See hub_doors.hpp.
#include "game/frame_end.hpp"
#include "game/hub_doors.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <string>

#include "game/apisave.hpp"
#include "game/character.hpp"
#include "game/gamemenu.hpp"
#include "game/gametext.hpp"
#include "game/gcmem.hpp"
#include "game/hud.hpp"
#include "game/level.hpp"
#include "game/level_doors.hpp"
#include "game/obstacles.hpp"
#include "lsw/port.hpp"
#include "nu2/nugscn.hpp"
#include "nu2/nuspecial.hpp"
#include "nu2/numath.hpp"

namespace lsw {
namespace {

constexpr int kAreas = 0x16;
int g_chapter_door[kAreas];  // area record +0x44 (by obstacle index, -1 none)
int g_control_door[kAreas];  // area record +0x48
int g_ep_door[3] = {-1, -1, -1};  // 803EAE44..4C ("ep1".."ep3")
NuSpecial g_lock_off[kAreas], g_lock_on[kAreas];  // area record +0x4C / +0x58: "<+0x34>_off" / "<+0x34>_on"
NuSpecial g_ep_lock[2][2];  // 803EAD24 / 30 / 3C / 48: lock_2_off, lock_2_on, lock_3_off, lock_3_on

int g_ep_sign = -1;        // DAT_8040A6B0
float g_ep_fade = 0.0f;    // DAT_8040A6B4
int g_area_sign = -1;      // DAT_8040B170
int g_area_sign2 = -1;     // DAT_8040B174 (800E2398's area)
float g_area_fade = 0.0f;  // DAT_8040A6B8
int g_ctrl_area = -1;      // DAT_8040B0A8
const NuSpline* g_kit_cam[kAreas];  // area record +0x64: the minikit camera spline (named by +0x28)
float g_ctrl_time = 0.0f;  // DAT_8040B178
float g_ctrl_fade = 0.0f;  // DAT_8040B17C

bool trace() {
  static const bool on = std::getenv("LSW_TRACE_HUB_DOORS") != nullptr;  // (not in the original)
  return on;
}

Obstacle* door(int idx) {
  std::vector<Obstacle>& v = Obstacles();
  return idx >= 0 && idx < int(v.size()) ? &v[std::size_t(idx)] : nullptr;
}
bool opening(int idx) {  // +0x18 bit 0x80
  const Obstacle* o = door(idx);
  return o && (o->flags & 0x80u);
}
void lock(int idx) {  // 80106CD8(door, 0) and +0x18 |= 8
  Obstacle* o = door(idx);
  if (!o) return;
  ObstacleClose(o, 0.0f);
  o->flags |= 8u;
}
void unlock(int idx) {
  if (Obstacle* o = door(idx)) o->flags &= ~8u;
}
// A fade toward 1 / 0 at 2 / s (DAT_80408E9C twice).
void fade_to(float& f, float target, float dt) {
  if (f <= target) {
    if (f < target) {
      f += dt + dt;
      if (target < f) f = target;
    }
  } else {
    f -= dt + dt;
    if (f < target) f = target;
  }
}
int name_index(std::uint32_t rec_field) {  // the record's name pointer -> 80108E6C
  const std::uint32_t p = gc::load<std::uint32_t>(rec_field);
  if (!p) return -1;
  return ObstacleIndex(reinterpret_cast<const char*>(gc::host(p, 1)));
}
std::uint8_t* progress(int a) { return &g_progress[0x110 + a * 8]; }  // 803E03A8 + area x 8
// DAT_8040B0FC (800B3D88): the areas of the three episodes without record +0x32 bit 4 (the gold bricks' total).
int brick_total() {
  int n = 0;
  for (int e = 0; e < 3; ++e)
    for (int i = 0; i < EpisodeAreaCount(e); ++i)
      if (!(gc::load<std::uint8_t>(0x801DC0A6u + std::uint32_t(EpisodeArea(e, i)) * 0x68u) & 4)) ++n;
  return n;
}

}  // namespace

void HubSignsReset() {  // 800CC6C4
  g_area_sign = -1;
  g_area_fade = 0.0f;  // (DAT_801A4EC0)
  g_ep_sign = -1;
  g_ep_fade = 0.0f;
}
int HubSignArea() { return g_area_sign2; }
const NuSpline* HubKitCamSpline(int area) { return 0 <= area && area < kAreas ? g_kit_cam[area] : nullptr; }
int HubControlArea() { return g_ctrl_area; }
void HubSetControlArea(int area) { g_ctrl_area = area; }
void HubControlLeave() { g_ctrl_area = -1, g_ctrl_time = 0.0f, g_ctrl_fade = 0.0f; }
void HubSetSignArea(int area) { g_area_sign2 = area; }

void HubDoorsStart(const LevelWorld& w) {  // 800C7DB4's part
  for (int a = 0; a < kAreas; ++a) {
    const std::uint32_t r = 0x801DC074u + std::uint32_t(a) * 0x68u;
    g_chapter_door[a] = g_control_door[a] = -1;
    if (gc::load<std::uint32_t>(r + 0x20)) {
      g_chapter_door[a] = name_index(r + 0x20);
      g_control_door[a] = name_index(r + 0x24);
    }
    // +0x34 names the area's lock specials (lock_1_1..lock_4): "_off" (801A3000) / "_on" (801A3008), each record
    // cleared first (80155D54).
    g_lock_off[a] = NuSpecial{};
    g_lock_on[a] = NuSpecial{};
    if (const std::uint32_t p = gc::load<std::uint32_t>(r + 0x34)) {
      const std::string base = reinterpret_cast<const char*>(gc::host(p, 1));
      NuSpecialFind(w.scene.get(), &g_lock_off[a], (base + "_off").c_str(), 1);
      NuSpecialFind(w.scene.get(), &g_lock_on[a], (base + "_on").c_str(), 1);
    }
    // +0x28 names the area's minikit camera spline (800138D4 into +0x64; camera mode 12 looks along it).
    const std::uint32_t cam = gc::load<std::uint32_t>(r + 0x28);
    g_kit_cam[a] = cam ? NuSplineFind(w.scene.get(), reinterpret_cast<const char*>(gc::host(cam, 1))) : nullptr;
  }
  g_ep_door[0] = ObstacleIndex("ep1");
  g_ep_door[1] = ObstacleIndex("ep2");
  g_ep_door[2] = ObstacleIndex("ep3");
  NuSpecialFind(w.scene.get(), &g_ep_lock[0][0], "lock_2_off", 1);
  NuSpecialFind(w.scene.get(), &g_ep_lock[0][1], "lock_2_on", 1);
  NuSpecialFind(w.scene.get(), &g_ep_lock[1][0], "lock_3_off", 1);
  NuSpecialFind(w.scene.get(), &g_ep_lock[1][1], "lock_3_on", 1);
  HubSignsReset();  // 800CC6C4
  // Test hook (not in the original): LSW_GOLD_BRICKS=<n> sets the gold bricks (803E029A) at the hub's start.
  if (const char* e = std::getenv("LSW_GOLD_BRICKS")) g_progress[2] = std::uint8_t(std::atoi(e));
  // LSW_AREA_KITS="<area>:<n>[:x]" (not in the original): that area's minikits (803E03AC + area x 8); ":x" also
  // the byte +3 (803E03AB).
  if (const char* e = std::getenv("LSW_AREA_KITS")) {
    int a = -1, n = 0;
    char x = 0;
    if (std::sscanf(e, "%d:%d:%c", &a, &n, &x) >= 2 && 0 <= a && a < kAreas) {
      progress(a)[4] = std::uint8_t(n);
      if (x == 'x') progress(a)[3] = 1;
    }
  }
  g_ctrl_area = -1, g_ctrl_time = 0.0f, g_ctrl_fade = 0.0f;  // (.sbss; the 2D callback's else branch)
  if (trace()) {
    int n = 0;
    for (int a = 0; a < kAreas; ++a) n += (g_chapter_door[a] >= 0) + (g_control_door[a] >= 0);
    std::fprintf(stderr, "[hub doors] %d area doors, episode doors %d %d %d\n", n, g_ep_door[0], g_ep_door[1],
                 g_ep_door[2]);
    auto show = [](const char* what, int k, int idx) {
      if (const Obstacle* o = door(idx))
        std::fprintf(stderr, "[hub doors]   %s %d: %s at (%.2f %.2f %.2f) r %.2f range %.2f\n", what, k, o->name, o->c[0],
                     o->c[1], o->c[2], o->r, o->range);
    };
    for (int k = 0; k < 3; ++k) show("episode", k, g_ep_door[k]);
    for (int a = 0; a < kAreas; ++a) show("chapter", a, g_chapter_door[a]), show("control", a, g_control_door[a]);
  }
}

// 800E1F88 (from Map_E's start, after the shop): every door is reset and held (801088F4: +0x18 = (+0x18 & ~0x10A0) |
// 0x2008), unless already in the state it should be in, then left locked (80108710: |= 8) or unlocked (801087C4:
// &= ~8). An episode door opens with one of its areas open (800CC6FC); episodes 2 and 3 show lock_N_off when open and
// lock_N_on when not. A chapter door opens with its area open (803E03A8 + area x 8), its lock specials likewise; a
// control-room door with the area's minikits (803E03AC; area 0x14 the gold bricks 803E029A).
void HubLocksStart(const LevelWorld&) {
  auto set = [](int idx, bool open) {
    Obstacle* o = door(idx);
    if (!o) return;
    const bool locked = (o->flags & 8u) != 0;
    if (open == locked) {
      ObstacleHoldRecord(o);  // 801088F4(o, 0)
      if (open) o->flags &= ~8u;  // 801087C4(0, o)
      else o->flags |= 8u;        // 80108710(0, o)
    }
  };
  auto show = [](NuSpecial& sp, int vis) {
    if (NuSpecialExists(&sp)) NuSpecialSetVisible(sp, vis);  // 800130F4 / 80013200
  };
  for (int e = 0; e < 3; ++e) {
    bool open = false;
    if (door(g_ep_door[e])) {
      open = EpisodeOpenAreas(e) > 0;
      set(g_ep_door[e], open);
    }
    if (0 < e) {
      show(g_ep_lock[e - 1][0], open);
      show(g_ep_lock[e - 1][1], !open);
    }
  }
  for (int a = 0; a < kAreas; ++a) {
    if (!door(g_chapter_door[a])) continue;
    const bool open = progress(a)[0] != 0;
    set(g_chapter_door[a], open);
    show(g_lock_off[a], open);
    show(g_lock_on[a], !open);
  }
  for (int a = 0; a < kAreas; ++a) {
    if (!door(g_control_door[a])) continue;
    set(g_control_door[a], (a == 0x14 ? g_progress[2] : progress(a)[4]) != 0);
  }
  if (trace()) {
    std::fprintf(stderr, "[hub doors] 800E1F88: episode doors locked %d %d %d;", door(g_ep_door[0]) ? int(door(g_ep_door[0])->flags & 8) : -1,
                 door(g_ep_door[1]) ? int(door(g_ep_door[1])->flags & 8) : -1, door(g_ep_door[2]) ? int(door(g_ep_door[2])->flags & 8) : -1);
    int lk = 0, ul = 0, sp = 0;
    for (int a = 0; a < kAreas; ++a) {
      for (int idx : {g_chapter_door[a], g_control_door[a]})
        if (const Obstacle* o = door(idx)) ((o->flags & 8) ? lk : ul)++;
      sp += NuSpecialExists(&g_lock_off[a]) + NuSpecialExists(&g_lock_on[a]);
    }
    std::fprintf(stderr, " area doors %d locked / %d open; %d area lock specials found\n", lk, ul, sp);
  }
}

void HubDoorsUpdate(float dt) {
  const bool fading = WipeValue() != -0.1f;  // DAT_80408F00 != -0.1 (DAT_801A3090): a screen wipe
  const int menu = MenuCurrent();  // 800B2ED4
  // The episode doors: one opening (or a chapter sign up) closes and locks the others; else those of an episode
  // with an open area (800CC6FC) are unlocked.
  bool ep_busy = false;
  const bool area_sign_up = g_area_sign != -1 && 0.0f < g_area_fade;
  int i = 3;
  if (!area_sign_up) {
    for (int k = 0; k < 3; ++k)
      if (door(g_ep_door[k]) && opening(g_ep_door[k])) {
        i = k;
        break;
      }
  }
  if (i < 3 || area_sign_up) {
    for (int k = 0; k < 3; ++k)
      if (k != i && door(g_ep_door[k])) lock(g_ep_door[k]);
    if (i < 3) ep_busy = true;
  } else {
    for (int k = 0; k < 3; ++k)
      if (door(g_ep_door[k]) && EpisodeOpenAreas(k) > 0) unlock(g_ep_door[k]);
  }
  if (g_ep_sign != -1 && 0.0f < g_ep_fade) ep_busy = true;
  if (!fading) {
    // The first door opening; a missing door also stops the search there (the original's loop).
    int at = -1;
    for (int k = 0; k < 3; ++k) {
      at = k;
      if (!door(g_ep_door[k]) || opening(g_ep_door[k])) break;
      at = -1;
    }
    if (g_ep_fade == 0.0f) {
      if (trace() && at != g_ep_sign) std::fprintf(stderr, "[hub doors] episode sign: %d\n", at);
      g_ep_sign = at;
    }
    fade_to(g_ep_fade, (g_ep_sign != -1 && g_ep_sign == at) ? 1.0f : 0.0f, dt);
  } else {
    g_ep_sign = -1;
    g_ep_fade = 0.0f;
  }
  // The chapter doors (+0x44): likewise; an episode door or sign locks them all. Open areas' doors are unlocked.
  i = kAreas;
  if (!ep_busy) {
    for (int a = 0; a < kAreas; ++a)
      if (door(g_chapter_door[a]) && opening(g_chapter_door[a])) {
        i = a;
        break;
      }
  }
  if (i < kAreas || ep_busy) {
    for (int a = 0; a < kAreas; ++a)
      if (a != i && door(g_chapter_door[a])) lock(g_chapter_door[a]);
  } else {
    for (int a = 0; a < kAreas; ++a)
      if (door(g_chapter_door[a]) && progress(a)[0]) unlock(g_chapter_door[a]);
  }
  if (!fading && menu == -1) {
    int at = -1;
    for (int a = 0; a < kAreas; ++a)
      if (door(g_chapter_door[a]) && opening(g_chapter_door[a])) {
        at = a;
        break;
      }
    if (g_area_fade == 0.0f) {
      if (trace() && at != g_area_sign) std::fprintf(stderr, "[hub doors] chapter sign: area %d\n", at);
      g_area_sign = g_area_sign2 = at;
    }
    fade_to(g_area_fade, (g_area_sign != -1 && g_area_sign == at) ? 1.0f : 0.0f, dt);
  } else {
    HubSignsReset();  // 800CC6C4
  }
  // The control-room doors (+0x48): one opening locks the others; else those of areas with minikits (area 0x14: the
  // gold bricks, 803E029A) are unlocked.
  i = kAreas;
  for (int a = 0; a < kAreas; ++a)
    if (door(g_control_door[a]) && opening(g_control_door[a])) {
      i = a;
      break;
    }
  if (i < kAreas) {
    for (int a = 0; a < kAreas; ++a)
      if (a != i && door(g_control_door[a])) lock(g_control_door[a]);
  } else {
    for (int a = 0; a < kAreas; ++a)
      if (door(g_control_door[a]) && (a == 0x14 ? g_progress[2] : progress(a)[4]) != 0) unlock(g_control_door[a]);
  }
  if (fading) {
    g_ctrl_area = -1, g_ctrl_time = 0.0f, g_ctrl_fade = 0.0f;
    return;
  }
  int at = -1;
  for (int a = 0; a < kAreas; ++a)
    if (door(g_control_door[a]) && opening(g_control_door[a])) {
      at = a;
      break;
    }
  if (g_ctrl_fade == 0.0f) {
    const bool changed = g_ctrl_area != at;
    g_ctrl_area = at;
    if (changed) g_ctrl_time = 0.0f;
  }
  float target = 0.0f;
  if (g_ctrl_area != -1 && g_ctrl_area == at) {
    g_ctrl_time += dt;
    target = 1.0f;
  }
  if (menu == 0x17) target = 0.0f;
  fade_to(g_ctrl_fade, target, dt);
  if (2.0f <= g_ctrl_time) {  // DAT_80409374
    MenuPlayerIcons();  // 800E2770
    MenuSet(0x17, -1);  // 80075D00(0x17, -1, -1): the control room's menu (ControlMenuUpdate / Draw)
  }
}

void HubDoorsDraw(const LevelWorld& w, int phase) {  // 800C88E0's parts
  const bool text = phase == 1;
  // An episode door's sign: the episode record's two texts (801DC9C4 + e x 0x10: +0 / +2), scales 0.5 / 0.6 at
  // y -0.595 / -0.745, colour 255 / 191 / 0, alpha fade x 128.
  if (g_ep_sign != -1 && 0.0f < g_ep_fade && text) {
    const std::uint32_t r = 0x801DC9C4u + std::uint32_t(g_ep_sign) * 0x10u;
    const unsigned a = unsigned(int(g_ep_fade * 128.0f)) & 0xFFu;
    GameTextDraw(0.0f, -0.595f, 1.0f, 0.5f, 0.5f, GameText(gc::load<std::int16_t>(r)), 0, 0xFF, 0xBF, 0, a);
    GameTextDraw(0.0f, -0.745f, 1.0f, 0.6f, 0.6f, GameText(gc::load<std::int16_t>(r + 2)), 0, 0xFF, 0xBF, 0, a);
  }
  // A chapter door's sign: 800E2398(fade, DAT_8040B174).
  if (g_area_sign != -1 && 0.0f < g_area_fade) {
    if (text) AreaInfoText(g_area_fade, g_area_sign2);
    else AreaInfo3D(w, g_area_fade, g_area_sign2);
  }
  if (g_ctrl_area == -1 || g_ctrl_fade <= 0.0f) return;
  const unsigned a = unsigned(int(g_ctrl_fade * 128.0f));
  if (g_ctrl_area == 0x14) {
    // The bonus door: the gold bricks (803E029A) out of DAT_8040B0FC: "%i/%i" (colour 255 / 0 / 127) and a turning
    // brick bar (800D7274); all of them: text 0xC2 and "(" text 0x23C ")".
    const int have = g_progress[2], total = brick_total();
    if (have < total) {
      if (have != 0) {
        char buf[0x40];
        std::snprintf(buf, sizeof buf, "%i/%i", have, total);  // (801A309C)
        if (text) GameTextDraw(0.0f, -0.595f, 1.0f, 0.6f, 0.6f, buf, 0, 0xFF, 0, 0x7F, a & 0xFFu);
        else HudJediBar(w, 0.0f, -0.745f, NuSin(std::uint32_t(int(g_ctrl_fade * 16384.0f))), 1.25f, 100, 100);
      }
    } else if (text) {
      GameTextDrawLines(0.0f, -0.595f, 1.0f, 0.6f, 0.6f, 1.7f, GameText(0xC2), 0, 0xFF, 0xBF, 0, 1, a);
      char buf[0x100];
      std::snprintf(buf, sizeof buf, "(%s)", GameText(0x23C));  // (801A3094)
      GameTextDrawLines(0.0f, -0.745f, 1.0f, 0.5f, 0.5f, 1.7f, buf, 0, 0xFF, 0xBF, 0, 1, a);
    }
    return;
  }
  // 800E25A0(fade, area): with progress +3 the area's +0x2E text (scale 0.6) and "(" name ")" (0.5); else with
  // minikits (+4) the minikit model and count (800E2220) and the name (0.6).
  const int ar = g_ctrl_area;
  const std::uint32_t r = 0x801DC074u + std::uint32_t(ar) * 0x68u;
  const char* line2 = nullptr;
  float sc = 0.0f;
  char buf[0x88];
  if (progress(ar)[3]) {
    sc = 0.5f;
    const int t = gc::load<std::int16_t>(r + 0x2E);
    if (t != -1 && text) GameTextDrawLines(0.0f, -0.595f, 1.0f, 0.6f, 0.6f, 1.7f, GameText(t), 0, 0xFF, 0xBF, 0, 1, a);
    std::snprintf(buf, sizeof buf, "(%s)", GameText(gc::load<std::int16_t>(r + 0x2C)));  // (801A5A04)
    line2 = buf;
  } else if (progress(ar)[4]) {
    sc = 0.6f;
    const int total = gc::load<std::int8_t>(0x801DC0A7u + std::uint32_t(ar) * 0x68u);  // record +0x33
    if (text) HudKitsCountText(0.0f, g_ctrl_fade, progress(ar)[4], total);  // 800E2220(0 (DAT_801A5A10), fade, ..)
    else HudKitsCountModel(w, 0.0f, g_ctrl_fade);
    line2 = GameText(gc::load<std::int16_t>(r + 0x2C));
  }
  if (0.0f < sc && line2 && text) GameTextDrawLines(0.0f, -0.745f, 1.0f, sc, sc, 1.7f, line2, 0, 0xFF, 0xBF, 0, 1, a);
}

}  // namespace lsw
