// The creatures' look-at and joint turns (part 158). See head_turn.hpp.
#include "game/head_turn.hpp"

#include "game/character.hpp"
#include "game/creature.hpp"
#include "game/force.hpp"
#include "game/gc_lib.hpp"
#include "lsw/port.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace lsw {

namespace {

constexpr float kAngle = 10430.3779296875f;  // (801A95F8 / 801A9604 / 801A9610 / 801A961C: 0x10000 / 2 pi)

float info_f(const Creature& c, int off) { return bef32(c.chr->info()->raw + off); }
int info_b(const Creature& c, int off) { return std::int8_t(c.chr->info()->raw[off]); }

// LSW_TRACE_HEAD (not in the original): the look-at requests and the turns.
bool trace_head() {
  static const bool on = std::getenv("LSW_TRACE_HEAD") != nullptr;
  return on;
}

// 8000AFBC: 8000ABDC's angle of (x, z) as radians (x 9.58738e-05, 8018E710): -pi / 2 .. 3 pi / 2 (not wrapped).
float atan_rad(float x, float z) {
  return float(int(gc::fn_8000ABDC(double(x), double(z)))) * 9.58738019e-05f;
}

// The anim drawn (+0x45 blending: +0x48, else +0x4A).
int anim_now(const Creature& c) { return c.anim.blending ? c.anim.to : c.anim.cur; }

// The look-at point in the head locator's frame (info +0xDE; 8000C764 on AI +0x194 + i x 0x40), unless the anim
// drawn has the list flag 0x40 (no head turn). False when the look-at is resting, there is none, or no locator.
bool look_local(const Creature& c, float out[3]) {
  if (!c.look_key || !(c.look_rest <= c.look_time)) return false;
  const int loc = info_b(c, 0xDE);
  if (loc == -1) return false;
  const int idx = anim_now(c);
  if (0 <= idx && idx < kCharAnims && c.slot && c.slot->data[idx] && c.slot->anims[idx] &&
      (c.slot->anims[idx]->flags & 0x40))
    return false;
  if (loc < 0 || 16 <= loc) return false;  // (the port's locator table: 16)
  const float (*m)[4] = c.ai.loc[loc];
  const float d[3] = {c.look_at[0] - m[3][0], c.look_at[1] - m[3][1], c.look_at[2] - m[3][2]};
  for (int r = 0; r < 3; ++r) out[r] = m[r][0] * d[0] + m[r][1] * d[1] + m[r][2] * d[2];  // 8000C764
  return true;
}

float clampf(float v, float lim) {  // (both head turns: v at lim and above, -lim at -lim and below)
  if (!(v < lim)) return lim;
  if (v <= -lim) return -lim;
  return v;
}

// The look-at timer at the head turn's end: when it runs out (below 0, DAT_801A95F0) the look-at is cleared.
void look_tick(Creature& c, float dt) {
  if (!c.look_key) return;
  c.look_time -= dt;
  if (c.look_time < 0.0f) {
    if (trace_head()) std::fprintf(stderr, "[head] creature %p type 0x%X: look-at ended\n", static_cast<void*>(&c), c.type);
    c.look_rest = 0.0f;
    c.look_prio = 0;
    c.look_key = nullptr;
    c.look_time = 0.0f;
  }
}

std::int16_t angle16(float v) { return std::int16_t(int(v * kAngle)); }

// 800FB6B0: the head (info +0xC9) turned about x (yaw from atan(-x, -z) of the point in the head locator's frame,
// within info +0x70) and y (atan(-y, -z), within +0x74), eased at info +0x78 a second (to 1); back to 0 without a
// point ahead (z < 0). Flags 1 once either is past 0.1 degree (80409858), with 8 / 0x10 for each non-zero axis.
void head_turn(Creature& c, float dt) {
  if (2 < c.nturns) return;
  const int joint = info_b(c, 0xC9);
  if (joint == -1) return;
  NuJointTurn& t = c.turns[c.nturns];
  float tx = 0.0f, ty = 0.0f;
  float l[3];
  if (look_local(c, l) && l[2] < 0.0f) {
    tx = clampf(t.rot[0] - atan_rad(-l[0], -l[2]), info_f(c, 0x70));
    ty = clampf(t.rot[1] - atan_rad(-l[1], -l[2]), info_f(c, 0x74));
  }
  t.joint = std::uint8_t(joint);
  t.flags = 0;
  float k = dt * info_f(c, 0x78);
  if (1.0f < k) k = 1.0f;
  t.rot[0] = tx * k + t.rot[0] * (1.0f - k);
  t.max[0] = angle16(info_f(c, 0x70));
  t.min[0] = std::int16_t(-angle16(info_f(c, 0x70)));
  t.rot[1] = ty * k + t.rot[1] * (1.0f - k);
  t.max[1] = angle16(info_f(c, 0x74));
  t.min[1] = std::int16_t(-angle16(info_f(c, 0x74)));
  t.rot[2] = 0.0f;
  const float eps = 0.00174532935f;  // (80409858)
  if (eps < t.rot[0] || t.rot[0] < -eps || eps < t.rot[1] || t.rot[1] < -eps) {
    t.flags = 1;
    if (t.rot[0] != 0.0f) t.flags |= 8;
    if (t.rot[1] != 0.0f) t.flags |= 0x10;
  }
  look_tick(c, dt);
  ++c.nturns;
}

// 800FBB08 (char flag 0x100000): as 800FB6B0 about y (pitch: atan(-y, the x / z length), within +0x74) and z (yaw:
// atan(-x, -z), within +0x70); +0xF28 0x1000 set first and cleared while the yaw is inside its limits.
void head_turn_b(Creature& c, float dt) {
  if (2 < c.nturns) return;
  const int joint = info_b(c, 0xC9);
  if (joint == -1) return;
  c.f28 |= 0x1000u;
  NuJointTurn& t = c.turns[c.nturns];
  float ty = 0.0f, tz = 0.0f;
  float l[3];
  if (look_local(c, l) && l[2] < 0.0f) {
    ty = clampf(t.rot[1] - atan_rad(-l[1], std::sqrt(l[0] * l[0] + l[2] * l[2])), info_f(c, 0x74));
    const float lim = info_f(c, 0x70);
    const float v = t.rot[2] - -atan_rad(-l[0], -l[2]);
    if (!(v < lim)) {
      tz = lim;
    } else if (-lim < v) {
      c.f28 &= ~0x1000u;
      tz = v;
    } else {
      tz = -lim;
    }
  }
  t.joint = std::uint8_t(joint);
  t.flags = 0;
  float k = dt * info_f(c, 0x78);
  if (1.0f < k) k = 1.0f;
  t.rot[0] = 0.0f;
  t.rot[1] = ty * k + t.rot[1] * (1.0f - k);
  t.max[1] = angle16(info_f(c, 0x74));
  t.min[1] = std::int16_t(-angle16(info_f(c, 0x74)));
  t.rot[2] = tz * k + t.rot[2] * (1.0f - k);
  t.max[2] = angle16(info_f(c, 0x70));
  t.min[2] = std::int16_t(-angle16(info_f(c, 0x70)));
  const float eps = 0.00174532935f;  // (80409858)
  if (eps < t.rot[1] || t.rot[1] < -eps || eps < t.rot[2] || t.rot[2] < -eps) {
    t.flags = 1;
    if (t.rot[1] != 0.0f) t.flags |= 0x10;
    if (t.rot[2] != 0.0f) t.flags |= 0x20;
  }
  look_tick(c, dt);
  ++c.nturns;
}

// 800FBF98 / 800FC1BC: a joint's z turn between lo and hi: f = sqrt((z - lo) / (hi - lo)) moves toward 1 at 2 a
// second while anim 6 is drawn, else toward 0; z = hi f^2 + lo (1 - f^2). Flags 0x21 with the limits (larger as
// the max) unless z is 0 (800FBF98 then clears them; 800FC1BC keeps the last).
void joint_ease(Creature& c, int joint, float lo, float hi, bool clear_at_zero, float dt) {
  NuJointTurn& t = c.turns[c.nturns];
  float f = std::sqrt((t.rot[2] - lo) / (hi - lo));  // 8000ECA4
  if (anim_now(c) == 6) {
    f = dt * 2.0f + f;  // (8040985C / 8040986C)
    if (!(f <= 1.0f)) f = 1.0f;
  } else {
    f = f - dt * 2.0f;  // (80409860 / 80409870)
    if (!(0.0f <= f)) f = 0.0f;
  }
  const float keep = 1.0f - f * f;
  t.joint = std::uint8_t(joint);
  t.rot[2] = hi * f * f + lo * keep;
  if (t.rot[2] == 0.0f) {
    if (clear_at_zero) t.flags = 0;
  } else {
    t.flags = 0x21;
    t.max[2] = angle16(lo <= hi ? hi : lo);
    t.min[2] = angle16(lo <= hi ? lo : hi);
  }
  ++c.nturns;
}

}  // namespace

void CreatureLookAt(Creature& c, const void* key, const float point[3], float hold, float lo, float hi, int prio) {
  if (!key) {
    c.look_prio = 0;
    c.look_key = nullptr;
    c.look_rest = 0.0f;  // (DAT_801A9A00)
    c.look_time = 0.0f;
    return;
  }
  if (!c.look_key || (key != c.look_key && c.look_prio <= prio)) {
    const float f = float(int(GameRand())) * 1.52590219e-05f;  // (801A99F8: 1 / 65535)
    c.look_key = key;
    c.look_prio = std::int8_t(prio);
    const float r = hi * f + float(lo * (1.0f - f));
    c.look_rest = r;
    c.look_time = hold + r;
    if (trace_head())
      std::fprintf(stderr, "[head] creature %p type 0x%X: look at (%.2f %.2f %.2f) prio %d for %.2f s, rest %.2f s\n",
                   static_cast<void*>(&c), c.type, point[0], point[1], point[2], prio, hold, r);
  }
  for (int k = 0; k < 3; ++k) c.look_at[k] = point[k];
}

void CreatureHeadTurn(Creature& c, float dt) {
  c.nturns = 0;
  if (!(c.chr->flags() & 0x100000u)) head_turn(c, dt);  // 800FB6B0
  else head_turn_b(c, dt);                               // 800FBB08
}

void CreatureJointTurns(Creature& c, float dt) {
  c.nturns = 0;
  if (!(c.chr->flags() & 0x100000u)) head_turn(c, dt);  // 800FB6B0
  else head_turn_b(c, dt);                               // 800FBB08
  if (c.nturns <= 2 && info_b(c, 0xCA) != -1)            // 800FBF98
    joint_ease(c, info_b(c, 0xCA), info_f(c, 0x80), info_f(c, 0x7C), true, dt);
  if (c.nturns <= 2 && info_b(c, 0xCB) != -1)            // 800FC1BC (8040986x: 0 .. -1.8326)
    joint_ease(c, info_b(c, 0xCB), 0.0f, -1.83259583f, false, dt);
  if (trace_head() && c.nturns) {
    static int n[0x100] = {};  // (per type, every 60th frame)
    if (n[c.type & 0xFF]++ % 60 == 0)
      for (int i = 0; i < c.nturns; ++i) {
        const NuJointTurn& t = c.turns[i];
        std::fprintf(stderr, "[head] creature %p type 0x%X: turn %d joint %d flags 0x%02X rot (%.3f %.3f %.3f)\n",
                     static_cast<void*>(&c), c.type, i, t.joint, t.flags, t.rot[0], t.rot[1], t.rot[2]);
      }
  }
}

}  // namespace lsw
