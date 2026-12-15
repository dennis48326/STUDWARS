// Port of the fade specials (802DA1F8; 800CC500 / 800CBD6C). See fade_specials.hpp.
#include "game/fade_specials.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "game/camera.hpp"
#include "game/force.hpp"
#include "game/level.hpp"

namespace lsw {

namespace {

NuSpecial g_sp[kFadeSpecials];  // 802DA1F8
// 803EB044 / 48 / 4C: Retake_F's platform1..3 (the Force record whose blowup 801276E4 found; -1 none).
int g_platform[3] = {-1, -1, -1};
// 803EAD24 / 803EAD30 (Retake_F's ray2a / ray3a).
NuSpecial g_ray[2];

bool trace() {
  static const bool on = std::getenv("LSW_TRACE_FADE") != nullptr;  // test hook (not in the original)
  return on;
}

// 80013890: the same special (both handles' object, or both handles' instance, set and equal).
bool same(const NuSpecial& a, const NuSpecial& b) {
  return a.inst != nullptr && a.inst == b.inst;
}

}  // namespace

void FadeSpecialsClear() {
  for (NuSpecial& s : g_sp) s = NuSpecial{};
  g_platform[0] = g_platform[1] = g_platform[2] = -1;
  g_ray[0] = g_ray[1] = NuSpecial{};
}

NuSpecial& FadeSpecial(int i) { return g_sp[i]; }

void FadeSpecialsHide() {  // 800CC500
  for (NuSpecial& s : g_sp)
    if (NuSpecialExists(&s)) NuSpecialSetVisible(s, 0);  // 800130F4 / 80013200(sp, 0)
}

void FadeSpecialsRetakeF(const int platform_rec[3], const NuSpecial& ray2a, const NuSpecial& ray3a) {
  for (int i = 0; i < 3; ++i) g_platform[i] = platform_rec[i];
  g_ray[0] = ray2a;
  g_ray[1] = ray3a;
  if (trace())
    std::fprintf(stderr, "[fade] Retake_F: platform records %d %d %d, ray2a %d, ray3a %d\n", g_platform[0], g_platform[1],
                 g_platform[2], NuSpecialExists(&ray2a) ? 1 : 0, NuSpecialExists(&ray3a) ? 1 : 0);
}

void FadeSpecialsDraw(const LevelWorld& w) {  // 800CBD6C
  // The fade range: Retake_F (world +0x198 = 0x28) 1.0 .. 2.0 (DAT_80409424 / 28), else 0.5 .. 2.0 (8040941C / 20).
  const bool retake_f = w.level == 0x28;
  const float near_d = retake_f ? 1.0f : 0.5f;
  const float far_d = 2.0f;
  const float* eye = GameCamera().mtx[3];  // 803E01F4
  for (int i = 0; i < kFadeSpecials; ++i) {
    NuSpecial& s = g_sp[i];
    if (!NuSpecialExists(&s)) continue;  // 800130F4
    if (retake_f) {
      // ray2a waits for platform2's record, ray3a for platform3's: hidden again (80013200(sp, 0)) and not drawn
      // while the record is neither done nor released (+0x20 & 0x101 == 0). No blowup: drawn.
      int plat = -2;
      if (same(s, g_ray[0])) plat = 1;
      else if (same(s, g_ray[1])) plat = 2;
      if (plat != -2) {
        NuSpecialSetVisible(s, 0);
        const int rec = g_platform[plat];
        const auto& objs = ForceObjects();
        if (rec >= 0 && rec < int(objs.size()) && (objs[rec].flags & 0x101) == 0) continue;
      }
    }
    float m[4][4];
    NuSpecialMatrix(s, m);  // 800133FC (the 0x40 bytes copied)
    const float dx = m[3][0] - eye[0], dy = m[3][1] - eye[1], dz = m[3][2] - eye[2];
    const float d = std::sqrt(dx * dx + dy * dy + dz * dz);  // 8000CCA4
    float a = 0.0f;  // DAT_801A4EB0
    if (near_d <= d) {
      a = 1.0f;  // DAT_801A4EB4
      if (d < far_d) a = (d - near_d) / (far_d - near_d);
    }
    if (trace()) std::fprintf(stderr, "[fade] special %d: distance %.3f alpha %.3f\n", i, d, a);
    if (0.0f < a) NuSpecialDrawAlpha(a, s, m);  // 800272A0
  }
}

}  // namespace lsw
