// PC additions (not in the original): see pc_gfx.hpp.
#include "platform/pc_gfx.hpp"

#include "game/level.hpp"
#include "platform/launcher.hpp"
#include "platform/pc_frame.hpp"

#include <SDL3/SDL_timer.h>
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_video.h>
#include <dolphin/gx.h>
#include <dolphin/mtx.h>
#include <dolphin/vi.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

extern "C" void aurora_enable_vsync(bool enabled);  // (aurora lib/webgpu/gpu.cpp)

namespace aurora::webgpu {
// The layout of aurora's lib/webgpu/gpu.hpp GraphicsConfig (its depth format is a 32-bit enum): only the sampler
// strength is written, read by every sampler made after it (lib/gfx/texture.cpp wgpu_aniso).
struct GraphicsConfig {
  std::uint32_t depthFormat;
  std::uint32_t msaaSamples;
  std::uint16_t textureAnisotropy;
  bool normalBuffer;
};
extern GraphicsConfig g_graphicsConfig;
}  // namespace aurora::webgpu

namespace lsw {
namespace {

LauncherSettings g_s;
int g_start_msaa = 1;
int g_start_api = 0;
float g_aspect_scale = 1.0f;
int g_policy = -1;  // the viewport policy set (AURORA_VIEWPORT_FIT / STRETCH)
int g_retraces = 1;
double g_retrace_acc = 0.0;
float g_fps = 60.0f;

using Clock = std::chrono::steady_clock;
Clock::time_point g_last{}, g_next{}, g_fps_start{};
long g_fps_frames = 0;

int clamp_pow2(int v, int lo, int hi) {
  int r = lo;
  while (r * 2 <= v && r * 2 <= hi) r *= 2;
  return r;
}

void fit_window(SDL_Window* w) {
  if (!w || (SDL_GetWindowFlags(w) & SDL_WINDOW_FULLSCREEN)) return;
  const SDL_DisplayID d = SDL_GetDisplayForWindow(w);
  SDL_Rect ub{};
  if (!d || !SDL_GetDisplayUsableBounds(d, &ub)) return;
  int top = 0, left = 0, bottom = 0, right = 0;
  if (!SDL_GetWindowBordersSize(w, &top, &left, &bottom, &right)) top = left = bottom = right = 0;
  if (top == 0) top = 32;  // (the frame may not be known yet: room for a title bar)
  int ww = 0, wh = 0;
  SDL_GetWindowSize(w, &ww, &wh);
  if (ww <= 0 || wh <= 0) return;
  const int maxw = ub.w - left - right, maxh = ub.h - top - bottom;
  if (maxw <= 0 || maxh <= 0) return;
  if (ww > maxw || wh > maxh) {
    const double k = std::min(double(maxw) / ww, double(maxh) / wh);
    ww = std::max(1, int(ww * k)), wh = std::max(1, int(wh * k));
    SDL_SetWindowSize(w, ww, wh);
  }
  SDL_SetWindowPosition(w, ub.x + left + (maxw - ww) / 2, ub.y + top + (maxh - wh) / 2);
}

void apply_display(const LauncherSettings& s) {
  SDL_Window* w = aurora_get_window();
  if (!w) return;
  if (s.display == 0) {
    SDL_SetWindowFullscreen(w, false);
    if (s.winW > 0 && s.winH > 0) {
      SDL_SetWindowSize(w, s.winW, s.winH);
    }
    fit_window(w);
    return;
  }
  const SDL_DisplayMode* pick = nullptr;
  int n = 0;
  SDL_DisplayMode** modes = nullptr;
  if (s.display == 2 && !s.mode.empty()) {
    int mw = 0, mh = 0;
    float hz = 0.0f;
    if (std::sscanf(s.mode.c_str(), "%dx%d@%f", &mw, &mh, &hz) >= 2) {
      modes = SDL_GetFullscreenDisplayModes(SDL_GetDisplayForWindow(w), &n);
      for (int i = 0; modes && i < n; ++i)
        if (modes[i]->w == mw && modes[i]->h == mh && (hz <= 0.0f || std::fabs(modes[i]->refresh_rate - hz) < 0.5f)) {
          pick = modes[i];
          break;
        }
    }
  }
  if (s.display == 2 && !pick) {  // (no mode chosen: the desktop's)
    pick = SDL_GetDesktopDisplayMode(SDL_GetDisplayForWindow(w));
  }
  SDL_SetWindowFullscreenMode(w, s.display == 2 ? pick : nullptr);  // (null: borderless at the desktop's size)
  SDL_SetWindowFullscreen(w, true);
  SDL_free(modes);
  SDL_RaiseWindow(w);  // (asks for the focus: a full-screen window started without it stayed behind)
}

void update_aspect() {
  float scale = 1.0f;
  int policy = AURORA_VIEWPORT_FIT;
  if (g_s.aspect == 1) {
    const AuroraWindowSize sz = aurora_get_window_size();
    if (sz.native_fb_width && sz.native_fb_height) {
      const float r = float(sz.native_fb_width) / float(sz.native_fb_height);
      if (r > 4.0f / 3.0f + 0.001f) scale = (4.0f / 3.0f) / r, policy = AURORA_VIEWPORT_STRETCH;
    }
  }
  if (policy != g_policy) AuroraSetViewportPolicy(AuroraViewportPolicy(policy)), g_policy = policy;
  g_aspect_scale = scale;
}

}  // namespace

void PcGfxConfigure(AuroraConfig& c, const LauncherSettings& s) {
  g_s = s;
  // SDL's default ("auto") minimizes an exclusive full-screen window (display=2) whenever it loses the focus; started
  // without the focus, or after a click elsewhere, it went to the taskbar and minimized again each time it was
  // restored. Full-screen windows stay up instead (they simply go behind the window that took the focus).
  SDL_SetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, "0");
  g_start_msaa = clamp_pow2(s.msaa, 1, 8);
  // (port tooling) aurora has no readback with MSAA: LSW_WINDOW_PNG runs start without it.
  if (std::getenv("LSW_WINDOW_PNG")) g_start_msaa = 1;
  c.msaa = std::uint32_t(g_start_msaa);
  c.maxTextureAnisotropy = std::uint16_t(clamp_pow2(s.aniso, 1, 16));
  c.vsync = s.vsync;
  g_start_api = s.api;
  c.desiredBackend = s.api == 1 ? BACKEND_D3D12 : s.api == 2 ? BACKEND_VULKAN : s.api == 3 ? BACKEND_D3D11 : BACKEND_AUTO;
  if (const char* b = std::getenv("LSW_BACKEND")) {  // (tests: d3d12, d3d11, vulkan)
    const std::string v = b;
    c.desiredBackend = v == "vulkan" ? BACKEND_VULKAN : v == "d3d11" ? BACKEND_D3D11 : v == "d3d12" ? BACKEND_D3D12 : BACKEND_AUTO;
  }
  if (s.winW > 0 && s.winH > 0) c.windowWidth = std::uint32_t(s.winW), c.windowHeight = std::uint32_t(s.winH);
  c.windowPosX = c.windowPosY = SDL_WINDOWPOS_CENTERED;  // (aurora's zeroed config put it at the top left)
}

void PcGfxFitWindow() { fit_window(aurora_get_window()); }

int PcGfxStartMsaa() { return g_start_msaa; }
int PcGfxStartApi() { return g_start_api; }
bool PcGfxVulkan() { return aurora_get_backend() == BACKEND_VULKAN || g_start_api == 2; }
const LauncherSettings& PcGfxSettings() { return g_s; }

void PcGfxApply(const LauncherSettings& s) {
  const LauncherSettings old = g_s;
  const bool first = g_policy == -1;
  g_s = s;
  if (PcHeadless()) return;
  VISetFrameBufferScale(s.res <= 0 ? 0.0f : float(s.res));
  aurora::webgpu::g_graphicsConfig.textureAnisotropy = std::uint16_t(clamp_pow2(s.aniso, 1, 16));
  if (first || old.vsync != s.vsync) aurora_enable_vsync(s.vsync);
  if (first || old.display != s.display || old.mode != s.mode || (s.display == 0 && (old.winW != s.winW || old.winH != s.winH)))
    apply_display(s);
  update_aspect();
  g_next = Clock::now();
}

void PcGfxFrame() {
  static const int test_fps = [] {
    const char* v = std::getenv("LSW_FPS");
    return v ? std::atoi(v) : 0;
  }();
  if (PcHeadless()) {  // (tests: a fixed step; retraces by it)
    if (test_fps > 0 && test_fps != 60) {
      g_frame_dt = 1.0f / float(test_fps);
      g_retrace_acc += double(g_frame_dt) * 60.0;
      g_retraces = int(g_retrace_acc + 1e-6);
      g_retrace_acc -= g_retraces;
    }
    return;
  }
  update_aspect();
  const int fps = g_s.fps;
  // (Unlimited: at most 1000 a second, the step's floor below.)
  const double target = fps == 60 ? 1.0 / 60.0 : fps > 0 ? 1.0 / double(fps) : 1.0 / 1000.0;
  Clock::time_point now = Clock::now();
  if (target > 0.0) {  // the limiter (with vsync it is the present that waits, mostly)
    const auto step = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(target));
    g_next += step;
    if (g_next < now - step * 2) g_next = now;  // (fell behind: no catching up)
    if (now < g_next) {
      SDL_DelayPrecise(std::uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(g_next - now).count()));
      now = Clock::now();
    }
  }
  const double measured = g_last == Clock::time_point{} ? 1.0 / 60.0 : std::chrono::duration<double>(now - g_last).count();
  g_last = now;
  ++g_fps_frames;
  if (g_fps_start == Clock::time_point{}) g_fps_start = now;
  if (const double span = std::chrono::duration<double>(now - g_fps_start).count(); span >= 0.5) {
    g_fps = float(double(g_fps_frames) / span);
    g_fps_frames = 0, g_fps_start = now;
    static const bool trace = std::getenv("LSW_TRACE_FPS") != nullptr;  // (tests)
    if (trace) {
      u32 rw = 0, rh = 0;
      AuroraGetRenderSize(&rw, &rh);
      std::fprintf(stderr, "[gfx] frame %ld: %.1f frames a second, step %.5f, render %ux%u\n", PcFrameCount(), double(g_fps),
                   double(g_frame_dt), rw, rh);
    }
  }
  if (fps == 60) {  // the original: one 1/60 s step and one retrace a frame
    g_frame_dt = 1.0f / 60.0f;
    g_retraces = 1;
    return;
  }
  double dt = std::clamp(measured, 1.0 / 1000.0, 2.0 / 60.0);  // (the original's cap: 2 x its base step)
  if (fps > 0 && std::fabs(dt - target) < target * 0.15) dt = target;
  g_frame_dt = float(dt);
  g_retrace_acc += dt * 60.0;
  g_retraces = int(g_retrace_acc + 1e-6);
  g_retrace_acc -= g_retraces;
}

int PcRetraces() { return g_retraces; }
float PcAspectScale() { return g_aspect_scale; }
float PcMeasuredFps() { return g_fps; }

void PcOrtho43(float m[4][4], float t, float b, float l, float r, float n, float f) {
  const float mid = (l + r) * 0.5f, half = (r - l) * 0.5f / g_aspect_scale;
  MTXOrtho(m, t, b, mid - half, mid + half, n, f);
}

}  // namespace lsw
