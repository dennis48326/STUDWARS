// lego main.c 8009E8B4 (port). See frame_end.hpp.
#include "game/frame_end.hpp"
#include "platform/pc_frame.hpp"

#include "game/character.hpp"
#include "game/gamemenu.hpp"
#include "game/letterbox.hpp"
#include "game/level.hpp"
#include "game/main.hpp"
#include "game/music.hpp"
#include "game/screen_mtls.hpp"
#include "game/force.hpp"
#include "game/sfx.hpp"
#include "lsw/port.hpp"
#include "nu2/ngc_mtl.hpp"
#include "nu2/nurndr.hpp"

#include <cstdio>
#include <cstdlib>

namespace lsw {
namespace {

float g_level = 0.0f;   // DAT_8040AF74
float g_target = 0.0f;  // DAT_8040AF88
bool g_frozen = false;  // DAT_80408F20
bool g_menu_was = false;  // DAT_80408F24 (the menu flag last frame)
int g_copy = 0;         // DAT_80408F2C

// Inputs the port does not have (their values here):
constexpr int kLoad = -1;             // DAT_8040AF64: a load under way (-1: never here)
// The screen wipe (8009DAE8 / 8009DC18 / 8009DCE8 / 8009E310).
float g_wipe = 1.0f;       // DAT_80408F00: the wipe's value, -0.1 (DAT_8019EB20) = none, 1 = the screen covered (1.0 in .sdata)
float g_wipe_speed = 0.0f; // DAT_80408F04: its speed per second
int g_wipe_hold = 0;       // DAT_80408F08: 1 the frame the value reaches 1, then counted down
std::uint32_t g_wipe_bits = 1;       // DAT_80408F0C: the direction, one of 1 / 2 / 4 / 8 at random (1 in .sdata)
std::uint32_t g_wipe_prev_bits = 1;  // DAT_80408F10: the last direction (the next one differs; 1 in .sdata)
bool g_wipe_flag = false;  // DAT_80408F14: the frozen frame slides off (8009E310) instead of the black bars
bool g_wipe_snap = false;  // DAT_80408F18: the next level starts with no wipe
bool g_wipe_skip = false;  // DAT_80408F1C: the bars not drawn for one frame
constexpr bool kNoFrozenDraw = false; // DAT_80408F54 (no writer: 0)
constexpr bool kNoFadeDraw = false;   // DAT_80408F50 (no writer: 0)
bool g_minicut_wipe = false;          // DAT_80408ECC: set by 8011D78C with the minicut wipe (flag 0x1000; never cleared)
constexpr bool kDebugNoFreeze = false;  // DAT_80408EB4: only toggled from itself in 800A0844 (0)

bool trace() {
  static const bool on = std::getenv("LSW_TRACE_FRAME_END") != nullptr;  // (not in the original)
  return on;
}

}  // namespace

void ScreenLevelSet(float level, float target) { g_level = level, g_target = target; }
void ScreenLevelTarget(float target) { g_target = target; }
float ScreenLevel() { return g_level; }
float ScreenLevelTargetValue() { return g_target; }
void FrameWipeFlagSet(bool on) { g_wipe_flag = on; }

float WipeValue() { return g_wipe; }
bool WipeHold() { return g_wipe_hold != 0; }
bool WipeFlag() { return g_wipe_flag; }
bool WipeSnap() { return g_wipe_snap; }
void WipeSnapSet(bool on) { g_wipe_snap = on; }
void WipeSkipDraw() { g_wipe_skip = true; }
void WipeSet(float v) { g_wipe = v; }

void WipeMinicut() {  // 8011D78C's wipe_out (minicut flag 0x1000)
  g_wipe = 1.0f;         // (DAT_801ACA84)
  g_copy = 2;            // DAT_80408F2C
  g_wipe_speed = -1.0f;  // (DAT_801ACAA8)
  g_minicut_wipe = true; // DAT_80408ECC
  g_wipe_flag = true;    // DAT_80408F14
  SfxPlayName("WipeScreen", nullptr);  // 8006DCD4
}

// 8009DAE8: a new direction (1 << (rand >> 14), not the last one); speed 2 (DAT_8019E9F8). A level change within
// the area, or any change from a level with flag 0x4000 (the status screens), or a mode change, covers the screen at
// once (value 1, DAT_8019E9FC) and marks the next start for the frozen frame's slide (F14); from a 0x4000 level to
// the credits (0x7D) the next start snaps (F18), to 0x7B neither. A level change to another area (or from area -1)
// runs the bars in from -0.1.
void WipeStart(int level, int next, int mode_next, int area) {
  do {
    int r = int(GameRand());
    if (r < 0) r += 0x3FFF;
    g_wipe_bits = 1u << ((r >> 14) & 0x3F);
  } while (g_wipe_bits == g_wipe_prev_bits);
  g_wipe_prev_bits = g_wipe_bits;
  g_wipe_speed = 2.0f;
  const bool status = (Level(level).flags() & 0x4000) != 0;
  if (mode_next == -1) {
    if (next == -1) return;
    if ((area == -1 || Level(next).area() != area) && !status) return;
  }
  if (status) {
    if (next == 0x7D || next == 0x7B) {
      g_wipe = 1.0f;
      g_wipe_flag = false;
      g_wipe_snap = next == 0x7D;
      return;
    }
  }
  g_wipe_snap = false;
  g_wipe_flag = true;
  g_wipe = 1.0f;
}

// 8009DC18: value += speed x dt within -0.1 (DAT_8019EA04) .. 1 (DAT_8019EA00); the hold is 1 on the frame it
// reaches 1 from below, else counted down; at either end the speed is 0 (DAT_8019EA08); reaching -0.1 from above
// clears F14.
void WipeClock(float dt) {
  const float was = g_wipe;
  g_wipe = g_wipe_speed * dt + g_wipe;
  if (1.0f < g_wipe) g_wipe = 1.0f;
  else if (g_wipe < -0.1f) g_wipe = -0.1f;
  if (was < 1.0f && g_wipe == 1.0f) g_wipe_hold = 1;
  else if (g_wipe_hold != 0) --g_wipe_hold;
  if (g_wipe == -0.1f || g_wipe == 1.0f) g_wipe_speed = 0.0f;
  if (g_wipe == -0.1f && -0.1f < was) g_wipe_flag = false;
}

// main 800A0844 at a mode start: with no snap, the wipe opens from 1 at -2 a second (DAT_8019EB84) when neither the
// icons (DAT_80408F30) nor F14 are set, else at -1 (DAT_8019EB80) with the sound "WipeScreen" unless a minicut runs
// (DAT_8040AFAC); with the snap, none (-0.1, speed 0) and the snap cleared.
void WipeModeStart(bool icons, bool minicut) {
  if (!g_wipe_snap) {
    g_wipe = 1.0f;  // (DAT_8019EB6C)
    if (!icons && !g_wipe_flag) {
      g_wipe_speed = -2.0f;
    } else {
      g_wipe_speed = -1.0f;
      if (!minicut) SfxPlayName("WipeScreen", nullptr);  // 8006DCD4
    }
  } else {
    g_wipe_speed = 0.0f;  // (DAT_8019EB74)
    g_wipe_snap = false;
    g_wipe = -0.1f;  // (DAT_8019EB7C)
  }
}

// main 800A0844's frame: F1C skips the bars for one frame (and is cleared); else with no F14 and a value above -0.1
// the black bars (8009DCE8).
void WipeFrameDraw() {
  if (g_wipe_skip) {
    g_wipe_skip = false;
    return;
  }
  if (g_wipe_flag || !(-0.1f < g_wipe)) return;
  // 8009DCE8. H = 0xE00 (224 x 16), W = 0x2800 (640 x 16) (the int conversions' magic DAT_8019EA10); the bar is the
  // value's share of the screen with a 0x166 (22.4) high / 0x400 (64) wide gradient (80025DEC: corner colours top
  // left, top right, bottom left, bottom right; 0x80000000 black, 0 clear) at its edge, solid 0xFF000000 behind
  // (80025C38), material DAT_8040AF6C. Direction 4 / 8 vertical, 1 / 2 horizontal; growing (speed above 0) and
  // shrinking come from opposite sides. With the value at 0 or more the solid part is drawn again (as the original).
  const float v = g_wipe;
  const bool grow = 0.0f < g_wipe_speed;  // (!(F04 <= 0))
  const bool again = 0.0f <= v;
  FadeRect r[3];
  int n = 0;
  int sx = 0, sy = 0, sw = 0x2820, sh = 0xE20;  // the second solid rectangle (iVar7 / iVar10 / iVar9 / iVar8)
  auto solid = [&](int x, int y, int wd, int ht) { r[n++] = FadeRect{x, y, wd, ht, {0xFF000000u, 0xFF000000u, 0xFF000000u, 0xFF000000u}}; };
  auto edge = [&](int x, int y, int wd, int ht, std::uint32_t c0, std::uint32_t c1, std::uint32_t c2, std::uint32_t c3) {
    r[n++] = FadeRect{x, y, wd, ht, {c0, c1, c2, c3}};
  };
  if ((g_wipe_bits & 3) == 0) {
    if ((g_wipe_bits & 0xC) != 0) {
      const float H = float(0xE00);
      // Bit 8 grows from the bottom (top bar while shrinking), bit 4 the other way.
      const bool top = (g_wipe_bits & 4) == 0 ? !grow : grow;
      if (top) {
        sh = int(v * H);
        solid(0, 0, 0x2820, sh);
        edge(0, sh, 0x2820, 0x166, 0x80000000u, 0x80000000u, 0, 0);
      } else {
        const float f = (1.0f - v) * H;
        sy = int(f);
        sh = 0xE00 - sy;
        const int y = int(f - float(0x166));
        solid(0, y + 0x166, 0x2820, 0xE00 - (y + 0x166));
        edge(0, y, 0x2820, 0x166, 0, 0, 0x80000000u, 0x80000000u);
      }
    }
  } else {
    const float W = float(0x2800);
    const bool left = (g_wipe_bits & 1) == 0 ? !grow : grow;
    if (left) {
      sw = int(v * W);
      solid(0, 0, sw, 0xE20);
      edge(sw, 0, 0x400, 0xE20, 0x80000000u, 0, 0x80000000u, 0);
    } else {
      const float f = (1.0f - v) * W;
      sx = int(f);
      const int x = int(f - W * 0.1f);  // (DAT_8019EA18)
      sw = 0x2800 - sx;
      solid(x + 0x400, 0, 0x2800 - (x + 0x400), 0xE20);
      edge(x, 0, 0x400, 0xE20, 0, 0x80000000u, 0, 0x80000000u);
    }
  }
  if (again) solid(sx, sy, sw, sh);
  if (trace()) std::fprintf(stderr, "[wipe] %ld bars: value %.3f speed %.1f bits %u, %d rects\n", PcFrameCount(), v, g_wipe_speed, g_wipe_bits, n);
  FadeRectsDraw(r, n);
}


void ScreenLevelTick(float dt) {  // 800B3980's tail
  if (g_level <= g_target) {
    if (g_target <= g_level || (g_level += dt) <= g_target) return;
  } else {
    g_level -= dt;
    if (g_target <= g_level) return;
  }
  g_level = g_target;
}

bool FrameFrozen() { return g_frozen; }
void FrameEndRequestCopy(int v) { g_copy = v; }

// DAT_8040A628 / A62C: the frame's two clear colours (0x80BBGGRR), set each game update by 800B594C.
std::uint32_t g_clear_colours[2] = {};

void FrameSetClearColours(const LevelWorld& w) {  // 800B594C (its colour part)
  const std::uint8_t* e = w.entry ? w.entry->raw : nullptr;
  if (!e || w.level == kLevelTitles || (w.entry->flags() & 0x4000) || ScreenLevel() < 1.0f || w.level == kLevelCredits) {
    // 800B5948 (empty); the fade colours DAT_80409178..8C x a factor (the titles' DAT_8040B0BC, the credits'
    // DAT_8040B0E4 with DAT_8040B060 3, the status screen's 1 - 2 x 801DCFA0 below 0.5, else 1). Those colours are
    // only written by 800B9B6C, with DAT_801A19CC = 0: every channel 0, whatever the factor.
    g_clear_colours[0] = g_clear_colours[1] = 0x80000000u;
  } else {
    // The entry's two colours: +0x5C / +0x5E / +0x60 and +0x5D / +0x5F / +0x61.
    g_clear_colours[0] = std::uint32_t(e[0x60]) << 16 | std::uint32_t(e[0x5E]) << 8 | 0x80000000u | e[0x5C];
    g_clear_colours[1] = std::uint32_t(e[0x61]) << 16 | std::uint32_t(e[0x5F]) << 8 | 0x80000000u | e[0x5D];
  }
}
std::uint32_t FrameClearColour() { return g_clear_colours[0]; }

namespace {
// 8009E310: the frozen frame (material A, the frame texture) over the rectangle (-32, -12) 0x2834 x 0xE28 (1/16
// units) with UVs 0..1 (DAT_8019EA64 / EA68), cut to the value's share on the side the direction gives: bit 8 keeps
// the top (v1 = value, height value x 0xE08), bit 4 the bottom (v0 = 1 - value), bit 2 the left (u1 = value, width
// value x 0x2814), bit 1 the right (u0 = 1 - value). Its edge strip (80027690, colours DAT_8019EA24..60) is an empty
// function in this build. 80027868 draws the quad at colour 0x80808080; 80027564 ends it.
// (Port.) The quad FrameEnd queues for the frame's immediate stream (FrameEndDraw): 0 none, 1 the frozen frame
// (8009E6FC), 2 the slide (8009E310's 80027868).
int g_pending = 0;
float g_slide_uv[4];
int g_slide_rect[4];

void wipe_slide() {
  if (!NuRndrBegin()) return;  // 800274BC(-1) (always 1)
  NuRndrEnd();  // 80027564 (bookkeeping first: the quad is drawn by FrameEndDraw)
  float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
  int x = -0x20, y = -0xC, wd = 0x2834, ht = 0xE28;
  const float v = g_wipe;
  if ((g_wipe_bits & 3) == 0) {
    if ((g_wipe_bits & 0xC) != 0) {
      if ((g_wipe_bits & 4) == 0) {
        v1 = v;
        ht = int(v * float(0xE08));
      } else {
        const float s = 1.0f - v;
        y = int(s * float(0xE08));
        ht = 0xE08 - y;
        v0 = s;
      }
    }
  } else if ((g_wipe_bits & 1) == 0) {
    u1 = v;
    wd = int(v * float(0x2814));
  } else {
    const float s = 1.0f - v;
    x = int(s * float(0x2814));
    wd = 0x2814 - x;
    u0 = s;
  }
  if (trace()) std::fprintf(stderr, "[wipe] %ld slide: value %.3f bits %u: (%d, %d) %d x %d\n", PcFrameCount(), v, g_wipe_bits, x, y, wd, ht);
  g_pending = 2;  // 80027868 (FrameEndDraw)
  g_slide_uv[0] = u0, g_slide_uv[1] = v0, g_slide_uv[2] = u1, g_slide_uv[3] = v1;
  g_slide_rect[0] = x, g_slide_rect[1] = y, g_slide_rect[2] = wd, g_slide_rect[3] = ht;
}
}  // namespace

// Where these quads run: material A is not a dynamic material, so 80027868 -> 800374C8 appends them to the frame's
// immediate stream 801B143C, which 80025A70 runs (80012A1C) after every layer of the frame's records, in call order:
// so after the world and the 2D layer, before the dim (8009E7DC) and 800D8038's immediate draws. The port draws them
// at that point (the main frame calls FrameEndDraw after the layers): drawn at once in FrameEnd, the world drawn
// later covered them (the wipe's slide never showed).
void FrameEndDraw() {
  const int k = g_pending;
  g_pending = 0;
  if (trace() && k) std::fprintf(stderr, "[wipe] %ld draw: %s\n", PcFrameCount(), k == 1 ? "frozen frame" : "slide");  // (not in the original)
  if (k == 1) FrozenFrameDraw();  // 8009E6FC
  else if (k == 2)
    FrameTextureQuad(g_slide_uv[0], g_slide_uv[1], g_slide_uv[2], g_slide_uv[3], g_slide_rect[0], g_slide_rect[1],
                     g_slide_rect[2], g_slide_rect[3]);
}

void FrameEnd() {  // 8009E8B4
  g_pending = 0;
  const int menu = MenuCurrent();  // 800B2ED4
  if (g_frozen) {
    if (1.0f <= g_level) {
      NuRndrClear(0x300, 0);  // 8002765C
    } else {
      // DAT_8040A628 == DAT_8040A62C -> 8002765C(0xF00, DAT_8040A62C), else 80027668(0xF00): the same registers
      // passed on, the clear with DAT_8040A628. Either way: DAT_8040A628.
      NuRndrClear(0xF00, FrameClearColour());
      if (!kNoFadeDraw) FadeDraw(1.0f - g_level);  // 800B4A88: the fade's draw
    }
  }
  if (g_copy != 2) {
    if (!g_wipe_flag || g_wipe <= -0.1f || 0.0f <= g_wipe_speed || !ScreenMaterialsMade()) {
      if (g_frozen && ScreenMaterialsMade() && !kNoFrozenDraw) g_pending = 1;  // 8009E6FC: the frozen frame (FrameEndDraw)
    } else {
      wipe_slide();  // 8009E310: the frozen frame slides off
    }
  }
  if ((PauseActive() && !g_menu_was) || g_copy != 0) {
    NuVideoRequestFrameCopy();  // 80037170
    ScreenDimSet(0.0f);         // DAT_8040A63C = DAT_8019EAA8 (8009E7DC's dim)
    if (PauseActive()) MusicFreeze();  // 8006E00C
    if (g_copy != 1) g_frozen = true;
    if (g_minicut_wipe) LetterboxSet(0.0f);  // DAT_8040993C
  }
  if (!PauseActive() && g_menu_was) {
    g_frozen = PauseActive();
    MusicUnfreeze();  // 8006E094
  }
  g_menu_was = PauseActive();
  // Frozen next frame: a load (kLoad, never), the status screen next (0x7E), the credits next unless coming from
  // area 0x14, the hub map next from a world whose area record has flag 4, or the screen level strictly between
  // 0 and 1. Else a menu 2..11 keeps the old value (1 while the menu flag is set), any other 0.
  const int next = GameNextLevel();  // DAT_804093B0
  const LevelWorld* w = CurrentWorld();
  bool frozen = false;
  if (kLoad != -1) frozen = true;  // (with DAT_8040AF90 / 80409944 / 8040AF94)
  else if (next == kLevelStatus) frozen = true;
  else if (next == kLevelCredits && GamePrevArea() != 0x14) frozen = true;
  else if (next == kLevelMap && w && w->area != -1 && (AreaFlags(w->area) & 4)) frozen = true;
  else if (0.0f < g_level && g_level < 1.0f) frozen = true;
  else if (unsigned(menu - 2) < 10) frozen = PauseActive() ? true : g_frozen;
  g_frozen = frozen;
  if (kDebugNoFreeze) g_frozen = false;
  g_copy = 0;
  if (trace() && g_frozen) std::fprintf(stderr, "[frame_end] frozen (next %d, level %.3f, menu %d)\n", next, g_level, menu);
}

}  // namespace lsw
