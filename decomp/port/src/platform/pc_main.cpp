// LSW entry point: arguments, the disc image, aurora, boot checks, then the game's main (800A0844).
//
//   lsw.exe [--iso <image>] [--headless] [--frames N] [--level <name>] [--scene <path.csc>] [--launcher | --no-launcher]
// Started by hand (no --headless / --frames / --level / --scene / --no-launcher / LSW_ROUTE) it opens the launcher
// (launcher.hpp) first: the disc image (kept in lsw.ini next to lsw.exe), the disc's music.
// LSW_WINDOW_PNG=<path>: the frame aurora drew, 10 frames before the end of a --frames run.
// Without --iso the disc next to the project (LSW_DEFAULT_ISO, set by CMake) is used.
#include "game/boot_checks.hpp"
#include "game/main.hpp"
#include "lsw/port.hpp"
#include "nu2/ngc_mtl.hpp"
#include "platform/gcm_disc.hpp"
#include "platform/pad_input.hpp"
#include "platform/pc_frame.hpp"
#include "nu2/nusound.hpp"
#include "platform/png.hpp"
#include "platform/playlog.hpp"
#include "platform/launcher.hpp"
#include "platform/overlay.hpp"
#include "platform/pc_gfx.hpp"
#include "game/level.hpp"
#include "game/minicut.hpp"
#include "platform/scene_view.hpp"

#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_process.h>
#include <aurora/aurora.h>
#include <chrono>
#include <aurora/event.h>
#include <aurora/main.h>
#include <dolphin/gx.h>
#include <SDL3/SDL_messagebox.h>
#include <SDL3/SDL_video.h>

#include <cstdio>
#include <filesystem>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#ifndef LSW_DEFAULT_ISO
#define LSW_DEFAULT_ISO ""
#endif

namespace aurora::gx::fifo {
void clear_buffer();  // (aurora lib/gx/fifo.cpp)
}

namespace lsw {

static GcmDisc* g_disc = nullptr;
GcmDisc& Disc() { return *g_disc; }
void SetDisc(GcmDisc* disc) { g_disc = disc; }

namespace {

bool g_headless = false;
bool g_inFrame = false;
long g_frames = 0;
long g_frameLimit = -1;

// LSW_WINDOW_PNG: request a readback 10 frames before the end, write it when it arrives. With
// LSW_WINDOW_PNG_EVERY=<n>[:<first>] (port tooling) also one every n frames from frame <first> (default n), written
// to <path without .png>_<frame>.png.
void capture_frame() {
  const char* shot = std::getenv("LSW_WINDOW_PNG");
  if (!shot || g_frameLimit <= 0) return;
  static AuroraReadbackStream stream = 0;
  static u32 w = 0, h = 0;
  static bool requested = false, done_last = false;
  static long req_frame = 0, every = 0, next = 0;
  static bool parsed = false;
  if (!parsed) {
    parsed = true;
    if (const char* e = std::getenv("LSW_WINDOW_PNG_EVERY")) {
      every = std::atol(e);
      const char* c = std::strchr(e, ':');
      next = c ? std::atol(c + 1) : every;
    }
  }
  if (!stream) stream = AuroraReadbackCreateStream();
  if (!requested) {
    const bool last = !done_last && g_frames == g_frameLimit - 10;
    const bool periodic = every > 0 && g_frames >= next && g_frames < g_frameLimit - 10;
    if (last || periodic) {
      w = h = 0;
      requested = AuroraReadbackCaptureColor(stream, 1, &w, &h) != 0;
      if (requested) req_frame = g_frames;
      if (periodic) next += every;
    }
  }
  if (requested && w && h) {
    std::vector<std::uint8_t> px(std::size_t(w) * h * 4);
    AuroraReadbackDest d{1, px.data(), u32(px.size()), GX_FALSE};
    if (AuroraReadbackGet(stream, &d, 1) && d.found) {
      // The frame buffer alpha is the game's own (cleared to 0), not coverage: the picture is saved opaque.
      for (std::size_t i = 3; i < px.size(); i += 4) px[i] = 255;
      std::string out = shot;
      if (req_frame != g_frameLimit - 10) {
        const std::size_t dot = out.rfind(".png");
        out = (dot == std::string::npos ? out : out.substr(0, dot)) + "_" + std::to_string(req_frame) + ".png";
      } else {
        done_last = true;
      }
      WriteRgbaPng(out.c_str(), int(w), int(h), px);
      std::fprintf(stderr, "[window] frame %ld: %ux%u written to %s\n", g_frames, w, h, out.c_str());
      requested = false;
    }
  }
}

// F9 (the play log's marker): a readback of the next frame, written to the marker's path.
std::string g_mark_png;
void capture_mark() {
  static AuroraReadbackStream stream = 0;
  static u32 w = 0, h = 0;
  static bool requested = false;
  static std::string path;
  if (!requested && g_mark_png.empty()) return;
  if (!stream) stream = AuroraReadbackCreateStream();
  if (!requested) {
    w = h = 0;
    requested = AuroraReadbackCaptureColor(stream, 1, &w, &h) != 0;
    // (aurora has no readback with MSAA on: say so rather than leave a missing file.)
    if (!requested)
      std::fprintf(stderr, "[play] no screenshot for %s: screen capture needs Anti-aliasing Off (F1 menu; takes effect after a restart)\n", g_mark_png.c_str());
    path = g_mark_png;
    g_mark_png.clear();
    return;
  }
  if (!w || !h) return;
  std::vector<std::uint8_t> px(std::size_t(w) * h * 4);
  AuroraReadbackDest d{1, px.data(), u32(px.size()), GX_FALSE};
  if (AuroraReadbackGet(stream, &d, 1) && d.found) {
    for (std::size_t i = 3; i < px.size(); i += 4) px[i] = 255;
    WriteRgbaPng(path.c_str(), int(w), int(h), px);
    requested = false;
  }
}

bool key_event(const AuroraEvent* e) {  // (the play log's F9)
  if (e->type == AURORA_SDL_EVENT && e->sdl.type == SDL_EVENT_KEY_DOWN && !e->sdl.key.repeat &&
      e->sdl.key.scancode == SDL_SCANCODE_F9) {
    const std::string png = PlayLogMark();
    if (!png.empty()) g_mark_png = png;
    return true;
  }
  return false;
}

// PC: the overlay's Quit to launcher, once the run has ended: lsw.exe again with --launcher (and the same --iso).
void relaunch_launcher() {
  const char* base = SDL_GetBasePath();  // (the folder of StudWars.exe, ending in a separator)
  const std::string exe = std::string(base ? base : "") + "StudWars.exe";
  const char* args[] = {exe.c_str(), "--launcher", nullptr};
  if (SDL_Process* p = SDL_CreateProcess(args, false)) SDL_DestroyProcess(p);  // (it runs on)
  else std::fprintf(stderr, "[lsw] could not start the launcher again: %s\n", SDL_GetError());
}

void log_callback(AuroraLogLevel level, const char* module, const char* message, unsigned int len) {
  static const char* names[] = {"DEBUG", "INFO", "WARNING", "ERROR", "FATAL"};
  std::fprintf(level >= LOG_ERROR ? stderr : stdout, "[%s %s] %.*s\n", names[level], module, (int)len, message);
  if (level == LOG_FATAL) {
    std::fflush(nullptr);
    std::abort();
  }
}

void fatal(const std::string& message) {
  std::fprintf(stderr, "[lsw] %s\n", message.c_str());
  if (!g_headless) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Stud Wars", message.c_str(), nullptr);
}

}  // namespace

bool PcHeadless() { return g_headless; }

long PcFrameCount() { return g_frames; }

bool PcFrameBoundary() {
  ++g_frames;
  NuMtlFrameReset();  // (800356FC)
  // 80033A88 in 80025A70 (DAT_8040A3F0: the retraces the frame took; one at 60 frames a second; PC: above 60 a frame
  // may stand for none, pc_gfx.hpp).
  if (PcRetraces() > 0) NuMtlRippleTick(PcRetraces());
  // Headless: no aurora frame is ever begun, so nothing consumes the GX commands the game still writes; dropped
  // here each frame (else the buffer overflows after ~10,000 frames: "fifo::write_data: buffer size overflow").
  if (g_headless) return PlayLogTick(), aurora::gx::fifo::clear_buffer(), PcGfxFrame(), true;
  PlayLogTick();
  // Test hook (port tooling): LSW_PLAYLOG_MARK_AT=<frame> presses F9 at that frame.
  if (static const char* m = std::getenv("LSW_PLAYLOG_MARK_AT"); m && g_frames == std::atol(m)) g_mark_png = PlayLogMark();
  if (g_inFrame) {
    capture_frame();
    capture_mark();
    aurora_end_frame();
  }
  g_inFrame = false;
  PcGfxFrame();  // (PC: the limiter and the next frame's step, pc_gfx.hpp)
  for (const AuroraEvent* e = aurora_update(); e && e->type != AURORA_NONE; ++e) {
    if (e->type == AURORA_EXIT) return false;
    if (!PcOverlayEvent(e)) key_event(e);
  }
  while (!aurora_begin_frame()) {  // (minimised: no frame to draw; keep reading events)
    for (const AuroraEvent* e = aurora_update(); e && e->type != AURORA_NONE; ++e) {
      if (e->type == AURORA_EXIT) return false;
      if (!PcOverlayEvent(e)) key_event(e);
    }
  }
  g_inFrame = true;
  // PC: the F1 overlay (overlay.hpp), drawn by aurora over the game's frame; Quit to launcher ends the run here.
  PcOverlayTestTick(g_frames);
  PcOverlayDraw();
  if (PcOverlayQuitToLauncher()) return false;
  // NuInitHardware's GXSetCopyClear({0, 0, 0, 0}, 0xFFFFFF): black, far z. (The original's display copy 80036858
  // clears the frame buffer only when DAT_80407F6C asks (GXCopyDisp(.., 1)), else a frame that draws nothing shows the
  // last one; aurora starts every frame cleared to this colour.)
  GXSetCopyClear(GXColor{0, 0, 0, 0}, GX_MAX_Z24);
  return true;
}

}  // namespace lsw

int main(int argc, char* argv[]) {  // aurora/main.h renames this to aurora_main
  std::string iso = LSW_DEFAULT_ISO;
  bool isoGiven = false, forceLauncher = false, noLauncher = false;
  lsw::GameMainOptions opt;
  for (int i = 1; i < argc; ++i) {
    if (!std::strcmp(argv[i], "--iso") && i + 1 < argc) iso = argv[++i], isoGiven = true;
    else if (!std::strcmp(argv[i], "--launcher")) forceLauncher = true;
    else if (!std::strcmp(argv[i], "--no-launcher")) noLauncher = true;
    else if (!std::strcmp(argv[i], "--headless")) lsw::g_headless = true;
    else if (!std::strcmp(argv[i], "--frames") && i + 1 < argc) opt.frames = std::atol(argv[++i]);
    else if (!std::strcmp(argv[i], "--scene") && i + 1 < argc) opt.scene = argv[++i];
    else if (!std::strcmp(argv[i], "--level") && i + 1 < argc) opt.level = argv[++i];
  }
  if (lsw::g_headless && opt.frames < 0) opt.frames = 60;
  lsw::g_frameLimit = opt.frames;
  lsw::PlayLogStart(lsw::g_headless);

  // The launcher's settings (lsw.ini): its disc image unless --iso gave one.
  lsw::LauncherSettings ls = lsw::LauncherLoad();
  if (!isoGiven && !ls.iso.empty()) iso = ls.iso;
  if (!iso.empty()) {  // (the default from CMake is <port>/../../<image>: shown tidied)
    std::error_code ec;
    const std::filesystem::path c = std::filesystem::weakly_canonical(std::filesystem::path(iso), ec);
    if (!ec) iso = c.string();
  }
  const bool surveys = std::getenv("LSW_SCENE_SURVEY") || std::getenv("LSW_LEVEL_SURVEY");
  const bool byHand = !lsw::g_headless && !surveys && opt.frames < 0 && !opt.level && !opt.scene &&
                      !std::getenv("LSW_ROUTE") && !noLauncher;
  std::string discWhat;
  const bool launcher = !lsw::g_headless && !surveys &&
                        (forceLauncher || (byHand && (ls.showAtStart || !lsw::LauncherCheckDisc(iso, discWhat))));

  SDL_Window* window = nullptr;
  if (!lsw::g_headless && !surveys) {
    AuroraConfig config{};
    config.appName = "LSW";  // (kept when the port became Stud Wars: %APPDATA%\LSW holds the memory card)
    config.logCallback = &lsw::log_callback;
    config.imGuiInitCallback = &lsw::LauncherImGuiInit;
    lsw::PcGfxConfigure(config, ls);  // (PC: MSAA, anisotropy, vsync, the window's size)
    const AuroraInfo info = aurora_initialize(argc, argv, &config);
    if (!info.window) {
      lsw::fatal("Could not open the window.");
      return 1;
    }
    SDL_SetWindowTitle(info.window, "Stud Wars");
    window = info.window;
    lsw::PcGfxFitWindow();  // (PC: on the screen, centred)
    // GXInit sets up GX's register shadows and the FIFO, as the console's start-up does (not through 8015A9C8: its
    // table is empty).
    alignas(32) static unsigned char s_fifo[0x10000];
    GXInit(s_fifo, sizeof s_fifo);
    // The SDK's GXInit also sets every texture coordinate generator to its default (TEXCOORDi = TEXi through a 2x4
    // identity); aurora's leaves them unset, which a material with more generators than its texgen kind sets (the
    // second one left as it was) then hits ("unhandled tcg src 21").
    for (int i = 0; i < 8; ++i)
      GXSetTexCoordGen(GXTexCoordID(GX_TEXCOORD0 + i), GX_TG_MTX2x4, GXTexGenSrc(GX_TG_TEX0 + i), GX_IDENTITY);
    GXSetViewport(0, 0, 640, 480, 0, 1);
    GXSetScissor(0, 0, 640, 480);
    lsw::PcPadInit();
  }
  if (launcher) {
    ls.iso = iso;
    if (!lsw::RunLauncher(ls, window)) {
      aurora_shutdown();
      lsw::PlayLogStop();
      return 0;
    }
    iso = ls.iso;
  }

  // The cutscene skip (a PC addition): lsw.ini's skipcuts=, or LSW_SKIP_CUTS=0 / 1 for a run. Off in headless runs
  // unless LSW_SKIP_CUTS=1 (the sweeps' random player presses A: their cuts play as on the console).
  if (lsw::g_headless) ls.skipCuts = false;
  if (const char* v = std::getenv("LSW_SKIP_CUTS")) ls.skipCuts = std::atoi(v) != 0;
  lsw::MinicutSkipEnable(ls.skipCuts);
  lsw::PcGfxApply(ls);  // (PC: the graphics settings, pc_gfx.hpp)

  std::string error;
  std::unique_ptr<lsw::GcmDisc> disc = lsw::GcmDisc::open(iso, error);
  if (!disc) {
    lsw::fatal(iso.empty() ? "No disc image given (--iso <file>, or choose one in the launcher: StudWars.exe --launcher)." : error);
    if (window) aurora_shutdown();
    return 1;
  }
  lsw::SetDisc(disc.get());
  std::fprintf(stderr, "[lsw] disc %s \"%s\" (%s)\n", disc->game_id().c_str(), disc->title().c_str(), iso.c_str());
  if (!lsw::RunBootChecks()) std::fprintf(stderr, "[lsw] boot checks failed (continuing)\n");
  if (std::getenv("LSW_SCENE_SURVEY")) return lsw::SceneSurvey();
  if (std::getenv("LSW_LEVEL_SURVEY")) return lsw::LevelSurvey();

  const int rc = lsw::GameMain(opt);
  lsw::NuSoundStreamShutdown();
  if (!lsw::g_headless) {
    if (lsw::g_inFrame) aurora_end_frame();
    aurora_shutdown();
  }
  std::fprintf(stderr, "[lsw] exit after %ld frames: %u unported functions reached\n", lsw::g_frames,
               lsw::stub_unique_count());
  lsw::PlayLogStop();
  if (lsw::PcOverlayQuitToLauncher()) lsw::relaunch_launcher();  // (PC: the overlay's Quit to launcher)
  return rc;
}
