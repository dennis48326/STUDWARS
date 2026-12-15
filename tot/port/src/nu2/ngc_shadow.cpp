// nu2api.legogc nu3d/ngc/nurndr.c: the blob shadows (port). See ngc_shadow.hpp.
#include "nu2/ngc_shadow.hpp"

#include "tot/port.hpp"
#include "nu2/ngc_geom.hpp"
#include "nu2/ngc_mtl.hpp"
#include "nu2/ngc_tex.hpp"
#include "nu2/nudlist.hpp"
#include "nu2/nufile.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <dolphin/gx.h>
#include <dolphin/mtx.h>
#include "nu2/numath.hpp"
#include "platform/pc_frame.hpp"
#include <cstring>
#include <memory>
#include <vector>

namespace tot {

namespace {

struct Shadow {        // 0x18 bytes (LSW1 8033EAD8)
  float pos[3];        // +0x00
  float r;             // +0x0C
  std::int16_t alpha;  // +0x10
};
constexpr int kMax = 0x80;
Shadow g_queue[kMax];
int g_count = 0;  // DAT_8040AD6C

std::uint8_t g_src[0x11C] = {};  // the material's description (8013BBB8's layout, big-endian)
NuMtl g_mtl;
bool g_made = false;
std::vector<std::uint8_t> g_tex_file;

// The per-frame display-list buffer (DAT_8040ACF0) of the original; the port keeps each frame's geometry for 4
// frames, then forgets and frees it (not in the original: its buffer is recycled by the frame).
struct GeomBuf {
  std::unique_ptr<std::uint8_t[]> mem;
  const std::uint8_t* base = nullptr;
  std::size_t size = 0;
};
std::vector<GeomBuf> g_ring[4];
int g_ring_cur = 0;
long g_drawn = 0, g_frames = 0;  // (TOT_TRACE_SHADOWS: not in the original)

void put_be32(std::uint8_t* p, std::uint32_t v) {
  p[0] = std::uint8_t(v >> 24), p[1] = std::uint8_t(v >> 16), p[2] = std::uint8_t(v >> 8), p[3] = std::uint8_t(v);
}
void put_be16(std::uint8_t* p, std::uint16_t v) { p[0] = std::uint8_t(v >> 8), p[1] = std::uint8_t(v); }
void put_bef(std::uint8_t* p, float f) {
  std::uint32_t u;
  std::memcpy(&u, &f, 4);
  put_be32(p, u);
}

// 8013BFA4 ("stuff\gradient" -> ".ctx"): NuFileSize / NuFileLoadBuffer into a 32-aligned buffer, then
// NuTexCreate (8013C1A8).
int load_texture(const char* ctx) {
  const int size = NuFileSize(ctx);
  if (size <= 0x40) return 0;
  g_tex_file.assign(std::size_t(size) + 32, 0);
  std::uint8_t* at = g_tex_file.data() + ((32 - (reinterpret_cast<std::uintptr_t>(g_tex_file.data()) & 31)) & 31);
  if (NuFileLoadBuffer(ctx, at, size) != size) return 0;
  return NuTexCreate(at);
}

bool trace() {
  static const bool t = std::getenv("TOT_TRACE_SHADOWS") != nullptr;  // (not in the original)
  return t;
}

}  // namespace

unsigned NuViewClipCode(const float* points, int n) {  // 8012EC98(points, n, 0)
  const NuDlCamera& cam = NuDlCurrentCamera();
  const float(&M)[4][4] = cam.nu_view;  // DAT_LSW1 801B1638 (copied to the stack)
  unsigned all = 0xFFFFFFFFu;
  for (int i = 0; i < n; ++i, points += 3) {
    // 8011F588: the point x the matrix (row vectors).
    const float x = points[0] * M[0][0] + points[1] * M[1][0] + points[2] * M[2][0] + M[3][0];
    const float y = points[0] * M[0][1] + points[1] * M[1][1] + points[2] * M[2][1] + M[3][1];
    const float z = points[0] * M[0][2] + points[1] * M[1][2] + points[2] * M[2][2] + M[3][2];
    unsigned c = 0;
    if (z < cam.near_z) c = 0x20;   // DAT_LSW1 803132B0
    if (cam.far_z < z) c |= 0x10;   // DAT_LSW1 803132B4
    if (x < -z * cam.tan_x) c |= 1;  // DAT_8040AD40
    if (z * cam.tan_x < x) c |= 2;
    if (y < -z * cam.tan_y) c |= 8;  // DAT_8040AD3C
    if (z * cam.tan_y < y) c |= 4;
    all &= c;
  }
  return all;
}

void NuShadowAdd(float r, float p[3], int alpha) {  // 8013EC98
  if (NuViewClipCode(p, 1) != 0 || g_count >= kMax) return;  // (count > 0x7F)
  p[1] += 0.01f;  // DAT_LSW1 80191614 (stored back into the caller's point)
  Shadow& s = g_queue[g_count++];
  s.pos[0] = p[0], s.pos[1] = p[1], s.pos[2] = p[2];
  s.r = r;
  s.alpha = std::int16_t(alpha);  // (sth)
}

void NuShadowsDraw(NuMtl* m) {  // 8013C638
  // (Not in the original: last frames' geometry forgotten and freed.)
  g_ring_cur = (g_ring_cur + 1) & 3;
  for (GeomBuf& g : g_ring[g_ring_cur]) NuGeomForget(g.base, g.size);
  g_ring[g_ring_cur].clear();
  if (g_count == 0) return;
  static const bool off = std::getenv("TOT_NO_SHADOWS") != nullptr;  // (not in the original)
  if (off) {
    g_count = 0;
    return;
  }
  if (!m) {
    // DAT_80407D50 (the null material's default): not ported.
    stub_hit(0x800253A0, "shadows without a material (DAT_80407D50)");
    g_count = 0;
    return;
  }
  // The list: {0, GX_QUADS 0x80, count x 4}, then per shadow 4 vertices of 0x14 bytes: position (f32 x 3),
  // colour (0, 0, 0, alpha byte), U, V (s16, frac 14), zero padding to 32.
  const std::size_t verts = std::size_t(g_count) * 0x50;
  const std::size_t dl = (4 + verts + 31) & ~std::size_t(31);
  GeomBuf g;
  g.mem = std::make_unique<std::uint8_t[]>(dl + 0x50 + 32);  // (zeroed)
  std::uint8_t* base = g.mem.get() + ((32 - (reinterpret_cast<std::uintptr_t>(g.mem.get()) & 31)) & 31);
  base[0] = 0, base[1] = 0x80;
  put_be16(base + 2, std::uint16_t(g_count << 2));
  std::uint8_t* v = base + 4;
  for (int i = 0; i < g_count; ++i) {
    const Shadow& s = g_queue[i];
    const std::uint8_t a = std::uint8_t(s.alpha);  // (the short's low byte)
    const float x = s.pos[0], y = s.pos[1], z = s.pos[2], r = s.r;
    const float px[4] = {x - r, x + r, x + r, x - r};
    const float pz[4] = {z - r, z - r, z + r, z + r};
    const std::uint16_t us[4] = {0, 0x3FFF, 0x3FFF, 0}, vs[4] = {0, 0, 0x3FFF, 0x3FFF};
    for (int k = 0; k < 4; ++k, v += 0x14) {
      put_bef(v, px[k]), put_bef(v + 4, y), put_bef(v + 8, pz[k]);
      v[12] = 0, v[13] = 0, v[14] = 0, v[15] = a;
      put_be16(v + 16, us[k]), put_be16(v + 18, vs[k]);
    }
  }
  if (trace() && (++g_frames % 60) == 1)
    std::fprintf(stderr, "[shadows] frame: %d shadows (first at %.3f %.3f %.3f r %.3f alpha %d)\n", g_count,
                 g_queue[0].pos[0], g_queue[0].pos[1], g_queue[0].pos[2], g_queue[0].r, g_queue[0].alpha & 0xFF);
  g_drawn += g_count;
  // The 0x50-byte geometry record: +0 1, +4 0xE80 (direct f32 positions, RGBA8 colours, s16 frac-14 UVs),
  // +0x24 the list (self-relative here), +0x28 its size; the rest 0.
  std::uint8_t* rec = base + dl;
  rec[0] = 1;
  put_be32(rec + 4, 0xE80u);
  put_be32(rec + 0x24, std::uint32_t(std::int32_t(base - (rec + 0x24))));
  put_be32(rec + 0x28, std::uint32_t(dl));
  g.base = base, g.size = dl + 0x50;
  g_ring[g_ring_cur].push_back(std::move(g));
  // 801431F4(.., DAT_LSW1 801B0F08, mtl, 0) and the material's dynamic list (+0xCC): the global render state's
  // commands (80143F1C with DAT_LSW1 803127F0), TRANSFORM_REF, GEOMCALL; the fake scene's flag 0x40000000.
  NuDlDrawDynamic(*m, rec);
  g_count = 0;
}

void NuShadowBootLoad() {  // 800358D4's part
  if (g_made) return;
  g_made = true;
  // 8013BE0C -> 8013BBB8(.., DAT_80407D20 = 0, 1): the defaults (+0xB9 1, +0xC2 1, +0xC7 1, +0xBF 2, +0xF0 1,
  // +0xA7 the layer) and the dynamic registration (80124430).
  std::uint8_t* s = g_src;
  std::memset(s, 0, sizeof g_src);
  s[0xB9] = 1, s[0xC2] = 1, s[0xC7] = 1, s[0xBF] = 2;
  s[0xA7] = 0;
  s[0xBD] = 2;
  put_bef(s + 0xD0, 1.0f), put_bef(s + 0xD4, 1.0f), put_bef(s + 0xD8, 1.0f);  // DAT_LSW1 801A4D10
  s[0xBE] = 1;
  s[0xB8] = 1;
  put_bef(s + 0xF0, 0.999f);  // DAT_LSW1 801A4D14
  s[0xC5] = 1;
  s[0xC2] = 1;
  put_be16(s + 0xF8, 0xFF);
  const int tid = load_texture("stuff\\gradient.ctx");  // 8013BFA4("stuff\gradient", ..)
  if (!tid) std::fprintf(stderr, "[shadows] stuff\\gradient.ctx not loaded: shadows untextured\n");
  put_be32(s + 0xF4, std::uint32_t(tid));
  g_mtl = NuMtl{};
  g_mtl.src = g_src;
  g_mtl.tid = tid > 0 ? tid : 0;
  NuMtlCompile(g_mtl);  // 8013BEC8
  NuDlRegisterDynamicMaterial(g_mtl, int(std::int16_t(be16(s + 0xF8))) + 0x20000 * s[0xA7]);
  if (trace()) std::fprintf(stderr, "[shadows] material made: texture %d\n", tid);
}

NuMtl* NuShadowMaterial() { return g_made ? &g_mtl : nullptr; }

namespace {
NuJointShadowParams g_joint_shadow;
}

void NuJointShadowSet(float w, float h, const float v[3], unsigned colour) {  // 8013EC50
  g_joint_shadow.v[0] = v[0];  // LSW1 8033EACC
  g_joint_shadow.v[1] = v[1];  // LSW1 8033EAD0
  g_joint_shadow.v[2] = v[2];  // LSW1 8033EAD4
  g_joint_shadow.colour = (colour & 0x7F000000u) * 2 + (colour >> 1 & 0x7F7F7Fu);  // DAT_8040AD68
  g_joint_shadow.w = w;  // DAT_80407CD0
  g_joint_shadow.h = h;  // DAT_80407CD4
}

const NuJointShadowParams& NuJointShadow() { return g_joint_shadow; }

// ---- The joint shadows (shadow volumes counted in the frame buffer's alpha) ----
namespace {
struct JointRec {        // LSW1 803378CC, 0x68 bytes each
  float m[4][4];          // +0x00: the joint's matrix x the world (8011F34C)
  const std::uint8_t* b;  // +0x40: ellipses, 0x30 bytes each (the model record's word 0; count byte +0xC)
  const std::uint8_t* a;  // +0x44: boxes / capsules, 0x40 bytes each (word 1; count byte +0xD)
  const std::uint8_t* hf; // +0x48: a hull's faces (word 2's first word; word 2 only when byte +0xE)
  const std::uint8_t* hv; //        and its points (word 2's second word)
  float v[3];             // +0x4C: LSW1 8033EACC..D4
  int col;                // +0x58: DAT_8040AD68 >> 24
  float w, h;             // +0x5C / +0x60: DAT_80407CD0 / CD4
  std::uint8_t na, nb, nh, id;  // +0x64..+0x67: bytes +0xC / +0xD / +0xE of the model record, DAT_80407CDC
};
JointRec g_recs[0x118];
int g_nrec = 0;              // DAT_80407CE0
std::uint8_t g_rec_id = 0;   // DAT_80407CDC (never reset)
std::vector<float> g_qv;     // LSW1 803145E0: quads of four points (x, y, z); DAT_80407CE4 = g_qv.size() / 3
float g_jring[8][3];          // LSW1 80337860
bool g_ran = false;          // (not in the original: the run's place in the port, see NuJointShadowsRun)
const bool g_js_trace = std::getenv("TOT_TRACE_JOINT_SHADOWS") != nullptr;  // (not in the original)

float nusqrt(float x) {  // 8011F4AC
  if (x > 0.0f) return std::sqrt(x);
  return x == 0.0f ? 0.0f : std::sqrt(x);  // (FUN_801C1BFC below 0)
}
float nudiv(float a, float b) { return (b != 0.0f && a != 0.0f) ? a / b : 0.0f; }  // 8011F560
void xf(float o[3], const float m[4][4], float x, float y, float z) {  // 8011F124 with w = 1
  const float r[3] = {x * m[0][0] + y * m[1][0] + z * m[2][0] + m[3][0], x * m[0][1] + y * m[1][1] + z * m[2][1] + m[3][1],
                      x * m[0][2] + y * m[1][2] + z * m[2][2] + m[3][2]};
  o[0] = r[0], o[1] = r[1], o[2] = r[2];
}
void push(const float p[3]) { g_qv.insert(g_qv.end(), p, p + 3); }
void quad(const float p[3], const float q[3], const float L[3], float k) {  // p, p + kL, q + kL, q
  const float p2[3] = {p[0] + L[0] * k, p[1] + L[1] * k, p[2] + L[2] * k};
  const float q2[3] = {q[0] + L[0] * k, q[1] + L[1] * k, q[2] + L[2] * k};
  push(p), push(p2), push(q2), push(q);
}

// 80136F2C: L turned into (0, 0, |L|) pitched and yawed toward it (pitch at least 0x2000), and the ring of eight
// directions (cos, -sin, 0) at steps of 0x2000 turned the same way.
void ring_build(float L[3]) {
  const int yaw = int(NuAtan2D(L[0], L[2]));
  float pf = float(int(NuAtan2D(-L[1], nusqrt(L[0] * L[0] + L[2] * L[2]))));
  if (pf < 8192.0f) pf = 8192.0f;  // DAT_LSW1 80190D68
  const int pitch = int(pf);
  const float len = nusqrt(L[2] * L[2] + L[0] * L[0] + L[1] * L[1]);
  auto turn = [&](float* v) {
    const float sp = NuSin(std::uint32_t(pitch)), cp = NuCos(std::uint32_t(pitch));
    const float sy = NuSin(std::uint32_t(yaw)), cy = NuCos(std::uint32_t(yaw));
    const float x = v[0], t = v[1] * sp + v[2] * cp;
    v[0] = t * sy + x * cy;
    v[1] = v[1] * cp - v[2] * sp;
    v[2] = t * cy - x * sy;
  };
  L[0] = 0.0f, L[1] = 0.0f, L[2] = len;
  turn(L);
  for (int k = 0; k < 8; ++k) {
    g_jring[k][0] = NuCos(std::uint32_t(k * 0x2000));
    g_jring[k][1] = -NuSin(std::uint32_t(k * 0x2000));
    g_jring[k][2] = 0.0f;
    turn(g_jring[k]);
  }
}

// 801357B0: a box (4 quads) or, with bit 0 of the first word, a capsule (10 quads): origin o (+0), axes a (+0xC),
// b (+0x18), c (+0x28) through the matrix; n = a x L normalised, half-width s = |(n.b, n.c)|; edges extruded by 5 L.
void vol_capsule(const std::uint8_t* e, const float m[4][4], const float L[3]) {
  float f[16];
  for (int i = 0; i < 16; ++i) f[i] = bef32(e + i * 4);
  float O[3], A[3], B[3], C[3], t[3];
  xf(O, m, f[0], f[1], f[2]);
  xf(t, m, f[3] + f[0], f[4] + f[1], f[5] + f[2]);
  for (int k = 0; k < 3; ++k) A[k] = t[k] - O[k];
  xf(t, m, f[6] + f[0], f[7] + f[1], f[8] + f[2]);
  for (int k = 0; k < 3; ++k) B[k] = t[k] - O[k];
  xf(t, m, f[10] + f[0], f[11] + f[1], f[12] + f[2]);
  for (int k = 0; k < 3; ++k) C[k] = t[k] - O[k];
  float n[3] = {A[1] * L[2] - A[2] * L[1], A[2] * L[0] - A[0] * L[2], A[0] * L[1] - A[1] * L[0]};  // 8011F640
  float d = n[2] * n[2] + n[0] * n[0] + n[1] * n[1];
  if (0.0f < d) d = nudiv(1.0f, nusqrt(d));
  for (float& x : n) x *= d;
  float ia = 0.0f;  // 1 / |a| (computed and dropped by the box)
  const float da = A[2] * A[2] + A[0] * A[0] + A[1] * A[1];
  if (0.0f < da) ia = nudiv(1.0f, nusqrt(da));
  const float nc = n[2] * C[2] + n[0] * C[0] + n[1] * C[1], nb = n[2] * B[2] + n[0] * B[0] + n[1] * B[1];
  const float s = nusqrt(nb * nb + nc * nc);
  float P[3], Q[3];
  auto out = [&](float k) {
    for (int j = 0; j < 3; ++j) P[j] += O[j], Q[j] += O[j];
    quad(P, Q, L, k);
  };
  if (!(be32(e) & 1)) {
    const float ns[3] = {n[0] * s, n[1] * s, n[2] * s};
    for (int i = 0; i < 4; ++i) {
      for (int j = 0; j < 3; ++j) {
        if (i == 0) P[j] = A[j] + ns[j], Q[j] = -A[j] + ns[j];
        else if (i == 1) P[j] = -A[j] + ns[j], Q[j] = -A[j] - ns[j];
        else if (i == 2) P[j] = -A[j] - ns[j], Q[j] = A[j] - ns[j];
        else P[j] = A[j] - ns[j], Q[j] = A[j] + ns[j];
      }
      out(5.0f);  // DAT_LSW1 80190D4C
    }
    return;
  }
  const float s1 = NuSin(0x2000), c1 = NuCos(0x2000), s3 = NuSin(0x6000), c3 = NuCos(0x6000);
  for (int i = 0; i < 10; ++i) {
    for (int j = 0; j < 3; ++j) {
      const float a = A[j], ns = n[j] * s, au = a * ia * s;
      const float r1 = ns * c1 + -a - au * s1, r3 = ns * c3 + -a - au * s3;    // around the -a end
      const float l1 = au * s1 + (a - ns * c1), l3 = au * s3 + (a - ns * c3);  // around the +a end
      const float tipm = -a - a * s;  // (the original's: a x s, not the unit axis au)
      switch (i) {
        case 0: P[j] = a + ns, Q[j] = -a + ns; break;
        case 1: P[j] = -a + ns, Q[j] = r1; break;
        case 2: P[j] = r1, Q[j] = tipm; break;
        case 3: P[j] = tipm, Q[j] = r3; break;
        case 4: P[j] = r3, Q[j] = -a - ns; break;
        case 5: P[j] = -a - ns, Q[j] = a - ns; break;
        case 6: P[j] = a - ns, Q[j] = l1; break;
        case 7: P[j] = l1, Q[j] = a * s + a; break;
        case 8: P[j] = a * s + a, Q[j] = l3; break;
        default: P[j] = l3, Q[j] = a + ns; break;
      }
    }
    out(5.0f);
  }
}

// 801366D0: an ellipse (8 quads): origin (+0), axes (+0xC, +0x18, +0x24) through the matrix; each ring direction
// projected on the three unit axes, scaled by their lengths; consecutive ring points extruded by L.
void vol_ellipse(const std::uint8_t* e, const float m[4][4], const float L[3]) {
  float f[12];
  for (int i = 0; i < 12; ++i) f[i] = bef32(e + i * 4);
  float O[3], E1[3], E2[3], E3[3], t[3];
  xf(O, m, f[0], f[1], f[2]);
  xf(t, m, f[6] + f[0], f[7] + f[1], f[8] + f[2]);
  for (int k = 0; k < 3; ++k) E1[k] = t[k] - O[k];
  xf(t, m, f[3] + f[0], f[4] + f[1], f[5] + f[2]);
  for (int k = 0; k < 3; ++k) E2[k] = t[k] - O[k];
  xf(t, m, f[9] + f[0], f[10] + f[1], f[11] + f[2]);
  for (int k = 0; k < 3; ++k) E3[k] = t[k] - O[k];
  const float i1 = 1.0f / nusqrt(E1[2] * E1[2] + E1[0] * E1[0] + E1[1] * E1[1]);
  const float i2 = 1.0f / nusqrt(E2[2] * E2[2] + E2[0] * E2[0] + E2[1] * E2[1]);
  const float i3 = 1.0f / nusqrt(E3[2] * E3[2] + E3[0] * E3[0] + E3[1] * E3[1]);
  auto at = [&](const float* r, float* p) {
    const float k2 = (r[2] * E2[2] + r[0] * E2[0] + r[1] * E2[1]) * i2;
    const float k1 = (r[2] * E1[2] + r[0] * E1[0] + r[1] * E1[1]) * i1;
    const float k3 = (r[2] * E3[2] + r[0] * E3[0] + r[1] * E3[1]) * i3;
    for (int j = 0; j < 3; ++j) p[j] = k3 * E3[j] + k1 * E1[j] + k2 * E2[j] + O[j];
  };
  for (int k = 0; k < 8; ++k) {
    float p[3], q[3];
    at(g_jring[k], p);
    at(g_jring[(k + 1) & 7], q);
    quad(p, q, L, 1.0f);
  }
}

// 80136BCC: a hull: faces {normal, point count} (16 bytes) over points (16 bytes); the face count is the first
// point's fourth word. Faces whose turned normal . L <= 0: each edge (the last back to the face's first point)
// extruded by L.
void vol_hull(const float m[4][4], const std::uint8_t* faces, const std::uint8_t* pts, const float L[3]) {
  if (!faces || !pts) return;
  int nf = int(be32(pts + 0xC));
  const std::uint8_t* fp = faces;
  const std::uint8_t* first = pts;
  while (0 < nf) {
    --nf;
    const float nx = bef32(fp), ny = bef32(fp + 4), nz = bef32(fp + 8);  // 8011F694: turned only
    const float tn[3] = {nx * m[0][0] + ny * m[1][0] + nz * m[2][0], nx * m[0][1] + ny * m[1][1] + nz * m[2][1],
                         nx * m[0][2] + ny * m[1][2] + nz * m[2][2]};
    const int cnt = int(be32(fp + 0xC));
    if (tn[2] * L[2] + tn[0] * L[0] + tn[1] * L[1] <= 0.0f) {  // DAT_LSW1 80190D58
      const std::uint8_t* p = first;
      for (int c = cnt; 0 < c; --c, p += 0x10) {
        const std::uint8_t* q = c == 1 ? first : p + 0x10;
        float a[3], b[3];
        xf(a, m, bef32(p), bef32(p + 4), bef32(p + 8));
        xf(b, m, bef32(q), bef32(q + 4), bef32(q + 8));
        quad(a, b, L, 1.0f);
      }
    }
    first += cnt * 0x10;
    fp += 0x10;
  }
}

// 80137180(0x80, 0): per record (a new id each), unless colour bit 0x80: within h of the camera, the light
// vector: v (x below 65536: 80136F2C, then x 4) else (0, -1, 0) (80136F2C, then y = -4); then its boxes /
// capsules, ellipses and hull (the hull nh times over).
void build(std::uint32_t mask, std::uint32_t want) {
  const NuDlCamera& cam = NuDlCurrentCamera();
  bool on = false;
  int last = -1;
  float L[3] = {0.0f, 0.0f, 0.0f};
  for (int i = 0; i < g_nrec; ++i) {
    const JointRec& r = g_recs[i];
    if (r.id != last) {
      last = r.id;
      on = false;
      if ((std::uint32_t(r.col) & mask) == want) {
        const float dx = r.m[3][0] - cam.eye[0], dy = r.m[3][1] - cam.eye[1], dz = r.m[3][2] - cam.eye[2];
        const float d2 = dz * dz + dx * dx + dy * dy;
        if (d2 < r.h * r.h) {
          on = true;
          if (r.v[0] < 65536.0f) {  // DAT_LSW1 80190D78
            L[0] = r.v[0], L[1] = r.v[1], L[2] = r.v[2];
            ring_build(L);
            for (float& x : L) x *= 4.0f;  // DAT_LSW1 80190D88
          } else {
            L[0] = 0.0f, L[1] = -1.0f, L[2] = 0.0f;
            ring_build(L);
            L[1] = -4.0f;  // DAT_LSW1 80190D84
          }
          // (w x w below d2: 8011F4AC(d2), its result unused.)
        }
      }
    }
    if (!on) continue;
    if (r.a)
      for (int k = 0; k < r.nb; ++k) vol_capsule(r.a + k * 0x40, r.m, L);
    if (r.b)
      for (int k = 0; k < r.na; ++k) vol_ellipse(r.b + k * 0x30, r.m, L);
    if (r.hf)
      for (int k = 0; k < r.nh; ++k) vol_hull(r.m, r.hf, r.hv, L);
  }
}

// LSW1 8002DE44's clip: each quad's points into view space (LSW1 80340404); a quad reaching behind -(near + 0.05) has its
// extruded edge pulled to that plane (one t from the nearer side), then both extruded points are moved along
// their edges onto the plane P11 y = z (DAT_80407FA8 +0xC: the bottom of the view).
void clip_quads() {
  const NuDlCamera& cam = NuDlCurrentCamera();
  const float nz = -(cam.near_z + 0.05f);  // DAT_LSW1 801920A4
  const float p11 = NuMtlProjectionY();
  for (std::size_t q = 0; q + 12 <= g_qv.size(); q += 12) {
    float* p = &g_qv[q];
    for (int k = 0; k < 4; ++k) {
      const float x = p[k * 3], y = p[k * 3 + 1], z = p[k * 3 + 2];
      for (int r = 0; r < 3; ++r) p[k * 3 + r] = cam.view[r][0] * x + cam.view[r][1] * y + cam.view[r][2] * z + cam.view[r][3];
    }
    if (nz < p[5] || nz < p[8]) {
      float base, den;
      if (p[5] <= p[8]) base = p[11], den = p[8] - p[11];
      else base = p[2], den = p[5] - p[2];
      const float t = -(base - nz) / den;
      for (int j = 0; j < 3; ++j) p[3 + j] = (p[3 + j] - p[j]) * t + p[j];
      for (int j = 0; j < 3; ++j) p[6 + j] = (p[6 + j] - p[9 + j]) * t + p[9 + j];
    }
    const float ky = p11 + 0.0f;
    float d = (p[3] - p[0]) * 0.0f + ky * (p[4] - p[1]) + -(p[5] - p[2]);
    if (d != 0.0f) {
      const float t = -(ky * p[1] + p[0] * 0.0f + 0.0f + -p[2]) / d;
      for (int j = 0; j < 3; ++j) p[3 + j] = t * (p[3 + j] - p[j]) + p[j];
    }
    d = -1.0f * (p[8] - p[11]) + 0.0f * (p[6] - p[9]) + ky * (p[7] - p[10]);
    if (d != 0.0f) {
      const float t = -(-1.0f * p[11] + ky * p[10] + 0.0f * p[9] + 0.0f) / d;
      for (int j = 0; j < 3; ++j) p[6 + j] = t * (p[6 + j] - p[9 + j]) + p[9 + j];
    }
  }
}

void fullscreen_quad() {
  GXBegin(GX_QUADS, GX_VTXFMT7, 4);
  GXPosition3f32(0.0f, 0.0f, 0.0f);
  GXPosition3f32(640.0f, 0.0f, 0.0f);
  GXPosition3f32(640.0f, 481.0f, 0.0f);
  GXPosition3f32(0.0f, 481.0f, 0.0f);
  GXEnd();
}
void mat_colour(std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) {
  GXSetChanMatColor(GX_COLOR0A0, GXColor{r, g, b, a});
}

// LSW1 8002DE44's drawing. The original counts in the frame buffer's 6-bit alpha (GX_PF_RGBA6_Z24, set by the video
// init 8014CD88): the clear 8014E1E4 leaves alpha 15 (0x3F >> 2) and turns alpha writes off for the scene; front
// faces add 1 (colour 4, blend ONE / ONE, cull back), back faces subtract 1 (GX_BM_SUBTRACT, cull front), z test
// LEQUAL without writes; then a full-screen quad ANDs alpha with 0x40 (GX logic op; 6-bit 16: covered by 1..16
// volumes) and a second multiplies the colour by 1 - alpha (ZERO / INVDSTALPHA; 6-bit 16 = 0x41 / 255).
// PORT: aurora has no GX logic AND, and its frame buffer is RGBA8 (the port runs GX_PF_RGB8_Z24, no alpha): the
// pass turns RGBA6_Z24 on for itself, sets alpha 0 (STAND-IN for the clear's 15), counts the same 4 / 255 steps,
// then STAND-IN for the AND: six doublings (DSTALPHA / ONE; any count of 1 or more saturates) and x 0x41 / 255.
// It differs only for 17 or more overlapping volumes (the original's AND drops those). Back to RGB8 after.
void draw_quads() {
  const int npts = int(g_qv.size() / 3);
  Mtx id;
  MTXIdentity(id);
  GXSetPixelFmt(GX_PF_RGBA6_Z24, GX_ZC_LINEAR);
  GXClearVtxDesc();
  GXSetVtxDesc(GX_VA_POS, GX_DIRECT);
  GXSetVtxAttrFmt(GX_VTXFMT7, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
  GXSetNumChans(1);
  GXSetChanCtrl(GX_COLOR0A0, GX_FALSE, GX_SRC_REG, GX_SRC_REG, 0, GX_DF_NONE, GX_AF_NONE);
  GXSetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0);
  GXSetTevOp(GX_TEVSTAGE0, GX_PASSCLR);
  GXSetNumTevStages(1);
  GXSetNumTexGens(0);
  // (Port: stage 0 can be left indirect by an earlier material's warp (ngc_mtl DAT_8040A3B4); on the console that
  // has no effect on a stage that samples nothing, but aurora then wants a texgen for its texcoord.)
  GXSetNumIndStages(0);
  GXSetTevDirect(GX_TEVSTAGE0);
  GXSetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
  GXSetZCompLoc(GX_TRUE);
  GXSetColorUpdate(GX_FALSE);
  GXSetAlphaUpdate(GX_TRUE);
  // (Port: alpha 0 everywhere first.)
  Mtx44 ortho;
  MTXOrtho(ortho, 0.0f, 481.0f, 0.0f, 640.0f, -1.0f, 1.0f);
  GXSetProjection(ortho, GX_ORTHOGRAPHIC);
  GXLoadPosMtxImm(id, GX_PNMTX0);
  GXSetCurrentMtx(GX_PNMTX0);
  GXSetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
  GXSetCullMode(GX_CULL_NONE);
  GXSetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_COPY);
  mat_colour(0, 0, 0, 0);
  fullscreen_quad();
  // The volumes (view space, the camera's projection).
  GXSetProjection(NuMtlProjection(), GX_PERSPECTIVE);
  GXLoadPosMtxImm(id, GX_PNMTX0);  // LSW1 80340464
  GXSetZMode(GX_TRUE, GX_LEQUAL, GX_FALSE);
  mat_colour(4, 4, 4, 4);
  auto volumes = [&]() {
    GXBegin(GX_QUADS, GX_VTXFMT7, std::uint16_t(npts));
    for (int i = 0; i < npts; ++i) GXPosition3f32(g_qv[i * 3], g_qv[i * 3 + 1], g_qv[i * 3 + 2]);
    GXEnd();
  };
  GXSetBlendMode(GX_BM_BLEND, GX_BL_ONE, GX_BL_ONE, GX_LO_NOOP);
  GXSetCullMode(GX_CULL_BACK);
  volumes();
  GXSetBlendMode(GX_BM_SUBTRACT, GX_BL_ZERO, GX_BL_ZERO, GX_LO_NOOP);
  GXSetCullMode(GX_CULL_FRONT);
  volumes();
  // The full-screen passes (LSW1 80340494, the screen's orthographic projection).
  GXSetProjection(ortho, GX_ORTHOGRAPHIC);
  GXLoadPosMtxImm(id, GX_PNMTX0);
  GXSetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
  GXSetCullMode(GX_CULL_NONE);
  // (STAND-IN for GXSetBlendMode(GX_BM_LOGIC, .., GX_LO_AND) with 0x40.)
  mat_colour(0xFF, 0xFF, 0xFF, 0xFF);
  GXSetBlendMode(GX_BM_BLEND, GX_BL_DSTALPHA, GX_BL_ONE, GX_LO_NOOP);
  for (int k = 0; k < 6; ++k) fullscreen_quad();
  mat_colour(0, 0, 0, 0x41);
  GXSetBlendMode(GX_BM_BLEND, GX_BL_ZERO, GX_BL_SRCALPHA, GX_LO_NOOP);
  fullscreen_quad();
  GXSetAlphaUpdate(GX_FALSE);
  GXSetColorUpdate(GX_TRUE);
  GXSetBlendMode(GX_BM_BLEND, GX_BL_ZERO, GX_BL_INVDSTALPHA, GX_LO_NOOP);
  fullscreen_quad();
  // (Port: aurora's output reads the frame buffer's alpha, which the port's RGB8 frame keeps at 1.0: alpha back to
  // 0xFF everywhere before leaving.)
  GXSetColorUpdate(GX_FALSE);
  GXSetAlphaUpdate(GX_TRUE);
  GXSetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_COPY);
  mat_colour(0, 0, 0, 0xFF);
  fullscreen_quad();
  GXSetColorUpdate(GX_TRUE);
  // (Port: back to the port's frame state: no alpha, the camera's projection.)
  GXSetPixelFmt(GX_PF_RGB8_Z24, GX_ZC_LINEAR);
  GXSetProjection(NuMtlProjection(), GX_PERSPECTIVE);
}
}  // namespace

void NuJointShadowRecord(const float m[4][4], const std::uint8_t* boxes, int nboxes, const std::uint8_t* ellipses,
                         int nellipses, const std::uint8_t* hull_faces, const std::uint8_t* hull_points, int nhull) {
  if (g_nrec >= 0x118) return;  // (and DAT_80407CD8, always 1)
  JointRec& r = g_recs[g_nrec++];
  std::memcpy(r.m, m, sizeof r.m);
  r.w = g_joint_shadow.w, r.h = g_joint_shadow.h;
  r.v[0] = g_joint_shadow.v[0], r.v[1] = g_joint_shadow.v[1], r.v[2] = g_joint_shadow.v[2];
  r.col = int(g_joint_shadow.colour) >> 24;
  r.b = ellipses, r.a = boxes, r.hf = hull_faces, r.hv = hull_points;
  r.na = std::uint8_t(nellipses), r.nb = std::uint8_t(nboxes), r.nh = std::uint8_t(nhull);
  r.id = g_rec_id++;
}

void NuJointShadowsRun(bool draw) {  // LSW1 8002E4D8
  if (g_ran) return;
  g_ran = true;
  // (DAT_80407EE8 = 1; DAT_8040ADAC = DAT_80408E68 = 1 after the video init.)
  if (g_nrec != 0) {
    g_qv.clear();
    build(0x80, 0);
    if (g_js_trace)  // (not in the original)
      std::fprintf(stderr, "[jshadow] %d records, %d quads%s\n", g_nrec, int(g_qv.size() / 12), draw ? "" : " (not drawn)");
    if (g_js_trace && !g_qv.empty())  // (not in the original)
      std::fprintf(stderr, "[jshadow] first quad (%.2f %.2f %.2f) (%.2f %.2f %.2f) (%.2f %.2f %.2f) (%.2f %.2f %.2f)\n",
                   g_qv[0], g_qv[1], g_qv[2], g_qv[3], g_qv[4], g_qv[5], g_qv[6], g_qv[7], g_qv[8], g_qv[9], g_qv[10],
                   g_qv[11]);
    clip_quads();
    static const bool off = std::getenv("TOT_NO_JOINT_SHADOWS") != nullptr;  // (not in the original: A/B test)
    if (draw && !g_qv.empty() && !PcHeadless() && !off) draw_quads();
  }
  g_nrec = 0;
  g_qv.clear();
}

void NuJointShadowsFrameEnd() {  // (port: see the header)
  g_ran = false;
}

}  // namespace tot
