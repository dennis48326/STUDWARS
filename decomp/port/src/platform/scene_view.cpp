// Scene viewer (PC side): a loaded scene drawn each frame by the display-list manager (nudlist.cpp:
// culling, instances, the sort ranges run through 8002BFC0), as the game's frame does it (8002933C ->
// 8002A5A0, 80027564, 80025A70). A game run always draws from the game's camera (800AD4C4's record); the orbit below
// is the --scene viewer's (a tool, not in the original).
// LSW_VIEW="yaw pitch distance" (degrees, degrees, x scene radius) fixes the viewer's camera instead of orbiting.
// LSW_FOLLOW="radius [pitch]" orbits player 1 at that distance (world units; pitch in degrees, default 25) at
// a fixed yaw (LSW_VIEW's, else 0.6 rad) instead of turning.
// LSW_FILE_ORDER=1: the old stand-in (the file's list in file order, every item, no instances).
// Lights: with the game camera the level is lit as 800A0474 does it: the .rtl set sampled everywhere (8013FA74,
// game/rtl.cpp) before the level scene; the orbit viewer and the survey keep the default set (8013FB08).
// LSW_NO_RTL=1 (not in the original): the default set for the level too.
#include "platform/scene_view.hpp"

#include "platform/gcm_disc.hpp"
#include "platform/pc_frame.hpp"

#include "game/camera.hpp"
#include "game/creature.hpp"
#include "game/rtl.hpp"
#include "lsw/port.hpp"
#include "nu2/ngc_geom.hpp"
#include "nu2/ngc_light.hpp"
#include "nu2/ngc_mtl.hpp"
#include "nu2/nudlist.hpp"
#include "nu2/nugscn.hpp"
#include "nu2/numath.hpp"

#include <dolphin/gx.h>
#include <dolphin/mtx.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <unordered_map>
#include <vector>

namespace lsw {

namespace {

std::unique_ptr<NuGScn> g_scene;  // --scene: the viewer's own
NuGScn* g_view = nullptr;   // the scene drawn (a level world's, or g_scene)
std::unordered_map<const std::uint8_t*, NuMtl*> g_mtlBySrc;
float g_center[3] = {0, 0, 0};
float g_radius = 10.0f;

// Scene bounds from every geometry's positions through its matrix (10th..90th percentile per axis, so
// a sky dome or far scenery doesn't decide the framing).
void compute_bounds(const NuGScn& s) {
  std::vector<float> xs, ys, zs;
  const std::uint8_t* mtx = nullptr;
  for (const std::uint8_t* c = DispCommands(s); c && c[0] != NUDL_END_ITEM; c += 8) {
    if (c[0] == NUDL_MTXLOAD) mtx = CmdTarget(c);
    if (c[0] != NUDL_GEOMCALL) continue;
    std::vector<float> p;
    if (!NuGeomPositions(CmdTarget(c), p)) continue;
    for (std::size_t i = 0; i + 2 < p.size(); i += 3) {
      float v[3] = {p[i], p[i + 1], p[i + 2]}, w[3] = {v[0], v[1], v[2]};
      if (mtx)
        for (int r = 0; r < 3; ++r)
          w[r] = bef32(mtx + 0x34 + (r * 4 + 0) * 4) * v[0] + bef32(mtx + 0x34 + (r * 4 + 1) * 4) * v[1] +
                 bef32(mtx + 0x34 + (r * 4 + 2) * 4) * v[2] + bef32(mtx + 0x34 + (r * 4 + 3) * 4);
      xs.push_back(w[0]), ys.push_back(w[1]), zs.push_back(w[2]);
    }
  }
  if (xs.empty()) return;
  auto pct = [](std::vector<float>& v, float q) {
    std::nth_element(v.begin(), v.begin() + std::ptrdiff_t(q * float(v.size() - 1)), v.end());
    return v[std::size_t(q * float(v.size() - 1))];
  };
  float lo[3], hi[3];
  std::vector<float>* axes[3] = {&xs, &ys, &zs};
  for (int a = 0; a < 3; ++a) lo[a] = pct(*axes[a], 0.1f), hi[a] = pct(*axes[a], 0.9f);
  for (int a = 0; a < 3; ++a) g_center[a] = (lo[a] + hi[a]) * 0.5f;
  g_radius = std::max(1.0f, 0.5f * std::sqrt((hi[0] - lo[0]) * (hi[0] - lo[0]) + (hi[1] - lo[1]) * (hi[1] - lo[1]) +
                                             (hi[2] - lo[2]) * (hi[2] - lo[2])));
  std::fprintf(stderr, "[scene] %zu vertices, centre (%.1f %.1f %.1f), radius %.1f\n", xs.size(), g_center[0],
               g_center[1], g_center[2], g_radius);
}

// 8013FB08 (game): the default lights, data at 801E1720 (colours), 801E1744 (directions), 801E1768
// (ambient).
void set_default_lights() {
  static const float c1[3] = {1.0f, 0.5f, 0.5f}, c2[3] = {0.5f, 1.0f, 0.5f}, c3[3] = {0.5f, 0.5f, 1.0f};
  static const float d1[3] = {-1.0f, 0.0f, 0.0f}, d2[3] = {0.0f, 1.0f, 1.0f}, d3[3] = {0.0f, 0.0f, -1.0f};
  static const float amb[3] = {1.0f, 1.0f, 1.0f};
  NuLightSetDirectional(d1, c1, d2, c2, d3, c3);
  NuLightSetAmbient(amb);
}

}  // namespace

bool SceneViewOpen(const char* path) {
  g_scene = NuGScnLoad(path);
  if (!g_scene) {
    std::fprintf(stderr, "[scene] %s: not loaded\n", path);
    return false;
  }
  SceneViewUse(g_scene.get(), path);
  return true;
}

void SceneViewUse(NuGScn* scene, const char* label) {
  g_view = scene;
  g_mtlBySrc.clear();
  if (!scene) return;
  for (NuMtl* m : scene->mtls) g_mtlBySrc[m->src] = m;
  int geoms = 0, mtls = 0, mtx = 0;
  for (const std::uint8_t* c = DispCommands(*scene); c && c[0] != NUDL_END_ITEM; c += 8)
    geoms += c[0] == NUDL_GEOMCALL, mtls += c[0] == NUDL_MTL, mtx += c[0] == NUDL_MTXLOAD;
  std::fprintf(stderr, "[scene] %s: version %d, %d textures, %zu materials, %d MTL / %d MTXLOAD / %d GEOMCALL\n",
               label ? label : "(scene)", scene->version, scene->tex_count, scene->mtls.size(), mtls, mtx, geoms);
  compute_bounds(*scene);
}

int SceneSurvey() {
  std::vector<std::string> paths = Disc().paths();
  std::sort(paths.begin(), paths.end());
  int scenes = 0, failed = 0;
  long geoms = 0, bad = 0, vertices = 0, dl_items = 0, dl_inst = 0, dl_drawn = 0, dl_refused = 0;
  int dl_empty = 0;
  for (const std::string& p : paths) {
    if (p.size() < 4 || p.compare(p.size() - 4, 4, ".csc")) continue;
    ++scenes;
    std::unique_ptr<NuGScn> s = NuGScnLoad(p.c_str());
    if (!s || !s->disp) {
      ++failed;
      std::fprintf(stderr, "[survey] %s: no display scene\n", p.c_str());
      continue;
    }
    for (const std::uint8_t* c = DispCommands(*s); c && c[0] != NUDL_END_ITEM; c += 8) {
      if (c[0] != NUDL_GEOMCALL) continue;
      ++geoms;
      std::vector<float> xyz;
      if (NuGeomPositions(CmdTarget(c), xyz)) vertices += long(xyz.size() / 3);
      else ++bad;
    }
    // One frame through the display-list manager, from above the item bounds (two frames: the second
    // only rewrites what changed).
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (int i = 0; i < s->bounds_count; ++i)
      for (int a = 0; a < 3; ++a) {
        lo[a] = std::min(lo[a], bef32(s->bounds_b + i * 0x20 + a * 4));
        hi[a] = std::max(hi[a], bef32(s->bounds_b + i * 0x20 + 0x10 + a * 4));
      }
    if (s->bounds_count) {
      const float c[3] = {(lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f, (lo[2] + hi[2]) * 0.5f};
      const float r = std::max(1.0f, 0.5f * std::sqrt((hi[0] - lo[0]) * (hi[0] - lo[0]) + (hi[2] - lo[2]) * (hi[2] - lo[2])));
      Point3d eye{c[0], c[1] + r * 2.0f, c[2] + 0.01f}, at{c[0], c[1], c[2]};
      Vec up{0, 1, 0};
      Mtx view;
      MTXLookAt(view, &eye, &up, &at);
      NuDlSetCamera(NuDlMakeCamera(view, 55.0f, 640.0f / 480.0f, 0.1f, r * 6.0f));
      for (int f = 0; f < 2; ++f) {
        set_default_lights();
        NuDlRenderScene(*s);
        const int layer = NuDlFlushViewport();
        NuDlUpdate();
        NuDlRun(layer);
        NuDlEndFrame();
      }
      const NuDlStats& st = NuDlLastStats();
      dl_items += st.items_visible, dl_inst += st.instances_visible, dl_drawn += st.geometry_drawn;
      dl_refused += st.geometry_refused;
      if (!st.geometry_drawn) ++dl_empty, std::fprintf(stderr, "[survey] %s: nothing drawn from above\n", p.c_str());
    }
  }
  std::fprintf(stderr, "[survey] display-list manager, one view from above each: %ld items, %ld instances visible, "
               "%ld geometries drawn, %ld refused, %d scenes with nothing drawn\n", dl_items, dl_inst, dl_drawn,
               dl_refused, dl_empty);
  std::fprintf(stderr, "[survey] %d scenes (%d without a display scene), %ld geometries, %ld whose display list "
               "doesn't parse, %ld vertices\n", scenes, failed, geoms, bad, vertices);
  NuDlCheckReport();
  return (failed || bad || dl_refused) ? 1 : 0;
}

bool SceneViewActive() { return g_view != nullptr; }
namespace {
bool g_skip_scene = false;
}
void SceneViewSkipScene(bool skip) { g_skip_scene = skip; }

void SceneViewDefaultLights() { set_default_lights(); }

namespace {
bool g_lists_open = false;  // (port: built, not yet run: SceneViewRunLists)
long g_open_frame = -1;
}  // namespace

void SceneViewDrawLists(void (*draw)(), bool run) {
  if (PcHeadless()) return;
  set_default_lights();
  if (draw) draw();
  NuDlFlushViewport();
  g_lists_open = true, g_open_frame = -1;
  if (run) SceneViewRunLists();
}

bool SceneViewListsOpen() { return g_lists_open; }

void SceneViewRunLists() {
  if (!g_lists_open) return;
  g_lists_open = false;
  NuDlUpdate();
  NuDlRunAll();
  NuDlEndFrame();
  const long frame = g_open_frame;
  if (frame >= 0 && (frame < 2 || frame % 300 == 0)) {
    const NuDlStats& st = NuDlLastStats();
    std::fprintf(stderr, "[scene] frame %ld (game camera): items %ld/%ld, instances %ld/%ld visible, %ld geometries "
                 "drawn, %ld refused\n", frame, st.items_visible, st.items, st.instances_visible, st.instances,
                 st.geometry_drawn, st.geometry_refused);
  }
}

void SceneViewDraw(long frame, bool game_camera, void (*after_render)(), bool run) {
  // A level without a scene (the status screens) still draws its frame in a window: the display lists without the
  // scene, so its particles and 2D items (the HUD's, the status screen's) render.
  if (!g_view && (!game_camera || PcHeadless())) return;
  if (game_camera) {
    static const bool no_rtl = std::getenv("LSW_NO_RTL") != nullptr;
    if (no_rtl) set_default_lights();
    else RtlSampleAmbient();  // 8013FA74 (800A0528, before the level scene 8009EB80 at 800A0678)
    if (g_view && !g_skip_scene) NuDlRenderScene(*g_view);
    if (after_render) after_render();
    NuDlFlushViewport();  // (the level draw flushes its own particle layers before this one: 800A0474)
    g_lists_open = true, g_open_frame = frame;
    if (run) SceneViewRunLists();
    return;
  }
  float yaw = 0.6f + float(frame) * 0.004f, pitch = 0.45f, dist = 1.1f;
  if (const char* v = std::getenv("LSW_VIEW")) {
    float y = 0, p = 0, d = 0;
    if (std::sscanf(v, "%f %f %f", &y, &p, &d) == 3) yaw = y * 3.14159265f / 180.0f, pitch = p * 3.14159265f / 180.0f, dist = d;
  }
  float c[3] = {g_center[0], g_center[1], g_center[2]};
  float rad = g_radius;
  if (const char* v = std::getenv("LSW_VIEW_AT")) {  // "x y z radius": orbit this point instead
    float a[4];
    if (std::sscanf(v, "%f %f %f %f", &a[0], &a[1], &a[2], &a[3]) == 4) c[0] = a[0], c[1] = a[1], c[2] = a[2], rad = a[3];
  }
  float r = rad * dist;
  if (const char* v = std::getenv("LSW_FOLLOW"); v && g_player_count > 0 && g_players[0]) {
    float fr = 4.0f, fp = 25.0f;
    std::sscanf(v, "%f %f", &fr, &fp);
    const Creature& p = *g_players[0];
    c[0] = p.pos[0], c[1] = p.pos[1] + 0.5f * p.scale, c[2] = p.pos[2];
    r = fr;
    pitch = fp * 3.14159265f / 180.0f;
    if (!std::getenv("LSW_VIEW")) yaw = 0.6f;
  }
  Point3d eye{c[0] + r * std::cos(pitch) * std::sin(yaw), c[1] + r * std::sin(pitch),
              c[2] + r * std::cos(pitch) * std::cos(yaw)};
  Point3d at{c[0], c[1], c[2]};

  Vec up{0, 1, 0};
  Mtx view;
  MTXLookAt(view, &eye, &up, &at);
  const float near_z = std::max(0.05f, std::min(g_radius, rad) * 0.01f), far_z = g_radius * 20.0f;
  Mtx44 proj;
  MTXPerspective(proj, 55.0f, 640.0f / 480.0f, near_z, far_z);
  GXSetProjection(proj, GX_PERSPECTIVE);
  NuMtlSetProjection(proj);
  GXSetViewport(0, 0, 640, 480, 0, 1);

  if (std::getenv("LSW_FILE_ORDER")) {  // the old stand-in
    static long drawn = 0, failed = 0;
    for (const std::uint8_t* c = DispCommands(*g_view); c && c[0] != NUDL_END_ITEM; c += 8) {
      switch (c[0]) {
        case NUDL_MTL:
          if (auto it = g_mtlBySrc.find(CmdTarget(c)); it != g_mtlBySrc.end()) NuMtlBind(*it->second);
          break;
        case NUDL_MTXLOAD: {
          Mtx w, mv;
          const std::uint8_t* p = CmdTarget(c);
          for (int r = 0; r < 3; ++r)
            for (int k = 0; k < 4; ++k) w[r][k] = bef32(p + 0x34 + (r * 4 + k) * 4);
          MTXConcat(view, w, mv);
          NuGeomLoadMatrix(mv);
          break;
        }
        case NUDL_GEOMCALL: (NuGeomDraw(CmdTarget(c)) ? drawn : failed)++; break;
        default: break;
      }
    }
    if (frame == 0) std::fprintf(stderr, "[scene] first frame: %ld geometries drawn, %ld refused\n", drawn, failed);
    return;
  }

  // The game's frame: render the scene (8002A5A0), flush the viewport (80027564), then the end of the
  // frame (80025A70: 8001280C, 80012980 per viewport, 800128B0).
  // The orbit through the game camera record (GameCameraLookAt + GameCameraApply: the game's left-handed
  // view; MTXLookAt's right-handed one drew the world mirrored).
  {
    const float e3[3] = {eye.x, eye.y, eye.z}, a3[3] = {at.x, at.y, at.z};
    GameCameraLookAt(e3, a3);
    GameCameraSetLens(55.0f * 3.14159265f / 180.0f, near_z, far_z);
    GameCameraApply(GameCamera());
  }
  set_default_lights();
  NuDlRenderScene(*g_view);
  if (after_render) after_render();
  NuDlFlushViewport();  // (the level draw flushes its own particle layers before this one: 800A0474)
  NuDlUpdate();
  NuDlRunAll();
  NuDlEndFrame();
  if (frame < 2 || frame % 300 == 0) {
    if (frame == 1) NuDlCheckReport();
    const NuDlStats& st = NuDlLastStats();
    std::fprintf(stderr, "[scene] frame %ld: items %ld/%ld, instances %ld/%ld visible, %ld geometries drawn, %ld refused, "
                 "%ld commands\n", frame, st.items_visible, st.items, st.instances_visible, st.instances,
                 st.geometry_drawn, st.geometry_refused, st.commands_run);
  }
}


}  // namespace lsw
