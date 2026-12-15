// lego: the game camera (port). See camera.hpp.
#include "game/camera.hpp"
#include "game/minicut.hpp"
#include "nu2/gcutscn.hpp"

#include "game/character.hpp"
#include "game/creature.hpp"
#include "game/aisys.hpp"
#include "game/force.hpp"
#include "game/gc_lib.hpp"
#include "game/gcmem.hpp"
#include "game/hub_doors.hpp"
#include "game/gamemenu.hpp"
#include "game/level.hpp"
#include "game/level_cbs.hpp"
#include "game/level_doors.hpp"
#include "game/parts.hpp"
#include "game/letterbox.hpp"
#include "game/shop.hpp"
#include "game/socksys.hpp"
#include "game/terrain.hpp"
#include "nu2/numath.hpp"
#include "lsw/port.hpp"
#include "nu2/ngc_light.hpp"
#include "nu2/ngc_mtl.hpp"
#include "nu2/nudlist.hpp"
#include "nu2/nugscn.hpp"
#include "nu2/nuspecial.hpp"

#include <dolphin/gx.h>
#include <dolphin/mtx.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include "platform/pc_gfx.hpp"

namespace lsw {

namespace {

NuCamera g_cam;  // DAT_8040AF5C -> nucamera_80023CD0's record
float g_far_cut = 0.1f;  // DAT_80407C5C (its initial value; 800AD4C4 sets it from the entry +0x7C)
std::uint16_t g_cam_yaw = 0;  // 803E0118 +0x160

constexpr float kPi = 3.14159265358979f;
// The game's angles are 16-bit (0x10000 = a full turn); 8000B080 / 8000B144 are its sine / cosine.
float sin16(std::uint32_t a) { return NuSin(a); }
float cos16(std::uint32_t a) { return NuCos(a); }
// 8000ABDC: atan2(x, z) as a 16-bit angle (table 801B0AC8; here computed).
std::uint32_t atan16(float x, float z) {
  if (x == 0.0f) return z < 0.0f ? 0x8000 : 0;
  if (z == 0.0f) return x < 0.0f ? 0xC000 : 0x4000;
  const float a = std::atan2(x, z) * (65536.0f / (2.0f * kPi));
  return std::uint32_t(std::int32_t(std::lround(a))) & 0xFFFF;
}

// 8000DE60: a rotation about z (the camera record's matrix set from scratch); 8000E250 / 8000E3C0: the
// matrix times a rotation about x / y (columns 1,2 / 2,0); 8000DEF0: the translation row moved by v.
void rot_z(float m[4][4], std::uint32_t a) {
  const float c = cos16(a), s = sin16(a);
  const float r[4][4] = {{c, s, 0, 0}, {-s, c, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
  std::copy(&r[0][0], &r[0][0] + 16, &m[0][0]);
}
void mul_rot_x(float m[4][4], std::uint32_t a) {
  const float c = cos16(a), s = sin16(a);
  for (int r = 0; r < 4; ++r) {
    const float y = m[r][1], z = m[r][2];
    m[r][2] = y * s + z * c;
    m[r][1] = y * c - z * s;
  }
}
void mul_rot_y(float m[4][4], std::uint32_t a) {
  const float c = cos16(a), s = sin16(a);
  for (int r = 0; r < 4; ++r) {
    const float x = m[r][0], z = m[r][2];
    m[r][2] = z * c - x * s;
    m[r][0] = x * c + z * s;
  }
}

}  // namespace

void GameCameraLookAt(const float eye[3], const float at[3]) {
  const float dx = at[0] - eye[0], dy = at[1] - eye[1], dz = at[2] - eye[2];
  const std::uint32_t pitch = (0u - atan16(dy, std::sqrt(dx * dx + dz * dz))) & 0xFFFF;
  const std::uint32_t yaw = atan16(dx, dz);
  rot_z(g_cam.mtx, 0);         // 8000DE60(+0x164 roll)
  mul_rot_x(g_cam.mtx, pitch); // 8000E250(+0x15C)
  mul_rot_y(g_cam.mtx, yaw);   // 8000E3C0(+0x160)
  g_cam_yaw = std::uint16_t(yaw);
  for (int k = 0; k < 3; ++k) g_cam.mtx[3][k] += eye[k];  // 8000DEF0(+0xDC position)
}

void GameCameraSetMatrix(const float m[4][4]) {
  for (int r = 0; r < 4; ++r)
    for (int k = 0; k < 4; ++k) g_cam.mtx[r][k] = m[r][k];
}

void GameCameraSetLens(float fov, float near_z, float far_z) {
  g_cam.fov = fov;
  g_cam.near_z = near_z;
  g_cam.far_z = far_z;
}

const NuCamera& GameCamera() { return g_cam; }

namespace {
// DAT_8040A644: the pod races' (area 3) camera distance behind the pods, eased toward 3..2 by the speed sum;
// 2 (DAT_804090B4) at a camera reset and a cut's end.
float g_pod_cam_dist = 2.0f;
}  // namespace

namespace {
float g_planes[6][6] = {};  // 803E82F8 .. 803E8384 (centre, normal)
}  // namespace

const float* CameraViewPlane(int i) { return g_planes[i]; }
std::uint16_t GameCameraYaw() { return g_cam_yaw; }

// ---- The camera record 803E0118 (in console memory: socksys reads and writes its +0x80 sock record and
// its +0xDC position). Fields (offsets): +0x00 matrix, +0x40 its copy, +0x80 the camera's sock record (0x38),
// +0xDC position, +0xE8 blend-from eye, +0xF4 eye, +0x100 target, +0x130 shake timer, +0x138 / +0x13C blend
// time / length, +0x140 blend delay, +0x144..+0x150 shake state, +0x154 / +0x158 position / angle ease
// speeds, +0x15C / +0x160 / +0x164 pitch / yaw / roll (words; the angle in the low half), +0x168 / +0x16C /
// +0x170 blend-from angles (shorts) with +0x16A / +0x16E / +0x172 the angles aimed at, +0x174 mode,
// +0x175 last frame's mode, +0x178 the blend-from mode.
namespace {

constexpr std::uint32_t kRec = 0x803E0118u;
float rf(int o) { return gc::load<float>(kRec + o); }
void wf(int o, float v) { gc::store<float>(kRec + o, v); }
std::uint16_t rh(int o) { return gc::load<std::uint16_t>(kRec + o); }
void wh(int o, std::uint32_t v) { gc::store<std::uint16_t>(kRec + o, static_cast<std::uint16_t>(v)); }
std::int8_t rb(int o) { return gc::load<std::int8_t>(kRec + o); }
void wb(int o, int v) { gc::store<std::uint8_t>(kRec + o, static_cast<std::uint8_t>(v)); }
std::uint32_t rw(int o) { return gc::load<std::uint32_t>(kRec + o); }
void ww(int o, std::uint32_t v) { gc::store<std::uint32_t>(kRec + o, v); }

// 8000E318 / 8000E498 / 8000E608 on the record's +0x40 matrix: turned about its own x (rows 1 / 2), y (rows 0 / 2)
// or z (rows 0 / 1) by a 16-bit angle; the frame's camera (DAT_8040AF5C, g_cam) is its copy.
void turn_rec(int axis, int angle) {
  const double c = NuCos(std::uint32_t(angle)), s = NuSin(std::uint32_t(angle));
  const int a = axis == 0 ? 1 : 0, b = axis == 2 ? 1 : 2;  // the two rows turned
  float ra[3], rb3[3];
  for (int k = 0; k < 3; ++k) ra[k] = rf(0x40 + a * 16 + k * 4), rb3[k] = rf(0x40 + b * 16 + k * 4);
  for (int k = 0; k < 3; ++k) {
    float na, nb;
    if (axis == 1) {  // 8000E498: row 2 = s row 0 + c row 2, row 0 = c row 0 - s row 2
      nb = float(s * ra[k] + double(float(c * rb3[k])));
      na = float(c * ra[k] - double(float(s * rb3[k])));
    } else {          // 8000E318 / 8000E608: row a = c row a + s row b, row b = c row b - s row a
      na = float(c * ra[k] + double(float(s * rb3[k])));
      nb = float(c * rb3[k] - double(float(s * ra[k])));
    }
    wf(0x40 + a * 16 + k * 4, na), wf(0x40 + b * 16 + k * 4, nb);
  }
}

// DAT_8040908C: the ease factor (1.0 in data; only ever raised, clamped to 1).
float g_ease = 1.0f;
// 800D197C's player-camera inputs (console scratch): positions, looks (2 x 3 floats), 8009AFE0's block.
std::uint32_t g_in = 0;

// 800CFF58: b - a wrapped into -0x8000..0x8000.
int angle_diff(int a, int b) {
  int d = b - a;
  if (0x8000 < d) return d - 0x10000;
  if (-0x8001 < d) return d;
  return d + 0x10000;
}
// 800CFF84: cur turned toward target by min(1 (801A4F9C), rate x dt) of the wrapped difference.
std::uint32_t turn_toward(float rate, std::uint32_t cur, int target, float dt) {
  float f = rate * dt;
  if (1.0f < f) f = 1.0f;
  int d = target - static_cast<int>(cur);
  if (0x8000 < d) d -= 0x10000;
  else if (d < -0x8000) d += 0x10000;
  return static_cast<std::uint32_t>(static_cast<int>(float(d) * f + float(static_cast<int>(cur)))) & 0xFFFF;
}
// 8000B068: a - b as a signed 16-bit angle.
int angle_sub(std::uint32_t a, std::uint32_t b) {
  const std::uint32_t d = (a - b) & 0xFFFF;
  return d < 0x8000 ? static_cast<int>(d) : static_cast<int>(d) - 0x10000;
}

// 800ACAF8(c, out, from): the point the camera follows. h = (+0x1014 + +0x1018) x scale x 0.5 (entry +0x30 / +0x34,
// 800ABC50; DAT_8019FF84). Dead (+0x28F) or AI +0x7D5 set, with level flag 0x20 clear: +0x6C (dead) or +0x1D0 (not)
// + (0, h, 0). Else the feet (+0x6C) + (0, h, 0), pulled toward a held thing in AI states 0x1F (the creature held,
// +0x678 +0x90), 9 (the Force record used, +0x620 +0x78) and 0x21 (the Force part, +0x64C, alive: +0x128 < 0, its
// +0x30): p + (q - p) x d(from, p) / (d(from, p) + d(from, q)) (8000CCA4). from = the camera's position (+0xDC), or
// mode 5's eye (803E83FC).
// 8000CCA4: |a - b| = 8000ECA4(8000EE58(a - b)); 8000EE58 is paired-single: (z z + x x) fused, + y y.
float vec_dist(const float a[3], const float b[3]) {
  const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
  return float(gc::fn_8000ECA4(double(std::fmaf(z, z, x * x) + y * y)));
}
void follow_point(const Creature& c, float out[3], const float from[3]) {
  const CreatureAI& ai = c.ai;
  const float h = (bef32(c.chr->raw + 0x30) + bef32(c.chr->raw + 0x34)) * bef32(c.chr->raw + 0x38) * 0.5f;
  const LevelWorld* w = CurrentWorld();
  const bool flag20 = w && (w->flags & 0x20u);
  if (!flag20 && (c.dead != 0 || ai.x7d5 != 0)) {
    const float* p = c.dead == 0 ? c.x1d0 : c.pos;
    out[0] = p[0];
    out[1] = p[1];
    out[2] = p[2];
    out[1] = out[1] + h;
    return;
  }
  out[0] = c.pos[0];
  out[1] = c.pos[1] + h;
  out[2] = c.pos[2];
  const float* q = nullptr;
  if (ai.state == 0x1F) {
    if (ai.x678) q = ai.x678->mid;
  } else if (ai.state == 9) {
    const auto& objs = ForceObjects();
    if (0 <= ai.force_target && ai.force_target < int(objs.size())) q = objs[std::size_t(ai.force_target)].cur;
  } else if (ai.state == 0x21) {
    if (ai.x64c && (ai.x64c->state & 0x80000000u)) q = ai.x64c->m[3];
  }
  if (!q) return;
  const float d0 = vec_dist(from, out), d1 = vec_dist(from, q);
  const float f = d0 / (d0 + d1);
  static const bool trace = std::getenv("LSW_TRACE_FOLLOW_POINT") != nullptr;  // (not in the original)
  if (trace)
    std::fprintf(stderr, "[follow point] state 0x%X: (%.2f %.2f %.2f) toward (%.2f %.2f %.2f) by %.3f\n", ai.state,
                 out[0], out[1], out[2], q[0], q[1], q[2], f);
  for (int k = 0; k < 3; ++k) out[k] = std::fmaf(q[k] - out[k], f, out[k]);
}

// 800B594C (each frame, at the end of the game update, whatever the camera mode: a minicut too): far = entry +0x4C
// within 10..20000, near = entry +0x48 within 0.001..1, into the camera record; the next frame's 80023D5C applies them.
void entry_planes(const LevelWorld& w) {
  const LevelEntry& e = *w.entry;
  const float far_e = bef32(e.raw + 0x4C), near_e = bef32(e.raw + 0x48);
  g_cam.far_z = (far_e < 10.0f) ? 10.0f : (far_e > 20000.0f ? 20000.0f : far_e);
  g_cam.near_z = (near_e < 0.001f) ? 0.001f : (near_e > 1.0f ? 1.0f : near_e);
}

// The blend-from state taken from the record as it stands (the eye, the angles aimed at, the mode).
void blend_from(float length) {
  wf(0xE8, rf(0xF4)), wf(0xEC, rf(0xF8)), wf(0xF0, rf(0xFC));
  wh(0x168, rh(0x16A)), wh(0x16C, rh(0x16E)), wh(0x170, rh(0x172));
  wb(0x178, rb(0x175));
  wf(0x138, 0.0f);
  wf(0x13C, length);
  wf(0x140, 0.0f);
}

}  // namespace

void GameCameraBlend(float length, float delay) {  // 800B00B8(length, delay, 803E0118)
  if (length <= 0.0f || !gc::MemoryReady()) return;
  blend_from(length);
  wf(0x140, delay);
}

// The free camera record at 801D5744 (debug menu entry 0x12 in 800B14B8; mode 8 in 800AD4C4, not ported).
namespace {
struct FreeCam {
  int mode = 0;                // +0x00 (801D5744): 0 off, 1 / 2 the two free-camera kinds
  float pos[3] = {};           // +0x04 (801D5748): player 1's +0x90 when switched on
  const void* pad = nullptr;   // +0x24 (801D5768): the pad record driving it (803D9A58 / 803D9AB4), null off
} g_free_cam;
}  // namespace

// 800AFEEC: does nothing without a player 1 (DAT_80409004). Mode 0 clears the pad; else the pad is set and the
// position taken from player 1's +0x90 / +0x94 / +0x98.
void FreeCameraSet(int mode, const void* pad) {
  const AiSys* s = AISys();
  const Creature* p1 = s ? s->p1 : nullptr;
  if (!p1) return;
  g_free_cam.mode = mode;
  if (mode != 0) {
    g_free_cam.pad = pad;
    for (int i = 0; i < 3; ++i) g_free_cam.pos[i] = p1->mid[i];
    return;
  }
  g_free_cam.pad = nullptr;
}

int FreeCameraMode() { return g_free_cam.mode; }  // 800AFF3C

namespace {
int g_map_intro = 0;          // DAT_80409118
float g_map_intro_time = 0.0f;  // DAT_8040911C

// 800CF3D8(t, spline, out, 0, 0, 0): t clamped to 0..1 (801A4F70 / 74), times (count - 1) as 16.16 fixed point
// (single-precision multiply, truncated); out = point i, moved toward point i + 1 by the fraction (low 16 bits x
// 1/65536, 801A4F80) when there is one. (Its angle outputs and the globals DAT_8040B0F0 / F4 / F8, the index, next and
// fraction, have no reader here.)
void spline_at(float t, const NuSpline* sp, float out[3]) {
  if (!sp) return;
  if (1.0f < t || t < 0.0f) t = 1.0f < t ? 1.0f : 0.0f;
  const std::uint32_t f = std::uint32_t(int(t * float(double(std::uint32_t(sp->count - 1) << 16))));
  const int i = int(f >> 16);
  sp->point(i, out);
  const int j = i + 1;
  if (j < sp->count && (f & 0xFFFF) != 0) {
    const float u = float(double(f & 0xFFFF)) * 1.52587890625e-05f;
    float p[3];
    sp->point(j, p);
    for (int k = 0; k < 3; ++k) out[k] = (p[k] - out[k]) * u + out[k];
  }
}
// 800CF238's yaw (its param_5) of a console spline's point i: atan2(dx, dz) (8000ABDC) of (point i - point i - 1) +
// (point i + 1 - point i), each part only when that point exists (no wrap: 800CF3D8's param_6 0), from 0 (DAT_801A4F6C).
void rot_y(float out[3], const float v[3], std::uint32_t a) {  // 8000C8BC
  const float sn = NuSin(a), cs = NuCos(a), x = v[0];
  out[0] = x * cs + v[2] * sn;
  out[1] = v[1];
  out[2] = v[2] * cs - x * sn;
}

std::uint16_t spline_yaw_gc(std::uint32_t sp, int i) {
  const int count = gc::load<std::int16_t>(sp), stride = gc::load<std::int16_t>(sp + 2);
  const std::uint32_t pts = gc::load<std::uint32_t>(sp + 8);
  const auto p = [&](int j, int k) { return gc::load<float>(pts + std::uint32_t(j * stride + k * 4)); };
  float dx = 0.0f, dz = 0.0f;
  if (0 <= i - 1) dx = 0.0f + (p(i, 0) - p(i - 1, 0)), dz = 0.0f + (p(i, 2) - p(i - 1, 2));
  if (i + 1 < count) dz = dz + (p(i + 1, 2) - p(i, 2)), dx = dx + (p(i + 1, 0) - p(i, 0));
  return std::uint16_t(gc::fn_8000ABDC(dx, dz));
}

// 800CF3D8(t, sp, out, yaw, 0, 0) on a console spline (+0 the count, +2 the point stride (shorts), +8 the points), as
// spline_at; yaw (optional, 0 first) = point i's (800CF238), moved toward point i + 1's by the fraction (the difference
// wrapped to -0x8000..0x8000, x fraction as an int, added as a short).
void spline_at_gc(float t, std::uint32_t sp, float out[3], std::uint16_t* yaw) {
  if (yaw) *yaw = 0;
  if (!sp) return;
  if (1.0f < t || t < 0.0f) t = 1.0f < t ? 1.0f : 0.0f;
  const int count = gc::load<std::int16_t>(sp), stride = gc::load<std::int16_t>(sp + 2);
  const std::uint32_t pts = gc::load<std::uint32_t>(sp + 8);
  const auto p = [&](int j, int k) { return gc::load<float>(pts + std::uint32_t(j * stride + k * 4)); };
  const std::uint32_t f = std::uint32_t(int(t * float(double(std::uint32_t(count - 1) << 16))));
  const int i = int(f >> 16);
  for (int k = 0; k < 3; ++k) out[k] = p(i, k);
  if (yaw) *yaw = spline_yaw_gc(sp, i);
  const int j = i + 1;
  if (j < count && (f & 0xFFFF) != 0) {
    const float u = float(double(f & 0xFFFF)) * 1.52587890625e-05f;
    for (int k = 0; k < 3; ++k) out[k] = (p(j, k) - p(i, k)) * u + out[k];
    if (yaw) {
      int d = int(spline_yaw_gc(sp, j)) - int(*yaw);
      if (0x8000 < d) d -= 0x10000;
      else if (d < -0x8000) d += 0x10000;
      *yaw = std::uint16_t(*yaw + std::int16_t(int(u * float(d))));
    }
  }
}

float g_rail_dir[3] = {};  // 803E8388
}  // namespace

const float* CameraRailDir() { return g_rail_dir; }

bool MapIntroActive() { return g_map_intro != 0; }
float MapIntroTime() { return g_map_intro_time; }
void MapIntroStart() {  // 800B0DB8's New Game: DAT_80409118 = 1, DAT_8040911C = 0 (DAT_801A015C)
  g_map_intro = 1;
  g_map_intro_time = 0.0f;
}

// 800AD4C4's mode 1 in area 3 (the pod races), after the socks (8009AFE0): the distance (DAT_8040A644) moves by
// 1/60 (DAT_80408E9C) a frame toward 3 (DAT_804090B8) at a speed sum (DAT_8040AFE8) up to 0.333 (DAT_80409890),
// 2 (DAT_804090B4) from 1, in between linearly. The eye = the average over the counted players of their centre
// (+0x90) less that distance along their facing (+0x1066: sin, cos), 1 (DAT_804090A8) higher; not under the floor
// there (8005A470(0, 5, eye, -1); the flagged floor DAT_8040AE64 instead when it is below it) + 1. The target's
// height = the eye's - 1 x 0.5; both ease speeds (local_CC / local_C8) 10 (DAT_8019FFCC).
void pod_camera(const Creature* const* pods, int count, float eye[3], float at[3], float& pos_seek, float& ang_seek) {
  const float s = CreatureSpeedSum();
  float want = 3.0f;
  if (0.333f < s) want = s < 1.0f ? (2.0f - 3.0f) * ((s - 0.333f) / (1.0f - 0.333f)) + 3.0f : 2.0f;
  const float step = 1.0f / 60.0f;
  if (want < g_pod_cam_dist) {
    g_pod_cam_dist -= step;
    if (g_pod_cam_dist < want) g_pod_cam_dist = want;
  } else if (g_pod_cam_dist < want) {
    g_pod_cam_dist += step;
    if (want < g_pod_cam_dist) g_pod_cam_dist = want;
  }
  float e[3] = {0.0f, 0.0f, 0.0f};
  for (int i = 0; i < count; ++i) {
    const Creature& c = *pods[i];
    e[0] += c.mid[0] - sin16(c.yaw) * g_pod_cam_dist;
    e[1] += c.mid[1] + 1.0f;
    e[2] += c.mid[2] - cos16(c.yaw) * g_pod_cam_dist;
  }
  if (1 < count)
    for (float& v : e) v *= 1.0f / float(count);  // 8000CA1C
  eye[0] = e[0], eye[1] = e[1], eye[2] = e[2];
  pos_seek = ang_seek = 10.0f;
  float f = TerrainFloor(eye);
  if (f != 2000000.0f) {
    const float g = TerrainFlaggedFloor();
    if (g != 2000000.0f && f < g) f = g;
    if (eye[1] < f + 1.0f) eye[1] = f + 1.0f;
  }
  at[1] = eye[1] - 1.0f * 0.5f;
}

void GameCameraReset(const LevelWorld& w) {  // 800AFF58(803E0118)
  if (!gc::MemoryReady()) return;
  wb(0x174, 0xFF), wb(0x81, 0xFF), wb(0x175, 0xFF);
  wf(0x138, 0.0f), wf(0x150, 1.0f), wf(0x130, 0.0f), wf(0x144, 0.0f), wf(0x148, 0.0f), wf(0x14C, 0.0f);
  wf(0x13C, 0.0f);
  wh(0x82, 0xFFFF);
  // (DAT_8040AFA8 = 0, DAT_8040B0AC = 1, DAT_8040B06C = 0: not kept here.)
  g_pod_cam_dist = 2.0f;  // DAT_8040A644 = DAT_804090B4
  wf(0x154, bef32(w.entry->raw + 0x74));
  wf(0x158, bef32(w.entry->raw + 0x78));
}

namespace {
int g_cut = 0;  // DAT_8040AFA8
void set_cut(int v) {
  g_cut = v;
  if (gc::MemoryReady()) gc::store<std::int32_t>(0x8040AFA8u, v);  // (read there by obstacles.cpp)
}
}  // namespace

namespace {

bool trace_shake() {  // (not in the original)
  static const bool t = std::getenv("LSW_TRACE_SHAKE") != nullptr;
  return t;
}

// 800AD4C4 after the matrix: the jolt 800AFFD8 started. +0x130 counts down by dt from +0x134 (d); while above 0 the
// +0x40 matrix turns by 546 d (DAT_801A0008) x sin(n x 0x10000 x (d - t) / d) x t / d, n = int(d / 0.333) + 1
// (DAT_801A000C) whole cycles over the jolt, negated with +0x176; about x (+0x177 0), y (1) or z (else).
void shake_jolt(float dt) {
  if (!(0.0f < rf(0x130))) return;  // DAT_8019FFA8
  const float t = rf(0x130) - dt;
  wf(0x130, t);
  if (!(0.0f < t)) return;
  const float d = rf(0x134);
  const float amp = d * 546.0f;
  const int cycles = ((int(d / 0.333f) + 1) * 0x1680000) / 0x168;
  const int ang = int(float(double(cycles)) * ((d - t) / d));
  float f = float(double(amp) * NuSin(std::uint32_t(ang))) * (t / d);
  if (rb(0x176) != 0) f = -f;
  const int a = int(f) & 0xFFFF;
  turn_rec(rb(0x177) == 0 ? 0 : rb(0x177) == 1 ? 1 : 2, a);
  if (trace_shake())
    std::fprintf(stderr, "[shake] jolt t %.3f / %.3f axis %d angle %d\n", t, d, rb(0x177), int(std::int16_t(a)));
}

// 800AC8C8(s, record): the noise shake. +0x14C (a timed shake's clock, run down by dt) above 0 replaces s with +0x148,
// else s is at least 0; +0x144 eases to it at 2 / s. The point +0x118 heads for +0x124; within 0.025 (DAT_804090C4)
// +0x124 is a new random point: (0, 0.1 x rand / 65535, 0) turned about z by a random angle (800B9ED4, 8000C934), x
// x 4/3 (DAT_8019FF7C). +0x118 moves toward it at 10 / s, +0x10C toward +0x118 at 2 / s (DAT_804090C8 / CC, x +0x150
// in a timed shake; 8010388C, at most 1 a step); the matrix turns about x by 910 x +0x144 x (+0x10C.y x +0x144) / 0.1
// and about y by the same with .x (DAT_8019FF80, DAT_804090C0).
void shake_noise(float s, float dt) {
  if (0.0f < rf(0x14C)) wf(0x14C, rf(0x14C) - dt);
  if (rf(0x14C) <= 0.0f) {
    if (s <= 0.0f) s = 0.0f;
  } else {
    s = rf(0x148);
  }
  float v = rf(0x144);
  if (v <= s) {
    if (v < s) {
      v += dt + dt;
      wf(0x144, v);
      if (s < v) wf(0x144, s);
    }
  } else {
    v -= dt + dt;
    wf(0x144, v);
    if (v < s) wf(0x144, s);
  }
  float a[3] = {rf(0x118), rf(0x11C), rf(0x120)}, b[3] = {rf(0x124), rf(0x128), rf(0x12C)};
  const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
  if (dx * dx + dy * dy + dz * dz < 0.025f * 0.025f) {
    const std::uint32_t r1 = GameRand();
    b[0] = 0.0f, b[2] = 0.0f;
    b[1] = 0.1f * float(double(int(r1))) * 1.5259022e-05f;
    const std::uint32_t r2 = GameRand();
    const float c = NuCos(r2), sn = NuSin(r2);  // 8000C934 (about z)
    const float x = b[0] * c - b[1] * sn, y = b[0] * sn + b[1] * c;
    b[0] = x * 1.3333334f, b[1] = y;
    wf(0x124, b[0]), wf(0x128, b[1]), wf(0x12C, b[2]);
  }
  const bool timed = 0.0f < rf(0x14C);
  float k = (timed ? 10.0f * rf(0x150) : 10.0f) * dt;
  if (1.0f < k) k = 1.0f;  // DAT_801A9A0C
  for (int i = 0; i < 3; ++i) a[i] = (b[i] - a[i]) * k + a[i];
  wf(0x118, a[0]), wf(0x11C, a[1]), wf(0x120, a[2]);
  k = (timed ? 2.0f * rf(0x150) : 2.0f) * dt;
  if (1.0f < k) k = 1.0f;
  float p[3] = {rf(0x10C), rf(0x110), rf(0x114)};
  for (int i = 0; i < 3; ++i) p[i] = (a[i] - p[i]) * k + p[i];
  wf(0x10C, p[0]), wf(0x110, p[1]), wf(0x114, p[2]);
  const float amt = rf(0x144);
  const float lx = p[0] * amt, ly = p[1] * amt;
  turn_rec(0, int(amt * 910.0f * (ly / 0.1f)));
  turn_rec(1, int(amt * 910.0f * (lx / 0.1f)));
  if (trace_shake() && 0.0f < amt) std::fprintf(stderr, "[shake] noise %.3f (to %.3f) p (%.4f %.4f)\n", amt, s, p[0], p[1]);
}

}  // namespace

// 800AFFD8(a, 803E0118, axis, at): a jolt of |a| seconds unless one at least as long is running (+0x130). With a
// point, scaled by (10 - d) / 10 for its distance d from the camera's position (+0xDC; DAT_801A0054), none from 10 on.
// +0x176 = 1 for a < 0 (DAT_801A0058); +0x177 = axis in every case.
void GameCameraShake(float a, int axis, const float* at) {
  if (!gc::MemoryReady()) return;
  const float m = std::fabs(a);  // 8000ED40
  if (m <= rf(0x130)) return;
  if (!at) {
    wf(0x130, m), wf(0x134, m);
    wb(0x176, 0.0f <= a ? 0 : 1);
  } else {
    const float dx = rf(0xDC) - at[0], dy = rf(0xE0) - at[1], dz = rf(0xE4) - at[2];
    const float d = std::sqrt(dx * dx + dy * dy + dz * dz);  // 8000CCA4
    if (d < 10.0f) {
      const float f = float(double(m) * double(float((10.0f - d) / 10.0f)));
      wf(0x130, f), wf(0x134, f);
      wb(0x176, 0.0f <= a ? 0 : 1);
    }
  }
  wb(0x177, axis);
  if (trace_shake()) std::fprintf(stderr, "[shake] start %.2f axis %d%s\n", a, axis, at ? " (at a point)" : "");
}

void GameCameraShakeTimed(float amount, float time, float speed) {  // 800B02E0
  if (!gc::MemoryReady()) return;
  wf(0x150, speed), wf(0x148, amount), wf(0x14C, time);
  if (trace_shake()) std::fprintf(stderr, "[shake] timed %.2f for %.2f s, speed %.2f\n", amount, time, speed);
}

int GameCameraCut() { return g_cut; }

namespace {
// The scripted camera (800B01C4).
struct ScriptCam {
  bool on = false;            // DAT_8040B06C != 0
  float clock = 0.0f;         // DAT_8040B070
  float end = 0.0f;           // DAT_8040B074
  float blend_out = 0.0f;     // DAT_8040B078
  float start = 0.0f;         // DAT_8040B07C
  float blend_in = 0.0f;      // DAT_8040B088
  int borders = 0;            // DAT_8040B08C
  float eye[3] = {};          // 803E83E4
  float at[3] = {};           // 803E83F0
  const float* follow = nullptr;  // DAT_80409088
  const NuSpline* spline = nullptr;  // DAT_8040B06C = a spline record (800B0120), else 803E8414
  const NuSpecial* follow_sp = nullptr;  // DAT_80409088 = 80013380(part) (80106128)
} g_script;
bool trace_cut() {  // (not in the original)
  static const bool t = std::getenv("LSW_TRACE_CAMERACUT") != nullptr;
  return t;
}
}  // namespace

void GameCameraScripted(float start, float end, float blend_in, float blend_out, const float* campos,
                        const float* tgt, const float* follow, int borders) {  // 800B01C4
  g_script.spline = nullptr, g_script.follow_sp = nullptr;
  if (campos) for (int k = 0; k < 3; ++k) g_script.eye[k] = campos[k];
  if (tgt) for (int k = 0; k < 3; ++k) g_script.at[k] = tgt[k];
  g_script.on = true;
  g_script.end = end, g_script.blend_out = blend_out, g_script.start = start;
  g_script.follow = nullptr;
  g_script.clock = 0.0f;  // (DAT_801A0068)
  g_script.blend_in = blend_in, g_script.borders = borders;
  if (borders != 0 && start == 0.0f && blend_in <= 0.0f) LetterboxSet(1.0f);  // DAT_8040993C = DAT_801A006C
  if (start <= 0.0f && blend_in <= 0.0f && gc::MemoryReady()) {
    wb(0x174, 0xFF);
    wf(0x138, rf(0x13C));
  }
  if (tgt && follow) g_script.follow = follow;
  if (trace_cut())
    std::fprintf(stderr, "[cameracut] start %g end %g blend in %g out %g eye (%.2f %.2f %.2f) at (%.2f %.2f %.2f)%s%s\n",
                 start, end, blend_in, blend_out, g_script.eye[0], g_script.eye[1], g_script.eye[2], g_script.at[0],
                 g_script.at[1], g_script.at[2], g_script.follow ? " follow" : "", borders ? " borders" : "");
}
void GameCameraSpline(float start, float end, float blend_in, float blend_out, const NuSpline* spline,
                      int borders) {  // 800B0120
  if (!spline) return;
  g_script.on = true;
  g_script.spline = spline, g_script.follow_sp = nullptr;
  g_script.end = end, g_script.blend_out = blend_out, g_script.start = start;
  g_script.follow = nullptr;
  g_script.clock = 0.0f;  // (DAT_801A0060)
  g_script.blend_in = blend_in, g_script.borders = borders;
  if (borders != 0 && start == 0.0f && blend_in <= 0.0f) LetterboxSet(1.0f);  // DAT_8040993C = DAT_801A0064
  if (start <= 0.0f && blend_in <= 0.0f && gc::MemoryReady()) {
    wb(0x174, 0xFF);
    wf(0x138, rf(0x13C));
  }
  if (trace_cut()) {
    float e[3] = {}, a[3] = {};
    if (spline->count > 0) spline->point(0, e);
    if (spline->count > 1) spline->point(1, a);
    std::fprintf(stderr, "[cameracut] spline %s: start %g end %g blend in %g out %g eye (%.2f %.2f %.2f) at (%.2f %.2f %.2f)%s\n",
                 spline->name ? spline->name : "?", start, end, blend_in, blend_out, e[0], e[1], e[2], a[0], a[1], a[2],
                 borders ? " borders" : "");
  }
}
void GameCameraScriptedSpecial(float start, float end, float blend_in, float blend_out, const NuSpline* spline,
                               const NuSpecial* part, int borders) {  // 80106128 -> 800B01C4
  float e[3] = {}, a[3] = {};
  if (spline && spline->count > 0) spline->point(0, e);  // (campos = the spline's +8: point 0)
  if (part) NuSpecialTranslation(*part, a);              // 80013380
  GameCameraScripted(start, end, blend_in, blend_out, e, a, nullptr, borders);
  g_script.follow_sp = part;  // (follow 1: DAT_80409088 = 80013380's pointer)
}
int GameCameraMode() { return gc::MemoryReady() ? rb(0x174) : -1; }
int GameCameraBorders() { return g_script.borders; }
int GameCameraSock() { return rb(0x81); }  // 803E0199

// 800ACCC8(record): the view planes. Four corner rays (801D5714: (-+0.85, +-0.85, 1)) scaled to the screen's half
// size at depth 1 (x DAT_8040B098 = 640 / 1222, y DAT_8040B094 = 224 / (1145 x 0.5): 800D9784), turned by the
// record's matrix (+0x40, 8000C700), from the eye (+0xDC): near = eye + d - 0.333 n (DAT_8019FF88), far = eye + d +
// 5 n (DAT_804090D0), n = the unit ray. Each plane: the centre of its 4 corners (x 0.25, DAT_8019FF8C) and the unit
// cross product of two edges from one corner (8000EE1C, 8000CB74). Also stored at 803E82F8.. in console memory.
void view_planes() {
  static const float corner[4][3] = {{-0.85f, 0.85f, 1.0f}, {0.85f, 0.85f, 1.0f}, {-0.85f, -0.85f, 1.0f}, {0.85f, -0.85f, 1.0f}};
  const float sx = 640.0f / 1222.0f, sy = 224.0f / (1145.0f * 0.5f);
  float nr[4][3], fr[4][3];
  const float eye[3] = {rf(0xDC), rf(0xE0), rf(0xE4)};
  for (int i = 0; i < 4; ++i) {
    const float v[3] = {corner[i][0] * sx, corner[i][1] * sy, corner[i][2]};
    float d[3];
    for (int k = 0; k < 3; ++k) d[k] = v[0] * rf(0x40 + k * 4) + v[1] * rf(0x50 + k * 4) + v[2] * rf(0x60 + k * 4);
    float p[3];
    for (int k = 0; k < 3; ++k) p[k] = d[k] + eye[k];  // 8000EDD4
    const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (l > 0.0f) d[0] /= l, d[1] /= l, d[2] /= l;  // 8000CB74
    for (int k = 0; k < 3; ++k) fr[i][k] = d[k] * 5.0f + p[k], nr[i][k] = p[k] - d[k] * 0.333f;
  }
  // plane(a, b, c, d corners for the centre; o, e1, e2: normal = (e1 - o) x (e2 - o))
  auto plane = [](float out[6], const float* a, const float* b, const float* c, const float* d, const float* o,
                  const float* e1, const float* e2) {
    for (int k = 0; k < 3; ++k) out[k] = (a[k] + b[k] + c[k] + d[k]) * 0.25f;
    const float u[3] = {e1[0] - o[0], e1[1] - o[1], e1[2] - o[2]}, v[3] = {e2[0] - o[0], e2[1] - o[1], e2[2] - o[2]};
    float n[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};  // 8000EE1C
    const float l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (l > 0.0f) n[0] /= l, n[1] /= l, n[2] /= l;
    out[3] = n[0], out[4] = n[1], out[5] = n[2];
  };
  plane(g_planes[1], nr[0], fr[0], fr[2], nr[2], nr[0], fr[0], fr[2]);  // 803E8310 / 831C
  plane(g_planes[2], fr[1], nr[1], nr[3], fr[3], fr[1], nr[1], nr[3]);  // 803E8328 / 8334
  plane(g_planes[3], nr[0], nr[1], fr[1], fr[0], nr[0], nr[1], fr[1]);  // 803E8340 / 834C
  plane(g_planes[4], nr[2], fr[2], fr[3], nr[3], nr[2], fr[2], fr[3]);  // 803E8358 / 8364
  plane(g_planes[0], nr[0], nr[2], nr[3], nr[1], nr[0], nr[2], nr[3]);  // 803E82F8 / 8304
  plane(g_planes[5], fr[0], fr[1], fr[3], fr[2], fr[0], fr[1], fr[3]);  // 803E8370 / 837C
  if (gc::MemoryReady())
    for (int i = 0; i < 6; ++i)
      for (int k = 0; k < 6; ++k) gc::store<float>(0x803E82F8u + std::uint32_t(i) * 0x18u + std::uint32_t(k) * 4u, g_planes[i][k]);
  static const bool trace = std::getenv("LSW_TRACE_PLANES") != nullptr;  // (not in the original)
  static long n = 0;
  if (trace && (n++ % 60) == 0)
    for (int i = 0; i < 6; ++i)
      std::fprintf(stderr, "[planes] %d centre (%.2f %.2f %.2f) normal (%.3f %.3f %.3f)\n", i, g_planes[i][0], g_planes[i][1],
                   g_planes[i][2], g_planes[i][3], g_planes[i][4], g_planes[i][5]);
}

bool GameCameraUpdate(const LevelWorld& w, float dt) {  // 800AD4C4
  if (w.entry) g_far_cut = bef32(w.entry->raw + 0x7C);  // DAT_80407C5C = PTR_DAT_804093A8 +0x7C
  set_cut(0);  // (DAT_8040AFA8 = 0 at the start of every update)
  // (DAT_8040AF74 < 1: the identity camera: not reached.) A minicut (DAT_8040AFAC, or a cam_only cut DAT_8040B09C)
  // whose camera wrote a matrix since last time (DAT_80408198): record +0x40 and +0x00 = it, the frame's camera
  // (80023D5C), 803E83A4 = it, DAT_8040AF9C = 1; with draw_world the portal walk (8001FAB8 / 8001F804) runs (the
  // port's LevelPortals does it at the draw with this camera).
  if ((MinicutActive() || MinicutCamOnly()) && NuGCutCameraNew() && gc::MemoryReady()) {
    const auto& m = NuGCutCameraMatrix();
    for (int r = 0; r < 4; ++r)
      for (int k = 0; k < 4; ++k) {
        g_cam.mtx[r][k] = m[r][k];
        wf(0x40 + r * 16 + k * 4, m[r][k]), wf(r * 16 + k * 4, m[r][k]);
      }
    NuGCutCameraTaken();
    MinicutSetCameraHeld();
    return true;
  }
  // A minicut with no new camera matrix: the camera as it was (and DAT_8040AFA8 0).
  if (MinicutActive()) return true;
  // Titles (or the two-player status screen) with the world's "point_cam" spline (+0x1964): mode 3.
  const NuSpline* sp = w.splines[2];
  if (w.level == kLevelTitles && sp) {
    float eye[3], at[3];
    sp->point(0, eye);
    sp->point(1, at);
    // (The two-player status screen mirrors the target through the eye: not reached here.)
    // Angles from the eye to the target: pitch = -atan(dy, horizontal), yaw = atan(dx, dz), no roll. On a
    // mode change with no blend the camera takes them and the position at once; afterwards it eases toward
    // them (+0x154 speeds, 800CFF84): with a fixed eye and target that is the same place.
    GameCameraLookAt(eye, at);
    // (800AC8C8: camera shake, +0x144..: none started.)
    return true;
  }
  if (!gc::MemoryReady()) return false;
  Creature* p1 = g_players[0];  // (param_2: 801D5338, when player 1 has the player bit or player 2 doesn't)
  // (Other camera modes (8040913C, 804093B0, 801D5768 8): not ported. Modes 13 (80409118), 12 (menu 0x17), 11, Dexter's
  // shop (DAT_80409B98 with the shop_cam points DAT_8040B0A0 / A4), and mode 2, the scripted camera, are.)
  int prev = rb(0x174);
  wb(0x175, prev);
  std::int8_t old_sock = rb(0x81), old_count = rb(0xAA);  // (local_1C8: the sock record before)
  // The mode: the shop (11); a door's arrival camera (5, DAT_80409094) looking at the players (DAT_80409098) while
  // its wait (DAT_8040B080) runs down; else, by default (-1): 5 again on the mode's first frame (DAT_8040AFC4 0), else
  // 10 on a status level (flag 0x4000), 1 with socks (6 instead on level 0x4C with DAT_80409328 and sock 0 +0x2E).
  // (Modes 13 (DAT_80409118), 12 (menu 0x17's control room) and 2 (the scripted camera DAT_8040B06C) first: below.)
  LevelDoorTravel& arr = LevelDoorTravelEdit();
  int mode = -1;
  float change_blend = 0.5f;  // local_D0 (DAT_8019FFAC)
  // Mode 13 first, the New Game intro (DAT_80409118): its clock runs (DAT_8040911C += dt); at 10 s (DAT_804090BC) or
  // without the map_cam / map_look splines (world +0x1978 / +0x197C) it ends and the others are chosen. Then mode 12:
  // menu 0x17 (the control room's) with a control-room area (DAT_8040B0A8) whose record has a minikit camera spline.
  // (Test hook, not in the original: LSW_MAP_E_KITCAM=<area> takes mode 12 for that area without the menu.)
  static const int kitcam_test = std::getenv("LSW_MAP_E_KITCAM") ? std::atoi(std::getenv("LSW_MAP_E_KITCAM")) : -1;
  if (g_map_intro != 0) {
    g_map_intro_time += dt;  // DAT_80408E9C
    if (10.0f <= g_map_intro_time || !w.splines[7] || !w.splines[8]) g_map_intro = 0;
    if (g_map_intro != 0) mode = 13;
  }
  const int kit_area = kitcam_test >= 0 ? kitcam_test : MenuCurrent() == 0x17 ? HubControlArea() : -1;
  if (mode == 13) {
  } else if (ShopCameraActive()) {
    mode = 11;
  } else if (kit_area != -1 && HubKitCamSpline(kit_area)) {
    mode = 12;
  } else if (!g_script.on || g_script.end < g_script.clock) {
    if (arr.cam_mode != 0 && arr.look != 0 && 0.0f < arr.cam_wait) {
      mode = 5;
      arr.cam_wait -= dt;  // (DAT_80408E9C)
    }
  } else {
    // The scripted camera (DAT_8040B06C): its clock runs; mode 2 from start to end. At the end it stops; with a
    // blend out the mode change blends over it, else the record is reset (as 800AFF58, the letterbox DAT_8040993C
    // to 0 too) and the next mode is taken with no blend (the mode before = -1).
    g_script.clock += dt;
    if (g_script.clock < g_script.end) {
      if (g_script.start <= g_script.clock && g_script.clock <= g_script.end) mode = 2;
    } else {
      g_script.on = false;
      if (0.0f < g_script.blend_out) {
        change_blend = g_script.blend_out;
      } else {
        GameCameraReset(w);  // (+0x130 / +0x138 / +0x13C / +0x144.. 0, +0x150 1, +0x174 / +0x81 -1, +0x82 0xFFFF, speeds)
        set_cut(0);  // (DAT_8040B0AC = 1: not kept here)
        g_pod_cam_dist = 2.0f;  // DAT_8040A644 = DAT_804090B4
        LetterboxSet(0.0f);
        prev = -1;
        wb(0x175, prev);
        old_sock = rb(0x81), old_count = rb(0xAA);
      }
      if (trace_cut()) std::fprintf(stderr, "[cameracut] ended (blend out %g)\n", g_script.blend_out);
    }
  }
  if (mode == -1) {
    if (arr.cam_mode == 0 || g_creature_frames != 0) {
      if (w.flags & 0x4000) mode = 10;
      // (Sock mode 6 instead on level 0x4C (world +0x198) when DAT_80409328 (2 in the DOL, no writer) and sock 0's
      // +0x2E byte are set: Gunship_A's rail.)
      else if (p1 && SocksWorld()) mode = (w.level == 0x4C && gc::load<std::uint8_t>(SocksEntry(0) + 0x2E) != 0) ? 6 : 1;
      else mode = 0;
    } else {
      mode = 5;
    }
  }
  // Out of the arrival camera: a blend over cam_blend_time (DAT_8040B084) from where it was, after cam_wait unless it
  // looked at the players (+0x140 = DAT_8040B080 or 0); none with no blend time. The arrival camera ends (DAT_80409094
  // = 0).
  const bool left_arrival = prev == 5 && mode != 5;
  if (left_arrival) {
    if (0.0f < arr.cam_blend) {
      blend_from(arr.cam_blend);
      wf(0x140, arr.look ? 0.0f : arr.cam_wait);
    }
    arr.cam_mode = 0;
  }
  if (mode == 10) {
    // Mode 10 (the status screens, level flag 0x4000): the eye at the origin, the target at (0, 0, 1) (DAT_8019FFA8
    // / B0). The status screen's items are placed in this frame. (The blend from the last mode's camera, which the
    // original would run over its +0x13C time, starts from no camera here: the eye and target are taken at once.)
    wb(0x174, mode);
    const float eye[3] = {0.0f, 0.0f, 0.0f}, at[3] = {0.0f, 0.0f, 1.0f};
    GameCameraLookAt(eye, at);
    return true;
  }
  if (mode != 0 && mode != 1 && mode != 11 && mode != 5 && mode != 2 && mode != 12 && mode != 13 && mode != 6) {
    // (Modes 3 / 4 / 8: never chosen here.)
    stub_hit(0x800AD4C4, "camera mode 3/4/8");
    wb(0x174, 0xFF);
    return false;
  }
  wb(0x174, mode);
  // On a mode change: the blend from where the camera was, or none from -1. Its length: into mode 2 the scripted
  // camera's blend in (DAT_8040B088); into or out of mode 11 DAT_804090B0 (1 s); into or out of mode 12 1.5 s
  // (DAT_8019FFB4); else local_D0 (0.5 s, or the scripted camera's blend out on the frame it ended). None when not
  // above 0.
  if (mode != prev && prev != -1 && !left_arrival) {
    const float len = mode == 2 ? g_script.blend_in
                      : mode == 11 || prev == 11 ? 1.0f
                      : mode == 12 || prev == 12 ? 1.5f
                                                  : change_blend;
    if (0.0f < len) blend_from(len);  // (DAT_8040B0AC = 1 from -1)
  }
  // DAT_8040AFA8, the camera cut: in modes 2 / 5, 1 while blending in and 2 after; blending out of one, 3.
  if (mode == 5 || mode == 2) set_cut(rf(0x13C) <= rf(0x138) ? 2 : 1);
  else if (rf(0x138) < rf(0x13C) && (rb(0x178) == 2 || rb(0x178) == 5)) set_cut(3);
  float eye[3], at[3];
  // local_B8 / local_B4 / local_B0: the roll asked for (0 = set at once) and the eased one (cam_tilt=).
  bool roll_eased = false;
  std::uint32_t roll_want = 0;
  // local_C0 / local_BC: angles set by the mode (-1 none: from the position to the target); taken as they are, not eased.
  std::int32_t ang_pitch = -1, ang_yaw = -1;
  const float cam_pos[3] = {rf(0xDC), rf(0xE0), rf(0xE4)};  // (puVar25 = the record +0xDC: 800ACAF8's from)
  float blend = 0.5f, pos_seek = bef32(w.entry->raw + 0x74), ang_seek = bef32(w.entry->raw + 0x78), shake = 0.0f;
  if (mode == 2) {
    // Mode 2 (the scripted camera): the eye 803E83E4, the target 803E83F0, re-read from DAT_80409088 when it follows.
    // (As mode 5: the sock record of DAT_80409004 +0x601 and 80098190: not ported.)
    if (g_script.follow) for (int k = 0; k < 3; ++k) g_script.at[k] = g_script.follow[k];
    if (g_script.follow_sp) NuSpecialTranslation(*g_script.follow_sp, g_script.at);
    if (g_script.spline) {  // (800B0120: DAT_8040B06C = the spline record: +8 points, +2 stride)
      g_script.spline->point(0, eye);
      g_script.spline->point(1, at);
    } else {
      for (int k = 0; k < 3; ++k) eye[k] = g_script.eye[k], at[k] = g_script.at[k];
    }
  } else if (mode == 5) {
    // Mode 5 (a door's arrival): the eye at the cam_spline's point 0 (803E83FC), the target at its point 1 (803E8408),
    // or, with cam_lookatplayers, the mean of the player-driven creatures' points (800ACAF8). (The sock record of
    // DAT_80409004 +0x601 -> DAT_8040B0B0.., and 80098190, the target's nav record: not ported.)
    for (int k = 0; k < 3; ++k) eye[k] = arr.cam[0][k], at[k] = arr.cam[1][k];
    if (arr.look != 0) {
      int n = 0;
      at[0] = at[1] = at[2] = 0.0f;
      for (int i = 0; i < 8; ++i) {
        const Creature* c = g_players[i];
        if (!c || !(c->f20c & 0x1000000u)) continue;
        float pt[3];
        follow_point(*c, pt, arr.cam[0]);  // (from = local_218, the eye)
        for (int k = 0; k < 3; ++k) at[k] += pt[k];  // 8000EDD4
        ++n;
      }
      if (0 < n)
        for (int k = 0; k < 3; ++k) at[k] *= 1.0f / float(n);  // 8000CA1C
    }
  } else if (mode == 12) {
    // Mode 12 (a control room's minikit camera): the eye at the area's spline point 0, the target at its point 1; both
    // ease speeds 10 (DAT_8019FFCC).
    const NuSpline* sp = HubKitCamSpline(kit_area);
    sp->point(0, eye);
    sp->point(1, at);
    pos_seek = ang_seek = 10.0f;
  } else if (mode == 13) {
    // Mode 13 (the New Game intro): eye and target along map_cam / map_look at T / 10 (800CF3D8); the defaults' blend and
    // ease speeds.
    const float t = g_map_intro_time / 10.0f;
    spline_at(t, w.splines[7], eye);
    spline_at(t, w.splines[8], at);
  } else if (mode == 11) {
    // Mode 11 (the shop): the eye at shop_cam's point 0 swaying by sines of the mode time (x 0.1 over 9.321 s,
    // y 0.05 over 5.792 s, z 0.05 over 7.183 s: DAT_8019FFE4 .. 801A0000); the target 8014BE18 (ShopCameraPoints).
    ShopCameraPoints(eye, at);
    const auto sway = [](float period) {
      const float a = g_mode_time;  // 8000B2C4 (fmod)
      const float m = float(double(float(a - double(float(double(float(int(a / period))) * period)))));
      return NuSin(std::uint32_t(int(m / period * 65536.0f)));
    };
    eye[0] = float(double(sway(9.321f)) * 0.1f + eye[0]);
    eye[1] = float(double(sway(5.792f)) * 0.05f + eye[1]);
    eye[2] = float(double(sway(7.183f)) * 0.05f + eye[2]);
  } else if (mode == 6) {
    // Mode 6 (the rail: sock 0's spline, +0x14). t = (the creatures' clock DAT_803E8420 + 6, or int(DAT_804090A4 51.0)
    // with the first end state DAT_8040B060 2) / 100 (DAT_8019FFE8). Past 0.95 (DAT_8040909C) the second end state
    // (DAT_8040B061) = 1 and the first point stays at 0.95; the second point at min(t, 1). 803E8388 = (0, 0, 1)
    // (801D5988) turned about y (8000C8BC) by the first point's spline yaw; across = it turned by 0x4000. The players
    // (801D5338 [0..1], any) offset along across by their centres' (+0x90) x / z from the first point (halved for two).
    // The eye = the first point + (12, 22.5, -12) (801D5708) + the offset; the target = the second point's x / z +
    // the offset, the first point's y. Pitch = -atan(dy, horizontal), yaw = atan(dx, dz) from the eye to the target,
    // set at once; the position's ease speed 8 (DAT_8019FFEC).
    std::uint8_t* end = LevelEndStates();
    const float n = end[0] == 2 ? float(int(51.0f)) : 6.0f;
    const float t = (g_creature_clock.time + n) / 100.0f;
    float t1 = t;
    if (0.95f < t) end[1] = 1, t1 = 0.95f;
    const std::uint32_t sp = gc::load<std::uint32_t>(SocksEntry(0) + 0x14);
    float a[3] = {}, b[3] = {};
    std::uint16_t yaw = 0;
    spline_at_gc(t1, sp, a, &yaw);
    spline_at_gc(1.0f < t ? 1.0f : t, sp, b, nullptr);
    static const float fwd[3] = {0.0f, 0.0f, 1.0f};
    float across[3];
    rot_y(g_rail_dir, fwd, yaw);
    rot_y(across, g_rail_dir, 0x4000);
    float ox = 0.0f, oz = 0.0f;
    int count = 0;
    for (int i = 0; i < 2; ++i) {
      const Creature* c = g_players[i];
      if (!c) continue;
      ++count;
      const float dx = c->mid[0] - a[0], dz = c->mid[2] - a[2];
      const float d = dx * across[0] + dz * across[2];
      oz = across[2] * d + oz;
      ox = across[0] * d + ox;
    }
    if (count == 2) ox *= 0.5f, oz *= 0.5f;
    eye[0] = a[0] + 12.0f + ox, eye[1] = a[1] + 22.5f, eye[2] = a[2] + -12.0f + oz;
    at[0] = b[0] + ox, at[1] = a[1], at[2] = b[2] + oz;
    const float d[3] = {at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]};
    ang_pitch = -int(gc::fn_8000ABDC(d[1], gc::fn_8000ECA4(d[0] * d[0] + d[2] * d[2])));
    ang_yaw = int(gc::fn_8000ABDC(d[0], d[2]));
    pos_seek = 8.0f;
    static const bool trace6 = std::getenv("LSW_TRACE_RAIL_CAMERA") != nullptr;  // (not in the original)
    static long n6 = 0;
    if (trace6 && (n6++ % 30) == 0)
      std::fprintf(stderr, "[railcam] t %.3f yaw 0x%04X dir (%.3f %.3f) eye (%.2f %.2f %.2f) at (%.2f %.2f %.2f) "
                   "pitch 0x%04X yaw 0x%04X end %d/%d\n", t, yaw, g_rail_dir[0], g_rail_dir[2], eye[0], eye[1], eye[2],
                   at[0], at[1], at[2], unsigned(ang_pitch) & 0xFFFF, unsigned(ang_yaw), end[0], end[1]);
  } else if (mode == 0) {
    // Mode 0 (no socks, or no player: param_2 0): the switch has no case for it, so the defaults set before it stay:
    // the eye at start position 0 (*DAT_803E8284), the target at the player's point (800ACAF8(param_2)) or the origin
    // (DAT_8019FFA8) without one; blend 0.5 (DAT_8019FFAC), the entry's ease speeds (+0x74 / +0x78), no shake or roll.
    const float* start = CreatureStartPos(0);
    for (int k = 0; k < 3; ++k) eye[k] = start[k], at[k] = 0.0f;
    if (p1) follow_point(*p1, at, cam_pos);
    static const bool trace0 = std::getenv("LSW_TRACE_CAMERA_MODE0") != nullptr;  // (not in the original)
    static int n0 = 0;
    if (trace0 && n0++ < 5)
      std::fprintf(stderr, "[camera] mode 0: eye (%.2f %.2f %.2f) target (%.2f %.2f %.2f)%s\n", eye[0], eye[1], eye[2], at[0],
                   at[1], at[2], p1 ? "" : " (no player)");
  } else {
  // Mode 1: the players with the player bit, their points (800ACAF8) and looks (+0x6C; +0x1D0 with AI +0x7D5
  // and no +0x28F), then the socks place the eye and the target (8009AFE0).
  if (!g_in) g_in = gc::Alloc(0x100);
  const std::uint32_t pos_in = g_in, look_in = g_in + 0x18, out = g_in + 0x30;
  int count = 0;
  std::uint16_t turns[2] = {};  // (local_E8: 800CFF58(0, AI +0x7AA) per counted player)
  const Creature* pods[2] = {};  // (local_D8: the counted players)
  for (int i = 0; i < 2; ++i) {
    const Creature* c = g_players[i];
    if (!c || !(c->f20c & 0x1000000u)) continue;
    float pt[3];
    if (w.area == 3) {
      // The pod races (world +0x19C == 3): the centre (+0x90) + (0, 0, 2) (DAT_8019FFB8) turned about y (8000C8BC)
      // by the facing (+0x1066) + 30 degrees (DAT_804090AC; (30 << 16) / 360) x the slot's throttle (80409768 [i]).
      const float thr = CreaturePodThrottle(i);
      const int a = int(float(int(5461) ) * thr + float(c->yaw));
      const std::uint32_t ua = std::uint32_t(a) & 0xFFFF;
      pt[0] = c->mid[0] + 2.0f * sin16(ua);
      pt[1] = c->mid[1];
      pt[2] = c->mid[2] + 2.0f * cos16(ua);
    } else {
      follow_point(*c, pt, cam_pos);
    }
    // The look: +0x1D0 with AI +0x7D5 set and +0x28F clear, else +0x6C.
    const float* look = c->ai.x7d5 != 0 && c->dead == 0 ? c->x1d0 : c->pos;
    for (int k = 0; k < 3; ++k) {
      gc::store<float>(pos_in + (count * 3 + k) * 4, pt[k]);
      gc::store<float>(look_in + (count * 3 + k) * 4, look[k]);
    }
    // The tilt's leans: in area 3 the throttle x 8192 (DAT_8019FFC8), else 800CFF58(0, AI +0x7AA).
    turns[count] = w.area == 3 ? std::uint16_t(int(CreaturePodThrottle(i) * 8192.0f)) : std::uint16_t(angle_diff(0, c->ai.x7aa));
    pods[count] = c;
    ++count;
  }
  // The defaults 8009AFE0 may replace: eye = start position 0 (*803E8284), target = player 1's point,
  // blend 0.5, ease speeds from the entry (+0x74 / +0x78), shake 0.
  const float* start = CreatureStartPos(0);
  float at0[3];
  follow_point(*p1, at0, cam_pos);
  for (int k = 0; k < 3; ++k) gc::store<float>(out + k * 4, start[k]), gc::store<float>(out + 0xC + k * 4, at0[k]);
  gc::store<float>(out + 0x18, 0.5f);
  gc::store<float>(out + 0x1C, bef32(w.entry->raw + 0x74));
  gc::store<float>(out + 0x20, bef32(w.entry->raw + 0x78));
  gc::store<float>(out + 0x24, 0.0f);
  if (0 < count) SocksCamera(kRec + 0xDC, mode != prev, pos_in, look_in, count, kRec + 0x80, out);
  // (Level 0x4D: the eye pushed along the target x DAT_804090A0; DAT_8040B004 == 4: yaw 0. Not ported.)
  // cam_tilt= (entry +0x98, 8011AF2C) != 0: the roll = -(the sum of the players' leans, 800CFF58(0, AI +0x7AA) taken
  // twice) x the tilt (/ the count when above 1), as an int, low 16 bits; eased at rate 1.0 (local_B8 = -1).
  const float tilt = bef32(w.entry->raw + 0x98);
  if (0 < count && tilt != 0.0f) {
    int sum = 0;
    for (int i = 0; i < count; ++i) sum -= angle_diff(0, turns[i]);
    const float t = 1 < count ? tilt * (1.0f / float(count)) : tilt;
    roll_want = std::uint32_t(int(float(sum) * t)) & 0xFFFF;
    roll_eased = true;
    static const bool trace_tilt = std::getenv("LSW_TRACE_TILT") != nullptr;  // (not in the original)
    static long n = 0;
    if (trace_tilt && (n++ % 15) == 0) std::fprintf(stderr, "[tilt] %g: leans sum %d -> roll 0x%04X\n", tilt, sum, roll_want);
  }
  for (int k = 0; k < 3; ++k) eye[k] = gc::load<float>(out + k * 4), at[k] = gc::load<float>(out + 0xC + k * 4);
  blend = gc::load<float>(out + 0x18), pos_seek = gc::load<float>(out + 0x1C);
  ang_seek = gc::load<float>(out + 0x20), shake = gc::load<float>(out + 0x24);
  if (0 < count && w.area == 3) pod_camera(pods, count, eye, at, pos_seek, ang_seek);
  }
  // The camera's sock changed (same mode): blend from the eye as it was, over the sock's blend time (1 s
  // into or out of no sock).
  if (mode == 1 && mode == prev) {
    const std::int8_t sock = rb(0x81);
    if (old_sock == -1 || sock == -1) {
      if (sock != old_sock) blend_from(1.0f);
    } else if ((rb(0xAA) != old_count || sock != old_sock) && 0.0f < blend) {
      blend_from(blend);
    }
  }
  // The blend clock: after its delay (+0x140) the time (+0x138) runs to the length (+0x13C).
  if (rf(0x138) < rf(0x13C)) {
    if (rf(0x140) <= 0.0f) {
      const float t = rf(0x138) + dt;
      wf(0x138, rf(0x13C) < t ? rf(0x13C) : t);
    } else {
      wf(0x140, rf(0x140) - dt);
    }
  }
  const bool blending = rf(0x138) < rf(0x13C);
  const float f = blending ? rf(0x138) / rf(0x13C) : 0.0f;
  if (mode != prev && !blending) {
    // A new mode with no blend: the speeds and the position taken at once.
    wf(0x154, pos_seek), wf(0x158, ang_seek);
    wf(0xDC, eye[0]), wf(0xE0, eye[1]), wf(0xE4, eye[2]);
  } else {
    // The ease speeds seek theirs at 3 a second (801A0004); the eye blends from the old one; the position
    // eases toward it by +0x154 x dt x DAT_8040908C.
    const auto seek = [&](int o, float want) {
      float v = rf(o);
      if (want < v) v = (v - dt * 3.0f < want) ? want : v - dt * 3.0f;
      else if (v < want) v = (want < v + dt * 3.0f) ? want : v + dt * 3.0f;
      wf(o, v);
    };
    seek(0x154, pos_seek);
    seek(0x158, ang_seek);
    if (blending)
      for (int k = 0; k < 3; ++k) eye[k] = (eye[k] - rf(0xE8 + k * 4)) * f + rf(0xE8 + k * 4);
    const float s = rf(0x154);
    const float dy = (eye[1] - rf(0xE0)) * s * dt;
    wf(0xE4, (eye[2] - rf(0xE4)) * s * dt * g_ease + rf(0xE4));
    wf(0xDC, (eye[0] - rf(0xDC)) * s * dt * g_ease + rf(0xDC));
    wf(0xE0, dy * g_ease + rf(0xE0));
  }
  for (int k = 0; k < 3; ++k) wf(0xF4 + k * 4, eye[k]), wf(0x100 + k * 4, at[k]);
  // The angles from the position to the target: pitch = -atan(dy, horizontal), yaw = atan(dx, dz), roll 0;
  // while blending, from the blend-from angles by the blend's fraction.
  const double dx = rf(0x100) - rf(0xDC), dz = rf(0x108) - rf(0xE4);
  const float dyt = rf(0x104) - rf(0xE0);
  std::uint32_t pitch = ang_pitch != -1 ? std::uint32_t(ang_pitch)
                                        : (0u - gc::fn_8000ABDC(dyt, gc::fn_8000ECA4(static_cast<float>(dx * dx + dz * dz)))) & 0xFFFF;
  const auto blended = [&](int from, std::uint32_t a) {
    return static_cast<std::uint32_t>(rh(from)) + static_cast<std::uint32_t>(static_cast<int>(float(angle_diff(rh(from), a & 0xFFFF)) * f));
  };
  if (blending) pitch = blended(0x168, pitch);
  wh(0x16A, pitch);
  std::uint32_t yaw = ang_yaw != -1 ? std::uint32_t(ang_yaw) : gc::fn_8000ABDC(dx, dz);
  if (blending) yaw = blended(0x16C, yaw);
  wh(0x16E, yaw);
  std::uint32_t roll = roll_eased ? roll_want : 0;
  if (blending) roll = blended(0x170, roll);
  wh(0x172, roll);
  if (mode == prev || blending) {
    // (A mode's own angles (local_C0 / local_BC != -1) are stored as they are.)
    if (ang_pitch != -1) {
      ww(0x15C, std::uint32_t(ang_pitch));
    } else {
      if (angle_sub(rw(0x15C), pitch) < 0) g_ease = std::min(1.0f, g_ease + dt);
      ww(0x15C, turn_toward(rf(0x158) * static_cast<float>(gc::fn_8000ECA4(g_ease)), rh(0x15E), pitch & 0xFFFF, dt));
    }
    ww(0x160, ang_yaw != -1 ? std::uint32_t(ang_yaw) : turn_toward(rf(0x158) * g_ease, rh(0x162), yaw & 0xFFFF, dt));
    // The roll: local_B8 0 is set at once; -1 (cam_tilt) eases at 1.0 (local_D0 reset, DAT_8019FFB0) x DAT_8040908C.
    ww(0x164, roll_eased ? turn_toward(1.0f * g_ease, rh(0x166), roll & 0xFFFF, dt) : 0u);
  } else {
    ww(0x15C, pitch), ww(0x160, yaw), ww(0x164, roll);
  }
  g_ease = std::min(1.0f, g_ease + dt * 0.1f);  // (8019FFE4)
  // The matrix (no player in mode 4): 8000DE60(roll), 8000E250(pitch), 8000E3C0(yaw), 8000DEF0(position).
  rot_z(g_cam.mtx, rw(0x164));
  mul_rot_x(g_cam.mtx, rw(0x15C));
  mul_rot_y(g_cam.mtx, rw(0x160));
  g_cam.mtx[3][0] += rf(0xDC), g_cam.mtx[3][1] += rf(0xE0), g_cam.mtx[3][2] += rf(0xE4);
  for (int r = 0; r < 4; ++r)
    for (int k = 0; k < 4; ++k) wf(r * 16 + k * 4, g_cam.mtx[r][k]), wf(0x40 + r * 16 + k * 4, g_cam.mtx[r][k]);
  g_cam_yaw = rh(0x162);
  shake_jolt(dt);
  shake_noise(shake, dt);  // 800AC8C8(the sock's shake, record)
  for (int r = 0; r < 4; ++r)
    for (int k = 0; k < 4; ++k) g_cam.mtx[r][k] = rf(0x40 + r * 16 + k * 4);  // (+0x40 -> DAT_8040AF5C)
  view_planes();  // 800ACCC8 (the camera record)
  CreatureCameraHidden(g_cam.mtx[3]);  // 800AD23C (from the eye, 803E01F4)
  static const bool trace = std::getenv("LSW_TRACE_CAMERA") != nullptr;
  static long frame = 0;
  if (trace && (frame++ % 15) == 0)
    std::fprintf(stderr, "[camera] mode %d sock %d seg %d pos (%.2f %.2f %.2f) eye (%.2f %.2f %.2f) at (%.2f %.2f %.2f) "
                 "pitch 0x%04X yaw 0x%04X blend %.2f/%.2f speeds %.2f %.2f cut %d\n", mode, rb(0x81), static_cast<int>(static_cast<std::int16_t>(rh(0x82))),
                 rf(0xDC), rf(0xE0), rf(0xE4), eye[0], eye[1], eye[2], at[0], at[1], at[2], rh(0x15E), rh(0x162),
                 rf(0x138), rf(0x13C), rf(0x154), rf(0x158), g_cut);
  return true;
}

void GameCameraRecordMatrix(float m[4][4]) {  // 803E0158
  for (int r = 0; r < 4; ++r)
    for (int k = 0; k < 4; ++k) m[r][k] = rf(0x40 + r * 16 + k * 4);
}

void GameCameraRestoreFrame() {  // 800D8038's end
  for (int r = 0; r < 4; ++r)
    for (int k = 0; k < 4; ++k) g_cam.mtx[r][k] = rf(0x40 + r * 16 + k * 4);
  GameCameraApply(g_cam);  // 80023D5C(DAT_8040AF5C)
}

namespace {
NuCamera g_applied;            // the record 8001C20C last made the frame's camera
float g_applied_far = 10000.0f;  // its far plane less the entry's cut (803132B4 - DAT_80407C5C)
}  // namespace

const NuCamera& GameCameraApplied() { return g_applied; }  // 80023D8C (80313268)

void GameCameraProject(const float p[3], float out[3]) {  // 80023E9C(out, p, 1, 0) -> 8000C634 x 801B1778
  const NuCamera& c = g_applied;
  float v[3];
  for (int k = 0; k < 3; ++k)  // 801B1638: the rigid inverse of the camera matrix
    v[k] = (p[0] - c.mtx[3][0]) * c.mtx[k][0] + (p[1] - c.mtx[3][1]) * c.mtx[k][1] + (p[2] - c.mtx[3][2]) * c.mtx[k][2];
  const std::uint32_t half = std::uint32_t(std::int32_t(c.fov * 0.5f * 10430.378f));
  const float cot = float(double(cos16(half)) / double(sin16(half)));
  const float n = c.near_z, f = g_applied_far;
  // 801B17B8: [0][0] = aspect x cot (x viewport +0x30 = 1), [1][1] = cot (+0x34 = 1), [2][2] = (f + n) / (f - n),
  // [2][3] = 1 (DAT_801907D8), [3][2] = f x -2 x n / (f - n) (DAT_801907E8).
  const float w = 1.0f / v[2];  // DAT_8018EF2C / w
  // (PC: x x PcAspectScale() in widescreen, as the projection GameCameraApply set.)
  out[0] = c.aspect * PcAspectScale() * cot * v[0] * w;
  out[1] = cot * v[1] * w;
  out[2] = ((f + n) / (f - n) * v[2] + (f * -2.0f * n) / (f - n)) * w;
}

void GameCameraApply(const NuCamera& c) {  // 80023D5C -> 8001C20C(c, 0)
  const float far_cut = g_far_cut;  // DAT_80407C5C
  g_applied = c;
  g_applied_far = c.far_z - far_cut;
  // The view: the camera matrix's inverse (8000EBE8: rigid), as a Nu matrix (801B1638); GX's view is the
  // same with z negated (the GX camera looks down -z).
  NuDlCamera cam{};
  float inv[4][4] = {};
  for (int r = 0; r < 3; ++r)
    for (int k = 0; k < 3; ++k) inv[r][k] = c.mtx[k][r];
  for (int k = 0; k < 3; ++k)
    inv[3][k] = -(c.mtx[3][0] * c.mtx[k][0] + c.mtx[3][1] * c.mtx[k][1] + c.mtx[3][2] * c.mtx[k][2]);
  inv[3][3] = 1.0f;
  std::copy(&inv[0][0], &inv[0][0] + 16, &cam.nu_view[0][0]);
  for (int r = 0; r < 3; ++r)
    for (int k = 0; k < 4; ++k) cam.view[r][k] = inv[k][r] * (r == 2 ? -1.0f : 1.0f);
  cam.eye[0] = c.mtx[3][0], cam.eye[1] = c.mtx[3][1], cam.eye[2] = c.mtx[3][2];
  cam.near_z = c.near_z, cam.far_z = c.far_z;
  // Half the field of view as a 16-bit angle: (int)(fov x 0.5 x 10430.378) (DAT_801907E0 / E4).
  const std::uint32_t half = std::uint32_t(std::int32_t(c.fov * 0.5f * 10430.378f));
  const float cot = cos16(half) / sin16(half);
  cam.tan_y = sin16(half) / cos16(half);  // 8040AD3C
  // PC (not in the original): widescreen widens the view (Hor+): x scaled by PcAspectScale() (1 at 4:3), in the
  // culling's tan_x and the projection alike (pc_gfx.hpp).
  const float aspect = c.aspect * PcAspectScale();
  cam.tan_x = cam.tan_y / aspect;       // 8040AD40
  NuDlSetCamera(cam);
  // The projection (801B17B8, a Nu matrix: x = aspect x cot, y = cot, w = z) for GX: the same scales with
  // the depth mapped to GX's 0..1 range. (The viewport scales 8020E934 +0x30 / +0x34: 1, full screen.)
  const float n = c.near_z, f = c.far_z - far_cut;
  Mtx44 proj = {};
  proj[0][0] = aspect * cot;
  proj[1][1] = cot;
  proj[2][2] = -n / (f - n);
  proj[2][3] = -(f * n) / (f - n);
  proj[3][2] = -1.0f;
  GXSetProjection(proj, GX_PERSPECTIVE);
  NuMtlSetProjection(proj);
  GXSetViewport(0, 0, 640, 480, 0, 1);
  NuLightEnvUpdate(c.mtx, nullptr, nullptr);  // 8001CA18: 800256E4(0, 0) with the new camera
}

void GameCameraEntryPlanes(const LevelWorld& w) {  // 800B594C (its near / far part)
  if (w.entry) entry_planes(w);
}

}  // namespace lsw
