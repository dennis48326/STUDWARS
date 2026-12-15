// lego part.c (80071E9C..80074D14): flying "parts", records that fly under gravity, bounce on the terrain (a
// look-ahead line check, 80072028), and call back their owner's code. The studs and hearts thrown out when
// something breaks or dies ride on them (pickups.c 8013CBAC). The pool: n records of 500 bytes (InitParts
// 80071E9C from 800CA018, n = 0x20 = DAT_80408888) at DAT_8040AEFC, a cursor DAT_8040888C.
// The emitters that throw parts are game/emitters (part 69), with the parts' effects (+0x1C0 carried instance,
// +0x1C8 / +0x1CC trails, +0x1D8 hit burst, +0x1DC end burst, +0x1E0 sub-template) and spins (flags 0x80 /
// 0x100000). The part lights (+0x140..: [0x25], a light sample's colours / directions / ambient, set before its draw,
// 8002D9E8 / 8002DAD0) are ported. NOT PORTED: the light +0x1C4 (800718FC), flag 0x800 (along
// the velocity, 8000E8A4) and the platform list (DAT_8040AF04): no caller sets them; a part that has one is
// counted.
#pragma once
#include <cstdint>

#include "nu2/nuspecial.hpp"

namespace lsw {

struct Creature;
struct Part;
struct RtlSample;

using PartFn = void (*)(Part& p);
using PartMoveFn = void (*)(float dt, Part& p);
using PartRemoveFn = void (*)(Part& p, int why);  // why: 0 removed, 1 hit a creature, 2 taken
using PartFilterFn = int (*)(Part& p);            // 0: not drawn this frame

// The 500-byte record (original offsets).
struct Part {
  float m[4][4] = {};          // +0x00 (the position: m[3])
  float prev[4][4] = {};       // +0x40 (last frame's)
  float vel[3] = {};           // +0x80
  float box_min[3] = {};       // +0x8C (the position -+ +0xDC)
  float box_max[3] = {};       // +0x98
  float hit[3] = {};           // +0xA4 (the look-ahead's hit point)
  float hit_n[3] = {};         // +0xB0 (its normal)
  float lock[3] = {};          // +0xBC (Jango's rocket, 800F8FA0: the point it flies at once locked; not set at add)
  float start[3] = {};         // +0xC8
  Creature* owner = nullptr;   // +0xD4
  Creature* target = nullptr;  // +0xD8
  float r_full = 0.0f;         // +0xDC
  float r = 0.0f;              // +0xE0 (grows to +0xDC over 0.5 s, phase 1; shrinks in phase 2)
  float coll_r = 0.0f;         // +0xE4 (against creatures)
  float gravity = 0.0f;        // +0xE8
  float bounce = 0.0f;         // +0xEC
  float kill_y = 2000000.0f;   // +0xF0 (2000000: none)
  float t_hit = 0.0f;          // +0xF4 (time to the look-ahead's hit)
  float fade = 0.0f;           // +0xF8
  float age = 0.0f;            // +0xFC
  float life = 0.0f;           // +0x100 (above 0: counts down, removed at 0)
  std::uint32_t flags = 0;     // +0x104 (1 removed when it stops, 2 collides, 4 players only, 0x10 kept when not
                               //  drawn, 0x40 taken (else damage), 0x100 stops at a hit, 0x200 not evicted,
                               //  0x400 no physics, 0x1000 not drawn, 0x4000 / 0x8000 owner rules)
  std::int16_t spin_base[3] = {};  // +0x108 / +0x10A / +0x10C (descriptor +0x9C..+0xA0)
  std::int16_t spin[3] = {};       // +0x10E / +0x110 / +0x112: flag 0x100000's speeds about x, y, z
  std::int32_t spin_speed[2] = {}; // +0x114 / +0x118: flag 0x80's speeds
  std::uint16_t ang_x = 0;     // +0x11C
  std::uint16_t ang_y = 0;     // +0x11E
  std::uint16_t ang_z = 0;     // +0x120 (Jango's rocket: its roll; not set at add)
  std::int16_t special_id = -1;  // +0x122
  std::uint8_t spin_axis[2] = {};  // +0x126 / +0x127: flag 0x80's axes (1 x, 2 y, 3 z, 4 none)
  std::uint32_t state = 0;     // +0x128 (0x80000000 alive, 0x40000000 stopped, 0x20000000 hit ahead, 0x10000000
                               //  lights, 0x8000000 the hit is a platform, bits 25-26 phase (1 grow, 2 shrink),
                               //  0x800000 below the kill height, 0x400000 drawn last frame, 0x180000 at add)
  NuSpecial special;           // +0x12C (a copy)
  float light_col[3][3] = {};  // +0x140 / +0x14C / +0x158 (state 0x10000000: the sample's +0x78 / +0x84 / +0x90)
  float light_dir[3][3] = {};  // +0x164 / +0x170 / +0x17C (its +0x9C / +0xA8 / +0xB4)
  float light_amb[3] = {};     // +0x188 (its +0xC0)
  const NuSpecial* special_ptr = nullptr;  // +0x138
  int x13c = 0;                // +0x13C (descriptor [10])
  PartFn always = nullptr;     // +0x194
  PartMoveFn move = nullptr;   // +0x198
  PartFn x19c = nullptr;       // +0x19C (descriptor [15]; no code calls it)
  PartFn hit_ground = nullptr; // +0x1A0
  PartFn collide = nullptr;    // +0x1A4 (flags 2)
  PartRemoveFn remove = nullptr;  // +0x1A8
  PartFn alive = nullptr;      // +0x1AC
  PartFn stop = nullptr;       // +0x1B0
  PartFn evict = nullptr;      // +0x1B4 (its slot taken while alive)
  PartFilterFn filter = nullptr;  // +0x1B8
  std::int32_t fx_inst = -1;   // +0x1BC: the effect instance started for descriptor [0x17]
  int* fx = nullptr;           // +0x1C0: -> +0x1BC, or the caller's instance ([0x18]); flag 0x20000 moves it along
  std::int32_t trail_fx[2] = {};  // +0x1C8 / +0x1CC: effects trailed while flying (flag 0x40000)
  float trail_rate[2] = {};       // +0x1D0 / +0x1D4: their rates
  std::int32_t hit_fx = 0;     // +0x1D8: burst at a hit, turned to the hit normal (-1 none)
  std::int32_t end_fx = 0;     // +0x1DC: burst when removed (-1 none)
  std::int32_t sub = 0;        // +0x1E0: an emitter template started at a hit (80074D14, once; -1 none)
  int platform = 0;            // +0x1E4 (the look-ahead hit's platform, -1 none)
  std::uint8_t x1ea = 0;       // +0x1EA (0xFF at add)
  std::int16_t dmg = 0;        // +0x1E8 (1 at add, 80072C8C: the hit 800B9164's damage branch deals)
  std::uint8_t x1eb = 0;       // +0x1EB (descriptor byte +0x93)
  float x1ec = 0.0f;           // +0x1EC (a crate's drop delay, 800D07B0)
  int index = 0;               // (port: the slot index, (p - DAT_8040AEFC) / 500)
};

// The 0xA4-byte descriptor 80072410 reads (defaults = the template 801BB478).
struct PartDesc {
  const float (*mtx)[4] = nullptr;  // [0] (none: identity at [1])
  const float* pos = nullptr;       // [1]
  const float* vel = nullptr;       // [2]
  Creature* owner = nullptr;        // [3]
  Creature* target = nullptr;       // [4]
  float r = 0.1f;                   // [5]
  float coll_r = 0.1f;              // [6]
  float gravity = -5.0f;            // [7]
  float bounce = 0.75f;             // [8]
  const NuSpecial* special = nullptr;  // [9]
  int x28 = 0;                      // [10]
  int special_id = -1;              // [11] (its low short)
  std::uint32_t flags = 0;          // [12]
  PartFn always = nullptr;          // [13]
  PartMoveFn move = nullptr;        // [14]
  PartFn x3c = nullptr;             // [15] (+0x19C: no caller here)
  PartFn hit_ground = nullptr;      // [16]
  PartFn collide = nullptr;         // [17]
  PartRemoveFn remove = nullptr;    // [18]
  PartFn alive = nullptr;           // [19]
  PartFn stop = nullptr;            // [20]
  PartFn evict = nullptr;           // [21]
  PartFilterFn filter = nullptr;    // [22]
  std::int32_t fx = -1;             // [0x17]: an effect instance started with the part (80060120, 800608E0)
  int* fx_ptr = nullptr;            // [0x18]: else the caller's instance (when [0x17] is -1)
  std::int32_t trail_a = -1;        // [0x19]: effects trailed while flying (800641F8, flag 0x40000)
  std::int32_t trail_b = -1;        // [0x1A]
  float rate_a = 60.0f;             // [0x1B]
  float rate_b = 60.0f;             // [0x1C]
  std::int32_t hit_fx = -1;         // [0x1D]
  std::int32_t sub = -1;            // [0x1E]
  std::int32_t end_fx = -1;         // [0x1F]
  // ([0x20] / [0x21]: a light (flags 0x2000, 8007195C with DAT_8040889C): no caller sets it.)
  float kill_y = 2000000.0f;        // [0x22]
  float fade = 1.0f / 60.0f;        // [0x23]
  const RtlSample* lights = nullptr;  // [0x25]: a light sample (creature +0x468) copied to the part's lights
  std::uint8_t x93 = 0xFF;          // byte +0x93
  std::int16_t spin[3] = {};        // +0x9C / +0x9E / +0xA0: the spin bases (flag 0x100000)
  float life = 0.0f;                // [0x26]
};

// 80071E9C (800CA018): the pool, n records.
void PartsInit(int n);
// 80074840 (800B9E4C): every record zeroed, the cursor 0.
void PartsClear();
// 80072410: a part from the descriptor in the next free slot (an alive one is evicted unless flags 0x200);
// nullptr when the descriptor has nothing to show, no slot or no position.
Part* PartAdd(const PartDesc& d);
// 8007373C(dt) (8009FB78 after 800B7870): moves, bounces and calls back every alive part.
void PartsUpdate(float dt);
// 80074374(menu) (800A0474 before the creatures' draw): draws each part's special; one not drawn is removed
// (outside menus) unless flags 0x10 holds it above its kill height.
void PartsDraw(bool menu);
// 80074880(p, why): alive bit off, then its remove callback.
void PartRemove(Part& p, int why);
// The pool, for 8013EDCC's count of hearts in flight.
int PartsCount();
Part* PartAt(int i);
// 800B8DD0(5, -2.5, p, c, 0, kind): p blocked by c (removed; c's block anim in state 0x1C, rumble, shake, and with
// kind != -1 the saber sparks).
void PartBlockedBy(Part& p, Creature& c, int kind);
// 800D5488: a crate part's stop (CRATE_POP particles, CRATE_PART debris, its creature +0x40C = 2 and +0x20C |=
// 0x80000, sound NegC_Crate). Only 800D07B0 (AI spawn type 0x2B, not ported) makes crate parts: not ported.
void PartCrateStop(Part& p);
// 800D07B0(height, delay, c): a crate (game special 0xFF "crate") dropped from height above c, which waits inside it
// (+0x40C = 3, +0x20C 0x80000 cleared) until it lands (800D5488). Nothing without the crate special.
Part* CrateDrop(float height, float delay, Creature& c);
// 800B8BD4(scale, out, normal): a scatter velocity. Without a normal: (2 r - 1, r + 1, 2 r - 1) from three
// GameRand()s (not scaled); with one: (0, 1, 0) turned by the normal's floor angles (800CFD80) +- 30 degrees
// (DAT_804091F4) at random about z then x, times scale.
void PartScatterVelocity(float scale, float out[3], const float* normal);
// 800B9164: the collide callback: each creature whose box the part's touches.
void PartCollideCreatures(Part& p);
// 80074934(p): flag 0x80's two spin axes and speeds, rolled again.
void PartRollSpinAxes(Part& p);

}  // namespace lsw
