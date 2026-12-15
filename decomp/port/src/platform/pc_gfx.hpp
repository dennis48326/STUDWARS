// PC additions (not in the original): the graphics settings of the F1 overlay (overlay.hpp) and the launcher's
// lsw.ini, and the frame pacing above the console's 60 frames a second.
//
// - Aspect: 4:3 (the original: aurora's FIT policy, pillarboxed) or widescreen: aurora's STRETCH policy (the 640 x 480
//   frame spread over the whole window) with the game's projection widened by PcAspectScale() (GameCameraApply: the
//   view, culling, portals, world-to-screen; Hor+, the vertical view unchanged). The 3D HUD keeps its 4:3 layout in
//   the middle; full-screen 2D (fades, letterbox, clears) covers the window; text, logos and movies keep 4:3
//   (PcOrtho43). Windows narrower than 4:3 stay 4:3.
// - Render resolution: aurora's frame buffer scale (0 = the window's own pixels, n = n x 640 x 480).
// - Display: a window (its size), borderless full screen, exclusive full screen (a display mode: its refresh rate).
// - MSAA: aurora's sample count, taken at start-up only. Anisotropic filtering: aurora's sampler strength for the
//   mip-mapped textures (they ask for GX_ANISO_4: ngc_mtl.cpp); 1 = off.
// - Vsync: aurora's present mode, at run time (off only has an effect with Vulkan: see PcGfxStartApi).
// - Graphics API: automatic (D3D12), D3D12, Vulkan, D3D11 (aurora's backend, taken at start-up).
// - Frame rate: 60 = the original (a fixed 1/60 s step a frame, the limiter at 60); above it the step is the
//   frame's own time (1/target when close to it), at most 2 x 1/60 as the original's own variable step (main 800A0844:
//   DAT_80408E9C = base x retraces, capped at 2 x base). The console's per-retrace ticks (the sound stream, the sound
//   effects, the material ripples, the rumble motors) run PcRetraces() times a frame: real time, whatever the rate.
//   LSW_FPS=<n> (tests): headless runs with that step.
#pragma once

#include <aurora/aurora.h>

namespace lsw {

struct LauncherSettings;

// Before aurora_initialize: MSAA, anisotropy, vsync, the window's size.
void PcGfxConfigure(AuroraConfig& c, const LauncherSettings& s);
// Applies (and keeps) the settings: everything but MSAA at once. Window runs only.
void PcGfxApply(const LauncherSettings& s);
// (PC) A window (not full screen): shrunk to the screen's usable area if it is bigger (its shape kept, frame
// included) and centred there.
void PcGfxFitWindow();
const LauncherSettings& PcGfxSettings();
// The MSAA the window was made with (a change waits for the next start).
int PcGfxStartMsaa();
// The graphics API (lsw.ini api=) the window was made with, and whether it is Vulkan. Through Dawn's D3D12 / D3D11
// swapchains the present waits for the display even with vsync off (measured: 60 a second on a 60 Hz screen); with
// Vulkan vsync off runs free.
int PcGfxStartApi();
bool PcGfxVulkan();
// Each frame, after the present: the aspect, the limiter, the next frame's step and retraces.
void PcGfxFrame();
// The console retraces (1/60 s) the last frame stood for: 1 at 60 frames a second; 0 or more above.
int PcRetraces();
// The projection's x scale: 1 at 4:3, (4/3) / (window width / height) in widescreen.
float PcAspectScale();
// MTXOrtho(m, t, b, l, r, n, f) with its x range widened about its middle by 1 / PcAspectScale(): the 640-wide 2D
// keeps its 4:3 shape in the middle of a wide frame.
void PcOrtho43(float m[4][4], float t, float b, float l, float r, float n, float f);
// Frames a second, measured over the last half second.
float PcMeasuredFps();

}  // namespace lsw
