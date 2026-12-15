// gameapi rtl/rtl.c + the level's light calls: the level's real-time light set (".rtl", port).
//
// Copied from Stud Wars (decomp/port/src/game/rtl.*) and changed where TOT's code differs (rtl.c at 8018A000..
// 8018DFFF). The file is still 0x4F84 bytes (a version word, 128 lights of 0x8C, 32 records of 0x4C) with the same
// little-endian fields (every light of the 172 disc files decodes plausibly with LSW1's layout); versions 3 and 4
// (TOT's own files are 5) get the new bytes +0x79 / +0x7A = 0xFF, +0x7B = 0.
// TOT's additions:
// - a light grid (8018AE38) over the lights' X / Z extent, up to 16 x 16 cells, each a list of the lights whose radius
//   box touches it (global lights, type 5, in every cell); a sample with a position walks only its cell;
// - composite lights: a light with +0x79 != 0xFF and +0x7A == 0xFF rebuilds its colours and direction each update
//   from the chain of lights +0x79 links (8018C6C4), each weighted by a table entry (+0x7B); lights with +0x7A !=
//   0xFF are skipped by the samples and the update (no disc light uses a chain);
// - the summed direction (bit 0x20) moved into the gather, with a wobble for intensities above 16, and drives the
//   environment-map light (8018D64C -> 8013C980);
// - the level's lights are sampled at the camera (800DFF88), LSW1 sampled them everywhere.
#pragma once
#include <cstdint>
#include <memory>
#include <vector>

namespace tot {

struct World;

struct RtlLight {               // a 0x8C-byte record (host floats after the load's swap)
  float pos[3];                 // +0x00
  float dir[3];                 // +0x0C (the world's +0x1144 points here)
  float cur[3];                 // +0x18: the colour now
  float col_a[3];               // +0x24
  float col_b[3];               // +0x30
  float inner, outer;           // +0x3C / +0x40: the radius fade
  float on_base, on_range;      // +0x44 / +0x48: random times (flicker / fade / oscillation)
  float off_base, off_range;    // +0x4C / +0x50
  float timer;                  // +0x54
  std::uint8_t type;            // +0x58
  std::uint8_t bits;            // +0x59 (a bitfield, reversed by the swap): 0x80 off, 0x40 main, 0x20 summed
  std::uint16_t ang_x, ang_y;   // +0x5A / +0x5C: camera-relative direction (types 0 / 1 / 5 / 7)
  std::uint16_t group;          // +0x5E
  std::uint16_t mask;           // +0x60: excluded from sample masks
  std::uint8_t pad62[2];        // +0x62
  float period;                 // +0x64 (type 6, signed)
  std::uint16_t id;             // +0x68
  std::uint16_t uid;            // +0x6A: set at load from DAT_804029C8
  float intensity;              // +0x6C (at least 1.0 after the load; above 16: the summed wobble)
  float rate;                   // +0x70 (type 8)
  float phase;                  // +0x74 (type 8)
  std::uint8_t b78;             // +0x78
  std::uint8_t chain;           // +0x79 (TOT): the next light of a composite's chain, 0xFF none
  std::uint8_t child;           // +0x7A (TOT): 0xFF = an active light (else a chain member, skipped)
  std::uint8_t weight;          // +0x7B (TOT): the chain member's weight table entry
  RtlLight* lights = nullptr;   // +0x7C (TOT): the set's light array (the chains' base; 0 for dynamic lights)
  float f80[3];                 // +0x80
};

// 8018AE38's grid (+0x4F84 of the set, 0x28 bytes).
struct RtlGrid {
  int on = 0;                   // +0x00
  int nx = 0, nz = 0;           // +0x0C / +0x10
  float scale = 0.0f;           // +0x14: cells per unit
  float offx = 0.0f, offz = 0.0f;  // +0x18 / +0x1C: minus the extent's minimum
  std::vector<std::vector<std::uint8_t>> cells;  // +0x20: per cell {count, light indices}
};

struct RtlSet {
  std::uint32_t head = 0;                 // +0: the version, then DAT_804029B4 (5)
  RtlLight light[128];                    // +4
  std::uint8_t extra[32 * 0x4C];          // +0x4604 (words swapped; unread)
  RtlGrid grid;                           // +0x4F84
};

// The sample buffer (0x144 bytes in the original; the fields it uses).
struct RtlSample {
  const RtlLight* dl[3] = {};   // +0x00: lights, strongest first
  float dw[3] = {};             // +0x0C
  const RtlLight* al[3] = {};   // +0x18: ambient (type 1) lights
  float aw[3] = {};             // +0x24
  const RtlLight* sl[3] = {};   // +0x30: shadows (type 7)
  float sw[3] = {};             // +0x3C
  int scount = 0;               // +0x48
  const RtlLight* main = nullptr;  // +0x4C: the main light (bit 0x40) for a point
  float mdir[3] = {};           // +0x50
  float mw = 0.0f;              // +0x5C
  float pdir[3] = {};           // +0x60
  float pw = 0.0f;              // +0x6C
  float blend = 0.0f;           // +0x70
  std::uint16_t uid = 0;        // +0x74
  float col[3][3] = {};         // +0x78
  float dir[3][3] = {};         // +0x9C
  float amb[3] = {};            // +0xC0
  float k120 = 0.0f;            // +0x120
  float out_dir[3] = {};        // +0x124
  float out_w = 0.0f;           // +0x130
  float sum[3] = {};            // +0x134: the summed direction
  float sum_w = 0.0f;           // +0x140
};

// 8018B238 (+ the swap 8018A794, the grid 8018AE38): load "<path>"; nullptr when the file is missing or empty.
std::unique_ptr<RtlSet> RtlLoad(const char* path);
// 8018D604: the light whose +0x68 id is `id` (type != 0), -1 none. 8018DC98: its +0xC.
int RtlFindId(const RtlSet* s, unsigned id);
const float* RtlLightDir(const RtlSet* s, int i);
// 8018D808: the frame's light animation (types 3 / 6 / 8, composites), dt in seconds (from the game update 80003594).
void RtlUpdate(float dt, RtlSet* s);
// 8018DE80: the summed wobble's clock (DAT_804029EC += 2500 x dt, a u16), from the game update.
void RtlClockTick(float dt);
// 8018D6D4: sample the set for a point (pos null = everywhere); mtx = a Nu matrix the directions are turned by
// (null none); mask >= 0: bit (mask & 0xF) of the lights' +0x60 excludes, bit 4 needs a group (+0x5E).
void RtlSampleAt(float scale, const RtlSet* s, RtlSample* b, const float* pos, const float (*mtx)[4], int mask);
// 8018D688: the sample as the render state's lights.
void RtlApply(const RtlSample& b);
// The game camera (803362C8: a Nu matrix, row 3 = the position 803362F8): the samples turn camera-relative lights by
// it and 800DFF88 samples at its position. Set by whoever owns the camera (PC: the scene viewer).
void RtlSetCamera(const float m[4][4]);

// The dynamic light list (DAT_8040299C): a pool of n records walked in allocation order (gathered before the set).
void RtlDynInit(int n);                                       // 8018DDDC
int RtlDynAdd();                                              // 8018A62C
void RtlDynFree(int i);                                       // 8018D8CC
bool RtlDynSetType(int i, int type);                          // 8018DA40
bool RtlDynSetPos(int i, const float* pos);                   // 8018DABC
bool RtlDynSetRadius(float inner, float outer, int i);        // 8018DB48
bool RtlDynSetColours(int i, const float* a, const float* b); // 8018DBD4
int RtlDynSetOn(int i, bool on);                              // 8018DCD8
int RtlDynEnable(int on);                                     // 8018DD60
int RtlDynClear();                                            // 8018DD70

// 800E0778 + WorldLoad 80037388's lookup: "<path>.rtl" into the world (+0x113C), the light with id 1
// (DAT_80400DB8) as +0x1140 / +0x1144 (flag 4 of the level only).
void RtlLevelLoad(World& w);
// 800DFF88(scale): the world's set sampled at the camera (mask 0x10) into the kept buffer 803375D4 (fully reset each
// call; the summed weight kept when the new sample has none), scaled when scale != 1, as the render state's lights;
// then the summed direction as the environment light (8018D64C) and the ambient again (801441FC, with 128).
void RtlSampleLevel(float scale);

}  // namespace tot
