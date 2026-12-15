// nu2api nu3d/ngc/ngc_mtl.c + nutex.c: the GX texture table (port).
//
// A texture is its 0x3C-byte header from the scene file (0TST), big-endian:
//   +0x00 u32 flags (1 = no texture in materials, 2/4/0x10 alpha kinds, 8 = drop)
//   +0x04 u16 width   +0x06 u16 height   +0x08 u16 GX format (14 CMPR, 9 C8, 8 C4, 6 RGBA8, ...)
//   +0x0A u16 mip count   +0x0C.. one self-relative offset per mip (image data, 32-byte aligned)
//   +0x38 self-relative offset of the TLUT (RGB5A3) for C4 / C8
#pragma once
#include <cstdint>

namespace lsw {

// 80024F44 -> 80033F30: registers a header in the 0x400-slot table (8021FCB0); the id is slot + 1.
int NuTexCreate(const std::uint8_t* header);
// The header of texture id (1-based), or null.
const std::uint8_t* NuTexHeader(int id);
// 80033E94-ish: frees a slot.
void NuTexDestroy(int id);

}  // namespace lsw
