// The fade specials (802DA1F8: 8 special handles, 0xC each). A level's start fills some: Retake_F (800BD7BC) ray2a /
// ray3a, Kamino_C (800BEE34, not ported) fade_window, Map_E (800C7DB4) fade_window1..3. The world start clears them
// (800CB8F0's 80155D54(802DA1F8, 0, 0x60)) before the level start callback, then hides each one found from the
// scene's own render (800CC500); the level draw (800A0474 -> 800CBD6C) draws them itself, faded in with the
// distance from the camera's eye.
#pragma once

#include "nu2/nuspecial.hpp"

namespace lsw {

struct LevelWorld;

constexpr int kFadeSpecials = 8;
// 800CB8F0's 80155D54(&DAT_802DA1F8, 0, 0x60), and 803EB044 (0x40 bytes: Retake_F's platform blowups).
void FadeSpecialsClear();
NuSpecial& FadeSpecial(int i);  // 802DA1F8 + i x 0xC
// 800CC500: each fade special found (800130F4) hidden from the scene render (80013200(sp, 0)).
void FadeSpecialsHide();
// 800CBD6C (the level draw, after 800CC9CC; not during a flag-2 minicut, DAT_8040AFE0).
void FadeSpecialsDraw(const LevelWorld& w);
// Retake_F's start (800BD7BC) records: DAT_803EB044 / 48 / 4C = the blowups of the Force records platform1..3
// (8012724C / 801276E4; here the record index, -1 when the record or its blowup is missing), and its own copies
// of ray2a / ray3a (803EAD24 / 803EAD30) that 800CBD6C compares with (80013890).
void FadeSpecialsRetakeF(const int platform_rec[3], const NuSpecial& ray2a, const NuSpecial& ray3a);

}  // namespace lsw
