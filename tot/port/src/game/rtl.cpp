// gameapi rtl/rtl.c + the level's light calls (port). See rtl.hpp.
#include "game/rtl.hpp"

#include "game/world.hpp"
#include "nu2/ngc_light.hpp"
#include "nu2/nufile.hpp"
#include "nu2/numath.hpp"
#include "tot/port.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

namespace tot {

namespace {

std::uint16_t g_uid = 1;       // DAT_804029C8 (a short: .sdata 0x0001)
int g_overflow = 0;            // a sample had more lights than slots
float g_dt = 0.0f;             // DAT_804029C0 (8018D808)
std::uint16_t g_clock = 0;     // DAT_804029EC (8018DE80)
const float kWeights[2] = {1.0f, 0.0f};  // DAT_804029D0 (PTR_DAT_804029D8 points here; nothing writes it)
float g_cam[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};  // 803362C8

// DAT_8040299C: the dynamic light list, a pool: a free list and a used list in allocation order. The records aren't
// cleared between uses (8018A62C sets the fields below).
struct DynPool {
  int n = 0;
  std::vector<RtlLight> rec;
  std::vector<int> next, prev;
  std::vector<char> used;
  int free_head = -1, free_tail = -1, used_head = -1, used_tail = -1;
};
DynPool g_dyn;
int g_dyn_count = 0;
int g_dyn_on = 1;

int dyn_alloc() {  // PoolAlloc
  DynPool& p = g_dyn;
  const int r = p.free_head;
  if (r < 0) return -1;
  p.free_head = p.next[r];
  if (p.free_head < 0) p.free_tail = -1;
  else p.prev[p.free_head] = -1;
  p.prev[r] = p.used_tail;
  if (p.used_tail < 0) p.used_head = r;
  else p.next[p.used_tail] = r;
  p.next[r] = -1;
  p.used_tail = r;
  p.used[r] = 1;
  return r;
}
void dyn_release(int r) {
  DynPool& p = g_dyn;
  if (p.next[r] < 0) p.used_tail = p.prev[r];
  else p.prev[p.next[r]] = p.prev[r];
  if (p.prev[r] < 0) p.used_head = p.next[r];
  else p.next[p.prev[r]] = p.next[r];
  p.next[r] = -1;
  p.prev[r] = p.free_tail;
  if (p.free_tail < 0) p.free_head = r;
  else p.next[p.free_tail] = r;
  p.free_tail = r;
  p.used[r] = 0;
}
RtlLight* dyn_at(int i) {
  if (g_dyn.n == 0 || i < 0 || g_dyn.n <= i || !g_dyn.used[i]) return nullptr;
  return &g_dyn.rec[i];
}

double sqrt_(double x) {  // 8011F4AC (NuFSqrt): 0 for 0, NaN below
  if (x <= 0.0) return x == 0.0 ? 0.0 : std::numeric_limits<float>::quiet_NaN();
  return static_cast<float>(std::sqrt(x));
}

void normalize(float o[3], const float v[3]) {  // 8011D0C4
  const double l = sqrt_(double(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
  double s = 0.0;
  if (s < l) s = float(1.0 / l);
  for (int k = 0; k < 3; ++k) o[k] = float(double(v[k]) * s);
}

void rot_x(float v[3], std::uint32_t a) {  // 8011CD94
  const double c = NuCos(a), s = NuSin(a);
  const float y = v[1], z = v[2];
  v[1] = float(y * c - double(float(z * s)));
  v[2] = float(y * s + double(float(z * c)));
}
void rot_y(float v[3], std::uint32_t a) {  // 8011CE0C
  const double c = NuCos(a), s = NuSin(a);
  const float x = v[0];
  v[0] = float(x * c + double(float(v[2] * s)));
  v[2] = float(v[2] * c - double(float(x * s)));
}
void rotate(float v[3], const float (*m)[4]) {  // 8011CC50: v x the matrix's rotation (row vectors)
  const float x = v[0], y = v[1], z = v[2];
  for (int k = 0; k < 3; ++k) v[k] = x * m[0][k] + y * m[1][k] + z * m[2][k];
}

// ---- The load (8018B238, the swap 8018A794, the grid 8018AE38).

void sw32(std::uint8_t* p) { std::swap(p[0], p[3]), std::swap(p[1], p[2]); }
void sw16(std::uint8_t* p) { std::swap(p[0], p[1]); }
std::uint8_t rev8(std::uint8_t b) {
  std::uint8_t r = 0;
  for (int i = 0; i < 8; ++i) r |= std::uint8_t(((b >> i) & 1) << (7 - i));
  return r;
}

void swap_file(std::uint8_t* s) {  // 8018A794: little-endian file -> big-endian (128 lights / 32 records from v4 on)
  sw32(s);
  const std::uint32_t v = std::uint32_t(s[0]) << 24 | s[1] << 16 | s[2] << 8 | s[3];
  int lights = 128, extras = 0x20;
  if (v == 2) lights = 0x40, extras = 1;
  else if (v == 1) lights = 0, extras = 0;
  else if (v == 3) lights = 0x40, extras = 0x20;
  std::uint8_t* r = s + 4;
  for (int i = 0; i < lights; ++i, r += 0x8C) {
    for (int o = 0; o < 0x58; o += 4) sw32(r + o);
    r[0x59] = rev8(r[0x59]);
    sw16(r + 0x5A), sw16(r + 0x5C), sw16(r + 0x5E), sw16(r + 0x60);
    sw32(r + 0x64);
    sw16(r + 0x68), sw16(r + 0x6A);
    sw32(r + 0x6C), sw32(r + 0x70), sw32(r + 0x74);
    for (int o = 0x7C; o < 0x8C; o += 4) sw32(r + o);
  }
  for (int i = 0; i < extras; ++i, r += 0x4C)
    for (int o = 0; o < 0x4C; o += 4) sw32(r + o);
}

float bef(const std::uint8_t* p) {
  const std::uint32_t u = std::uint32_t(p[0]) << 24 | p[1] << 16 | p[2] << 8 | p[3];
  float f;
  std::memcpy(&f, &u, 4);
  return f;
}
std::uint16_t beh(const std::uint8_t* p) { return std::uint16_t(p[0] << 8 | p[1]); }

void parse_light(RtlLight& l, const std::uint8_t* r) {
  float* f = &l.pos[0];
  for (int k = 0; k < 22; ++k) f[k] = bef(r + k * 4);  // +0x00..+0x57
  l.type = r[0x58], l.bits = r[0x59];
  l.ang_x = beh(r + 0x5A), l.ang_y = beh(r + 0x5C), l.group = beh(r + 0x5E), l.mask = beh(r + 0x60);
  l.pad62[0] = r[0x62], l.pad62[1] = r[0x63];
  l.period = bef(r + 0x64);
  l.id = beh(r + 0x68), l.uid = beh(r + 0x6A);
  l.intensity = bef(r + 0x6C), l.rate = bef(r + 0x70), l.phase = bef(r + 0x74);
  l.b78 = r[0x78], l.chain = r[0x79], l.child = r[0x7A], l.weight = r[0x7B];
  for (int k = 0; k < 3; ++k) l.f80[k] = bef(r + 0x80 + k * 4);
}

// 8018AE38: the grid. The X / Z extent of every light's radius box (until a type-0 light); when both sides exceed 0
// (DAT_8021B8AC), the longer side gets 16 cells (DAT_8021B8B0) and the other int(16 x short / long) + 1 (at most
// 16), scale = 16 / the longer side; each cell lists the lights whose box touches it, and every type-5 light.
void build_grid(RtlSet& s) {
  RtlGrid& g = s.grid;
  g = RtlGrid{};  // (memset 0x28)
  float minx = 3.4028235e38f, minz = 3.4028235e38f, maxx = -3.4028235e38f, maxz = -3.4028235e38f;
  for (int i = 0; i < 128 && s.light[i].type != 0; ++i) {
    const RtlLight& l = s.light[i];
    minx = std::min(minx, l.pos[0] - l.outer), maxx = std::max(maxx, l.pos[0] + l.outer);
    minz = std::min(minz, l.pos[2] - l.outer), maxz = std::max(maxz, l.pos[2] + l.outer);
  }
  if (!(minx <= maxx && minz <= maxz)) return;
  const float w = maxx - minx, h = maxz - minz;
  g.offx = -minx, g.offz = -minz;
  if (!(0.0f < w && 0.0f < h)) return;
  float longest;
  if (w <= h) {
    g.nz = 16;
    g.nx = std::min(16, int((w * 16.0f) / h) + 1);
    longest = h;
  } else {
    g.nx = 16;
    g.nz = std::min(16, int((h * 16.0f) / w) + 1);
    longest = w;
  }
  g.scale = 16.0f / longest;
  g.cells.assign(std::size_t(g.nx * g.nz), {});
  for (int cz = 0; cz < g.nz; ++cz) {
    for (int cx = 0; cx < g.nx; ++cx) {
      std::vector<std::uint8_t>& c = g.cells[std::size_t(cz * g.nx + cx)];
      c.push_back(0);
      const float x0 = -g.offx + float(cx) / g.scale, x1 = -g.offx + float(cx + 1) / g.scale;
      const float z0 = -g.offz + float(cz) / g.scale, z1 = -g.offz + float(cz + 1) / g.scale;
      for (int i = 0; i < 128 && s.light[i].type != 0; ++i) {
        const RtlLight& l = s.light[i];
        const bool in = l.type == 5 || (x0 <= l.pos[0] + l.outer && l.pos[0] - l.outer <= x1 &&
                                        z0 <= l.pos[2] + l.outer && l.pos[2] - l.outer <= z1);
        if (in) c[0] = std::uint8_t(c[0] + 1), c.push_back(std::uint8_t(i));
      }
    }
  }
  g.on = 1;
}

// ---- The sample.

// The radius fade: 1 inside `inner`, 0 past `outer`, linear between.
float fade(const RtlLight& l, double d2) {
  if (!(l.inner < l.outer)) return 1.0f;
  double w = 1.0;
  const double t = double(float((sqrt_(d2) - double(l.inner)) / (double(l.outer) - double(l.inner))));
  if (1.0 < t || 0.0 <= t) w = (1.0 < t) ? 0.0 : double(float(1.0 - t));
  return float(w);
}

void insert(float w, const RtlLight* l, RtlSample& b) {  // 8018B60C (RtlSampleInsert)
  const RtlLight** lst = l->type == 1 ? b.al : b.dl;
  float* wt = l->type == 1 ? b.aw : b.dw;
  for (int i = 0; i < 3; ++i)
    if (wt[i] < w) {
      for (int j = 2; j > i; --j) lst[j] = lst[j - 1], wt[j] = wt[j - 1];
      lst[i] = l, wt[i] = w;
      return;
    }
  g_overflow = 1;
}

void main_dir(float o[3], const RtlLight& l, const float* pos) {
  if (l.type == 4) {
    for (int k = 0; k < 3; ++k) o[k] = float(-1.0 * double(l.dir[k]));  // NuVecScale(-1)
  } else {
    for (int k = 0; k < 3; ++k) o[k] = pos[k] - l.pos[k];  // NuVecSub
  }
}

double dist2(const RtlLight& l, const float* pos) {
  return pos ? double((pos[2] - l.pos[2]) * (pos[2] - l.pos[2]) + (pos[0] - l.pos[0]) * (pos[0] - l.pos[0]) +
                      (pos[1] - l.pos[1]) * (pos[1] - l.pos[1]))
             : 0.0;
}

// 8018BC3C's body for one light (type != 0).
void gather_one(const RtlLight& l, RtlSample& b, const float* pos, int mask, int needs_group) {
  if (l.child != 0xFF) return;  // (TOT) a composite's member
  const std::uint8_t t = l.type;
  if (mask >= 0 && t != 7) {
    if ((l.mask >> mask) & 1) return;
    const unsigned g = l.group;
    if (!((g == 0 || t != 5 || ((g >> mask) & 1)) && (needs_group == 0 || g != 0))) return;
  }
  if (l.bits & 0x80) return;  // 0x800000: off
  if (t == 5) {
    insert(2.0f, &l, b);  // DAT_8021B928
  } else if (t == 1) {
    const double d2 = dist2(l, pos);
    if (float(d2) < l.outer * l.outer) {
      const float w = fade(l, d2);
      if (w != 0.0f && b.aw[2] <= w) insert(w, &l, b);
    }
  } else if (t == 7) {
    const double d2 = dist2(l, pos);
    if (pos && float(d2) < l.outer * l.outer) {
      const float w = fade(l, d2);
      if (w != 0.0f && b.scount < 3) b.sl[b.scount] = &l, b.sw[b.scount] = w, ++b.scount;
    }
  } else if (t != 0 && t <= 8) {  // 2, 3, 4, 6, 8
    const double d2 = dist2(l, pos);
    if (!(float(d2) < l.outer * l.outer)) {
      if (&l == b.main) b.mw = 1.0000000116860974e-07f;  // (TOT) DAT_8021B924: the main light out of reach
      return;
    }
    const float w = fade(l, d2);
    // (TOT) only a light with a colour A.
    if (w != 0.0f && b.dw[2] <= w && (l.col_a[0] != 0.0f || l.col_a[1] != 0.0f || l.col_a[2] != 0.0f))
      insert(w, &l, b);
    if (!pos) return;
    if (l.bits & 0x20) {  // 0x200000: (TOT, moved from the build) the summed direction, by the fade
      b.sum[0] = float(double(l.dir[0]) * w + double(b.sum[0]));
      b.sum[1] = float(double(l.dir[1]) * w + double(b.sum[1]));
      b.sum_w = float(double(b.sum_w) + w);
      b.sum[2] = float(double(l.dir[2]) * w + double(b.sum[2]));
      if (16.0f < l.intensity) {  // DAT_8021B914: int(intensity) = speed x 16 + amplitude
        const int n = int(l.intensity);
        const std::uint32_t a = std::uint32_t(g_clock) * std::uint32_t(n >> 4);
        const float amp = float(n & 0xF) * 0.05f;  // DAT_804029E8
        b.sum[0] = float(NuSin(a) * w) * float(n & 0xF) * 0.05f + b.sum[0];
        b.sum[1] = float(NuCos(a) * w) * float(n & 0xF) * 0.05f + b.sum[1];
        b.sum[2] = float(NuCos(a) * w) * amp + b.sum[2];
      }
    }
    if (l.bits & 0x40) {  // 0x400000: a main light
      if (&l == b.main) {
        b.mw = w;
        main_dir(b.mdir, l, pos);
      } else if (w != 0.0f && b.mw < w) {
        b.main = &l, b.mw = w, b.uid = l.uid;
        main_dir(b.mdir, l, pos);
        b.blend = 1.0f;
      }
    }
  }
}

// 8018BC3C(set, buf, pos, mtx, mask): set 0 walks the dynamic list, else the set's lights -- with a position and a
// grid only the position's cell (out of the grid: every light); until a type-0 light. The summed weight starts at 0
// on every call; the summed direction is normalised at the end when it has weight.
void gather(const RtlSet* s, RtlSample& b, const float* pos, int mask) {
  b.sum_w = 0.0f;
  int needs_group = 0;
  if (mask >= 0) needs_group = (mask >> 4) & 1, mask &= 0xF;
  if (!s) {
    for (int r = g_dyn.used_head; r >= 0; r = g_dyn.next[r]) {
      if (g_dyn.rec[r].type == 0) break;
      gather_one(g_dyn.rec[r], b, pos, mask, needs_group);
    }
  } else {
    const std::vector<std::uint8_t>* cell = nullptr;
    const RtlGrid& g = s->grid;
    if (g.on && pos) {
      const int cx = int((pos[0] + g.offx) * g.scale);
      if (cx < g.nx && -1 < cx) {
        const int cz = int((pos[2] + g.offz) * g.scale);
        if (cz < g.nz && -1 < cz) cell = &g.cells[std::size_t(cz * g.nx + cx)];
      }
    }
    if (cell) {
      for (int k = 1; k <= int((*cell)[0]); ++k) {
        const RtlLight& l = s->light[(*cell)[std::size_t(k)]];
        if (l.type == 0) break;
        gather_one(l, b, pos, mask, needs_group);
      }
    } else {
      // (The original walks until a type-0 light; the port stops at the set's 128.)
      for (int i = 0; i < 128; ++i) {
        if (s->light[i].type == 0) break;
        gather_one(s->light[i], b, pos, mask, needs_group);
      }
    }
  }
  if (b.sum_w != 0.0f) normalize(b.sum, b.sum);
}

float shadow_of(const RtlSample& b, const RtlLight& l) {  // the strongest shadow of the light's group
  float m = 0.0f;
  for (int j = 0; j < b.scount; ++j) {
    const RtlLight& sh = *b.sl[j];
    if ((sh.group == 0 || (l.group & sh.group) != 0) && m <= b.sw[j]) m = b.sw[j];
  }
  return m;
}

void build(float scale, const float* pos, const float (*mtx)[4], RtlSample& b) {  // 8018B720
  for (int i = 0; i < 3; ++i) {
    RtlLight* l = const_cast<RtlLight*>(b.dl[i]);  // (the original writes the light's current colour)
    float* d = b.dir[i];
    if (!l) {
      b.col[i][0] = b.col[i][1] = b.col[i][2] = 0.0f;
      d[0] = 0.0f, d[1] = 1.0f, d[2] = 0.0f;
    } else {
      bool dark = false;
      const std::uint8_t t = l->type;
      auto take_a = [&] { l->cur[0] = l->col_a[0], l->cur[1] = l->col_a[1], l->cur[2] = l->col_a[2]; };
      auto toward = [&] {  // NuVecSub + NuVecNormalize
        const float v[3] = {pos[0] - l->pos[0], pos[1] - l->pos[1], pos[2] - l->pos[2]};
        normalize(d, v);
      };
      if (t == 4) {
        take_a();
        d[0] = l->dir[0], d[1] = l->dir[1], d[2] = l->dir[2];
      } else if (t == 2) {
        if (pos) take_a(), toward();
        else dark = true;
      } else if (t == 3 || t == 6 || t == 8) {
        if (pos) toward();
        else dark = true;
      } else {  // 0, 1, 5, 7 (and above 8): (0, 0, 1) turned by the angles, in the camera's frame (803362C8)
        take_a();
        d[0] = 0.0f, d[1] = 0.0f, d[2] = 1.0f;
        rot_x(d, l->ang_x);
        rot_y(d, l->ang_y);
        rotate(d, g_cam);
        b.dw[i] = 1.0f;
      }
      if (dark) {
        b.col[i][0] = b.col[i][1] = b.col[i][2] = 0.0f;
      } else {
        // (TOT: the summed direction is no longer added here; see the gather.)
        const float k = b.dw[i] * l->intensity * (1.0f - shadow_of(b, *l));
        for (int c = 0; c < 3; ++c) b.col[i][c] = l->cur[c] * k;
      }
    }
    if (mtx) rotate(d, mtx);
  }
  if (scale != 1.0f)
    for (auto& c : b.col)
      for (float& x : c) x = float(double(x) * scale);
  b.amb[0] = b.amb[1] = b.amb[2] = 0.0f;
  for (int i = 0; i < 3; ++i) {
    const RtlLight* a = b.al[i];
    if (!a) continue;
    const float k = a->intensity * b.aw[i] * (1.0f - shadow_of(b, *a));
    for (int c = 0; c < 3; ++c) b.amb[c] = std::min(1.0f, a->col_a[c] * k + b.amb[c]);
  }
  if (scale != 1.0f)
    for (float& x : b.amb) x = float(double(x) * scale);
  normalize(b.sum, b.sum);
}

// 8018C4B8: the main light's direction, blended when it changes. (TOT: the blend runs only when the previous
// direction has x == y and z == 1, or x != y and z == 0 -- read from the machine code at 8018C5DC; otherwise the new
// direction is taken at once.)
void main_light(RtlSample& b) {
  if (b.main && g_dt != 0.0f && (b.main->type == 3 || b.main->type == 8))
    for (int c = 0; c < 3; ++c) b.mdir[c] = float(NuRand01() - 0.5) * 0.1f + b.mdir[c];  // DAT_80245418..20
  if (b.mw != 0.0f) normalize(b.mdir, b.mdir);
  if (b.blend == 0.0f) {
    for (int c = 0; c < 3; ++c) b.out_dir[c] = b.mdir[c];
    b.out_w = b.mw;
    return;
  }
  if (b.blend == 1.0f) {
    for (int c = 0; c < 3; ++c) b.pdir[c] = b.out_dir[c];
    b.pw = b.out_w;
    b.blend = 0.999f;  // DAT_8021B938
  }
  const bool lerp = b.pdir[0] == b.pdir[1] ? b.pdir[2] == 1.0f : b.pdir[2] == 0.0f;
  if (lerp) {
    const float t = b.blend;
    for (int c = 0; c < 3; ++c) b.out_dir[c] = b.pdir[c] * t + b.mdir[c] * (1.0f - t);  // NuVecLerp 8011D3DC
  } else {
    for (int c = 0; c < 3; ++c) b.out_dir[c] = b.mdir[c];
  }
  normalize(b.out_dir, b.out_dir);
  const float t = b.blend;
  b.out_w = b.pw * t + b.mw * (1.0f - t);
  b.blend = std::max(0.0f, t - g_dt * 2.0f);  // DAT_804029C4
}

void sample_reset(RtlSample& b, bool full) {  // 8018B4B0
  for (int i = 0; i < 3; ++i) b.al[i] = nullptr, b.dl[i] = nullptr, b.aw[i] = 0.0f, b.dw[i] = 0.0f;
  b.amb[0] = b.amb[1] = b.amb[2] = 0.0f;
  b.k120 = 1.0f;
  b.scount = 0;
  for (int i = 0; i < 3; ++i) {
    b.col[i][0] = b.col[i][1] = b.col[i][2] = 0.0f;
    b.dir[i][0] = 1.0f, b.dir[i][1] = 0.0f, b.dir[i][2] = 0.0f;
  }
  b.sum[0] = b.sum[1] = b.sum[2] = 0.0f;  // (TOT) +0x134..+0x13C
  if (full) b.uid = 0, b.main = nullptr, b.out_w = 0.0f, b.mw = 0.0f, b.blend = 0.0f;
}

// 8018C6C4: a composite light's colours A / B and direction = the chain's (+0x79 links from the set's lights +0x7C)
// weighted by the table entry of each member's +0x7B; the direction normalised.
void composite(RtlLight& l) {
  if (!l.lights || l.chain == 0xFF) return;
  for (int c = 0; c < 3; ++c) l.col_a[c] = 0.0f, l.col_b[c] = 0.0f, l.dir[c] = 0.0f;  // DAT_8021B948
  const RtlLight* m = &l.lights[std::int8_t(l.chain)];
  for (;;) {
    const float k = kWeights[std::int8_t(m->weight) & 1];  // (the table holds 2 entries; members use 0)
    for (int c = 0; c < 3; ++c) {
      l.col_a[c] = m->col_a[c] * k + l.col_a[c];
      l.col_b[c] = m->col_b[c] * k + l.col_b[c];
    }
    for (int c = 0; c < 3; ++c) l.dir[c] = m->dir[c] * k + l.dir[c];
    if (m->chain == 0xFF) break;
    m = &l.lights[std::int8_t(m->chain)];
  }
  normalize(l.dir, l.dir);
}

void update_light(float dt, RtlLight& l) {  // 8018C848
  if (l.chain != 0xFF && l.child == 0xFF) composite(l);  // (TOT)
  auto lerp = [&](const float a[3], const float b[3], float t) {
    for (int c = 0; c < 3; ++c) l.cur[c] = a[c] * t + b[c] * (1.0f - t);
  };
  auto clamp01 = [](float x) { return x < 0.0f ? 0.0f : (1.0f < x ? 1.0f : x); };
  if (l.type == 3) {  // flicker: B while the timer is negative, A while positive
    if (l.timer < 0.0f) {
      l.timer = float(double(l.timer) + dt);
      for (int c = 0; c < 3; ++c) l.cur[c] = l.col_b[c];
      if (0.0f <= l.timer) l.timer = float(double(NuRand01()) * l.on_range + l.on_base);
    } else {
      l.timer = float(double(l.timer) - dt);
      for (int c = 0; c < 3; ++c) l.cur[c] = l.col_a[c];
      if (l.timer <= 0.0f) l.timer = -l.off_base - float(double(NuRand01()) * l.off_range);
    }
  } else if (l.type == 6) {  // fade between A and B over |period|
    const float f = l.period;
    if (f < 0.0f) {
      const float v = float(double(l.timer) - dt);
      l.timer = v;
      const float c = clamp01(v / f);
      lerp(l.col_b, l.col_a, c);
      if (l.timer <= l.period) l.timer = 0.0f, l.period = float(double(NuRand01()) * l.on_range + l.on_base);
    } else {
      const float v = float(double(l.timer) + dt);
      l.timer = v;
      const float c = clamp01(v / f);
      lerp(l.col_a, l.col_b, c);
      if (l.period <= l.timer) l.timer = 0.0f, l.period = -l.off_base - float(double(NuRand01()) * l.off_range);
    }
  } else if (l.type == 8) {  // oscillate at a random rate, reversed every off_base seconds
    const float ph = l.phase;
    lerp(l.col_b, l.col_a, ph);
    l.phase = clamp01(float(double(l.rate) * dt + ph));
    l.timer = float(double(l.timer) - dt);
    if (l.timer <= 0.0f) {
      l.timer = l.off_base;
      const float r = float(double(NuRand01()) * l.on_range + l.on_base);
      l.rate = l.rate < 0.0f ? r : -r;
    }
  }
}

RtlSample g_level_sample;  // 803375D4

}  // namespace

std::unique_ptr<RtlSet> RtlLoad(const char* path) {  // 8018B238
  std::vector<std::uint8_t> raw(0x4F84, 0);  // (memset 0x4F84)
  const int n = NuFileLoadBuffer(path, raw.data(), int(raw.size()));
  if (n <= 0) return nullptr;
  swap_file(raw.data());
  std::uint8_t* s = raw.data();
  const std::uint32_t v = std::uint32_t(s[0]) << 24 | s[1] << 16 | s[2] << 8 | s[3];
  bool ids = true;
  bool defaults = false;  // versions 3 and 4: +0x79 / +0x7A = 0xFF, +0x7B = 0 (LAB_8018B3DC)
  if (v == 2) {
    stub_hit(0x8018B238, ".rtl version 2 (none on the disc)");
    return nullptr;
  } else if (v == 1) {
    std::fprintf(stderr, "[rtl] Out of date light set V1 (%s)\n", path);  // 8018D56C
    ids = false;
  } else if (v == 3) {
    // The 32 records after the 64 lights move to their place after 128; lights 64..127 get type 0.
    for (int i = 31; i >= 0; --i) std::memmove(s + 0x4604 + i * 0x4C, s + 0x2304 + i * 0x4C, 0x4C);
    for (int i = 64; i < 128; ++i) s[4 + i * 0x8C + 0x58] = 0;
    defaults = true;
  } else if (v == 4) {
    defaults = true;
  }
  if (defaults)
    for (int i = 0; i < 128; ++i) s[4 + i * 0x8C + 0x79] = 0xFF, s[4 + i * 0x8C + 0x7A] = 0xFF, s[4 + i * 0x8C + 0x7B] = 0;
  auto set = std::make_unique<RtlSet>();
  for (int i = 0; i < 128; ++i) parse_light(set->light[i], s + 4 + i * 0x8C);
  std::memcpy(set->extra, s + 0x4604, sizeof set->extra);
  if (ids)
    for (RtlLight& l : set->light) {
      l.uid = g_uid;
      std::uint16_t nx = std::uint16_t(g_uid + 1);
      if (nx == 0) nx = std::uint16_t(g_uid + 2);
      g_uid = nx;
      if (l.intensity < 1.0f) l.intensity = 1.0f;  // DAT_8021B8F8
      l.lights = set->light;                      // (TOT) +0x7C
    }
  set->head = 5;  // DAT_804029B4
  build_grid(*set);
  return set;
}

int RtlFindId(const RtlSet* s, unsigned id) {  // 8018D604
  if (!s) return -1;
  for (int i = 0; i < 128; ++i)
    if (s->light[i].type != 0 && s->light[i].id == id) return i;
  return -1;
}

const float* RtlLightDir(const RtlSet* s, int i) {  // 8018DC98 (index <= 0x80 accepted)
  if (!s || i < 0 || 0x80 < unsigned(i) || i >= 128) return nullptr;
  return s->light[i].dir;
}

void RtlUpdate(float dt, RtlSet* s) {  // 8018D808
  g_dt = dt;
  for (int r = g_dyn.n ? g_dyn.used_head : -1; r >= 0; r = g_dyn.next[r]) update_light(dt, g_dyn.rec[r]);
  if (!s) return;
  for (int i = 0; i < 128 && s->light[i].type != 0; ++i)
    if (s->light[i].child == 0xFF) update_light(dt, s->light[i]);  // (TOT: members skipped)
}

void RtlClockTick(float dt) {  // 8018DE80
  g_clock = std::uint16_t(int(2500.0 * dt + double(float(int(g_clock)))));  // DAT_804029F0
}

void RtlSampleAt(float scale, const RtlSet* s, RtlSample* b, const float* pos, const float (*mtx)[4], int mask) {
  RtlSample tmp;  // 8018D6D4
  if (!b) {
    b = &tmp;
    sample_reset(*b, true);
  } else {
    sample_reset(*b, false);
    if (b->main && b->main->uid != b->uid) b->uid = 0, b->mw = 0.0f, b->main = nullptr;
  }
  static const bool no_dyn = std::getenv("TOT_NO_DYNLIGHTS") != nullptr;  // (test hook, not in the original)
  if (g_dyn.n && g_dyn_on && !no_dyn) gather(nullptr, *b, pos, mask);  // the dynamic list first
  if (s) gather(s, *b, pos, mask);
  build(scale, pos, mtx, *b);
  main_light(*b);
}

void RtlApply(const RtlSample& b) {  // 8018D688
  NuLightSetDirectional(b.dir[0], b.col[0], b.dir[1], b.col[1], b.dir[2], b.col[2]);
  NuLightSetAmbient(b.amb);
}

void RtlSetCamera(const float m[4][4]) { std::memcpy(g_cam, m, sizeof g_cam); }

void RtlDynInit(int n) {  // 8018DDDC
  g_dyn = DynPool{};
  g_dyn.n = n;
  g_dyn.rec.assign(n, RtlLight{});
  g_dyn.next.assign(n, -1);
  g_dyn.prev.assign(n, -1);
  g_dyn.used.assign(n, 0);
  for (int i = 0; i < n; ++i) g_dyn.next[i] = i + 1 < n ? i + 1 : -1, g_dyn.prev[i] = i - 1;
  g_dyn.free_head = n ? 0 : -1;
  g_dyn.free_tail = n - 1;
  g_dyn_count = 0;
}

int RtlDynAdd() {  // 8018A62C
  if (!g_dyn.n) return -1;
  const int r = dyn_alloc();
  if (r < 0) return -1;
  RtlLight& l = g_dyn.rec[r];
  l.type = 2;
  l.bits &= 0x7F;  // on
  l.ang_y = 0, l.group = 0, l.mask = 0, l.ang_x = 0;
  for (int c = 0; c < 3; ++c) l.pos[c] = 0.0f, l.col_a[c] = 1.0f, l.col_b[c] = 0.5f;
  l.inner = 1.0f, l.outer = 2.0f;
  l.on_base = l.on_range = l.off_base = l.off_range = 0.1f;
  l.timer = 0.0f, l.period = 0.0f;
  l.intensity = 1.0f;
  l.weight = 0, l.lights = nullptr, l.chain = 0xFF, l.child = 0xFF;  // (TOT)
  l.dir[0] = 0.0f, l.dir[1] = 0.0f, l.dir[2] = 1.0f;
  rot_x(l.dir, 0);
  rot_y(l.dir, l.ang_y);
  l.uid = g_uid;
  std::uint16_t nx = std::uint16_t(g_uid + 1);
  if (nx == 0) nx = std::uint16_t(g_uid + 2);
  g_uid = nx;
  ++g_dyn_count;
  return r;
}

void RtlDynFree(int i) {  // 8018D8CC
  if (dyn_at(i)) dyn_release(i), --g_dyn_count;
}

bool RtlDynSetType(int i, int type) {  // 8018DA40
  if (unsigned(type - 1) >= 8u) return false;
  RtlLight* l = dyn_at(i);
  if (!l) return false;
  l->type = std::uint8_t(type);
  return true;
}

bool RtlDynSetPos(int i, const float* pos) {  // 8018DABC
  RtlLight* l = dyn_at(i);
  if (!l || !pos) return false;
  l->pos[0] = pos[0], l->pos[1] = pos[1], l->pos[2] = pos[2];
  return true;
}

bool RtlDynSetRadius(float inner, float outer, int i) {  // 8018DB48
  RtlLight* l = dyn_at(i);
  if (!l) return false;
  l->inner = inner;
  l->outer = inner <= outer ? outer : inner;
  return true;
}

bool RtlDynSetColours(int i, const float* a, const float* b) {  // 8018DBD4
  RtlLight* l = dyn_at(i);
  if (!l || (!a && !b)) return false;
  if (a) l->col_a[0] = a[0], l->col_a[1] = a[1], l->col_a[2] = a[2];
  if (b) l->col_b[0] = b[0], l->col_b[1] = b[1], l->col_b[2] = b[2];
  return true;
}

int RtlDynSetOn(int i, bool on) {  // 8018DCD8
  RtlLight* l = dyn_at(i);
  if (!l) return 0;
  const int was = (l->bits & 0x80) ? 0 : 1;
  l->bits = std::uint8_t((on ? 0 : 0x80) | (l->bits & 0x7F));
  return was;
}

int RtlDynEnable(int on) {  // 8018DD60
  const int old = g_dyn_on;
  g_dyn_on = on;
  return old;
}

int RtlDynClear() {  // 8018DD70
  if (g_dyn.n) {
    for (int r = g_dyn.used_head; r >= 0;) {
      const int nx = g_dyn.next[r];
      dyn_release(r);
      r = nx;
    }
    g_dyn_count = 0;
  }
  return g_dyn.n;
}

void RtlLevelLoad(World& w) {  // 800E0778 + 80037388's lookup
  w.rtl.reset();
  w.rtl_main = nullptr;
  w.rtl_main_index = -1;
  w.rtl = RtlLoad((w.path + ".rtl").c_str());  // "%s.rtl" (8020C9A4) from +0x80
  stub_hit(0x8018DEEC, "800E0778: <path>.bur (world +0x8A0, read by 8009D260 at the camera) not loaded");
  w.rtl_main_index = RtlFindId(w.rtl.get(), 1);  // DAT_80400DB8 (1)
  if (w.rtl_main_index != -1) w.rtl_main = RtlLightDir(w.rtl.get(), w.rtl_main_index);
  if (w.rtl) {
    int n = 0, types[16] = {};
    for (const RtlLight& l : w.rtl->light) if (l.type) ++n, ++types[l.type & 15];
    std::fprintf(stderr, "[rtl] %s.rtl: %d lights (point %d, flicker %d, dir %d, global %d, fade %d, shadow %d, osc %d, "
                 "ambient %d), id-1 light %d, grid %dx%d\n", w.path.c_str(), n, types[2], types[3], types[4], types[5],
                 types[6], types[7], types[8], types[1], w.rtl_main_index, w.rtl->grid.nx, w.rtl->grid.nz);
  }
}

void RtlSampleLevel(float scale) {  // 800DFF88
  RtlSample& b = g_level_sample;
  const float kept = b.sum_w;  // 8018DE54
  sample_reset(b, true);       // 8018B4B0(buf, 1)
  const World* w = g_worldCur;
  RtlSampleAt(1.0f, w ? w->rtl.get() : nullptr, &b, g_cam[3], nullptr, 0x10);  // at 803362F8
  if (b.sum_w == 0.0f) b.sum_w = kept;  // 8018DE70
  if (scale == 1.0f) {
    RtlApply(b);
  } else {
    RtlSample c = b;
    for (auto& col : c.col)
      for (float& x : col) x = float(double(x) * scale);
    for (float& x : c.amb) x = float(double(x) * scale);
    RtlApply(c);
  }
  if (0.0f < b.sum_w) NuLightEnvUpdate(g_cam, b.sum, nullptr);  // 8018D64C -> 8013C980
  NuLightSetAmbient(b.amb);  // 801441FC({ambient, 128 (DAT_8020C968)})
}

}  // namespace tot
