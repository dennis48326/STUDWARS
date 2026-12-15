// lego main.c 8009E174 (port): the screen materials. See screen_mtls.hpp.
#include "game/screen_mtls.hpp"

#include "game/frame_end.hpp"
#include "nu2/nurndr.hpp"
#include "nu2/ngc_mtl.hpp"
#include "platform/pc_frame.hpp"

#include <dolphin/gx.h>
#include <dolphin/mtx.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace lsw {
namespace {

struct Made {
  std::uint8_t src[0x11C];
  NuMtl mtl;
};
Made g_m[4];
bool g_made = false;  // DAT_80408F28 (after the init)

void put_be32(std::uint8_t* p, std::uint32_t v) {
  p[0] = std::uint8_t(v >> 24), p[1] = std::uint8_t(v >> 16), p[2] = std::uint8_t(v >> 8), p[3] = std::uint8_t(v);
}
void put_bef(std::uint8_t* p, float f) {
  std::uint32_t v;
  std::memcpy(&v, &f, 4);
  put_be32(p, v);
}

// numtl 80024BF0(1) -> 80024A34(1, DAT_80407D20 = 0, 0): a cleared record with the defaults +0xB9 1, +0xC2 1,
// +0xC7 1, +0xBF 2, +0xF0 1.0 (DAT_8019131C), +0xFC..+0x108 0 (DAT_80191320), the layer +0xA7 (80024DB8).
NuMtl& create(int i) {
  Made& m = g_m[i];
  std::memset(m.src, 0, sizeof m.src);
  m.src[0xB9] = 1, m.src[0xC2] = 1, m.src[0xC7] = 1, m.src[0xBF] = 2;
  put_bef(m.src + 0xF0, 1.0f);
  m.src[0xA7] = 0;
  m.mtl = NuMtl{};
  m.mtl.src = m.src;
  return m.mtl;
}

// The common description bytes: z mode 3, clamp S / T, +0xB9 1, unlit, vertex colour.
void common(std::uint8_t* s) { s[0xBE] = 3, s[0xBB] = 1, s[0xBC] = 1, s[0xB9] = 1, s[0xBF] = 2, s[0xC0] = 1; }

}  // namespace

void ScreenMaterialsInit() {  // 8009E174
  const int screen_tex = 0;  // DAT_80408F28 = 80024F10(&{0xB, 0x100, 0x100}): returns 0
  // A
  {
    NuMtl& m = create(0);
    std::uint8_t* s = g_m[0].src;
    common(s);
    s[0xB8] = 1;
    put_bef(s + 0xF0, 1.0f);  // DAT_8019EA20
    s[0xF8] = 0x7F, s[0xF9] = 0xFF;
    put_be32(s + 0xF4, std::uint32_t(screen_tex));
    m.tid = screen_tex;
    NuMtlCompile(m);  // 80024CD4
    NuMtlCompile(m);  // 80024CD4
    put_be32(s + 0xF4, 0xFFFFFFFFu);  // 80033FC8: texture -1, then 80032CB4
    m.tid = -1;
    NuMtlCompile(m);
  }
  g_made = true;  // DAT_80408F28 = 1
  // B (never compiled)
  {
    NuMtl& m = create(1);
    std::uint8_t* s = g_m[1].src;
    common(s);
    s[0xB8] = 0;
    put_bef(s + 0xF0, 1.0f);
    put_be32(s + 0xF4, 0xFFFFFFFFu);
    m.tid = -1;
    s[0xF8] = 0x7F, s[0xF9] = 0xFE;
  }
  // C
  {
    NuMtl& m = create(2);
    std::uint8_t* s = g_m[2].src;
    common(s);
    s[0xB8] = 1;
    put_bef(s + 0xF0, 1.0f);
    s[0xF8] = 0x7F, s[0xF9] = 0xFE;
    put_be32(s + 0xF4, 0);
    m.tid = 0;
    NuMtlCompile(m);
  }
  // 8007BF60: D (DAT_8040AF28; DAT_80408CB4 = 1)
  {
    NuMtl& m = create(3);
    std::uint8_t* s = g_m[3].src;
    common(s);
    s[0xB8] = 1;
    NuMtlCompile(m);
  }
  // DAT_80408F20 = 0 (the pause / menu state).
  if (std::getenv("LSW_TRACE_SCREEN_MTL"))  // (not in the original)
    for (int i = 0; i < 4; ++i)
      std::fprintf(stderr, "[screen_mtl] %c: tid %d flags 0x%X compiled %d\n", 'A' + i, g_m[i].mtl.tid,
                   g_m[i].mtl.flags, int(g_m[i].mtl.compiled));
}

NuMtl* ScreenMaterial(int i) { return g_made && 0 <= i && i < 4 ? &g_m[i].mtl : nullptr; }

bool ScreenMaterialsMade() { return g_made; }

void FrozenFrameDraw() {  // 8009E6FC
  NuRndrBegin();  // 800274BC(-1) (always 1)
  const float level = ScreenLevel();  // DAT_8040AF74
  if (level < 1.0f) {
    // 80027690(0, 0, 1, 1, DAT_80408F40..4C (-32, -12, 0x2814, 0xE08), four colours (level x 128) << 24 | 0x808080,
    // A): empty in this build, so nothing is drawn.
    NuRndrEnd();  // 80027564
    return;
  }
  // 80027868(0, 0, 1, 1, 0, 0, DAT_8040AD20 640 << 4, DAT_8040AD24 224 << 4, 0x80808080, A): material A (the frame
  // texture, compiled if not yet: +0xC0) bound (800374C8(4, 7, A)), then a quad in 1/16 units (x 0.0625,
  // DAT_801915F0) at z 0 (DAT_801915F4), UVs 0..1, colour 0x80808080 (80037864 ends it). Then 80027564.
  NuRndrEnd();  // 80027564 (bookkeeping first: the port draws the quad at once below)
  FrameTextureQuad(0.0f, 0.0f, 1.0f, 1.0f, 0, 0, 640 << 4, 224 << 4);
}

void FrameTextureQuad(float u0, float v0, float u1, float v1, int x, int y, int w, int h) {  // 80027868(.., A)
  if (!g_made || PcHeadless()) return;
  Mtx44 proj;
  MTXOrtho(proj, 0.0f, 224.0f, 0.0f, 640.0f, -1.0f, 1.0f);
  GXSetProjection(proj, GX_ORTHOGRAPHIC);
  GXSetViewport(0, 0, 640, 480, 0, 1);
  Mtx id;
  MTXIdentity(id);
  GXLoadPosMtxImm(id, GX_PNMTX0);
  GXSetCurrentMtx(GX_PNMTX0);
  NuMtlBind(g_m[0].mtl);
  GXClearVtxDesc();
  GXSetVtxDesc(GX_VA_POS, GX_DIRECT);
  GXSetVtxDesc(GX_VA_CLR0, GX_DIRECT);
  GXSetVtxDesc(GX_VA_TEX0, GX_DIRECT);
  GXSetVtxAttrFmt(GX_VTXFMT7, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
  GXSetVtxAttrFmt(GX_VTXFMT7, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
  GXSetVtxAttrFmt(GX_VTXFMT7, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);
  const float x0 = float(x) * 0.0625f, y0 = float(y) * 0.0625f;
  const float x1 = x0 + float(w) * 0.0625f, y1 = y0 + float(h) * 0.0625f;
  GXBegin(GX_QUADS, GX_VTXFMT7, 4);
  GXPosition3f32(x0, y0, 0.0f), GXColor4u8(0x80, 0x80, 0x80, 0x80), GXTexCoord2f32(u0, v0);
  GXPosition3f32(x1, y0, 0.0f), GXColor4u8(0x80, 0x80, 0x80, 0x80), GXTexCoord2f32(u1, v0);
  GXPosition3f32(x1, y1, 0.0f), GXColor4u8(0x80, 0x80, 0x80, 0x80), GXTexCoord2f32(u1, v1);
  GXPosition3f32(x0, y1, 0.0f), GXColor4u8(0x80, 0x80, 0x80, 0x80), GXTexCoord2f32(u0, v1);
  GXEnd();
}

// 8009E7DC: the menu dim. Not with DAT_80408EA8 (never written: 0). The colour comes from the value BEFORE this
// frame's step: (int)(32 x v + (1 - v) x 0) (DAT_80408F38 32, DAT_8019EA98 1, DAT_8019EA9C 0) << 24 = black at alpha
// 32 x v. Then v moves by dt x 2 (DAT_80408E9C x DAT_80408F34) toward 1 with a menu up (DAT_8040912C), else toward
// 0. While the new v is not 0: 80025C38(0, 0, 0x2800, 0xE00, colour, C): the whole 640 x 224 screen, material C.
namespace {
float g_dim = 0.0f;   // DAT_8040A63C
int g_dim_alpha = -1;  // (the port: the quad's alpha this frame, -1 = none)
}  // namespace

void ScreenDimSet(float v) { g_dim = v; }

void ScreenDim(bool menu, float dt) {  // 8009E7DC
  g_dim_alpha = -1;
  const float v = g_dim;
  const int a = int(32.0f * v + (1.0f - v) * 0.0f);
  if (menu) {
    g_dim = dt * 2.0f + g_dim;
    if (1.0f <= g_dim) g_dim = 1.0f;
  } else {
    g_dim = g_dim - dt * 2.0f;
    if (g_dim <= 0.0f) g_dim = 0.0f;
  }
  if (g_dim != 0.0f) g_dim_alpha = a & 0xFF;
  if (std::getenv("LSW_TRACE_DIM") && g_dim != 0.0f)  // (not in the original)
    std::fprintf(stderr, "[dim] v %.3f -> %.3f, alpha %d\n", v, g_dim, a);
}

// Where the quad runs: C is not a dynamic material (80024BF0, no 80012AB4), so 800374C8 appends it to the frame's
// immediate stream 801B143C (8000FFF8 the material, then the geometry) rather than a sorted list; 80025A70 runs that
// stream (80012A1C) after every layer of the frame's records. So on the console the dim covers the world and the main
// record's display-list items (the HUD's 3D icons included), and the later immediate draws in call order (800D8038's
// text and 2D quads, the wipe 8009DCE8) go over it. ScreenDimFlush is called at that point: after the layers.
void ScreenDimFlush() {
  if (g_dim_alpha < 0 || !g_made || PcHeadless()) return;
  Mtx44 proj;
  MTXOrtho(proj, 0.0f, 224.0f, 0.0f, 640.0f, -1.0f, 1.0f);
  GXSetProjection(proj, GX_ORTHOGRAPHIC);
  GXSetViewport(0, 0, 640, 480, 0, 1);
  Mtx id;
  MTXIdentity(id);
  GXLoadPosMtxImm(id, GX_PNMTX0);
  GXSetCurrentMtx(GX_PNMTX0);
  NuMtlBind(g_m[2].mtl);
  GXClearVtxDesc();
  GXSetVtxDesc(GX_VA_POS, GX_DIRECT);
  GXSetVtxDesc(GX_VA_CLR0, GX_DIRECT);
  GXSetVtxDesc(GX_VA_TEX0, GX_DIRECT);
  GXSetVtxAttrFmt(GX_VTXFMT7, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
  GXSetVtxAttrFmt(GX_VTXFMT7, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
  GXSetVtxAttrFmt(GX_VTXFMT7, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);
  const float x1 = float(0x2800) * 0.0625f, y1 = float(0xE00) * 0.0625f;
  const std::uint8_t a = std::uint8_t(g_dim_alpha);
  GXBegin(GX_QUADS, GX_VTXFMT7, 4);
  GXPosition3f32(0.0f, 0.0f, 0.0f), GXColor4u8(0, 0, 0, a), GXTexCoord2f32(0.0f, 0.0f);
  GXPosition3f32(x1, 0.0f, 0.0f), GXColor4u8(0, 0, 0, a), GXTexCoord2f32(1.0f, 0.0f);
  GXPosition3f32(x1, y1, 0.0f), GXColor4u8(0, 0, 0, a), GXTexCoord2f32(1.0f, 1.0f);
  GXPosition3f32(0.0f, y1, 0.0f), GXColor4u8(0, 0, 0, a), GXTexCoord2f32(0.0f, 1.0f);
  GXEnd();
}

}  // namespace lsw
