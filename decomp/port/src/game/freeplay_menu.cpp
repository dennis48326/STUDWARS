// The free-play character select (menu 0x19). See freeplay_menu.hpp.
#include "game/frame_end.hpp"
#include "game/freeplay_menu.hpp"
#include "game/sfx.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include "game/character.hpp"
#include "game/force.hpp"
#include "game/gamemenu.hpp"
#include "game/gamepad.hpp"
#include "game/gametext.hpp"
#include "game/gcmem.hpp"
#include "game/hud.hpp"
#include "game/level.hpp"
#include "game/level_doors.hpp"
#include "game/main.hpp"
#include "game/status.hpp"
#include "lsw/port.hpp"
#include "nu2/numath.hpp"
#include "nu2/nupad.hpp"

namespace lsw {

namespace {

// DAT_8040A6E8: 0 the grid slides in, 1 choosing, 2 back, 3 the team gathers, 4 the team leaves.
int g_state = 0;
float g_t = 0.0f, g_end = 0.0f;  // DAT_8040A6EC / F0
int g_extra_n = 0;               // DAT_8040A6F4: the team's other characters (802E0FE4)
std::uint8_t g_extra[0x20] = {}; // 802E0FE4 (types; the original keeps the {type, 1} pairs)
int g_cur[2] = {};               // DAT_8040A6F8 / FC: each player's grid index (801D53C8 record)
int g_pick[2] = {};              // DAT_8040A700 / 704: 0 choosing, 1 picked, 2 confirmed
float g_anim[2] = {};            // DAT_8040A708 / 70C: the pick / unpick animation (0.75 s, counting down)
float g_name_a[2] = {};          // DAT_8040A710 / 714: the name's fade-in
// The cursor icons' wobble: angles DAT_8040966C..72 (s16), speeds 802E1064 (int), timers 801DCFF0 (float).
std::int16_t g_ang[4] = {};
int g_spd[4] = {};
float g_wob_t[4] = {};

constexpr float kAnim = 0.75f;  // DAT_80409668
constexpr int kCols = 14;       // DAT_80409070

bool trace() {
  static const bool t = std::getenv("LSW_TRACE_DOORS") != nullptr;
  return t;
}

void sound(const char* name) {  // 8006DCD4(name, 0)
  if (trace()) std::fprintf(stderr, "[freeplay] sound %s\n", name);
  SfxPlayName(name, nullptr);
}

int hub_count() {  // DAT_8040B050: the records of 801D53C8
  int n = 0;
  while (kHubChars[n] != 0xFF) ++n;
  return n;
}
int hub_index(int t) {  // 800AC340
  for (int i = 0; kHubChars[i] != 0xFF; ++i)
    if (kHubChars[i] == t) return i;
  return -1;
}
int area_of(int level) { return level < 0 ? -1 : Level(level).area(); }
float ease(float r) { return 1.0f - (NuCos(std::uint32_t(int(r * 32768.0f))) + 1.0f) * 0.5f; }  // 1 - (cos + 1) x 0.5

// 800DFAB0(a, b): the team (800BA87C with the area of DAT_8040B1B0), then its unlocked characters after the two
// players (DAT_8040B148 + DAT_8040B144 of them) into 802E0FE4; with more than 3, 64 random swaps among those from the
// third on.
void make_team(int a, int b) {
  CharFreePlayList(a, b, area_of(LevelDoorHubLevel()), -1);
  g_extra_n = 0;
  const int n = g_free_area + g_free_extra;
  for (int i = 0; i < n; ++i) {
    const int t = g_free_list[(i + 2) * 2];
    if (CharUnlocked(t)) g_extra[g_extra_n++] = std::uint8_t(t);
  }
  if (3 < g_extra_n) {
    for (int k = 0; k < 0x40; ++k) {
      int i = int(GameRand()) / (0xFFFF / (g_extra_n - 2) + 1);
      int j = i + int(GameRand()) / (0xFFFF / (g_extra_n - 3) + 1);
      i += 2;
      j = j % (g_extra_n - 2) + 2;
      const std::uint8_t sw = g_extra[i];
      g_extra[i] = g_extra[j];
      g_extra[j] = sw;
    }
  }
}

// 800CC830(level): from the level's place in its area (entry +0x45) on, the first area level (not the last) without
// flag 0x1000; else the level itself.
// (+0x45 and the area's +0x3A are written at boot by 800B3D88: the port's SetLevelArea / area lists.)
int first_playable(int level) {
  const int a = area_of(level);
  if (a == -1) return level;
  int i = std::int8_t(Level(level).raw[0x45]);
  const std::int16_t* list = AreaLevels(a);
  int count = 0;
  while (list && list[count] != -1) ++count;
  for (; i < count - 1; ++i)
    if (!(Level(list[i]).flags() & 0x1000)) return list[i];
  return level;
}

// The players' moves on the grid (state 1, pick state 0): up / down by a row (wrapping over the rows, past the last
// record back a row), left / right within the row (wrapping; left past the end to the last record, right past it to
// the row's start); never onto the other player's character. The player's type (DAT_8040B0D8) follows the cursor.
void move(int i, int dir) {
  std::int16_t* type = MenuPlayerTypes();
  const int n = hub_count();
  const int rows = n / kCols + 1;
  do {
    int c = g_cur[i];
    if (dir == 1) {  // up
      c -= kCols;
      if (c < 0) {
        c += rows * kCols;
        if (n <= c) c -= kCols;
      }
    } else if (dir == 2) {  // down
      c += kCols;
      if (n <= c) {
        if (c < rows * kCols) c += kCols;
        c -= rows * kCols;
      }
    } else if (dir == 4) {  // left
      const int base = c / kCols * kCols;
      int col = c - base - 1;
      if (col < 0) col += kCols;
      c = base + col;
      while (n <= c) --c;
    } else {  // right
      const int base = c / kCols * kCols;
      int col = c - base + 1;
      if (kCols <= col) col -= kCols;
      c = base + col;
      if (n <= c) c = base;
    }
    g_cur[i] = c;
    type[i] = kHubChars[c];
  } while (type[i] == type[(i + 1) & 1]);
}

std::uint32_t pad_pressed(int i) {  // the Nu pad's +0x64 (pressed this frame)
  const GamePad& g = GamePadRecord(i);
  return g.pad ? g.pad->pressed : 0u;
}

// State 1, each joined player: the cursor icon's place / size / alpha and its name's alpha (800E0790's first loop).
struct Cursor {
  bool shown = false;
  int type = -1;
  float x = 0, y = 0, scale = 0, alpha = 0, name_a = 0, name_x = 0;
  int back = 0xC9;
};
Cursor cursor(int i) {
  Cursor c;
  const bool* joined = MenuPlayersJoined();
  if (!joined[i]) return c;
  c.shown = true;
  c.type = MenuPlayerTypes()[i];
  if (!CharUnlocked(c.type)) c.type = -1;
  float a = 1.0f;  // (joined: DAT_801A593C)
  if (g_anim[i] <= 0.0f) a *= g_name_a[i];
  float cx, corner;
  if (i == 0) c.back = 0xC9, cx = -0.4f, corner = -0.775f;  // DAT_80409678, DAT_804094DC
  else c.back = 200, cx = 0.4f, corner = 0.775f;
  if (!joined[(i + 1) & 1]) cx = 0.0f;
  float k = 0.0f, name = 0.0f, icon_a = 0.0f;
  if (g_anim[i] <= 0.0f) {
    if (g_pick[i] == 0) name = 1.0f, icon_a = a;
  } else {
    name = g_anim[i] / kAnim;
    if (g_pick[i] == 0) name = 1.0f - name;
    k = 1.0f - (NuCos(std::uint32_t(int((1.0f - name) * 32768.0f))) + 1.0f) * 0.5f;  // DAT_801A5948 / 5938
    icon_a = a;
  }
  c.x = (corner - cx) * k + cx;
  c.y = (0.745f - 0.35f) * k + 0.35f;      // DAT_804094D0, DAT_8040967C
  c.scale = (0.16f - 0.35f) * k + 0.35f;   // DAT_804094D8, DAT_80409680
  c.alpha = icon_a;
  c.name_a = name;
  c.name_x = cx;
  return c;
}

// 800E0518(alpha, scale, live): the two players' cursor icons on the grid (player 2 first): at their grid slot, or
// (live, joined) wobbling 0.01 by their angles, growing in / out with the pick animation, a little in front.
void cursors_on_grid(const LevelWorld& w, float alpha, float scale, bool live) {
  if (!(0.0f < alpha && -0.0f <= scale)) return;
  const std::int16_t* type = MenuPlayerTypes();
  const bool* joined = MenuPlayersJoined();
  float z = 0.0f;
  for (int i = 1; i >= 0; --i) {
    const int idx = hub_index(type[i]);
    if (idx == -1) continue;
    float gx, gy;
    HudGridPlace(idx, gx, gy);
    const int t = CharUnlocked(type[i]) ? type[i] : -1;
    const int back = i == 0 ? 0xC9 : 200;
    if (!live || !joined[i]) {
      HudIcon(w, gx, gy, 0.0f, 0.16f * 0.675f * scale, alpha, alpha, t, back, true);  // DAT_804094D8 x DAT_8040906C
      continue;
    }
    z -= 0.0025f;  // DAT_801A5920
    float size = 0.16f;  // DAT_8040968C
    if (g_anim[i] <= 0.0f) {
      if (g_pick[i] != 0) size = 0.0f;
    } else {
      float r = g_anim[i] / kAnim;
      if (g_pick[i] == 0) r = 1.0f - r;
      size *= 1.0f - (NuCos(std::uint32_t(int(r * 32768.0f))) + 1.0f) * 0.5f;
    }
    if (0.0f < size * scale) {
      const float ox = NuSin(std::uint16_t(g_ang[i * 2])) * 0.01f, oy = NuSin(std::uint16_t(g_ang[i * 2 + 1])) * 0.01f;
      HudIcon(w, gx + ox, gy + oy, z, size * scale, alpha, alpha, t, back, true);
    }
  }
}

// The list the grid leaves out (802E0F64): the two players, then (states 2-4) the team's others.
void grid_list(std::uint8_t* out, bool team) {
  const std::int16_t* type = MenuPlayerTypes();
  int n = 0;
  out[n * 2] = std::uint8_t(type[0]), out[n * 2 + 1] = 0, ++n;
  out[n * 2] = std::uint8_t(type[1]), out[n * 2 + 1] = 0, ++n;
  if (team)
    for (int k = 0; k < g_extra_n; ++k) out[n * 2] = g_extra[k], out[n * 2 + 1] = 0, ++n;
  out[n * 2] = 0xFF;
}

// State 2's fade: 1 - t / (end - 0.1) (DAT_801A5944), 0 past it; else 1.
float back_fade() {
  if (g_state != 2) return 1.0f;
  return g_t < g_end - 0.1f ? 1.0f - g_t / (g_end - 0.1f) : 0.0f;
}

}  // namespace

void FreePlayMenuSetup() {  // 800E283C
  make_team(-1, -1);
  g_t = 0.0f;       // DAT_801A5A1C
  g_pick[1] = 0;
  g_end = 1.0f;     // DAT_801A5A20
  g_pick[0] = 0;
  g_state = 0;
  if (trace()) std::fprintf(stderr, "[freeplay] set up: %d others\n", g_extra_n);
}

void FreePlayMenuUpdate(MenuRecord*) {  // 800DFC04
  const float dt = g_frame_dt;  // DAT_80408E9C
  for (float& a : g_anim)
    if (0.0f < a) a -= dt;
  for (int k = 0; k < 4; ++k) {
    g_wob_t[k] -= dt;
    if (g_wob_t[k] <= 0.0f) {
      g_spd[k] = int(float(GameRand()) * (1.0f / 65535.0f) * 262144.0f - 131072.0f);  // DAT_801A5900 / 04 / 08
      g_wob_t[k] = float(GameRand()) * (1.0f / 65535.0f) * 2.0f + 1.0f;
    }
    g_ang[k] = std::int16_t(int(float(g_spd[k]) * dt + float(std::uint16_t(g_ang[k]))));
  }
  std::int16_t* type = MenuPlayerTypes();
  const bool* joined = MenuPlayersJoined();
  if (g_state == 2) {
    g_t += dt;
    if (g_end <= g_t) LevelDoorReturn();
  } else if (g_state == 0) {
    g_t += dt;
    if (g_end <= g_t) {
      g_state = 1;
      g_end = 0.0f, g_t = 0.0f;
      for (int i = 0; i < 2; ++i) g_cur[i] = hub_index(type[i]), g_pick[i] = 0;
    }
  } else if (g_state == 1) {
    bool back = false;
    int confirmed = 0, in = 0;
    for (int i = 0; i < 2; ++i) {
      const int o = (i + 1) & 1;
      if (!joined[i]) continue;
      const std::uint32_t pressed = pad_pressed(i);
      if (pressed & 0x20) {
        if (g_pick[i] == 0) {
          if (g_anim[i] <= 0.0f) {
            if (CharUnlocked(kHubChars[g_cur[i]])) {
              g_pick[i] = 1;
              g_anim[i] = kAnim;
              sound("MenuSelect");
            } else {
              sound("MenuNoEntry");
            }
          }
        } else if (g_pick[i] == 1 && g_anim[i] <= 0.0f) {
          g_pick[i] = 2;
          sound("MenuSelect");
        }
      } else if (pressed & 0x10) {
        if (g_pick[i] == 1) {
          if (g_anim[i] <= 0.0f) {
            g_name_a[i] = 0.0f;
            g_pick[i] = 0;
            g_anim[i] = kAnim;
            sound("MenuBack");
          }
        } else if (g_pick[i] == 0) {
          if (g_anim[i] <= 0.0f) back = true;
        } else if (g_pick[i] == 2 && joined[o] && g_pick[o] < 2) {
          g_pick[i] = 1;
          sound("MenuBack");
        }
      } else if (g_pick[i] == 0) {
        const GamePad& p = GamePadRecord(i);
        const std::uint32_t d = p.dirs_new, b = p.pressed;
        const int was = g_cur[i];
        if ((d | b) & 1) move(i, 1);
        else if ((d | b) & 2) move(i, 2);
        else if ((d | b) & 4) move(i, 4);
        else if ((d | b) & 8) move(i, 8);
        if (g_cur[i] != was) {
          sound("MenuMove");
          g_name_a[i] = 0.0f;
        }
      }
      ++in;
      if (g_pick[i] == 2) ++confirmed;
    }
    if (confirmed == in) {
      make_team(type[0], type[1]);  // 800DFAB0(DAT_8040B0D8, DAT_8040B0DA)
      g_state = 3;
      g_t = 0.0f, g_end = 1.0f;
      if (trace()) {
        std::fprintf(stderr, "[freeplay] team:");
        for (int k = 0; g_free_list[k * 2] != 0xFF; ++k) std::fprintf(stderr, " 0x%02X", g_free_list[k * 2]);
        std::fprintf(stderr, " (players 0x%02X 0x%02X)\n", g_area15_players[0], g_area15_players[1]);
      }
    } else if (back) {
      g_state = 2;
      g_t = 0.0f, g_end = 0.6f;  // DAT_801A5910
      g_extra_n = 0;
      sound("MenuBack");
    }
  } else if (g_state == 3) {
    g_t += dt;
    if (g_end <= g_t) g_state = 4, g_t = 0.0f, g_end = 1.5f;  // DAT_801A5914
  } else if (g_state == 4) {
    g_t += dt;
    if (g_end <= g_t && GameNextLevel() == -1) {
      // DAT_80409018 = 1, DAT_804091FC = 1, DAT_804093FC / 80408ED4 = 1: not ported.
      WipeSkipDraw();     // DAT_80408F1C = 1
      WipeSet(1.0f);      // DAT_80408F00 = DAT_801A590C (1: covered, so no wipe starts)
      WipeSnapSet(true);  // DAT_80408F18 = 1
      GameSetFreePlay(true);  // DAT_804091F8 = 1
      const int lvl = first_playable(LevelDoorHubLevel());  // 800CC830(DAT_8040B1B0)
      GameSetNextLevel(lvl);
      if (trace()) std::fprintf(stderr, "[freeplay] free play: level %d\n", lvl);
    }
  }
  // The names fade in (2 x dt) while choosing, else 0.
  for (int i = 0; i < 2; ++i) {
    if (g_state == 1) {
      g_name_a[i] += 2.0f * dt;
      if (1.0f < g_name_a[i]) g_name_a[i] = 1.0f;
    } else {
      g_name_a[i] = 0.0f;
    }
  }
}

// 800E0790's 2D part: 800E2398 fading out over the first half of state 0, the names (8007B298 at (cx, 0.125), scale
// 0.45, width 0.75, 2 lines, colour 255 / 191 / 0) and the prompts in state 1: choosing (0x2D6, 0x2C5), picked after
// the animation (0x2CD, 0x2D1), confirmed with the other still choosing (0x2D8).
void FreePlayMenuDraw(MenuRecord*) {
  if (!(WipeValue() <= -0.1f)) return;  // (DAT_80408F00 <= DAT_801A5934: no wipe)
  if (g_state == 0) {
    float f = g_t / (g_end * 0.5f);
    if (1.0f < f) f = 1.0f;
    if (0.0f < 1.0f - f) ChapterAreaInfoText(1.0f - f);
  }
  if (g_state != 1) return;
  for (int i = 0; i < 2; ++i) {
    const Cursor c = cursor(i);
    if (!c.shown || c.type == -1 || !(0.0f < c.name_a)) continue;
    const char* name = GameText(gc::load<std::int32_t>(0x801D2DD0u + std::uint32_t(c.type) * 0x48u));
    const unsigned a = unsigned(int(c.alpha * 128.0f * c.name_a));
    if (name) GameTextDrawLines(c.name_x, 0.125f, 1.0f, 0.45f, 0.45f, 0.75f, name, 1, 0xFF, 0xBF, 0, 2, a);
  }
  int ta[2] = {-1, -1}, tc[2] = {-1, -1};
  for (int i = 0; i < 2; ++i) {
    const int o = (i + 1) & 1;
    if (g_pick[i] == 1) {
      if (g_anim[i] <= 0.0f) ta[i] = 0x2CD, tc[i] = 0x2D1;
    } else if (g_pick[i] == 0) {
      if (g_anim[i] <= 0.0f) ta[i] = 0x2D6, tc[i] = 0x2C5;
    } else if (g_pick[i] == 2 && MenuPlayersJoined()[o] && g_pick[o] < 2) {
      tc[i] = 0x2D8;
    }
  }
  const bool* joined = MenuPlayersJoined();
  HudPrompts(1.0f, 1.0f, joined[0], ta[0], -1, tc[0], joined[1], ta[1], -1, tc[1]);
}

// 800E0790's 3D part.
void FreePlayMenuDraw3D(const LevelWorld& w) {
  const std::int16_t* type = MenuPlayerTypes();
  const bool* joined = MenuPlayersJoined();
  if (g_state == 0) {
    float f = g_t / (g_end * 0.5f);
    if (1.0f < f) f = 1.0f;
    if (0.0f < 1.0f - f) ChapterAreaInfo3D(w, 1.0f - f);
  }
  if (g_state != 3 && g_state != 4) {
    // The corner icons: the team's first two (803E82B4 / B6), the players' picks once picked; growing in / out.
    const float s = back_fade();
    for (int i = 0; i < 2; ++i) {
      int t = g_free_list[i * 2];
      float a = joined[i] ? s : 0.25f * s;  // DAT_804094A8
      if (g_anim[i] <= 0.0f) {
        if (g_pick[i] != 0) t = type[i];
      } else {
        float r = g_anim[i] / kAnim;
        if (g_pick[i] == 0) r = 1.0f - r;
        a *= r;
      }
      if (0.0f < a) HudIcon(w, i == 0 ? -0.775f : 0.775f, 0.745f, 0.0f, 0.16f, a, a, t == 0xFF ? -1 : t, i == 0 ? 0xC9 : 200, true);
    }
    if (g_state == 1) {
      for (int i = 0; i < 2; ++i) {
        const Cursor c = cursor(i);
        if (c.shown && 0.0f < c.alpha) HudIcon(w, c.x, c.y, 0.0f, c.scale, c.alpha, c.alpha, c.type, c.back, true);
      }
    }
  }
  std::uint8_t list[0x50];
  if (g_state == 0) {
    grid_list(list, false);
    const float from = -((1.0f - 0.55f) + 1.0f);  // -((1 - fabs(DAT_80409060)) + 1)
    const float y = (-0.55f - from) * NuSin(std::uint32_t(int(g_t / g_end * 16384.0f))) + from;
    HudCharGrid(w, y, 0.675f, 1.0f, list, true);  // DAT_8040906C
    cursors_on_grid(w, 1.0f, 1.0f, true);
  } else if (g_state == 1) {
    grid_list(list, false);
    HudCharGrid(w, -0.55f, 0.675f, 1.0f, list, true);
    cursors_on_grid(w, 1.0f, 1.0f, true);
  } else if (g_state == 3 || g_state == 4) {
    grid_list(list, true);
    const int n = 2 + g_extra_n;
    const float f = g_t / g_end;
    if (g_state == 3) HudCharGrid(w, -0.55f, 0.675f, g_t < 0.8f ? 1.0f - g_t / 0.8f : 0.0f, list, true);  // DAT_801A5958
    // The team in a row, zig-zag, centred; smaller past 8 (0.02 each).
    float big = 0.35f;  // DAT_80409674
    if (8 < n) big -= float(n - 8) * 0.02f;  // DAT_801A5968
    const float dx = 0.15f * (big / 0.16f);                   // DAT_80409064
    const float dy = -0.2f * (big / 0.16f) * 0.5f * 0.875f;    // DAT_80409068, DAT_801A596C
    float x = -(float(n - 1) * dx * 0.5f * 0.5f);
    for (int k = 0; k < n; ++k) {
      const int t = list[k * 2];
      const float y = (k & 1) == 0 ? -dy : dy;
      int back = k == 0 ? 0xC9 : (k == 1 ? 200 : 0xCA);
      float px, py, ps, pa;
      bool draw = true;
      if (g_state == 3) {
        float fx, fy, fs, fa;
        if (k < 2) {
          fx = k == 0 ? -0.775f : 0.775f, fy = 0.745f, fs = 0.16f;
          fa = joined[k] ? 1.0f : 0.25f;  // DAT_801A5970
        } else {
          const int idx = hub_index(t);
          draw = idx != -1;
          if (draw) HudGridPlace(idx, fx, fy);
          fs = 0.16f * 0.675f, fa = 1.0f;
        }
        const float e = ease(f);
        px = (x - fx) * e + fx, py = (y - fy) * e + fy, ps = (big - fs) * e + fs, pa = (1.0f - fa) * e + fa;
      } else {
        px = x + 2.0f * (1.0f - NuCos(std::uint32_t(int(f * 16384.0f)))), py = y, ps = big, pa = 1.0f;
      }
      if (draw) HudIcon(w, px, py, 0.0f, ps, pa, pa, t, back, true);
      x += dx * 0.5f;
    }
  } else if (g_state == 2) {
    grid_list(list, true);
    const float s = back_fade();
    HudCharGrid(w, -0.55f, 0.675f, s, list, true);
    cursors_on_grid(w, 1.0f, s, true);
  }
}

}  // namespace lsw
