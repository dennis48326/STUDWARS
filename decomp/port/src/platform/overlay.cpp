// PC addition (not in the original): the F1 overlay. See overlay.hpp.
#include "platform/overlay.hpp"

#include "game/minicut.hpp"
#include "platform/launcher.hpp"
#include "platform/pc_frame.hpp"
#include "platform/pc_gfx.hpp"

#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_video.h>
#include <aurora/aurora.h>
#include <dolphin/gx.h>
#include <imgui.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace lsw {
namespace {

bool g_open = false;
bool g_block = false;  // the pads held until every button is up
bool g_quit = false;
bool g_confirm_quit = false;
LauncherSettings g_edit;
bool g_have_edit = false;

const ImVec4 kYellow(1.0f, 0.82f, 0.18f, 1.0f);
const ImVec4 kDim(0.70f, 0.72f, 0.78f, 1.0f);

void set_open(bool open) {
  if (open == g_open) return;
  g_open = open;
  g_confirm_quit = false;
  g_block = true;
  if (open) g_edit = PcGfxSettings(), g_have_edit = true;
}

void changed() {
  PcGfxApply(g_edit);
  MinicutSkipEnable(g_edit.skipCuts);
  LauncherSave(g_edit);
}

template <typename T>
bool combo(const char* label, T& value, const std::vector<std::pair<T, std::string>>& items) {
  std::string cur = "?";
  for (const auto& [v, name] : items)
    if (v == value) cur = name;
  bool hit = false;
  ImGui::SetNextItemWidth(330.0f);
  if (ImGui::BeginCombo(label, cur.c_str())) {
    for (const auto& [v, name] : items)
      if (ImGui::Selectable(name.c_str(), v == value)) value = v, hit = true;
    ImGui::EndCombo();
  }
  return hit;
}

void row(const char* name) {
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(name);
  ImGui::SameLine(210.0f);
}

std::vector<std::pair<std::string, std::string>> display_modes() {
  std::vector<std::pair<std::string, std::string>> out{{"", "The desktop's"}};
  SDL_Window* w = aurora_get_window();
  if (!w) return out;
  int n = 0;
  SDL_DisplayMode** modes = SDL_GetFullscreenDisplayModes(SDL_GetDisplayForWindow(w), &n);
  for (int i = 0; modes && i < n; ++i) {
    char key[48], name[64];
    std::snprintf(key, sizeof key, "%dx%d@%.0f", modes[i]->w, modes[i]->h, double(modes[i]->refresh_rate));
    std::snprintf(name, sizeof name, "%d x %d, %.0f Hz", modes[i]->w, modes[i]->h, double(modes[i]->refresh_rate));
    bool dup = false;
    for (const auto& [k, v] : out) dup |= k == key;
    if (!dup) out.emplace_back(key, name);
  }
  SDL_free(modes);
  return out;
}

void draw_settings() {
  LauncherSettings& s = g_edit;
  ImGui::TextColored(kYellow, "DISPLAY");
  ImGui::Separator();
  row("Display mode");
  if (combo<int>("##display", s.display, {{0, "Window"}, {1, "Borderless full screen"}, {2, "Exclusive full screen"}}))
    changed();
  if (s.display == 0) {
    row("Window size");
    int cur = s.winW * 100000 + s.winH;
    std::vector<std::pair<int, std::string>> sizes;
    const int presets[][2] = {{960, 720}, {1280, 960}, {1440, 1080}, {1280, 720}, {1600, 900}, {1920, 1080}, {2560, 1440}};
    if (s.winW <= 0) sizes.emplace_back(cur, "As it is");
    for (const auto& p : presets) sizes.emplace_back(p[0] * 100000 + p[1], std::to_string(p[0]) + " x " + std::to_string(p[1]));
    bool known = s.winW <= 0;
    for (const auto& [v, n] : sizes) known |= v == cur;
    if (!known) sizes.emplace_back(cur, std::to_string(s.winW) + " x " + std::to_string(s.winH));
    if (combo<int>("##winsize", cur, sizes)) {
      s.winW = cur / 100000, s.winH = cur % 100000;
      changed();
    }
  } else if (s.display == 2) {
    row("Resolution");
    if (combo<std::string>("##mode", s.mode, display_modes())) changed();
  }
  row("Aspect ratio");
  if (combo<int>("##aspect", s.aspect, {{0, "4:3 (original)"}, {1, "Widescreen (fill the screen)"}})) changed();
  row("Render resolution");
  {
    std::vector<std::pair<int, std::string>> res{{0, "Native (the screen's pixels)"}, {1, "1x  640 x 480 (original)"}};
    for (int k = 2; k <= 6; ++k) res.emplace_back(k, std::to_string(k) + "x  " + std::to_string(640 * k) + " x " + std::to_string(480 * k));
    if (combo<int>("##res", s.res, res)) changed();
  }
  row("Anti-aliasing");
  if (combo<int>("##msaa", s.msaa, {{1, "Off"}, {2, "2x MSAA"}, {4, "4x MSAA"}, {8, "8x MSAA"}})) changed();
  if (s.msaa != PcGfxStartMsaa()) {
    ImGui::SameLine();
    ImGui::TextColored(kYellow, "(at the next start)");
  }
  row("Anisotropic filtering");
  if (combo<int>("##aniso", s.aniso, {{1, "Off"}, {2, "2x"}, {4, "4x"}, {8, "8x"}, {16, "16x"}})) changed();
  row("Graphics API");
  if (combo<int>("##api", s.api, {{0, "Automatic (D3D12)"}, {1, "Direct3D 12"}, {2, "Vulkan"}, {3, "Direct3D 11"}})) changed();
  if (s.api != PcGfxStartApi()) {
    ImGui::SameLine();
    ImGui::TextColored(kYellow, "(at the next start)");
  }
  row("Vsync");
  if (ImGui::Checkbox("##vsync", &s.vsync)) changed();
  if (!s.vsync && !PcGfxVulkan()) {
    ImGui::SameLine();
    ImGui::TextColored(kYellow, "Vsync off needs Vulkan (Direct3D waits for the display)");
  }
  row("Frame rate");
  if (combo<int>("##fps", s.fps, {{60, "60 (original)"}, {75, "75"}, {90, "90"}, {120, "120"}, {144, "144"},
                                  {165, "165"}, {240, "240"}, {0, "Unlimited"}}))
    changed();
  if (s.fps != 60) {
    ImGui::TextColored(kDim, "Above 60 is not in the original: the game's step follows the frame.");
    ImGui::TextColored(kDim, "Tell me about anything that runs too fast or too slow.");
  }
  ImGui::Spacing();
  ImGui::TextColored(kYellow, "GAME");
  ImGui::Separator();
  row("Skip cutscenes with A");
  if (ImGui::Checkbox("##skipcuts", &s.skipCuts)) changed();
  ImGui::SameLine();
  ImGui::TextColored(kDim, "(not in the original)");
  ImGui::Spacing();
  u32 rw = 0, rh = 0;
  AuroraGetRenderSize(&rw, &rh);
  ImGui::TextColored(kDim, "%.0f frames a second, rendering at %u x %u", double(PcMeasuredFps()), rw, rh);
}

}  // namespace

bool PcOverlayEvent(const AuroraEvent* e) {
  if (e->type != AURORA_SDL_EVENT || e->sdl.type != SDL_EVENT_KEY_DOWN || e->sdl.key.repeat) return false;
  if (e->sdl.key.scancode == SDL_SCANCODE_F1) return set_open(!g_open), true;
  if (g_open && e->sdl.key.scancode == SDL_SCANCODE_ESCAPE && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup))
    return set_open(false), true;
  return false;
}

bool PcOverlayOpen() { return g_open; }
bool PcOverlayBlocksPads() { return g_open || g_block; }
void PcOverlayPadsReleased() {
  if (!g_open) g_block = false;
}
bool PcOverlayQuitToLauncher() { return g_quit; }

void PcOverlayTestTick(long frame) {
  static const char* v = std::getenv("LSW_OVERLAY_TEST");
  if (!v || frame != std::atol(v)) return;
  set_open(true);
  if (std::strstr(v, ":quit")) g_quit = true;
  std::fprintf(stderr, "[overlay] LSW_OVERLAY_TEST: open at frame %ld%s\n", frame, g_quit ? ", Quit to launcher" : "");
}

void PcOverlayDraw() {
  if (!g_open || !ImGui::GetCurrentContext()) return;
  if (!g_have_edit) g_edit = PcGfxSettings(), g_have_edit = true;
  const ImGuiIO& io = ImGui::GetIO();
  ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), io.DisplaySize, IM_COL32(0, 0, 0, 150));
  ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::Begin("Stud Wars: options (F1)", nullptr,
               ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove |
                   ImGuiWindowFlags_NoSavedSettings);
  draw_settings();
  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();
  if (ImGui::Button("Resume", ImVec2(160, 0))) set_open(false);
  ImGui::SameLine();
  if (ImGui::Button("Quit to launcher", ImVec2(200, 0))) g_confirm_quit = true;
  if (g_confirm_quit) {
    ImGui::Spacing();
    ImGui::TextColored(kYellow, "Quit to the launcher? Progress since the last save is lost.");
    if (ImGui::Button("Quit", ImVec2(160, 0))) g_quit = true;
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(160, 0))) g_confirm_quit = false;
  }
  ImGui::End();
}

}  // namespace lsw
