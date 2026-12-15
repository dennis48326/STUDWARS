// See nurndr.hpp.
#include "nu2/nurndr.hpp"
#include "nu2/ngc_shadow.hpp"
#include "nu2/ngc_mtl.hpp"
#include "nu2/nudlist.hpp"
#include "tot/port.hpp"
#include "platform/pc_frame.hpp"

#include <dolphin/gx.h>
#include <dolphin/mtx.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace tot {

namespace {
std::uint32_t g_clear_flags = 0;               // DAT_8040A33C
std::uint32_t g_clear_colour = 0;              // DAT_8040A340
int g_block_top = 0xF00;                       // DAT_80407D80
int g_word_top = 0x800;                        // DAT_80407D84
alignas(32) std::uint8_t g_blocks[0xF00];      // LSW1 802198A4
alignas(32) std::uint8_t g_cleared[0x400];     // LSW1 8021A7A4
alignas(32) float g_words[0x800];              // LSW1 8021D8A4
NuRndrRecord g_records[16];                    // LSW1 8021F8A4 / LSW1 8021F8E4 / LSW1 8021F924 / LSW1 8021F964
int g_record_count = 0;                        // DAT_80407DE4
std::uint32_t g_post = 0;                      // DAT_80407DD8 (LSW1 80027C00 sets it)
const bool g_trace = std::getenv("TOT_TRACE_NURNDR") != nullptr;  // (not in the original)
std::uint32_t g_last_clear = 0;                // 8013CE34's r3: the last clear's flags (0 after a layer ran)

// 8014E1E4(flags, colour): the clear quad over the EFB. Ortho LSW1 80340494 = (0, efbHeight, 0, fbWidth, 0, 16777215),
// identity LSW1 80340464, z ALWAYS with writes when flags & 0x200 (else no z), colour and alpha writes when flags & 0x100,
// no blend, no alpha test, z before texturing, channel 0 from the material register: (c & 0x7F) << 1,
// (c >> 8 & 0x7F) << 1, (c >> 16 & 0x7F) << 1, alpha 0x3F; one pass-colour stage, no texgens; position-only quad
// (0, 0) .. (fbWidth, efbHeight + 1) at z -16777214 (DAT_LSW1 8019262C: the far end). Then colour writes on, alpha off.
// (Its early out, a black colour with flags & 1 after a clearing display copy (DAT_80407F68), has no caller here:
// no clear passes flag 1.)
void quad_only(std::uint32_t flags, std::uint32_t c) {
  constexpr float kW = 640.0f, kH = 480.0f;  // LSW1 803404D8 / LSW1 803404DA
  Mtx44 ortho;
  MTXOrtho(ortho, 0.0f, kH, 0.0f, kW, 0.0f, 16777215.0f);
  Mtx id;
  MTXIdentity(id);
  GXSetProjection(ortho, GX_ORTHOGRAPHIC);
  GXLoadPosMtxImm(id, GX_PNMTX0);
  GXSetCurrentMtx(GX_PNMTX0);
  GXSetViewport(0, 0, kW, kH, 0, 1);
  if (flags & 0x200) GXSetZMode(GX_TRUE, GX_ALWAYS, GX_TRUE);
  else GXSetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
  const GXBool colour = (flags & 0x100) ? GX_TRUE : GX_FALSE;
  GXSetColorUpdate(colour);
  GXSetAlphaUpdate(colour);
  GXSetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_COPY);
  GXSetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
  GXSetZCompLoc(GX_TRUE);
  GXSetChanCtrl(GX_COLOR0A0, GX_FALSE, GX_SRC_REG, GX_SRC_REG, GX_LIGHT_NULL, GX_DF_NONE, GX_AF_NONE);
  GXSetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD_NULL, GX_TEXMAP_NULL, GX_COLOR0A0);
  GXSetTevOp(GX_TEVSTAGE0, GX_PASSCLR);
  GXSetNumTexGens(0);
  GXSetNumTevStages(1);
  // (Port: an indirect stage a warp material left on (ngc_mtl, NumIndStages 1) reads texture coordinate 1, which
  // this quad has none of: on the console it only warps coordinates nothing samples; aurora refuses the shader.
  // The next bind sets the count again.)
  GXSetNumIndStages(0);
  GXSetTevDirect(GX_TEVSTAGE0);
  GXSetChanMatColor(GX_COLOR0A0, GXColor{std::uint8_t((c & 0x7F) << 1), std::uint8_t((c >> 8 & 0x7F) << 1),
                                         std::uint8_t((c >> 16 & 0x7F) << 1), 0x3F});
  GXClearVtxDesc();
  GXSetVtxDesc(GX_VA_POS, GX_DIRECT);
  GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
  const float z = -16777214.0f;
  GXBegin(GX_QUADS, GX_VTXFMT0, 4);
  GXPosition3f32(0.0f, 0.0f, z);
  GXPosition3f32(kW, 0.0f, z);
  GXPosition3f32(kW, kH + 1.0f, z);
  GXPosition3f32(0.0f, kH + 1.0f, z);
  GXEnd();
  GXSetColorUpdate(GX_TRUE);
  GXSetAlphaUpdate(GX_FALSE);
  GXSetProjection(NuMtlProjection(), GX_PERSPECTIVE);  // (port: back to the frame's projection)
}

// A record's clear in the walk (8013CE34): 8014E1E4, then 80148944 (the material state), 80147E50, 8014FD90 (no
// port state for those two).
void clear_quad(std::uint32_t flags, std::uint32_t c) {
  quad_only(flags, c);
  NuMtlStateReset();
}

// (Port.) A clear held for its record's layer (NuRndrDeferClears).
bool g_defer = false;
bool g_pending = false;
std::uint32_t g_pending_flags = 0, g_pending_colour = 0;
void pending_clear() {
  if (!PcHeadless()) clear_quad(g_pending_flags, g_pending_colour);
}
}  // namespace

void NuRndrDeferClears(bool on) { g_defer = on; }

void NuRndrClearQuad(std::uint32_t flags, std::uint32_t colour) {  // 8014E1E4
  if (!PcHeadless()) quad_only(flags, colour);
}

int NuRndrBegin() {  // 8013EA48
  g_clear_flags = 0;
  g_block_top = 0xF00;
  g_word_top = 0x800;
  std::memset(g_cleared, 0, sizeof g_cleared);
  return 1;
}

std::uint32_t NuRndrClearFlags() { return g_clear_flags; }
std::uint32_t NuRndrClearColour() { return g_clear_colour; }

void NuRndrClear(std::uint32_t flags, std::uint32_t colour) {  // 8013EB20
  g_clear_flags = flags;
  g_clear_colour = colour;
  // The walk 8013CE34 clears a record whose flags are non-zero and differ from the last clear's (that resets to 0
  // when a layer runs, and at each swap). PORT: the record's clear is drawn here, when it is set: in the port's frame
  // that comes before anything the record covers is drawn (its layers run later, its immediate draws after this).
  if (flags != 0 && flags != g_last_clear) {
    g_last_clear = flags;
    if (g_defer) g_pending = true, g_pending_flags = flags, g_pending_colour = colour;
    else if (!PcHeadless()) clear_quad(flags, colour);
  }
}

int NuRndrEnd(int layer) {  // 8013CD0C / LSW1 800275E0
  const int i = g_record_count;
  if (i >= 16) {  // (not in the original: it has no bound test)
    std::fprintf(stderr, "[nurndr] more than 16 render ends in a frame\n");
    g_post = 0;
    return -1;
  }
  if (g_pending) {  // (port: the held clear runs before the record's layer, as the walk does it)
    g_pending = false;
    if (layer >= 0) NuDlSetLayerDraw(layer, pending_clear);
    else layer = NuDlFlushViewportDraw(pending_clear);
  }
  g_records[i].post = g_post;
  g_records[i].layer = layer;
  g_records[i].colour = g_clear_colour;
  g_records[i].flags = g_clear_flags;
  g_record_count = i + 1;
  if (layer >= 0) g_last_clear = 0;  // (the walk: a layer ran)
  g_post = 0;
  return i;
}

int NuRndrRecordCount() { return g_record_count; }
const NuRndrRecord& NuRndrRecordAt(int i) { return g_records[i]; }

void NuRndrSwap() {  // 8013CE34 (the record walk)
  if (g_trace) {  // (not in the original)
    std::fprintf(stderr, "[nurndr] frame:");
    for (int i = 0; i < g_record_count; ++i)
      std::fprintf(stderr, " {0x%X 0x%X %d %u}", g_records[i].flags, g_records[i].colour, g_records[i].layer,
                   g_records[i].post);
    std::fprintf(stderr, "\n");
  }
  // LSW1 8002E4D8 for a record with the post flag (port: drawn by NuDlRunAll; undrawn here when no layer run did).
  for (int i = 0; i < g_record_count; ++i)
    if (g_records[i].post) NuJointShadowsRun(false);
  NuJointShadowsFrameEnd();
  g_record_count = 0;
  g_last_clear = 0;
}

void NuRndrSetPost() { g_post = 1; }  // LSW1 80027C00 (its two arguments unread)

int NuRndrPostAfterLayer() {
  int last = -1;
  for (int i = 0; i < g_record_count; ++i) {
    if (g_records[i].layer >= 0) last = g_records[i].layer;
    if (g_records[i].post) return last;
  }
  return -2;
}

void* NuRndrDeformerBlock(int n) {  // 8013E918
  const int size = n * 4 + 0x18;
  g_block_top -= size;
  if (g_block_top < 0) {
    std::fprintf(stderr, "No free blend shape deformer weights\n");  // (nuerror: fatal in the original)
    return nullptr;
  }
  std::memset(g_blocks + g_block_top, 0, std::size_t(size));
  return g_blocks + g_block_top;
}

float NuRndrDeformerWeight(const float* block, int i) {
  // 8014761C / 80147454 read block + 0x18 + i x 4 with no count check (a target past the block's count reads the
  // next block). The port reads the same, but 0 past the pool's end (not in the original).
  const auto* p = reinterpret_cast<const std::uint8_t*>(block) + 0x18 + i * 4;
  if (p < g_blocks || g_blocks + sizeof(g_blocks) < p + 4) return 0.0f;
  float v;
  std::memcpy(&v, p, 4);
  return v;
}

float* NuRndrDeformerWeights(int n) {  // 8013ED78
  g_word_top -= n;
  if (g_block_top < 0) {  // (the original tests the block pool's count here)
    std::fprintf(stderr, "No free blend shape deformer weights\n");
    return nullptr;
  }
  if (g_word_top < 0) {  // (not in the original: it would hand out memory below the pool)
    std::fprintf(stderr, "[nurndr] deformer weight pool overrun (%d)\n", g_word_top);
    return nullptr;
  }
  return g_words + g_word_top;
}

}  // namespace tot
