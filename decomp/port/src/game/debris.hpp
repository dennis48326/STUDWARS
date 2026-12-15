// TT's particle system (gamelib debris.c, ngc_obj): the effect records from .ptl files (8006A6C8), the effect name
// tables (800911D0: the global one DAT_80408F74 and the level's at world +0x1B8), their spawn calls (800958F8 /
// 80095A44 / 800959D4) and the particles: pools, instances, spawning (8005F114 / 8005F254 / 8005FF74), the clocks
// and wheel (80062FF8). Not ported yet: the per-frame particle work (80061454, 8005DA6C, 800622F0), placed
// emitters (80064E6C) and the draw (80060F58 / 8005D6E4 / 8005D8BC).
#pragma once
#include <cstdint>

namespace lsw {

struct LevelWorld;
struct NuPortalSet;

// An effect record (DAT_80408400 + i x 0x418; DAT_804083FC[i] points to it, i = the effect id, 1..0xFF). Fields by
// their offset in the original record; only the loader's meaning is known so far.
struct PtlRecord {
  char name[16] = {};     // +0x000
  std::uint8_t kind = 0;  // +0x010: the load kind (6 read as 1)
  std::int8_t slot = 0;   // +0x011: the file slot (0 general, 1 char, 2.. level)
  std::int16_t x12 = 0;   // +0x012: particles (80069ACC)
  std::int16_t x14 = 0;   // +0x014: the rate (per second)
  float x18[5] = {};      // +0x018 .. +0x028 (+0x1C / +0x20 on, +0x24 off: 80069ACC)
  std::uint8_t x2c = 0, x2d = 0, x2e = 0, x2f = 0;  // +0x02E: the priority class (2 / 3 / 7)
  float x30 = 0, x34 = 0, x38 = 0, x3c = 0, x40 = 0, x44 = 0;
  float x48 = 0, x4c = 0, x50 = 0, x54 = 0;
  float x58 = 0, x5c = 0, x60 = 0;
  float x64 = 0, x68 = 0, x6c = 0;
  float x70[14] = {};     // +0x070 .. +0x0A4 (+0xA4 = x70[13]: the life, 80069ACC)
  std::int16_t xa8 = 0;
  std::uint8_t xaa = 0, xab = 0;
  float xac[5] = {};      // +0x0AC .. +0x0BC
  struct Colour { float t = 0; std::uint8_t c[4] = {}; } colours[8];  // +0x0C0 (8 bytes each; +3 stays 0)
  float x100[8][2] = {};
  float x140 = 0, x144 = 0, x148 = 0, x14c = 0;
  float x150[8][2] = {};
  float x190[8][2] = {};
  float x1d0 = 0, x1d4 = 0;
  float x1d8[8][2] = {};
  float x218[8][2] = {};
  float x258[8][2] = {};
  float x298 = 0, x29c = 0, x2a0 = 0, x2a4 = 0;
  std::int32_t x2a8 = 0;  // +0x2A8 (a pool entry given back by 8006B03C; set elsewhere)
  float x2ac[8][2] = {};
  std::uint8_t x2ec = 0, x2ed = 0, x2ee = 0, x2ef = 0;
  float x2f0 = 0, x2f4 = 0, x2f8 = 0;
  float x2fc = 0, x300 = 0, x304 = 0;
  float x308[8][2] = {};
  float x348[8][2] = {};
  float x388[8][2] = {};
  std::int16_t x3c8[8] = {};  // +0x3C8: -1 each at load
  // +0x3D8: four sounds {sfx, ?, ?}: the sfx id from 8006DDC4 (by name over the 800-entry table 803B6E04).
  struct Sfx { std::int32_t id = -1, a = 0, b = 0; char name[17] = {}; } sfx[4];
  std::int16_t x408 = 0, x40a = 0;
  float x40c = 0, x410 = 0, x414 = 0;
};

// A placed emitter (803AC5B8 + i x 0x54, 0x200 of them; the level .ptl's second part).
struct PtlEmitter {
  float pos[3] = {};          // +0x00
  std::int32_t effect = -1;   // +0x0C (800633A4 by +0x24 in the file's slot)
  std::int32_t state = -1;    // +0x10: -1 free, 99999 not started, else the particle instance
  std::int16_t x14 = 0, x16 = 0, x18 = 0, x1a = 0;
  std::int16_t x1c = 0;
  float x20 = 0;
  char name[16] = {};         // +0x24
  std::int32_t x34 = 0, x38 = -1;
  float x3c = 0;
  std::int16_t x40 = 0, x42 = 0;
  float x44 = 0;
  float x48 = 0.9f;
  std::int16_t x4c = 0;
  std::int16_t priority = 30000;  // +0x4E
  std::uint8_t x50 = 0;
  std::int8_t slot = 0;           // +0x51
};

// 800911D0's table: {count +0, size +4, entries +8 of 0x14 {effect id or -1, name}}.
struct EffectTable {
  int named = 0;  // +0x0
  int size = 0;   // +0x4
  struct Entry { std::int32_t id = -1; char name[16] = {}; };
  Entry entries[0x100];
};

// 8005CDF4: the record list emptied but for record 0 (801BAFC0, "null"), the particle pools made.
void DebrisInit();
// 8006B1E0 (800CA018): the emitters freed, every slot unused.
void DebrisClearSlots();
// 8006A6C8(path, kind, scene): load a .ptl into a slot (kind 0 -> slot 0, 5 -> 1, else the first free of 2..7;
// kinds 1 / 2 (6 = 1) also read the placed emitters). The slot, or -1.
int DebrisLoad(const char* path, int kind, const NuPortalSet* portals = nullptr);
// 8006AE9C + 8006B03C: a slot's emitters and records freed.
void DebrisFreeSlot(int slot);
// 800633A4: the effect id of a name, first in the given slot, then general (0) / char (1); -1.
int DebrisFind(const char* name, int slot);
const PtlRecord* DebrisRecord(int id);
// 800911D0(.., 0x100, 0x42, 801DE70C names, slot): the 0x42 game names, then every loaded record's.
void DebrisBuildTable(EffectTable& t, int slot);
// DAT_80408F74 (800CA018) and world +0x1B8 (8010BC60; +0x5E0 the level .ptl's slot).
EffectTable& DebrisGlobalTable();

// 800CA018's part: stuff\general.ptl (kind 0) and stuff\char.ptl (kind 5), then the global table.
void DebrisBootLoad();
// 8010BC60: world +0x5E0 = "<base>.ptl" (kind 1) when it exists, +0x1B8 = its table.
void DebrisLevelLoad(LevelWorld& w);
// 800CBF60's part: the level .ptl's slot freed, then every other level slot (2..7) in one-world play.
void DebrisLevelFree(LevelWorld& w);
// The world's +0x1B8 table (nullptr before 8010BC60).
const EffectTable* LevelEffects(const LevelWorld& w);

// 8009587C(table, name): the index of the first entry from +0 (named) on whose name matches, ignoring case; -1.
int EffectFind(const EffectTable* t, const char* name);
// 800958F8(table, id, pos): one burst of the entry's effect (80063E14 -> 8005F114). 1 when the entry has one.
int EffectAt(const EffectTable* t, int id, const float pos[3]);
// The table entry's effect (entry +0 word), -1 none (or out of the table).
int EffectId(const EffectTable* t, int id);
// 80095A44(table, id, pos, count, vel): count particles moving at vel (or still) (80063F80 -> 8005F254).
int EffectParticles(const EffectTable* t, int id, const float pos[3], int count, const float* vel);
// 800959D4(table, id, pos, count, a, b): 80063E40 -> 8005FF74.
int EffectTrail(const EffectTable* t, int id, const float pos[3], int count, int a, int b);
// 80095750(rate, dt) / 800957E0(rate, dt): particle counts for a frame (whole part + a random 1/65536 chance).
int EffectCount(float rate, float dt);
int EffectCountPerFrame(float rate, float dt);

// 800649FC: the frame time (DAT_804083C8).
// 8006AD0C(slot): the slot's placed emitters not yet running (state 99999) get instances: effect by name
// (800631DC), position, matrices, times, command, hit settings, area, portal room. From 800CB8F0 and 8010B5F0.
void DebrisStartEmitters(int slot);
// 8006497C: the current area (DAT_8040840C): instances with their own area (+0x270, from the .ptl) other than it
// are stopped / not drawn (0 = every area). 1 from 8010B5F0 and from 8011D78C with no cut playing; a playing
// minicut's slot render group (8011D6A4).
void DebrisSetCurrentArea(int area);
// 8010B5F0 (each new mode): the level .ptl's emitters started (8006AD0C), DAT_8040840C = 1 (8006497C).
void DebrisNewMode(const LevelWorld& w);
// The level .anm: effects (and sounds) on animated scene specials. 80066328 empties the table (boot); 80065C14 loads
// a file for a scene (its slot, -1); 8006638C turns a slot on (each new mode, 8010B5F0); 800663D8 + 800663F0 free
// it (800CBF60); 80064E6C (dt 1.0) drives the specials' animations by mode and spawns the effects (8009FB78,
// after the scene update).
struct NuGScn;
void AnmInit();
int AnmLoad(const char* path, NuGScn* scene);
void AnmActivate(int slot);
void AnmFree(int slot);
void AnmUpdate(float dt);
void DebrisSetFrameTime(float dt);
// 80062FF8(paused): the clocks (game, and the always clock for records with +0x2ED 4), the wheel.
void DebrisUpdate(bool paused);
// 800A0474's particle part (after the blasts): pass 1 (80060F58) and a viewport flush (80027564), the node
// ratings and one sort step (8005D8BC / 8005D6E4), pass 0 and a flush (800275E0), pass 2 when class-7 blocks
// are in use (80064984). Each node's live particles become camera-facing quads in its class material's
// dynamic list. List 4 is drawn by the 2D pass (800D8038).
void DebrisDraw();
// 80060F58(.., 4) from the 2D pass 800D8038: list 4 (records with +0x2ED 4), matrices x the frame camera,
// the always clock. Only GENERAL.PTL's PANEL_TEST is in list 4, and nothing places or names it.
void DebrisDrawList4();
// 80063BCC (world start): the heat haze's pass may draw (DAT_80408428).
void DebrisHazeStart();

// Test hook (not in the original): LSW_TRACE_DEBRIS.
bool DebrisTrace();

// part.c's calls into the particles (part 69).
int DebrisFindEffect(const char* name);       // 80064A28: 800631DC(name, 0, 0)
float DebrisEyeDistance(const float p[3]);    // 80064A58: from the frame camera's eye
std::uint8_t* DebrisEmitterCommands();        // DAT_8038E7A0 (0x80 command bytes)
void DebrisInstStart(const float pos[3], int& id, int effect);  // 80060120
void DebrisInstStop(int& id);                                   // 8005EB80
// Particles that hurt (records with +0x2EE & 3): 80063A58(r, centre) gathers the instances whose trail spheres
// (80063834) or rings (800634E8) come within r of the centre; 80064B40 / 80064A94(r, yscale, p) the first
// gathered one holding p (-1 none). From 80109720.
int DebrisHazardsGather(float rad, const float centre[3]);
int DebrisHazardTrailAt(float rad, float yscale, const float p[3]);
int DebrisHazardRingAt(float rad, float yscale, const float p[3]);
void DebrisBurstAt(int& id, int effect, const float pos[3], int param);  // 80063E14
void DebrisInstSetMatrix(int id, const float m[4][4]);          // 800645CC
void DebrisInstSetMatrixAt(int id, const float m[4][4]);        // 80064670 (+ the origin = row 3)
void DebrisInstSetOrigin(float x, float y, float z, int id);    // 80064830
void DebrisInstClear274(const int& id);                         // 80063D78
void DebrisTrailSpawn(float dt, int effect, const float pos[3], int rate, int rz, int ry,
                      const float (*mata)[4]);                  // 800641F8
void DebrisInstPrewarm(float t, int id);                        // 800608E0
void DebrisInstSetMatB(int id, int z, int y, int x);            // 80064730 (nothing for -1)
float DebrisFrameTime();                                         // DAT_804083C8

}  // namespace lsw
