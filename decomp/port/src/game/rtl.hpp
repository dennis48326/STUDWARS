// gameapi rtl/rtl.c + obj/rtlif.c: the level's real-time light set (".rtl", port).
//
// A set (800701F8, 0x4F84 bytes) = a version word, 128 lights of 0x8C bytes and 32 records of 0x4C (not read by
// anything ported). The disc's files are little-endian (PC tools): 8006FA14 swaps them; version 3 files (64
// lights) are widened to the version 4 layout. Lights by type (+0x58): 1 ambient by radius, 2 point, 3 flicker,
// 4 directional, 5 global, 6 fade cycle, 7 shadow (darkens the others by group), 8 oscillating.
// A sample (80071720) picks, for a point (or none), the 3 strongest lights and 3 ambient ones and turns them into
// the render state's three directional lights and ambient (800716D4 -> 8002D9E8 / 8002DAD0).
#pragma once
#include <cstdint>
#include <memory>

namespace lsw {

struct LevelWorld;
struct Creature;

#pragma pack(push, 1)
struct RtlLight {               // 0x8C bytes, host floats after the load's swap
  float pos[3];                 // +0x00
  float dir[3];                 // +0x0C (the world's +0x768 points here)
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
  std::uint16_t uid;            // +0x6A: set at load from DAT_80408804
  float intensity;              // +0x6C (at least 1.0 after the load)
  float rate;                   // +0x70 (type 8)
  float phase;                  // +0x74 (type 8)
  std::uint8_t pad78[4];        // +0x78
  float f7c[4];                 // +0x7C
};
#pragma pack(pop)
static_assert(sizeof(RtlLight) == 0x8C, "RtlLight");

struct RtlSet {
  std::uint32_t head = 0;                 // +0: the version, then DAT_804087F0 (4)
  RtlLight light[128];                    // +4
  std::uint8_t extra[32 * 0x4C];          // +0x4604 (words swapped; unread)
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
  float sum[3] = {};            // +0x134
  float sum_w = 0.0f;           // +0x140
};

// 800701F8 (+ 8006FA14): load "<path>"; nullptr when the file is missing or empty.
std::unique_ptr<RtlSet> RtlLoad(const char* path);
// 80071668: the light whose +0x68 id is `id` (type != 0), -1 none. 80071CC8: its +0xC.
int RtlFindId(const RtlSet* s, unsigned id);
const float* RtlLightDir(const RtlSet* s, int i);
// 80071848: the frame's light animation (types 3 / 6 / 8), dt in seconds.
void RtlUpdate(float dt, RtlSet* s);
// 80071720: sample the set for a point (pos null = everywhere); mtx = a Nu matrix the directions are turned by
// (null none); mask >= 0: bit (mask & 0xF) of the lights' +0x60 excludes, bit 4 needs a group (+0x5E).
void RtlSampleAt(float scale, const RtlSet* s, RtlSample* b, const float* pos, const float (*mtx)[4], int mask);
// 800716D4: the sample as the render state's lights.
void RtlApply(const RtlSample& b);

// The dynamic light list (rtl.c, DAT_804087D8): a pool (80040B4C) of n RtlLight records, walked in allocation
// order (80040E14). 80071720 gathers it before the set while the switch (DAT_804087E4, initially 1) is on;
// 80071848 animates it like the set. Indices are pool slots; every setter checks 0 <= i < n and the slot in use.
// 80071E0C(arena, &end, n) from main 800A0844 with n = 0x10.
void RtlDynInit(int n);
// 8006F8B0: a new light (type 2, on, at the origin, colour A 1 / B 0.5, radius 1..2, intensity 1); -1 when full.
int RtlDynAdd();
void RtlDynFree(int i);                                       // 800718FC
bool RtlDynSetType(int i, int type);                          // 80071A70 (1..8)
bool RtlDynSetPos(int i, const float* pos);                   // 80071AEC
bool RtlDynSetRadius(float inner, float outer, int i);        // 80071B78 (outer = max(inner, outer))
bool RtlDynSetColours(int i, const float* a, const float* b); // 80071C04 (either may be null, not both)
int RtlDynSetOn(int i, bool on);                              // 80071D08: returns whether it was on
int RtlDynEnable(int on);                                     // 80071D90: the switch; returns the old value
int RtlDynClear();                                            // 80071DA0 (WorldStart): all freed; returns n
int RtlDynCount();                                            // DAT_804087E0
const RtlLight* RtlDynAt(int i);                              // 80040DE8 (null when not in use)

// rtlif (8013F9E0): "<base>.rtl" into the world (+0x760), the light with id 1 (DAT_80409418) as +0x768.
void RtlLevelLoad(LevelWorld& w);
// rtlif 8013FA74: the world's set sampled everywhere (mask 0x10) as the render state's lights (ambient again
// through 8002DB1C with +0x84 = 128, which nothing reads).
void RtlSampleAmbient();
// rtlif 8013FB54(pos, buf): 800716B0 (8007042C(buf, 0)), then with a position the world's set sampled there
// (scale 1, every light: mask -1).
void RtlSampleInit(const float* pos, RtlSample& b);
// rtlif 8013F548: the character system's light callback (system +0x34, called by 800944CC before a
// creature's NuHGobjDrawLayers): the creature's eased lights, tinted by its hit / blink / highlight /
// surface state, as the render state's lights.
void RtlCreatureLights(const Creature& c);

// 8013FBB4: the render state's three lights and ambient black (the silhouettes extra).
void RtlLightsBlack();

}  // namespace lsw
