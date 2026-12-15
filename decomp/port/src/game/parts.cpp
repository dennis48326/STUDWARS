// lego part.c: flying parts (see parts.hpp).
#include "game/camera.hpp"
#include "game/parts.hpp"

#include <cmath>
#include <limits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "game/aiscript.hpp"
#include "game/character.hpp"
#include "game/creature.hpp"
#include "game/debris.hpp"
#include "game/emitters.hpp"
#include "game/force.hpp"
#include "game/pickups.hpp"
#include "game/terrain.hpp"
#include "game/level.hpp"
#include "game/rtl.hpp"
#include "game/main.hpp"
#include "game/sfx.hpp"
#include "lsw/port.hpp"
#include "nu2/ngc_light.hpp"
#include "nu2/numath.hpp"

namespace lsw {
namespace {

std::vector<Part> g_parts;  // DAT_8040AEFC (DAT_80408888 records)
int g_cursor = 0;           // DAT_8040888C

bool trace() {
  static const bool t = std::getenv("LSW_TRACE_PARTS") != nullptr;  // (not in the original)
  return t;
}

constexpr std::uint32_t kAlive = 0x80000000u, kStopped = 0x40000000u, kHitAhead = 0x20000000u;
constexpr std::uint32_t kPhase = 0x06000000u, kPhaseGrow = 0x02000000u, kPhaseShrink = 0x04000000u;
constexpr std::uint32_t kBelow = 0x800000u, kDrawn = 0x400000u;
constexpr float kNone = 2000000.0f;  // DAT_80199AE0
constexpr float kFadeTime = 0.5f;    // DAT_80408898

// fn_8000C038: the shared random float (DAT_80407B40, as aiscript's rand01).
float ai_rand01() {
  const std::uint32_t bits = (AIRandomStep() & 0x7FFFFFu) | 0x3F800000u;
  float f;
  std::memcpy(&f, &bits, 4);
  return f - 1.0f;
}

// Flag 0x80 (80072410, and 8007373C at a bounce): two different axes 1..4 ((AIRandomStep() % 0xFFFF) / 0x5555 + 1;
// 4 turns nothing) and their speeds (2 r - 1) x 65536 (DAT_80199A80 / 84, DAT_80199AC4 / C8).
void roll_spin_axes(Part& p) {
  for (int k = 0; k < 2; ++k) {
    do {
      const std::uint32_t u = AIRandomStep();  // 8000C0C0
      p.spin_axis[k] = std::uint8_t((u % 0xFFFFu) / 0x5555u + 1u);
    } while (k == 1 && p.spin_axis[1] == p.spin_axis[0]);
    const float r = ai_rand01();  // 8000C038
    p.spin_speed[k] = int((float(double(r) + double(r)) - 1.0f) * 65536.0f);
  }
}
// Flag 0x100000: the speeds about x, y, z = base x (2 r - 1) on the emitters' seed (8000C07C(&DAT_804088A0)).
void roll_spins(Part& p) {
  for (int k = 0; k < 3; ++k) {
    const float r = EmitterRand();
    p.spin[k] = std::int16_t(int(float(p.spin_base[k]) * (float(double(r) + double(r)) - 1.0f)));
  }
}

// 8000E318 / 8000E498 / 8000E608: the matrix turned about its own x / y / z axis (rows 0..2).
void turn_x(float m[4][4], int a) {
  const double c = NuCos(std::uint32_t(a)), s = NuSin(std::uint32_t(a));
  const float r1[3] = {m[1][0], m[1][1], m[1][2]}, r2[3] = {m[2][0], m[2][1], m[2][2]};
  for (int k = 0; k < 3; ++k) {
    m[2][k] = float(c * double(r2[k]) - double(float(s * double(r1[k]))));
    m[1][k] = float(c * double(r1[k]) + double(float(s * double(r2[k]))));
  }
}
void turn_y(float m[4][4], int a) {
  const double c = NuCos(std::uint32_t(a)), s = NuSin(std::uint32_t(a));
  const float r0[3] = {m[0][0], m[0][1], m[0][2]}, r2[3] = {m[2][0], m[2][1], m[2][2]};
  for (int k = 0; k < 3; ++k) {
    m[2][k] = float(s * double(r0[k]) + double(float(c * double(r2[k]))));
    m[0][k] = float(c * double(r0[k]) - double(float(s * double(r2[k]))));
  }
}
void turn_z(float m[4][4], int a) {
  const double c = NuCos(std::uint32_t(a)), s = NuSin(std::uint32_t(a));
  const float r0[3] = {m[0][0], m[0][1], m[0][2]}, r1[3] = {m[1][0], m[1][1], m[1][2]};
  for (int k = 0; k < 3; ++k) {
    m[1][k] = float(c * double(r1[k]) - double(float(s * double(r0[k]))));
    m[0][k] = float(c * double(r0[k]) + double(float(s * double(r1[k]))));
  }
}
void identity(float m[4][4]) {  // 8000DC10
  for (int r = 0; r < 4; ++r)
    for (int k = 0; k < 4; ++k) m[r][k] = r == k ? 1.0f : 0.0f;
}
// 8000D874(m, v): row 1 = v, row 0 = normalize(v x row 2), row 2 = row 0 x row 1.
void align_y(float m[4][4], const float v[3]) {
  m[1][0] = v[0], m[1][1] = v[1], m[1][2] = v[2];
  float a[3] = {v[1] * m[2][2] - v[2] * m[2][1], v[2] * m[2][0] - v[0] * m[2][2], v[0] * m[2][1] - v[1] * m[2][0]};
  const double l = std::sqrt(double(a[2] * a[2] + a[0] * a[0] + a[1] * a[1]));  // 8000ECA4
  const double k = 1.0 / l;                                                     // 8000ED58(1.0, ..)
  for (float& c : a) c = float(double(c) * k);
  m[0][0] = a[0], m[0][1] = a[1], m[0][2] = a[2];
  m[2][2] = a[0] * m[1][1] - a[1] * m[1][0];
  m[2][1] = a[2] * m[1][0] - a[0] * m[1][2];
  m[2][0] = a[1] * m[1][2] - a[2] * m[1][1];
}
// 8000E830(m, p): row 1 toward p from the translation: 8000CB74 (normalize; length 0 (DAT_8018EF44) gives 0),
// then 8000D874.
void point_y_at(float m[4][4], const float p[3]) {
  float d[3] = {p[0] - m[3][0], p[1] - m[3][1], p[2] - m[3][2]};
  const double l = std::sqrt(double(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
  const double k = 0.0 < l ? double(float(1.0 / l)) : 0.0;
  for (float& c : d) c = float(double(c) * k);
  align_y(m, d);
}

// 8000EE1C: o = a x b.
void cross(float o[3], const float a[3], const float b[3]) {
  const float ax = a[0], ay = a[1], az = a[2], bx = b[0], by = b[1], bz = b[2];
  o[0] = ay * bz - by * az;
  o[1] = az * bx - bz * ax;
  o[2] = ax * by - bx * ay;
}
double sqrt_gc(double x) {  // 8000ECA4
  if (x <= 0.0) return x == 0.0 ? 0.0 : std::numeric_limits<float>::quiet_NaN();
  return static_cast<float>(std::sqrt(x));
}
// 8000D95C(m, d): row 2 = d at row 2's length; then the other two rebuilt square to it at their own lengths: with
// |row 1 . row 2| <= cos 30 (DAT_8018EFE4) row 0 = row 1 x row 2 first, then row 1 = row 2 x row 0; else row 1
// first, then row 0. (A zero d gives NaNs: 0/0 in the length ratio, as on the GameCube.)
void align_z(float m[4][4], const float d[3]) {
  const float l0 = m[0][2] * m[0][2] + m[0][0] * m[0][0] + m[0][1] * m[0][1];
  const float l1 = m[1][2] * m[1][2] + m[1][0] * m[1][0] + m[1][1] * m[1][1];
  const double k = sqrt_gc(double((m[2][2] * m[2][2] + m[2][0] * m[2][0] + m[2][1] * m[2][1]) /
                                  (d[2] * d[2] + d[0] * d[0] + d[1] * d[1])));
  m[2][0] = float(k * double(d[0]));
  m[2][1] = float(k * double(d[1]));
  m[2][2] = float(k * double(d[2]));
  auto rescale = [](float r[4], float len2) {
    const double f = sqrt_gc(double(len2 / (r[2] * r[2] + r[0] * r[0] + r[1] * r[1])));
    for (int i = 0; i < 3; ++i) r[i] = float(double(r[i]) * f);
  };
  const float dot = m[1][2] * m[2][2] + m[1][0] * m[2][0] + m[1][1] * m[2][1];  // 8000CA78
  if (std::fabs(double(dot)) <= double(0.8660254f)) {  // 8000ED40
    cross(m[0], m[1], m[2]);
    rescale(m[0], l0);
    cross(m[1], m[2], m[0]);
    rescale(m[1], l1);
  } else {
    cross(m[1], m[2], m[0]);
    rescale(m[1], l1);
    cross(m[0], m[1], m[2]);
    rescale(m[0], l0);
  }
}
// 8000E8A4(m, p): row 2 toward p from the translation (normalized by 8000CB74: a zero length gives 0), 8000D95C.
void point_z_at(float m[4][4], const float p[3]) {
  float d[3] = {p[0] - m[3][0], p[1] - m[3][1], p[2] - m[3][2]};
  const double l = sqrt_gc(double(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
  const double k = 0.0 < l ? double(float(1.0 / l)) : 0.0;
  for (float& c : d) c = float(double(c) * k);
  align_z(m, d);
}

void set_box(Part& p) {
  for (int k = 0; k < 3; ++k) p.box_min[k] = p.m[3][k] - p.r_full, p.box_max[k] = p.m[3][k] + p.r_full;
}

int check(float radius, const float from[3], float move[3], int* plat, float* frac, float n[3]) {
  return TerrainLineCheckR(radius, from, move, plat, frac, n);  // 80059C44(radius, from, move, 0)
}

void push_out(Part& p, const float n[3]) {  // pos -= n x (DAT_8040AE5C +0x9C) x 1.05 (DAT_80199A6C)
  const float d = TerrainLastHitDepth();
  for (int k = 0; k < 3; ++k) p.m[3][k] = p.m[3][k] - n[k] * d * 1.05f;
}

// 80072028(t, p): the look-ahead. The move over t under gravity (cut at the top of an arc), checked at the
// growing radius (phase 1), then the current one, then the shrinking one; a hit sets 0x20000000, the hit point,
// its normal, the time to it (t x the hit fraction) and its platform.
void look_ahead(float t, Part& p) {
  const float vy = p.vel[1];
  float mv[3];
  mv[0] = p.vel[0] * t;
  mv[2] = p.vel[2] * t;
  p.state &= ~kHitAhead;
  const float g = p.gravity * 0.5f;  // DAT_80199A64
  mv[1] = vy * t + g * (t * t);
  p.t_hit = t;
  if (0.0f < vy && mv[1] <= 0.0f) {  // the arc's top within t: up to there
    t = -vy / p.gravity;
    p.t_hit = t;
    mv[1] = vy * t + g * (t * t);
    mv[0] = p.vel[0] * t;
    mv[2] = p.vel[2] * t;
  }
  const float* pos = p.m[3];
  float q[3], n[3] = {0, 1, 0}, frac = 0.0f;
  int plat = -1, h;
  bool hit = false;
  if (((p.state >> 25) & 3) == 1) {
    float rad = p.r_full * ((p.fade + t) / kFadeTime);
    if (p.r_full < rad) rad = p.r_full;
    q[0] = mv[0], q[1] = mv[1], q[2] = mv[2];
    h = check(rad, pos, q, &plat, &frac, n);
    if (!h) return;
    if (TerrainLastHitKind() != 4 && (0.0f < frac || 0.5f < n[1])) hit = true;
    else if (0x10 < h) push_out(p, n);
  }
  if (!hit) {
    p.state &= ~kPhase;
    q[0] = mv[0], q[1] = mv[1], q[2] = mv[2];
    h = check(p.r, pos, q, &plat, &frac, n);
    if (!h) return;
    if (TerrainLastHitKind() == 4 || (frac <= 0.0f && n[1] <= 0.5f)) {
      if (0x10 < h) push_out(p, n);
      const float r2 = p.r_full * ((p.fade - t) / kFadeTime);
      if (r2 <= 0.0f) return;
      p.state = (p.state & ~kPhase) | kPhaseShrink;
      q[0] = mv[0], q[1] = mv[1], q[2] = mv[2];
      h = check(r2, pos, q, &plat, &frac, n);
      if (!h) return;
      if (TerrainLastHitKind() == 4) return;
    }
  }
  p.state |= kHitAhead;
  p.platform = plat;  // 8005A82C
  p.state = (p.state & ~0x8000000u) | (plat != -1 ? 0x8000000u : 0u);
  p.t_hit = p.t_hit * frac;
  for (int k = 0; k < 3; ++k) p.hit[k] = pos[k] + q[k], p.hit_n[k] = n[k];
}

void copy_mtx(float d[4][4], const float s[4][4]) {
  for (int i = 0; i < 4; ++i)
    for (int k = 0; k < 4; ++k) d[i][k] = s[i][k];
}

void stopped(Part& p, std::uint32_t remove_mask) {
  p.state |= kStopped;
  if (p.stop) p.stop(p);
  if ((p.flags & 1) || (p.state & remove_mask)) PartRemove(p, 0);
}

}  // namespace

// DAT_8040AF00 / 8040AF04: this frame's platforms hit by parts with flag 0x80000 (at most 4, the hit's platform as
// a short, +0x1E6). Cleared at init and at each update's start, filled by the update; nothing in the DOL reads them
// (every r13 reference to 8040AF00..AF0B is one of those stores or the count test).
static int g_plat_count = 0;
static std::int16_t g_plat_list[4] = {};

void PartsInit(int n) {  // 80071E9C
  g_plat_count = 0;
  g_parts.assign(n, Part{});
  for (int i = 0; i < n; ++i) g_parts[i].index = i;
  g_cursor = 0;
  EmittersInit();  // (the templates 803D5680 and emitters 803D8280 emptied, no .par file used)
}

void PartsClear() {  // 80074840
  for (std::size_t i = 0; i < g_parts.size(); ++i) g_parts[i] = Part{}, g_parts[i].index = int(i);
  g_cursor = 0;
}

int PartsCount() { return int(g_parts.size()); }

bool crate_trace() {  // (not in the original)
  static const bool on = std::getenv("LSW_TRACE_CRATES") != nullptr;
  return on;
}

// 800D5488 (the crate part's stop: it landed): with its creature (+0xD4), the global effect table's "CRATE_POP"
// (8009587C on DAT_80408F74) burst from the level's table (800958F8, world +0x1B8) and the "CRATE_PART" emitter
// (80074B88 / 80074D14(.., 1)) at the part, the creature placed (+0x40C = 2) and live (+0x20C |= 0x80000), and
// "NegC_Crate" (8006DCD4).
void PartCrateStop(Part& p) {
  Creature* c = p.owner;
  if (!c) return;
  const float* pos = p.m[3];
  const int id = EffectFind(&DebrisGlobalTable(), "CRATE_POP");
  if (id != -1)
    if (const LevelWorld* w = CurrentWorld()) EffectAt(LevelEffects(*w), id, pos);
  const int tmpl = EmitterTemplateFind("CRATE_PART");
  if (tmpl != -1) EmitterStartAt(tmpl, pos, 1);
  c->x40c = 2;
  c->f20c |= 0x80000u;
  SfxPlayName("NegC_Crate", pos);
  if (crate_trace())
    std::fprintf(stderr, "[crate] part %d landed at (%.2f %.2f %.2f): creature %d out (pop %d, emitter %d)\n", p.index, pos[0],
                 pos[1], pos[2], c->index, id, tmpl);
}

namespace {
// 800D5530 (move): the delay runs down; at 0 the filter and the move are dropped (it falls from then on).
void crate_move(float dt, Part& p) {
  p.x1ec -= dt;
  if (0.0f < p.x1ec) return;  // DAT_801A5274
  p.filter = nullptr;
  p.move = nullptr;
}
// 800D5560 (filter): not drawn while the delay runs.
int crate_filter(Part& p) { return 0.0f < p.x1ec ? 0 : 1; }  // DAT_801A5278
}  // namespace

// 800D07B0: the part from template 801BB478 at c's centre (+0x90) raised by height, no velocity, owner c, radii
// 0.1 (DAT_801A504C), gravity -2 (DAT_801A5050), the game special 0xFF (world +0x175C), flags 0x313, move 800D5530,
// stop 800D5488, filter 800D5560, [0x23] = dt. Delay above 0: +0x1EC = delay; else no filter / move, +0x1EC = 0.
Part* CrateDrop(float height, float delay, Creature& c) {
  LevelWorld* w = CurrentWorld();
  if (!w) return nullptr;
  const NuSpecial* sp = &w->specials[0xFF];
  if (!NuSpecialExists(sp)) return nullptr;  // 800130F4
  float m[4][4] = {{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f},
                   {c.mid[0], c.mid[1] + height, c.mid[2], 1.0f}};  // 8000DC80(.., c +0x90): a translation
  static const float zero[3] = {0.0f, 0.0f, 0.0f};  // (80155D54)
  PartDesc d;
  d.mtx = m;
  d.vel = zero;
  d.owner = &c;
  d.r = 0.1f, d.coll_r = 0.1f;
  d.gravity = -2.0f;
  d.special = sp;
  d.x28 = 0;
  d.flags = 0x313;
  d.move = crate_move;
  d.stop = PartCrateStop;
  d.filter = crate_filter;
  d.fade = g_frame_dt;  // DAT_80408E9C
  Part* p = PartAdd(d);  // 80072410
  if (!p) return nullptr;
  if (delay <= 0.0f) {  // DAT_801A5054
    p->filter = nullptr;
    p->x1ec = 0.0f;
    p->move = nullptr;
  } else {
    p->x1ec = delay;
  }
  c.x40c = 3;
  c.f20c &= ~0x80000u;
  if (crate_trace())
    std::fprintf(stderr, "[crate] creature %d (type 0x%X) in a crate %.2f above, delay %.2f (part %d)\n", c.index, c.type, height,
                 delay, p->index);
  return p;
}
Part* PartAt(int i) { return 0 <= i && i < int(g_parts.size()) ? &g_parts[i] : nullptr; }

void PartRemove(Part& p, int why) {  // 80074880
  p.state &= ~kAlive;
  if ((p.flags & 0x20000) && p.fx) DebrisInstStop(*p.fx);  // 8005EB80
  // (The light +0x1C4 (800718FC): no caller sets one.)
  if (p.end_fx != -1) {
    int id = -1;
    DebrisBurstAt(id, p.end_fx, p.m[3], 1);  // 80063E14(&-1, +0x1DC, pos, 1)
  }
  if (p.remove) p.remove(p, why);
}

void PartRollSpinAxes(Part& p) { roll_spin_axes(p); }  // 80074934

Part* PartAdd(const PartDesc& d) {  // 80072410
  if (!(d.x28 != 0 || d.special || d.special_id == -1 || d.special_id == 9999)) return nullptr;
  const int n = int(g_parts.size());
  if (n == 0) return nullptr;
  int skipped = 0;
  auto held = [&](const Part& p) { return (p.state & kAlive) && (p.flags & 0x200); };
  if (held(g_parts[g_cursor]) && 0 < n) {
    do {
      if (++g_cursor == n) g_cursor = 0;
      ++skipped;
    } while (held(g_parts[g_cursor]) && skipped < n);
  }
  if (skipped == n) return nullptr;
  Part& p = g_parts[g_cursor];
  if (p.state & kAlive) {
    if (p.evict) p.evict(p);
    PartRemove(p, 0);
  }
  if (d.mtx) {
    copy_mtx(p.m, d.mtx);
    // The angles of (0, 0, -1) through the matrix (8000C700): +0x11E its yaw, +0x11C minus its pitch.
    float v[3];
    for (int k = 0; k < 3; ++k) v[k] = -d.mtx[2][k];
    const std::uint32_t yaw = NuAtan2D(v[0], v[2]) & 0xFFFF;
    p.ang_y = std::uint16_t(yaw);
    const std::uint32_t a = (0u - yaw) & 0xFFFF;  // 8000C8BC(v, -yaw): z' = z cos - x sin
    const float z = v[2] * NuCos(a) - v[0] * NuSin(a);
    p.ang_x = std::uint16_t((0u - NuAtan2D(v[1], z)) & 0xFFFF);
  } else {
    if (!d.pos) return nullptr;
    for (int i = 0; i < 4; ++i)
      for (int k = 0; k < 4; ++k) p.m[i][k] = i == k ? 1.0f : 0.0f;  // 8000DC80(m, pos)
    for (int k = 0; k < 3; ++k) p.m[3][k] = d.pos[k];
  }
  for (int k = 0; k < 3; ++k) p.start[k] = p.m[3][k];
  p.owner = d.owner, p.target = d.target;
  for (int k = 0; k < 3; ++k) p.vel[k] = d.vel[k];
  p.x1ea = 0xFF;
  p.life = d.life;
  const std::uint32_t old = p.state;  // (an evicted part's other bits stay: 0x800000 among them)
  p.fade = d.fade;
  p.r_full = d.r;
  p.r = d.r * (d.fade / kFadeTime);
  p.coll_r = d.coll_r, p.gravity = d.gravity, p.bounce = d.bounce, p.kill_y = d.kill_y;
  p.special_id = std::int16_t(d.special_id);
  p.flags = d.flags;
  p.state = (old & 0xA9FFFFFFu) | 0x82000000u;
  if (d.lights) {  // [0x25]: its colours, directions and ambient kept, state 0x10000000
    std::memcpy(p.light_col, d.lights->col, sizeof p.light_col);
    std::memcpy(p.light_dir, d.lights->dir, sizeof p.light_dir);
    std::memcpy(p.light_amb, d.lights->amb, sizeof p.light_amb);
    p.state |= 0x10000000u;
  }
  p.special_ptr = d.special;
  p.special = d.special ? *d.special : NuSpecial{};
  p.t_hit = 0.0f;
  p.x13c = d.x28;
  p.state &= 0xD7FFFFFFu;
  set_box(p);
  p.always = d.always, p.move = d.move, p.hit_ground = d.hit_ground, p.collide = d.collide, p.remove = d.remove;
  p.x19c = d.x3c;
  p.alive = d.alive, p.stop = d.stop, p.evict = d.evict, p.filter = d.filter;
  for (int k = 0; k < 3; ++k) p.spin_base[k] = d.spin[k], p.spin[k] = 0;
  p.spin_speed[0] = p.spin_speed[1] = 0;
  if (p.flags & 0x80) roll_spin_axes(p);
  if (p.flags & 0x100000) roll_spins(p);
  if (d.fx == -1) {
    p.fx = d.fx_ptr;
  } else {
    p.fx = &p.fx_inst;
    p.fx_inst = -1;
    DebrisInstStart(p.m[3], p.fx_inst, d.fx);  // 80060120
    DebrisInstPrewarm(0.0f, *p.fx);            // 800608E0(DAT_80199A7C): run in for the record's life
  }
  p.trail_fx[0] = d.trail_a, p.trail_rate[0] = d.rate_a;
  p.trail_fx[1] = d.trail_b, p.trail_rate[1] = d.rate_b;
  p.hit_fx = d.hit_fx, p.sub = d.sub, p.end_fx = d.end_fx;
  // (+0xFC, the age, is not set: a record is zeroed when it dies in 8007373C, but one evicted or removed by the
  // draw keeps its age.)
  copy_mtx(p.prev, p.m);
  p.x1eb = d.x93;
  p.dmg = 1;  // (sth 1 at 80072C8C)
  p.state |= 0x180000u;
  if (++g_cursor == n) g_cursor = 0;
  if (trace())
    std::fprintf(stderr, "[parts] add %d: special %d flags 0x%X at (%.2f %.2f %.2f) v (%.2f %.2f %.2f)\n", p.index,
                 p.special_id, p.flags, p.m[3][0], p.m[3][1], p.m[3][2], p.vel[0], p.vel[1], p.vel[2]);
  return &p;
}

void PartsUpdate(float dt) {  // 8007373C
  EmittersClockAdvance(dt);  // DAT_804088A4
  g_plat_count = 0;  // DAT_8040AF00
  EmittersUpdate(dt);  // 80072D10
  for (Part& p : g_parts) {
    if (!(p.state & kAlive)) continue;
    copy_mtx(p.prev, p.m);
    p.age += dt;
    if (!(p.state & kStopped)) {
      float d2 = dt;
      if (!(p.flags & 0x400)) {
        if (p.t_hit <= dt) {
          if (p.r_full <= p.r) p.state &= ~kPhase;
          else p.state = (p.state & ~kPhaseShrink) | kPhaseGrow;
          if (p.state & kHitAhead) {
            if ((p.flags & 0x80000) && (p.state & 0x8000000u) && g_plat_count < 4) {  // a platform hit: listed
              g_plat_list[g_plat_count++] = std::int16_t(p.platform);
              static const bool trace = std::getenv("LSW_TRACE_PART_PLATFORMS") != nullptr;  // (not in the original)
              if (trace) std::fprintf(stderr, "[parts] part %d hits platform %d (listed %d)\n", p.index, p.platform, g_plat_count);
            }
            if (!(p.flags & 0x100)) {
              d2 = dt - p.t_hit;
              for (int k = 0; k < 3; ++k) p.m[3][k] = p.hit[k];
              // 8005A860(n, v, v): v - 2 (n.v) n.
              const float nv = p.hit_n[0] * p.vel[0] + p.hit_n[1] * p.vel[1] + p.hit_n[2] * p.vel[2];
              for (int k = 0; k < 3; ++k) p.vel[k] = p.vel[k] - 2.0f * nv * p.hit_n[k];
              if (p.flags & 0x80) roll_spin_axes(p);  // new spins at each bounce
              if (p.flags & 0x100000) roll_spins(p);
              p.vel[0] *= p.bounce;
              p.vel[2] *= p.bounce;
              if (0.5f < p.hit_n[1]) {  // DAT_80199AD8: a floor
                p.vel[1] *= p.bounce;
                const float v2 = p.vel[2] * p.vel[2] + p.vel[0] * p.vel[0] + p.vel[1] * p.vel[1];
                if (v2 < 0.1f) stopped(p, 0x8800000u);  // DAT_80408894
                else if (p.state & kBelow) PartRemove(p, 0);
              }
            } else {
              stopped(p, 0x8000000u);
            }
            if (p.hit_fx != -1) {  // a burst turned to the hit normal
              int id = -1;
              float m[4][4];
              identity(m);
              align_y(m, p.hit_n);                     // 8000D874
              DebrisBurstAt(id, p.hit_fx, p.m[3], 1);  // 80063E14
              DebrisInstSetMatrix(id, m);              // 800645CC
            }
            if (p.sub != -1) EmitterStartAt(p.sub, p.m[3], 1);  // 80074D14
            if (p.hit_ground) p.hit_ground(p);
          }
          look_ahead(0.1f, p);  // DAT_80408890
          if ((p.state & kHitAhead) && p.t_hit <= d2) d2 = 0.0f;
        }
        p.t_hit -= d2;
      }
      if (0.0f < d2) {
        if (!p.move) {
          p.m[3][0] = p.vel[0] * d2 + p.m[3][0];
          p.m[3][1] = p.vel[1] * d2 + p.m[3][1];
          p.vel[1] = p.gravity * d2 + p.vel[1];
          p.m[3][2] = p.vel[2] * d2 + p.m[3][2];
        } else {
          p.move(d2, p);
        }
      }
      if (!(p.state & kBelow) && p.kill_y != kNone && p.m[3][1] < p.kill_y) p.state |= kBelow;
      set_box(p);
      const std::uint32_t phase = (p.state >> 25) & 3;
      if (phase == 1) {
        p.fade += dt;
        p.r = p.r_full * (p.fade / kFadeTime);
        if (p.r_full < p.r) p.r = p.r_full, p.state &= ~kPhase;
      } else if (phase == 2) {
        p.fade -= dt;
        if (0.0f < p.fade) p.r = p.r_full * (p.fade / kFadeTime);
        else PartRemove(p, 0);
      }
      if (p.flags & 0x80) {  // two turns about the part's own axes
        for (int k = 0; k < 2; ++k) {
          const int a = int(double(float(p.spin_speed[k])) * double(dt));
          if (p.spin_axis[k] == 2) turn_y(p.m, a);       // 8000E498
          else if (p.spin_axis[k] == 1) turn_x(p.m, a);  // 8000E318
          else if (p.spin_axis[k] == 3) turn_z(p.m, a);  // 8000E608
        }
      }
      if (p.flags & 0x100000) {
        if (p.spin[0] != 0) turn_x(p.m, int(double(float(p.spin[0])) * double(dt)));
        if (p.spin[1] != 0) turn_y(p.m, int(double(float(p.spin[1])) * double(dt)));
        if (p.spin[2] != 0) turn_z(p.m, int(double(float(p.spin[2])) * double(dt)));
      }
      if (p.flags & 0x800) {  // its axes along -velocity: an identity pointed (8000E8A4), rows 0-2 copied (8000759C)
        float m[4][4];
        identity(m);  // 8000DC10
        const float back[3] = {-p.vel[0], -p.vel[1], -p.vel[2]};
        point_z_at(m, back);
        for (int r = 0; r < 3; ++r)
          for (int k = 0; k < 4; ++k) p.m[r][k] = m[r][k];
      }
    }
    if (p.state & kAlive) {
      if ((p.flags & 2) && p.collide) p.collide(p);
      if (p.state & kAlive) {
        if (p.alive) p.alive(p);
        if (0.0f < p.life) {
          p.life -= dt;
          if (p.life <= 0.0f) PartRemove(p, 0);
        }
      }
    }
    if ((p.flags & 0x20000) && p.fx) {  // the carried instance follows, turned along -velocity
      float m[4][4];
      identity(m);
      const float back[3] = {-p.vel[0], -p.vel[1], -p.vel[2]};
      point_y_at(m, back);                                       // 8000E830
      DebrisInstSetMatrix(*p.fx, m);                             // 800645CC
      DebrisInstSetOrigin(p.m[3][0], p.m[3][1], p.m[3][2], *p.fx);  // 80064830
      if (p.flags & 0x1000) DebrisInstClear274(*p.fx);           // 80063D78
    }
    if (p.flags & 0x40000) {  // the trails, not once stopped with flag 0x200000, never with 0x1000
      for (int k = 0; k < 2; ++k) {
        if (!(p.flags & 0x40000) || p.trail_fx[k] == -1) continue;
        if ((p.flags & 0x200000) && (p.state & kStopped)) continue;
        if (p.flags & 0x1000) continue;
        DebrisTrailSpawn(dt, p.trail_fx[k], p.m[3], int(p.trail_rate[k]), 0, 0, nullptr);  // 800641F8
      }
    }
    // (The light +0x1C4 (80071AEC): no caller sets one.)
    if (p.always) p.always(p);
    if (!(p.state & kAlive)) {
      PartRemove(p, 0);
      const int i = p.index;
      p = Part{};
      p.index = i;
    }
  }
}

void PartsDraw(bool menu) {  // 80074374
  for (Part& p : g_parts) {
    if (!(p.state & kAlive) || (p.flags & 0x1000)) continue;
    if (p.filter && p.filter(p) == 0) continue;
    if (p.state & 0x10000000u) {  // its lights (8002D9E8 / 8002DAD0)
      NuLightSetDirectional(p.light_dir[0], p.light_col[0], p.light_dir[1], p.light_col[1], p.light_dir[2],
                            p.light_col[2]);
      NuLightSetAmbient(p.light_amb);
    }
    p.state &= ~kDrawn;
    const bool drawn = p.special_ptr && NuSpecialDraw(p.special, p.m) != 0;  // 80013070
    if (drawn) p.state |= kDrawn | 0x200000u;
    else if (!menu && (!(p.flags & 0x10) || (p.state & kBelow))) PartRemove(p, 0);
  }
}

void PartScatterVelocity(float scale, float out[3], const float* normal) {  // 800B8BD4
  if (!normal) {
    const float k = 1.5259022e-05f;  // DAT_801A1950 (1 / 65535)
    const float r1 = float(GameRand()) * k, r2 = float(GameRand()) * k, r3 = float(GameRand()) * k;
    out[0] = (r1 + r1) - 1.0f;
    out[1] = r2 + 1.0f;
    out[2] = (r3 + r3) - 1.0f;
    return;
  }
  std::uint16_t a = 0, b = 0;
  CreatureFloorAngles(normal, a, b);  // 800CFD80: DAT_8040B05C / DAT_8040B05E
  const int spread = 30;              // DAT_804091F4
  const int iv = 0xFFFF / (int((std::uint32_t(spread) << 17) | 0x10000) / 360) + 1;
  const int s3 = (spread << 16) / 360;
  const int r1 = int(GameRand()), r2 = int(GameRand());
  float v[3] = {0.0f, 1.0f, 0.0f};  // 801D597C
  {  // 8000C934 (about z): x' = x c - y s, y' = x s + y c
    const std::uint32_t ang = std::uint32_t(std::int16_t(b) + (std::int16_t(r1 / iv) - std::int16_t(s3))) & 0xFFFF;
    const float c = NuCos(ang), s = NuSin(ang);
    const float x = v[0] * c - v[1] * s, y = v[0] * s + v[1] * c;
    v[0] = x, v[1] = y;
  }
  {  // 8000C844 (about x): y' = y c - z s, z' = z c + y s
    const std::uint32_t ang = std::uint32_t(std::int16_t(a) + (std::int16_t(r2 / iv) - std::int16_t(s3))) & 0xFFFF;
    const float c = NuCos(ang), s = NuSin(ang);
    const float y = v[1] * c - v[2] * s, z = v[2] * c + v[1] * s;
    v[1] = y, v[2] = z;
  }
  for (int k = 0; k < 3; ++k) out[k] = v[k] * scale;  // 8000CA1C
}

namespace {

// 800B8DD0(5, -2.5, p, c, 0, kind): a part blocked by c. Its matrix, flags, owner, radius and special id are
// copied, it is removed (remove(p, 0)), and with a 5th argument a new part flies back at the owner (800B9164 passes
// 0: never here). Then c: state 0x1C picks a new block anim (80103DC0), rumble 0.75 (800ABFCC, DAT_801A1974),
// the camera shake 800AFFD8(-0.2, 803E0118) (not ported), and with kind != -1 the saber sparks (800F1220).
void part_blocked(Part& p, Creature& c, int kind) {
  PartRemove(p, 0);
  if (c.ai.state == 0x1C) CreaturePickBlockAnim(c);  // 80103DC0
  CreatureRumble(&c, 0.75f);
  GameCameraShake(-0.2f, 0, nullptr);  // 800AFFD8 (DAT_801A1978)
  if (kind != -1) CreatureSaberSparks(c);  // 800F1220
}

// 800B9164's damage branch (parts without flag 0x40; the Force throw's 0x839B): c's middle (+0x90) in the
// ellipsoid of radius +0xE4 + c's (+0xBC across, +0x1F0 up; 800CFEE8) -> remove(p, 1), then with flag 8 (and c a
// player, or no flag 0x800000): in states 0xD / 0x1C blocked (800B8DD0 with kind: type 0x75 800AC534's first value,
// 0x4A 1 for block anim 0x1D else 2, else info +0xE4); else the shake 800AFFD8(0.2) (not ported), the
// special cancel 801261FC(c, 0), and a hit: deka shield up (+0x6AC 1) 800D4810(owner, c, +0x7D6); in state 0x24
// (800D5408) the owner's and c's rumble 0.5; else 800D407C(owner unless flag 0x10000, c, +0x1E8) -> 2: 800D4F18
// (empty), else the owner's rumble 0.5. Last a live c (+0x28F 0, no +0x20C 0x40000000) is pushed along the part's
// flat direction (+0x80 normalised) by info +0x18, or info +0x10 x 0.25 in play type 2 (DAT_801A1988).
void part_damage(Part& p, Creature& c) {
  const float r = p.coll_r;
  const float rr = r + c.radius, ry = r + c.box_h;  // +0xBC / +0x1F0 (800B9164)
  float dy = c.mid[1] - p.m[3][1];
  if (rr != ry) dy *= rr / ry;
  const float dx = c.mid[0] - p.m[3][0], dz = c.mid[2] - p.m[3][2];
  if (!(dz * dz + dx * dx + dy * dy <= rr * rr)) return;  // 800CFEE8
  // Test hook (not in the original): LSW_PART_BLOCK=1 puts a player in the block state 0xD before the test.
  static const bool force_block = std::getenv("LSW_PART_BLOCK") != nullptr;
  if (force_block && c.player >= 0) c.ai.state = 0xD;
  PartRemove(p, 1);
  const std::uint32_t f = p.flags;
  Creature* o = p.owner;
  if ((f & 8) && ((c.f20c & 0x1000000u) || !(f & 0x800000u))) {
    const int st = c.ai.state;
    if (st == 0xD || st == 0x1C) {
      int kind = -1;
      if (c.type == 0x75) kind = CreatureAttackValues(0x75, (c.f28 & 0x40000u) != 0).kind;  // 800AC534
      else if (c.type == 0x4A) kind = c.ai.x796 != 0x1D ? 2 : 1;
      else kind = std::int8_t(c.chr->info()->raw[0xE4]);
      if (trace())
        std::fprintf(stderr, "[parts] %d blocked by creature %d (state 0x%X, kind %d)\n", p.index, c.index, st, kind);
      part_blocked(p, c, kind);  // 800B8DD0(DAT_80409714 5, DAT_80409710 -2.5, p, c, 0, kind)
    } else {
      GameCameraShake(0.2f, 0, nullptr);  // 800AFFD8 (DAT_801A197C)
      CreatureSpecialCancel(c, 0);  // 801261FC
      int res = -1;
      if (c.ai.x6ac == 1.0f) {
        CreatureShieldHit(o, c, c.ai.x7d6);  // 800D4810
      } else if (st != 0x24) {           // 800D5408
        res = CreatureTakeHit((f & 0x10000) ? nullptr : o, c, p.dmg);  // 800D407C
        if (res != 2 && o) CreatureRumble(o, 0.5f);  // (2: 800D4F18, empty)
      } else {
        CreatureRumble(o, 0.5f);
        CreatureRumble(&c, 0.5f);
      }
      if (trace())
        std::fprintf(stderr, "[parts] %d hits creature %d (state 0x%X): result %d\n", p.index, c.index, st, res);
    }
  }
  if (!c.dead && !(c.f20c & 0x40000000u)) {
    const std::uint8_t* info = c.chr->info()->raw;
    const float push = c.ai.move_type == 2 ? bef32(info + 0x10) * 0.25f : bef32(info + 0x18);
    float d[3];
    const float l = std::sqrt(p.vel[0] * p.vel[0] + p.vel[1] * p.vel[1] + p.vel[2] * p.vel[2]);
    for (int k = 0; k < 3; ++k) d[k] = l > 0.0f ? p.vel[k] / l : 0.0f;  // 8000CB74
    c.vel[0] += d[0] * push;
    c.vel[2] += d[2] * push;
  }
}

}  // namespace

void PartBlockedBy(Part& p, Creature& c, int kind) { part_blocked(p, c, kind); }  // 800B8DD0(5, -2.5, p, c, 0, kind)

void PartCollideCreatures(Part& p) {  // 800B9164
  const float r = p.coll_r;
  const float x = p.m[3][0], y = p.m[3][1], z = p.m[3][2];
  for (int i = 0; i < CreatureCount(); ++i) {
    Creature* c = CreatureAt(i);
    if (!c) continue;
    if ((c->f20c & 0x80080000u) != 0x80080000u || c->dead) continue;
    const std::uint32_t f = p.flags;
    if ((f & 0x4000) && std::int8_t(p.x1eb) == c->type) continue;
    if (!(f & 0x8000) && p.owner == c) continue;
    if (c->ai.x7b0 & 0x4000000u) continue;
    if ((f & 4) && !(c->f20c & 0x1000000u)) continue;
    if (!(x - r <= c->box_max[0] && c->box_min[0] <= x + r && y - r <= c->box_max[1] && c->box_min[1] <= y + r &&
          z - r <= c->box_max[2] && c->box_min[2] <= z + r))
      continue;
    if (!(f & 0x40)) {
      part_damage(p, *c);
      continue;
    }
    const int sp = p.special_id;
    bool take = (p.state & kStopped) != 0;
    if (!take) {
      if (sp == 0xE8) {
        // (Outside a vehicle area, DAT_8040AFB8, only a player missing hit points.)
        take = 0.5f <= p.age && (AreaFlag1() || (0 < c->x1085 && int(c->x1085) < int(std::uint8_t(c->x1084))));  // DAT_801A1984
      } else {
        take = float(p.index % 11) * 0.05f + 0.75f <= p.age;  // DAT_801A1998 / DAT_801A199C
      }
    }
    if (!take) continue;
    if (trace())
      std::fprintf(stderr, "[parts] %d (special %d) taken by creature %d (player %d), age %.2f\n", p.index, sp,
                   c->index, c->player, p.age);
    if (sp == 0xE8) {
      PickupHeartTakenAt(*c, p.m[3]);  // 8013E8F8
    } else {
      PickupStudsTakenAt(p.m[3], sp == 0xDC ? 0 : sp == 0xE0 ? 1 : 2, *c);  // 8013DF98
    }
    PartRemove(p, 2);  // (the loop goes on: a second creature in reach takes it too, as in the original)
  }
}

}  // namespace lsw
