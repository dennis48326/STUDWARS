// lego main.c 8009E174 (port): the screen materials made at boot (from 8009CC00).
#pragma once

namespace lsw {

struct NuMtl;

// 8009E174:
// - DAT_80408F28 = 80024F10({0xB, 0x100, 0x100}) = 0 in this build (the screen-copy texture is never made);
// - A = DAT_8040A630: numtl 80024BF0(1) (a material at the layer DAT_80407D20, not on the dynamic list), z mode 3,
//   clamp S / T, +0xB9 1, unlit (+0xBF 2) with vertex colour (+0xC0 1), blend (+0xB8 1), alpha +0xF0 = 1.0
//   (DAT_8019EA20), sort +0xF8 0x7FFF, texture DAT_80408F28 (0); compiled twice (80024CD4), then 80033FC8: texture
//   -1 (the frame texture, 8003708C) and compiled again; DAT_80408F28 = 1 after;
// - B = DAT_8040A634: the same with no blend (+0xB8 0), texture -1, sort 0x7FFE: never compiled;
// - C = DAT_8040A638: as A with texture 0 and sort 0x7FFE (untextured: a plain blended quad), compiled;
// - 8007BF60: D = DAT_8040AF28 (z mode 3, clamp, unlit, vertex colour, blend, texture 0), compiled; DAT_80408CB4 = 1
//   (neither is read again: an r13 scan finds only these stores);
// - DAT_80408F20 = 0.
// Their users: 8009E310 (the wipe), 8009E6FC, 8009E7DC.
void ScreenMaterialsInit();
// 0 = A (DAT_8040A630), 1 = B (634), 2 = C (638), 3 = D (DAT_8040AF28); null before the init.
NuMtl* ScreenMaterial(int i);
// DAT_80408F28 (1 after the init).
bool ScreenMaterialsMade();
// 8009E6FC: the frozen frame. At screen level 1 or more (DAT_8040AF74) the frame texture (material A) drawn over
// the whole 640 x 224 2D screen at colour 0x80808080; below 1 its faded draw is 80027690, empty in this build.
void FrozenFrameDraw();
// 80027868(u0, v0, u1, v1, x, y, w, h, 0x80808080, A): the frame texture on a rectangle in 1/16 units (the
// frozen frame and the wipe's slide, 8009E310).
void FrameTextureQuad(float u0, float v0, float u1, float v1, int x, int y, int w, int h);
// 8009E7DC: the menu dim (DAT_8040A63C): black at alpha 32 x v over the screen while v (stepped by 2 x dt toward 1
// with a menu up, else toward 0) is not 0. ScreenDimFlush draws this frame's quad where the console's
// immediate stream runs: after every layer (80012A1C), before the 2D pass's own immediate draws.
void ScreenDim(bool menu, float dt);
void ScreenDimFlush();
// DAT_8040A63C written (the frame end's copy request and 800A1CEC: 0).
void ScreenDimSet(float v);

}  // namespace lsw
