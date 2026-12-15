// lego: the titles level's code (port). See titles.hpp.
//
// 800BB5A8 finds the scene's "title" special (the logo), keeps its matrix (803EAF44), takes it out of the
// scene's own draw and records a start position below it: x the same, y = 0, z half a unit nearer
// (802DA258..60). 800BB7CC draws it each frame: for the first 3 s of the mode the position eases from the
// start to the logo's own (sine, 0..90 degrees), and the alpha is the front end's fade (8040B0BC) x 8040B150
// x (1 - cos(8040B14C x 90 degrees)). 800BB6D8 eases 8040B14C toward 1 (no menu or menus 0, 1 and 4) or 0
// (other menus) and 8040B150 toward 1, both at 2 per second.
#include "game/titles.hpp"

#include "game/frontend.hpp"
#include "game/gamemenu.hpp"
#include "game/level.hpp"
#include "game/level_cbs.hpp"
#include "nu2/nugscn.hpp"
#include "nu2/nuspecial.hpp"

#include <cmath>
#include <cstdint>
#include <cstring>

namespace lsw {

namespace {

NuSpecial g_title;             // 803EAD24 (the first of the level's special records)
float g_title_mtx[4][4] = {};  // 803EAF44
float g_start[3] = {};         // 802DA258 / 802DA25C / 802DA260
float g_show = 0.0f;           // DAT_8040B14C
float g_fade2 = 0.0f;          // DAT_8040B150

constexpr float kPi = 3.14159265358979f;
float sin16(std::int32_t a) { return std::sin(float(a & 0xFFFF) * (2.0f * kPi / 65536.0f)); }  // 8000B080
float cos16(std::int32_t a) { return std::cos(float(a & 0xFFFF) * (2.0f * kPi / 65536.0f)); }  // 8000B144


// 2 per second toward the target, not past it (the pattern in 800BB6D8).
void ease(float& v, float target) {
  const float step = g_frame_dt + g_frame_dt;
  if (v < target) v = std::fmin(v + step, target);
  else if (v > target) v = std::fmax(v - step, target);
}

}  // namespace

void TitlesStart() {  // 800BB5A8
  LevelWorld* w = CurrentWorld();
  g_title = NuSpecial{};  // (800CB8F0 cleared the records before the callback)
  NuSpecialFind(w ? w->scene.get() : nullptr, &g_title, "title", 1);  // (803EAD24)
  g_show = 1.0f;  // DAT_801A1AC8
  if (NuSpecialExists(&g_title)) {
    NuSpecialMatrix(g_title, g_title_mtx);
    NuSpecialSetVisible(g_title, 0);
    g_start[0] = g_title_mtx[3][0];         // 803EAF74
    g_start[1] = 0.0f;                      // DAT_801A1ACC
    g_start[2] = g_title_mtx[3][2] - 0.5f;  // 803EAF7C - DAT_801A1AD0
  }
  g_fade2 = 1.0f;  // DAT_801A1AC8
}

void TitlesUpdate() {  // 800BB6D8
  if (NuSpecialExists(&g_title)) {
    const int menu = MenuCurrent();
    const float target = (unsigned(menu + 1) < 3u || menu == 4) ? 1.0f : 0.0f;  // DAT_801A1AD4 / AD8
    ease(g_show, target);
  }
  ease(g_fade2, 1.0f);
}

void TitlesDraw() {  // 800BB7CC
  if (!NuSpecialExists(&g_title) || !(g_show > 0.0f)) return;  // DAT_801A1ADC
  float m[4][4];
  std::memcpy(m, g_title_mtx, sizeof m);
  if (g_mode_time < 3.0f) {  // DAT_801A1AE0
    const float s = sin16(std::int32_t(g_mode_time / 3.0f * 16384.0f));  // x DAT_801A1AE4
    for (int k = 0; k < 3; ++k) m[3][k] = (g_title_mtx[3][k] - g_start[k]) * s + g_start[k];
  }
  const float c = cos16(std::int32_t(g_show * 16384.0f));
  NuSpecialDrawAlpha(g_frontend_fade * g_fade2 * (1.0f - c), g_title, m);  // 800272A0
}

void LevelTitlesStarted() { FrontEndStart(); }

bool RunLevelCallback(std::uint32_t addr) {
  switch (addr) {
    case 0x800BB5A8: TitlesStart(); return true;
    case 0x800BB6D8: TitlesUpdate(); return true;
    case 0x800BB7CC: TitlesDraw(); return true;
    default: return LevelCallbacksRun(addr);  // (the levels' own: level_cbs.cpp)
  }
}

}  // namespace lsw
