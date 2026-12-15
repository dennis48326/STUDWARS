// Console library functions for the decompiles compiled over emulated memory (terrain_dec.inc,
// socksys_dec.inc): nu2api numath / nustring, the scratch stack, the C library calls they make. Each is
// the original's behaviour (address noted), on console memory (gcmem.hpp).
#pragma once

#include "game/gcmem.hpp"
#include "nu2/numath.hpp"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

namespace lsw::gc {

using uint = unsigned int;
using ushort = unsigned short;
using byte = unsigned char;
using longlong = long long;
using ulonglong = unsigned long long;

// ---- Math (nu2api numath)

// 8000ECA4: square root (frsqrte + 4 Newton steps, x x); 0 for 0, NaN below.
inline double fn_8000ECA4(double x) {
  if (x <= 0.0) return x == 0.0 ? 0.0 : std::numeric_limits<float>::quiet_NaN();
  return static_cast<float>(std::sqrt(x));
}
inline double fn_8000ED40(double x) { return 0.0 <= x ? x : -x; }  // 8000ED40: fabs
inline double fn_8000ED58(double a, double b) {                     // 8000ED58: a / b, 0 when either is 0
  if (b != 0.0 && a != 0.0) return static_cast<float>(a / b);
  return 0.0;
}
inline double fn_8000B080(uint a) { return NuSin(a); }
inline double fn_8000B144(uint a) { return NuCos(a); }

// 8000A9F0: the first-octant angle of (a, b), interpolated in the arctangent table 801B0AC8.
inline uint fn_8000A9F0(double a, double b) {
  const auto tab = [](uint i) { return static_cast<int>(load<ushort>(0x801B0AC8u + i * 2)); };
  const float k = load<float>(0x8018E628u);  // 512
  float f;
  if (a <= b) {
    if (a == b) return static_cast<uint>(tab(static_cast<uint>(static_cast<int>(static_cast<double>(static_cast<float>(a * k)) / b))));
    const double t = static_cast<double>(static_cast<float>(a * k)) / b;
    const uint i = static_cast<uint>(t);
    const float fr = static_cast<float>(t) - static_cast<float>(static_cast<double>(static_cast<int>(i)));
    f = static_cast<float>(tab(i)) * (1.0f - fr) + static_cast<float>(tab(i + 1)) * fr;
  } else {
    const double t = static_cast<double>(static_cast<float>(b * k)) / a;
    const uint i = static_cast<uint>(t);
    const float fr = static_cast<float>(t) - static_cast<float>(static_cast<double>(static_cast<int>(i)));
    f = static_cast<float>(0x4000 - tab(i)) * (1.0f - fr) + static_cast<float>(0x4000 - tab(i + 1)) * fr;
  }
  return static_cast<uint>(static_cast<int>(f)) & 0xFFFF;
}
// 8000AE18: the angle of (x, z) by quadrant (not masked to 16 bits).
inline int fn_8000AE18(double x, double z) {
  if (x == 0.0) return z < 0.0 ? 0x8000 : 0;
  if (z == 0.0) return x < 0.0 ? 0xC000 : 0x4000;
  if (x < 0.0) {
    if (z < 0.0) return static_cast<int>(fn_8000A9F0(-x, -z)) + 0x8000;
    return -static_cast<int>(fn_8000A9F0(-x, z));
  }
  if (z < 0.0) return 0x8000 - static_cast<int>(fn_8000A9F0(x, -z));
  return static_cast<int>(fn_8000A9F0(x, z));
}
// 8000ABDC: the angle of (x, z), table 801B0AC8 without interpolation (index = (float)(small x 512) / big,
// 8018E64C = 512; 8018E648 = 0). Quadrants as written: x 0 -> 0 / 0x8000, z 0 -> 0x4000 / 0xC000.
inline uint fn_8000ABDC(double x, double z) {
  const double zero = load<float>(0x8018E648u);
  const double k = load<float>(0x8018E64Cu);
  const auto tab = [](int i) { return static_cast<uint>(load<ushort>(0x801B0AC8u + static_cast<uint>(i) * 2)); };
  const auto oct = [&](double a, double b) -> uint {  // a, b >= 0
    if (a <= b) return tab(static_cast<int>(static_cast<double>(static_cast<float>(a * k)) / b));
    return 0x4000 - tab(static_cast<int>(static_cast<double>(static_cast<float>(b * k)) / a));
  };
  if (x == zero) return z < zero ? 0x8000u : 0u;
  if (z == zero) return zero > x ? 0xC000u : 0x4000u;
  if (zero <= x) {
    if (zero <= z) return oct(x, z) & 0xFFFF;
    return 0x8000 - (oct(x, -z) & 0xFFFF);
  }
  if (zero <= z) return 0u - (oct(-x, z) & 0xFFFF);
  return (oct(-x, -z) & 0xFFFF) + 0x8000;
}

// 8000EDD4 / 8000EDF8: out = a + b / a - b (3-vectors). 8000CA1C: out = v x s. 8000CA78: a . b.
inline void fn_8000EDD4(P<float> o, P<float> a, P<float> b) {
  const float y = a[1] + b[1], z = a[2] + b[2];
  o[0] = a[0] + b[0], o[1] = y, o[2] = z;
}
inline void fn_8000EDF8(P<float> o, P<float> a, P<float> b) {
  const float y = a[1] - b[1], z = a[2] - b[2];
  o[0] = a[0] - b[0], o[1] = y, o[2] = z;
}
inline void fn_8000CA1C(double s, P<float> o, P<float> v) {
  o[0] = static_cast<float>(static_cast<double>(v[0]) * s);
  o[1] = static_cast<float>(static_cast<double>(v[1]) * s);
  o[2] = static_cast<float>(static_cast<double>(v[2]) * s);
}
inline double fn_8000CA78(P<float> a, P<float> b) { return a[2] * b[2] + a[0] * b[0] + a[1] * b[1]; }
// 8000EE58: v . v.
inline double fn_8000EE58(P<float> v) { return v[2] * v[2] + v[0] * v[0] + v[1] * v[1]; }
// 8000CB50: |v|. 8000CD08: |a - b|^2 (difference into d when given). 8000CCA4: |a - b|.
inline double fn_8000CB50(P<float> v) { return fn_8000ECA4(fn_8000EE58(v)); }
inline double fn_8000CD08(P<float> a, P<float> b, P<float> d) {
  float t[3];
  if (d.a == 0) {
    const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    t[0] = x, t[1] = y, t[2] = z;
    return t[2] * t[2] + t[0] * t[0] + t[1] * t[1];
  }
  fn_8000EDF8(d, a, b);
  return fn_8000EE58(d);
}
inline double fn_8000CCA4(P<float> a, P<float> b, P<float> d) { return fn_8000ECA4(fn_8000CD08(a, b, d)); }
// 8000C844 / 8000C8BC: v turned about x / y by a 16-bit angle.
inline void fn_8000C844(P<float> o, P<float> v, uint a) {
  const double c = fn_8000B144(a), s = fn_8000B080(a);
  const float y = v[1];
  const float z = v[2];
  o[0] = v[0];
  o[1] = static_cast<float>(y * c - static_cast<double>(static_cast<float>(z * s)));
  o[2] = static_cast<float>(y * s + static_cast<double>(static_cast<float>(z * c)));
}
inline void fn_8000C8BC(P<float> o, P<float> v, uint a) {
  const double c = fn_8000B144(a), s = fn_8000B080(a);
  const float x = v[0];
  o[0] = static_cast<float>(x * c + static_cast<double>(static_cast<float>(v[2] * s)));
  o[1] = v[1];
  o[2] = static_cast<float>(v[2] * c - static_cast<double>(static_cast<float>(x * s)));
}
// 8000EE1C: out = a x b (cross product).
inline void fn_8000EE1C(P<float> o, P<float> a, P<float> b) {
  const float ax = a[0], ay = a[1], az = a[2], bx = b[0], by = b[1], bz = b[2];
  o[0] = ay * bz - by * az;
  o[1] = az * bx - bz * ax;
  o[2] = ax * by - bx * ay;
}
// 8000CB74: out = normalised v (unchanged when |v| <= the threshold 8018EF44).
inline void fn_8000CB74(P<float> o, P<float> v) {
  const double l = fn_8000ECA4(static_cast<double>(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
  double s = load<float>(0x8018EF44u);
  if (s < l) s = static_cast<float>(static_cast<double>(load<float>(0x8018EF48u)) / l);
  o[0] = static_cast<float>(static_cast<double>(v[0]) * s);
  o[1] = static_cast<float>(static_cast<double>(v[1]) * s);
  o[2] = static_cast<float>(static_cast<double>(v[2]) * s);
}
// 8000CBF4(n, a, b, c): the unit normal (a - c) x (a - b), normalised with 8018EF4C / 8018EF50 (Ghidra
// dropped the first 8000EDF8's operands: r4 = a, r5 = b).
inline void fn_8000CBF4(P<float> n, P<float> a, P<float> b, P<float> c) {
  float d1[3] = {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
  float d2[3] = {a[0] - c[0], a[1] - c[1], a[2] - c[2]};
  const float x = d2[1] * d1[2] - d1[1] * d2[2];
  const float y = d2[2] * d1[0] - d1[2] * d2[0];
  const float z = d2[0] * d1[1] - d1[0] * d2[1];
  n[0] = x, n[1] = y, n[2] = z;
  const double l = fn_8000ECA4(static_cast<double>(z * z + x * x + y * y));
  double s = load<float>(0x8018EF4Cu);
  if (s < l) s = static_cast<float>(static_cast<double>(load<float>(0x8018EF50u)) / l);
  n[0] = static_cast<float>(n[0] * s), n[1] = static_cast<float>(n[1] * s), n[2] = static_cast<float>(n[2] * s);
}

// ---- Strings (nu2api nustring)

// 80008074: toupper for a-z. 80007CA8: case-folded strstr (0 when the haystack is empty). 80007BFC: strlen.
// 80007B6C: strcpy (0 -> empty), returns the length copied with the 0. 80007FF8: atoi ('-' once).
// 800077E8: atof (sign, digits, '.' digits; 8018D8EC = 10).
inline int nustring_80008074(int c) { return (unsigned)(c - 'a') < 26 ? c - 0x20 : c; }
inline uint nustring_80007CA8(P<char> s, P<char> pat) {
  uint p = s.a;
  for (char c = load<char>(p); c != 0; c = load<char>(++p)) {
    uint a = p, b = pat.a;
    for (;;) {
      if (load<char>(b) == 0) return p;
      if (load<char>(a) == 0) break;
      if (nustring_80008074(load<char>(a)) != nustring_80008074(load<char>(b))) break;
      ++a, ++b;
    }
    if (load<char>(b) == 0) return p;
  }
  return 0;
}
inline int nustring_80007BFC(P<char> s) {
  int n = 0;
  while (load<char>(s.a + n) != 0) ++n;
  return n;
}
inline int nustring_80007B6C(P<char> d, P<char> s) {
  if (s.a == 0) {
    store<char>(d.a, 0);
    return 0;
  }
  int n = 0;
  char c;
  do {
    c = load<char>(s.a + n);
    store<char>(d.a + n, c);
    ++n;
  } while (c != 0);
  return n;
}
inline int nustring_80007FF8(P<char> s) {
  uint p = s.a;
  int c = load<char>(p++), sign = 0, v = 0;
  if (c == '-') sign = -1, c = load<char>(p++);
  while (static_cast<uint>(c - '0') < 10) v = v * 10 + c - '0', c = load<char>(p++);
  return sign ? v * sign : v;
}
inline double fn_800077E8(P<char> s) {
  uint p = s.a;
  int c = load<signed char>(p++);
  float v = load<float>(0x8018D8E0u), scale = load<float>(0x8018D8E4u);  // (0, 1)
  const float ten = load<float>(0x8018D8ECu);
  if (c == '-') scale = load<float>(0x8018D8E8u), c = load<signed char>(p++);  // (-1)
  while ((static_cast<uint>(c - '0') & 0xFF) < 10) v = v * ten + static_cast<float>(c - '0'), c = load<signed char>(p++);
  if (c == '.') {
    c = load<signed char>(p);
    while ((static_cast<uint>(c - '0') & 0xFF) < 10) ++p, scale = scale * ten, v = v * ten + static_cast<float>(c - '0'), c = load<signed char>(p);
  }
  return v / scale;
}

// ---- Memory and the C library

// 80039D30 / 80039D64: the scratch stack (PTR_DAT_80408120): push n bytes (rounded to 4) with a back link.
inline uint fn_80039D30(int n) {
  const uint size = (static_cast<uint>(n) + 3u) & ~3u;
  const uint top = load<uint>(0x80408120u);
  const uint base = (top + 3u) & ~3u;
  store<uint>(base + size, top);
  store<uint>(0x80408120u, base + size + 4);
  return base;
}
inline void fn_80039D64() { store<uint>(0x80408120u, load<uint>(load<uint>(0x80408120u) - 4)); }
inline U4 fn_80039D28() { return 0; }

// 80006F74 (numem malloc) stand-in: the emulated heap.
inline int numem_80006F74(int size, int, int) { return static_cast<int>(Alloc(static_cast<uint>(size))); }

// 80155D54 memset, 80155FB4 strcpy, 80155E7C strcat on console memory.
inline void FUN_80155d54(uint dst, int v, uint n) { std::memset(host(dst, n ? n : 1), v, n); }
inline void FUN_80155fb4(P<byte> dst, P<byte> src) {
  int i = 0;
  do dst[i] = static_cast<byte>(src[i]); while (src[i++] != 0);
}
inline void FUN_80155e7c(P<byte> dst, P<byte> src) {
  int n = 0;
  while (dst[n] != 0) ++n;
  FUN_80155fb4(dst + n, src);
}

// 8000DC10: the identity matrix (801B0F08).
inline void fn_8000DC10(P<U4> m) {
  for (uint i = 0; i < 16; ++i) store<uint>(m.a + i * 4, load<uint>(0x801B0F08u + i * 4));
}

// The int -> float idiom: (double)CONCAT44(0x43300000, x) is the double whose low word is x.
inline double CONCAT44(uint hi, uint lo) {
  const unsigned long long b = (static_cast<unsigned long long>(hi) << 32) | lo;
  double d;
  std::memcpy(&d, &b, 8);
  return d;
}

// A register Ghidra typed float that holds a pointer: the bits move unchanged.
inline float ibits(int i) { float f; std::memcpy(&f, &i, 4); return f; }
inline int fbits(float f) { int i; std::memcpy(&i, &f, 4); return i; }

}  // namespace lsw::gc
