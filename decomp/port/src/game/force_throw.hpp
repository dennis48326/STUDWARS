// The Force throw: a Jedi AI (Dooku in Dooku_C, Maul in Maul_F / Maul_A) lifts a Force object and throws it at a
// player as a part. The script action UseForce (80134574) names the objects and sets the AI pad's 0x2000; the jedi
// control callbacks (800FCD28 / 800FDA20) run 800F5C34 every frame; the part's remove callback 800B97DC plays the
// level's effects; RemoveThrownForceObjects (80139C90) removes the parts in flight.
#pragma once
#include <string>
#include <vector>

namespace lsw {

struct Creature;
struct Part;

// 800F5C34(c, force_pressed): the pick (state -1 / flag 4 / 7 / 8, on the ground, an AI with a known enemy) and the
// throw (state 0x16: once its anim plays, +0x714 runs down from 2; at 1 the part leaves).
void ForceThrow(Creature& c, bool force_pressed);
// UseForce (80134574): the action (ctx +0x40 the free-play press timer). Returns 1 when done.
int ForceUseAction(Creature& c, float& timer, const std::vector<std::string>& args, bool first);
// RemoveThrownForceObjects (80139C90): every alive part with the remove callback 800B97DC removed (80074880(p, 0)).
int ForceThrowRemoveAll();
// 800B97DC's parts (800B6BBC's second kind of target).
bool PartIsForceThrow(const Part& p);
// Maul_F's throw_object1..3 (803EAD24 / 30 / 3C), from level_cbs.
const struct NuSpecial* MaulThrownObject(int i);

}  // namespace lsw
