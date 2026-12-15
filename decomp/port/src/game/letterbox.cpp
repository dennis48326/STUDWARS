// lego cut.c 8011E134 / 8011EC88 and main.c 8009D9D8 (port). See letterbox.hpp.
#include "game/letterbox.hpp"

#include "game/camera.hpp"
#include "game/level.hpp"
#include "game/minicut.hpp"
#include "lsw/port.hpp"
#include "nu2/nurndr.hpp"
#include "nu2/ngc_mtl.hpp"
#include "nu2/nudlist.hpp"
#include "nu2/numath.hpp"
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
Made g_m[3];
bool g_made = false;
float g_level = 0.0f;  // DAT_8040993C
int g_h = 0;           // the bars' height this frame (1/16 units), 0 = none queued

void put_be16(std::uint8_t* p, std::uint16_t v) { p[0] = std::uint8_t(v >> 8), p[1] = std::uint8_t(v); }
void put_bef(std::uint8_t* p, float f) {
  std::uint32_t v;
  std::memcpy(&v, &f, 4);
  p[0] = std::uint8_t(v >> 24), p[1] = std::uint8_t(v >> 16), p[2] = std::uint8_t(v >> 8), p[3] = std::uint8_t(v);
}

// numtl 80024A34(1, DAT_80407D20 = 0, dynamic): the cleared record with its defaults (see screen_mtls.cpp).
NuMtl& make(int i, std::uint8_t alpha_mode) {
  Made& m = g_m[i];
  std::memset(m.src, 0, sizeof m.src);
  std::uint8_t* s = m.src;
  s[0xB9] = 1, s[0xC2] = 1, s[0xC7] = 1, s[0xBF] = 2;
  put_bef(s + 0xF0, 1.0f);
  s[0xBE] = 3, s[0xB9] = 1, s[0xBF] = 2, s[0xBB] = 1, s[0xBC] = 1, s[0xC0] = 1;
  s[0xB8] = alpha_mode;
  m.mtl = NuMtl{};
  m.mtl.src = s;
  return m.mtl;
}

bool trace() {
  static const bool on = std::getenv("LSW_TRACE_LETTERBOX") != nullptr;  // (not in the original)
  return on;
}

}  // namespace

void FadeMaterialsInit() {  // 8009D9D8
  NuMtlCompile(make(0, 3));  // DAT_8040AF68
  NuMtlCompile(make(1, 1));  // DAT_8040AF6C
  NuMtl& bars = make(2, 1);  // DAT_8040AF70 (80024C18: dynamic)
  put_be16(g_m[2].src + 0xF8, 100);
  NuMtlCompile(bars);
  NuDlRegisterDynamicMaterial(bars, 100 + 0x20000 * g_m[2].src[0xA7]);
  g_made = true;
}

NuMtl* FadeMaterial(int i) { return g_made && 0 <= i && i < 3 ? &g_m[i].mtl : nullptr; }

float LetterboxLevel() { return g_level; }
void LetterboxSet(float v) { g_level = v; }

void LetterboxUpdate(const LevelWorld* w, float dt) {  // 8011E134
  float target = 0.0f;  // DAT_801ACAB0
  const bool entry_4000 = w && w->entry && (w->entry->flags() & 0x4000);
  // Or world +0x19C (the area) != 3 and the camera in mode 5 (803E028C), or 2 with the scripted camera's borders
  // (DAT_8040B08C).
  const int mode = GameCameraMode();
  if ((MinicutActive() && !entry_4000) ||
      (w && w->area != 3 && (mode == 5 || (mode == 2 && GameCameraBorders() != 0))))
    target = 1.0f;  // DAT_801ACAAC
  if (target < g_level) {
    g_level -= dt + dt;
    if (g_level < target) g_level = target;
  } else if (g_level < target) {
    g_level = g_level + dt + dt;
    if (target < g_level) g_level = target;
  }
}

void LetterboxDraw(const LevelWorld* w) {  // 8011EC88
  g_h = 0;
  if (!(0.0f < g_level)) return;
  NuRndrBegin();  // 800274BC(-1) (always 1)
  float k = 0.1f;  // DAT_80409968
  if (w && (w->level == 0x77 || MinicutCurrent() == 0x5F)) k = 0.21276596f;  // DAT_8040996C
  const float s = NuSin(std::uint32_t(int(g_level * 16384.0f)));  // 8000B080
  g_h = int(float(0xE00) * k * s);
  if (trace()) std::fprintf(stderr, "[letterbox] level %.3f -> bars %d/16\n", g_level, g_h);
  // 80025C38(0, 0, 0x2800, h, 0x80000000, DAT_8040AF70), 80025C38(0, 0xE00 - h, ..) (their layer: LetterboxLayer).
  NuRndrEnd();  // 80027564
}

void FadeRectsDraw(const FadeRect* r, int n) {
  if (n == 0 || !g_made || PcHeadless()) return;
  Mtx44 proj;
  MTXOrtho(proj, 0.0f, 224.0f, 0.0f, 640.0f, -1.0f, 1.0f);
  GXSetProjection(proj, GX_ORTHOGRAPHIC);
  GXSetViewport(0, 0, 640, 480, 0, 1);
  Mtx id;
  MTXIdentity(id);
  GXLoadPosMtxImm(id, GX_PNMTX0);
  GXSetCurrentMtx(GX_PNMTX0);
  NuMtlBind(g_m[1].mtl);
  GXClearVtxDesc();
  GXSetVtxDesc(GX_VA_POS, GX_DIRECT);
  GXSetVtxDesc(GX_VA_CLR0, GX_DIRECT);
  GXSetVtxDesc(GX_VA_TEX0, GX_DIRECT);
  GXSetVtxAttrFmt(GX_VTXFMT7, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
  GXSetVtxAttrFmt(GX_VTXFMT7, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
  GXSetVtxAttrFmt(GX_VTXFMT7, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);
  auto col = [](unsigned c) {  // (80037788: the low byte is the first channel)
    GXColor4u8(std::uint8_t(c), std::uint8_t(c >> 8), std::uint8_t(c >> 16), std::uint8_t(c >> 24));
  };
  for (int i = 0; i < n; ++i) {
    const float x0 = float(r[i].x) * 0.0625f, y0 = float(r[i].y) * 0.0625f;
    const float x1 = x0 + float(r[i].w) * 0.0625f, y1 = y0 + float(r[i].h) * 0.0625f;
    GXBegin(GX_QUADS, GX_VTXFMT7, 4);
    GXPosition3f32(x0, y0, 0.0f), col(r[i].c[0]), GXTexCoord2f32(0.0f, 0.0f);
    GXPosition3f32(x1, y0, 0.0f), col(r[i].c[1]), GXTexCoord2f32(1.0f, 0.0f);
    GXPosition3f32(x1, y1, 0.0f), col(r[i].c[3]), GXTexCoord2f32(1.0f, 1.0f);
    GXPosition3f32(x0, y1, 0.0f), col(r[i].c[2]), GXTexCoord2f32(0.0f, 1.0f);
    GXEnd();
  }
}

static void bars_draw() {
  if (g_h == 0 || !g_made || PcHeadless()) return;
  // 80025C38: the rectangle in 1/16 units (x 0.0625, DAT_80191558) at z 0, UVs 0..1, colour word 0x80000000
  // (80037788: the low byte is the first channel), the material's compiled state (800374C8).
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
  auto rect = [](int x, int y, int wd, int ht) {
    const float x0 = float(x) * 0.0625f, y0 = float(y) * 0.0625f;
    const float x1 = x0 + float(wd) * 0.0625f, y1 = y0 + float(ht) * 0.0625f;
    GXBegin(GX_QUADS, GX_VTXFMT7, 4);
    GXPosition3f32(x0, y0, 0.0f), GXColor4u8(0, 0, 0, 0x80), GXTexCoord2f32(0.0f, 0.0f);
    GXPosition3f32(x1, y0, 0.0f), GXColor4u8(0, 0, 0, 0x80), GXTexCoord2f32(1.0f, 0.0f);
    GXPosition3f32(x1, y1, 0.0f), GXColor4u8(0, 0, 0, 0x80), GXTexCoord2f32(1.0f, 1.0f);
    GXPosition3f32(x0, y1, 0.0f), GXColor4u8(0, 0, 0, 0x80), GXTexCoord2f32(0.0f, 1.0f);
    GXEnd();
  };
  rect(0, 0, 0x2800, g_h);
  rect(0, 0xE00 - g_h, 0x2800, g_h);
  GXSetProjection(NuMtlProjection(), GX_PERSPECTIVE);  // (port: back to the frame's projection for the later layers)
}

void LetterboxLayer() {
  if (g_h == 0) return;  // (8011EC88 draws nothing at level 0; its begin / end make an empty record)
  NuRndrBegin();  // 800274BC
  NuRndrEnd(NuDlFlushViewportDraw(bars_draw));  // 80027564
}

}  // namespace lsw
