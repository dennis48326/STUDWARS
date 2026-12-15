// nu2api nu3d/nuanim.c (port). See nuanim.hpp.
#include "nu2/nuanim.hpp"

#include "lsw/port.hpp"
#include "nu2/nufile.hpp"
#include "nu2/nugscn.hpp"
#include "nu2/nuhgobj.hpp"
#include "nu2/numath.hpp"
#include "nu2/nurndr.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace lsw {

namespace {

constexpr std::uint32_t kAni4 = 0x414E4934;  // "ANI4"
constexpr std::uint8_t kGroupMask[3] = {2, 1, 8};  // 8040B300: translation, rotation, scale
constexpr float kRadToAngle = 10430.3779296875f;   // 801905B0 / 801904CC (0x10000 / 2 pi)

std::uint16_t u16(const std::uint8_t* p) { return be16(p); }

using M44 = float[4][4];

void identity(M44 m) {  // 801B0F08
  std::memset(m, 0, sizeof(M44));
  m[0][0] = m[1][1] = m[2][2] = m[3][3] = 1.0f;
}

void read_nu(const std::uint8_t* p, M44 m) {
  for (int r = 0; r < 4; ++r)
    for (int c = 0; c < 4; ++c) m[r][c] = bef32(p + (r * 4 + c) * 4);
}

// 8000EFE0: out = a x b over the 3x3 parts; the translation row cleared (0, 0, 0, 1).
void mul33(M44 out, const M44 a, const M44 b) {
  float t[3][3];
  for (int r = 0; r < 3; ++r)
    for (int c = 0; c < 3; ++c) t[r][c] = a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c];
  for (int r = 0; r < 3; ++r) {
    for (int c = 0; c < 3; ++c) out[r][c] = t[r][c];
    out[r][3] = 0.0f;  // (the paired-single copy keeps rows 0..2 x 4: their 4th words are a's x b's 0s)
  }
  out[3][0] = out[3][1] = out[3][2] = 0.0f;
  out[3][3] = 1.0f;
}

// 8000E1BC: rows 0..2 scaled by s[row].
void scale_rows(M44 m, const float s[3]) {
  for (int r = 0; r < 3; ++r)
    for (int c = 0; c < 3; ++c) m[r][c] *= s[r];
}

// 8000DFB8: columns 0..2 scaled by s[column], all four rows.
void scale_columns(M44 m, const float s[3]) {
  for (int r = 0; r < 4; ++r)
    for (int c = 0; c < 3; ++c) m[r][c] *= s[c];
}

// A joint turn's angle on one axis (8001AF8C / 80017EA0 / 8001752C): the value as a 16-bit angle (x 10430.378),
// with the axis's flag (8 x, 0x10 y, 0x20 z) wrapped to signed 16 bits and clamped to [min, max].
int turn_angle(float v, const NuJointTurn& r, int axis) {
  int a = int(v * 10430.3779296875f);
  if (r.flags & (8 << axis)) {
    a &= 0xFFFF;
    if (0x7FFF < a) a -= 0x10000;
    if (r.max[axis] < a) a = r.max[axis];
    else if (a < r.min[axis]) a = r.min[axis];
  }
  return a;
}

// The turn on each joint (80019248 / 80019A54 / 80018F78's table on the stack): the turn's joint through the
// model's map (+0x20, below +0x7D; 0xFF none); a later turn on the same joint wins.
void turn_table(const NuHGobj& hg, const NuJointTurn* turns, int n, const NuJointTurn* tab[256]) {
  for (int i = 0; i < 256; ++i) tab[i] = nullptr;
  for (int i = 0; i < n; ++i) {
    const NuJointTurn& r = turns[i];
    if (!hg.joint_map || hg.nmap <= r.joint) continue;
    const int j = hg.joint_map[r.joint];
    if (j != 0xFF) tab[j] = &r;
  }
}

// 8001AF8C (buffer 80407C38): each turn added to its joint's decoded key (every turn in order): flag 1 the
// rotation (each axis back through its 16-bit angle, x 9.58738e-05), 4 the scale, 2 the translation.
void turn_keys(const NuHGobj& hg, const NuJointTurn* turns, int n, std::vector<NuAnimKey>& keys) {
  for (int i = 0; i < n; ++i) {
    const NuJointTurn& r = turns[i];
    if (!hg.joint_map || hg.nmap <= r.joint) continue;
    const int j = hg.joint_map[r.joint];
    if (j == 0xFF || keys.size() <= std::size_t(j)) continue;
    NuAnimKey& k = keys[std::size_t(j)];
    if (r.flags & 1) {
      for (int a = 0; a < 3; ++a) {
        k.r[a] += r.rot[a];
        k.r[a] = float(turn_angle(k.r[a], r, a)) * 9.58738019e-05f;  // (801904D8)
      }
    }
    if (r.flags & 4)
      for (int a = 0; a < 3; ++a) k.s[a] += r.scale[a];
    if (r.flags & 2)
      for (int a = 0; a < 3; ++a) k.t[a] += r.trans[a];
  }
}

}  // namespace

void NuMtxRotateXYZ(float m[4][4], int ax, int ay, int az) {  // 8000D010
  const float cx = NuCos(std::uint32_t(ax)), sx = NuSin(std::uint32_t(ax));
  const float cy = NuCos(std::uint32_t(ay)), sy = NuSin(std::uint32_t(ay));
  const float cz = NuCos(std::uint32_t(az)), sz = NuSin(std::uint32_t(az));
  m[0][0] = cy * cz;
  m[0][1] = cy * sz;
  m[0][2] = -sy;
  m[0][3] = 0.0f;
  m[1][0] = float(sx * sy) * cz - float(cx * sz);
  m[1][1] = float(sx * sy) * sz + float(cx * cz);
  m[1][2] = sx * cy;
  m[1][3] = 0.0f;
  m[2][0] = float(cx * sy) * cz + float(sx * sz);
  m[2][1] = float(cx * sy) * sz - float(sx * cz);
  m[2][2] = cx * cy;
  m[2][3] = 0.0f;
  m[3][0] = m[3][1] = m[3][2] = 0.0f;
  m[3][3] = 1.0f;
}

std::unique_ptr<NuAnim> NuAnimLoad(const char* path) {  // 80018D00 + NuAnimDataLoadBuff 80018DA8
  const int size = NuFileSize(path);
  if (size <= 0) {
    std::fprintf(stderr, "[nuanim] ******** MISSING ANIMATION %s ********\n", path);  // line 0x3E5
    return nullptr;
  }
  auto a = std::make_unique<NuAnim>();
  a->storage.reset(new std::uint8_t[std::size_t(size) + 0x10]);
  std::uint8_t* p = reinterpret_cast<std::uint8_t*>(
      (reinterpret_cast<std::uintptr_t>(a->storage.get()) + 0xF) & ~std::uintptr_t(0xF));
  if (NuFileLoadBuffer(path, p, size) <= 0) return nullptr;
  a->data = p;
  a->size = std::size_t(size);
  const std::uint32_t magic = be32(p);
  if (magic == kAni4 || magic == kAni4 + 1) {  // (*p + 0xBEB1B6CD < 2: "ANI4" / "ANI5"; 8002163C fixes ANI4 only)
    a->ani4 = magic == kAni4;
    if (!a->ani4) stub_hit(0x8002163C, "ANI5 animation");
  } else if (magic != 2) {
    std::fprintf(stderr, "[nuanim] NuAnimDataLoadBuff: Is in old format %s\n", path);  // line 0x411
  }
  return a;
}

float NuAnimLength(const NuAnim& a) {  // 800215F0
  if (a.cut_anim) return bef32(a.cut_anim);  // (a relocated format-2 anim: +0x00 its end time)
  if (bef32(a.data) == 12.892872f) return float(u16(a.data + 10));  // ("ANI4" read as a float)
  // Format 2 (.can): NuAnimDataLoadBuff hands back the relocated anim (8001678C(+8, file - +4)), whose +0x00 is
  // its end time; here it sits at +8 - +4 into the file.
  if (be32(a.data) == 2 && !a.ani4) return bef32(a.data + (be32(a.data + 8) - be32(a.data + 4)));
  return bef32(a.data);
}

namespace {
// LSW_TRACE_ANIM_FMA (not in the original): how many NuAnimDecode values the fused math changes against separate
// rounding, and the largest change.
struct FmaStat {
  long long n = 0, diff = 0;
  float worst = 0.0f;
  void add(float fused, float plain) {
    ++n;
    if (fused != plain) {
      ++diff;
      const float d = std::fabs(fused - plain);
      if (worst < d) worst = d;
    }
    if (n % 100000 == 0)
      std::fprintf(stderr, "[anim fma] %lld values, %lld differ (%.4f%%), largest %.3g%c", n, diff, 100.0 * double(diff) / double(n),
                   double(worst), 10);
  }
};
FmaStat g_fma;
const bool g_fma_on = std::getenv("LSW_TRACE_ANIM_FMA") != nullptr;
}  // namespace

// 80020BC8 / 80021010: every a x b + c below is one fused fmadds on the Gekko (std::fmaf); the frame and angle
// arithmetic are separate fmuls / fdivs.
void NuAnimDecode(const NuAnim& a, float t, int count, int first, std::vector<NuAnimKey>& keys) {  // 80020BC8
  const std::uint8_t* d = a.data;
  const int frames = u16(d + 6);
  float f = 0.0f;
  if (frames != 1) {
    f = ((t - float(u16(d + 0xE))) * float(frames - 1)) / float(int(u16(d + 0xA)) - 1);
    if (f < 0.0f) f = 0.0f;
    if (float(frames - 1) <= f) f = float(unsigned(frames)) - 1.0001f;
  }
  const int k = int(f);
  f -= float(k);
  const int sub = k & 3;
  const std::uint32_t stride = u16(d + 8);
  const std::uint8_t* consts = a.At(be32(d + 0x28));
  const std::uint8_t* codes = a.At(be32(d + 0x2C));
  const std::uint8_t* pairs = a.At(be32(d + 0x24));
  const std::uint8_t* row = a.At(be32(d + 0x30)) + std::size_t((k < 0 ? k + 3 : k) >> 2) * stride;
  const std::uint8_t* flags = a.At(be32(d + 0x34));
  const float cscale = bef32(d + 0x20), coff = bef32(d + 0x1C);
  if (count > u16(d + 4)) count = u16(d + 4);
  keys.assign(std::size_t(count > 0 ? count : 0), NuAnimKey{});
  // The joints before first: their codes / channels skipped.
  for (int j = 0; j < first; ++j)
    for (int g = 0; g < 3; ++g) {
      if (!(flags[j] & kGroupMask[g])) {
        codes += 6;
        continue;
      }
      for (int c = 0; c < 3; ++c, codes += 2)
        if (u16(codes) < 0x10) row += 4, pairs += 8;
    }
  for (int j = first; j < count; ++j) {
    float* out = &keys[std::size_t(j)].t[0];
    for (int g = 0; g < 3; ++g) {
      if (!(flags[j] & kGroupMask[g])) {
        const float v = g == 2 ? 1.0f : 0.0f;  // 80190C04 / 80190BE8
        out[0] = out[1] = out[2] = v;
        out += 3;
        codes += 6;
        continue;
      }
      for (int c = 0; c < 3; ++c, codes += 2, ++out) {
        const unsigned code = u16(codes);
        if (code == 6) {  // packed: 8-bit keys every 4 frames, 6-bit fractions for the 3 frames between
          const std::uint32_t w0 = be32(row), w1 = be32(row + stride);
          const std::uint32_t hi = w0 >> 8;
          const float fj = float((hi >> (sub * 6)) & 0x3F) / 63.0f;
          const float lo = float(w0 & 0xFF), up = float(w1 & 0xFF);
          const float vj = std::fmaf(up - lo, fj, lo);
          const float ps = bef32(pairs), po = bef32(pairs + 4);
          if (sub < 3) {
            const float fn = float((hi >> ((sub + 1) * 6)) & 0x3F) / 63.0f;
            *out = std::fmaf(std::fmaf(up - lo, std::fmaf(fn - fj, f, fj), lo), ps, po);
            if (g_fma_on) {
              volatile float a1 = (fn - fj) * f, a2 = a1 + fj, a3 = (up - lo) * a2, a4 = a3 + lo, a5 = a4 * ps;
              g_fma.add(*out, a5 + po);
            }
          } else {
            const float g0 = float((w1 >> 8) & 0x3F) / 63.0f;
            const float nx = float(be32(row + stride * 2) & 0xFF);
            *out = std::fmaf(std::fmaf(std::fmaf(nx - up, g0, up) - vj, f, vj), ps, po);
            if (g_fma_on) {
              volatile float b0 = (up - lo) * fj, bv = b0 + lo, b1 = (nx - up) * g0, b2 = b1 + up, b3 = (b2 - bv) * f,
                             b4 = b3 + bv, b5 = b4 * ps;
              g_fma.add(*out, b5 + po);
            }
          }
          row += 4;
          pairs += 8;
        } else {
          if (code < 0x10) stub_hit(0x80020BC8, "animation channel code < 0x10 other than 6");
          *out = std::fmaf(float(u16(consts + (int(code) - 0x10) * 2)), cscale, coff);
          if (g_fma_on) {
            volatile float c0 = float(u16(consts + (int(code) - 0x10) * 2)) * cscale;
            g_fma.add(*out, c0 + coff);
          }
        }
      }
    }
  }
}

void NuAnimDecodeBlend(const NuAnim& a, float t, float w, int count, int first,
                       std::vector<NuAnimKey>& keys) {  // 80021010
  static constexpr std::uint8_t kRowBytes[16] = {3, 4, 4, 3, 4, 3, 4, 8};  // 80190B7C (codes < 0x10)
  const std::uint8_t* d = a.data;
  const int frames = u16(d + 6);
  // Unlike 80020BC8: no -1s and no single-frame case.
  float f = ((t - float(u16(d + 0xE))) * float(frames)) / float(u16(d + 0xA));
  if (f < 0.0f) f = 0.0f;                          // (80190C40)
  if (float(frames) <= f) f = float(frames) - 0.01f;  // (80190C44)
  const int k = int(f);
  f -= float(k);
  const int sub = k & 3;
  const std::uint32_t stride = u16(d + 8);
  const std::uint8_t* consts = a.At(be32(d + 0x28));
  const std::uint8_t* codes = a.At(be32(d + 0x2C));
  const std::uint8_t* pairs = a.At(be32(d + 0x24));
  const std::uint8_t* row = a.At(be32(d + 0x30)) + std::size_t((k < 0 ? k + 3 : k) >> 2) * stride;
  const std::uint8_t* flags = a.At(be32(d + 0x34));
  const float cscale = bef32(d + 0x20), coff = bef32(d + 0x1C);
  if (count > u16(d + 4)) count = u16(d + 4);
  if (int(keys.size()) < count) keys.resize(std::size_t(count), NuAnimKey{});
  const float keep = 1.0f - w;  // (80190C2C)
  for (int j = 0; j < first; ++j)
    for (int g = 0; g < 3; ++g) {
      if (!(flags[j] & kGroupMask[g])) {
        codes += 6;
        continue;
      }
      for (int c = 0; c < 3; ++c, codes += 2)
        if (u16(codes) < 0x10) row += kRowBytes[u16(codes)], pairs += 8;
    }
  for (int j = first; j < count; ++j) {
    float* out = &keys[std::size_t(j)].t[0];
    for (int g = 0; g < 3; ++g) {
      if (!(flags[j] & kGroupMask[g])) {
        // (A missing translation or rotation also zeroes the root out the callback gets: none here.)
        const float add = g == 2 ? w : 0.0f;
        for (int c = 0; c < 3; ++c) out[c] = std::fmaf(out[c], keep, add);  // (fmadds; fmuls when add is 0)
        out += 3;
        codes += 6;
        continue;
      }
      for (int c = 0; c < 3; ++c, codes += 2, ++out) {
        const unsigned code = u16(codes);
        float v;
        if (code == 6) {
          const std::uint32_t w0 = be32(row), w1 = be32(row + stride);
          const std::uint32_t hi = w0 >> 8;
          const float fj = float((hi >> (sub * 6)) & 0x3F) / 63.0f;  // (80190C48)
          const float lo = float(w0 & 0xFF), up = float(w1 & 0xFF);
          const float vj = std::fmaf(up - lo, fj, lo);
          const float ps = bef32(pairs), po = bef32(pairs + 4);
          if (sub < 3) {
            const float fn = float((hi >> ((sub + 1) * 6)) & 0x3F) / 63.0f;
            v = std::fmaf(std::fmaf(up - lo, std::fmaf(fn - fj, f, fj), lo), ps, po);
          } else {
            const float g0 = float((w1 >> 8) & 0x3F) / 63.0f;
            const float nx = float(be32(row + stride * 2) & 0xFF);
            v = std::fmaf(std::fmaf(std::fmaf(nx - up, g0, up) - vj, f, vj), ps, po);
          }
          row += 4;
          pairs += 8;
        } else {
          if (code < 0x10) stub_hit(0x80021010, "animation channel code < 0x10 other than 6");
          v = std::fmaf(float(u16(consts + (int(code) - 0x10) * 2)), cscale, coff);
        }
        float dv = v - *out;
        if (g == 1 && (3.14159274f < dv || dv < -3.14159274f)) {  // (80190C4C / 80190C50)
          // The short way round: through a 16-bit angle (x 65536 / 2 pi, back x 9.58738e-5).
          const int ang = int((dv * 65536.0f) / 6.28318548f) & 0xFFFF;
          dv = float(std::int16_t(ang)) * 9.58738019e-05f;
        }
        *out = std::fmaf(dv, w, *out);
      }
    }
  }
}

void NuAnimPose(const NuHGobj& hg, const NuAnim& a, float t, float (*joint)[4][4], const NuJointTurn* turns,
                int nturns) {
  // 8001BD70(time, 0, 80407C38, anim, 1, 0, hg, 0) -> 80020BC8(time - 1 (801905DC), anim, buffer, joints, 0).
  thread_local std::vector<NuAnimKey> keys;
  NuAnimDecode(a, t - 1.0f, hg.njoints, 0, keys);
  if (nturns) turn_keys(hg, turns, nturns, keys);  // 8001AF8C
  // 8001B22C(buffer, hg, joint, anim, anim, 0, ...): compose. Scales per joint in 8020BFD8 (entry 0xFF = 1).
  float scale[256][3];
  scale[255][0] = scale[255][1] = scale[255][2] = 1.0f;  // 8020CBCC..D4
  const std::uint8_t* flags = a.At(be32(a.data + 0x34));
  int n = hg.njoints;
  if (u16(a.data + 4) < n) n = u16(a.data + 4);
  int i = 0;
  for (; i < n; ++i) {
    const std::uint8_t f = flags[i];
    const std::uint8_t* jrec = hg.joints + i * 0x60;
    const int parent = jrec[0x50];
    const NuAnimKey& k = keys[std::size_t(i)];
    float m[4][4];
    float bind[4][4];
    read_nu(jrec, bind);  // (the joint record's matrix, +0x00: not the local matrices at +0x18)
    if (!(f & 1)) {
      if (f & 0x20) std::memcpy(m, bind, sizeof m);
      else identity(m);
    } else {
      NuMtxRotateXYZ(m, int(k.r[0] * kRadToAngle), int(k.r[1] * kRadToAngle), int(k.r[2] * kRadToAngle));
      if (f & 0x20) mul33(m, m, bind);  // 8000EBC8
    }
    float* s = scale[i];
    if (!(f & 8)) {
      std::memcpy(s, scale[parent], sizeof scale[0]);
    } else {
      s[0] = k.s[0], s[1] = k.s[1], s[2] = k.s[2];
      scale_rows(m, s);  // 8000EA94
      s[0] *= scale[parent][0], s[1] *= scale[parent][1], s[2] *= scale[parent][2];
    }
    if (f & 0x10) {
      const float inv[3] = {1.0f / scale[parent][0], 1.0f / scale[parent][1], 1.0f / scale[parent][2]};
      scale_columns(m, inv);  // 8000EA74
      s[0] *= inv[0], s[1] *= inv[1], s[2] *= inv[2];
    }
    if (f & 2) {  // 8000DEF0 (the key as it is; the (x, y, -z) copy at r1+0x18.. only goes to the callback)
      m[3][0] += k.t[0];
      m[3][1] += k.t[1];
      m[3][2] += k.t[2];
    }
    // The file's z axis flipped (elements 2, 6, 8, 9, 11, 14).
    m[0][2] = -m[0][2];
    m[1][2] = -m[1][2];
    m[2][0] = -m[2][0];
    m[2][1] = -m[2][1];
    m[2][3] = -m[2][3];
    m[3][2] = -m[3][2];
    if (parent == 0xFF) {
      if (f & 0x40) s[0] = s[1] = s[2] = 1.0f;
      std::memcpy(joint[i], m, sizeof m);
    } else {
      NuMtxMul(joint[i], m, joint[parent]);  // 8000EB44
    }
  }
  for (; i < hg.njoints; ++i) identity(joint[i]);
}

namespace {

// 8001B7E8: the blend's compose. As 8001B22C but each joint's flags are both anims' (A's count decides the
// joints posed), the translation is always added, and a joint record with +0x51 0x08 turns about its +0x40
// point (8000DF24, then -(+0x40)). Scales per joint in 8020CBD8 (entry 0xFF = 1).
void compose_blend(const NuHGobj& hg, const NuAnim& a, const NuAnim& b, const std::vector<NuAnimKey>& keys,
                   float (*joint)[4][4]) {
  float scale[256][3];
  scale[255][0] = scale[255][1] = scale[255][2] = 1.0f;  // 8020D7CC..D4 (801905CC)
  const std::uint8_t* fa = a.At(be32(a.data + 0x34));
  const std::uint8_t* fb = b.At(be32(b.data + 0x34));
  const int na = u16(a.data + 4), nb = u16(b.data + 4);
  for (int i = 0; i < hg.njoints; ++i) {
    if (i >= na || i >= int(keys.size())) {
      identity(joint[i]);
      continue;
    }
    // (The original ORs in b's byte at i whatever b's joint count; past it the port takes 0.)
    const std::uint8_t f = fa[i] | (i < nb ? fb[i] : 0);
    const std::uint8_t* jrec = hg.joints + i * 0x60;
    const int parent = jrec[0x50];
    const NuAnimKey& k = keys[std::size_t(i)];
    float m[4][4];
    if (!(f & 1)) {
      identity(m);  // 8000DC10
    } else {
      NuMtxRotateXYZ(m, int(k.r[0] * kRadToAngle), int(k.r[1] * kRadToAngle), int(k.r[2] * kRadToAngle));
    }
    if (f & 0x20) {
      float bind[4][4];
      read_nu(jrec, bind);
      mul33(m, m, bind);  // 8000EBC8
    }
    float* s = scale[i];
    if (!(f & 8)) {
      std::memcpy(s, scale[parent], sizeof scale[0]);
    } else {
      s[0] = k.s[0], s[1] = k.s[1], s[2] = k.s[2];
      scale_rows(m, s);  // 8000EA94
      s[0] *= scale[parent][0], s[1] *= scale[parent][1], s[2] *= scale[parent][2];
    }
    if (f & 0x10) {
      const float inv[3] = {1.0f / scale[parent][0], 1.0f / scale[parent][1], 1.0f / scale[parent][2]};
      scale_columns(m, inv);  // 8000EA74
      s[0] *= inv[0], s[1] *= inv[1], s[2] *= inv[2];
    }
    for (int c = 0; c < 3; ++c) m[3][c] += k.t[c];  // 8000DEF0
    if (jrec[0x51] & 8) {  // 8000DF24 (+0x40 through the 3x3), then 8000DEF0(-(+0x40))
      const float p[3] = {bef32(jrec + 0x40), bef32(jrec + 0x44), bef32(jrec + 0x48)};
      for (int c = 0; c < 3; ++c) m[3][c] += p[0] * m[0][c] + p[1] * m[1][c] + p[2] * m[2][c];
      for (int c = 0; c < 3; ++c) m[3][c] -= p[c];
    }
    m[0][2] = -m[0][2];
    m[1][2] = -m[1][2];
    m[2][0] = -m[2][0];
    m[2][1] = -m[2][1];
    m[2][3] = -m[2][3];
    m[3][2] = -m[3][2];
    if (parent == 0xFF) {
      if (f & 0x40) s[0] = s[1] = s[2] = 1.0f;
      std::memcpy(joint[i], m, sizeof m);
    } else {
      NuMtxMul(joint[i], m, joint[parent]);  // 8000EB44
    }
  }
}

}  // namespace

}  // namespace lsw

// ---- Format 2 (scene instance animations). See nuanim.hpp.

namespace lsw {

namespace {

// 80313150: the bit counts of 0..255 (built by 80018A70 / 8001678C).
int bits8(int v) {
  int n = 0;
  for (int b = 0; b < 8; ++b) n += (v >> b) & 1;
  return n;
}

}  // namespace

void NuAnimTimeOf(float t, const std::uint8_t* anim, NuAnimTime& out) {  // 80016944
  const float end = bef32(anim);
  if (t < end) {
    out.t = 1.0f <= t ? t : 1.0f;  // (DAT_801901E4)
  } else {
    if (end == 1.0f) {  // one frame
      out.mask = 1;
      out.t = 1.0f;
      out.byte = 0;
      out.block = 0;
      return;
    }
    out.t = end - 0.01f;  // (DAT_801901E8)
  }
  out.block = (int(out.t) - 1) >> 5;
  const int blocks = std::int32_t(be32(anim + 8));
  if (blocks <= out.block) out.block = blocks - 1;
  out.frac = out.t - float(out.block << 5);
  const double fl = std::floor(double(out.frac));  // 8000B264
  out.bit = int(fl) - 1;
  const int r = out.bit < 0 ? int(fl) + 6 : out.bit;  // (the shift rounds toward zero)
  out.byte = (r >> 3) & 0xFF;
  out.mask = int((1u << ((out.bit - (r >> 3) * 8 + 1) & 0x3F)) - 1u) & 0xFF;
}

float NuAnimCurveValue(const std::uint8_t* c, const NuAnimTime& at) {  // 80016C84
  int n = 0;  // the keys at or before the time in this block
  switch (at.byte) {
    case 0: n = bits8(c[3] & at.mask); break;
    case 1: n = bits8(c[2] & at.mask) + bits8(c[3]); break;
    case 2: n = bits8(c[1] & at.mask) + bits8(c[3]) + bits8(c[2]); break;
    case 3: n = bits8(c[0] & at.mask) + bits8(c[3]) + bits8(c[2]) + bits8(c[1]); break;
    default: n = 0; break;
  }
  const std::uint8_t* next = Rel(c + 4) + std::ptrdiff_t(n) * 0x10;  // the key after (+0x10 back: the one before)
  auto k = [&](int i) { return bef32(next + i * 4); };              // k(-4..-1) = the key before
  const std::uint32_t flags = be32(c + 0xC);
  if (!(flags & 1)) {
    const float dt = k(0) - k(-4);
    const float d = k(-1) - k(3);
    const float m0 = k(-2) * dt, m1 = k(2) * dt;
    const float s = (at.t - k(-4)) * k(-3);
    return s * (s * (((s * (d + d + m0 + m1) + d * -3.0f) - (m0 + m0)) - m1) + m0) + k(-1);  // (DAT_80190214 = -3)
  }
  if ((flags & 2) && std::uint32_t(n - 1) < be32(c + 8) && k(0) - at.t < at.t - k(-4)) return k(3);
  return k(-1);
}

const std::uint8_t* NuAnimFirstNode(const std::uint8_t* anim, const NuAnimTime& at) {
  const std::uint8_t* blocks = Rel(anim + 0xC);
  const std::uint8_t* block = blocks ? Rel(blocks + at.block * 4) : nullptr;
  const std::uint8_t* nodes = block ? Rel(block + 8) : nullptr;
  return nodes ? Rel(nodes) : nullptr;
}

void NuAnimNodeMatrix(const std::uint8_t* node, const NuAnimTime& at, float m[4][4]) {  // 80018558
  const std::uint32_t flags = be32(node);
  const std::uint8_t* consts = Rel(node + 4);
  const std::uint8_t* curves = Rel(node + 8);
  auto value = [&](int i) {
    const std::uint8_t* c = Rel(curves + i * 4);
    return c ? NuAnimCurveValue(c, at) : bef32(consts + i * 4);
  };
  if (!(flags & 1)) {
    identity(m);  // 8000DC10
  } else {
    const float rx = value(3), ry = value(4), rz = value(5);
    NuMtxRotateXYZ(m, int(rx * 10430.378f), int(ry * 10430.378f), int(rz * 10430.378f));  // 8000EB24 (DAT_80190314)
  }
  if (flags & 8) {
    const float s[3] = {value(6), value(7), value(8)};
    scale_rows(m, s);  // 8000EA94 -> 8000E1BC
  }
  const float t[3] = {value(0), value(1), value(2)};
  for (int k = 0; k < 3; ++k) m[3][k] += t[k];  // 8000DEF0
  m[0][2] = -m[0][2];
  m[1][2] = -m[1][2];
  m[3][2] = -m[3][2];
  m[2][0] = -m[2][0];
  m[2][1] = -m[2][1];
  m[2][3] = -m[2][3];
}

// ---- Format 2 (.can) character animations: 8001BD70's format-2 branch (80016A98 -> 80019248 -> 80017EA0 ->
// 80016E28). NuAnimDataLoadBuff relocates the file (8001678C: every pointer + (file - base)); the port keeps the
// file as loaded and resolves each pointer as file + (value - base) instead.

namespace {

struct CanFile {
  const std::uint8_t* file;
  std::uint32_t base;
  const std::uint8_t* at(std::uint32_t v) const { return file + (v - base); }
  const std::uint8_t* ptr(const std::uint8_t* p) const { return at(be32(p)); }
};

struct CanTime {  // 80016A98's record: [0] t, [1] frac, [2] block, [3] mask, [4] byte, [5] bit
  float t = 0.0f, frac = 0.0f;
  int block = 0, mask = 0, byte = 0, bit = 0;
};

void can_time(float t, const std::uint8_t* anim, CanTime& out) {  // 80016A98 (format 2)
  const float end = bef32(anim);
  if (t < end) {
    out.t = 1.0f <= t ? t : 1.0f;  // (801901F8)
  } else {
    if (end == 1.0f) {
      out.mask = 1;
      out.t = 1.0f;
      out.byte = 0;
      out.block = 0;
      return;
    }
    out.t = end - 0.01f;  // (80190210)
  }
  out.block = (int(out.t) - 1) >> 5;
  const int blocks = std::int16_t(be16(anim + 8));  // (an s16 here: the scene format's 80016944 reads a word)
  if (blocks <= out.block) out.block = blocks - 1;
  out.frac = out.t - float(out.block << 5);
  const double fl = std::floor(double(out.frac));
  out.bit = int(fl) - 1;
  const int r = out.bit < 0 ? int(fl) + 6 : out.bit;
  out.byte = (r >> 3) & 0xFF;
  out.mask = int((1u << ((out.bit - (r >> 3) * 8 + 1) & 0x3F)) - 1u) & 0xFF;
}

// The Hermite step every key type shares: s(s((s(2d + m0 + m1) - 3d) - 2m0 - m1) + m0) + v0, d = v0 - v1.
float can_hermite(float s, float v0, float v1, float m0, float m1) {
  const float d = v0 - v1;
  return s * (s * (((s * (d + d + m0 + m1)) - d * 3.0f) - (m0 + m0) - m1) + m0) + v0;  // (801902B8 / 801902C8)
}

float can_curve(const CanFile& f, const std::uint8_t* entry, const CanTime& at, int type) {  // 80016E28
  const std::uint8_t* rec = f.ptr(entry);
  const std::uint8_t* m = f.ptr(rec) + at.block * 4;  // [0]: the block's key bits
  if (type == 4) {  // a step channel: the bit at the frame
    const int sh = int(std::floor(double(at.frac))) - 1;
    return float((be32(m) >> (sh & 0x1F)) & 1u);
  }
  int n = 0;
  switch (at.byte) {
    case 0: n = bits8(m[3] & at.mask); break;
    case 1: n = bits8(m[2] & at.mask) + bits8(m[3]); break;
    case 2: n = bits8(m[1] & at.mask) + bits8(m[3]) + bits8(m[2]); break;
    case 3: n = bits8(m[0] & at.mask) + bits8(m[1]) + bits8(m[2]) + bits8(m[3]); break;
    default: break;
  }
  const int idx = int(be16(f.ptr(rec + 4) + at.block * 2)) + n;  // [1]: the block's first key
  const std::uint8_t* keys = f.ptr(rec + 8);                    // [2]
  switch (type) {
    case 0:
      std::fprintf(stderr, "[nuanim] curve type 0 (line 0x5c5)\n");
      return 0.0f;
    case 1: {  // 16-byte float keys {time, 1 / span, value, tangent}
      const std::uint8_t* k0 = keys + (idx - 1) * 16;
      const std::uint8_t* k1 = k0 + 16;
      const float dt = bef32(k1) - bef32(k0);
      const float s = (at.t - bef32(k0)) * bef32(k0 + 4);
      return can_hermite(s, bef32(k0 + 8), bef32(k1 + 8), bef32(k0 + 12) * dt, bef32(k1 + 12) * dt);
    }
    case 2: {  // 4-byte keys {s16 value, s8 tangent, u8 time}; header {tangent scale, value scale}
      const std::uint8_t* a = keys + 4 + idx * 4;
      const std::uint8_t* b = a + 4;
      const float ts = bef32(keys), vs = bef32(keys + 4);
      const float dt = float(b[3]) - float(a[3]);
      const float inv = dt == 0.0f ? 0.0f : 1.0f / dt;
      const float s = (at.t - 1.0f - float(a[3])) * inv;
      return can_hermite(s, float(std::int16_t(be16(a))) * vs, float(std::int16_t(be16(b))) * vs,
                         float(std::int8_t(a[2])) * ts * dt, float(std::int8_t(b[2])) * ts * dt);
    }
    case 3:  // 8-byte constant keys
      return bef32(keys + idx * 8 - 8);
    case 5: {  // 6-byte keys {s16 value, s8 tangent, -, u16 time}; header {tangent scale, value scale, offset}
      const std::uint8_t* a = keys + 0xC + idx * 6;
      const std::uint8_t* b = a + 6;
      const float ts = bef32(keys), vs = bef32(keys + 4), off = bef32(keys + 8);
      const float ta = float(be16(a + 4)), dt = float(be16(b + 4)) - ta;
      const float s = (at.t - 1.0f - ta) * (1.0f / dt);
      return can_hermite(s, float(std::int16_t(be16(a))) * vs + off, float(std::int16_t(be16(b))) * vs + off,
                         float(std::int8_t(a[2])) * ts * dt, float(std::int8_t(b[2])) * ts * dt);
    }
    case 6: {  // 4-byte keys {s16 value, s8 tangent, u8 time}; header {tangent scale, value scale, offset, time scale}
      const std::uint8_t* a = keys + 0xC + idx * 4;
      const std::uint8_t* b = a + 4;
      const float ts = bef32(keys), vs = bef32(keys + 4), off = bef32(keys + 8), tsc = bef32(keys + 0xC);
      const float ta = float(a[3]) * tsc;
      float tb = float(b[3]) * tsc;
      if (tb == ta) tb = ta + 1.0f;
      const float dt = tb - ta;
      const float s = (at.t - 1.0f - ta) * (1.0f / dt);
      return can_hermite(s, float(std::int16_t(be16(a))) * vs + off, float(std::int16_t(be16(b))) * vs + off,
                         float(std::int8_t(a[2])) * ts * dt, float(std::int8_t(b[2])) * ts * dt);
    }
    default:
      return 0.0f;
  }
}

// 80017EA0: one joint's local matrix, with its joint turn (null: none; flags at +0x31).
void can_joint(const CanFile& f, const std::uint8_t* curves, const std::uint8_t* cflags, int jf, const CanTime& at,
               const std::uint8_t* jrec, float s[3], const float* ps, M44 m, const NuJointTurn* turn = nullptr) {
  auto value = [&](int c) {
    const int type = std::int8_t(cflags[c]);
    return type == 0 ? bef32(curves + c * 4) : can_curve(f, curves + c * 4, at, type);
  };
  const int tf = turn ? turn->flags : 0;
  if (!(jf & 1) && !(tf & 1)) {
    identity(m);  // 8000DC10
  } else if (!(tf & 1)) {
    const float rx = value(3), ry = value(4), rz = value(5);
    NuMtxRotateXYZ(m, int(rx * 10430.378f), int(ry * 10430.378f), int(rz * 10430.378f));  // 8000EB24 (80190308)
  } else {
    // The joint's rotation (0 without flag 1, 80190304) + the turn's, clamped by axis.
    float r[3] = {0.0f, 0.0f, 0.0f};
    if (jf & 1) r[0] = value(3), r[1] = value(4), r[2] = value(5);
    for (int a = 0; a < 3; ++a) r[a] += turn->rot[a];
    NuMtxRotateXYZ(m, turn_angle(r[0], *turn, 0), turn_angle(r[1], *turn, 1), turn_angle(r[2], *turn, 2));
  }
  if (jf & 0x20) {
    float bind[4][4];
    read_nu(jrec, bind);
    mul33(m, m, bind);  // 8000EBC8
  }
  if (!(jf & 8) && !(tf & 4)) {
    s[0] = ps[0], s[1] = ps[1], s[2] = ps[2];
  } else {
    // (Without the joint's flag 8 but the turn's 4: 0 + the turn's scale.)
    if (jf & 8) s[0] = value(6), s[1] = value(7), s[2] = value(8);
    else s[0] = s[1] = s[2] = 0.0f;
    if (tf & 4)
      for (int a = 0; a < 3; ++a) s[a] += turn->scale[a];
    scale_rows(m, s);  // 8000EA94
    s[0] *= ps[0], s[1] *= ps[1], s[2] *= ps[2];
  }
  if (jf & 0x10) {
    float inv[3] = {0.0f, 0.0f, 0.0f};  // (any zero parent scale: all 0)
    if (ps[0] != 0.0f && ps[1] != 0.0f && ps[2] != 0.0f) inv[0] = 1.0f / ps[0], inv[1] = 1.0f / ps[1], inv[2] = 1.0f / ps[2];
    scale_columns(m, inv);  // 8000EA74
    s[0] *= inv[0], s[1] *= inv[1], s[2] *= inv[2];
  }
  float t[3] = {value(0), value(1), value(2)};
  if (tf & 2)
    for (int k = 0; k < 3; ++k) t[k] += turn->trans[k];
  for (int k = 0; k < 3; ++k) m[3][k] += t[k];  // 8000DEF0
  if (jrec[0x51] & 8) {  // 8000DF24 (+0x40 through the 3x3), then 8000DEF0(-(+0x40))
    const float p[3] = {bef32(jrec + 0x40), bef32(jrec + 0x44), bef32(jrec + 0x48)};
    for (int k = 0; k < 3; ++k) m[3][k] += p[0] * m[0][k] + p[1] * m[1][k] + p[2] * m[2][k];
    for (int k = 0; k < 3; ++k) m[3][k] -= p[k];
  }
  m[0][2] = -m[0][2];
  m[1][2] = -m[1][2];
  m[3][2] = -m[3][2];
  m[2][0] = -m[2][0];
  m[2][1] = -m[2][1];
  m[2][3] = -m[2][3];
}

// One file's channel c at a joint (as can_joint's value()).
struct CanJoint {
  const CanFile* f;
  const std::uint8_t* curves;
  const std::uint8_t* cflags;
  const CanTime* at;
  float value(int c) const {
    const int type = std::int8_t(cflags[c]);
    return type == 0 ? bef32(curves + c * 4) : can_curve(*f, curves + c * 4, *at, type);
  }
};

// 8001752C (80018E98 for joints past 0: no outs): one joint's local matrix blended from a toward b by w, with its
// joint turn (null: none).
void can_joint_blend(const CanJoint& a, int jfa, const CanJoint& b, int jfb, float w, const std::uint8_t* jrec,
                     float s[3], const float* ps, M44 m, const NuJointTurn* turn = nullptr) {
  const float keep = 1.0f - w;  // (801902E4)
  const int jf = jfa | jfb;
  const int tf = turn ? turn->flags : 0;
  if (!(jf & 1) && !(tf & 1)) {
    identity(m);  // 8000DC10
  } else {
    float ra[3], rb[3];
    for (int c = 0; c < 3; ++c) ra[c] = a.value(3 + c), rb[c] = b.value(3 + c);
    for (int c = 0; c < 3; ++c) {
      // The short way round: a first, then b against the new a (801902E8 pi, 801902EC 2 pi).
      ra[c] -= 3.14159274f < ra[c] - rb[c] ? 6.28318548f : 0.0f;
      rb[c] -= 3.14159274f < rb[c] - ra[c] ? 6.28318548f : 0.0f;
    }
    float r[3];
    for (int c = 0; c < 3; ++c) r[c] = ra[c] * keep + rb[c] * w;
    if (!(tf & 1)) {
      NuMtxRotateXYZ(m, int(r[0] * 10430.378f), int(r[1] * 10430.378f), int(r[2] * 10430.378f));  // 8000EB24
    } else {
      for (int c = 0; c < 3; ++c) r[c] += turn->rot[c];
      NuMtxRotateXYZ(m, turn_angle(r[0], *turn, 0), turn_angle(r[1], *turn, 1), turn_angle(r[2], *turn, 2));
    }
  }
  if (jf & 0x20) {
    float bind[4][4];
    read_nu(jrec, bind);
    mul33(m, m, bind);  // 8000EBC8
  }
  if (!(jf & 8) && !(tf & 4)) {
    s[0] = ps[0], s[1] = ps[1], s[2] = ps[2];
  } else {
    for (int c = 0; c < 3; ++c) s[c] = a.value(6 + c) * keep + b.value(6 + c) * w;
    if (tf & 4)
      for (int c = 0; c < 3; ++c) s[c] += turn->scale[c];
    scale_rows(m, s);  // 8000EA94
    s[0] *= ps[0], s[1] *= ps[1], s[2] *= ps[2];
  }
  if (jf & 0x10) {
    float inv[3] = {0.0f, 0.0f, 0.0f};  // (any zero parent scale: all 0)
    if (ps[0] != 0.0f && ps[1] != 0.0f && ps[2] != 0.0f) inv[0] = 1.0f / ps[0], inv[1] = 1.0f / ps[1], inv[2] = 1.0f / ps[2];
    scale_columns(m, inv);  // 8000EA74
    s[0] *= inv[0], s[1] *= inv[1], s[2] *= inv[2];
  }
  float t[3];
  for (int c = 0; c < 3; ++c) t[c] = keep * a.value(c) + w * b.value(c);
  if (tf & 2)
    for (int c = 0; c < 3; ++c) t[c] += turn->trans[c];
  for (int c = 0; c < 3; ++c) m[3][c] += t[c];  // 8000DEF0
  if (jrec[0x51] & 8) {  // 8000DF24 (+0x40 through the 3x3), then 8000DEF0(-(+0x40))
    const float p[3] = {bef32(jrec + 0x40), bef32(jrec + 0x44), bef32(jrec + 0x48)};
    for (int k = 0; k < 3; ++k) m[3][k] += p[0] * m[0][k] + p[1] * m[1][k] + p[2] * m[2][k];
    for (int k = 0; k < 3; ++k) m[3][k] -= p[k];
  }
  m[0][2] = -m[0][2];
  m[1][2] = -m[1][2];
  m[3][2] = -m[3][2];
  m[2][0] = -m[2][0];
  m[2][1] = -m[2][1];
  m[2][3] = -m[2][3];
}

}  // namespace

// 80016A98 + 800187F4: a format-2 animation inside a relocated cut file (pointers = file offsets) at time t, one
// node's matrix: 800187F4 is 80017EA0 without the bind rotation (0x20), the parent scale (0x10) and the pivot.
float NuAnimCutValue(const std::uint8_t* file, const std::uint8_t* anim, float t, int node, int c) {
  const CanFile f{file, 0};
  CanTime at;
  can_time(t, anim, at);  // 80016A98
  const int stride = std::int16_t(be16(anim + 6));
  const std::uint8_t* curves = f.ptr(anim + 0xC) + stride * node * 4;
  const int type = std::int8_t(f.ptr(anim + 0x10)[stride * node + c]);
  return type == 0 ? bef32(curves + c * 4) : can_curve(f, curves + c * 4, at, type);  // 80016E28
}

void NuAnimCutNode(const std::uint8_t* file, const std::uint8_t* anim, float t, int node, float m[4][4],
                   bool scale) {
  const CanFile f{file, 0};
  CanTime at;
  can_time(t, anim, at);  // 80016A98
  const int stride = std::int16_t(be16(anim + 6));
  const std::uint8_t* curves = f.ptr(anim + 0xC) + stride * node * 4;
  const std::uint8_t* cflags = f.ptr(anim + 0x10) + stride * node;
  const int jf = std::int8_t(f.ptr(anim + 0x14)[node]);
  auto value = [&](int c) {
    const int type = std::int8_t(cflags[c]);
    return type == 0 ? bef32(curves + c * 4) : can_curve(f, curves + c * 4, at, type);  // 80016E28
  };
  if (!(jf & 1)) {
    identity(m);  // 8000DC10
  } else {
    const float rx = value(3), ry = value(4), rz = value(5);
    NuMtxRotateXYZ(m, int(rx * 10430.378f), int(ry * 10430.378f), int(rz * 10430.378f));  // 8000EB24 (80190318)
  }
  if (scale && (jf & 8)) {
    float sc[3] = {value(6), value(7), value(8)};
    scale_rows(m, sc);  // 8000EA94
  }
  const float tr[3] = {value(0), value(1), value(2)};
  for (int k = 0; k < 3; ++k) m[3][k] += tr[k];  // 8000DEF0
  m[0][2] = -m[0][2];
  m[1][2] = -m[1][2];
  m[3][2] = -m[3][2];
  m[2][0] = -m[2][0];
  m[2][1] = -m[2][1];
  m[2][3] = -m[2][3];
}

namespace {
// The format-2 file view and anim record of a (a .can file's header, or a cut file's record).
bool can_of(const NuAnim& a, CanFile& f, const std::uint8_t*& anim) {
  if (a.ani4) return false;
  if (a.cut_anim) {
    f = CanFile{a.data, 0};
    anim = a.cut_anim;
    return true;
  }
  if (be32(a.data) != 2) return false;
  f = CanFile{a.data, be32(a.data + 4)};
  anim = f.at(be32(a.data + 8));
  return true;
}
}  // namespace

// ---- Morph-target (blend shape) weights of a .cbs format-2 animation, per drawn layer (80019634 / 800197B8).
// Each layer's weights go in a deformer block (80027378: n floats at +0x18); the per-layer list is a word array
// (80027D54). The port keeps the list itself in host memory (host pointers don't fit the pool's words); the pool
// is still taken for its accounting.
namespace {
std::vector<const float*> g_morph_list;  // (80027D54's words)

const float* const* morph_list(int n) {
  if (!NuRndrDeformerWeights(n)) return nullptr;
  // memset((n + 3) >> 2 bytes) in the original: only the first few entries cleared; a skipped (negative) layer's
  // entry is left as it was. The port's skipped entries are null.
  g_morph_list.assign(std::size_t(n), nullptr);
  return g_morph_list.data();
}

float morph_value(const CanFile& f, const std::uint8_t* anim, int k, const CanTime& at) {
  const std::uint8_t* curves = f.ptr(anim + 0xC);
  const int type = std::int8_t(f.ptr(anim + 0x10)[k]);
  return type == 0 ? bef32(curves + k * 4) : can_curve(f, curves + k * 4, at, type);  // 80016E28
}
}  // namespace

const float* const* NuAnimMorphWeights(const NuAnim* a, float t, int n, const short* layers) {  // 80019634
  CanFile f{nullptr, 0};
  const std::uint8_t* anim = nullptr;
  if (!a || n == 0 || !can_of(*a, f, anim)) return nullptr;
  CanTime at;
  can_time(t, anim, at);  // 80016A98
  if (!layers) n = 1;
  if (!morph_list(n)) return nullptr;
  const int nodes = std::int16_t(be16(anim + 4));  // 800215CC
  for (int i = 0; i < n; ++i) {
    const int set = layers ? layers[i] : 0;
    if (set < 0) continue;
    if (nodes <= set) {
      g_morph_list[std::size_t(i)] = static_cast<const float*>(NuRndrDeformerBlock(0));
      continue;
    }
    const int cnt = std::int16_t(be16(anim + 6));
    auto* block = static_cast<std::uint8_t*>(NuRndrDeformerBlock(cnt));
    g_morph_list[std::size_t(i)] = reinterpret_cast<const float*>(block);
    if (!block) continue;
    auto* out = reinterpret_cast<float*>(block + 0x18);
    for (int c = 0; c < cnt; ++c) out[c] = morph_value(f, anim, set * cnt + c, at);
  }
  return g_morph_list.data();
}

const float* const* NuAnimMorphBlend(const NuAnim* a, float ta, const NuAnim* b, float tb, float blend, int n,
                                     const short* layers) {  // 800197B8
  CanFile fa{nullptr, 0}, fb{nullptr, 0};
  const std::uint8_t* aa = nullptr;
  const std::uint8_t* ab = nullptr;
  if (a && !can_of(*a, fa, aa)) aa = nullptr;
  if (b && !can_of(*b, fb, ab)) ab = nullptr;
  if ((!aa && !ab) || n == 0) return nullptr;
  CanTime ata, atb;
  if (aa) can_time(ta, aa, ata);  // 80016A98
  if (ab) can_time(tb, ab, atb);
  if (!layers) n = 1;
  if (!morph_list(n)) return nullptr;
  for (int i = 0; i < n; ++i) {
    const int set = layers ? layers[i] : 0;
    if (set < 0) continue;
    const int na = aa && set < std::int16_t(be16(aa + 4)) ? std::int16_t(be16(aa + 6)) : 0;
    const int nb = ab && set < std::int16_t(be16(ab + 4)) ? std::int16_t(be16(ab + 6)) : 0;
    const int cnt = na < nb ? nb : na;
    auto* block = static_cast<std::uint8_t*>(NuRndrDeformerBlock(cnt));
    g_morph_list[std::size_t(i)] = reinterpret_cast<const float*>(block);
    if (!block) continue;
    auto* out = reinterpret_cast<float*>(block + 0x18);
    for (int c = 0; c < cnt; ++c) {
      const float va = c < na ? morph_value(fa, aa, set * na + c, ata) : 0.0f;
      const float vb = c < nb ? morph_value(fb, ab, set * nb + c, atb) : 0.0f;
      out[c] = vb * blend + va * (1.0f - blend);
    }
  }
  return g_morph_list.data();
}

NuAnim NuAnimCutView(const std::uint8_t* file, std::uint32_t anim_off) {
  NuAnim a;
  if (be32(file + anim_off) == kAni4) {  // (80019F08 by the magic: ANI4 goes to 80019248's ANI4 branch)
    a.data = file + anim_off;
    a.base = anim_off;
    a.ani4 = true;
    return a;
  }
  a.data = file;
  a.cut_anim = file + anim_off;
  return a;
}

int NuAnimCutCurves(const std::uint8_t* file, const std::uint8_t* anim, float t, float* values, int n,
                    int* joint_flags) {
  const CanFile f{file, 0};
  CanTime at;
  can_time(t, anim, at);  // 80016A98
  const int count = std::int16_t(be16(anim + 6));
  const std::uint8_t* curves = f.ptr(anim + 0xC);
  const std::uint8_t* cflags = f.ptr(anim + 0x10);
  if (joint_flags) *joint_flags = std::int8_t(f.ptr(anim + 0x14)[0]);
  for (int c = 0; c < n && c < count; ++c) {
    const int type = std::int8_t(cflags[c]);
    values[c] = type == 0 ? bef32(curves + c * 4) : can_curve(f, curves + c * 4, at, type);  // 80016E28
  }
  return count;
}

bool NuAnimPoseCan(const NuHGobj& hg, const NuAnim& a, float t, float (*joint)[4][4], const NuJointTurn* turns,
                   int nturns) {  // 80016A98 + 80019248
  CanFile f{nullptr, 0};
  const std::uint8_t* anim = nullptr;
  if (!can_of(a, f, anim)) return false;
  CanTime at;
  can_time(t, anim, at);
  const int njoints = std::int16_t(be16(anim + 4));
  const int stride = std::int16_t(be16(anim + 6));
  const std::uint8_t* entries = f.ptr(anim + 0xC);
  const std::uint8_t* cflags = f.ptr(anim + 0x10);
  const std::uint8_t* jflags = f.ptr(anim + 0x14);
  float scale[256][3];
  scale[255][0] = scale[255][1] = scale[255][2] = 1.0f;  // (801903E4)
  const NuJointTurn* tab[256];
  turn_table(hg, turns, nturns, tab);
  for (int i = 0; i < hg.njoints; ++i) {
    if (i >= njoints) {
      identity(joint[i]);
      continue;
    }
    const std::uint8_t* jrec = hg.joints + i * 0x60;
    const int parent = jrec[0x50];
    const int jf = std::int8_t(jflags[i]);
    float m[4][4];
    can_joint(f, entries + stride * i * 4, cflags + stride * i, jf, at, jrec, scale[i], scale[parent], m, tab[i]);
    if (parent == 0xFF) {
      if (jf & 0x40) scale[i][0] = scale[i][1] = scale[i][2] = 1.0f;
      std::memcpy(joint[i], m, sizeof m);
    } else {
      NuMtxMul(joint[i], m, joint[parent]);
    }
  }
  return true;
}

bool NuAnimPoseBlend(const NuHGobj& hg, const NuAnim& a, float ta, const NuAnim& b, float tb, float w,
                     float (*joint)[4][4], const NuJointTurn* turns, int nturns) {  // 80019F30 -> 80019A54
  if (a.ani4) {  // (80019A54 tests only a's magic)
    if (!b.ani4) return false;
    // 8001BD70(ta, 0, buffer, a, plain, first 0, hg) then 8001BD70(tb, w, buffer, b, blend, first 0, hg): both
    // at time - 1 (801905DC) into one buffer; 8001AF8C (the joint turns); 8001B7E8.
    thread_local std::vector<NuAnimKey> keys;
    NuAnimDecode(a, ta - 1.0f, hg.njoints, 0, keys);
    NuAnimDecodeBlend(b, tb - 1.0f, w, hg.njoints, 0, keys);
    if (nturns) turn_keys(hg, turns, nturns, keys);
    compose_blend(hg, a, b, keys, joint);
    return true;
  }
  CanFile fa{nullptr, 0}, fb{nullptr, 0};
  const std::uint8_t* aa = nullptr;
  const std::uint8_t* ab = nullptr;
  if (!can_of(a, fa, aa) || !can_of(b, fb, ab)) return false;
  CanTime ata, atb;
  can_time(ta, aa, ata);  // 80016A98 x 2
  can_time(tb, ab, atb);
  const int na = std::int16_t(be16(aa + 4)), nb = std::int16_t(be16(ab + 4));
  const int sa = std::int16_t(be16(aa + 6)), sb = std::int16_t(be16(ab + 6));
  float scale[256][3];
  scale[255][0] = scale[255][1] = scale[255][2] = 1.0f;  // (80190408)
  const NuJointTurn* tab[256];
  turn_table(hg, turns, nturns, tab);
  for (int i = 0; i < hg.njoints; ++i) {
    if (i >= na || i >= nb) {
      identity(joint[i]);
      continue;
    }
    const std::uint8_t* jrec = hg.joints + i * 0x60;
    const int parent = jrec[0x50];
    const CanJoint ja{&fa, fa.ptr(aa + 0xC) + sa * i * 4, fa.ptr(aa + 0x10) + sa * i, &ata};
    const CanJoint jb{&fb, fb.ptr(ab + 0xC) + sb * i * 4, fb.ptr(ab + 0x10) + sb * i, &atb};
    const int jfa = std::int8_t(fa.ptr(aa + 0x14)[i]), jfb = std::int8_t(fb.ptr(ab + 0x14)[i]);
    float m[4][4];
    can_joint_blend(ja, jfa, jb, jfb, w, jrec, scale[i], scale[parent], m, tab[i]);
    if (parent == 0xFF) {
      if (jfa & 0x40) scale[i][0] = scale[i][1] = scale[i][2] = 1.0f;  // (a's flags only)
      std::memcpy(joint[i], m, sizeof m);
    } else {
      NuMtxMul(joint[i], m, joint[parent]);
    }
  }
  return true;
}


bool NuAnimRootOut(const NuHGobj& hg, const NuAnim& a, float t, float out[3]) {
  // 80019248's callback argument: zeros (801B0ECC..D4 / 801903E4) until joint 0 is composed.
  out[0] = out[1] = out[2] = 0.0f;
  if (a.ani4) {
    // 8001B22C: joint 0's key translation as (x, y, -z) when its flags have 2; the callback runs on joint 0 only.
    int n = hg.njoints;
    if (u16(a.data + 4) < n) n = u16(a.data + 4);
    if (n <= 0) return false;
    const std::uint8_t* flags = a.At(be32(a.data + 0x34));
    if (flags[0] & 2) {
      thread_local std::vector<NuAnimKey> keys;
      NuAnimDecode(a, t - 1.0f, 1, 0, keys);
      out[0] = keys[0].t[0], out[1] = keys[0].t[1], out[2] = -keys[0].t[2];
    }
    return true;
  }
  // Format 2: 80017EA0's 10th argument for joint 0 = its translation channels (x, y, -z), before any joint turn.
  CanFile f{nullptr, 0};
  const std::uint8_t* anim = nullptr;
  if (!can_of(a, f, anim)) return false;
  if (hg.njoints <= 0 || std::int16_t(be16(anim + 4)) <= 0) return false;
  CanTime at;
  can_time(t, anim, at);
  CanJoint j{&f, f.ptr(anim + 0xC), f.ptr(anim + 0x10), &at};
  out[0] = j.value(0), out[1] = j.value(1), out[2] = -j.value(2);
  return true;
}
// ---- 80020788: a cut file's ANI4 animation (the relocated header pointers are file offsets) ----

bool g_cut_ani4_end = false;  // DAT_80407CC8

namespace {

struct Ani4Rd {
  const std::uint8_t* f;
  std::size_t n;
  std::uint32_t u32(std::uint32_t o) const { return o <= n && 4 <= n - o ? be32(f + o) : 0u; }
  std::uint32_t u16(std::uint32_t o) const { return o <= n && 2 <= n - o ? be16(f + o) : 0u; }
  std::uint32_t u8(std::uint32_t o) const { return o < n ? f[o] : 0u; }
  float flt(std::uint32_t o) const {
    const std::uint32_t v = u32(o);
    float r;
    std::memcpy(&r, &v, 4);
    return r;
  }
};

// 80020478(frac, row, sub, stride, pair): a code-7 channel. The row's 8 bytes as u16 u[0..3]: u[0] the block's start
// value A, the next row's u[0] its end B; four 12-bit keys (u[1..3] & 0xFFF, the fourth from their top nibbles), / 4095
// (DAT_80190BC0) the fraction of B - A. Sub 3 runs into the next block (its key 0, and its end C two rows on).
// Another sub: DAT_80190BB4 (0). Every a x b + c here is one fused fmadds on the Gekko (std::fmaf): rounded
// separately, an on channel's 1.0 came out just below it and truncated to 0.
float ani4_code7(const Ani4Rd& r, float frac, std::uint32_t row, std::uint32_t sub, std::uint32_t stride,
                 std::uint32_t pair) {
  const int u0 = int(r.u16(row)), u1 = int(r.u16(row + 2)), u2 = int(r.u16(row + 4)), u3 = int(r.u16(row + 6));
  const int b = int(r.u16(row + stride));
  const int k3 = (u1 >> 12) | ((u2 >> 8) & 0xF0) | ((u3 >> 4) & 0xF00);
  const float s = r.flt(pair), o = r.flt(pair + 4);
  int lo, hi;
  switch (sub) {
    case 0: lo = u1 & 0xFFF, hi = u2 & 0xFFF; break;
    case 1: lo = u2 & 0xFFF, hi = u3 & 0xFFF; break;
    case 2: lo = u3 & 0xFFF, hi = k3; break;
    case 3: {
      const float v0 = float(b - u0) * float(k3) / 4095.0f + float(u0);  // (fmuls, fdivs, fadds)
      const int c = int(r.u16(row + stride * 2));
      const float v1 = float(c - b) * float(int(r.u16(row + stride + 2)) & 0xFFF) / 4095.0f + float(b);
      return std::fmaf(std::fmaf(v1 - v0, frac, v0), s, o);
    }
    default: return 0.0f;
  }
  const float key = std::fmaf(float(hi - lo), frac, float(lo)) / 4095.0f;
  return std::fmaf(std::fmaf(float(b - u0), key, float(u0)), s, o);
}

}  // namespace

int NuAnimCutAni4(const std::uint8_t* file, std::size_t size, std::uint32_t a, float t, int joint, float* out,
                  int max_out) {
  const Ani4Rd r{file, size};
  const std::uint32_t nch = r.u16(a + 0xC);
  // The frame: (t - start) x (frames - 1) / (length - 1), at least 0, below frames - 1 (frames - 1.0001); one frame: 0.
  // At a cut's finish (DAT_80407CC8) with an end extra (+0x10): frames + extra - 4.
  float f = 0.0f;
  const std::uint32_t frames = r.u16(a + 6);
  if (!g_cut_ani4_end || r.u8(a + 0x10) == 0) {
    if (frames != 1) {
      const float last = float(int(frames) - 1);
      f = ((t - float(int(r.u16(a + 0xE)))) * last) / float(int(r.u16(a + 0xA)) - 1);
      if (f < 0.0f) f = 0.0f;
      if (last <= f) f = float(frames) - 1.0001f;
    }
  } else {
    f = float(int(frames + r.u8(a + 0x10)) - 4);
  }
  const int k = int(f);
  const float base = float(k);
  const std::uint32_t sub = std::uint32_t(k) & 3;
  const std::uint32_t stride = r.u16(a + 8);
  std::uint32_t types = r.u32(a + 0x2C);
  const std::uint32_t consts = r.u32(a + 0x28);
  std::uint32_t pairs = r.u32(a + 0x24);
  std::uint32_t flags = types + nch * r.u16(a + 4) * 2;  // one byte per channel after the codes
  std::uint32_t row = r.u32(a + 0x30) + std::uint32_t((k < 0 ? k + 3 : k) >> 2) * stride;
  static const std::uint8_t kSize[16] = {3, 4, 4, 3, 4, 3, 4, 8};  // 80190B7C
  for (int j = 0; j < joint; ++j)
    for (std::uint32_t c = 0; c < nch; ++c) {
      const std::uint32_t ty = r.u16(types);
      ++flags, types += 2;
      if (ty < 0x10) pairs += 8, row += kSize[ty];
    }
  int w = 0;
  for (std::uint32_t c = 0; c < nch; ++c, ++flags) {
    // A channel whose flag byte has bit 0 (read as the u16 & 0x100) holds its key: no fraction.
    const float frac = (r.u8(flags) & 1) ? 0.0f : f - base;
    const std::uint32_t ty = r.u16(types);
    types += 2;
    float v;
    if (ty == 6) {
      // Code 6: the row's low byte the block's start, the next row's its end; three 6-bit keys / 63 above it.
      const std::uint32_t w0 = r.u32(row), keys = w0 >> 8;
      const float fj = float((keys >> (sub * 6)) & 0x3F) / 63.0f;
      const float up = float(r.u32(row + stride) & 0xFF), lo = float(w0 & 0xFF);
      const float v0 = std::fmaf(up - lo, fj, lo);
      const float s = r.flt(pairs), o = r.flt(pairs + 4);
      if (sub < 3) {
        const float fn = float((keys >> ((sub + 1) * 6)) & 0x3F) / 63.0f;
        v = std::fmaf(std::fmaf(up - lo, std::fmaf(fn - fj, frac, fj), lo), s, o);
      } else {
        const float kn = float((r.u32(row + stride) >> 8) & 0x3F) / 63.0f;
        const float nx = float(r.u32(row + stride * 2) & 0xFF);
        const float v1 = std::fmaf(nx - up, kn, up);
        v = std::fmaf(std::fmaf(v1 - v0, frac, v0), s, o);
      }
      row += 4, pairs += 8;
    } else if (ty == 7) {
      v = ani4_code7(r, frac, row, sub, stride, pairs);
      row += 8, pairs += 8;
    } else {
      // A constant: u16 [code - 0x10] x +0x20 + +0x1C (the row and the pairs stay).
      v = std::fmaf(float(r.u16(consts + (ty - 0x10) * 2)), r.flt(a + 0x20), r.flt(a + 0x1C));
    }
    static const bool trace = std::getenv("LSW_TRACE_ANI4_CODES") != nullptr;  // (not in the original)
    if (trace)
      std::fprintf(stderr, "[ani4 code] anim 0x%X joint %d channel %u: code 0x%X%s -> %.9g%c", a, joint, c, ty,
                   ty >= 0x10 ? " (constant)" : "", v, 10);
    if (w < max_out) out[w++] = v;
  }
  return int(nch);
}

}  // namespace lsw
