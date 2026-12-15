// A level scene viewer (PC aid, not in the original). See scene_view.hpp.
#include "platform/scene_view.hpp"

#include "tot/port.hpp"
#include "game/rtl.hpp"
#include "game/world.hpp"
#include "nu2/ngc_light.hpp"
#include "nu2/ngc_mtl.hpp"
#include "nu2/nudlist.hpp"
#include "nu2/nugscn.hpp"
#include "nu2/nuportal.hpp"

#include <dolphin/gx.h>
#include <dolphin/mtx.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace tot {

namespace {

// Three coloured directional lights and white ambient: for a level without a light set (TOT_STANDIN_LIGHTS=1 forces
// them).
void default_lights() {
  static const float c1[3] = {1.0f, 0.5f, 0.5f}, c2[3] = {0.5f, 1.0f, 0.5f}, c3[3] = {0.5f, 0.5f, 1.0f};
  static const float d1[3] = {-1.0f, 0.0f, 0.0f}, d2[3] = {0.0f, 1.0f, 1.0f}, d3[3] = {0.0f, 0.0f, -1.0f};
  static const float amb[3] = {1.0f, 1.0f, 1.0f};
  NuLightSetDirectional(d1, c1, d2, c2, d3, c3);
  NuLightSetAmbient(amb);
}

}  // namespace

void SceneViewFrame(NuGScn& s, long frame) {
  if (!s.disp || s.bounds_count <= 0 || !s.bounds_b) return;
  // The view's centre = the median of the item boxes' centres, its radius = the 80th percentile of their distances
  // from it (a few huge boxes, like a sky, would otherwise put the camera far out).
  std::vector<float> cx, cy, cz;
  for (int i = 0; i < s.bounds_count; ++i) {
    const std::uint8_t* b = s.bounds_b + i * 0x20;
    cx.push_back((bef32(b) + bef32(b + 0x10)) * 0.5f);
    cy.push_back((bef32(b + 4) + bef32(b + 0x14)) * 0.5f);
    cz.push_back((bef32(b + 8) + bef32(b + 0x18)) * 0.5f);
  }
  auto median = [](std::vector<float> v) {
    std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
    return v[v.size() / 2];
  };
  const float c[3] = {median(cx), median(cy), median(cz)};
  std::vector<float> dist;
  for (std::size_t i = 0; i < cx.size(); ++i)
    dist.push_back(std::sqrt((cx[i] - c[0]) * (cx[i] - c[0]) + (cy[i] - c[1]) * (cy[i] - c[1]) + (cz[i] - c[2]) * (cz[i] - c[2])));
  std::nth_element(dist.begin(), dist.begin() + dist.size() * 8 / 10, dist.end());
  const float r = std::max(1.0f, dist[dist.size() * 8 / 10]);
  // TOT_VIEW_ZOOM scales the distance (default 1: the whole scene in view).
  const char* z = std::getenv("TOT_VIEW_ZOOM");
  const float d = r * (z ? float(std::atof(z)) : 1.0f);
  const float t = float(frame) * 0.004f;
  Point3d eye{c[0] + d * std::cos(t), c[1] + d * 0.6f, c[2] + d * std::sin(t)}, at{c[0], c[1], c[2]};
  Vec up{0, 1, 0};
  Mtx view;
  MTXLookAt(view, &eye, &up, &at);
  const float n = std::max(0.1f, d * 0.002f), f = d * 4.0f;
  NuDlSetCamera(NuDlMakeCamera(view, 55.0f, 640.0f / 480.0f, n, f));
  Mtx44 proj;
  MTXPerspective(proj, 55.0f, 640.0f / 480.0f, n, f);
  GXSetProjection(proj, GX_PERSPECTIVE);
  NuMtlSetProjection(proj);
  GXSetViewport(0, 0, 640, 480, 0, 1);
  NuMtlStateReset();  // (80148944, as the frame's render start does)
  // From outside every portal room the walk sees nothing (80131A88 returns 0 with the items cleared): the viewer
  // then turns portal culling off.
  const float e[3] = {float(eye.x), float(eye.y), float(eye.z)};
  NuPortalsSetOff(s.has_portals && NuPortalRoomOfPoint(s.portals, e) == -1);
  // The level's lights, as the frame draw 80003E70 does before the level scene (80102084): the game update's light
  // clock and animation (80003594 -> 8018DE80 / 8018D808, here at 1/60 s a frame: the frame time isn't ported),
  // then 800DFF88(1.0) sampling at the camera. The camera = the viewer's orbit (803362C8 stands in: the game camera
  // isn't ported).
  float cam[4][4];
  for (int k = 0; k < 3; ++k) {
    cam[0][k] = view[0][k], cam[1][k] = view[1][k], cam[2][k] = -view[2][k];  // right, up, forward (+z, Nu)
    cam[k][3] = 0.0f;
  }
  cam[3][0] = e[0], cam[3][1] = e[1], cam[3][2] = e[2], cam[3][3] = 1.0f;
  static const bool standin = std::getenv("TOT_STANDIN_LIGHTS") != nullptr;
  if (g_worldCur && g_worldCur->rtl && !standin) {
    const float dt = 1.0f / 60.0f;
    RtlClockTick(dt);
    RtlUpdate(dt, g_worldCur->rtl.get());
    RtlSetCamera(cam);
    RtlSampleLevel(1.0f);
  } else {
    default_lights();
  }
  NuDlRenderScene(s);
  const int layer = NuDlFlushViewport();
  NuDlUpdate();
  NuDlRun(layer);
  NuDlEndFrame();
  if (frame == 0)
    std::fprintf(stderr, "[view] centre (%.1f %.1f %.1f), distance %.1f\n", c[0], c[1], c[2], d);
  if (frame < 2 || frame % 600 == 0) {
    const NuDlStats& st = NuDlLastStats();
    std::fprintf(stderr, "[view] frame %ld: items %ld/%ld, instances %ld/%ld visible, %ld geometries drawn, %ld refused\n",
                 frame, st.items_visible, st.items, st.instances_visible, st.instances, st.geometry_drawn,
                 st.geometry_refused);
  }
}

}  // namespace tot
