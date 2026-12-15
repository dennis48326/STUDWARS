// PC: the launcher (see launcher.hpp).
#include "platform/launcher.hpp"

#include "lsw/port.hpp"
#include "platform/gcm_disc.hpp"
#include "platform/pc_audio.hpp"
#include "platform/png.hpp"

#include <SDL3/SDL_dialog.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_timer.h>
#include <aurora/aurora.h>
#include <aurora/event.h>
#include <dolphin/gx.h>
#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

namespace lsw {
namespace {

// ---- studwars.ini --------------------------------------------------------------------------------
std::string ini_path() {
  const char* base = SDL_GetBasePath();
  return std::string(base ? base : "") + "studwars.ini";
}
// The settings file before the port was named Stud Wars: read when studwars.ini doesn't exist yet.
std::string old_ini_path() {
  const char* base = SDL_GetBasePath();
  return std::string(base ? base : "") + "lsw.ini";
}

// ---- The disc's music: a .gcm stream (two DSP ADPCM channels) ------------------------------------
// The layout nusound.cpp reads: two 0x60-byte DSP headers (coefficients +0x1C, history +0x40 / +0x42, sample rate
// +8), then chunks of 0x10000 bytes, the left channel's 0x8000 then the right's. Decoded as AX decodes it (frames of
// 8 bytes: a predictor / scale byte, 14 nibbles), each channel's history carried across chunks; at the end it loops.
class DiscMusic {
 public:
  bool load(const GcmDisc& disc, const char* path) {
    const GcmDisc::File* f = disc.find(path);
    if (!f || f->size <= 0xC0) return false;
    data_.resize(f->size);
    if (disc.image().read_at(f->offset, data_.data(), f->size) != f->size) return false;
    for (int c = 0; c < 2; ++c) {
      const std::uint8_t* p = data_.data() + c * 0x60;
      for (int k = 0; k < 16; ++k) coef_[c][k] = std::int16_t(be16(p + 0x1C + k * 2));
      h0_[c][0] = std::int16_t(be16(p + 0x40));
      h0_[c][1] = std::int16_t(be16(p + 0x42));
    }
    rate_ = int(be32(data_.data() + 8));
    if (rate_ < 8000 || rate_ > 96000) rate_ = 32000;
    restart();
    return true;
  }
  int rate() const { return rate_; }
  // n stereo frames into out (2n floats).
  void decode(float* out, int n) {
    const std::size_t chunks = (data_.size() - 0xC0) / 0x10000;
    for (int i = 0; i < n; ++i) {
      if (sample_ >= kChunkSamples) {
        sample_ = 0;
        if (++chunk_ >= chunks) restart();
      }
      const std::uint8_t* base = data_.data() + 0xC0 + chunk_ * 0x10000;
      const int frame = sample_ / 14, k = sample_ % 14;
      float v[2];
      for (int c = 0; c < 2; ++c) {
        const std::uint8_t* fr = base + c * 0x8000 + frame * 8;
        const int ps = fr[0];
        const int scale = 1 << (ps & 0xF), idx = (ps >> 4) & 7;
        const int b = fr[1 + k / 2];
        int nib = (k & 1) ? (b & 0xF) : (b >> 4);
        if (nib >= 8) nib -= 16;
        int s = ((nib * scale) << 11) + coef_[c][idx * 2] * h_[c][0] + coef_[c][idx * 2 + 1] * h_[c][1];
        s = std::clamp((s + 1024) >> 11, -32768, 32767);
        h_[c][1] = h_[c][0];
        h_[c][0] = std::int16_t(s);
        v[c] = float(s) / 32768.0f;
      }
      out[i * 2] = v[0], out[i * 2 + 1] = v[1];
      ++sample_;
    }
  }

 private:
  static constexpr int kChunkSamples = 0x8000 / 8 * 14;
  void restart() {
    chunk_ = 0, sample_ = 0;
    for (int c = 0; c < 2; ++c) h_[c][0] = h0_[c][0], h_[c][1] = h0_[c][1];
  }
  std::vector<std::uint8_t> data_;
  std::int16_t coef_[2][16] = {}, h0_[2][2] = {}, h_[2][2] = {};
  int rate_ = 32000;
  std::size_t chunk_ = 0;
  int sample_ = 0;
};


// The player: the disc's music into the SDL device, a fade in / out, ~0.25 s queued ahead.
struct MusicPlayer {
  std::unique_ptr<DiscMusic> music;
  PcAudioStream* out = nullptr;
  float gain = 0, target = 0;
  std::string disc, track;  // the image and the track it was loaded from

  void start(const std::string& iso, const std::string& path) {
    stop();
    if (!PcAudioOpen()) return;
    std::string err;
    std::unique_ptr<GcmDisc> d = GcmDisc::open(iso, err);
    if (!d) return;
    auto m = std::make_unique<DiscMusic>();
    if (!m->load(*d, path.c_str())) {
      std::fprintf(stderr, "[launcher] %s not on the disc\n", path.c_str());
      return;
    }
    out = PcAudioStreamCreate(m->rate());
    if (!out) return;
    music = std::move(m);
    disc = iso, track = path;
    gain = 0, target = 0.7f;
    std::fprintf(stderr, "[launcher] music: %s (%d Hz)\n", path.c_str(), music->rate());
  }
  void stop() {
    PcAudioStreamDestroy(out);
    out = nullptr;
    music.reset();
    disc.clear(), track.clear();
  }
  bool playing() const { return music != nullptr; }
  void pump() {
    if (!music || !out) return;
    float buf[1024 * 2];
    while (PcAudioStreamQueued(out) < music->rate() / 4) {
      music->decode(buf, 1024);
      for (int i = 0; i < 1024; ++i) {
        gain += (target - gain) * 0.0004f;  // (a fade of about half a second either way)
        buf[i * 2] *= gain, buf[i * 2 + 1] *= gain;
      }
      PcAudioStreamPut(out, buf, 1024);
    }
  }
  // Fades out, then stops (blocking, at most ~0.6 s).
  void fade_out() {
    if (!music) return;
    target = 0;
    const auto t0 = std::chrono::steady_clock::now();
    while (gain > 0.01f && std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(700)) {
      pump();
      SDL_Delay(10);
    }
    stop();
  }
};

// ---- Look ----------------------------------------------------------------------------------------
ImVec4 Rgb(int r, int g, int b, float a = 1.0f) { return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, a); }
ImU32 U32(const ImVec4& c) { return ImGui::ColorConvertFloat4ToU32(c); }
const ImVec4 kSpace = Rgb(0x02, 0x03, 0x0a);
const ImVec4 kYellow = Rgb(0xff, 0xd8, 0x1f);
const ImVec4 kYellowDim = Rgb(0xb8, 0x96, 0x10);
const ImVec4 kText = Rgb(0xe8, 0xec, 0xf4);
const ImVec4 kTextDim = Rgb(0x8a, 0x93, 0xa8);
const ImVec4 kPanel = Rgb(0x0b, 0x10, 0x20, 0.88f);
const ImVec4 kEdge = Rgb(0x2a, 0x36, 0x58);
const ImVec4 kGood = Rgb(0x4c, 0xe0, 0x7a);
const ImVec4 kBad = Rgb(0xff, 0x5a, 0x4a);
const ImVec4 kSaberBlue = Rgb(0x6e, 0xc8, 0xff);

const float kBodySizes[] = {14, 17, 20, 24, 29, 35, 42};
const float kTitleSizes[] = {40, 52, 68, 88, 112};
ImFont* g_body[sizeof kBodySizes / sizeof kBodySizes[0]] = {};
ImFont* g_bold[sizeof kBodySizes / sizeof kBodySizes[0]] = {};
ImFont* g_title[sizeof kTitleSizes / sizeof kTitleSizes[0]] = {};

template <std::size_t N>
ImFont* pick(ImFont* (&fonts)[N], const float (&sizes)[N], float want) {
  std::size_t best = 0;
  for (std::size_t i = 0; i < N; ++i)
    if (std::fabs(sizes[i] - want) < std::fabs(sizes[best] - want)) best = i;
  return fonts[best] ? fonts[best] : ImGui::GetIO().Fonts->Fonts[0];
}

float g_s = 1.0f;  // layout scale (window height / 720)

double now_s() {
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// A starfield: fixed stars (a small LCG, the same sky every start) twinkling, drifting slowly to the left.
void draw_space(ImDrawList* dl, ImVec2 sz, double t) {
  dl->AddRectFilled(ImVec2(0, 0), sz, U32(kSpace));
  std::uint32_t seed = 0x5EED1977u;
  auto rnd = [&] {
    seed = seed * 1664525u + 1013904223u;
    return float(seed >> 8) / float(1u << 24);
  };
  for (int i = 0; i < 260; ++i) {
    const float depth = rnd();  // 0 far .. 1 near
    float x = rnd() * sz.x - float(t) * (4.0f + 18.0f * depth) * g_s;
    x = std::fmod(std::fmod(x, sz.x) + sz.x, sz.x);
    const float y = rnd() * sz.y;
    const float tw = 0.55f + 0.45f * float(std::sin(t * (0.7 + 2.5 * rnd()) + rnd() * 6.28));
    const float r = (0.6f + 1.4f * depth) * g_s;
    dl->AddCircleFilled(ImVec2(x, y), r, U32(ImVec4(0.85f, 0.9f, 1.0f, (0.25f + 0.75f * depth) * tw)), 8);
  }
  // a faint nebula glow low on the right
  for (int i = 0; i < 6; ++i)
    dl->AddCircleFilled(ImVec2(sz.x * 0.82f, sz.y * 0.86f), (260 - i * 36) * g_s, U32(Rgb(0x30, 0x40, 0x90, 0.035f)), 48);
}

void text_at(ImDrawList* dl, ImFont* f, ImVec2 p, const ImVec4& c, const char* s) { dl->AddText(f, f->FontSize, p, U32(c), s); }

void centered(ImDrawList* dl, ImFont* f, float cx, float y, const ImVec4& c, const char* s) {
  const ImVec2 ts = f->CalcTextSizeA(f->FontSize, FLT_MAX, 0, s);
  text_at(dl, f, ImVec2(cx - ts.x * 0.5f, y), c, s);
}

void apply_style() {
  ImGuiStyle& st = ImGui::GetStyle();
  st = ImGuiStyle();
  st.WindowRounding = 10; st.ChildRounding = 10; st.FrameRounding = 6; st.GrabRounding = 6; st.PopupRounding = 6;
  st.WindowBorderSize = 0; st.FrameBorderSize = 1; st.ChildBorderSize = 1;
  ImVec4* c = st.Colors;
  c[ImGuiCol_Text] = kText;
  c[ImGuiCol_TextDisabled] = kTextDim;
  c[ImGuiCol_WindowBg] = ImVec4(0, 0, 0, 0);
  c[ImGuiCol_ChildBg] = kPanel;
  c[ImGuiCol_Border] = kEdge;
  c[ImGuiCol_FrameBg] = Rgb(0x05, 0x08, 0x12);
  c[ImGuiCol_FrameBgHovered] = Rgb(0x10, 0x18, 0x30);
  c[ImGuiCol_FrameBgActive] = Rgb(0x16, 0x22, 0x40);
  c[ImGuiCol_Button] = Rgb(0x1a, 0x24, 0x44);
  c[ImGuiCol_ButtonHovered] = Rgb(0x26, 0x36, 0x66);
  c[ImGuiCol_ButtonActive] = Rgb(0x34, 0x4a, 0x88);
  c[ImGuiCol_CheckMark] = kYellow;
  c[ImGuiCol_TextSelectedBg] = Rgb(0x34, 0x4a, 0x88, 0.8f);
  c[ImGuiCol_NavCursor] = kYellow;
}

struct Check {
  std::string path;
  bool ok = false;
  std::string what;
  std::vector<std::string> tracks;  // the disc's music tracks (normalized paths), sorted
};

// A track's name for the list: the file name without the folder and ".gcm".
std::string track_label(const std::string& p) {
  std::string n = p.substr(p.rfind('/') + 1);
  if (n.size() > 4) n.resize(n.size() - 4);
  return n;
}
// The tracks as the disc names them (its own capitals), from the FST's normalized paths.
std::vector<std::string> disc_tracks(const std::string& iso) {
  std::vector<std::string> out;
  std::string err;
  std::unique_ptr<GcmDisc> d = GcmDisc::open(iso, err);
  if (!d) return out;
  for (const std::string& p : d->paths())
    if (p.rfind("audio/_music/", 0) == 0 && p.size() > 4 && p.compare(p.size() - 4, 4, ".gcm") == 0) out.push_back(p);
  std::sort(out.begin(), out.end());
  return out;
}

struct Picker {
  std::mutex m;
  std::string picked;
  bool ready = false;
};

void SDLCALL on_pick(void* user, const char* const* files, int) {
  auto* p = static_cast<Picker*>(user);
  std::lock_guard<std::mutex> lock(p->m);
  p->ready = true;
  p->picked = files && files[0] ? files[0] : "";
}

}  // namespace

// ---- Settings ------------------------------------------------------------------------------------
LauncherSettings LauncherLoad() {
  LauncherSettings s;
  std::ifstream f(ini_path());
  if (!f) f.open(old_ini_path());  // (the old lsw.ini, carried over on the first save)
  std::string line;
  while (std::getline(f, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const std::size_t eq = line.find('=');
    if (eq == std::string::npos) continue;
    const std::string k = line.substr(0, eq), v = line.substr(eq + 1);
    if (k == "iso") s.iso = v;
    else if (k == "launcher") s.showAtStart = v != "0";
    else if (k == "music") s.music = v != "0";
    else if (k == "track" && !v.empty()) s.track = v;
    else if (k == "skipcuts") s.skipCuts = v != "0";
    else if (k == "aspect") s.aspect = std::atoi(v.c_str());
    else if (k == "res") s.res = std::atoi(v.c_str());
    else if (k == "display") s.display = std::atoi(v.c_str());
    else if (k == "mode") s.mode = v;
    else if (k == "window") std::sscanf(v.c_str(), "%dx%d", &s.winW, &s.winH);
    else if (k == "msaa") s.msaa = std::atoi(v.c_str());
    else if (k == "aniso") s.aniso = std::atoi(v.c_str());
    else if (k == "vsync") s.vsync = v != "0";
    else if (k == "fps") s.fps = std::atoi(v.c_str());
    else if (k == "api") s.api = std::atoi(v.c_str());
  }
  return s;
}

void LauncherSave(const LauncherSettings& s) {
  std::ofstream f(ini_path());
  f << "iso=" << s.iso << "\nlauncher=" << (s.showAtStart ? 1 : 0) << "\nmusic=" << (s.music ? 1 : 0) << "\ntrack=" << s.track
    << "\nskipcuts=" << (s.skipCuts ? 1 : 0) << "\naspect=" << s.aspect << "\nres=" << s.res
    << "\ndisplay=" << s.display << "\nmode=" << s.mode << "\nwindow=" << s.winW << "x" << s.winH
    << "\nmsaa=" << s.msaa << "\naniso=" << s.aniso << "\nvsync=" << (s.vsync ? 1 : 0) << "\nfps=" << s.fps
    << "\napi=" << s.api << "\n";
}

bool LauncherCheckDisc(const std::string& path, std::string& what) {
  if (path.empty()) {
    what = "No disc image chosen yet.";
    return false;
  }
  std::string err;
  std::unique_ptr<GcmDisc> d = GcmDisc::open(path, err);
  if (!d) {
    what = err.empty() ? "That file isn't a GameCube disc image." : err;
    return false;
  }
  if (d->game_id().compare(0, 3, "GL5") != 0) {
    what = "That's a GameCube disc, but not LEGO Star Wars (" + d->game_id() + " \"" + d->title() + "\").";
    return false;
  }
  // (the disc's own title is "Lego GameCube": named here by the ID's region letter)
  const char r = d->game_id().size() > 3 ? d->game_id()[3] : '?';
  const char* region = r == 'E' ? "USA" : r == 'P' ? "Europe" : r == 'J' ? "Japan" : r == 'F' ? "France" : r == 'D' ? "Germany" : "other region";
  what = std::string("LEGO Star Wars: The Video Game (") + region + ", " + d->game_id() + ")";
  return true;
}

void LauncherImGuiInit(const AuroraWindowSize*) {
  ImGuiIO& io = ImGui::GetIO();
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
  io.IniFilename = nullptr;
  const char* windir = std::getenv("WINDIR");
  const std::string fonts = std::string(windir ? windir : "C:\\Windows") + "\\Fonts\\";
  auto exists = [](const std::string& p) { return std::ifstream(p).good(); };
  const std::string regular = exists(fonts + "segoeui.ttf") ? fonts + "segoeui.ttf" : std::string();
  const std::string boldf = exists(fonts + "segoeuib.ttf") ? fonts + "segoeuib.ttf" : regular;
  const std::string titlef = exists(fonts + "ariblk.ttf") ? fonts + "ariblk.ttf" : boldf;
  io.Fonts->Clear();
  ImFontConfig cfg;
  cfg.OversampleH = 2;
  for (std::size_t i = 0; i < sizeof kBodySizes / sizeof kBodySizes[0]; ++i) {
    if (!regular.empty()) {
      g_body[i] = io.Fonts->AddFontFromFileTTF(regular.c_str(), kBodySizes[i], &cfg);
      g_bold[i] = io.Fonts->AddFontFromFileTTF(boldf.c_str(), kBodySizes[i], &cfg);
    }
    if (!g_body[i]) {
      ImFontConfig d;
      d.SizePixels = kBodySizes[i];
      g_body[i] = g_bold[i] = io.Fonts->AddFontDefault(&d);
    }
  }
  for (std::size_t i = 0; i < sizeof kTitleSizes / sizeof kTitleSizes[0]; ++i) {
    if (!titlef.empty()) g_title[i] = io.Fonts->AddFontFromFileTTF(titlef.c_str(), kTitleSizes[i], &cfg);
    if (!g_title[i]) {
      ImFontConfig d;
      d.SizePixels = kTitleSizes[i];
      g_title[i] = io.Fonts->AddFontDefault(&d);
    }
  }
  io.FontDefault = g_body[1];
  apply_style();
}

bool RunLauncher(LauncherSettings& s, SDL_Window* window) {
  Check check;
  Picker picker;
  MusicPlayer player;
  char isoBuf[1024] = {};
  std::snprintf(isoBuf, sizeof isoBuf, "%s", s.iso.c_str());
  auto recheck = [&] {
    check.path = s.iso;
    check.ok = LauncherCheckDisc(s.iso, check.what);
    std::fprintf(stderr, "[launcher] disc %s: %s\n", check.ok ? "ok" : "rejected", check.what.c_str());
    check.tracks = check.ok ? disc_tracks(s.iso) : std::vector<std::string>{};
    if (check.ok && s.music && player.disc != s.iso) player.start(s.iso, s.track);
    if (!check.ok) player.stop();
  };
  recheck();
  // LSW_LAUNCHER_TEST=<seconds> (testing): PLAY after that time; LSW_LAUNCHER_PNG=<path> a screenshot a second before.
  const char* lt = std::getenv("LSW_LAUNCHER_TEST");
  const double testAt = lt ? std::atof(lt) : -1.0;
  const char* lp = std::getenv("LSW_LAUNCHER_PNG");
  const std::string testPng = lp && lt ? lp : "";
  AuroraReadbackStream shot = 0;
  u32 shotW = 0, shotH = 0;
  bool shotAsked = false, shotDone = false;
  bool play = false, quit = false;
  const double t0 = now_s();
  std::string flash;
  double flashUntil = 0;
  while (!play && !quit) {
    for (const AuroraEvent* e = aurora_update(); e && e->type != AURORA_NONE; ++e)
      if (e->type == AURORA_EXIT) quit = true;
    if (quit) break;
    {
      std::lock_guard<std::mutex> lock(picker.m);
      if (picker.ready) {
        picker.ready = false;
        if (!picker.picked.empty()) s.iso = picker.picked, std::snprintf(isoBuf, sizeof isoBuf, "%s", s.iso.c_str());
      }
    }
    if (s.iso != check.path) recheck();
    player.pump();
    if (!aurora_begin_frame()) continue;
    GXSetCopyClear(GXColor{0, 0, 0, 255}, GX_MAX_Z24);
    const double t = now_s() - t0;
    const ImVec2 sz = ImGui::GetIO().DisplaySize;
    g_s = std::max(0.6f, sz.y / 720.0f);
    ImFont* body = pick(g_body, kBodySizes, 17.0f * g_s);
    ImFont* bold = pick(g_bold, kBodySizes, 17.0f * g_s);
    ImFont* small = pick(g_body, kBodySizes, 14.0f * g_s);
    ImFont* big = pick(g_bold, kBodySizes, 29.0f * g_s);
    ImFont* title = pick(g_title, kTitleSizes, 68.0f * g_s);

    ImDrawList* bg = ImGui::GetBackgroundDrawList();
    draw_space(bg, sz, t);
    // the title: yellow with a soft dark outline
    const float ty = 58.0f * g_s;
    const char* name = "STUD WARS";
    const ImVec2 ns = title->CalcTextSizeA(title->FontSize, FLT_MAX, 0, name);
    const ImVec2 np((sz.x - ns.x) * 0.5f, ty);
    for (int dx = -2; dx <= 2; dx += 2)
      for (int dy = -2; dy <= 2; dy += 2)
        if (dx || dy) text_at(bg, title, ImVec2(np.x + dx * g_s, np.y + dy * g_s), Rgb(0, 0, 0, 0.8f), name);
    text_at(bg, title, np, kYellow, name);
    centered(bg, body, sz.x * 0.5f, ty + ns.y + 4 * g_s, kYellowDim, "LEGO STAR WARS: THE VIDEO GAME   \xc2\xb7   GAMECUBE PORT");
    // a lightsaber under the title, glowing
    {
      const float y = ty + ns.y + body->FontSize + 22 * g_s, half = ns.x * 0.36f;
      const float pulse = 0.85f + 0.15f * float(std::sin(t * 9.0) * std::sin(t * 3.1));
      for (int i = 4; i >= 1; --i)
        bg->AddLine(ImVec2(sz.x * 0.5f - half, y), ImVec2(sz.x * 0.5f + half, y),
                    U32(ImVec4(kSaberBlue.x, kSaberBlue.y, kSaberBlue.z, 0.09f * pulse)), (2.0f + i * 4.0f) * g_s);
      bg->AddLine(ImVec2(sz.x * 0.5f - half, y), ImVec2(sz.x * 0.5f + half, y), U32(Rgb(0xf0, 0xfa, 0xff)), 2.5f * g_s);
    }

    // the panel
    const float pw = std::min(sz.x - 80 * g_s, 760.0f * g_s);
    const float ph = 330.0f * g_s;
    const ImVec2 pp((sz.x - pw) * 0.5f, ty + ns.y + body->FontSize + 52 * g_s);
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(sz);
    ImGui::PushFont(body);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10 * g_s, 7 * g_s));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10 * g_s, 9 * g_s));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24 * g_s, 20 * g_s));
    ImGui::Begin("##launcher", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground |
                                            ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::SetCursorScreenPos(pp);
    ImGui::BeginChild("##panel", ImVec2(pw, ph), ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PushFont(bold);
    ImGui::TextColored(kYellow, "DISC IMAGE");
    ImGui::PopFont();
    ImGui::PushFont(small);
    ImGui::TextColored(kTextDim, "A plain .iso or .gcm of LEGO Star Wars: The Video Game (GameCube).");
    ImGui::PopFont();
    const float browseW = ImGui::CalcTextSize("  Browse...  ").x + 20 * g_s;
    ImGui::SetNextItemWidth(-browseW - ImGui::GetStyle().ItemSpacing.x);
    if (ImGui::InputText("##iso", isoBuf, sizeof isoBuf, ImGuiInputTextFlags_EnterReturnsTrue) || ImGui::IsItemDeactivatedAfterEdit())
      s.iso = isoBuf;
    ImGui::SameLine();
    if (ImGui::Button("Browse...", ImVec2(browseW, 0))) {
      static const SDL_DialogFileFilter filters[] = {{"GameCube disc image", "iso;gcm"}, {"All files", "*"}};
      SDL_ShowOpenFileDialog(on_pick, &picker, window, filters, 2, s.iso.empty() ? nullptr : s.iso.c_str(), false);
    }
    ImGui::Spacing();
    if (check.ok) {
      ImGui::TextColored(kGood, "Disc detected:");
      ImGui::SameLine();
      ImGui::TextUnformatted(check.what.c_str());
    } else {
      ImGui::TextColored(kBad, "%s", check.what.c_str());
    }
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    ImGui::Checkbox("Skip cutscenes with A", &s.skipCuts);
    ImGui::SameLine();
    ImGui::TextColored(kTextDim, "(not in the original game)");
    if (ImGui::Checkbox("Launcher music", &s.music)) {
      if (s.music && check.ok) player.start(s.iso, s.track);
      else player.stop();
    }
    if (player.playing()) {
      ImGui::SameLine();
      // a little equaliser while it plays
      const ImVec2 c = ImGui::GetCursorScreenPos();
      ImDrawList* dl = ImGui::GetWindowDrawList();
      const float h = ImGui::GetFrameHeight();
      for (int i = 0; i < 5; ++i) {
        const float a = 0.3f + 0.7f * float(0.5 + 0.5 * std::sin(t * (5.0 + i * 1.7) + i));
        dl->AddRectFilled(ImVec2(c.x + 8 * g_s + i * 7 * g_s, c.y + h * (1 - 0.8f * a) - 2 * g_s),
                          ImVec2(c.x + 13 * g_s + i * 7 * g_s, c.y + h - 4 * g_s), U32(kYellow));
      }
      ImGui::Dummy(ImVec2(48 * g_s, h));
      ImGui::SameLine();
      ImGui::TextColored(kTextDim, "from the disc");
    }
    if (check.ok && !check.tracks.empty()) {
      // the track: every music track on the disc, played as soon as it's chosen
      ImGui::AlignTextToFramePadding();
      ImGui::TextColored(kTextDim, "Track");
      ImGui::SameLine();
      int cur = -1;
      for (std::size_t i = 0; i < check.tracks.size(); ++i)
        if (check.tracks[i] == s.track) cur = int(i);
      auto choose = [&](int i) {
        s.track = check.tracks[std::size_t(i)];
        if (s.music) player.start(s.iso, s.track);
      };
      if (ImGui::ArrowButton("##prev", ImGuiDir_Left)) choose(cur <= 0 ? int(check.tracks.size()) - 1 : cur - 1);
      ImGui::SameLine();
      ImGui::SetNextItemWidth(340 * g_s);
      const std::string label = cur >= 0 ? track_label(check.tracks[std::size_t(cur)]) : "(choose a track)";
      if (ImGui::BeginCombo("##track", label.c_str(), ImGuiComboFlags_HeightLarge)) {
        for (std::size_t i = 0; i < check.tracks.size(); ++i)
          if (ImGui::Selectable(track_label(check.tracks[i]).c_str(), int(i) == cur)) choose(int(i));
        ImGui::EndCombo();
      }
      ImGui::SameLine();
      if (ImGui::ArrowButton("##next", ImGuiDir_Right)) choose(cur < 0 || cur + 1 >= int(check.tracks.size()) ? 0 : cur + 1);
    }
    ImGui::Checkbox("Show this launcher when Stud Wars starts", &s.showAtStart);
    ImGui::EndChild();

    // PLAY / QUIT
    const float bw = 220 * g_s, bh = 56 * g_s, qw = 130 * g_s;
    const float by = pp.y + ph + 26 * g_s;
    ImGui::SetCursorScreenPos(ImVec2(sz.x * 0.5f - (bw + qw + 16 * g_s) * 0.5f, by));
    if (ImGui::Button("Quit", ImVec2(qw, bh))) quit = true;
    ImGui::SameLine(0, 16 * g_s);
    ImGui::PushStyleColor(ImGuiCol_Button, check.ok ? kYellow : Rgb(0x3a, 0x3a, 0x3a));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, check.ok ? Rgb(0xff, 0xe6, 0x6a) : Rgb(0x44, 0x44, 0x44));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, Rgb(0xff, 0xf2, 0xb0));
    ImGui::PushStyleColor(ImGuiCol_Text, check.ok ? Rgb(0x14, 0x10, 0x02) : kTextDim);
    ImGui::PushFont(big);
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    const bool pressed = ImGui::Button("PLAY", ImVec2(bw, bh));
    ImGui::PopFont();
    ImGui::PopStyleColor(4);
    if (!flash.empty() && now_s() < flashUntil) {
      ImGui::SetCursorScreenPos(ImVec2(pp.x, by + bh + 14 * g_s));
      ImGui::TextColored(kBad, "%s", flash.c_str());
    }
    ImGui::PushFont(small);
    centered(bg, small, sz.x * 0.5f, sz.y - 30 * g_s, kTextDim,
             "Enter: play   \xc2\xb7   Esc: quit   \xc2\xb7   in game, F1: options and quit   \xc2\xb7   F9 marks a spot in the play log");
    ImGui::PopFont();
    const bool testNow = testAt >= 0 && t >= testAt;
    const bool enter = !ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Enter, false);
    if (!ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) quit = true;
    if (pressed || enter || testNow) {
      if (check.ok) play = true;
      else {
        flash = "Choose a LEGO Star Wars disc image first.";
        flashUntil = now_s() + 4.0;
        if (testNow) quit = true;
      }
    }
    ImGui::End();
    ImGui::PopStyleVar(3);
    ImGui::PopFont();
    // (testing) the screenshot a second before PLAY
    if (!testPng.empty() && !shotDone) {
      if (!shot) shot = AuroraReadbackCreateStream();
      if (!shotAsked && t >= testAt - 1.0) shotAsked = AuroraReadbackCaptureColor(shot, 1, &shotW, &shotH) != 0;
    }
    aurora_end_frame();
    if (shotAsked && !shotDone && shotW && shotH) {
      std::vector<std::uint8_t> px(std::size_t(shotW) * shotH * 4);
      AuroraReadbackDest d{1, px.data(), u32(px.size()), GX_FALSE};
      if (AuroraReadbackGet(shot, &d, 1) && d.found) {
        for (std::size_t i = 3; i < px.size(); i += 4) px[i] = 255;
        WriteRgbaPng(testPng.c_str(), int(shotW), int(shotH), px);
        shotDone = true;
      }
    }
  }
  if (play) {
    LauncherSave(s);
    player.fade_out();
    std::fprintf(stderr, "[launcher] play: %s\n", s.iso.c_str());
  } else {
    player.stop();
    std::fprintf(stderr, "[launcher] quit\n");
  }
  return play;
}

}  // namespace lsw
