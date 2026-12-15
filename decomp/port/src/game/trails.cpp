// The blade trails: 8010A318, 8010AB90, 8010ACC0, 8010B140, 8010BB08. See trails.hpp.
#include "game/trails.hpp"

#include "game/level.hpp"
#include "lsw/port.hpp"
#include "nu2/ngc_geom.hpp"
#include "nu2/ngc_mtl.hpp"
#include "nu2/ngc_tex.hpp"
#include "nu2/nudlist.hpp"
#include "nu2/nufile.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

namespace lsw {

namespace {

// A point (0xE8 bytes, 802E2320): +0 next (older), +4 prev, +8 / +0x14 the blade's two ends, +0x20 / +0x2C their
// tangents, +0x2C + 12 i / +0x80 + 12 i (i 1..n-1) the curve points towards the next newer point, +0xE0 n, +0xE4
// the time left.
struct Point {
  Point* next = nullptr;
  Point* prev = nullptr;
  float a[3] = {}, b[3] = {};
  float ta[3] = {}, tb[3] = {};
  float ca[8][3] = {}, cb[8][3] = {};
  int n = 0;
  float timer = 0.0f;
};

// A trail (0x20 bytes, 802E9720): +0 next, +4 prev, +8 the points (newest first), +0xC its index (short), +0xE the
// material (0 / 1), +0x10 added to this frame, +0x14 the owner's slot, +0x18 the colour, +0x1C the owner.
struct Trail {
  Trail* next = nullptr;
  Trail* prev = nullptr;
  Point* points = nullptr;
  std::int16_t index = 0;
  std::uint8_t mtl = 0;
  int touched = 0;
  void** slot = nullptr;
  std::uint32_t colour = 0;
  Creature* owner = nullptr;
};

Trail g_trails[32];             // 802E9720
Point g_points[128];            // 802E2320
Trail* g_free_trails = nullptr; // DAT_8040A740
Trail* g_active = nullptr;      // DAT_8040A744
Point* g_free_points = nullptr; // DAT_8040A738

struct Mtl {
  std::uint8_t src[0x11C] = {};
  NuMtl mtl;
};
Mtl g_mtl[2];  // DAT_8040A748 (layer 0xF, sort 500), DAT_8040A74C (layer 0, sort 1)
bool g_made = false;
std::vector<std::uint8_t> g_tex_file;

bool trace() {
  static const bool t = std::getenv("LSW_TRACE_TRAILS") != nullptr;  // (not in the original)
  return t;
}

void put_be32(std::uint8_t* p, std::uint32_t v) {
  p[0] = std::uint8_t(v >> 24), p[1] = std::uint8_t(v >> 16), p[2] = std::uint8_t(v >> 8), p[3] = std::uint8_t(v);
}
void put_be16(std::uint8_t* p, std::uint16_t v) { p[0] = std::uint8_t(v >> 8), p[1] = std::uint8_t(v); }
void put_bef(std::uint8_t* p, float f) {
  std::uint32_t u;
  std::memcpy(&u, &f, 4);
  put_be32(p, u);
}

// nutex 80024DC8 ("stuff\streak.pnt" -> ".ctx") into a 32-aligned buffer, then NuTexCreate.
int load_texture(const char* ctx) {
  const int size = NuFileSize(ctx);
  if (size <= 0x40) return 0;
  g_tex_file.assign(std::size_t(size) + 32, 0);
  std::uint8_t* at = g_tex_file.data() + ((32 - (reinterpret_cast<std::uintptr_t>(g_tex_file.data()) & 31)) & 31);
  if (NuFileLoadBuffer(ctx, at, size) != size) return 0;
  return NuTexCreate(at);
}

// 80024A34(1, layer, 1) defaults, then 8010B140's bytes.
void make(Mtl& m, int layer, int sort, int tid) {
  std::uint8_t* s = m.src;
  std::memset(s, 0, sizeof m.src);
  s[0xB9] = 1, s[0xC2] = 1, s[0xC7] = 1, s[0xBF] = 2;
  put_bef(s + 0xF0, 1.0f);
  s[0xA7] = std::uint8_t(layer);
  s[0xBB] = 0, s[0xBC] = 0, s[0xBE] = 0;
  put_bef(s + 0xF0, 1.0f);  // DAT_801AA110
  s[0xB8] = 1, s[0xB9] = 1, s[0xBF] = 2;
  put_be16(s + 0xF8, std::uint16_t(sort));
  s[0xC0] = 1;
  s[0x111] = 0x90;
  put_bef(s + 0xE0, 5.0f);  // DAT_801AA114
  put_be32(s + 0xF4, std::uint32_t(tid));
  m.mtl = NuMtl{};
  m.mtl.src = s;
  m.mtl.tid = tid;
  NuMtlCompile(m.mtl);  // numtl_80024CD4
  NuDlRegisterDynamicMaterial(m.mtl, sort + 0x20000 * layer);  // (80012AB4)
}

// The curve between the newer point nw and the older q (stored in q, q->n steps): Bezier nw.a, nw.a + nw.ta,
// q.a - q.ta, q.a (and the same for b).
void curve(const Point* nw, Point* q) {
  const float one = 1.0f, three = 3.0f;  // DAT_801AA0D0 / DAT_801AA0D8
  for (int i = 1; i < q->n; ++i) {
    for (int half = 0; half < 2; ++half) {
      const float* na = half ? nw->b : nw->a;
      const float* nt = half ? nw->tb : nw->ta;
      const float* qa = half ? q->b : q->a;
      const float* qt = half ? q->tb : q->ta;
      float* out = half ? q->cb[i] : q->ca[i];
      const float t = float(i) * (one / float(q->n));
      float m98[3], c1[3], c2[3];
      for (int k = 0; k < 3; ++k) m98[k] = float(double(qt[k]) * -1.0);  // 8000CA1C(-1)
      for (int k = 0; k < 3; ++k) c1[k] = na[k] + nt[k];                    // 8000EDD4
      for (int k = 0; k < 3; ++k) c2[k] = qa[k] + m98[k];
      const float u = one - t, f2 = t * three;
      const float f4 = f2 * u * u, f5 = u * u * u, f1 = f2 * t * u, f3 = t * t * t;
      for (int k = 0; k < 3; ++k) out[k] = f3 * qa[k] + f1 * c2[k] + f5 * na[k] + f4 * c1[k];
    }
  }
}

void scale3(float* v, float s) {  // 8000CA1C
  for (int k = 0; k < 3; ++k) v[k] = float(double(v[k]) * double(s));
}

// 8010BB08's / 8010AB90's point unlink: out of the trail's list, onto the free list.
void free_point(Trail* t, Point* p) {
  if (!p->prev) t->points = p->next;
  else p->prev->next = p->next;
  if (p->next) p->next->prev = p->prev;
  p->next = g_free_points;
  g_free_points = p;
}
void free_trail(Trail* t) {
  if (!t->prev) g_active = t->next;
  else t->prev->next = t->next;
  if (t->next) t->next->prev = t->prev;
  t->next = g_free_trails;
  g_free_trails = t;
}

// 80140E78-style geometry (kept 4 frames, as effects.cpp; not in the original, whose buffer is the frame's).
struct GeomBuf {
  std::unique_ptr<std::uint8_t[]> mem;
  const std::uint8_t* base = nullptr;
  std::size_t size = 0;
};
std::vector<GeomBuf> g_ring[4];
int g_ring_cur = 0;

struct Vert {
  float p[3];
  std::uint32_t col;
  float s, t;
};

// nurndr_80027834(verts, n, 0, mtl) -> 800262BC: a triangle strip (0x98) of n vertices (0x14 bytes: position,
// colour bytes R G B A (the word's bytes reversed), S T s16 x 16383 (DAT_80191594)) with the identity matrix
// (801B0F08), into the material's dynamic list.
void draw_strip(const std::vector<Vert>& v, NuMtl& mtl) {
  const int n = int(v.size());
  if (n == 0) return;
  const std::size_t dl = (4 + std::size_t(n) * 0x14 + 31) & ~std::size_t(31);
  GeomBuf g;
  g.mem = std::make_unique<std::uint8_t[]>(dl + 0x50 + 32);  // (zeroed)
  std::uint8_t* base = g.mem.get() + ((32 - (reinterpret_cast<std::uintptr_t>(g.mem.get()) & 31)) & 31);
  base[0] = 0, base[1] = 0x98;
  put_be16(base + 2, std::uint16_t(n));
  std::uint8_t* o = base + 4;
  for (const Vert& x : v) {
    for (int j = 0; j < 3; ++j) put_bef(o + j * 4, x.p[j]);
    o[12] = std::uint8_t(x.col), o[13] = std::uint8_t(x.col >> 8), o[14] = std::uint8_t(x.col >> 16);
    o[15] = std::uint8_t(x.col >> 24);
    put_be16(o + 16, std::uint16_t(std::int16_t(int(x.s * 16383.0f))));
    put_be16(o + 18, std::uint16_t(std::int16_t(int(x.t * 16383.0f))));
    o += 0x14;
  }
  std::uint8_t* rec = base + dl;
  rec[0] = 1;
  put_be32(rec + 4, 0xE80u);
  put_be32(rec + 0x24, std::uint32_t(std::int32_t(base - (rec + 0x24))));
  put_be32(rec + 0x28, std::uint32_t(dl));
  g.base = base, g.size = dl + 0x50;
  g_ring[g_ring_cur].push_back(std::move(g));
  NuDlDrawDynamic(mtl, rec);
}

}  // namespace

void TrailsInit() {  // 8010B140
  for (int i = 0; i < 32; ++i) {
    g_trails[i] = Trail{};
    g_trails[i].index = std::int16_t(i);
    g_trails[i].next = i < 31 ? &g_trails[i + 1] : nullptr;
    g_trails[i].prev = i > 0 ? &g_trails[i - 1] : nullptr;  // (rec 0's: 0)
  }
  g_free_trails = &g_trails[0];
  g_active = nullptr;
  for (int i = 0; i < 128; ++i) {
    g_points[i] = Point{};
    g_points[i].next = i < 127 ? &g_points[i + 1] : nullptr;
    g_points[i].prev = i > 0 ? &g_points[i - 1] : nullptr;
  }
  g_free_points = &g_points[0];
  if (!g_made) {
    const int tid = load_texture("stuff\\streak.ctx");
    if (!tid) std::fprintf(stderr, "[trails] stuff\\streak.ctx not loaded: trails untextured\n");
    make(g_mtl[0], 0xF, 500, tid);  // 80024C40(1, 0xF)
    make(g_mtl[1], 0, 1, tid);      // 80024C18(1) (layer DAT_80407D20 = 0)
    g_made = true;
  }
}

void TrailsClear() {  // 8010BB08
  while (g_active) {
    Trail* t = g_active;
    while (t->points) free_point(t, t->points);
    free_trail(t);
  }
}

void TrailsUpdate(float dt) {  // 8010AB90
  if (dt == 0.0f) return;  // DAT_801AA0E4
  for (Trail* t = g_active; t;) {
    Trail* next = t->next;
    if (t->touched == 0 && t->slot && *t->slot == t) {
      *t->slot = nullptr;
      t->slot = nullptr;
    }
    t->touched = 0;
    for (Point* p = t->points; p; p = p->next) {
      const float left = float(double(p->timer) - double(dt));
      p->timer = left;
      if (left <= 0.0f && !p->next) {
        free_point(t, p);
        break;
      }
    }
    if (!t->points) free_trail(t);
    t = next;
  }
}

void TrailsDraw() {  // 8010ACC0
  // (Not in the original: last frames' geometry forgotten and freed.)
  g_ring_cur = (g_ring_cur + 1) & 3;
  for (GeomBuf& g : g_ring[g_ring_cur]) NuGeomForget(g.base, g.size);
  g_ring[g_ring_cur].clear();
  if (!g_made) return;
  int trails = 0;
  for (Trail* t = g_active; t; t = t->next) {
    std::vector<Vert> v;
    for (const Point* p = t->points; p; p = p->next) {
      const float left = p->timer < 0.0f ? 0.0f : p->timer;  // DAT_801AA0F0
      const float f = float(t->colour >> 24) * left * 2.0f;  // DAT_80409914
      const int a = 255.0f < f ? 0xFF : int(f);              // DAT_801AA0F4
      const std::uint32_t col = std::uint32_t(a) << 24 | (t->colour & 0xFFFFFF);
      v.push_back({{p->a[0], p->a[1], p->a[2]}, col, 0.01f, 0.0f});  // DAT_801AA0F8
      v.push_back({{p->b[0], p->b[1], p->b[2]}, col, 0.99f, 0.0f});  // DAT_801AA0FC
      if (p->next && 1 < p->next->n) {
        const Point* q = p->next;
        for (int i = 1; i < q->n; ++i) {
          v.push_back({{q->ca[i][0], q->ca[i][1], q->ca[i][2]}, col, 0.01f, 0.0f});
          v.push_back({{q->cb[i][0], q->cb[i][1], q->cb[i][2]}, col, 1.01f, 0.0f});  // DAT_801AA100
        }
      }
    }
    const int n = int(v.size());
    const float total = float(n);
    for (int j = 0; j < n; j += 2) {
      const float tt = (float(j) / total) * 0.99f;
      v[std::size_t(j)].t = tt;
      v[std::size_t(j) + 1].t = tt;
    }
    draw_strip(v, g_mtl[t->mtl != 0 ? 1 : 0].mtl);
    ++trails;
    if (trace())
      std::fprintf(stderr, "[trails] trail %d (material %d): %d vertices, colour %08X\n", t->index, t->mtl, n,
                   unsigned(t->colour));
  }
}

void TrailAdd(float time, const float p[6], std::uint32_t colour, void** slot, int mtl, Creature* owner) {  // 8010A318
  Trail* t = static_cast<Trail*>(*slot);
  if (!t) {
    Trail* f = g_free_trails;
    if (f) {
      g_free_trails = f->next;
      f->next = g_active;
      if (g_active) g_active->prev = f;
      f->prev = nullptr;
      g_active = f;
      f->points = nullptr;
    }
    if (!f) return;
    f->slot = slot;
    *slot = f;
    f->colour = colour;
    f->mtl = std::uint8_t(mtl);
    f->owner = owner;
    t = f;
  }
  t->touched = 1;
  if (Point* f = g_free_points) {
    g_free_points = f->next;
    f->next = t->points;
    if (t->points) t->points->prev = f;
    f->prev = nullptr;
    t->points = f;
  }
  Point* h = t->points;
  if (!h) return;
  for (int k = 0; k < 3; ++k) h->a[k] = p[k], h->b[k] = p[3 + k];
  h->timer = time;
  Point* p1 = h->next;
  if (!p1) return;
  const float third = 0.33333334f;  // DAT_801AA0BC
  for (int k = 0; k < 3; ++k) h->ta[k] = p1->a[k] - h->a[k], h->tb[k] = p1->b[k] - h->b[k];  // 8000EDF8
  scale3(h->ta, third), scale3(h->tb, third);
  Point* p2 = p1->next;
  if (!p2) {
    for (int k = 0; k < 3; ++k) p1->ta[k] = p1->a[k] - h->a[k], p1->tb[k] = p1->b[k] - h->b[k];
    scale3(p1->ta, third), scale3(p1->tb, third);
  } else {
    for (int half = 0; half < 2; ++half) {
      const float* ha = half ? h->b : h->a;
      const float* a1 = half ? p1->b : p1->a;
      const float* a2 = half ? p2->b : p2->a;
      float* out = half ? p1->tb : p1->ta;
      float e[3], d[3];
      for (int k = 0; k < 3; ++k) e[k] = a1[k] - ha[k], d[k] = a2[k] - a1[k];
      for (int k = 0; k < 3; ++k) out[k] = float(double(d[k]) * 0.5 + double(e[k]));  // 8000CA44(0.5)
    }
    scale3(p1->ta, third), scale3(p1->tb, third);
    if (1 < p2->n) curve(p1, p2);
  }
  // (8000CB74 on h's and p1's b - a: the results are not used.)
  const float steps = g_frame_dt * 60.0f + g_frame_dt * 60.0f;  // DAT_80408E9C x DAT_801AA0DC, twice
  p1->n = 8.0f <= steps ? 8 : int(steps);                         // DAT_801AA0E0
  if (1 < p1->n) curve(h, p1);
  (void)owner;
}

}  // namespace lsw
