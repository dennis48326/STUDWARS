// The jedi control callback's other Force moves (800FCD28 for every jedi but types 0x4A / 0x71 / 0x75; Yoda's
// 800FDA20 the same), run every frame before the throw (800F5C34) and the Force use (800F3A84):
// - 800F72B8 (character flag 4: Dooku): the Force lightning, a part flying from the caster's hands at the target that
//   the script action SetForceLightningTarget (8013C1F4) names (state 0x27);
// - 800F68D8: ForceFreeze, the script action (80138C90 -> 801034C4) that has a boss (Maul in Maul_F, Dooku in
//   Cruiser_C) hold a player still (state 0x22, the victim 0x23) and hit it;
// - 800F4E8C: a part held by the Force (state 0x21): the player picks the nearest part with flags 0x800A
//   (800B99D0); held, it is pulled toward its owner (the lightning ball goes back to Dooku) or ahead;
// - 800F5504: the player's Force grip (state 0x1F, the victim 0x20): the nearest AI in front within 1.25, hurt
//   when it hits a wall or after 0.8 s.
#pragma once

namespace lsw {

struct Creature;
struct Part;

// 800F72B8(c): state 0x27 (+0x7DB 1: after 1 s the part; 2: waiting for it to go), else a target (+0x654) starts it.
void ForceLightning(Creature& c);
// 800F68D8(c): the ForceFreeze hold (state 0x22) and its start (after 3 s drawing; 0.2 with a second pad player).
void ForceFreeze(Creature& c);
// 800F4E8C(c, pressed, held): the Force on a part (state 0x21).
void ForceLift(Creature& c, bool pressed, bool held);
// 800F5504(c, pressed, held): the Force grip on a creature (state 0x1F).
void ForceGrip(Creature& c, bool pressed, bool held);

// 801034C4(c, target): ForceFreeze's target (+0x650), unless c is already in state 0x22 or has one; hint 0x26B
// shown (outside free play, one pad player) when not yet seen.
void ForceFreezeSetTarget(Creature& c, Creature* target);

// 800B96A8(p, why): the lightning part's remove callback (also Jango's rocket's, from 80104534).
void ForceLiftPartRemove(Part& p, int why);

// 800B99D0(radius, mode, c, pos, flags): the nearest alive part not c's with all the flags; mode <= 0: by its
// velocity (within half its speed, 800D02E4), else within sqrt(mode).
Part* PartPick(float radius, float mode, const Creature* c, const float pos[3], unsigned flags);

// 800F7B44(c, idx): the Force highlight's fade and box (special idx: the Force's anim info +0xC0, else 0xF2).
void ForceHighlight(Creature& c, int idx);
// 800F78FC: its draw (from 800AA4A8 after the creature).
void ForceHighlightDraw(const Creature& c);

}  // namespace lsw
