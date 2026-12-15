// gameapi creature.c (port, the parts that put characters on the map). Original: 800950D0 / 800D04BC (a
// creature record from the world's array: world +0x2E0, 0x40 records of 0x1098 bytes, +0x20C bit 31 used),
// 800A55D4 AddCreature, 800C8E38 (the start positions from the "start" spline), 800A489C (the players),
// 800A39A8 (a player placed at mode start), 800A8FF4 (the world matrices), 800AA92C / 800A8DAC / 800944CC
// (the draw).
#pragma once
#include <cstdint>

#include "game/aiscript.hpp"
#include "game/rtl.hpp"
#include "nu2/nuanim.hpp"
#include "nu2/nuspecial.hpp"
#include <vector>

namespace lsw {

struct CharEntry;
struct CharSlot;
struct LevelWorld;

constexpr int kCreatureMax = 0x40;

// A creature's anim state (creature +8, 0x54 bytes; original offsets).
struct AnimState {
  float time = 1.0f;          // +0x00 (time units, from 1)
  float prev = 1.0f;          // +0x04 (last frame's time)
  float blend_t = 0.0f;       // +0x08 (blend clock)
  float blend_len = 0.0f;     // +0x0C (blend length)
  float from_time = 1.0f;     // +0x10 (blend: the old anim's time)
  float to_time = 1.0f;       // +0x14 (blend: the new anim's time)
  float idle_t = 0.0f;        // +0x18 (time in the idle; 800A5C64)
  float idle_t2 = 0.0f;       // +0x1C (time in the idle or its variant, toward idle_len)
  float idle_len = 0.0f;      // +0x20 (when the idle / variant changes)
  std::uint8_t flags = 4;     // +0x3C (1 ended, 2 wrapped, 4 changed, 8 before start, 0x10 frozen, 0x20 no time,
                              //        0x40 blend done, 0x80 restart)
  std::uint8_t blending = 0;  // +0x3D
  std::int16_t from = -1;     // +0x3E (blend: old anim)
  std::int16_t to = -1;       // +0x40 (blend: new anim)
  std::int16_t cur = -1;      // +0x42 (the anim drawn)
  std::int16_t last = -1;     // +0x44 (the anim asked for last)
  std::int16_t want = -1;     // +0x46 (the anim asked for)
  std::uint8_t rev_from = 0;  // +0x4C
  std::uint8_t rev_to = 0;    // +0x4D
  std::uint8_t rev = 0;       // +0x4E (played backward)
  std::int16_t idle_anim = 1; // +0x48 (the idle anim or its variant, 800A5A3C)
  std::int16_t idle_prev = -1;  // +0x4A (the last variant)
  std::int16_t x52 = -1;      // +0x52 (a second set's anim; -1 none)
  float x54 = 0.0f;           // +0x54 (the second anim's weight in the draw, 80019F30)
};

// 80095558: the state set to play anim idx from its start.
void AnimStateInit(AnimState& a, int idx);
// 80093654(f1 = frame step (dt x 30), f2 = speed (< 0 backward), f3 = dt, f4 = backward rate, slot, state).
void AnimStateUpdate(AnimState& a, const CharSlot& slot, float step, float speed, float dt, float back);
// 800955A8: the state's time set to a random point of its wanted anim (1 + random x (length - 1)).
void AnimStateRandomTime(AnimState& a, const CharSlot* slot);

struct GamePad;
struct Obstacle;
struct Teleport;

// The AI record (creature +0xEEC = creature +0x6B8, 0x834 bytes): the parts the port keeps. AddCreature (800A55D4)
// zeroes it (80155D54(+0x6B8, 0, 0x834)), then 800A30A8 (800A2F94, 80103EA8) and its own writes (+0x7B1, +0x61C,
// +0x7D6, +0x7D7, +0x148) set it up: the defaults here are that zero, except where the port stores "none" as -1 for
// the original's null pointer (+0x620, +0x62C, +0x640, +0x690, +0x694, +0x698, +0x6A0, +0x6A4).
struct CreatureAI {
  int x140 = 0;                 // +0x140 (the studs: 0 at spawn (800A489C; a carried pair: 803E04D0[player]), added
                                //   by the pick-ups 800D5C74, not ported)
  float x144 = 0.0f;            // +0x144 (the studs count's scale: 1 (800A3224), 1.5 at a pick-up, eased back)
  std::int16_t x148 = -1;       // +0x148 (the stud icon's coin special: -1 (AddCreature), a random coin at the
                                //   mode start (800B44EC), the last coin picked up)
  GamePad* pad = nullptr;       // +0x61C (the player's pad record)
  float x150[4][4] = {};        // +0x150 (800AA4A8, type 0xF: the saucer's matrix, kept while anim 0x4F plays)
  float x190 = 0.0f;            // +0x190 (800AA4A8: its mirror plane, 2000000 none; written before it is read)
  float x6bc = 0.0f;            // +0x6BC (saber hum level; 1 picks the 0x45 / 0x46 / 0x1A anims)
  float x6c4 = 0.0f;            // +0x6C4 (info +0x50 while not walking)
  float skid = 0.0f;            // +0x6C8 (turn-skid timer)
  float x6e8 = 0.0f;            // +0x6E8 (0.2 on the ground, then counts down: a jump still allowed)
  float run_hold_t = 0.0f;      // +0x72C (how long the run anim is kept)
  float x708 = 0.0f;            // +0x708 (the vehicle speed factor: 800A39A8 1, or 0 for a player in area 3 before a
                                //   race; 0 when that player dies; 800E83E4 holds the pod still at 0)
  float x594[4][4] = {};        // +0x594 (matrix modes 4 / 5's matrix: a pod record's, copied by 8014DDEC)
  float x774 = 0.0f;            // +0x774 (a pod's boost: 1 on a boost surface 0x11, down by dt; 800FC39C)
  float x824 = 0.0f;            // +0x824 / +0x828 (a player's speed before / after its move: 800D197C sets them
  float x828 = 0.0f;            //   only in a vehicle area, DAT_8040AFB8; read by 80100378)
  float x720 = 0.0f;            // +0x720 (0 at 800A30A8; readers not ported)
  float x724 = 0.0f;            // +0x724 (800A39A8 0; scales the sock speed in the vehicle movers: x (1 + it))
  float x730 = 0.0f;            // +0x730 (current_speed of its camera sock: 800D197C after 80098190)
  float x764 = 0.0f;            // +0x764 (free play's L / R repeat: 1 s first (DAT_8040902C, 800A3224), then 0.25)
  float x734 = 0.0f;            // +0x734 (acceleration factor: 1 at 800A39A8)
  float x760 = 0.0f;            // +0x760 (800D51E4: height above the floor, 2000000 none)
  float fall_t = 0.0f;          // +0x778 (time in the fall anim)
  std::int16_t skid_yaw = 0;    // +0x78E
  std::int16_t want_yaw = 0;    // +0x792 (stick angle + camera yaw)
  std::int16_t run_hold = -1;   // +0x79E (the anim kept, -1 none)
  std::int16_t forced = -1;     // +0x7A2 (an anim forced, -1 none)
  std::uint32_t x7b0 = 0;       // +0x7B0
  std::uint8_t saber = 0;       // +0x7B4
  std::uint8_t x7c4 = 0;        // +0x7C4 (moved by the on-foot mover this frame)
  std::uint8_t x7ca = 0;        // +0x7CA (state 0x12 with 2: no pick-ups, 800D197C; 800EB3B8's stage 1..3)
  std::uint8_t x7c9 = 0;        // +0x7C9 (state 0x12: the vent's end entered, 0 point 0, 1 point 3)
  const Teleport* x628 = nullptr;  // +0x628 (state 0x12: the vent, 800EB1F0)
  std::uint8_t x7cb = 0;        // +0x7CB
  std::int16_t x79c = 0;        // +0x79C (800F99D4: the shot's anim, 0x19 / 0x42)
  float x6e0 = 0.0f;            // +0x6E0 (800F99D4: time to the next shot)
  float x6dc = 0.0f;            // +0x6DC (state 0xB: time left in the shot)
  std::uint8_t x7bc = 0;        // +0x7BC (the shot asked for this frame: its kind; 800F9374 fires it)
  std::uint8_t x7c5 = 0;        // +0x7C5 (the shot's muzzles: 1 first, 2 second, 3 both)
  std::uint8_t x7ba = 0;        // +0x7BA (the shots fired in this anim)
  std::uint8_t x7c6 = 0;        // +0x7C6 (state 0xB: the second shot fired)
  std::uint8_t x7dc = 0;        // +0x7DC (kind 9: muzzles skipped)
  float x704 = 0.0f;            // +0x704 (type 0x43: how long the stick has been past / under 0.5)
  std::uint8_t x7d5 = 0;        // +0x7D5
  std::uint8_t x7d7 = 0;        // +0x7D7
  // +0x00 .. +0x13F: the locator shadows (800A2498 / 800A2A9C), one per slot locator: x, the floor under it (y,
  // 2000000 none), z, the floor's angles (800CFD80; unread by the draw) and its strength (the normal's y).
  struct LocShadow {
    float x = 0.0f, y = 2000000.0f, z = 0.0f;
    std::uint16_t ax = 0, az = 0;
    float k = 0.0f;
  } loc_shadow[16];
  std::uint8_t x7c0 = 0;        // +0x7C0 (the locator probed this frame, round robin)
  std::uint8_t x7e7 = 0;        // +0x7E7 (800D2C5C: the floor's terrain type, unclamped; 0 without a floor)
  // +0x7E5: the play type (800D197C: players DAT_8040B004, +0x208 0x400 creatures +0x7E6 or DAT_8040B004): 0 on foot
  // ("default"), 1 "in" / 2 "pivot" (vehicle movers 800E7CE0), 3 "circle" (800EA994), 4 "twist" (gravity off).
  // (A bolt pushes type 2 by info +0x10 x 0.25, as info +0xE5 8.)
  std::uint8_t move_type = 0;   // +0x7E5
  std::int8_t x7e6 = -1;        // +0x7E6 (own play type; -1 = the level's: 800A30A8 -1, 800A3224 0 for +0x208 0x400)
  std::uint16_t x7ac = 0;       // +0x7AC / +0x7AE: the matrix's extra turns about its own x / y (800A8FF4; set by
  std::uint16_t x7ae = 0;       //   unported code: 800F9xxx / 8013xxxx)
  std::uint16_t x7aa = 0;       // +0x7AA (800EA994: the roll toward the stick's x x 30 degrees)
  std::int8_t state = -1;       // +0x7DF (-1 the plain state; flags table 801DE6D5[state])
  std::uint8_t tube = 0xFF;     // +0x7CF (state 0x15: the tube, 800EC0A0; 0xFF at 800A30A8)
  // Zip-ups and the jump off them (800EB958, 800ED648, 800FB024):
  int zipup = -1;               // +0x62C (the nearest usable zip-up; the original keeps its record)
  float x6e4 = 0.0f;            // +0x6E4 (state 1: the landing anim's time left)
  float x6ec = 0.0f;            // +0x6EC (counts down; 0.2 at a landing)
  float x6f0 = 0.0f;            // +0x6F0 (kind 6: the speed across)
  float x714 = 0.0f;            // +0x714 (time in the zip-up; 800EF000: the into-hover anim's time left;
                                //   states 0x19 / 0x26: their timers)
  float x738 = 0.0f;            // +0x738 (800E6638: the hover height kept)
  float x784 = 0.0f;            // +0x784 (seconds since going down in a hazard: 0 when AI +0x7D5 is set, + dt while it is)
  float x780 = 0.0f;            // +0x780 (800EF000: 2000000 at a hover's start; type 7's jet fuel in water)
  float x750 = 0.0f;            // +0x750 (800D1174: time in the air over a flagged type with bit 1 (players))
  float x728 = 0.0f;            // +0x728 (time the jump anim has been over)
  float x768 = 0.0f;            // +0x768 (time in the air)
  float x76c = 0.0f;            // +0x76C (the box bottom at the jump)
  std::int16_t x794 = 0;        // +0x794 (the zip-up's pitch, toward +0x27C)
  std::int16_t x7a0 = -1;       // +0x7A0 (the jump's anim; -1 by kind)
  std::uint8_t x7bd = 0;        // +0x7BD
  std::uint8_t x7be = 0;        // +0x7BE (state 0: the jump's kind; 6 off a zip-up)
  std::uint8_t x7c3 = 0;        // +0x7C3 (jump not yet released)
  std::uint8_t x7cc = 0;        // +0x7CC (1 / 2 jumping from state 8 / 7)
  float x830 = 0.0f;            // +0x830 (8010980C: the force-field sound's wait, 0.5 s after "SabFField")
  std::uint8_t x7d4 = 0;        // +0x7D4 (the jump's variant: mode 0x10 only, 0 here)
  std::uint8_t x7bf = 0;        // +0x7BF (kind 2: 1 forward, 0 backward and turned round on landing)
  std::uint8_t x7ce = 0;        // +0x7CE (1: the second jump was in the air)
  float x700 = 0.0f;            // +0x700 (kind 5's wait: counts down)
  std::int16_t x7a6 = 0;        // +0x7A6 (Grievous' spin anim, state 0x25; the big jump's anim, state 0x24)
  // The big jump (state 0x24, 800EF8F4 / 800EFB08): +0x714 its time, +0x718 the phase's length, +0x5EC its start,
  // +0x5F8 its end; +0x7DB the phase (1 the flight, 2 the landing anim).
  float x718 = 0.0f;            // +0x718
  float x5ec[3] = {};           // +0x5EC
  float x5f8[3] = {};           // +0x5F8
  struct Creature* x678 = nullptr;  // +0x678 (the lunge's target creature; R2's zap target, 800FA340)
  Obstacle* x68c = nullptr;     // +0x68C (R2's panel being used, 800FAB34 / 800FA8A8)
  float x6fc = 0.0f;            // +0x6FC (jump kind 5: the hover's time left, info +0x64 (x 1.5 not a player))
  float x758 = 0.0f;            // +0x758 (800FAB34: the protocol droids' "no panel" line's wait)
  float x77c = 0.0f;            // +0x77C (R2's beep wait, 800FE5B0: 20..30 s)
  int x640 = -1;                // +0x640 (the lunge's target Force object: index, -1 none)
  std::uint8_t x7d0 = 0;        // +0x7D0 (attack flags: 1 / 4 the lunge's hit; read by the attack code)
  std::uint8_t x7d1 = 0;        // +0x7D1
  std::uint8_t x7d2 = 0;        // +0x7D2 (state 0xE: hit done)
  std::uint8_t x7e1 = 0;        // +0x7E1 (the slam's strength: param_7, 1..3)
  std::int16_t x796 = 0;        // +0x796 (state 0x1C / 0xD: the attack anim, 0x1D..0x1F)
  float x6f4 = 0.0f;            // +0x6F4 (state 0x1C: the attack's time)
  std::uint8_t x7d8 = 0;        // +0x7D8 (the fall anim from here)
  // The weapon and the ground attacks (800FCD28: 800EFE7C .. 800FC5C0):
  std::int8_t x7e0 = 0;         // +0x7E0 (80102BE0: 6 unless in state 7 / 8 / 0x11, then -1)
  std::int8_t x7e4 = -1;        // +0x7E4 (80102BE0: the player slot of the swap partner in reach, -1 none)
  float x754 = 0.0f;            // +0x754 (80102BE0: a swap only while <= 0; 0.5 after a swap, counted down by 800D197C)
  std::int8_t x7e2 = 0;         // +0x7E2 (state 5: the swing, 0..2)
  std::uint8_t x7e3 = 0;        // +0x7E3 (the next combo's set: 1 anims 0x32.., 0 0x3A..)
  std::uint8_t x7c7 = 0;        // +0x7C7 (state 5: the swing's anim offset, 1..7)
  std::int16_t x798 = 0;        // +0x798 (state 5: the swing's anim = +0x79A + +0x7C7)
  std::int16_t x79a = 0;        // +0x79A (state 5: the combo's set, 0x32 / 0x3A)
  std::uint8_t x7b5 = 0;        // +0x7B5 (a combo ended this frame)
  std::uint8_t x7b6 = 0;        // +0x7B6 (state 5: the window after a swing)
  std::uint8_t x7b8 = 0;        // +0x7B8 (state 5: the last swing past its event 1)
  std::uint8_t x7b9 = 0;        // +0x7B9 (state 0xA: the spin's way)
  std::uint8_t x7c8 = 0;        // +0x7C8 (state 5: the next swing queued)
  std::uint8_t x7cd = 0;        // +0x7CD (state 5: the swing past its event 1)
  std::uint8_t x7c1 = 0;        // +0x7C1 (state 0xD: past the first wait)
  std::uint8_t x7c2 = 0;        // +0x7C2 (something to block or a swing near its end; 0 every frame)
  std::uint8_t x7bb = 0;        // +0x7BB (state 0xD: the attacker's swing count + 1)
  std::int16_t x78c = 0;        // +0x78C (state 0xA: the yaw at the start)
  float x6b8 = 0.0f;            // +0x6B8 (states 7 / 8: the draw anim's time left)
  float x6b4 = 0.0f;            // +0x6B4 (the walkie-talkie's scale: 800FAE64's anim 0x1B ramp, from the battle
                                //  droids' control 800FEBEC; 0 in 800A2F94. 800AA2F4 draws it above 0)
  float x5d4[3] = {};           // +0x5D4..+0x5DC (800E6BF8: a jitter per frame, rand x 1.5259022e-5 x 0.03 - 0.015;
                                //  800A9794 adds it to the second glow blade)
  float x6cc = 0.0f;            // +0x6CC (state 5: the window's time)
  float x6d0 = 0.0f;            // +0x6D0 (state 0xA: time in the spin)
  float x6d4 = 0.0f;            // +0x6D4 (state 0xA: the spin's length)
  struct Creature* x67c = nullptr;  // +0x67C (state 0xD: the attacker blocked)
  struct Creature* x680 = nullptr;  // +0x680 (a creature swinging at this one, 800F08B0)
  const void* x684 = nullptr;   // +0x684 (a bolt heading at it, 800BA480: a Blast)
  const void* x644 = nullptr;   // +0x644 (a part flying at it: 800B99D0's pick, a Part)
  const void* x688 = nullptr;   // +0x688 (state 0xD: the bullet blocked)
  const void* x648 = nullptr;   // +0x648 (state 0xD: +0x644 blocked)
  struct Creature* x650 = nullptr;  // +0x650 (ForceFreeze's victim, 801034C4; 80127FF8 takes it as the opponent)
  struct Part* x64c = nullptr;      // +0x64C (800F4E8C: the part held by the Force, state 0x21)
  struct Creature* x654 = nullptr;  // +0x654 (SetForceLightningTarget's target, 800F72B8)
  void* trails[4][2] = {};          // +0x658 (per blade, 800F10B4's index: its trail and the reflection's, 8010A318)
  float x73c = 0.0f;                // +0x73C (800F68D8: time spent drawing ForceFreeze's victim)
  // The weapon's hits (800F13BC, part 34):
  float loc[16][4][4] = {};     // +0x194 (the slot locators' world matrices, from the last pose: 800944CC)
  float x6c0 = 0.0f;            // +0x6C0 (the blade's test radius: its length x 0.25)
  float x6ac = 0.0f;            // +0x6AC (1 while a deka shield is up: 800D4810 takes hits on +0x7D6)
  float x6b0 = 0.0f;            // +0x6B0 (the shield's flicker timer)
  float scr[3] = {};            // +0x5E0 (800D197C: the centre on screen, 80023E9C: x / y -1..1)
  float x770 = 0.0f;            // +0x770 (800A647C: how long the view has held the player in, 0 when not)
  float x6f8 = 0.0f;            // +0x6F8 (with +0x20C 0x1000000: the icon's highlight: 2 s from a
                                //         character switch, 800A41D8; 800D197C counts it down)
  float x70c = 0.0f;            // +0x70C (0..1: on a surface with table flag 8, darker; 800D149C)
  float x710 = 0.0f;            // +0x710 (0..1: on a surface with table flag 0x10, brighter)
  std::uint8_t x7de = 0;        // +0x7DE (posed last frame: creature +0x290, copied by 800A8FF4)
  int x820 = 0;                 // +0x820 (the player's dynamic light, 800A474C; -1 none: 800E6BF8 / 800F1ECC test it.
                                //   Others keep AddCreature's 0: light slot 0)
  std::uint8_t x7e8[4] = {};    // +0x7E8 (per blade: its trail colour choice, 800F13BC)
  std::uint8_t x7d6 = 0;        // +0x7D6 (the deka shield's hits left: info +0xC3)
  std::uint8_t x7db = 0;        // +0x7DB (state 0x24 with 1: the blade trails)
  std::uint8_t x7dd = 0;        // +0x7DD
  // The Force use (800F3A84; records by index, -1 none):
  int force_target = -1;        // +0x620 (the record being used)
  int force_near = -1;          // +0x694 (the nearest usable record this frame)
  int look_target = -1;         // +0x6A4
  int x6a0 = -1;                // +0x6A0 (800F7B44: the highlighted target, latched from +0x6A4; -1 none)
  std::uint8_t x7b2 = 0;        // +0x7B2 (its kind, latched from +0x7B3)
  // The Force highlight (800F7B44, drawn by 800F78FC):
  float x740 = 0.0f;            // +0x740 (the fade, 0 .. 0.1)
  float x744 = 0.0f;            // +0x744 (the fade's target)
  float x748 = 0.0f;            // +0x748 (the delay before it may start, 0.2)
  float x74c = 0.0f;            // +0x74C (the size)
  float x788 = 0.0f;            // +0x788 (held at full, 0.333)
  std::int16_t x7a8 = 0;        // +0x7A8 (the special drawn)
  float x604[3] = {};           // +0x604 (the centre)
  float force_hold = 0.0f;      // +0x6A8 (kept while the button is held; 0.5 at the start)
  float force_fade = 0.0f;      // +0x75C ("JForceUse" level)
  float force_time = 0.0f;      // +0x82C (type 0: how long it is held before it gives)
  std::int16_t force_yaw = 0;   // +0x790 (toward the record)
  std::uint8_t look_on = 0;     // +0x7DA
  std::uint8_t x7b3 = 0;        // +0x7B3
  // The Force throw (800F5C34, state 0x16; records by index, -1 none):
  std::int16_t x7a4 = 0;        // +0x7A4 (the throw's anim: 0x2B saber out, else 0xD)
  int x690 = -1;                // +0x690 (the record thrown)
  int x698 = -1;                // +0x698 (the record picked this frame)
  Creature* x69c = nullptr;     // +0x69C (the throw's target)
  NuSpecial x634;               // +0x634 (the record's special, copied: the part's special)
  bool x630_fixed = false;      // (+0x630 = 802E1CDC, Maul_F's fixed start: port flag; else the special's matrix)
  NuSpecial x630_sp;            // (+0x630 points at this special's matrix (800133FC / its animation's): the port
                                //  keeps the special and reads the matrix at the throw)
  std::uint8_t x7d3 = 0;        // +0x7D3
  std::uint32_t force_blocked[12] = {};  // +0x7EC (a bit per nearby record: line of sight blocked)
  float* force_timers = nullptr;        // +0x81C (0x180 floats: time since each was checked; the world's tables
                                        //   +0x5CC / +0x5D0 for the two players (800A489C), else none)
};

// The parts of the 0x1098-byte record the port keeps (original offsets).
struct Creature {
  std::uint32_t f208 = 0;       // +0x208 (2 always, 0x4002 a player, 0x40 without level flag 0x20, 0x800 not drawn)
  std::uint32_t f20c = 0;       // +0x20C (bit 31 used, 0x80000 from 800D04BC)
  std::uint32_t f105c = 0;      // +0x105C (bit 0: uses doors (801070BC): players (800A489C), the party
                                //         (800C78EC), characters with info flag 0x400 (800A4C78); mask 2: CanCollectCoins
                                //         8013B384, never read; mask 4: CanShootOffScreen)
  int index = 0;                // +0x291 (array index; +0xEEC record +0x7B1)
  int player = -1;              // +0x284 (player number, -1 none)
  int type = -1;                // +0x1074
  const CharEntry* chr = nullptr;  // +0x64
  CharSlot* slot = nullptr;        // +0x60
  float scale = 1.0f;           // +0xB8
  float pos[3] = {};            // +0x6C (also +0x90 / +0x9C / +0xA8 at spawn)
  float prev_pos[3] = {};       // +0x9C (800A696C: +0x6C at the frame's start)
  float prev_mid[3] = {};       // +0xA8 (800A696C: +0x90 at the frame's start; spawn: pos)
  std::uint16_t rx = 0, ry = 0, rz = 0;  // +0x27C / +0x27E / +0x280
  std::uint8_t mode = 2;        // +0x107E (the matrix order of 800A8FF4)
  std::uint32_t layers = 1;     // +0x1060 (draw layer mask: info +0xA0 at spawn)
  float world[4][4] = {};       // +0xC8
  bool drawn = false;           // +0x28C
  std::int16_t first_anim = 0;  // +0x4A (the anim at spawn)
  AnimState anim;               // +0x08
  float vel[3] = {};            // +0x78 (units a second)
  float tvel[3] = {};           // +0xF3C / +0xF40 / +0xF44 (the velocity aimed at)
  std::uint16_t yaw = 0;        // +0x1066 (facing; copied to +0x27E)
  std::uint16_t yaw_want = 0;   // +0x1068
  std::uint8_t grounded = 1;    // +0x285 (bit 0 on the ground: the sweep's +0x1065; bit 1 near the floor, 800D51E4)
  float radius = 0.0f;          // +0xBC (entry +0x2C x scale: 800D4D64)
  float yscale = 0.0f;          // +0x1030 ((entry +0x34 - +0x30) / (2 entry +0x2C): 800D5090)
  float box_r = 0.0f;           // +0x1EC (the hit / collision box across: 800D4CD0)
  float box_h = 0.0f;           // +0x1F0 (the box up: 800D4CD0)
  std::uint8_t x7de_box = 0;    // (LSW_TRACE_BOX: the shield box was reported; not in the original)
  float height = 0.0f;          // +0x101C (entry +0x30: the collision centre above the feet, x scale)
  float top = 0.0f;             // +0x1020 (entry +0x34, 800D5090)
  float mid[3] = {};            // +0x90 (800D3814: the next frame's centre: pos + +0x84 dt, half way up)
  float box_min[3] = {};        // +0x188 (800D3814: mid -+ +0x1EC (x, z) / +0x1F0 (y))
  float box_max[3] = {};        // +0x194
  float head[3] = {};           // +0x1A0 (800D3814: the box's top centre at the next frame's x / z)
  float foot[3] = {};           // +0x1AC (800D3814: the box's bottom centre at the next frame's x / z)
  float x1bc = 0.0f;            // +0x1BC (800D3814: pos y + +0x101C x scale + vel y x dt; 800E6638's hover)
  float x1d0[3] = {};           // +0x1D0 (800D1174: the position, every frame it runs)
  float x1dc[3] = {};           // +0x1DC (800D1174: the safe position at a path checkpoint; +0x20C 0x40000)
  float v84[3] = {};            // +0x84 (800A696C's end: = +0x78, before the move 800A76AC; 8009098C reads it)
  float mass = 0.0f;            // +0xB4 (800D197C: info +0x28 x +0xB8; the creature pushes' weights)
  std::uint64_t own_bit = 0;    // +0x1F8 / +0x1FC (800D04BC: 1 << index, 8015AA00(0, 1, +0x291))
  std::uint64_t touching = 0;   // +0x200 / +0x204 (800D2AF0's callbacks: the own bits of the creatures it overlaps)
  float push[2] = {};           // +0x210 / +0x218 (801031E0: out of a pusher; the mover's next target x / z)
  std::int16_t own_platform = -1;  // +0x1090 (801031E0: the pusher's platform, off during this creature's sweep)
  std::uint8_t sweep_r0 = 0;    // +0x1064 (the sweep's result bytes; +0x1065 -> +0x285)
  std::uint8_t sweep_ground = 0;
  std::int16_t platform = -1;   // +0x282 (8005A43C after the sweep)
  std::int16_t floor_platform = -1;  // +0x107A (800D2C5C)
  std::uint8_t contact = 0;     // +0x107C (DAT_8040AE70 after the sweep)
  std::uint8_t surface = 0;     // +0x289 (the floor's surface type, 800D2C5C)
  float floor = 2000000.0f;     // +0x220 (the floor height, 2000000 none)
  float prev_floor = 2000000.0f;  // +0x21C (+0x220 kept by 800A696C before the move)
  std::uint8_t prev_grounded = 0; // +0x286 (+0x285 kept by 800A696C)
  float flagged = 2000000.0f;   // +0x224 (800D2C5C: the floor query's flagged surface, DAT_8040AE64)
  std::uint8_t flagged_type = 0xFF;  // +0x287 (8005A5E0 & 0xDF (> 6: 0); 0xFF none)
  float cam_d2 = 0.0f, cam_d = 0.0f;  // +0x104C / +0x1048 (800D5264: the distance to the frame camera's eye)
  float fade = 0.0f;            // +0x1050 (800D3ACC: 1 near, 0 far, by the level's +0x80 / +0x84)
  float loc_shadow_r = 0.0f;    // +0x1054 (800A2498: the locator shadows' radius)
  std::uint16_t loc_shadow_mask = 0;  // +0x1072 (800A2498: info +0xBA, or the type's own)
  std::uint16_t tilt[2] = {0, 0};       // +0x106A / +0x106C (the floor's angles about x / z, turned toward:)
  std::uint16_t tilt_want[2] = {0, 0};  // +0x106E / +0x1070 (800CFD80 of the floor normal, 800D2E44)
  float shadow_m[4][4] = {};    // +0x108 (800A8FF4: the shadow's matrix; valid with +0xF28 bit 0x200)
  float refl_m[4][4] = {};      // +0x148 (800A8FF4: the reflection's matrix, 800CF9D8; valid with +0x1080)
  float refl_plane = 2000000.0f;  // +0x1040 (800D2C5C: the mirror's coordinate, 2000000 none)
  std::uint8_t refl_axis = 0;   // +0x107F (800D2C5C: 0 none, 1 x, 2 y (a shiny floor), 3 z)
  std::uint8_t refl = 0;        // +0x1080 (800A8FF4: drawn with a reflection this frame)
  float floor_n[3] = {0, 1, 0}; // +0xF48 (the floor normal; 801D597C (0, 1, 0) without a floor)
  float contact_rec[7] = {};    // +0x638..+0x650 (the last wall contact)
  std::uint32_t f28 = 0;        // +0xF28 (0x2000 in water; 0x1000 the head turn's target out of reach, 800FBB08;
                                //  0x20000 an AI at full walk speed off screen / rejoining: sweep x 2.5 / run, 800A696C)
  // The joint turns (part 158): 800FB6B0 / 800FBB08 (the head), 800FBF98 / 800FC1BC (info +0xCA / +0xCB joints)
  // fill them from the control callbacks; every pose of the creature takes them (800A8DAC -> 800944CC).
  NuJointTurn turns[3];         // +0xF60 (0x34 each)
  std::uint8_t nturns = 0;      // +0x1083 (this frame's count)
  // The look-at (80103680): the point looked at (its address: the same request keeps its timer), a copy of it,
  // the time left (+0x100C, from hold + rest) and the rest part (+0x1010: the head turns while time >= rest).
  const void* look_key = nullptr;  // +0xFFC
  float look_at[3] = {};        // +0x1000
  float look_time = 0.0f;       // +0x100C
  float look_rest = 0.0f;       // +0x1010
  std::int8_t look_prio = 0;    // +0x1088
  std::int8_t x1085 = 0;        // +0x1085 (hit points)
  std::int8_t x1084 = 0;        // +0x1084 (the hit points at the start: info +0xC2)
  std::uint8_t dead = 0;        // +0x28F (800D3054: 1 dead, 3 another kind; 0 alive)
  // +0x294: the crowd priority (80128D58, each frame for a listed AI creature: creature count - index, | 0x8000 +0x20C
  // 0x40000000, 0x4000 +0x444 < 0, 0x2000 +0x440 bit 0, 0x1000 +0x444 0x40000000, 0x800 its pad's +0x5A 0x4000, 0x400
  // off its link, 0x200 no destination radius); 8008CF0C ors 0x800 in between. +0x296: the highest priority that
  // pushed it this frame (80088CD8), 0 at the listing.
  std::uint16_t x294 = 0;
  std::uint16_t x296 = 0;
  std::uint8_t posed = 0;       // +0x290 (800AA92C: posed this frame; 800A8FF4 moves it to AI +0x7DE)
  std::uint8_t age = 0;         // +0x107D (frames since it was placed, up to 0xFF: 800D197C)
  std::uint32_t f24 = 0;        // +0xF24 (2: no hit anim; 0x80000000 hit; 0x2000000 can smack Force objects)
  float x102c = 0.0f;           // +0x102C (above 0: hits ignored)
  float x1044 = 0.0f;           // +0x1044 (after a hit: 0.4 s without another, 800D407C)
  // The .rtl lights for this creature (rtl/rtlif; 8013FB54 at placement, 800D149C each update, 8013F548 at draw):
  RtlSample rtl;                // +0x468 (0x144: colours +0x4E0, directions +0x504, ambient +0x528)
  float light_amb[3] = {};      // +0x5AC (the ambient eased toward +0x528)
  float light_col[3][3] = {};   // +0x5B8 (the colours eased toward +0x4E0)
  float light_dir[3][3] = {};   // +0x5DC (the directions eased toward +0x504, normalized)
  float x1024 = 1.0f;           // +0x1024 (800D197C: 1 - +0x1034 / +0x1038 while +0x28F is 1, else 1: the size factor)
  float x1034 = 0.0f;           // +0x1034 (dead: time since)
  float x1038 = 0.0f;           // +0x1038 (dead: how long until removed, 0.5)
  float x103c = 0.0f;           // +0x103C (dead: the respawn wait)
  // The level's spawn records (aisys.cpp, part 35):
  std::uint8_t x346 = 0xFF;     // +0x346 (its spawn record, 0xFF none)
  ScriptCtx script;             // +0x2A0: its script context (+0x2F0 = the creature)
  // Cleared when a script action starts (record +0xB0 / +0xB2 / +0xB3 / +0xB4 / +0xB8 / +0xBC / +0x130 / +0x134):
  std::uint8_t x350 = 0, x352 = 0, x353 = 0;  // +0x350 / +0x352 / +0x353
  std::uint8_t x351 = 0;        // +0x351 (1: the rotational mover 800EA630; 8014F86C)
  float xf04 = 1.0f;            // +0xF04 (with +0xF24 0x400: the speed x AI +0x730; 800A333C 1)
  int x354 = -1;                // +0x354 (record +0xB4: GoToLocator's locator, by index; -1 none)
  float x358 = 0.0f, x35c = 0.0f;  // +0x358 / +0x35C
  int x3d0 = -1;                // +0x3D0 (record +0x130: the route's next node, by index; -1 none)
  float x3d4 = 0.0f;            // +0x3D4 (record +0x134: GoToLocator / GoToOrigin's radius)
  std::uint8_t x40c = 0;        // +0x40C (spawn state: 0 to place, 1 waiting (+0x458), 2 placed, 3 never)
  int x454 = 0;                 // +0x454 (times placed)
  float x458 = 0.0f;            // +0x458 (the wait before placing)
  struct AiGroup* group = nullptr;  // +0x390 (its spawn group)
  std::uint8_t x394 = 0;        // +0x394 (member number)
  std::uint8_t x395 = 0;        // +0x395 (formation column = n % cols)
  std::uint8_t x396 = 0;        // +0x396 (formation row = n / cols)
  int x398 = -1;                // +0x398 (the record's area, by index)
  int x39c = -1;                // +0x39C (the record's locator, by index)
  // The record's path (+0x10C, 8008F57C) and its link (+0x110, 8008B204), by index (-1 none); then the link's
  // direction (+0x114: 0 toward its second node), flags (+0x118), place along it (+0x11C, 0..1) and across (+0x120).
  // (aimove.cpp, part 38.)
  int x3ac = -1;                // +0x3AC
  int x3b0 = -1;                // +0x3B0
  std::uint8_t x3b4 = 0;        // +0x3B4
  // +0x3B8 (record +0x118): the high half = the next node the tracking tests (8008A04C), the low half flags:
  // 0x8000 on the link, 0x4000 was on it, 0x2000 the link's set chosen, 0x1000 a node no wider than the creature.
  std::uint32_t x3b8 = 0;
  float x3bc = 0.0f, x3c0 = 0.0f;  // +0x3BC / +0x3C0
  float x3c4[3] = {};           // +0x3C4 (record +0x124: the nearest point on the path)
  int x3e4 = -1, x3e8 = -1;     // +0x3E4 / +0x3E8 (record +0x144 / +0x148: the link pair 8008BCC0 last did)
  float x3ec[3] = {}, x3f8[3] = {};  // +0x3EC / +0x3F8 (record +0x14C / +0x158: its two corner points)
  int x3dc = -1;                // +0x3DC (record +0x13C: mode 4's next link (8008E650), -1 none)
  std::uint8_t x397 = 0;        // +0x397 (record +0xF7: its direction, 0 = from its first node)
  int x3d8 = -1;                // +0x3D8 (record +0x138: a special link's node (8012AD98 / 8012A8C8), -1 none)
  std::uint16_t x408 = 0;       // +0x408 (record +0x168: the path's set mask)
  // +0x348 / +0x34C (800A3650): the path sets this creature may use, one bit per index of the level's type list
  // (8012CD50: the character's file name); all ones in free play (not for script creatures) or for "Everyone".
  std::uint64_t x348 = 0;
  std::uint8_t x1082 = 0;       // +0x1082 (800A3650: 0)
  float x1058 = 3.4028235e38f;  // +0x1058 (800A3650: FLT_MAX)
  float x3e0 = 0.0f;            // +0x3E0 (800A3650: 0)
  std::uint16_t x342 = 0xFFFF, x344 = 0xFFFF;  // +0x342 / +0x344 (800ABB94: 0xFFFF)
  // The destination (8008F45C): +0x410 (record +0x170), dist +0x41C, radius +0x420, its path ref +0x424..+0x438.
  float x410[3] = {};
  float x41c = 0.0f, x420 = 0.0f;
  int x424 = -1, x428 = -1;     // +0x424 / +0x428 (path, link: by index)
  std::uint32_t x42c = 0;       // +0x42C
  float x430 = 0.0f, x434 = 0.0f, x438 = 0.0f;  // +0x430 / +0x434 (t along the link) / +0x438
  // The move: anchor +0x320 (record +0x80, below) and its radius +0x32C, the point walked to +0x330 and the step
  // +0x33C (AddCreature: info +0x6C for type 1, else +0x1EC, + 0.05).
  float x32c = 0.0f;
  float x330[3] = {};
  float x33c = 0.0f;
  std::uint8_t x347 = 0;        // +0x347 (record +0xA7)
  float use_force_at[3] = {};   // (UseForce: +0x19C points at the record's matrix row 3; the port keeps a copy here)
  float x360[3] = {};           // +0x360 (record +0xC0: a point 1 ahead of the locator / origin, faced on arrival)
  float x3a0[3] = {};           // +0x3A0 (record +0x100: 800D3814's floor centre)
  std::uint32_t x444 = 0;       // +0x444 (record +0x1A4)
  float x448 = 0.0f;            // +0x448 (record +0x1A8: the leash, DAT_8040900C = 0)
  std::uint32_t x44c = 0;       // +0x44C (record +0x1AC: the link flags it may use, 800A3650)
  std::uint32_t x450 = 0;       // +0x450 (record +0x1B0: the special link's flags)
  float x460 = 0.0f;            // +0x460 (record +0x1C0: time off a link)
  const float* x43c = nullptr;  // +0x43C: a point to face (FacePlayer: the lead player's +0x6C)
  // Awareness (aiaware.cpp, part 41; record +0x54.. = creature +0x2F4..): the nearest of the other side known
  // last round (+0x2F4, distance +0x2F8) and this round (+0x2FC / +0x300), the opponent (+0x304 / +0x308) and
  // this round's target (+0x30C / +0x310); +0x318 the creatures it is aware of (bit = index; record +0x78 /
  // +0x7C); +0x658 those it ignores this round; +0x244 2 while someone knows of it; +0xEFC the player who hit
  // something near it, kept for +0xF00 s.
  Creature* x2f4 = nullptr;
  float x2f8 = 0.0f;
  Creature* x2fc = nullptr;
  float x300 = 3.4028235e38f;
  Creature* x304 = nullptr;      // +0x304 (cleared by SetSide)
  float x308 = 0.0f;
  Creature* x30c = nullptr;
  float x310 = 3.4028235e38f;
  std::uint64_t x318 = 0;
  std::uint64_t x658 = 0;
  float x244 = 0.0f;
  Creature* xefc = nullptr;
  float xf00 = 0.0f;
  Creature* xef0 = nullptr;     // +0xEF0 (the creature it attacks: set with the attack button, 0 each frame)
  float xf08 = 0.0f;            // +0xF08 (SetDefensive: 4 s of blocking, counts down in 800D197C)
  void (*xef4)(Creature&) = nullptr;  // +0xEF4 (called each frame while dead, 800D0964: the diner's 800CF198)
  int x404 = -1;                // +0x404 (a locator to be placed at, by index; used once)
  std::uint32_t x440 = 0;       // +0x440 (0x1000000 from the record's flags bit 0)
  float xf30 = 1.0f;            // +0xF30 (800EF8F4: the big jump's height factor, >= 0)
  int xf38 = -1;                // +0xF38 (SetDoomedEscapeLocator 8012EE28: the locator, by index, an AI falling into a
                                //  hazard (800A76AC) jumps to instead of dying; -1 none; +0xF28 0x10000 hurt first)
  float x1e8 = 0.0f;            // +0x1E8 (800A76AC: time pushing at a wall (contact, normal y < 0.707), counted down
                                //   otherwise; 0 in the big jump (800EFB08) and at 800A3224. 8012A2EC / 8012AD98 read it)
  float xf34 = 0.0f;            // +0xF34 (800A696C: time not drawn; 0 while +0x28C)
  float xf10 = 0.0f;            // +0xF10 (AI run speed; 0 = info +0x18; script SetRunSpeed 801326F0)
  float xf14 = 0.0f;            // +0xF14 (AI walk cap; 0 = info +0x14; script SetWalkSpeed 80139D84)
  float xf20 = 0.0f;            // +0xF20 (800AD23C: how long the camera line's result has held, up to 0.5)
  float xf0c = 0.0f;            // +0xF0C (8012AD98: a jump link's distance to its far node, stages 2 / 3)
  std::uint8_t x108a = 0;       // +0x108A (a special node's kind: 1 the zip-up (8012AD98 0x18), 2 the big jump (0x1000))
  std::uint8_t x108b = 0;       // +0x108B (8012A8C8: its step)
  float x108c = 0.0f;           // +0x108C (8012A8C8: its timer, counts down)
  float speed = 0.0f;           // +0x22C: |velocity| (80094FA0 each frame; with no horizontal part |vel y|)
  float hspeed = 0.0f;          // +0x230: the horizontal speed (x / z) (read by 8010A0D8 gunship_trail; 800913BC not ported)
  float x234[4] = {};           // +0x234..+0x240 (the record's +0x98..+0xA4)
  float x1c4[3] = {};           // +0x1C4 (where it was placed)
  float x320[3] = {};           // +0x320 (where it was placed)
  // +0xEF8: the magnet's pull point (80107DA4: the address of its spline's second point; the port keeps a copy and a
  // flag). Read by the mover (800E8B1C: faced), the AI stick (800A696C: speed 0), the link walk test, the anim pickers
  // (0x2F / 6 / by +0x7D7); cleared at the end of 800A76AC.
  bool pulled = false;
  float xef8[3] = {};
  std::uint32_t xf2c = 0;       // +0xF2C (80128D58: the closed link's flags (+0x450) free play is switching for)
  std::int16_t x1076 = 0;       // +0x1076 (80128D58: the type the free-play switch started from; -1 none)
  std::uint8_t x1089 = 0;       // +0x1089 (80128D58: +0x40B when that switch started)
  std::uint16_t x1078 = 0xFFFF; // +0x1078 (its portal room, 8001E430: not ported)
  std::int8_t x1081 = 0;        // +0x1081 (-1 after its bolt hit a platform / creature)
  // GoToDoorTrigger (8012D8F8, part 443): +0x660 the door trigger obstacle walked to (by index, -1 none), +0x664 1 while
  // walking to it, +0x66C.. its path ref (path, link, word +0x674 (the direction byte first), flags +0x678, along
  // +0x67C, across +0x680). LocatedCollectable (8012D56C, part 462) uses the same words for a stud: +0x660 the stud (here
  // its index in the type-0 list, -1 none), +0x668 the node its search started from (the flags' byte +0x679).
  int x660 = -1;
  std::uint8_t x668 = 0;
  int x664 = 0;
  int x66c = -1, x670 = -1;
  std::uint32_t x674 = 0, x678 = 0;
  float x67c = 0.0f, x680 = 0.0f;
  float x684[3] = {};           // +0x684 (the script's aim point, 801302FC: not ported)
  float x690[3] = {};           // +0x690 (its previous frame)
  std::uint8_t x40a = 0xFF, x40b = 0;  // +0x40A / +0x40B
  std::int16_t x340 = -1;       // +0x340
  CreatureAI ai;                // +0xEEC
};

// 800A3650: the AI's flags and state reset from the character (link flags +0x44C, path sets +0x348, awareness,
// the route 800ABB94 and its tracking 8008A04C). Called at placement, script spawns, a character switch and for
// the players at the mode start (800B4DF0).
void CreatureAIReset(Creature& c);

// 801DE6D5[state + 1]: the AI state's flags (1 no stick turning, 2 no stick velocity, 4, 8 the fall anim).
struct CreatureAttack {
  int kind;     // the saber kind (effect / block kind)
  int special;  // the Force special
};
CreatureAttack CreatureAttackValues(int type, bool alt);  // 800AC534
// 800D3C18(c, only, except, light_flags): c's Lego pieces (layer rigid specials, numbered across info +0xAC's layers)
// thrown as parts; only / except a number or -1.
void CreatureDeathDebris(Creature& c, int only, int except, int light_flags);
void CreatureDebrisAll(Creature& c, int light_flags);  // 800D532C
std::uint8_t CreatureStateFlags(int state);

// The byte at +0x650: the last wall contact record's +0x18 word's first byte (its terrain type).
std::uint8_t CreatureContactType(const Creature& c);

// The world's creature array (world +0x2E0) and DAT_8040B058 (last used index + 1).
// 800A34B0: the floor under the creature (+0x220, platform, surface, normal).
void CreatureFloorProbe(Creature& c);
// 800A41D8(c, type, old type): the creature becomes another character (model loaded, type < 0x85, not its own):
// entry / slot / AI flags / collision / anims / AI reset, its link and place kept; set on the floor (0xF from or to:
// the hover's offset).
void CreatureSetCharacter(Creature& c, int type, int old_type);
// 800D4CD0: the box size +0x1EC / +0x1F0 = +0xBC / +0xC0 (the radius, radius x yscale), except a creature placed
// (+0x107D) with its deka shield up (AI +0x6AC == 1.0, DAT_801A523C), posed this frame (+0x290) and a shield locator
// (info +0xDC, its slot's +0x14 entry): both = +0x1024 (1 here) x info +0x6C (the shield's radius). Also inline in
// 800D197C every frame.
void CreatureBoxSize(Creature& c);
// 800A5DBC(c, dir, sound): free play's character switch (L back / R on, held: 1 s, then every 0.25 s) through the
// 56 types at 801D5358, to the next one loaded and unlocked; dir 1 / -1 forced back (2.. on); sound "ToggleChar".
void CreatureFreePlaySwitch(Creature& c, int dir, bool sound, float dt);
// 800ABA9C(c, mode): on the floor found (mode 0 always; else only when at or below it); vel y -1.
bool CreatureSnapToFloor(Creature& c, int mode);
Creature* CreatureAt(int i);
int CreatureCount();
// 800D515C(type, f208 bits, dead too): the first creature in use (+0x20C 0x80080000) with those +0x208 bits (0: any)
// and that type (-1: any), alive unless dead_too; null.
Creature* CreatureFindType(int type, std::uint32_t f208, bool dead_too);
// The creatures in use (+0x20C 0x80080000, dead ones too) with any of the +0x208 bits.
int CreatureCountFlag208(std::uint32_t bits);
// 800D05E0: a creature taken out of the world.
void CreatureRemove(Creature& c);
// 800D3054(c, how): a creature dies (how 5: no effects).
void CreatureKill(Creature& c, int how);
// DAT_8040B1B8: the player whose death cut was asked for (800D3054; never cleared), for the cut's model swaps (8011C4B8).
const Creature* CreatureDeathCutPlayer();
// 800D5378(c, kind): a player's studs (AI +0x140) lose 2000 (kind 1) / 1000 (2), at most what it has; the loss (rounded
// down to tens). Nothing with invincibility (DAT_801D5996). (level_cbs.cpp)
int StudsLose(Creature& c, int kind);

// 800A489C's players (801D5338, 8) and count (DAT_80409128).
extern Creature* g_players[8];
extern int g_player_count;
// 800A45BC(n) (the level change): the players 801D5338[0..n-1] that exist, in order, into the carry tables:
// 8040B024 their types (+0x1075; with DAT_80409018 (free play's swap: not ported) 803E82B4[i x 2]), 8040B02C the pad
// bit (+0x20C >> 24 & 1), 8040B034 the weapon out (0 in state 7, +0x7CC 2, or +0x7B4 and +0x7CC both 0; else 1),
// 803E04D0 the studs (AI +0x140), 8040B03C hovering (+0x7CB 1, unless type 0xF with the weapon away), 8040AFBC the hit
// points (+0x1085; dead (+0x28F): +0x1084). The rest of 8040B024 0xFF; DAT_80409018 = 0.
void CreatureCarryPlayers(int n);
// DAT_80409014, read by the next 800A489C: 0 none, 1 the carried pair (types, pad bits, studs, hit points, weapon), 2
// the pad bits only.
void CreatureSetCarryMode(int mode);
// The status screen's copy (the level change, after a status level): types / pad bits of 2 players, the rest 0xFF / 0;
// weapon and studs 0 (8040AFBC kept).
void CreatureCarryFromStatus(const int type[2], const std::uint8_t human[2]);

// 800ABFCC(x, the creature's Nu pad): its pad fades out over x seconds (80044F28(0, 0, x, pad)).
void CreatureRumble(const Creature* c, float x);
// 800AC0C0(x, y): every player creature (801D5338.., +0x20C 0x1000000) the same; y unused.
// 800AC020: the "sustain" call; never rumbles (both values 80044F28 tests are 0).
void CreatureRumbleSustain(const Creature* c, float x);
void PlayersRumble(float x);

// The level's creatures go (the world's array emptied; the original's per-world array is reused).
void CreaturesClear();
// 800D4C88 (800CB8F0, the world start): the world's creature array zeroed (80155D54 over 0x42600 bytes, then again by
// 800951FC) and DAT_8040B058 = 0. Nothing else: pads and the player pointers stay as they are.
void CreaturesWorldStart();
// The Force push-back source (DAT_8040973C / DAT_8040A720): 80103F70 sets it, 80103F64 clears it. 800F77A4 (every
// control callback) pushes other creatures inside radius - 0.2 into state 0x28.
// 800EF8F4(factor, c, target, slam): the big jump (state 0x24) toward a point, its height x factor; slam = the landing
// blast (+0xF28 0x4000).
void CreatureBigJump(Creature& c, float factor, const float target[3], unsigned slam);
// 8012A718: put at a path node when out of view (not drawn for 1 s, the node's sphere outside the view); true when moved.
bool CreatureWarpToNode(Creature& c, const float node[3]);
// 8012A2EC: an AI pushing at a wall for 2 s back to its checkpoint (+0x1DC).
void CreatureStuckReturn(Creature& c);
// 8010BD90: the pod trail's instance ids (801DEC0C..28) forgotten (800B4DF0 for the pod races, their block start).
void PodTrailReset();
void CreatureSetForceBack(Creature* c, float radius);
void CreatureClearForceBack();
Creature* CreatureForceBackSource(float* radius);
// 800C8E38 (its first part): the 8 start positions (803E8284) and angles (803E82A4).
void CreatureStartPositions(const LevelWorld& w);
// 800A55D4.
Creature* AddCreature(int type, int player);
// 803E8284[i]: start position i.
const float* CreatureStartPos(int i);
// 803E8284[i] / 803E82A4[i] set (800C8CE4: a door's arrival points), and the angle.
void CreatureSetStart(int i, const float p[3], std::uint16_t angle);
std::uint16_t CreatureStartAngle(int i);
// 800A489C: the level's players.
void CreatureSpawnPlayers(const LevelWorld& w);
// 800A474C (WorldStart, after the level's start callback): a dynamic light for each of the first two players
// (AI +0x820): point, the character's saber colour (info +0xC5..+0xC7 / 255), radius 0..1.25.
void CreaturePlayerLights();
// 800A4E68(c, aisys): a creature from a spawn record (+0x346) placed and made active (+0x20C 0x80000).
struct AiSys;
void CreatureAISpawn(Creature& c, AiSys& s);
// 8012C1C8(type, pos, angle, script, path ref, group (none), no_snap): a creature made for an AI script, at its Base
// state (null when the model isn't loaded).
struct AiPathRef;
struct AiGroup;
Creature* CreatureScriptSpawn(int type, const float pos[3], int angle, const char* script, const AiPathRef* ref,
                              bool no_snap, AiGroup* group = nullptr);
// 800A39A8(c, 1, 0, ..) for each player at mode start (800B44EC): back to its start position and angle.
void CreaturePlacePlayers(const LevelWorld& w);
// 800D197C's creature pass (the parts ported): players' controls (800A696C: the pad's stick, the on-foot
// mover 800E8B1C), 800A76AC (position, the anim callback char +0x18, the anim advanced). Others: their anim
// only (no AI).
void CreatureUpdate(float dt);
// 800D0964's dead branch (+0x20C 0x80080000, +0x28F set), run in its index loop before 800D197C.
void CreatureDeadStep(Creature& c, float dt);
// 800A8FF4: each creature's world matrix (+0xC8).
void CreatureUpdateMatrices();
// 800AA92C: draw the creatures not marked 0x800.
// render false: the pose and its locators only (the headless runs: not in the original, which always draws).
void CreatureDraw(bool render = true);
// 800D5264: +0x104C / +0x1048 = the (squared) distance to the frame camera's eye.
// 800CFD80(n): the floor angles of a normal: a (DAT_8040B05C) about x, b (DAT_8040B05E, already negated) about z.
// The surface table's flags (801DCA34 + 8 t, u16 at +6).
unsigned CreatureSurfaceFlags(int s);
void CreatureFloorAngles(const float n[3], std::uint16_t& a, std::uint16_t& b);
void CreatureCameraDistances(const float eye[3]);
// 800A2498 / 800A2A9C: the locator shadows (probe one floor a frame; queue them).
void CreatureLocatorShadowProbe();
void CreatureLocatorShadows();
extern int g_creature_frames;  // DAT_8040AFC4 (0 at mode start, +1 after each frame's render end)
// 800D149C: the creature's .rtl sample at its centre (+0x90), the surface fades and the eased lights.
void CreatureLightUpdate(Creature& c, float dt);

// The hits other code deals (part 44): 800D407C(attacker, t, dmg) (2 killed, 1 hurt, 0 none), 800D4810 (a deka
// shield's hit), 80103DC0 (the block anim +0x796: one of 0x1D..0x1F the slot has, not the last).
int CreatureTakeHit(Creature* attacker, Creature& t, int dmg);
// DAT_80409448: set by a Tusken's shot on the pod race (800B5F8C: "Pod_TuskHit" played); 800D407C reads and clears
// it at entry, and with it set plays no hurt sound.
extern bool g_pod_tusk_hit;
void CreatureShieldHit(Creature* attacker, Creature& t, int dmg);
void CreaturePickBlockAnim(Creature& c);
void CreatureSpecialCancel(Creature& c, int p2);  // 801261FC
void CreatureSaberSparks(Creature& c);            // 800F1220
// 800D4FDC(t, c): knocked down: unless in state 0x1B, 800ABA78 and 800A2F94 (+0x6AC kept), state 0x1B for t
// seconds with anim 0x47 (types 0x1D / 0x1E: 801044F0, not ported), the rumble 0.1 (800AC020, not ported).
void CreatureKnockDown(Creature& c, float t);
// The character's anim slot holds anim idx (slot +0xC + 4 idx).
bool CreatureHasAnim(const Creature& c, int idx);

// DAT_8040B004 (the play type of this frame) at the mode start (main 800A0844, after 8010B5F0): the level entry's
// +0x43 (world playtype).
void CreaturePlaytypeModeStart(int playtype);
// DAT_8040B068, the pod race number: 1 after an area change (800C9238), 1..9 from the pod races' mode callbacks.
int CreatureRace();
void CreatureSetRace(int race);
// DAT_8040AFE8 (80103D18's sum; 8014E468 zeroes it during the start countdown).
void CreatureSetSpeedSum(float v);
float CreatureSpeedSum();
// DAT_8040B000: the level's scroll speed (entry +0x64).
float CreatureSockSpeed();
// DAT_80409768 [slot]: a player pod's throttle (slot 0 / 1).
float CreaturePodThrottle(int slot);
// 8000E318 / 8000E498: the matrix turned about its own x / y axis (rows 1 / 2, rows 0 / 2).
void MtxTurnX(float m[4][4], int a);
void MtxTurnY(float m[4][4], int a);

// 800AD23C (the camera update, after 800ACCC8): the players hidden from the camera. For each player (801D5338 / 533C)
// on its frame parity, a line from the eye to a random point of its collision ellipsoid; +0xF28 0x80 = blocked
// now, 0x40 = blocked (or not) for 0.5 s (+0xF20). Off in the two-player demo and on level 0x31.
void CreatureCameraHidden(const float eye[3]);
// 8010403C (800B44EC, the mode start): the swap trails (803FFE2C, 2 x 0x38) ended (timer +0x34 = 0.5).
void CreatureSwapModeStart();
// 800B44EC's parts: 80103D18 + 800ABCC8 (after the placements), 800E82B8 (the pods), the +0xF28 flags at its end.
void CreaturesModeStartPlayers();
// 800ABCC8: aisys +0x1380 / +0x1384 = the player slots' creatures with +0x20C 0x1000000 (player 1, then 2).
void CreaturesPadPlayers();
// 800EC9B8(c, o): c's player role handed to o (or, o unfit, the first fit of the 8 slots: in use, not c, alive,
// not a player, not +0xF24 8) by 800EC68C, the player bits exchanged. The creature that took it, or null.
Creature* CreatureTagSwap(Creature& c, Creature* o);
void CreaturePodsModeStart();
// 800C9238, area 3: DAT_8040975C = the length of anim 1 of type 0x22's model (the pods' anim wrap, 80100910).
void CreaturePodsAreaStart();
void CreaturesModeStartFlags();
// 8009F224's player part (after 8009ED84 per pad: pads[i] = its read mode result): a player not in the game
// (no player bit) joins on its pad's Start, or by the rejoin timer DAT_804099B0, as its character when on screen,
// else as another character on screen (800EC9B8). (The pause, 8009EC80, is not ported.)
void CreaturePlayersJoin(const int pads[2], float dt);
// DAT_804099B0: the rejoin timer (2 s after a drop, 0.01 to rejoin at once), counted down in 8009F224.
extern float g_rejoin_t;
// 800EC2F4 (main, after 800BA390): the swap trails' sparkles (effect 0x25 player 0 / 0x26 player 1) for 0.5 s.
void CreatureSwapTrails(float dt);
// 8009FB78 (unpaused, no minicut, after the parts): the saber clash sparks' wait DAT_80409734 counts down.
void CreatureSparksTick(float dt);

// Both player slots hold player characters (801D5338 / 533C +0x20C 0x1000000).
bool CreatureBothPlayersIn();
// 8009EC80(player): the pause opened (DAT_8040912C 1, menu 2 (0x3F3 with the card gone: DAT_80408C48 / BF0, not
// ported), sound effects stopped, the music paused, "MenuSelect", the players' AI +0x6F8 = 0 / +0x764 = 1, ...).
void PauseOpen(int player);
// 800A1C18: the pause closed (flag 0, the cursor kept, the menus reset, the music resumed, "MenuBack").
void PauseClose();
// 800D1840(slot, 1): the player drops out from the pause menu (the pause closed on the way).
void CreatureDropOutMenu(int slot);

// 800B1318's Yes with both players in: the pause's player (DAT_80408F98) drops out (+0x20C 0x1000000 cleared,
// 800AB98C, a camera blend 1 s unless the arrival camera (DAT_8040AFA8 2)), then 800A1C18. (Not 800D1840: no
// DAT_8040AFBC, no camera line check.)
void CreaturePauseQuitDropOut(int slot);

// DAT_8040900C: the default movement range (the leash, +0x448) CreatureAIReset (800A3650) gives a creature. Set by
// the script command SetDefaultMovementRange (8013A264), read by SetMaxMovementRange's "Default" (80132E78), 0 at
// each NewMode (800A0844).
extern float g_default_move_range;

}  // namespace lsw
