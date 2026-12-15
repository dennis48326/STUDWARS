// PC addition (not in the original): the F1 overlay, once the game runs (after the launcher). Dear ImGui through
// aurora, drawn over the game's frame. It holds the graphics settings (pc_gfx.hpp: aspect, render resolution,
// display mode, MSAA, anisotropic filtering, vsync, frame rate) and the cutscene skip, saved to lsw.ini as they
// change, and Quit to launcher: the game ends cleanly (as when the window is closed) and lsw.exe starts again with
// --launcher.
// While it is open the pads read nothing (and stay blocked after it closes until every button is up), and in a
// level the game's update is held (main.cpp: the frame is drawn as it stands). F1 or Escape closes it.
#pragma once

#include <aurora/event.h>

namespace lsw {

// An aurora event: true when the overlay took it (F1, Escape while open).
bool PcOverlayEvent(const AuroraEvent* e);
// Each window frame, inside the aurora frame (before the game's draw).
void PcOverlayDraw();
bool PcOverlayOpen();
// The pads are held at rest (open, or closed with a button still down).
bool PcOverlayBlocksPads();
void PcOverlayPadsReleased();
// Quit to launcher was chosen: the run ends at the next frame boundary; main starts lsw.exe --launcher after it.
bool PcOverlayQuitToLauncher();
// LSW_OVERLAY_TEST=<frame>[:quit] (tests): opens the overlay at that window frame (quit: chooses Quit to launcher).
void PcOverlayTestTick(long frame);

}  // namespace lsw
