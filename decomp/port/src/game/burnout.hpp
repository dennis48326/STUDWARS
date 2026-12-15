#pragma once
// The renderer's burnout (bloom) setting: threshold / intensity / flare (DAT_8040B240..248), eased toward a target
// (DAT_8040B0B0..B8). Sources: the level entry's +0x8C..+0x94 (every level on the disc: 1, 0, 0) and, while a minicut
// with burnout_threshold= / intensity= / flare= (flag 0x800) is the active one, its +0x20..+0x28. 8010BC24 hands the
// values to 800282E4 (the renderer's setter), which is an empty function (blr) in this build, and only when the
// intensity is above 0: no level sets one, so nothing reads the result. Kept for the data flow.
namespace lsw {

struct LevelEntry;

// 8010BBD8(entry) (800CB8F0, the world start): current and target = the entry's, DAT_8040B0AC = 1 (snap next update).
void BurnoutWorldStart(const LevelEntry* e);
// 8010BC08(entry) (main loop 800A0844, after 800649FC): the target = the entry's.
void BurnoutSetTarget(const LevelEntry* e);
// 8010B464(entry, menu) (8009FB78, after 800CC0F8): with an active minicut, its values if it has flag 0x800, else the
// entry's; else DAT_8040B0AC set: snap to the target; else (not in a menu) each value eased toward its target by
// dt x 0.5 (DAT_801AA13C). DAT_8040B0AC cleared on every path.
void BurnoutUpdate(const LevelEntry* e, bool menu, float dt);
// 8010BC24 (800A0474, after 801410F4): intensity > 0 (DAT_801AA154) -> 800282E4(threshold, intensity, flare).
void BurnoutDraw();
// The current values (not in the original: a look for tests).
const float* BurnoutCurrent();

}  // namespace lsw
