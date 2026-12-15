// The blaster bolts (port): the 32 records at 803E8690 (0x110 bytes each), spawned by 800B6D94 and flown by
// 800B7870; the creatures' shots (800F9374 -> 800F87C4) aim and spawn them.
#pragma once
#include <cstdint>

namespace lsw {

struct Part;
// The part is Jango Fett's rocket (move 800F8FA0).
bool PartIsJangoRocket(const Part& p);

struct Creature;

// A bolt (original offsets).
struct Blast {
  Creature* owner = nullptr;  // +0x00
  float m[4][4] = {};         // +0x04 (the aim: rows; the bolt flies along row 2)
  float draw[4][4] = {};      // +0x44 (RotX(0x4000) x m: the draw matrix)
  float pos[3] = {};          // +0x84
  float start[3] = {};        // +0x90
  float vel[3] = {};          // +0x9C (units a second)
  float dir[3] = {};          // +0xA8 (vel normalised)
  float xb4 = 0.0f;           // +0xB4 (spawn's third float: 0 from 800F87C4)
  float xb8 = 0.0f;           // +0xB8 (its fourth: 0)
  float scale = 1.0f;         // +0xBC (1; type 0x5D 2)
  float age = 0.0f;           // +0xC0
  float speed = 0.0f;         // +0xC4
  float life = 0.0f;          // +0xC8 (the age it ends at: the range, then the terrain hit's time)
  float radius = 0.0f;        // +0xCC (box half size)
  float length = 0.0f;        // +0xD0 (half the streak; the point bolts: the radius)
  float step = 0.0f;          // +0xD4 (time to the next terrain test: 0.2 s of flight a test)
  float test_r = 0.0f;        // +0xD8 (the terrain test's radius)
  std::uint32_t colour = 0;   // +0xDC (800B5D00, by kind)
  std::int16_t platform = -1; // +0xE0 (the hit's platform (8005A82C), -1 static terrain or none)
  std::int8_t surface = -1;   // +0xE2 (the hit's terrain byte - 1; -1 no hit)
  std::uint8_t active = 0;    // +0xE3
  std::uint8_t kind = 0;      // +0xE4 (800F99D4's kind: 1 ships, 2 blaster, 3 droids, 4 .. 9)
  std::uint8_t point = 0;     // +0xE5 (a point, no streak: kind 9)
  std::int8_t effect = 0;     // +0xE6 (the level effect (world +0x1B8) at its end)
  std::uint8_t xe7 = 0;       // +0xE7
  std::uint16_t flags = 0;    // +0xE8 (1 a player's (0x11), 2 no terrain tests, 4 kept, 8 deflectable, 0x20, 0x80)
  std::int16_t style = -1;    // +0xEA (DAT_804091DC's override: 0xC / 0x10 the draw's models)
  float lo[3] = {};           // +0xEC (pos - radius)
  float hi[3] = {};           // +0xF8 (pos + radius)
  float normal[3] = {};       // +0x104 (the terrain hit's normal, 80348074)
};

// 800B6D94(speed, life, p3, p4, owner, muzzle, matrix, kind, flags): a bolt from muzzle along the matrix's row 2.
// Returns its slot, or -1 (none free, or it hit at once).
int BlastSpawn(float speed, float life, float p3, float p4, Creature* owner, const float muzzle[3],
               const float m[4][4], int kind, std::uint16_t flags);
// 800B7870 (from the game update 8009FB78, after 801052F0): every bolt's flight.
void BlastsUpdate(float dt);
// 800F9374 (from the level draw 800A0474, after the creatures are drawn): each drawn, posed creature's shot
// asked for this frame (+0x7BC) is fired (800F87C4).
void CreatureShots(float dt);
// 8010BA24: the slam's blast (creature.cpp).
void CreatureSlamBlast(Creature& c);
// 800B7F70 (from the level draw 800A0474, after the level's draw callback): each bolt's two specials (the bolt
// and its glow, world +0x76C) at its draw matrix; one never seen again after being seen is dropped.
void BlastsDraw();
// The records emptied (a new level).
void BlastsClear();
const Blast* BlastAt(int i);
// DAT_804091D8 = 1: the next bolt makes no sound (its shooter played its own).
void BlastNextSilent();
// +0xE6: the level effect at the bolt's end (800C04C4 / 8013FCA0 set 0x34 on Kamino_E).
void BlastSetEffect(int slot, int effect);
int BlastsActive();
// 800D02E4(r2, from, dir, p): p is ahead of from along dir (dot >= 0, DAT_801A4FC8) and within sqrt(r2) of that line
// (|p - from|^2 - dot^2 <= r2; dir is a unit vector).
bool RayPointNear(float r2, const float from[3], const float dir[3], const float p[3]);
// 800BA480(c): the nearest active bolt (by squared distance from its +0x84 to c's centre +0x90, below 1e8) within half
// a second of its flight (speed +0xC4 x 0.5, DAT_801A1A14) whose line (+0xA8) passes within max(+0x1EC, +0x1F0) of the
// centre ahead of it; null for none. (Any bolt: its owner and flags are not looked at.)
const Blast* BlastHeadingAt(const Creature& c);

// The explosion ring 803EAAA0 (4 records of 0x30 bytes, DAT_804091E0 the next slot).
struct Explosion {
  std::uint64_t hit = 0;          // +0x00 / +0x04: creatures already hit (bit = index)
  Creature* owner = nullptr;      // +0x08 (dropped while its +0x20C bit 31 is clear)
  void (*fn)(Explosion&) = nullptr;  // +0x0C: called each frame while it runs
  float pos[3] = {};              // +0x10
  float radius = 0.0f;            // +0x1C
  float time = 0.0f;              // +0x20
  float duration = 0.0f;          // +0x24
  std::uint16_t seed = 0;         // +0x28: a GameRand() draw (no reader found)
  std::uint8_t b2a = 0;           // +0x2A (no reader found)
  std::uint8_t push = 0;          // +0x2B: pushes creatures (and hits those already hit / immune: no)
};
// 800BA2E8(radius, duration, pos, owner, b2a, fn, push): the next record (of 4, overwriting).
void ExplosionAdd(float radius, float duration, const float pos[3], Creature* owner, int b2a,
                  void (*fn)(Explosion&), int push);
// 800BA390 (8009FB78 after the parts): each running record's time + dt; while below its duration its fn runs.
void ExplosionsUpdate();
// 800BA2AC (800B9E4C): the ring zeroed.
void ExplosionsClear();
// 800B87BC: the blast sphere, radius x time / duration: creatures (alive, +0x20C 0x80080000) inside it are hit
// once (800D407C) and, with push, pushed away (+0x210 / +0x218).
void ExplosionBlast(Explosion& e);
// 800B836C: the big jump slam's ring (800EFB08: 800BA2E8(2.0, 0.4, 800ED36C's point, c, +0x7E1, this, 0)). Only with an
// owner. f = time / duration, r = radius x f: 5 (DAT_804091E8) points on a circle of r (from angle +0x28, 0x10000 / 5
// apart) at height pos y + 0.1 (DAT_804091EC) x f emit effect +0x2A (800959D4, 800957E0(40 (DAT_804091E4), dt)).
// Then the first creature (alive, +0x20C 0x80080000, not hit yet) that may be hit (level 0x72 (DAT_804093AC): any;
// else an AI only by a player, a player by an AI, or by a player when its deka shield is up (AI +0x6AC == 1.0)) with
// +0x1044 / +0x102C <= 0, no +0xF28 0x10, not char flag 4 (unless type 0x2B), its box meeting the r box and its
// cylinder the point (800CFEE8): marked hit; a deka shield takes it (800D4810(owner, t, +0x7D6)), else unless in state
// 0x24 800D407C(owner, t, 1) (killed: the owner's rumble 0.5); the sustain 0.1; that ends the frame. With none hit:
// 80125EA8(owner, r, pos, 1, lo, hi, 0, 2) and 800B6BBC(radius, a stack bolt (owner, pos, a point, not active), pos,
// lo, hi) (the point it tests is pos + 12 bytes: the record's radius / time / duration, as the original).
void ExplosionSlam(Explosion& e);

}  // namespace lsw
