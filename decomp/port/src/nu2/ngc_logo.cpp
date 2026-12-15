// ngc (port): the Nintendo logo at start-up (80037E1C / 80037FEC / 80038058). See ngc_logo.hpp.
#include "nu2/ngc_logo.hpp"

#include "nu2/ngc_mtl.hpp"
#include "nu2/ngc_tex.hpp"
#include "nu2/nufile.hpp"
#include "nu2/nurndr.hpp"
#include "platform/pc_frame.hpp"

#include <dolphin/gx.h>
#include <dolphin/mtx.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "platform/pc_gfx.hpp"

namespace lsw {
namespace {

bool (*g_frame)() = nullptr;
int g_tex = 0;                     // DAT_8040A41C
bool g_have_mtl = false;           // DAT_8040A420 set
std::uint8_t g_src[0x11C];
NuMtl g_mtl;
std::vector<std::uint8_t> g_file[2];  // (DAT_803407FC: one buffer in the original, loaded twice with the same file)

void put_be32(std::uint8_t* p, std::uint32_t v) {
  p[0] = std::uint8_t(v >> 24), p[1] = std::uint8_t(v >> 16), p[2] = std::uint8_t(v >> 8), p[3] = std::uint8_t(v);
}

bool play() {
  static const bool on = !PcHeadless() || std::getenv("LSW_LOGOS") != nullptr;  // (test hook)
  return on;
}

// 80024DC8("stuff\nintendo"): ".ctx", 32-aligned, NuTexCreate.
int load_texture(std::vector<std::uint8_t>& file) {
  const char* name = "stuff\\nintendo.ctx";
  const int size = NuFileSize(name);
  if (size <= 0x40) return 0;
  file.assign(std::size_t(size) + 32, 0);
  std::uint8_t* at = file.data() + ((32 - (reinterpret_cast<std::uintptr_t>(file.data()) & 31)) & 31);
  if (NuFileLoadBuffer(name, at, size) != size) return 0;
  return NuTexCreate(at);
}

// 80025C38(0x400, 0x64C, 0x2000, 0x10C, colour, material): units of 1/16 (DAT_80191558), z 0, UVs 0..1, the colour
// word's low byte the first channel (80037788), the material's state (800374C8).
void quad(std::uint32_t c) {
  // (no material: 80025C38 takes the default one, DAT_80407D4C; not reached, the fade in made it)
  if (PcHeadless() || !g_have_mtl) return;
  Mtx44 proj;
  PcOrtho43(proj, 0.0f, 224.0f, 0.0f, 640.0f, -1.0f, 1.0f);  // (PC: 4:3 in the middle in widescreen, pc_gfx.hpp)
  GXSetProjection(proj, GX_ORTHOGRAPHIC);
  GXSetViewport(0, 0, 640, 480, 0, 1);
  Mtx id;
  MTXIdentity(id);
  GXLoadPosMtxImm(id, GX_PNMTX0);
  GXSetCurrentMtx(GX_PNMTX0);
  NuMtlBind(g_mtl);
  GXClearVtxDesc();
  GXSetVtxDesc(GX_VA_POS, GX_DIRECT);
  GXSetVtxDesc(GX_VA_CLR0, GX_DIRECT);
  GXSetVtxDesc(GX_VA_TEX0, GX_DIRECT);
  GXSetVtxAttrFmt(GX_VTXFMT7, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
  GXSetVtxAttrFmt(GX_VTXFMT7, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
  GXSetVtxAttrFmt(GX_VTXFMT7, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);
  const float x0 = float(0x400) * 0.0625f, y0 = float(0x64C) * 0.0625f;
  const float x1 = x0 + float(0x2000) * 0.0625f, y1 = y0 + float(0x10C) * 0.0625f;
  const std::uint8_t r = std::uint8_t(c), g = std::uint8_t(c >> 8), b = std::uint8_t(c >> 16), a = std::uint8_t(c >> 24);
  GXBegin(GX_QUADS, GX_VTXFMT7, 4);
  GXPosition3f32(x0, y0, 0.0f), GXColor4u8(r, g, b, a), GXTexCoord2f32(0.0f, 0.0f);
  GXPosition3f32(x1, y0, 0.0f), GXColor4u8(r, g, b, a), GXTexCoord2f32(1.0f, 0.0f);
  GXPosition3f32(x1, y1, 0.0f), GXColor4u8(r, g, b, a), GXTexCoord2f32(1.0f, 1.0f);
  GXPosition3f32(x0, y1, 0.0f), GXColor4u8(r, g, b, a), GXTexCoord2f32(0.0f, 1.0f);
  GXEnd();
  GXSetProjection(NuMtlProjection(), GX_PERSPECTIVE);  // (port: back to the frame's projection)
}

// One frame: 800274BC(0), 8002765C(0, 0x100, 0), the quad, 80027564, 80025A70.
bool frame(std::uint32_t colour) {
  NuRndrBegin();
  NuRndrClear(0x100, 0);
  quad(colour);
  NuRndrEnd();
  return g_frame ? g_frame() : true;
}

// (int)(a x 255) (DAT_80192B60, with the 2^31 test of the unsigned conversion).
std::uint32_t alpha_word(float a) {
  const double d = double(a * 255.0f);
  const int v = 2147483648.0 <= d ? int(d - 2147483648.0) : int(a * 255.0f);
  return std::uint32_t(v) << 24 | 0xFFFFFFu;
}

// 80037220: retraces the last frame took (one a frame at 60 frames a second; PC: above 60, pc_gfx.hpp) -> 2
// (DAT_80192B70) or 1 (DAT_80192B58).
float step() { return float(PcRetraces()); }

}  // namespace

void NuLogoSetFrame(bool (*frame_fn)()) { g_frame = frame_fn; }

void NuLogoFadeIn() {  // 80037E1C
  if (!play()) return;
  g_tex = load_texture(g_file[0]);
  if (g_tex <= 0) return;
  std::memset(g_src, 0, sizeof g_src);  // numtl 80024BF0(1): the defaults (as screen_mtls.cpp)
  g_src[0xB9] = 1, g_src[0xC2] = 1, g_src[0xC7] = 1, g_src[0xBF] = 2;
  const float one = 1.0f;
  std::uint32_t bits;
  std::memcpy(&bits, &one, 4);
  put_be32(g_src + 0xF0, bits);
  g_src[0xB8] = 1;
  put_be32(g_src + 0xF4, std::uint32_t(g_tex));
  g_src[0xC0] = 1;
  g_mtl = NuMtl{};
  g_mtl.src = g_src;
  g_mtl.tid = g_tex;
  NuMtlCompile(g_mtl);  // 80024CD4
  g_have_mtl = true;
  bool last = false;
  float t = 0.0f;  // DAT_80192B54
  for (;;) {
    if (1.0f <= t) last = true, t = 1.0f;
    float a = t * 1.1f;
    if (1.0f < t * 1.1f) a = 1.0f;
    if (a < 0.0f) a = 0.0f;
    if (!frame(alpha_word(a))) return;
    if (last) break;
    t = step() * (1.0f / 60.0f) + t;  // DAT_80192B74
  }
}

void NuLogoHold() {  // 80037FEC
  if (!play() || !g_have_mtl) return;
  frame(0xFFFFFFFFu);
}

void NuLogoFadeOut() {  // 80038058
  if (!play()) return;
  g_tex = load_texture(g_file[1]);
  if (g_tex <= 0) return;
  bool last = false;
  float t = 0.0f;  // DAT_80192B7C
  for (;;) {
    if (1.0f <= t) last = true, t = 1.0f;
    float a = 1.0f - t * 1.1f;
    if (1.0f < a) a = 1.0f;
    if (a < 0.0f) a = 0.0f;
    if (!frame(alpha_word(a))) break;  // (with the fade in's material, DAT_8040A420)
    if (last) break;
    t = step() * (1.0f / 60.0f) + t;  // DAT_80192B9C
  }
  NuTexDestroy(g_tex);  // 80024F18
  if (g_have_mtl) NuMtlForget(&g_mtl);  // 80024C64
  g_have_mtl = false;
}

}  // namespace lsw
