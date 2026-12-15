// lego pickups.c: the level's pick-ups (see pickups.hpp).
#include "game/frame_end.hpp"
#include "game/pickups.hpp"
#include "game/sfx.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "game/aisys.hpp"
#include "game/apisave.hpp"
#include "game/camera.hpp"
#include "game/creature.hpp"
#include "game/debris.hpp"
#include "game/force.hpp"
#include "game/gcmem.hpp"
#include "game/hud.hpp"
#include "game/level.hpp"
#include "game/level_doors.hpp"
#include "game/main.hpp"
#include "game/socksys.hpp"
#include "game/parts.hpp"
#include "game/rtl.hpp"
#include "lsw/port.hpp"
#include "nu2/ngc_shadow.hpp"
#include "nu2/nufile.hpp"
#include "nu2/nugscn.hpp"
#include "nu2/numath.hpp"
#include "nu2/nuportal.hpp"
#include "nu2/nuspecial.hpp"
#include "platform/scene_view.hpp"

namespace lsw {
namespace {

// 801E15E8: the types (0x34 bytes, DOL data that 8013DB18 fills in): +0x00 name, +0x10 height (0: from the
// special's box), +0x14 its x extent, +0x18 the reach factor, +0x1C studs, +0x20 the special (world +0x76C index),
// +0x22 flags (1 flag-gated, 0x20 sparkles), +0x24 -> the special, +0x28 2 x height, +0x2C half the height (the
// rest height above the floor), +0x30 the reach (height x factor).
struct PickupType {
  const char* name;
  float h, x14, k;
  int value;
  std::int16_t special;
  std::uint8_t flags;
  float h2 = 0, half = 0, reach = 0;
};
PickupType g_types[6] = {
    {"Coin (Silver)", 0.09f, 0.045f, 5.0f, 10, 0xDC, 0x01},
    {"Coin (Gold)", 0.09f, 0.045f, 5.0f, 100, 0xE0, 0x01},
    {"Coin (Blue)", 0.09f, 0.045f, 3.0f, 1000, 0xE4, 0x01},
    {"NULL TYPE", 0.0f, 0.0f, 0.0f, -1, -1, 0x00},
    {"Health", 0.0f, 0.0f, 2.0f, 0, 0xE8, 0x00},
    {"Minikit", 0.0f, 0.0f, 1.0f, 0, 0xEA, 0x21},
};

// 803EB190 + entry +0x45 x 0x1D8 (world +0x1B4): the level's state record; the port keeps the pick-ups' part:
// +0x50 the taken records (256 bits, 64-bit words), +0x70 the taken minikits (by their index in the list).
LevelState g_states[0x12];  // 803EB190 (pickups.hpp)

std::uint8_t g_flags[0x80] = {};  // 803EAF84

float g_draw_range = 10.0f;  // DAT_80409A08 (10 in the DOL's data; 8013C620 sets 16 / 128)
std::unique_ptr<PickupSet> g_set;  // world +0x714.. (the current world's; one world holds pick-ups at a time)

LevelState* level_state(const LevelWorld& w) {  // world +0x1B4 (800CAC5C: entry +0x45, -1 or > 0x11 none)
  if (!w.entry) return nullptr;
  const int i = std::int8_t(w.entry->raw[0x45]);
  if (i == -1 || 0x11 < i) return nullptr;
  return &g_states[i];
}

bool gated_off(const Pickup& p) {  // the type's flag 1 with a flag id not yet set (803EAF84)
  return (g_types[p.type].flags & 1) && p.flag_id != -1 && !g_flags[p.flag_id & 0x7F];
}

// PTR_DAT_80408F94[(signed char) +0x3F]: the rooms the level draw's portal walk saw this frame (8009EB80).
bool room_seen(int room) { return LevelRoomSeen(room); }

// 800CFEE8(a, b, c, d, centre, q): q inside the ellipsoid of horizontal radius a + c and vertical b + d.
bool in_ellipsoid(float a, float b, float c, float d, const float centre[3], const float q[3]) {
  float dy = q[1] - centre[1];
  float r = a + c;
  if (a != b || c != d) {
    r = a + c;
    dy *= r / (b + d);
  }
  return (q[2] - centre[2]) * (q[2] - centre[2]) + (q[0] - centre[0]) * (q[0] - centre[0]) + dy * dy <= r * r;
}

// 8013D2F4(list, n, 0): the links, file indices in the type's list, as pointers; +0x24 = the height.
void resolve(Pickup* list, int n) {
  if (!list) return;
  for (int i = 0; i < n; ++i) {
    Pickup& p = list[i];
    const long b = long(reinterpret_cast<std::intptr_t>(p.below)), a = long(reinterpret_cast<std::intptr_t>(p.above));
    p.below = b < 0 ? nullptr : &list[b];
    p.above = a < 0 ? nullptr : &list[a];
  }
  for (int i = 0; i < n; ++i) list[i].base_y = list[i].pos[1];
}

// 8013D438: the count of each type, and each type's first record (the file is sorted by type).
void make_lists(PickupSet& s) {
  for (int& c : s.count) c = 0;
  s.total = 0;
  for (Pickup& p : s.recs)
    if (p.type != -1) ++s.count[p.type], ++s.total;
  for (int t = 0; t < 6; ++t) {
    int i = 0;
    if (s.recs[0].type != t) {
      for (i = 1; i < 256 && s.recs[i].type != t; ++i) {}
    }
    s.list[t] = (i >= 256) ? nullptr : &s.recs[i];
  }
}

// 8013D550: read "<base>.cns" (little-endian stream, 8006F8A8(1)): version (9), count (<= 256), then per record
// +0x39, +0x3E, +0x3A (bytes), x y z, +0x20 (floats), +0x32, +0x34 (shorts), +0x18, +0x1C (ints), +0x36 (short),
// +0x38 (byte).
int load_cns(LevelWorld& w, PickupSet& s) {
  for (Pickup& p : s.recs) p = Pickup{}, p.active = 0xFF, p.type = -1;  // (0xFF over the 0x4000 bytes)
  s.total = 0;
  const std::string name = w.base + ".cns";  // DAT_801AECCC
  const int size = NuFileSize(name.c_str());
  int ver = -1;
  if (size > 0) {
    std::vector<std::uint8_t> b(static_cast<std::size_t>(size));
    if (NuFileLoadBuffer(name.c_str(), b.data(), size) == size) {
      std::size_t at = 0;
      auto byte = [&]() -> std::uint8_t { return at < b.size() ? b[at++] : (++at, 0); };
      auto i32 = [&]() {
        std::uint32_t v = 0;
        for (int k = 0; k < 4; ++k) v |= std::uint32_t(byte()) << (8 * k);
        return std::int32_t(v);
      };
      auto i16 = [&]() { std::uint32_t v = byte(); v |= std::uint32_t(byte()) << 8; return std::int16_t(v); };
      auto f32 = [&]() { const std::uint32_t v = std::uint32_t(i32()); float f; std::memcpy(&f, &v, 4); return f; };
      ver = i32();
      if (8 < ver) {
        if (9 < ver) {
          std::fprintf(stderr, "[pickups] %s: version %d\n", name.c_str(), ver);
          return -1;
        }
        int n = i32();
        if (0x100 < n) n = 0x100;
        for (int i = 0; i < n; ++i) {
          Pickup& p = s.recs[i];
          p.active = std::uint8_t(byte());
          p.type = std::int8_t(byte());
          p.x3a = std::int8_t(byte());
          p.pos[0] = f32(), p.pos[1] = f32(), p.pos[2] = f32();
          p.floor = f32();
          p.x32 = std::uint16_t(i16()), p.x34 = std::uint16_t(i16());
          p.below = reinterpret_cast<Pickup*>(std::intptr_t(i32()));  // (an index until resolve)
          p.above = reinterpret_cast<Pickup*>(std::intptr_t(i32()));
          p.flag_id = i16();
          p.flags = byte();
        }
        make_lists(s);
      }
    }
  }
  if (ver > 8) {  // (8013D2F4 on lists 0, 1, 2, 4, 5; with an older version every list is empty)
    for (int t : {0, 1, 2, 4, 5}) resolve(s.list[t], s.count[t]);
  } else {
    for (Pickup*& l : s.list) l = nullptr;
    for (int& c : s.count) c = 0;
  }
  return 1;
}

void studs_taken(Pickup& p, Creature& c, int value);  // 8013DF98
void heart_taken(Creature& c, Pickup& p);             // 8013E8F8

// 8013E190(r, c, list, n, gate): the first pick-up in the list shown, drawn last frame, not gated off (with gate),
// within the creature's box grown by r and its ellipsoid (r + radius across, r + +0x1F0 up); it is unlinked from
// its stack and its place kept (+0x0C).
Pickup* touched(float r, const Creature& c, Pickup* list, int n, int gate) {
  if (!list) return nullptr;
  const float hy = c.box_h;  // +0x1F0
  for (int i = 0; i < n; ++i) {
    Pickup& p = list[i];
    if (!p.active || !p.drawn) continue;
    if (gate && p.flag_id != -1 && !g_flags[p.flag_id & 0x7F]) continue;
    if (!(p.pos[0] < c.box_max[0] + r && c.box_min[0] - r < p.pos[0] && p.pos[2] < c.box_max[2] + r &&
          c.box_min[2] - r < p.pos[2] && p.pos[1] < c.box_max[1] + r && c.box_min[1] - r < p.pos[1]))
      continue;
    if (!in_ellipsoid(r, r, c.box_r, hy, p.pos, c.mid)) continue;
    for (int k = 0; k < 3; ++k) p.taken_at[k] = p.pos[k];
    if (p.above) p.above->below = p.below;
    if (p.below) p.below->above = p.above;
    return &p;
  }
  return nullptr;
}

// 8013E34C: the first pick-up the creature touches, by type, then the 64 others (type 0's reach, not gated).
void take(Creature& c) {
  const LevelWorld* w = CurrentWorld();
  PickupSet* s = g_set.get();
  if (!w || !s) return;  // (world +0x710: 0)
  for (int t = 0; t < 6; ++t) {
    Pickup* p = touched(g_types[t].reach, c, s->list[t], s->count[t], g_types[t].flags & 1);
    if (!p) continue;
    const int type = p->type;
    static const bool trace = std::getenv("LSW_TRACE_PICKUPS") != nullptr;  // (not in the original)
    if (trace)
      std::fprintf(stderr, "[pickups] mode frame %d: player %d takes type %d at (%.2f %.2f %.2f)\n", g_mode_frames, c.player, type, p->pos[0],
                   p->pos[1], p->pos[2]);
    if (type == 4) heart_taken(c, *p);
    else if (type < 5) {
      if (0 <= type && type < 3) studs_taken(*p, c, g_types[type].value);
    } else if (type == 5) {
      HudMinikitPickup(*w, p->pos);  // 8014165C
      // (800AC020: sustain = fade = 0, no rumble)
    }
    p->active = 0;
    return;
  }
  if (Pickup* p = touched(g_types[0].reach, c, s->dyn, 0x40, 0)) {
    p->active = 0;
    studs_taken(*p, c, g_types[p->type].value);
  }
}

// 8013E4DC(w, list, n): a list's pick-ups for this frame.
void update_list(const LevelWorld& w, Pickup* list, int n, float dt) {
  if (!list) return;
  // The minikits' beacon: DAT_80408F00 at -0.1 (no wipe), the list's first a minikit and
  // the extra 801D59D6 on, every 0.2 s for 0.1 s (803E04B0).
  bool beacon = false;
  if (WipeValue() == -0.1f && list[0].type == 5 && gc::InitMemory() && gc::load<std::uint8_t>(0x801D59D6u) != 0) {
    beacon = std::fmod(g_mode_clock, 0.2f) < 0.1f;  // 8000B2C4(803E04B0, 0.2) < DAT_801AED70
  }
  float blue_rate = 0.0f;  // DAT_801AED60
  const Pickup* nearest_kit = nullptr;
  float nearest = 100000.0f;  // DAT_801AED64
  const float* eye = GameCamera().mtx[3];  // 803E01F4
  for (int i = 0; i < n; ++i) {
    Pickup& p = list[i];
    if (!p.active) {
      if (0.0f < p.respawn) {
        p.respawn -= dt;
        if (p.respawn <= 0.0f) p.active = 1;
      }
      continue;
    }
    if (beacon) {  // 8013F050: a "#" (DAT_801AEDA8) at 0.2 above it, white, shown for a frame (flags 0x83)
      const float at[3] = {p.pos[0], p.pos[1] + 0.2f, p.pos[2]};
      HudFlyerArgs().style = 4;  // DAT_80409488
      HudFlyerAdd(0.4f, 0.0f, 0.0f, "#", at, nullptr, 0xFF, 0xFF, 0xFF, 0x83);
    }
    if (gated_off(p)) continue;
    int blue = -1;
    if (p.type == 2) blue_rate = 30.0f * 0.5f, blue = 0x39;  // DAT_80409A30 x DAT_801AED74; world +0x1B8's entry 0x39
    if (p.flags & 2) {  // timed: blinks (frame counter 803E04B4 % 6 < 3) for its last 2 s, then gone
      if (p.timer <= 2.0f) {  // DAT_801AED78
        if (0.0f < p.timer) {
          if (g_mode_frames % 6 < 3) p.flags |= 4;
          else p.flags &= 0xFB;
          if (blue != -1) blue_rate *= 0.5f;
        } else {
          p.active = 0;
        }
      }
      p.timer -= dt;
    }
    if (p.drawn) {
      if ((p.flags & 0x10) && (p.flags & 1)) {  // bobs: sin(angle + i x (45 + i) x 65536 / 360) x 0.02 (DAT_80409A34 / A38)
        const int step = ((45 + i) * 0x10000) / 0x168;
        p.pos[1] = float(double(NuSin(std::uint32_t(int(p.angle) + i * step))) * 0.02 + double(p.base_y));
      }
      if (p.flags & 8) p.angle = std::uint16_t(int(dt * 16384.0f + float(int(p.angle))));  // DAT_801AED88
      if ((g_types[p.type].flags & 0x20) && (p.flags & 1))  // minikits: effect 0x10, 25 a second
        EffectParticles(LevelEffects(w), 0x10, p.pos, EffectCountPerFrame(25.0f, dt), nullptr);  // 80095A44
      if (blue != -1) {
        const int k = EffectCountPerFrame(blue_rate, dt);  // 800957E0
        if (0 < k) EffectTrail(LevelEffects(w), blue, p.pos, k, 0, 0);  // 80063E40
      }
    }
    if (p.active && p.type == 5) {
      const float d = (p.pos[0] - eye[0]) * (p.pos[0] - eye[0]) + (p.pos[1] - eye[1]) * (p.pos[1] - eye[1]) +
                      (p.pos[2] - eye[2]) * (p.pos[2] - eye[2]);  // 8000CD08
      if (d < nearest) nearest = d, nearest_kit = &p;
    }
  }
  if (nearest_kit) SfxPlayName("MK-Loop", nearest_kit->pos);  // 8006DCD4 (the nearest minikit)
}

// 8013EA90(w, list, n): a list's pick-ups within DAT_80409A08 across of the camera, shown, in a seen room,
// not gated off; the type's special at the pick-up (hearts turned about y, minikits about y and rocked about x);
// a shadow under those that stand on nothing within 5.
void draw_list(const LevelWorld& w, Pickup* list, int n) {
  if (!list || n == 0) return;
  const float far2 = g_draw_range * g_draw_range;
  const float* eye = GameCamera().mtx[3];  // 803E01F4 / 803E01FC
  float m[4][4];
  std::memset(m, 0, sizeof m);
  m[0][0] = m[1][1] = m[2][2] = m[3][3] = 1.0f;  // 8000DDD0(m, 0)
  for (int i = 0; i < n; ++i) {
    Pickup& p = list[i];
    // (DAT_80408EA8, a debug switch: off.)
    if (!p.active || !room_seen(p.room) || !(p.flags & 4) || gated_off(p)) continue;
    const NuSpecial& sp = w.specials[g_types[p.type].special];  // +0x24
    if (!NuSpecialExists(&sp)) return;
    const float d2 = (eye[0] - p.pos[0]) * (eye[0] - p.pos[0]) + (eye[2] - p.pos[2]) * (eye[2] - p.pos[2]);
    if (!(d2 < far2)) continue;
    m[3][0] = p.pos[0], m[3][1] = p.pos[1], m[3][2] = p.pos[2];
    if (p.type == 5) {
      const int rx = int(NuSin(std::uint32_t(p.angle) << 1) * 1820.0f);  // DAT_801AEDAC
      std::memset(m, 0, sizeof m);  // 8000DD40: m = RotX
      const float c = NuCos(std::uint32_t(rx) & 0xFFFF), sn = NuSin(std::uint32_t(rx) & 0xFFFF);
      m[0][0] = 1.0f, m[1][1] = c, m[1][2] = sn, m[2][1] = -sn, m[2][2] = c, m[3][3] = 1.0f;
      NuMtxRotateY(m, p.angle);  // 8000E3C0
      m[3][0] += p.pos[0], m[3][1] += p.pos[1], m[3][2] += p.pos[2];  // 8000DEF0
    } else if (p.type == 4) {
      const float c = NuCos(p.angle), sn = NuSin(p.angle);  // 8000DDD0: m = RotY
      std::memset(m, 0, sizeof m);
      m[0][0] = c, m[0][2] = -sn, m[1][1] = 1.0f, m[2][0] = sn, m[2][2] = c, m[3][3] = 1.0f;
      m[3][0] += p.pos[0], m[3][1] += p.pos[1], m[3][2] += p.pos[2];
    }
    p.drawn = std::uint8_t(NuSpecialDraw(sp, m));  // 80013070
    if (!p.below && d2 < 25.0f) {  // DAT_801AEDB0
      // The shadow (80027C58): at the floor (+0x20) + 0.005 (DAT_8040904C), radius the minikit's x extent
      // (type 5 +0x14, 801E16FC) or 0.045 (DAT_801AEDC0), alpha the level's shadow byte (entry +0x42) x
      // (1 - d2 / 25) (DAT_801AEDB4 = 1). (+0x32 / +0x34, the floor's angles, are passed and not read.)
      float at[3] = {p.pos[0], p.floor + 0.005f, p.pos[2]};
      const float r = p.type == 5 ? g_types[5].x14 : 0.045f;
      const float k = 1.0f - d2 / 25.0f;
      const int alpha = int(float(w.entry ? w.entry->raw[0x42] : 0) * k);
      NuShadowAdd(r, at, alpha);
    }
  }
}

void studs_taken(Pickup& p, Creature& c, int value) {  // 8013DF98
  if (c.player == -1) {
    c.ai.x140 += value;
    return;
  }
  if (p.type == 2) {}  // (800AC020: sustain = fade = 0, no rumble)
  SfxPlayName(p.type == 2 ? "PickupCoinB" : "PickupCoin", p.pos);  // 8006DCD4
  const LevelWorld* w = CurrentWorld();
  float to[3];
  float s1;
  if (w && w->area == 0x15) {
    to[0] = c.player < 2 ? HudPlayerTargetX(c.player) : 0.0f;  // DAT_80409518[player], else DAT_801AED4C
    to[1] = 0.745f;  // DAT_804094D0
    s1 = 0.5f;       // DAT_80409504
    HudStudsTimerSet(1.0f + 1.0f);  // DAT_8040B0D0 = DAT_80409A0C + DAT_801AED50
  } else {
    to[0] = (&c == g_players[1]) ? 0.65f : -0.65f;  // DAT_804094AC
    to[1] = 0.745f + 0.045f;  // DAT_804094D0 + DAT_804094B0
    HudBarTimerSet(1.0f + 1.0f);  // DAT_8040B1C4 = DAT_80409A0C + DAT_801AED50
    s1 = 0.35f;  // DAT_804094B8
  }
  to[2] = 1.0f;  // DAT_801AED50
  const int sp = g_types[p.type].special;
  if (sp != -1 && w && w->specials[sp].inst) {
    HudFlyerArgs().player = c.player;  // DAT_80409490
    HudFlyerArgs().special = sp;       // DAT_8040948C
    HudFlyerArgs().value = value;      // DAT_80409494
    HudFlyer* f = HudFlyerAdd(1.0f, s1, 1.0f, nullptr, p.pos, to, 0, 0, 0, 0x12D);  // DAT_80409A0C
    if (f && w->area == 0x15) f->x93 = 5;
  }
}

// 8000C844 / 8000C8BC: v turned about x / y (o may be v), as blasts.cpp's.
void rot_x(float o[3], const float v[3], std::uint32_t a) {
  const double cs = NuCos(a), sn = NuSin(a);
  const float y = v[1], z = v[2];
  o[0] = v[0];
  o[1] = static_cast<float>(y * cs - static_cast<double>(static_cast<float>(z * sn)));
  o[2] = static_cast<float>(y * sn + static_cast<double>(static_cast<float>(z * cs)));
}
void rot_y(float o[3], const float v[3], std::uint32_t a) {
  const double cs = NuCos(a), sn = NuSin(a);
  const float x = v[0], z = v[2];
  o[0] = static_cast<float>(x * cs + static_cast<double>(static_cast<float>(z * sn)));
  o[1] = v[1];
  o[2] = static_cast<float>(z * cs - static_cast<double>(static_cast<float>(x * sn)));
}

void heart_taken(Creature& c, Pickup& p) {  // 8013E8F8
  if (0 < c.x1085 && int(c.x1085) < int(c.x1084)) ++c.x1085;
  if (c.ai.x7d7 < 4) ++c.ai.x7d7;
  // Outside a vehicle area (DAT_8040AFB8): effect 0xD at it. In one: effect 0xE, 15 particles (80095A44) moving at
  // half c's velocity (8000CA1C, DAT_801AED9C); outside area 10, with AI +0x730 (the sock speed) != 0 and a sock
  // record (+0x601 != -1), the sock's direction instead: (1, 0, 0) turned by +0x624 about x and +0x626 about y,
  // its dot with that half velocity, 0, +0x730 x AI +0x708, turned the same way.
  if (const LevelWorld* w = CurrentWorld()) {
    if (!AreaFlag1()) {
      EffectAt(LevelEffects(*w), 0xD, p.pos);  // 800958F8
    } else {
      float v[3] = {c.vel[0] * 0.5f, c.vel[1] * 0.5f, c.vel[2] * 0.5f};
      // (+0x600: the creature's own sock record; +0x624 / +0x626 its angles.)
      const std::uint32_t rec = SockTrackOf(SockKeyOf(c.player, c.index)).rec;
      if (w->area != 10 && c.ai.x730 != 0.0f && rec && gc::load<std::int8_t>(rec + 1) != -1) {  // DAT_801AEDA0
        const std::uint32_t ax = gc::load<std::uint16_t>(rec + 0x24), ay = gc::load<std::uint16_t>(rec + 0x26);
        static const float kX[3] = {1.0f, 0.0f, 0.0f};  // DAT_801D5970
        float dir[3];
        rot_x(dir, kX, ax);   // 8000C844
        rot_y(dir, dir, ay);  // 8000C8BC
        float a[3] = {v[0] * dir[0] + v[1] * dir[1] + v[2] * dir[2], 0.0f, c.ai.x730 * c.ai.x708};  // 8000CA78
        rot_x(a, a, ax);
        rot_y(v, a, ay);
        static const bool trace = std::getenv("LSW_TRACE_HEART_PARTICLES") != nullptr;  // (not in the original)
        if (trace)
          std::fprintf(stderr, "[pickups] heart particles along sock %d: angles %04X %04X, velocity (%.2f %.2f %.2f)\n",
                       gc::load<std::int8_t>(rec + 1), ax, ay, v[0], v[1], v[2]);
      }
      EffectParticles(LevelEffects(*w), 0xE, p.pos, 15, v);  // 80095A44
    }
  }
  SfxPlayName("PickupHeart", p.pos);  // 8006DCD4
  // (800AC020: sustain = fade = 0, no rumble)
}


// DAT_8040AFD8[2]: + 0.1 per stud thrown for a player (8013CBAC); no reader of it in these parts.
float g_thrown_share[2] = {};
float g_drop_cooldown = 0.0f;  // DAT_80409A2C (set to 0.1 only with DAT_80408FE0, the attract demo: 0 here)

int part_type(const Part& p) { return p.special_id == 0xDC ? 0 : p.special_id == 0xE0 ? 1 : 2; }

// 8013C7F0 (hit the ground): a coin-drop sound by speed (volume NuCos((1.5 - min(|v|, 1.5)) / 1.5 x 16384)).
void stud_hit_ground(Part& p) {
  if (g_drop_cooldown <= 0.0f) {  // DAT_801AECA0
    const float v = std::sqrt(p.vel[0] * p.vel[0] + p.vel[1] * p.vel[1] + p.vel[2] * p.vel[2]);  // 8000CB50
    if (0.0f < v) {
      const float s = v < 1.5f ? v : 1.5f;  // DAT_801AECA4
      const float vol = NuCos(std::uint32_t(int((1.5f - s) / 1.5f * 16384.0f)));  // 8000B144 (DAT_801AECA8)
      SfxPlayNameVol(vol, p.special_id == 0xDC ? "CoinDropS" : "CoinDropG", p.m[3]);  // 8006DD1C(.., +0x30)
    }
  }
}

// 8013C8E8 (evicted while drawn): its studs go to a player (one of the two at random).
void stud_evicted(Part& p) {
  if (!(p.state & 0x400000u)) return;
  Creature* a = g_players[0] && (g_players[0]->f20c & 0x1000000u) ? g_players[0] : nullptr;
  Creature* b = g_players[1] && (g_players[1]->f20c & 0x1000000u) ? g_players[1] : nullptr;
  Creature* c = a ? (b ? g_players[int(GameRand()) >> 15] : a) : b;
  if (c) PickupStudsTakenAt(p.m[3], part_type(p), *c);
}

// 8013CA3C (stopped): the next dynamic pick-up record takes its place (timed, shown, turning, bobbing), and the
// part goes.
void stud_stopped(Part& p) {
  PickupSet* s = g_set.get();
  const LevelWorld* w = CurrentWorld();
  if (!s || !w) return;  // (world +0x710)
  Pickup& d = s->dyn[s->dyn_next];
  if (32 <= ++s->dyn_next) s->dyn_next = 0;  // DAT_80408888
  d.active = 1;
  d.type = std::int8_t(part_type(p));
  d.x3a = 0;
  d.x3d = 0;
  d.x3b = 0;
  d.angle = 0;
  for (int k = 0; k < 3; ++k) d.pos[k] = d.taken_at[k] = p.m[3][k];
  d.drawn = 1;
  d.x34 = 0;
  d.floor = d.pos[1] - g_types[d.type].x14;
  d.flag_id = -1;
  d.x32 = 0;
  d.room = (w->scene && w->scene->has_portals) ? std::uint8_t(NuPortalRoomOfPoint(w->scene->portals, d.pos)) : 0xFF;
  d.flags = 0x1E;
  d.base_y = d.pos[1];
  d.above = nullptr;
  d.timer = 5.0f;  // DAT_801AECB0
  d.below = nullptr;
  p.state &= 0x7FFFFFFFu;
  static const bool trace = std::getenv("LSW_TRACE_PICKUPS") != nullptr;  // (not in the original)
  if (trace)
    std::fprintf(stderr, "[pickups] thrown type %d rests at (%.2f %.2f %.2f)\n", d.type, d.pos[0], d.pos[1], d.pos[2]);
}

// 8013F4CC (blue studs, every frame): a sparkle trail (effect 0x39) while drawn.
void blue_sparkle(Part& p) {
  if (!(p.state & 0x400000u)) return;
  const LevelWorld* w = CurrentWorld();
  if (!w) return;
  const int n = EffectCountPerFrame(30.0f, g_frame_dt);  // 800957E0 (DAT_80409A30)
  if (0 < n) EffectTrail(LevelEffects(*w), 0x39, p.m[3], n, 0, 0);  // 80063E40
}

// 8013F1B0 (a heart stopped): it lives 5 s (2.5 for a non-heart).
void heart_stopped(Part& p) {
  p.life = 5.0f;  // DAT_801AEDE8
  if (p.special_id != 0xE8) p.life = 5.0f * 0.5f;
}

// 8013F1DC (draw filter): blinking (hidden on 3 of each 6 mode frames) in its last 2 s (1 for a non-heart).
int heart_filter(Part& p) {
  if (0.0f < p.life && 2 < g_mode_frames % 6) {
    float t = 2.0f;  // DAT_801AEDF4
    if (p.special_id != 0xE8) t = 2.0f * 0.5f;
    if (p.life < t) return 0;
  }
  return 1;
}

// 8013F304 (a heart, every frame): it turns about y at 16384 / s.
void heart_turn(Part& p) {
  const float pos[3] = {p.m[3][0], p.m[3][1], p.m[3][2]};
  const std::uint32_t a = std::uint32_t(int(g_frame_dt * 16384.0f + float(int(p.ang_y))));  // DAT_801AEE18
  p.ang_y = std::uint16_t(a);
  const float c = NuCos(a & 0xFFFF), s = NuSin(a & 0xFFFF);  // 8000DDD0: m = RotY
  const float m[4][4] = {{c, 0, -s, 0}, {0, 1, 0, 0}, {s, 0, c, 0}, {0, 0, 0, 1}};
  for (int i = 0; i < 4; ++i)
    for (int k = 0; k < 4; ++k) p.m[i][k] = m[i][k];
  // In area 0xD (the space battles: world +0x19C) the heart is turned by the camera record's matrix too:
  // 8000EFE0(m, m, 803E0158), the 3x3 parts multiplied in place (rows' 4th words and row 3 as 8000EFE0 leaves them).
  const LevelWorld* w = CurrentWorld();
  if (w && w->area == 0xD) {
    float cm[4][4];
    GameCameraRecordMatrix(cm);
    float t[3][3];
    for (int r = 0; r < 3; ++r)
      for (int k = 0; k < 3; ++k) t[r][k] = p.m[r][0] * cm[0][k] + p.m[r][1] * cm[1][k] + p.m[r][2] * cm[2][k];
    for (int r = 0; r < 3; ++r)
      for (int k = 0; k < 3; ++k) p.m[r][k] = t[r][k];
    p.m[3][0] = p.m[3][1] = p.m[3][2] = 0.0f;  // (DAT_8018F1EC)
    p.m[3][3] = 1.0f;                            // (DAT_8018F1F0)
  }
  for (int k = 0; k < 3; ++k) p.m[3][k] = pos[k];  // 8000DEF0
}

float g_piece_cooldown = 0.0f;  // DAT_80409A28
}  // namespace

void PartLifeStop(Part& p) { heart_stopped(p); }          // 8013F1B0
int PartLifeBlink(Part& p) { return heart_filter(p); }    // 8013F1DC

// 8013F24C: outside area 10, with the cooldown run out and the part moving: "LegoSingle" at it, volume
// NuCos((1 - min(|v|, 1)) x 16384) (DAT_801AEDFC / EE00 / EE04), and the cooldown = 0.1 (DAT_801AEE08).
void PartPieceLand(Part& p) {
  const LevelWorld* w = CurrentWorld();
  if (w && w->area == 10) return;  // (world +0x19C)
  if (0.0f < g_piece_cooldown) return;
  const float v = std::sqrt(p.vel[0] * p.vel[0] + p.vel[1] * p.vel[1] + p.vel[2] * p.vel[2]);  // 8000CB50
  if (!(0.0f < v)) return;
  const float s = v < 1.0f ? v : 1.0f;
  const float vol = NuCos(std::uint32_t(int((1.0f - s) * 16384.0f)));  // 8000B144
  SfxPlayNameVol(vol, "LegoSingle", p.m[3]);  // 8006DD1C(.., +0x30)
  g_piece_cooldown = 0.1f;
}

void PickupsThrownShareReset() { g_thrown_share[0] = g_thrown_share[1] = 0.0f; }  // 8009FB78

void PickupsCooldownsTick(float dt) {  // 8009FB78 after 8007373C (DAT_8019EB10 = 0.0)
  if (0.0f < g_piece_cooldown) g_piece_cooldown -= dt;  // DAT_80409A28
  if (0.0f < g_drop_cooldown) g_drop_cooldown -= dt;    // DAT_80409A2C
}

void PickupsLoad(LevelWorld& w) {  // 8013EF38 (world +0x710 = 0)
  g_set = std::make_unique<PickupSet>();  // (+0x714 / +0x718 carved from the level arena, +0x750 = 0)
  load_cns(w, *g_set);
  if (std::getenv("LSW_TRACE_PICKUPS"))  // (not in the original)
    std::fprintf(stderr, "[pickups] %s.cns: %d (silver %d, gold %d, blue %d, hearts %d, minikits %d)\n", w.base.c_str(),
                 g_set->total, g_set->count[0], g_set->count[1], g_set->count[2], g_set->count[4], g_set->count[5]);
}

void PickupsModeStart(LevelWorld& w) {  // 8013DB18
  PickupSet* s = g_set.get();
  if (!s) return;
  for (PickupType& t : g_types) {
    if (t.h == 0.0f && t.special != -1 && NuSpecialExists(&w.specials[t.special])) {
      float lo[3], hi[3];
      NuSpecialBox(w.specials[t.special], lo, hi);  // 80013618
      t.h = hi[1] - lo[1];
      t.x14 = hi[0];
    }
    t.h2 = t.h + t.h, t.half = t.h * 0.5f, t.reach = t.h * t.k;  // DAT_801AECE8
  }
  for (int t = 0; t < 6; ++t) {
    Pickup* l = s->list[t];
    for (int i = 0; l && i < s->count[t]; ++i) {
      Pickup& p = l[i];
      p.active = 1;
      p.angle = std::uint16_t(GameRand());  // 800B9ED4
      p.drawn = 0;
      p.room = (w.scene && w.scene->has_portals) ? std::uint8_t(NuPortalRoomOfPoint(w.scene->portals, p.pos)) : 0xFF;
    }
  }
  for (Pickup& p : s->dyn) p = Pickup{}, p.type = 0;  // (0x1000 bytes of 0)
  for (Creature* c : g_players)
    if (c) c->ai.x144 = 1.0f;  // DAT_801AECEC
  if (LevelState* st = level_state(w)) {
    const int sum = s->count[0] + s->count[1] + s->count[2] + s->count[3] + s->count[4];
    for (int u = 0; u < s->count[5]; ++u)
      if ((st->kits >> u) & 1) st->taken[(u + sum) >> 6] |= std::uint64_t(1) << ((u + sum) & 63);
    for (int i = 0; i < s->total; ++i)
      if ((st->taken[i >> 6] >> (i & 63)) & 1) s->recs[i].active = 0;
  }
  // 8013D9FC(w, 0): each pick-up not kept at its height (flag 1) rests at the floor + half its type's height.
  for (int t = 0; t < 6; ++t) {
    Pickup* l = s->list[t];
    for (int i = 0; l && i < s->count[t]; ++i) {
      Pickup& p = l[i];
      if (!(p.flags & 1)) p.pos[1] = p.floor + g_types[p.type].half;
      p.base_y = p.pos[1];
    }
  }
}

void PickupsStore(const LevelWorld& w) {  // 8013DE58
  PickupSet* s = g_set.get();
  LevelState* st = level_state(w);
  if (!s || !st) return;
  for (std::uint64_t& t : st->taken) t = 0;  // (80155D54(+0x50, 0, 0x20); the record's other parts kept)
  st->kits = 0;                               // (+0x70)
  for (int i = 0; i < s->total; ++i)
    if (!s->recs[i].active) st->taken[i >> 6] |= std::uint64_t(1) << (i & 63);
  for (int u = 0; s->list[5] && u < s->count[5]; ++u)
    if (!s->list[5][u].active) st->kits |= std::uint16_t(1u << (u & 0x3F));
}

LevelState* LevelStateOf(const LevelWorld& w) { return level_state(w); }
void LevelStatesClear() {  // 800C910C: 80155D54(803EB190, 0, 0x2130) (+ its 0xFF tables, not kept)
  for (LevelState& s : g_states) s = LevelState{};
}
void LevelStateVisit(const LevelWorld& w) {  // 800CB8F0: world +0x1B4 +0x1D0 |= 0x80000000
  if (LevelState* s = level_state(w)) s->visited = true;
}
bool LevelStateVisited(int i) { return i >= 0 && i < 0x12 && g_states[i].visited; }
std::uint16_t PickupsLevelKits(int i) { return i >= 0 && i < 0x12 ? g_states[i].kits : 0; }

int CurrentAreaId();
void PickupsWorldStart(const LevelWorld& w) {  // 8013C620
  if (w.no_pickups) return;
  if (PickupSet* s = g_set.get())
    for (int t = 0; t < 6; ++t)
      for (int i = 0; i < s->count[t] && s->list[t]; ++i) {
        Pickup& p = s->list[t][i];
        p.active = 1;
        p.flags |= 0x1C;
        p.respawn = 0.0f;  // DAT_801AEC5C
      }
  g_draw_range = CurrentAreaId() == 3 ? 128.0f : 16.0f;  // DAT_801AEC60 / DAT_801AEC64
}

void PickupFlagsClear() { std::memset(g_flags, 0, sizeof g_flags); }
void PickupFlagSet(int id) { g_flags[id & 0x7F] = 1; }
bool PickupFlag(int id) { return g_flags[id & 0x7F] != 0; }

void PickupsAppear(int id) {  // 8013F0AC
  PickupSet* s = g_set.get();
  const LevelWorld* w = CurrentWorld();
  float sum[3] = {0.0f, 0.0f, 0.0f};  // DAT_801AEDE0
  float n = 0.0f;
  for (int i = 0; s && w && s->list[5] && i < s->count[5]; ++i) {  // (world +0x730 / +0x748)
    const Pickup& p = s->list[5][i];
    if (!p.active || p.flag_id != id) continue;
    n += 1.0f;  // DAT_801AEDE4
    EffectAt(LevelEffects(*w), 0x12, p.pos);
    for (int k = 0; k < 3; ++k) sum[k] += p.pos[k];  // 8000EDD4
  }
  if (0.0f < n) {
    if (1.0f < n)
      for (float& v : sum) v *= 1.0f / n;  // 8000CA1C
    SfxPlayName("MK_Appear", sum);
  }
}

void PickupsUpdate(const LevelWorld& w, float dt) {
  PickupSet* s = g_set.get();
  if (!s) return;
  for (int t : {0, 1, 2, 4, 5}) update_list(w, s->list[t], s->count[t], dt);
  update_list(w, s->dyn, 0x40, dt);
}

void PickupsDraw(const LevelWorld& w) {
  PickupSet* s = g_set.get();
  if (!s) return;
  for (int t : {0, 1, 2, 4}) draw_list(w, s->list[t], s->count[t]);
  static const bool no_rtl = std::getenv("LSW_NO_RTL") != nullptr;  // (not in the original)
  SceneViewDefaultLights();  // 8013FB08
  draw_list(w, s->list[5], s->count[5]);
  if (!no_rtl) RtlSampleAmbient();  // 8013FA74
  draw_list(w, s->dyn, 0x40);
}

void PickupsCountScale(Creature& c, float dt) {  // 8013EFD8
  float& x = c.ai.x144;
  if (1.0f < x) {
    x -= dt * 3.0f;
    if (x < 1.0f) x = 1.0f;
  } else if (x < 1.0f) {
    x += dt * 3.0f;
    if (1.0f < x) x = 1.0f;
  }
}

void CreaturePickups(Creature& c, float dt) {
  if (static const int at = [] { const char* e = std::getenv("LSW_HEART_TEST"); return e ? std::atoi(e) : -1; }();
      at >= 0 && g_mode_frames == at && c.player == 0) {  // test hook (not in the original): player 1 takes a heart here
    Pickup h;
    for (int k = 0; k < 3; ++k) h.pos[k] = c.pos[k];
    h.type = 4;
    heart_taken(c, h);
  }
  PickupsCountScale(c, dt);  // 8013EFD8
  float& x = c.ai.x144;
  if (!(c.f20c & 0x1000000u) || c.dead || c.ai.x7d5 || (c.ai.state == 0x12 && c.ai.x7ca == 2)) {
    x = 1.0f;  // DAT_801A50B8
    return;
  }
  take(c);
}


void PickupStudsTakenAt(const float pos[3], int type, Creature& c) {
  Pickup p;  // (8013DF98 reads only its position and type)
  for (int k = 0; k < 3; ++k) p.pos[k] = pos[k];
  p.type = std::int8_t(type);
  studs_taken(p, c, g_types[type].value);
}

void PickupHeartTakenAt(Creature& c, const float pos[3]) {
  Pickup p;
  for (int k = 0; k < 3; ++k) p.pos[k] = pos[k];
  heart_taken(c, p);
}

int PickupsHeartsForKill() {  // 8013EDCC
  int total = 0, missing = 0;
  for (int i = 0; i < 2; ++i) {  // DAT_801D5338 / 533C
    const Creature* c = g_players[i];
    if (c && std::uint8_t(c->x1084) != 0 && c->dead == 0)
      total += std::uint8_t(c->x1084), missing += int(std::uint8_t(c->x1084)) - int(c->x1085);
  }
  if (0 < missing)
    for (int i = 0; i < PartsCount(); ++i)
      if (const Part* p = PartAt(i); (p->state & 0x80000000u) && p->special_id == 0xE8) --missing;
  const int diff = AIDifficulty();
  missing += (diff < 6 ? 8 : 9) - diff;
  int k = total;
  if (missing <= total) k = missing < 0 ? 0 : missing;
  const LevelWorld* w = CurrentWorld();
  if (w && w->level == 0x49) k *= 2;
  else if (w && w->area == 10) k *= 3;
  if (total == 0) return 0;
  const int r = int(GameRand());
  return r < (k << (AreaFlag1() ? 14 : 16)) / total ? 1 : 0;  // (<< 14 with DAT_8040AFB8)
}

void PickupsSpawn(float scale, float kill_y, int studs, int hearts, const float pos[3], const float* normal,
                  int player, Creature* target, int random) {  // 8013CBAC
  (void)target;  // (the two-player vehicles' branch only)
  std::uint8_t counts[3] = {};
  if (0x7D000 < studs) studs = 0x7D000;
  if (0 < studs) SfxPlayName("CoinsLand", pos);  // 8006DCD4
  if (random == 0) {
    // Greedy from blue down. (PORT GUARD: an amount not in tens would read the table before silver, past t 0.)
    for (int t = 2; 0 < studs && 0 <= t; --t)
      while (0 <= studs - g_types[t].value) studs -= g_types[t].value, ++counts[t];
  } else {
    // (PORT GUARD: below 10 the original retries forever.)
    while (10 <= studs) {
      int t;
      do t = int(GameRand()) / 0x5556;
      while (studs - g_types[t].value < 0);
      ++counts[t];
      studs -= g_types[t].value;
    }
  }
  if (1u < unsigned(player)) player = -1;
  const LevelWorld* w = CurrentWorld();
  static const bool trace = std::getenv("LSW_TRACE_PICKUPS") != nullptr;  // (not in the original)
  if (trace)
    std::fprintf(stderr, "[pickups] mode frame %d: thrown at (%.2f %.2f %.2f): silver %d, gold %d, blue %d, hearts %d\n",
                 g_mode_frames, pos[0], pos[1], pos[2], counts[0], counts[1], counts[2], hearts);
  for (int t = 0; t < 3; ++t) {
    const int sp = g_types[t].special;
    if (sp == -1 || !w || !w->specials[sp].inst || counts[t] == 0) continue;
    for (int i = 0; i < int(counts[t]); ++i) {
      float vel[3];
      PartScatterVelocity(scale, vel, normal);  // 800B8BD4
      PartDesc d;  // 801BB478
      d.pos = pos;
      d.vel = vel;
      d.r = g_types[t].x14;         // 801E15FC
      d.coll_r = g_types[t].reach;  // 801E1618
      d.gravity = -6.0f;            // DAT_801AECC4
      d.special = &w->specials[sp];
      d.x28 = 0;
      d.special_id = sp;
      d.flags = 0x56;
      if (unsigned(sp - 0xE4) < 4) d.flags = 0x256, d.always = blue_sparkle;  // 8013F4CC
      else d.evict = stud_evicted;                                            // 8013C8E8
      d.collide = PartCollideCreatures;  // 800B9164
      d.stop = stud_stopped;             // 8013CA3C
      d.hit_ground = stud_hit_ground;    // 8013C7F0
      d.fade = g_frame_dt;               // DAT_80408E9C
      d.kill_y = kill_y;
      PartAdd(d);  // 80072410
      if (player != -1) g_thrown_share[player] += 0.1f;  // DAT_801AECC8
    }
  }
  for (int i = 0; i < hearts; ++i) {
    float vel[3];
    PartScatterVelocity(scale, vel, normal);
    PartDesc d;
    d.pos = pos;
    d.vel = vel;
    d.r = g_types[4].x14;         // 801E16CC
    d.coll_r = g_types[4].reach;  // 801E16E8
    d.gravity = -6.0f;
    d.special_id = 0xE8;
    d.special = w ? &w->specials[0xE8] : nullptr;
    d.collide = PartCollideCreatures;
    d.alive = heart_turn;     // 8013F304
    d.flags = 0x256;
    d.kill_y = kill_y;
    d.stop = heart_stopped;   // 8013F1B0
    d.filter = heart_filter;  // 8013F1DC
    d.fade = g_frame_dt;
    if (Part* p = PartAdd(d)) p->ang_y = std::uint16_t(GameRand());  // (area 3 with a target: vehicles only)
  }
}

namespace {
std::unique_ptr<PickupSet> g_set_slots[2];
}  // namespace

void PickupsWorldSwitch(int from, int to) {
  if (from >= 0 && from < 2) g_set_slots[from] = std::move(g_set);
  g_set = std::move(g_set_slots[to & 1]);
}
void PickupsWorldReset() { g_set.reset(); }

namespace {
std::uint8_t g_progress_snap[0x210] = {};  // 803EA890
}  // namespace

void ProgressSnapshot() { std::memcpy(g_progress_snap, g_progress, sizeof g_progress_snap); }  // (800C9238)

void ProgressRestoreArea(int area) {  // 800C910C(area, 1)
  LevelStatesClear();
  if (area == -1) return;
  std::memcpy(g_progress + 0x110 + area * 8, g_progress_snap + 0x110 + area * 8, 8);
  HudKitsFoundReset();  // DAT_8040B104 = 0
  const std::uint32_t rec = LevelAreaRecord(area);
  if (!rec) return;
  const int n = gc::load<std::uint8_t>(rec + 0x3A);
  const std::uint32_t list = gc::load<std::uint32_t>(rec);
  for (int i = 0; i < n; ++i) {
    const int lv = gc::load<std::int16_t>(list + std::uint32_t(i) * 2);
    std::memcpy(g_progress + 0x10 + lv * 2, g_progress_snap + 0x10 + lv * 2, 2);
  }
}

Pickup* PickupTypeList(int type, int* count) {
  PickupSet* s = g_set.get();
  if (!s || type < 0 || 6 <= type) { if (count) *count = 0; return nullptr; }
  if (count) *count = s->count[type];
  return s->list[type];
}

}  // namespace lsw
