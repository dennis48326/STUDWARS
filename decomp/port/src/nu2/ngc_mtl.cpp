// nu2api nu3d/ngc/ngc_mtl.c: material compile (80032CB4) and bind (800316D4), the TEV stage tables
// (80030E3C), UV scroll (800339C0). Port, see ngc_mtl.hpp.
#include "nu2/ngc_mtl.hpp"

#include "lsw/port.hpp"
#include "nu2/ngc_light.hpp"
#include "nu2/ngc_tex.hpp"
#include "nu2/nudlist.hpp"
#include "nu2/nufmv.hpp"
#include "nu2/nugscn.hpp"
#include "nu2/numath.hpp"
#include "platform/pc_frame.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "platform/pc_gfx.hpp"

namespace lsw {

// PC (not in the original): the mip-mapped textures ask for anisotropic filtering, at the strength the F1 overlay
// sets (pc_gfx.cpp: 1 = off, the original's look). The console's own: GX_ANISO_1.
constexpr GXAnisotropy kAniso = GX_ANISO_4;

namespace {

NuMtl* g_current = nullptr;  // DAT_8040ADB0

// 80220CB0..80220F13: the TEV stage tables (words; filled by 80030E3C).
std::int32_t g_tev[(0x80220F14 - 0x80220CB0) / 4];
const std::int32_t* tev(std::uint32_t addr) { return &g_tev[(addr - 0x80220CB0) / 4]; }
// 80220F14..: the channel records (8003117C).
NuChanRec g_chan_lit_vtx{1, GX_SRC_VTX, GX_SRC_VTX};  // 80220F14
NuChanRec g_chan_lit{1, GX_SRC_REG, GX_SRC_VTX};      // 80220F20
NuChanRec g_chan_vtx{0, GX_SRC_VTX, GX_SRC_VTX};      // 80220F2C
NuChanRec g_chan_reg{0, GX_SRC_REG, GX_SRC_VTX};      // 80220F38
NuChanRec g_chan_none{0, GX_SRC_REG, GX_SRC_REG};     // 80220F44
bool g_tables = false;

// The bind's state cache (80031524 resets it): the channel record and the konst alpha.
const NuChanRec* g_chan = nullptr;  // DAT_8040ADD8
int g_kalpha = -1;                  // DAT_8040ADE1

// 80220FBC: the materials with flag 4 (UV scroll), 0x80 slots.
NuMtl* g_scrolling[0x80] = {};

// The screen texture (ngc_video 80035470 / 80037028 / 800370E8): DAT_8040A3D4, a half-size RGB565 copy of
// the EFB (render mode fbWidth x efbHeight, DAT_803404D8 / DA: 640 x 480 here), made at most once a frame
// (DAT_8040A3D8, cleared by 800356FC) at the first bind of a screen material (flag 0x100).
constexpr int kEfbW = 640, kEfbH = 480;
alignas(32) std::uint8_t g_screen[(kEfbW / 2) * (kEfbH / 2) * 2];
bool g_screen_copied = false;  // DAT_8040A3D8

// The frame texture (DAT_8040A3DC, 80035470: made when DAT_80407F94, 1 in the DOL): a full-size RGB565 copy of
// the EFB, taken at the frame's end (80036858) when 80037170 asked for one (DAT_80407F5C); its size is the last
// copy's (DAT_8040A3E0 / E4, 0 until then).
alignas(32) std::uint8_t g_frame[kEfbW * kEfbH * 2];
int g_frame_w = 0, g_frame_h = 0;  // DAT_8040A3E0 / DAT_8040A3E4
bool g_frame_wanted = false;       // DAT_80407F5C

// 8003708C(obj, wrap s, wrap t): the frame texture object (8 x 8 before the first copy; RGB565, no mip).
void frame_tex(GXTexObj* t, GXTexWrapMode ws, GXTexWrapMode wt) {
  const int w = (g_frame_w && g_frame_h) ? g_frame_w : 8, h = (g_frame_w && g_frame_h) ? g_frame_h : 8;
  GXInitTexObj(t, g_frame, std::uint16_t(w), std::uint16_t(h), GX_TF_RGB565, ws, wt, GX_FALSE);
}

// 80037028(obj, wrap s, wrap t): the screen texture object (8 x 8 when the size is 0; no mip).
void screen_tex(GXTexObj* t, GXTexWrapMode ws, GXTexWrapMode wt) {
  GXInitTexObj(t, g_screen, kEfbW / 2, kEfbH / 2, GX_TF_RGB565, ws, wt, GX_FALSE);
}

// 800370E8: the copy, once a frame: source the whole EFB, destination half size (box-filtered), RGB565,
// then fn_8017FAD8 (GXPixModeSync). (Headless: no aurora, no copy.)
void screen_copy() {
  if (g_screen_copied) return;
  if (!PcHeadless()) {
    GXSetTexCopySrc(0, 0, kEfbW, kEfbH);
    GXSetTexCopyDst(kEfbW / 2, kEfbH / 2, GX_TF_RGB565, GX_TRUE);
    GXCopyTex(g_screen, GX_FALSE);
    GXPixModeSync();
  }
  g_screen_copied = true;
}

// 8003117C's textures for the indirect stage: DAT_802211BC (texgen 3), 64 x 64 GX_TF_RGBA8, clamp, no mip,
// LOD (0, 0, 0, linear). Linear bytes at y x 256 + x x 4 = {min(4x, 255), 0x80, 0x80, min(4y, 255)}, tiled
// by 80030B7C (4 x 4 blocks: bytes 0-1 of each pixel into the AR half, 2-3 into the GB half), so the texel
// reads A = 4x, R = 0x80, G = 0x80, B = 4y.
alignas(32) std::uint8_t g_ind3_data[64 * 64 * 4];
GXTexObj g_ind3{};
// DAT_802251E0 (texgen 4): 64 x 64 GX_TF_RGBA8, repeat, no mip, LOD (0, 0, 0, linear). Linear bytes at
// y x 256 + x x 4 = {(char)((sin16(x x 0.015625 x 65536) + 1) x 127), y, x, y} (DAT_80192258..6C), tiled by
// 80030B7C: the texel reads A = the sine of x, R = y, G = x, B = y.
alignas(32) std::uint8_t g_ind4_data[64 * 64 * 4];
GXTexObj g_ind4{};
// DAT_80407EF4 (80030A0C: 0.1 x the frame's dt in 1/60 s, 0 in a paused menu) and DAT_80407EF0 (80030A20: its
// sum, read by 80030A98 for 8002B978's display lists).
float g_time_rate = 0.1f, g_time = 0.0f;
// DAT_80407F28 / 2C: texgen 4's TEXMTX1 offsets (80033A88), in [0, 1).
float g_ripple[2] = {0.0f, 0.0f};
// 80030B7C: linear 4-byte pixels -> the GX RGBA8 layout.
void tile_rgba8(const std::uint8_t* src, std::uint8_t* dst, int w, int h) {
  std::uint8_t* o = dst;
  for (int by = 0; by < h; by += 4)
    for (int bx = 0; bx < w; bx += 4) {
      for (int half = 0; half < 2; ++half)
        for (int y = 0; y < 4; ++y)
          for (int x = 0; x < 4; ++x) {
            const std::uint8_t* px = src + ((by + y) * w + (bx + x)) * 4 + half * 2;
            *o++ = px[0], *o++ = px[1];
          }
    }
}
void make_ind_textures() {
  std::uint8_t lin[64 * 64 * 4];
  for (int x = 0; x < 64; ++x)
    for (int y = 0; y < 64; ++y) {
      std::uint8_t* px = lin + y * 256 + x * 4;
      px[0] = std::uint8_t(std::min(4 * x, 255)), px[1] = 0x80, px[2] = 0x80, px[3] = std::uint8_t(std::min(4 * y, 255));
    }
  tile_rgba8(lin, g_ind3_data, 64, 64);
  GXInitTexObj(&g_ind3, g_ind3_data, 64, 64, GX_TF_RGBA8, GX_CLAMP, GX_CLAMP, GX_FALSE);
  GXInitTexObjLOD(&g_ind3, GX_LINEAR, GX_LINEAR, 0.0f, 0.0f, 0.0f, GX_FALSE, GX_FALSE, GX_ANISO_1);
  for (int x = 0; x < 64; ++x)
    for (int y = 0; y < 64; ++y) {
      std::uint8_t* px = lin + y * 256 + x * 4;
      const float sn = NuSin(std::uint32_t(int(float(x) * 0.015625f * 65536.0f)));  // fn_8000B080
      px[0] = std::uint8_t(int((sn + 1.0f) * 127.0f));
      px[1] = std::uint8_t(y), px[2] = std::uint8_t(x), px[3] = std::uint8_t(y);
    }
  tile_rgba8(lin, g_ind4_data, 64, 64);
  GXInitTexObj(&g_ind4, g_ind4_data, 64, 64, GX_TF_RGBA8, GX_REPEAT, GX_REPEAT, GX_FALSE);
  GXInitTexObjLOD(&g_ind4, GX_LINEAR, GX_LINEAR, 0.0f, 0.0f, 0.0f, GX_FALSE, GX_FALSE, GX_ANISO_1);
}

// DAT_8040A3B4..B6: TEV stages 0..2 left with an indirect warp (set back to direct by the next bind).
bool g_warp[3] = {};
// DAT_80407FA8 +4 / +0xC: the projection's x and y scales ([0][0], [1][1]).
float g_proj_x = 1.0f, g_proj_y = 1.0f;

float f32at(const std::uint8_t* p) { return bef32(p); }

// Wrap byte -> GX wrap (1 = clamp; 0, 2, 3 = repeat). Other values leave the original's register as it was.
GXTexWrapMode wrap(std::uint8_t v) { return v == 1 ? GX_CLAMP : GX_REPEAT; }

void set_stage(GXTevStageID st, const NuTevStage& s, bool last) {
  GXSetTevOrder(st, GXTexCoordID(s.texcoord), GXTexMapID(s.texmap), GXChannelID(s.chan));
  const std::int32_t* c = s.color;
  GXSetTevColorIn(st, GXTevColorArg(c[0]), GXTevColorArg(c[1]), GXTevColorArg(c[2]), GXTevColorArg(c[3]));
  GXSetTevColorOp(st, GXTevOp(c[4]), GXTevBias(c[5]), GXTevScale(c[6]), last, GXTevRegID(c[8]));
  const std::int32_t* a = s.alpha;
  GXSetTevAlphaIn(st, GXTevAlphaArg(a[0]), GXTevAlphaArg(a[1]), GXTevAlphaArg(a[2]), GXTevAlphaArg(a[3]));
  GXSetTevAlphaOp(st, GXTevOp(a[4]), GXTevBias(a[5]), GXTevScale(a[6]), last, GXTevRegID(a[8]));
}

// 80031524's part: the TEV state the bind assumes (konst colour 0 white, stage 0's konst alpha = K0's).
void init_gx_state() {
  GXSetNumChans(1);  // (set once by the game at start-up)
  GXSetTevKColor(GX_KCOLOR0, GXColor{0xFF, 0xFF, 0xFF, 0xFF});
  g_kalpha = 0xFF;
  GXSetTevKAlphaSel(GX_TEVSTAGE0, GX_TEV_KASEL_K0_A);
  GXSetTevDirect(GX_TEVSTAGE0);
  GXSetTevDirect(GX_TEVSTAGE1);
  GXSetTevDirect(GX_TEVSTAGE2);
  g_chan = nullptr;
}

}  // namespace

void NuMtlInitTables() {  // 80030E3C (DAT_80407F18 = 0) + 8003117C's channel records
  if (g_tables) return;
  constexpr std::int32_t T_E40 = 8;  // GX_CC_TEXC (12, GX_CC_ONE, with the debug switch DAT_80407F18)
  g_tev[(0x80220E40 - 0x80220CB0) / 4] = T_E40;
#define T(off, v) g_tev[(off) / 4] = (v)
#include "nu2/ngc_tev_init.inc"
#undef T
  make_ind_textures();  // (8003117C)
  g_tables = true;
}

void NuMtlCompile(NuMtl& m) {  // 80032CB4
  NuMtlInitTables();
  const std::uint8_t* s = m.src;
  const std::uint8_t special = s[0x111];
  const std::uint8_t* hdr = m.tid > 0 ? NuTexHeader(m.tid) : nullptr;
  m = NuMtl{m.src, m.index, m.tid, m.next, m.uses};  // FUN_80155d54(param_1, 0, 0x9C)
  m.compiled = true;
  // The description bytes the compile rewrites first: 0x82 / 0x84 lose their alpha mode; 0x81..0x84
  // become lighting kind 2 without vertex colour; +0xC0 counts only for kind 2; 0x86 without a U
  // scroll mode gets mode 2 at speed 0 (DAT_80192364).
  const std::uint8_t amode = (special == 0x82 || special == 0x84) ? 0 : s[0xB8];
  const bool forced2 = special >= 0x81 && special <= 0x84;
  const std::uint8_t kind = forced2 ? 2 : s[0xBF];
  const std::uint8_t vcol = (kind == 2 && !forced2) ? s[0xC0] : 0;
  m.scroll_mode[0] = s[0xFA], m.scroll_mode[1] = s[0xFB];
  float u0 = f32at(s + 0xFC), v0 = f32at(s + 0x100);
  m.scroll_speed[0] = f32at(s + 0x104), m.scroll_speed[1] = f32at(s + 0x108);
  if (special == 0x86 && m.scroll_mode[0] == 0) m.scroll_mode[0] = 2, m.scroll_speed[0] = 0.0f, u0 = 0.0f;
  if (hdr) {
    if (reinterpret_cast<std::uintptr_t>(Rel(hdr + 0x0C)) & 0x1F) std::fprintf(stderr, "[ngc_mtl] Misaligned texture image data\n");  // 0x76D
    if (be32(hdr) & 8) m.tid = 0, hdr = nullptr;  // header flag 8: material drops its texture
  }
  // 0x82 / 0x84 / 0x97 are screen materials (textured with or without a texture id): flag 0x100, the
  // screen texture 80037028 (clamp), no mip; 0x97 also flag 0x2000 (a fresh copy at every bind).
  const bool screen = special == 0x82 || special == 0x84 || special == 0x97;
  // Texture ids -100 (flag 0x4000: no texture object, no LOD) and -1 (the frame texture, flag 8) count as
  // textured too (the test before 80032CB4's wrap modes).
  if (hdr || screen || m.tid == -1 || m.tid == -100) {
    const std::uint16_t w = hdr ? be16(hdr + 4) : 0, h = hdr ? be16(hdr + 6) : 0;
    const std::uint16_t fmt = hdr ? be16(hdr + 8) : 0, mips = hdr ? be16(hdr + 0x0A) : 1;
    bool mip = hdr && mips != 1;  // iVar19
    const std::uint8_t* data = hdr ? Rel(hdr + 0x0C) : nullptr;
    if (m.tid == -100) {
      m.flags |= 0x4000;
    } else if (screen) {
      mip = false;
      m.flags |= 0x100;
      screen_tex(&m.tex, GX_CLAMP, GX_CLAMP);
      if (special == 0x97) m.flags |= 0x2000;
    } else if (m.tid == -1) {
      mip = false;
      m.flags |= 8;
      frame_tex(&m.tex, GX_CLAMP, GX_CLAMP);  // 8003708C(obj, 0, 0)
    } else if (fmt == GX_TF_C4 || fmt == GX_TF_C8) {
      const std::uint8_t* tl = Rel(hdr + 0x38);
      if (reinterpret_cast<std::uintptr_t>(tl) & 0x1F)
        std::fprintf(stderr, "[ngc_mtl] Misaligned texture palette data\n");  // 0x7CB
      m.flags |= 0x40;
      GXInitTlutObj(&m.tlut, tl, GX_TL_RGB5A3, fmt == GX_TF_C4 ? 0x10 : 0x100);
      GXInitTexObjCI(&m.tex, data, w, h, GXCITexFmt(fmt), wrap(s[0xBB]), wrap(s[0xBC]), mip, 0);
    } else {
      GXInitTexObj(&m.tex, data, w, h, GXTexFmt(fmt), wrap(s[0xBB]), wrap(s[0xBC]), mip);
    }
    if (m.flags & 0x4000) {
    } else if (mip) GXInitTexObjLOD(&m.tex, GX_LIN_MIP_LIN, GX_LINEAR, 0.0f, float(mips - 1), -0.5f, GX_FALSE, GX_FALSE, kAniso);
    else GXInitTexObjLOD(&m.tex, GX_LINEAR, GX_LINEAR, 0.0f, 0.0f, 0.0f, GX_FALSE, GX_FALSE, GX_ANISO_1);
    // Texgen kind by special kind; UV scroll (+0xFA / +0xFB in 1..2) -> flag 4, kind 5 when plain.
    if (special == 0x81) m.texgen = 2;
    else if (special == 0x83) m.texgen = 1;
    else if (special == 0x82 || special == 0x97) m.texgen = 3;
    else if (special == 0x84) m.texgen = 4;
    else if (special == 0x86) m.texgen = 6;
    m.scroll[0] = m.scroll[1] = 0.0f;
    if (std::uint8_t(m.scroll_mode[0] - 1) < 2) m.flags |= 4, m.scroll[0] = u0;
    if (std::uint8_t(m.scroll_mode[1] - 1) < 2) m.flags |= 4, m.scroll[1] = v0;
    if ((m.flags & 4) && !m.texgen) m.texgen = 5;
    m.flags |= 0x20;
  }
  // Alpha (blend) mode +0xB8 -> GXSetBlendMode(type, src, dst).
  if (amode) m.flags |= 0x80;
  auto blend = [&](int t, int sf, int df) { m.blend_type = t, m.blend_src = sf, m.blend_dst = df; };
  switch (amode) {
    case 0: blend(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO); break;
    case 1: case 10: blend(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA); break;
    case 2: blend(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_ONE); break;
    case 3: blend(GX_BM_SUBTRACT, GX_BL_ZERO, GX_BL_ZERO), m.flags |= 0x800; break;
    case 4: blend(GX_BM_BLEND, GX_BL_DSTCLR, GX_BL_SRCALPHA), m.flags |= 0x1000; break;
    case 5: blend(GX_BM_BLEND, GX_BL_ZERO, GX_BL_INVSRCALPHA); break;
    case 6: blend(GX_BM_BLEND, GX_BL_DSTCLR, GX_BL_SRCALPHA), m.flags |= 0x400; break;
    case 7: blend(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_ZERO); break;
    default: std::fprintf(stderr, "[ngc_mtl] Invalid alpha mode\n");  // 0x898
  }
  // Z mode +0xBE.
  switch (s[0xBE]) {
    case 0: m.z_enable = 1, m.z_func = GX_LEQUAL, m.z_update = 1; break;
    case 1: m.z_enable = 1, m.z_func = GX_LEQUAL, m.z_update = 0; break;
    case 2: m.z_enable = 1, m.z_func = GX_ALWAYS, m.z_update = 1; break;
    case 3: m.z_enable = 0, m.z_func = GX_ALWAYS, m.z_update = 0; break;
    default: break;
  }
  // Alpha test: function +0xC2, reference +0xC3 (PS2 0..0x80 -> x2), kind +0xC4.
  if (amode == 0 || s[0xC2] == 1) {
    m.alpha_func = GX_ALWAYS, m.z_comp_loc = 1;
  } else {
    const std::uint8_t r = s[0xC3];
    m.alpha_ref = r < 0x7F ? std::uint8_t(r > 9 ? r * 2 - 10 : r * 2) : 0xFF;
    switch (s[0xC2]) {
      case 0: m.alpha_func = GX_NEVER; break;
      case 2: m.alpha_func = GX_LESS; break;
      case 3: m.alpha_func = GX_LEQUAL; break;
      case 4: m.alpha_func = GX_EQUAL; break;
      case 5: m.alpha_func = GX_GEQUAL; break;
      case 6: m.alpha_func = GX_GREATER; break;
      case 7: m.alpha_func = GX_NEQUAL; break;
      default: break;
    }
    switch (s[0xC4]) {
      case 0: m.z_comp_loc = 0; break;
      case 2: m.z_comp_loc = 1; break;
      case 1: case 3:
        if (!m.z_update) {
          m.alpha_func = GX_ALWAYS, m.z_comp_loc = 1, m.z_update = 0;
        } else if (hdr && (be32(hdr) & 1)) {
          m.alpha_func = GX_ALWAYS, m.z_comp_loc = 1, m.z_update = 0;
        } else if (hdr && (be32(hdr) & 2)) {
          m.z_comp_loc = 0, m.alpha_ref >>= 1;
        } else {
          m.z_comp_loc = 0, m.flags |= 0x10;  // drawn twice: z only, then colour (8002EC3C)
        }
        break;
      default: break;
    }
  }
  if (!(m.flags & 0x20)) m.z_comp_loc = 0;
  if (hdr && (be32(hdr) & 0x10)) m.z_update = 1;
  // Cull +0xBD: 0 back, 1 front, 2 none, 3 all.
  switch (s[0xBD]) {
    case 0: m.cull = GX_CULL_BACK; break;
    case 1: m.cull = GX_CULL_FRONT; break;
    case 2: m.cull = GX_CULL_NONE; break;
    case 3: m.cull = GX_CULL_ALL; break;
    default: break;
  }
  // Channel record: 0x81 / 0x83 none; kind 2 unlit (vertex colour with +0xC0 = 1, else the material's
  // colour and the vertex alpha); kinds 0, 1, 3 lit (flag 2). Other kinds leave it unset.
  if (special == 0x81 || special == 0x83) {
    m.chan = &g_chan_none;
  } else if (kind == 2) {
    m.chan = vcol == 1 ? &g_chan_vtx : &g_chan_reg;
  } else if (kind <= 3) {
    m.flags |= 2;
    m.chan = vcol == 1 ? &g_chan_lit_vtx : &g_chan_lit;
  }
  // Colour: textured materials x127, untextured x255 (PS2 convention 0x80 = 1.0); alpha x127 (x63 for 0x81).
  const float k = (m.flags & 0x20) ? 127.0f : 255.0f;
  const float ka = special == 0x81 ? 63.0f : 127.0f;
  m.color = GXColor{std::uint8_t(int(f32at(s + 0xD0) * k)), std::uint8_t(int(f32at(s + 0xD4) * k)),
                    std::uint8_t(int(f32at(s + 0xD8) * k)), std::uint8_t(int(f32at(s + 0xF0) * ka))};
  // TEV stages.
  const std::uint16_t u = m.flags;
  NuTevStage& s0 = m.stage[0];
  NuTevStage& s1 = m.stage[1];
  if (!(u & 0x20)) {  // untextured: the rasterised colour, konst x rasterised alpha
    m.num_stages = 1, m.num_texgens = 0;
    s0 = NuTevStage{GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0, tev(0x80220D88), tev(0x80220CF8)};
    if (u & 0x1000) s0.color = tev(0x80220D64);
  } else if (kind == 2) {  // unlit textured: texture x rasterised (x2)
    m.num_stages = 1, m.num_texgens = 1;
    s0 = NuTevStage{GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0, nullptr, tev(0x80220CD4)};
    s0.color = (u & 0x1000) ? tev(0x80220D64) : (u & 0x400) ? tev(0x80220E60) : tev(0x80220E3C);
    if (m.flags & 0x80) m.flags |= 0x200;
  } else {  // lit textured: the lit colour, then x texture (x2)
    m.num_texgens = 1, m.num_stages = 2;
    s0 = NuTevStage{GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0, tev(vcol == 1 ? 0x80220E18 : 0x80220D88),
                    tev(0x80220CB0)};
    s1 = NuTevStage{GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL, tev(0x80220E84), tev(0x80220D1C)};
    if (u & 0x1000) s1.color = tev(0x80220D64);
  }
  if (m.num_texgens == 1 && (std::uint8_t(m.texgen - 3) < 2 || m.texgen == 6)) m.num_texgens = 2;
  // 80220FBC: register UV-scrolling materials.
  if (m.flags & 4) {
    NuMtl** free_slot = nullptr;
    bool found = false;
    for (NuMtl*& slot : g_scrolling) {
      if (!slot) free_slot = &slot;  // (the last free slot)
      if (slot == &m) found = true;
    }
    if (!found && free_slot) *free_slot = &m;
  }
}

void NuMtlBind(NuMtl& m) {  // 800316D4
  static const bool once = (init_gx_state(), true);
  (void)once;
  g_current = &m;
  // (The first branch, a debug material browser with DAT_80407EFC, is off.)
  if (m.flags & 1) stub_hit(0x800316D4, "four-texture material (flag 1)");
  if (m.flags & 0x20) {
    if (m.flags & 0x4000) {
      NuFmvBindTexture();  // 80049B04 (the movie's picture; nothing else of the texture part)
    } else {
    if (m.flags & 8) frame_tex(&m.tex, GX_CLAMP, GX_CLAMP);  // 8003708C (the last copy's size)
    if (m.flags & 0x100) {  // the screen texture: 0x2000 forces a fresh copy (800372DC), then 80037028 + 800370E8
      if (m.flags & 0x2000) g_screen_copied = false;
      screen_tex(&m.tex, GX_CLAMP, GX_CLAMP);
      screen_copy();
    }
    if (m.flags & 0x40) {
      GXLoadTlut(&m.tlut, GX_TLUT0);
      GXTexObj t = m.tex;
      GXInitTexObjTlut(&t, GX_TLUT0);  // fn_8018176C
      GXLoadTexObj(&t, GX_TEXMAP0);
    } else {
      GXTexObj t = m.tex;
      GXLoadTexObj(&t, GX_TEXMAP0);
    }
    }
  }
  GXSetBlendMode(GXBlendMode(m.blend_type), GXBlendFactor(m.blend_src), GXBlendFactor(m.blend_dst), GX_LO_CLEAR);
  GXSetZMode(m.z_enable, GXCompare(m.z_func), m.z_update);
  GXSetAlphaCompare(GXCompare(m.alpha_func), m.alpha_ref, GX_AOP_AND, GX_ALWAYS, 0);
  GXSetZCompLoc(m.z_comp_loc);
  // DAT_80407F20 = 0 (no forced culling): everything but "cull all" draws both sides.
  GXSetCullMode(m.cull == GX_CULL_ALL ? GX_CULL_BACK : GX_CULL_NONE);
  // Channel: an unlit record sets colour and alpha; a lit one only the alpha (80032768 sets the colour
  // channel with the lights at the first geometry).
  if (const NuChanRec* rec = m.chan) {
    if (rec != g_chan) {
      if (!rec->lit)
        GXSetChanCtrl(GX_COLOR0, GX_FALSE, GX_SRC_REG, GXColorSrc(rec->mat_src), GX_LIGHT_NULL, GX_DF_NONE, GX_AF_NONE);
      if (!g_chan || rec->alpha_src != g_chan->alpha_src)
        GXSetChanCtrl(GX_ALPHA0, GX_FALSE, GX_SRC_REG, GXColorSrc(rec->alpha_src), GX_LIGHT_NULL, GX_DF_NONE,
                      GX_AF_NONE);
      g_chan = rec;
    }
  } else {
    stub_hit(0x80032CB4, "material without a channel record (lighting kind > 3)");
  }
  GXSetChanMatColor(GX_COLOR0A0, m.color);
  NuLightForget();  // DAT_8040A3A8 = 0
  // Texture coordinates by texgen kind (+0x30).
  switch (m.texgen) {
    case 0: GXSetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY); break;
    case 1: case 2: GXSetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX3x4, GX_TG_NRM, GX_TEXMTX0); break;
    case 3:
      GXSetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX3x4, GX_TG_POS, GX_TEXMTX0);
      GXSetTexCoordGen(GX_TEXCOORD1, GX_TG_MTX3x4, GX_TG_NRM, GX_TEXMTX1);
      break;
    case 4:
      GXSetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX3x4, GX_TG_POS, GX_TEXMTX0);
      GXSetTexCoordGen(GX_TEXCOORD1, GX_TG_MTX3x4, GX_TG_POS, GX_TEXMTX1);
      break;
    case 5: GXSetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX0); break;
    case 6:
      GXSetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_TEXMTX0);
      GXSetTexCoordGen(GX_TEXCOORD1, GX_TG_MTX3x4, GX_TG_POS, GX_TEXMTX1);
      break;
    default: break;
  }
  if (m.flags & 0x800) {  // blend mode 3 (subtract)
    if (!(m.flags & 0x20)) {
      GXSetNumTexGens(1);
      GXSetNumTevStages(1);
      GXSetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0);
      GXSetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_RASC, GX_CC_RASA, GX_CC_ZERO);
      GXSetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);
    } else {
      GXSetNumTexGens(1);
      GXSetNumTevStages(3);
      GXSetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
      GXSetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_TEXC, GX_CC_ONE, GX_CC_ZERO);
      GXSetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_FALSE, GX_TEVPREV);
      GXSetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_KONST, GX_CA_TEXA, GX_CA_ZERO);
      GXSetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_FALSE, GX_TEVPREV);
      GXSetTevOrder(GX_TEVSTAGE1, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0);
      GXSetTevColorIn(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_RASC, GX_CC_CPREV, GX_CC_ZERO);
      GXSetTevColorOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_FALSE, GX_TEVPREV);
      GXSetTevAlphaIn(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_RASA, GX_CA_APREV, GX_CA_ZERO);
      GXSetTevAlphaOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_FALSE, GX_TEVPREV);
      GXSetTevOrder(GX_TEVSTAGE2, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR_NULL);
      GXSetTevColorIn(GX_TEVSTAGE2, GX_CC_ZERO, GX_CC_CPREV, GX_CC_APREV, GX_CC_ZERO);
      GXSetTevColorOp(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);
      GXSetTevAlphaIn(GX_TEVSTAGE2, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
      GXSetTevAlphaOp(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);
    }
  } else {
    GXSetNumTexGens(m.num_texgens);
    GXSetNumTevStages(m.num_stages);
    for (int i = 0; i < m.num_stages; ++i) set_stage(GXTevStageID(i), m.stage[i], i == m.num_stages - 1);
  }
  // Two texgens (kinds 3 / 4 / 6): one indirect stage reading texture coordinate 1 / texture map 1 that warps
  // the last TEV stage's texture coordinate (signed offsets, added, matrix 0 with scale exponent 1).
  // Kind 3: matrix {{k, 0, 0}, {0, k, 0}} with k = +0xDC, texture DAT_802211BC.
  const int ws = std::max(0, m.num_stages - 1);
  if (m.num_texgens == 2) {
    GXSetNumIndStages(1);  // fn_80182554(1)
    GXSetIndTexOrder(GX_INDTEXSTAGE0, GX_TEXCOORD1, GX_TEXMAP1);
    if (m.texgen == 3) {
      const float k = f32at(m.src + 0xDC);
      const float mt[2][3] = {{k, 0.0f, 0.0f}, {0.0f, k, 0.0f}};
      GXSetTevIndWarp(GXTevStageID(ws), GX_INDTEXSTAGE0, GX_TRUE, GX_FALSE, GX_ITM_0);
      GXSetIndTexMtx(GX_ITM_0, mt, 1);
      GXLoadTexObj(&g_ind3, GX_TEXMAP1);
    } else if (m.texgen == 4 && !std::getenv("LSW_NO_RIPPLE")) {  // (switch not in the original: A/B test)
      // matrix DAT_801B1CE0 {{0.01, 0, 0}, {0, 0.01, 0}}, texture DAT_802251E0
      const float mt[2][3] = {{0.01f, 0.0f, 0.0f}, {0.0f, 0.01f, 0.0f}};
      GXSetTevIndWarp(GXTevStageID(ws), GX_INDTEXSTAGE0, GX_TRUE, GX_FALSE, GX_ITM_0);
      GXSetIndTexMtx(GX_ITM_0, mt, 1);
      GXLoadTexObj(&g_ind4, GX_TEXMAP1);
    }
    if (ws < 3) g_warp[ws] = true;
  } else {
    GXSetNumIndStages(0);  // fn_80182554(0)
    for (int i = 0; i < 3; ++i)
      if (g_warp[i]) GXSetTevDirect(GXTevStageID(i)), g_warp[i] = false;
  }
}

void NuMtlFrameReset() { g_screen_copied = false; }

void NuMtlStateReset() {  // 80031524
  g_current = nullptr;  // DAT_8040ADB0 (and DAT_8040ADC4 = 1)
  GXSetZCompLoc(GX_TRUE);
  GXSetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);                     // DAT_8040ADB8 / B9 / BC
  GXSetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);      // DAT_8040ADC0 / C5
  GXSetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);  // DAT_8040ADC8 / CC / D0
  GXSetChanMatColor(GX_COLOR0A0, GXColor{0xFF, 0xFF, 0xFF, 0xFF});  // DAT_8040ADD4 = 0xFF
  NuLightForget();  // DAT_8040A3A8 = 0 (and DAT_8040ADB4 / ADD8: the light record and channel record caches)
  GXSetFog(GX_FOG_NONE, 0.0f, 0.0f, 0.0f, 0.0f, GXColor{0xFF, 0xFF, 0xFF, 0xFF});  // DAT_8040A3A4..B0
  GXSetNumTexGens(1);  // DAT_8040ADDD
  GXSetNumTevStages(1);  // DAT_8040ADDC
  init_gx_state();  // konst colour 0 white, K0's alpha for stage 0 (DAT_8040ADE1), stages 0-2 direct, no channel cache
  for (bool& w : g_warp) w = false;  // DAT_8040A3B4..B6 (and the indirect words 80340510..24)
  GXSetCullMode(GX_CULL_NONE);  // DAT_8040A3A0 = 0
}

void NuVideoRequestFrameCopy() { g_frame_wanted = true; }  // 80037170 (DAT_80407F94 = 1: always)

void NuVideoFrameCopy() {  // 80036858's first part
  if (!g_frame_wanted) return;
  if (std::getenv("LSW_TRACE_FRAME_COPY")) std::fprintf(stderr, "[copy] frame copy\n");  // (not in the original)
  g_frame_w = kEfbW, g_frame_h = kEfbH;  // DAT_803404D8 / DA
  if (!PcHeadless()) {
    GXSetTexCopySrc(0, 0, std::uint16_t(g_frame_w), std::uint16_t(g_frame_h));
    GXSetTexCopyDst(std::uint16_t(g_frame_w), std::uint16_t(g_frame_h), GX_TF_RGB565, GX_FALSE);
    GXCopyTex(g_frame, GX_FALSE);
    GXPixModeSync();  // fn_8017FAD8
  }
  g_frame_wanted = false;
}  // 800356FC's DAT_8040A3D8 = 0

void NuMtlSetTimeRate(float frames) { g_time_rate = frames * 0.1f; }  // 80030A0C (DAT_801921AC)
void NuMtlTimeTick() { g_time += g_time_rate; }                     // 80030A20

void NuMtlRippleTick(int retraces) {  // 80033A88 (from the frame end 80025A70)
  // The step by the retraces the last frame took (DAT_8040A3F0): 1 -> 1/60, 2 -> 1/30, else 1/20.
  float step = retraces == 2 ? 1.0f / 30.0f : retraces == 1 ? 1.0f / 60.0f : 0.05f;  // DAT_80192388..90
  if (g_time_rate == 0.0f) return;
  step = step * 0.1f * 3.5f;  // DAT_80192398 x DAT_80407F24 (3.5, never written)
  for (float& r : g_ripple) {
    r += step;
    if (1.0f < r) r -= 1.0f;  // DAT_8019239C
    if (r < 0.0f) r += 1.0f;
  }
}

float g_proj_full[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
void NuMtlSetProjection(const float p[4][4]) {
  g_proj_x = p[0][0], g_proj_y = p[1][1];
  std::memcpy(g_proj_full, p, sizeof g_proj_full);
}
float NuMtlProjectionY() { return g_proj_y; }
const float (*NuMtlProjection())[4] { return g_proj_full; }

const NuMtl* NuMtlCurrent() { return g_current; }

void NuMtlAlphaCmd(const NuAlphaRecord* rec) {  // 80032958
  const int a = (rec && rec->flag) ? (int(rec->alpha) & 0xFF) : 0xFF;
  if (a != g_kalpha) {
    GXSetTevKColor(GX_KCOLOR0, GXColor{0xFF, 0xFF, 0xFF, std::uint8_t(a)});  // (rgb: whatever r31 held)
    g_kalpha = a;
  }
  NuMtl* m = g_current;
  if (!m || !(m->flags & 0x200) || a == 0xFF) return;
  // A faded unlit material with an alpha mode becomes the lit two-stage layout (konst alpha in stage 0).
  m->num_texgens = 1, m->num_stages = 2;
  NuTevStage& s0 = m->stage[0];
  NuTevStage& s1 = m->stage[1];
  s0.chan = GX_COLOR0A0, s0.texmap = GX_TEXMAP_NULL, s0.alpha = tev(0x80220CB0), s0.texcoord = GX_TEXCOORD_NULL;
  if (!(m->flags & 0x1000)) s0.color = (m->flags & 0x400) ? tev(0x80220DF4) : tev(0x80220D88);
  s1.texmap = GX_TEXMAP0, s1.chan = GX_COLOR_NULL, s1.texcoord = GX_TEXCOORD0, s1.alpha = tev(0x80220D1C);
  if (!(m->flags & 0x1000)) {
    if (m->flags & 0x400) s0.color = tev(0x80220EA8);  // (the original writes stage 0's colour here)
    else s1.color = tev(0x80220E84);
  }
  m->flags &= ~0x200;
  NuMtlBind(*m);
}

void NuMtlLoadTexMtx(const Mtx mv, const Mtx nrm) {  // 8002E53C's texture matrices
  const NuMtl* m = g_current;
  if (!m) return;
  switch (m->texgen) {
    case 3: {
      // TEXMTX0 = DAT_801B1C74 {{0.5 px, 0, -0.5, 0}, {0, -0.5 py, -0.5, 0}, {0, 0, -1, 0}} x the model-view:
      // the screen position (projective) on the screen texture.
      Mtx p = {{0.5f * g_proj_x, 0.0f, -0.5f, 0.0f}, {0.0f, -0.5f * g_proj_y, -0.5f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f}};
      Mtx r, s2, t;
      MTXConcat(p, mv, r);
      GXLoadTexMtxImm(r, GX_TEXMTX0, GX_MTX3x4);
      // TEXMTX1 = Trans(0.5, 0.5, 1) x Scale(0.5, -0.5, 0) x the normal matrix: the vertex "normal" (the
      // particle's offset) as the indirect texture's coordinate around its middle.
      MTXScale(s2, 0.5f, -0.5f, 0.0f);
      MTXConcat(s2, nrm, r);
      MTXTrans(t, 0.5f, 0.5f, 1.0f);
      MTXConcat(t, r, r);
      GXLoadTexMtxImm(r, GX_TEXMTX1, GX_MTX3x4);
      break;
    }
    case 1: {  // sphere map from view-space normals: (0.5, -0.5) scale, + 0.5
      Mtx s, t, r;
      MTXScale(s, 0.5f, -0.5f, 0.0f);
      MTXConcat(s, nrm, r);
      MTXTrans(t, 0.5f, 0.5f, 1.0f);
      MTXConcat(t, r, r);
      GXLoadTexMtxImm(r, GX_TEXMTX0, GX_MTX3x4);
      break;
    }
    case 5: {  // UV scroll
      Mtx r;
      MTXIdentity(r);
      r[0][3] = m->scroll[0], r[1][3] = m->scroll[1];
      GXLoadTexMtxImm(r, GX_TEXMTX0, GX_MTX2x4);
      break;
    }
    case 2: {
      // Special 0x81 (on the normal): the GX view (80340404) with its z row negated, inverted; the normal
      // matrix x that, translation cleared; x the light record's environment matrix (+0x38, 800256E4's);
      // row 0 x f, row 1 x -f (f = +0xDC, 1 when 0), row 2 = (0, 0, 0, 1).
      const NuLightRecord* rec = NuLightCurrent();  // DAT_8040ADB4
      if (!rec || std::getenv("LSW_NO_ENVMAP")) break;  // (switch not in the original: A/B test)
      const float f = f32at(m->src + 0xDC) != 0.0f ? f32at(m->src + 0xDC) : 1.0f;  // DAT_80192150 / 5C
      Mtx v, a, r;
      const NuDlCamera& cam = NuDlCurrentCamera();
      for (int i = 0; i < 3; ++i)
        for (int k = 0; k < 4; ++k) v[i][k] = i == 2 ? -cam.view[i][k] : cam.view[i][k];
      MTXInverse(v, v);
      MTXConcat(nrm, v, a);
      a[0][3] = a[1][3] = a[2][3] = 0.0f;
      MTXConcat(a, rec->env, r);
      for (int k = 0; k < 3; ++k) r[0][k] *= f, r[1][k] = -(r[1][k] * f);
      r[2][0] = r[2][1] = r[2][2] = 0.0f, r[2][3] = 1.0f;
      static const bool trace = std::getenv("LSW_TRACE_ENVMAP") != nullptr;  // (trace not in the original)
      static int traced = 0;
      if (trace && traced < 6 && ++traced)
        std::printf("[envmap] mtl %p f %.3f row0 %.3f %.3f %.3f %.3f row1 %.3f %.3f %.3f %.3f\n", (const void*)m, f, r[0][0],
                    r[0][1], r[0][2], r[0][3], r[1][0], r[1][1], r[1][2], r[1][3]);
      GXLoadTexMtxImm(r, GX_TEXMTX0, GX_MTX3x4);
      break;
    }
    case 4: {
      // TEXMTX0 as kind 3; TEXMTX1 = DAT_801B1CA4 {{1, 0, 0, F28}, {0, 0, 1, F2C}, {0, -5e-5, 0, -0.5}} on the
      // model-space position: x / z scrolled by DAT_80407F28 / 2C, projective by height.
      Mtx p = {{0.5f * g_proj_x, 0.0f, -0.5f, 0.0f}, {0.0f, -0.5f * g_proj_y, -0.5f, 0.0f}, {0.0f, 0.0f, -1.0f, 0.0f}};
      Mtx r;
      MTXConcat(p, mv, r);
      GXLoadTexMtxImm(r, GX_TEXMTX0, GX_MTX3x4);
      Mtx q = {{1.0f, 0.0f, 0.0f, g_ripple[0]}, {0.0f, 0.0f, 1.0f, g_ripple[1]}, {0.0f, -5e-05f, 0.0f, -0.5f}};
      GXLoadTexMtxImm(q, GX_TEXMTX1, GX_MTX3x4);
      break;
    }
    case 6: {
      // Special 0x86: TEXMTX0 = kind 5's UV scroll (identity, offsets +0x94 / +0x98), the offsets added twice
      // with flag 4 (always: 0x86 forces scroll mode 2); TEXMTX1 = kind 4's ripple matrix DAT_801B1CA4. The bind
      // (800316D4) enables the indirect stage on texcoord 1 / map 1 but sets no warp: a warp left on that TEV stage
      // by an earlier kind 3 / 4 material (until a one-texgen material resets it) still applies.
      Mtx r;
      MTXIdentity(r);
      r[0][3] = m->scroll[0], r[1][3] = m->scroll[1];
      if (m->flags & 4) r[0][3] += m->scroll[0], r[1][3] += m->scroll[1];
      GXLoadTexMtxImm(r, GX_TEXMTX0, GX_MTX2x4);
      Mtx q = {{1.0f, 0.0f, 0.0f, g_ripple[0]}, {0.0f, 0.0f, 1.0f, g_ripple[1]}, {0.0f, -5e-05f, 0.0f, -0.5f}};
      GXLoadTexMtxImm(q, GX_TEXMTX1, GX_MTX3x4);
      break;
    }
    default: break;
  }
}

void NuMtlUpdate(float dt) {  // 800339C0 (wrap at 1.0 / 0.0: 80192380 / 80192384)
  for (NuMtl* m : g_scrolling) {
    if (!m || !(m->flags & 4)) continue;
    for (int k = 0; k < 2; ++k) {
      if (m->scroll_mode[k] != 2) continue;
      float v = m->scroll_speed[k] * dt + m->scroll[k];
      if (v > 1.0f) v -= 1.0f;
      if (v < 0.0f) v += 1.0f;
      m->scroll[k] = v;
    }
  }
}

void NuMtlSetTexture(NuMtl& m) {  // 80032AB0
  if (!m.compiled) return;  // (the port compiles at first bind, from m.tid: nothing to rebuild yet)
  const std::uint8_t* hdr = NuTexHeader(m.tid);  // DAT_8021FCB0[tid - 1]
  if (!hdr) return;  // (not in the original)
  const std::uint8_t* s = m.src;
  const std::uint16_t w = be16(hdr + 4), h = be16(hdr + 6), fmt = be16(hdr + 8), mips = be16(hdr + 0x0A);
  const bool mip = mips != 1;
  const std::uint8_t* data = Rel(hdr + 0x0C);
  if (std::uint16_t(fmt - 8) < 2) {  // C4 / C8
    m.flags |= 0x40;
    GXInitTlutObj(&m.tlut, Rel(hdr + 0x38), GX_TL_RGB5A3, fmt == GX_TF_C4 ? 0x10 : 0x100);
    GXInitTexObjCI(&m.tex, data, w, h, GXCITexFmt(fmt), wrap(s[0xBB]), wrap(s[0xBC]), mip, 0);
  } else {
    m.flags &= ~0x40;
    GXInitTexObj(&m.tex, data, w, h, GXTexFmt(fmt), wrap(s[0xBB]), wrap(s[0xBC]), mip);  // 80181374
  }
  if (mip) GXInitTexObjLOD(&m.tex, GX_LIN_MIP_LIN, GX_LINEAR, 0.0f, float(mips - 1), -0.5f, GX_FALSE, GX_FALSE, kAniso);
  else GXInitTexObjLOD(&m.tex, GX_LINEAR, GX_LINEAR, 0.0f, 0.0f, 0.0f, GX_FALSE, GX_FALSE, GX_ANISO_1);
}

void NuMtlForget(const NuMtl* m) {  // 80033EA4
  for (NuMtl*& slot : g_scrolling)
    if (slot == m) slot = nullptr;
  if (g_current == m) g_current = nullptr;
}

}  // namespace lsw
