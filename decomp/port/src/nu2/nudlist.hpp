// nu2api nu3d/nudlist.c: the display-list manager (port). A display scene (PSID) carries one command
// list, cut into per-material blocks and sort ranges. Each frame the game:
//   1. NuDlRenderScene (8002A5A0 -> 80011864): culls the scene's items (80011214: frustum + distance LOD)
//      into 2-bit visibility, marks their materials, recomputes their model-view matrices (8002C324), and
//      appends each visible instance's TRANSFORM_REF + GEOMCALL to its material's dynamic list (800119C8);
//   2. NuDlFlushViewport (80027564 -> 80010C30): queues the sort ranges for the viewport;
//   3. NuDlUpdate (8001280C): turns the bits into command kinds (8001168C items, 80012514 materials) and
//      hooks the dynamic lists in behind each material's MTL (8001260C);
//   4. NuDlRun (80012980): runs each queued range through 8002BFC0;
//   5. NuDlEndFrame (800128B0): flips the double-buffered bits and clears the new ones (8000F8A8).
// The command kinds are written into the scene file in place, as on the console (its storage is ours).
#pragma once
#include <dolphin/mtx.h>

#include <cstdint>

namespace lsw {

struct NuGScn;
struct NuMtl;

// The camera as the culling and the matrix code read it.
struct NuDlCamera {
  Mtx view;             // 80340404: the GX view matrix (column vectors, looking down -z)
  float nu_view[4][4];  // 801B1638: the same as a Nu matrix (row vectors, looking down +z)
  float eye[3];         // 80313298
  float near_z, far_z;  // 803132B0 / 803132B4
  float tan_y, tan_x;   // 8040AD3C / 8040AD40: half-angle tangents (x = y / (height / width))
};
// Port helper: the camera from a GX view matrix, vertical field of view and aspect (width / height).
NuDlCamera NuDlMakeCamera(const Mtx view, float fovy_deg, float aspect, float near_z, float far_z);
void NuDlSetCamera(const NuDlCamera& cam);

// 80024D58 NuMtlSetCurrentRenderPlane(plane): DAT_80407D20 = plane (0..0x17, else an error), the old one returned.
// Scenes registered while it isn't 0 get plane x 0x20000 added to their sort keys (80010EF8), and materials made by
// 80024BF0 / 80024C18 take it as their layer (+0xA7; the port's callers run at plane 0). 800CA388 sets 10 around
// area 3's (the pod race's) character models, so they draw after the level's ranges.
int NuMtlSetCurrentRenderPlane(int plane);
int NuMtlCurrentRenderPlane();
// 80010EF8: register a display scene (its sort ranges join the global list 801B1490, sorted by key).
void NuDlRegisterScene(NuGScn& s);
// The display scene's +0x74 |= 0x8000000 (800CA308, things.gsc): each viewport flush (80010C30) files a copy of the
// commands its instances added since the last flush, so later ones go into a later layer.
void NuDlSetSnapshot(NuGScn& s);
// Port helper (8002A3A8's removal part): take the scene out before its memory goes.
void NuDlUnregisterScene(NuGScn& s);

void NuDlRenderScene(NuGScn& s);   // 8002A5A0 -> 80011864
// 800119C8: one instance (0xD0 record of the scene's display scene) drawn at the given Nu matrix this frame:
// culled against the camera, its LOD's geometry appended to its materials' dynamic lists. Called between
// NuDlRenderScene and NuDlFlushViewport (the game's special objects, nuspecial.c).
int NuDlDrawInstance(NuGScn& s, const std::uint8_t* inst, const float m[4][4]);  // 1 when in view
// 800119C8 with flag 2 (80013124): a skinned instance: not culled; each geometry's skinned copy (8002BB60,
// palette[i] = inverse bind x joint, Nu matrices) drawn at m.
void NuDlDrawSkinned(NuGScn& s, const std::uint8_t* inst, const float m[4][4], const float (*palette)[4][4],
                     const float* morph);
// 80023628: the box (mn, mx) at the Nu matrix m (null: world space) against the camera: 0 outside.
int NuDlFrustumTest(float far_z, const float mn[3], const float mx[3], const float m[4][4]);
// 80023F80: a sphere (point p through m, null = identity) against the view; true when outside.
bool NuViewSphereOutside(float r, const float p[3], const float m[4][4]);
// DAT_80407D6C (800119C8): a forced LOD for instances with LODs; 0 = by distance. 800944CC sets 1 around a
// creature's reflection.
void NuDlSetForcedLod(int k);
// 80013184: the alpha the following instances get (on = 0: back to opaque; the alpha is kept).
void NuDlSetInstanceAlpha(float alpha, int on);
int NuDlFlushViewport();           // 80010C30: the layer index, -1 when nothing was queued
// (Port.) A layer that is one immediate draw: for 2D quads the original appends to a dynamic material's list
// (800374C8 with material +0xCC) and flushes alone (the letterbox bars, 8011EC88). Runs in layer order.
int NuDlFlushViewportDraw(void (*draw)());
// (Port.) An immediate draw run before a flushed layer's ranges (a record's clear done at the walk's point).
void NuDlSetLayerDraw(int layer, void (*draw)());
void NuDlUpdate();                 // 8001280C
void NuDlRun(int layer);           // 80012980
// 80025A70's loop: every layer built this frame, in order (80012980 each); after a layer whose frame record has
// the post flag (80027C00), 8002E4D8 (the joint shadows, ngc_shadow.hpp).
void NuDlRunAll();
void NuDlEndFrame();               // 800128B0

// The camera NuDlSetCamera set (80340404 / 801B1638).
const NuDlCamera& NuDlCurrentCamera();

// Dynamic materials (materials made at run time, not in a scene file). 80012AB4 queues one and 80010120
// (at the next 8001280C) gives it a block in a sort range of the fake scene 801B138C, keyed
// (short) +0xF8 + 0x20000 x +0xA7; ranges join the global list 801B1490 by key like a scene's. The port
// registers at once (same order).
void NuDlRegisterDynamicMaterial(NuMtl& m, int key);
// 80026F0C's end: the geometry record (0x50 bytes, big-endian, self-relative offsets; positions in world
// space) appended to m's dynamic list: the global render state's commands (8002D770), TRANSFORM_REF (the
// view x identity, 8002C090 with DAT_801B0F08) and GEOMCALL; the fake scene's flag 0x40000000 and m's bit
// set. The geometry must stay valid until the frame has run.
void NuDlDrawDynamic(NuMtl& m, const std::uint8_t* geom);

// Port statistics for the last frame (logging and checks).
struct NuDlStats {
  long items = 0, items_visible = 0, instances = 0, instances_visible = 0;
  long geometry_drawn = 0, geometry_refused = 0, commands_run = 0;
};
const NuDlStats& NuDlLastStats();
// LSW_DL_CHECK=1: report the culling cross-check (see nudlist.cpp).
void NuDlCheckReport();

}  // namespace lsw
