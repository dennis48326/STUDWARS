// nu2api numath: angles and trigonometry (port). Angles are u16: 0x10000 = one turn, 0 = +z, 0x4000 = +x.
#pragma once
#include <cstdint>

namespace lsw {

float NuSin(std::uint32_t angle);  // 8000B080: polynomial over the u16 angle
float NuCos(std::uint32_t angle);  // 8000B144
// 8000ABDC: the angle of (x, z) from +z toward +x (the arctangent table 801B0AC8, 513 entries).
std::uint32_t NuAtan2D(float x, float z);
// 8000E3C0: m = m x RotY(angle) (Nu row-vector matrix; x' = x c + z s, z' = z c - x s per row).
void NuMtxRotateY(float m[4][4], std::uint32_t angle);
// 8000E250: m = m x RotX(angle) (per row: y' = y c - z s, z' = z c + y s).
void NuMtxRotateX(float m[4][4], std::uint32_t angle);
// 8000E540: m = m x RotZ(angle) (per row: x' = x c - y s, y' = y c + x s).
void NuMtxRotateZ(float m[4][4], std::uint32_t angle);

}  // namespace lsw
