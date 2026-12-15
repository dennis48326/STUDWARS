// Pushers: objects that push creatures out of their box and switch their own terrain platform off for that
// creature's sweep (801031E0's list at 802E1D1C, 0x40 entries of 0x18 bytes).
#pragma once
#include "nu2/nuspecial.hpp"

namespace lsw {

struct Creature;

// 8010438C: the list emptied (after the creature pass, before the objects that fill it: 8009FB78).
void PushersClear();
// 8010439C(special, platform): one more (at most 0x40): the special, its centre in the world (800136CC through
// its matrix) and radius, the platform its object carries (-1 none). Filled by 8010682C (parts with flag 0x40)
// and 8012228C (Force records with a platform at +0x22, part 26); 8010682C: part 27.
void PushersAdd(const NuSpecial& sp, int platform);
int PushersCount();
// 801031E0: a pusher whose box (grown by +0x1EC + 0.1) the creature's box diagonal crosses pushes it out
// (+0x210 / +0x218, at most 2.0) and gives it its platform (+0x1090). Not for +0xF28 & 0x10000000.
void PushersApply(Creature& c);

}  // namespace lsw
