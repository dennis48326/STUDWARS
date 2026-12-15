// force.c: the Force objects (things a Jedi moves with the Force) and config.c's blowup records. Port.
//
// Level load (800CAEC0), unless the level entry has flags 0x5000 (world +0x57C = 1: no Force):
//   801271A0 (memory), 801270F8 -> 80127770 (the level's .for table, world +0x580), and later 80126FDC ->
//   8011F17C (the records, world +0x58C / +0x590). The config pass 801177C0 then reads the blowup records
//   (world +0x5D4 / +0x5D8), each tied to a Force object. Each mode start after a world start (800B9E4C with
//   DAT_80409158) runs 8011FCCC: the records rebuilt and reset, then 80105A04 links the obstacles' trigger
//   parts to them.
// The Force use (part 20): 800F3A84 (a player picks the nearest record and holds it), 8012228C (each record's
// state a frame, 80125108 while held), 801258B4 (+0xC0: drawn), 801269AC (the records a player may pick).
// The type 8 groups (part 22): 8012184C / 80123B34. The push (type 0x1A, 801220A8) and breaking (80120EF8):
// part 24. The slide areas (types 10, 0x14..0x18; world +0x594): part 25, 80123E98 / 80124438 / 80126A84 /
// 80126B44 / 80126BF0. Not ported: studs, sounds, rumble, camera, effects.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "nu2/nuspecial.hpp"

namespace lsw {

struct LevelWorld;
struct Creature;

// The .for table entry (0x50 bytes, world +0x580, at most 0x180; 80127770).
struct ForceEntry {
  int inst = -1;            // +0x00: the display-scene instance (80066498 by name, first 0x13 characters)
  int type = -1;            // +0x04 (6: counted in world +0x588)
  int param = 0;            // +0x08 (type 3: rounded down to tens)
  float f0C = 0, f10 = 0;   // +0x0C / +0x10 (version >= 2)
  std::uint32_t bits14 = 0; // +0x14: bytes read as bits 31, 30, 29, 28, 22 (v >= 3), 19 (v >= 15, else set),
                            //        18 (v >= 15), 17, 16 (v >= 16), 20 (v >= 12)
  float f18 = 0, f1C = 0, f20 = 0;  // +0x18..+0x20 (v >= 3; +0x1C <= 0 -> 0.4)
  int studs = 0;            // +0x24 (v >= 3): rounded down to tens, 0..100000
  std::uint8_t b28 = 0;     // +0x28 (v >= 3)
  float range = 3.0f;       // +0x2C (v >= 4: clamped 0.25..100)
  float f30 = 100.0f;       // +0x30 (v >= 11)
  std::uint32_t bits34 = 0; // +0x34: bits 31..28 (v >= 5), 27 (v >= 6), 26, 25 (v >= 7), 24 (v >= 14)
  float f38[3] = {};        // +0x38 (v >= 10)
  float f44 = 1.0f;         // +0x44 (v >= 13)
  float f48 = 0.0f;         // +0x48 (v >= 17)
  std::uint32_t top4C = 0;  // +0x4C bits 28..31 (v >= 18: a byte)
};

// A Force object (0xF4 bytes at world +0x58C).
struct ForceObj {
  const char* name = nullptr;  // +0x00: the instance's name
  NuSpecial sp;                // +0x04
  float pos[3] = {};           // +0x10: the special's position at build (its +0x30)
  std::uint16_t flags = 0;     // +0x20: 1 done, 2 (cleared by the reset), 0x100 (blowup parts: released),
                               //        4 a "b" part (+0x28), 0x200 (cleared when a decal is found), 0x4000 (set by the reset)
  std::int16_t platform = -1;  // +0x22: its terrain platform (the reset: 8005A5F8 of 800135B0's id), -1 none
  NuSpecial part_b;            // +0x28: type 0xB: "<prefix up to '_'>b", hidden until used
  NuSpecial shadow;            // +0x34: "<name>_shadow" (+0x40: its position)
  int entry = -1;              // +0x4C: the .for entry (index into ForceTable)
  float shadow_pos[3] = {};     // +0x40: the shadow's position at build
  float factor = 0.0f;         // +0x1C: the animation speed factor (eased toward +1 / -1 at 5 a second)
  float slide[3] = {};         // +0x50 / +0x54 / +0x58: the slide offsets (types 10, 0x14..0x18)
  float size[3] = {};          // +0x5C / +0x60 / +0x64: slide types: the special's box size (x / y / z)
  int area_next = -1;          // +0xB0: slide types: the record below it in its area's stack (-1 none)
  float t68 = 0.0f;            // +0x68: type 9 reset / type 0xB respawn timer (the entry's +0x20)
  int group = -1;              // +0x6C: type 8: the group (the entry's +8; world +0x598 + it x 0x210)
  float t70 = 0.0f;            // +0x70: the hit timer
  float range2 = 0.0f;         // +0x74: the entry's range squared (0.25..100, else 0.0625 / 10000)
  float cur[3] = {};           // +0x78: the drawn translation + the instance's sphere centre (+0xA0)
  float box_lo[3] = {}, box_hi[3] = {};  // +0x84 / +0x90: the special's box at +0x78's translation
  Creature* user = nullptr;    // +0xA8: the creature using it
  std::int16_t index = 0;      // +0xAC: the entry's index
  std::uint8_t studs_given = 0;  // +0xAF
  float tb8 = 0.0f;            // +0xB8
  std::int8_t bd = -1;         // +0xBD
  std::uint8_t be = 0;         // +0xBE
  std::uint8_t portal = 0xFF;  // +0xBF: the portal room of its position
  std::uint8_t drawn = 0;      // +0xC0: drawn this frame (801258B4)
  NuSpecial decal;             // +0xC4: "<name>_decal", hidden
  float decal_t = 0.0f;        // +0xD0: the decal's fade timer
  float half[3] = {};          // +0xD4: the box centre (at build: half the box size + its translation;
                               //        8012228C: the centre + the translation each frame)
  int snd_e0 = -1, snd_e4 = -1, snd_e8 = -1;  // +0xE0 / +0xE4 / +0xE8: sound ids (no sound table: -1)
};

// A blowup record (world +0x5D4, 0x24 + 0x10 x parts bytes; 801177C0).
struct BlowupPart {
  NuSpecial sp;                // +0x00 (a special, or for ,_obstacle_trigger / ,_force_trigger the record at +8)
  int obstacle = -1;           // (,_obstacle_trigger: an obstacle index)
  int force = -1;              // (,_force_trigger: a Force object index)
  std::uint8_t flags = 0;      // +0x0C: 1 ,off  2 ,on  4 ,_obstacle_trigger  8 ,_force_trigger
};
struct Blowup {
  int force = -1;              // +0x00: force_name=" (required)
  std::int16_t debris = -1;    // +0x04: deb_name=" (8009587C on world +0x1B8: an index)
  std::int16_t effect = -1;    // +0x06: part_effect_name=" (8010B6FC on world +0x1BC: a template)
  std::int16_t sfx = -1;       // +0x0C: sfx=" (8006B244: no sound table, -1)
  std::uint8_t flags = 0;      // +0x0B: 1 no_terrain, 2 sphere, 4 add_explosion, 0x14 add_push_explosion, 8 minikit
  float magnitude = 1.0f;      // +0x10 (magnitude=, only above 0)
  float player_speed = 0.0f;   // +0x14 (player_speed=)
  float gravity = -5.0f;       // +0x18 (gravity=)
  float within = 0.0f;         // +0x1C (add_within_bounds=, absolute)
  float radius = 0.75f;        // +0x20 (explode_radius=, absolute)
  std::vector<BlowupPart> parts;  // +0x24 (+0x0A the count)
};

bool ForceEnabled();                         // world +0x57C == 0
void ForceLoad(const LevelWorld& w);         // 801271A0 + 801270F8 (80127FBC, 80127770)
// World +0x5CC / +0x5D0 (801271A0): the two players' Force timer tables (0x180 floats; AI +0x81C, 800A489C).
float* ForcePlayerTimes(int player);
void ForceBuild(const LevelWorld& w);        // 80126FDC -> 8011F17C
void ForceClearPlayed();                     // 80126FDC after it: the records' sound flags cleared
// 80119B00 (after ForceBuild, always): the records' sounds from the config's "forcesfx_start" blocks:
// forcename=" then processsfx=" (+0xE0), completesfx=" (+0xE4), returnsfx=" (+0xE8).
void ForceSoundsConfigure(LevelWorld& w);
void ForceReset(const LevelWorld& w);        // 8011FCCC (the parts ported; ends with 80105A04)
// 801205AC (800CCAFC, the level's end; with the Force on, world +0x57C 0): the level state record's +0xE0 = the
// records done (+0x20 & 0x101), and per area (8, world +0x594 + i x 0x14) its stack from the top (+0x08, down by
// +0xB0) into +0x140 + i x 0x12 from slot count - 1 down (the entry's +0x00 low half), +0x150 + i x 0x12 = the count
// (+0x01). The reset 8011FCCC puts them back.
void ForceStoreState(const LevelWorld& w);
void ForceFree();
// 801275D4: the minikit blowups' "#" beacons (vehicle areas, the extra DAT_801D59D6: 0 on the disc).
void ForceMinikitBeacons();
void ForceWorldStart();                      // 800CB8F0's part: the records broken this visit forgotten
std::vector<ForceObj>& ForceObjects();
const std::vector<ForceEntry>& ForceTable();
// 8012724C: by name (case folded), or (special != null) the record holding that special; -1 none.
int ForceFind(const char* name);
int ForceFindSpecial(const NuSpecial& sp);
// Record m is record r or, when r is in a type 8 group, one of its members (80136240's test).
bool ForceRecordIn(int r, int m);
// Record r's type 8 group members (its +0x6C: the record pointers, count at +0x200); null when not in one.
const std::vector<int>* ForceGroupMembers(int r);
// 801276E4(world, rec, 0) found a blowup for the record (rec -1: false).
bool ForceHasBlowup(int rec);
// 80127518(blowup): the record's blowup parts with ,off / ,on (not obstacle / force triggers) whose special exists:
// shown by the record's released bit (+0x20 & 0x100), inverted for ,off (flag 1). No blowup (rec -1): nothing.
void BlowupPartsByRecord(int rec);
// 8012676C's test: record recs[0] is a slide (types 10, 0x14..0x18) whose area (entry +8, 0..0x7F) is full, and its
// stack, from the top (+8) down through +0xB0, is recs[count - 1], .., recs[0] (the records pushed in that order).
bool ForceAreaStackedInOrder(const int* recs, int n);
// Test only (not in the original): record rec put on its slide area's stack as 80126A84 does.
void ForceAreaTestPush(int rec);
// Slide area i (world +0x594 + i x 0x14, 0..7): full (+3), its stack's top record (+8, -1 none); a record's next one
// down the stack (+0xB0, -1 none or not a record).
bool ForceAreaFull(int area);
int ForceAreaTop(int area);
int ForceAreaNext(int rec);
// 80120AEC(b, pos, ref): a blowup record's effects at pos (debris effect +0x04, emitter +0x06, sound +0x0C) and
// each plain part (+0x24 + i x 0x10, low nibble of +0x0C clear) flying off as a Lego piece (80072410): random
// rotations about x, y, z; at pos, or (within > 0) at a random point of ref's box (80013618) inside the middle
// "within" of it, turned by ref's matrix (800133FC); velocity: a scatter of magnitude about (0, 1, 0) (800B8BD4),
// or ("sphere", flag 2) (0, 2 r, 0) turned about z and x at random; radii 0.075, the record's gravity, flags 0x90
// (0x491 no_terrain), callbacks 8013F24C / 8013F1B0 / 8013F1DC. (No push, unlike 80120EF8.)
void BlowupSpawn(const Blowup& b, const float pos[3], const NuSpecial& ref);
// 80120EF8(rec, effects, player): a record broken (from 80140504, the turrets).
void ForceBreak(int rec, bool effects, int player);
// 800F7B44's box for a Force record (the highlight, kind 0): the box centre (turned by the special's matrix) plus its
// translation, and the box's extents; a type 8 record whose group has a member with entry +0x14 0x20000: the union
// of the members' boxes about their average position. False for no record.
bool ForceObjHighlightBox(int rec, float centre[3], float ext[3]);

// The Force use (part 20).
// 80126C6C (from the level draw 800A0474, after the fade specials): each type 0xB record with a "b" part that
// is used (hidden, +0x20 & 0x100) draws its b part at its own drawn matrix this frame.
void ForceDrawBParts();
void ForceMarkDrawn();                       // 801258B4 (from the level draw 800A0474): +0xC0
void ForceNearby();                          // 801269AC (from 800D197C): the records a player may pick
void ForceUpdate(float dt);                  // 8012228C (from 8009FB78)
// 800F3A84(c, pressed & 0x80, held & 0x80, anim, can_use): from the control callbacks (the jedi's 800FCD28
// with can_use = type not 0x4A / 0x71; the generic 800FC72C for players with (0, 0, -1, 0)).
void ForcePlayerUse(Creature& c, int pressed, int held, int anim, int can_use);
void ForceCreatureReset(Creature& c);        // 80126F7C (+0x7EC bits set, +0x81C timers zeroed)
// 80125108: a record being used (the hold, each frame from the user; also from level code).
void ForceHold(int rec);
void ForceComplete(int rec);                 // 801268CC (force_complete): released, the user let go
// 8011FB44: a record made usable again (a chain's next link): -1 none, 0 a record, 1 a group (all of it).
int ForceRelease(int rec);
// The weapon's hits on Force objects (part 34, from 800F13BC):
// 801259FC(c, rec, p3, holder, mode): a record smacked (+0x20 |= 2, the hit timer, released / held by its bits).
// (holder: the holder record's first word, the bolt's owner, and its kind (+0xE4): the port passes them.)
void ForceSmack(Creature* c, int rec, int p3, int mode, Creature* holder = nullptr, int holder_kind = 0);
// 80125EA8: the nearest drawn record a weapon's points (r around each) touch inside lo..hi; -1 none.
int ForceWeaponHit(Creature* c, float r, const float (*pts)[3], int n, const float lo[3], const float hi[3], int p7,
                   int mode, Creature* holder = nullptr, int holder_kind = 0);
// 8012647C(platform): with the Force on, the first record not hit (+0x20 & 2), not of types 10 / 0x14..0x18, its
// hit timer +0x70 <= 0 and not animating (8001384C +0x50 >= 0, or none), on that terrain platform (+0x22); -1 none.
int ForceRecordOnPlatform(int platform);
// 80126584(max_d2, from, dir): a player's shot with no creature to aim at (800F87C4): with the Force on, the nearest
// record (by squared distance of +0x78 from `from`, below max_d2) that is drawn this frame (+0xC0), of an entry with
// +0x34 bit 0x20000000, not hit or done (+0x20 & 0x101), not hit-flagged (& 2), not of types 10 / 0x14..0x18, its hit
// timer +0x70 <= 0, not animating (8001384C +0x50 >= 0, or none), and inside a cone round dir by distance squared
// (below 0.25: 80 degrees (0x38E3), below 1: 50 (0x238E), else 20 (0xE38)); -1 none. The shot aims at its +0x78.
int ForceAimTarget(float max_d2, const float from[3], const float dir[3]);
std::uint32_t GameRand();                    // 800B9ED4 (DAT_80409134 = x 0x24CD + 1, 16 bits; seed 0x3039)

void BlowupsConfigure(LevelWorld& w);  // 801177C0 (blowup_start .. blowup_end)
const std::vector<Blowup>& Blowups();
int BlowupMinikits();                        // world +0x5DC

// The world slots (not in the original's shape): the original keeps this module's per-level data in the world
// record (two of them, PTR_DAT_80409410 / 80409414); the port keeps it in globals and moves it to and from a
// stash per world slot when the current world changes (load_level). Reset = the state before a load.
void ForceWorldSwitch(int from, int to);
void ForceWorldReset();
// 80103590(c, 0): a creature's special part ended: the Force record it uses (+0x620; a type-8 record: every record
// of its group, world +0x598 + group x 0x210) loses flags 0x1043, +0x6A0 / +0x6A4 / +0x7DA cleared, the state
// back to the plain one (+0x7DF = 0xFF), and the game camera blends over DAT_804097C0 (0.5 s) whoever it was.
void CreatureSpecialEnd(Creature& c);

// 801209A4(world): with the Force on, the blowups' special parts (not obstacle / force triggers): a minikit blowup's
// parts shown while its minikit is not found (world +0x1B4 +0x70 bit n, n = its minikit ordinal), and its record
// set done (+0x20 |= 0x101) when it is; other parts with ,off / ,on shown / hidden by ,off.
void BlowupsShow(const LevelWorld& w);
// 800B4DF0's end on Retake_F (DAT_804093AC 0x28): the force records platter1..8 get entry +0x34 |= 0x1000000;
// DAT_8040B114 / 118 = the groups of platter8 / goblet8 (+0x6C), DAT_8040B11C = the obstacle shutter3.
void ForceRetakeFSetup();

}  // namespace lsw
