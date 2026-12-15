#include "game/burnout.hpp"
#include "game/level.hpp"
#include "game/minicut.hpp"
#include "lsw/port.hpp"

namespace lsw {

namespace {
float g_cur[3] = {};   // DAT_8040B240..248
float g_want[3] = {};  // DAT_8040B0B0..B8

void entry_values(const LevelEntry* e, float* v) {
  for (int k = 0; k < 3; ++k) v[k] = e ? bef32(e->raw + 0x8C + k * 4) : 0.0f;
}
void set_burnout(float, float, float) {}  // 800282E4: blr
}  // namespace

void BurnoutWorldStart(const LevelEntry* e) {  // 8010BBD8
  entry_values(e, g_cur);
  MinicutSetEndedActive();  // DAT_8040B0AC = 1
  entry_values(e, g_want);
}

void BurnoutSetTarget(const LevelEntry* e) { entry_values(e, g_want); }  // 8010BC08

void BurnoutUpdate(const LevelEntry* e, bool menu, float dt) {  // 8010B464
  if (const MinicutDef* d = MinicutActiveDef()) {  // DAT_8040AFB0 -> +8: the slot's record
    MinicutClearEndedActive();
    if (d->flags & 0x800) {
      for (int k = 0; k < 3; ++k) g_cur[k] = d->burnout[k];
    } else {
      entry_values(e, g_cur);
    }
    return;
  }
  if (MinicutEndedActive()) {
    MinicutClearEndedActive();
    for (int k = 0; k < 3; ++k) g_cur[k] = g_want[k];
    return;
  }
  if (menu) {
    MinicutClearEndedActive();
    return;
  }
  const float step = dt * 0.5f;  // DAT_80408E9C x DAT_801AA13C
  for (int k = 0; k < 3; ++k) {
    if (g_cur[k] < g_want[k]) {
      g_cur[k] += step;
      if (g_want[k] < g_cur[k]) g_cur[k] = g_want[k];
    } else if (g_want[k] < g_cur[k]) {
      g_cur[k] -= step;
      if (g_cur[k] < g_want[k]) g_cur[k] = g_want[k];
    }
  }
  MinicutClearEndedActive();
}

void BurnoutDraw() {  // 8010BC24
  if (0.0f < g_cur[1]) set_burnout(g_cur[0], g_cur[1], g_cur[2]);  // DAT_801AA154 = 0
}

const float* BurnoutCurrent() { return g_cur; }

}  // namespace lsw
