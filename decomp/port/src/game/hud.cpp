// The players' HUD: see game/hud.hpp.
#include "game/frame_end.hpp"
#include "game/gamepad.hpp"
#include "game/hud.hpp"
#include "game/sfx.hpp"
#include "game/minicut.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "game/main.hpp"
#include "game/apisave.hpp"
#include "game/camera.hpp"
#include "game/character.hpp"
#include "game/creature.hpp"
#include "game/level_cbs.hpp"
#include "game/debris.hpp"
#include "game/apisave.hpp"
#include "game/gamemenu.hpp"
#include "game/gametext.hpp"
#include "game/gcmem.hpp"
#include "game/level.hpp"
#include "game/level_doors.hpp"
#include "game/status.hpp"
#include "lsw/port.hpp"
#include "nu2/numath.hpp"
#include "nu2/nuspecial.hpp"

namespace lsw {
namespace {

// The screen's half size at the camera frame's depth 1 (800D9784, from 8009CC00): DAT_8040B098 = 640 / 1222
// (DAT_801A5524 / DAT_80409450), DAT_8040B094 = 224 / (1145 x 0.5) (DAT_801A552C / (DAT_80409454 x DAT_801A5528)).
constexpr float kScaleX = 640.0f / 1222.0f;
constexpr float kScaleY = 224.0f / (1145.0f * 0.5f);

float g_show = 0.0f;     // DAT_8040A6BC: the players' HUD slide-in, 0 hidden .. 1 shown
float g_clock_afa0 = 0;  // DAT_8040AFA0: += dt each update (800B3980); the "Press START" blink
float g_clock_8394 = 0;  // 803E8394: += dt each update (800B3980); the last heart's pulse
std::uint32_t g_seed = 1;  // DAT_804096F4 (its DOL value)
// The area HUD (800D64B0 / 800D97BC):
float g_kits_show = 0.0f;   // DAT_8040A6C0: the minikit count's slide-in
float g_kits_timer = 0.0f;  // DAT_8040B1E0: counts down; set by a minikit pick-up (8014165C)
float g_kits_scale = 1.0f;  // DAT_8040B1DC: the count's scale, back to 1 at 5/s; a pick-up pops it (800D59F0)
float g_bar_timer = 0.0f;   // DAT_8040B1C4: counts down; set by stud pick-ups (8013DF98) and losses
float g_bar_show = 0.0f;    // DAT_8040B1BC: the true-jedi bar's slide-in
float g_bar_b1c0 = 1.0f;    // DAT_8040B1C0: back to 1 at 3/s (its setter and reader are not in these parts)
int g_jedi_done = 0;        // DAT_8040B1A8: the players' studs reached the area's true-jedi target
int g_jedi_studs = 0;       // DAT_8040B1AC: the players' studs, until then
int g_kits_found = 0;       // DAT_8040B104: minikits found on this level (++ at a pick-up, 800D59F0)
int g_kits_level = 0;       // DAT_8040B1A4: minikits picked up (++ in 8014165C)

// LSW_HUD_AREA_TEST=<studs> (not in the original): keeps the two count-down timers set (as after pick-ups) so
// the bar and the minikit count slide in, gives player 1 that many studs and counts 3 minikits found.
int area_test() {
  static const char* e = std::getenv("LSW_HUD_AREA_TEST");
  return e ? std::atoi(e) : -1;
}

// toward(v, target, rate x dt) with the original's clamp (800D64B0's pattern).
void toward(float& v, float target, float d) {
  if (v > target) {
    v -= d;
    if (v < target) v = target;
  } else if (v < target) {
    v += d;
    if (v > target) v = target;
  }
}

// World +0x1AC: the area record 801DC074 + area x 0x68 (static DOL data), null without an area.
std::uint32_t area_record(const LevelWorld& w) {
  if (w.area < 0 || !gc::InitMemory()) return 0;
  return 0x801DC074u + std::uint32_t(w.area) * 0x68u;
}
// Its +0x40 -> the area's progress record: 803E03A8 + area x 8 = the progress block's +0x110 (800B3D88), +2 the
// true-jedi award.
const std::uint8_t* area_progress(const LevelWorld& w) { return &g_progress[0x110 + w.area * 8]; }
// The true-jedi target: +0x18 (story), +0x1C with DAT_804091F8 (free play).
int jedi_target(std::uint32_t rec) { return int(gc::load<std::uint32_t>(rec + (GameFreePlay() ? 0x1C : 0x18))); }

// 8000B2C4.
float fmod_(float a, float b) {
  return float(double(float(a - double(float(double(float(int(a / b))) * b)))));
}

// The y of the HUD's top row: (DAT_804094D0 - DAT_804094D4) x sin(show x 16384) + DAT_804094D4, from 1.255 (off
// the top) to 0.745.
float row_y() {
  const float s = NuSin(std::uint32_t(int(g_show * 16384.0f)));  // DAT_801A53D0
  return float(double(float(0.745f - 1.255f)) * double(s) + 1.255);
}

// A special's matrix: 8000DCE0 (the scale), 800D0374(m, 0, 0, 0, 0) (no rotation), the row 3 (x, y, z) in the
// frame camera's frame, then m x the frame camera (80023D8C, 8000D134).
void place(float m[4][4], float sx, float sy, float sz, float x, float y, float z) {
  std::memset(m, 0, sizeof(float) * 16);
  m[0][0] = sx, m[1][1] = sy, m[2][2] = sz, m[3][3] = 1.0f;
  m[3][0] = x, m[3][1] = y, m[3][2] = z;
  const float (*c)[4] = GameCamera().mtx;
  float t[4][4];
  for (int r = 0; r < 4; ++r)
    for (int k = 0; k < 4; ++k) t[r][k] = m[r][0] * c[0][k] + m[r][1] * c[1][k] + m[r][2] * c[2][k] + m[r][3] * c[3][k];
  std::memcpy(m, t, sizeof t);
}

// m = m x the frame camera (80023D8C, 8000D134).
void camera_frame(float m[4][4]) {
  const float (*c)[4] = GameCamera().mtx;
  float t[4][4];
  for (int r = 0; r < 4; ++r)
    for (int k = 0; k < 4; ++k) t[r][k] = m[r][0] * c[0][k] + m[r][1] * c[1][k] + m[r][2] * c[2][k] + m[r][3] * c[3][k];
  std::memcpy(m, t, sizeof t);
}

// 800D0374(m, 2, x, y, z): the rotations in order 2: y (8000E3C0), z (8000E540), then x (8000E250), each m = m x R.
void rotate_order2(float m[4][4], std::uint32_t rx, std::uint32_t ry, std::uint32_t rz) {
  NuMtxRotateY(m, ry & 0xFFFF);
  if (rz & 0xFFFF) {  // 8000E540: x' = x c - y s, y' = x s + y c per row
    const float c = NuCos(rz & 0xFFFF), sn = NuSin(rz & 0xFFFF);
    for (int r = 0; r < 4; ++r) {
      const float xx = m[r][0], yy = m[r][1];
      m[r][1] = xx * sn + yy * c;
      m[r][0] = xx * c - yy * sn;
    }
  }
  {  // 8000E250: y' = y c - z s, z' = y s + z c per row
    const float c = NuCos(rx & 0xFFFF), sn = NuSin(rx & 0xFFFF);
    for (int r = 0; r < 4; ++r) {
      const float yy = m[r][1], zz = m[r][2];
      m[r][2] = yy * sn + zz * c;
      m[r][1] = yy * c - zz * sn;
    }
  }
}

const NuSpecial* special(const LevelWorld& w, int i) {
  if (i < 0 || i >= LevelWorld::kSpecials) return nullptr;
  return &w.specials[i];
}

// 800D6968(x, y, z, scale, alpha icon, alpha back, type, back, show): the icon's back (0xC9 icon_back_blue /
// 0xC8 icon_back_green) at depth 1.001 + z, then, when shown, the character's icon (character table +0x3E; type
// -1: 0x8B question_icon) at 1.0 + z, both scale x scale. (DAT_804094EC: set by the loading screen 8009D5D0, it
// makes the next call find these specials again by name in things.gsc (80012D00, the table 801D5AA0's names)
// rather than in the world's table: the same specials.)
bool g_icon_by_name = false;  // DAT_804094EC
NuSpecial g_icon_named;       // (800D6968's local record when found by name)

// The world's special i, or with DAT_804094EC the special of table 801D5AA0's name i found in things.gsc (80012D00
// on DAT_80408F60, with its warning).
const NuSpecial* icon_special(const LevelWorld* w, int i) {
  if (!g_icon_by_name) return w ? special(*w, i) : nullptr;
  g_icon_named = NuSpecial{};
  if (i < 0 || i >= LevelWorld::kSpecials || !gc::InitMemory()) return nullptr;
  const std::uint32_t nm = gc::load<std::uint32_t>(0x801D5AA0u + std::uint32_t(i) * 8 + 4);
  if (!nm) return nullptr;
  char name[64];
  int k = 0;
  for (; k < 63; ++k) {
    name[k] = char(gc::load<std::uint8_t>(nm + std::uint32_t(k)));
    if (!name[k]) break;
  }
  name[k] = 0;
  NuSpecialFind(ThingsScene(), &g_icon_named, name, 1);
  static const bool trace = std::getenv("LSW_TRACE_ICONS") != nullptr;  // (not in the original)
  if (trace) std::fprintf(stderr, "[icons] %d %s: %s\n", i, name, NuSpecialExists(&g_icon_named) ? "found" : "missing");
  return &g_icon_named;
}

void icon_body(const LevelWorld* w, float x, float y, float z, float scale, float a_icon, float a_back, int type,
               int back, bool show) {
  const NuSpecial* sp = icon_special(w, back);
  if (sp && NuSpecialExists(sp) && a_back > 0.0f && scale != 0.0f) {  // DAT_801A5368
    float m[4][4];
    place(m, scale, scale, scale, x * kScaleX, y * kScaleY, 1.001f + z);  // DAT_804094E8
    NuSpecialDrawAlpha(a_back, *sp, m);  // 800272A0
  }
  if (!show) return;
  int id = 0x8B;
  if (type != -1) {
    const std::uint8_t* r = Char(type).raw + 0x3E;
    id = std::int16_t(std::uint16_t((r[0] << 8) | r[1]));
  }
  if (id == -1) return;
  sp = icon_special(w, id);
  if (sp && NuSpecialExists(sp) && a_icon > 0.0f && scale != 0.0f) {
    float m[4][4];
    place(m, scale, scale, scale, x * kScaleX, y * kScaleY, 1.0f + z);  // DAT_804094E4
    NuSpecialDrawAlpha(a_icon, *sp, m);
  }
}

void icon(const LevelWorld& w, float x, float y, float z, float scale, float a_icon, float a_back, int type, int back,
          bool show) {
  icon_body(&w, x, y, z, scale, a_icon, a_back, type, back, show);
  g_icon_by_name = false;  // (800D6968's end)
}

// 800D7B64(x, y, scale, creature, side): a flat_heart (world special 0xE9, +0x15FC) per hit point of the maximum
// (+0x1084), 0.3 x scale apart (DAT_804094CC): side 2 left to right from x, 8 right to left, 0 centred. Full ones
// (index < +0x1085) alpha 1, the others 0.5. The last full one pulses (unless filling): x and y scale x (k - 2k
// fmod(803E8394, 0.5) + 1), k 0.2 (0.5 for a single one), in front (depth 0.999, else 1.001). A dead player
// (+0x28F) with a maximum of 2 or more refills while it waits (0 < +0x103C < 1): max x (1 - +0x103C) full.
void hearts(const LevelWorld& w, float x, float y, float scale, const Creature& c, int side) {
  const NuSpecial* sp = special(w, 0xE9);
  if (!sp || !sp->inst) return;  // world +0x1604
  int full = c.x1085;
  const unsigned max = std::uint8_t(c.x1084);
  const unsigned pnum = std::uint8_t(std::int8_t(c.player));  // +0x284 (byte)
  bool filling = false;
  if (!(pnum > 1 || max < 2 || c.dead == 0 || c.x103c <= 0.0f || c.x103c >= 1.0f)) {  // DAT_801A53F4 / F8
    filling = true;
    full = int(float(double(int(max)) ) * (1.0f - c.x103c));
  }
  float step = float(0.3f * scale);
  if (side == 0) x = float(x - double(float(step * float(int(max) - 1)) * 0.5f));  // DAT_801A5408
  else if (side == 8) step = -step;
  for (int k = 0; k < int(max); ++k) {
    float z = 1.001f;  // DAT_801A540C
    float sx = scale, sy = scale;
    float alpha;
    if (k < full) {
      alpha = 1.0f;
      if (!filling && full > 0 && k == full - 1) {
        float f = (k == 0 && full == 1) ? 0.5f : 0.2f;  // DAT_801A5408 / DAT_801A5410
        const float r = fmod_(g_clock_8394, 0.5f);
        f = (f - f * (r + r)) + 1.0f;
        z = 0.999f;  // DAT_801A5414
        sx *= f, sy *= f;
      }
    } else {
      alpha = 0.5f;
    }
    float m[4][4];
    place(m, sx, sy, scale, x * kScaleX, y * kScaleY, z);  // (8000DCE0, then 8000DEF0 adds the row 3)
    x += step;
    if (alpha > 0.0f && NuSpecialExists(sp)) NuSpecialDrawAlpha(alpha, *sp, m);
  }
}

// 800D7274(x, y, scale, scale2, have, target): the true-jedi bar, 10 (DAT_80409520) coin_side specials
// (0xF4..0xFD: a coin's turn, 0xFD face on) 0.035 x 0.85 x scale2 apart, centred on x, scale 0.1 x 0.85 x scale x
// scale2, depth 1 + 0.001 x (9 - k) (the first in front). have x 10 / target coins are full (0xFD), the next one
// part turned (frac x 9 + 0xF4), the rest edge on (0xF4). At the target all spin: 0xFD - 10 x the flash clock
// (DAT_803E839C), + 1 per coin, wrapping to 0xF4.
void jedi_bar(const LevelWorld& w, float x, float y, float scale, float scale2, int have, int target) {
  const int n = 10;  // DAT_80409520
  const float f = float(have * n) / float(target);
  const int full = int(f);
  const float frac = fmod_(f, 1.0f);  // DAT_801A53B0
  const float step = float(double(0.035f * 0.85f) * scale2);  // DAT_80409524 x DAT_8040952C
  int idx = 0xFD - int(MenuFlashClock() * 10.0f);  // DAT_801A53B4
  x = float(x - double(step * float(n - 1) * 0.5f));  // DAT_801A53B8
  for (int k = 0; k < n;) {
    if (have == target) {
      if (++idx > 0xFD) idx = 0xF4;
    } else if (k < full) {
      idx = 0xFD;
    } else if (k == full) {
      idx = int(double(frac) * 9.0 + 244.0);  // DAT_801A53BC / DAT_801A53C0
    } else {
      idx = 0xF4;
    }
    ++k;
    const float s = float(double(float(double(0.1f * 0.85f) * scale)) * scale2);  // DAT_80409528 x DAT_8040952C
    const NuSpecial* sp = special(w, idx);
    if (sp && NuSpecialExists(sp) && s != 0.0f) {
      float m[4][4];
      place(m, s, s, s, x * kScaleX, y * kScaleY, float(double(float(n - k)) * 0.001 + 1.0));  // DAT_801A53C4
      NuSpecialDrawAlpha(1.0f, *sp, m);
    }
    x += step;
  }
}

// 801417E0(show, scale, have, total): the minikit count at the bottom centre, sliding up from y -1.25 to -0.75 by
// sin(show x 16384) (DAT_80409AC8 / AC4). The mini_kit_pickup special (world +0x160C, 0xEA), scale 0.25 x scale at
// (0, y + 0.075, 1), turning once in 4 s (fmod(803E8394, 4) x 0.25 x 65536 about y) and rocking about x by
// sin(2 x that) x 1820 (800D93AC: rotations in 800D0374's order 2: y, z (0), then x); drawn with 80013070. Then
// "%i/%i" (have, total) at y - 0.045, scale 0.5 x scale, pink (0xFF, 0, 0x7F), alpha 0x80 (8007BE20).
void kits_special(const LevelWorld& w, float show, float scale) {
  const NuSpecial* sp = special(w, 0xEA);
  if (!sp || !sp->inst) return;  // world +0x1614
  const float y = float(double(float(-0.75f - -1.25f)) * double(NuSin(std::uint32_t(int(show * 16384.0f)))) + -1.25);
  const std::uint32_t ang = std::uint32_t(int(float(fmod_(g_clock_8394, 4.0f) * 0.25f) * 65536.0f)) & 0xFFFF;
  const std::uint32_t rx = std::uint32_t(int(NuSin(ang << 1) * 1820.0f)) & 0xFFFF;
  const float s = 0.25f * scale;  // DAT_80409ACC
  if (!NuSpecialExists(sp) || s == 0.0f) return;  // (DAT_801A54F4)
  float m[4][4];
  std::memset(m, 0, sizeof m);
  m[0][0] = m[1][1] = m[2][2] = s, m[3][3] = 1.0f;
  NuMtxRotateY(m, ang);  // 8000E3C0
  {  // 8000E250: m = m x RotX
    const float c = NuCos(rx), sn = NuSin(rx);
    for (int r = 0; r < 4; ++r) {
      const float yy = m[r][1], zz = m[r][2];
      m[r][2] = yy * sn + zz * c;
      m[r][1] = yy * c - zz * sn;
    }
  }
  float t[4][4];
  std::memcpy(t, m, sizeof t);
  // Row 3 = (0 x DAT_8040B098, (y + 0.075) x DAT_8040B094, 1), then x the frame camera.
  t[3][0] = 0.0f, t[3][1] = (y + 0.075f) * kScaleY, t[3][2] = 1.0f;  // DAT_80409AD0, DAT_801AF168
  const float (*c)[4] = GameCamera().mtx;
  for (int r = 0; r < 4; ++r)
    for (int k = 0; k < 4; ++k) m[r][k] = t[r][0] * c[0][k] + t[r][1] * c[1][k] + t[r][2] * c[2][k] + t[r][3] * c[3][k];
  NuSpecialDraw(*sp, m);  // 80013070
}
void kits_text(float show, float scale, int have, int total) {
  const float y = float(double(float(-0.75f - -1.25f)) * double(NuSin(std::uint32_t(int(show * 16384.0f)))) + -1.25);
  char text[40];
  std::snprintf(text, sizeof text, "%i/%i", have, total);  // s__i__i_801af148
  const float s = 0.5f * scale;  // DAT_80409AD4
  GameTextDraw(0.0f, y + -0.045f, 1.0f, s, s, text, 0, 0xFF, 0x00, 0x7F, 0x80);  // DAT_80409AD8
}

// 800E33CC: the digits with a comma before each group of three from the right.
void commas(const char* in, char* out) {
  const int n = int(std::strlen(in));
  int o = 0;
  for (int i = 0; i < n;) {
    out[o++] = in[i++];
    const int left = n - i;
    if (left != 0 && left % 3 == 0) out[o++] = ',';
  }
  out[o] = 0;
}

// ---- The fly-to items (803FD4E0, 800D5680 / 800D59F0 / 800D5EC8 / 800D6028) ----
HudFlyer g_flyers[64];
int g_flyer_next = 0;      // DAT_80409480: where 800D5680 starts looking
HudFlyerNext g_next;       // DAT_80409484.. / DAT_8040B1C8..
float g_b1d8 = 1.0f;       // DAT_8040B1D8: their count's scale (1.5 at a pick-up)
float g_a6c4 = 0.0f;       // DAT_8040A6C4: the hub's studs total shown (0..1)
float g_b0d0 = 0.0f;       // DAT_8040B0D0: its timer
int g_hub_icon[2] = {0xDA, 0xDA};  // DAT_80409510[player] (0xDA in data; the last stud in, 800D59F0)
float g_target_x[2] = {0.0f, 0.0f};     // DAT_80409518 / 1C (written by 800D6F58)

// The easing by the flags (800D59F0 / 800D6028): 0x100 1 - cos(s x 16384), 0x200 sin(s x 16384), 0x400
// sin(s x 32768), 0x800 1 - sin(s x 32768), else s (DAT_801A531C / DAT_801A5320).
float flyer_ease(float s, unsigned f) {
  if (f & 0x100) return float(1.0 - double(NuCos(std::uint32_t(int(double(s) * 16384.0)))));
  if (f & 0x200) return NuSin(std::uint32_t(int(double(s) * 16384.0)));
  if (f & 0x400) return NuSin(std::uint32_t(int(double(s) * 32768.0)));
  if (f & 0x800) return float(1.0 - double(NuSin(std::uint32_t(int(double(s) * 32768.0)))));
  return s;
}

// 800D59F0 (from the mode clock 800B3980): each record's time, and its arrival.
void flyers_update(const LevelWorld& w, float dt) {
  const std::uint32_t lflags = w.entry ? w.entry->flags() : 0;
  for (HudFlyer& f : g_flyers) {
    if (!f.active) continue;
    if (f.done) {  // the end
      // +0x91 comes only from DAT_80409484, which only ever holds -1 (stores at 800D59AC / 800D981C): both ends are
      // dead in the shipped game. -2: the level is left for the area's exit level (800CC450: DAT_80408F2C = 1, as
      // level_done); another value: minicut +0x91 asked for (8011E9C4).
      if (f.x91 == -2) GameSetNextLevel(LevelAreaExitLevel(w));
      else if (f.x91 != -1) MinicutRequest(f.x91);
      f.active = 0;
      if (f.end) f.end(f);
      continue;
    }
    if (f.flags & 0x80) f.dur = 1.0f, f.done = 1, f.t = 1.0f;  // (DAT_801A5304)
    if (f.delay > 0.0f) {  // DAT_801A5308
      f.delay -= dt;
      if (f.delay <= 0.0f) {
        // Outside a vehicle area (DAT_8040AFB8): with table flag 0x4000 a blue coin's start effect 0x39 at +0x24;
        // in one the bar's timer DAT_8040B1C4 = DAT_80409A0C + 1 (DAT_801A5304).
        if (AreaFlag1()) g_bar_timer = 1.0f + 1.0f;
        else if ((lflags & 0x4000) && f.special == 0xE4) EffectAt(LevelEffects(w), 0x39, f.from);  // 800958F8
      }
      continue;
    }
    if (f.t < f.dur) {
      f.t += dt;
      if (f.dur <= f.t) {
        f.t = f.dur;
        f.done = 1;
        bool counted = false;
        if (f.value != 0 && f.player != -1) {
          if (w.area == 0x15 || (lflags & 0x4000)) {
            // The hub / vehicle levels: one count (DAT_803E049C), the icon by player (< 2: the coins as flat ones).
            int icon = f.special;
            if (icon != -1 && f.player < 2) {
              if (icon == 0xDC) icon = 0xD9;
              else if (icon == 0xE0) icon = 0xDA;
              else if (icon == 0xE4) icon = 0xDB;
              g_hub_icon[f.player] = icon;
            }
            ProgressStudsAdd(int(f.value));  // DAT_803E049C (the progress block +0x204)
            g_b1d8 = 1.5f;  // DAT_801A530C
            if (lflags & 0x4000) StatusRumbleKick(0.0f, 0.0f, -1, 1);  // 800DF1AC(DAT_801A5308 x 2, -1, 1): the pads' pulse
          } else if (Creature* c = g_players[f.player]) {  // 801D5338[player]
            if (f.special != -1) c->ai.x148 = f.special;
            c->ai.x140 += f.value;
            c->ai.x144 = 1.5f;
            g_bar_b1c0 = 1.5f;
          }
          SfxPlayName("Counter", nullptr);  // 8006DCD4(.., 0)
          counted = true;
        }
        if (!counted && f.special == 0xEA) {  // a minikit
          g_kits_scale = 2.0f;  // DAT_801A5310
          if (const std::uint32_t rec = area_record(w)) {
            (void)rec;
            ++g_kits_found;  // DAT_8040B104, at most the area's found count (803E03AC + area x 8)
            const int have = area_progress(w)[4];
            if (have < g_kits_found) g_kits_found = have;
          }
          SfxPlayName("MK-Panel", nullptr);  // 8006DCD4(.., 0)
          PlayersRumble(0.6f);  // 800AC0C0 (DAT_801A5314)
          GameCameraShake(-0.2f, 0, nullptr);  // 800AFFD8 (DAT_801A5318)
        }
      }
      // LAB_800D5D34: the easing (flags 0x50).
      if (f.flags & 0x50) {
        const float e = flyer_ease(f.t / f.dur, f.flags);
        if (f.flags & 0x10)
          for (int k = 0; k < 3; ++k) f.pos[k] = (f.to[k] - f.from[k]) * e + f.from[k];
        if (f.flags & 0x40) f.s = (f.s1 - f.s0) * e + f.s0;
      }
      if (f.flags & 0x4000) {  // the fade out over the second half (DAT_801A5324 / DAT_801A5328)
        float a = 0.0f;
        if (0.5f <= f.t / f.dur) a = f.t / f.dur - 0.5f;
        f.alpha = std::uint8_t(int(float(1.0 - double(a + a)) * 128.0f));
      }
      if (f.tick) f.tick(f);
    }
  }
}

}  // namespace

void HudReset() {  // 800D97BC: 0 (DAT_801A5530) or 1 (DAT_801A5534)
  g_show = 0.0f;        // DAT_8040A6BC
  g_kits_timer = 0.0f;  // DAT_8040B1E0
  g_kits_scale = 1.0f;  // DAT_8040B1DC
  g_bar_timer = 0.0f;   // DAT_8040B1C4
  g_bar_show = 0.0f;    // DAT_8040B1BC
  g_bar_b1c0 = 1.0f;    // DAT_8040B1C0
  g_a6c4 = 0.0f;        // DAT_8040A6C4
  g_b1d8 = 1.0f;        // DAT_8040B1D8 (DAT_801A5534)
  g_b0d0 = 0.0f;        // DAT_8040B0D0
  // (DAT_80409A70 = 0: a HUD part not ported.)
}

void HudKitsModeStart(const LevelWorld& w) {  // (800B44EC: DAT_8040B104)
  g_kits_found = area_record(w) ? area_progress(w)[4] : 0;  // world +0x1AC ? 803E03AC[area x 8] : 0
}

void HudAreaStart() {  // 800C9238's
  g_jedi_done = 0;
  g_kits_found = 0;  // (800C910C)
}

void HudModeStart() {  // 800B44EC's loop over 801D5338[0..7]
  for (Creature* c : g_players) {
    if (!c) continue;
    g_seed = (g_seed * 0x24CDu + 1u) & 0xFFFFu;
    const std::uint32_t idx = std::uint32_t((std::int64_t(g_seed) * 0x2FFFA001LL) >> 44);  // mulhw, >> 12: 0..2
    static const std::int16_t kCoins[3] = {0xDC, 0xE0, 0xE4};  // 801E15E8 + i x 0x34 + 0x20: Silver, Gold, Blue
    c->ai.x148 = kCoins[idx < 3 ? idx : 2];
  }
}

void HudTick(const LevelWorld& w, float dt) {
  if (!PauseActive()) g_clock_afa0 += dt;  // 800B3B34 (not in the pause; reset by 8009EC80 / 8009F224 / 800B299C)
  g_clock_8394 += dt;  // 800B3C54
  if (!PauseActive()) flyers_update(w, dt);  // 800D59F0 (800B3980, not in the pause)
  // 800D64B0 (only with level flags 0x4002): the players' HUD shows (target 1) with no screen wipe
  // (DAT_80408F00 at -0.1), with no pause (DAT_8040AFAC), no DAT_80409118 and not the
  // hub's intro (area 0x15 with 803E028C == 5: not modelled); else it hides (0). It moves by dt (DAT_80408E9C).
  // (The other fades, DAT_8040A6C0 / A6C4 / B1BC / B1C0 / B1D8 / B1DC and the true-jedi target, serve HUD parts
  // not ported: 800D6028, 800D7274, 801417E0.)
  const std::uint32_t flags = w.entry ? w.entry->flags() : 0;
  if (!(flags & 0x4002)) return;
  const int test = area_test();
  if (test >= 0) {  // (not in the original)
    g_bar_timer = g_kits_timer = 1.0f;
    if (g_players[0]) g_players[0]->ai.x140 = test;
    g_kits_found = 3;
  }
  // 1 (DAT_801A5358) shown, 0 (DAT_801A535C) hidden.
  const bool menu = PauseActive();  // DAT_8040912C
  const bool calm = WipeValue() == -0.1f && !MinicutActive() && !MapIntroActive();  // (no wipe, no minicut
  // (DAT_8040AFAC), not the New Game intro (DAT_80409118))
  toward(g_show, calm ? 1.0f : 0.0f, dt);
  // The minikit count: while its timer runs (or a menu is up).
  if (g_kits_timer > 0.0f) g_kits_timer -= dt;
  toward(g_kits_show, calm && (menu || g_kits_timer > 0.0f) ? 1.0f : 0.0f, dt);
  toward(g_kits_scale, 1.0f, dt * 5.0f);  // DAT_801A5360
  // The true-jedi bar: while its timer runs, a menu is up, or the target is reached.
  if (g_bar_timer > 0.0f) g_bar_timer -= dt;
  toward(g_bar_show, calm && (menu || g_bar_timer > 0.0f || g_jedi_done) ? 1.0f : 0.0f, dt);
  // With an area record whose award isn't won: the players' studs (801D5338 / 801D533C AI +0x140) until they reach
  // the target (then DAT_8040B1A8 = 1 for the rest of the area).
  if (const std::uint32_t rec = area_record(w); rec && area_progress(w)[2] == 0) {
    const int target = jedi_target(rec);
    if (target > 0) {
      if (!g_jedi_done) {
        g_jedi_studs = 0;
        if (g_players[0]) g_jedi_studs = g_players[0]->ai.x140;
        if (g_players[1]) g_jedi_studs += g_players[1]->ai.x140;
        if (target <= g_jedi_studs) g_jedi_done = 1;
      }
      toward(g_bar_b1c0, 1.0f, dt * 3.0f);  // DAT_801A5364
    }
  }
  // The hub's studs total: its timer runs down; it shows (1) with no wipe and no minicut while a menu is up or the
  // timer runs, else hides (0), at dt. The studs count's scale goes back to 1 at 3 / s (DAT_801A5364).
  if (0.0f < g_b0d0) g_b0d0 -= dt;  // DAT_801A535C
  toward(g_a6c4, calm && (menu || 0.0f < g_b0d0) ? 1.0f : 0.0f, dt);
  toward(g_b1d8, 1.0f, dt * 3.0f);
  if (w.area == 3 && !(flags & 0x5000)) PodRaceHudTick(w, dt);  // 8014E9B8
}

void HudFlyersClear() {  // 800D97F8
  for (HudFlyer& f : g_flyers) f.active = 0;  // +0x8B
  g_next.x91 = -1;  // DAT_80409484
}

bool HudFlyersOfKind(int kind, bool clear) {  // 800D9824
  bool any = false;
  for (HudFlyer& f : g_flyers)
    if (f.active && f.x93 == kind) {
      any = true;
      if (clear) f.active = 0;
    }
  return any;
}
int HudJediDone() { return g_jedi_done; }
int HudKitsLevel() { return g_kits_level; }

void HudBossDraw(const LevelWorld& w, const Creature& c) {  // 800D95B8
  if (WipeValue() != -0.1f) return;
  // With no screen wipe (DAT_80408F00 == -0.1): the boss's icon on the 0xCA back at (0, 0.6125), scale
  // 0.16, then its hearts at (0, 0.47), scale 0.2, centred.
  icon(w, 0.0f, 0.6125f, 0.0f, 0.16f, 1.0f, 1.0f, c.type, 0xCA, true);  // 800D6968(0, 0.6125, 0, 0.16, 1, 1, .., 0xCA, 1)
  hearts(w, 0.0f, 0.47f, 0.2f, c, 0);                                    // 800D7B64(0, 0.47, 0.2, c, 0)
}

// 800D963C. The layout globals (never written): DAT_80409540 0.16 (scale), 80409544 0.75, 80409548 0.575 (y),
// 8040954C 0.15 (x step), 80409550 -0.175 (y zigzag). Icons scale 0.16 x 0.75, step 0.15 x 0.5 x 0.75 apart from
// x = (1 - n) x step x 0.5; y 0.575 -/+ 0.175 x 0.5 x 0.75 (even indices at 0.575 + 0.0656, odd at 0.575 - 0.0656); depth 0; alpha 0.25 dimmed, else 1.
void HudIconRow(const LevelWorld& w, const std::int16_t* types, const std::uint8_t* dim, int n) {
  if (WipeValue() != -0.1f || n <= 0) return;  // (DAT_801A5508)
  const double step = double(0.15f * 0.5f * 0.75f);
  const float scale = 0.16f * 0.75f;
  const float zig = -0.175f * 0.5f * 0.75f;
  float x = float(double(float(double(1 - n) * step)) * 0.5f);
  for (int i = 0; i < n; ++i) {
    const float y = (i & 1) == 0 ? 0.575f - zig : 0.575f + zig;
    const float a = dim[i] != 0 ? 0.25f : 1.0f;  // DAT_801A5518 / 801A551C
    icon(w, x, y, 0.0f, scale, a, a, types[i], 0xCA, true);
    x = float(double(x) + step);
  }
}

void HudPlayersDraw(const LevelWorld& w, int menu, int phase) {  // 800D756C
  const bool text = phase == 1;
  const std::uint32_t flags = w.entry ? w.entry->flags() : 0;
  // DAT_80408F00 == -0.1 (DAT_801A53CC: no screen wipe), level flag 2, not 0x4000.
  if (WipeValue() != -0.1f || !(flags & 2) || (flags & 0x4000)) return;
  const float y = row_y();
  for (int i = 0; i < 2; ++i) {
    const Creature* c = g_players[i];  // 801D5338[i]
    if (!c) continue;
    const bool right = i != 0;
    const unsigned align = right ? 8 : 2;  // right / left-aligned text
    const bool pad = (c->f20c & 0x1000000u) != 0;
    const float alpha = pad ? 1.0f : 0.25f;  // DAT_801A53D4 / DAT_804094A8
    // The icon blinks with the highlight (AI +0x6F8: 2 s after a character switch): shown when it is <= 0, or below 2
    // with fmod(+0x6F8, 0.4) < 0.2.
    const float h = c->ai.x6f8;
    const bool show = h <= 0.0f || (h < 2.0f && fmod_(h, 0.4f) < 0.2f);
    if (!text)
      icon(w, right ? 0.775f : -0.775f, y, 0.0f, 0.16f, alpha, alpha, c->type, right ? 0xC8 : 0xC9, show);
    const float y2 = w.area != 0x15 ? y + -0.045f : y;  // DAT_804094C4
    if (!pad) {
      // Not pad-controlled: "Press START" (text 735, 803DF904), or "Insert controller" (830, 803DFA80) when
      // 800A1B50(i, 0) (the pad's removed test: false in this build, see GamePadRemoved), blinking at
      // alpha 32 for the last two thirds of each second of DAT_8040AFA0; only for the main menu player 0 and no
      // pause (DAT_8040AFAC).
      if (text && menu == 0 && !MinicutActive()) {
        const float a = (fmod_(g_clock_afa0, 1.0f) > 0.333f ? 0.25f : 0.0f) * 128.0f;  // DAT_801A53EC
        GameTextDrawLines(right ? 0.685f : -0.685f, y2, 1.0f, 0.3125f, 0.3125f, 0.375f, GameText(GamePadRemoved(i, 0) ? 830 : 735), align, 0xFF,
                          0xFF, 0xFF, 1, unsigned(int(a)));
      }
    } else if (!text) {
      hearts(w, right ? 0.65f : -0.65f, y2, 0.195f, *c, int(align));  // DAT_804094C0, DAT_804094C8
    }
    if (w.area == 0x15) continue;
    // The studs (AI +0x140) under the icon, gold (0xFF, 0xBF, 0), scale 0.375 x AI +0x144, then the coin of
    // AI +0x148 (silver / gold / blue coin -> the flat "pan" coins 0xD9 / 0xDA / 0xDB) at 0.35 x AI +0x144.
    // (The studs come from the pick-ups: 8013E34C -> 8013DF98 -> a fly-to item counted on arrival, 800D59F0.)
    const float ys = y + 0.045f;  // DAT_804094B0
    if (text) {
      char num[32], shown[48];
      std::snprintf(num, sizeof num, "%i", c->ai.x140);  // DAT_801A5390 "%i"
      commas(num, shown);
      const float s = 0.375f * c->ai.x144;  // DAT_804094BC
      GameTextDraw(right ? 0.61f : -0.61f, ys, 1.0f, s, s, shown, align, 0xFF, 0xBF, 0x00,
                   unsigned(int(alpha * 128.0f)) & 0xFF);
      continue;
    }
    int coin = c->ai.x148;
    if (coin == 0xDC) coin = 0xD9;
    else if (coin == 0xE0) coin = 0xDA;
    else if (coin == 0xE4) coin = 0xDB;
    const NuSpecial* sp = special(w, coin);  // (world +0x774 + coin x 0x10 must be set)
    const float s = 0.35f * c->ai.x144;  // DAT_804094B8
    if (sp && sp->inst && alpha > 0.0f && NuSpecialExists(sp) && s != 0.0f) {
      float m[4][4];
      place(m, s, s, s, (right ? 0.65f : -0.65f) * kScaleX, ys * kScaleY, 1.0f);  // DAT_804094AC
      NuSpecialDrawAlpha(alpha, *sp, m);
    }
  }
  // Then, without DAT_80408FE0 (set only by a boot path, 800A0B94 / 800DA5A8: 0), the area record's (world +0x1AC)
  // true-jedi bar while its award isn't won, at the top centre (y + 0.045 on the bar's own slide-in
  // DAT_8040B1BC), showing the players' studs (or the target once reached).
  const std::uint32_t rec = area_record(w);
  if (!rec) return;
  if (area_progress(w)[2] == 0) {
    const int target = jedi_target(rec);
    if (target > 0 && !text) {
      const float s = NuSin(std::uint32_t(int(g_bar_show * 16384.0f)));
      const float yb = float(double(float(0.745f - 1.255f)) * double(s) + 1.255) + 0.045f;  // DAT_804094B0
      jedi_bar(w, 0.0f, yb, 1.0f, 1.0f, g_jedi_done ? target : g_jedi_studs, target);  // DAT_801A53DC / 53D4
    }
  }
  // The minikit count, when the area has minikits (+0x33) and no library menu (ids 1000..1023, 80078F68) is up.
  const int total = gc::load<std::uint8_t>(rec + 0x33);
  const int id = MenuCurrent();
  if (total != 0 && !(unsigned(id - 1000) < 0x18u)) {
    if (text) kits_text(g_kits_show, g_kits_scale, g_kits_found, total);
    else kits_special(w, g_kits_show, g_kits_scale);
  }
}

HudFlyerNext& HudFlyerArgs() { return g_next; }

HudFlyer* HudFlyerAdd(float s0, float s1, float dur, const char* text, const float from[3], const float* to,
                      int r, int g, int b, unsigned flags) {  // 800D5680
  const LevelWorld* w = CurrentWorld();
  HudFlyer* rec = nullptr;
  int idx = g_flyer_next;
  for (int n = 0; n < 64; ++n) {  // the first free one from DAT_80409480, else the active one furthest on
    const int i = (g_flyer_next + n) & 63;
    if (!g_flyers[i].active) {
      idx = i;
      rec = &g_flyers[i];
      break;
    }
  }
  if (!rec) {
    int best = -1;
    float most = 1000000.0f;  // DAT_801A52E4
    for (int n = 0; n < 64; ++n) {
      const int i = (g_flyer_next + n) & 63;
      const HudFlyer& f = g_flyers[i];
      if (f.flags & 0x1000) continue;
      const float p = f.done ? 1.0f : f.t / f.dur;
      if (best == -1 || most < p) best = i, most = p;
    }
    if (best != -1) idx = best, rec = &g_flyers[best];
  }
  bool made = false;
  if (rec) {
    g_flyer_next = idx;
    HudFlyer& f = *rec;
    f.text_ptr = nullptr;
    bool ok = true;
    int n = 0;
    if (g_next.special == -1) {
      if (!text) ok = false;
      else {
        const int len = int(std::strlen(text));
        if (!(flags & 0x2000)) {
          for (; n < len && n < 0x1F; ++n) f.text[n] = text[n];
          ok = n != 0;
        } else if (len < 1) ok = false;
        else f.text_ptr = text;
      }
    } else {
      ok = w && g_next.special >= 0 && g_next.special < LevelWorld::kSpecials && w->specials[g_next.special].inst;
    }
    if (ok) {
      f.text[n < 0x20 ? n : 0x1F] = 0;
      for (int k = 0; k < 3; ++k) f.pos[k] = from[k], f.from[k] = from[k], f.to[k] = to ? to[k] : from[k];
      f.s0 = s0, f.t = 0.0f, f.dur = dur;
      f.r = std::uint8_t(r), f.g = std::uint8_t(g), f.b = std::uint8_t(b), f.alpha = 0x80;
      f.flags = std::uint16_t(flags);
      f.s = s0, f.s1 = s1;
      if (!(flags & 1)) {
        for (int k = 0; k < 3; ++k) f.screen[k] = f.pos[k];
        f.projected = 1;
        f.s_screen = f.s;
      } else {
        f.projected = 0;
      }
      f.done = 0, f.active = 1, f.behind = 0;
      f.x91 = g_next.x91, f.style = g_next.style, f.special = std::int16_t(g_next.special);
      f.player = std::int8_t(g_next.player), f.x6c = g_next.x6c, f.value = std::uint16_t(g_next.value);
      f.x70 = g_next.x70, f.rz = 0, f.tick = g_next.tick, f.end = g_next.end, f.rx = 0, f.ry = 0;
      f.x93 = g_next.x93, f.x74 = 1.0f, f.delay = g_next.delay;
      made = true;
    }
  }
  // LAB_800D5988: the globals back (DAT_8040B1C8, the tick, stays).
  void (*tick)(HudFlyer&) = g_next.tick;
  g_next = HudFlyerNext{};
  g_next.tick = tick;
  return made ? rec : nullptr;
}

void HudFlyersProject() {  // 800D5EC8
  const float (*c)[4] = GameCamera().mtx;  // 803E01D0 (x axis), 803E01E8 (z axis), 803E01F4 (the eye)
  for (HudFlyer& f : g_flyers) {
    if (!f.active || f.projected) continue;
    GameCameraProject(f.pos, f.screen);  // 80023E9C(+0x48, +0x3C, 1, 0)
    const float ahead = (f.pos[2] - c[3][2]) * c[2][2] + (f.pos[0] - c[3][0]) * c[2][0] + (f.pos[1] - c[3][1]) * c[2][1];
    if (0.0f < ahead) {  // DAT_801A532C
      f.behind = 0;
      if (f.flags & 4) {  // the world size: the point + the x axis x the scale, projected
        const float q[3] = {c[0][0] * f.s + f.pos[0], c[0][1] * f.s + f.pos[1], c[0][2] * f.s + f.pos[2]};
        float qs[3];
        GameCameraProject(q, qs);
        f.s_screen = std::fabs(f.screen[0] - qs[0]) * 0.525f;  // DAT_804094A0
      }
    } else {
      f.behind = 1;
    }
    if (!(f.flags & 2)) f.projected = 1;
    f.screen[2] = 1.0f;  // DAT_801A5330
  }
}

void HudFlyersDraw(const LevelWorld& w, int phase) {  // 800D6028
  for (HudFlyer& f : g_flyers) {
    if (!f.active || f.behind || 0.0f < f.delay) continue;  // DAT_801A5334
    if (!(f.t < f.dur) && !f.done) continue;
    const float e = flyer_ease(f.t / f.dur, f.flags);
    float s = ((f.flags & 5) == 5) ? f.s_screen : f.s;
    float p[3] = {f.screen[0], f.screen[1], f.screen[2]};
    if (f.flags & 8) {
      if (f.x93 == 5) f.to[0] = HudPlayerTargetX(f.player);
      for (int k = 0; k < 3; ++k) p[k] = (f.to[k] - p[k]) * e + p[k];
    }
    if (f.flags & 0x20) s = (f.s1 - s) * e + s;
    p[0] += f.x6c, p[2] += f.x70;
    if (f.special == -1) {
      if (phase == 1)
        GameTextDraw(p[0], p[1], p[2], s, s, f.text_ptr ? f.text_ptr : f.text, f.style, f.r, f.g, f.b, f.alpha);
      continue;
    }
    if (phase != 0) continue;
    const bool plain = f.special == 0xE4 || f.special == 0xDC || f.special == 0xE0 || f.special == 0xEA ||
                       f.special == 0xEB;  // 80013070; the others 800272A0 with an alpha
    float alpha = 1.0f;  // DAT_801A533C
    if (!plain && (f.flags & 0x8000)) alpha = float(f.alpha) * 0.0078125f;  // DAT_801A5350
    const NuSpecial* sp = special(w, f.special);
    if (!plain && !(0.0f < alpha)) continue;
    if (!sp || !sp->inst || !NuSpecialExists(sp) || s == 0.0f) continue;
    float m[4][4];
    std::memset(m, 0, sizeof m);
    m[0][0] = m[1][1] = m[2][2] = s, m[3][3] = 1.0f;  // 8000DCE0
    rotate_order2(m, f.rx, f.ry, f.rz);  // 800D0374(m, 2, +0x7E, +0x80, +0x82)
    m[3][0] = p[0] * kScaleX, m[3][1] = p[1] * kScaleY, m[3][2] = p[2];
    camera_frame(m);  // x 80023D8C (8000D134)
    if (plain) NuSpecialDraw(*sp, m);
    else NuSpecialDrawAlpha(alpha, *sp, m);
  }
}

void HudStudsLost() {  // (800D407C)
  g_bar_show = 1.0f;   // DAT_801A51E8
  g_bar_b1c0 = 1.5f;   // DAT_801A51E4
  g_bar_timer = 1.0f;
}

void HudBarTimerSet(float t) { g_bar_timer = t; }

// 80141D64 (a fly-to item's tick, DAT_8040B1C8): it turns as the minikit count does: +0x80 = fmod(803E8394, 4) x
// 0.25 x 65536 (DAT_801AF1F4..FC), +0x7E = sin(2 x that) x 1820 (DAT_801AF200).
void minikit_turn(HudFlyer& f) {
  const std::uint32_t a = std::uint32_t(int(float(fmod_(g_clock_8394, 4.0f) * 0.25f) * 65536.0f));
  f.ry = std::uint16_t(a);
  f.rx = std::uint16_t(int(NuSin((a & 0xFFFF) << 1) * 1820.0f));
}

void HudMinikitPickup(const LevelWorld& w, const float pos[3]) {  // 8014165C
  if (!w.specials[0xEA].inst) return;  // world +0x1614
  const float to[3] = {0.0f, -0.75f + 0.075f, 1.0f};  // DAT_801AF140, DAT_80409AC4 + DAT_80409AD0, DAT_801AF144
  HudFlyerArgs().special = 0xEA;  // DAT_8040948C
  HudFlyerArgs().tick = minikit_turn;  // DAT_8040B1C8 (kept for the next items too)
  // (s0 1, or DAT_80409978 = 2.5 in a vehicle area, DAT_8040AFB8.)
  HudFlyerAdd(AreaFlag1() ? 2.5f : 1.0f, 0.25f, 1.0f, nullptr, pos, to, 0, 0, 0, 0x12D);  // DAT_80409ACC, DAT_80409ABC
  g_kits_timer = 1.0f + 1.0f;  // DAT_8040B1E0 = DAT_80409ABC + DAT_801AF144
  if (w.area >= 0) {  // DAT_804093C8
    std::uint8_t& have = g_progress[0x110 + w.area * 8 + 4];  // 803E03AC + area x 8
    const std::uint32_t rec = area_record(w);
    if (rec && have < gc::load<std::uint8_t>(rec + 0x33)) {  // 801DC0A7 + area x 0x68
      ++have;
      ++g_kits_level;  // DAT_8040B1A4
      // (With DAT_80408FE0: hint texts 0x25F at the first, 0x260 at the tenth (DAT_80409AC0, DAT_8040A794): 0 here.)
    }
  }
  EffectAt(LevelEffects(w), 0x11, pos);  // 800958F8(world +0x1B8, 0x11)
  SfxPlayName("MK-Pickup", pos);  // 8006DCD4
}
float HudPlayerTargetX(int player) { return (player >= 0 && player < 2) ? g_target_x[player] : 0.0f; }

// ---- The drawers the status screen (800DD1C8) shares ----
void HudIcon(const LevelWorld& w, float x, float y, float z, float scale, float a_icon, float a_back, int type,
             int back, bool show) {
  icon(w, x, y, z, scale, a_icon, a_back, type, back, show);
}
void HudIconThings(float x, float y, float z, float scale, float a_icon, float a_back, int type, int back, bool show) {
  g_icon_by_name = true;  // DAT_804094EC = 1
  icon_body(nullptr, x, y, z, scale, a_icon, a_back, type, back, show);
  g_icon_by_name = false;
}
void HudJediBar(const LevelWorld& w, float x, float y, float scale, float scale2, int have, int target) {
  jedi_bar(w, x, y, scale, scale2, have, target);
}
void HudKitsDraw(const LevelWorld& w, float show, float scale, int have, int total, int phase) {
  if (phase == 1) kits_text(show, scale, have, total);
  else kits_special(w, show, scale);
}
void HudCommas(const char* in, char* out) { commas(in, out); }

// 800D9264(x, y, z, sx, sy, sz, alpha, rx, ry, rz, special, order): a world special at a screen point (x x DAT_8040B098,
// y x DAT_8040B094, z), scaled (8000DCE0) and turned (800D0374(m, order, rx, ry, rz)), drawn with 800272A0 when alpha > 0
// and some scale is not 0. (Only order 0 with no turn is used here.)
void HudSpecialAt(const LevelWorld& w, int idx, float x, float y, float z, float sx, float sy, float sz, float alpha) {
  const NuSpecial* sp = special(w, idx);
  if (!(0.0f < alpha) || !sp || !NuSpecialExists(sp) || (sx == 0.0f && sy == 0.0f && sz == 0.0f)) return;
  float m[4][4];
  place(m, sx, sy, sz, x * kScaleX, y * kScaleY, z);
  NuSpecialDrawAlpha(alpha, *sp, m);
}

// 800D6F58(y, scale, show, value, set_target): the studs total: "%i" with commas (800E33CC) at (0, y), scale 0.5 x scale
// (DAT_80409500), orange (0xFF, 0xBF, 0), alpha show x 128; then each side a stud (specials DAT_80409510 / 14, both 0xDA
// in data, by the last stud in: 800D59F0) at x -/+ (text width / 2 (DAT_8040AF24) + 0.05 x scale), size 0.5 x scale x
// sin(show x 16384). With set_target the left x is DAT_80409518 (the fly-to target, +0x93 == 5) and the right one
// DAT_8040951C; without, the right stud is 0xDA at the kept DAT_8040951C. (Text in phase 1, studs in phase 0; the
// width is measured in both.)
void HudStudsTotal(const LevelWorld& w, float y, float scale, float show, int value, bool set_target, int phase) {
  char num[32], text[48];
  std::snprintf(num, sizeof num, "%i", value);  // DAT_801A5390
  commas(num, text);
  const float s = 0.5f * scale;  // DAT_80409500
  if (phase == 1) GameTextDraw(0.0f, y, 1.0f, s, s, text, 0, 0xFF, 0xBF, 0, unsigned(int(show * 128.0f)) & 0xFF);
  const float width = GameTextWidth(s, s, text);  // DAT_8040AF24
  const float size = float(double(0.5f * scale) * double(NuSin(std::uint32_t(int(show * 16384.0f)))));  // DAT_80409504
  if (w.specials[g_hub_icon[0]].inst) {
    const float x = -(width * 0.5f) - float(0.05 * double(scale));  // DAT_801A53A4, DAT_80409508
    if (set_target) g_target_x[0] = x;
    if (phase == 0) HudSpecialAt(w, g_hub_icon[0], x, y, 1.0f, size, size, size, 1.0f);
  }
  if (w.specials[g_hub_icon[1]].inst) {
    const float x = width * 0.5f + float(0.05 * double(scale));
    int idx = g_hub_icon[1];
    float keep = x;
    if (!set_target) idx = 0xDA, keep = g_target_x[1];
    g_target_x[1] = keep;
    if (phase == 0) HudSpecialAt(w, idx, x, y, 1.0f, size, size, size, 1.0f);
  }
}

// 800AAF44(y, scale, show, ...): the character grid: the hub table's characters (801D53C8, up to 0x3F) in rows of
// DAT_80409070 (14), 0.15 x scale apart (DAT_80409064), rows -0.2 x scale apart (DAT_80409068), centred on (0, y);
// each icon (800D6968, back 0xCA, depth 0.002, size 0.16 x scale) at alpha show (at most 1), or 0.25 x show with the
// question icon when not unlocked (801D56C8). Each slot's place is kept (803E808C / 803E8090) whatever show is. The
// 4th argument, a {type, flag} list (80095AF8 finds a type in it): with the 5th set its characters are left out (they
// are drawn elsewhere); without, the list's first two get back 0xC9 / 200 and pulse (0.375 + 0.125 x sin(flash clock
// x 0x10000)), the rest alpha 0.25. (All under DAT_80408F00 <= -0.1: no wipe.)
float g_grid_x[0x40] = {}, g_grid_y[0x40] = {};  // 803E808C / 803E8090
void HudCharGrid(const LevelWorld& w, float y, float scale, float show, const std::uint8_t* list, bool skip) {
  if (!(WipeValue() <= -0.1f)) return;  // (DAT_8019FE5C)
  if (1.0f < show) show = 1.0f;  // DAT_8019FE60
  int n = 0;
  while (kHubChars[n] != 0xFF && ++n < 0x40) {}
  if (n <= 0) return;
  const int cols = 14;  // DAT_80409070
  const float dx = 0.15f * scale, dy = -0.2f * scale;
  const int rows = n / cols + 1;
  y = float(double(y) - double(float(float(n / cols) * dy) * 0.5f));  // DAT_8019FE70
  const float half = float(float(cols - 1) * dx) * 0.5f;
  for (int r = 0; r < rows; ++r) {
    const float yy = y;
    y = yy + dy;
    float x = -half;
    for (int c = 0; c < cols; ++c) {
      const int i = r * cols + c;
      const float nx = x + dx;
      if (i < n) {
        g_grid_x[i] = x, g_grid_y[i] = yy;
        int type = kHubChars[i];
        if (0.0f < show) {  // DAT_8019FE74
          float a = 1.0f;  // DAT_8019FE60
          int back = 0xCA;
          int at = -1;
          if (list) {
            for (int k = 0; list[k * 2] != 0xFF; ++k)
              if (list[k * 2] == std::uint8_t(type)) {
                at = k;
                break;
              }
          }
          if (at != -1) {
            if (skip) {
              x = nx;
              continue;
            }
            if (at <= 1) {
              back = at == 0 ? 0xC9 : 200;
              a = NuSin(std::uint32_t(int(MenuFlashClock() * 65536.0f))) * 0.125f + 0.375f;  // DAT_8019FE7C / 80 / 84
            } else {
              a = 0.25f;  // DAT_8019FE78
            }
          }
          if (!CharUnlocked(type)) a = 0.25f, type = -1;  // DAT_8019FE78
          icon(w, x, yy, 0.002f, 0.16f * scale, a * show, a * show, type, back, true);  // DAT_8019FE88, DAT_804094D8
        }
      }
      x = nx;
    }
  }
}
bool HudGridPlace(int i, float& x, float& y) {
  if (i < 0 || i >= 0x40) return false;
  x = g_grid_x[i], y = g_grid_y[i];
  return true;
}

float HudStudsScale() { return g_b1d8; }
void HudStudsTimerSet(float t) { g_b0d0 = t; }

void HudHubStudsDraw(const LevelWorld& w, int phase) {  // 800D8038's call of 800D6F58
  // y = (DAT_804094D0 - DAT_804094D4) x sin(A6C4 x 16384) + DAT_804094D4 + DAT_8040950C; scale DAT_8040B1D8, show 1
  // (DAT_801A5468), the progress studs (DAT_803E049C), the fly-to targets set.
  const float s = NuSin(std::uint32_t(int(g_a6c4 * 16384.0f)));  // DAT_801A5494, 8000B080
  const float y = float(double(float(0.745f - 1.255f)) * double(s) + 1.255) + -0.005f;
  HudStudsTotal(w, y, g_b1d8, 1.0f, int(ProgressStuds()), true, phase);
  static int n = 0;  // (not in the original)
  if (std::getenv("LSW_TRACE_HUB_STUDS") && phase == 1 && (n++ % 30) == 0)
    std::fprintf(stderr, "[hud] hub studs total %u: show %.3f y %.3f scale %.3f timer %.2f\n", ProgressStuds(), g_a6c4, y,
                 g_b1d8, g_b0d0);
}
void HudBlinkReset() { g_clock_afa0 = 0.0f; }
float HudKitsShow() { return g_kits_show; }
// A world special at a screen point (x x DAT_8040B098, y x DAT_8040B094, z), scaled (8000DCE0), turned about y by
// 800D0374(m, 2, 0, yaw, 0), in the frame camera's frame, drawn with 80013070 (800D8B70's info icon).
void HudSpecialTurned(const LevelWorld& w, int idx, float x, float y, float z, float s, std::uint32_t yaw) {
  const NuSpecial* sp = special(w, idx);
  if (!sp || !NuSpecialExists(sp)) return;
  float m[4][4] = {};
  m[0][0] = s, m[1][1] = s, m[2][2] = s, m[3][3] = 1.0f;
  rotate_order2(m, 0, yaw, 0);
  m[3][0] = x * kScaleX, m[3][1] = y * kScaleY, m[3][2] = z;
  camera_frame(m);
  NuSpecialDraw(*sp, m);
}

// 800D93AC(x, y, z, sx, sy, sz, rx, ry, rz, special, order): a special at a screen point: scale, the rotations
// (800D0374), row 3 = (x x DAT_8040B098, y x DAT_8040B094, z), x the frame camera (80023D8C, 8000D134), drawn with
// 80013070. Nothing for a missing special (800130F4) or an all-zero scale (DAT_801A54F4). Order 2 only (the
// callers ported so far).
void HudSpecialRotated(const LevelWorld& w, int idx, float x, float y, float z, float sx, float sy, float sz,
                       std::uint32_t rx, std::uint32_t ry, std::uint32_t rz) {
  const NuSpecial* sp = special(w, idx);
  if (!sp || !NuSpecialExists(sp)) return;
  if (sx == 0.0f && sy == 0.0f && sz == 0.0f) return;
  float m[4][4] = {};
  m[0][0] = sx, m[1][1] = sy, m[2][2] = sz, m[3][3] = 1.0f;  // 8000DCE0
  rotate_order2(m, rx, ry, rz);
  m[3][0] = x * kScaleX, m[3][1] = y * kScaleY, m[3][2] = z;
  camera_frame(m);
  NuSpecialDraw(*sp, m);
}

// 800E2220(x, show, have, total): a minikit count: "%i/%i" (801A59C8) at (x, -0.595 (DAT_80409380)), scale 0.5
// (DAT_80409AD4), pink (0xFF, 0, 0x7F), alpha show x 128; and the mini_kit_pickup special (world +0x160C, 0xEA) at
// (x, -0.595 + 0.075 - -0.045 (DAT_80409AD0 / AD8), 1), scale 0.25 (DAT_80409ACC) x sin(show x 16384), turning once
// in 4 s about y (fmod(803E8394, 4) x 0.25 x 65536) and rocking about x by sin(2 x that) x 1820 (800D93AC, order 2).
// The port splits it: the text in the text phase, the model in the 3D one.
void HudKitsCountText(float x, float show, int have, int total) {
  char buf[128];
  std::snprintf(buf, sizeof buf, "%i/%i", have, total);
  GameTextDraw(x, -0.595f, 1.0f, 0.5f, 0.5f, buf, 0, 0xFF, 0x00, 0x7F, unsigned(int(show * 128.0f)) & 0xFF);
}
void HudKitsCountModel(const LevelWorld& w, float x, float show) {
  const std::uint32_t ang = std::uint32_t(int(float(fmod_(g_clock_8394, 4.0f) * 0.25f) * 65536.0f)) & 0xFFFF;
  const std::uint32_t rx = std::uint32_t(int(NuSin(ang << 1) * 1820.0f)) & 0xFFFF;
  const float s = 0.25f * NuSin(std::uint32_t(int(show * 16384.0f)));
  HudSpecialRotated(w, 0xEA, x, (-0.595f + 0.075f) - -0.045f, 1.0f, s, s, s, rx, ang, 0);
}
namespace {
float g_cd_scale = 1.0f, g_cd_alpha = 0.0f;  // DAT_80409558 / DAT_8040955C
}  // namespace

void HudCountdownSet(float scale, float alpha) { g_cd_scale = scale, g_cd_alpha = alpha; }
void HudCountdownPulse(float scale) { g_cd_scale = scale; }

void HudCountdown(int value, int pulse, int reset) {  // 800D7ED8
  if (reset) {
    g_cd_scale = 1.0f, g_cd_alpha = 0.0f;  // DAT_801A541C / 5420
    return;
  }
  if (pulse) g_cd_scale = 2.0f;  // DAT_801A5424
  const float step = g_frame_dt + g_frame_dt;
  if (1.0f < g_cd_scale) {
    g_cd_scale -= step;
    if (g_cd_scale < 1.0f) g_cd_scale = 1.0f;
  } else if (g_cd_scale < 1.0f) {
    g_cd_scale += step;
    if (1.0f < g_cd_scale) g_cd_scale = 1.0f;
  }
  if (WipeValue() != -0.1f) return;  // (the rest only with no wipe: DAT_80408F00 == DAT_801A5428)
  if (g_cd_alpha < 1.0f) {
    g_cd_alpha += step;
    if (1.0f < g_cd_alpha) g_cd_alpha = 1.0f;
  }
  char text[16];
  std::snprintf(text, sizeof text, "%d", value);  // DAT_801A5418
  const float s = 0.75f * g_cd_scale;             // DAT_80409554
  GameTextDraw(0.0f, 0.6125f, 1.0f, s, s, text, 0, 0xFF, 0, 0xFF, unsigned(int(g_cd_alpha * 128.0f)) & 0xFF);
}

void HudKitsFoundReset() { g_kits_found = 0; }  // (800C910C)

}  // namespace lsw
