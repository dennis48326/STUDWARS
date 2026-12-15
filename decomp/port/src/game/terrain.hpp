// gameapi gamelib/terrain.c (8004C118 .. 8005A72C): terrain collision (the level's .ctr / .ter file).
//
// The functions are the decompile compiled over emulated console memory (gcmem.hpp, terrain_dec.inc);
// these are the port's entry points into them, with the bridges they need: the level's display scene
// (platform groups follow its instances' matrices) and the frame camera (80313268, which platforms are
// active).
#pragma once

#include <cstdint>

namespace lsw {

struct LevelWorld;

// 800A1D44's terrain part (with level flag 8): 8004C538(level, memory, end, 0, <base>, scene, 0, 0x1000,
// 0xC00, 0x100) (level 0x21: 0x100 / 0x100 / 0) loads <base>.ctr (else .ter) into the terrain arena.
// False when the level has none.
bool TerrainLoad(const LevelWorld& w);
// The world's terrain freed (800CBF60's part; the arena is reused by the next load).
void TerrainFree();
// 800CB8F0's terrain part: 8005A560 (reset), 8005A42C(world +0x1C4), 8004D4D0, 8004D600, 8005A8D4(1.0)
// (DAT_8040A600, the vertical move scale).
void TerrainLevelStart(const LevelWorld& w);
// 8009FB78: 8004D4D0 (platforms' old matrices) before the scene update, 8004D600 (platforms moved,
// active by the camera 80313268) after it.
void TerrainFrameBegin();
void TerrainFrameEnd();
bool TerrainActive();

// One creature move (800A76AC's call): terrain_80059300(step, radius, yscale, pos, delta, result, index,
// 0, 0, flags). pos is the collision centre (feet + height); delta is moved / slid in place.
struct TerrainSweepResult {
  std::uint8_t r0 = 0, grounded = 0;  // the creature's +0x1064 / +0x1065 (kept per creature)
  int platform = -1;                  // 8005A43C: the platform under it (-1 none) -> +0x282
  int contact = 0;                    // DAT_8040AE70: 0 none, 1 a wall with a surface record, 2 another
  int contacts = 0;                   // records in the contact list (8005A320)
  float contact_rec[7] = {};          // the last one (0x1C bytes) -> +0x638..+0x650
  float recs[8][7] = {};              // all of them (800A76AC's auStack_198, local_88 = contacts; 8 at most)
};
// cache_tol: 8005A8DC's value (DAT_804083AC: 0.01, or 0 for characters with flag 0x800), the gather
// cache's tolerance.
void TerrainSweep(int index, float step, float radius, float yscale, float pos[3], float delta[3],
                  std::uint32_t flags, float cache_tol, TerrainSweepResult& out);
// 8005A470(0, 5.0, pos, -1): the floor height under pos (2000000 none); the surface after it:
// 8005A5B0 (its type, -1 none) and the normal (80348074).
float TerrainFloor(const float pos[3]);
// 8005A470(0, 5.0, pos, arg) with another last argument (Jedi_B passes 0).
float TerrainFloorArg(const float pos[3], std::uint32_t arg);
int TerrainFloorType();
// 8005A43C: the platform of the last sweep or floor query (-1 none).
int TerrainPlatform();
// 8005A7F8: platform i's record (its old matrix, +0x00..+0x3C, from 8004D4D0) and its current matrix (+0x40).
// False for i < 0 (the original leaves its outputs alone).
bool TerrainPlatformMatrices(int i, float old_m[16], float new_m[16]);
// 8005A65C(i, on): platform i's group in or out of the collision (group +0x2C = 1 / -1; "on" sets 1 whatever
// it was).
void TerrainPlatformEnable(int i, bool on);
// The platform built on display-scene instance n (the one following its matrix), -1 none (a port helper for test hooks).
int TerrainPlatformOfInstance(int n);
// 8005A5F8: the platform built for the display instance id v (an instance's +0xC0, the special's id from 800135B0;
// platform +0x4A, with a matrix at +0x40); -1 when none or v == -1.
int TerrainPlatformOfId(int v);
// Platform i's display instance id (record +0x4A: DAT_8040AE4C +0x68 + i x 0x6C); -1 when no terrain.
int TerrainPlatformRecordId(int i);
// 8005A72C(a, b, c, i): platform i's drift values (+0x54 / +0x60 / +0x64; +0x58 / +0x5C zeroed when +0x54 was 0).
void TerrainPlatformDrift(int i, float a, float b, float c);
// 8005A7A4: takes the last platform contact (its id, or -1; position and two bytes) and clears it.
int TerrainTakeContact(float pos[3], unsigned* a, unsigned* b);
// 80059C44 (radius 0, flag 0): the line from `from` along `move`; true on a hit (its byte, +0x88), `move` then
// shortened to it. *platform = 8005A82C (DAT_8040A5D0): the hit platform, -1 for static terrain.
bool TerrainLineCheck(const float from[3], float move[3], int* platform);
// 80059C44(radius, from, move, 0): the hit's terrain byte + 1 (0 none), its platform (8005A82C), the time along
// move (DAT_8040AE5C +0x98) and the normal (80348074).
int TerrainLineCheckR(float radius, const float from[3], float move[3], int* platform, float* frac, float n[3]);
void TerrainFloorNormal(float n[3]);
// The last line check's record (DAT_8040AE5C): its +0x35 byte (4: a kind the parts push out of instead of hitting)
// and +0x9C (how deep the start lies inside it, for the push).
int TerrainLastHitKind();
float TerrainLastHitDepth();
// 80050C5C's other results (the last floor query): DAT_8040AE64, the floor among surfaces with a +0x61 byte
// (kept apart from the returned floor), and DAT_8040A5DE, how it was found (1 above, 2 below, 3 none).
float TerrainFlaggedFloor(int* how = nullptr);
// 8005A5E0: that flagged surface's type (-1 none or no terrain).
int TerrainFlaggedType();

// The world slots (not in the original's shape): the original keeps this module's per-level data in the world
// record (two of them, PTR_DAT_80409410 / 80409414); the port keeps it in globals and moves it to and from a
// stash per world slot when the current world changes (load_level). Reset = the state before a load.
void TerrainWorldSwitch(int from, int to);
}  // namespace lsw
