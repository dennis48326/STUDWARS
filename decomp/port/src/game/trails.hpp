// The blade trails (8010A318 add, 8010AB90 age, 8010ACC0 draw, 8010B140 init, 8010BB08 clear): ribbons of points
// behind the saber blades, each point a pair (the blade's two locators) kept for the character's streak_time and
// joined to the next older one by cubic Bezier curves (2 x dt x 60 steps, at most 8).
#pragma once

#include <cstdint>

namespace lsw {

struct Creature;

// 8010B140(&DAT_80408F6C, .., "stuff\streak.pnt") from 800CA018: the pools (32 trails 802E9720, 128 points 802E2320),
// the two materials (DAT_8040A748 layer 0xF sort 500, DAT_8040A74C layer 0 sort 1; blend 1, z test, no z write,
// vertex colour, +0x111 0x90, +0xE0 5.0) and the texture stuff\streak.
void TrailsInit();
// 8010BB08 (800B9E4C): every trail and its points back to the free lists (the owners' slots are not cleared).
void TrailsClear();
// 8010AB90(dt) (8009FB78): a trail not added to this frame lets go of its owner's slot; per trail the points' timers
// run down until the oldest is out (then freed, one per frame); a trail without points is freed.
void TrailsUpdate(float dt);
// 8010ACC0 (800A0474, before 800B7F70): each trail as one triangle strip.
void TrailsDraw();
// 8010A318(time, p[6] (two points), colour (A << 24 | B << 16 | G << 8 | R), slot, material 0 / 1, owner): a point
// added at the head of the slot's trail (a new trail when the slot is empty).
void TrailAdd(float time, const float p[6], std::uint32_t colour, void** slot, int mtl, Creature* owner);

}  // namespace lsw
