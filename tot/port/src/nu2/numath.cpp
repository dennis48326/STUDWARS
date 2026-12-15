// nu2api numath (port). See numath.hpp.
#include "nu2/numath.hpp"

#include <cstring>

namespace tot {

namespace {

const std::uint8_t kAtanTable[] = {  // LSW1 801B0AC8: 513 big-endian u16
#include "nu2/numath_atan.inc"
};
std::uint32_t atan_at(int i) { return std::uint32_t(kAtanTable[i * 2] << 8 | kAtanTable[i * 2 + 1]); }

// The table index (int)((float)(a x 512) / b): a <= b, both >= 0.
int atan_index(float a, float b) { return int(double(float(double(a) * 512.0)) / double(b)); }

}  // namespace

float NuSin(std::uint32_t angle) {  // 8011B8E0 (constants LSW1 8018E720..)
  float x = float(int(angle & 0xFFFF)) * 9.58738019107841e-05f;
  float sign = 1.0f;
  if (3.1415927410125732f < x) x -= 3.1415927410125732f, sign = -1.0f;
  if (1.5707963705062866f < x) x = 3.1415927410125732f - x;
  const float x2 = x * x;
  return (((((x2 * -2.3900000201138027e-08f + 2.7526000394573202e-06f) * x2 - 0.00019840900495182723f) * x2 +
            0.008333331905305386f) * x2 - 0.1666666716337204f) * x2 + 1.0f) * x * sign;
}

float NuCos(std::uint32_t angle) {  // 8011B9A4 (constants LSW1 8018E750..)
  float x = float(int(angle & 0xFFFF)) * 9.58738019107841e-05f;
  if (3.1415927410125732f < x) x = 6.2831854820251465f - x;
  float sign = 1.0f;
  if (1.5707963705062866f < x) x = 3.1415927410125732f - x, sign = -1.0f;
  x = x * x;
  return (((((x * -2.605000020139414e-07f + 2.476090048730839e-05f) * x - 0.001388839678838849f) * x +
            0.04166664183139801f) * x - 0.5f) * x + 1.0f) * sign;
}

std::uint32_t NuAtan2D(float x, float z) {  // 8011B3A8
  if (x == 0.0f) return z < 0.0f ? 0x8000 : 0;
  if (z == 0.0f) return x < 0.0f ? 0xC000 : 0x4000;
  // The first octant from the table, then mirrored into the quadrant.
  const auto oct = [](float a, float b) {  // a, b >= 0
    return (a <= b ? atan_at(atan_index(a, b)) : 0x4000 - atan_at(atan_index(b, a))) & 0xFFFF;
  };
  if (x >= 0.0f) {
    if (z >= 0.0f) return oct(x, z);
    return (0x8000 - oct(x, -z)) & 0xFFFF;
  }
  if (z >= 0.0f) return (0u - oct(-x, z)) & 0xFFFF;
  return (0x8000 + oct(-x, -z)) & 0xFFFF;
}

void NuMtxRotateY(float m[4][4], std::uint32_t angle) {  // 8011E8CC
  const float c = NuCos(angle), s = NuSin(angle);
  for (int r = 0; r < 4; ++r) {
    const float x = m[r][0], z = m[r][2];
    m[r][2] = z * c - x * s;
    m[r][0] = x * c + z * s;
  }
}

void NuMtxRotateX(float m[4][4], std::uint32_t angle) {  // 8011E75C
  const float c = NuCos(angle), s = NuSin(angle);
  for (int r = 0; r < 4; ++r) {
    const float y = m[r][1], z = m[r][2];
    m[r][2] = z * c + y * s;
    m[r][1] = y * c - z * s;
  }
}

void NuMtxRotateZ(float m[4][4], std::uint32_t angle) {  // 8011EA4C
  const float c = NuCos(angle), s = NuSin(angle);
  for (int r = 0; r < 4; ++r) {
    const float x = m[r][0], y = m[r][1];
    m[r][1] = y * c + x * s;
    m[r][0] = x * c - y * s;
  }
}

namespace {
std::uint32_t g_seed = 0;
}

void NuRandSeed(std::uint32_t seed) { g_seed = seed; }  // 8011C560

float NuRand01() {  // 8011C490
  g_seed = g_seed * 0x19660Du + 0x3C6EF35Fu;
  const std::uint32_t bits = (g_seed & 0x7FFFFFu) | 0x3F800000u;
  float f;
  std::memcpy(&f, &bits, 4);
  return f - 1.0f;
}

}  // namespace tot
