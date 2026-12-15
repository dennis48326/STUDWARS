// Pushers (801031E0 and its list, 8010438C / 8010439C). See pushers.hpp.
#include "game/pushers.hpp"
#include "game/creature.hpp"
#include "lsw/port.hpp"
#include "nu2/nuspecial.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace lsw {
namespace {

struct Pusher {        // 0x18 bytes at 802E1D1C
  NuSpecial sp;        // +0x00 (the special's record pointer)
  float c[3] = {};     // +0x04 (800136CC through 800133FC's matrix: 8000ED80)
  float r = 0.0f;      // +0x10
  int platform = -1;   // +0x14 (short)
};
Pusher g_list[0x40];
int g_count = 0;  // 802E231C

// 8000ED80: v x m (row-vector point: rows 0..2 then the translation row).
void point_mtx(float o[3], const float v[3], const float m[4][4]) {
  const float x = v[0], y = v[1], z = v[2];
  for (int k = 0; k < 3; ++k) o[k] = m[3][k] + m[0][k] * x + m[1][k] * y + m[2][k] * z;
}

// 8000BE70(p, hi, lo): outcodes 1 / 2 / 4 at or past hi (x / y / z), 8 / 0x10 / 0x20 at or below lo.
unsigned outcode(const float p[3], const float hi[3], const float lo[3]) {
  unsigned u = 0;
  if (p[0] < hi[0]) {
    if (p[0] <= lo[0]) u = 8;
  } else {
    u = 1;
  }
  if (p[1] < hi[1]) {
    if (p[1] <= lo[1]) u |= 0x10;
  } else {
    u |= 2;
  }
  if (hi[2] <= p[2]) return u | 4;
  if (lo[2] < p[2]) return u;
  return u | 0x20;
}

// 8000BF0C / 8000BF70 / 8000BFD4: the point of the line (p, d) on the plane axis a = v.
void on_plane(float o[3], const float p[3], const float d[3], int a, float v) {
  o[a] = v;
  for (int k = 0; k < 3; ++k)
    if (k != a) o[k] = p[k] + ((o[a] - p[a]) * d[k]) / d[a];
}

// 8000C1B8(r, lo, hi, m, a, b, out): the line a -> b (world) against the box lo..hi grown by r in m's frame
// (a point's frame coordinates = its offset from m's translation dotted with rows 0..2). Both ends inside:
// out = (0, 0, 0). Else the first end's outcodes pick the faces (x, then y, then z) its line is clipped to;
// a face hit strictly inside the other two ranges gives out (box frame). An inside first end with an
// outside second one is a miss (no face is tried): as written.
bool line_box(float r, const float lo0[3], const float hi0[3], const float m[4][4], const float a[3],
              const float b[3], float out[3]) {
  float p[3], q[3], lo[3], hi[3];
  for (int k = 0; k < 3; ++k) {
    p[k] = m[k][0] * (a[0] - m[3][0]) + m[k][1] * (a[1] - m[3][1]) + m[k][2] * (a[2] - m[3][2]);
    q[k] = m[k][0] * (b[0] - m[3][0]) + m[k][1] * (b[1] - m[3][1]) + m[k][2] * (b[2] - m[3][2]);
    lo[k] = lo0[k] - r, hi[k] = hi0[k] + r;
  }
  const unsigned u = outcode(p, hi, lo);
  const unsigned v = outcode(q, hi, lo);
  if (u == 0 && v == 0) {
    out[0] = out[1] = out[2] = 0.0f;  // (DAT_8018EF24)
    return true;
  }
  if (u & v) return false;
  float d[3] = {q[0] - p[0], q[1] - p[1], q[2] - p[2]};  // 8000EDF8, then normalised (8000EE58 / 8000ECA4)
  const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
  const float s = 0.0f < len ? 1.0f / len : 0.0f;
  for (float& x : d) x *= s;
  float h[3];
  const auto inside = [&](int a1, int a2) { return h[a1] < hi[a1] && lo[a1] < h[a1] && h[a2] < hi[a2] && lo[a2] < h[a2]; };
  if (u & 1) {
    on_plane(h, p, d, 0, hi[0]);
    if (inside(1, 2)) goto hit;
  } else if (u & 8) {
    on_plane(h, p, d, 0, lo[0]);
    if (inside(1, 2)) goto hit;
  }
  if (u & 2) {
    on_plane(h, p, d, 1, hi[1]);
    if (inside(0, 2)) goto hit;
  } else if (u & 0x10) {
    on_plane(h, p, d, 1, lo[1]);
    if (inside(0, 2)) goto hit;
  }
  if (u & 4) on_plane(h, p, d, 2, hi[2]);
  else if (u & 0x20) on_plane(h, p, d, 2, lo[2]);
  else return false;
  if (!(h[0] < hi[0] && lo[0] < h[0] && h[1] < hi[1] && lo[1] < h[1])) return false;
hit:
  out[0] = h[0], out[1] = h[1], out[2] = h[2];
  return true;
}

bool trace() {
  static const bool t = std::getenv("LSW_TRACE_PUSHERS") != nullptr;
  return t;
}

}  // namespace

void PushersClear() { g_count = 0; }

int PushersCount() { return g_count; }

void PushersAdd(const NuSpecial& sp, int platform) {
  if (0x40 <= g_count || !sp.inst) return;
  Pusher& e = g_list[g_count];
  e.sp = sp;
  e.platform = platform;
  // 800136CC (display-scene specials: instance +0xA0..+0xA8 centre, +0xAC radius), then 8000ED80 through
  // 800133FC's matrix.
  const float c[3] = {bef32(sp.inst + 0xA0), bef32(sp.inst + 0xA4), bef32(sp.inst + 0xA8)};
  e.r = bef32(sp.inst + 0xAC);
  float m[4][4];
  NuSpecialMatrix(sp, m);
  point_mtx(e.c, c, m);
  static int shown = 0;
  if (trace() && (shown++ % 60) == 0) {  // (every 60th add)
    std::fprintf(stderr, "[pushers] add %d: model centre (%.3f %.3f %.3f), platform %d centre (%.3f %.3f %.3f) r %.3f box (%.3f %.3f %.3f)..(%.3f %.3f %.3f)\n",
                 g_count, c[0], c[1], c[2], platform, e.c[0], e.c[1], e.c[2], e.r, bef32(sp.inst + 0x80), bef32(sp.inst + 0x84),
                 bef32(sp.inst + 0x88), bef32(sp.inst + 0x90), bef32(sp.inst + 0x94), bef32(sp.inst + 0x98));
  }
  ++g_count;
}

void PushersApply(Creature& c) {
  if (c.f28 & 0x10000000u) return;
  float best = 0.0f;  // (DAT_801A99E4)
  const float reach = c.box_r + 0.1f;  // +0x1EC + DAT_804098CC
  for (int i = 0; i < g_count; ++i) {
    const Pusher& e = g_list[i];
    // Not the pusher whose platform the creature stands on with a floor-like contact (+0x648 > 0.707).
    if (e.platform == c.platform && 0.707f < c.contact_rec[4]) continue;
    if (!(std::fabs(c.mid[0] - e.c[0]) < e.r + reach)) continue;
    if (!(std::fabs(c.mid[2] - e.c[2]) < e.r + reach)) continue;
    if (!(c.box_min[1] < e.c[1] + e.r)) continue;
    float m[4][4];
    NuSpecialMatrix(e.sp, m);  // 800133FC
    // 80013618 (display-scene specials: instance +0x80..+0x88 / +0x90..+0x98).
    const std::uint8_t* in = e.sp.inst;
    const float lo[3] = {bef32(in + 0x80), bef32(in + 0x84), bef32(in + 0x88)};
    const float hi[3] = {bef32(in + 0x90), bef32(in + 0x94), bef32(in + 0x98)};
    float p[3];
    if (!line_box(reach, lo, hi, m, c.box_min, c.box_max, p)) continue;
    if (p[0] == 0.0f && p[1] == 0.0f && p[2] == 0.0f) {
      p[0] = c.mid[0], p[1] = c.mid[1], p[2] = c.mid[2];
    } else {
      const float t[3] = {p[0], p[1], p[2]};
      point_mtx(p, t, m);
    }
    const float dx = p[0] - e.c[0], dz = p[2] - e.c[2];
    if (dx == 0.0f && dz == 0.0f) {
      c.push[1] = 0.0f;
      c.push[0] = 2.0f;  // DAT_804098C4
      c.own_platform = static_cast<std::int16_t>(e.platform);
      if (trace()) std::fprintf(stderr, "[pushers] creature %d at pusher %d's centre: push (2 0)\n", c.index, i);
      return;
    }
    const float len = std::sqrt(dx * dx + dz * dz);
    const float pen = 0.1f + e.r - len;  // DAT_804098CC
    if (best < pen) {
      best = pen;
      const float k = ((pen < 0.1f ? pen : 0.1f) * 2.0f) / 0.1f;  // (min(pen, 804098C8) x 804098C4 / 804098C8)
      c.push[1] = (dz * k) / len;
      c.push[0] = (dx * k) / len;
      c.own_platform = static_cast<std::int16_t>(e.platform);
      if (trace())
        std::fprintf(stderr, "[pushers] creature %d in pusher %d (platform %d): depth %.3f push (%.3f %.3f)\n",
                     c.index, i, e.platform, pen, c.push[0], c.push[1]);
    }
  }
}

}  // namespace lsw
