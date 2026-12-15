// lego pickups.c (ngc_obj\..\pickups.c, 8013CBAC..8013F0AC): the level's pick-ups. A level's "<base>.cns" places up
// to 256 of them (studs: silver 10, gold 100, blue 1000; hearts; minikits), sorted by type; the world keeps them
// (+0x714, 0x40 bytes each) with a list and a count per type (+0x71C.. / +0x734..). At each mode start they all
// come back but those the level's state record says were taken (803EB190 + entry +0x45 x 0x1D8). A player who
// touches one takes it (8013E34C): studs fly to the player's counter (a HUD fly-to item, counted on arrival),
// a heart gives a hit point, a minikit flies to the minikit count.
#pragma once
#include <cstdint>

namespace lsw {

struct LevelWorld;
struct Creature;
struct Part;

struct Pickup {                // 0x40 bytes
  float pos[3] = {};           // +0x00
  float taken_at[3] = {};      // +0x0C (where it was taken)
  Pickup* below = nullptr;     // +0x18 (the pick-up it stands on: the file's index in its type's list)
  Pickup* above = nullptr;     // +0x1C
  float floor = 0.0f;          // +0x20 (the file's floor height)
  float base_y = 0.0f;         // +0x24 (its rest height, the bob's centre)
  float timer = 0.0f;          // +0x28 (flag 2: its life; it blinks for the last 2 s)
  float respawn = 0.0f;        // +0x2C (taken: counts down, then it is back)
  std::uint16_t angle = 0;     // +0x30 (random at the mode start; turns with flag 8)
  std::uint16_t x32 = 0, x34 = 0;  // +0x32 / +0x34 (the shadow's floor angles)
  std::int16_t flag_id = -1;   // +0x36 (types with flag 1: shown only once 803EAF84[id] is set)
  std::uint8_t flags = 0;      // +0x38 (1 kept at its height, 2 timed, 4 shown, 8 turns, 0x10 bobs (with 1))
  std::uint8_t active = 0;     // +0x39
  std::int8_t x3a = 0;         // +0x3A
  std::uint8_t x3b = 0;        // +0x3B (LocatedCollectable 8012D56C: 1 given up (no path link found from any node),
                               //   2 its path link found (+0x3D = the link's first node); 0 again when a thrown stud
                               //   rests, 8013CA3C)
  std::uint8_t x3d = 0;        // +0x3D
  std::uint8_t drawn = 0;      // +0x3C (80013070's answer: in view last frame)
  std::int8_t type = -1;       // +0x3E (-1 none)
  std::uint8_t room = 0xFF;    // +0x3F (its portal room, 8001E430)
};

struct PickupSet {
  Pickup recs[256];            // +0x714 (0x4000 bytes)
  Pickup dyn[64];              // +0x718 (0x1000 bytes; zeroed at each mode start; thrown studs that came to rest
                               //  (8013CA3C), the next at +0x750 up to DAT_80408888 = 32)
  Pickup* list[6] = {};        // +0x71C..+0x730: each type's first record
  int count[6] = {};           // +0x734..+0x748
  int total = 0;               // +0x74C
  int dyn_next = 0;            // +0x750
};

// 8013EF38 (800CAEC0, without level flags 0x5000): "<base>.cns" read (8013D550, version 9).
void PickupsLoad(LevelWorld& w);
// 8013DB18 (800B9E4C after a world start): the types' sizes (from their specials), every pick-up back (a random
// angle, its room), the taken ones from the level's state record off again, the rest heights (8013D9FC).
void PickupsModeStart(LevelWorld& w);
// 8013C620 (800CB8F0, the world start), when the world has pick-ups (+0x710 == 0): every pick-up in the six types'
// lists on (+0x39 = 1, flags |= 0x1C: shown, turning, bobbing; +0x2C = 0), and the draw range DAT_80409A08 = 16
// (DAT_801AEC64), or 128 (DAT_801AEC60) in area 3 (DAT_804093C8, the pod race). Not the 64 dynamic ones.
void PickupsWorldStart(const LevelWorld& w);
// 8013DE58 (800CCAFC at the level's end): the taken ones into the level's state record.
void PickupsStore(const LevelWorld& w);
// A level's state record (803EB190 + entry +0x45 x 0x1D8, world +0x1B4; cleared by 800C910C), the parts kept.
struct LevelState {
  std::uint64_t creatures = 0;         // +0x08: record creatures (+0x208 0x400) gone (+0x40C 3) at the level's end (800AB8C8)
  std::uint64_t taken[4] = {};         // +0x50: pick-ups taken (8013DE58)
  std::uint16_t kits = 0;              // +0x70: minikits
  std::uint64_t obstacles[4] = {};     // +0x78: obstacles done (80105C74)
  std::uint8_t chains[0x40] = {};      // +0x98: the chains' steps (world +0x250, 80105C74)
  std::uint64_t force_done[4] = {};    // +0xE0: Force records done (+0x20 & 0x101, 801205AC)
  std::uint64_t broken[6] = {};        // +0x110: Force records ever broken (80120EF8, by +0xAC)
  std::int16_t stack[8][8] = {};       // +0x140 + i x 0x12: each Force area's stack, bottom first (entry +0x00's low half)
  std::uint8_t stack_n[8] = {};        // +0x150 + i x 0x12: its length
  bool visited = false;                // +0x1D0 bit 31 (800CB8F0)
};
// World +0x1B4: the world's level state record, null when its entry's +0x45 is -1 or above 0x11.
LevelState* LevelStateOf(const LevelWorld& w);
// 803EB190 + i x 0x1D8 +0x70: the level state record i's taken minikits (the area's i-th level).
std::uint16_t PickupsLevelKits(int i);
// 803EAF84 (0x80 flags, cleared by 800CB8F0): set by level code to show the flag-gated pick-ups.
void PickupFlagsClear();
void PickupFlagSet(int id);
// The level state records (803EB190 + i x 0x1D8): 800C910C (from 800C9238, an area change) clears them all;
// 800CB8F0 (a world start) sets the level's record +0x1D0 bit 31 (visited).
void LevelStatesClear();
void LevelStateVisit(const LevelWorld& w);
bool LevelStateVisited(int i);
bool PickupFlag(int id);
// 8013F0AC(id): the minikits (type 5) gated by flag id, active (+0x39): a burst each (800958F8(world +0x1B8,
// 0x12, pos)), then "MK_Appear" once at their average position.
void PickupsAppear(int id);
// 8009FB78: 8013E4DC on the lists of types 0, 1, 2, 4, 5 and the 64 others: lives, turns, bobs, sparkles.
void PickupsUpdate(const LevelWorld& w, float dt);
// 800A0474 (after the bolts): 8013EA90 on the same lists, the minikits between the default lights (8013FB08)
// and the level's again (8013FA74).
void PickupsDraw(const LevelWorld& w);
// The current world's list of a type (world +0x71C + type x 4) and its count (+0x734 + type x 4); null with none.
Pickup* PickupTypeList(int type, int* count);
// 800D197C, per creature: 8013EFD8 (the studs count's scale eased to 1 at 3/s), then for a player (+0x20C
// 0x1000000) alive and not busy 8013E34C (the first pick-up touched is taken), else AI +0x144 = 1.
void CreaturePickups(Creature& c, float dt);

// 8013CBAC(f1 (unused), scale, kill_y, studs, hearts, pos, normal, player, target, random): the studs (at most
// 0x7D000, split into blue / gold / silver: greedily, or with random at random) and hearts thrown out as parts
// (part.c) from pos, each with a scatter velocity (800B8BD4) about the normal. Studs that come to rest become
// timed pick-ups (8013CA3C); a creature that touches one in flight takes it (800B9164). player (0 / 1, else -1)
// gets DAT_8040AFD8[player] += 0.1 per stud. target: only the two-player vehicles' branch (DAT_8040AFB8) reads it.
void PickupsSpawn(float scale, float kill_y, int studs, int hearts, const float pos[3], const float* normal,
                  int player, Creature* target, int random);
// 8013EDCC: whether a kill gives a heart (1 / 0): the players' missing hit points less the hearts in flight,
// + 8 (9 from difficulty 6) - the difficulty, capped at their total, x2 on level 0x49 / x3 in area 10, as the
// odds out of their total.
int PickupsHeartsForKill();
// 8013DF98 / 8013E8F8 for a pick-up that is not one of the lists' (a part): studs of a type (0..2) taken at pos;
// a heart taken at pos.
void PickupStudsTakenAt(const float pos[3], int type, Creature& c);
// Part callbacks shared by the hearts and the flying Lego pieces (80120AEC, 80120EF8, 800D3C18):
// 8013F1B0 (stop: life 5 s, 2.5 unless special id 0xE8), 8013F1DC (draw filter: blinks in the last 2 s / 1 s),
// 8013F24C (hit the ground: "LegoSingle" by speed, at most every 0.1 s, not in area 10).
void PartLifeStop(Part& p);
int PartLifeBlink(Part& p);
void PartPieceLand(Part& p);
// 8009FB78 after the parts: DAT_80409A28 (8013F24C's cooldown) and DAT_80409A2C (8013C7F0's) run down.
void PickupsCooldownsTick(float dt);
// 8009FB78 (each frame, early): DAT_8040AFD8 / AFDC = 0.
void PickupsThrownShareReset();
void PickupHeartTakenAt(Creature& c, const float pos[3]);

// The world slots (not in the original's shape): the original keeps this module's per-level data in the world
// record (two of them, PTR_DAT_80409410 / 80409414); the port keeps it in globals and moves it to and from a
// stash per world slot when the current world changes (load_level). Reset = the state before a load.
void PickupsWorldSwitch(int from, int to);
void PickupsWorldReset();
// 8013EFD8: the player's studs count scale (AI +0x144) back toward 1 at 3 a second (DAT_801AEDD0 / D4), by dt
// (DAT_80408E9C). (CreaturePickups runs it first; the paused game update runs it alone.)
void PickupsCountScale(Creature& c, float dt);

// 800C9238's end: the progress block (803E0298, 0x210 bytes) copied to 803EA890, the area's state at its entry.
void ProgressSnapshot();
// 800C910C(area, 1) (main, after the level loop, with DAT_804090E0: the area quit or restarted): the level states
// cleared (as LevelStatesClear), then the area's progress record (803E03A8 + area x 8) and each of its levels'
// minikit words (803E02A8 + level x 2, the levels listed by the area record's +0 (count +0x3A)) back from the
// snapshot, and DAT_8040B104 = 0.
void ProgressRestoreArea(int area);

}  // namespace lsw
