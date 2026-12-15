// nu2api nu3d/ngc: geometry on GX (GEOMCALL 80145F8C, MTXLOAD 80147E60). Port, see ngc_geom.cpp.
#pragma once
#include <dolphin/mtx.h>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace tot {

// 80147E60: the MTXLOAD command; payload + 4 is the 3x4 model-view (big-endian floats; written each
// frame by the display-list manager, 80143428, from the world matrix at payload + 0x34).
void NuDlMtxLoad(const std::uint8_t* payload);
// Port helper: a native model-view (a dynamic TRANSFORM_REF command's matrix).
void NuGeomLoadMatrix(const Mtx mv);
// 80147E30 / 8014F980: the per-list reset of the cached state (80143124's start).
void NuGeomResetState();
// A skinned geometry copy (801429A0's 0x54-byte copy): the source geometry with its position array
// replaced by the skinned one (+0x10, same format) and, for PNMTXIDX geometry with rigid vertices, its
// matrices (+0x20: (+0x40) + 1 GX 3x4 matrices, the palette transposed).
struct NuGeomSkin {
  const std::uint8_t* geom = nullptr;  // the source geometry (file)
  const std::uint8_t* pos = nullptr;   // the skinned positions (big-endian, the source's format)
  std::uint32_t pos_size = 0;
  const Mtx* mtx = nullptr;            // null when the source has no rigid vertices (+0x38 = 0)
  int mtx_count = 0;
};
// 801429A0: the skinned copy of a geometry for this frame, from a palette of Nu matrices (row vectors;
// palette[i] = inverse bind x joint). morph: the morph weights (8014761C / 80147454; not ported).
// Positions: 80147028 (f32), 80146444 (s16 frac 10), 80146974 (s16 + flag 0x20000: = 80146444;
// its skinned normals are discarded). Cached per
// source position array (LSW1 8021FBA8, 8 entries) until NuGeomSkinCacheClear.
// 8014273C: the copy an instance's geometry is drawn from (null: the geometry itself). More than one position
// array: a blend of two by DAT_LSW1 803403E4 (never written: array 0); else flag 0x8000 (water): y + the wave table
// (80147A80 from the material's +0xDC speed / +0xE8 height) by each vertex's byte at +0x3C.
const NuGeomSkin* NuGeomInstanceCopy(const std::uint8_t* geom, const std::uint8_t* mtl_src);
// 80147DFC + 80147E10 (once a frame): the wave clock += 0.1 x dt / (1/60) unless paused.
void NuGeomWaveClock(float dt, bool paused);
const NuGeomSkin* NuGeomSkinCopy(const std::uint8_t* geom, const float (*palette)[4][4], const float* morph);
// 80147E6C: the skin cache is cleared (8013C1CC, once per object drawn).
void NuGeomSkinCacheClear();
// Port helper: this frame's copies go (their commands have run; from NuDlEndFrame).
void NuGeomSkinFrameEnd();
// 80145F8C: the GEOMCALL command with the current material. False when its display list doesn't parse.
// skin: a skinned copy (the 0x98 command 801230AC makes for flag 2 instances).
bool NuGeomDraw(const std::uint8_t* geom, const NuGeomSkin* skin = nullptr);
// Port helper: forget the measurements of geometry inside [base, base + size) (the memory is going).
void NuGeomForget(const std::uint8_t* base, std::size_t size);
// Port helper: the positions the geometry's display list uses (model space), appended as x, y, z.
bool NuGeomPositions(const std::uint8_t* geom, std::vector<float>& xyz);

}  // namespace tot
