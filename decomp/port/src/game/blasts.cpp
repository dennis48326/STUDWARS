// The blaster bolts: 800B6D94 (spawn), 800B7870 (flight), 800F9374 / 800F87C4 (the creatures' shots), 800BA444.
#include "game/turrets.hpp"
#include "game/sfx.hpp"
#include "game/level_cbs.hpp"
#include "game/blasts.hpp"
#include "game/camera.hpp"
#include "game/emitters.hpp"
#include "game/gc_lib.hpp"
#include "game/gcmem.hpp"
#include "game/pickups.hpp"
#include "game/minicut.hpp"
#include "game/parts.hpp"
#include "game/force_throw.hpp"
#include "game/force_moves.hpp"
#include "game/aiaware.hpp"
#include "game/aisys.hpp"
#include "game/character.hpp"
#include "game/creature.hpp"
#include "game/debris.hpp"
#include "game/force.hpp"
#include "game/gamepad.hpp"
#include "game/level.hpp"
#include "game/main.hpp"
#include "game/terrain.hpp"
#include "game/shop.hpp"
#include "lsw/port.hpp"
#include "nu2/numath.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace lsw {
namespace {

Blast g_blasts[0x20];          // 803E8690
int g_next = 0;                // DAT_8040A64C (the next slot to try)
int g_next_silent = 0;         // DAT_804091D8 (the next bolt makes no sound; set by 800B6078 / 800C04C4 / 8013FCA0)
std::int32_t g_next_style = -1;  // DAT_804091DC (the next bolt's +0xEA; low half used)

bool trace() {  // (not in the original)
  static const bool on = std::getenv("LSW_TRACE_BLASTS") != nullptr;
  return on;
}

// The tables at 80409194.. (DAT_804091A0 .. DAT_804091C0 the radii, DAT_804091D4 the terrain test step).
constexpr float kStep = 0.2f;     // DAT_804091D4
constexpr float kRadiusA = 0.125f;  // DAT_804091A0
constexpr float kRadiusB = 1.0f;    // DAT_804091AC
constexpr float kRadiusC = 0.1f;    // DAT_804091C0

void sound(const char* name, const float* at) {  // 8006DCD4(name, at) (the shots: 8006B244 -> 8006DE5C)
  SfxPlayName(name, at);
}

void vec_mtx3(float out[3], const float v[3], const float m[4][4]) {  // 8000C700: v x the 3x3 rows
  const float x = v[0], y = v[1], z = v[2];
  for (int k = 0; k < 3; ++k) out[k] = x * m[0][k] + y * m[1][k] + z * m[2][k];
}
float len3(const float v[3]) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }  // 8000CB50
void normalize(float out[3], const float v[3]) {  // 8000CB74
  const float l = len3(v);
  if (l == 0.0f) {
    out[0] = out[1] = out[2] = 0.0f;
    return;
  }
  for (int k = 0; k < 3; ++k) out[k] = v[k] / l;
}
// 8000DD40: m = RotX(a) (m[1][1] = m[2][2] = cos, m[1][2] = sin, m[2][1] = -sin).
void mtx_rot_x(float m[4][4], std::uint32_t a) {
  std::memset(m, 0, sizeof(float) * 16);
  const float c = NuCos(a), s = NuSin(a);
  m[0][0] = 1.0f;
  m[3][3] = 1.0f;
  m[1][1] = c;
  m[2][2] = c;
  m[1][2] = s;
  m[2][1] = -s;
}
// 8000DDD0: m = RotY(a) (m[0][0] = m[2][2] = cos, m[0][2] = -sin, m[2][0] = sin).
void mtx_rot_y(float m[4][4], std::uint32_t a) {
  std::memset(m, 0, sizeof(float) * 16);
  const float c = NuCos(a), s = NuSin(a);
  m[0][0] = c;
  m[2][2] = c;
  m[1][1] = 1.0f;
  m[3][3] = 1.0f;
  m[0][2] = -s;
  m[2][0] = s;
}
// 8000EFE0: out = a x b over the 3x3 parts (paired singles); rows 0..2's 4th words 0, then row 3 = (0, 0, 0, 1)
// (DAT_8018F1EC / F0 stored at +0x30..+0x3C). The translations are dropped: 800B7F70 adds the bolt's position.
void mtx_mul(float out[4][4], const float a[4][4], const float b[4][4]) {
  float r[4][4] = {};
  for (int i = 0; i < 3; ++i)
    for (int j = 0; j < 3; ++j) r[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j];
  r[3][3] = 1.0f;
  std::memcpy(out, r, sizeof r);
}

// 800B5D00: the colour by kind (the bytes at 804091C4: kinds 3, 5..8 +0xCC; 2 / 9 +0xC8; 4 +0xD0; else +0xC4).
void set_colour(Blast& b) {
  static const std::uint8_t kCols[4][4] = {
      {0xFF, 0x00, 0x00, 0x08}, {0x00, 0xFF, 0x00, 0x08}, {0xFF, 0x00, 0x00, 0x08}, {0xFF, 0x00, 0x00, 0x08}};
  const std::uint8_t* p;
  if (b.kind == 4) p = kCols[3];
  else if (b.kind == 2 || b.kind == 9) p = kCols[1];
  else if (b.kind == 3 || (5 <= b.kind && b.kind <= 8)) p = kCols[2];
  else p = kCols[0];
  // +0xDC = b3 << 24 | b2 << 16 | b1 << 8 | b0.
  b.colour = std::uint32_t(p[3]) << 24 | std::uint32_t(p[2]) << 16 | std::uint32_t(p[1]) << 8 | p[0];
}

// The tail (+0x80 of the stack: pos - (0, 0, 2 length) x m) and head (pos + it); a point bolt has neither.
void tail_head(const Blast& b, float tail[3], float head[3]) {
  const float l[3] = {0.0f, 0.0f, b.length + b.length};
  float w[3];
  vec_mtx3(w, l, b.m);
  for (int k = 0; k < 3; ++k) tail[k] = b.pos[k] - w[k], head[k] = b.pos[k] + w[k];
}

void set_box(Blast& b) {
  for (int k = 0; k < 3; ++k) b.lo[k] = b.pos[k] - b.radius, b.hi[k] = b.pos[k] + b.radius;
}

// 80059C44(radius, from, move, 0) with its results: the hit's terrain byte + 1 (0 none), the platform (8005A82C),
// the time along move (DAT_8040AE5C +0x98) and the normal (80348074).
int terrain_test(float radius, const float from[3], const float move[3], int* platform, float* frac, float n[3]) {
  float mv[3] = {move[0], move[1], move[2]};
  return TerrainLineCheckR(radius, from, mv, platform, frac, n);
}

void advance_next() {
  if (++g_next == 0x20) g_next = 0;
}

// The three points a bolt's tests use: the tail, the centre and the head (800B7870's stack at 0x98 / 0x8C / 0x80;
// 800B6D94's at 0x80 / 0x74 / 0x68). A point bolt (+0xE5) leaves tail and head unset and uses only the centre.
struct Pts {
  float p[3][3] = {};
};
Pts make_pts(const Blast& b) {
  Pts t;
  if (!b.point) tail_head(b, t.p[0], t.p[2]);
  for (int k = 0; k < 3; ++k) t.p[1][k] = b.pos[k];
  return t;
}

// 800B5DB8(b, pts, which, vel): the end effect. Its id: kind 6 0x3F; else by the owner's type 0x5D 0x2C, 0x39 /
// 0x79 0x2A; +0xE6 0x34 -> 0x34. With one: 800958F8(world +0x1B8, id, pts[which], -1: the centre). Without: +0xE6 at
// the points (all three, or which; a point bolt: the centre), by 800958F8, or with a velocity 80095A44(.., the
// count 80095750(20, dt), vel).
void end_effect(const Blast& b, const Pts& pts, int which, const float* vel) {
  int id = -1;
  if (b.kind == 6) {
    id = 0x3F;
  } else if (b.owner) {
    if (b.owner->type == 0x5D) id = 0x2C;
    else if (b.owner->type == 0x39 || b.owner->type == 0x79) id = 0x2A;
  }
  if (b.effect == 0x34) id = 0x34;
  const LevelWorld* w = CurrentWorld();
  const EffectTable* fx = w ? LevelEffects(*w) : nullptr;
  if (id != -1) {
    EffectAt(fx, id, pts.p[which == -1 ? 1 : which]);  // 800958F8
    if (trace())
      std::fprintf(stderr, "[blast] end effect 0x%X at point %d\n", id, which == -1 ? 1 : which);
    return;
  }
  for (int i = 0; i < 3; ++i) {
    const bool use = b.point ? (which == -1 ? i == 1 : i == which) : (which == -1 || i == which);
    if (!use) continue;
    if (!vel) EffectAt(fx, b.effect, pts.p[i]);  // 800958F8
    else EffectParticles(fx, b.effect, pts.p[i], EffectCount(20.0f, g_frame_dt), vel);  // 80095A44(.., 80095750(20, dt))
    if (trace()) std::fprintf(stderr, "[blast] end effect %d at point %d%s\n", b.effect, i, vel ? " (moving)" : "");
  }
}

// 800CFEE8(r1, r2, r, r, centre, q): q inside the ellipsoid of horizontal radius r1 + r and vertical r2 + r.
bool in_cylinder(float r1, float r2, float r, const float c[3], const float q[3]) {
  float dy = q[1] - c[1];
  const float rr = r1 + r;
  if (r1 != r2) dy *= rr / (r2 + r);
  const float dx = q[0] - c[0], dz = q[2] - c[2];
  return dz * dz + dx * dx + dy * dy <= rr * rr;
}

// The random turn of a bolt sent back or off (800B6078, the rand of 800B9ED4 inline): v + r x 1/65535 x 16384
// - 5461 (DAT_801A17F0 / F4 / F8).
float bolt_turn(float v) { return v + float(int(GameRand())) * 1.5259022e-05f * 16384.0f - 5461.0f; }

// 800B6078's deflection: "SabDefBlas" at the point, the next bolt silent; then unless the bolt is younger than 0.1 s
// (DAT_801A17E4) out of state 0xD, or has flag 0x80: a bolt back from the point toward the shooter's start (or, with
// a live owner, at the owner led by its velocity: 800BA584's three rounds), turned at random unless a player blocks
// it (state 0xD) without flag 0x20 at a live shooter; pitch clamped to +-0x2000. Kind 4 comes back as 5; flags 0x11
// for a player's; style 0xC / 0x10 kept (DAT_804091DC). The new slot is marked in skip; t's rumble (0.1, 800AC020).
void deflect_back(Blast& b, Creature& t, const float q[3], std::uint8_t* skip) {
  sound("SabDefBlas", q);  // (s__333SabDefBlas_801A17B8 + 4)
  g_next_silent = 1;
  if (!((t.ai.state == 0xD || 0.1f <= b.age) && !(b.flags & 0x80))) return;
  float d[3];
  Creature* o = b.owner;
  const bool live_owner = o && (o->f20c & 0x80000000u);
  if (!live_owner) {
    for (int k = 0; k < 3; ++k) d[k] = b.start[k] - q[k];
  } else {
    float p[3] = {o->mid[0], o->mid[1], o->mid[2]};
    for (int n = 0; n < 3; ++n) {
      for (int k = 0; k < 3; ++k) d[k] = p[k] - q[k];
      const float tt = len3(d) / b.speed;
      for (int k = 0; k < 3; ++k) p[k] = o->vel[k] * tt + o->mid[k];  // 8000CA44
    }
    for (int k = 0; k < 3; ++k) d[k] = p[k] - q[k];
  }
  // 800CFE08: yaw = atan2(x, z), pitch = -atan2(y, |xz|).
  int yaw = int(NuAtan2D(d[0], d[2]));
  int pitch = -int(NuAtan2D(d[1], std::sqrt(d[0] * d[0] + d[2] * d[2])));
  const bool exact = !(b.flags & 0x20) && (t.f20c & 0x1000000u) && t.ai.state == 0xD &&
                     !(live_owner && ((o->f20c & 0x80080000u) != 0x80080000u || o->dead));
  if (!exact) {
    yaw = int(std::uint16_t(int(bolt_turn(float(yaw)))));
    pitch = int(bolt_turn(float(pitch)));
    if (pitch < -0x2000) pitch = -0x2000;
    else if (0x2000 < pitch) pitch = 0x2000;
  }
  float m[4][4];
  mtx_rot_x(m, std::uint32_t(std::uint16_t(pitch)));  // 8000DD40(DAT_8040B05C)
  NuMtxRotateY(m, std::uint32_t(std::uint16_t(yaw)));  // 8000E3C0
  if (b.style == 0xC || b.style == 0x10) g_next_style = b.style;
  const int kind = b.kind == 4 ? 5 : b.kind;
  const int slot = BlastSpawn(b.speed, b.life, 0.0f, 0.0f, &t, q, m, kind, (t.f20c & 0x1000000u) ? 0x11 : 0);
  if (skip && slot != -1) skip[slot] = 1;
  // (800AC020: sustain = fade = 0, no rumble)
  if (trace())
    std::fprintf(stderr, "[blast] creature %d deflects a bolt (state %d)%s -> %d\n", t.index, t.ai.state,
                 exact ? " back at its shooter" : "", slot);
}

// 800B6078's shield ricochet (deka shield up, +0x6AC 1): 800D4810(owner, t, 0), then a bolt off the shield: yaw =
// atan2 of pos - t's middle (x, z) turned at random, pitch -1820 - r x 1/65535 x 6371 (DAT_801A1808 / 1804), life 1,
// kind 4 -> 5, flag 1 for a player's shield; "BlastRic".
void ricochet(Blast& b, Creature& t, const float q[3], std::uint8_t* skip) {
  CreatureShieldHit(b.owner, t, 0);
  const int yaw = int(std::uint16_t(NuAtan2D(b.pos[0] - t.mid[0], b.pos[2] - t.mid[2])));
  const std::uint16_t y = std::uint16_t(int(bolt_turn(float(yaw))));
  const std::uint32_t pitch = std::uint32_t(int(-1820.0f - float(int(GameRand())) * 1.5259022e-05f * 6371.0f));
  float m[4][4];
  mtx_rot_x(m, pitch & 0xFFFF);
  NuMtxRotateY(m, y);
  const int kind = b.kind == 4 ? 5 : b.kind;
  const int slot = BlastSpawn(b.speed, 1.0f, 0.0f, 0.0f, &t, q, m, kind, (t.f20c & 0x1000000u) ? 1 : 0);
  if (skip && slot != -1) skip[slot] = 1;
  // (800AC020: sustain = fade = 0, no rumble)
  sound("BlastRic", b.pos);
  if (trace()) std::fprintf(stderr, "[blast] creature %d's shield sends a bolt off -> %d\n", t.index, slot);
}

// 800B6078(radius, b, pts, lo, hi, skip): the first creature hit, by the table's order. Live (+0x20C 0x80080000),
// alive, not the owner, not +0x7B0 0x4000000, not in state 0x12, not a non-player with the bolt's flag 0x40 (and
// in a vehicle area, DAT_8040AFB8, not a player by a player's bolt), its box over the bolt's; points head to tail (a point bolt: the
// centre) inside its cylinder by the bolt's radius (800CFEE8). Then: a player's bolt 8012CD28; the end effect at the
// point with t's velocity; the owner's +0xF24 / +0x1081; t's rumble (0.5).
// - Kinds other than 1 / 6 / 7 against a creature in states 0xD / 0x1C / 5 / 0x13 / 0x24 / 0xE / 0xF, or 0 jumping
//   with +0x7BE 4 (type 0xF also 3): deflected (state 0x1C picks a new block anim, 80103DC0).
// - Else the damage: a deka shield up (+0x6AC 1): type 1 against kinds 4 / 5 hurts the shield (2 / 1), else it
//   ricochets; kinds 1 / 7 without char flag 0x4000 take all hit points (+0x1085), others 1 (kind 8: only type 0x5E).
//   "BlastHit"; unless the owner is a live creature of t's side with +0x208 bit 0: (level 0x1C kind 6 "Pod_TuskHit",
//   DAT_80409448 = 1), 800D407C, the owner's +0x1081 = t's index, kind 8 knocks a char-flag-0x10 creature with anim
//   0x47 down (800D4FDC(8): state 0x1B, not ported); the owner's rumble (0.7).
// - Last, alive and without +0x20C 0x40000000: pushed along the bolt by info +0x14 (info +0xE5 8 or +0x7E5 2: +0x10 x
//   0.25). The bolt is gone. None hit: 80146F20 (hit_fighters), its result.
int hit_fighters(Blast& b, const Pts& pts);
int hit_creatures(Blast& b, const Pts& pts, std::uint8_t* skip) {
  for (int i = 0; i < CreatureCount(); ++i) {
    Creature* tp = CreatureAt(i);
    if (!tp) continue;
    Creature& t = *tp;
    if ((t.f20c & 0x80080000u) != 0x80080000u || t.dead || &t == b.owner) continue;
    if (t.ai.x7b0 & 0x4000000u) continue;
    const bool npc = t.player == -1;
    if (npc && (b.flags & 0x40)) continue;
    if (t.ai.state == 0x12) continue;
    if (AreaFlag1() && !npc && b.owner && b.owner->player != -1) continue;  // (DAT_8040AFB8)
    if (!(b.lo[0] <= t.box_max[0] && t.box_min[0] <= b.hi[0] && b.lo[2] <= t.box_max[2] && t.box_min[2] <= b.hi[2] &&
          b.lo[1] <= t.box_max[1] && t.box_min[1] <= b.hi[1]))
      continue;
    int hit = -1;
    for (int p = 2; p >= 0; --p) {
      if (b.point && p != 1) continue;
      if (in_cylinder(t.box_r, t.box_h, b.radius, t.mid, pts.p[p])) {  // (+0x1EC, +0x1F0)
        hit = p;
        break;
      }
    }
    if (hit == -1) continue;
    const float* q = pts.p[hit];
    Creature* o = b.owner;
    if (o && (o->f20c & 0x1000000u)) AIPlayerAttackedAt(*o, b.pos);  // 8012CD28
    end_effect(b, pts, hit, t.vel);
    if (o && (o->f20c & 0x80000000u)) {
      o->f24 = (o->f24 & 0xFFCFFFFFu) | 0x200000u;
      o->x1081 = -1;
    }
    CreatureRumble(&t, 0.5f);  // 800ABFCC (DAT_801A17E0)
    if (trace())
      std::fprintf(stderr, "[blast] bolt (kind %d, owner %d) hits creature %d (type 0x%X, state %d) at point %d\n", b.kind,
                   o ? o->index : -1, t.index, t.type, t.ai.state, hit);
    bool done = false;
    if (b.kind != 1 && b.kind != 6 && b.kind != 7) {
      const int st = t.ai.state;
      const bool blocks = st == 0xD || st == 0x1C || st == 5 || st == 0x13 || st == 0x24 || st == 0xE || st == 0xF ||
                          (st == 0 && (t.ai.x7be == 4 || (t.type == 0xF && t.ai.x7be == 3)));
      if (blocks) {
        if (st == 0x1C) CreaturePickBlockAnim(t);  // 80103DC0
        deflect_back(b, t, q, skip);
        done = true;
      }
    }
    if (!done) {
      const bool all_hp = (b.kind == 1 || b.kind == 7) && !(t.chr->flags() & 0x4000);
      int dmg = 1;
      bool damage = true;
      if (t.ai.x6ac == 1.0f && !all_hp) {
        damage = false;
        if (t.type == 1 && (b.kind == 4 || b.kind == 5)) {
          CreatureShieldHit(o, t, b.kind == 5 ? 1 : 2);
          sound("BlastHit", b.pos);  // (+0x84)
        } else {
          ricochet(b, t, q, skip);
        }
      } else if (all_hp) {
        dmg = t.x1085;
      } else if (b.kind == 8) {
        dmg = t.type == 0x5E ? 1 : 0;
      }
      if (damage) {
        sound("BlastHit", b.pos);  // (+0x84)
        const bool same_side = o && (o->f20c & 0x80000000u) && (o->f208 & 1) && (o->f208 & 1) == (t.f208 & 1);
        bool rumble_owner = true;
        if (!same_side) {
          if (CurrentWorld() && CurrentWorld()->level == 0x1C && b.kind == 6) {
            sound("Pod_TuskHit", b.pos);
            g_pod_tusk_hit = true;  // DAT_80409448 (no hurt sound in 800D407C)
            if (std::getenv("LSW_TRACE_BLASTS"))  // (not in the original)
              std::fprintf(stderr, "[blast] Pod_TuskHit on creature %d (type 0x%X)\n", t.index, t.type);
          }
          CreatureTakeHit(o, t, dmg);  // 800D407C
          if (o && (o->f20c & 0x80000000u)) o->x1081 = std::int8_t(t.index);
          if (b.kind == 8 && t.ai.state != 0x1B && t.ai.state != 0x19 && (t.chr->flags() & 0x10) &&
              CreatureHasAnim(t, 0x47)) {
            CreatureKnockDown(t, 8.0f);  // 800D4FDC
            if (!o) rumble_owner = false;  // (else 800AC020 for a live owner: no rumble)
          }
        }
        if (rumble_owner && o && (o->f20c & 0x80000000u)) CreatureRumble(o, 0.7f);  // 800ABFCC (DAT_801A1810)
      }
    }
    if (!t.dead && !(t.f20c & 0x40000000u)) {
      const std::uint8_t* info = t.chr->info()->raw;
      const float k = (info[0xE5] == 8 || t.ai.move_type == 2) ? bef32(info + 0x10) * 0.25f : bef32(info + 0x14);
      t.vel[0] += b.dir[0] * k;
      t.vel[2] += b.dir[2] * k;
    }
    b.active = 0;
    return 1;
  }
  return hit_fighters(b, pts);
}

// chris.c's Dogfight_A fighters (world +0x1984, LevelWorld::chris_block; offsets are the block's, pointers block
// offsets). 8000EE58 / 8000CA78 as the paired-single / fused originals.
float lensq_ps(const float v[3]) { return std::fmaf(v[2], v[2], v[0] * v[0]) + v[1] * v[1]; }
float dot_fused(const float a[3], const float b[3]) { return std::fmaf(a[2], b[2], std::fmaf(a[0], b[0], a[1] * b[1])); }

// 80146194(rec): a kill counted once per {its table entry's type (entry +0x524), rec +0xF8}: the block's list of 0x100
// pairs at +0x63738 (count +0x63734). 1 when added; 0 when already there or the list is full.
int fighter_kill_new(LevelWorld::ChrisBlock& k, std::size_t rec) {
  const std::uint32_t type = k.u(k.u(rec + 0xD4) + 0x524);
  const float id = k.f(rec + 0xF8);
  int i = 0;
  for (; i < int(k.u(0x63734)); ++i)
    if (k.u(0x63738 + std::size_t(i) * 8) == type && k.f(0x6373C + std::size_t(i) * 8) == id) return 0;
  if (0xFF < i) return 0;
  k.u(0x63738 + std::size_t(i) * 8) = type;
  k.f(0x6373C + std::size_t(i) * 8) = id;
  k.u(0x63734) += 1;
  return 1;
}

// 8014626C(b, rec, p, v): the bolt's point p moving at v against the fighter rec (centre +0x30, velocity +0x60) as a
// sphere of r^2 = DAT_80409B14 (2.0): relative q = p - c, w = v - rec v; a = w.w, h = 2 w.q, c = q.q - r^2. a <= 0: hit when
// c <= 0. Else d = h h - 4 a c (fmsubs) >= 0, t = (-h -+ sqrt d) / 2a (8000ECA4), hit when the later t >= -dt and the
// earlier <= 0 (over the last frame); p moves to p + w max(t, -dt). A hit (unless the entry's type, +0xD4 +0x524, is
// 0x54 / 0x55): the end effect at p with rec's velocity (800B5DB8(b, p, 0, +0x60)), the bolt gone (+0xE3 0), studs
// 8013CBAC(2.0, 1.0, 2000000.0, studs, 8013EDCC(), rec +0x30, 0, the owner's +0x284 or -1, 0, 1) (studs 1000, 500 for
// +0xFE = -0x116, 0 when 80146194 says counted), "DogBits" (80074B88 / 80074D14(.., 1)), and within 200 of the eye
// (80313298; DAT_801AF6C0 = 40000) "Ep3_1_ExplosionXXL" when +0x10C < 1, else "Dog_TriFighterHit" (-0x116) /
// "Dog_DroidFighterHit" (-0x116 < +0xFE < -0x113). Any hit: +0x118 += 1, 1.
int fighter_hit(Blast& b, LevelWorld::ChrisBlock& k, std::size_t rec, float p[3], const float v[3]) {
  const float q[3] = {p[0] - k.f(rec + 0x30), p[1] - k.f(rec + 0x34), p[2] - k.f(rec + 0x38)};
  const float wv[3] = {v[0] - k.f(rec + 0x60), v[1] - k.f(rec + 0x64), v[2] - k.f(rec + 0x68)};
  const float a = lensq_ps(wv);
  const float dt = g_frame_dt;  // DAT_80408E9C
  const float h = dot_fused(wv, q) + dot_fused(wv, q);
  const float c = lensq_ps(q) - gc::load<float>(0x80409B14u);  // (2.0: never written)
  if (a <= 0.0f) {
    if (!(c <= 0.0f)) return 0;
  } else {
    const float d = std::fmaf(h, h, -((a * 4.0f) * c));  // DAT_801AF6B0
    if (!(0.0f <= d)) return 0;
    const float sq = float(gc::fn_8000ECA4(double(d)));
    const float t2 = (-h + sq) / (a + a), t1 = (-h - sq) / (a + a);
    if (!(-dt <= t2) || !(t1 <= 0.0f)) return 0;
    const float t = t1 < -dt ? -dt : t1;
    for (int j = 0; j < 3; ++j) p[j] = p[j] + wv[j] * t;  // 8000CA1C
  }
  const std::uint32_t ent = k.u(rec + 0xD4);
  if (ent == 0 || 1 < k.u(ent + 0x524) - 0x54u) {
    Pts at;
    for (int j = 0; j < 3; ++j) at.p[0][j] = p[j];
    const float rv[3] = {k.f(rec + 0x60), k.f(rec + 0x64), k.f(rec + 0x68)};
    end_effect(b, at, 0, rv);  // 800B5DB8
    b.active = 0;
    const std::int16_t kind = k.at<std::int16_t>(rec + 0xFE);
    const int studs = fighter_kill_new(k, rec) ? (kind == -0x116 ? 500 : 1000) : 0;
    const int hearts = PickupsHeartsForKill();  // 8013EDCC
    const float c3[3] = {k.f(rec + 0x30), k.f(rec + 0x34), k.f(rec + 0x38)};
    PickupsSpawn(1.0f, 2000000.0f, studs, hearts, c3, nullptr, b.owner ? b.owner->player : -1, nullptr, 1);
    EmitterStartAt(EmitterTemplateFind("DogBits"), c3, 1);  // 80074B88 / 80074D14
    const float* e = GameCamera().mtx[3];  // (80313298, the frame camera's eye)
    const float ex = c3[0] - e[0], ey = c3[1] - e[1], ez = c3[2] - e[2];
    if (ez * ez + ex * ex + ey * ey < 40000.0f) {
      if (int(k.u(rec + 0x10C)) < 1) sound("Ep3_1_ExplosionXXL", c3);
      else if (kind == -0x116) sound("Dog_TriFighterHit", c3);
      else if (-0x117 < kind && kind < -0x113) sound("Dog_DroidFighterHit", c3);
    }
    if (trace())
      std::fprintf(stderr, "[blast] fighter +0x%zX hit at (%.2f %.2f %.2f), studs %d\n", rec, p[0], p[1], p[2], studs);
  }
  k.u(rec + 0x118) += 1;
  return 1;
}

// 80146F20(b, pts): a player's bolt (+0xE8 bit 0) on a chris level with its block (world +0x1980 and +0x1984; only
// Dogfight_A has the block) against the fighters: the 8 groups of 0x680 at +0xE0 whose +0x708 is set, their 5 records
// of 0x130 with +0x110 set, then the 0x60 records at +0x564D0 with +0x110 set; each by 8014626C with the centre point
// (pts +0xC) and the bolt's velocity (+0x9C). The first hit returns 1.
int hit_fighters(Blast& b, const Pts& pts) {
  LevelWorld* w = CurrentWorld();
  if (!w || !w->chris_on || !w->chris_block.on || !(b.flags & 1)) return 0;
  LevelWorld::ChrisBlock& k = w->chris_block;
  // (Not in the original: LSW_FIGHTER_TEST puts one still fighter (the last of the 0x60) 6 units along the first
  // player bolt it sees, while Dogfight_A's spawning (80143828 from the level update) is not ported.)
  static const bool test = std::getenv("LSW_FIGHTER_TEST") != nullptr;
  if (test && k.u(0x564D0 + 0x5F * 0x130 + 0x110) == 0) {
    const std::size_t r = 0x564D0 + 0x5F * 0x130;
    for (int j = 0; j < 3; ++j) k.f(r + 0x30 + std::size_t(j) * 4) = pts.p[1][j] + b.dir[j] * 6.0f, k.f(r + 0x60 + std::size_t(j) * 4) = 0.0f;
    k.u(r + 0x110) = 1;
    k.u(r + 0x10C) = 1;
    k.at<std::int16_t>(r + 0xFE) = -0x116;
    std::fprintf(stderr, "[fighter test] placed at (%.2f %.2f %.2f)\n", k.f(r + 0x30), k.f(r + 0x34), k.f(r + 0x38));
  }
  float p[3] = {pts.p[1][0], pts.p[1][1], pts.p[1][2]};
  const float v[3] = {b.vel[0], b.vel[1], b.vel[2]};
  for (std::size_t g = 0; g < 8; ++g) {
    if (k.u(g * 0x680 + 0x708) == 0) continue;
    for (std::size_t i = 0; i < 5; ++i) {
      const std::size_t rec = 0xE0 + g * 0x680 + i * 0x130;
      if (k.u(rec + 0x110) != 0 && fighter_hit(b, k, rec, p, v)) return 1;
    }
  }
  for (std::size_t i = 0; i < 0x60; ++i) {
    const std::size_t rec = 0x564D0 + i * 0x130;
    if (k.u(rec + 0x110) != 0 && fighter_hit(b, k, rec, p, v)) return 1;
  }
  return 0;
}

// 800B6BBC(radius, b, pts, lo, hi): the parts (8040AEFC, DAT_80408888 records of 500 bytes) alive (+0x128 < 0) with
// the move callback 800C5640 (Kashyyyk_D's boulders) or the remove callback 800B97DC (the Force objects a Jedi AI
// throws, 800F5C34: game/force_throw.cpp), whose box (+0x8C..+0xA0) meets the bolt's (lo / hi): the points 2, 1, 0
// (a point bolt: 1 only) in the ellipsoid of radius +0xE4 (both ways) plus the bolt's round +0x30 (800CFEE8). The
// first hit: the end effect at that point with the part's velocity (800B5DB8(b, pts, i, +0x80)), "BlastHit" at the
// bolt (8006DCD4, +0x84), a live owner's (+0x20C < 0) rumble 0.7 (800ABFCC, DAT_801A1818), the bolt gone (+0xE3 0);
// the part: a boulder 800C582C(p, 0) (its remove callback called directly), else 80074880(p, 0). Returns 1.
int hit_records(Blast& b, const Pts& pts) {
  for (int i = 0; i < PartsCount(); ++i) {
    Part* pp = PartAt(i);
    if (!pp) continue;
    Part& p = *pp;
    if (!(p.state & 0x80000000u)) continue;
    const bool boulder = PartIsKashyyykBoulder(p);
    if (!boulder && !PartIsForceThrow(p)) continue;
    if (!(b.lo[0] <= p.box_max[0] && p.box_min[0] <= b.hi[0] && b.lo[2] <= p.box_max[2] && p.box_min[2] <= b.hi[2] &&
          b.lo[1] <= p.box_max[1] && p.box_min[1] <= b.hi[1]))
      continue;
    for (int k = 2; k >= 0; --k) {
      if (b.point && k != 1) continue;
      if (!in_cylinder(p.coll_r, p.coll_r, b.radius, p.m[3], pts.p[k])) continue;
      end_effect(b, pts, k, p.vel);  // 800B5DB8
      sound("BlastHit", b.pos);     // 8006DCD4 (+0x84)
      if (b.owner && (b.owner->f20c & 0x80000000u)) CreatureRumble(b.owner, 0.7f);  // 800ABFCC (DAT_801A1818)
      b.active = 0;
      if (trace())
        std::fprintf(stderr, "[blast] bolt (kind %d) hits part %d (%s) at point %d\n", b.kind, p.index,
                     boulder ? "boulder" : "thrown Force object", k);
      if (boulder) KashyyykBoulderShot(p);  // 800C582C(p, 0)
      else PartRemove(p, 0);                // 80074880(p, 0)
      return 1;
    }
  }
  return 0;
}

// 800B5F34: "BlastHit", the owner's +0xF24 bits 0x300000 -> 0x200000 and +0x1081 = -1. Then the platform's
// turret (world +0x578, 801408D4 -> 80140504: game/turrets.cpp), else its Force record (8012647C)
// smacked as by another holder (801259FC(0, rec, 1, the bolt, -1); the owner's rumble 0.7); else nothing (the
// world +0x76C search's result is unused; level 0x39 (Kamino_E): 800C03BC, Slave I's turret target).
void hit_platform(Blast& b) {
  sound("BlastHit", b.pos);  // (+0x84)
  if (b.owner) {
    b.owner->f24 = (b.owner->f24 & 0xFFCFFFFFu) | 0x200000u;
    b.owner->x1081 = -1;
  }
  if (Turret* t = TurretOnPlatform(b.platform)) {  // 801408D4 -> 80140504(list, t, +0x84, owner's +0x284)
    TurretHit(*t, b.pos, b.owner ? int(b.owner->player) : -1);
    return;
  }
  const int rec = ForceRecordOnPlatform(b.platform);
  if (rec != -1) {
    ForceSmack(nullptr, rec, 1, -1, b.owner, b.kind);  // 801259FC(0, rec, 1, b, -1)
    if (b.owner && b.owner->ai.pad) CreatureRumble(b.owner, 0.7f);  // 800ABFCC (DAT_801A17B8)
    if (trace()) std::fprintf(stderr, "[blast] bolt on platform %d smacks Force object %d\n", b.platform, rec);
    return;
  }
  if (CurrentWorld() && CurrentWorld()->level == 0x39) KaminoEBoltOnPlatform(b.platform);  // 800C03BC
}

// 80125EA8 for a bolt (p7 1, holder the bolt, mode 1): the tail, centre and head (a point: the centre).
bool deflect_test(Blast& b, const Pts& pts) {
  if (!b.point) return ForceWeaponHit(b.owner, b.length, pts.p, 3, b.lo, b.hi, 1, 1, b.owner, b.kind) != -1;
  return ForceWeaponHit(b.owner, b.length, &pts.p[1], 1, b.lo, b.hi, 1, 1, b.owner, b.kind) != -1;
}
// The Force object struck: end effect, the owner's rumble (0.7; kind 1 0.4), the bolt gone, the owner's bits.
void deflect_hit(Blast& b, const Pts& pts) {
  end_effect(b, pts, -1, nullptr);
  if (b.owner && b.owner->ai.pad && b.owner->ai.pad->pad) CreatureRumble(b.owner, b.kind == 1 ? 0.4f : 0.7f);  // 800ABFCC (DAT_801A18F0 / 18F4)
  b.active = 0;
  if (b.owner) {
    b.owner->f24 = (b.owner->f24 & 0xFFCFFFFFu) | 0x200000u;
    b.owner->x1081 = -1;
  }
  sound("BlastHit", b.pos);  // (+0x84)
}
bool deflectable(const Blast& b) { return (b.flags & 1) || (b.flags & 8) || (b.owner && (b.owner->f24 & 1)); }

}  // namespace

// 800B7F70. The draw matrix (+0x44) scaled by +0xBC (when not 1), or for a streak younger than 0.1 s (DAT_801A1914;
// not a point, not in area 0xD) by (s, s x age / 0.1, s): it grows to full length; then moved to the position
// (8000DEF0). The specials (world +0x76C), bolt and glow: style 0xC or kind 5 0xC / 0xD (red), style 0x10 0x10 /
// 0x11 (blue), kind 2 0xE / 0xF (green), kind 4 0x12 / 0x13 (double), kinds 6 / 7 and kind 1 0x14 / 0x15 (the
// starfighter's; kind 1 in area 0xD the level's 0x118 / 0x119), kind 9 0x23 / 0x24 (green blob), else 0xA / 0xB.
// Drawn (80013070: 1 in view): +0xE7 = 1. Neither in view, out of the menu (DAT_8040912C 0 here), seen before and
// without flag 0x10: the bolt is dropped.
void BlastsDraw() {
  LevelWorld* w = CurrentWorld();
  if (!w) return;
  for (int i = 0; i < 0x20; ++i) {
    Blast& b = g_blasts[i];
    if (!b.active) continue;
    float m[4][4];
    std::memcpy(m, b.draw, sizeof m);
    float sc[3];
    bool scale = false;
    if (0.1f <= b.age || b.point || w->area == 0xD) {
      if (b.scale != 1.0f) {  // DAT_801A1918
        sc[0] = sc[1] = sc[2] = b.scale;
        scale = true;
      }
    } else {
      sc[0] = b.scale;
      sc[1] = (b.age / 0.1f) * b.scale;
      sc[2] = b.scale;
      scale = true;
    }
    if (scale)  // 8000E1BC: rows 0..2 x s[row]
      for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) m[r][c] *= sc[r];
    for (int k = 0; k < 3; ++k) m[3][k] += b.pos[k];  // 8000DEF0
    int a, g;
    if (b.style == 0xC || (b.style != 0x10 && b.kind == 5)) a = 0xC, g = 0xD;
    else if (b.style == 0x10) a = 0x10, g = 0x11;
    else if (b.kind == 2) a = 0xE, g = 0xF;
    else if (b.kind == 1) {
      if (w->area == 0xD) a = 0x118, g = 0x119;
      else a = 0x14, g = 0x15;
    } else if (b.kind == 4) a = 0x12, g = 0x13;
    else if (b.kind == 6 || b.kind == 7) a = 0x14, g = 0x15;
    else if (b.kind == 9) a = 0x23, g = 0x24;
    else a = 0xA, g = 0xB;
    const int da = NuSpecialDraw(w->specials[a], m);  // (0 without the special: +0x774 0)
    const int dg = NuSpecialDraw(w->specials[g], m);
    if (da == 0 && dg == 0) {
      if (b.xe7 && !(b.flags & 0x10)) {
        b.active = 0;
        if (trace()) std::fprintf(stderr, "[blast] %d out of view: dropped\n", i);
      }
    } else {
      if (!b.xe7 && trace()) std::fprintf(stderr, "[blast] %d drawn (specials 0x%X / 0x%X: %d %d)\n", i, a, g, da, dg);
      b.xe7 = 1;
    }
  }
}

void BlastsClear() {  // 800BA444
  for (Blast& b : g_blasts) b = Blast{};
  g_next = 0;
}

bool RayPointNear(float r2, const float from[3], const float dir[3], const float p[3]) {  // 800D02E4
  const float dy = p[1] - from[1], dx = p[0] - from[0], dz = p[2] - from[2];
  const float t = dir[2] * dz + dir[0] * dx + dir[1] * dy;
  if (t < 0.0f) return false;  // DAT_801A4FC8
  return (dz * dz + dx * dx + dy * dy) - t * t <= r2;
}

const Blast* BlastHeadingAt(const Creature& c) {  // 800BA480
  const float r = c.box_r < c.box_h ? c.box_h : c.box_r;  // max(+0x1EC, +0x1F0)
  const Blast* best = nullptr;
  float best_d2 = 1.0e8f;  // DAT_801A1A10
  for (const Blast& b : g_blasts) {
    if (!b.active) continue;
    const float h = b.speed * 0.5f;  // DAT_801A1A14
    const float d[3] = {b.pos[0] - c.mid[0], b.pos[1] - c.mid[1], b.pos[2] - c.mid[2]};
    const float d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];  // 8000CD08
    if (d2 < h * h && RayPointNear(r * r, b.pos, b.dir, c.mid) && d2 < best_d2) {
      best = &b;
      best_d2 = d2;
    }
  }
  return best;
}

const Blast* BlastAt(int i) { return 0 <= i && i < 0x20 ? &g_blasts[i] : nullptr; }
int BlastsActive() {
  int n = 0;
  for (const Blast& b : g_blasts) n += b.active ? 1 : 0;
  return n;
}

// 800B6D94. The slot: from DAT_8040A64C on, past active bolts with flag 4 (32 tried: none; the overrides reset).
// Kind -> the end effect (+0xE6) and the sound; the owner's info +0xE5 / type override them. +0xB4 / +0xB8 =
// p3 / p4, +0xBC 1 (type 0x5D 2), life = p2, speed = p1, the radius by kind (DAT_804091A0 / AC / C0) and the
// streak's half length (radius / 3; a point: the radius), both x +0xBC. Velocity = (0, 0, speed) x m, plus the
// owner's +0xF3C x 0.5 (level 0x4D 0.25; its length added to the speed). A first terrain test from 3 x the owner's
// radius behind the muzzle over 0.2 s of flight: none -> it flies; a hit -> life = the hit's time; one at once
// (life <= 0) ends it at the muzzle: hits, then "BlastHit".
int BlastSpawn(float speed, float life, float p3, float p4, Creature* owner, const float muzzle[3],
               const float m[4][4], int kind, std::uint16_t flags) {
  int tried = 0;
  for (; g_blasts[g_next].active && (g_blasts[g_next].flags & 4) && tried < 0x20; ++tried) advance_next();
  if (tried == 0x20) {
    g_next_silent = 0;
    g_next_style = -1;
    return -1;
  }
  const int slot = g_next;
  Blast& b = g_blasts[slot];
  const std::int16_t style = std::int16_t(g_next_style & 0xFFFF);
  b.xb4 = p3;
  b.xb8 = p4;
  b.point = 0;
  b.style = style;
  const char* snd = nullptr;
  if (style == 0xC) {
    b.effect = 0;
  } else if (style == 0x10) {
    b.effect = 2;
  } else {
    switch (kind) {
      case 5: b.effect = 0, snd = "AmiBlast"; break;
      case 3:
      case 7: b.effect = 0, snd = "BDBlast"; break;
      case 1:
        b.effect = (CurrentWorld() && CurrentWorld()->area == 0xD) ? 0x2F : 0;
        snd = "FighterLaser";
        break;
      case 4: b.effect = 0, snd = "DDBlast"; break;
      case 6:
      case 0: snd = "PodX_TuskenBlast"; break;  // (+0xE6 kept)
      case 8: b.effect = 0; break;
      case 9: b.effect = 1, b.point = 1, snd = "GSBlast"; break;
      default: b.effect = 1, snd = "Blaster"; break;  // 2, and above 9
    }
    if (owner) {
      const std::uint8_t e5 = owner->chr->info()->raw[0xE5];
      if (e5 == 1) {
        snd = owner->type == 0x7C ? "Blaster" : "AmiBlast";
      } else if (e5 == 4) {
        snd = "StTrBlast";
        if (owner->type == 0x5F) b.style = 0xC, b.effect = 0;
        else b.style = 0x10, b.effect = 2;
      } else {
        switch (owner->type) {
          case 0x48:
          case 99: snd = "ChewyBowc"; break;
          case 0x21:
          case 0x7C: b.style = 0xC; break;
          case 7: b.style = 0xC, snd = "JgBlast"; break;
          case 0x39: snd = "GC_GunshipBlasterFire"; break;
          case 0x3E: snd = "SBDBlast"; break;
          case 0x5E: snd = "TrainDroidBlast"; break;
          case 0x5D: snd = "Kas_Walker_Fire"; break;
          default: break;
        }
      }
    }
  }
  if (!g_next_silent && snd) sound(snd, muzzle);  // 8006DE5C(id, muzzle)
  b.owner = owner;
  for (int k = 0; k < 3; ++k) b.pos[k] = muzzle[k], b.start[k] = muzzle[k];
  b.life = life;
  b.kind = std::uint8_t(kind);
  b.flags = flags;
  b.scale = 1.0f;  // DAT_801A18D4
  b.age = 0.0f;
  b.speed = speed;
  set_colour(b);  // 800B5D00
  b.active = 1;
  b.xe7 = 0;
  float r;
  if (b.kind < 8) r = (b.kind < 6 && b.kind != 1) ? kRadiusA : kRadiusB;
  else r = b.kind == 9 ? kRadiusC : kRadiusA;
  b.radius = r;
  b.length = b.point ? r : r * (1.0f / 3.0f);  // DAT_801A18D8
  if (owner && owner->type == 0x5D) b.scale = 2.0f;  // DAT_801A18DC
  b.radius *= b.scale;
  b.length *= b.scale;
  float rx[4][4];
  mtx_rot_x(rx, 0x4000);  // 8000DD40
  std::memcpy(b.m, m, sizeof b.m);
  const float z[3] = {0.0f, 0.0f, speed};
  vec_mtx3(b.vel, z, b.m);
  if (owner) {
    const float k = (CurrentWorld() && CurrentWorld()->level == 0x4D) ? 0.25f : 0.5f;  // DAT_801A18E0 / E4
    float ov[3];
    for (int i = 0; i < 3; ++i) ov[i] = owner->tvel[i] * k;
    for (int i = 0; i < 3; ++i) b.vel[i] += ov[i];
    b.speed += len3(ov);
  }
  normalize(b.dir, b.vel);
  mtx_mul(b.draw, rx, b.m);
  b.platform = -1;
  set_box(b);
  const Pts pts = make_pts(b);  // (tail, centre, head)
  const int area = CurrentWorld() ? CurrentWorld()->area : -1;
  const bool no_tests = CurrentWorld() && (CurrentWorld()->flags & 0x20);  // (entry +0x04 bit 0x20)
  if (area == 0xD) {
    if (b.kind == 1)
      for (int k = 0; k < 3; ++k) b.pos[k] += m[2][k] + m[2][k];
  } else if (b.kind == 1 && no_tests) {
    b.flags |= 2;
    advance_next();
    g_next_style = -1;
    g_next_silent = 0;
    return slot;
  }
  float mv[3], back[3], from[3];
  for (int k = 0; k < 3; ++k) mv[k] = b.dir[k] * (b.speed * kStep);
  b.step = kStep;
  const float bk = owner ? owner->radius * 3.0f : 0.01f;  // DAT_801A18E8 / DAT_801A18EC
  for (int k = 0; k < 3; ++k) back[k] = b.dir[k] * bk;
  for (int k = 0; k < 3; ++k) from[k] = b.pos[k] - back[k], mv[k] += back[k];
  b.test_r = (b.kind != 1 || no_tests) ? b.length : 0.0f;
  int platform = -1;
  float frac = 0.0f;
  const int hit = terrain_test(b.test_r, from, mv, &platform, &frac, b.normal);
  if (hit == 0) {
    b.surface = -1;
    b.platform = -1;
    advance_next();
    g_next_style = -1;
    g_next_silent = 0;
    if (trace())
      std::fprintf(stderr, "[blast] %d spawned: kind %d owner %d speed %.2f life %.2f at (%.2f %.2f %.2f) dir (%.2f %.2f %.2f)\n",
                   slot, kind, owner ? owner->index : -1, b.speed, b.life, b.pos[0], b.pos[1], b.pos[2], b.dir[0], b.dir[1],
                   b.dir[2]);
    return slot;
  }
  b.platform = std::int16_t(platform);
  b.surface = std::int8_t(hit - 1);
  const float f = b.life * (bk / (b.speed * b.life));
  b.life = (b.step + f) * frac - f;
  if (0.0f < b.life) {
    advance_next();
    g_next_style = -1;
    g_next_silent = 0;
    if (trace())
      std::fprintf(stderr, "[blast] %d spawned: kind %d owner %d speed %.2f, terrain at %.2f s (surface %d)\n", slot, kind,
                   owner ? owner->index : -1, b.speed, b.life, b.surface);
    return slot;
  }
  // At once: the end effects (800958F8 world +0x1B8 effect +0xE6 at the hit and at the muzzle), the hits.
  for (int k = 0; k < 3; ++k) from[k] += mv[k];
  if (const LevelWorld* w = CurrentWorld()) {  // 800958F8 x 2: at the end of the step and at the muzzle (+0x84)
    EffectAt(LevelEffects(*w), b.effect, from);
    EffectAt(LevelEffects(*w), b.effect, b.pos);
  }
  b.active = 0;
  if (trace()) std::fprintf(stderr, "[blast] %d hit the terrain at once (owner %d)\n", slot, owner ? owner->index : -1);
  if (hit_creatures(b, pts, nullptr)) return -1;
  int done = 0;
  if (deflectable(b)) {
    if (b.platform == -1) {
      if (deflect_test(b, pts)) {
        deflect_hit(b, pts);
        if (owner && (owner->f20c & 0x1000000u)) AIPlayerAttackedAt(*owner, b.pos);  // 8012CD28
        return -1;
      }
      done = hit_records(b, pts);
    } else {
      hit_platform(b);
      done = 1;
    }
  }
  if (!done) sound("BlastHit", b.pos);  // (+0x84)
  if (owner && (owner->f20c & 0x1000000u)) AIPlayerAttackedAt(*owner, b.pos);  // 8012CD28(owner, pos)
  return -1;
}

// 800B7870. Each active bolt (not marked by another's hit this frame): without flag 2 the terrain test every 0.2 s
// (from its position over the next 0.2 s of flight; a hit sets life = the hit's time), age += dt, pos += vel dt,
// the box. Before its life ends: the hits (creatures, Force objects when deflectable, the 8040AEFC records; kind 9
// the effect +0x514 at 60 a second; 80028234 the light: empty on the GameCube). At the end: the end effect (on the
// terrain, not kind 1: bouncing off, (v - 2 (n.v) n) x 0.2), gone, the hits, else "BlastHit" (a deflectable one
// on a platform: 800B5F34); a player's: 8012CD28.
void BlastsUpdate(float dt) {
  // LSW_BOLT_TEST=1 (not in the original): once a second a droid bolt (kind 3, speed 20) at player 1's centre from
  // 6 units along +x, owned by player 1 (so it does not hit it): for BlastHeadingAt / the block.
  static const bool bolt_test = std::getenv("LSW_BOLT_TEST") != nullptr;
  static float bolt_t = 0.0f;
  if (bolt_test && (bolt_t += dt) >= 1.0f) {
    bolt_t = 0.0f;
    for (int i = 0; i < CreatureCount(); ++i) {
      Creature* c = CreatureAt(i);
      if (!c || c->player != 0) continue;
      const float muzzle[3] = {c->mid[0] + 6.0f, c->mid[1], c->mid[2]};
      const float m[4][4] = {{0, 0, 1, 0}, {0, 1, 0, 0}, {-1, 0, 0, 0}, {muzzle[0], muzzle[1], muzzle[2], 1}};
      const int slot = BlastSpawn(20.0f, 1.0f, 0.0f, 0.0f, c, muzzle, m, 3, 0);
      std::fprintf(stderr, "[bolt test] slot %d at player 1\n", slot);
      break;
    }
  }
  // LSW_FIGHTER_TEST=1 (not in the original): once a second a player bolt (flags 1, speed 20) from player 1's
  // centre along +z, for hit_fighters (the dogfight's own firing is in the unported level update).
  static const bool fighter_test = std::getenv("LSW_FIGHTER_TEST") != nullptr;
  static float fighter_t = 0.0f;
  if (fighter_test && (fighter_t += dt) >= 1.0f) {
    fighter_t = 0.0f;
    for (int i = 0; i < CreatureCount(); ++i) {
      Creature* c = CreatureAt(i);
      if (!c || c->player != 0) continue;
      const float muzzle[3] = {c->mid[0], c->mid[1], c->mid[2] + 3.0f};
      const float m[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {muzzle[0], muzzle[1], muzzle[2], 1}};
      const int slot = BlastSpawn(20.0f, 1.0f, 0.0f, 0.0f, c, muzzle, m, 3, 1);
      std::fprintf(stderr, "[fighter test] bolt slot %d\n", slot);
      break;
    }
  }
  std::uint8_t skip[0x20] = {};
  for (int i = 0; i < 0x20; ++i) {
    Blast& b = g_blasts[i];
    if (!b.active || skip[i]) continue;
    if (!(b.flags & 2)) {
      b.step -= dt;
      if (b.step <= 0.0f) {
        float mv[3];
        for (int k = 0; k < 3; ++k) mv[k] = b.dir[k] * (b.speed * kStep);
        b.step = kStep;
        int platform = -1;
        float frac = 0.0f;
        const int hit = terrain_test(b.test_r, b.pos, mv, &platform, &frac, b.normal);
        if (hit == 0) {
          b.surface = -1;
          b.platform = -1;
        } else {
          b.platform = std::int16_t(platform);
          b.surface = std::int8_t(hit - 1);
          b.life = b.step * frac + b.age;
          if (trace())
            std::fprintf(stderr, "[blast] %d: terrain ahead (surface %d) at age %.2f\n", i, b.surface, b.life);
        }
      }
    }
    b.age += dt;
    for (int k = 0; k < 3; ++k) b.pos[k] += b.vel[k] * dt;
    set_box(b);
    const Pts pts = make_pts(b);  // (tail, centre, head)
    if (b.age < b.life) {
      if (hit_creatures(b, pts, skip)) continue;
      if (deflectable(b) && deflect_test(b, pts)) {
        deflect_hit(b, pts);
        continue;
      }
      if (hit_records(b, pts)) continue;
      if (b.kind == 9) {  // entry 0x41 (+0x514, GenoGun) at the bolt: 800957E0(60, dt) particles by 80063E40
        const LevelWorld* w = CurrentWorld();
        const int n = EffectCountPerFrame(60.0f, g_frame_dt);  // DAT_801A1908
        if (w) EffectTrail(LevelEffects(*w), 0x41, b.pos, n, 0, 0);
      }
      // 80028234(radius x 3.5 (kind 1: 3), pos, +0xDC, 2, 0x4000, 0x4000): the light, empty on the GameCube.
      continue;
    }
    if (b.surface == -1 || b.kind == 1) {
      end_effect(b, pts, -1, nullptr);
    } else {
      float d = b.normal[0] * b.vel[0] + b.normal[1] * b.vel[1] + b.normal[2] * b.vel[2];
      d += d;
      float r[3];
      for (int k = 0; k < 3; ++k) r[k] = (b.vel[k] - d * b.normal[k]) * 0.2f;  // DAT_801A18FC
      end_effect(b, pts, -1, r);
    }
    b.active = 0;
    if (trace())
      std::fprintf(stderr, "[blast] %d ends at (%.2f %.2f %.2f), age %.2f (surface %d)\n", i, b.pos[0], b.pos[1], b.pos[2],
                   b.age, b.surface);
    if (hit_creatures(b, pts, nullptr)) continue;
    int done = 0;
    if (deflectable(b)) {
      if (b.platform != -1) {
        hit_platform(b);
        done = 1;
      } else if (deflect_test(b, pts)) {
        deflect_hit(b, pts);
        done = 1;
      } else {
        done = hit_records(b, pts);
        if (!done) sound("BlastHit", b.pos);  // (+0x84)
        done = 1;
      }
    }
    if (!done) sound("BlastHit", b.pos);  // (+0x84)
    if (b.owner && (b.owner->f20c & 0x1000000u)) AIPlayerAttackedAt(*b.owner, b.pos);  // 8012CD28
  }
}

namespace {

// 800D4A50(max d2, c, muzzle, facing): the nearest drawn, live creature with the AI flag of the other side that c
// senses (its near bit), within max d2 of the muzzle, inside a cone round c's facing: half angle 90 degrees for
// info +0xE5 = 8, else by distance squared: under 0.25 80 degrees, under 1 50, else 20 (cos > the dot).
Creature* auto_target(float max_d2, Creature& c, const float muzzle[3], const float facing[3]) {
  Creature* best = nullptr;
  float best_d = 1.0e8f;  // DAT_801A5228
  for (int i = 0; i < CreatureCount(); ++i) {
    Creature* o = CreatureAt(i);
    if (!o || o == &c || !(o->f20c & 0x80000u) || o->dead || !o->drawn) continue;
    if ((c.f208 & 1) == (o->f208 & 1) || !AISenses(c, *o)) continue;
    float v[3];
    for (int k = 0; k < 3; ++k) v[k] = o->mid[k] - muzzle[k];
    const float d = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];  // 8000CD08
    if (!(d < max_d2)) continue;
    normalize(v, v);
    const float dot = v[0] * facing[0] + v[1] * facing[1] + v[2] * facing[2];  // 8000CA78
    std::uint32_t a;
    if (c.chr->info()->raw[0xE5] == 8) a = 0x4000;
    else if (d < 0.25f) a = 0x38E3;  // DAT_801A522C
    else a = d < 1.0f ? 0x238E : 0xE38;  // DAT_801A5230
    if (NuCos(a) < dot && d < best_d) {
      best = o;
      best_d = d;
    }
  }
  return best;
}

// 800B9BE0(max_d2, muzzle, facing): with no creature to aim at, the nearest part (8040AEFC, DAT_80408888 records
// of 500 bytes) alive (+0x128 < 0) with the move callback 800C5640 (Kashyyyk_D's boulders) or the remove callback
// 800B97DC (the thrown Force objects) within max_d2 (squared, 8000CD08) whose direction from the muzzle (normalised,
// 8000CB74) . facing (8000CA78) is above the cosine of a cone narrowing with the squared distance: < 0.25
// (DAT_801A19D4) 0x38E3 (80 degrees), < 1 (DAT_801A19D8) 0x238E (50), else 0xE38 (20) (8000B144). Returns it, or none.
Part* aim_record(float max_d2, const float muzzle[3], const float facing[3]) {
  Part* best = nullptr;
  float best_d2 = max_d2;
  for (int i = 0; i < PartsCount(); ++i) {
    Part* pp = PartAt(i);
    if (!pp) continue;
    Part& p = *pp;
    if (!(p.state & 0x80000000u)) continue;
    if (!PartIsKashyyykBoulder(p) && !PartIsForceThrow(p)) continue;
    float d[3] = {p.m[3][0] - muzzle[0], p.m[3][1] - muzzle[1], p.m[3][2] - muzzle[2]};
    const float d2 = d[2] * d[2] + d[0] * d[0] + d[1] * d[1];
    if (!(d2 < max_d2)) continue;
    if (0.0f < d2) {  // 8000CB74
      const float r = 1.0f / std::sqrt(d2);
      d[0] *= r, d[1] *= r, d[2] *= r;
    }
    const float dot = d[2] * facing[2] + d[0] * facing[0] + d[1] * facing[1];
    const std::uint32_t cone = d2 < 0.25f ? 0x38E3u : d2 < 1.0f ? 0x238Eu : 0xE38u;
    if (NuCos(cone) < dot && d2 < best_d2) {
      best = &p;
      best_d2 = d2;
    }
  }
  static const bool trace = std::getenv("LSW_TRACE_AIM_RECORD") != nullptr;  // (not in the original)
  if (trace)
    std::fprintf(stderr, "[aim record] muzzle (%.2f %.2f %.2f) within %.2f: %s\n", muzzle[0], muzzle[1], muzzle[2],
                 std::sqrt(max_d2), best ? "a part" : "none");
  return best;
}

// 800F87C4(c, kind, which): a shot from each muzzle: the info's locator +0xD0 + i (else +0xCC + i) for i 0 / 1 when
// drawn (which 2 skips 1, 3 skips 0; info +0xE5 = 9 skips +0x7DC), else the centre (i 2). Speed / range by kind (6:
// 50 / 3, 7: 50 / 0.75, 8: 4 / 0.5, else 4 / 2; type 0x5D x2 / x0.5, flag 0x80). The aim: +0xEF0, else 800D4A50 within
// (speed x range)^2 (a player: 80126584's Force objects, ForceAimTarget), at its centre (a baddie: the height spread
// +-its +0xC0, a non-Jedi target also a yaw miss by difficulty for an AI); with +0xF24 0x2000 the script's point
// +0x684 (moving: (+0x684 - +0x690) / dt with 0x1800 = 0x800). Leading (800BA584) for kind 6 or 0x800 with a velocity.
// No aim: the 8040AEFC records (800B9BE0: aim_record, its position, no leading), else straight ahead (RotY(+0x1068)). Flags 0x11 a player's, 0x20
// with +0xF28 0x2000000. Then +0x7BA = 1.
// 800F87C4's kind 1 (a ship's gun; part 444). Speed / range: in area 10 a ship (info +0xE5 8) 30 / 0.75 (DAT_8040980C /
// 10; on level 0x4D x1.5 / 1.5, DAT_801A94A0), others 20 / 0.5 (14 / 18); elsewhere 50 / 0.75 (DAT_804091A4 / A8). The
// direction: the creature's world matrix (+0xC8) turned 0x8000 about its own y (801039DC). On Dogfight_A (level 0x56
// with world +0x1980): 200 / 2 (DAT_8040983C / 40), the matrix turned about x by -9.5 x (the centre's screen y) and
// about y by 10 x (screen x) degrees (80023E9C; DAT_80409844 / 48, x 65536 / 360 truncated), and within 150 of the
// frame camera's eye (80313298, 22500 = DAT_801A94AC) "Dog_JediStFighterGun" at it. Types 0x39 / 0x79 then tilt up
// about x by degrees: with two player-flagged players (801D5338 [0] / [1]) and slot < 2, the first player 8 (level 0x4D:
// 3), another 5 (0), else 10 (4) (DAT_8040981C..30). Speed + the scroll speed (DAT_8040B00C = DAT_8040B000). No aim.
void ship_shot(Creature& c, const float* muzzle, std::uint16_t flags) {
  const LevelWorld* w = CurrentWorld();
  const int level = w ? w->level : -1;
  const std::uint8_t* info = c.chr->info()->raw;
  float speed, range;
  if (w && w->area == 10) {
    if (info[0xE5] == 8) {
      speed = 30.0f, range = 0.75f;
      if (level == 0x4D) range = range / 1.5f, speed = speed * 1.5f;
    } else {
      speed = 20.0f, range = 0.5f;
    }
  } else {
    speed = 50.0f, range = 0.75f;
  }
  float m[4][4];
  std::memcpy(m, c.world, sizeof m);  // 801039DC
  MtxTurnY(m, 0x8000);
  if (w && w->chris_on != 0 && level == 0x56) {
    speed = 200.0f, range = 2.0f;
    float sc[3];
    GameCameraProject(c.pos, sc);  // 80023E9C(.., +0x6C, 1, 0)
    MtxTurnX(m, int((-9.5f * sc[1] * 65536.0f) / 360.0f));
    MtxTurnY(m, int((10.0f * sc[0] * 65536.0f) / 360.0f));
    const float* e = GameCamera().mtx[3];  // (80313298)
    const float dy = c.pos[1] - e[1], dx = c.pos[0] - e[0], dz = c.pos[2] - e[2];
    if (dz * dz + dx * dx + dy * dy < 22500.0f) SfxPlayName("Dog_JediStFighterGun", c.pos);  // 8006DCD4
  }
  if (c.type == 0x39 || c.type == 0x79) {
    int who = -1;
    Creature* a = g_players[0];
    Creature* b = g_players[1];
    if (c.player < 2 && a && (a->f20c & 0x1000000u) && b && (b->f20c & 0x1000000u)) who = &c == a ? 0 : 1;
    int deg;
    if (level == 0x4D) deg = who == 0 ? 3 : who == 1 ? 0 : 4;
    else deg = who == 0 ? 8 : who == 1 ? 5 : 10;
    MtxTurnX(m, (deg << 16) / 360);
  }
  speed = speed + CreatureSockSpeed();
  static const bool trace = std::getenv("LSW_TRACE_SHIP_SHOTS") != nullptr;  // (not in the original)
  if (trace)
    std::fprintf(stderr, "[ship shot] creature %d (type 0x%X) speed %.2f range %.2f dir (%.2f %.2f %.2f)\n", c.index,
                 c.type, speed, range, m[2][0], m[2][1], m[2][2]);
  BlastSpawn(speed, range, 0.0f, 0.0f, &c, muzzle, m, 1, flags);  // 800B6D94 (DAT_801A94C8 = 0)
}

void fire(Creature& c, int kind, int which, float dt) {
  CreatureAI& ai = c.ai;
  bool any = false;
  int skip = -1;
  std::uint16_t flags = (c.f20c & 0x1000000u) ? 0x11 : 0;
  if (c.f28 & 0x2000000u) flags |= 0x20;
  const std::uint8_t* info = c.chr->info()->raw;
  if (info[0xE5] == 9) skip = ai.x7dc;
  for (int i = 0; i < 3; ++i) {
    if ((which == 2 && i == 1) || (which == 3 && i == 0) || i == skip) continue;
    const float* muzzle = nullptr;
    if (i == 2) {
      if (any) break;
      muzzle = c.mid;
    } else if (c.drawn && c.slot) {
      auto has = [&](int id) { return id != -1 && id < 16 && c.slot->locators[id]; };
      int id = std::int8_t(info[0xD0 + i]);
      if (!has(id)) id = std::int8_t(info[0xCC + i]);
      if (has(id)) {
        any = true;
        muzzle = ai.loc[id][3];
      }
    }
    if (!muzzle) continue;
    if (kind == 1) {  // the ships' shots (part 444)
      ship_shot(c, muzzle, flags);
      continue;
    }
    float speed, range;
    switch (kind) {
      case 6: speed = 50.0f, range = 3.0f; break;     // DAT_804091B8 / BC
      case 7: speed = 50.0f, range = 0.75f; break;    // DAT_804091A4 / A8
      case 8: speed = 4.0f, range = 0.5f; break;      // DAT_80409194 / 9C
      default: speed = 4.0f, range = 2.0f; break;     // DAT_80409194 / 98
    }
    std::uint16_t f = flags;
    if (c.type == 0x5D) {
      speed += speed;
      f |= 0x80;
      range *= 0.5f;  // DAT_801A94B0
    }
    const float max_d2 = (speed * range) * (speed * range);
    const float facing[3] = {NuSin(c.yaw_want), 0.0f, NuCos(c.yaw_want)};  // 8000C8BC((0, 0, 1), +0x1068)
    bool miss = false;
    float aim[3];
    bool have_aim = false;
    const float* tpos = nullptr;
    const float* tvel = nullptr;
    float tv[3];
    if (!(c.f24 & 0x2000u)) {
      Creature* t = c.xef0;
      if (!t) t = auto_target(max_d2, c, muzzle, facing);
      if (!t) {
        // A player's shot with no creature: 80126584's Force object, aimed at its +0x78 (no leading).
        if (c.f20c & 0x1000000u) {
          const int r = ForceAimTarget(max_d2, muzzle, facing);
          if (r != -1) {
            const ForceObj& o = ForceObjects()[std::size_t(r)];
            for (int k = 0; k < 3; ++k) aim[k] = o.cur[k];
            have_aim = true;
          }
        }
      } else {
        for (int k = 0; k < 3; ++k) aim[k] = t->mid[k];
        have_aim = true;
        tpos = t->mid;
        tvel = t->vel;
        if (c.f208 & 1) {
          const float h = t->radius * t->yscale;  // +0xC0
          aim[1] += float(GameRand()) * ((h + h) / 65535.0f) + -h;  // DAT_801A94C0
          if (!(t->chr->flags() & 8)) miss = true;
        }
      }
    } else {
      for (int k = 0; k < 3; ++k) aim[k] = c.x684[k];
      have_aim = true;
      tpos = c.x684;
      if ((c.f24 & 0x1800u) == 0x800u) {
        for (int k = 0; k < 3; ++k) tv[k] = (c.x684[k] - c.x690[k]) * (1.0f / dt);  // DAT_801A94B4 / DAT_80408E9C
        tvel = tv;
      }
    }
    float m[4][4];
    if (!have_aim) {
      if (Part* rp = aim_record(max_d2, muzzle, facing)) {  // 800B9BE0
        for (int k = 0; k < 3; ++k) aim[k] = rp->m[3][k];
        have_aim = true;
        tvel = nullptr;
      }
    }
    if (!have_aim) {
      mtx_rot_y(m, c.yaw_want);  // 8000DDD0
    } else {
      float d[3];
      if (!tvel || (kind != 6 && !(c.f24 & 0x800u))) {
        for (int k = 0; k < 3; ++k) d[k] = aim[k] - muzzle[k];
      } else {  // 800BA584: three rounds of the time to the target at speed
        float p[3] = {tpos[0], tpos[1], tpos[2]};
        for (int n = 0; n < 3; ++n) {
          for (int k = 0; k < 3; ++k) d[k] = p[k] - muzzle[k];
          const float t = len3(d) / speed;
          for (int k = 0; k < 3; ++k) p[k] = tvel[k] * t + tpos[k];
        }
        for (int k = 0; k < 3; ++k) d[k] = p[k] - muzzle[k];
      }
      // 800CFE08: yaw DAT_8040B120 = atan2(x, z), pitch DAT_8040B05C = -atan2(y, |xz|).
      std::uint16_t yaw = std::uint16_t(NuAtan2D(d[0], d[2]));
      const std::uint16_t pitch = std::uint16_t(0u - NuAtan2D(d[1], std::sqrt(d[0] * d[0] + d[2] * d[2])));
      mtx_rot_x(m, pitch);  // 8000DD40
      if (miss && c.player == -1) {
        const int u = int(AIDifficulty()) * -0x2D8 + 0x1C71;  // (DAT_803E0298 byte 1)
        const float g = float(GameRand());
        yaw = std::uint16_t(int(float(yaw) + (float(u * 2) * g * 1.5259022e-05f - float(u))));  // DAT_801A94C4
      }
      NuMtxRotateY(m, yaw);  // 8000E3C0
    }
    BlastSpawn(speed, range, 0.0f, 0.0f, &c, muzzle, m, kind, f);  // (DAT_801A94C8 = 0)
  }
  ai.x7ba = 1;
}

// Jango Fett's rocket (800F9374's +0x7B0 0x8000000 branch, set by 800FA720 at the rocket anim's event 0): a part
// (template 801BB478) at the creature's locator info +0xDA (+0x194 + id x 0x40, when the slot has it), else its world
// matrix (+0xC8) turned about x by -0x4000 at its middle (+0x90); velocity (0, 0, 1) through it (8000C700); the
// target +0xEF0, else the awareness opponent (+0x304's record's creature), else the last rocket's this frame (r17
// lives across the creature loop, from 0); radii 0.1 (DAT_801A94F8), gravity 0 (801A94F0), the world special 0xD5
// "jango_rocket" (+0x76C + 0xD5 x 0x10 = +0x14BC), flags 0xC31B, move 800F8FA0, [15] 801045B0 (nothing calls
// +0x19C), collide 800B9164, remove 80104534, [0x23] = dt (DAT_80408E9C), [0x24] = +0x1074 (its byte +0x93: the
// owner's type, flag 0x4000). The flag lasts one frame (800E6BF8 clears it before the control callback).
Creature* g_rocket_target = nullptr;  // r17 (800F9374)

// 800CFF84 (dt = DAT_80408E9C): cur turned toward target by min(1 (801A4F9C), rate x dt) of the wrapped difference.
std::uint16_t rocket_turn(float rate, std::uint16_t cur, std::uint32_t target) {
  float f = rate * g_frame_dt;
  if (1.0f < f) f = 1.0f;
  int d = int(target & 0xFFFF) - int(cur);
  if (d > 0x8000) d -= 0x10000;
  else if (d < -0x8000) d += 0x10000;
  return std::uint16_t(int(float(d) * f + float(cur)) & 0xFFFF);
}

// 8000C844 / 8000C8BC: v turned about x / y (o may be v).
void rot_x(float o[3], const float v[3], std::uint32_t a) {
  const double c = NuCos(a), s = NuSin(a);
  const float y = v[1], z = v[2];
  o[0] = v[0];
  o[1] = static_cast<float>(y * c - static_cast<double>(static_cast<float>(z * s)));
  o[2] = static_cast<float>(y * s + static_cast<double>(static_cast<float>(z * c)));
}
void rot_y(float o[3], const float v[3], std::uint32_t a) {
  const double c = NuCos(a), s = NuSin(a);
  const float x = v[0], z = v[2];
  o[0] = static_cast<float>(x * c + static_cast<double>(static_cast<float>(z * s)));
  o[1] = v[1];
  o[2] = static_cast<float>(z * c - static_cast<double>(static_cast<float>(x * s)));
}

// 800F8FA0(dt, p): the rocket's move. Not locked (+0x128 0x1000000): toward the target's middle + 0.5 (DAT_801A94E0):
// pitch at 1 (801A94D8), yaw at 4 (801A94E4); within 1 (DAT_80409850) in x / z it locks: +0xBC = p + 5 (801A94E8) x
// (target - p), no target, life = |(5 dy, dx, dz)| / 1.2 (DAT_8040984C; dy scaled with the rest: the scaled vector's
// y). Either way +0x114 = 60000. Locked: toward +0xBC at 8 (801A94CC) both, +0x114 eased to 0 by min(dt, 1). Then
// velocity (0, 0, 1.2) by pitch then yaw (8000C844 / 8000C8BC), +0x120 += +0x114 x dt (frame); the matrix rebuilt:
// RotX(pitch + 0x4000) (8000DD40), x RotY(yaw) (8000E3C0), turned about its y by +0x120 (8000E498), at
// p + v dt (+ gravity dt on y); scaled by age / 0.2 (801A94EC) while younger; locked, a trail (effect 10, 80095A44)
// against the velocity (80095750(1, dt) particles).
void jango_rocket_move(float dt, Part& p) {
  const float fdt = g_frame_dt;  // DAT_80408E9C
  float d[3];
  if (!(p.state & 0x1000000u)) {
    if (Creature* t = p.target) {
      for (int k = 0; k < 3; ++k) d[k] = t->mid[k] - p.m[3][k];  // 8000EDF8
      const float h2 = d[0] * d[0] + d[2] * d[2];
      const std::uint32_t yaw = gc::fn_8000ABDC(d[0], d[2]);
      rot_y(d, d, (0u - yaw) & 0xFFFF);  // 8000C8BC
      d[1] = (t->mid[1] + 0.5f) - p.m[3][1];
      const std::uint32_t pitch = gc::fn_8000ABDC(d[1], d[2]);
      p.ang_x = rocket_turn(1.0f, p.ang_x, (0u - pitch) & 0xFFFF);
      p.ang_y = rocket_turn(4.0f, p.ang_y, yaw & 0xFFFF);
      if (h2 < 1.0f * 1.0f) {
        p.state |= 0x1000000u;
        for (int k = 0; k < 3; ++k) d[k] = t->mid[k] - p.m[3][k];  // 8000EDF8
        for (int k = 0; k < 3; ++k) d[k] *= 5.0f;  // 8000CA1C
        for (int k = 0; k < 3; ++k) p.lock[k] = p.m[3][k] + d[k];  // 8000EDD4
        p.target = nullptr;
        p.life = float(gc::fn_8000ECA4(double(d[1] * d[1] + h2))) / 1.2f;
        if (trace())
          std::fprintf(stderr, "[blast] Jango's rocket %d locks on (%.2f %.2f %.2f), life %.2f\n", p.index,
                       p.lock[0], p.lock[1], p.lock[2], p.life);
      }
    }
    p.spin_speed[0] = 60000;  // +0x114
  } else {
    for (int k = 0; k < 3; ++k) d[k] = p.lock[k] - p.m[3][k];  // 8000EDF8
    const std::uint32_t yaw = gc::fn_8000ABDC(d[0], d[2]);
    rot_y(d, d, (0u - yaw) & 0xFFFF);  // 8000C8BC
    const std::uint32_t pitch = gc::fn_8000ABDC(d[1], d[2]);
    p.ang_x = rocket_turn(8.0f, p.ang_x, (0u - pitch) & 0xFFFF);
    p.ang_y = rocket_turn(8.0f, p.ang_y, yaw & 0xFFFF);
    float k = fdt;
    if (1.0f < k) k = 1.0f;
    const float s = float(p.spin_speed[0]);
    p.spin_speed[0] = int((0.0f - s) * k + s);
  }
  p.vel[0] = 0.0f, p.vel[1] = 0.0f, p.vel[2] = 1.2f;
  p.ang_z = std::uint16_t(p.ang_z + std::uint16_t(int(float(p.spin_speed[0]) * fdt)));
  rot_x(p.vel, p.vel, p.ang_x);  // 8000C844
  rot_y(p.vel, p.vel, p.ang_y);  // 8000C8BC
  const float to[3] = {p.vel[0] * dt + p.m[3][0], p.gravity * dt + (p.vel[1] * dt + p.m[3][1]),
                       p.vel[2] * dt + p.m[3][2]};
  const std::uint32_t ax = (std::uint32_t(p.ang_x) + 0x4000u) & 0xFFFF;  // 8000B00C (its sign: cos / sin agree)
  const float c = NuCos(ax), sn = NuSin(ax);
  const float rx[4][4] = {{1, 0, 0, 0}, {0, c, sn, 0}, {0, -sn, c, 0}, {0, 0, 0, 1}};  // 8000DD40
  std::memcpy(p.m, rx, sizeof rx);
  NuMtxRotateY(p.m, p.ang_y);  // 8000E3C0
  MtxTurnY(p.m, p.ang_z);      // 8000E498
  for (int k = 0; k < 3; ++k) p.m[3][k] += to[k];  // 8000DEF0
  if (p.age < 0.2f) {
    const float f = p.age / 0.2f;
    for (int r = 0; r < 3; ++r)
      for (int k = 0; k < 3; ++k) p.m[r][k] *= f;  // 8000E1BC
  }
  if (p.state & 0x1000000u) {
    if (const LevelWorld* w = CurrentWorld()) {
      const int n = EffectCount(1.0f, fdt);
      const float back[3] = {-p.vel[0], -p.vel[1], -p.vel[2]};
      EffectParticles(w->effects.get(), 10, to, n, back);
    }
  }
}

// 801045B0(p): flags 0x4000 off, 0x80 on, the spin axes rolled (80074934). Stored at +0x19C; nothing calls it.
void jango_rocket_x19c(Part& p) {
  p.flags = (p.flags & ~0x4000u) | 0x80u;
  PartRollSpinAxes(p);
}

// 80104534(p, why): the rocket's end: effect 0x1A at it (800958F8, world +0x1B8), a camera jolt of 0.2 (801A9A88)
// about x (800AFFD8), the lightning part's remove (800B96A8), every player rumbles 0.7 (801A9A8C; 0.1 unused).
void jango_rocket_remove(Part& p, int why) {
  if (trace())
    std::fprintf(stderr, "[blast] Jango's rocket %d ends (why %d) at (%.2f %.2f %.2f)\n", p.index, why, p.m[3][0],
                 p.m[3][1], p.m[3][2]);
  if (const LevelWorld* w = CurrentWorld()) EffectAt(w->effects.get(), 0x1A, p.m[3]);
  GameCameraShake(0.2f, 0, nullptr);
  ForceLiftPartRemove(p, why);
  PlayersRumble(0.7f);
}

void jango_rocket(Creature& c) {
  CreatureAI& ai = c.ai;
  const std::uint8_t* info = c.chr->info()->raw;
  const int id = std::int8_t(info[0xDA]);
  float m[4][4];
  if (id == -1 || !c.slot || id >= 16 || !c.slot->locators[id]) {
    std::memcpy(m, c.world, sizeof m);
    for (int k = 0; k < 3; ++k) m[3][k] = c.mid[k];
    MtxTurnX(m, -0x4000);  // 8000E318
  } else {
    std::memcpy(m, ai.loc[id], sizeof m);
  }
  if (c.xef0) g_rocket_target = c.xef0;
  else if (c.x304) g_rocket_target = c.x304;
  float vel[3] = {0.0f, 0.0f, 1.0f};
  vec_mtx3(vel, vel, m);  // 8000C700
  const LevelWorld* w = CurrentWorld();
  PartDesc d;  // 801BB478
  d.mtx = m;
  d.vel = vel;
  d.owner = &c;
  d.target = g_rocket_target;
  d.r = 0.1f;
  d.coll_r = 0.1f;
  d.gravity = 0.0f;
  d.special = w ? &w->specials[0xD5] : nullptr;
  d.x28 = 0;
  d.special_id = 0xD5;
  d.flags = 0xC31B;
  d.move = jango_rocket_move;
  d.x3c = jango_rocket_x19c;
  d.collide = PartCollideCreatures;  // 800B9164
  d.remove = jango_rocket_remove;
  d.fade = g_frame_dt;  // DAT_80408E9C
  d.x93 = std::uint8_t(c.type);
  Part* p = PartAdd(d);  // 80072410
  if (trace())
    std::fprintf(stderr, "[blast] creature %d (type 0x%X) Jango's rocket: part %d target %d\n", c.index, c.type,
                 p ? p->index : -1, g_rocket_target ? g_rocket_target->index : -1);
}

}  // namespace

bool PartIsJangoRocket(const Part& p) { return p.move == jango_rocket_move; }

// 800F9374: creatures alive with an AI record, +0x20C 0x80080000, drawn (or +0x105C bit 2) and posed: +0xEF0 dropped
// when not live (+0x20C bit 31); +0x7BC set -> 800F87C4(c, +0x7BC, +0x7C5); +0x7B0 0x8000000 -> Jango's rocket.
// +0x7E1 not -1 -> 8010BA24 (the slam's blast, CreatureSlamBlast). (State 5's trail sparks: not ported.) Not in a menu (DAT_80408EA8 / 8040912C /
// 8040AFE0: not set by the port; 8040AFAC: a minicut).
void CreatureShots(float dt) {
  if (MinicutActive()) return;
  g_rocket_target = nullptr;  // r17
  for (int i = 0; i < CreatureCount(); ++i) {
    Creature* c = CreatureAt(i);
    if (!c || (c->f20c & 0x80080000u) != 0x80080000u || c->dead) continue;
    if (!(c->drawn || (c->f105c & 4)) || !c->posed) continue;
    if (c->xef0 && !(c->xef0->f20c & 0x80000000u)) c->xef0 = nullptr;
    if (c->ai.x7bc) {
      if (trace())
        std::fprintf(stderr, "[blast] creature %d (type 0x%X) fires: kind %d muzzles %d at %d\n", c->index, c->type,
                     c->ai.x7bc, c->ai.x7c5, c->xef0 ? c->xef0->index : -1);
      fire(*c, c->ai.x7bc, c->ai.x7c5, dt);
    }
    if (c->ai.x7e1 != 0xFF) CreatureSlamBlast(*c);  // 8010BA24
    if (c->ai.x7b0 & 0x8000000u) jango_rocket(*c);
  }
}

void BlastNextSilent() { g_next_silent = 1; }
void BlastSetEffect(int slot, int effect) {
  if (0 <= slot && slot < 0x20) g_blasts[slot].effect = std::int8_t(effect);
}

namespace {
Explosion g_explosions[4];  // 803EAAA0
int g_explosion_next = 0;   // DAT_804091E0
}  // namespace

void ExplosionAdd(float radius, float duration, const float pos[3], Creature* owner, int b2a,
                  void (*fn)(Explosion&), int push) {  // 800BA2E8
  Explosion& e = g_explosions[g_explosion_next];
  for (int k = 0; k < 3; ++k) e.pos[k] = pos[k];
  e.push = std::uint8_t(push);
  e.radius = radius;
  e.time = 0.0f;  // DAT_801A1A0C
  e.duration = duration;
  e.owner = owner;
  e.hit = 0;
  e.seed = std::uint16_t(GameRand());  // (DAT_80409134 x 0x24CD + 1, inline)
  e.b2a = std::uint8_t(b2a);
  e.fn = fn;
  if (++g_explosion_next == 4) g_explosion_next = 0;
  if (trace())
    std::fprintf(stderr, "[blast] explosion radius %.2f over %.2f s at (%.2f %.2f %.2f)%s\n", radius, duration, pos[0],
                 pos[1], pos[2], push ? " (push)" : "");
}

void ExplosionsUpdate() {  // 800BA390
  for (Explosion& e : g_explosions) {
    if (!(e.time < e.duration)) continue;
    e.time += g_frame_dt;
    if (e.time < e.duration) {
      if (e.owner && !(e.owner->f20c & 0x80000000u)) e.owner = nullptr;
      if (e.fn) e.fn(e);
    } else {
      e.time = e.duration;
    }
  }
}

void ExplosionsClear() {  // 800BA2AC
  for (Explosion& e : g_explosions) e = Explosion{};
}

void ExplosionBlast(Explosion& e) {  // 800B87BC
  const float r = e.radius * (e.time / e.duration);
  const LevelWorld* w = CurrentWorld();
  for (int i = 0; i < CreatureCount(); ++i) {  // DAT_8040B058 records at DAT_80409430
    Creature* cp = CreatureAt(i);
    if (!cp) continue;
    Creature& c = *cp;
    const std::uint64_t bit = 1ull << (i & 0x3F);  // 8015AA00(0, 1, i)
    if ((c.f20c & 0x80080000u) != 0x80080000u || c.dead) continue;
    bool fresh = true;
    if (0.0f < c.x1044 || 0.0f < c.x102c || (c.f28 & 0x10) || (e.hit & bit)) {
      if (!e.push) continue;
      fresh = false;
    }
    if (!(c.box_min[0] <= e.pos[0] + r && e.pos[0] - r <= c.box_max[0] && c.box_min[1] <= e.pos[1] + r &&
          e.pos[1] - r <= c.box_max[1] && c.box_min[2] <= e.pos[2] + r && e.pos[2] - r <= c.box_max[2]))
      continue;
    if (!in_cylinder(c.box_r, c.box_h, r, c.mid, e.pos)) continue;  // 800CFEE8(+0x1EC, +0x1F0, r, r)
    if (e.push) {
      float dx = c.mid[0] - e.pos[0], dz = c.mid[2] - e.pos[2];
      if (dx == 0.0f && dz == 0.0f) {  // two draws: r x 1/65535 - 0.5 (DAT_801A1938 / 193C)
        dx = float(int(GameRand())) * 1.5259022e-05f - 0.5f;
        dz = float(int(GameRand())) * 1.5259022e-05f - 0.5f;
      }
      const float inv = 1.0f / std::sqrt(dx * dx + dz * dz);  // DAT_801A1940 / 8000ECA4
      c.push[1] = dz * inv * 2.0f;  // +0x218 (x DAT_804091F0 = 2.0)
      c.push[0] = dx * inv * 2.0f;  // +0x210
    }
    int res = 0;
    if (fresh) {
      e.hit |= bit;
      int mode;
      if (c.ai.state == 0x24) {  // 800D5408 ('$')
        mode = 0;
      } else if (!e.push) {
        if (c.x1085 < 1) {
          mode = 1;  // (no hit)
        } else {
          if ((c.f20c & 0x1000000u) && ExtraOn(0)) {  // (invincibility, DAT_801D5996)
            mode = 1;
          } else if (w && w->area == 10) {
            mode = 1;
            c.vel[2] = 0.0f, c.vel[0] = 0.0f;  // +0x80 / +0x78
            EffectAt(LevelEffects(*w), 0x40, c.mid);  // 800958F8(world +0x1B8, 0x40, +0x90)
          } else {
            mode = -1;
          }
          res = CreatureTakeHit(nullptr, c, mode);  // 800D407C(0, c, mode)
        }
      } else {
        mode = 0 < c.x1085 ? 0 : 1;
      }
      if (mode == 0) res = CreatureTakeHit(nullptr, c, 1);
      if (trace()) std::fprintf(stderr, "[blast] explosion hits creature %d (result %d)\n", c.index, res);
    }
    if (res != 0 && res != 2 && (c.f20c & 0x1000000u)) {  // 800D4EC8(0.5, c)
      CreatureRumble(&c, 0.5f);  // 800ABFCC (DAT_801A193C)
      CreatureRumbleSustain(&c, 0.1f);  // 800AC020 (never rumbles)
    }
  }
}

int CurrentLevelId();  // main.cpp: DAT_804093AC

void ExplosionSlam(Explosion& e) {  // 800B836C
  if (!e.owner) return;
  Creature* o = e.owner;
  const float f = e.time / e.duration;
  const float r = e.radius * f;
  const LevelWorld* w = CurrentWorld();
  const EffectTable* fx = w ? LevelEffects(*w) : nullptr;
  constexpr int kRing = 5;  // DAT_804091E8
  std::uint32_t a = e.seed;
  for (int i = 0; i < kRing; ++i) {
    float p[3];
    p[0] = float(NuSin(a)) * r + e.pos[0];  // 8000B080
    p[1] = 0.1f * f + e.pos[1];             // DAT_804091EC
    p[2] = float(NuCos(a)) * r + e.pos[2];  // 8000B144
    if (fx) EffectTrail(fx, std::int8_t(e.b2a), p, EffectCountPerFrame(40.0f, g_frame_dt), 0, 0);  // DAT_804091E4
    a = (a + 0x10000u / kRing) & 0xFFFFu;
  }
  const float hi[3] = {e.pos[0] + r, e.pos[1] + r, e.pos[2] + r};
  const float lo[3] = {e.pos[0] - r, e.pos[1] - r, e.pos[2] - r};
  for (int i = 0; i < CreatureCount(); ++i) {  // DAT_8040B058 records at DAT_80409430
    Creature* cp = CreatureAt(i);
    if (!cp) continue;
    Creature& c = *cp;
    const std::uint64_t bit = 1ull << (i & 0x3F);  // 8015AA00(0, 1, i)
    if ((e.hit & bit) || (c.f20c & 0x80080000u) != 0x80080000u || c.dead) continue;
    if (CurrentLevelId() != 0x72) {
      if (c.player == -1) {
        if (o->player == -1) continue;
      } else if (o->player != -1 && c.ai.x6ac != 1.0f) {  // DAT_801A191C
        continue;
      }
    }
    if (!(c.x1044 <= 0.0f) || 0.0f < c.x102c || (c.f28 & 0x10)) continue;  // DAT_801A1920
    if ((c.f208 & 4) && c.type != 0x2B) continue;
    if (!(c.box_min[0] <= hi[0] && lo[0] <= c.box_max[0] && c.box_min[1] <= hi[1] && lo[1] <= c.box_max[1] &&
          c.box_min[2] <= hi[2] && lo[2] <= c.box_max[2]))
      continue;
    if (!in_cylinder(c.box_r, c.box_h, r, c.mid, e.pos)) continue;  // 800CFEE8(+0x1EC, +0x1F0, r, r)
    e.hit |= bit;
    int res = -1;
    if (c.ai.x6ac == 1.0f) {
      CreatureShieldHit(o, c, std::uint8_t(c.ai.x7d6));  // 800D4810
    } else if (c.ai.state != 0x24) {                     // 800D5408
      res = CreatureTakeHit(o, c, 1);                    // 800D407C
      if (res == 2) CreatureRumble(o, 0.5f);             // 800ABFCC (DAT_801A1924)
    }
    CreatureRumbleSustain(o, 0.1f);  // 800AC020 (DAT_801A1928)
    if (trace())
      std::fprintf(stderr, "[blast] slam ring r %.2f hits creature %d (type 0x%X)%s, result %d\n", r, c.index, c.type,
                   c.ai.x6ac == 1.0f ? " (deka shield)" : "", res);
    return;
  }
  if (ForceWeaponHit(o, r, &e.pos, 1, lo, hi, 0, 2, nullptr, 0) != 0)  // 80125EA8 (-1 too, as the original's test)
    CreatureRumbleSustain(o, 0.1f);  // 800AC020
  // 800B6BBC on a stack bolt: owner, pos (+0x84), point (+0xE5) 1, active (+0xE3) 0, the rest stack garbage (here 0).
  Blast b;
  b.owner = o;
  for (int k = 0; k < 3; ++k) b.pos[k] = e.pos[k], b.lo[k] = lo[k], b.hi[k] = hi[k];
  b.point = 1;
  b.active = 0;
  b.radius = e.radius;
  Pts pts;  // (the original passes &pos: point 1 = pos + 12 bytes = radius, time, duration)
  for (int k = 0; k < 3; ++k) pts.p[0][k] = e.pos[k];
  pts.p[1][0] = e.radius, pts.p[1][1] = e.time, pts.p[1][2] = e.duration;
  hit_records(b, pts);
}

}  // namespace lsw
