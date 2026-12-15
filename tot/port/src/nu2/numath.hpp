// nu2api numath: angles and trigonometry (port). Angles are u16: 0x10000 = one turn, 0 = +z, 0x4000 = +x.
#pragma once
#include <cstdint>

namespace tot {

float NuSin(std::uint32_t angle);  // 8011B8E0: polynomial over the u16 angle
float NuCos(std::uint32_t angle);  // 8011B9A4
// 8011B3A8: the angle of (x, z) from +z toward +x (the arctangent table LSW1 801B0AC8, 513 entries).
std::uint32_t NuAtan2D(float x, float z);
// 8011E8CC: m = m x RotY(angle) (Nu row-vector matrix; x' = x c + z s, z' = z c - x s per row).
void NuMtxRotateY(float m[4][4], std::uint32_t angle);
// 8011E75C: m = m x RotX(angle) (per row: y' = y c - z s, z' = z c + y s).
void NuMtxRotateX(float m[4][4], std::uint32_t angle);
// 8011EA4C: m = m x RotZ(angle) (per row: x' = x c - y s, y' = y c + x s).
void NuMtxRotateZ(float m[4][4], std::uint32_t angle);

// 8011C560: the shared random sequence's seed (DAT_80407xxx in LSW1 8000C108); 8011C490: its next value in [0, 1)
// (seed = seed x 0x19660D + 0x3C6EF35F, the top 23 bits as a float's mantissa).
void NuRandSeed(std::uint32_t seed);
float NuRand01();

}  // namespace tot
