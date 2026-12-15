// lego main.c 8009E8B4 (port): the frame's end before the render (the frozen-screen state, the frame copy, the
// pause's music), and the screen level DAT_8040AF74 it tests.
#pragma once

#include <cstdint>

namespace lsw {

struct LevelWorld;

// DAT_8040AF74 / DAT_8040AF88: the screen level (1 = normal) and its target; 800B3980 moves the level toward the
// target by dt each frame. Both 0 in .bss; the mode start (800A0844) sets both to 1; 800C9648 (a hub door that
// opens the chapter menu) sets the target to 0. (Other writers, 800CA4AC (the loading screen: 1) and 800DF8A8,
// are not ported.)
void ScreenLevelSet(float level, float target);
void ScreenLevelTarget(float target);
// DAT_8040AF88.
float ScreenLevelTargetValue();
// DAT_80408F14 (the wipe's flag: the frozen frame slides off at the next start; also set by the loading screen 800CA4AC).
void FrameWipeFlagSet(bool on);

// The screen wipe (lego main.c). DAT_80408F00 = its value: -0.1 none, 1 the screen covered. Many updates test it
// (no fade: value -0.1). The level loop runs until a request is asked for, the value is 1 and the hold is over.
float WipeValue();        // DAT_80408F00
bool WipeHold();          // DAT_80408F08
bool WipeFlag();          // DAT_80408F14
bool WipeSnap();          // DAT_80408F18: the next start has no wipe
void WipeSnapSet(bool on);
void WipeSkipDraw();      // DAT_80408F1C = 1
void WipeSet(float v);    // DAT_80408F00 written (the chapter / free-play menus: 1)
void WipeMinicut();       // 8011D78C's wipe_out: value 1, speed -1, F2C 2, ECC 1, F14 1, "WipeScreen"
void WipeStart(int level, int next, int mode_next, int area);  // 8009DAE8
void WipeClock(float dt);  // 8009DC18
void WipeModeStart(bool icons, bool minicut);  // main 800A0844's set-up at a mode start
void WipeFrameDraw();      // main 800A0844's frame: F1C, else 8009DCE8 (the black bars)
void ScreenLevelTick(float dt);  // 800B3980's part
float ScreenLevel();

// 8009E8B4. Inputs the port lacks are named in frame_end.cpp.
void FrameEnd();
// (Port.) The frozen frame / the wipe's slide FrameEnd queued, drawn where the console's immediate stream runs: after
// every layer of the frame (80012A1C), before the dim and the 2D pass's own draws.
void FrameEndDraw();

// 800B4A88(a): the fade's draw, the front-end starfield's 4 balls (stuff\starfield.gsc) at alpha a.
// 800BA1AC(dt): its animation. Both in main.cpp.
void FadeDraw(float a);
void StarfieldUpdate(float dt);

// DAT_80408F20: the frozen screen (the last frame copy drawn behind a menu / a fade: 8009E6FC, not ported).
bool FrameFrozen();
// DAT_80408F2C = v: the frame end asks for a frame copy (1: a level end, 2: with the wipe, which also freezes).
// (Set by ~25 level-end sites in the original; none is wired in the port.)
void FrameEndRequestCopy(int v);

// 800B594C (end of the game update): the frame's clear colours DAT_8040A628 / A62C: on the titles, credits, status
// levels (flag 0x4000) or a screen level below 1 the fade colours (black here), else the level entry's +0x5C..+0x61.
void FrameSetClearColours(const LevelWorld& w);
// The colour the frame clears use (DAT_8040A628: 8002765C, or 80027668 with the same registers).
std::uint32_t FrameClearColour();

}  // namespace lsw
