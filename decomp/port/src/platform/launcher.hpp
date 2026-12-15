// PC: the launcher (not in the original). lsw.exe opens it in its own window before the game boots when it is started
// by hand (no --headless / --frames / --level / --scene / --no-launcher / LSW_ROUTE), or when the disc image it has
// doesn't check out. It picks the disc image (a plain .iso / .gcm of LEGO Star Wars: The Video Game) and keeps it in
// lsw.ini next to the executable. Once the image checks out it plays the disc's own Dexter's Diner music
// (Audio\_Music\DexInside.gcm, the cantina band tune) until PLAY. Drawn with Dear ImGui through aurora.
#pragma once

#include <string>

#include <SDL3/SDL_video.h>
#include <aurora/aurora.h>

namespace lsw {

struct LauncherSettings {
  std::string iso;          // iso=
  bool showAtStart = true;  // launcher= : open the launcher when lsw.exe starts by hand
  bool music = true;        // music= : the launcher's music
  std::string track = "audio/_music/dexinside.gcm";  // track= : which of the disc's music tracks it plays
  bool skipCuts = true;     // skipcuts= : A skips a cutscene (a PC addition: the original has no cutscene skip)
  // Graphics (PC additions; the F1 overlay in the game, pc_gfx.hpp):
  int aspect = 0;           // aspect= : 0 4:3 (the original), 1 widescreen (the game widened to fill the window)
  int res = 0;              // res= : the render resolution, 0 the window's own pixels, n = n x 640 x 480
  int display = 0;          // display= : 0 a window, 1 borderless full screen, 2 exclusive full screen
  std::string mode;         // mode= : exclusive full screen's display mode, "<w>x<h>@<hz>" (empty: the desktop's)
  int winW = 0, winH = 0;   // window= : the window's size, "<w>x<h>" (0: aurora's default)
  int msaa = 1;             // msaa= : 1 (off), 2, 4, 8 samples (taken at start-up)
  int aniso = 1;            // aniso= : anisotropic filtering 1 (off), 2, 4, 8, 16
  bool vsync = true;        // vsync=
  int fps = 60;             // fps= : 60 (the original's rate), 0 unlimited, else a cap above 60
  int api = 0;              // api= : 0 automatic (D3D12 here), 1 D3D12, 2 Vulkan, 3 D3D11 (taken at start-up)
};

LauncherSettings LauncherLoad();               // lsw.ini (missing keys keep their defaults)
void LauncherSave(const LauncherSettings& s);  // lsw.ini

// The disc check: true when the image opens and is LEGO Star Wars; `what` = the title / the reason it was rejected.
bool LauncherCheckDisc(const std::string& path, std::string& what);

// aurora's ImGuiInitCallback: fonts (from the system when present, else ImGui's own) and the style.
void LauncherImGuiInit(const AuroraWindowSize* size);

// Runs the launcher in the already-initialised aurora window until PLAY (true; settings saved) or the window closes /
// QUIT (false). LSW_LAUNCHER_TEST=<seconds> (testing): PLAY by itself after that time; LSW_LAUNCHER_PNG=<path> a
// screenshot a second before.
bool RunLauncher(LauncherSettings& s, SDL_Window* window);

}  // namespace lsw
