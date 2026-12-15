// nu2api nu3d/ngc/ngc_mtl.c: materials on GX (port).
//
// A scene material is 0x11C bytes in the file (00SM). The original's first 0x9C bytes are the GX state
// 80032CB4 compiles (cleared first), the rest is the converter's description, big-endian:
//   +0xB4 next material   +0xB8 alpha (blend) mode   +0xBB / +0xBC wrap S / T (1 = clamp)
//   +0xBD cull   +0xBE z mode   +0xBF lighting kind (0, 1, 3 lit; 2 unlit)   +0xC0 1 = vertex colour
//   (kind 2 only)   +0xC2 alpha-test function   +0xC3 alpha-test reference   +0xC4 alpha-test kind
//   +0xD0 / +0xD4 / +0xD8 colour (float)   +0xF0 alpha (float)   +0xF4 texture   +0xFA / +0xFB UV
//   scroll mode (1, 2 = scrolling; 2 animates)   +0xFC / +0x100 UV offsets   +0x104 / +0x108 UV speeds
//   +0x111 special kind (0x81.. 0x97: video / environment / projected textures)
// The port keeps the compiled GX state in NuMtl next to a pointer to the file's bytes (the original
// also writes a few of the description bytes for the special kinds; the port keeps those as its own).
//
// TEV stages: the compile picks each stage's colour and alpha setup from the tables 80030E3C fills
// (80220CB0.., 9 words each: a, b, c, d, op, bias, scale, (clamp: set by the bind, last stage only), out
// register), and the colour channel from the records 8003117C fills (80220F14..: {lit, material colour
// source, material alpha source}).
#pragma once
#include <dolphin/gx.h>
#include <dolphin/mtx.h>

#include <cstdint>

namespace lsw {

struct NuChanRec {  // 80220F14 / 20 / 2C / 38 / 44
  std::uint32_t lit = 0;
  std::uint32_t mat_src = 0;    // colour: GX_SRC_REG 0 / GX_SRC_VTX 1
  std::uint32_t alpha_src = 0;  // alpha
};

struct NuTevStage {  // +0x58 + 0x14 x i
  std::uint32_t texcoord = GX_TEXCOORD_NULL;
  std::uint32_t texmap = GX_TEXMAP_NULL;
  std::uint32_t chan = GX_COLOR0A0;
  const std::int32_t* color = nullptr;  // a table entry (80220D64..)
  const std::int32_t* alpha = nullptr;  // a table entry (80220CB0..)
};

struct NuMtl {
  const std::uint8_t* src = nullptr;  // the file's 0x11C bytes
  int index = 0;
  int tid = 0;                        // +0xF4 after 800282E8: texture id, 0 = none
  NuMtl* next = nullptr;              // +0xB4
  int uses = 0;                       // +0xA4 (numtl_80024CD4)
  bool compiled = false;

  // 80032CB4's output (original offsets)
  std::uint16_t flags = 0;            // +0x00: 0x20 textured, 0x40 CI (TLUT), 0x80 alpha mode set,
                                      // 0x10 two-pass alpha test, 0x2 lit, 0x4 UV scroll, 0x200 fades to
                                      // two stages (80032958), 0x400 / 0x1000 / 0x800 blend modes 6 / 4 / 3
  GXTlutObj tlut{};                   // +0x04
  GXTexObj tex{};                     // +0x10
  std::uint8_t texgen = 0;            // +0x30: 0 plain, 1/2 normal-mapped (env), 3/4/6 projected, 5 scroll
  std::uint8_t z_enable = 1;          // +0x31
  std::uint8_t z_update = 1;          // +0x32
  std::uint8_t alpha_ref = 0;         // +0x33
  std::uint8_t z_comp_loc = 1;        // +0x34
  std::uint8_t num_texgens = 1;       // +0x36
  std::uint8_t num_stages = 1;        // +0x37
  int blend_type = GX_BM_NONE;        // +0x38
  int blend_src = GX_BL_ONE;          // +0x3C
  int blend_dst = GX_BL_ZERO;         // +0x40
  int z_func = GX_LEQUAL;             // +0x44
  int alpha_func = GX_ALWAYS;         // +0x48
  int cull = GX_CULL_BACK;            // +0x4C
  const NuChanRec* chan = nullptr;    // +0x50
  GXColor color{255, 255, 255, 255};  // +0x54
  NuTevStage stage[3];                // +0x58
  float scroll[2] = {0, 0};           // +0x94 / +0x98: UV offsets (animated by 800339C0)
  // The description bytes as the compile leaves them (special kinds rewrite some): UV scroll modes
  // (+0xFA / +0xFB) and speeds (+0x104 / +0x108).
  std::uint8_t scroll_mode[2] = {0, 0};
  float scroll_speed[2] = {0, 0};
};

// 80030E3C + 8003117C's part: fill the TEV stage tables and the channel records.
void NuMtlInitTables();
// 80032CB4: compile the material's GX state (textures, blend, z, alpha test, cull, colour, channel,
// TEV stages).
void NuMtlCompile(NuMtl& m);
// 800316D4: the MTL display-list command (the current material for following geometry).
void NuMtlBind(NuMtl& m);
// The material NuMtlBind last set (DAT_8040ADB0).
const NuMtl* NuMtlCurrent();
// 80032958: the 0xA5 command (instance alpha: konst alpha; a material with flag 0x200 becomes two stages).
struct NuAlphaRecord;
void NuMtlAlphaCmd(const NuAlphaRecord* rec);
// 8002E53C's texture-matrix part (from 8002EC3C): the current material's texture matrices.
// mv = the model-view; nrm = its normal matrix (inverse transpose, translation zero).
void NuMtlLoadTexMtx(const Mtx mv, const Mtx nrm);
// 800356FC's part: a new frame, so the next screen material copies the EFB again (DAT_8040A3D8 = 0).
void NuMtlFrameReset();
// 80031524 (after a frame record's clear, 80025A70): the current material forgotten (DAT_8040ADB0 = 0) and the
// GX state the binds assume set again: z compare off, alpha test always, alpha blend, white material colour, no
// fog, one texgen and one stage, white konst colour with K0's alpha, direct stages, no culling.
void NuMtlStateReset();
// 80037170: ask for a full-size copy of the frame (the frame texture, texture id -1) at the frame's end.
void NuVideoRequestFrameCopy();
// 80036858's first part (from the frame end 80025A70): the asked-for copy, DAT_8040A3E0 / E4 = the EFB's size.
void NuVideoFrameCopy();
// 80030A0C: the material clock's rate = 0.1 x frames (dt x 60; 0 while a menu pauses); 80030A20: its sum.
void NuMtlSetTimeRate(float frames);
void NuMtlTimeTick();
// 80033A88 (the frame end): texgen kind 4's two scroll offsets advanced by the frame's retrace count.
void NuMtlRippleTick(int retraces);
// DAT_80407FA8: the projection's x / y scales, used by texgen kind 3's screen matrix.
void NuMtlSetProjection(const float p[4][4]);
float NuMtlProjectionY();                  // DAT_80407FA8 +0xC
const float (*NuMtlProjection())[4];       // (port: the whole matrix, to put it back after a screen pass)
// 800339C0 (from numtl_80024BB8): advance the UV scroll of the materials with flag 4 by dt seconds.
void NuMtlUpdate(float dt);
// 80033EA4: forget a material (its scene is going).
void NuMtlForget(const NuMtl* m);
// 80032AB0: the texture object rebuilt from m.tid (> 0): CI formats with their TLUT (flag 0x40) or plain, wrap from
// +0xBB / +0xBC, mip LOD when the texture has more than one level. The texture animations call it.
void NuMtlSetTexture(NuMtl& m);

}  // namespace lsw
