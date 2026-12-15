// nu2api nu3d/ngc/ngc_mtl.c: materials on GX (port).
//
// A TOT scene material is 0x124 bytes in the file (00SM; LSW1 0x11C). The original's first 0xA0 bytes (LSW1 0x9C)
// are the GX state 8014A22C compiles (cleared first), the rest is the converter's description, big-endian:
//   +0xB4 next material   +0xB8 alpha (blend) mode   +0xBB / +0xBC wrap S / T (1 = clamp)
//   +0xBD cull   +0xBE z mode   +0xBF lighting kind (0, 1, 3 lit; 2 unlit)   +0xC0 1 = vertex colour
//   (kind 2 only)   +0xC1 (TOT)   +0xC2 alpha-test function   +0xC3 alpha-test reference   +0xC4 alpha-test kind
//   then everything 8 later than LSW1: +0xD8 / +0xDC / +0xE0 colour (float)   +0xF8 alpha (float)   +0xFC texture
//   +0x102 / +0x103 UV scroll mode (1..4 = scrolling; LSW1 1..2)   +0x104 / +0x108 UV offsets   +0x10C / +0x110 UV
//   speeds   +0x119 special kind (0x81..0x86, 0x97, 0xA0, 0xA3: video / environment / projected textures)
// The port keeps the compiled GX state in NuMtl next to a pointer to the file's bytes (the original
// also writes a few of the description bytes for the special kinds; the port keeps those as its own).
//
// TEV stages: the compile picks each stage's colour and alpha setup from the tables 80148170 fills
// (LSW1 80220CB0.., 9 words each: a, b, c, d, op, bias, scale, (clamp: set by the bind, last stage only), out
// register), and the colour channel from the records 80148524 fills (LSW1 80220F14..: {lit, material colour
// source, material alpha source}).
#pragma once
#include <dolphin/gx.h>
#include <dolphin/mtx.h>

#include <cstdint>

namespace tot {

struct NuChanRec {  // LSW1 80220F14 / 20 / 2C / 38 / 44
  std::uint32_t lit = 0;
  std::uint32_t mat_src = 0;    // colour: GX_SRC_REG 0 / GX_SRC_VTX 1
  std::uint32_t alpha_src = 0;  // alpha
};

struct NuTevStage {  // +0x58 + 0x14 x i
  std::uint32_t texcoord = GX_TEXCOORD_NULL;
  std::uint32_t texmap = GX_TEXMAP_NULL;
  std::uint32_t chan = GX_COLOR0A0;
  const std::int32_t* color = nullptr;  // a table entry (LSW1 80220D64..)
  const std::int32_t* alpha = nullptr;  // a table entry (LSW1 80220CB0..)
};

struct NuMtl {
  const std::uint8_t* src = nullptr;  // the file's 0x11C bytes
  int index = 0;
  int tid = 0;                        // +0xF4 after 8013EF60: texture id, 0 = none
  NuMtl* next = nullptr;              // +0xB4
  int uses = 0;                       // +0xAC (8013BEC8)
  bool compiled = false;
  bool flag_ce = false;               // +0xC1 != 0 (TOT): +0xCE is then 1

  // 8014A22C's output (original offsets)
  std::uint16_t flags = 0;            // +0x00: 0x20 textured, 0x40 CI (TLUT), 0x80 alpha mode set,
                                      // 0x10 two-pass alpha test, 0x2 lit, 0x4 UV scroll, 0x200 fades to
                                      // two stages (80149EC0), 0x400 / 0x1000 / 0x800 blend modes 6 / 4 / 3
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
  int alpha_func2 = GX_NEVER;         // +0x4C (TOT): the complement of alpha_func
  int cull = GX_CULL_BACK;            // +0x50
  const NuChanRec* chan = nullptr;    // +0x54
  GXColor color{255, 255, 255, 255};  // +0x58
  NuTevStage stage[3];                // +0x5C
  float scroll[2] = {0, 0};           // +0x98 / +0x9C: UV offsets
  std::uint8_t dst_alpha = 0;         // +0xCE (TOT, a description byte; 1 when +0xC1 is set): the bind's destination alpha
  // The description bytes as the compile leaves them (special kinds rewrite some): UV scroll modes
  // (+0xFA / +0xFB) and speeds (+0x104 / +0x108).
  std::uint8_t scroll_mode[2] = {0, 0};
  float scroll_speed[2] = {0, 0};
};

// 80148170 + 80148524's part: fill the TEV stage tables and the channel records.
void NuMtlInitTables();
// 8014A22C: compile the material's GX state (textures, blend, z, alpha test, cull, colour, channel,
// TEV stages).
void NuMtlCompile(NuMtl& m);
// 8014B8E0 / 8014B954 (80145F8C, geometry flag 0x80000 in TOT): the geometry's own material colour, then back.
void NuMtlGeomColour(std::uint32_t rgba);
void NuMtlGeomColourOff();
// 80148AFC: the MTL display-list command (the current material for following geometry).
void NuMtlBind(NuMtl& m);
// The material NuMtlBind last set (DAT_8040ADB0).
const NuMtl* NuMtlCurrent();
// 80149EC0: the 0xA5 command (instance alpha: konst alpha; a material with flag 0x200 becomes two stages).
struct NuAlphaRecord;
void NuMtlAlphaCmd(const NuAlphaRecord* rec);
// 801458AC's texture-matrix part (from 80145F8C): the current material's texture matrices.
// mv = the model-view; nrm = its normal matrix (inverse transpose, translation zero).
void NuMtlLoadTexMtx(const Mtx mv, const Mtx nrm);
// 8014D2A4's part: a new frame, so the next screen material copies the EFB again (DAT_8040A3D8 = 0).
void NuMtlFrameReset();
// 80148944 (after a frame record's clear, 8013CE34): the current material forgotten (DAT_8040ADB0 = 0) and the
// GX state the binds assume set again: z compare off, alpha test always, alpha blend, white material colour, no
// fog, one texgen and one stage, white konst colour with K0's alpha, direct stages, no culling.
void NuMtlStateReset();
// 8014F4E8: ask for a full-size copy of the frame (the frame texture, texture id -1) at the frame's end.
void NuVideoRequestFrameCopy();
// 8014E4DC's first part (from the frame end 8013CE34): the asked-for copy, DAT_8040A3E0 / E4 = the EFB's size.
void NuVideoFrameCopy();
// 80147DFC: the material clock's rate = 0.1 x frames (dt x 60; 0 while a menu pauses); 80147E10: its sum.
void NuMtlSetTimeRate(float frames);
void NuMtlTimeTick();
// 8014B32C (the frame end): texgen kind 4's two scroll offsets advanced by the frame's retrace count.
void NuMtlRippleTick(int retraces);
// DAT_80407FA8: the projection's x / y scales, used by texgen kind 3's screen matrix.
void NuMtlSetProjection(const float p[4][4]);
float NuMtlProjectionY();                  // DAT_80407FA8 +0xC
const float (*NuMtlProjection())[4];       // (port: the whole matrix, to put it back after a screen pass)
// LSW1 800339C0 (from numtl_LSW1 80024BB8): advance the UV scroll of the materials with flag 4 by dt seconds.
void NuMtlUpdate(float dt);
// 8014B7B0: forget a material (its scene is going).
void NuMtlForget(const NuMtl* m);
// 8014A01C: the texture object rebuilt from m.tid (> 0): CI formats with their TLUT (flag 0x40) or plain, wrap from
// +0xBB / +0xBC, mip LOD when the texture has more than one level. The texture animations call it.
void NuMtlSetTexture(NuMtl& m);

}  // namespace tot
