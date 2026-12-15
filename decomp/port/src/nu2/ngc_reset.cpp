// nu2api nucore/ngc/ngcapi.c (port): the console reset machine. See ngc_reset.hpp.
#include "nu2/ngc_reset.hpp"

#include "lsw/port.hpp"
#include "nu2/ngc_mtl.hpp"
#include "platform/pc_frame.hpp"

#include <cstdio>
#include <cstdlib>

namespace lsw {

namespace {

int g_state = 0;        // DAT_804080F8
float g_wait = 0.0f;    // DAT_804080F4
float g_fade = 0.0f;    // DAT_804080FC
float g_dim = 0.0f;     // DAT_80407F78 (8003735C)
float g_volume = 1.0f;  // DAT_804082AC

bool trace() {  // (not in the original)
  static const bool on = std::getenv("LSW_TRACE_RESET") != nullptr;
  return on;
}

// The step by the retraces the last frame took (ngc_video 80037220 = DAT_8040A3F0).
float wait_step(int retraces) {  // DAT_80192BF4 / BF8 / BFC
  return retraces == 2 ? 1.0f / 30.0f : (retraces >= 0 && retraces < 3) ? 1.0f / 60.0f : 0.05f;
}
float fade_step(int retraces) {  // DAT_80192C04 / C08 / C0C
  return retraces == 2 ? 0.04f : (retraces >= 0 && retraces < 3) ? 0.02f : 0.06f;
}

}  // namespace

void NuResetToMenu() {  // 800385A4
  if (g_state != 0) return;
  g_state = 4;
  if (trace()) std::fprintf(stderr, "[reset] to the console's menu\n");
}

bool NuResetActive() { return g_state != 0; }  // 800385BC

float NuResetVolume() { return g_volume; }

void NuResetFadeDraw() {  // 80035A24
  if (!(0.0f < g_dim) || PcHeadless()) return;  // (DAT_801925BC = 0.0)
  Mtx44 ortho;
  MTXOrtho(ortho, 0.0f, 481.0f, 0.0f, 640.0f, -1.0f, 1.0f);  // 80340494 (the screen; the EFB's height + 1)
  Mtx id;
  MTXIdentity(id);  // 80340464
  GXSetProjection(ortho, GX_ORTHOGRAPHIC);
  GXLoadPosMtxImm(id, GX_PNMTX0);
  GXSetCurrentMtx(GX_PNMTX0);
  GXSetZMode(GX_TRUE, GX_ALWAYS, GX_FALSE);
  GXSetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_NOOP);
  GXSetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
  GXSetZCompLoc(GX_TRUE);
  GXSetChanCtrl(GX_COLOR0A0, GX_FALSE, GX_SRC_REG, GX_SRC_REG, GX_LIGHT_NULL, GX_DF_NONE, GX_AF_NONE);
  GXSetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0);
  GXSetTevOp(GX_TEVSTAGE0, GX_PASSCLR);
  GXSetNumTexGens(0);
  GXSetNumTevStages(1);
  // The material colour: the word (int)(DAT_80407F78 x 255) & 0xFF = black at that alpha (DAT_801925C0 = 255.0).
  GXSetChanMatColor(GX_COLOR0A0, GXColor{0, 0, 0, std::uint8_t(int(g_dim * 255.0f) & 0xFF)});
  GXClearVtxDesc();
  GXSetVtxDesc(GX_VA_POS, GX_DIRECT);
  GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
  GXBegin(GX_QUADS, GX_VTXFMT0, 4);  // (803404D4 +4 / +6: the EFB's width and height, + 1)
  GXPosition3f32(0.0f, 0.0f, 0.0f);
  GXPosition3f32(640.0f, 0.0f, 0.0f);
  GXPosition3f32(640.0f, 481.0f, 0.0f);
  GXPosition3f32(0.0f, 481.0f, 0.0f);
  GXEnd();
  GXSetProjection(NuMtlProjection(), GX_PERSPECTIVE);  // (port: back to the frame's projection)
}

bool NuResetTick(int retraces, int card_mount_busy, int card_write_busy) {  // 80038210
  if (card_mount_busy) g_wait = 0.25f;  // DAT_8040ADF8: DAT_80192BEC
  if (card_write_busy) g_wait = 4.0f;   // DAT_80408238: DAT_80192BF0
  switch (g_state) {
    case 0: g_wait -= wait_step(retraces); return true;
    case 1:  // (the reset button held: never on the PC)
      g_wait -= wait_step(retraces);
      if (0.0f < g_wait) return true;
      g_state = 2;
      return true;
    case 3: case 6:  // OSResetSystem (3: the hot reset; 6: the IPL's menu, after the video black and the sound quit)
      if (trace()) std::fprintf(stderr, "[reset] the console resets (state %d): the run ends\n", g_state);
      return false;
    case 4:
      g_wait -= wait_step(retraces);
      if (0.0f < g_wait) return true;  // (DAT_80192C00 = 0.0)
      g_state = 5;
      return true;
    case 2: case 5:
      g_fade += fade_step(retraces);
      if (1.0f < g_fade) {  // DAT_80192C10
        g_fade = 1.0f;
        g_state = g_state == 2 ? 3 : 6;
      }
      g_dim = g_fade;  // 8003735C
      g_volume = 1.0f - g_fade;
      if (trace()) std::fprintf(stderr, "[reset] fade %.2f\n", g_fade);
      return true;
    default: return true;
  }
}

}  // namespace lsw
