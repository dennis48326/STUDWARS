// gameapi rtl/rtl.c + obj/rtlif.c (port). See rtl.hpp.
#include "game/rtl.hpp"

#include "game/aiscript.hpp"
#include "game/camera.hpp"
#include "game/creature.hpp"
#include "game/gc_lib.hpp"
#include "game/level.hpp"
#include "game/shop.hpp"
#include "lsw/port.hpp"
#include "nu2/ngc_light.hpp"
#include "nu2/nufile.hpp"
#include "nu2/numath.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace lsw {

namespace {

std::uint16_t g_uid = 1;       // DAT_80408804 (.sdata 0x0001)
int g_overflow = 0;            // DAT_804087F4: a sample had more lights than slots
float g_dt = 0.0f;             // DAT_804087FC (80071848)

// DAT_804087D8: the dynamic light list, a pool (80040B4C): records with a 0x10-byte header {pool, next, prev,
// index << 16 | 0x8000 in use}, a free list (80040C24 takes its head, 80040D00 appends to its tail) and a used list
// in allocation order (80040C24 appends). The records aren't cleared between uses (8006F8B0 sets the fields below).
struct DynPool {
  int n = 0;                       // DAT_804087DC (0: no list)
  std::vector<RtlLight> rec;
  std::vector<int> next, prev;
  std::vector<char> used;
  int free_head = -1, free_tail = -1, used_head = -1, used_tail = -1;
};
DynPool g_dyn;
int g_dyn_count = 0;               // DAT_804087E0
int g_dyn_on = 1;                  // DAT_804087E4 (.sdata 1)

int dyn_alloc() {  // 80040C24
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
void dyn_release(int r) {  // 80040D00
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
RtlLight* dyn_at(int i) {  // the setters' test + 80040DE8
  if (g_dyn.n == 0 || i < 0 || g_dyn.n <= i || !g_dyn.used[i]) return nullptr;
  return &g_dyn.rec[i];
}

// fn_8000C038 (the shared seed DAT_80407B40).
float rand01() {
  const std::uint32_t bits = (AIRandomStep() & 0x7FFFFFu) | 0x3F800000u;
  float f;
  std::memcpy(&f, &bits, 4);
  return f - 1.0f;
}

double sqrt_(double x) { return gc::fn_8000ECA4(x); }

double fmod_(double a, double b) {  // 8000B2C4: a - (float)(int)(a / b) x b
  return double(float(a - double(float(double(float(int(a / b))) * b))));
}

void normalize(float o[3], const float v[3]) {  // 8000CB74
  const double l = sqrt_(double(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
  double s = 0.0;                              // 8018EF44
  if (s < l) s = float(1.0 / l);               // 8018EF48
  for (int k = 0; k < 3; ++k) o[k] = float(double(v[k]) * s);
}

void rot_x(float v[3], std::uint32_t a) {  // 8000C844
  const double c = NuCos(a), s = NuSin(a);
  const float y = v[1], z = v[2];
  v[1] = float(y * c - double(float(z * s)));
  v[2] = float(y * s + double(float(z * c)));
}
void rot_y(float v[3], std::uint32_t a) {  // 8000C8BC
  const double c = NuCos(a), s = NuSin(a);
  const float x = v[0];
  v[0] = float(x * c + double(float(v[2] * s)));
  v[2] = float(v[2] * c - double(float(x * s)));
}
void rotate(float v[3], const float (*m)[4]) {  // 8000C700: v x the matrix's rotation (row vectors)
  const float x = v[0], y = v[1], z = v[2];
  for (int k = 0; k < 3; ++k) v[k] = x * m[0][k] + y * m[1][k] + z * m[2][k];
}

// ---- The load (800701F8, 8006FA14).

void sw32(std::uint8_t* p) { std::swap(p[0], p[3]), std::swap(p[1], p[2]); }
void sw16(std::uint8_t* p) { std::swap(p[0], p[1]); }
std::uint8_t rev8(std::uint8_t b) {
  std::uint8_t r = 0;
  for (int i = 0; i < 8; ++i) r |= std::uint8_t(((b >> i) & 1) << (7 - i));
  return r;
}

void swap_file(std::uint8_t* s) {  // 8006FA14: little-endian file -> big-endian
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
  std::memcpy(l.pad78, r + 0x78, 4);
  for (int k = 0; k < 4; ++k) l.f7c[k] = bef(r + 0x7C + k * 4);
}

// ---- The sample.

// The radius fade (80070C0C): 1 inside `inner`, 0 past `outer`, linear between.
float fade(const RtlLight& l, double d2) {
  if (!(l.inner < l.outer)) return 1.0f;
  double w = 1.0;
  const double t = double(float((sqrt_(d2) - double(l.inner)) / (double(l.outer) - double(l.inner))));
  if (1.0 < t || 0.0 <= t) w = (1.0 < t) ? 0.0 : double(float(1.0 - t));
  return float(w);
}

void insert(float w, const RtlLight* l, RtlSample& b) {  // 8007057C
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
    for (int k = 0; k < 3; ++k) o[k] = float(-1.0 * double(l.dir[k]));  // 8000CA1C(DAT_8019914C)
  } else {
    for (int k = 0; k < 3; ++k) o[k] = pos[k] - l.pos[k];  // 8000EDF8
  }
}

// 80070C0C's body for one light (type != 0).
void gather_one(const RtlLight& l, RtlSample& b, const float* pos, int mask, int needs_group) {
  {
    const std::uint8_t t = l.type;
    if (mask >= 0 && t != 7) {
      if ((l.mask >> mask) & 1) return;
      const unsigned g = l.group;
      if (!((g == 0 || t != 5 || ((g >> mask) & 1)) && (needs_group == 0 || g != 0))) return;
    }
    if (l.bits & 0x80) return;  // 0x800000: off
    const double d2 = pos ? double((pos[2] - l.pos[2]) * (pos[2] - l.pos[2]) + (pos[0] - l.pos[0]) * (pos[0] - l.pos[0]) +
                                   (pos[1] - l.pos[1]) * (pos[1] - l.pos[1]))
                          : 0.0;
    const bool inside = float(d2) < l.outer * l.outer;
    if (t == 5) {
      insert(2.0f, &l, b);  // DAT_80199150
    } else if (t == 1) {
      if (inside) {
        const float w = fade(l, d2);
        if (w != 0.0f && b.aw[2] <= w) insert(w, &l, b);
      }
    } else if (t == 7) {
      if (pos && inside) {
        const float w = fade(l, d2);
        if (w != 0.0f && b.scount < 3) b.sl[b.scount] = &l, b.sw[b.scount] = w, ++b.scount;
      }
    } else if (t <= 8) {  // 2, 3, 4, 6, 8
      if (inside) {
        const float w = fade(l, d2);
        if (w != 0.0f && b.dw[2] <= w) insert(w, &l, b);
        if (pos && (l.bits & 0x40)) {  // 0x400000: a main light
          if (&l == b.main) {
            b.mw = w;
            main_dir(b.mdir, l, pos);
          } else if (w != 0.0f && b.mw < w) {
            b.main = &l, b.mw = w, b.uid = l.uid;
            main_dir(b.mdir, l, pos);
            b.blend = 1.0f;  // DAT_80199148
          }
        }
      }
    }
  }
}

// 80070C0C(scale, set, buf, pos, mtx, mask): set 0 walks the dynamic list (80040E14, allocation order), else the
// set's lights; both until a type-0 light.
void gather(const RtlSet* s, RtlSample& b, const float* pos, int mask) {
  int needs_group = 0;
  if (mask >= 0) needs_group = (mask >> 4) & 1, mask &= 0xF;
  if (!s) {
    for (int r = g_dyn.used_head; r >= 0; r = g_dyn.next[r]) {
      if (g_dyn.rec[r].type == 0) return;
      gather_one(g_dyn.rec[r], b, pos, mask, needs_group);
    }
    return;
  }
  // (The original walks until a type-0 light; the port stops at the set's 128.)
  for (int i = 0; i < 128; ++i) {
    if (s->light[i].type == 0) return;
    gather_one(s->light[i], b, pos, mask, needs_group);
  }
}

float shadow_of(const RtlSample& b, const RtlLight& l) {  // the strongest shadow of the light's group
  float m = 0.0f;
  for (int j = 0; j < b.scount; ++j) {
    const RtlLight& sh = *b.sl[j];
    if ((sh.group == 0 || (l.group & sh.group) != 0) && m <= b.sw[j]) m = b.sw[j];
  }
  return m;
}

void build(float scale, const float* pos, const float (*mtx)[4], RtlSample& b) {  // 80070690
  const float (*cam)[4] = GameCamera().mtx;  // 80313268
  for (int i = 0; i < 3; ++i) {
    RtlLight* l = const_cast<RtlLight*>(b.dl[i]);  // (the original writes the light's current colour)
    float* d = b.dir[i];
    if (!l) {
      b.col[i][0] = b.col[i][1] = b.col[i][2] = 0.0f;
      d[0] = 0.0f, d[1] = 1.0f, d[2] = 0.0f;  // DAT_801B0EFC
    } else {
      bool dark = false;
      const std::uint8_t t = l->type;
      auto take_a = [&] { l->cur[0] = l->col_a[0], l->cur[1] = l->col_a[1], l->cur[2] = l->col_a[2]; };
      auto toward = [&] {  // 8000EDF8 + 8000CB74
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
      } else {  // 0, 1, 5, 7 (and above 8): (0, 0, 1) turned by the angles, in the camera's frame
        take_a();
        d[0] = 0.0f, d[1] = 0.0f, d[2] = 1.0f;
        rot_x(d, l->ang_x);
        rot_y(d, l->ang_y);
        rotate(d, cam);
        b.dw[i] = 1.0f;
      }
      if (dark) {
        b.col[i][0] = b.col[i][1] = b.col[i][2] = 0.0f;
      } else {
        const float k = b.dw[i] * l->intensity * (1.0f - shadow_of(b, *l));
        for (int c = 0; c < 3; ++c) b.col[i][c] = l->cur[c] * k;
        if (l->bits & 0x20) {  // 0x200000: in the summed direction
          for (int c = 0; c < 3; ++c) b.sum[c] = d[c] * k + b.sum[c];
          b.sum_w = b.sum_w + k;
        }
      }
    }
    if (mtx) rotate(d, mtx);
  }
  if (scale != 1.0f)
    for (auto& c : b.col)
      for (float& x : c) x = float(double(x) * scale);
  b.amb[0] = b.amb[1] = b.amb[2] = 0.0f;  // DAT_801B0ECC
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

void main_light(RtlSample& b) {  // 80071128: the main light's direction, blended when it changes
  if (b.main && g_dt != 0.0f && (b.main->type == 3 || b.main->type == 8))
    for (int c = 0; c < 3; ++c) b.mdir[c] = float(rand01() - 0.5) * 0.1f + b.mdir[c];  // DAT_801BB46C..74
  if (b.mw != 0.0f) normalize(b.mdir, b.mdir);
  if (b.blend == 0.0f) {
    for (int c = 0; c < 3; ++c) b.out_dir[c] = b.mdir[c];
    b.out_w = b.mw;
  } else {
    if (b.blend == 1.0f) {
      for (int c = 0; c < 3; ++c) b.pdir[c] = b.out_dir[c];
      b.pw = b.out_w;
      b.blend = 0.999f;  // DAT_80199160
    }
    const float t = b.blend;
    for (int c = 0; c < 3; ++c) b.out_dir[c] = b.pdir[c] * t + b.mdir[c] * (1.0f - t);  // 8000CE8C
    normalize(b.out_dir, b.out_dir);
    b.out_w = b.pw * t + b.mw * (1.0f - t);
    b.blend = std::max(0.0f, t - g_dt * 2.0f);  // DAT_80408800
  }
}

void sample_reset(RtlSample& b, bool full) {  // 8007042C
  for (int i = 0; i < 3; ++i) b.al[i] = nullptr, b.dl[i] = nullptr, b.aw[i] = 0.0f, b.dw[i] = 0.0f;
  b.amb[0] = b.amb[1] = b.amb[2] = 0.0f;
  b.k120 = 1.0f;
  b.scount = 0;
  for (int i = 0; i < 3; ++i) {
    b.col[i][0] = b.col[i][1] = b.col[i][2] = 0.0f;
    b.dir[i][0] = 1.0f, b.dir[i][1] = 0.0f, b.dir[i][2] = 0.0f;  // DAT_801B0EF0
  }
  if (full) b.uid = 0, b.main = nullptr, b.out_w = 0.0f, b.mw = 0.0f, b.blend = 0.0f;
}

void update_light(float dt, RtlLight& l) {  // 800712E4
  auto lerp = [&](const float a[3], const float b[3], float t) {
    for (int c = 0; c < 3; ++c) l.cur[c] = a[c] * t + b[c] * (1.0f - t);
  };
  auto clamp01 = [](float x) { return x < 0.0f ? 0.0f : (1.0f < x ? 1.0f : x); };
  if (l.type == 3) {  // flicker: B while the timer is negative, A while positive
    if (l.timer < 0.0f) {
      l.timer = float(double(l.timer) + dt);
      for (int c = 0; c < 3; ++c) l.cur[c] = l.col_b[c];
      if (0.0f <= l.timer) l.timer = float(double(rand01()) * l.on_range + l.on_base);
    } else {
      l.timer = float(double(l.timer) - dt);
      for (int c = 0; c < 3; ++c) l.cur[c] = l.col_a[c];
      if (l.timer <= 0.0f) l.timer = -l.off_base - float(double(rand01()) * l.off_range);
    }
  } else if (l.type == 6) {  // fade between A and B over |period|
    const float f = l.period;
    if (f < 0.0f) {
      const float v = float(double(l.timer) - dt);
      l.timer = v;
      const float c = clamp01(v / f);
      lerp(l.col_b, l.col_a, c);
      if (l.timer <= l.period) l.timer = 0.0f, l.period = float(double(rand01()) * l.on_range + l.on_base);
    } else {
      const float v = float(double(l.timer) + dt);
      l.timer = v;
      const float c = clamp01(v / f);
      lerp(l.col_a, l.col_b, c);
      if (l.period <= l.timer) l.timer = 0.0f, l.period = -l.off_base - float(double(rand01()) * l.off_range);
    }
  } else if (l.type == 8) {  // oscillate at a random rate, reversed every off_base seconds
    const float ph = l.phase;
    lerp(l.col_b, l.col_a, ph);
    l.phase = clamp01(float(double(l.rate) * dt + ph));
    l.timer = float(double(l.timer) - dt);
    if (l.timer <= 0.0f) {
      l.timer = l.off_base;
      const float r = float(double(rand01()) * l.on_range + l.on_base);
      l.rate = l.rate < 0.0f ? r : -r;
    }
  }
}

}  // namespace

std::unique_ptr<RtlSet> RtlLoad(const char* path) {  // 800701F8
  std::vector<std::uint8_t> raw(0x4F84, 0);  // (memset 0x4F84)
  const int n = NuFileLoadBuffer(path, raw.data(), int(raw.size()));
  if (n <= 0) return nullptr;
  swap_file(raw.data());
  std::uint8_t* s = raw.data();
  const std::uint32_t v = std::uint32_t(s[0]) << 24 | s[1] << 16 | s[2] << 8 | s[3];
  bool ids = true;
  if (v == 2) {
    stub_hit(0x800701F8, ".rtl version 2 (none on the disc)");
    return nullptr;
  } else if (v == 1) {
    std::fprintf(stderr, "[rtl] Out of date light set V1 (%s)\n", path);  // 80009948 (a fatal message)
    ids = false;
  } else if (v == 3) {
    // The 32 records after the 64 lights move to their place after 128; lights 64..127 get type 0.
    for (int i = 31; i >= 0; --i) std::memmove(s + 0x4604 + i * 0x4C, s + 0x2304 + i * 0x4C, 0x4C);
    for (int i = 64; i < 128; ++i) s[4 + i * 0x8C + 0x58] = 0;
  }
  auto set = std::make_unique<RtlSet>();
  for (int i = 0; i < 128; ++i) parse_light(set->light[i], s + 4 + i * 0x8C);
  std::memcpy(set->extra, s + 0x4604, sizeof set->extra);
  if (ids)
    for (RtlLight& l : set->light) {
      l.uid = g_uid;
      std::uint16_t nx = std::uint16_t(g_uid + 1);
      if (nx == 0) nx = std::uint16_t(g_uid + 2);
      g_uid = nx;
      if (l.intensity < 1.0f) l.intensity = 1.0f;  // DAT_80199130
    }
  set->head = 4;  // DAT_804087F0
  return set;
}

int RtlFindId(const RtlSet* s, unsigned id) {  // 80071668
  if (!s) return -1;
  for (int i = 0; i < 128; ++i)
    if (s->light[i].type != 0 && s->light[i].id == id) return i;
  return -1;
}

const float* RtlLightDir(const RtlSet* s, int i) {  // 80071CC8 (index <= 0x80 accepted)
  if (!s || i < 0 || 0x80 < unsigned(i) || i >= 128) return nullptr;
  return s->light[i].dir;
}

void RtlUpdate(float dt, RtlSet* s) {  // 80071848
  g_dt = dt;
  for (int r = g_dyn.n ? g_dyn.used_head : -1; r >= 0; r = g_dyn.next[r]) update_light(dt, g_dyn.rec[r]);
  if (!s) return;
  for (int i = 0; i < 128 && s->light[i].type != 0; ++i) update_light(dt, s->light[i]);
}

void RtlSampleAt(float scale, const RtlSet* s, RtlSample* b, const float* pos, const float (*mtx)[4], int mask) {
  RtlSample tmp;  // 80071720
  if (!b) {
    b = &tmp;
    b->sum_w = 0.0f;
    sample_reset(*b, true);
  } else {
    b->sum_w = 0.0f;
    sample_reset(*b, false);
    if (b->main && b->main->uid != b->uid) b->mw = 0.0f, b->uid = 0, b->main = nullptr;
  }
  static const bool no_dyn = std::getenv("LSW_NO_DYNLIGHTS") != nullptr;  // (test hook, not in the original)
  if (g_dyn.n && g_dyn_on && !no_dyn) gather(nullptr, *b, pos, mask);  // the dynamic list first
  if (s) gather(s, *b, pos, mask);
  build(scale, pos, mtx, *b);
  main_light(*b);
}

void RtlDynInit(int n) {  // 80071E0C (80040B4C(n, 0x8C, arena, end, 0x10): the free list 0..n-1 in order)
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

int RtlDynAdd() {  // 8006F8B0
  if (!g_dyn.n) return -1;
  const int r = dyn_alloc();
  if (r < 0) return -1;
  RtlLight& l = g_dyn.rec[r];
  l.type = 2;
  l.bits &= 0x7F;                       // (word +0x58 & 0xFF7FFFFF: on)
  l.ang_y = 0, l.group = 0, l.mask = 0, l.ang_x = 0;
  for (int c = 0; c < 3; ++c) l.pos[c] = 0.0f, l.col_a[c] = 1.0f, l.col_b[c] = 0.5f;  // 801B0ECC; 80199094 / 9C
  l.inner = 1.0f, l.outer = 2.0f;       // 80199094 / 80199098
  l.on_base = l.on_range = l.off_base = l.off_range = 0.1f;  // 801990A0
  l.timer = 0.0f, l.period = 0.0f;      // 801990A4
  l.intensity = 1.0f;
  l.dir[0] = 0.0f, l.dir[1] = 0.0f, l.dir[2] = 1.0f;
  rot_x(l.dir, 0);
  rot_y(l.dir, l.ang_y);
  l.uid = g_uid;                        // (as at the load: DAT_80408804, 0 skipped)
  std::uint16_t nx = std::uint16_t(g_uid + 1);
  if (nx == 0) nx = std::uint16_t(g_uid + 2);
  g_uid = nx;
  ++g_dyn_count;
  return r;
}

void RtlDynFree(int i) {  // 800718FC
  if (dyn_at(i)) dyn_release(i), --g_dyn_count;
}

bool RtlDynSetType(int i, int type) {  // 80071A70
  if (unsigned(type - 1) >= 8u) return false;
  RtlLight* l = dyn_at(i);
  if (!l) return false;
  l->type = std::uint8_t(type);
  return true;
}

bool RtlDynSetPos(int i, const float* pos) {  // 80071AEC
  RtlLight* l = dyn_at(i);
  if (!l || !pos) return false;
  l->pos[0] = pos[0], l->pos[1] = pos[1], l->pos[2] = pos[2];
  return true;
}

bool RtlDynSetRadius(float inner, float outer, int i) {  // 80071B78
  RtlLight* l = dyn_at(i);
  if (!l) return false;
  l->inner = inner;
  l->outer = inner <= outer ? outer : inner;
  return true;
}

bool RtlDynSetColours(int i, const float* a, const float* b) {  // 80071C04
  RtlLight* l = dyn_at(i);
  if (!l || (!a && !b)) return false;
  if (a) l->col_a[0] = a[0], l->col_a[1] = a[1], l->col_a[2] = a[2];
  if (b) l->col_b[0] = b[0], l->col_b[1] = b[1], l->col_b[2] = b[2];
  return true;
}

int RtlDynSetOn(int i, bool on) {  // 80071D08
  RtlLight* l = dyn_at(i);
  if (!l) return 0;
  const int was = (l->bits & 0x80) ? 0 : 1;
  l->bits = std::uint8_t((on ? 0 : 0x80) | (l->bits & 0x7F));
  return was;
}

int RtlDynEnable(int on) {  // 80071D90
  const int old = g_dyn_on;
  g_dyn_on = on;
  return old;
}

int RtlDynClear() {  // 80071DA0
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

int RtlDynCount() { return g_dyn_count; }

const RtlLight* RtlDynAt(int i) { return dyn_at(i); }

void RtlApply(const RtlSample& b) {  // 800716D4
  NuLightSetDirectional(b.dir[0], b.col[0], b.dir[1], b.col[1], b.dir[2], b.col[2]);
  NuLightSetAmbient(b.amb);
}

void RtlLevelLoad(LevelWorld& w) {  // 8013F9E0 (+ 800CAEC0's lookup, 800CB6C4..800CB700)
  w.rtl.reset();
  w.rtl_main = nullptr;
  w.rtl_main_index = -1;
  if (!(w.flags & 4)) return;
  w.rtl = RtlLoad((w.base + ".rtl").c_str());  // "%s.rtl" (801AEF00)
  w.rtl_main_index = RtlFindId(w.rtl.get(), 1);  // DAT_80409418 (.sdata 1)
  if (w.rtl_main_index != -1) w.rtl_main = RtlLightDir(w.rtl.get(), w.rtl_main_index);
  if (w.rtl) {
    int n = 0, types[16] = {};
    for (const RtlLight& l : w.rtl->light) if (l.type) ++n, ++types[l.type & 15];
    std::fprintf(stderr, "[rtl] %s.rtl: %d lights (point %d, flicker %d, dir %d, global %d, fade %d, shadow %d, osc %d, "
                 "ambient %d), id-1 light %d\n", w.base.c_str(), n, types[2], types[3], types[4], types[5], types[6],
                 types[7], types[8], types[1], w.rtl_main_index);
  }
}

void RtlSampleAmbient() {  // 8013FA74
  const LevelWorld* w = CurrentWorld();
  RtlSample b;
  RtlSampleAt(1.0f, w ? w->rtl.get() : nullptr, &b, nullptr, nullptr, 0x10);  // DAT_801AEF4C
  RtlApply(b);
  NuLightSetAmbient(b.amb);  // 8002DB1C({ambient, 128 (DAT_801AEF50)})
}

void RtlSampleInit(const float* pos, RtlSample& b) {  // 8013FB54
  sample_reset(b, false);  // 800716B0
  if (pos) {
    const LevelWorld* w = CurrentWorld();
    RtlSampleAt(1.0f, w ? w->rtl.get() : nullptr, &b, pos, nullptr, -1);  // DAT_801AEF54
  }
}

void RtlLightsBlack() {  // 8013FBB4
  static const float zero[3] = {0.0f, 0.0f, 0.0f};
  static const float dir[3] = {1.0f, 0.0f, 0.0f};  // 801B0EF0
  NuLightSetDirectional(dir, zero, dir, zero, dir, zero);
  NuLightSetAmbient(zero);  // 801B0ECC
}

void RtlCreatureLights(const Creature& c) {  // 8013F548 (param = the creature's +0 self pointer)
  if (ExtraOn(1)) {  // silhouettes (DAT_801D59A6): all lights black
    RtlLightsBlack();
    return;
  }
  if (c.dead) {  // +0x28F: the sample as it is
    NuLightSetDirectional(c.rtl.dir[0], c.rtl.col[0], c.rtl.dir[1], c.rtl.col[1], c.rtl.dir[2], c.rtl.col[2]);
    NuLightSetAmbient(c.rtl.amb);
    return;
  }
  float amb[3], col[3][3], dir[3][3];
  std::memcpy(amb, c.light_amb, sizeof amb);
  std::memcpy(col, c.light_col, sizeof col);
  std::memcpy(dir, c.light_dir, sizeof dir);
  double k = 1.0;  // DAT_801AEEC8
  double r, g, b;  // the factors for the red / green / blue channels
  if (double(c.x1044) <= 0.0) {
    bool plain = true;
    double t = 0.0;
    if ((c.f20c & 0x1000000u) && 0.0 < (t = double(c.ai.x6f8))) {
      // The highlight: from 2 s on always, before that 0.2 s on in every 0.4 (8000B2C4 = fmod).
      plain = t < 2.0 && double(fmod_(t, 0.4000000059604645)) < 0.20000000298023224;
    }
    if (plain) {
      if (0.0f < c.x102c && c.player != -1) {  // the respawn blink: 1 + sin over 0.5 s (DAT_80409440 = 2.5)
        const double f = fmod_(double(2.5f - c.x102c), 0.5);
        const std::uint32_t a = std::uint32_t(std::int32_t(float(f + f) * 65536.0f));
        k = double(float(double(NuSin(a & 0xFFFF)) + 1.0));
      }
      const float d = c.ai.x70c;
      if (0.0f < d) {
        const float f = d < 1.0f ? 1.0f - d * 0.334f : 0.666f;  // DAT_801AEEF4 / 801AEEF0
        if (double(f) != 1.0) k = double(float(k * double(f)));
      }
      r = g = b = k;
      if (0.0f < c.ai.x710) {
        // (The test reads +0x70C, as the original does.)
        const float f = c.ai.x70c < 1.0f ? 1.0f - c.ai.x710 * -0.5f : 1.5f;  // DAT_801AEEFC / 801AEEF8
        if (double(f) != 1.0) r = g = b = double(float(k * double(f)));
      }
    } else if (c.player == 1) {
      r = 1.7000000476837158, g = 2.0, b = 1.399999976158142;
    } else {
      r = 1.399999976158142, g = 1.850000023841858, b = 2.0;
    }
  } else {  // a hit: toward (2, 0, 0) (DAT_80409A48..50) over 0.4 s
    const double f = double(float(double(c.x1044) / 0.4000000059604645));
    r = double(float(double(float(2.0 - k)) * f + k));
    g = double(float(double(float(0.0 - k)) * f + k));
    b = double(float(double(float(0.0 - k)) * f + k));
  }
  if (r != 1.0) {
    amb[0] = float(amb[0] * r);
    for (auto& cc : col) cc[0] = float(cc[0] * r);
  }
  if (g != 1.0) {
    amb[1] = float(amb[1] * g);
    for (auto& cc : col) cc[1] = float(cc[1] * g);
  }
  if (b != 1.0) {
    amb[2] = float(amb[2] * b);
    for (auto& cc : col) cc[2] = float(cc[2] * b);
  }
  if (c.type == 0x24) col[1][0] = col[1][1] = col[1][2] = col[2][0] = col[2][1] = col[2][2] = 0.0f;  // +0x1074
  NuLightSetDirectional(dir[0], col[0], dir[1], col[1], dir[2], col[2]);
  NuLightSetAmbient(amb);
}

}  // namespace lsw
