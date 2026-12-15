// TOT port entry point (PC): opens the disc image, the window (aurora: GX / VI / PAD), and runs main 80004218.
//   tot.exe [--iso <image>] [--headless] [--frames N] [--level <index or name>]
// Kept apart from Stud Wars' pc_main (decomp/port): the launcher is shared later, the game code is not.
#include "game/main.hpp"
#include "game/tables.hpp"
#include "platform/gcm_disc.hpp"
#include "tot/port.hpp"

#include <aurora/aurora.h>
#include "platform/png.hpp"
#include <aurora/event.h>
#include <aurora/main.h>
#include <dolphin/gx.h>
#include <SDL3/SDL_messagebox.h>
#include <SDL3/SDL_video.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#ifndef TOT_DEFAULT_ISO
#define TOT_DEFAULT_ISO ""
#endif

namespace aurora::gx::fifo {
void clear_buffer();  // (aurora lib/gx/fifo.cpp)
}

namespace tot {

static GcmDisc* g_disc = nullptr;
GcmDisc& Disc() { return *g_disc; }
void SetDisc(GcmDisc* disc) { g_disc = disc; }

namespace {

bool g_headless = false;
bool g_inFrame = false;
long g_frames = 0;

void log_callback(AuroraLogLevel level, const char* module, const char* message, unsigned int len) {
  static const char* names[] = {"DEBUG", "INFO", "WARNING", "ERROR", "FATAL"};
  std::fprintf(level >= LOG_ERROR ? stderr : stdout, "[%s %s] %.*s\n", names[level], module, (int)len, message);
  if (level == LOG_FATAL) {
    std::fflush(nullptr);
    std::abort();
  }
}

void fatal(const std::string& message) {
  std::fprintf(stderr, "[tot] %s\n", message.c_str());
  if (!g_headless) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "LEGO Star Wars II port", message.c_str(), nullptr);
}

}  // namespace

bool PcHeadless() { return g_headless; }
long PcFrameCount() { return g_frames; }

// TOT_WINDOW_PNG=<path> (PC tooling): a readback of frame TOT_WINDOW_PNG_AT (default 60), written when it arrives.
void capture_frame() {
  static const char* shot = std::getenv("TOT_WINDOW_PNG");
  if (!shot) return;
  static const long at = std::getenv("TOT_WINDOW_PNG_AT") ? std::atol(std::getenv("TOT_WINDOW_PNG_AT")) : 60;
  static AuroraReadbackStream stream = 0;
  static u32 w = 0, h = 0;
  static bool requested = false, done = false;
  if (done) return;
  if (!stream) stream = AuroraReadbackCreateStream();
  if (!requested && g_frames >= at) requested = AuroraReadbackCaptureColor(stream, 1, &w, &h) != 0;
  if (requested && w && h) {
    std::vector<std::uint8_t> px(std::size_t(w) * h * 4);
    AuroraReadbackDest d{1, px.data(), u32(px.size()), GX_FALSE};
    if (AuroraReadbackGet(stream, &d, 1) && d.found) {
      for (std::size_t i = 3; i < px.size(); i += 4) px[i] = 255;  // (the frame buffer alpha is the game's own)
      WriteRgbaPng(shot, int(w), int(h), px);
      std::fprintf(stderr, "[window] frame %ld: %ux%u written to %s\n", g_frames, w, h, shot);
      done = true;
    }
  }
}

bool PcFrameBoundary() {
  ++g_frames;
  if (!g_headless && g_inFrame) capture_frame();
  if (g_headless) return aurora::gx::fifo::clear_buffer(), true;
  if (g_inFrame) aurora_end_frame();
  g_inFrame = false;
  for (const AuroraEvent* e = aurora_update(); e && e->type != AURORA_NONE; ++e)
    if (e->type == AURORA_EXIT) return false;
  while (!aurora_begin_frame()) {  // (minimised: no frame to draw; keep reading events)
    for (const AuroraEvent* e = aurora_update(); e && e->type != AURORA_NONE; ++e)
      if (e->type == AURORA_EXIT) return false;
  }
  g_inFrame = true;
  GXSetCopyClear(GXColor{0, 0, 0, 0}, GX_MAX_Z24);
  return true;
}

}  // namespace tot

int main(int argc, char* argv[]) {  // aurora/main.h renames this to aurora_main
  std::string iso = TOT_DEFAULT_ISO;
  const char* level = nullptr;
  tot::GameMainOptions opt;
  for (int i = 1; i < argc; ++i) {
    if (!std::strcmp(argv[i], "--iso") && i + 1 < argc) iso = argv[++i];
    else if (!std::strcmp(argv[i], "--headless")) tot::g_headless = true;
    else if (!std::strcmp(argv[i], "--frames") && i + 1 < argc) opt.frames = std::atol(argv[++i]);
    else if (!std::strcmp(argv[i], "--level") && i + 1 < argc) level = argv[++i];
  }
  if (tot::g_headless && opt.frames < 0) opt.frames = 60;
  if (!iso.empty()) {
    std::error_code ec;
    const std::filesystem::path c = std::filesystem::weakly_canonical(std::filesystem::path(iso), ec);
    if (!ec) iso = c.string();
  }

  if (!tot::g_headless) {
    AuroraConfig config{};
    config.appName = "TOT";
    config.logCallback = &tot::log_callback;
    const AuroraInfo info = aurora_initialize(argc, argv, &config);
    if (!info.window) {
      tot::fatal("Could not open the window.");
      return 1;
    }
    SDL_SetWindowTitle(info.window, "LEGO Star Wars II: The Original Trilogy (port)");
    alignas(32) static unsigned char s_fifo[0x10000];
    GXInit(s_fifo, sizeof s_fifo);
    for (int i = 0; i < 8; ++i)
      GXSetTexCoordGen(GXTexCoordID(GX_TEXCOORD0 + i), GX_TG_MTX2x4, GXTexGenSrc(GX_TG_TEX0 + i), GX_IDENTITY);
    GXSetViewport(0, 0, 640, 480, 0, 1);
    GXSetScissor(0, 0, 640, 480);
  }

  std::string error;
  std::unique_ptr<tot::GcmDisc> disc = tot::GcmDisc::open(iso, error);
  if (!disc) {
    tot::fatal(iso.empty() ? "No disc image given (--iso <file>)." : error);
    if (!tot::g_headless) aurora_shutdown();
    return 1;
  }
  tot::SetDisc(disc.get());
  std::fprintf(stderr, "[tot] disc %s \"%s\" (%s)\n", disc->game_id().c_str(), disc->title().c_str(), iso.c_str());
  if (disc->game_id() != "GL7E64")
    std::fprintf(stderr, "[tot] warning: this is not LEGO Star Wars II (GL7E64); for GL5E4F use StudWars.exe\n");
  if (level) {
    char* end = nullptr;
    const long n = std::strtol(level, &end, 0);
    opt.level = (end && !*end) ? int(n) : tot::LevelByName(level);
    if (opt.level < 0 || opt.level >= tot::kLevelCount) {
      tot::fatal(std::string("Unknown level: ") + level);
      return 1;
    }
  }

  const int rc = tot::GameMain(opt);
  if (!tot::g_headless) {
    if (tot::g_inFrame) aurora_end_frame();
    aurora_shutdown();
  }
  std::fprintf(stderr, "[tot] exit after %ld frames: %u unported functions reached\n", tot::g_frames,
               tot::stub_unique_count());
  return rc;
}
