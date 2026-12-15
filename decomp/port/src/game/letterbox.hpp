// lego cut.c 8011E134 / 8011EC88 and main.c 8009D9D8 (port): the cut-scene letterbox bars.
#pragma once

namespace lsw {

struct LevelWorld;
struct NuMtl;

// 8009D9D8 (from the boot's 800CA018): three materials, all z mode 3, +0xB9 1, clamp, unlit with vertex colour:
// DAT_8040AF68 alpha mode 3 (subtract), DAT_8040AF6C alpha mode 1, both numtl 80024BF0; DAT_8040AF70 alpha mode 1,
// sort 100, numtl 80024C18 (on the dynamic list): the bars' material.
void FadeMaterialsInit();

// 80025C38 / 80025DEC with material DAT_8040AF6C: rectangles in 1/16 units with corner colours (0xAABBGGRR
// words: top left, top right, bottom left, bottom right).
struct FadeRect {
  int x, y, w, h;
  unsigned c[4];
};
void FadeRectsDraw(const FadeRect* r, int n);
// 0 = DAT_8040AF68, 1 = AF6C, 2 = AF70 (null before the init).
NuMtl* FadeMaterial(int i);

// 8011E134 (8009FB78, after 8010B464): DAT_8040993C (the bars, 0 none .. 1 full; minicut.cpp sets it at once on a
// cut's start / the world start) eased toward its target by 2 dt: 1 while a flag-1 minicut runs on a level entry
// without flag 0x4000, or (not area 3) the camera mode 803E028C is 5, or 2 with DAT_8040B08C (neither ported); else 0.
void LetterboxUpdate(const LevelWorld* w, float dt);

// 8011EC88(world) (the main loop, before 8009E8B4): above 0 (DAT_801ACB00), two black (0x80000000) rectangles
// (80025C38 with DAT_8040AF70) of the full width 0x2800 and height h = (int)(0xE00 x k x NuSin((int)(level x 16384))),
// k = 0.1 (DAT_80409968), or 0.212766 (DAT_8040996C) on level 0x77 or after minicut 0x5F: one at the top, one at
// 0xE00 - h (units of 1/16 of the 640 x 224 screen). 80025C38 -> 800374C8 appends the quads to the material's
// dynamic list (+0xCC); the render end (80027564) flushes them as their own layer, alone (sort 100 orders nothing).
// That layer runs after GameDraw's (800A0474's world and particle layers) and before the main frame's (the pause dim
// 8009E7DC, the 2D pass 800D8038, the wipe). The port computes the height here and makes the layer in LetterboxLayer.
void LetterboxDraw(const LevelWorld* w);
// The bars' layer (8011EC88's 80027564), made where it falls in the port's frame: after the level draw's debris
// layers, before the 2D pass's display-list phase (and in the blank frame before it too). The quads are drawn by
// the layer's run (immediate GX with the bars' material) instead of through the dynamic list: same place, same output.
void LetterboxLayer();
// DAT_8040993C.
float LetterboxLevel();
void LetterboxSet(float v);

}  // namespace lsw
