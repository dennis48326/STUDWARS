// nu2api.legogc nu3d/ngc/nurndr.c: the blob shadows (port). A caller queues a shadow (80027C58: a radius, a
// point on the floor, an alpha) and once a frame the level draw (800A0474) turns the queue into one dynamic
// geometry of flat, untilted squares on the XZ plane (800253A0), drawn with the shadow material that the boot
// (800CA018) makes: "stuff\gradient", unlit, blended, no z writes.
#pragma once
#include <cstdint>

namespace lsw {

struct NuMtl;

// 800239E4(points, n, 0): the points against the frame camera (801B1638 as a Nu matrix; near / far 803132B0 /
// 803132B4, half-angle tangents 8040AD40 (x) / 8040AD3C (y)). The bits every point is outside of: 0x20 before
// the near plane, 0x10 past the far one, 1 / 2 left / right, 8 / 4 below / above; 0 = some point inside every
// plane of its own. (The matrix argument m != 0, 8000EEDC's model x view, is not used by the shadows.)
unsigned NuViewClipCode(const float* points, int n);

// 80027C58(r, p, alpha): queued when p is in view (800239E4(p, 1, 0) == 0) and the queue (0x80 records of
// 0x18 bytes at 8033EAD8, count DAT_8040AD6C) has room. The caller's point is raised by 0.01 (DAT_80191614)
// in place before it is kept. The alpha is kept as a short (its low byte is drawn). (The callers pass two
// more shorts, the floor's angles, and a 0: the GameCube code doesn't read them.)
void NuShadowAdd(float r, float p[3], int alpha);

// 800253A0(mtl): every queued shadow drawn, then the queue emptied. A square of half-size r around the point at
// its height, vertex colour (0, 0, 0, alpha), UVs 0 / 0x3FFF (frac 14), one GX_QUADS list; the geometry
// (flags 0xE80) joins the material's dynamic list with the view x identity (8002C090 with DAT_801B0F08). A
// null material = DAT_80407D50 (not ported: the shadows are dropped).
void NuShadowsDraw(NuMtl* m);

// 800CA018's part (800CA1F0..800CA27C): DAT_8040AF7C = 80024C18() (a dynamic material at the layer
// DAT_80407D20 = 0) with cull none (+0xBD 2), z test without writes (+0xBE 1), blend (+0xB8 1), +0xC5 1,
// no alpha test (+0xC2 1), colour 1 (+0xD0..+0xD8, DAT_801A4D10), alpha 0.999 (+0xF0, DAT_801A4D14), sort
// value 0xFF (+0xF8) and the texture 80024DC8("stuff\gradient") (.ctx); compiled (80024CD4).
void NuShadowBootLoad();
// DAT_8040AF7C (null before the boot load).
NuMtl* NuShadowMaterial();

// The parameters of the joint shadow records (80024F68 copies them into each record of 803378CC): 80027C0C(w, h, v, colour) -> 8033EACC..D4 = v, DAT_80407CD0 / CD4 = w / h, DAT_8040AD68 = the colour
// halved for GX: alpha (bits 24..30) x 2 in the top byte, each RGB byte >> 1 (the records keep its top byte).
struct NuJointShadowParams {
  float v[3] = {0.0f, 0.0f, 0.0f};
  float w = 0.0f, h = 0.0f;
  unsigned colour = 0;
};
void NuJointShadowSet(float w, float h, const float v[3], unsigned colour);  // 80027C0C
const NuJointShadowParams& NuJointShadow();

// The joint shadows: shadow volumes counted in the frame buffer's alpha.
// 80024F68 (NuHGobjDraw), per model shadow record (+0x3C, 0x10 bytes) unless the model's +0x81: a record of the list
// 803378CC (0x68 bytes, at most 0x118 a frame, DAT_80407CE0; DAT_80407CD8 = 1): the record's joint (byte +0xF)
// matrix x the world (8000EB44), its ellipses (word 0, count byte +0xC), boxes / capsules (word 1, byte +0xD), hull
// (word 2 = {faces, points}, only with byte +0xE: drawn that many times), the parameters above and an id
// (DAT_80407CDC, never reset).
void NuJointShadowRecord(const float m[4][4], const std::uint8_t* boxes, int nboxes, const std::uint8_t* ellipses,
                         int nellipses, const std::uint8_t* hull_faces, const std::uint8_t* hull_points, int nhull);
// 8002E4D8, run by the swap 80025A70 for a frame record with the post flag (80027C00 sets it after the level's
// world layer: the next record, the particle pass 0's layer): with records, 8002303C(0x80, 0) builds the volumes
// (8002303C / 80021784 / 800225C4 / 80022A88 / 80022DE8) and 8002DE44 draws them; the list is emptied.
// PORT: drawn (draw = true) right after that layer in NuDlRunAll; NuRndrSwap runs it undrawn when no layer run
// did (headless), so the list empties every frame as in the original; once a frame (NuJointShadowsFrameEnd).
void NuJointShadowsRun(bool draw);
void NuJointShadowsFrameEnd();

}  // namespace lsw
