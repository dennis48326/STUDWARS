// nu2api nu3d/ngc/ngc_mtl.c: material compile (8014A22C) and bind (80148AFC), the TEV stage tables
// (80148170), UV scroll (LSW1 800339C0). Port, see ngc_mtl.hpp.
#include "nu2/ngc_mtl.hpp"

#include "tot/port.hpp"
#include "nu2/ngc_light.hpp"
#include "nu2/ngc_tex.hpp"
#include "nu2/nudlist.hpp"
#include "nu2/nugscn.hpp"
#include "nu2/numath.hpp"
#include "platform/pc_frame.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>


namespace tot {

// PC (not in the original): the mip-mapped textures ask for anisotropic filtering, at the strength the F1 overlay
// sets (pc_gfx.cpp: 1 = off, the original's look). The console's own: GX_ANISO_1.
constexpr GXAnisotropy kAniso = GX_ANISO_4;

namespace {

NuMtl* g_current = nullptr;  // DAT_8040ADB0

// LSW1 80220CB0..LSW1 80220F13: the TEV stage tables (words; filled by 80148170).
std::int32_t g_tev[(0x802ABD80 - 0x802ABAB0) / 4];  // 802ABAB0.. (the channel records start at 802ABD80)
const std::int32_t* tev(std::uint32_t addr) { return &g_tev[(addr - 0x802ABAB0) / 4]; }
// LSW1 80220F14..: the channel records (80148524).
NuChanRec g_chan_lit_vtx{1, GX_SRC_VTX, GX_SRC_VTX};  // LSW1 80220F14
NuChanRec g_chan_lit{1, GX_SRC_REG, GX_SRC_VTX};      // LSW1 80220F20
NuChanRec g_chan_vtx{0, GX_SRC_VTX, GX_SRC_VTX};      // LSW1 80220F2C
NuChanRec g_chan_reg{0, GX_SRC_REG, GX_SRC_VTX};      // LSW1 80220F38
NuChanRec g_chan_none{0, GX_SRC_REG, GX_SRC_REG};     // LSW1 80220F44
bool g_tables = false;

// The bind's state cache (80148944 resets it): the channel record and the konst alpha.
const NuChanRec* g_chan = nullptr;  // DAT_80404820
int g_dst_alpha = 0xFF;             // DAT_80403AA8
GXColor g_mat_colour{0xFF, 0xFF, 0xFF, 0xFF};  // DAT_80403A74: the material colour last set
bool g_geom_colour = false;         // DAT_80403AA0: a geometry's colour (8014B8E0) is set instead
GXColor g_geom_last{};              // DAT_80403AA4
bool same_colour(GXColor a, GXColor b) { return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a; }
int g_kalpha = -1;                  // DAT_8040ADE1

// LSW1 80220FBC: the materials with flag 4 (UV scroll), 0x80 slots.
NuMtl* g_scrolling[0x80] = {};

// The screen texture (ngc_video 8014D07C / 8014F3D8 / 8014F460): DAT_8040A3D4, a half-size RGB565 copy of
// the EFB (render mode fbWidth x efbHeight, DAT_LSW1 803404D8 / DA: 640 x 480 here), made at most once a frame
// (DAT_8040A3D8, cleared by 8014D2A4) at the first bind of a screen material (flag 0x100).
constexpr int kEfbW = 640, kEfbH = 480;
alignas(32) std::uint8_t g_screen[(kEfbW / 2) * (kEfbH / 2) * 2];
bool g_screen_copied = false;  // DAT_8040A3D8

// The frame texture (DAT_8040A3DC, 8014D07C: made when DAT_80407F94, 1 in the DOL): a full-size RGB565 copy of
// the EFB, taken at the frame's end (8014E4DC) when 8014F4E8 asked for one (DAT_80407F5C); its size is the last
// copy's (DAT_8040A3E0 / E4, 0 until then).
alignas(32) std::uint8_t g_frame[kEfbW * kEfbH * 2];
int g_frame_w = 0, g_frame_h = 0;  // DAT_8040A3E0 / DAT_8040A3E4
bool g_frame_wanted = false;       // DAT_80407F5C

// 8014F424(obj, wrap s, wrap t): the frame texture object (8 x 8 before the first copy; RGB565, no mip).
void frame_tex(GXTexObj* t, GXTexWrapMode ws, GXTexWrapMode wt) {
  const int w = (g_frame_w && g_frame_h) ? g_frame_w : 8, h = (g_frame_w && g_frame_h) ? g_frame_h : 8;
  GXInitTexObj(t, g_frame, std::uint16_t(w), std::uint16_t(h), GX_TF_RGB565, ws, wt, GX_FALSE);
}

// 8014F3D8(obj, wrap s, wrap t): the screen texture object (8 x 8 when the size is 0; no mip).
void screen_tex(GXTexObj* t, GXTexWrapMode ws, GXTexWrapMode wt) {
  GXInitTexObj(t, g_screen, kEfbW / 2, kEfbH / 2, GX_TF_RGB565, ws, wt, GX_FALSE);
}

// 8014F460: the copy, once a frame: source the whole EFB, destination half size (box-filtered), RGB565,
// then fn_801ED7F8 (GXPixModeSync). (Headless: no aurora, no copy.)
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

// 80148524's textures for the indirect stage: 802AC028 (texgen 3), 64 x 64 GX_TF_RGBA8, clamp, no mip,
// LOD (0, 0, 0, linear). Linear bytes at y x 256 + x x 4 = {min(4x, 255), 0x80, 0x80, min(4y, 255)}, tiled
// by 80147E94 (4 x 4 blocks: bytes 0-1 of each pixel into the AR half, 2-3 into the GB half), so the texel
// reads A = 4x, R = 0x80, G = 0x80, B = 4y.
alignas(32) std::uint8_t g_ind3_data[64 * 64 * 4];
GXTexObj g_ind3{};
// 802B0060 (texgens 4 and 6): 128 x 128 GX_TF_RGBA8 (LSW1 64 x 64), repeat, no mip, LOD (0, 0, 0, linear).
// Linear bytes at y x 512 + x x 4 = {(sin(x / 128 turn) + 1) x 127, 0x80, 0x80, (cos(y / 128 turn) + 1) x 127},
// tiled by 80147E94: the texel reads A = the sine of x, R = G = 0x80, B = the cosine of y.
alignas(32) std::uint8_t g_ind4_data[128 * 128 * 4];
GXTexObj g_ind4{};
// DAT_80407EF4 (80147DFC: 0.1 x the frame's dt in 1/60 s, 0 in a paused menu) and DAT_80407EF0 (80147E10: its
// sum, read by 80147C6C for 8014273C's display lists).
float g_time_rate = 0.1f, g_time = 0.0f;
// DAT_80407F28 / 2C: texgen 4's TEXMTX1 offsets (8014B32C), in [0, 1).
float g_ripple[2] = {0.0f, 0.0f};
// 80147E94: linear 4-byte pixels -> the GX RGBA8 layout.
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
  static std::uint8_t lin4[128 * 128 * 4];
  for (int x = 0; x < 128; ++x)
    for (int y = 0; y < 128; ++y) {
      std::uint8_t* px = lin4 + y * 512 + x * 4;
      const float sn = NuSin(std::uint32_t(int(float(x) * 0.0078125f * 65536.0f)));  // DAT_802146A0 / A4
      const float cs = NuCos(std::uint32_t(int(float(y) * 0.0078125f * 65536.0f)));
      px[0] = std::uint8_t(int((sn + 1.0f) * 127.0f)), px[1] = 0x80, px[2] = 0x80;  // DAT_802146A8 / AC
      px[3] = std::uint8_t(int((cs + 1.0f) * 127.0f));
    }
  tile_rgba8(lin4, g_ind4_data, 128, 128);
  GXInitTexObj(&g_ind4, g_ind4_data, 128, 128, GX_TF_RGBA8, GX_REPEAT, GX_REPEAT, GX_FALSE);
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

// 80148944's part: the TEV state the bind assumes (konst colour 0 white, stage 0's konst alpha = K0's).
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

void NuMtlInitTables() {  // 80148170 + 80148524's channel records
  if (g_tables) return;
#define T(off, v) g_tev[(off) / 4] = (v)
#include "nu2/ngc_tev_init.inc"
#undef T
  make_ind_textures();  // (80148524)
  g_tables = true;
}

// The compile's mode globals DAT_80401EE0 (gate) with DAT_80401EB0 / EB4 / EB8: 0 in main.dol and stored by no
// function in the decompile, so their branches (alpha mode 1 and no culling for every material, +0xC1 set, no z
// writes, other TEV colour entries) never run. Kept as constants.
constexpr bool kModeEE0 = false, kModeEB0 = false, kModeEB4 = false, kModeEB8 = false;

void NuMtlCompile(NuMtl& m) {  // 8014A22C
  NuMtlInitTables();
  const std::uint8_t* s = m.src;
  const std::uint8_t special = s[0x119];
  // The description bytes the compile rewrites first (it writes the record itself; the port keeps copies):
  // 0x82 loses its alpha mode (+0xB8); 0x81..0x85 become lighting kind 2 (+0xBF) without vertex colour (+0xC0);
  // +0xC0 counts only for kind 2; 0xA0 draws both sides (+0xBD = 2); +0xC1 set -> +0xCE = 1; 0x86 without a U
  // scroll mode (+0x102) gets mode 2, offset and speed 0 (DAT_80214784).
  std::uint8_t amode = special == 0x82 ? 0 : s[0xB8];
  const bool forced2 = special >= 0x81 && special <= 0x85;
  const std::uint8_t kind = forced2 ? 2 : s[0xBF];
  const std::uint8_t vcol = (kind == 2 && !forced2) ? s[0xC0] : 0;
  std::uint8_t cullb = s[0xBD];
  std::uint8_t c1 = s[0xC1];
  if (kModeEE0) {
    if (kModeEB0) c1 = 1;
    if (kModeEB8) cullb = 2;
  }
  if (special == 0xA0) cullb = 2;
  m.flag_ce = c1 != 0;
  if (kModeEE0) {
    if (amode == 0 && s[0xC2] != 1) amode = 1;
    if (s[0xC2] != 1) cullb = 2;
  }
  float u0 = f32at(s + 0x104), v0 = f32at(s + 0x108);
  if (special == 0x86 && s[0x102] == 0) u0 = 0.0f;
  const std::uint8_t* hdr = m.tid > 0 ? NuTexHeader(m.tid) : nullptr;
  if (hdr) {
    if (reinterpret_cast<std::uintptr_t>(Rel(hdr + 0x0C)) & 0x1F) std::fprintf(stderr, "[ngc_mtl] Misaligned texture image data\n");
    if (be32(hdr) & 8) m.tid = 0;  // header flag 8: the material drops its texture id (the header stays in hand)
  }
  m = NuMtl{m.src, m.index, m.tid, m.next, m.uses, false, m.flag_ce};  // FUN_801C205C(param_1, 0, 0xA0)
  m.scroll_mode[0] = s[0x102], m.scroll_mode[1] = s[0x103];
  m.scroll_speed[0] = f32at(s + 0x10C), m.scroll_speed[1] = f32at(s + 0x110);
  if (special == 0x86 && s[0x102] == 0) m.scroll_mode[0] = 2, m.scroll_speed[0] = 0.0f;
  m.compiled = true;
  m.dst_alpha = c1 ? 1 : s[0xCE];
  // 0x82 / 0x84 / 0x97 / 0xA3 are screen materials: flag 0x100, the screen texture 8014F3D8 (clamp), no mip;
  // 0x97 / 0xA3 also flag 0x2000 (a fresh copy at every bind). 0x83 counts as textured too (with a texture of its
  // own; without one the original would read address 0: the port leaves the texture object unset).
  const bool screen = special == 0x82 || special == 0x84 || special == 0x97 || special == 0xA3;
  if (m.tid > 0 || m.tid == -1 || m.tid == -100 || screen || special == 0x83) {
    const bool tex = m.tid > 0 && hdr;
    const std::uint16_t w = tex ? be16(hdr + 4) : 0, h = tex ? be16(hdr + 6) : 0;
    const std::uint16_t fmt = tex ? be16(hdr + 8) : 0, mips = tex ? be16(hdr + 0x0A) : 1;
    bool mip = tex && mips != 1;  // iVar15
    const std::uint8_t* data = tex ? Rel(hdr + 0x0C) : nullptr;
    if (m.tid == -100) {
      m.flags |= 0x4000;
    } else if (screen) {
      mip = false;
      m.flags |= 0x100;
      screen_tex(&m.tex, GX_CLAMP, GX_CLAMP);
      if (special == 0x97 || special == 0xA3) m.flags |= 0x2000;
    } else if (m.tid == -1) {
      mip = false;
      m.flags |= 8;
      frame_tex(&m.tex, GX_CLAMP, GX_CLAMP);  // 8014F424(obj, 0, 0)
    } else if (!tex) {
    } else if (fmt == GX_TF_C4 || fmt == GX_TF_C8) {
      const std::uint8_t* tl = Rel(hdr + 0x38);
      if (reinterpret_cast<std::uintptr_t>(tl) & 0x1F)
        std::fprintf(stderr, "[ngc_mtl] Misaligned texture palette data\n");
      m.flags |= 0x40;
      GXInitTlutObj(&m.tlut, tl, GX_TL_RGB5A3, fmt == GX_TF_C4 ? 0x10 : 0x100);
      GXInitTexObjCI(&m.tex, data, w, h, GXCITexFmt(fmt), wrap(s[0xBB]), wrap(s[0xBC]), mip, 0);
    } else {
      GXInitTexObj(&m.tex, data, w, h, GXTexFmt(fmt), wrap(s[0xBB]), wrap(s[0xBC]), mip);
    }
    if (m.flags & 0x4000) {
    } else if (mip) GXInitTexObjLOD(&m.tex, GX_LIN_MIP_LIN, GX_LINEAR, 0.0f, float(mips - 1), -0.5f, GX_FALSE, GX_FALSE, GX_ANISO_1);
    else GXInitTexObjLOD(&m.tex, GX_LINEAR, GX_LINEAR, 0.0f, 0.0f, 0.0f, GX_FALSE, GX_FALSE, GX_ANISO_1);
    // Texgen kind by special kind; UV scroll (+0x102 / +0x103 in 1..4: LSW1 1..2) -> flag 4, kind 5 when plain.
    if (special == 0x81 || special == 0x85) m.texgen = 2;
    else if (special == 0x83) m.texgen = 1;
    else if (special == 0x82 || special == 0x97) m.texgen = 3;
    else if (special == 0x84) m.texgen = 4;
    else if (special == 0x86) m.texgen = 6;
    m.scroll[0] = m.scroll[1] = 0.0f;
    if (std::uint8_t(m.scroll_mode[0] - 1) < 4) m.flags |= 4, m.scroll[0] = u0;
    if (std::uint8_t(m.scroll_mode[1] - 1) < 4) m.flags |= 4, m.scroll[1] = v0;
    if ((m.flags & 4) && !m.texgen) m.texgen = 5;
    m.flags |= 0x20;
  }
  // Alpha (blend) mode +0xB8 -> GXSetBlendMode(type, src, dst). (11 is new in TOT: as 0.)
  if (amode) m.flags |= 0x80;
  auto blend = [&](int t, int sf, int df) { m.blend_type = t, m.blend_src = sf, m.blend_dst = df; };
  switch (amode) {
    case 0: case 11: blend(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO); break;
    case 1: case 10: blend(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA); break;
    case 2: blend(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_ONE); break;
    case 3: blend(GX_BM_SUBTRACT, GX_BL_ZERO, GX_BL_ZERO), m.flags |= 0x800; break;
    case 4: blend(GX_BM_BLEND, GX_BL_DSTCLR, GX_BL_SRCALPHA), m.flags |= 0x1000; break;
    case 5: blend(GX_BM_BLEND, GX_BL_ZERO, GX_BL_INVSRCALPHA); break;
    case 6: blend(GX_BM_BLEND, GX_BL_DSTCLR, GX_BL_SRCALPHA), m.flags |= 0x400; break;
    case 7: blend(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_ZERO); break;
    default: std::fprintf(stderr, "[ngc_mtl] Invalid alpha mode\n");  // (the cleared state: NONE, ZERO, ZERO)
             m.blend_type = GX_BM_NONE, m.blend_src = GX_BL_ZERO, m.blend_dst = GX_BL_ZERO;
  }
  // Z mode +0xBE (other values: the cleared state, z off / NEVER).
  switch (s[0xBE]) {
    case 0: m.z_enable = 1, m.z_func = GX_LEQUAL, m.z_update = 1; break;
    case 1: m.z_enable = 1, m.z_func = GX_LEQUAL, m.z_update = 0; break;
    case 2: m.z_enable = 1, m.z_func = GX_ALWAYS, m.z_update = 1; break;
    case 3: m.z_enable = 0, m.z_func = GX_ALWAYS, m.z_update = 0; break;
    default: m.z_enable = 0, m.z_func = GX_NEVER, m.z_update = 0; break;
  }
  if (kModeEE0 && kModeEB4) m.z_update = 0;
  // Alpha test: function +0xC2, reference +0xC3 (PS2 0..0x80 -> x2), kind +0xC4. TOT keeps a second function,
  // the first's complement (+0x4C), for the two-pass draw.
  if (amode == 0 || s[0xC2] == 1) {
    m.alpha_func = GX_ALWAYS, m.alpha_func2 = GX_NEVER, m.z_comp_loc = 1;
  } else {
    const std::uint8_t r = s[0xC3];
    m.alpha_ref = r < 0x7F ? std::uint8_t(r > 9 ? r * 2 - 10 : r * 2) : 0xFF;
    m.alpha_func = GX_NEVER, m.alpha_func2 = GX_NEVER;
    switch (s[0xC2]) {
      case 0: m.alpha_func = GX_NEVER, m.alpha_func2 = GX_ALWAYS; break;
      case 2: m.alpha_func = GX_LESS, m.alpha_func2 = GX_GEQUAL; break;
      case 3: m.alpha_func = GX_LEQUAL, m.alpha_func2 = GX_GREATER; break;
      case 4: m.alpha_func = GX_EQUAL, m.alpha_func2 = GX_NEQUAL; break;
      case 5: m.alpha_func = GX_GEQUAL, m.alpha_func2 = GX_LESS; break;
      case 6: m.alpha_func = GX_GREATER, m.alpha_func2 = GX_LEQUAL; break;
      case 7: m.alpha_func = GX_NEQUAL, m.alpha_func2 = GX_EQUAL; break;
      default: break;
    }
    m.z_comp_loc = 0;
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
          m.z_comp_loc = 0, m.flags |= 0x10;  // drawn twice: z only, then colour (80145F8C)
        }
        break;
      default: break;
    }
  }
  if (!(m.flags & 0x20)) m.z_comp_loc = 0;
  if (hdr && (be32(hdr) & 0x10)) m.z_update = 1;
  // Cull +0xBD: 0 back, 1 front, 2 none; 3 (LSW1: all) is left cleared in TOT = none.
  switch (cullb) {
    case 0: m.cull = GX_CULL_BACK; break;
    case 1: m.cull = GX_CULL_FRONT; break;
    default: m.cull = GX_CULL_NONE; break;
  }
  // Channel record: 0x81 / 0x83 / 0x85 none; kind 2 unlit (vertex colour with +0xC0 = 1, else the material's
  // colour and the vertex alpha); kinds 0, 1, 3 lit (flag 2). Other kinds leave it unset.
  if (special == 0x81 || special == 0x83 || special == 0x85) {
    m.chan = &g_chan_none;
  } else if (kind == 2) {
    m.chan = vcol == 1 ? &g_chan_vtx : &g_chan_reg;
  } else if (kind <= 3) {
    m.flags |= 2;
    m.chan = vcol == 1 ? &g_chan_lit_vtx : &g_chan_lit;
  }
  // Colour +0xD8 / +0xDC / +0xE0 (LSW1 +0xD0..): textured x127, untextured x255 (PS2 0x80 = 1.0); alpha +0xF8
  // x127 (x63 for 0x81 / 0x85). 0x84 halves red and green and takes 0.7 of blue (DAT_802147A8 / AC).
  const float k = (m.flags & 0x20) ? 127.0f : 255.0f;
  const float ka = (special == 0x81 || special == 0x85) ? 63.0f : 127.0f;
  int r = int(f32at(s + 0xD8) * k), g = int(f32at(s + 0xDC) * k) & 0xFF, b = int(f32at(s + 0xE0) * k) & 0xFF;
  if (special == 0x84) r = int(float(r & 0xFF) * 0.5f), g = int(float(g) * 0.5f) & 0xFF, b = int(float(b) * 0.7f) & 0xFF;
  m.color = GXColor{std::uint8_t(r), std::uint8_t(g), std::uint8_t(b), std::uint8_t(int(f32at(s + 0xF8) * ka))};
  // TEV stages (TOT's tables at 802ABAB0).
  const std::uint16_t u = m.flags;
  NuTevStage& s0 = m.stage[0];
  NuTevStage& s1 = m.stage[1];
  if (!(u & 0x20)) {  // untextured: the rasterised colour, konst x rasterised alpha
    m.num_stages = 1, m.num_texgens = 0;
    s0 = NuTevStage{GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0, tev(0x802ABBAC), tev(0x802ABB1C)};
    if (u & 0x1000) s0.color = tev(0x802ABB88);
  } else if (kind == 2) {  // unlit textured: texture x rasterised (x2)
    m.num_stages = 1, m.num_texgens = 1;
    s0 = NuTevStage{GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0, nullptr, tev(0x802ABAD4)};
    s0.color = (u & 0x1000) ? tev(0x802ABB88)
               : kModeEE0 ? ((u & 0x400) ? tev(0x802ABCCC) : tev(0x802ABC84))
                          : ((u & 0x400) ? tev(0x802ABCA8) : tev(0x802ABC60));
    if (m.flags & 0x80) m.flags |= 0x200;
  } else {  // lit textured: the lit colour, then x texture (x2)
    m.num_texgens = 1, m.num_stages = 2;
    s0 = NuTevStage{GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0,
                    tev(vcol == 1 || kModeEE0 ? 0x802ABC3C : 0x802ABBAC), tev(0x802ABAB0)};
    s1 = NuTevStage{GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL, tev(0x802ABCF0), tev(0x802ABB40)};
    if (u & 0x1000) s1.color = tev(0x802ABB88);
  }
  if (m.num_texgens == 1 && (std::uint8_t(m.texgen - 3) < 2 || m.texgen == 6)) m.num_texgens = 2;
  // 802ABE28 (0x80 slots): register UV-scrolling materials.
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

void NuMtlBind(NuMtl& m) {  // 80148AFC
  static const bool once = (init_gx_state(), true);
  (void)once;
  g_current = &m;
  // (The first branch, a debug material browser with DAT_80401EBC / EC0 (0 in main.dol), is off. TOT dropped
  // LSW1's four-texture materials, flag 1.)
  if (m.flags & 0x20) {
    if (m.flags & 0x4000) {
      stub_hit(0x801679CC, "movie texture (the movie player is not ported)");
    } else {
      if (m.flags & 8) frame_tex(&m.tex, GX_CLAMP, GX_CLAMP);  // 8014F424 (the last copy's size)
      if (m.flags & 0x100) {  // the screen texture: 0x2000 forces a fresh copy (8014F64C), then 8014F3D8 + copy
        if (m.flags & 0x2000) g_screen_copied = false;
        screen_tex(&m.tex, GX_CLAMP, GX_CLAMP);
        screen_copy();
      }
      if (m.flags & 0x40) {
        GXLoadTlut(&m.tlut, GX_TLUT0);
        GXTexObj t = m.tex;
        GXInitTexObjTlut(&t, GX_TLUT0);  // fn_801EF4B0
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
  // Destination alpha by the record's +0xCE (TOT; cached in DAT_80403AA8): 0 = alpha writes on, constant 0x3F;
  // 1 = on, constant 0; 2 = alpha writes off; other values leave it.
  if (m.dst_alpha != g_dst_alpha) {
    if (m.dst_alpha == 0) GXSetAlphaUpdate(GX_TRUE), GXSetDstAlpha(GX_TRUE, 0x3F);
    else if (m.dst_alpha == 1) GXSetAlphaUpdate(GX_TRUE), GXSetDstAlpha(GX_TRUE, 0);
    else if (m.dst_alpha == 2) GXSetAlphaUpdate(GX_FALSE);
    g_dst_alpha = m.dst_alpha;
  }
  // Culling: DAT_80401ED0 = 0 and the byte DAT_80401EE4 = 1 in main.dol, so the material's cull mode is set
  // (LSW1 drew everything but "cull all" from both sides).
  GXSetCullMode(GXCullMode(m.cull));
  // Channel: an unlit record sets colour and alpha; a lit one only the alpha (80149AE8 sets the colour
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
    // The material colour, only when a register source reads it (TOT), and when a geometry's colour (8014B8E0)
    // replaced it or it changed (DAT_80403A74 / DAT_80403AA0).
    if ((rec->mat_src == 0 || rec->alpha_src == 0) && (g_geom_colour || !same_colour(g_mat_colour, m.color))) {
      GXSetChanMatColor(GX_COLOR0A0, m.color);
      g_mat_colour = m.color, g_geom_colour = false;
    }
  } else {
    stub_hit(0x8014A22C, "material without a channel record (lighting kind > 3)");
  }
  NuLightForget();  // DAT_80403A78 = 0
  NuFogMaterialChanged();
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
  int ws = 0;  // unaff_r27: the stage the indirect warp goes on
  if (m.src && m.src[0x119] == 0xA3) {
    // Special 0xA3 (TOT): the texture's grey: (R + G + B) x 0x55 / 255 through the swap tables 1-3 (RRRA, GGGA,
    // BBBA), summed over three stages; alpha = rasterised alpha x konst alpha. TEV colour 1 = 0x555555 (its alpha
    // byte is whatever r28 held: unread).
    GXSetNumTexGens(1);
    GXSetNumTevStages(3);
    GXSetTevColor(GX_TEVREG0, GXColor{0x55, 0x55, 0x55, 0xFF});
    GXSetTexCoordGen(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
    GXSetTexCoordGen(GX_TEXCOORD2, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
    GXSetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP1, GX_TEV_SWAP1);
    GXSetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
    GXSetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_TEXC, GX_CC_C0, GX_CC_ZERO);
    GXSetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_FALSE, GX_TEVPREV);
    GXSetTevSwapMode(GX_TEVSTAGE1, GX_TEV_SWAP2, GX_TEV_SWAP2);
    GXSetTevOrder(GX_TEVSTAGE1, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
    GXSetTevColorIn(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_TEXC, GX_CC_C0, GX_CC_CPREV);
    GXSetTevColorOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_FALSE, GX_TEVPREV);
    GXSetTevSwapMode(GX_TEVSTAGE2, GX_TEV_SWAP3, GX_TEV_SWAP3);
    GXSetTevOrder(GX_TEVSTAGE2, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    GXSetTevColorIn(GX_TEVSTAGE2, GX_CC_ZERO, GX_CC_TEXC, GX_CC_C0, GX_CC_CPREV);
    GXSetTevColorOp(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    GXSetTevAlphaIn(GX_TEVSTAGE2, GX_CA_ZERO, GX_CA_RASA, GX_CA_KONST, GX_CA_ZERO);
    GXSetTevAlphaOp(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    ws = 1;
  } else {
  GXSetTevSwapMode(GX_TEVSTAGE0, GX_TEV_SWAP0, GX_TEV_SWAP0);
  GXSetTevSwapMode(GX_TEVSTAGE1, GX_TEV_SWAP0, GX_TEV_SWAP0);
  GXSetTevSwapMode(GX_TEVSTAGE2, GX_TEV_SWAP0, GX_TEV_SWAP0);
  if (m.flags & 0x800) {  // blend mode 3 (subtract)
    // (Flag 0x8000 takes the rasterised colour where ONE stands: no compile sets it.)
    const GXTevColorArg one = (m.flags & 0x8000) ? GX_CC_RASC : GX_CC_ONE;
    if (!(m.flags & 0x20)) {
      GXSetNumTexGens(1);
      GXSetNumTevStages(1);
      GXSetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0);
      GXSetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);
      GXSetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, one, GX_CC_RASA, GX_CC_ZERO);
      ws = 0;
    } else {
      GXSetNumTexGens(1);
      GXSetNumTevStages(3);
      GXSetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
      GXSetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_TEXC, GX_CC_ONE, GX_CC_ZERO);
      GXSetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_FALSE, GX_TEVPREV);
      GXSetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_KONST, GX_CA_TEXA, GX_CA_ZERO);
      GXSetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_FALSE, GX_TEVPREV);
      GXSetTevOrder(GX_TEVSTAGE1, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0);
      GXSetTevColorOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_FALSE, GX_TEVPREV);
      GXSetTevAlphaIn(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_RASA, GX_CA_APREV, GX_CA_ZERO);
      GXSetTevAlphaOp(GX_TEVSTAGE1, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_FALSE, GX_TEVPREV);
      GXSetTevColorIn(GX_TEVSTAGE1, GX_CC_ZERO, (m.flags & 0x8000) ? GX_CC_RASC : GX_CC_ONE, GX_CC_CPREV, GX_CC_ZERO);
      GXSetTevOrder(GX_TEVSTAGE2, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR_NULL);
      GXSetTevColorIn(GX_TEVSTAGE2, GX_CC_ZERO, GX_CC_CPREV, GX_CC_APREV, GX_CC_ZERO);
      GXSetTevColorOp(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);
      GXSetTevAlphaIn(GX_TEVSTAGE2, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
      GXSetTevAlphaOp(GX_TEVSTAGE2, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);
      ws = 1;
    }
  } else {
    GXSetNumTexGens(m.num_texgens);
    GXSetNumTevStages(m.num_stages);
    for (int i = 0; i < m.num_stages; ++i) set_stage(GXTevStageID(i), m.stage[i], i == m.num_stages - 1);
    ws = std::max(0, m.num_stages - 1);
  }
  }
  // Two texgens (kinds 3 / 4 / 6): one indirect stage reading texture coordinate 1 / texture map 1 that warps
  // stage ws's texture coordinate (signed offsets, added, matrix 1 with scale exponent 1).
  if (m.num_texgens == 2) {
    GXSetNumIndStages(1);  // fn_801F0298(1)
    GXSetIndTexOrder(GX_INDTEXSTAGE0, GX_TEXCOORD1, GX_TEXMAP1);
    if (m.texgen == 3) {  // matrix {{k, 0, 0}, {0, k, 0}}, k = +0xE4 (LSW1 +0xDC), texture 802AC028
      const float k = f32at(m.src + 0xE4);
      const float mt[2][3] = {{k, 0.0f, 0.0f}, {0.0f, k, 0.0f}};
      GXSetTevIndWarp(GXTevStageID(ws), GX_INDTEXSTAGE0, GX_TRUE, GX_FALSE, GX_ITM_1);
      GXSetIndTexMtx(GX_ITM_1, mt, 1);
      GXLoadTexObj(&g_ind3, GX_TEXMAP1);
    } else if (m.texgen == 4) {  // matrix 2 x 0.01 (DAT_802146B8 x BC; LSW1 0.01), texture 802B0060
      const float mt[2][3] = {{0.02f, 0.0f, 0.0f}, {0.0f, 0.02f, 0.0f}};
      GXSetTevIndWarp(GXTevStageID(ws), GX_INDTEXSTAGE0, GX_TRUE, GX_FALSE, GX_ITM_1);
      GXSetIndTexMtx(GX_ITM_1, mt, 1);
      GXLoadTexObj(&g_ind4, GX_TEXMAP1);
    } else if (m.texgen == 6) {  // TOT: matrix 80238E40 {{0.01, 0, 0}, {0, 0.01, 0}}, texture 802B0060
      const float mt[2][3] = {{0.01f, 0.0f, 0.0f}, {0.0f, 0.01f, 0.0f}};
      GXSetTevIndWarp(GXTevStageID(ws), GX_INDTEXSTAGE0, GX_TRUE, GX_FALSE, GX_ITM_1);
      GXSetIndTexMtx(GX_ITM_1, mt, 1);
      GXLoadTexObj(&g_ind4, GX_TEXMAP1);
    }
    if (ws < 3) g_warp[ws] = true;
  } else {
    GXSetNumIndStages(0);  // fn_801F0298(0)
    for (int i = 0; i < 3; ++i)
      if (g_warp[i]) GXSetTevDirect(GXTevStageID(i)), g_warp[i] = false;
  }
}

void NuMtlGeomColour(std::uint32_t rgba) {  // 8014B8E0: a geometry's own material colour (flag 0x80000)
  const GXColor c{std::uint8_t(rgba >> 24), std::uint8_t(rgba >> 16), std::uint8_t(rgba >> 8), std::uint8_t(rgba)};
  if (!g_geom_colour || !same_colour(c, g_geom_last)) GXSetChanMatColor(GX_COLOR0A0, c);
  g_geom_colour = true, g_geom_last = c;
}

void NuMtlGeomColourOff() {  // 8014B954: back to the material's (DAT_80403A74)
  if (g_geom_colour) GXSetChanMatColor(GX_COLOR0A0, g_mat_colour), g_geom_colour = false;
}

void NuMtlFrameReset() { g_screen_copied = false; }

void NuMtlStateReset() {  // 80148944
  g_current = nullptr;  // DAT_8040ADB0 (and DAT_8040ADC4 = 1)
  GXSetZCompLoc(GX_TRUE);
  GXSetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);                     // DAT_8040ADB8 / B9 / BC
  GXSetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);      // DAT_8040ADC0 / C5
  GXSetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);  // DAT_8040ADC8 / CC / D0
  GXSetChanMatColor(GX_COLOR0A0, GXColor{0xFF, 0xFF, 0xFF, 0xFF});
  g_mat_colour = GXColor{0xFF, 0xFF, 0xFF, 0xFF}, g_geom_colour = false;  // DAT_80403A74 / AA0
  NuLightForget();  // DAT_8040A3A8 = 0 (and DAT_8040ADB4 / ADD8: the light record and channel record caches)
  GXSetFog(GX_FOG_NONE, 0.0f, 0.0f, 0.0f, 0.0f, GXColor{0xFF, 0xFF, 0xFF, 0xFF});  // DAT_8040A3A4..B0
  GXSetNumTexGens(1);  // DAT_8040ADDD
  GXSetNumTevStages(1);  // DAT_8040ADDC
  init_gx_state();  // konst colour 0 white, K0's alpha for stage 0 (DAT_8040ADE1), stages 0-2 direct, no channel cache
  for (bool& w : g_warp) w = false;  // DAT_8040A3B4..B6 (and the indirect words LSW1 80340510..24)
  GXSetCullMode(GX_CULL_NONE);  // DAT_80403A68 = 0
  g_dst_alpha = 0xFF;           // DAT_80403AA8
}

void NuVideoRequestFrameCopy() { g_frame_wanted = true; }  // 8014F4E8 (DAT_80407F94 = 1: always)

void NuVideoFrameCopy() {  // 8014E4DC's first part
  if (!g_frame_wanted) return;
  if (std::getenv("TOT_TRACE_FRAME_COPY")) std::fprintf(stderr, "[copy] frame copy\n");  // (not in the original)
  g_frame_w = kEfbW, g_frame_h = kEfbH;  // DAT_LSW1 803404D8 / DA
  if (!PcHeadless()) {
    GXSetTexCopySrc(0, 0, std::uint16_t(g_frame_w), std::uint16_t(g_frame_h));
    GXSetTexCopyDst(std::uint16_t(g_frame_w), std::uint16_t(g_frame_h), GX_TF_RGB565, GX_FALSE);
    GXCopyTex(g_frame, GX_FALSE);
    GXPixModeSync();  // fn_801ED7F8
  }
  g_frame_wanted = false;
}  // 8014D2A4's DAT_8040A3D8 = 0

void NuMtlSetTimeRate(float frames) { g_time_rate = frames * 0.1f; }  // 80147DFC (DAT_LSW1 801921AC)
void NuMtlTimeTick() { g_time += g_time_rate; }                     // 80147E10

void NuMtlRippleTick(int retraces) {  // 8014B32C (from the frame end 8013CE34)
  // The step by the retraces the last frame took (DAT_8040A3F0): 1 -> 1/60, 2 -> 1/30, else 1/20.
  float step = retraces == 2 ? 1.0f / 30.0f : retraces == 1 ? 1.0f / 60.0f : 0.05f;  // DAT_LSW1 80192388..90
  if (g_time_rate == 0.0f) return;
  step = step * 0.1f * 3.5f;  // DAT_LSW1 80192398 x DAT_80407F24 (3.5, never written)
  for (float& r : g_ripple) {
    r += step;
    if (1.0f < r) r -= 1.0f;  // DAT_LSW1 8019239C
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

void NuMtlAlphaCmd(const NuAlphaRecord* rec) {  // 80149EC0
  const int a = (rec && rec->flag) ? (int(rec->alpha) & 0xFF) : 0xFF;
  if (a != g_kalpha) {
    GXSetTevKColor(GX_KCOLOR0, GXColor{0xFF, 0xFF, 0xFF, std::uint8_t(a)});  // (rgb: whatever r31 held)
    g_kalpha = a;
  }
  NuMtl* m = g_current;
  if (!m || !(m->flags & 0x200) || a == 0xFF) return;  // (TOT tests the null material; LSW1 did not)
  // A faded unlit material with an alpha mode becomes the lit two-stage layout (konst alpha in stage 0).
  m->num_texgens = 1, m->num_stages = 2;
  NuTevStage& s0 = m->stage[0];
  NuTevStage& s1 = m->stage[1];
  s0.chan = GX_COLOR0A0, s0.texmap = GX_TEXMAP_NULL, s0.alpha = tev(0x802ABAB0), s0.texcoord = GX_TEXCOORD_NULL;
  if (!(m->flags & 0x1000)) s0.color = (m->flags & 0x400) ? tev(0x802ABC18) : tev(0x802ABBAC);
  s1.texmap = GX_TEXMAP0, s1.chan = GX_COLOR_NULL, s1.texcoord = GX_TEXCOORD0, s1.alpha = tev(0x802ABB40);
  if (!(m->flags & 0x1000)) s1.color = (m->flags & 0x400) ? tev(0x802ABD14) : tev(0x802ABCF0);  // (LSW1 wrote stage 0)
  m->flags &= ~0x200;
  NuMtlBind(*m);
}

void NuMtlLoadTexMtx(const Mtx mv, const Mtx nrm) {  // 801458AC's texture matrices
  const NuMtl* m = g_current;
  if (!m) return;
  switch (m->texgen) {
    case 3: {
      // TEXMTX0 = DAT_LSW1 801B1C74 {{0.5 px, 0, -0.5, 0}, {0, -0.5 py, -0.5, 0}, {0, 0, -1, 0}} x the model-view:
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
      // Special 0x81 (on the normal): the GX view (LSW1 80340404) with its z row negated, inverted; the normal
      // matrix x that, translation cleared; x the light record's environment matrix (+0x38, 8013C980's);
      // row 0 x f, row 1 x -f (f = +0xDC, 1 when 0), row 2 = (0, 0, 0, 1).
      const NuLightRecord* rec = NuLightCurrent();  // DAT_8040ADB4
      if (!rec || std::getenv("TOT_NO_ENVMAP")) break;  // (switch not in the original: A/B test)
      const float f = f32at(m->src + 0xE4) != 0.0f ? f32at(m->src + 0xE4) : 1.0f;  // DAT_LSW1 80192150 / 5C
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
      static const bool trace = std::getenv("TOT_TRACE_ENVMAP") != nullptr;  // (trace not in the original)
      static int traced = 0;
      if (trace && traced < 6 && ++traced)
        std::printf("[envmap] mtl %p f %.3f row0 %.3f %.3f %.3f %.3f row1 %.3f %.3f %.3f %.3f\n", (const void*)m, f, r[0][0],
                    r[0][1], r[0][2], r[0][3], r[1][0], r[1][1], r[1][2], r[1][3]);
      GXLoadTexMtxImm(r, GX_TEXMTX0, GX_MTX3x4);
      break;
    }
    case 4: {
      // TEXMTX0 as kind 3; TEXMTX1 = DAT_LSW1 801B1CA4 {{1, 0, 0, F28}, {0, 0, 1, F2C}, {0, -5e-5, 0, -0.5}} on the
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
      // with flag 4 (always: 0x86 forces scroll mode 2); TEXMTX1 = kind 4's ripple matrix DAT_LSW1 801B1CA4. The bind
      // (80148AFC) enables the indirect stage on texcoord 1 / map 1 but sets no warp: a warp left on that TEV stage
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

void NuMtlUpdate(float dt) {  // LSW1 800339C0 (wrap at 1.0 / 0.0: LSW1 80192380 / LSW1 80192384)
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

void NuMtlSetTexture(NuMtl& m) {  // 8014A01C
  if (!m.compiled) return;  // (the port compiles at first bind, from m.tid: nothing to rebuild yet)
  const std::uint8_t* hdr = NuTexHeader(m.tid);  // DAT_LSW1 8021FCB0[tid - 1]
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
    GXInitTexObj(&m.tex, data, w, h, GXTexFmt(fmt), wrap(s[0xBB]), wrap(s[0xBC]), mip);  // 801EF0B8
  }
  if (mip) GXInitTexObjLOD(&m.tex, GX_LIN_MIP_LIN, GX_LINEAR, 0.0f, float(mips - 1), -0.5f, GX_FALSE, GX_FALSE, kAniso);
  else GXInitTexObjLOD(&m.tex, GX_LINEAR, GX_LINEAR, 0.0f, 0.0f, 0.0f, GX_FALSE, GX_FALSE, GX_ANISO_1);
}

void NuMtlForget(const NuMtl* m) {  // 8014B7B0
  for (NuMtl*& slot : g_scrolling)
    if (slot == m) slot = nullptr;
  if (g_current == m) g_current = nullptr;
}

}  // namespace tot
