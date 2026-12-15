// nu2api nu3d/ngc: geometry on GX (port of 80145F8C, the GEOMCALL handler; 80147E60 MTXLOAD).
//
// A geometry record (0x54 bytes in the file, big-endian):
//   +0x00 u8 resolved flag   +0x04 u32 vertex flags (below)   +0x08 u16
//   +0x0C u32 position-array count   +0x10 offset -> table of offsets to position arrays (morph frames)
//   +0x14 normals   +0x18 texture coordinates   +0x1C colours   +0x20 matrices (skinned)
//   +0x24 offset -> GX display list   +0x28 its size   +0x2C u16 count / +0x30 offset (0xC-byte records)
//   +0x34 matrix index list   +0x3C ...
// Vertex flags (80145F8C): POS 1 idx8 / 8 idx16 / 0x200 direct, 0x1000 = s16 (frac 10) else f32;
// NRM 0x40 idx8 / 0x100 idx16 / 0x40000 direct f32 (else s8 frac 6); CLR0 4 idx8 / 0x20 idx16 / 0x800 direct
// (RGBA6 indexed, RGBA8 direct); TEX0 2 idx8 / 0x10 idx16 / 0x400 direct, 0x2000 = u8 (frac 8) else s16
// (frac 9, 14 with 0x80); 0x4000 = PNMTXIDX direct (skinned: matrices from +0x20 by +0x34).
// The arrays and the display list are passed to GX as they are on the disc (aurora reads big-endian arrays).
#include "nu2/ngc_geom.hpp"

#include "tot/port.hpp"
#include "nu2/ngc_light.hpp"
#include "nu2/ngc_mtl.hpp"
#include "nu2/nugscn.hpp"
#include "nu2/nurndr.hpp"
#include "nu2/numath.hpp"

#include <dolphin/gx.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <deque>
#include <iterator>
#include <unordered_map>
#include <vector>

namespace tot {

namespace {

struct ArraySizes {  // bytes each indexed array is read over (max index + 1) x stride; 0 = unused
  std::uint32_t pos = 0, nrm = 0, clr = 0, tex = 0;
  bool ok = true;
};
std::unordered_map<const std::uint8_t*, ArraySizes> g_sizes;

// LSW1 801B1980: the default normal table (252 x s8 x, y, z, frac 6).
alignas(32) const std::uint8_t kDefaultNormals[] = {
#include "nu2/ngc_default_normals.inc"
};

Mtx g_mtx;  // DAT_8040A38C: the current model-view (an MTXLOAD payload's +4, or a TRANSFORM_REF's)

struct Desc {
  int type[4] = {GX_NONE, GX_NONE, GX_NONE, GX_NONE};  // POS NRM CLR0 TEX0
  int direct_size[4] = {0, 0, 0, 0};
  bool pnmtx = false;
};

Desc desc_of(std::uint32_t f) {
  Desc d;
  d.pnmtx = f & 0x4000;
  d.type[0] = (f & 1) ? GX_INDEX8 : (f & 8) ? GX_INDEX16 : (f & 0x200) ? GX_DIRECT : GX_NONE;
  d.direct_size[0] = (f & 0x1000) ? 6 : 12;
  if (f & 0x40140) d.type[1] = (f & 0x40000) ? GX_DIRECT : (f & 0x40) ? GX_INDEX8 : GX_INDEX16;
  d.direct_size[1] = (f & 0x40000) ? 12 : 3;
  if (f & 0x824) d.type[2] = (f & 4) ? GX_INDEX8 : (f & 0x20) ? GX_INDEX16 : GX_DIRECT;
  d.direct_size[2] = 4;
  if (f & 0x412) d.type[3] = (f & 2) ? GX_INDEX8 : (f & 0x10) ? GX_INDEX16 : GX_DIRECT;
  d.direct_size[3] = (f & 0x2000) ? 2 : 4;
  return d;
}

// Walks the GX display list once: the largest index each indexed attribute uses.
ArraySizes measure(const std::uint8_t* geom) {
  ArraySizes out;
  const std::uint32_t f = be32(geom + 4);
  const Desc d = desc_of(f);
  const std::uint8_t* dl = Rel(geom + 0x24);
  const std::uint32_t n = be32(geom + 0x28);
  int vsize = d.pnmtx ? 1 : 0;
  for (int a = 0; a < 4; ++a)
    vsize += d.type[a] == GX_INDEX8 ? 1 : d.type[a] == GX_INDEX16 ? 2 : d.type[a] == GX_DIRECT ? d.direct_size[a] : 0;
  int maxi[4] = {-1, -1, -1, -1};
  std::uint32_t o = 0;
  while (dl && o < n) {
    const std::uint8_t op = dl[o];
    if (op == 0) { ++o; continue; }
    const std::uint8_t prim = op & 0xF8;
    if (prim < 0x80 || prim > 0xB8 || prim == 0x88) { out.ok = false; break; }
    const std::uint32_t cnt = be16(dl + o + 1);
    o += 3;
    for (std::uint32_t v = 0; v < cnt; ++v) {
      const std::uint8_t* p = dl + o + (d.pnmtx ? 1 : 0);
      for (int a = 0; a < 4; ++a) {
        if (d.type[a] == GX_INDEX8) maxi[a] = std::max(maxi[a], int(*p)), p += 1;
        else if (d.type[a] == GX_INDEX16) maxi[a] = std::max(maxi[a], int(be16(p))), p += 2;
        else if (d.type[a] == GX_DIRECT) p += d.direct_size[a];
      }
      o += std::uint32_t(vsize);
    }
  }
  if (o != n) out.ok = false;
  const int stride[4] = {(f & 0x1000) ? 6 : 12, (f & 0x40000) ? 12 : 3, 3, (f & 0x2000) ? 2 : 4};
  out.pos = std::uint32_t((maxi[0] + 1) * stride[0]);
  out.nrm = std::uint32_t((maxi[1] + 1) * stride[1]);
  out.clr = std::uint32_t((maxi[2] + 1) * stride[2]);
  out.tex = std::uint32_t((maxi[3] + 1) * stride[3]);
  return out;
}

// 801458AC: GXLoadPosMtxImm(DAT_8040A38C), the normal matrix (inverse transpose, translation zero) and
// the material's texture matrices.
// With PNMTXIDX (flag 0x4000): for each byte of the geometry's index list (+0x34, up to 9, ending 0xFF),
// view x matrix[index] (+0x20) into position matrix 3 (k + 1) and, without flag 0x20000, the view's normal
// matrix (LSW1 8021F9F8) into the same normal matrix (with 0x20000: the matrix's own inverse transpose).
// (The original loads normal matrices only for lit or normal-texgen materials; aurora wants them set.)
void load_matrix(const std::uint8_t* geom, const NuGeomSkin* skin) {
  GXLoadPosMtxImm(g_mtx, GX_PNMTX0);
  Mtx inv, nrm;
  if (MTXInverse(g_mtx, inv)) MTXTranspose(inv, nrm);
  else MTXIdentity(nrm);
  nrm[0][3] = nrm[1][3] = nrm[2][3] = 0.0f;
  GXLoadNrmMtxImm(nrm, GX_PNMTX0);
  NuMtlLoadTexMtx(g_mtx, nrm);
  if (!geom || !(be32(geom + 4) & 0x4000)) return;
  const std::uint8_t* list = Rel(geom + 0x34);
  if (!list || !skin || !skin->mtx) return;
  for (int k = 0; k < 9 && list[k] != 0xFF; ++k) {
    if (list[k] >= skin->mtx_count) break;
    const std::uint32_t id = GX_PNMTX0 + std::uint32_t(3 * (k + 1));
    Mtx mv;
    MTXConcat(g_mtx, skin->mtx[list[k]], mv);
    GXLoadPosMtxImm(mv, id);
    if (be32(geom + 4) & 0x20000) {
      Mtx i2, n2;
      if (MTXInverse(skin->mtx[list[k]], i2)) MTXTranspose(i2, n2);
      else MTXIdentity(n2);
      n2[0][3] = n2[1][3] = n2[2][3] = 0.0f;
      GXLoadNrmMtxImm(n2, id);
    } else {
      GXLoadNrmMtxImm(nrm, id);
    }
  }
}

// 801429A0's copies for this frame, and the cache (LSW1 8021FBA8 sources / LSW1 8021FBC8 positions / LSW1 8021FC08
// matrices, 8 entries).
struct SkinCopy {
  NuGeomSkin out;
  std::vector<std::uint8_t> pos;
  std::vector<std::uint8_t> morphed;  // 8014761C / 80147454: the morphed source positions
  std::unique_ptr<Mtx[]> mtx;  // (an array type: no std::vector)
  std::size_t nmtx = 0;
};
std::deque<SkinCopy> g_skin_frame;
constexpr int kSkinFramesKept = 3;
std::deque<SkinCopy> g_skin_old[kSkinFramesKept];
int g_skin_old_at = 0;
struct SkinCacheEntry {
  const std::uint8_t* src = nullptr;
  const SkinCopy* copy = nullptr;
};
SkinCacheEntry g_skin_cache[8];

void put16(std::uint8_t* p, std::int16_t v) { p[0] = std::uint8_t(std::uint16_t(v) >> 8), p[1] = std::uint8_t(v); }
void putf(std::uint8_t* p, float f) {
  std::uint32_t u;
  std::memcpy(&u, &f, 4);
  p[0] = std::uint8_t(u >> 24), p[1] = std::uint8_t(u >> 16), p[2] = std::uint8_t(u >> 8), p[3] = std::uint8_t(u);
}

}  // namespace

bool NuGeomPositions(const std::uint8_t* geom, std::vector<float>& xyz) {
  auto it = g_sizes.find(geom);
  if (it == g_sizes.end()) it = g_sizes.emplace(geom, measure(geom)).first;
  const std::uint8_t* tbl = Rel(geom + 0x10);
  if (!it->second.ok || !tbl || !Rel(tbl)) return false;
  const std::uint8_t* a = Rel(tbl);
  const bool s16 = be32(geom + 4) & 0x1000;
  const std::uint32_t stride = s16 ? 6 : 12;
  for (std::uint32_t o = 0; o + stride <= it->second.pos; o += stride)
    for (int k = 0; k < 3; ++k)
      xyz.push_back(s16 ? float(std::int16_t(be16(a + o + k * 2))) / 1024.0f : bef32(a + o + k * 4));
  return true;
}

void NuGeomForget(const std::uint8_t* base, std::size_t size) {
  for (auto it = g_sizes.begin(); it != g_sizes.end();)
    it = (it->first >= base && it->first < base + size) ? g_sizes.erase(it) : std::next(it);
}

void NuDlMtxLoad(const std::uint8_t* payload) {  // 80147E60: DAT_8040A38C = payload + 4
  if (!payload) return;
  for (int r = 0; r < 3; ++r)
    for (int c = 0; c < 4; ++c) g_mtx[r][c] = bef32(payload + 4 + (r * 4 + c) * 4);
}

void NuGeomLoadMatrix(const Mtx mv) { MTXCopy(mv, g_mtx); }

void NuGeomResetState() { MTXIdentity(g_mtx); }  // 80147E30 / 8014F980

void NuGeomSkinCacheClear() {  // 80147E6C
  for (SkinCacheEntry& e : g_skin_cache) e = {};
}

void NuGeomSkinFrameEnd() {
  NuGeomSkinCacheClear();
  // PC: aurora reads GXSetArray data on its FIFO thread after the frame is submitted, so a frame's copies
  // live on for kSkinFramesKept more frames (the original's per-frame buffer is reused next frame).
  g_skin_old[g_skin_old_at] = std::move(g_skin_frame);
  g_skin_old_at = (g_skin_old_at + 1) % kSkinFramesKept;
  g_skin_frame = std::move(g_skin_old[g_skin_old_at]);
  g_skin_frame.clear();
}

const NuGeomSkin* NuGeomSkinCopy(const std::uint8_t* geom, const float (*pal)[4][4], const float* morph) {
  const std::uint32_t f = be32(geom + 4);
  const std::uint8_t* tbl = Rel(geom + 0x10);
  const std::uint8_t* src = tbl ? Rel(tbl) : nullptr;
  if (!src) return nullptr;
  // 801429A0: with morph weights and more than one position array (+0xC), a geometry copy with one array (its
  // positions = base + the targets x weights: 8014761C floats / 80147454 s16) is skinned instead. Its buffer is
  // new, so the skin cache (keyed by the source positions) never matches it.
  std::vector<std::uint8_t> morphed;
  if (morph && std::int32_t(be32(geom + 0xC)) > 1) {
    const int n = be16(geom + 8);
    const int targets = std::int32_t(be32(geom + 0xC)) - 1;
    if (f & 0x1000) {  // 80147454: s16, weight as int(w x 2047) (DAT_LSW1 80192180), (t x w) >> 11
      morphed.assign(src, src + n * 6);
      for (int k = 0; k < targets; ++k) {
        const std::uint8_t* t = Rel(tbl + (k + 1) * 4);
        if (!t) continue;
        const int w = int(NuRndrDeformerWeight(morph, k) * 2047.0f);
        for (int i = 0; i < n * 3; ++i) {
          std::uint8_t* o = morphed.data() + i * 2;
          put16(o, std::int16_t(std::int16_t(be16(o)) + std::int16_t((int(std::int16_t(be16(t + i * 2))) * w) >> 11)));
        }
      }
    } else {  // 8014761C: floats, out += target x w
      morphed.assign(src, src + n * 12);
      for (int k = 0; k < targets; ++k) {
        const std::uint8_t* t = Rel(tbl + (k + 1) * 4);
        if (!t) continue;
        const float w = NuRndrDeformerWeight(morph, k);
        for (int i = 0; i < n * 3; ++i) {
          std::uint8_t* o = morphed.data() + i * 4;
          putf(o, bef32(t + i * 4) * w + bef32(o));
        }
      }
    }
    static const bool trace = std::getenv("TOT_TRACE_MORPH") != nullptr;  // (not in the original)
    if (trace) std::fprintf(stderr, "[morph] geom verts %d targets %d w0 %.3f\n", n, targets, NuRndrDeformerWeight(morph, 0));
    src = morphed.data();
  }
  // s16 with flag 0x20000 (80146974): the positions as 80146444 (the same arithmetic, DAT_LSW1 8019216C = 2047). It also
  // skins the s8 normals into a buffer of its own (n x 3 bytes, same weights, no translation) and flushes it, but
  // then stores the SOURCE normals (+0x14) into the copy and its cache entry: the skinned normals are never used.
  // The drawer reads +0x14 from the source geometry, so the s16 path below is the whole of it.
  for (const SkinCacheEntry& e : g_skin_cache)  // the cache: the positions this object already skinned
    if (e.src == src && e.copy) {
      g_skin_frame.emplace_back();  // (shares the cached copy's positions and matrices: same frame)
      SkinCopy& c = g_skin_frame.back();
      c.out = e.copy->out;
      c.out.geom = geom;
      return &c.out;
    }
  g_skin_frame.emplace_back();
  SkinCopy& c = g_skin_frame.back();
  if (!morphed.empty()) {
    c.morphed = std::move(morphed);
    src = c.morphed.data();
  }
  const int n = be16(geom + 8);
  const bool s16 = f & 0x1000;
  const int stride = s16 ? 6 : 12;
  c.pos.assign(std::size_t(n * stride), 0);  // (cleared: FUN_801C205C)
  // Skin groups (+0x2C count, +0x30 -> 0xC-byte records {?, u16 matrix, u32 count, -> {u16 vertex, u8
  // weight, pad}}): out += (M x v) x weight.
  const std::uint8_t* groups = Rel(geom + 0x30);
  for (int g = 0, ng = be16(geom + 0x2C); groups && g < ng; ++g) {
    const std::uint8_t* rec = groups + g * 0xC;
    const std::uint32_t cnt = be32(rec + 4);
    if (!cnt) continue;
    const float(*m)[4] = pal[be16(rec + 2)];
    const std::uint8_t* e = Rel(rec + 8);
    for (std::uint32_t k = 0; k < cnt; ++k, e += 4) {
      const int v = be16(e);
      const int w = e[2];
      if (v >= n) continue;
      if (s16) {  // 80146444 / 80146974: fixed point, matrix x 2047 (DAT_LSW1 80192168), translation x 2047 x 1023
        const int x = std::int16_t(be16(src + v * 6)), y = std::int16_t(be16(src + v * 6 + 2)),
                  z = std::int16_t(be16(src + v * 6 + 4));
        for (int a = 0; a < 3; ++a) {
          const int t = (x * int(m[0][a] * 2047.0f) + y * int(m[1][a] * 2047.0f) + z * int(m[2][a] * 2047.0f) +
                         int(m[3][a] * 2047.0f) * 0x3FF) >> 11;
          std::uint8_t* o = c.pos.data() + v * 6 + a * 2;
          put16(o, std::int16_t(std::int16_t(be16(o)) + std::int16_t((t * w) >> 8)));
        }
      } else {  // 80147028: weight x 1/255 (DAT_LSW1 80192178)
        const float x = bef32(src + v * 12), y = bef32(src + v * 12 + 4), z = bef32(src + v * 12 + 8);
        const float wf = float(w) * (1.0f / 255.0f);
        for (int a = 0; a < 3; ++a) {
          std::uint8_t* o = c.pos.data() + v * 12 + a * 4;
          putf(o, (z * m[2][a] + x * m[0][a] + y * m[1][a] + m[3][a]) * wf + bef32(o));
        }
      }
    }
  }
  // Rigid vertices (+0x38 count, +0x3C -> u16 indices): copied unchanged (their PNMTXIDX matrix moves them).
  const int nr = be16(geom + 0x38);
  const std::uint8_t* rig = Rel(geom + 0x3C);
  for (int k = 0; rig && k < nr; ++k) {
    const int v = be16(rig + k * 2);
    if (v < n) std::memcpy(c.pos.data() + v * stride, src + v * stride, std::size_t(stride));
  }
  // The matrices (only with rigid vertices): (+0x40) + 1 GX 3x4 matrices = the palette transposed.
  if (nr) {
    c.nmtx = std::size_t(be16(geom + 0x40)) + 1;
    c.mtx.reset(new Mtx[c.nmtx]);
    for (std::size_t i = 0; i < c.nmtx; ++i)
      for (int r = 0; r < 3; ++r)
        for (int col = 0; col < 4; ++col) c.mtx[i][r][col] = pal[i][col][r];
  }
  c.out.geom = geom;
  c.out.pos = c.pos.data();
  c.out.pos_size = std::uint32_t(c.pos.size());
  c.out.mtx = c.nmtx ? c.mtx.get() : nullptr;
  c.out.mtx_count = int(c.nmtx);
  for (SkinCacheEntry& e : g_skin_cache)
    if (!e.src) {
      e = {src, &c};
      break;
    }
  return &c.out;
}

// ---- 8014273C: an instance's geometry copy (the plain, unskinned draw of 801230AC).
namespace {
float g_wave_time = 0.0f, g_wave_step = 0.0f;  // DAT_80407EF0 / DAT_80407EF4
const float kBlend[4] = {};                    // DAT_LSW1 803403E4: {a weight, b weight, a array, b array} (never written)
float g_waves[32][3];                          // DAT_LSW1 8021FA28: x / z unread (only +4, the height, is used)

// 80147A80(0.1, clock, mtl): the wave table. Reseeds 8011C490's sequence with 0x11 (8011C560) and draws 4 per
// entry: height = sin((clock x mtl+0xDC x (0.4 r + 0.8) + 6.284 r') x 10430.378) x 0.1 x mtl+0xE8 x mtl+0xE8 x 0.5.
// (The camera matrix x 0.5 projection 8011CB60 of each entry's {that, 0, the 0.7 one} writes x / y / z, then y is
// overwritten with the height: the x / z the projection leaves are read by nothing.)
void wave_table(const std::uint8_t* mtl) {
  const float speed = g_wave_time * bef32(mtl + 0xE4);
  const float amp = 0.1f * bef32(mtl + 0xF0);
  NuRandSeed(0x11);
  for (auto& w : g_waves) {
    float r0 = NuRand01(), r1 = NuRand01();
    const float a = speed * (r0 * 0.4f + 0.8f) + r1 * 6.284f;  // DAT_LSW1 80192198 / 9C / A0
    const float x = NuSin(std::uint32_t(int(a * 10430.378f))) * amp;  // DAT_LSW1 801921A4
    r0 = NuRand01(), r1 = NuRand01();
    const float b = speed * (r0 * 0.4f + 0.7f) + r1 * 6.284f;  // DAT_LSW1 801921A8
    w[0] = x;
    w[2] = NuSin(std::uint32_t(int(b * 10430.378f))) * amp;
    w[1] = x * bef32(mtl + 0xF0) * 0.5f;  // DAT_LSW1 80192190
  }
}
}  // namespace

void NuGeomWaveClock(float dt, bool paused) {  // 80147DFC + 80147E10 (800A0xxx, before LSW1 800B3980)
  // DAT_8040912C 0 (or DAT_80408EA8, never set): dt / (1/60) (DAT_LSW1 8019EB1C), else 0 (DAT_LSW1 8019EB10); x 0.1.
  g_wave_step = (paused ? 0.0f : dt / 0.016666668f) * 0.1f;  // DAT_LSW1 801921AC
  g_wave_time += g_wave_step;
}

const NuGeomSkin* NuGeomInstanceCopy(const std::uint8_t* geom, const std::uint8_t* mtl) {
  const std::uint32_t f = be32(geom + 4);
  const std::int32_t arrays = std::int32_t(be32(geom + 0xC));
  if (arrays < 2 && !(f & 0x8000)) return nullptr;  // the geometry itself
  const std::uint8_t* tbl = Rel(geom + 0x10);
  if (!tbl) return nullptr;
  const int n = be16(geom + 8);
  g_skin_frame.emplace_back();
  SkinCopy& c = g_skin_frame.back();
  if (arrays >= 2) {
    // 8014793C (f32): a x w[0] + b x (1 - w[1]); 801477B4 (s16): (a x int(w[0] x 2047) + b x int((1 - w[0]) x
    // 2047)) >> 11. Arrays int(w[2]) / int(w[3]), held below the count. All 0 here: array 0 (s16: x 2047 / 2048).
    const int ia = std::min(int(kBlend[2]), arrays - 1), ib = std::min(int(kBlend[3]), arrays - 1);
    const std::uint8_t* a = Rel(tbl + ia * 4);
    const std::uint8_t* b = Rel(tbl + ib * 4);
    if (!a || !b) {
      g_skin_frame.pop_back();
      return nullptr;
    }
    if (f & 0x1000) {
      c.pos.resize(std::size_t(n) * 6);
      const int wa = int(kBlend[0] * 2047.0f), wb = int((1.0f - kBlend[0]) * 2047.0f);  // DAT_LSW1 80192184 / 88
      for (int i = 0; i < n * 3; ++i)
        put16(c.pos.data() + i * 2, std::int16_t((int(std::int16_t(be16(a + i * 2))) * wa +
                                                  int(std::int16_t(be16(b + i * 2))) * wb) >> 11));
    } else {
      c.pos.resize(std::size_t(n) * 12);
      const float wb = 1.0f - kBlend[1];  // DAT_LSW1 8019218C
      for (int i = 0; i < n * 3; ++i) putf(c.pos.data() + i * 4, bef32(a + i * 4) * kBlend[0] + bef32(b + i * 4) * wb);
    }
  } else {
    // 80147C6C (water; s16 is an OSPanic "Water cannot be in this format"): y + the wave of the vertex's byte (+0x3C).
    const std::uint8_t* src = Rel(tbl);
    const std::uint8_t* idx = Rel(geom + 0x3C);
    if ((f & 0x1000) || !src || !idx || !mtl) {
      g_skin_frame.pop_back();
      return nullptr;
    }
    wave_table(mtl);
    c.pos.assign(src, src + std::size_t(n) * 12);
    for (int i = 0; i < n; ++i) {
      std::uint8_t* o = c.pos.data() + i * 12 + 4;
      putf(o, bef32(o) + g_waves[idx[i] & 0x1F][1]);  // (the byte indexes 32 entries; above 31 would read past)
    }
  }
  static const bool trace = std::getenv("TOT_TRACE_WAVES") != nullptr;  // (not in the original)
  if (trace)
    std::fprintf(stderr, "[waves] geom %p verts %d arrays %d flags 0x%X speed %.3f height %.3f wave0 %.3f clock %.2f\n",
                 static_cast<const void*>(geom), n, int(arrays), unsigned(f), mtl ? bef32(mtl + 0xE4) : 0.0f,
                 mtl ? bef32(mtl + 0xF0) : 0.0f, g_waves[0][1], g_wave_time);
  c.out.geom = geom;
  c.out.pos = c.pos.data();
  c.out.pos_size = std::uint32_t(c.pos.size());
  return &c.out;
}

bool NuGeomDraw(const std::uint8_t* geom, const NuGeomSkin* skin) {  // 80145F8C
  const NuMtl* mtl = NuMtlCurrent();
  if (mtl && (mtl->src[0x119] == 0x87 || mtl->src[0x119] == 0x85)) return true;  // special kinds 0x87 / 0x85 (TOT) draw nothing
  // Texgen kind 2 (environment map from normals) on geometry without normals: nothing drawn.
  if (mtl && mtl->texgen == 2 && !(be32(geom + 4) & 0x40140)) return true;
  auto it = g_sizes.find(geom);
  if (it == g_sizes.end()) it = g_sizes.emplace(geom, measure(geom)).first;
  if (!it->second.ok) return false;
  const ArraySizes& sz = it->second;
  const std::uint32_t f = be32(geom + 4);
  {
    const std::uint8_t* tbl = Rel(geom + 0x10);
    if ((sz.pos && (!tbl || !Rel(tbl))) || (sz.tex && !Rel(geom + 0x18)) || (sz.clr && !Rel(geom + 0x1C))) {
      stub_hit(0x8002EC3C, "indexed attribute without an array");
      return false;
    }
  }
  const Desc d = desc_of(f);

  GXClearVtxDesc();
  if (d.pnmtx) GXSetVtxDesc(GX_VA_PNMTXIDX, GX_DIRECT);
  else GXSetCurrentMtx(GX_PNMTX0);
  if (d.type[0] != GX_NONE) GXSetVtxDesc(GX_VA_POS, GXAttrType(d.type[0]));
  if (f & 0x1000) GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_S16, 10);
  else GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
  if (d.type[1] != GX_NONE) {
    GXSetVtxDesc(GX_VA_NRM, GXAttrType(d.type[1]));
    if (f & 0x40000) GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_NRM, GX_NRM_XYZ, GX_F32, 0);
    else GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_NRM, GX_NRM_XYZ, GX_S8, 6);
  }
  if (d.type[3] != GX_NONE) {
    GXSetVtxDesc(GX_VA_TEX0, GXAttrType(d.type[3]));
    if (f & 0x2000) GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_U8, 8);
    else GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_S16, (f & 0x80) ? 14 : 9);
  }
  if (d.type[2] != GX_NONE) {
    GXSetVtxDesc(GX_VA_CLR0, GXAttrType(d.type[2]));
    if (f & 0x800) GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
    else GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA6, 0);
  }
  // Arrays: positions = the first morph frame (+0x10 -> offset table -> array).
  if (skin && sz.pos)  // the skinned copy's positions (801429A0)
    GXSetArray(GX_VA_POS, skin->pos, std::min(sz.pos, skin->pos_size), (f & 0x1000) ? 6 : 12, false);
  else if (const std::uint8_t* tbl = Rel(geom + 0x10); tbl && sz.pos)
    GXSetArray(GX_VA_POS, Rel(tbl), sz.pos, (f & 0x1000) ? 6 : 12, false);
  // Indexed normals without an array of their own read the default table (LSW1 801B1980).
  if (sz.nrm) {
    const std::uint8_t* n = Rel(geom + 0x14);
    if (n) GXSetArray(GX_VA_NRM, n, sz.nrm, 3, false);
    else GXSetArray(GX_VA_NRM, kDefaultNormals, std::min<std::uint32_t>(sz.nrm, sizeof kDefaultNormals), 3, false);
  }
  if (sz.tex) GXSetArray(GX_VA_TEX0, Rel(geom + 0x18), sz.tex, (f & 0x2000) ? 2 : 4, false);
  if (sz.clr) GXSetArray(GX_VA_CLR0, Rel(geom + 0x1C), sz.clr, 3, false);
  if (d.pnmtx && !skin) stub_hit(0x8002E53C, "PNMTXIDX geometry outside a skinned copy");
  load_matrix(geom, skin);
  // 80149AE8: the lights (a lit material's colour channel); 80149C78: the fog (TOT).
  if (mtl && mtl->chan) NuLightApply(mtl->chan->lit != 0, GXColorSrc(mtl->chan->mat_src));
  NuFogApply(mtl && mtl->src && mtl->src[0xB8] == 2);
  // 8014B8E0 / 8014B954 (TOT): geometry flag 0x80000 brings its own material colour, the second word of +0x10's
  // table; other geometry puts the material's back.
  GXColor base = mtl ? mtl->color : GXColor{0xFF, 0xFF, 0xFF, 0xFF};
  if (f & 0x80000) {
    const std::uint8_t* tbl = Rel(geom + 0x10);
    const std::uint32_t c = tbl ? be32(tbl + 4) : 0xFFFFFFFFu;
    NuMtlGeomColour(c);
    base = GXColor{std::uint8_t(c >> 24), std::uint8_t(c >> 16), std::uint8_t(c >> 8), std::uint8_t(c)};
  } else {
    NuMtlGeomColourOff();
  }
  // Platform difference: a channel that takes the vertex colour of geometry without colours reads white
  // on the console (the levels' walls rely on it: unlit, vertex colour and alpha, no colours); aurora
  // reads 0. Emulated per draw with the register source and white for that part.
  bool vtx_rgb = false, vtx_a = false;
  const bool lit = mtl && mtl->chan && mtl->chan->lit;
  if (mtl && mtl->chan && d.type[2] == GX_NONE) {
    vtx_rgb = mtl->chan->mat_src == GX_SRC_VTX;
    vtx_a = mtl->chan->alpha_src == GX_SRC_VTX;
    if (vtx_rgb || vtx_a) {
      const GXColor c = base;
      GXSetChanMatColor(GX_COLOR0A0, GXColor{vtx_rgb ? std::uint8_t(255) : c.r, vtx_rgb ? std::uint8_t(255) : c.g,
                                             vtx_rgb ? std::uint8_t(255) : c.b, vtx_a ? std::uint8_t(255) : c.a});
      if (vtx_rgb && lit) NuLightChanSource(GX_SRC_REG);
      else if (vtx_rgb) GXSetChanCtrl(GX_COLOR0, GX_FALSE, GX_SRC_REG, GX_SRC_REG, GX_LIGHT_NULL, GX_DF_NONE, GX_AF_NONE);
      if (vtx_a) GXSetChanCtrl(GX_ALPHA0, GX_FALSE, GX_SRC_REG, GX_SRC_REG, GX_LIGHT_NULL, GX_DF_NONE, GX_AF_NONE);
    }
  }
  const std::uint8_t* dl = Rel(geom + 0x24);
  const std::uint32_t n = be32(geom + 0x28);
  if (mtl && (mtl->flags & 0x10)) {
    // TOT's two passes (alpha-tested, z-updating; DAT_80401EDC = 0): drawn as bound, then again with the
    // complementary alpha test (+0x4C) and no z writes, so the cut-out parts blend over without hiding what
    // is behind. (LSW1 drew depth only, then colour without the test.)
    GXCallDisplayList(dl, n);
    GXSetAlphaCompare(GXCompare(mtl->alpha_func2), mtl->alpha_ref, GX_AOP_AND, GX_ALWAYS, 0);
    GXSetZMode(mtl->z_enable, GXCompare(mtl->z_func), GX_FALSE);
    GXCallDisplayList(dl, n);
    GXSetZMode(mtl->z_enable, GXCompare(mtl->z_func), mtl->z_update);
    GXSetAlphaCompare(GXCompare(mtl->alpha_func), mtl->alpha_ref, GX_AOP_AND, GX_ALWAYS, 0);
  } else {
    GXCallDisplayList(dl, n);
  }
  if (vtx_rgb || vtx_a) {  // (back to the material's channel)
    GXSetChanMatColor(GX_COLOR0A0, base);
    if (vtx_rgb && lit) NuLightChanSource(GX_SRC_VTX);
    else if (vtx_rgb) GXSetChanCtrl(GX_COLOR0, GX_FALSE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHT_NULL, GX_DF_NONE, GX_AF_NONE);
    if (vtx_a) GXSetChanCtrl(GX_ALPHA0, GX_FALSE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHT_NULL, GX_DF_NONE, GX_AF_NONE);
  }
  return true;
}

}  // namespace tot
