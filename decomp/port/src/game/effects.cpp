// config.c 80118E74 (the "rippleeffects" section), 8010B7D8 / 8010B940, and the effect pool 801409B4 /
// 80141158 / 80140ACC / 801410F4 / 80140E78 (port). See effects.hpp.
#include "game/effects.hpp"

#include "game/level.hpp"
#include "lsw/port.hpp"
#include "nu2/ngc_geom.hpp"
#include "nu2/ngc_mtl.hpp"
#include "nu2/ngc_tex.hpp"
#include "nu2/nudlist.hpp"
#include "nu2/nufile.hpp"
#include "nu2/numath.hpp"
#include "nu2/nustring.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace lsw {

namespace {

bool trace() {
  static const bool t = std::getenv("LSW_TRACE_EFFECTS") != nullptr;  // (not in the original)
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

// ---- the world's entries (+0x758 / +0x75C) ----

// A material made by 8010B7D8, with its description and texture file kept alive.
struct EffectMtl {
  std::uint8_t src[0x11C] = {};
  NuMtl mtl;
  std::vector<std::uint8_t> file;
};

struct EffectWorldState {
  std::vector<LevelEffect> entries;
};
std::vector<LevelEffect> g_entries;  // world +0x758 (count +0x75C)
EffectWorldState g_slots[2];
// The materials are never freed here (not in the original: 80024C64 frees them with the world; instances may
// still name one, so the port keeps them).
std::vector<std::unique_ptr<EffectMtl>> g_mtls;
std::uint8_t g_type_entry[2] = {0, 0};  // DAT_8040B1A0 (by type; never reset)

// 80007CA8 inside the section (its end is cut with a 0 while it is read).
const char* find(const std::string& sec, std::size_t from, const char* key, std::size_t* at) {
  if (from > sec.size()) return nullptr;
  const char* r = NuStrIStr(sec.c_str() + from, key);
  if (r && at) *at = std::size_t(r - sec.c_str());
  return r;
}

bool is_alnum_(unsigned c) { return c - 0x61 < 0x1A || c - 0x41 < 0x1A || c - 0x30 < 10 || c == 0x5F; }

// The integer reader: a '-' then digits, or digits (80007FF8 on them). found: the key is there; *got: digits read
// (else the last value read stays: Ghidra's local_70, shared by all eight).
int g_last_int = 0;
bool read_int(const std::string& sec, std::size_t from, const char* key, int* out) {
  const char* k = find(sec, from, key, nullptr);
  if (!k) return false;
  const char* p = k + std::strlen(key);
  char buf[0x20];
  int n = 0;
  unsigned c = std::uint8_t(*p);
  if (c - 0x30 < 10 || c == 0x2D) {
    do {
      buf[n] = p[n];
      ++n;
      c = std::uint8_t(p[n]);
    } while (c - 0x30 < 10 && n < 0x1F);
  }
  if (n != 0) {
    buf[n] = 0;
    g_last_int = std::atoi(buf);  // nustring_80007FF8
  }
  *out = g_last_int;
  return true;
}

// The float reader: digits with one '.', a leading '-' (800077E8 on them); otherwise as read_int (local_4c).
float g_last_float = 0.0f;
bool read_float(const std::string& sec, std::size_t from, const char* key, float* out) {
  const char* k = find(sec, from, key, nullptr);
  if (!k) return false;
  const char* p = k + std::strlen(key);
  char buf[0x40];
  int n = 0;
  bool dot = false;
  for (;;) {
    const unsigned c = std::uint8_t(p[n]);
    if (9 < c - 0x30 && (c != 0x2E || dot)) {
      if (n != 0) {
        buf[n] = 0;
        g_last_float = float(std::atof(buf));  // fn_800077E8
        break;
      }
      if (c != 0x2D) break;
    }
    if (c == 0x2E) dot = true;
    buf[n++] = char(c);
    if (n >= 0x3F) {  // (not in the original: its buffer is 32 bytes and unbounded)
      buf[n] = 0;
      g_last_float = float(std::atof(buf));
      break;
    }
  }
  *out = g_last_float;
  return true;
}

// 80141090: "WATEREFFECT" 0, "FORCEFIELD" 1 (801E1780, 0x10 apart; 80007D48 = strcmp, case kept), else -1.
int effect_type(const char* name) {
  static const char* const kNames[2] = {"WATEREFFECT", "FORCEFIELD"};
  for (int i = 0; i < 2; ++i)
    if (std::strcmp(kNames[i], name) == 0) return i;
  return -1;
}

// 80024DC8 ("stuff\<name>" + ".pnt" -> ".ctx") into a 32-aligned buffer, then NuTexCreate.
int load_texture(const char* ctx, std::vector<std::uint8_t>& file) {
  const int size = NuFileSize(ctx);
  if (size <= 0x40) return 0;
  file.assign(std::size_t(size) + 32, 0);
  std::uint8_t* at = file.data() + ((32 - (reinterpret_cast<std::uintptr_t>(file.data()) & 31)) & 31);
  if (NuFileLoadBuffer(ctx, at, size) != size) return 0;
  return NuTexCreate(at);
}

// 8010B7D8(name, &entry +0x28, ..): 80024C18(1) (80024A34: the defaults, layer DAT_80407D20 = 0, the dynamic
// registration 80012AB4), then +0xBB 0, +0xBC 0, +0xF0 1.0 (DAT_801AA140), +0xBE 1, +0xB8 2, +0xB9 1, +0xC0 1;
// the texture "stuff\" + name; none: the material is freed (80024C64) and the entry's is 0; else 80024CD4.
NuMtl* make_material(const char* name) {
  if (!name) return nullptr;
  auto em = std::make_unique<EffectMtl>();
  std::uint8_t* s = em->src;
  s[0xB9] = 1, s[0xC2] = 1, s[0xC7] = 1, s[0xBF] = 2;
  put_bef(s + 0xF0, 1.0f);
  s[0xA7] = 0;
  s[0xBB] = 0, s[0xBC] = 0;
  put_bef(s + 0xF0, 1.0f);
  s[0xBE] = 1, s[0xB8] = 2, s[0xB9] = 1, s[0xC0] = 1;
  const std::string ctx = std::string("stuff\\") + name + ".ctx";
  const int tid = load_texture(ctx.c_str(), em->file);
  if (trace()) std::fprintf(stderr, "[effects] material %s: texture %d\n", ctx.c_str(), tid);
  if (tid == 0) return nullptr;
  put_be32(s + 0xF4, std::uint32_t(tid));
  em->mtl.src = em->src;
  em->mtl.tid = tid;
  NuMtlCompile(em->mtl);  // 80024CD4
  NuDlRegisterDynamicMaterial(em->mtl, int(std::int16_t(be16(s + 0xF8))) + 0x20000 * s[0xA7]);  // (80012AB4)
  NuMtl* m = &em->mtl;
  g_mtls.push_back(std::move(em));
  return m;
}

// ---- the pool (DAT_804098D8) ----

constexpr int kMax = 0x40;
struct Inst {                       // 0x80 bytes
  float mtx[4][4] = {};             // +0x00
  float vel[3] = {};                // +0x40
  NuMtl* mtl = nullptr;             // +0x4C
  float scale = 0, scale0 = 0, scale1 = 0;  // +0x50 / +0x54 / +0x58
  std::uint8_t col[4] = {}, col0[4] = {}, col1[4] = {};  // +0x5C / +0x60 / +0x64 RGBA
  float time = 0, life = 0, delay = 0;      // +0x68 / +0x6C / +0x70
  std::uint16_t flags = 0;          // +0x74
  int next = -1, prev = -1;         // +0x78 / +0x7C (indices; -1 = null)
};
Inst g_inst[kMax];
bool g_pool = false;    // DAT_804098D8 != 0
int g_count = 0;        // +0x02
int g_free = -1;        // +0x08 (the free list, circular)
int g_head = -1;        // +0x0C (the newest; the active list is circular)
int g_oldest = -1;      // +0x10
int g_remove[kMax];     // DAT_80409A60
int g_remove_n = 0;     // DAT_80409A64
int g_no_list = 0;      // DAT_80409A68 (adds whose material has no dynamic list: none here)

// 80140E78's geometry, kept 4 frames (as ngc_shadow.cpp; not in the original, whose buffer is the frame's).
struct GeomBuf {
  std::unique_ptr<std::uint8_t[]> mem;
  const std::uint8_t* base = nullptr;
  std::size_t size = 0;
};
std::vector<GeomBuf> g_ring[4];
int g_ring_cur = 0;

// 80140E78 -> nurndr_80027834(verts, 4, matrix, mtl) -> 800262BC: a triangle strip (0x98) of 4 vertices
// (0x14 bytes: position, colour R G B (A << 1), U V s16 x 16383 (DAT_80191594)) drawn with the instance's
// matrix (8002C090(.., mtx, mtl, 0)). The port moves the vertices to world space here and draws with the
// identity (the same result), into the material's dynamic list.
void draw_inst(const Inst& e) {
  if (!e.mtl) return;
  const float s = e.scale;
  // (0, s, 0) (1, 0); (-s, 0, 0) (0, 0); (s, 0, 0) (1, 1); (0, -s, 0) (1, 0)
  const float loc[4][3] = {{0.0f, s, 0.0f}, {-s, 0.0f, 0.0f}, {s, 0.0f, 0.0f}, {0.0f, -s, 0.0f}};
  const float uv[4][2] = {{1.0f, 0.0f}, {0.0f, 0.0f}, {1.0f, 1.0f}, {1.0f, 0.0f}};
  constexpr std::size_t dl = (4 + 4 * 0x14 + 31) & ~std::size_t(31);
  GeomBuf g;
  g.mem = std::make_unique<std::uint8_t[]>(dl + 0x50 + 32);  // (zeroed)
  std::uint8_t* base = g.mem.get() + ((32 - (reinterpret_cast<std::uintptr_t>(g.mem.get()) & 31)) & 31);
  base[0] = 0, base[1] = 0x98;
  put_be16(base + 2, 4);
  std::uint8_t* v = base + 4;
  for (int k = 0; k < 4; ++k, v += 0x14) {
    const float* p = loc[k];
    const float(&m)[4][4] = e.mtx;
    for (int j = 0; j < 3; ++j) put_bef(v + j * 4, p[0] * m[0][j] + p[1] * m[1][j] + p[2] * m[2][j] + m[3][j]);
    // The colour word A << 25 | B << 16 | G << 8 | R, its bytes taken as R, G, B, then (A << 1) & 0xFF.
    v[12] = e.col[0], v[13] = e.col[1], v[14] = e.col[2], v[15] = std::uint8_t(e.col[3] << 1);
    put_be16(v + 16, std::uint16_t(std::int16_t(int(uv[k][0] * 16383.0f))));
    put_be16(v + 18, std::uint16_t(std::int16_t(int(uv[k][1] * 16383.0f))));
  }
  std::uint8_t* rec = base + dl;
  rec[0] = 1;
  put_be32(rec + 4, 0xE80u);
  put_be32(rec + 0x24, std::uint32_t(std::int32_t(base - (rec + 0x24))));
  put_be32(rec + 0x28, std::uint32_t(dl));
  g.base = base, g.size = dl + 0x50;
  g_ring[g_ring_cur].push_back(std::move(g));
  NuDlDrawDynamic(*e.mtl, rec);
}

}  // namespace

void EffectsBootLoad() {  // 801409B4(&DAT_804098D8, .., 0x40)
  // The instances in a circular free list (+0x78 next, +0x7C prev); +4 / +8 the first; +0xC / +0x10 0.
  for (int i = 0; i < kMax; ++i) {
    g_inst[i] = Inst{};
    g_inst[i].next = (i + 1) % kMax;
    g_inst[i].prev = (i + kMax - 1) % kMax;
  }
  g_count = 0, g_free = 0, g_head = -1, g_oldest = -1;
  g_remove_n = 0;
  g_pool = true;
}

void EffectsConfigure(LevelWorld& w) {  // 80118E74
  (void)w;
  g_entries.clear();
  const char* text = ConfigText();
  if (!text) return;
  static const char kStart[] = "rippleeffects_start", kEnd[] = "rippleeffects_end";
  std::vector<LevelEffect> ent;
  const char* q = text;
  while (const char* s = NuStrIStr(q, kStart)) {
    const char* body = s + std::strlen(kStart);
    const char* next = NuStrIStr(body, kStart);
    const char* end = NuStrIStr(body, kEnd);
    if (!end || (next && next < end)) {
      q = body;
      continue;
    }
    const std::string sec(body, end);  // (the end cut with a 0 while the section is read)
    ent.clear();                        // (+0x75C = 0)
    std::size_t pos = 0;                // iVar8: where the next "texture_name=\"" is looked for
    bool have = true;
    while (have && ent.size() < 2) {
      std::size_t t;
      if (!find(sec, pos, "texture_name=\"", &t)) break;  // (the original reads from address 0 then: not modelled)
      const std::size_t klen = std::strlen("texture_name=\"");
      char name[16];
      int n = 0;
      for (;;) {
        const unsigned c = std::uint8_t(sec[t + klen + std::size_t(n)]);
        if (c == 0x22 || !is_alnum_(c)) break;
        name[n] = char(c);
        if (++n > 0xE) break;
      }
      name[n] = 0;
      if (n < 1) {  // LAB_80119A0C
        pos = t + klen + 1;
        continue;
      }
      LevelEffect e;
      std::memcpy(e.texture, name, std::size_t(n) + 1);
      const std::size_t at = t + klen + std::size_t(n);  // iVar10 (every key below is looked for from here)
      std::size_t nt;
      have = find(sec, at, "texture_name=\"", &nt) != nullptr;
      pos = nt;
      std::size_t et;
      if (find(sec, at, "effect_type=\"", &et)) {
        const std::size_t b = et + std::strlen("effect_type=\"");
        char ty[0x20];
        int m = 0;
        do {
          const unsigned c = std::uint8_t(b + std::size_t(m) < sec.size() ? sec[b + std::size_t(m)] : 0);
          if (c == 0x22 || (!is_alnum_(c) && c != 0x20)) break;
          ty[m++] = char(c);
        } while (m < 0x1F);
        ty[m] = 0;
        int k;
        if (m > 0 && (k = effect_type(ty)) != -1) g_type_entry[k] = std::uint8_t(ent.size());  // (+0x75F)
      }
      int v;
      static const char* const kCol[8] = {"start_colour_r=", "start_colour_g=", "start_colour_b=", "start_colour_a=",
                                          "end_colour_r=",   "end_colour_g=",   "end_colour_b=",   "end_colour_a="};
      for (int i = 0; i < 8; ++i) {
        std::uint8_t* d = i < 4 ? &e.start_colour[i] : &e.end_colour[i - 4];
        if (read_int(sec, at, kCol[i], &v)) *d = std::uint8_t(v);
      }
      float f;
      if (read_float(sec, at, "life=", &f)) e.life = f;
      if (read_float(sec, at, "start_radius=", &f)) e.start_radius = f;
      if (read_float(sec, at, "end_radius=", &f)) e.end_radius = f;
      ent.push_back(e);
    }
    q = end + std::strlen(kEnd);
  }
  g_entries = ent;
  for (LevelEffect& e : g_entries) e.mtl = make_material(e.texture);  // 8010B7D8
  if (trace())
    for (std::size_t i = 0; i < g_entries.size(); ++i) {
      const LevelEffect& e = g_entries[i];
      std::fprintf(stderr,
                   "[effects] entry %d: %s colour %d %d %d %d -> %d %d %d %d life %.3f radius %.3f -> %.3f mtl %s"
                   " (types: water %d, force field %d)\n",
                   int(i), e.texture, e.start_colour[0], e.start_colour[1], e.start_colour[2], e.start_colour[3],
                   e.end_colour[0], e.end_colour[1], e.end_colour[2], e.end_colour[3], e.life, e.start_radius,
                   e.end_radius, e.mtl ? "yes" : "none", g_type_entry[0], g_type_entry[1]);
    }
}

bool LevelEffectsPresent() { return !g_entries.empty(); }

const LevelEffect* LevelEffectOfType(int type) {
  if (g_entries.empty() || type < 0 || type > 1) return nullptr;  // (the original reads world +0x758 regardless)
  const std::size_t i = g_type_entry[type];
  return i < g_entries.size() ? &g_entries[i] : nullptr;
}

void EffectMatrix(float m[4][4], const float n[3], const float pos[3]) {  // 8010B940
  // 800CFE08: yaw DAT_8040B120 = atan2(x, z), pitch DAT_8040B05C = -atan2(y, |xz|).
  const std::uint32_t yaw = std::uint16_t(NuAtan2D(n[0], n[2]));
  const std::uint32_t pitch = std::uint16_t(0u - NuAtan2D(n[1], std::sqrt(n[0] * n[0] + n[2] * n[2])));
  // 8000DD40: m = RotX(pitch).
  std::memset(m, 0, sizeof(float) * 16);
  const float c = NuCos(pitch), s = NuSin(pitch);
  m[0][0] = 1.0f, m[3][3] = 1.0f;
  m[1][1] = c, m[2][2] = c, m[1][2] = s, m[2][1] = -s;
  NuMtxRotateY(m, yaw);  // 8000E3C0
  for (int k = 0; k < 3; ++k) m[3][k] += pos[k];  // 8000DEF0
}

void EffectAdd(float scale0, float scale1, float duration, float delay, const float m[4][4],
               const std::uint8_t col0[4], const std::uint8_t col1[4], std::uint16_t flags, NuMtl* mtl,
               const float vel[3]) {  // 80141158
  if (!mtl || !g_pool) return;
  int got = -1;
  if (g_count < kMax) {
    const int p = g_free;
    int rest = -1;
    if (g_inst[p].next != p) {  // out of the free list
      g_inst[g_inst[p].next].prev = g_inst[p].prev;
      g_inst[g_inst[p].prev].next = g_inst[p].next;
      rest = g_inst[p].next;
    }
    if (g_head == -1) {
      g_inst[p].next = p, g_inst[p].prev = p;
    } else {  // after the newest
      const int h = g_head;
      g_inst[p].next = g_inst[h].next;
      g_inst[g_inst[h].next].prev = p;
      g_inst[p].prev = h;
      g_inst[h].next = p;
    }
    g_free = rest;
    ++g_count;
    g_head = p;
    got = p;
    if (g_count == kMax) g_free = -1;
  }
  if (got == -1) {  // full: the oldest is taken again
    got = g_oldest;
    g_head = got;
    g_oldest = g_inst[got].next;
  } else if (g_oldest == -1) {
    g_oldest = got;
  }
  Inst& e = g_inst[got];
  std::memcpy(e.mtx, m, sizeof e.mtx);
  e.mtl = mtl;
  if (!mtl->compiled) ++g_no_list;  // (+0xCC == 0)
  e.scale1 = scale1;
  e.scale = scale0, e.scale0 = scale0;
  e.flags = flags;
  std::memcpy(e.col1, col1, 4);
  std::memcpy(e.col, col0, 4), std::memcpy(e.col0, col0, 4);
  e.time = 0.0f;  // DAT_801AF080
  e.life = duration;
  e.delay = delay;
  for (int k = 0; k < 3; ++k) e.vel[k] = vel ? vel[k] : 0.0f;  // (DAT_801D5964)
  if (trace()) {
    static int n = 0;
    if (n++ < 5)
      std::fprintf(stderr, "[effects] add %d at %.2f %.2f %.2f: scale %.3f -> %.3f life %.3f flags %X (%d live)\n", got,
                   m[3][0], m[3][1], m[3][2], scale0, scale1, duration, flags, g_count);
  }
}

void EffectsUpdate() {  // 80140ACC
  if (!g_pool) return;
  const float dt = g_frame_dt;  // DAT_80408E9C
  int e = g_head;
  for (int i = 0; i < g_count; ++i) {
    int nx = e;
    if (e != -1) {
      Inst& x = g_inst[e];
      nx = x.next;
      if (x.life < x.time) {
        g_remove[g_remove_n++] = e;
      } else {
        if (x.delay <= 0.0f) {  // DAT_801AF06C
          const float t = x.time / x.life;
          if (x.flags & 1) x.scale = (x.scale1 - x.scale0) * t + x.scale0;
          auto lerp = [t](std::uint8_t a, std::uint8_t b) {
            return std::uint8_t(int(float(int(b) - int(a)) * t + float(a)));
          };
          if (x.flags & 2) x.col[3] = lerp(x.col0[3], x.col1[3]);
          if (x.flags & 4)
            for (int k = 0; k < 3; ++k) x.col[k] = lerp(x.col0[k], x.col1[k]);
          if (x.flags & 8)
            for (int k = 0; k < 3; ++k) x.mtx[3][k] += x.vel[k];  // (per frame, not scaled by dt)
        } else {
          x.delay -= dt;
        }
        x.time += dt;
      }
    }
    e = nx;
  }
  // The expired ones back to the free list. (When the newest goes while others stay, +0xC keeps naming it:
  // the original's unlink only moves the head when +0x7C is 0, which a circular list never has.)
  for (int i = 0; i < g_remove_n; ++i) {
    const int r = g_remove[i];
    if (r == g_oldest) g_oldest = g_inst[r].next;
    int head = g_head;
    const int fh = g_free;
    if (g_count != 0) {
      Inst& x = g_inst[r];
      if (x.prev == -1) head = x.next;
      else g_inst[x.prev].next = x.next;
      if (x.next != -1) g_inst[x.next].prev = x.prev;
      if (fh == -1) {
        x.prev = r, x.next = r;
      } else {
        x.next = g_inst[fh].next;
        g_inst[fh].next = r;
        x.prev = fh;
        g_inst[x.next].prev = r;
      }
      g_free = r;
      --g_count;
      g_head = head;
      if (g_count == 0) g_oldest = -1, g_head = -1;
    }
    g_remove[i] = 0;
  }
  g_remove_n = 0;
}

void EffectsDraw() {  // 801410F4
  // (Not in the original: last frames' geometry forgotten and freed.)
  g_ring_cur = (g_ring_cur + 1) & 3;
  for (GeomBuf& g : g_ring[g_ring_cur]) NuGeomForget(g.base, g.size);
  g_ring[g_ring_cur].clear();
  if (!g_pool) return;
  int e = g_head;
  for (int i = 0; i < g_count; ++i) {
    if (e != -1) {
      draw_inst(g_inst[e]);  // 80140E78
      e = g_inst[e].next;
    }
  }
}

void EffectsWorldSwitch(int from, int to) {
  if (from >= 0 && from < 2) g_slots[from].entries = std::move(g_entries);
  EffectWorldState& s = g_slots[to & 1];
  g_entries = std::move(s.entries);
  s = EffectWorldState{};
}

}  // namespace lsw
