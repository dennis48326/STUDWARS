// nu2api nu3d/nuportal_gen.c (80130664) and the TROP block (8013F7A0) (port). See nuportal.hpp.
#include "nu2/nuportal.hpp"

#include "tot/port.hpp"
#include "nu2/nudlist.hpp"
#include "nu2/numemfile.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace tot {

namespace {

std::int32_t s32(const std::uint8_t* p) { return std::int32_t(be32(p)); }
std::int16_t s16(const std::uint8_t* p) { return std::int16_t(be16(p)); }

// n . p + d with the original's order (p.z first).
float side(const std::uint8_t* plane, const float p[3]) {
  return p[2] * bef32(plane + 8) + p[0] * bef32(plane) + p[1] * bef32(plane + 4) + bef32(plane + 12);
}

constexpr float kInside = 0.0f;  // DAT_LSW1 80190A24

void overlap(int line) {  // ngc_obj.c: the "Overlapping portal rooms!" error
  std::fprintf(stderr, "[nuportal] Overlapping portal rooms! (line 0x%X)\n", line);
}

}  // namespace

void NuPortalSetRead(NuMemFile& fh, NuPortalSet& ps) {  // 8013F7A0 ("Reading Portal set...", line 0x49C)
  fh.readInt();
  ps.portal_count = fh.readShort();  // +0x88
  ps.room_count = fh.readShort();    // +0x90
  ps.list_a_count = fh.readShort();  // +0x98
  ps.plane_count = fh.readShort();   // +0xA0
  ps.vert_count = fh.readShort();    // +0xA8
  ps.list_b_count = fh.readShort();  // +0xB0
  // (+0x100 = 0x100.)
  ps.list_a = fh.addr();
  fh.seek(ps.list_a_count * 2, 1);
  ps.planes = fh.addr();
  fh.seek(ps.plane_count * 16, 1);
  ps.list_b = fh.addr();
  fh.seek(ps.list_b_count * 2, 1);
  ps.verts = fh.addr();
  fh.seek(ps.vert_count * 12, 1);
  ps.rooms = fh.addr();
  fh.seek(ps.room_count * 0x18, 1);
  ps.portals = fh.addr();
  fh.seek(ps.portal_count * 0x20, 1);
  // (The original turns the indices into pointers here: portal +0x10 -> verts, room +0x00 -> list_a, +0x04 ->
  // planes, +0x08 -> list_b. The port reads them as indices.)
}

int NuPortalRoomOfPoint(const NuPortalSet& ps, const float p[3]) {  // 80130664
  // local_30: 4 shorts in the original. A third overlapping room writes [2], a fourth [3]; the port has
  // room for more and logs.
  std::int16_t cand[8] = {};
  int found = 0;
  for (int r = 0; r < ps.room_count; ++r) {
    const std::uint8_t* room = ps.rooms + r * 0x18;
    const int n = room[0x0E];
    float d = kInside;
    const std::uint8_t* planes = ps.planes + s32(room + 4) * 16;
    for (int j = 0; j < n; ++j) {
      d = side(planes + j * 16, p);
      if (kInside < d) break;
    }
    if (kInside < d) continue;
    // (Read before the new entry goes in: the break test below sees cand[1]'s old value.)
    const std::uint8_t* a = ps.rooms + cand[0] * 0x18;
    const std::uint8_t* b = ps.rooms + cand[1] * 0x18;
    if (found == 2) {
      if (a[0x14] == b[0x14]) overlap(0x20F);
      if (a[0x14] < b[0x14]) {
        if (s32(a + 0x10) >= 0) overlap(0x214);
        cand[0] = std::int16_t(r);
      } else {
        if (s32(b + 0x10) >= 0) overlap(0x21B);
        cand[1] = std::int16_t(r);
      }
    }
    if (found >= 8) {
      std::fprintf(stderr, "[nuportal] point in %d rooms (past the original's array)\n", found + 1);
      break;
    }
    cand[found] = std::int16_t(r);
    ++found;
    if (found == 2 && s32(a + 0x10) >= 0 && s32(b + 0x10) >= 0) break;
  }
  if (found == 1) return cand[0];
  if (found == 0) return -1;
  // Two rooms: the portal in both lists, and the point's side of it.
  const std::uint8_t* a = ps.rooms + cand[0] * 0x18;
  const std::uint8_t* b = ps.rooms + cand[1] * 0x18;
  const std::uint8_t* la = ps.list_b + s32(a + 8) * 2;
  const std::uint8_t* lb = ps.list_b + s32(b + 8) * 2;
  for (int i = 0; i < a[0x0F]; ++i) {
    const int pi = s16(la + i * 2);
    for (int j = 0; j < b[0x0F]; ++j) {
      if (pi != s16(lb + j * 2)) continue;
      const std::uint8_t* portal = ps.portals + pi * 0x20;
      return kInside <= side(portal, p) ? s16(portal + 0x18) : s16(portal + 0x16);
    }
  }
  return -1;
}

// ---- The portal walk (80131A88 and its helpers) ----

namespace {

std::uint8_t g_items[0x271] = {};  // DAT_LSW1 80340588: one bit per scene item (5000)
int g_stack = 0;                   // DAT_8040A328 - LSW1 8020D900: the frustum stack used (80131DD0 resets it)
constexpr int kStackEnd = 0x8020E8F4 - 0x8020D900;  // DAT_8040A32C
bool g_portals_off = std::getenv("TOT_NO_PORTALS") != nullptr;
const bool g_portals_off_env = g_portals_off;
const bool g_trace = std::getenv("TOT_TRACE_PORTALS") != nullptr;

using Plane = std::array<float, 4>;
Plane g_near = {};  // LSW1 803145D0: the forward axis through the eye (set by the walk when the eye is in a room)

struct Walk {
  NuPortalSet& ps;
  const NuPortalItems& items;
  float axes[3][3];  // the camera matrix's rows (LSW1 8020D898: right, up, forward)
  float eye[3];      // LSW1 8020D8C8 / LSW1 8020D8E8 (DAT_LSW1 80313298)
  float tan_x, tan_y;      // the record's tan(fov / 2) / aspect and tan(fov / 2) (80130D68)
  float near_z, far_z;     // (LSW1 801B1778's z row, the box's third value only)
  float view[4][4];        // LSW1 801B1638
  int depth_max = 0x100;   // scene +0x100
};

float dot_plane(const Plane& p, const float v[3]) { return p[2] * v[2] + p[0] * v[0] + p[1] * v[1] + p[3]; }
const std::uint8_t* room_rec(const NuPortalSet& ps, int r) { return ps.rooms + r * 0x18; }
const std::uint8_t* portal_rec(const NuPortalSet& ps, int i) { return ps.portals + i * 0x20; }
void point(const NuPortalSet& ps, const std::uint8_t* portal, int i, float out[3]) {
  const std::uint8_t* v = ps.verts + (s32(portal + 0x10) + i) * 12;
  out[0] = bef32(v), out[1] = bef32(v + 4), out[2] = bef32(v + 8);
}
Plane file_plane(const std::uint8_t* p) { return {bef32(p), bef32(p + 4), bef32(p + 8), bef32(p + 12)}; }

void fail(int line, const char* what) {  // ngc_obj.c's error (LSW1 8000995C: the console stops)
  static int n = 0;
  if (n++ < 8) std::fprintf(stderr, "[nuportal] %s (line 0x%X)\n", what, line);
}

// 8012FF68: a frustum of count planes on the stack, added to the scene's list.
int alloc(Walk& w, int count) {
  g_stack = ((g_stack + 0xF) & ~0xF) + 0xA0;
  if (kStackEnd <= g_stack) fail(0xDD, "Portal frustrum stack overflow!");
  g_stack += count * 0x10;
  if (kStackEnd <= g_stack) fail(0xE3, "Portal frustrum stack overflow!");
  NuPortalFrustum f;
  f.planes.resize(std::size_t(count));
  w.ps.view.frusta.push_back(std::move(f));
  if (0xF < int(w.ps.view.frusta.size())) fail(0xEB, "Portal max frustra exceeded!");
  return int(w.ps.view.frusta.size()) - 1;
}

// 8011CB60 x LSW1 801B1778: a point on the screen (x / y in -1..1 at its edges).
void project(const Walk& w, const float p[3], float out[3]) {
  float v[3];
  for (int k = 0; k < 3; ++k) v[k] = p[2] * w.view[2][k] + p[0] * w.view[0][k] + p[1] * w.view[1][k] + w.view[3][k];
  const float inv = 1.0f / v[2];  // (w = z: LSW1 801B17B8's [2][3] = 1)
  const float n = w.near_z, f = w.far_z;
  out[0] = v[0] / w.tan_x * inv;  // ([0][0] = aspect x cot)
  out[1] = v[1] / w.tan_y * inv;  // ([1][1] = cot)
  out[2] = ((f + n) / (f - n) * v[2] + (f * -2.0f * n) / (f - n)) * inv;
}

void vmax(float o[3], const float a[3]) {  // 8011CFF0
  for (int k = 0; k < 3; ++k) o[k] = o[k] <= a[k] ? a[k] : o[k];
}
void vmin(float o[3], const float a[3]) {  // 8011D048
  for (int k = 0; k < 3; ++k) o[k] = a[k] <= o[k] ? a[k] : o[k];
}
void clamp_box(float v[3]) {  // 8011D048 x LSW1 801B0ED8 (1, 1, 1), then 8011CFF0 x LSW1 801B0EE4 (-1, -1, -1)
  const float one[3] = {1, 1, 1}, minus[3] = {-1, -1, -1};
  vmin(v, one);
  vmax(v, minus);
}

// 80130974(sphere, f): 0 when the sphere is outside a plane (or behind the eye's plane LSW1 803145D0), 1 inside
// all of them, else 2.
int sphere_test(const float s[4], const NuPortalFrustum& f) {
  int inside = 0;
  for (const Plane& p : f.planes) {
    const float d = dot_plane(p, s);
    if (d < -s[3]) return 0;
    if (s[3] < d) ++inside;
  }
  const float d = dot_plane(g_near, s);
  if (d < -s[3]) return 0;
  if (s[3] < d) ++inside;
  return inside == int(f.planes.size()) + 1 ? 1 : 2;
}

// 80130A58(min, max, planes, n): 0 when all 8 corners are outside one plane, 1 all inside, else 2.
int box_test(const float mn[3], const float mx[3], const NuPortalFrustum& f) {
  int in = 0;
  for (const Plane& p : f.planes) {
    int out = 0;
    for (int c = 0; c < 8; ++c) {
      const float v[3] = {(c & 1) ? mx[0] : mn[0], (c & 2) ? mx[1] : mn[1], (c & 4) ? mx[2] : mn[2]};
      if (0.0f <= dot_plane(p, v)) ++in;  // (DAT_LSW1 80190A28)
      else ++out;
    }
    if (out == 8) return 0;
  }
  return in == int(f.planes.size()) * 8 ? 1 : 2;
}

// 80130D68(min, max, room): the four planes through the eye at the screen box's edges (x by tan / aspect,
// y by tan), turned into the world (8011AF84 x the camera matrix) through the eye.
int view_frustum(Walk& w, const float mn[3], const float mx[3], int room) {
  const int i = alloc(w, 4);
  NuPortalFrustum& f = w.ps.view.frusta[std::size_t(i)];
  for (int k = 0; k < 3; ++k) f.mn[k] = mn[k], f.mx[k] = mx[k];
  f.room = room;
  auto inv = [](float a) {  // 1 / 8011F4AC(a^2 + 1)
    return float(1.0 / double(float(std::sqrt(double(float(double(a) * double(a) + 1.0))))));
  };
  Plane cam[4];
  {  // +0x00: the right edge
    const float a = w.tan_x * mx[0], s = inv(a);
    cam[0] = {-s, 0.0f, a * s, 0.0f};
  }
  {  // +0x10: the left edge
    const float a = w.tan_x * mn[0], s = inv(a);
    cam[1] = {s, 0.0f, -a * s, 0.0f};
  }
  {  // +0x20: the bottom
    const float a = w.tan_y * mn[1], s = inv(a);
    cam[2] = {0.0f, s, -a * s, 0.0f};
  }
  {  // +0x30: the top
    const float a = w.tan_y * mx[1], s = inv(a);
    cam[3] = {0.0f, -s, a * s, 0.0f};
  }
  for (int p = 0; p < 4; ++p) {
    Plane& o = f.planes[std::size_t(p)];
    for (int k = 0; k < 3; ++k) o[k] = cam[p][2] * w.axes[2][k] + cam[p][0] * w.axes[0][k] + cam[p][1] * w.axes[1][k];
    o[3] = -(w.eye[2] * o[2] + w.eye[0] * o[0] + w.eye[1] * o[1]);
  }
  return i;
}

// 80131028(portal, f, scene, room, other): 0 when the portal faces away (only into a room of higher rank)
// or all its points are outside one of f's planes; 1 all inside; 2 partly.
int portal_test(const Walk& w, const std::uint8_t* portal, const NuPortalFrustum& f, int room, int other) {
  const NuPortalSet& ps = w.ps;
  const Plane pl = file_plane(portal);
  if (room_rec(ps, room)[0x14] < room_rec(ps, other)[0x14]) {
    const float d = dot_plane(pl, w.eye);  // (DAT_LSW1 8020D8E8: the eye)
    if ((s16(portal + 0x18) == room && d < 0.0f) || (s16(portal + 0x16) == room && 0.0f < d)) return 0;
  }
  const int n = s16(portal + 0x14);
  int in = 0;
  for (const Plane& p : f.planes) {
    int out = 0;
    for (int i = 0; i < n; ++i) {
      float v[3];
      point(ps, portal, i, v);
      if (dot_plane(p, v) < 0.0f) ++out;  // (DAT_LSW1 80190A3C)
      else ++in;
    }
    if (out == n) return 0;
  }
  return in == int(f.planes.size()) * n ? 1 : 2;
}

// The portal's points projected: their box clamped to the screen (+0x84 min, +0x90 max).
void portal_box(const Walk& w, const std::uint8_t* portal, float mn[3], float mx[3]) {
  const int n = s16(portal + 0x14);
  float v[3];
  point(w.ps, portal, 0, v);
  project(w, v, mx);
  for (int k = 0; k < 3; ++k) mn[k] = mx[k];
  for (int i = 1; i < n; ++i) {
    float q[3];
    point(w.ps, portal, i, v);
    project(w, v, q);
    vmax(mx, q);
    vmin(mn, q);
  }
  clamp_box(mx);
  clamp_box(mn);
}

// 8013145C(portal, room): a frustum of the planes through the eye and each edge of the portal (facing in:
// from the side of the portal the eye is on), its box the portal's on the screen.
int portal_frustum(Walk& w, const std::uint8_t* portal, int room) {
  const int n = s16(portal + 0x14);
  const int i = alloc(w, n);
  NuPortalFrustum& f = w.ps.view.frusta[std::size_t(i)];
  f.room = room;
  const bool front = 0.0f <= dot_plane(file_plane(portal), w.eye);  // (DAT_LSW1 80190A44)
  for (int k = 0; k < n; ++k) {
    float p0[3], p1[3];
    point(w.ps, portal, k, p0);
    point(w.ps, portal, (k + 1) % n, p1);
    const float a[3] = {w.eye[0] - p0[0], w.eye[1] - p0[1], w.eye[2] - p0[2]};  // 8011F61C
    const float b[3] = {w.eye[0] - p1[0], w.eye[1] - p1[1], w.eye[2] - p1[2]};
    float c[3] = {a[1] * b[2] - b[1] * a[2], a[2] * b[0] - b[2] * a[0], a[0] * b[1] - b[0] * a[1]};  // 8011F640
    const double l = double(float(std::sqrt(double(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]))));  // 8011D0C4
    if (0.0 < l) {
      const double s = float(1.0 / l);
      for (float& x : c) x = float(double(x) * s);
    }
    const float d = c[2] * w.eye[2] + c[0] * w.eye[0] + c[1] * w.eye[1];
    Plane& o = f.planes[std::size_t(k)];
    if (front) o = {-c[0], -c[1], -c[2], d};
    else o = {c[0], c[1], c[2], -d};
  }
  portal_box(w, portal, f.mn, f.mx);
  return i;
}

// 801311AC(portal, other's room, other, f, out): a portal partly in f. 0 when no point is in front of the
// eye; 4 when some are (the walk goes on with f itself); else its screen box cut by f's: none left = 0, else
// a new screen-box frustum (80130D68) into other = 1.
int portal_clip(Walk& w, const std::uint8_t* portal, int other, int f_index, int* out) {
  const int n = s16(portal + 0x14);
  int ahead = 0;
  for (int i = 0; i < n; ++i) {
    float v[3];
    point(w.ps, portal, i, v);
    if (0.0f < dot_plane(g_near, v)) ++ahead;  // (DAT_LSW1 80190A40)
  }
  if (ahead == 0) return 0;
  if (ahead != n) return 4;
  float mn[3], mx[3];
  portal_box(w, portal, mn, mx);
  const NuPortalFrustum& f = w.ps.view.frusta[std::size_t(f_index)];
  if (mx[0] <= f.mn[0] || mx[1] <= f.mn[1] || f.mx[0] <= mn[0] || f.mx[1] <= mn[1]) return 0;
  if (f.mn[0] >= mn[0]) mn[0] = f.mn[0];
  if (mn[1] <= f.mn[1]) mn[1] = f.mn[1];
  if (f.mx[0] <= mx[0]) mx[0] = f.mx[0];
  if (f.mx[1] <= mx[1]) mx[1] = f.mx[1];
  *out = view_frustum(w, mn, mx, other);  // (80130440 before it: the debug lines, DAT_80407C90 = 0)
  return 1;
}

void mark(int item) {
  if (unsigned(item) >= sizeof g_items * 8) {
    fail(0, "item past DAT_LSW1 80340588");
    return;
  }
  g_items[item >> 3] |= std::uint8_t(1 << (item & 7));
}
bool marked(int item) { return unsigned(item) < sizeof g_items * 8 && (g_items[item >> 3] >> (item & 7)) & 1; }

// 80150230 (the camera's room: every item) / 8015005C (the others: the always-seen ones (PSID +0x88), else
// the bounds' sphere in f, or partly in it and the box too).
void mark_items(Walk& w, int room, int f_index, bool all) {
  const std::uint8_t* r = room_rec(w.ps, room);
  const int n = s16(r + 0x0C);
  const std::uint8_t* list = w.ps.list_a + s32(r) * 2;
  for (int i = 0; i < n; ++i) {
    const int item = std::uint16_t(s16(list + i * 2));
    if (all) {
      mark(item);
      continue;
    }
    if (w.items.always && ((w.items.always[item >> 3] >> (item & 7)) & 1)) {
      mark(item);
      continue;
    }
    if (marked(item)) continue;
    const NuPortalFrustum& f = w.ps.view.frusta[std::size_t(f_index)];
    const std::uint8_t* sp = w.items.spheres + item * 16;
    const float s[4] = {bef32(sp), bef32(sp + 4), bef32(sp + 8), bef32(sp + 12)};
    const int t = sphere_test(s, f);
    if (t == 1) {
      mark(item);
    } else if (t == 2) {
      const std::uint8_t* b = w.items.boxes + item * 32;
      const float mn[3] = {bef32(b), bef32(b + 4), bef32(b + 8)}, mx[3] = {bef32(b + 16), bef32(b + 20), bef32(b + 24)};
      if (box_test(mn, mx, f)) mark(item);
    }
  }
}

// 80131750(scene, f, room, from, depth): room seen through f; its items marked; each of its portals (not
// back to from) in view leads on with a narrower frustum.
void walk_room(Walk& w, int f_index, int room, int from, int depth) {
  mark_items(w, room, f_index, room == w.ps.view.camera_room);
  w.ps.view.seen[std::size_t(room)] = 1;  // (+0x10 |= 0x20000000)
  if (w.depth_max <= depth) return;
  const std::uint8_t* r = room_rec(w.ps, room);
  const std::uint8_t* list = w.ps.list_b + s32(r + 8) * 2;
  for (unsigned k = 0; k < r[0x0F]; ++k) {
    const std::uint8_t* portal = portal_rec(w.ps, s16(list + k * 2));
    int other = s16(portal + 0x16);
    if (other == room) other = s16(portal + 0x18);
    if (other == from) continue;
    const int t = portal_test(w, portal, w.ps.view.frusta[std::size_t(f_index)], room, other);
    if (t == 1) {
      // (80130040: debug lines, DAT_80407C90 = 0.)
      const int nf = portal_frustum(w, portal, other);
      walk_room(w, nf, other, room, depth + 1);
    } else if (t == 2) {
      int nf = -1;
      const int u = portal_clip(w, portal, other, f_index, &nf);
      if (u == 1) {
        walk_room(w, nf, other, room, depth + 1);
      } else if (u == 4) {
        const int copy = alloc(w, int(w.ps.view.frusta[std::size_t(f_index)].planes.size()));
        NuPortalFrustum& c = w.ps.view.frusta[std::size_t(copy)];
        const NuPortalFrustum& f = w.ps.view.frusta[std::size_t(f_index)];
        c.planes = f.planes;
        for (int k2 = 0; k2 < 3; ++k2) c.mn[k2] = f.mn[k2], c.mx[k2] = f.mx[k2];
        c.room = other;  // (+0x9E)
        walk_room(w, copy, other, room, depth + 1);
      }
    }
  }
}

}  // namespace

bool NuPortalsOff() { return g_portals_off; }
void NuPortalsSetOff(bool off) { g_portals_off = off || g_portals_off_env; }  // (PC aid)

void NuPortalAllItems() { std::memset(g_items, 0xFF, sizeof g_items); }  // 80150298

bool NuPortalItemSeen(int item) { return marked(item); }

int NuPortalWalk(NuPortalSet& ps, const NuPortalItems& items, const NuDlCamera& cam) {
  g_stack = 0;  // 80131DD0
  // (80150288: the scene's +0x1CC = DAT_LSW1 80340588.)
  if (g_portals_off) {
    NuPortalAllItems();
    return 0;
  }
  if (!ps.portal_count || !ps.room_count || !items.count) return 0;
  NuPortalView& v = ps.view;
  v.frusta.clear();  // (+0xF8 = 0)
  std::memset(g_items, 0, sizeof g_items);  // 801502C8
  Walk w{ps, items, {}, {}, cam.tan_x, cam.tan_y, cam.near_z, cam.far_z, {}};
  for (int r = 0; r < 3; ++r)
    for (int k = 0; k < 3; ++k) w.axes[r][k] = cam.nu_view[k][r];  // (8012F044: the camera matrix)
  for (int k = 0; k < 3; ++k) w.eye[k] = cam.eye[k];
  std::memcpy(w.view, cam.nu_view, sizeof w.view);
  // DAT_80407CA4 (another point to find the room of) is never set: the eye.
  v.camera_room = NuPortalRoomOfPoint(ps, w.eye);  // 80130664 -> +0xFC
  if (v.camera_room == -1) {
    if (g_trace) std::fprintf(stderr, "[nuportal] walk: the eye (%.2f %.2f %.2f) is in no room\n", w.eye[0], w.eye[1], w.eye[2]);
    return 0;
  }
  // LSW1 803145D0: the forward axis through the eye. (LSW1 8020D8D8..E4, the same at the near plane, isn't read.)
  g_near = {w.axes[2][0], w.axes[2][1], w.axes[2][2], 0.0f};
  g_near[3] = -(w.axes[2][2] * w.eye[2] + w.axes[2][0] * w.eye[0] + w.axes[2][1] * w.eye[1]);
  const float mn[3] = {-1, -1, -1}, mx[3] = {1, 1, 1};  // LSW1 801B0EE4 / LSW1 801B0ED8
  const int f0 = view_frustum(w, mn, mx, -2);
  // (801302F4: debug lines, DAT_80407C90 = 0.)
  v.seen.assign(std::size_t(ps.room_count), 0);  // (+0x10 &= ~0x20000000)
  walk_room(w, f0, v.camera_room, -1, 0);
  // (DAT_80407C98 = -1: no debug room drawn.)
  if (g_trace) {
    static long n = 0;
    if (n++ % 60 == 0) {
      int rooms = 0, bits = 0;
      for (std::uint8_t s : v.seen) rooms += s;
      for (int i = 0; i < items.count; ++i) bits += marked(i);
      std::fprintf(stderr, "[nuportal] walk: eye (%.2f %.2f %.2f) in room %d: %d of %d rooms seen, %zu frusta, %d of %d "
                   "items\n", w.eye[0], w.eye[1], w.eye[2], v.camera_room, rooms, ps.room_count, v.frusta.size(), bits,
                   items.count);
    }
  }
  return 1;
}

int NuPortalSphereVisible(const NuPortalSet& ps, float r, const float c[3], int room) {  // 80131E04
  if (!ps.portal_count || room == ps.view.camera_room) return 1;
  const float s[4] = {c[0], c[1], c[2], r};
  for (const NuPortalFrustum& f : ps.view.frusta) {
    if (f.room != room) continue;
    if (const int t = sphere_test(s, f)) return t;
  }
  return 0;
}

}  // namespace tot
