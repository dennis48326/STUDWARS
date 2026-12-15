// nu2api.legogc nu3d/ngc/nurndr.c: the blob shadows (port). A caller queues a shadow (8013EC98: a radius, a
// point on the floor, an alpha) and once a frame the level draw (80003E70) turns the queue into one dynamic
// geometry of flat, untilted squares on the XZ plane (8013C638), drawn with the shadow material that the boot
// (800358D4) makes: "stuff\gradient", unlit, blended, no z writes.
#pragma once
#include <cstdint>

namespace tot {

struct NuMtl;

// 8012EC98(points, n, 0): the points against the frame camera (LSW1 801B1638 as a Nu matrix; near / far LSW1 803132B0 /
// LSW1 803132B4, half-angle tangents 8040AD40 (x) / 8040AD3C (y)). The bits every point is outside of: 0x20 before
// the near plane, 0x10 past the far one, 1 / 2 left / right, 8 / 4 below / above; 0 = some point inside every
// plane of its own. (The matrix argument m != 0, 8011F850's model x view, is not used by the shadows.)
unsigned NuViewClipCode(const float* points, int n);

// 8013EC98(r, p, alpha): queued when p is in view (8012EC98(p, 1, 0) == 0) and the queue (0x80 records of
// 0x18 bytes at LSW1 8033EAD8, count DAT_8040AD6C) has room. The caller's point is raised by 0.01 (DAT_LSW1 80191614)
// in place before it is kept. The alpha is kept as a short (its low byte is drawn). (The callers pass two
// more shorts, the floor's angles, and a 0: the GameCube code doesn't read them.)
void NuShadowAdd(float r, float p[3], int alpha);

// 8013C638(mtl): every queued shadow drawn, then the queue emptied. A square of half-size r around the point at
// its height, vertex colour (0, 0, 0, alpha), UVs 0 / 0x3FFF (frac 14), one GX_QUADS list; the geometry
// (flags 0xE80) joins the material's dynamic list with the view x identity (801431F4 with DAT_LSW1 801B0F08). A
// null material = DAT_80407D50 (not ported: the shadows are dropped).
void NuShadowsDraw(NuMtl* m);

// 800358D4's part (LSW1 800CA1F0..LSW1 800CA27C): DAT_8040AF7C = 8013BE0C() (a dynamic material at the layer
// DAT_80407D20 = 0) with cull none (+0xBD 2), z test without writes (+0xBE 1), blend (+0xB8 1), +0xC5 1,
// no alpha test (+0xC2 1), colour 1 (+0xD0..+0xD8, DAT_LSW1 801A4D10), alpha 0.999 (+0xF0, DAT_LSW1 801A4D14), sort
// value 0xFF (+0xF8) and the texture 8013BFA4("stuff\gradient") (.ctx); compiled (8013BEC8).
void NuShadowBootLoad();
// DAT_8040AF7C (null before the boot load).
NuMtl* NuShadowMaterial();

// The parameters of the joint shadow records (8013C1CC copies them into each record of LSW1 803378CC): 8013EC50(w, h, v, colour) -> LSW1 8033EACC..D4 = v, DAT_80407CD0 / CD4 = w / h, DAT_8040AD68 = the colour
// halved for GX: alpha (bits 24..30) x 2 in the top byte, each RGB byte >> 1 (the records keep its top byte).
struct NuJointShadowParams {
  float v[3] = {0.0f, 0.0f, 0.0f};
  float w = 0.0f, h = 0.0f;
  unsigned colour = 0;
};
void NuJointShadowSet(float w, float h, const float v[3], unsigned colour);  // 8013EC50
const NuJointShadowParams& NuJointShadow();

// The joint shadows: shadow volumes counted in the frame buffer's alpha.
// 8013C1CC (NuHGobjDraw), per model shadow record (+0x3C, 0x10 bytes) unless the model's +0x81: a record of the list
// LSW1 803378CC (0x68 bytes, at most 0x118 a frame, DAT_80407CE0; DAT_80407CD8 = 1): the record's joint (byte +0xF)
// matrix x the world (8011F34C), its ellipses (word 0, count byte +0xC), boxes / capsules (word 1, byte +0xD), hull
// (word 2 = {faces, points}, only with byte +0xE: drawn that many times), the parameters above and an id
// (DAT_80407CDC, never reset).
void NuJointShadowRecord(const float m[4][4], const std::uint8_t* boxes, int nboxes, const std::uint8_t* ellipses,
                         int nellipses, const std::uint8_t* hull_faces, const std::uint8_t* hull_points, int nhull);
// LSW1 8002E4D8, run by the swap 8013CE34 for a frame record with the post flag (LSW1 80027C00 sets it after the level's
// world layer: the next record, the particle pass 0's layer): with records, 80137180(0x80, 0) builds the volumes
// (80137180 / 801357B0 / 801366D0 / 80136BCC / 80136F2C) and LSW1 8002DE44 draws them; the list is emptied.
// PORT: drawn (draw = true) right after that layer in NuDlRunAll; NuRndrSwap runs it undrawn when no layer run
// did (headless), so the list empties every frame as in the original; once a frame (NuJointShadowsFrameEnd).
void NuJointShadowsRun(bool draw);
void NuJointShadowsFrameEnd();

}  // namespace tot
