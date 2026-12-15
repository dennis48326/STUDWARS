// The creatures' look-at and joint turns (part 158): 80103680 (a point to look at, by priority and timer),
// 800FB6B0 / 800FBB08 (the head turned toward it), 800FBF98 / 800FC1BC (info +0xCA / +0xCB joints eased in anim 6).
#pragma once

namespace lsw {

struct Creature;

// 80103680(hold, lo, hi, c, point, prio): key = the point's address (null: the look-at cleared). A new key takes
// over when none is set or prio >= the current one: time = hold + r, rest = r (r = lo..hi at random, 800B9ED4);
// the same key only copies the point again.
void CreatureLookAt(Creature& c, const void* key, const float point[3], float hold, float lo, float hi, int prio);

// The control callbacks' end (800FC72C / 800FCD28 / 800FDA20, and 801025A8 / 8010286C): +0x1083 = 0, the head
// (char flag 0x100000: 800FBB08, else 800FB6B0), then 800FBF98 and 800FC1BC.
void CreatureJointTurns(Creature& c, float dt);
// +0x1083 = 0, then 800FB6B0 / 800FBB08 only (the clone walker 801025A8: no cloak joints).
void CreatureHeadTurn(Creature& c, float dt);

}  // namespace lsw
