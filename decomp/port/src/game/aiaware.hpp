// Who the AI creatures notice and fight (part 41): 80128D58's side lists, 8008FCD0's near table, 80127FF8's
// awareness and opponents, 8012CD28.
#pragma once

namespace lsw {

struct AiSys;
struct Creature;

// At the AI load (80086A04): the pass's cursors (aisys +0x1378 / +0x1379, a fresh record) and lists.
void AIAwareReset();
// 80095038(0x1098, ai, alloc) (800CAEC0, every level load) -> world +0x2E0: the 0x218-byte header cleared (the near
// table +0x08, the pair +0x208 / +0x20C, +0x210 DontRaycastLOS) before the 0x40 creature records of 0x1098 bytes (the
// port's array is game-wide, creature.cpp). The header is the world's own: kept per world slot.
void AIAwareHeaderCreate();
void AIAwareWorldSwitch(int from, int to);
void AIAwareWorldReset();
// 80128D58's start (before the creatures' scripts): the goodies / baddies lists (players, then +0x208 0x400
// creatures), the creatures the AI runs on and their awareness masks OR-ed; each one's +0x244.
void AIAwareBegin(AiSys& s);
// DAT_804099B4: the creatures AIAwareBegin listed on neither side (+0x208 bit 4: wildlife and the like).
int AINeutralCount();
// 80128D58's per-creature part (after its script): +0x1A0 0x40000 (in the list) and the opponent dropped when it
// is no longer live or listed.
void AIAwareMark(Creature& c);
// 80128D58's end: 8008FCD0, the crowd (80088CD8, or 8008911C on level flag 0x20, each ending in 80088AAC), then
// 80127FF8.
void AIAwareEnd(float dt);
// 80128D58's per-creature part before 8008794C: an AI pad (no NuPad) cleared, +0xEF0 = 0, +0xF24's 0x8000000 /
// 0x1800 cleared and 0x800000 moved to 0x400000.
void AIPrepare(Creature& c);
// 80128D58's per-creature part after 8008794C: the AI's buttons (attack 0x40 when close and facing the
// opponent, SetDefensive blocks, the weapon drawn while engaging (+0xF24 0x18000000) and put away after; types
// 1, 0xF and 0x43's own).
void AIButtons(Creature& c, float dt);
// The near table's bit: c senses o (world +0x2E0 +0x08).
bool AISenses(const Creature& c, const Creature& o);
// 800CC284(c, i): c's character flags (entry +4) hold category i's mask (801D63A4), except Jedi / JediBaddie for
// type 0x4A. Categories: 0 Jedi, 1 JediBaddie, 2 Blaster, 3 ZipUp, 4 HighJump, 5 Teleport, 6 Astromech, 7 Protocol.
bool CreatureCategory(const Creature& c, int i);
// 801D63C4[i]: the category names (null outside 0..7).
const char* CategoryName(int i);
// 800CC284(c, 0): the character's flag 8 (but not type 0x4A).
bool CreatureFlag8(const Creature& c);
// 8012CD28(a, a + 0x90): a player hit something.
void AIPlayerAttacked(Creature& a);
// 8012CD28(a, pos): the attacker and where (a bolt's position).
void AIPlayerAttackedAt(Creature& a, const float pos[3]);
// DontRaycastLOS (8013C030): the near table's line-of-sight test off (on = true) or back on.
void AIDontRaycastLOS(bool on);
// 800D05E0's part: the others' awareness / ignore bits of a creature taken out.
void AIAwareForget(const Creature& c);
// DAT_80408D04: the baddies listed by the last 80128D58 (its count at the end, given to 8008FCD0).
int AIBaddieCount();

}  // namespace lsw
