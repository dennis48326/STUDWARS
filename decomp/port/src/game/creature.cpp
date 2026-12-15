// gameapi creature.c (port). See creature.hpp.
#include "game/blasts.hpp"
#include "game/frame_end.hpp"
#include "game/hints.hpp"
#include "game/aiscript.hpp"
#include "game/creature.hpp"
#include "game/level_cbs.hpp"
#include "game/sfx.hpp"
#include "game/main.hpp"
#include "game/level_doors.hpp"
#include "game/pickups.hpp"
#include "nu2/nudlist.hpp"
#include "game/aisys.hpp"
#include "game/aiaware.hpp"
#include "game/aimove.hpp"
#include "game/apisave.hpp"
#include "game/obstacles.hpp"
#include "game/force.hpp"
#include "game/head_turn.hpp"
#include "game/force_moves.hpp"
#include "game/parts.hpp"
#include "game/force_throw.hpp"
#include "game/terrain.hpp"
#include "game/trails.hpp"
#include "game/shop.hpp"
#include "game/pushers.hpp"
#include "game/socksys.hpp"
#include "nu2/nusfx.hpp"
#include "game/gamemenu.hpp"
#include "game/hub_doors.hpp"
#include "game/music.hpp"
#include "game/options.hpp"

#include "game/camera.hpp"
#include "game/character.hpp"
#include "game/debris.hpp"
#include "game/effects.hpp"
#include "game/emitters.hpp"
#include "game/gamepad.hpp"
#include "game/gc_lib.hpp"
#include "game/gcmem.hpp"
#include "game/hud.hpp"
#include "game/level.hpp"
#include "nu2/gcutscn.hpp"
#include "game/minicut.hpp"
#include "lsw/port.hpp"
#include "nu2/nuanim.hpp"
#include "nu2/ngc_shadow.hpp"
#include "nu2/nugscn.hpp"
#include "nu2/nuhgobj.hpp"
#include "nu2/numath.hpp"
#include "nu2/nupad.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace lsw {

Creature* g_players[8] = {};
const Creature* g_death_cut_player = nullptr;  // DAT_8040B1B8 (800D3054: the player whose death cut plays)
int g_player_count = 0;

namespace {

void creature_box(Creature& c, float dt);  // 800D3814 (below)
void idle_reset(Creature& c, int n);
// 80094FA0: +0x230 = the horizontal speed sqrt(vx^2 + vz^2); +0x22C = the full speed (only when vy != 0, else the
// horizontal one), or with no horizontal motion (vx = vz = 0 exactly) +0x230 0 and +0x22C |vy| (8000ED40).
void CreatureSpeeds(Creature& c) {
  if (c.vel[0] == 0.0f && c.vel[2] == 0.0f) {  // (DAT_8019DFA8: 0)
    c.hspeed = 0.0f;
    c.speed = std::fabs(c.vel[1]);
    return;
  }
  const float h2 = c.vel[0] * c.vel[0] + c.vel[2] * c.vel[2];
  c.hspeed = std::sqrt(h2);  // 8000ECA4
  c.speed = c.vel[1] != 0.0f ? std::sqrt(c.vel[1] * c.vel[1] + h2) : c.hspeed;
}  // 800ABEB0 (below)
float anim_left(const Creature& c, int idx, float t);  // 80092E18 mode 0 (below)

Creature g_creatures[kCreatureMax];  // world +0x2E0's records
int g_count = 0;                     // DAT_8040B058: last used index + 1

float g_start_pos[8][3];             // 803E8284 (pointers to the level's +0x68 or spline points)
std::uint16_t g_start_ang[8];        // 803E82A4

const float* start_pos(int i) { return g_start_pos[i & 7]; }

Creature* alloc() {  // 800D04BC -> 800950D0
  for (int i = 0; i < kCreatureMax; ++i) {
    Creature& c = g_creatures[i];
    if (c.f20c & 0x80000000u) continue;
    c = Creature{};
    c.f20c = 0x80080000u;
    c.index = i;
    c.own_bit = 1ull << i;   // +0x1F8 (8015AA00(0, 1, +0x291))
    c.script.creature = &c;  // (record +0x50)
    c.mode = 2;          // +0x107E
    c.scale = 1.0f;      // +0xB8 (DAT_801A501C)
    c.layers = 1;        // +0x1060
    g_count = 0;
    for (int k = 0; k < kCreatureMax; ++k)
      if (g_creatures[k].f20c & 0x80000000u) g_count = k + 1;
    return &c;
  }
  return nullptr;
}

// The list record's floats (record +0xC = f[0]): +0xC blend in, +0x10 blend out, +0x14 speed, +0x18 its
// reference speed, +0x1C a speed limit.
float rec_f(const CharSlot& s, int idx, int k) { return s.anims[idx]->f[k]; }
bool has(const CharSlot& s, int idx) { return idx >= 0 && idx < kCharAnims && s.data[idx] && s.anims[idx]; }

// DAT_80408DE4: 80093654's re-blend rule runs only at 1; GameInit sets 2.
constexpr int kBlendRule = 2;

// 80093428: anim idx's time t advanced by one update; flag bits into a.flags when report.
float anim_advance(float t, float step, float speed, float back, const CharSlot& s, AnimState& a, int idx,
                   bool report, std::uint8_t* rev, bool backward) {
  float spd = rec_f(s, idx, 2);
  if (0.0f < rec_f(s, idx, 3)) {  // scaled by speed / the reference speed, limited by +0x1C
    const float lim = rec_f(s, idx, 4);
    spd = rec_f(s, idx, 2) * (speed / rec_f(s, idx, 3));
    if (0.0f <= spd) {
      if (0.0f < lim && lim < spd) spd = lim;
    } else if (lim < 0.0f && spd < lim) {
      spd = lim;
    }
  }
  const float f = *rev == 0 ? step / 30.0f : -(step * back) / 30.0f;  // 8019DF7C
  const float d = spd * f;
  float nt = t + d;
  const float len = NuAnimLength(*s.data[idx]);
  const bool loop = (s.anims[idx]->flags & 2) != 0;
  bool wrapped = false;
  if (0.0f <= d) {
    if (nt > len) {
      if (!loop) {
        nt = len;
        if (report) a.flags |= 1;
      } else {
        if (1.0f < len) {  // 8019DF80
          while (len < nt) nt -= len - 1.0f;
        } else {
          nt = 1.0f;
        }
        if (report) a.flags |= 2;
        wrapped = true;
      }
    }
  } else {
    if (report) a.flags |= 8;
    if (nt < 1.0f) {
      if (!loop) {
        nt = 1.0f;
        if (report) a.flags |= 1;
      } else {
        if (1.0f < len) {
          while (nt < 1.0f) nt += len - 1.0f;
        } else {
          nt = 1.0f;
        }
        if (report) a.flags |= 2;
        wrapped = true;
      }
    }
  }
  if (wrapped) {  // a wrap flips direction for ping-pong anims (flag 0x80)
    if (*rev == 0) {
      if (backward && (s.anims[idx]->flags & 0x80)) *rev = 1;
    } else if (!backward) {
      *rev = 0;
    }
  }
  return nt;
}

// The Force push-back source (the AI script word SetForceBack, 8013C0C4 -> 80103F70 / 80103F64): the creature
// others are pushed away from (DAT_8040973C; none at each mode start, 800B44EC -> 80103F64) and its radius
// (DAT_8040A720; its square DAT_8040A724 is kept but 800F77A4 doesn't read it).
Creature* g_force_back = nullptr;
float g_force_back_r = 0.0f;

}  // namespace

void AnimStateInit(AnimState& a, int idx) {  // 80095558
  a.rev_to = 0;
  a.cur = a.want = a.last = std::int16_t(idx);
  a.time = a.prev = a.to_time = 1.0f;
  a.flags = 4;
  a.x52 = -1;
  a.blending = 0;
  a.rev = a.rev_from = 0;
}

// 800955A8(slot, state): with a slot and the wanted anim (+0x46) present (slot +0xC + 4 x want), time = 1 + random x
// (length - 1) (8000C038, 800215F0, DAT_8019DFB4 = 1): a random point in the anim.
void AnimStateRandomTime(AnimState& a, const CharSlot* s) {
  if (!s || a.want < 0 || a.want >= kCharAnims) return;
  const NuAnim* an = s->data[a.want];
  if (!an) return;
  const float r = ScriptRand01();
  a.time = r * (NuAnimLength(*an) - 1.0f) + 1.0f;
}

void AnimStateUpdate(AnimState& a, const CharSlot& s, float step, float speed, float dt, float back) {  // 80093654
  const bool backward = speed < 0.0f;
  if (backward) speed = -speed;
  (void)dt;
  const std::uint8_t old = a.flags;
  a.flags = 0;
  a.prev = a.blending ? a.to_time : a.time;
  if (step == 0.0f) {
    a.flags |= 0x20;
    return;
  }
  if (a.x52 != -1) {
    // The second set (80093654's tail): with both anims loaded, +0x46's time (+0x10, unreported, +0x4C) and +0x52's
    // (+0x14, reported, +0x4D) run (80093428; its extra arguments are not read). No blend or cut logic.
    if (!has(s, a.want) || !has(s, a.x52)) return;
    a.from_time = anim_advance(a.from_time, step, speed, back, s, a, a.want, false, &a.rev_from, backward);
    a.to_time = anim_advance(a.to_time, step, speed, back, s, a, a.x52, true, &a.rev_to, backward);
    return;
  }
  const int w = a.want;
  // A start from an anim's beginning (backward ping-pong anims: from their end).
  auto start = [&](int idx, std::uint8_t* rev, float* t) {
    if (backward && has(s, idx) && (s.anims[idx]->flags & 0x80)) {
      *rev = 1;
      *t = NuAnimLength(*s.data[idx]);
    } else {
      *rev = 0;
      *t = 1.0f;  // (8019DF88)
    }
  };
  auto cut = [&]() {  // LAB_80093AD4: the anim asked for at once
    a.cur = std::int16_t(w);
    start(w, &a.rev, &a.time);
    a.blending = 0;
    a.prev = a.time;
  };
  bool setup = false;   // LAB_800938D4
  bool reblend = false;  // (bVar5: a blend restarted mid-blend keeps +0x10)
  std::uint8_t rev_keep = 0;
  if (!a.blending) {
    const bool restart = (old & 0x80) && w == a.cur && has(s, w) && 0.0f < rec_f(s, w, 0) && 0.0f < rec_f(s, w, 1);
    if (w != a.last || restart) {
      setup = true;
    } else {
      a.cur = std::int16_t(w);
      a.blending = 0;
    }
  } else if (w == -1 || w == a.to || !has(s, w) || rec_f(s, w, 0) != 0.0f) {
    // The blend runs on (a new anim with a blend-in time waits for it, unless the rule below).
    a.blend_t += dt;
    if (a.blend_t < a.blend_len) {
      // DAT_80408DE4 == 1 (GameInit sets 2: never here): a new anim re-blends from whichever anim is nearer.
      if (kBlendRule == 1 && w != a.to && has(s, w)) {
        reblend = true;
        if (a.blend_len * 0.5f <= a.blend_t) {  // (8019DF8C)
          rev_keep = a.rev_to;
          a.last = a.to;
          a.from_time = a.to_time;
        } else {
          rev_keep = a.rev_from;
          a.last = a.from;
        }
        setup = true;
      }
    } else {  // done: the new anim plays on from its blend time
      a.blending = 0;
      a.cur = a.to;
      a.time = a.to_time;
      a.rev = a.rev_to;
      a.flags |= 0x40;
    }
  } else {  // a new anim with no blend-in time: a cut
    cut();
    a.flags |= 4;
  }
  if (setup) {
    // A blend when both anims have data and the old one's blend-out (+0x10) and the new one's blend-in (+0xC)
    // exceed dt, else a cut.
    const int from = a.last;
    if (from == -1 || w == -1 || !has(s, from) || !has(s, w) || rec_f(s, from, 1) <= dt || rec_f(s, w, 0) <= dt) {
      cut();
    } else {
      a.from = std::int16_t(from);
      a.rev_from = rev_keep;
      a.to = std::int16_t(w);
      a.blending = 1;
      if (!reblend) a.from_time = a.time;
      a.rev_from = a.rev;  // (stored again over rev_keep, as the original does)
      // Two looping anims of one speed and length: the new one starts in step with the old one.
      const bool step_kept = (s.anims[from]->flags & 2) && (s.anims[w]->flags & 2) && rec_f(s, from, 2) == rec_f(s, w, 2) &&
                             NuAnimLength(*s.data[from]) == NuAnimLength(*s.data[w]);
      if (step_kept) {
        a.to_time = a.from_time;
        a.rev_to = backward && (s.anims[w]->flags & 0x80) ? 1 : 0;
      } else {
        start(w, &a.rev_to, &a.to_time);
      }
      a.blend_t = 0.0f;
      a.blend_len = rec_f(s, w, 0);
      if (rec_f(s, from, 1) < a.blend_len) a.blend_len = rec_f(s, from, 1);
    }
    a.flags |= 4;
  }
  if (a.blending) {
    // Both clocks run: the old anim's unreported (+0x4C), the new one's reported (+0x4D).
    if (!has(s, a.from) || !has(s, a.to)) return;
    a.from_time = anim_advance(a.from_time, step, speed, back, s, a, a.from, false, &a.rev_from, backward);
    a.to_time = anim_advance(a.to_time, step, speed, back, s, a, a.to, true, &a.rev_to, backward);
    return;
  }
  if (a.cur >= 0 && has(s, a.cur)) {
    if (old & 0x10) step = 0.0f;
    a.time = anim_advance(a.time, step, speed, back, s, a, a.cur, true, &a.rev, backward);
    return;
  }
  // No data: the state reset.
  a.want = a.last = a.cur = a.x52;
  a.rev_to = 0;
  a.time = a.prev = a.to_time = 1.0f;
  a.flags = 4;
  a.blending = 0;
  a.rev = a.rev_from = 0;
}

void CreaturesClear() {
  for (Creature& c : g_creatures)  // (800D4DAC: 800D05E0 on each, which frees the pad record)
    if ((c.f20c & 0x80000000u) && c.ai.pad) c.ai.pad->flags &= ~0x8000;
  for (Creature& c : g_creatures) c = Creature{};
  g_count = 0;
  for (auto& p : g_players) p = nullptr;
  g_player_count = 0;
  g_force_back = nullptr;  // (the source's slot is gone with the level)
}

void CreaturesWorldStart() {  // 800D4C88
  for (Creature& c : g_creatures) c = Creature{};
  g_count = 0;
}

// DAT_8040B004: the play type of this frame (main 800A0844: the level entry's +0x43 at the mode start; 800D197C: the
// first player's sock +0x68 after its move, or +0x43 outside the socks).
int g_playtype = 0;
// DAT_8040B000: the scroll speed: the level entry's +0x64 at the mode start (800A0844), then (800D197C) the first
// player's sock +0x6C, or the entry's +0x64 outside the socks. (DAT_8040B00C keeps the same; DAT_8040B008 would
// override it but is always -1000 (8019EB78 / 801A50B4, its only writers): not kept.)
float g_sock_speed = 0.0f;
// DAT_8040AFE8 (80103D18, 800D197C after the movers): 0 + every player's AI +0x708, x 1 / n with n > 1 players.
float g_speed_sum = 0.0f;
// DAT_8040B068: 1 (800C9238, an area change); the pod races' mode callbacks (8014ECEC / 8014EF58 / 8014FF48) set
// 1..9 by the lap DAT_8040B108 (level_cbs.cpp).
int g_race = 1;
// DAT_8040975C .. 8040976C: the pods' anim wrap (1.0 in the DOL; in area 3 the player pod's anim 1 length, 800C9238),
// then the pods' throttle wanted [2] (80409760) and throttle [2] (80409768), indexed by the player slot (+0x284);
// slot -1 reads the word before each (as the original's indexing does).
float g_pod[5] = {1.0f};
// DAT_80409770 [2]: the player pods' anim clock (800E82B8 sets it, 80100910 runs it).
float g_pod_rate[2] = {1.0f, 1.0f};
// DAT_80408DF0 +0x1C's +0x44: the model slot of type 0x22 (the player pod); its anim 1 (+0xC [1]), null when not loaded.
const NuAnim* pod_anim1() {
  const CharSlot* s = CharModelSlot(0x22);
  return s ? s->data[1] : nullptr;
}
int CreatureRace() { return g_race; }
void CreatureSetRace(int race) { g_race = race; }
void CreatureSetSpeedSum(float v) { g_speed_sum = v; }
float CreatureSpeedSum() { return g_speed_sum; }
float CreatureSockSpeed() { return g_sock_speed; }
float CreaturePodThrottle(int slot) { return slot == 0 || slot == 1 ? g_pod[3 + slot] : 0.0f; }
void CreaturePlaytypeModeStart(int playtype) {
  g_playtype = playtype;
  const LevelWorld* w = CurrentWorld();
  g_sock_speed = w && w->entry ? bef32(w->entry->raw + 0x64) : 0.0f;  // (800A0844: DAT_8040B000 = entry +0x64)
}

// 800AD23C. The gate: no wipe (DAT_80408F00 == -0.1), alive (+0x28F), AI +0x7D5 0, AI +0x6F8 <= 0, no menu
// (800B2ED4 -1), not state 0x12; else +0xF20 = 0 and +0xF28 &= ~0xC0. On the player's frame (DAT_803E04B4 & 1 == its
// slot): a point (0, 0, r1 x +0x1EC) turned about x by r2 x -0x4000 (8000C844), its y x +0x1F0 / +0x1EC, turned about
// y by r3 (8000C8BC), + the centre (+0x90), r = GameRand() / 65535 (800B9ED4, three calls in that order); the line
// from the eye (80059C44, radius 0) hit -> +0xF28 0x80. Then: unchanged since the frame's start -> +0xF20 grows by dt
// to 0.5 (DAT_804090D4), at which +0xF28 0x40 = 0x80; changed -> +0xF20 = 0. (Read by 80102BE0's player marker, not
// ported.)
void CreatureCameraHidden(const float eye[3]) {
  const LevelWorld* w = CurrentWorld();
  if (!w || AreaFlag1() || w->level == 0x31) return;  // (DAT_8040AFB8 == 0: not in areas 3 / 10 / 13)
  for (int p = 0; p < 2; ++p) {
    Creature* cp = g_players[p];
    if (!cp || !(cp->f20c & 0x1000000u)) continue;
    Creature& c = *cp;
    if (WipeValue() != -0.1f || c.dead || c.ai.x7d5 != 0 || 0.0f < c.ai.x6f8 || MenuCurrent() != -1 || c.ai.state == 0x12) {
      c.xf20 = 0.0f;
      c.f28 &= ~0xC0u;
      continue;
    }
    const std::uint32_t was = c.f28;
    if (std::uint32_t(g_mode_frames & 1) == std::uint32_t(p)) {
      const float k = 1.5259022e-05f;  // DAT_8019FFA0
      float v[3] = {0.0f, 0.0f, float(int(GameRand())) * k * c.box_r};
      const int ax = int(float(int(GameRand())) * k * -16384.0f);  // DAT_8019FFA4
      const float cs = NuCos(std::uint16_t(ax)), sn = NuSin(std::uint16_t(ax));
      const float y = v[1], z = v[2];
      v[1] = y * cs - z * sn, v[2] = y * sn + z * cs;
      v[1] *= c.box_h / c.box_r;  // (+0x1F0 / +0x1EC)
      const std::uint16_t ay = std::uint16_t(GameRand());
      const float cy = NuCos(ay), sy = NuSin(ay), x0 = v[0], z0 = v[2];
      v[0] = x0 * cy + z0 * sy, v[2] = z0 * cy - x0 * sy;
      float to[3], move[3];
      for (int k2 = 0; k2 < 3; ++k2) to[k2] = v[k2] + c.mid[k2], move[k2] = to[k2] - eye[k2];
      const float from[3] = {eye[0], eye[1], eye[2]};
      const bool hit = TerrainLineCheck(from, move, nullptr);
      c.f28 = (c.f28 & ~0x80u) | (hit ? 0x80u : 0u);
    }
    const std::uint32_t now = (c.f28 >> 7) & 1;
    if (now == ((was >> 7) & 1)) {
      if (c.xf20 < 0.5f) {
        c.xf20 += g_frame_dt;
        if (0.5f <= c.xf20) {
          c.xf20 = 0.5f;
          c.f28 = (c.f28 & ~0x40u) | (now << 6);
        }
      }
    } else {
      c.xf20 = 0.0f;
    }
    static const bool trace = std::getenv("LSW_TRACE_HIDDEN") != nullptr;  // (not in the original)
    if (trace && (((c.f28 ^ was) & 0xC0) || g_mode_frames % 120 == 0))
      std::fprintf(stderr, "[hidden] player %d: +0xF28 0x%02X, held %.2f (frame %d)\n", p, unsigned(c.f28 & 0xC0), c.xf20,
                   g_mode_frames);
  }
}

void CreatureSetForceBack(Creature* c, float radius) {  // 80103F70
  g_force_back = c;
  g_force_back_r = radius;
}

void CreatureClearForceBack() { g_force_back = nullptr; }  // 80103F64

Creature* CreatureForceBackSource(float* radius) {
  if (radius) *radius = g_force_back_r;
  return g_force_back;
}

void CreatureStartPositions(const LevelWorld& w) {  // 800C8E38
  const std::uint8_t* lp = w.entry->raw + 0x68;
  for (int i = 0; i < 8; ++i) {
    for (int k = 0; k < 3; ++k) g_start_pos[i][k] = bef32(lp + k * 4);
    g_start_ang[i] = 0;
  }
  const NuSpline* sp = w.splines[0];  // +0x195C "start"
  if (sp && g_start_pos[0][0] == 0.0f && g_start_pos[0][1] == 0.0f && g_start_pos[0][2] == 0.0f) {
    int i = 0;
    for (int n = 0; n < 8; ++n) {
      float a[3], b[3];
      sp->point(i * 2, a);
      sp->point(i * 2 + 1, b);
      std::memcpy(g_start_pos[n], a, sizeof a);
      g_start_ang[n] = std::uint16_t(NuAtan2D(b[0] - a[0], b[2] - a[2]));  // 8000EDF8 then 8000ABDC
      ++i;
      if (sp->count < i * 2 + 2) i = 0;
    }
  }
  // The hub's arrival door (area 0x15), 800C8CE4 (the door the players came through), the named camera object
  // (801DC9A4).
  LevelDoorsArrival(w);
  // (Each start position's nav record, 80098190 -> 803ED40C: not ported.)
}

namespace {
void ai_record_reset(Creature& c);  // 800A30A8 (below)
}  // namespace

// 800A2D48 (type 0x75, at its spawn and a switch to it): its looks picked at random (GameRand 800B9ED4, 0..0xFFFF):
// +0xF28 bit 0x40000 when r <= 0x7FFF; +0x1060 |= 0x10 when r <= 0x7FFF (then overwritten: the original's store);
// +0x1060 = 1 | 1 << {1, 2, 3, 21, 22, 23}[r / 0x2AAB] | 1 << {5, 6, 7, 8, 9, 10, 16, 17}[r >> 13]
// | 1 << {11, 12, 15}[r / 0x5556] | 1 << {13, 14}[r >> 15] | 1 << {19, 20}[r >> 15] (tables 8019FAB8..8019FB08).
static void random_looks_0x75(Creature& c) {
  static const int kA[6] = {1, 2, 3, 21, 22, 23}, kB[8] = {5, 6, 7, 8, 9, 10, 16, 17}, kC[3] = {11, 12, 15},
                   kD[4] = {13, 14, 19, 20};
  c.f28 = (int(GameRand()) <= 0x7FFF ? 0x40000u : 0u) | (c.f28 & ~0x40000u);
  if (int(GameRand()) <= 0x7FFF) c.layers |= 0x10;
  c.layers = 1;
  c.layers |= 1u << kA[int(GameRand()) / 0x2AAB];
  c.layers |= 1u << kB[int(GameRand()) >> 13];
  c.layers |= 1u << kC[int(GameRand()) / 0x5556];
  c.layers |= 1u << kD[int(GameRand()) >> 15];
  c.layers |= 1u << kD[(int(GameRand()) >> 15) + 2];
}

Creature* AddCreature(int type, int player) {  // 800A55D4
  // DAT_80409024 = 0 (not kept: written here and by 800AC7xx's spawn queue, read by nothing ported).
  if (type < 0 || type > 0x84 || !CharModelLoaded(type)) return nullptr;
  Creature* c = alloc();
  if (!c) return nullptr;
  const CharEntry& e = Char(type);
  c->chr = &e;
  c->layers = e.info()->layers_high;  // info +0xA0
  c->f208 = 2 | (player ? 0x4000u : 0);
  if (!(CurrentWorld()->flags & 0x20)) c->f208 |= 0x40;
  const float* p = start_pos(c->index);
  c->type = type;
  c->slot = CharModelSlot(type);
  c->scale = e.scale();  // +0x38
  // 800D4D64 / 800D5090: the collision cylinder from the entry (+0x2C radius, +0x30 / +0x34 bottom / top).
  {
    const float r = bef32(e.raw + 0x2C), lo = bef32(e.raw + 0x30), hi = bef32(e.raw + 0x34);
    c->radius = r * c->scale;
    c->height = lo;
    c->yscale = (hi - lo) / (r + r);
    c->top = hi;
  }
  // The pad record (the AI record's +0x61C): the first free of the 0x40 at 803D9A58 (GamePadAlloc); the players,
  // added first, get the two pads'. +0x25 = 1, then 800A30A8's part on it: +0x04..+0x20 (buttons, directions)
  // cleared, flags 0x4000 / 0x2000 off, +0x54 none. +0x40..+0x4C = DAT_8019FB18 (the rumble record). The
  // pad (+0x00) and the stick fields stay as they were.
  c->ai.pad = GamePadAlloc();
  if (!c->ai.pad) std::fprintf(stderr, "[creature] AddCreature: unable to allocate a pad record\n");  // (8019FBE0)
  else {
    GamePad& g = *c->ai.pad;
    g.mode = 1;
    g.held = g.pressed = g.dirs = g.dirs_new = g.dirs_prev = g.cdirs = g.cdirs_new = g.cdirs_prev = 0;
    g.flags &= ~0x6000;
    g.target = nullptr;
  }
  // The hit points (+0x1085 = +0x1084 = info +0xC2), then 800A30A8 (the AI record's set-up, over the record the
  // allocation zeroed: 80155D54(+0x6B8, 0, 0x834)).
  c->x1085 = c->x1084 = std::int8_t(e.info()->raw[0xC2]);
  ai_record_reset(*c);  // 800A30A8
  // +0x210 / +0x214 / +0x218 = DAT_801D5964.. (a zero vector): the push, already 0. The deka shield's hits (AI +0x7D6
  // = info +0xC3), the player health (AI +0x7D7 = 4, unconditionally), the coin special (AI +0x148 = -1), +0x346
  // (spawn record) none, +0x1087 = info +0xE0 (not kept).
  c->ai.x7d6 = e.info()->raw[0xC3];
  c->ai.x7d7 = 4;
  c->ai.x148 = -1;
  c->x346 = 0xFF;
  // The position: the start position of the creature's index (803E8284[index & 7]): +0x6C, +0x9C, +0xA8, +0x90.
  std::memcpy(c->pos, p, sizeof c->pos);
  std::memcpy(c->prev_pos, p, sizeof c->prev_pos);
  std::memcpy(c->prev_mid, p, sizeof c->prev_mid);
  std::memcpy(c->mid, p, sizeof c->mid);
  c->x1038 = 0.5f;  // DAT_8019FC0C
  CreatureBoxSize(*c);  // 800D5090 (the yscale above) then 800D4CD0 (not yet placed, +0x107D 0: the cylinder's)
  // The first anim: 1, unless the slot lacks it: then the first index (< 0x60) with data (none: 1).
  c->first_anim = 1;
  if (c->slot && !c->slot->data[1]) {
    for (int k = 0; k < 0x60 && k < kCharAnims; ++k)
      if (c->slot->data[k]) {
        c->first_anim = std::int16_t(k);
        break;
      }
  }
  AnimStateInit(c->anim, c->first_anim);  // 80095558(c + 8, +0x4A)
  idle_reset(*c, 2);                      // 800ABEB0(c, 2)
  RtlSampleInit(c->pos, c->rtl);          // 8013FB54(+0x6C, +0x468)
  // The AI record's step (+0x33C): (type 1: info +0x6C, else +0x1EC = the radius) + 0.05 (DAT_80409028).
  c->x33c = (type == 1 ? bef32(e.info()->raw + 0x6C) : c->box_r) + 0.05f;
  creature_box(*c, 0.0f);  // 800D3814
  if (type == 0x75) random_looks_0x75(*c);  // 800A2D48
  else if (type == 0x43) c->f28 = (GameRand() < 0x8000 ? 0x40000u : 0u) | (c->f28 & ~0x40000u);
  std::memcpy(c->x1c4, c->pos, sizeof c->x1c4);  // +0x1C4 = +0x6C (where it was placed)
  return c;
}

void CreaturePlayerLights() {  // 800A474C
  for (int p = 0; p < 2; ++p) {
    Creature* c = g_players[p];  // (801D5338)
    if (!c) continue;
    const int i = c->ai.x820 = RtlDynAdd();
    if (i == -1) continue;
    const std::uint8_t* info = c->chr->info()->raw;
    const float col[3] = {float(info[0xC5]) / 255.0f, float(info[0xC6]) / 255.0f,
                          float(info[0xC7]) / 255.0f};  // DAT_802DA01C..24 (DAT_8019FB88 = 255)
    RtlDynSetType(i, 2);
    RtlDynSetColours(i, col, nullptr);
    RtlDynSetRadius(0.0f, 1.25f, i);  // DAT_8019FB8C / 8019FB90
  }
}

// DAT_80409014: the players carried over from the last level (1: 8040B024's pair and its 8040B02C / 8040B034 /
// 803E04D0 / 8040AFBC bytes, kept by 800A45BC in the level change; 2: the pad bits only). Set by the level change
// (800A17xx), cleared by 800A489C.
static int g_carry_mode = 0;
std::uint8_t g_carry_pad[8] = {};    // 8040B02C (the front end's pad marks share it: frontend.cpp g_marks, kept apart)
std::uint8_t g_carry_armed[8] = {};  // 8040B034
std::uint8_t g_carry_hover[8] = {};  // 8040B03C (read by 800A39A8 with DAT_8040915C bit 8: not kept by the port)
std::int32_t g_carry_studs[8] = {};  // 803E04D0
static bool trace_carry() {  // (not in the original)
  static const bool t = std::getenv("LSW_TRACE_CARRY") != nullptr;
  return t;
}
// DAT_8040AFBC[8]: the players' kept hit points (800A489C at spawn; a dropped player's (800D1840), given back at
// the rejoin (800ABCAC, at most +0x1084); 800A45BC's carried ones).
std::int8_t g_drop_hp[8] = {4, 4};

void CreatureSetCarryMode(int mode) { g_carry_mode = mode; }

void CreatureCarryPlayers(int n) {  // 800A45BC
  int k = 0;
  for (int i = 0; i < n && i < 8; ++i) {
    const Creature* c = g_players[i];
    if (!c) continue;
    g_area15_players[k] = std::uint8_t(c->type);  // (+0x1075; DAT_80409018 0)
    g_carry_pad[k] = std::uint8_t((c->f20c >> 24) & 1);
    const CreatureAI& ai = c->ai;
    g_carry_armed[k] = (ai.state == 7 || ai.x7cc == 2 || (ai.saber == 0 && ai.x7cc == 0)) ? 0 : 1;
    g_carry_studs[k] = ai.x140;
    g_carry_hover[k] = (ai.x7cb == 1 && (c->type != 0xF || g_carry_armed[k] == 0)) ? 1 : 0;
    g_drop_hp[k] = c->dead == 0 ? c->x1085 : c->x1084;
    if (trace_carry())
      std::fprintf(stderr, "[carry] %d: type 0x%X pad %d weapon %d studs %d hover %d hp %d\n", k, c->type, g_carry_pad[k],
                   g_carry_armed[k], g_carry_studs[k], g_carry_hover[k], g_drop_hp[k]);
    ++k;
  }
  for (; k < 8; ++k) g_area15_players[k] = 0xFF;
}

void CreatureCarryFromStatus(const int type[2], const std::uint8_t human[2]) {
  for (int i = 0; i < 8; ++i) {
    g_area15_players[i] = i < 2 ? std::uint8_t(type[i]) : 0xFF;  // (+0x0C / +0x0E's low bytes)
    g_carry_pad[i] = i < 2 ? human[i] : 0;
    g_carry_armed[i] = 0;
    g_carry_studs[i] = 0;
  }
  if (trace_carry())
    std::fprintf(stderr, "[carry] from the status record: 0x%X / 0x%X\n", type[0] & 0xFF, type[1] & 0xFF);
}

int PreviousAreaId();  // main.cpp: DAT_8040AF98

void CreatureSpawnPlayers(const LevelWorld& w) {  // 800A489C
  for (auto& p : g_players) p = nullptr;  // 80155D54(801D5338, 0, 0x20)
  g_player_count = 0;
  const std::uint8_t* list = nullptr;
  if (w.entry->flags() & 2) {
    // The list: the hub (area 0x15) and free play take 8040B024 (800BA87C's picks); so does a carried pair
    // (DAT_80409014 == 1) when it is empty (-1) or both its types have a loaded model (800952D8: DAT_80408DF0 +0x1C);
    // else the level entry's +0x34.
    if (w.area == kAreaMap || GameFreePlay()) list = g_area15_players;
    else if (g_carry_mode == 1 && (g_area15_players[0] == 0xFF ||
                                   (CharModelLoaded(std::int8_t(g_area15_players[0])) &&
                                    (g_area15_players[1] == 0xFF || CharModelLoaded(std::int8_t(g_area15_players[1]))))))
      list = g_area15_players;
    else list = w.entry->raw + 0x34;
  }
  // Test hook (not in the original): LSW_PLAYER1=<type, hex> gives player 1 another character (free play's swap is
  // not ported); its model must be one the level loads.
  static const char* p1 = std::getenv("LSW_PLAYER1");
  for (int i = 0; list && i < 8 && list[i] != 0xFF; ++i) {
    const int type = (i == 0 && p1) ? int(std::strtol(p1, nullptr, 16)) : int(std::int8_t(list[i]));
    Creature* c = AddCreature(type, 1);
    if (!c) continue;
    c->player = g_player_count;
    g_players[g_player_count++] = c;
    // (The pad record is AddCreature's: 800A489C doesn't set +0x61C. The port used to point player i at record i,
    // past the two records it had for players 2..7, which read whatever lay next to them.)
    // (AI +0x624 = 802DA028 + player x 0x38: a per-player copy of the creature's terrain region record +0x600, made
    // by 800D197C; nothing reads the copy: not kept.)
    c->x1084 = 4;  // (+0x1084 = 4: the players' full hit points)
    c->f105c |= 1;  // (uses doors)
    if (g_carry_mode == 0) {
      // +0x20C bit 0x1000000 (controlled by its pad): the creature at index 0 (+0x291) only; its hit points kept
      // in DAT_8040AFBC[+0x291].
      if (c->index == 0) c->f20c |= 0x1000000u;
      else c->f20c &= ~0x1000000u;
      if (c->index >= 0 && c->index < 8) g_drop_hp[c->index] = c->x1085;
    } else {
      // Carried: the bit from 8040B02C[player] & 1; in the same area (DAT_804093C8 == DAT_8040AF98) with mode 1:
      // AI +0x7B4 = 8040B034[player], the studs AI +0x140 = 803E04D0[player], +0x1085 = 8040AFBC[player] (at most
      // +0x1084); another area: +0x7B4 = +0x140 = 0.
      const int p = c->player;
      c->f20c = (c->f20c & ~0x1000000u) | (std::uint32_t(g_carry_pad[p] & 1) << 24);
      if (w.area == PreviousAreaId()) {
        if (g_carry_mode == 1) {
          c->ai.saber = g_carry_armed[p];
          c->ai.x140 = g_carry_studs[p];
          c->x1085 = g_drop_hp[p];
          if (c->x1084 < c->x1085) c->x1085 = c->x1084;
        }
      } else {
        c->ai.saber = 0;
        c->ai.x140 = 0;
      }
      if (trace_carry())
        std::fprintf(stderr, "[carry] spawn (mode %d) player %d type 0x%X: pad %d weapon %d studs %d hp %d\n", g_carry_mode, p,
                     c->type, int((c->f20c >> 24) & 1), c->ai.saber, c->ai.x140, c->x1085);
    }
    // The view distance, hearing distance and view heights (+0x234..+0x240) from info +0x84..+0x90.
    for (int k = 0; k < 4; ++k) c->x234[k] = bef32(c->chr->info()->raw + 0x84 + k * 4);
    // The awareness cleared (800A3650's set, repeated): +0x440 &= 0xFFF4FFFF, +0x1081 = -1, the four sensed
    // creatures 0, +0x300 / +0x310 = FLT_MAX (DAT_8019FB94), +0x318 / +0x31C, +0xEFC, +0x658 / +0x65C = 0,
    // +0xF00 / +0x3E0 / +0xF08 = 0.0 (DAT_8019FB98), +0xF24 &= 0x7FC7FFFF.
    c->x440 &= 0xFFF4FFFFu;
    c->x1081 = -1;
    c->x2f4 = c->x2fc = c->x304 = c->x30c = nullptr;
    c->x300 = c->x310 = 3.4028235e38f;
    c->x318 = 0;
    c->xefc = nullptr;
    c->xf00 = c->x3e0 = c->xf08 = 0.0f;
    c->x658 = 0;
    c->f24 &= 0x7FC7FFFFu;
  }
  g_carry_mode = 0;  // DAT_80409014
  // The two players' Force timers (AI +0x81C): the world's tables +0x5CC / +0x5D0 (0x180 floats each, carved by
  // 801271A0).
  if (g_players[0]) g_players[0]->ai.force_timers = ForcePlayerTimes(0);
  if (g_players[1]) g_players[1]->ai.force_timers = ForcePlayerTimes(1);
  // 800AB428(0, player 1's type, player 2's type) (+0x1074: -1 for none): the hub's picks.
  CharPickPlayers(false, g_players[0] ? g_players[0]->type : -1, g_players[1] ? g_players[1]->type : -1,
                  w.entry ? w.entry->flags() : 0u);
  std::fprintf(stderr, "[creature] %d players\n", g_player_count);
}

static void spawn_resets(Creature& c);  // 800A3224 (below)

void CreaturePlacePlayers(const LevelWorld& w) {  // 800A39A8 for each player
  for (int i = 0; i < g_player_count; ++i) {
    Creature* c = g_players[i];
    std::memcpy(c->pos, start_pos(c->index), sizeof c->pos);
    // Test hook (not in the original): LSW_START_POS="x y z [angle]" puts player 1 there (angle: hex, facing);
    // LSW_START_POS2 the same for player 2. Only at the run's first placement (a mode restart keeps the game's).
    int test_ang = -1;
    static bool test_used[2] = {};
    if (i < 2 && !test_used[i]) {
      test_used[i] = true;
      if (const char* e = std::getenv(i == 0 ? "LSW_START_POS" : "LSW_START_POS2")) {
        float p[3];
        unsigned a = 0;
        const int n = std::sscanf(e, "%f %f %f %x", &p[0], &p[1], &p[2], &a);
        if (n >= 3) {
          std::memcpy(c->pos, p, sizeof p);
          if (n == 4) test_ang = int(a & 0xFFFF);
          std::fprintf(stderr, "[creature] LSW_START_POS: player %d at (%.3f %.3f %.3f)\n", i + 1, p[0], p[1], p[2]);
        }
      }
    }
    // 800A3224 (after the position): the spawn resets, among them 800A2F94's +0x6BC = 1 when the saber is carried out
    // (AI +0x7B4 from 800A489C): without it a Jedi entering a level with the saber out had it "out" but no blade.
    spawn_resets(*c);
    // (The floor snap from +0x220, the nav record 80098190, area 10 / 13 placements: not ported.)
    if (w.splines[0]) {
      c->rx = 0;
      c->rz = 0;
      c->ry = g_start_ang[c->index];
    }
    if (test_ang != -1) c->ry = std::uint16_t(test_ang);  // (the test hook above)
    c->yaw = c->yaw_want = c->ry;  // (+0x1066 / +0x1068 with +0x27E)
    c->vel[0] = c->vel[1] = c->vel[2] = 0.0f;
    // (800A39A8) AI +0x708 = 0 for a player in area 3 (world +0x19C) while DAT_8040B068 is 1, else 1; +0x724 = 0.
    c->ai.x708 = (c->player != -1 && w.area == 3 && g_race == 1) ? 0.0f : 1.0f;
    c->ai.x724 = 0.0f;
    c->ai.x734 = 1.0f;  // (800A419C: +0x734 = +0x1024's 1)
    ForceCreatureReset(*c);  // 80126F7C (in 800A39A8)
    RtlSampleInit(c->pos, c->rtl);  // 8013FB54(the placement position, +0x468) (800A3B18)
    CreatureBoxSize(*c);     // 800D5090 / 800D4CD0 (800A39A8)
    creature_box(*c, 0.0f);  // (800A39A8 ends with 800D3814)
    if (c->ai.pad) GamePadRumbleClear(*c->ai.pad);  // 800ABF60 (after 800D3814)
    // 800A39A8's end: with DAT_8040915C bit 2 (a mode restart after a death) or the player dead (+0x28F), the hit
    // points to 4 (800ABCAC: at most +0x1084); the respawn point (+0x1C4) = the placement; not dead (+0x28F = 0),
    // +0x103C = 0 (DAT_8019FB58), AI +0x7D5 = 0, +0x20C &= 0xC15FBFFF, +0x208 &= ~0x100. (The rest of its resets:
    // a fresh creature's values, not kept.)
    if ((GameModeFlagsPending() & 2) || c->dead) {
      c->x1085 = 4;
      if (std::uint8_t(c->x1084) < std::uint8_t(c->x1085)) c->x1085 = c->x1084;
    }
    std::memcpy(c->x1c4, c->pos, sizeof c->x1c4);
    c->dead = 0;
    c->x103c = 0.0f;
    c->ai.x7d5 = 0;
    c->f20c &= 0xC15FBFFFu;
    c->f208 &= ~0x100u;
    std::fprintf(stderr, "[creature] player %d: type 0x%02X at (%.2f %.2f %.2f), angle 0x%04X, scale %.2f, layers 0x%X\n",
                 i, c->type, c->pos[0], c->pos[1], c->pos[2], c->ry, c->scale, c->layers);
  }
}

// ---- Player controls and movement (800A696C, 800E8B1C, 800A76AC, the anim callbacks) ----

namespace {

constexpr std::uint32_t kAnimJedi = 0x800FD538;     // char +0x18 of the jedi
constexpr std::uint32_t kAnimGeneric = 0x800FC98C;  // char +0x18 of most others
constexpr std::uint32_t kAnimYoda = 0x800FDDF4;     // char +0x18 of Yoda (type 0xF)
constexpr std::uint32_t kAnimDroid = 0x800FEE14;    // char +0x18 of the battle droids (types 2, 0x3F..0x41)
constexpr std::uint32_t kAnimGungan = 0x800FE40C;   // char +0x18 of the Gungans (types 9, 0xB, 0x20)
constexpr std::uint32_t kAnimR2 = 0x800FE878;       // char +0x18 of R2-D2 (0xA) and R4-P17 (0x2C)
constexpr std::uint32_t kAnimProtocol = 0x800FFF50; // char +0x18 of C-3PO (0x1D) and TC-14 (0x1E)
constexpr std::uint32_t kAnimGonk = 0x801020C8;     // char +0x18 of the Gonk droid (0x4D; hub, 250 studs)
constexpr std::uint32_t kAnimBoy = 0x800FFB84;      // char +0x18 of Anakin_Boy (0x14) and BobaFett_Boy (0x35)
constexpr std::uint32_t kAnimDeka = 0x800FF584;     // char +0x18 of the destroyer droid (droideka)
constexpr std::uint32_t kAnimPK = 0x800FF1D8;       // char +0x18 of the PK droid (0x2B)
constexpr std::uint32_t kAnimWalker = 0x80104DA4;   // char +0x18 of the clone walker (table 801D4810)
constexpr std::uint32_t kAnimJumbo = 0x80104D38;    // char +0x18 of JumboHomingDroid (record 801D44E0)
constexpr std::uint32_t kAnimHailFire = 0x80104A58; // char +0x18 of HailFireDroid (record 801D4408)
constexpr std::uint32_t kAnimGunship = 0x801048A8;  // char +0x18 of RepublicGunship / _Green (801D3DD8 / 801D4FD8)
constexpr std::uint32_t kAnimPalpatine = 0x80102A3C;  // char +0x18 of Palpatine (table 801D4A08)
constexpr std::uint32_t kAnimKaminoan = 0x801048FC;  // char +0x18 of the Kaminoans (Kamino, LamaSu 0xBF, TaunWe 0xC0)
constexpr std::uint32_t kAnimPod = 0x80100910;        // char +0x18 of the pods (control 80100478)
constexpr std::uint32_t kAnimGeonosian = 0x80101D10;  // char +0x18 of the Geonosian (0xA6, table 801D40A8)
constexpr std::uint32_t kAnimSuperDroid = 0x801018F4;  // char +0x18 of SuperBattleDroid (type 0xA2, record 801D3F40)
constexpr std::uint32_t kAnimStap = 0x801046DC;        // char +0x18 of the STAP (type 0x7B, record 801D3688)
constexpr std::uint32_t kAnimKaminoDroid = 0x801049D0; // char +0x18 of KaminoanDroid (record 801D3EB0)
constexpr std::uint32_t kAnimRemote = 0x80104E24;     // char +0x18 of trainingremote (record 801D4840)
constexpr std::uint32_t kAnimWa7 = 0x80104F98;        // char +0x18 of WA-7 (0x7F, Dexter's diner waitress droid)
constexpr std::uint32_t kAnimDexter = 0x80104EFC;     // char +0x18 of Dexter (0x6A)
constexpr std::uint32_t kAnimKaadu = 0x80104738;      // char +0x18 of the Kaadu (type 0x8C, record 801D3AC0)
constexpr std::uint32_t kAnimFalumpaset = 0x801047C0; // char +0x18 of the Falumpaset (type 0x8F, record 801D3C70)
constexpr std::uint32_t kAnimFighter = 0x80104628;    // char +0x18 of the starfighters (control 800FF784, Dogfight_A)

float info_f(const Creature& c, int off) { return bef32(c.chr->info()->raw + off); }
bool slot_has(const Creature& c, int idx) { return c.slot && idx >= 0 && idx < kCharAnims && c.slot->data[idx]; }

// The state flags table 801DE6D5 (one byte per AI state, -1 included): 1 no stick turning, 2 no stick
// velocity, 8 the fall anim.
const std::uint8_t kStateFlags[0x2C] = {0, 0, 5, 5, 5, 5, 0, 0, 0, 0, 2, 1, 1, 1, 0, 1, 1, 0, 1, 0, 0, 0,
                                        8, 2, 0, 1, 1, 0, 1, 0, 5, 1, 2, 1, 2, 2, 11, 0, 1, 9, 2, 8, 0, 0};
std::uint8_t state_flags(int s) { return (s >= -1 && s < 0x2B) ? kStateFlags[s + 1] : 0; }

// 800CFF58: b - a wrapped into -0x8000..0x8000.
int angle_diff(int a, int b) {
  int d = b - a;
  if (d > 0x8000) d -= 0x10000;
  else if (d < -0x8000) d += 0x10000;
  return d;
}

// 800CFF84: cur turned toward target by min(1, rate x dt) of the wrapped difference.
std::uint16_t turn_toward(float rate, std::uint16_t cur, std::uint16_t target, float dt) {
  float f = rate * dt;
  if (1.0f < f) f = 1.0f;  // 801A4F9C
  int d = int(target) - int(cur);
  if (d > 0x8000) d -= 0x10000;
  else if (d < -0x8000) d += 0x10000;
  return std::uint16_t(int(float(d) * f + float(cur)) & 0xFFFF);
}

// 80095688: the anim record's own travel speed (+0x20 = f[5]) when the slot has the anim; else 0.
float anim_travel(const Creature& c, int idx) {
  if (idx == -1 || !slot_has(c, idx)) return 0.0f;  // 8019DFB8
  return c.slot->anims[idx]->f[5];
}
// 800956C0: the anim playing (the blend's target while blending).
int anim_playing(const AnimState& a) { return a.blending ? a.to : a.cur; }

// 800A696C, the player branch (creature +0x20C & 0x1800000 == 0x1000000): the pad's stick into the record.
void pad_stick(Creature& c, GamePad& g, float dt) {
  (void)dt;
  g.prev_angle = g.angle;   // +0x58 = +0x26
  g.prev_speed = g.speed;   // +0x38 = +0x28
  g.flags &= ~0x1000;
  // Zero input while the screen wipes (DAT_80408F00 > -0.1) or the camera holds a cut (DAT_8040AFA8 == 2: the arrival
  // camera), or during the New Game intro (DAT_80409118). (The hub's intro (area 0x15, 803E028C == 5), 800B2ED4 (a
  // player's menu) or 800AFF48's pad: none here.)
  float x = 0.0f, z = 0.0f;
  const bool frozen = -0.1f < WipeValue() || GameCameraCut() == 2 || MapIntroActive();
  const std::uint32_t h = frozen ? 0u : g.held;
  if (frozen) {
  } else if (!(h & 0xF)) {
    if (g.pad) {
      x = float(g.pad->lx) - 127.5f;     // 8019FC8C
      z = -(float(g.pad->ly) - 127.5f);
    }
    if (x * x + z * z < 1806.25f) x = z = 0.0f;  // 8019FC98 (42.5 squared)
    if (x != 0.0f || z != 0.0f) g.mode = 2;
  } else {
    x = (h & 4) ? -127.5f : (h & 8) ? 127.5f : 0.0f;  // 8019FC88 / 8019FC8C
    z = (h & 2) ? -127.5f : (h & 1) ? 127.5f : 0.0f;
    if (x != 0.0f || z != 0.0f) g.mode = 1;
  }
  z *= 1.0f / 127.5f;  // 8019FC9C
  x *= 1.0f / 127.5f;
  if (g.mode == 1) {  // the d-pad: (0, 0, max(|x|, |z|)) turned to the pressed direction (8000C8BC)
    const std::uint32_t a = NuAtan2D(x, z);
    const float m = std::fabs(x) <= std::fabs(z) ? std::fabs(z) : std::fabs(x);
    x = NuSin(a) * m;
    z = NuCos(a) * m;
  }
  const float m = std::sqrt(x * x + z * z);
  float speed = 0.0f;
  if (0.2f <= m) {  // 8019FCA0
    bool walk = false;
    for (int t : {0x1D, 0x1E}) {  // types 0x1D / 0x1E walk until their +0x7D7 (+0x1085 without a player) > 2
      if (c.type != t) continue;
      const int v = c.player == -1 ? c.x1085 : c.ai.x7d7;
      if (v < 3) walk = true;
    }
    if (walk) speed = info_f(c, 0x14);
    else if (m < 0.5f) speed = info_f(c, 0x10);  // 8019FC7C
    else if (m < 0.8f) speed = info_f(c, 0x14);  // 8019FCA4
    else speed = info_f(c, 0x18);
  }
  g.speed = speed;
  g.x = x;
  g.z = z;
  if (0.0f < speed) g.angle = std::int16_t(NuAtan2D(x, z));
}

// 800A696C, the AI branch (no pad control): the stick toward the point walked to (+0x330): its x / z direction, angle
// = NuAngleDiff(NuAtan2D(x, z), the camera's yaw DAT_803E0278) (the mover adds the yaw back), length / 0.1 up to 1
// (DAT_8019FC68), then x the character's run speed (info +0x18); 0 with +0x440 0x1000 (stand), or below half the
// walk... speed (info +0x10 x 0.5) unless +0x440 0x800 (aiming at a node); WALK (+0x350 1) caps at info +0x14,
// TIPTOE (2) at info +0x10 (unless +0x440 0x10000000). The run speed is +0xF10 and the walk cap +0xF14 when set
// (SetRunSpeed 801326F0 / SetWalkSpeed 80139D84). The magnet's pull point (+0xEF8) gives speed 0. Then +0xF28
// 0x20000 (position(): the sweep x 2.5 / run speed) for a creature at full walk speed that is off screen for
// a second (+0xF34 >= 1, DAT_804099AC) or, not drawn (+0x28C) and not +0xF24 8, while the players rejoin (DAT_804099B0),
// unless +0x208 0x400. +0x54 = +0x19C.
void rot_x(float v[3], std::uint16_t a);
void rot_y(float v[3], std::uint16_t a);
void ai_stick(Creature& c, GamePad& g) {
  g.prev_angle = g.angle;
  g.prev_speed = g.speed;
  g.flags &= ~0x1000;
  float speed = 0.0f;
  const LevelWorld* sw = CurrentWorld();
  const bool rot_kind = unsigned(c.ai.move_type) - 1u < 3u || c.x351 == 1;
  const bool rot_aim = c.x351 == 1 || (sw && sw->entry && (sw->entry->flags() & 0x20u) && c.type == 0x36);
  if (!(c.f28 & 0x1000000u) && rot_kind && !rot_aim) {
    // Play types 1..3 (not rotational): no stick (+0x30 / +0x28 / +0x2C 0, +0x25 1).
    g.x = g.z = 0.0f;
    g.mode = 1;
  } else if (!(c.f28 & 0x1000000u) && rot_kind) {
    // Rotational (+0x351 1, or type 0x36 on a level with entry +4 0x20): the point (+0x330) in the creature's own
    // frame (8000C8BC by -yaw, 8000C844 by -pitch, 8000C8BC by 0x8000); speed = length / 0.1 (at most 1); x = the
    // yaw to it, z = the pitch, each as -angle / length / 1638 (DAT_80409038 / 80409034), clamped to -1..1
    // (DAT_8019FC78 / FC6C); +0x26 = atan2(x, z).
    float l[3] = {c.x330[0] - c.pos[0], c.x330[1] - c.pos[1], c.x330[2] - c.pos[2]};  // 8000EDF8
    rot_y(l, std::uint16_t(-int(c.ry)));
    rot_x(l, std::uint16_t(-int(c.rx)));
    rot_y(l, 0x8000);
    if (l[0] == 0.0f && l[1] == 0.0f && l[2] == 0.0f) {
      g.x = g.z = 0.0f;
    } else {
      const float len = std::sqrt(l[2] * l[2] + l[0] * l[0] + l[1] * l[1]);  // 8000ECA4
      speed = len / 0.1f;  // DAT_8019FC68
      if (1.0f < speed) speed = 1.0f;
      const float inv = 1.0f / len;
      const int ay = std::int16_t(NuAtan2D(l[0], -l[2]));  // 8000ABDC, 8000B00C(0, ..)
      float x = -(float(ay) * inv) / 1638.0f;
      g.x = 1.0f < x ? 1.0f : x < -1.0f ? -1.0f : x;
      const int ap = std::int16_t(NuAtan2D(l[1], len));
      float z = -(float(ap) * inv) / 1638.0f;
      g.z = 1.0f < z ? 1.0f : z < -1.0f ? -1.0f : z;
      g.angle = std::int16_t(NuAtan2D(g.x, g.z));
    }
    g.mode = 1;
  } else if (!(c.f28 & 0x1000000u)) {
    const float x = c.x330[0] - c.pos[0], z = c.x330[2] - c.pos[2];
    if (x != 0.0f || z != 0.0f) {
      const float len = std::sqrt(x * x + z * z);
      speed = len / 0.1f;
      if (1.0f < speed) speed = 1.0f;  // DAT_8019FC6C
      g.x = x / len;
      g.z = z / len;
      g.angle = std::int16_t(std::int16_t(NuAtan2D(g.x, g.z)) - std::int16_t(GameCameraYaw()));  // 8000B024
      g.mode = 1;
    }
  }
  const float run = c.xf10 != 0.0f ? c.xf10 : info_f(c, 0x18);   // +0xF10 (DAT_8019FC64 = unset)
  const float walk = c.xf14 != 0.0f ? c.xf14 : info_f(c, 0x14);  // +0xF14
  if (c.pulled) {  // the magnet's pull point (+0xEF8): speed 0, none of the rules below
    g.speed = 0.0f;
    g.target = const_cast<float*>(c.x43c);
    return;
  }
  if (c.x440 & 0x1000u) {
    speed = 0.0f;
  } else {
    // +0xF24 0x400 (8014F86C): x AI +0x730 (the sock's speed) x +0xF04, made positive; else x info +0x18.
    if (c.f24 & 0x400u) speed = std::fabs(speed * c.ai.x730 * c.xf04);
    else speed *= run;
  }
  if (!(c.x440 & 0x800u) && speed < info_f(c, 0x10) * 0.5f) speed = 0.0f;  // DAT_8019FC7C
  if (!(c.x440 & 0x10000000u)) {
    if (c.x350 == 1 && walk < speed) speed = walk;
    else if (c.x350 == 2 && info_f(c, 0x10) < speed) speed = info_f(c, 0x10);
  }
  if (!(c.f208 & 0x400u) &&
      (1.0f <= c.xf34 || (!c.drawn && !(c.f24 & 8u) && 0.0f < g_rejoin_t)) &&
      walk <= speed + 0.001f)  // DAT_8019FC80
    c.f28 |= 0x20000u;
  g.speed = speed;
  g.target = const_cast<float*>(c.x43c);
}

const float* anim_time_of(const Creature& c, int idx);  // 80095630 (below)

// 800E8B1C's type 0xF rule: hovering (+0x7CB 1) and putting the weapon away (state 7), unarmed (+0x7B4 0) or
// +0x7CC 2: the speed by the stick and the acceleration x 0.3 (DAT_801A8F44).
bool jet_slow(const Creature& c) {
  return c.type == 0xF && c.ai.x7cb == 1 && (c.ai.state == 7 || c.ai.saber == 0 || c.ai.x7cc == 2);
}
// 800E8B1C's stick steps (the protocol droids' too): base, x 2 above (tiptoe + walk) / 2 (info +0x10 / +0x14,
// DAT_801A8F30), x 3 (DAT_801A8F24) above (walk + run) / 2.
float by_stick(const Creature& c, float base, float stick) {
  const float tip = info_f(c, 0x10), walk = info_f(c, 0x14), run = info_f(c, 0x18);
  if (!((tip + walk) * 0.5f < stick)) return base;
  return stick <= (walk + run) * 0.5f ? base + base : base * 3.0f;
}

// 800E8B1C, the on-foot mover: the facing turned toward the stick, the velocity eased toward the stick's.
std::uint16_t turn_angle(float rate, std::uint16_t cur, std::uint16_t want);

// 800E6E28: the pull back into the creature's sock (world +0x2DC[+0x601], used while +0x62A < 2): the sock's radii
// +0x70 (inner) / +0x74 (outer), flags +0x64 (2 vertical only, 4 x / z only, 8 a floor pull), the record's nearest
// point +0x608 and angles +0x624 / +0x626.
// - Not flag 2, both radii > 0: past the inner radius toward the point at info +0x18 x k, k = (d - r0) / (r1 - r0)
//   at most 3 (DAT_801A8E54); inside it k = -1: nothing. 3-D unless flag 4 (then x / z); in 3-D with +0x78 != 1 the
//   offset's height is scaled by 1 / +0x78 in the sock's frame (turned back by the record's angles; play type 4,
//   +0x107E 4: into AI +0x594's frame by 8000C7E0 (v x the transposed 3x3) and back by 8000C700).
// - Flag 8 (with flag 4 or outside the radii test): above the point, downward at info +0x18 x the fraction of the
//   way to point + char +0x2C x +0x38 x 3 (1 above it).
// - Flag 2 (not play type 4), both radii > 0, |dy| >= r0: up / down at dy x info +0x18 x (|dy| - r0) / (r1 - r0).
void sock_pull(Creature& c) {
  if (!SocksWorld() || c.player < 0 || c.player > 1) return;
  const int sk = SocksPlayerSock(c.player);
  if (sk == -1) return;
  const std::uint32_t rec = SockTrackOf(c.player).rec;
  if (1 < gc::load<std::uint8_t>(rec + 0x2A)) return;
  const std::uint32_t so = SocksEntry(sk);
  const std::uint16_t flags = gc::load<std::uint16_t>(so + 0x64);
  const float r0 = gc::load<float>(so + 0x70), r1 = gc::load<float>(so + 0x74);
  const float pt[3] = {gc::load<float>(rec + 8), gc::load<float>(rec + 0xC), gc::load<float>(rec + 0x10)};
  const float top = info_f(c, 0x18);
  if (!(flags & 2)) {
    bool in = false;
    if (0.0f < r0 && 0.0f < r1) {
      in = true;
      const bool full = !(flags & 4);
      float d[3];
      float d2;
      if (full) {
        for (int i = 0; i < 3; ++i) d[i] = pt[i] - c.pos[i];  // 8000EDF8
        d2 = d[2] * d[2] + d[0] * d[0] + d[1] * d[1];
      } else {
        d[0] = pt[0] - c.pos[0], d[1] = 0.0f, d[2] = pt[2] - c.pos[2];
        d2 = d[0] * d[0] + d[2] * d[2];
      }
      float k;
      if (d2 < r0 * r0) k = -1.0f;  // DAT_801A8E58
      else {
        k = (std::sqrt(d2) - r0) / (r1 - r0);
        if (3.0f < k) k = 3.0f;
      }
      if (0.0f <= k) {
        const float ys = gc::load<float>(so + 0x78);
        if (full && ys != 1.0f) {
          if (c.mode == 4) {
            const float (&m)[4][4] = c.ai.x594;
            float l[3];
            for (int i = 0; i < 3; ++i) l[i] = d[0] * m[i][0] + d[1] * m[i][1] + d[2] * m[i][2];  // 8000C7E0
            l[1] *= 1.0f / ys;
            for (int i = 0; i < 3; ++i) d[i] = l[0] * m[0][i] + l[1] * m[1][i] + l[2] * m[2][i];  // 8000C700
            static const bool trace = std::getenv("LSW_TRACE_SOCK_PULL") != nullptr;  // (not in the original)
            if (trace)
              std::fprintf(stderr, "[sock pull] creature %d mode 4: k %.3f, y scale 1/%.3f, offset (%.2f %.2f %.2f)\n",
                           c.index, k, ys, d[0], d[1], d[2]);
          } else {
            const std::uint16_t a = std::uint16_t(angle_diff(0, gc::load<std::uint16_t>(rec + 0x24)));
            const std::uint16_t b = std::uint16_t(angle_diff(0, gc::load<std::uint16_t>(rec + 0x26)));
            auto rot_y = [&](std::uint16_t an) {  // 8000C8BC
              const float cs = NuCos(an), sn = NuSin(an), x = d[0], z = d[2];
              d[0] = x * cs + z * sn, d[2] = z * cs - x * sn;
            };
            auto rot_x = [&](std::uint16_t an) {  // 8000C844
              const float cs = NuCos(an), sn = NuSin(an), y = d[1], z = d[2];
              d[1] = y * cs - z * sn, d[2] = y * sn + z * cs;
            };
            rot_y(std::uint16_t(-b));
            rot_x(std::uint16_t(-a));
            d[1] *= 1.0f / ys;
            rot_x(a);
            rot_y(b);
          }
        }
        const float inv = 1.0f / std::sqrt(d2);
        if (full) d[1] *= inv;
        const float f = top * k;
        c.tvel[0] += d[0] * inv * f;
        if (full) c.tvel[1] += d[1] * f;
        c.tvel[2] += d[2] * inv * f;
      }
    }
    if ((!in || (flags & 4)) && (flags & 8)) {
      const float y = c.pos[1], py = pt[1];
      if (py <= y) {
        const float hi = bef32(c.chr->raw + 0x2C) * bef32(c.chr->raw + 0x38) * 3.0f + py;
        float f = 1.0f;
        if (y < hi) f = (y - py) / (hi - py);
        c.tvel[1] -= top * f;
      }
    }
  } else if (c.mode != 4 && 0.0f < r0 && 0.0f < r1) {
    const float dy = pt[1] - c.pos[1];
    if (r0 * r0 <= dy * dy) c.tvel[1] += dy * top * ((std::fabs(dy) - r0) / (r1 - r0));
  }
}

void edge_push(Creature& c);
void floor_angles(const float n[3], std::uint16_t& ax, std::uint16_t& az);

// 80103D18: DAT_8040AFE8 = 0 (DAT_801A9A30) + every player's (801D5338 x 8, +0x20C 0x1000000) AI +0x708; with n > 1
// players x 1 (DAT_801A9A40) / n.
void speed_sum() {
  int n = 0;
  g_speed_sum = 0.0f;
  for (Creature* p : g_players)
    if (p && (p->f20c & 0x1000000u)) ++n, g_speed_sum += p->ai.x708;
  if (1 < n) g_speed_sum *= 1.0f / float(n);
}

// 8000C844 / 8000C8BC on a vector: about x (y' = y c - z s, z' = y s + z c) and about y (x' = x c + z s, z' = z c - x s).
void rot_x(float v[3], std::uint16_t a) {
  const float cs = NuCos(a), sn = NuSin(a), y = v[1], z = v[2];
  v[1] = y * cs - z * sn, v[2] = y * sn + z * cs;
}
void rot_y(float v[3], std::uint16_t a) {
  const float cs = NuCos(a), sn = NuSin(a), x = v[0], z = v[2];
  v[0] = x * cs + z * sn, v[2] = z * cs - x * sn;
}

// The scroll push of 800E7CE0 / 800E83E4: with a sock and DAT_8040B000 != 0, (0, 0, DAT_8040B000 x DAT_8040AFE8 x
// (AI +0x724 + 1)) turned about x by the record's +0x24 and about y by its +0x26 (creature +0x624 / +0x626), added to
// the aim (+0xF3C).
void scroll_push(Creature& c, std::uint32_t rec) {
  if (g_sock_speed == 0.0f) return;
  float v[3] = {0.0f, 0.0f, g_sock_speed * g_speed_sum * (c.ai.x724 + 1.0f)};
  rot_x(v, gc::load<std::uint16_t>(rec + 0x24));
  rot_y(v, gc::load<std::uint16_t>(rec + 0x26));
  for (int i = 0; i < 3; ++i) c.tvel[i] += v[i];  // 8000EDD4
}

// The player's sock (creature +0x601) and its records: -1 without one (non-players: always).
int vehicle_sock(const Creature& c) {
  if (!SocksWorld() || c.player < 0 || c.player > 1) return -1;
  return SocksPlayerSock(c.player);
}

// 800E7400(c, push): a vehicle out of play (AI +0x7B0 0x4000000, the dropped second player in a vehicle area) rides
// along with its partner. The aim (+0xF3C..F44) = 0. The point followed: for player 0 (801D5338) player 1's
// position (+0x6C), for player 1 player 0's; for any other the average of the two players' (0 without either).
// The position eases toward it by min(1, dt x 8) (DAT_801A8E78). With push and a sock (+0x601 != -1) the scroll push
// (as 800E7CE0's) goes into the aim. The velocity (+0x78..) = the aim; with a partner, +0x1066 / +0x27E / +0x1068 =
// its +0x27E. Called with push by the track, flying and pod movers, without by the circle mover.
void follow_partner(Creature& c, bool push, float dt) {
  c.tvel[0] = c.tvel[1] = c.tvel[2] = 0.0f;
  Creature* p0 = g_players[0];
  Creature* p1 = g_players[1];
  Creature* partner = nullptr;
  float t[3] = {0.0f, 0.0f, 0.0f};  // DAT_801D5964
  if (&c == p0 || &c == p1) {
    partner = &c == p0 ? p1 : p0;
    if (!partner) return;  // (the original reads through a null pointer)
    for (int i = 0; i < 3; ++i) t[i] = partner->pos[i];
  } else {
    float n = 0.0f;
    if (p0) { for (int i = 0; i < 3; ++i) t[i] += p0->pos[i]; n = 1.0f; }
    if (p1) { for (int i = 0; i < 3; ++i) t[i] += p1->pos[i]; n += 1.0f; }
    if (0.0f < n) for (int i = 0; i < 3; ++i) t[i] *= 1.0f / n;  // 8000CA1C
  }
  const float k = std::min(dt * 8.0f, 1.0f);
  for (int i = 0; i < 3; ++i) c.pos[i] += (t[i] - c.pos[i]) * k;
  if (push && vehicle_sock(c) != -1) scroll_push(c, SockTrackOf(c.player).rec);
  for (int i = 0; i < 3; ++i) c.vel[i] = c.tvel[i];
  if (partner) c.yaw = c.ry = c.yaw_want = partner->ry;
  static const bool trace = std::getenv("LSW_TRACE_FOLLOW") != nullptr;  // (not in the original)
  static long n = 0;
  if (trace && (n++ % 60) == 0)
    std::fprintf(stderr, "[follow] creature %d (player %d) at (%.2f %.2f %.2f) -> (%.2f %.2f %.2f) vel (%.2f %.2f %.2f)\n",
                 c.index, c.player, c.pos[0], c.pos[1], c.pos[2], t[0], t[1], t[2], c.vel[0], c.vel[1], c.vel[2]);
}

// DAT_8040B061 = the levels' second end state (g_end[1], level_cbs.cpp): set by the camera's sock mode 6 (800AD4C4,
// past the rail's 0.95), Gunship_B's 800C42A0 and the pod races' cut machine, cleared by 800B4DF0 and the mode
// callbacks. DAT_80409328: no writer in the code; 2 in the DOL's data.
int cam_done() { return LevelEndStates()[1]; }
constexpr int kTrackDepth = 2;  // DAT_80409328

// 800E7870: the track mover (char variant 8 in a sock: Gunship_A's gunship). +0x107E = 3; the facing = the record's
// yaw (AI +0x14E). States 0x29 / 0x2A (AI +0x7DF): the aim 0 + the scroll push, and no easing (its rate is 0). Else
// with AI +0x7B0 0x4000000 800E7400 (follow_partner; no easing either). Else with no push (+0x210 / +0x218 0): the pad's
// x / z / speed (+0x2C / +0x30 / +0x28); with DAT_8040B061 instead x = 1 left of x -1 (+0x6C), -1 right of 1, else 0,
// z 0, speed info +0x18. The aim = (x x speed, 0, z x speed with DAT_80409328 else 0) (0 when speed <= 0); after a hit
// (+0x1044 > 0, AI +0x7DD 3 / 4) its z = z x 0.5 +- info +0x18 x 1.5 x (+0x1044 / 0.4), within that; turned about y
// by the yaw; the scroll push. A push: the aim = it, used up. Then the velocity's x / z eased toward the aim at info
// +0x4C x dt (at most 1). Always: +0x1068 = the yaw, +0x1066 / +0x27E turned to it at 8, +0x27C turned to 0 at 8, AI
// +0x7AA turned at 8 toward int(x x (30 (DAT_8040974C) << 16) / 360) (0 in states 0x29 / 0x2A).
void move_track(Creature& c, float dt) {
  CreatureAI& ai = c.ai;
  GamePad& g = *ai.pad;
  float speed = g.speed, x = g.x, z = g.z;
  c.mode = 3;
  const std::uint16_t yaw0 = gc::load<std::uint16_t>(SockTrackOf(c.player).angles + 2);
  const std::uint32_t rec = SockTrackOf(c.player).rec;
  const bool held = unsigned(std::uint8_t(ai.state)) - 0x29u < 2u;
  float ease = 0.0f;  // (local_50: 0 unless set below)
  bool eased = true;
  if (held) {
    c.tvel[0] = c.tvel[1] = c.tvel[2] = 0.0f;
    scroll_push(c, rec);
  } else if (ai.x7b0 & 0x4000000u) {
    follow_partner(c, true, dt);  // 800E7400
    eased = false;
  } else {
    c.tvel[1] = 0.0f;
    ease = info_f(c, 0x4C);
    if (c.push[0] == 0.0f && c.push[1] == 0.0f) {
      if (cam_done() != 0) {
        x = 1.0f;
        if (-1.0f <= c.pos[0]) x = 1.0f < c.pos[0] ? -1.0f : 0.0f;
        speed = info_f(c, 0x18);
        z = 0.0f;
      }
      c.tvel[2] = 0.0f;
      if (speed <= 0.0f) c.tvel[0] = 0.0f;
      else {
        c.tvel[0] = x * speed;
        if (kTrackDepth != 0) c.tvel[2] = z * speed;
      }
      if (0.0f < c.x1044 && ai.x7dd != 0) {
        const float f = c.x1044 / 0.4f;           // DAT_801A8E9C
        const float m = info_f(c, 0x18) * 1.5f;   // DAT_801A8E98
        if (ai.x7dd == 3) {
          c.tvel[2] = c.tvel[2] * 0.5f + m * f;   // DAT_801A8EA0
          if (m < c.tvel[2]) c.tvel[2] = m;
        } else if (ai.x7dd == 4) {
          c.tvel[2] = c.tvel[2] * 0.5f - m * f;
          if (c.tvel[2] < -m) c.tvel[2] = -m;
        }
      }
      rot_y(c.tvel, yaw0);
      scroll_push(c, rec);
    } else {
      c.tvel[0] = c.push[0], c.tvel[2] = c.push[1];
      c.push[0] = c.push[1] = 0.0f;
    }
  }
  if (eased) {
    const float f = std::min(ease * dt, 1.0f);  // DAT_801A8E90
    c.vel[0] += (c.tvel[0] - c.vel[0]) * f;
    c.vel[2] += (c.tvel[2] - c.vel[2]) * f;
  }
  c.yaw_want = yaw0;
  c.yaw = turn_angle(8.0f, c.yaw, yaw0);  // DAT_801A8E88
  c.ry = c.yaw;
  c.rx = turn_angle(8.0f, c.rx, 0);
  const int roll = held ? 0 : int(x * float((0x1E << 16) / 360));
  ai.x7aa = turn_angle(8.0f, ai.x7aa, std::uint16_t(roll));
  static const bool trace = std::getenv("LSW_TRACE_VEHICLE") != nullptr;  // (not in the original)
  if (trace) {
    static int n = 0;
    if (n++ % 30 == 0)
      std::fprintf(stderr, "[track] creature %d aim (%.2f %.2f %.2f) vel (%.2f %.2f %.2f) pos (%.2f %.2f %.2f) yaw 0x%04X roll 0x%04X scroll %.2f x %.2f\n",
                   c.index, c.tvel[0], c.tvel[1], c.tvel[2], c.vel[0], c.vel[1], c.vel[2], c.pos[0], c.pos[1], c.pos[2],
                   yaw0, ai.x7aa, g_sock_speed, g_speed_sum);
  }
}

// 800EA4B4, the pivot mover (play type 2, "playtype=pivot": no level config or sock on the disc sets it, so never
// reached in the shipped game): mode 3; the pitch (+0x27C) turned at 8 (DAT_801A8F70) toward int(stick z x 5461)
// (DAT_801A8F6C: 30 degrees); AI +0x7AE turned at 8 toward int(stick x x 5461). The aim (+0xF3C / +0xF44): with no
// push (+0x210 and +0x218 both 0) 5 (DAT_801A8F78) x (start position (index & 7) - position) in x and z (800ABA50:
// 803E8284[AI +0x7B1 & 7], else [0]: the port's are never null); else the push, then cleared. x and z eased toward
// it at min(10 dt, 1) (DAT_801A8F7C / 8F80); y and the facing untouched.
void move_pivot(Creature& c, float dt) {
  CreatureAI& ai = c.ai;
  const GamePad& g = *ai.pad;
  c.mode = 3;  // +0x107E
  c.rx = turn_angle(8.0f, c.rx, std::uint16_t(int(g.z * 5461.0f)));
  ai.x7ae = turn_angle(8.0f, ai.x7ae, std::uint16_t(int(g.x * 5461.0f)));
  if (c.push[0] == 0.0f && c.push[1] == 0.0f) {
    const float* sp = start_pos(c.index);  // 800ABA50
    c.tvel[0] = (sp[0] - c.pos[0]) * 5.0f;
    c.tvel[2] = (sp[2] - c.pos[2]) * 5.0f;
  } else {
    c.tvel[0] = c.push[0];
    c.tvel[2] = c.push[1];
    c.push[0] = c.push[1] = 0.0f;
  }
  const float f = std::min(dt * 10.0f, 1.0f);
  c.vel[0] += (c.tvel[0] - c.vel[0]) * f;
  c.vel[2] += (c.tvel[2] - c.vel[2]) * f;
  static const bool trace = std::getenv("LSW_TRACE_PIVOT") != nullptr;  // (not in the original)
  static int n = 0;
  if (trace && (n++ % 30) == 0)
    std::fprintf(stderr, "[pivot] creature %d: pos (%.2f %.2f %.2f) start (%.2f %.2f) vel (%.2f %.2f) pitch %u +0x7AE %u stick (%.2f %.2f)\n",
                 c.index, c.pos[0], c.pos[1], c.pos[2], start_pos(c.index)[0], start_pos(c.index)[2], c.vel[0], c.vel[2],
                 unsigned(c.rx), unsigned(ai.x7ae), g.x, g.z);
}

// 800EA630, the rotational mover (+0x351 1: Sebulba 8014F86C; a non-player of type 0x36): mode 3; the pitch (+0x27C)
// turned at 3 (DAT_801A8F88) toward int(stick z x 16384) (DAT_801A8F84); +0x1068 += int(stick x x 32768 x dt)
// (DAT_801A8F8C), +0x1066 / +0x27E turned to it at 8 (DAT_801A8F90); AI +0x7AA turned at 8 toward int(stick x x 8192)
// (DAT_801A8F94). The aim (+0xF3C) = (0, 0, speed) turned about x by the pitch and y by the yaw, speed: with
// DAT_80409780 and player 1, or +0x45C <= 0 (no writer: always), info +0xC; +0x440 0x1000: 0; +0xF24 0x400:
// |AI +0x730 x +0xF04|. The velocity eased toward it at min(10 dt, 1) (DAT_801A8F9C / FA0). With DAT_80409780 and
// player 1, the position also moves with player 1's sock (DAT_80409780 is the two-player catch-up: 0 here).
void move_rot(Creature& c, float dt) {
  CreatureAI& ai = c.ai;
  GamePad& g = *ai.pad;
  c.mode = 3;  // +0x107E
  c.rx = turn_angle(3.0f, c.rx, std::uint16_t(int(g.z * 16384.0f)));
  const int step = int(g.x * 32768.0f * dt);
  c.yaw_want = std::uint16_t(c.yaw_want + step);
  c.yaw = turn_angle(8.0f, c.ry, c.yaw_want);
  c.ry = c.yaw;
  ai.x7aa = turn_angle(8.0f, ai.x7aa, std::uint16_t(int(g.x * 8192.0f)));
  c.tvel[0] = c.tvel[1] = 0.0f;
  float sp;
  if (c.x440 & 0x1000u) sp = 0.0f;
  else if (c.f24 & 0x400u) sp = std::fabs(ai.x730 * c.xf04);
  else sp = info_f(c, 0xC);  // (+0x45C: never written, so 0)
  c.tvel[2] = sp;
  rot_x(c.tvel, c.rx);  // 8000C844
  rot_y(c.tvel, c.ry);  // 8000C8BC
  const float f = std::min(dt * 10.0f, 1.0f);
  for (int i = 0; i < 3; ++i) c.vel[i] += (c.tvel[i] - c.vel[i]) * f;
}

// 800E7CE0: the flying mover (play type 1 outside area 3: Gunship_A). With char variant 8 (info +0xE5) and a sock,
// 800E7870 instead (not ported). +0x107E = 3. With a sock: its record's angles (AI +0x14C pitch / +0x14E yaw, 80098858)
// and the sock's flag +0x64 0x100 (steered):
// - steered: k = (25 (DAT_80409750) << 16) / 360; AI +0x7AA turned toward int(stick x x k) at 8 (800CFF84), +0x1068 =
//   yaw + int(stick x x k), +0x1066 / +0x27E turned to it at 8; the pitch wanted = AngleDiff(0, pitch + int(stick z x k)).
// The aim (+0xF3C): with AI +0x7B0 0x4000000 800E7400 (follow_partner); else with no push (+0x210 / +0x214 / +0x218 all 0)
// 0, or with a sock and the pad's speed (+0x28) > 0: (stick x x speed, -stick z x speed, 0); 800E7684 (the view's
// sides); turned about x by the pitch and about y by the yaw when not 0; the scroll push. A push: the aim = it, used up
// (+0x214 is never written: 0). The velocity (all three) eased toward the aim at info +0x4C x dt (at most 1).
// Not steered: +0x1068 = atan2(aim x, aim z), +0x1066 / +0x27E turned to it at 8, +0x27C turned at 8 toward
// atan2(-aim y, |aim xz|), AI +0x7AA turned at 8 toward AngleDiff(yaw, +0x1068) (scaled by k and back: the same).
// Steered: +0x27C turned at 8 toward the pitch wanted.
void move_fly(Creature& c, float dt) {
  CreatureAI& ai = c.ai;
  GamePad& g = *ai.pad;
  const int sk = vehicle_sock(c);
  if (c.chr->info()->raw[0xE5] == 8 && sk != -1) {
    move_track(c, dt);  // 800E7870
    return;
  }
  c.mode = 3;
  std::uint16_t pitch0 = 0, yaw0 = 0;
  bool steered = false;
  std::uint32_t rec = 0;
  if (sk != -1) {
    const std::uint32_t ang = SockTrackOf(c.player).angles;
    rec = SockTrackOf(c.player).rec;
    pitch0 = gc::load<std::uint16_t>(ang);
    yaw0 = gc::load<std::uint16_t>(ang + 2);
    steered = (gc::load<std::uint16_t>(SocksEntry(sk) + 0x64) & 0x100) != 0;
  }
  const float k = float((0x19 << 16) / 360);  // DAT_80409750 = 25 degrees
  std::uint16_t pitch_want = 0;
  if (steered) {
    const int dx = int(g.x * k), dz = int(g.z * k);
    ai.x7aa = turn_angle(8.0f, ai.x7aa, std::uint16_t(dx));  // DAT_801A8EB0
    c.yaw_want = std::uint16_t(yaw0 + dx);
    c.yaw = turn_angle(8.0f, c.yaw, c.yaw_want);
    c.ry = c.yaw;
    pitch_want = std::uint16_t(angle_diff(0, std::uint16_t(pitch0 + dz)));
  }
  if (!(ai.x7b0 & 0x4000000u)) {
    const float acc = info_f(c, 0x4C);
    if (c.push[0] == 0.0f && c.push[1] == 0.0f) {
      c.tvel[0] = c.tvel[1] = c.tvel[2] = 0.0f;
      if (0.0f < g.speed && sk != -1) {
        c.tvel[0] = g.x * g.speed;
        c.tvel[1] = -g.z * g.speed;
      }
      edge_push(c);  // 800E7684
      if (c.tvel[0] != 0.0f || c.tvel[1] != 0.0f || c.tvel[2] != 0.0f) {
        rot_x(c.tvel, pitch0);
        rot_y(c.tvel, yaw0);
      }
      if (sk != -1) scroll_push(c, rec);
    } else {
      c.tvel[0] = c.push[0], c.tvel[1] = 0.0f, c.tvel[2] = c.push[1];
      c.push[0] = c.push[1] = 0.0f;
    }
    const float f = std::min(acc * dt, 1.0f);  // DAT_801A8EC0
    for (int i = 0; i < 3; ++i) c.vel[i] += (c.tvel[i] - c.vel[i]) * f;
  } else {
    follow_partner(c, true, dt);  // 800E7400
  }
  if (!steered) {
    c.yaw_want = std::uint16_t(NuAtan2D(c.tvel[0], c.tvel[2]));
    c.yaw = turn_angle(8.0f, c.yaw, c.yaw_want);
    c.ry = c.yaw;
    const float h = std::sqrt(c.tvel[0] * c.tvel[0] + c.tvel[2] * c.tvel[2]);  // 8000ECA4
    c.rx = turn_angle(8.0f, c.rx, std::uint16_t(NuAtan2D(-c.tvel[1], h)));
    const int d = angle_diff(yaw0, c.yaw_want);
    ai.x7aa = turn_angle(8.0f, ai.x7aa, std::uint16_t(int(k * (float(d) / k))));
  } else {
    c.rx = turn_angle(8.0f, c.rx, pitch_want);
  }
  static const bool trace = std::getenv("LSW_TRACE_VEHICLE") != nullptr;  // (not in the original)
  if (trace) {
    static int n = 0;
    if (n++ % 30 == 0)
      std::fprintf(stderr, "[fly] creature %d sock %d%s aim (%.2f %.2f %.2f) vel (%.2f %.2f %.2f) pos (%.2f %.2f %.2f) yaw 0x%04X pitch 0x%04X roll 0x%04X scroll %.2f x %.2f\n",
                   c.index, sk, steered ? " steered" : "", c.tvel[0], c.tvel[1], c.tvel[2], c.vel[0], c.vel[1], c.vel[2],
                   c.pos[0], c.pos[1], c.pos[2], c.yaw, c.rx, ai.x7aa, g_sock_speed, g_speed_sum);
  }
}

// 800E83E4: the pod mover (play type 1 in area 3). Nothing while AI +0x708 is 0. The stick's x (pad +0x2C) is the
// throttle asked for; -0.625 (DAT_801A8EE8) instead on level 0x1B for a player in a sock under 20 s (+0x62C) when
// DAT_8040B068 != 1 and the screen wipes (DAT_80408F00 != -0.1) or the camera cuts (DAT_8040AFA8).
// For slots <= 1 (+0x284; -1 too): the wanted throttle (80409760[slot]) moves toward it by dt x 6 (DAT_80409778) x
// |it| (8000ED40), stopping on it; then toward 0 by dt x 3 (DAT_8040977C); the throttle (80409768[slot]) eases toward it
// at min(dt x 8, 1). +0x107E = 2.
// The tilt: no floor (+0x220 2000000): 0 / 0; else the floor normal's angles (800CFD80) x f, f = 1 with the box's
// bottom (+0x18C) under 0.5 above the floor, 1 - (h - 0.5) to 1.5, then 0: +0x27C / +0x280 turned to them at 8.
// The aim: with AI +0x7B0 0x4000000 800E7400 (follow_partner); else 0, with a sock (throttle x info +0x18 for slots < 2,
// else the stick x the pad's speed, 0); 800E7684; turned about y by the record's yaw (AI +0x14E) when not 0; the scroll
// push; the velocity's x / z eased toward it at info +0x4C x dt (at most 1). +0x1068 = atan2(aim x, aim z), +0x1066 /
// +0x27E turned to it at 2 (DAT_80409758).
// Test hook (not in the original): LSW_POD_AUTOSTEER="<ahead>[,<gain>[,<offset>]]" steers player 1's pod: the stick
// across (the pod mover's x, along the sock's sideways axis) = gain x the sideways distance to the sock centre line
// <ahead> units further along (SocksAhead, 800984DC) plus <offset> (units, + right), clamped to -1..1. Defaults
// 8, 0.5, 0. Lets a headless run drive a pod race past its walls.
void pod_autosteer(Creature& c, int sk, float& want) {
  static const struct Cfg {
    bool on = false;
    float ahead = 8.0f, gain = 0.5f, offset = 0.0f, dodge = 12.0f, frames = 90.0f;
  } cfg = [] {
    Cfg r;
    if (const char* e = std::getenv("LSW_POD_AUTOSTEER")) {
      r.on = true;
      std::sscanf(e, "%f,%f,%f,%f,%f", &r.ahead, &r.gain, &r.offset, &r.dodge, &r.frames);
    }
    return r;
  }();
  if (!cfg.on || c.player != 0 || sk == -1) return;
  // LSW_POD_WARP="<from>,<to>[,<step>]": between those track distances the pod is put <step> (14) ahead of the
  // record's point a frame (past obstacles the steering can't get round). The record's point lies on the sock's
  // mid line, about 10 behind the pod, so the step must be larger than that.
  static const struct Warp {
    float from = 0.0f, to = -1.0f, step = 14.0f;
  } warp = [] {
    Warp r;
    if (const char* e = std::getenv("LSW_POD_WARP")) std::sscanf(e, "%f,%f,%f", &r.from, &r.to, &r.step);
    return r;
  }();
  float p[3];
  {
    const float at = gc::load<float>(SockTrackOf(c.player).rec + 0x2C);
    if (warp.from <= at && at < warp.to) {
      SocksAhead(SockKeyOf(c.player, c.index), warp.step, p);
      c.pos[0] = p[0], c.pos[2] = p[2];
      if (c.pos[1] < p[1]) c.pos[1] = p[1];
    }
  }
  SocksAhead(SockKeyOf(c.player, c.index), cfg.ahead, p);
  const std::uint16_t yaw = gc::load<std::uint16_t>(SockTrackOf(c.player).angles + 2);  // (the mover's yaw0)
  float side[3] = {1.0f, 0.0f, 0.0f};
  rot_y(side, yaw);
  // A wall touched (its normal level) shifts the line to the side the normal points to for a while: obstacles
  // stand in the middle of the track.
  static float dodge = 0.0f;
  static int dodge_left = 0;
  if (c.contact && std::fabs(c.contact_rec[4]) < 0.5f) {
    const float ns = c.contact_rec[3] * side[0] + c.contact_rec[5] * side[2];
    if (dodge_left <= 0 && ns != 0.0f) dodge = ns < 0.0f ? -cfg.dodge : cfg.dodge;
    dodge_left = static_cast<int>(cfg.frames);
  }
  if (0 < dodge_left && --dodge_left == 0) dodge = 0.0f;
  // No progress along the track for 2 s: try the other side.
  static float best = -1.0f;
  static int still = 0;
  const float at = gc::load<float>(SockTrackOf(c.player).rec + 0x2C);
  if (best + 0.5f < at || at + 50.0f < best) best = at, still = 0;
  else if (++still == 120) {
    dodge = dodge < 0.0f ? cfg.dodge : -cfg.dodge;
    dodge_left = static_cast<int>(cfg.frames) * 2;
    still = 0;
  }
  const float off = (p[0] - c.pos[0]) * side[0] + (p[2] - c.pos[2]) * side[2] + cfg.offset + dodge;
  float v = off * cfg.gain;
  want = 1.0f < v ? 1.0f : v < -1.0f ? -1.0f : v;
  static int n = 0;
  if (std::getenv("LSW_TRACE_AUTOSTEER") && ++n % 60 == 1)
    std::fprintf(stderr, "[autosteer] cam %.1f pos (%.1f %.1f) ahead (%.1f %.1f) side %.2f -> stick %.2f (sock %d at %.1f, vel %.1f %.1f, y %.2f floor %.2f, push %.1f %.1f, wall %d)\n",
                 gc::load<float>(0x803E01C4u), c.pos[0], c.pos[2], p[0], p[2], off, want, sk,
                 gc::load<float>(SockTrackOf(c.player).rec + 0x2C), c.vel[0], c.vel[2], c.pos[1], c.floor, c.tvel[0], c.tvel[2], int(c.contact));
}

void move_pod(Creature& c, float dt) {
  CreatureAI& ai = c.ai;
  GamePad& g = *ai.pad;
  float want = g.x;
  if (ai.x708 == 0.0f) return;
  const int sk = vehicle_sock(c);
  const LevelWorld* w = CurrentWorld();
  const std::uint32_t rec = sk != -1 ? SockTrackOf(c.player).rec : 0;
  pod_autosteer(c, sk, want);  // test hook (not in the original)
  if (c.player != -1 && w && w->level == 0x1B && g_race != 1 && (WipeValue() != -0.1f || GameCameraCut() != 0) && sk != -1 &&
      gc::load<float>(rec + 0x2C) < 20.0f)
    want = -0.625f;
  const int slot = c.player;
  float* wanted = slot <= 1 ? &g_pod[1 + slot] : nullptr;
  float* thr = slot <= 1 ? &g_pod[3 + slot] : nullptr;
  if (slot <= 1) {
    const float step = g_frame_dt * 6.0f * std::fabs(want);
    if (want < *wanted) {
      *wanted -= step;
      if (*wanted < want) *wanted = want;
    } else if (*wanted < want) {
      *wanted += step;
      if (want < *wanted) *wanted = want;
    }
    if (0.0f < *wanted) {
      *wanted -= g_frame_dt * 3.0f;
      if (*wanted < 0.0f) *wanted = 0.0f;
    } else if (*wanted < 0.0f) {
      *wanted += g_frame_dt * 3.0f;
      if (0.0f < *wanted) *wanted = 0.0f;
    }
    const float e = std::min(g_frame_dt * 8.0f, 1.0f);
    *thr += (*wanted - *thr) * e;
  }
  c.mode = 2;
  const std::uint16_t yaw0 = sk != -1 ? gc::load<std::uint16_t>(SockTrackOf(c.player).angles + 2) : 0;
  std::uint16_t tx = 0, tz = 0;
  if (c.floor != 2000000.0f) {
    const float h = c.box_min[1] - c.floor;
    float f = 1.0f;
    if (0.5f <= h) f = h < 1.5f ? 1.0f - (h - 0.5f) : 0.0f;
    std::uint16_t ax, az;
    floor_angles(c.floor_n, ax, az);  // 800CFD80 (DAT_8040B05C / 8040B05E)
    tx = std::uint16_t(int(float(angle_diff(0, ax)) * f));
    tz = std::uint16_t(int(float(angle_diff(0, az)) * f));
  }
  c.rx = turn_angle(8.0f, c.rx, tx);
  c.rz = turn_angle(8.0f, c.rz, tz);
  if (!(ai.x7b0 & 0x4000000u)) {
    c.tvel[0] = c.tvel[1] = c.tvel[2] = 0.0f;
    if (sk != -1) c.tvel[0] = slot < 2 ? *thr * info_f(c, 0x18) : want * g.speed;
    edge_push(c);  // 800E7684
    if (c.tvel[0] != 0.0f || c.tvel[1] != 0.0f || c.tvel[2] != 0.0f) rot_y(c.tvel, yaw0);
    if (sk != -1) scroll_push(c, rec);
    const float acc = info_f(c, 0x4C) * dt;
    c.vel[0] += (c.tvel[0] - c.vel[0]) * std::min(acc, 1.0f);
    c.vel[2] += (c.tvel[2] - c.vel[2]) * std::min(acc, 1.0f);
  } else {
    follow_partner(c, true, dt);  // 800E7400
  }
  c.yaw_want = std::uint16_t(NuAtan2D(c.tvel[0], c.tvel[2]));
  c.yaw = turn_angle(2.0f, c.yaw, c.yaw_want);
  c.ry = c.yaw;
  static const bool trace = std::getenv("LSW_TRACE_VEHICLE") != nullptr;  // (not in the original)
  if (trace) {
    static int n = 0;
    if (n++ % 30 == 0)
      std::fprintf(stderr, "[pod] creature %d slot %d sock %d throttle %.2f (wanted %.2f) aim (%.2f %.2f %.2f) vel (%.2f %.2f) pos (%.2f %.2f %.2f) yaw 0x%04X tilt 0x%04X 0x%04X factor %.2f boost %.2f catch-up %.2f surface 0x%X\n",
                   c.index, slot, sk, thr ? *thr : 0.0f, wanted ? *wanted : 0.0f, c.tvel[0], c.tvel[1], c.tvel[2], c.vel[0], c.vel[2], c.pos[0], c.pos[1],
                   c.pos[2], c.yaw, c.rx, c.rz, c.ai.x708, c.ai.x774, c.ai.x724, c.surface);
  }
}

// 800EA994: the "circle" mover (play type 3, Gunship_B), for a creature in a sock (+0x601) whose +0x68 is 3; else 0
// (then the on-foot mover). +0x107E = 3; the facing = the record's +0x626 + the sock's +0x6A (+0x1068, turned to at 8,
// 800CFF84), AI +0x792 = that + the stick's angle, AI +0x7AA turned toward the stick's x x 30 degrees (DAT_8040974C =
// 0x1E). The aim (+0xF3C): states 0x29 / 0x2A still; AI +0x7B0 0x4000000 (two players only) 800E7400; else a push
// (+0x210 / +0x218, used up) or sideways x speed (the stick's x x the pad's speed), after a hit (+0x1044, AI +0x7DD 3 /
// 4) half of it -+ info +0x18 x 1.5 x (+0x1044 / 0.4) (within that), 800E7684 (the screen edges), turned by the facing;
// then the sock pull (800E6E28). The velocity's x / z eased toward the aim at info +0x4C (at most 1).
// 800E7684: after 1 s of the mode (DAT_803E8420 >= DAT_801A8E7C), on area 3 / 0xD or level 0x4D, the aim pushed off
// the view's sides: the centre (+0x90) within lim (1; 0.5 on area 0xD) of a side plane (800D01C4: the signed distance
// to its centre along its normal) adds info +0x18 x 2 (lim - d) / lim to +0xF3C (plane 1 +, else plane 2 -) and to
// +0xF40 (plane 3 -, else plane 4 +).
void edge_push(Creature& c) {
  if (g_creature_clock.time < 1.0f) return;  // DAT_803E8420
  const LevelWorld* w = CurrentWorld();
  if (!w || (w->area != 3 && w->level != 0x4D && w->area != 0xD)) return;
  const float lim = w->area == 0xD ? 0.5f : 1.0f;  // DAT_801A8E80 / 801A8E7C
  const float top = info_f(c, 0x18);
  auto dist = [&](int i) {
    const float* p = CameraViewPlane(i);
    return (c.mid[2] - p[2]) * p[5] + (c.mid[0] - p[0]) * p[3] + (c.mid[1] - p[1]) * p[4];
  };
  float d = dist(1);
  if (d < lim) c.tvel[0] += top * (2.0f * -((d - lim) / lim));
  else if ((d = dist(2)) < lim) c.tvel[0] += -top * (2.0f * -((d - lim) / lim));
  d = dist(3);
  if (d < lim) c.tvel[1] += -top * (2.0f * -((d - lim) / lim));
  else if ((d = dist(4)) < lim) c.tvel[1] += top * (2.0f * -((d - lim) / lim));
  static const bool trace = std::getenv("LSW_TRACE_PLAYTYPE") != nullptr;  // (not in the original)
  if (trace) {
    static int n = 0;
    if (n++ % 30 == 0)
      std::fprintf(stderr, "[edge] creature %p sides %.2f %.2f / %.2f %.2f, aim (%.2f %.2f)\n", static_cast<void*>(&c),
                   dist(1), dist(2), dist(3), dist(4), c.tvel[0], c.tvel[1]);
  }
}

// 800EAD30 (800A696C, before the movers; 1 = it moved the creature): the play-type-4 mover. With socks, AI +0x7E5 4
// and a sock (+0x601) whose +0x68 is 4 and flag 1 (+0x64) clear: +0x107E = 4 (matrix mode 4); AI +0x594 = the
// record's frame 8009C2A4(socks, +0x600, 3, 5) (DAT_8040978C / 80409790). Not out of play: the aim = (stick x,
// -stick z, 0) x the pad's speed (0 when not pushed), 800E7684, z = 0, rotated by the frame (8000C700); with a sock and
// DAT_8040B000 != 0 the scroll push (as 800E7CE0's); the velocity eased toward the aim by min(1, info +0x4C x dt).
// Out of play (AI +0x7B0 0x4000000): 800E7400(c, 1). Then AI +0x7AE / +0x7AA turn toward int(stick x x 4551) and
// +0x7AC toward int(-stick z x 4551) (25 degrees: DAT_80409784 / 80409750 << 16 / 360) at 8 (3 for variant 7,
// DAT_801A8FC4 / 8FCC; 800CFF84). (DAT_80409788 0: the scale by 1 - 0 is skipped.)
bool move_sock_frame(Creature& c, float dt) {
  CreatureAI& ai = c.ai;
  if (!SocksWorld() || ai.move_type != 4) return false;
  const int sk = vehicle_sock(c);
  if (sk == -1) return false;
  const std::uint32_t so = SocksEntry(sk);
  if (gc::load<std::uint8_t>(so + 0x68) != 4 || (gc::load<std::uint16_t>(so + 0x64) & 1)) return false;
  GamePad& g = *ai.pad;
  c.mode = 4;
  const float rate = c.chr->info()->raw[0xE5] == 7 ? 3.0f : 8.0f;
  const int k = (25 << 16) / 360;
  const std::uint32_t roll = std::uint32_t(int(g.x * float(k)));
  const std::uint32_t pitch = std::uint32_t(int(-g.z * float(k)));
  SockFrame(SockTrackOf(c.player).rec, ai.x594, 3, 5);
  if (!(ai.x7b0 & 0x4000000u)) {
    c.tvel[0] = c.tvel[1] = c.tvel[2] = 0.0f;
    if (0.0f < g.speed) {
      c.tvel[0] = g.x * g.speed;
      c.tvel[1] = -g.z * g.speed;
    }
    edge_push(c);  // 800E7684
    c.tvel[2] = 0.0f;
    const float v[3] = {c.tvel[0], c.tvel[1], c.tvel[2]};
    for (int i = 0; i < 3; ++i) c.tvel[i] = v[0] * ai.x594[0][i] + v[1] * ai.x594[1][i] + v[2] * ai.x594[2][i];  // 8000C700
    scroll_push(c, SockTrackOf(c.player).rec);
    const float e = std::min(info_f(c, 0x4C) * dt, 1.0f);  // DAT_801A8FD8
    for (int i = 0; i < 3; ++i) c.vel[i] += (c.tvel[i] - c.vel[i]) * e;
  } else {
    follow_partner(c, true, dt);  // 800E7400
  }
  ai.x7ae = turn_angle(rate, ai.x7ae, std::uint16_t(roll));
  ai.x7aa = turn_angle(rate, ai.x7aa, std::uint16_t(roll));
  ai.x7ac = turn_angle(rate, ai.x7ac, std::uint16_t(pitch));
  static const bool trace = std::getenv("LSW_TRACE_PLAYTYPE") != nullptr;  // (not in the original)
  if (trace) {
    static int n = 0;
    if (n++ % 30 == 0)
      std::fprintf(stderr, "[sockframe] creature %d sock %d frame z (%.2f %.2f %.2f) aim (%.2f %.2f %.2f) vel (%.2f %.2f %.2f) pos (%.2f %.2f %.2f)\n",
                   c.index, sk, ai.x594[2][0], ai.x594[2][1], ai.x594[2][2], c.tvel[0], c.tvel[1], c.tvel[2], c.vel[0],
                   c.vel[1], c.vel[2], c.pos[0], c.pos[1], c.pos[2]);
  }
  return true;
}

// 80141E64: Dogfight_A's ship mover (level 0x56, creature types 0x54 / 0x55; 800A696C calls it instead of the movers).
// Mode 4 (+0x107E); the sock record's frame 8009C2A4(socks, +0x600, 3, 5) (DAT_80409AFC / 80409B00) into AI +0x594.
// Not out of play: aim (+0xF3C) = (stick x x speed x 0.75, -stick z x speed x 0.75, 0) when the pad's speed > 0
// (DAT_80409B04 / 80409B08; the y negated again when the .bss byte 803E02A4 is set: no writer found, 0), 800E7684,
// z = 0 (DAT_801AF34C), rotated by the frame (8000C700), the scroll push with a player sock (801042D4), the velocity
// eased toward the aim by min(1, info +0x4C x dt) per axis (80103794). Out of play (AI +0x7B0 0x4000000): 800E7400(c, 1).
// Then the centre / velocity copies (DAT_802E9B20.. / 802E9B30.., DAT_80409AE0 = +0x600: read by no ported code),
// +0x27C (rx) toward int(stick z x 0) and AI +0x7AA toward int(stick x x (25 << 16) / 360) (DAT_80409AF4 0 /
// DAT_80409AF0 25) at 6 (DAT_801AF358; 800CFF84), AI +0x7AC = the first, +0x7AE = 0.
void move_dogfight(Creature& c, float dt) {
  CreatureAI& ai = c.ai;
  GamePad& g = *ai.pad;
  c.mode = 4;
  const std::uint32_t rec = SockTrackOf(c.player).rec;
  SockFrame(rec, ai.x594, 3, 5);
  if (!(ai.x7b0 & 0x4000000u)) {
    c.tvel[0] = c.tvel[1] = c.tvel[2] = 0.0f;
    if (0.0f < g.speed) {
      c.tvel[0] = g.x * g.speed * 0.75f;
      c.tvel[1] = -g.z * g.speed * 0.75f;
    }
    edge_push(c);  // 800E7684
    c.tvel[2] = 0.0f;
    const float v[3] = {c.tvel[0], c.tvel[1], c.tvel[2]};
    for (int i = 0; i < 3; ++i) c.tvel[i] = v[0] * ai.x594[0][i] + v[1] * ai.x594[1][i] + v[2] * ai.x594[2][i];  // 8000C700
    if (SocksPlayerSock(c.player) != -1) scroll_push(c, rec);  // 801042D4
    const float e = std::min(info_f(c, 0x4C) * dt, 1.0f);  // 80103794 (DAT_80408E9C, DAT_801A9A08)
    for (int i = 0; i < 3; ++i) c.vel[i] += (c.tvel[i] - c.vel[i]) * e;
  } else {
    follow_partner(c, true, dt);  // 800E7400
  }
  const std::uint16_t pitch = std::uint16_t(int(g.z * float((0 << 16) / 360)));
  const std::uint16_t roll = std::uint16_t(int(g.x * float((25 << 16) / 360)));
  c.rx = turn_angle(6.0f, c.rx, pitch);
  ai.x7aa = turn_angle(6.0f, ai.x7aa, roll);
  ai.x7ac = pitch;
  ai.x7ae = 0;
  static const bool trace = std::getenv("LSW_TRACE_PLAYTYPE") != nullptr;  // (not in the original)
  if (trace) {
    static int n = 0;
    if (n++ % 30 == 0)
      std::fprintf(stderr, "[dogfight] creature %d type 0x%X out %d aim (%.2f %.2f %.2f) vel (%.2f %.2f %.2f) pos (%.2f %.2f %.2f)\n",
                   c.index, c.type, (ai.x7b0 & 0x4000000u) ? 1 : 0, c.tvel[0], c.tvel[1], c.tvel[2], c.vel[0], c.vel[1],
                   c.vel[2], c.pos[0], c.pos[1], c.pos[2]);
  }
}

bool move_circle(Creature& c, float dt) {
  CreatureAI& ai = c.ai;
  if (!SocksWorld() || ai.move_type != 3) return false;
  const int sk = SocksPlayerSock(c.player);
  if (sk == -1) return false;
  const std::uint32_t so = SocksEntry(sk);
  if (gc::load<std::uint8_t>(so + 0x68) != 3) return false;
  GamePad& g = *ai.pad;
  const std::uint32_t rec = SockTrackOf(c.player).rec;
  c.mode = 3;
  const std::uint16_t face = std::uint16_t(gc::load<std::uint16_t>(rec + 0x26) + gc::load<std::uint16_t>(so + 0x6A));
  ai.want_yaw = std::int16_t(face + std::uint16_t(g.angle));
  ai.x7c4 = 1;
  c.yaw_want = face;
  c.yaw = turn_angle(8.0f, c.yaw, face);  // DAT_801A8FA4
  c.ry = c.yaw;
  ai.x7aa = turn_angle(8.0f, ai.x7aa, std::uint16_t(int(g.x * float((0x1E << 16) / 360)) & 0xFFFF));
  const float acc = info_f(c, 0x4C);
  const float k = std::min(acc * dt, 1.0f);  // DAT_801A8FB4
  if (unsigned(std::uint8_t(ai.state)) - 0x29u < 2u) {
    c.tvel[0] = c.tvel[1] = c.tvel[2] = 0.0f;
    c.vel[0] += (0.0f - c.vel[0]) * k;
    c.vel[2] += (0.0f - c.vel[2]) * k;
    return true;
  }
  if (ai.x7b0 & 0x4000000u) {
    follow_partner(c, false, dt);  // 800E7400(c, 0)
    return true;
  }
  c.tvel[1] = 0.0f;
  if (c.push[0] == 0.0f && c.push[1] == 0.0f) {
    c.tvel[2] = 0.0f;
    c.tvel[0] = g.speed <= 0.0f ? 0.0f : g.x * g.speed;
    if (0.0f < c.x1044 && ai.x7dd != 0) {
      const float f = c.x1044 / 0.4f;           // DAT_801A8FBC
      const float m = info_f(c, 0x18) * 1.5f;   // DAT_801A8FB8
      if (ai.x7dd == 3) {
        c.tvel[0] = c.tvel[0] * 0.5f - m * f;   // DAT_801A8FC0
        if (c.tvel[0] < -m) c.tvel[0] = -m;
      } else if (ai.x7dd == 4) {
        c.tvel[0] = c.tvel[0] * 0.5f + m * f;
        if (m < c.tvel[0]) c.tvel[0] = m;
      }
    }
    edge_push(c);  // 800E7684
    const float cs = NuCos(face), sn = NuSin(face), x = c.tvel[0], z = c.tvel[2];  // 8000C8BC
    c.tvel[0] = x * cs + z * sn;
    c.tvel[2] = z * cs - x * sn;
  } else {
    c.tvel[0] = c.push[0];
    c.tvel[2] = c.push[1];
    c.push[0] = c.push[1] = 0.0f;
  }
  sock_pull(c);  // 800E6E28
  c.vel[0] += (c.tvel[0] - c.vel[0]) * k;
  c.vel[2] += (c.tvel[2] - c.vel[2]) * k;
  static const bool trace = std::getenv("LSW_TRACE_PLAYTYPE") != nullptr;  // (not in the original)
  if (trace) {
    static int n = 0;
    if (n++ % 30 == 0)
      std::fprintf(stderr, "[circle] creature %p sock %d face 0x%04X aim (%.2f %.2f %.2f) vel (%.2f %.2f) pos (%.2f %.2f %.2f)\n",
                   static_cast<void*>(&c), sk, face, c.tvel[0], c.tvel[1], c.tvel[2], c.vel[0], c.vel[2], c.pos[0], c.pos[1], c.pos[2]);
  }
  return true;
}

// 800E8910: the on-foot mover of a character variant 8 (info +0xE5) on a sock (+0x601 != -1, world +0x2DC). The wanted
// direction AI +0x792 = the stick's angle (pad +0x26) + the camera's yaw (803E0278 +2), AI +0x7C4 = 1; with the
// stick pushed (pad +0x28 > 0) +0x1068 = it. +0x1066 / +0x27E turn toward +0x1068 at info +0x98 x 8 (DAT_801A8F0C;
// 800CFF84). Then by state:
// - 0x29 / 0x2A (AI +0x7DF): the aim = 0, the velocity's x / z eased to 0 by min(1, info +0x4C x dt);
// - AI +0x7B0 0x4000000: 800E7400(c, 1) (follow_partner), and nothing more;
// - else the aim's y = 0; with no push (+0x210 / +0x218 0) the aim's x / z = (sin, cos)(+0x792) x the stick's
//   speed (0 when not pushed), else the push (used up); the velocity's x / z eased toward it by min(1, info +0x4C x dt).
void move_track_on_foot(Creature& c, float dt) {
  CreatureAI& ai = c.ai;
  GamePad& g = *ai.pad;
  const std::int16_t want = std::int16_t(g.angle + std::int16_t(GameCameraYaw()));
  ai.want_yaw = want;
  ai.x7c4 = 1;
  if (0.0f < g.speed) c.yaw_want = std::uint16_t(want);
  c.yaw = turn_angle(info_f(c, 0x98) * 8.0f, c.yaw, c.yaw_want);
  c.ry = c.yaw;
  const float acc = info_f(c, 0x4C);
  const float k = std::min(acc * dt, 1.0f);  // DAT_801A8F10
  if (unsigned(std::uint8_t(ai.state)) - 0x29u < 2u) {
    c.tvel[0] = c.tvel[1] = c.tvel[2] = 0.0f;
    c.vel[0] += (0.0f - c.vel[0]) * k;
    c.vel[2] += (0.0f - c.vel[2]) * k;
    return;
  }
  if (ai.x7b0 & 0x4000000u) {
    follow_partner(c, true, dt);  // 800E7400
    return;
  }
  c.tvel[1] = 0.0f;
  if (c.push[0] == 0.0f && c.push[1] == 0.0f) {
    if (g.speed <= 0.0f) {
      c.tvel[0] = c.tvel[2] = 0.0f;
    } else {
      c.tvel[0] = NuSin(std::uint16_t(want)) * g.speed;  // 8000B080
      c.tvel[2] = NuCos(std::uint16_t(want)) * g.speed;  // 8000B144
    }
  } else {
    c.tvel[0] = c.push[0], c.tvel[2] = c.push[1];
    c.push[0] = c.push[1] = 0.0f;
  }
  c.vel[0] += (c.tvel[0] - c.vel[0]) * k;
  c.vel[2] += (c.tvel[2] - c.vel[2]) * k;
}

void move_on_foot(Creature& c, float dt) {
  CreatureAI& ai = c.ai;
  GamePad& g = *ai.pad;
  // Character variant 8 (+0xE5) on a sock (+0x601, world +0x2DC): 800E8910 instead. (801041D0 (water) -> +0xF28 |=
  // 0x2000: no water here.)
  if (c.chr->info()->raw[0xE5] == 8 && vehicle_sock(c) != -1) {
    move_track_on_foot(c, dt);
    return;
  }
  // The direction wanted: the stick's angle + the camera's yaw (a player on a track camera (+0x601, the
  // level's +0x2DC records with flag 0x40) uses that record's angle instead: not ported).
  const std::int16_t want = std::int16_t(g.angle + std::int16_t(GameCameraYaw()));
  ai.want_yaw = want;
  ai.x7c4 = 1;
  if (ai.skid <= 0.0f) {
    if (slot_has(c, 14) && (ai.state == -1 || ai.state == 1) && 0.0f < g.speed &&
        std::abs(angle_diff(c.yaw_want, std::uint16_t(want))) > 0x6AAA) {
      ai.skid = 0.2f;  // 801A8F1C
      ai.skid_yaw = want;
    }
  } else {
    if (0.0f < g.speed) ai.skid_yaw = want;
    ai.skid -= dt;
    if (ai.skid <= 0.0f) c.yaw_want = std::uint16_t(ai.skid_yaw);
  }
  if ((c.chr->flags() & 0x1000100) == 0x1000000) {  // (zipup without orientate: upright again)
    c.mode = 0;
    c.rx = turn_toward(8.0f, c.rx, ai.state == 0x14 ? std::uint16_t(ai.x794) : 0, dt);  // (DAT_801A8F18)
    c.rz = turn_toward(8.0f, c.rz, 0, dt);
  }
  // The turn target by state (800E8B1C's switch).
  // 0x19, 0x12, 0x16, 0x24, 0x1B, 0xC, a zip-up (0x14) and the jump off it (0, kind 6) keep +0x1068 (LAB_800E92F4).
  // The lunge's / grip's target: +0x678 still there and alive (+0x20C 0x80080000, +0x28F 0), else the Force object (+0x640).
  auto lunge_target = [&]() -> const float* {
    if (ai.x678) return ((ai.x678->f20c & 0x80080000u) == 0x80080000u && !ai.x678->dead) ? ai.x678->pos : nullptr;
    if (ai.x640 >= 0 && std::size_t(ai.x640) < ForceObjects().size()) return ForceObjects()[std::size_t(ai.x640)].cur;
    return nullptr;
  };
  // The block's (0xD: +0x688 / +0x67C / +0x648) and the dodge's (0x1C: +0x684 / +0x680 / +0x644) threat: a live bolt (+0xE3)
  // at +0x84, else a creature with +0x20C 0x80000 alive, else a live part (+0x128 bit 31) at m[3].
  auto threat = [](const void* bolt, const Creature* cr, const void* part) -> const float* {
    if (bolt) {
      const Blast* bl = static_cast<const Blast*>(bolt);
      return bl->active ? bl->pos : nullptr;
    }
    if (cr) return ((cr->f20c & 0x80000u) && !cr->dead) ? cr->pos : nullptr;
    if (part) {
      const Part* pt = static_cast<const Part*>(part);
      if (pt->state & 0x80000000u) return pt->m[3];
    }
    return nullptr;
  };
  auto face = [&](const float* t, int add) {
    c.yaw_want = std::uint16_t(gc::fn_8000ABDC(t[0] - c.pos[0], t[2] - c.pos[2]) + add);
  };
  const int st = ai.state;
  if (st == 0x19 || st == 0x12 || st == 0x16 || st == 0x24 || st == 0x1B || st == 0xC || (st == 0 && ai.x7be == 6) ||
      st == 0x14) {
  } else if (st == 0x1A || st == 0x1F || st == 0x20) {
    // The grip (0x1F) / held (0x20) / 0x1A: toward the target; none: kept.
    if (const float* t = lunge_target()) face(t, 0);
  } else if (st == 0x28) {
    // Pushed back (800F77A4): toward the source's centre (+0x90) from the position (+0x6C); no source: kept.
    float r;
    if (const Creature* src = CreatureForceBackSource(&r)) face(src->mid, 0);
  } else if (st == 0x22) {
    // ForceFreeze's hold: toward the victim (+0x650).
    if (ai.x650) face(ai.x650->pos, 0);
  } else if (st == 0x21) {
    // The Force on a part (+0x64C): toward it from the centre while it is alive.
    if (const Part* p = ai.x64c)
      if (p->state & 0x80000000u) c.yaw_want = std::uint16_t(gc::fn_8000ABDC(p->m[3][0] - c.mid[0], p->m[3][2] - c.mid[2]));
  } else if (st == 9) {
    c.yaw_want = std::uint16_t(ai.force_yaw);  // (+0x790)
  } else if (st == 0x13) {
    // Unless +0x7D2: away from the target.
    if (!ai.x7d2)
      if (const float* t = lunge_target()) face(t, -0x8000);
  } else if (st == 5) {
    // The swing: toward the target outside its window (+0x7B6) and before its last swing's event (+0x7B8).
    if (!ai.x7b6 && !ai.x7b8)
      if (const float* t = lunge_target()) face(t, 0);
  } else if (st == 0xD) {
    // The block: toward what it blocks until past the first wait (+0x7C1).
    if (!ai.x7c1)
      if (const float* t = threat(ai.x688, ai.x67c, ai.x648)) face(t, 0);
  } else if (st == 0x1C) {
    // The dodge: toward what is coming at it.
    if (const float* t = threat(ai.x684, ai.x680, ai.x644)) face(t, 0);
  } else if (st == 0 && ai.x7be == 3) {
    // The lunge: toward its target.
    if (const float* t = lunge_target()) face(t, 0);
  } else if (c.pulled) {
    // Every other state: the magnet's pull point (+0xEF8), whatever the state's flags,
    face(c.xef8, 0);
  } else if (const float* t = static_cast<const float*>(g.target); t && !(state_flags(st) & 1)) {
    // else the pad's target (+0x54) unless the state has flag 1,
    face(t, 0);
  } else if (0.0f < g.speed && !(state_flags(st) & 1) && ai.skid <= 0.0f && (st != 0x17 || c.type == 0xF) &&
             (st != 0 || ai.x7be == 0 || ai.x7be == 5)) {
    // else the stick while moving (not in 0x17 except type 0xF; the jump only for kinds 0 / 5).
    c.yaw_want = std::uint16_t(want);
  }
  float rate = 8.0f;  // 801A8F18
  if (ai.state != 0x20) rate *= info_f(c, 0x98);
  c.yaw = turn_toward(rate, c.yaw, c.yaw_want, dt);
  c.ry = c.yaw;
  // +0xF40: in a tube (0x15) its speed, else 0 (DAT_801A8F14).
  c.tvel[1] = (ai.state == 0x15 && ai.tube < Tubes().size()) ? Tubes()[ai.tube].speed : 0.0f;
  float acc = info_f(c, 0x4C);  // (type 0x3C in state 0x1B: 10)
  // A push (+0x210 / +0x218, 801031E0) is the target this frame and is used up (then LAB_800E9F54, the
  // acceleration). Else anims with their own travel speed (record +0x20) move by it.
  const bool pushed = c.push[0] != 0.0f || c.push[1] != 0.0f;
  const float own = (!pushed && ai.state != 5) ? anim_travel(c, anim_playing(c.anim)) : 0.0f;
  if (pushed) {
    c.tvel[0] = c.push[0];
    c.tvel[2] = c.push[1];
    c.push[0] = c.push[1] = 0.0f;
  } else if (own != 0.0f) {
    c.tvel[0] = NuSin(c.yaw_want) * own;
    c.tvel[2] = NuCos(c.yaw_want) * own;
  } else if (state_flags(ai.state) & 2) {
    // (LAB_800E940C's chain, in the original's order.) The states with flag 2: still.
    c.tvel[0] = c.tvel[2] = 0.0f;
  } else if (ai.state == 0x26 || ai.state == 0x28) {
    // Knocked back (0x26) / pushed back (0x28): backward along +0x1068 at 1.2 (DAT_80409730 / 9738).
    c.tvel[0] = -NuSin(c.yaw_want) * 1.2f;
    c.tvel[2] = -NuCos(c.yaw_want) * 1.2f;
  } else if (ai.state == 0 && ai.x7be == 3) {
    // The lunge: within 3 radii (DAT_801A8F24, x / z) of its Force object, back along +0x1068 by distance / 3r;
    // else along +0x1068 at info +0x54.
    float v = info_f(c, 0x54);
    if (ai.x640 >= 0 && std::size_t(ai.x640) < ForceObjects().size()) {
      const float* o = ForceObjects()[std::size_t(ai.x640)].cur;
      const float dx = c.mid[0] - o[0], dz = c.mid[2] - o[2];
      const float d2 = dx * dx + dz * dz;  // 8000CDFC
      const float r3 = c.radius * 3.0f;
      if (d2 < r3 * r3) v = -(float(gc::fn_8000ECA4(d2)) / r3);
    }
    c.tvel[0] = NuSin(c.yaw_want) * v;
    c.tvel[2] = NuCos(c.yaw_want) * v;
  } else if (ai.state == 0xD || ai.state == 0x1C) {
    // Blocking / dodging: with a bolt heading at it (+0x684), the stick moving (pad +0x28 > 0), the pad's flag 0x4000
    // off and (blocking) past the first wait (+0x7C1 0): along the stick's direction at info +0x18; else still.
    if (!ai.x684 || g.speed <= 0.0f || (g.flags & 0x4000) || (ai.state != 0x1C && ai.x7c1)) {
      c.tvel[0] = c.tvel[2] = 0.0f;
    } else {
      c.tvel[0] = NuSin(std::uint16_t(want)) * info_f(c, 0x18);
      c.tvel[2] = NuCos(std::uint16_t(want)) * info_f(c, 0x18);
    }
  } else if (ai.state == 0x1B || ai.state == 0x1E || ai.state == 0x24) {
    c.tvel[0] = c.tvel[2] = 0.0f;
  } else if (ai.state == 0x20) {
    // Held by the grip (800F5504): away from the gripper's centre at 2.5 (DAT_80409728); no gripper: still.
    if (ai.x678) {
      const std::uint16_t a = std::uint16_t(gc::fn_8000ABDC(c.mid[0] - ai.x678->mid[0], c.mid[2] - ai.x678->mid[2]));
      c.tvel[0] = NuSin(a) * 2.5f;
      c.tvel[2] = NuCos(a) * 2.5f;
    } else {
      c.tvel[0] = c.tvel[2] = 0.0f;
    }
  } else if (ai.state == 0x1D || ai.state == 1 || ai.state == 2 || ai.state == 3 || ai.state == 4 ||
             ai.state == 0xE || ai.state == 0xF || ai.state == 0xA || (ai.state == 0xB && c.type != 0x1F) ||
             ai.state == 0x1A || ai.state == 0x21 || ai.state == 0x1F || ai.state == 0x16 || ai.state == 9 ||
             ai.state == 0x11 || (ai.state == 0x17 && c.type != 0xF) || ai.state == 0x18 ||
             (ai.state == 0 && ai.x7be == 4)) {
    // The landings and the states listed with them (LAB_800E9A14): along +0x1068 at the travel speed of the shot's
    // anim (+0x79C) in state 0xB, of anim 0xC in state 2 (80095688), else (and when 0) still.
    const float v = ai.state == 0xB ? anim_travel(c, ai.x79c) : ai.state == 2 ? anim_travel(c, 0xC) : 0.0f;
    c.tvel[0] = NuSin(c.yaw_want) * v;
    c.tvel[2] = NuCos(c.yaw_want) * v;
  } else if (ai.state == 5) {
    // The swing: after its window / its event 1 (+0x7B6, +0x7B8, +0x7CD) still, the velocity (+0x78 / +0x80) too;
    // else within 3 radii of the Force object (+0x640) back by distance / 3r (as the lunge), else along +0x1068 at
    // the swing anim's (+0x798) travel speed.
    if (ai.x7b6 || ai.x7b8 || ai.x7cd) {
      c.vel[0] = c.vel[2] = 0.0f;
      c.tvel[0] = c.tvel[2] = 0.0f;
    } else {
      float v = anim_travel(c, ai.x798);
      if (ai.x640 >= 0 && std::size_t(ai.x640) < ForceObjects().size()) {
        const float* o = ForceObjects()[std::size_t(ai.x640)].cur;
        const float dx = c.mid[0] - o[0], dz = c.mid[2] - o[2];
        const float d2 = dx * dx + dz * dz;  // 8000CDFC
        const float r3 = c.radius * 3.0f;
        if (d2 < r3 * r3) v = -(float(gc::fn_8000ECA4(d2)) / r3);
      }
      c.tvel[0] = NuSin(c.yaw_want) * v;
      c.tvel[2] = NuCos(c.yaw_want) * v;
    }
  } else if (ai.state == 0 && ai.x7be == 2) {
    // The back / front flip (kind 2): along +0x1068 at info +0x18, backward when +0x7BF is 1.
    const float v = ai.x7bf ? -info_f(c, 0x18) : info_f(c, 0x18);
    c.tvel[0] = NuSin(c.yaw_want) * v;
    c.tvel[2] = NuCos(c.yaw_want) * v;
  } else if (ai.state == 0 && ai.x7be == 6) {
    // Off a zip-up: across at +0x6F0 along +0x1068.
    c.tvel[0] = NuSin(c.yaw_want) * ai.x6f0;
    c.tvel[2] = NuCos(c.yaw_want) * ai.x6f0;
  } else if (ai.state == 0x19) {
    // Along +0x1068 at the state's anim's (+0x7A6) travel speed (80095688).
    const float v = anim_travel(c, ai.x7a6);
    c.tvel[0] = NuSin(c.yaw_want) * v;
    c.tvel[2] = NuCos(c.yaw_want) * v;
  } else if (ai.state == 0xC) {
    // At a panel (800FAB34): pulled to its lock spline's point 0 at 3 x the x / z distance (DAT_801A8F24); no panel:
    // still. The stick doesn't move it.
    if (const Obstacle* o = ai.x68c; o && o->lock) {
      float p0[3];
      o->lock->point(0, p0);
      c.tvel[0] = (p0[0] - c.pos[0]) * 3.0f;
      c.tvel[2] = (p0[2] - c.pos[2]) * 3.0f;
    } else {
      c.tvel[0] = c.tvel[2] = 0.0f;
    }
  } else if (ai.state == 0x12) {
    // A vent's first stage (+0x7CA 1): pulled to the end entered (+0x7C9: point 3, else 0) at 5 x the x / z distance
    // (DAT_801A8F28); the other stages leave the aim as it was (vent_crawl places the creature).
    if (ai.x7ca == 1 && ai.x628 && ai.x628->spline) {
      float p[3];
      ai.x628->spline->point(ai.x7c9 ? 3 : 0, p);
      c.tvel[0] = (p[0] - c.pos[0]) * 5.0f;
      c.tvel[2] = (p[2] - c.pos[2]) * 5.0f;
    }
  } else if (ai.state == 0x14) {
    // In a zip-up: toward its point 1 at 2 (DAT_801A8F2C; 8000EDF8, 8000CB74, 8000CA1C), all three axes.
    const std::vector<Zipup>& zs = Zipups();
    if (ai.zipup >= 0 && std::size_t(ai.zipup) < zs.size()) {
      float p1[3];
      zs[std::size_t(ai.zipup)].spline->point(1, p1);
      float d[3] = {p1[0] - c.pos[0], p1[1] - c.pos[1], p1[2] - c.pos[2]};
      const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
      for (int k = 0; k < 3; ++k) c.tvel[k] = l > 0.0f ? d[k] / l * 2.0f : 0.0f;
    }
  } else if (ai.state == 0x13) {
    // Along +0x1068 at anim 0x2D's travel speed while +0x7A6 is 0x2D, else at info +0x18.
    const float v = ai.x7a6 == 0x2D ? anim_travel(c, 0x2D) : info_f(c, 0x18);
    c.tvel[0] = NuSin(c.yaw_want) * v;
    c.tvel[2] = NuCos(c.yaw_want) * v;
  } else if (ai.state == 0x10 && (c.f20c & 0x1000000u)) {
    // A player in state 0x10: along +0x1068 at info +0x18.
    c.tvel[0] = NuSin(c.yaw_want) * info_f(c, 0x18);
    c.tvel[2] = NuCos(c.yaw_want) * info_f(c, 0x18);
  } else if (g.flags & 0x4000) {
    c.tvel[0] = c.tvel[2] = 0.0f;
  } else if (g.speed <= 0.0f) {
    c.tvel[0] = c.tvel[2] = 0.0f;
    if (jet_slow(c)) acc *= 0.3f;  // DAT_801A8F44
  } else {
    float v = g.speed;
    const float k = 1.0f;  // (on a slope (+0x28B, not type 0xF): 1 - 2 slope x 0.3, from terrain: not ported)
    if (c.type == 0x1D || c.type == 0x1E) {
      // The protocol droids: in the plain state while +0x758 runs (0.5 s after a "no panel" line, 800FAB34):
      // info +0x18 x 0.6 / 3 (DAT_801A8F40, 8F24), x 2 above (tiptoe + walk) / 2 up to (walk + run) / 2, x 3 above.
      if (ai.state == -1 && 0.0f < ai.x758) {
        const float tip = info_f(c, 0x10), walk = info_f(c, 0x14), run = info_f(c, 0x18);
        v = run * 0.6f / 3.0f;
        if ((tip + walk) * 0.5f < g.speed) v *= (g.speed <= (walk + run) * 0.5f) ? 2.0f : 3.0f;  // (DAT_801A8F30)
      }
    } else if (c.type == 1) {
      if (c.anim.want == 6) v *= 0.5f;  // (+0x4E the fall anim; DAT_801A8F30)
    } else if (c.type == 0xF) {
      // Type 0xF: hovering slow (+0x7CB 1 and state 7, the weapon away or +0x7CC 2), state 0x17, or
      // state 0 with the jump anim 0x4F: info +0x18 / 3 by the stick (x 2 / x 3 as the protocol droids'); else with
      // the weapon away or being drawn / put away (+0x7CC): the fall anim 6 playing -> info +0x18 x 0.7 / 3 (DAT_801A8F38)
      // by the stick, else (not state 0) the tiptoe speed info +0x10; else (armed, moving) info +0x18.
      const bool armed = ai.saber != 0 && ai.x7cc == 0;
      if (jet_slow(c) || ai.state == 0x17 || (ai.state == 0 && ai.x7a0 == 0x4F)) {
        v = by_stick(c, info_f(c, 0x18) / 3.0f, g.speed);
      } else if (!armed) {
        if (anim_time_of(c, 6)) v = by_stick(c, info_f(c, 0x18) * 0.7f / 3.0f, g.speed);
        else if (ai.state != 0) v = info_f(c, 0x10);
      } else {
        v = info_f(c, 0x18);
      }
    } else if (c.type == 0x43) {
      // Type 0x43: hovering (+0x7CB 1) info +0x18 / 3 by the stick, else the walk speed info +0x14.
      v = ai.x7cb == 1 ? by_stick(c, info_f(c, 0x18) / 3.0f, g.speed) : info_f(c, 0x14);
    } else if (c.type == 0x4D) {
      if (anim_playing(c.anim) == 6) v = info_f(c, 0x18) * 6.0f;  // (800956C0; DAT_801A8F3C)
    }
    static const bool strace = std::getenv("LSW_TRACE_TYPE_SPEED") != nullptr;  // (not in the original)
    if (strace && (c.type == 1 || c.type == 0xF || c.type == 0x43 || c.type == 0x4D))
      std::fprintf(stderr, "[type speed] type 0x%X state %d x7cb %d anim %d stick %.2f: speed %.2f\n", c.type, ai.state,
                   ai.x7cb, c.anim.want, g.speed, v);
    if (c.f28 & 0x2000) v *= info_f(c, 0x1C);
    c.tvel[0] = NuSin(std::uint16_t(want)) * v * k;
    c.tvel[2] = NuCos(std::uint16_t(want)) * v * k;
    if (jet_slow(c)) acc *= 0.3f;  // DAT_801A8F44
  }
  // (Ground surface acceleration factors 801DCA34 (+0x289): terrain not ported.)
  // Going down in a hazard (AI +0x7D5): the aim's x / z fade out over a second (x (1 - AI +0x784), 0 from 1 on,
  // DAT_801A8F34); with +0x7D5 2 halved too (DAT_801A8F30), and then (also past the second) the pad shakes (800ABFCC
  // of GameRand / 65536 x 0.5) and the table's entry 0x3A (+8 + 0x488) trails 800957E0(60, dt) particles at the centre's
  // x / z and the flagged level (+0x224).
  if (ai.x7d5 != 0) {
    bool shake = ai.x7d5 == 2;
    if (1.0f <= ai.x784) {
      c.tvel[0] = c.tvel[2] = 0.0f;
    } else {
      const float k = 1.0f - ai.x784;
      c.tvel[0] *= k, c.tvel[2] *= k;
      if (ai.x7d5 == 2) c.tvel[0] *= 0.5f, c.tvel[2] *= 0.5f;
    }
    if (shake) {
      CreatureRumble(&c, float(double(GameRand())) * 1.5259022e-05f * 0.5f);  // (DAT_801A8F50, 8F30)
      const LevelWorld* w = CurrentWorld();
      const EffectTable* t = w ? LevelEffects(*w) : nullptr;
      if (EffectId(t, 0x3A) != -1) {
        const int n = EffectCountPerFrame(60.0f, dt);  // (DAT_801A8F54)
        if (0 < n) {
          const float p[3] = {c.mid[0], c.flagged, c.mid[2]};
          EffectTrail(t, 0x3A, p, n, 0, 0);  // 80063E40(effect, p, n, 0, 0)
        }
      }
    }
  }
  // Factory_B's belt (LAB_800EA0E8): not pushed this frame, on the ground (+0x285), on a surface (+0x289 != -1)
  // with flag 0x200 in the surface table (801DCA3A + 8 t: types 0x1C / 0x1D), level 0x42 (world +0x198), the
  // conveyor not stopped and its cut (minicut 0x33, 8011EBF4) at frame 32 or past (DAT_801A8F58): the aim -0.575
  // along x (DAT_804092C0).
  if (!pushed && c.grounded && std::int8_t(c.surface) != -1 &&
      (gc::load<std::uint16_t>(0x801DCA3Au + 8u * std::uint32_t(std::int8_t(c.surface))) & 0x200)) {
    const LevelWorld* w = CurrentWorld();
    if (w && w->level == 0x42 && ConveyorState() != 2)
      if (const NuGCutInstance* cut = MinicutInstance(0x33); cut && 32.0f <= cut->time) c.tvel[0] -= 0.575f;
  }
  // States 0x14 / 0x15 (zip-up, tube): all three eased toward the aim (x / z at the acceleration, y at info
  // +0x4C, each at most 1), and nothing else (LAB_800EA478).
  if (std::uint8_t(ai.state - 0x14) < 2) {
    const float fx = std::min(acc * dt, 1.0f), fy = std::min(info_f(c, 0x4C) * dt, 1.0f);
    for (int k = 0; k < 3; k += 2) c.vel[k] += (c.tvel[k] - c.vel[k]) * fx;
    c.vel[1] += (c.tvel[1] - c.vel[1]) * fy;
    return;
  }
  // The acceleration factor (AI +0x734): with AI +0x7B0 0x10000000 (800A76AC's slope push lifted the last move) and on
  // the ground (+0x285), the speed's share of the aim's (8000CB50 |+0x78| / |+0xF3C|, 0 without an aim; past 1 mirrored:
  // 2 - r) picks a goal: under 0.7 5, under 0.8 4, under 0.9 3, else 2 - (r - 0.9) / 0.1 below 1 and 1 from 1 on; +0x734
  // eased toward it at 5 / s (DAT_801A8F28), and over 1 it scales the x / z acceleration. Else +0x734 = 1 (DAT_801A8F34).
  if ((ai.x7b0 & 0x10000000u) && c.grounded) {
    const float sv = std::sqrt(c.vel[0] * c.vel[0] + c.vel[1] * c.vel[1] + c.vel[2] * c.vel[2]);
    const float st = std::sqrt(c.tvel[0] * c.tvel[0] + c.tvel[1] * c.tvel[1] + c.tvel[2] * c.tvel[2]);
    float r = 0.0f;  // DAT_801A8F14
    if (0.0f < st) r = sv / st;
    if (1.0f < r) r = 1.0f - (r - 1.0f);
    float goal;
    if (r < 0.7f) goal = 5.0f;          // DAT_801A8F38, 8F28
    else if (r < 0.8f) goal = 4.0f;     // DAT_801A8F5C, 8F60
    else if (r < 0.9f) goal = 3.0f;     // DAT_801A8F64, 8F24
    else goal = r < 1.0f ? 2.0f - (r - 0.9f) / 0.1f : 1.0f;  // DAT_801A8F2C, 8F68
    if (goal < ai.x734) {
      ai.x734 -= dt * 5.0f;
      if (ai.x734 < goal) ai.x734 = goal;
    } else if (ai.x734 < goal) {
      ai.x734 += dt * 5.0f;
      if (goal < ai.x734) ai.x734 = goal;
    }
    if (1.0f < ai.x734) acc *= ai.x734;
  } else {
    ai.x734 = 1.0f;
  }
  float f = acc * dt;
  if (1.0f < f) f = 1.0f;
  c.vel[0] += (c.tvel[0] - c.vel[0]) * f;
  c.vel[2] += (c.tvel[2] - c.vel[2]) * f;
}

// 800F8414: the walking anim by the pad's speed: tiptoe 5 at most half way from tiptoe to walk speed, run 4
// past half way from walk to run, else walk 0 (special variants for Grievous unarmed / a saber hum / water).
void choose_locomotion(Creature& c, bool by_speed, bool alt) {
  const bool grievous = c.type == 0x4A && c.ai.saber == 0;
  const float s = c.ai.pad ? c.ai.pad->speed : 0.0f;
  const float tip = info_f(c, 0x10), walk = info_f(c, 0x14), run = info_f(c, 0x18);
  std::int16_t& want = c.anim.want;
  if (by_speed && s <= (tip + walk) * 0.5f) {
    if (grievous && slot_has(c, 0x51)) want = 0x51;
    else if (alt && c.ai.x6bc == 1.0f && slot_has(c, 0x45)) want = 0x45;
    else want = 5;
    return;
  }
  if ((walk + run) * 0.5f < s) {
    if (grievous && slot_has(c, 0x53)) want = 0x53;
    else if (alt && c.ai.x6bc == 1.0f && slot_has(c, 0x1A)) want = 0x1A;
    else want = 4;
    return;
  }
  if (grievous && slot_has(c, 0x52)) want = 0x52;
  else if (alt && c.ai.x6bc == 1.0f && slot_has(c, 0x46)) want = 0x46;
  else if (slot_has(c, 0x5F) && (c.f28 & 0x2000)) want = 0x5F;
  else want = 0;
}

bool is_locomotion(int a) { return a == 5 || a == 0x45 || a == 0 || a == 0x46 || a == 4 || a == 0x1A; }

// 800F8618: a run that slows keeps its run anim for 0.1 s (+0x79E / +0x72C); info +0x50 into +0x6C4 while
// not walking. (80094F98 = DAT_80408DE4, 2 from GameInit: the rule runs.)
void hold_run(Creature& c, float dt) {
  CreatureAI& ai = c.ai;
  std::int16_t& want = c.anim.want;
  if (want != 5) {
    if (!is_locomotion(want)) ai.x6c4 = info_f(c, 0x50);
    if (!is_locomotion(want) && want != 1 && want != 0x1C) {
      ai.run_hold = -1;
      ai.run_hold_t = 0.1f;  // 801A9484
      return;
    }
  }
  const int last = c.anim.last;
  if (!is_locomotion(last)) {
    ai.run_hold = -1;
    ai.run_hold_t = 0.1f;
    return;
  }
  if (ai.run_hold != -1) {
    ai.run_hold_t -= dt;
    if (ai.run_hold_t <= 0.0f) {
      ai.run_hold = -1;
      return;
    }
    want = ai.run_hold;
    return;
  }
  ai.run_hold_t = 0.1f;
  if ((last != 4 && last != 0x1A) || want == 4 || last == 0x1A) return;
  want = std::int16_t(last);
  ai.run_hold = std::int16_t(last);
}

// 800ABEB0(c, n): the idle variants' reset: +0x50 = 1 (the plain idle), +0x24 = 0, +0x28 = 800B9ED4 / 65535 x 7 + 8;
// n > 0 also +0x20 = 0, n > 1 also +0x52 = -1 (AddCreature 800A55D4 and the spawn 800A3224 pass 2).
void idle_reset(Creature& c, int n) {
  AnimState& a = c.anim;
  a.idle_anim = 1;
  a.idle_t2 = 0.0f;  // DAT_8019FEC0
  a.idle_len = float(int(GameRand())) * 1.5259022e-5f * 7.0f + 8.0f;  // DAT_8019FED0 / D4 / D8
  if (0 < n) {
    a.idle_t = 0.0f;
    if (1 < n) a.idle_prev = -1;
  }
}

// 800A5A3C: an idle variant: one of the slot's anims whose list record has flag 0x10 (idle), at random, not the
// last one (+0x52) when there are two or more; none: back to the plain idle for 8..15 s. The variant plays
// minreps (+0x0A) .. maxreps (+0x0B) times (1 when its record lacks flag 2, cycle): +0x28 = 80092E18(0, 0, type,
// anim, 0) x reps - the record's +0x10 (DAT_8040AF3C, left by 80092E18), +0x24 = 0.
void idle_pick(Creature& c) {
  AnimState& a = c.anim;
  int list[kCharAnims], n = 0;
  for (int k = 0; k < kCharAnims; ++k)
    if (c.slot->data[k] && c.slot->anims[k] && (c.slot->anims[k]->flags & 0x10)) list[n++] = k;
  if (n < 1) {
    a.idle_anim = 1;
    a.idle_t2 = 0.0f;  // DAT_8019FC10
    a.idle_len = float(int(GameRand())) * 1.5259022e-5f * 7.0f + 8.0f;  // DAT_8019FC20 / 24 / 28
    return;
  }
  int v;
  do {
    v = n < 2 ? list[0] : list[int(GameRand()) / (0xFFFF / n + 1)];
    a.idle_anim = std::int16_t(v);
  } while (2 <= n && a.idle_anim == a.idle_prev);
  const CharAnim& r = *c.slot->anims[v];
  int reps = 1;
  const int lo = r.minreps, hi = r.maxreps;
  if (lo != 0) {
    reps = lo;
    if (hi != 0 && lo < hi) reps = lo + int(GameRand()) / (0xFFFF / (hi - lo) + 1);
  }
  a.idle_prev = a.idle_anim;
  if (1 < reps && !(r.flags & 2)) reps = 1;
  a.idle_t2 = 0.0f;
  a.idle_len = anim_left(c, v, 0.0f) * float(reps) - r.f[1];
}

// 800A5C64 (every anim callback, after the anim is chosen): with a slot, while the idle (1) is asked for, +0x20 and
// +0x24 count up; at +0x28 the plain idle turns into a variant (800A5A3C) and a variant back into the plain idle
// (8..15 s); the anim asked for = +0x50. Any other anim: +0x50 = 1, +0x24 = +0x20 = 0, +0x28 = 8..15 s.
void idle_variants(Creature& c, float dt) {
  if (!c.slot) return;
  AnimState& a = c.anim;
  if (a.want == 1) {
    a.idle_t2 += dt;  // DAT_80408E9C
    a.idle_t += dt;
    if (a.idle_len <= a.idle_t2) {
      if (a.idle_anim == 1) {
        idle_pick(c);
      } else {
        a.idle_anim = 1;
        a.idle_t2 = 0.0f;  // DAT_8019FC2C
        a.idle_len = float(int(GameRand())) * 1.5259022e-5f * 7.0f + 8.0f;  // DAT_8019FC38 / 3C / 40
        a.idle_t = 0.0f;
      }
    }
    a.want = a.idle_anim;
  } else {
    a.idle_anim = 1;
    a.idle_t2 = 0.0f;
    a.idle_len = float(int(GameRand())) * 1.5259022e-5f * 7.0f + 8.0f;
    a.idle_t = 0.0f;
  }
  static const bool trace = std::getenv("LSW_TRACE_IDLE") != nullptr;  // (not in the original)
  if (trace && a.want != 1 && a.want == a.idle_anim && a.idle_t2 == 0.0f)
    std::fprintf(stderr, "[idle] creature %p type 0x%X: idle variant anim %d for %.2f s\n", static_cast<void*>(&c),
                 c.type, a.idle_anim, a.idle_len);
}

// 800FB26C: an anim by state (+0x7A2 forced first); true when it chose one.
bool state_anim(Creature& c) {
  if (c.ai.forced != -1) {
    c.anim.want = c.ai.forced;
    return true;
  }
  std::int16_t& want = c.anim.want;
  switch (c.ai.state) {
    case 1: want = 8; return true;
    case 0x1D: want = 0x50; return true;
    case 2: want = (c.ai.x7ce && slot_has(c, 0x17)) ? 0x17 : 0xC; return true;
    case 3: want = 0xF; return true;
    case 0xE: want = 0x24; return true;
    case 0xF: want = 0x26; return true;
    case 4: want = c.ai.x7bf == 0 ? 0x15 : 0xF; return true;
    default: return false;
  }
}

// The fall anim's timer (the tail of both callbacks).
void fall_timer(Creature& c, bool grievous, float dt) {
  const int w = c.anim.want;
  const bool fall = w == 6 || ((c.chr->flags() & 0x20) && (w == 0x2C || w == 0x5A || w == 0x5B)) ||
                    (grievous && w == 0x54);
  c.ai.fall_t = fall ? c.ai.fall_t + dt : 0.0f;
}

void jump_anim(Creature& c, float dt);  // 800FB024 (below)

// 800FD538 (the jedi) / 800FC98C (most others), the plain state's part: fall 6, idle 1 when on the ground,
// then the walking anims by speed.
void choose_anim(Creature& c, std::uint32_t cb, float dt) {
  CreatureAI& ai = c.ai;
  std::int16_t& want = c.anim.want;
  const bool grievous = c.type == 0x4A && ai.saber == 0;
  if (cb == kAnimGungan && (ai.state == 0x19 || ai.state == 0x20)) {
    // 800FE40C's first part: state 0x19 +0x7A6, 0x20 0x2F; then 800A5C64 and the fall timer only.
    want = ai.state == 0x19 ? ai.x7a6 : std::int16_t(0x2F);
    idle_variants(c, dt);  // 800A5C64
    fall_timer(c, false, dt);
    return;
  }
  if (cb == kAnimBoy && (ai.state == 0x19 || ai.state == 0x20)) {
    // 800FFB84's first part: state 0x19 +0x7A6, 0x20 0x2F; then 800A5C64 and the fall timer only.
    want = ai.state == 0x19 ? ai.x7a6 : std::int16_t(0x2F);
    idle_variants(c, dt);  // 800A5C64
    fall_timer(c, grievous, dt);
    return;
  }
  if (cb == kAnimProtocol && (ai.state == 0x19 || ai.state == 0x1B || ai.state == 0x20 || c.pulled)) {
    // 800FFF50's first part: states 0x19 / 0x1B +0x7A6, 0x20 0x2F, the magnet's pull point (+0xEF8) the fall anim
    // by +0x7D7 (2 0x5A, 1 0x5B, 3 0x2C, else 6); then 800A5C64 and the fall timer only.
    if (ai.state == 0x19 || ai.state == 0x1B) want = ai.x7a6;
    else if (ai.state == 0x20) want = 0x2F;
    else want = ai.x7d7 == 2 ? 0x5A : ai.x7d7 == 1 ? 0x5B : ai.x7d7 == 3 ? 0x2C : 6;
    idle_variants(c, dt);  // 800A5C64
    fall_timer(c, grievous, dt);
    return;
  }
  if (cb == kAnimR2 && (ai.state == 0x19 || ai.state == 0x1B || ai.state == 0x20 || (c.pulled && slot_has(c, 6)))) {
    // 800FE878's first part: states 0x19 / 0x1B +0x7A6, 0x20 0x2F, the magnet's pull point (+0xEF8) with anim 6
    // 6; then 800A5C64 and the fall timer only.
    if (ai.state == 0x19 || ai.state == 0x1B) want = ai.x7a6;
    else want = ai.state == 0x20 ? 0x2F : 6;
    idle_variants(c, dt);  // 800A5C64
    fall_timer(c, grievous, dt);
    return;
  }
  if (cb == kAnimDroid) {
    // 800FEE14's first part: states 0x19 / 0x1B +0x7A6, 0x1E (the walkie-talkie) 0x1B, 0x20 (or the magnet's pull
    // point +0xEF8 with anim 0x2F) 0x2F; then 800A5C64 and the fall timer only (no 800F8618).
    const int st = ai.state;
    int set = -1;
    if (st == 0x19 || st == 0x1B) set = ai.x7a6;
    else if (st == 0x1E) set = 0x1B;
    else if (st == 0x20 || (c.pulled && slot_has(c, 0x2F))) set = 0x2F;
    if (set != -1) {
      want = std::int16_t(set);
      idle_variants(c, dt);  // 800A5C64
      fall_timer(c, false, dt);
      return;
    }
  }
  if (cb == kAnimPK) {
    // 800FF1D8 (the PK droid): states 0x19 / 0x1B +0x7A6; 0x20 0x2F; a state with flag 8 and anim 6 (the plain
    // state's flags byte too: 0) the fall anim; the magnet's pull point +0xEF8 with anim 0x2F
    // 0x2F; else 800FC4F4 (fall / idle), then, unless the fall anim, 800F8414(c, 1, 0) when the pad moves (no
    // 0x4000), and 800F8618. Then 800A5C64 and the fall timer.
    const int st = ai.state;
    if (st == 0x19 || st == 0x1B) {
      want = ai.x7a6;
    } else if (st == 0x20) {
      want = 0x2F;
    } else if ((state_flags(st) & 8) && slot_has(c, 6)) {
      want = 6;
    } else if (c.pulled && slot_has(c, 0x2F)) {
      want = 0x2F;  // the magnet's pull point (+0xEF8)
    } else {
      want = 6;  // 800FC4F4: fall, or idle on the ground
      if (ai.x7d5 == 0) {
        const bool idle = c.grounded || 0.0f < ai.x6e8 || !slot_has(c, want) ||
                          (ai.fall_t < 0.2f && ai.x760 != 2000000.0f && ai.x760 < 0.25f && c.vel[1] < 0.0f);
        if (idle) want = 1;
      }
      if (want != 6 && ai.pad && !(ai.pad->flags & 0x4000) && 0.0f < ai.pad->speed)  // (DAT_801A9758)
        choose_locomotion(c, true, false);  // 800F8414(c, 1, 0)
      hold_run(c, dt);  // 800F8618
    }
    idle_variants(c, dt);  // 800A5C64
    fall_timer(c, grievous, dt);
    return;
  }
  if (cb == kAnimGonk) {
    // 801020C8 (the Gonk droid): states 0x19 / 0x1B +0x7A6; 0x20 0x2F; a state with flag 8 and anim 6 (the plain
    // state's flags byte too: 0) the fall anim; the magnet's pull point +0xEF8 with anim 0x2F
    // 0x2F; else 800FC4F4 (fall / idle), then, unless the fall anim, the walk 0 when the pad moves (no 0x4000,
    // speed > 0: DAT_801A995C), and 800F8618. Then 800A5C64 and the fall timer (+0x778).
    const int st = ai.state;
    if (st == 0x19 || st == 0x1B) {
      want = ai.x7a6;
    } else if (st == 0x20) {
      want = 0x2F;
    } else if ((state_flags(st) & 8) && slot_has(c, 6)) {
      want = 6;
    } else if (c.pulled && slot_has(c, 0x2F)) {
      want = 0x2F;  // the magnet's pull point (+0xEF8)
    } else {
      want = 6;  // 800FC4F4: fall, or idle on the ground
      if (ai.x7d5 == 0) {
        const bool idle = c.grounded || 0.0f < ai.x6e8 || !slot_has(c, want) ||
                          (ai.fall_t < 0.2f && ai.x760 != 2000000.0f && ai.x760 < 0.25f && c.vel[1] < 0.0f);
        if (idle) want = 1;
      }
      if (want != 6 && ai.pad && !(ai.pad->flags & 0x4000) && 0.0f < ai.pad->speed) want = 0;
      hold_run(c, dt);  // 800F8618
    }
    idle_variants(c, dt);  // 800A5C64
    fall_timer(c, grievous, dt);
    return;
  }
  if (cb == kAnimKaminoan) {
    // 801048FC (the Kaminoans): state 0x19 +0x7A6; else idle 1, a state with flag 8 and anim 6 the fall anim (the
    // plain state's flags byte too: 0), else 800F8414(c, 0, 0) when the pad moves (no 0x4000, speed > 0:
    // DAT_801A9AC0). Then 800A5C64. No 800F8618, no fall timer.
    const int st = ai.state;
    if (st == 0x19) {
      want = ai.x7a6;
    } else {
      want = 1;
      if ((state_flags(st) & 8) && slot_has(c, 6)) want = 6;
      else if (ai.pad && !(ai.pad->flags & 0x4000) && 0.0f < ai.pad->speed)
        choose_locomotion(c, false, false);  // 800F8414(c, 0, 0)
    }
    static const bool ktrace = std::getenv("LSW_TRACE_KAMINOAN") != nullptr;  // (not in the original)
    if (ktrace && want != c.anim.cur)
      std::fprintf(stderr, "[kaminoan] creature %p type 0x%X state %d speed %.2f: anim %d -> %d\n",
                   static_cast<void*>(&c), c.type, st, ai.pad ? ai.pad->speed : 0.0f, c.anim.cur, want);
    idle_variants(c, dt);  // 800A5C64
    return;
  }
  if (cb == kAnimKaadu || cb == kAnimFalumpaset) {
    // 80104738 (the Kaadu): state 0x19 +0x7A6; else idle 1, and 800F8414(c, 1, 0) when the pad moves (no 0x4000,
    // speed > 0: DAT_801A9AB4). 801047C0 (the Falumpaset): state 0x19 +0x7A6; else idle 1 unless the pad moves (no
    // 0x4000, speed > 0: DAT_801A9AB8), then walk 0, or run 4 above half the sum of the info's speeds +0x14 / +0x18
    // (DAT_801A9ABC). Both then 800A5C64. No 800F8618, no fall timer.
    const int st = ai.state;
    if (st == 0x19) {
      want = ai.x7a6;
    } else {
      want = 1;
      if (ai.pad && !(ai.pad->flags & 0x4000) && 0.0f < ai.pad->speed) {
        if (cb == kAnimKaadu) {
          choose_locomotion(c, true, false);  // 800F8414(c, 1, 0)
        } else {
          const std::uint8_t* info = c.chr->info()->raw;
          want = (bef32(info + 0x14) + bef32(info + 0x18)) * 0.5f < ai.pad->speed ? 4 : 0;
        }
      }
    }
    static const bool wtrace = std::getenv("LSW_TRACE_WILDLIFE") != nullptr;  // (not in the original)
    if (wtrace && want != c.anim.cur)
      std::fprintf(stderr, "[wildlife] creature %p type 0x%X state %d speed %.2f: anim %d -> %d (has %d)\n",
                   static_cast<void*>(&c), c.type, st, ai.pad ? ai.pad->speed : 0.0f, c.anim.cur, want,
                   int(slot_has(c, want)));
    idle_variants(c, dt);  // 800A5C64
    return;
  }
  if (cb == kAnimSuperDroid) {
    // 801018F4 (SuperBattleDroid): states 0x19 / 0x1B +0x7A6; 0x20 (or the magnet's pull point +0xEF8 with anim
    // 0x2F) 0x2F; those skip to 800A5C64 and the fall timer. Else 800FC4F4 (fall 6, or idle 1 on the
    // ground), then: 0xB the shot's anim +0x79C; 8 0x13; 7 0x12; a state with flag 8 and anim 6 the fall anim; else,
    // unless the anim is 6: the pad moving (no 0x4000, speed > 0, DAT_801A9934): above (walk + run) x 0.5 (info
    // +0x14 / +0x18, DAT_801A9938) 0x1A with the weapon out (+0x7B4, or +0x6BC > 0) else 4; slower 0x46 / 0; not
    // moving, the weapon out (+0x7B4) and anim 0x1C 0x1C. Then 800F8618, 800A5C64 and the fall timer.
    const int st = ai.state;
    if (st == 0x19 || st == 0x1B || st == 0x20 || (c.pulled && slot_has(c, 0x2F))) {
      want = (st == 0x19 || st == 0x1B) ? ai.x7a6 : std::int16_t(0x2F);
    } else {
      want = 6;  // 800FC4F4: fall, or idle on the ground
      if (ai.x7d5 == 0) {
        const bool idle = c.grounded || 0.0f < ai.x6e8 || !slot_has(c, want) ||
                          (ai.fall_t < 0.2f && ai.x760 != 2000000.0f && ai.x760 < 0.25f && c.vel[1] < 0.0f);
        if (idle) want = 1;
      }
      if (st == 0xB) want = ai.x79c;
      else if (st == 8) want = 0x13;
      else if (st == 7) want = 0x12;
      else if ((state_flags(st) & 8) && slot_has(c, 6)) want = 6;
      else if (want != 6) {
        const bool armed = ai.saber != 0 || 0.0f < ai.x6bc;
        if (ai.pad && !(ai.pad->flags & 0x4000) && 0.0f < ai.pad->speed) {
          if ((info_f(c, 0x14) + info_f(c, 0x18)) * 0.5f < ai.pad->speed) want = armed ? 0x1A : 4;
          else want = armed ? 0x46 : 0;
        } else if (ai.saber != 0 && slot_has(c, 0x1C)) {
          want = 0x1C;
        }
      }
      hold_run(c, dt);  // 800F8618
    }
    static const bool strace = std::getenv("LSW_TRACE_SUPER_DROID") != nullptr;  // (not in the original)
    static int sdseen = 0;
    if (strace && (want != c.anim.cur || sdseen++ < 4))
      std::fprintf(stderr, "[super droid] creature %p state %d speed %.2f: anim %d -> %d (has %d)\n",
                   static_cast<void*>(&c), st, ai.pad ? ai.pad->speed : 0.0f, c.anim.cur, want, int(slot_has(c, want)));
    idle_variants(c, dt);  // 800A5C64
    fall_timer(c, false, dt);  // (+0x778; type 0x4A's 0x54 rule never for this type)
    return;
  }
  if (cb == kAnimStap) {
    // 801046DC (the STAP): state 0xB the shot's anim +0x79C, else idle 1; 800A5C64; then the engine loop
    // "StapEngLp" (8006DCD4 at +0x90) every frame.
    want = ai.state == 0xB ? ai.x79c : 1;
    idle_variants(c, dt);  // 800A5C64
    SfxPlayName("StapEngLp", c.mid);
    static const bool strace = std::getenv("LSW_TRACE_STAP") != nullptr;  // (not in the original)
    static int sseen = 0;
    if (strace && (want != c.anim.cur || sseen++ < 4))
      std::fprintf(stderr, "[stap] creature %p state %d: anim %d -> %d (has %d)\n", static_cast<void*>(&c), ai.state,
                   c.anim.cur, want, int(slot_has(c, want)));
    return;
  }
  if (cb == kAnimKaminoDroid) {
    // 801049D0 (KaminoanDroid): state 0x1B +0x7A6; 0x20 0x2F; 0x23 anim 6 when the slot has it; the magnet's pull
    // point +0xEF8 with anim 0x2F 0x2F; else idle 1. No 800A5C64, no 800F8618, no fall timer.
    const int st = ai.state;
    if (st == 0x1B) want = ai.x7a6;
    else if (st == 0x20) want = 0x2F;
    else if (st == 0x23 && slot_has(c, 6)) want = 6;
    else if (c.pulled && slot_has(c, 0x2F)) want = 0x2F;
    else want = 1;
    static const bool ktrace = std::getenv("LSW_TRACE_KAMINO_DROID") != nullptr;  // (not in the original)
    static int kseen = 0;
    if (ktrace && (want != c.anim.cur || kseen++ < 4))
      std::fprintf(stderr, "[kamino droid] creature %p state %d: anim %d -> %d (has %d)\n", static_cast<void*>(&c), st,
                   c.anim.cur, want, int(slot_has(c, want)));
    return;
  }
  if (cb == kAnimRemote) {
    // 80104E24 (trainingremote): state 0x1B anim 0x47, state 0x23 anim 6 when the slot has it, else idle 1; while
    // the pad's speed > 0 (DAT_801A9AE0) "TrainDroidMove" (8006DCD4 at +0x90). No 800A5C64, no 800F8618.
    if (ai.state == 0x1B) want = 0x47;
    else if (ai.state == 0x23 && slot_has(c, 6)) want = 6;
    else want = 1;
    if (ai.pad && 0.0f < ai.pad->speed) SfxPlayName("TrainDroidMove", c.mid);
    static const bool rtrace = std::getenv("LSW_TRACE_REMOTE") != nullptr;  // (not in the original)
    if (rtrace && want != c.anim.cur)
      std::fprintf(stderr, "[remote] creature %p state %d speed %.2f: anim %d -> %d (slot %d, has 1 %d)\n",
                   static_cast<void*>(&c), ai.state, ai.pad ? ai.pad->speed : 0.0f, c.anim.cur, want, int(c.slot != nullptr),
                   int(slot_has(c, 1)));
    return;
  }
  if (cb == kAnimWa7 || cb == kAnimDexter) {
    // 80104F98 (WA-7) / 80104EFC (Dexter): +0x4E = 1 (idle); with the pad (AI +0x61C) not held still (+0x58 0x4000) and
    // its speed (+0x28) above 0 (DAT_801A9AF0 / AE8) 0 (the walk), WA-7 also looping "Dex_WaitBotMoveLp" at its
    // centre (8006DCD4, +0x90). Then 800A5C64. No states, no fall anim, no fall timer.
    want = 1;
    if (ai.pad && !(ai.pad->flags & 0x4000) && 0.0f < ai.pad->speed) {
      want = 0;
      if (cb == kAnimWa7) SfxPlayName("Dex_WaitBotMoveLp", c.mid);
    }
    idle_variants(c, dt);  // 800A5C64
    static const bool dtrace = std::getenv("LSW_TRACE_DINER") != nullptr;  // (not in the original)
    if (dtrace && want != c.anim.cur)
      std::fprintf(stderr, "[diner] creature %d type 0x%X speed %.2f: anim %d -> %d\n", c.index, c.type,
                   ai.pad ? ai.pad->speed : 0.0f, c.anim.cur, want);
    return;
  }
  if (cb == kAnimPod) {
    // 80100910 (the pods): idle 1; a playing player's pod (+0x20C 0x1000000, slot +0x284 != -1, type 0x22 / 0x78)
    // runs its clock DAT_80409770[slot] by dt x 30 (DAT_801A988C) x (anim 1's fpsec (record +0x14) / 30 when loaded),
    // wrapping at DAT_8040975C (less 1); +0x52 = 0x5E, 0x2A when the throttle (80409768[slot]) is below 0; +0x10 /
    // +0x14 = the clock; +0x54 = |throttle| (8000ED40). No 800A5C64, no fall timer.
    want = 1;
    const int p = c.player;
    if ((c.f20c & 0x1000000u) && p != -1 && (c.type == 0x22 || c.type == 0x78) && p >= 0 && p <= 1) {
      float r = dt * 30.0f;
      if (slot_has(c, 1)) r *= c.slot->anims[1]->f[2] / 30.0f;
      const float t = g_pod_rate[p] + r;
      g_pod_rate[p] = t;
      if (g_pod[0] <= t) g_pod_rate[p] = t - (g_pod[0] - 1.0f);
      const float thr = g_pod[3 + p];
      c.anim.x52 = thr < 0.0f ? 0x2A : 0x5E;
      c.anim.from_time = c.anim.to_time = g_pod_rate[p];
      c.anim.x54 = std::fabs(thr);
      static const bool ptrace = std::getenv("LSW_TRACE_POD_ANIM") != nullptr;  // (not in the original)
      static int pcount = 0;
      if (ptrace && (pcount++ % 30) == 0)
        std::fprintf(stderr, "[pod anim] type 0x%X slot %d clock %.2f wrap %.2f second %d weight %.3f\n", c.type, p,
                     g_pod_rate[p], g_pod[0], c.anim.x52, c.anim.x54);
    }
    return;
  }
  if (cb == kAnimGeonosian) {
    // 80101D10 (the Geonosian): state 0x19 +0x7A6, 0x20 0x2F (then only 800A5C64 and the fall timer); else 800FC4F4
    // (fall / idle), then state 0x17 0x4E, a state with flag 8 and anim 6 the fall anim (the plain state's flags
    // byte too: 0), 800FB26C, state 0xB the shot's anim +0x79C, 0x14 0x2E, the plain state with +0x7CB == 1 0x29
    // (0x11 when the pad's speed is 0 or less: DAT_801A9950), else, unless the fall anim, walk 0 when the pad moves
    // (no 0x4000, speed > 0; no 800F8414); then 800F8618. Then 800A5C64 and the fall timer.
    const int st = ai.state;
    if (st == 0x19) {
      want = ai.x7a6;
    } else if (st == 0x20) {
      want = 0x2F;
    } else {
      want = 6;  // 800FC4F4: fall, or idle on the ground
      if (ai.x7d5 == 0) {
        const bool idle = c.grounded || 0.0f < ai.x6e8 || !slot_has(c, want) ||
                          (ai.fall_t < 0.2f && ai.x760 != 2000000.0f && ai.x760 < 0.25f && c.vel[1] < 0.0f);
        if (idle) want = 1;
      }
      if (st == 0x17) want = 0x4E;
      else if ((state_flags(st) & 8) && slot_has(c, 6)) want = 6;
      else if (state_anim(c)) {
      } else if (st == 0xB) {
        want = ai.x79c;
      } else if (st == 0x14) {
        want = 0x2E;
      } else if (st == -1 && ai.x7cb == 1) {
        want = (ai.pad && 0.0f < ai.pad->speed) ? std::int16_t(0x29) : std::int16_t(0x11);
      } else if (want != 6 && ai.pad && !(ai.pad->flags & 0x4000) && 0.0f < ai.pad->speed) {
        want = 0;
      }
      hold_run(c, dt);  // 800F8618
    }
    static const bool gtrace = std::getenv("LSW_TRACE_GEONOSIAN") != nullptr;  // (not in the original)
    if (gtrace && want != c.anim.cur)
      std::fprintf(stderr, "[geonosian] creature %p state %d x7cb %d speed %.2f: anim %d -> %d\n",
                   static_cast<void*>(&c), st, ai.x7cb, ai.pad ? ai.pad->speed : 0.0f, c.anim.cur, want);
    idle_variants(c, dt);  // 800A5C64
    fall_timer(c, grievous, dt);
    return;
  }
  if (cb == kAnimFighter) {
    // 80104628 (the starfighters, part 453): idle 1; 800A5C64; then, when posed last frame (+0x290), level effect 5 at
    // 1 a second (80095750(DAT_801A9AA0 1.0, dt)) from slot locators 2 and 3 when the slot has them (+0x60 +0x1C /
    // +0x20): their world positions (AI +0x244 / +0x284 = locator matrices 2 / 3, row 3), moving with the creature's
    // velocity (+0x78) (80095A44).
    want = 1;
    idle_variants(c, dt);  // 800A5C64
    if (c.posed) {
      const int n = EffectCount(1.0f, dt);  // 80095750
      if (const LevelWorld* w = CurrentWorld()) {
        const EffectTable* t = LevelEffects(*w);
        for (int l = 2; l <= 3; ++l)
          if (c.slot && c.slot->locators[l]) EffectParticles(t, 5, c.ai.loc[l][3], n, c.vel);  // 80095A44
      }
      static const bool ftrace = std::getenv("LSW_TRACE_FIGHTER_ANIM") != nullptr;  // (not in the original)
      static long fseen = 0;
      if (ftrace && (fseen++ % 120) == 0)
        std::fprintf(stderr, "[fighter anim] creature %p: anim %d -> %d, locators 2 %d / 3 %d, %d particles\n",
                     static_cast<void*>(&c), c.anim.cur, want, int(c.slot && c.slot->locators[2]),
                     int(c.slot && c.slot->locators[3]), n);
    }
    return;
  }
  if (cb == kAnimGunship) {
    // 801048A8 (RepublicGunship): idle 1; state 0x29 -> 0x30, 0x2A -> 0x31; then 800A5C64. No 800F8618, no fall timer.
    want = 1;
    if (ai.state == 0x29) want = 0x30;
    else if (ai.state == 0x2A) want = 0x31;
    static const bool gtrace = std::getenv("LSW_TRACE_GUNSHIP_ANIM") != nullptr;  // (not in the original)
    if (gtrace && want != c.anim.cur)
      std::fprintf(stderr, "[gunship anim] creature %p state %d: anim %d -> %d (slot has it %d)\n", static_cast<void*>(&c),
                   ai.state, c.anim.cur, want, int(slot_has(c, want)));
    idle_variants(c, dt);  // 800A5C64
    return;
  }
  if (cb == kAnimJumbo || cb == kAnimHailFire) {
    // 80104D38 (JumboHomingDroid) / 80104A58 (HailFireDroid; the same code, its threshold DAT_801A9AC4 0.0): state 0x19 +0x7A6 and nothing else; otherwise idle 1, walk 0 when the pad moves
    // (no 0x4000, speed > 0: DAT_801A9AD8); then 800F8618. No 800A5C64, no fall timer. (The clone walker's 80104DA4
    // without its state 0xB shot anim.)
    if (ai.state == 0x19) {
      want = ai.x7a6;
      return;
    }
    want = 1;
    if (ai.pad && !(ai.pad->flags & 0x4000) && 0.0f < ai.pad->speed) want = 0;
    static const bool jtrace = std::getenv("LSW_TRACE_JUMBO_ANIM") != nullptr;  // (not in the original)
    if (jtrace && want != c.anim.cur)
      std::fprintf(stderr, "[jumbo anim] creature %p (0x%X) state %d speed %.2f: anim %d -> %d (slot has 0 %d, 1 %d)\n", static_cast<void*>(&c),
                   c.type, ai.state, ai.pad ? ai.pad->speed : 0.0f, c.anim.cur, want, int(slot_has(c, 0)),
                   int(slot_has(c, 1)));
    hold_run(c, dt);  // 800F8618
    return;
  }
  if (cb == kAnimWalker) {
    // 80104DA4 (the clone walker): state 0x19 +0x7A6 and nothing else; otherwise idle 1, state 0xB the shot's anim
    // +0x79C, else walk 0 when the pad moves (no 0x4000, speed > 0: DAT_801A9ADC); then 800F8618. No 800A5C64, no
    // fall timer.
    if (ai.state == 0x19) {
      want = ai.x7a6;
      return;
    }
    want = 1;
    if (ai.state == 0xB) want = ai.x79c;
    else if (ai.pad && !(ai.pad->flags & 0x4000) && 0.0f < ai.pad->speed) want = 0;
    hold_run(c, dt);  // 800F8618
    return;
  }
  if (cb == kAnimPalpatine) {
    // 80102A3C (Palpatine): state 0x19 +0x7A6; else 800FC4F4 (fall / idle), state 0 800FB024, a state with flag 8 and
    // anim 6 the fall anim (the plain state's flags byte too: 0), 800FB26C, 9 idle 1, else, unless the fall anim,
    // 800F8414(c, 1, 1) when the pad moves (no 0x4000, speed > 0: DAT_801A9994); then 800F8618. Then 800A5C64 and
    // the fall timer.
    const int st = ai.state;
    if (st == 0x19) {
      want = ai.x7a6;
    } else {
      want = 6;  // 800FC4F4: fall, or idle on the ground
      if (ai.x7d5 == 0) {
        const bool idle = c.grounded || 0.0f < ai.x6e8 || !slot_has(c, want) ||
                          (ai.fall_t < 0.2f && ai.x760 != 2000000.0f && ai.x760 < 0.25f && c.vel[1] < 0.0f);
        if (idle) want = 1;
      }
      if (st == 0) jump_anim(c, dt);
      else if ((state_flags(st) & 8) && slot_has(c, 6)) want = 6;
      else if (state_anim(c)) {
      } else if (st == 9) {
        want = 1;
      } else if (want != 6 && ai.pad && !(ai.pad->flags & 0x4000) && 0.0f < ai.pad->speed) {
        choose_locomotion(c, true, true);  // 800F8414(c, 1, 1)
      }
      hold_run(c, dt);  // 800F8618
    }
    idle_variants(c, dt);  // 800A5C64
    fall_timer(c, grievous, dt);
    return;
  }
  if (cb == kAnimDeka &&
      (ai.state == 0x19 || ai.state == 0x1B || ai.state == 0x20 || (c.pulled && slot_has(c, 0x2F)))) {
    // 800FF584's first part: states 0x19 / 0x1B +0x7A6, 0x20 (or the magnet's pull point +0xEF8 with anim 0x2F)
    // 0x2F; then 800A5C64 and the fall timer only.
    want = (ai.state == 0x19 || ai.state == 0x1B) ? ai.x7a6 : std::int16_t(0x2F);
    idle_variants(c, dt);  // 800A5C64
    fall_timer(c, grievous, dt);
    return;
  }
  if (ai.state == 0x19 || ai.state == 0x20) {
    if (cb == kAnimJedi || cb == kAnimGeneric || cb == kAnimYoda) {
      // 800FD538 / 800FC98C / 800FDDF4's first part: state 0x19 +0x7A6, 0x20 (held by the grip) 0x2F; then 800A5C64
      // and the fall timer only.
      want = ai.state == 0x19 ? ai.x7a6 : std::int16_t(0x2F);
      idle_variants(c, dt);  // 800A5C64
      fall_timer(c, grievous, dt);
    } else {
      // (Unreachable: every other callback that gets here (Gungan, Boy, Deka, protocol, R2, droid) takes these
      // states first.)
      stub_hit(cb, "anim callback: states 0x19 / 0x20 (unreachable: the other callbacks take them first)");
    }
    return;
  }
  // 800FC4F4 (the generic one inlined in the jedi's): fall, or idle on the ground.
  const bool fall_alt = cb == kAnimJedi && grievous && slot_has(c, 0x54);
  want = fall_alt ? 0x54 : 6;
  if (ai.x7d5 == 0) {
    const bool idle = c.grounded || 0.0f < ai.x6e8 || !slot_has(c, want) ||
                      (ai.fall_t < 0.2f && ai.x760 != 2000000.0f && ai.x760 < 0.25f && c.vel[1] < 0.0f);
    const bool keep_air = cb != kAnimJedi && (c.type == 7 || c.type == 0x43) && !c.grounded && slot_has(c, 6);
    if (idle && !keep_air) want = (cb == kAnimJedi && grievous && slot_has(c, 0x20)) ? 0x20 : 1;
  }
  if (ai.state != -1 && cb == kAnimJedi) {
    // 800FD538: state 0 800FB024; 0x24 / 0x25 +0x7A6; a state with flag 8 and anim 6 the fall anim (Grievous
    // unarmed 0x54); 800FB26C; then 0x21 / 0x22 / 0x16 / 9 0x2B with the weapon out (if it has it) else 0xD,
    // 0xD / 0x1C +0x796, 8 anim 0x13, 7 0x12, 0xA 0x1C, 5 +0x798, 0x13 +0x7A6, 0x1F / 0x27 0x2B (if it has it) else 0xD.
    if (ai.state == 0) jump_anim(c, dt);
    else if (ai.state == 0x24 || ai.state == 0x25) want = ai.x7a6;
    else if ((state_flags(ai.state) & 8) && slot_has(c, 6)) want = fall_alt ? 0x54 : 6;
    else if (state_anim(c)) {
    } else if (ai.state == 0x21 || ai.state == 0x22 || ai.state == 0x16 || ai.state == 9) {
      want = (ai.saber && slot_has(c, 0x2B)) ? 0x2B : 0xD;
    } else if (ai.state == 0x1F || ai.state == 0x27) {
      want = slot_has(c, 0x2B) ? 0x2B : 0xD;  // (the grip / the lightning: weapon out or not)
    } else if (ai.state == 0xD || ai.state == 0x1C) {
      want = ai.x796;
    } else if (ai.state == 8 || ai.state == 7) {
      want = ai.state == 8 ? 0x13 : 0x12;  // drawing / putting away the weapon
    } else if (ai.state == 0xA) {
      want = 0x1C;
    } else if (ai.state == 5) {
      want = ai.x798;  // the combo's swing
    } else if (ai.state == 0x13) {
      want = ai.x7a6;  // the attack behind
    } else if (want != 6 && want != 0x54) {
      // Any other state as the plain one: unless the fall anim, 800F8414(c, 1, 0) when the pad moves (no 0x4000,
      // speed > 0: DAT_801A96BC), else 0x1C with the weapon out (+0x7B4) and that anim.
      static const bool jtrace = std::getenv("LSW_TRACE_JEDI_STATES") != nullptr;  // (not in the original)
      if (jtrace) {
        static std::uint64_t seen[4] = {};
        const int k = ai.state & 0xFF;
        if (!(seen[k >> 6] & (1ull << (k & 63)))) {
          seen[k >> 6] |= 1ull << (k & 63);
          std::fprintf(stderr, "[jedi states] type 0x%X state 0x%X: as the plain state%s", c.type, k, "\n");
        }
      }
      const GamePad* g = ai.pad;
      if (!g || (g->flags & 0x4000) || g->speed <= 0.0f) {
        if (ai.saber && slot_has(c, 0x1C)) want = 0x1C;
      } else {
        choose_locomotion(c, true, false);  // 800F8414(c, 1, 0)
      }
    }
  } else if (ai.state != -1 && cb == kAnimGeneric) {
    // 800FC98C (after 800FC4F4): state 0 800FB024; 0x17 0x4E; a state with flag 8 and anim 6 (the tube) the fall
    // anim; 800FB26C (+0x7A2, or by state: 1 8, 2 0xC / 0x17, 3 0xF, 4 0x15 / 0xF, 0xE 0x24, 0xF 0x26, 0x1D 0x50); 0xB
    // and 0x18 the shot's anim +0x79C; 8 (drawing the weapon) 0x13; 7 (putting it away) 0x12; 0x14 (the zip-up) 0x2E;
    // any other state as the plain one without the hover's 0x29 / 0x11 (that needs state -1): unless the fall anim,
    // 800F8414(c, 1, 1) when the pad moves (no 0x4000, speed > 0: DAT_801A9658), else 0x1C with the weapon out
    // (+0x7B4) and that anim.
    const int st = ai.state;
    static const bool gtrace = std::getenv("LSW_TRACE_GENERIC_STATES") != nullptr;  // (not in the original)
    if (gtrace) {
      static std::uint64_t seen[4] = {};
      const int k = st & 0xFF;
      if (!(seen[k >> 6] & (1ull << (k & 63)))) {
        seen[k >> 6] |= 1ull << (k & 63);
        std::fprintf(stderr, "[generic anim] type 0x%X: first state %d (x79c %d, x7a2 %d)\n", c.type, st, ai.x79c,
                     ai.forced);
      }
    }
    if (st == 0) jump_anim(c, dt);
    else if (st == 0x17) want = 0x4E;
    else if ((state_flags(st) & 8) && slot_has(c, 6)) want = 6;
    else if (state_anim(c)) {
    } else if (st == 0xB || st == 0x18) {
      want = ai.x79c;
    } else if (st == 8) {
      want = 0x13;
    } else if (st == 7) {
      want = 0x12;
    } else if (st == 0x14) {
      want = 0x2E;
    } else if (want != 6) {
      const GamePad* g = ai.pad;
      if (g && !(g->flags & 0x4000) && 0.0f < g->speed) choose_locomotion(c, true, true);  // 800F8414(c, 1, 1)
      else if (ai.saber && slot_has(c, 0x1C)) want = 0x1C;
    }
  } else if (cb == kAnimGungan) {
    // 800FE40C (after 800FC4F4): state 0 800FB024; a state with flag 8 and anim 6 the fall anim; 800FB26C; else,
    // unless the fall anim, 800F8414(c, 1, 0) when the pad moves (the plain state too).
    const int st = ai.state;
    if (st == 0) jump_anim(c, dt);
    else if (st != -1 && (state_flags(st) & 8) && slot_has(c, 6)) want = 6;
    else if (st != -1 && state_anim(c)) {
    } else if (want != 6 && ai.pad && !(ai.pad->flags & 0x4000) && 0.0f < ai.pad->speed) {  // (DAT_801A96F4)
      choose_locomotion(c, true, false);
    }
  } else if (cb == kAnimBoy) {
    // 800FFB84 (after 800FC4F4): state 0 800FB024; a state with flag 8 and anim 6 the fall anim; 800FB26C; 0x12
    // (the vent) 0x30 in stage 1, else 0x31; else, unless the fall anim, when the pad moves (no 0x4000): BobaFett_Boy
    // (0x35) 4, the others 800F8414(c, 1, 0). Then 800F8618.
    const int st = ai.state;
    if (st == 0) jump_anim(c, dt);
    else if ((state_flags(st) & 8) && slot_has(c, 6)) want = 6;
    else if (state_anim(c)) {
    } else if (st == 0x12) {
      want = ai.x7ca == 1 ? 0x30 : 0x31;
    } else if (want != 6 && ai.pad && !(ai.pad->flags & 0x4000) && 0.0f < ai.pad->speed) {  // (DAT_801A97B4)
      if (c.type == 0x35) want = 4;
      else choose_locomotion(c, true, false);
    }
  } else if (cb == kAnimDeka) {
    // 800FF584 (after 800FC4F4): state 0xB the shot's anim +0x79C; a state with flag 8 and anim 6 the fall anim
    // (the plain state's flags byte too: 0); 0x11 (folding) 0x27; 0x10 (rolling) 4; else, unless the fall anim,
    // when the pad moves (no 0x4000): 5 up to half of info +0x10 + +0x14, else 0. No 800FB26C; then 800F8618.
    const int st = ai.state;
    if (st == 0xB) want = ai.x79c;
    else if ((state_flags(st) & 8) && slot_has(c, 6)) want = 6;
    else if (st == 0x11) want = 0x27;
    else if (st == 0x10) want = 4;
    else if (want != 6 && ai.pad && !(ai.pad->flags & 0x4000) && 0.0f < ai.pad->speed) {  // (DAT_801A9764)
      const std::uint8_t* info = c.chr->info()->raw;
      want = ai.pad->speed <= (bef32(info + 0x10) + bef32(info + 0x14)) * 0.5f ? 5 : 0;  // (DAT_801A9768)
    }
  } else if (cb == kAnimProtocol) {
    // 800FFF50 (after 800FC4F4): by health +0x7D7 (3 / 2 / 1; else whole): the fall anim 0x2C / 0x5A / 0x5B (6),
    // the idle 0x11 / 0x16 / 0xA (1). Then a state with flag 8 and anim 6: 6; 0xC (a panel) +0x7A6; else, unless
    // falling, when the pad moves the walk 4 / 0x1A / 0x21 (0). No 800FB26C, no 800F8618.
    const int h = ai.x7d7;
    const bool falling = want == 6;
    if (falling) want = h == 3 ? 0x2C : h == 2 ? 0x5A : h == 1 ? 0x5B : 6;
    else want = h == 3 ? 0x11 : h == 2 ? 0x16 : h == 1 ? 0xA : 1;
    const int st = ai.state;
    if (st != -1 && (state_flags(st) & 8) && slot_has(c, 6)) want = 6;
    else if (st == 0xC) want = ai.x7a6;
    else if (!falling && ai.pad && !(ai.pad->flags & 0x4000) && 0.0f < ai.pad->speed)  // (DAT_801A97C0)
      want = h == 3 ? 4 : h == 2 ? 0x1A : h == 1 ? 0x21 : 0;
  } else if (cb == kAnimR2) {
    // 800FE878 (after 800FC4F4): state 0 (the jump, its hover) 0x29 when the pad moves, else 0x28; a state with
    // flag 8 and anim 6 the fall anim; 0x1A (the zap) 0x19; 0xC (a panel) +0x7A6; any other (the plain state too),
    // unless the fall anim: 0 when the pad moves. No 800FB26C, no 800F8618.
    const int st = ai.state;
    const bool moving = ai.pad && 0.0f < ai.pad->speed;  // (DAT_801A971C)
    if (st == 0) want = moving ? 0x29 : 0x28;
    else if (st != -1 && (state_flags(st) & 8) && slot_has(c, 6)) want = 6;
    else if (st == 0x1A) want = 0x19;
    else if (st == 0xC) want = ai.x7a6;
    else if (want != 6 && moving && !(ai.pad->flags & 0x4000)) want = 0;
  } else if (cb == kAnimDroid) {
    // 800FEE14 (after 800FC4F4; states 0x19 / 0x1B (+0x7A6), 0x1E (0x1B) and 0x20 (0x2F) are taken first, below):
    // state 0xB the shot's anim +0x79C; a state with flag 8 and anim 6 the fall anim; 8 0x13, 7 0x12; any other
    // (the plain state too), unless the fall anim: 800F8414(c, 1, 0) when the pad moves. No 800FB26C.
    const int st = ai.state;
    if (st == 0xB) want = ai.x79c;
    else if (st != -1 && (state_flags(st) & 8) && slot_has(c, 6)) want = 6;
    else if (st == 8) want = 0x13;
    else if (st == 7) want = 0x12;
    else if (want != 6 && ai.pad && !(ai.pad->flags & 0x4000) && 0.0f < ai.pad->speed)  // (DAT_801A974C)
      choose_locomotion(c, true, false);
  } else if (cb == kAnimYoda) {
    // 800FDDF4 (after 800FC4F4): state 0 800FB024; 0x17 the into-hover 0x4E; a state with flag 8 and anim 6 the
    // fall anim; 800FB26C; 0x1F / 0x27 hovering 0x5D, else 0x2B (if it has it) or 0xD; 0x21 / 0x22 / 0x16 / 9
    // hovering 0x5D, else 0x2B with the saber out (if it has it) or 0xD; 0xD / 0x1C +0x796, 8 0x13, 7 0x12, 0xA
    // 0x1C, 5 +0x798, 0x13 +0x7A6; the plain state hovering: 0x29 moving, 0x11 still; any other (and -1 not
    // hovering), unless the fall anim: tiptoe 5 when the pad moves, else 0x1C with the saber out.
    const int st = ai.state;
    const bool hover = ai.x7cb == 1;
    if (st == 0) jump_anim(c, dt);
    else if (st == 0x17) want = 0x4E;
    else if (st != -1 && (state_flags(st) & 8) && slot_has(c, 6)) want = 6;
    else if (st != -1 && state_anim(c)) {
    } else if (st == 0x1F || st == 0x27) {
      want = hover ? 0x5D : slot_has(c, 0x2B) ? 0x2B : 0xD;
    } else if (st == 0x21 || st == 0x22 || st == 0x16 || st == 9) {
      want = hover ? 0x5D : (ai.saber && slot_has(c, 0x2B)) ? 0x2B : 0xD;
    } else if (st == 0xD || st == 0x1C) {
      want = ai.x796;
    } else if (st == 8 || st == 7) {
      want = st == 8 ? 0x13 : 0x12;
    } else if (st == 0xA) {
      want = 0x1C;
    } else if (st == 5) {
      want = ai.x798;
    } else if (st == 0x13) {
      want = ai.x7a6;
    } else if (st == -1 && hover) {
      want = (ai.pad && 0.0f < ai.pad->speed) ? 0x29 : 0x11;  // (DAT_801A96E0)
    } else if (want != 6) {
      const GamePad* g = ai.pad;
      if (g && !(g->flags & 0x4000) && 0.0f < g->speed) want = 5;
      else if (ai.saber) want = 0x1C;
    }
  } else if (ai.state != -1) {
    // (Unreachable: every callback that gets this far has its own branch above.)
    stub_hit(cb, "anim callback: AI states (unreachable: every callback here has its own branch)");
  } else if (!state_anim(c)) {
    // The plain state: walking when the pad moves (the generic callback: unless +0x7CB == 1, its 0x29 / 0x11).
    if (cb == kAnimGeneric && ai.x7cb == 1) {
      want = (ai.pad && ai.pad->speed <= 0.0f) ? 0x11 : 0x29;
    } else if (want != 6 && want != 0x54) {
      const GamePad* g = ai.pad;
      if (!g || (g->flags & 0x4000) || g->speed <= 0.0f) {
        if (ai.saber && slot_has(c, 0x1C)) want = 0x1C;
      } else {
        choose_locomotion(c, true, cb == kAnimGeneric);
      }
    }
  }
  if (cb != kAnimR2 && cb != kAnimProtocol) hold_run(c, dt);  // 800F8618 (not R2's or the protocol droids')
  idle_variants(c, dt);  // 800A5C64
  fall_timer(c, grievous, dt);
  // 800FD538 / 800FDDF4: the weapon's hum while it is out (+0x6BC > 0; not a non-player in area 9), a looped
  // sound at +0x90 at volume +0x6BC (8006DE88): Grievous (0x71) "Grv_GuardWeaponLp", char flag 4 "SaberLoopB",
  // else "SaberLoopJ". 800FD538 then: Vader (0x4E) wanting anim 1 "VaderBreatheLp", Grievous (0x4A / 0x71)
  // wanting 0x1D "GrievSpinBlock" (+0x4E: the anim asked for).
  if (cb == kAnimJedi || cb == kAnimYoda) {
    const LevelWorld* w = CurrentWorld();
    if (0.0f < ai.x6bc && !((w && w->area == 9) && c.player == -1)) {
      const int id = SfxFind(c.type == 0x71 ? "Grv_GuardWeaponLp"
                                            : (c.chr->flags() & 4) ? "SaberLoopB" : "SaberLoopJ");  // 8006B244
      SfxPlayIdVol(ai.x6bc, id, c.mid);
    }
    if (cb == kAnimJedi) {
      if (c.type == 0x4E) {
        if (c.anim.want == 1) SfxPlayName("VaderBreatheLp", c.mid);
      } else if ((c.type == 0x4A || c.type == 0x71) && c.anim.want == 0x1D) {
        SfxPlayName("GrievSpinBlock", c.mid);
      }
    }
  }
  if (cb == kAnimYoda && c.dead == 0 && ai.x7d5 == 0) {
    // 800FDDF4's end: in a hover anim (0x11, 0x4E, 0x5D, 0x29; while blending the one blended from), effect 0x33
    // under the feet (+0x1AC / +0x1B0 - 0.175 x 0.75 / +0x1B4) at 96 a second (800957E0), and "Yoda_HoverLp".
    const int a = c.anim.blending ? c.anim.from : c.anim.cur;
    if (a == 0x11 || a == 0x4E || a == 0x5D || a == 0x29) {
      const float p[3] = {c.foot[0], c.foot[1] - 0.175f * 0.75f, c.foot[2]};  // (DAT_80409888, DAT_801A96E4)
      if (const LevelWorld* w = CurrentWorld())
        EffectParticles(LevelEffects(*w), 0x33, p, EffectCountPerFrame(96.0f, dt), nullptr);  // 80095A44
      SfxPlayName("Yoda_HoverLp", c.mid);  // 8006DCD4(.., +0x90)
    }
  }
}

// 800E652C: a player (+0x20C 0x1000000; DAT_8040AFB8 0: not in a vehicle area) pushing the stick (pad +0x28 > 0), not near the floor
// (+0x285 bit 1 clear), against a wall (+0x107C), with the box's bottom (+0x18C) above the floor (+0x220) by
// 0.035 .. 0.125 x (+0x1F0 / 0.21) (DAT_801A8DF8..801A8E00), the wall's point (+0x638) ahead of the feet (+0x6C)
// along the wanted yaw (+0x1068: 8000C8BC((0, 0, 1)) = (sin, cos)): a ledge's edge, gravity doubled.
bool ledge_edge(const Creature& c) {
  if (AreaFlag1()) return false;  // (DAT_8040AFB8)
  if (!(c.f20c & 0x1000000u) || !c.ai.pad || !(0.0f < c.ai.pad->speed)) return false;
  if ((c.grounded & 2) || c.contact == 0) return false;
  const float h = c.box_h / 0.21f;  // (+0x1F0)
  const float d = c.box_min[1] - c.floor;
  if (!(h * 0.035f < d) || !(d < h * 0.125f)) return false;
  const float ahead = (c.contact_rec[0] - c.pos[0]) * NuSin(c.yaw_want) + (c.contact_rec[2] - c.pos[2]) * NuCos(c.yaw_want);
  const bool on = 0.0f < ahead;
  if (on && std::getenv("LSW_TRACE_LEDGE")) {  // (not in the original)
    static int k = 0;
    if (k++ < 10)
      std::fprintf(stderr, "[ledge] creature %p: edge, %.3f above the floor (%.3f..%.3f), ahead %.3f\n",
                   static_cast<const void*>(&c), d, h * 0.035f, h * 0.125f, ahead);
  }
  return on;
}

// 800E6638(hover, rate, c, 0, 0) from the control callbacks (the generic 800FC72C: 0, or 0.25 for type 7
// hovering; the jedi's 800FCD28: 0; Yoda's 800FDA20: 0, or 0.175 hovering): the vertical velocity. States 0x23 /
// 0x28 hover at 0.2 (DAT_80409744 / 48), rate 8. Hovering (above 0, a floor under it, +0x7D5 0): +0x738 = the
// height; the velocity eased (801038E8 at the rate) toward (+0x1BC - (floor + height)) x gravity x 0.333, the floor
// being the flagged one (+0x224) when that is higher and not of type 5; after the level's first second
// (DAT_803E8420 >= 1) a creature more than 2 (area 3) or 3 x the height above it falls instead. Ported: the plain
// and hover paths and the +0x1058 override (SetGravityHeight; no water +0x750 (type 7's jet branch with it), no 4th / 5th arguments).
bool trace_zipups();  // (below)
void gravity(Creature& c, float dt, float hover = 0.0f, float rate = 8.0f) {
  if (c.ai.state == 0x23 || c.ai.state == 0x28) hover = 0.2f, rate = 8.0f;  // (DAT_801A8E04)
  if (c.f20c & 0x20000000u) return;  // (resting: never set here, see position)
  if (c.f28 & 0x20000000u) return;
  if (c.x1058 != 3.4028235e38f) hover = c.x1058;  // (DAT_801A8E08: SetGravityHeight's, part 484)
  // Standing still on a floor flatter than 5 degrees (0x38E): not "on the ground" for this test.
  if ((c.grounded & 1) && c.contact == 0 && c.vel[1] == 0.0f && NuCos(0x38E) < c.floor_n[1]) c.grounded &= ~1;
  if (hover == 0.0f && !(c.chr->flags() & 0x1000) && (c.grounded & 1)) {
    c.vel[1] = 0.0f;
    return;
  }
  const float g = info_f(c, 0x20);
  if ((CurrentWorld()->flags & 0x20) && g == 0.0f) return;
  if (c.ai.move_type == 4) return;
  if (static_cast<std::uint8_t>(c.ai.state - 0x14) < 2) return;
  if (hover != 0.0f && c.floor != 2000000.0f && c.ai.x7d5 == 0) {
    c.ai.x738 = hover;
    float base = c.floor;
    if (c.flagged != 2000000.0f && base < c.flagged && c.flagged_type != 5) base = c.flagged;
    bool falls = false;
    // DAT_803E8420: the creatures' clock (reset at the mode start 800B44EC; not ticked during a flag-1 minicut).
    if (1.0f <= g_creature_clock.time) {  // (DAT_801A8E24)
      const int area = CurrentWorld()->area;
      const float lim = area == 3 ? 2.0f : hover * 3.0f;  // (DAT_801A8E28, DAT_801A8E18)
      falls = base + lim < c.x1bc;
    }
    if (!falls) {
      float k = rate * dt;  // 801038E8
      if (1.0f < k) k = 1.0f;
      const float want = (c.x1bc - (base + hover)) * g * 0.333f;  // (DAT_801A8E20)
      c.vel[1] = (want - c.vel[1]) * k + c.vel[1];
      return;
    }
  }
  // LAB_800E69D0 (no hover, or no floor under one), in the air (state 0): kind 3 falls by info +0x28, kind 4 by
  // +0x2C; kind 5 (800ED648 mode 4, R2): on surface 0x1A +0x7CB = 3; with jump held: +0x7CB 3 falls by info +0x30,
  // 2 (hovering) holds still, else (rising) the plain fall, and at the top (from rising to not): +0x7CB 2 with
  // +0x6FC = info +0x64 (x 1.5, DAT_801A8E30, not a player) and still, or 3 when info +0x64 <= 0; without it (and on
  // 0x1A) +0x7CB 2 -> 3 and +0x6FC = 0.
  CreatureAI& ai = c.ai;
  bool own = false, top = false;
  float f = 0.0f;
  if ((hover == 0.0f || c.floor == 2000000.0f) && ai.state == 0) {
    if (ai.x7be == 3) {
      f = info_f(c, 0x28), own = true;
    } else if (ai.x7be == 4) {
      f = info_f(c, 0x2C), own = true;
    } else if (ai.x7be == 5) {
      if (c.surface == 0x1A) {
        ai.x7cb = 3;
      } else if (ai.pad && (ai.pad->held & 0x20)) {
        if (ai.x7cb == 3) {
          f = info_f(c, 0x30), own = true;
        } else if (ai.x7cb == 2) {
          c.vel[1] = 0.0f;
          return;
        } else {
          top = true;
        }
      }
      if (!own && !top) {
        if (ai.x7cb == 2) ai.x7cb = 3;
        ai.x6fc = 0.0f;
      }
    }
  }
  if (!own) {
    if (ai.x7d5 == 3) f = -g;
    else if (ai.x7d5 == 2) f = -2.0f;
    else {
      f = g;
      if (ledge_edge(c)) f = g + g;  // 800E652C
    }
  }
  const float before = c.vel[1];
  if (c.grounded == 0 || c.grounded == 2) c.vel[1] += f * dt;
  if (top && 0.0f < before && c.vel[1] <= 0.0f) {
    if (info_f(c, 0x64) <= 0.0f) {
      ai.x7cb = 3;
    } else {
      c.vel[1] = 0.0f;
      ai.x6fc = info_f(c, 0x64) * ((c.f20c & 0x1000000u) ? 1.0f : 1.5f);
      ai.x7cb = 2;
    }
    if (trace_zipups())
      std::fprintf(stderr, "[jump] creature %p: hover top at %.3f, +0x7CB %d, %.2f s\n", static_cast<void*>(&c),
                   c.pos[1], ai.x7cb, ai.x6fc);
  }
}

// 800A76AC's tail, alive (+0x28F 0) with AI +0x7D5 0 and not resting (+0x20C 0x20000000). First the deadly
// surfaces among the frame's contacts (contact_pass below). Then, unless AI +0x7DF is 0x24 (800D5408), with a flagged surface
// (+0x224 not 2000000) of a type (+0x287) whose flags (801DCB2A) have 1 with the position (+0x70) below it, or 0x40
// with it below the box's top (+0x198): with an escape locator (+0xF38, SetDoomedEscapeLocator) on a non-player,
// hurt once (800D407C(0, c, 1)) when +0xF28 0x10000, then, still alive, the big jump to it (800EF8F4(1.0, c,
// locator +0x10, 0)). Else the creature goes down in it (AI +0x7D5 = 1, type 6 2, flag 0x40 3, the death sound,
// +0x1085 = 0, players' studs), and going_down_end below finishes it.
bool trace_doomed() {  // (not in the original)
  static const bool t = std::getenv("LSW_TRACE_DOOMED") != nullptr;
  return t;
}
static const std::uint16_t* flagged_type_table();
void death_sound(Creature& c);
void going_down_end(Creature& c);
void special_cancel(Creature& c, int p2);  // 800ABA78
void ai_reset(Creature& c);                // 800A2F94

// 80103ED8(c, normal): thrown back from a hurting surface: facing away from it (+0x1068 = 8000ABDC(n x, n z) -
// 0x8000), velocity y 2.0 (DAT_801A9A54), off the ground (+0x285 = 0, +0x1064 / +0x1065 = 0), the anim reset
// (80095558(c + 8, -1)), the special undone (800ABA78), the AI reset (800A2F94), state 0x26 for 0.4 s (+0x714,
// DAT_804097BC; its count-down and the push-back are the state's own).
void surface_throw_back(Creature& c, const float n[3]) {
  c.yaw_want = static_cast<std::uint16_t>(NuAtan2D(n[0], n[2]) - 0x8000u);
  c.vel[1] = 2.0f;
  c.grounded = 0;
  c.sweep_r0 = 0, c.sweep_ground = 0;
  AnimStateInit(c.anim, -1);
  special_cancel(c, 0);
  ai_reset(c);
  c.ai.state = 0x26;
  c.ai.x714 = 0.4f;
}

// 800A76AC's tail, first part (alive, +0x28F 0; AI +0x7D5 0; not resting): with no 800D5408 (AI +0x7DF 0x24), a
// contact this frame (+0x107C) and +0xF28 0x100, for a creature that is a player, or with DAT_8040AFB8 clear, or
// in area 3 (DAT_804093C8) but the lead pod (DAT_80409C90): the contact records (the sweep's list, local_88 of them;
// with no sweep the one at +0x638) in turn; a record whose surface type (its +0x18 byte, signed) is below 0x1E:
// - in level 0x4C (world +0x198), or area 3 (+0x19C) once the mode clock (803E04A8) is 1.0 (DAT_8019FCAC): a
//   rumble (80044F28 with its f3 not set by the caller: not rumbled here); unless drawn (+0x28C) or in state 0x29,
//   a player loses 1000 studs (800D5378(c, 2)), then the kill below. Drawn or state 0x29: as any other level.
// - surface flag 1 (801DCA3A + 8 t: deadly): all its pieces fly (800D532C(c, 1)); a player loses 2000 studs
//   (800D5378(c, 1)) thrown out (8013CBAC(2.0, 1.0, 2000000, ...)) unless DAT_8040AFB8; then 800D4F70(c, 3, 1, 0).
// - flag 0x100 (hurts; not in area 10): rumble (80044F28(0, 0, 0.6, pad, 0x99)), 80044F28(0.1, 0, 0) (no rumble),
//   one hit point (800D407C(0, c, 1)) unless AI +0x6AC is 1.0 (the deka shield) or 800D5408, and thrown back
//   (80103ED8) unless DAT_8040AFB8.
// The first record that acts ends the pass; others go on.
void contact_pass(Creature& c, const float (*recs)[7], int n) {
  if (c.dead || c.ai.x7d5 != 0 || (c.f20c & 0x20000000u)) return;
  if (c.ai.state == 0x24 || c.contact == 0 || !(c.f28 & 0x100u)) return;
  const LevelWorld* w = CurrentWorld();
  if (!w) return;
  const bool player = (c.f20c & 0x1000000u) != 0;
  if (!(!AreaFlag1() || player || (w->area == 3 && &c != PodRaceLead()))) return;
  static const bool trace = std::getenv("LSW_TRACE_SURFACE_HITS") != nullptr;  // (not in the original)
  for (int i = 0; i < n; ++i) {
    std::uint32_t w6 = 0;
    std::memcpy(&w6, &recs[i][6], 4);
    const int t = static_cast<std::int8_t>(w6 >> 24);
    if (static_cast<unsigned>(t) >= 0x1Eu) continue;
    const unsigned fl = CreatureSurfaceFlags(t);
    bool kill = false;
    if ((w->level == 0x4C || (w->area == 3 && 1.0f <= g_mode_time)) && !c.drawn && c.ai.state != 0x29) {
      if (player) StudsLose(c, 2);
      kill = true;
    } else if (fl & 1) {
      CreatureDebrisAll(c, 1);  // 800D532C(c, 1)
      if (player) {
        const int lost = StudsLose(c, 1);
        if (!AreaFlag1())  // 8013CBAC(2.0, 1.0, 2000000.0, lost, 0, +0x90, 0, -1, c, 1)
          PickupsSpawn(1.0f, 2000000.0f, lost, 0, c.mid, nullptr, -1, &c, 1);
      }
      kill = true;
    } else {
      if (w->area == 10 || !(fl & 0x100)) continue;
      if (c.ai.pad && c.ai.pad->pad) {
        NuSoundRumble(0.0f, 0.6f, c.ai.pad->pad);  // 80044F28(0, 0, 0.6 (DAT_8019FCE0), pad, 0x99)
        NuSoundRumble(0.0f, 0.0f, c.ai.pad->pad);  // 80044F28(0.1, 0, 0, pad, 0): no rumble
      }
      if (c.ai.x6ac != 1.0f && c.ai.state != 0x24) CreatureTakeHit(nullptr, c, 1);  // 800D407C(0, c, 1)
      if (trace)
        std::fprintf(stderr, "[surface] creature %d (type 0x%X) hurt by surface %d at (%.2f %.2f %.2f)\n", c.index,
                     c.type, t, c.pos[0], c.pos[1], c.pos[2]);
      if (!AreaFlag1()) surface_throw_back(c, &recs[i][3]);  // 80103ED8(c, record + 0xC)
      return;
    }
    if (kill) {
      if (trace)
        std::fprintf(stderr, "[surface] creature %d (type 0x%X) killed by surface %d at (%.2f %.2f %.2f)\n", c.index,
                     c.type, t, c.pos[0], c.pos[1], c.pos[2]);
      if (!c.dead) {  // 800D4F70(c, 3, 1, 0): forced (+0x102C = 0), 800D3054(c, 3)
        c.x102c = 0.0f;
        CreatureKill(c, 3);
      }
      return;
    }
  }
}

void hazards(Creature& c) {
  if (!c.dead && c.ai.x7d5 != 0) {
    going_down_end(c);
    return;
  }
  if (c.dead || c.ai.x7d5 != 0 || (c.f20c & 0x20000000u)) return;
  if (c.ai.state == 0x24 || (c.f24 & 0x200u) || c.flagged == 2000000.0f) return;  // (800D5408, +0xF24 0x200)
  const int t = std::int8_t(c.flagged_type);
  const std::uint16_t fl = (0 <= t && t < 16) ? flagged_type_table()[t] : 0;
  // LSW_DOOMED_TEST (not in the original): a creature with an escape locator over a flagged type with flag 1 is put
  // just below its level once, to try the escape.
  static const bool test = std::getenv("LSW_DOOMED_TEST") != nullptr;
  static bool tested = false;
  if (test && !tested && c.xf38 != -1 && (fl & 1)) {
    tested = true;
    c.pos[1] = c.flagged - 0.05f;
    std::fprintf(stderr, "[doomed] test: creature type 0x%X put at %.2f (flagged %.2f)\n", c.type, c.pos[1], c.flagged);
  }
  if (!(((fl & 1) && c.pos[1] < c.flagged) || ((fl & 0x40) && c.flagged < c.box_max[1]))) return;
  const AiSys* s = AISys();
  if (c.xf38 != -1 && !(c.f20c & 0x1000000u) && s && std::size_t(c.xf38) < s->locators.size()) {
    if (c.f28 & 0x10000u) CreatureTakeHit(nullptr, c, 1);  // 800D407C
    if (trace_doomed())
      std::fprintf(stderr, "[doomed] creature %d (type 0x%X) in flagged type %d at %.2f: escapes to %s%s\n",
                   int(&c - CreatureAt(0)), c.type, t, c.flagged, s->locators[std::size_t(c.xf38)].name.c_str(),
                   (c.f28 & 0x10000u) ? " (hurt)" : "");
    if (!c.dead) CreatureBigJump(c, 1.0f, s->locators[std::size_t(c.xf38)].pos, 0);  // 800EF8F4 (DAT_8019FCAC)
    return;
  }
  // LAB_800A88E8: the creature goes down in it. AI +0x7D5 = 3 with type flag 0x40; else 2 for type 6 (+0x7C, the
  // velocity's y, = -0.5 (DAT_8019FCE8) and 80044F28(0.1, 0, 0, pad, 0), which never rumbles: f2 / f3 are 0), else 1.
  if (fl & 0x40) {
    c.ai.x7d5 = 3;
  } else if (t == 6) {
    c.ai.x7d5 = 2;
    c.vel[1] = -0.5f;
    CreatureRumbleSustain(&c, 0.1f);  // (DAT_8019FCE4)
  } else {
    c.ai.x7d5 = 1;
  }
  c.ai.x784 = 0.0f;  // (DAT_8019FCB0)
  death_sound(c);    // 800E3824
  c.x1085 = 0;
  int lost = 0;
  if ((c.f20c & 0x1000000u) && c.ai.x140 != 0) {
    // A player with studs loses 1000 (800D5378(c, 2)), thrown out unless DAT_8040AFB8; they sink below the flagged
    // level of a flag-1 type (else 2000000, DAT_8019FCB8). AI +0x144 (the count's scale) = 1.5 (DAT_8019FCEC).
    lost = StudsLose(c, 2);
    if (0 < lost && !AreaFlag1()) {
      const float kill_y = (c.flagged == 2000000.0f || !(fl & 1)) ? 2000000.0f : c.flagged;
      PickupsSpawn(1.0f, kill_y, lost, 0, c.mid, nullptr, c.player, nullptr, 1);  // 8013CBAC(2 (unused), 1, ...)
    }
    c.ai.x144 = 1.5f;
  }
  if (trace_doomed())
    std::fprintf(stderr, "[doomed] creature %d (type 0x%X) goes down in flagged type %d (+0x7D5 = %d), %d studs lost\n",
                 int(&c - CreatureAt(0)), c.type, t, c.ai.x7d5, lost);
}

// 800A76AC's tail with AI +0x7D5 set (alive, +0x28F 0): the end of going down. In area 0x12 a player with +0x7D5 2
// waits while drawn (+0x28C) and AI +0x784 is below 5 (DAT_8019FCB4). Otherwise: in the air (+0x285 0) and drawn, it
// waits likewise unless +0x7D5 is 3 with a wall contact (+0x107C); then, drawn, all its pieces fly (800D532C(c, 0)).
// Last 800D4F70(c, 4, 1, 0): unless dead, +0x102C = 0 and 800D3054(c, 4).
void going_down_end(Creature& c) {
  if (c.dead || c.ai.x7d5 == 0) return;
  const LevelWorld* w = CurrentWorld();
  const bool waiting = c.drawn && c.ai.x784 < 5.0f;
  if (w && w->area == 0x12 && (c.f20c & 0x1000000u) && c.ai.x7d5 == 2) {
    if (waiting) return;
  } else {
    if (!c.grounded && waiting && (c.ai.x7d5 != 3 || !c.contact)) return;
    if (c.drawn) CreatureDebrisAll(c, 0);  // 800D532C
  }
  if (trace_doomed())
    std::fprintf(stderr, "[doomed] creature %d (type 0x%X) gone down after %.2f s (+0x7D5 %d, grounded %d, drawn %d, y %.2f, flagged %.2f)\n", int(&c - CreatureAt(0)),
                 c.type, c.ai.x784, c.ai.x7d5, c.grounded, int(c.drawn), c.pos[1], c.flagged);
  c.x102c = 0.0f;       // (DAT_801A5254)
  CreatureKill(c, 4);   // 800D3054
}

// 800A76AC's main path (+0x28F 0, not resting, no vehicle / special state): the terrain sweep from the
// collision centre, the velocity from the move made, then the floor under the creature (8005A470,
// 800D2C5C). +0xF28 0x20000: the move's x / z x 2.5 (DAT_80409044) / the run speed (info +0x18) through the sweep,
// then back. Not ported: water
// (800D51E4). The ride itself is the sweep's (800581A8 moves the start by the platform the creature stood
// on). A pusher's platform (+0x1090, 801031E0) is off for this sweep (8005A65C 0 / 1).
// 800D3814's plain path (no saber / bone record branches: +0x107D, +0x1087): the centre the creature will
// have (+0x90 = pos + +0x84 x dt, half way between +0x101C and +0x1020 x scale up) and the box round it
// (+0x188 / +0x194: +-+0x1EC across, +-+0x1F0 up). +0x84 = +0x78 (800A696C's end, below the call). +0x1EC /
// +0x1F0 = box_r / box_h (800D4CD0; 800D197C path). +0x1A0 (top) and +0x1AC..+0x1B4 (bottom) kept; +0x1B8 / +0x1C0
// equal +0x1AC / +0x1B4; +0x1BC kept; +0x3A0 = AIFloorCentre.
void creature_box(Creature& c, float dt) {
  c.f208 |= 0x100u;  // (800D3814's first store: 800A8FF4 then draws the creature at its cylinder's bottom)
  const float* v = c.vel;
  const float r = c.box_r, hy = c.box_h;  // +0x1EC / +0x1F0
  c.mid[0] = v[0] * dt + c.pos[0];
  c.mid[1] = (c.height + c.top) * c.scale * 0.5f + v[1] * dt + c.pos[1];  // (DAT_801A5114)
  c.mid[2] = v[2] * dt + c.pos[2];
  c.box_min[0] = c.mid[0] - r, c.box_min[1] = c.mid[1] - hy, c.box_min[2] = c.mid[2] - r;
  c.box_max[0] = c.mid[0] + r, c.box_max[1] = c.mid[1] + hy, c.box_max[2] = c.mid[2] + r;
  // +0x1AC..+0x1B4: x / z of pos + vel dt, y of the box's bottom.
  c.foot[0] = v[0] * dt + c.pos[0], c.foot[1] = c.mid[1] - hy, c.foot[2] = v[2] * dt + c.pos[2];
  c.head[0] = c.foot[0], c.head[1] = c.mid[1] + hy, c.head[2] = c.foot[2];  // +0x1A0
  c.x1bc = v[1] * dt + c.height * c.scale + c.pos[1];  // +0x1BC (+0x88 x dt + +0x101C x +0xB8 + +0x70)
  AIFloorCentre(c, dt);  // (+0x3A0)
}

// 800D51E4 (+0x285 bit 1): the floor (+0x220) less than max(+0xBC / 0.225 x 0.025, 0.025) below the collision
// centre (+0x101C x +0xB8 + pos y). No floor: false. (Not a water test: earlier notes called it that.)
bool near_floor(const Creature& c) {
  if (c.floor == 2000000.0f) return false;  // DAT_801A5268
  float limit = c.radius / 0.225f * 0.025f;   // DAT_801A526C, DAT_801A5270
  if (limit < 0.025f) limit = 0.025f;
  return c.height * c.scale + c.pos[1] - c.floor < limit;
}

// 801DCB24 + t x 8 + 6: the surface table's flags for the flagged types -1..6 (bit 0: no shadow on it / under
// it). Read from the DOL: -1 0x0280, 3 and 6 0x0001, 5 0x0040, the rest 0.
bool flagged_no_shadow(int t) {
  static const std::uint16_t f[8] = {0x0280, 0, 0, 0, 0x0001, 0, 0x0040, 0x0001};
  return t >= -1 && t <= 6 && (f[t + 1] & 1);
}

// 800CFD80(n): the floor's angles. a = 8000ABDC(n.z, n.y); v = 8000C844(n, -a) (about x: y' = y c - z s,
// z' = y s + z c); b = 8000ABDC(v.x, v.y). DAT_8040B05C = a, DAT_8040B05E = -b.
void floor_angles(const float n[3], std::uint16_t& ax, std::uint16_t& az) {
  const std::uint32_t a = NuAtan2D(n[2], n[1]) & 0xFFFF;
  const std::uint32_t na = (0u - a) & 0xFFFF;
  const float c = NuCos(na), s = NuSin(na);
  const float vx = n[0], vy = n[1] * c - n[2] * s;
  const std::uint32_t b = NuAtan2D(vx, vy) & 0xFFFF;
  ax = std::uint16_t(a);
  az = std::uint16_t((0u - b) & 0xFFFF);
}

// 800CFF84(rate, cur, want): k = min(rate x DAT_80408E9C (the frame time), 1 (801A4F9C)); the signed difference
// wrapped to +-0x8000; int(d x k + cur) & 0xFFFF. (cur / want: the shorts sign-extended.)
std::uint16_t turn_angle(float rate, std::uint16_t cur, std::uint16_t want) {
  float k = rate * g_frame_dt;
  if (1.0f < k) k = 1.0f;
  const int c = std::int16_t(cur);
  int d = int(std::int16_t(want)) - c;
  if (0x8000 < d) d -= 0x10000;
  else if (d < -0x8000) d += 0x10000;
  return std::uint16_t(int(float(d) * k + float(c)) & 0xFFFF);
}

// 800D2E44(c, mode), the angle part: unless +0x20C bit 0x20000000 the wanted angles (+0x106E / +0x1070) from the
// floor normal ((0, 1, 0): 0); mode 1 takes them, mode 2 turns toward them at 8 (801A50F8). (The body tilt
// +0x27C / +0x280 for creatures with char flag 0x100 or AI +0x7DF 0x12: not ported.)
void tilt(Creature& c, int mode) {
  if (!(c.f20c & 0x20000000u)) {
    if (c.floor_n[0] == 0.0f && c.floor_n[1] == 1.0f && c.floor_n[2] == 0.0f) c.tilt_want[0] = c.tilt_want[1] = 0;
    else floor_angles(c.floor_n, c.tilt_want[0], c.tilt_want[1]);
  }
  if (mode == 1) {
    c.tilt[0] = c.tilt_want[0], c.tilt[1] = c.tilt_want[1];
  } else if (mode == 2) {
    if (c.tilt[0] != c.tilt_want[0]) c.tilt[0] = turn_angle(8.0f, c.tilt[0], c.tilt_want[0]);
    if (c.tilt[1] != c.tilt_want[1]) c.tilt[1] = turn_angle(8.0f, c.tilt[1], c.tilt_want[1]);
  }
}

// 800D2C5C's mirror part. No floor: +0x1040 = 2000000, +0x107F = 0. A floor: +0x107F = 2 (y), +0x1040 = the
// floor's height when its surface (8005A5B0, > 0x1D: 0) has flag 2 in the surface table (801DCA3A + 8 t), else
// 2000000. At its end: level 0x5C (world +0x198) with no mirror and the creature below 11 (DAT_801A50EC) gets
// +0x107F = 3 (z) at -39.2 (DAT_8040943C).
unsigned SurfaceFlagsOf(int s);
void reflect_record(Creature& c) {
  if (c.floor == 2000000.0f) {  // DAT_801A50E8
    c.refl_plane = 2000000.0f;
    c.refl_axis = 0;
  } else {
    c.refl_axis = 2;
    c.refl_plane = (SurfaceFlagsOf(c.surface) & 2) ? c.floor : 2000000.0f;
  }
  const LevelWorld* w = CurrentWorld();
  if (w && w->level == 0x5C && c.refl_plane == 2000000.0f && c.pos[1] < 11.0f) {
    c.refl_axis = 3;
    c.refl_plane = -39.2f;
  }
}

// 800D2C5C's flagged-surface part: +0x224 = DAT_8040AE64; +0x287 = 8005A5E0's byte (> 6: 0) & ~0x20, 0xFF none.
void flagged_floor(Creature& c) {
  c.flagged = TerrainFlaggedFloor();
  if (c.flagged == 2000000.0f) {
    c.flagged_type = 0xFF;
    return;
  }
  std::uint8_t t = std::uint8_t(TerrainFlaggedType());
  if (6 < t) t = 0;
  c.flagged_type = std::uint8_t(t & 0xDF);
}

// 800A76AC's no-sweep test. uVar21 / uVar23: with +0x20C 0x2000000 clear and (area 3 only for the lead pod
// DAT_80409C90: not checked here, the pods take their own mover), a non-AI creature (+0x208 0x400 clear) takes
// +0x20C 0x8000000 / 0x10000000; an AI creature walking a link (+0x3B8 & 0x9000 = 0x8000, AI +0x7DF not 0x20, no
// magnet pull point +0xEF8, and the link's flag words (+4 | +8) without 0x82) takes +0x20C 0x8000000 / 1;
// otherwise both 0. With both 0 and the level entry's +0x04 without 0x200 ("flat_terrain", 8011ADE0) the terrain
// sweep runs; else the plain move below.
struct NoSweep {
  bool skip = false;   // (the sweep skipped)
  bool floor = false;  // uVar23: the floor still asked for
};
NoSweep no_sweep_test(const Creature& c) {
  NoSweep n;
  bool u21 = false;
  if (!(c.f20c & 0x2000000u)) {
    if (!(c.f208 & 0x400u)) {
      u21 = (c.f20c & 0x8000000u) != 0;
      n.floor = (c.f20c & 0x10000000u) != 0;
    } else if ((c.x3b8 & 0x9000u) == 0x8000u && c.ai.state != 0x20 && !c.pulled) {
      std::uint32_t lf = 0;
      if (const AiSys* s = AISys())
        if (c.x3ac >= 0 && std::size_t(c.x3ac) < s->paths.size()) {
          const AiPath& pth = s->paths[std::size_t(c.x3ac)];
          if (c.x3b0 >= 0 && std::size_t(c.x3b0) < pth.links.size())
            lf = std::uint32_t(pth.links[std::size_t(c.x3b0)].f4 | pth.links[std::size_t(c.x3b0)].f8);
        }
      if (!(lf & 0x82u)) {
        u21 = (c.f20c & 0x8000000u) != 0;
        n.floor = true;
      }
    }
  }
  const LevelWorld* w = CurrentWorld();
  const bool flat = w && (w->flags & 0x200u);
  n.skip = u21 || n.floor || flat;
  return n;
}

// The floor under the centre (8005A470(0, 5, +0x90, -1)) into +0x220 and 800D2C5C (none: +0x107A -1, +0x289 / AI
// +0x7E7 0, normal (0, 1, 0), +0x228 / +0x224 none, +0x288 / +0x287 0xFF): 800A76AC's no-sweep branch and its
// dead branch for a pod record's creature (+0xF28 0x800).
static void floor_under_mid(Creature& c) {
  const float h = TerrainFloor(c.mid);  // 8005A470(0, 5, +0x90, -1)
  c.floor = h;
  if (h == 2000000.0f) {
    c.floor_platform = -1;
    c.surface = 0;
    c.ai.x7e7 = 0;
    c.floor_n[0] = 0.0f, c.floor_n[1] = 1.0f, c.floor_n[2] = 0.0f;  // 801D597C
    reflect_record(c);
    c.flagged = 2000000.0f, c.flagged_type = 0xFF;  // +0x224 / +0x287
  } else {
    const int t = TerrainFloorType();
    c.surface = static_cast<std::uint8_t>(0x1D < static_cast<unsigned>(t) ? 0 : t);
    c.ai.x7e7 = static_cast<std::uint8_t>(t);
    c.floor_platform = static_cast<std::int16_t>(TerrainPlatform());
    TerrainFloorNormal(c.floor_n);
    flagged_floor(c);
    reflect_record(c);
  }
}

// 800A76AC's no-sweep branch (flat_terrain levels, and the creatures above): +0x1E8 = 0; unless resting (+0x20C
// 0x20000000): AI +0x7B0 |= 0x40000000, position += velocity x dt; with uVar23 the floor under the centre (+0x90,
// 8005A470) into +0x220 and 800D2C5C (none: also +0x289 / AI +0x7E7 = 0, normal (0, 1, 0), +0x228 / +0x224 none,
// +0x288 / +0x287 0xFF, +0x107A -1); 80103914 / 80103944 into +0x28A / +0x28B (read live in the port). Below the
// floor (feet + +0x101C x +0xB8 under +0x220): y = floor - that, vel y 0. +0x285 = 0, +0x282 = -1; 800D51E4 -> |2;
// +0x18C <= +0x220 -> |1: +0x107C 1, +0x650 = +0x289, +0x638.. = (x, floor, z), +0x644.. = the floor normal (with
// uVar23) or (0, 1, 0); else +0x650 = 0.
void position_no_sweep(Creature& c, float dt, bool floor_query) {
  c.x1e8 = 0.0f;  // DAT_8019FCB0
  if (c.f20c & 0x20000000u) return;
  c.ai.x7b0 |= 0x40000000u;
  for (int k = 0; k < 3; ++k) c.pos[k] += c.vel[k] * dt;
  if (floor_query) floor_under_mid(c);
  const float up = c.height * c.scale;
  if (c.floor != 2000000.0f && c.pos[1] + up < c.floor) {
    c.pos[1] = c.floor - up;
    c.vel[1] = 0.0f;
  }
  c.grounded = 0;
  c.platform = -1;
  if (near_floor(c)) c.grounded |= 2;  // 800D51E4
  if (c.box_min[1] <= c.floor) c.grounded |= 1;  // +0x18C
  if (c.grounded & 1) {
    c.contact = 1;
    c.contact_rec[0] = c.pos[0], c.contact_rec[1] = c.floor, c.contact_rec[2] = c.pos[2];
    if (floor_query) c.contact_rec[3] = c.floor_n[0], c.contact_rec[4] = c.floor_n[1], c.contact_rec[5] = c.floor_n[2];
    else c.contact_rec[3] = 0.0f, c.contact_rec[4] = 1.0f, c.contact_rec[5] = 0.0f;
    std::uint32_t w6 = 0;
    std::memcpy(&w6, &c.contact_rec[6], 4);
    w6 = (w6 & 0x00FFFFFFu) | (std::uint32_t(c.surface) << 24);  // (+0x650: the record's +0x18 word's first byte)
    std::memcpy(&c.contact_rec[6], &w6, 4);
  } else {
    std::uint32_t w6 = 0;
    std::memcpy(&w6, &c.contact_rec[6], 4);
    w6 &= 0x00FFFFFFu;
    std::memcpy(&c.contact_rec[6], &w6, 4);
  }
}

void position(Creature& c, float dt) {
  c.ai.x7b0 &= ~0x10000000u;  // (800A76AC: cleared on every live path, set by the slope push below)
  if (!TerrainActive()) {  // (no terrain: the old stand-in, position += velocity x dt)
    for (int k = 0; k < 3; ++k) c.pos[k] += c.vel[k] * dt;
    return;
  }
  // 800A76AC with +0x20C 0x4000000 (the script word NoTerrain, 80084FB0): no sweep. +0x1E8 = 0 (DAT_8019FCB0), AI
  // +0x7B0 |= 0x40000000, +0x282 = -1, position += velocity x dt (DAT_80408E9C), +0x650 (the contact record's +0x18
  // byte) = 0, +0x285 = 0. (The gate's other terms, AI +0x7B0 0x4000000 and the type-0x12 / level-0x12 cases, not here.)
  if (c.f20c & 0x4000000u) {
    c.x1e8 = 0.0f;
    c.ai.x7b0 |= 0x40000000u;
    c.platform = -1;
    for (int k = 0; k < 3; ++k) c.pos[k] += c.vel[k] * dt;
    std::uint32_t w6 = 0;
    std::memcpy(&w6, &c.contact_rec[6], 4);
    w6 &= 0x00FFFFFFu;
    std::memcpy(&c.contact_rec[6], &w6, 4);
    c.grounded = 0;
    static const bool trace = std::getenv("LSW_TRACE_NO_TERRAIN") != nullptr;  // (not in the original)
    static int n = 0;
    if (trace && n++ < 20)
      std::fprintf(stderr, "[no terrain] creature %d (type 0x%X): pos (%.2f %.2f %.2f) vel (%.2f %.2f %.2f)\n", c.index,
                   int(c.type), c.pos[0], c.pos[1], c.pos[2], c.vel[0], c.vel[1], c.vel[2]);
    return;
  }
  {
    const NoSweep ns = no_sweep_test(c);
    static const bool trace = std::getenv("LSW_TRACE_FLAT_TERRAIN") != nullptr;
    if (ns.skip) {
      if (trace) {
        static int n = 0;
        if (n++ < 40)
          std::fprintf(stderr, "[flat_terrain] creature %d type 0x%X: no sweep (floor query %d) pos (%.2f %.2f %.2f)\n",
                       c.index, int(c.type), ns.floor ? 1 : 0, c.pos[0], c.pos[1], c.pos[2]);
      }
      position_no_sweep(c, dt, ns.floor);
      if (c.drawn) tilt(c, 2);
      contact_pass(c, &c.contact_rec, 1);  // (local_88 -1: the record at +0x638)
      hazards(c);
      return;
    }
  }
  const float up = c.height * c.scale;
  float p[3] = {c.pos[0], c.pos[1] + up, c.pos[2]};
  float d[3] = {c.vel[0] * dt, c.vel[1] * dt, c.vel[2] * dt};  // (8000CA1C(dt): local_1A8 = +0x78 x dt)
  // The slope push (800A76AC before 8005A8DC): placed a frame ago (+0x107D), on the ground (+0x285) and moving across
  // (x or z): in a vehicle area (DAT_8040AFB8) always (kind 2), else in no state (AI +0x7DF -1) with the pad's stick
  // pushed (+0x61C's +0x28 > 0; any creature, the player too: kind 1). The move less its part along the floor normal
  // (+0xF48: f = -(n . d)), plus 0.015 x dt (DAT_8019FCBC, kind 2) or minus 0.006 x dt (DAT_8019FCC0, kind 1) along it,
  // replaces the move when its y is higher (a walker's fall eased to a slight press along the floor); kind 1 then sets
  // AI +0x7B0 0x10000000 (the acceleration factor, 800E8B1C). Without it a walker at a step alternated a frame of
  // gravity (its last contact the floor) and a still frame (the wall), so the wall time (+0x1E8) that makes AI
  // partners jump (80128D58) never passed 0.1 s: Retake_D's Force-built stairs (part 564).
  if (c.age != 0 && c.grounded != 0 && (d[0] != 0.0f || d[2] != 0.0f)) {
    int kind = 0;
    if (AreaFlag1() == 0) {
      if (c.ai.state == -1 && c.ai.pad && 0.0f < c.ai.pad->speed) kind = 1;
    } else {
      kind = 2;
    }
    if (kind != 0) {
      const float* n = c.floor_n;
      float f = n[2] * -d[2] + n[0] * -d[0] + n[1] * -d[1];
      if (kind == 2) f = dt * 0.015f + f;
      else f = f - dt * 0.006f;
      const float b[3] = {n[0] * f + d[0], n[1] * f + d[1], n[2] * f + d[2]};
      if (d[1] < b[1]) {
        d[0] = b[0], d[1] = b[1], d[2] = b[2];
        if (kind == 1) c.ai.x7b0 |= 0x10000000u;
      }
    }
  }
  const float tol = (c.chr->flags() & 0x800) ? 0.0f : 0.01f;     // 8005A8DC (DAT_80409040)
  // param_1 (800A786C): with the pad record's speed (AI +0x61C, +0x28) <= 0, the character's first info float x
  // +0xB8 x dt when the playing anim has no travel of its own (80095688) and the character lacks flag 0x800; else
  // 0. 80059300 skips the sweep, keeping +0x1065, for a grounded creature whose move is smaller than this on every
  // axis: standing still stays on the ground.
  float step = 0.0f;
  if (!(c.ai.pad && 0.0f < c.ai.pad->speed) && anim_travel(c, anim_playing(c.anim)) == 0.0f &&
      !(c.chr->flags() & 0x800))
    step = info_f(c, 0) * c.scale * dt;
  TerrainSweepResult r;
  r.r0 = c.sweep_r0, r.grounded = c.sweep_ground;
  const float d0[3] = {d[0], d[1], d[2]}, p0[3] = {p[0], p[1], p[2]};
  const float boost = (c.f28 & 0x20000u) ? 2.5f / info_f(c, 0x18) : 1.0f;
  if (c.f28 & 0x20000u) d[0] *= boost, d[2] *= boost;
  if (c.own_platform != -1) TerrainPlatformEnable(c.own_platform, false);
  // The group mask (80059300's last argument): 0x20 unless the character has flag 0x10 (800A7ED8..800A7EE0: andi.
  // 0x10, mfcr, rlwinm 8, bit 0x1A = cr0 EQ at 0x20; Ghidra shows it as "<< 1"). A polygon with a group byte (+0x61)
  // stops the sweep only when it has a bit of the mask: groups without 0x20 (the flagged surfaces: drops, water) are
  // passed through. (Was 2: characters stood on Gungan_B's invisible drop planes, type 3, and never fell.)
  TerrainSweep(c.index, step, c.radius, c.yscale, p, d, (c.chr->flags() & 0x10) ? 0u : 0x20u, tol, r);
  if (c.own_platform != -1) TerrainPlatformEnable(c.own_platform, true);
  if (c.f28 & 0x20000u) d[0] /= boost, d[2] /= boost;
  static const bool trace = std::getenv("LSW_TRACE_SWEEP") != nullptr;
  if (trace && c.player == 0)
    std::fprintf(stderr, "[sweep] p (%.3f %.3f %.3f) d (%.4f %.4f %.4f) -> p (%.3f %.3f %.3f) d (%.4f %.9g %.4f) ground %d "
                 "contact %d/%d platform %d r %.3f ys %.3f step %.4f rec (%.3f %.3f %.3f %.3f %.3f %.3f %.3f)\n", p0[0],
                 p0[1], p0[2], d0[0], d0[1], d0[2], p[0], p[1], p[2], d[0], d[1], d[2], r.grounded, r.contact, r.contacts,
                 r.platform, c.radius, c.yscale, step, r.contact_rec[0], r.contact_rec[1], r.contact_rec[2],
                 r.contact_rec[3], r.contact_rec[4], r.contact_rec[5], r.contact_rec[6]);
  c.sweep_r0 = r.r0, c.sweep_ground = r.grounded;
  c.platform = static_cast<std::int16_t>(r.platform);
  c.contact = static_cast<std::uint8_t>(r.contact);
  if (c.contact == 0 || r.contacts < 1) c.contact = 0;
  else std::memcpy(c.contact_rec, r.contact_rec, sizeof c.contact_rec);
  for (int k = 0; k < 3; ++k) c.vel[k] = d[k] * (1.0f / dt);  // 8000CA1C(1 / dt, +0x78, local_1A8)
  c.pos[0] = p[0], c.pos[1] = p[1] - up, c.pos[2] = p[2];
  // Turning with the platform (800A76AC, +0x28F 0): (0, 0, 1) through the platform's old and new matrices
  // (8005A7F8, 8000C700 = the 3x3 rows), headings by 8000ABDC(x, z), the signed change (8000B024) added to
  // +0x27E, +0x1066 and +0x1068 (8000B00C).
  float om[16], nm[16];
  if (c.platform != -1 && TerrainPlatformMatrices(c.platform, om, nm)) {
    const std::uint32_t a0 = NuAtan2D(om[8], om[10]), a1 = NuAtan2D(nm[8], nm[10]);
    const std::int16_t turn = static_cast<std::int16_t>((a1 - a0) & 0xFFFF);
    if (turn != 0) {
      c.ry = static_cast<std::uint16_t>(c.ry + turn);
      c.yaw = static_cast<std::uint16_t>(c.yaw + turn);
      c.yaw_want = static_cast<std::uint16_t>(c.yaw_want + turn);
    }
  }
  // +0x1E8 (800A76AC, +0x28F 0): up by dt while pushing at a wall (+0x107C, contact normal y +0x648 below 0.707,
  // DAT_8019FCC4), not resting, out of the jump state (0) and not a player; else down to 0 (DAT_8019FCB0). (The
  // original's resting and special-state branches set it to 0; the port's position() has only this path.)
  if (!c.dead) {
    if (c.contact == 0 || (c.f20c & 0x20000000u) || 0.707f <= c.contact_rec[4] || c.ai.state == 0 ||
        (c.f20c & 0x1000000u)) {
      c.x1e8 -= dt;
      if (c.x1e8 < 0.0f) c.x1e8 = 0.0f;
    } else {
      c.x1e8 += dt;
    }
  }
  // The floor (8005A470(0, 5, +0x6C, -1)).
  const float h = TerrainFloor(c.pos);
  if (h == 2000000.0f) {
    c.ai.x7b0 &= ~0x40000000u;
    // (DAT_80408FC0 != 0: back to +0x9C; 0 in this build.)
  } else {
    c.ai.x7b0 |= 0x40000000u;
  }
  // LAB_800A8278 / 800D2C5C: +0x220, +0x107A, the surface type and the normal.
  c.floor = h;
  if (h == 2000000.0f) {
    c.floor_platform = -1;
    c.surface = 0;
    c.ai.x7e7 = 0;
    c.floor_n[0] = 0.0f, c.floor_n[1] = 1.0f, c.floor_n[2] = 0.0f;
  } else {
    const int t = TerrainFloorType();
    c.surface = static_cast<std::uint8_t>(0x1D < static_cast<unsigned>(t) ? 0 : t);
    c.ai.x7e7 = static_cast<std::uint8_t>(t);  // (+0x7E7: unclamped)
    c.floor_platform = static_cast<std::int16_t>(TerrainPlatform());
    TerrainFloorNormal(c.floor_n);
  }
  flagged_floor(c);  // (800D2C5C's end)
  reflect_record(c);  // (its mirror part: after the floor; the level 0x5C rule last)
  // (+0x282 from +0x107A tests +0x285 as the last frame left it: before the reset below.)
  if (c.platform == -1 && c.grounded != 0 && c.floor_platform != -1) c.platform = c.floor_platform;
  c.grounded = c.sweep_ground ? 1 : 0;  // (+0x1065)
  if (near_floor(c)) c.grounded |= 2;   // 800D51E4
  if (c.drawn) tilt(c, 2);  // 800D2E44(c, 2) when +0x28C
  contact_pass(c, r.recs, r.contacts < 8 ? r.contacts : 8);  // (800A76AC's tail: auStack_198, local_88)
  hazards(c);  // (800A76AC's tail)
}

}  // namespace

const float* CreatureStartPos(int i) { return start_pos(i); }
void CreatureSetStart(int i, const float p[3], std::uint16_t angle) {
  std::memcpy(g_start_pos[i & 7], p, sizeof g_start_pos[0]);
  g_start_ang[i & 7] = angle;
}
std::uint16_t CreatureStartAngle(int i) { return g_start_ang[i & 7]; }

void CreatureFloorProbe(Creature& c) {  // 800A34B0: 8005A470(0, 5, +0x6C, -1) and 800D2C5C's surface record
  c.flagged = 2000000.0f, c.flagged_type = 0xFF;  // (800A34B0: +0x224 / +0x287 first)
  c.floor = TerrainFloor(c.pos);
  if (c.floor == 2000000.0f) {
    c.floor_platform = -1;
    c.surface = 0;
    c.ai.x7e7 = 0;
    c.floor_n[0] = 0.0f, c.floor_n[1] = 1.0f, c.floor_n[2] = 0.0f;
  } else {
    const int t = TerrainFloorType();
    c.surface = std::uint8_t(0x1D < unsigned(t) ? 0 : t);
    c.ai.x7e7 = std::uint8_t(t);
    c.floor_platform = std::int16_t(TerrainPlatform());
    TerrainFloorNormal(c.floor_n);
    // (AI +0x70C / +0x710 follow the surface table's flags in 800D149C, CreatureLightUpdate.)
  }
  reflect_record(c);  // (800D2C5C's mirror part)
}

bool CreatureSnapToFloor(Creature& c, int mode) {  // 800ABA9C (mode 2 not ported: no caller here passes it)
  if ((CurrentWorld()->flags & 0x20) || c.floor == 2000000.0f) return false;  // DAT_8019FE90
  const float h = c.height * c.scale;
  if (c.type == 0xF) {
    c.pos[1] -= h;
    c.mid[1] -= h;
  }
  bool r = false;
  if (mode == 0 || c.pos[1] + h <= c.floor + 0.1f) {
    r = true;
    const float y = c.floor - h + 0.1f;  // DAT_8019FE94
    c.pos[1] = y;
    c.mid[1] = y;
  }
  c.vel[1] = -1.0f;  // DAT_8019FE98
  return r;
}

Creature* CreatureAt(int i) { return 0 <= i && i < kCreatureMax ? &g_creatures[i] : nullptr; }
int CreatureCount() { return g_count; }

int CreatureCountFlag208(std::uint32_t bits) {  // (801370AC's first loop)
  int n = 0;
  for (int i = 0; i < g_count; ++i) {
    const Creature& c = g_creatures[i];
    if ((c.f20c & 0x80080000u) == 0x80080000u && (c.f208 & bits)) ++n;
  }
  return n;
}

Creature* CreatureFindType(int type, std::uint32_t f208, bool dead_too) {  // 800D515C
  for (int i = 0; i < g_count; ++i) {
    Creature& c = g_creatures[i];
    if ((c.f20c & 0x80080000u) != 0x80080000u) continue;
    if (f208 && (c.f208 & f208) != f208) continue;
    if (type != -1 && c.type != type) continue;
    if (dead_too || !c.dead) return &c;
  }
  return nullptr;
}

std::uint8_t CreatureContactType(const Creature& c) {
  std::uint32_t bits;  // (the port keeps the record's words as floats, bit for bit)
  std::memcpy(&bits, &c.contact_rec[6], 4);
  return static_cast<std::uint8_t>(bits >> 24);
}

namespace {
// The Force use from the control callbacks (char +0x14): the jedi's 800FCD28 calls 800F3A84(c, pressed &
// 0x80, held & 0x80, anim, type not 0x4A / 0x71) unless the type is 0x75 (its other moves, 800F72B8 /
// 800F68D8 / 800F4E8C / 800F5504 / 800F5C34 first and 800F7B44 after: force_moves.cpp); the generic 800FC72C
// calls 800F3A84(c, 0, 0, -1, 0) for a player (+0x20C bit 0x1000000).
// 800EC0A0: in a tube (0x15) the creature stays while its box overlaps the tube's heights and its centre is
// within the radius (x / z), else back to -1; otherwise the first enabled tube it is strictly inside
// takes it (0x15, +0x7CF = the index).
void tube_check(Creature& c) {
  const std::vector<Tube>& tubes = Tubes();
  static const bool trace = std::getenv("LSW_TRACE_TUBES") != nullptr;  // (not in the original)
  auto inside = [&](const Tube& t, bool edge) {
    if (c.box_max[1] < t.y0 || t.y1 < c.box_min[1]) return false;
    const float dz = c.mid[2] - t.z, dx = c.mid[0] - t.x, d2 = dx * dx + dz * dz;
    return edge ? d2 <= t.r2 : d2 < t.r2;
  };
  if (c.ai.state == 0x15) {
    if (c.ai.tube < tubes.size() && inside(tubes[c.ai.tube], true)) return;
    c.ai.state = -1;
    if (trace) std::fprintf(stderr, "[tubes] creature %p leaves tube %d at y %.3f\n", static_cast<void*>(&c), c.ai.tube, c.mid[1]);
    return;
  }
  for (std::size_t i = 0; i < tubes.size(); ++i)
    if (tubes[i].on && inside(tubes[i], false)) {
      c.ai.state = 0x15;
      c.ai.tube = static_cast<std::uint8_t>(i);
      if (trace) std::fprintf(stderr, "[tubes] creature %p enters tube %d at y %.3f\n", static_cast<void*>(&c), int(i), c.mid[1]);
      return;
    }
}

// 80092E18(0, 0, type, idx, 1): anim idx's whole length in seconds less its record's +0x10 ((length - 1) /
// rate (+0x14) - +0x10, 8019DF6C 1 / 8019DF70 30 / 8019DF74 1/30); 0 without the anim.
float anim_time(const Creature& c, int idx) {
  if (!slot_has(c, idx)) return 0.0f;  // 8019DF68
  const CharAnim& r = *c.slot->anims[idx];
  return (NuAnimLength(*c.slot->data[idx]) - 1.0f) / r.f[2] - r.f[1];
}

float dist2(const float a[3], const float b[3]) {  // 8000CD08
  const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
  return dx * dx + dy * dy + dz * dz;
}

bool trace_zipups() {  // (not in the original)
  static const bool t = std::getenv("LSW_TRACE_TUBES") != nullptr;
  return t;
}

// 80108DB4 (a player's jump again on landing): obstacles not doors / gadgets (+0x22 0), not waiting in their chain,
// not started (+0x1F 0), with a ter_type equal to the floor's terrain type (+0x7E7) start (8010624C, ObstacleStart).
void obstacles_landed_on(Creature& c) {
  for (Obstacle& o : Obstacles()) {
    if (o.type != 0 || (o.flags & 0x20000) || o.b1F != 0 || o.ter_type == 0xFF || c.ai.x7e7 != o.ter_type) continue;
    ObstacleStart(o, &c);  // 8010624C
    if (trace_zipups()) std::fprintf(stderr, "[jump] landing starts obstacle %s (ter_type %d)\n", o.name, o.ter_type);
  }
}

// 80106398 (800D197C, each creature after 800A647C): the obstacles that are plain (+0x22 0), not waiting in their chain
// and not started, unless no_player_collision (+0x18 & 2) or, for non_tiptoe ones (0x4000), the creature is on the
// ground (+0x285), its wanted anim (+0x4E) isn't 5 or the pad speed is at most info +0x10, and it didn't just come near
// the floor (+0x284 word & 0x20200 == 0x20000: +0x285 bit 1 without +0x286 bit 1).
//   On the obstacle's terrain (ter_type +0x21 != -1, and the wall contact's type (+0x107C, +0x650) or the floor's
//   (+0x220 set, AI +0x7E7) is it, with the floor case on the ground or near it, 800D51E4): every collidable part.
//   Else the creature's centre (+0x90) must be within +0xBC + the obstacle's radius (+0x44) of its centre (+0x38); then
//   the collidable parts (flags not 0x18 / 1; with a ter_type only ter_collision ones, 2) whose box centre (+0x1C) is
//   within +0xBC + ex: the y difference scaled by (+0x1EC + ex) / (+0x1F0 + ey) unless both pairs match.
// A part reached: any_contact (1) starts it (8010624C) unless check_ground (0x40) and off the ground; obstacles without
// a ter_type that don't start push back: the direction from the part to last frame's centre (+0xA8) x info +0x18 / 2.1
// x 0.666 (DAT_801A9B70 / 74), summed and averaged (1.0 / n, DAT_801A9B80) into the velocity (+0x78).
void obstacles_touched(Creature& c) {
  const CharInfo* ci = c.chr ? c.chr->info() : nullptr;
  const float top = ci ? bef32(ci->raw + 0x18) : 0.0f;
  const float walk = ci ? bef32(ci->raw + 0x10) : 0.0f;
  const float ry = c.box_h;  // (+0x1F0)
  float acc[3] = {0.0f, 0.0f, 0.0f};  // DAT_801A9B68
  int n = 0;
  for (Obstacle& o : Obstacles()) {
    if (o.type != 0 || (o.flags & 0x20000) || o.b1F != 0) continue;
    if (o.flags & 2) continue;
    const bool tiptoe_ok = !(o.flags & 0x4000) || !c.grounded ||
                           (c.anim.want != 5 && c.ai.pad && walk < c.ai.pad->speed) ||
                           ((c.grounded & 2) && !(c.prev_grounded & 2));
    if (!tiptoe_ok) continue;
    bool any = false, off_ground = false;
    if ((o.flags & 0x40) && !c.grounded) off_ground = true;
    else if (o.flags & 1) any = true;
    const int cv = std::int8_t(o.ter_type);
    bool on_terrain;
    if (cv == -1 || ((!c.contact || CreatureContactType(c) != cv) &&
                     (c.floor == 2000000.0f || std::int8_t(c.ai.x7e7) != cv || (!c.grounded && !near_floor(c))))) {
      on_terrain = false;
      const float d0 = o.c[0] - c.mid[0], d1 = o.c[1] - c.mid[1], d2 = o.c[2] - c.mid[2];
      const float rr = c.box_r + o.r;
      if (rr * rr <= d2 * d2 + d0 * d0 + d1 * d1) continue;
    } else {
      on_terrain = true;
    }
    for (ObstaclePart& p : o.parts) {
      if ((p.flags & 0x18) || (p.flags & 1)) continue;
      if (cv != -1 && !on_terrain && !(p.flags & 2)) continue;
      if (!on_terrain) {
        const float dx = p.c[0] - c.mid[0], dz = p.c[2] - c.mid[2];
        float dy = p.c[1] - c.mid[1];
        if (c.box_r != ry || p.ex != p.ey) dy *= (c.box_r + p.ex) / (ry + p.ey);
        const float rr = c.box_r + p.ex;
        if (rr * rr <= dz * dz + dx * dx + dy * dy) continue;
      }
      const bool start = (cv == -1 || on_terrain) && any && !off_ground;
      if (start) {
        ObstacleStart(o, &c);  // 8010624C
        break;
      }
      if (cv == -1) {
        ++n;
        float d[3] = {c.prev_mid[0] - p.c[0], c.prev_mid[1] - p.c[1], c.prev_mid[2] - p.c[2]};  // 8000EDF8
        const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);  // 8000CB74 (0 length: 0, DAT_8018EF44)
        const float inv = 0.0f < l ? 1.0f / l : 0.0f;
        d[0] *= inv, d[1] *= inv, d[2] *= inv;
        const float k = top / 2.1f * 0.666f;
        acc[0] += d[0] * k, acc[1] += d[1] * k, acc[2] += d[2] * k;  // 8000CA1C, 8000EDD4
      }
    }
  }
  if (n > 0) {
    if (n > 1) {
      const float k = 1.0f / float(n);
      acc[0] *= k, acc[1] *= k, acc[2] *= k;
    }
    c.vel[0] = acc[0], c.vel[1] = acc[1], c.vel[2] = acc[2];
  }
}

// 800956DC(slot, idx, i): the anim record's event time i (+0x24 + 4 i; 0 without the anim). 80095630(c + 8, idx,
// 1, 0): the anim's time when it is the one playing (+0x42) or, while blending, the one blended to (+0x40).
float anim_event(const Creature& c, int idx, int i) {
  if (!slot_has(c, idx) || i < 0 || 3 < i) return 0.0f;  // DAT_8019DFBC
  return c.slot->anims[idx]->f[6 + i];
}
const float* anim_time_of(const Creature& c, int idx) {
  if (!c.anim.blending) return c.anim.cur == idx ? &c.anim.time : nullptr;
  return c.anim.to == idx ? &c.anim.to_time : nullptr;
}

bool trace_attacks() {  // (not in the original)
  static const bool t = std::getenv("LSW_TRACE_ATTACKS") != nullptr;
  return t;
}

// --- The weapon and the ground attacks (800FCD28's 800F0504 .. 800FC5C0) ---

// 80092E18(t, 0, type, idx, 0): the time left in anim idx from its time t, in seconds ((length - t) / rate (+0x14);
// t outside 1..length: the whole length - 1); 0 without the anim (DAT_8019DF68).
float anim_left(const Creature& c, int idx, float t) {
  if (!slot_has(c, idx)) return 0.0f;
  const float len = NuAnimLength(*c.slot->data[idx]);
  const float f = (t < 1.0f || len <= t) ? len - 1.0f : len - t;
  return f / c.slot->anims[idx]->f[2];
}

// The attack state 0x1C (800ED648, 800F0504, 800F08B0, 800F22E4, 800F3608 alike): +0x796 = one of anims 0x1D /
// 0x1E / 0x1F the slot has, by 800B9ED4 / (0xFFFF / n + 1), not the last one; +0x6F4 = t; "SaberMove01".
void enter_attack(Creature& c, float t) {
  CreatureAI& ai = c.ai;
  ai.state = 0x1C;
  int list[3], n = 0;
  for (int a = 0x1D; a <= 0x1F; ++a)
    if (slot_has(c, a)) list[n++] = a;
  int v = n ? list[0] : 0x1D;  // (none: the original reads an unset slot; STAND-IN 0x1D)
  if (1 < n) {
    do v = list[int(GameRand()) / (0xFFFF / n + 1)];
    while (v == ai.x796);
  }
  ai.x796 = std::int16_t(v);
  ai.x6f4 = t;
  SfxPlayName("SaberMove01", c.mid);  // 8006DCD4(.., +0x90)
}

// A swing's hit (800F08B0 / 800F22E4 / 800F3608 at their anims' events): +0x7D2 = 1, +0x7D0 |= 5, +0x7D1 = v, and
// "SaberSaber01" when the target creature (+0x678) is blocking (0xD / 0x1C).
void swing_hit(Creature& c, std::uint8_t v) {
  CreatureAI& ai = c.ai;
  ai.x7d2 = 1;
  ai.x7d0 |= 5;
  ai.x7d1 = v;
  if (ai.x678 && (ai.x678->ai.state == 0xD || ai.x678->ai.state == 0x1C)) SfxPlayName("SaberSaber01", c.mid);  // 8006DCD4(.., +0x90)
  if (trace_attacks())
    std::fprintf(stderr, "[attack] creature %p hits: state 0x%X, +0x7D1 %d (+0x7D0 = 0x%X)\n", static_cast<void*>(&c),
                 ai.state & 0xFF, v, ai.x7d0);
}

// 800ECE68's Force objects (and 800ED648's lunge): the nearest one with its 3-D distance squared from the collision
// centre (+0x90) under best, not hidden (+0x20 bit 2), its .for entry with bit 30 (+0x34), drawn (+0xC0; players
// only), not on the creature's own platform, and (unless any_side) in front (8000C8BC by -+0x1068). -1 none.
int nearest_force_object(const Creature& c, double& best, bool any_side) {
  const float fx = NuSin(c.yaw_want), fz = NuCos(c.yaw_want);
  int obj = -1;
  std::vector<ForceObj>& os = ForceObjects();
  const std::vector<ForceEntry>& table = ForceTable();
  for (std::size_t i = 0; i < os.size(); ++i) {
    const ForceObj& o = os[i];
    if ((o.flags & 2) || o.entry < 0 || std::size_t(o.entry) >= table.size()) continue;
    if (!(table[std::size_t(o.entry)].bits34 & 0x40000000u)) continue;
    if ((c.f20c & 0x1000000u) && !o.drawn) continue;
    if (o.platform != -1 && o.platform == c.platform) continue;
    const float d[3] = {c.mid[0] - o.cur[0], c.mid[1] - o.cur[1], c.mid[2] - o.cur[2]};  // 8000CD08
    const double d2 = double(d[2] * d[2] + d[0] * d[0] + d[1] * d[1]);
    if (best <= d2) continue;
    if (!any_side && !(d[0] * fx + d[2] * fz < 0.0f)) continue;
    obj = int(i);
    best = d2;
  }
  return obj;
}

// DAT_8040A72C: 800ECE68's distance squared to what it picked (read by 800F3608).
float g_pick_dist2 = 0.0f;

// 800ECAE8(r, c): the nearest creature (flags 0x80080000, +0x28F 0) with +0x208 bit 0 (the team bit: only the script
// command 8012DC18 sets it, not ported) within r (3-D, +0x6C) whose offset has a NEGATIVE dot with the stick's
// direction (pad +0x26 + the camera yaw: +0x792; decoded as written: behind it). DAT_8040A72C = its distance squared.
Creature* team_target_behind(const Creature& c, float r) {
  const float fx = NuSin(std::uint16_t(c.ai.want_yaw)), fz = NuCos(std::uint16_t(c.ai.want_yaw));
  double best = 100000000.0;  // DAT_801A9088
  Creature* pick = nullptr;
  for (int i = 0; i < CreatureCount(); ++i) {
    Creature* t = CreatureAt(i);
    if (!t || t == &c || (t->f20c & 0x80080000u) != 0x80080000u || t->dead || !(t->f208 & 1)) continue;
    const float d[3] = {t->pos[0] - c.pos[0], t->pos[1] - c.pos[1], t->pos[2] - c.pos[2]};
    const double d2 = double(d[2] * d[2] + d[0] * d[0] + d[1] * d[1]);
    if (!(d2 < double(r * r))) continue;
    if (!(fx * d[0] + fz * d[2] < 0.0f)) continue;  // DAT_801A908C
    if (d2 < best) {
      pick = t;
      best = d2;
    }
  }
  g_pick_dist2 = float(best);
  return pick;
}

// 800ECC68(r, c, arc): the nearest creature (flags 0x80080000, +0x28F 0) without the team bit within r (3-D), while
// the stick is pushed not behind its direction, within arc of the facing (+0x1068). DAT_8040A730 = its distance squared.
Creature* plain_target(const Creature& c, float r, int arc, float& dist2) {
  const float speed = c.ai.pad ? c.ai.pad->speed : 0.0f;
  const float fx = NuSin(std::uint16_t(c.ai.want_yaw)), fz = NuCos(std::uint16_t(c.ai.want_yaw));
  double best = 100000000.0;  // DAT_801A9094
  Creature* pick = nullptr;
  for (int i = 0; i < CreatureCount(); ++i) {
    Creature* t = CreatureAt(i);
    if (!t || t == &c || (t->f20c & 0x80080000u) != 0x80080000u || t->dead || (t->f208 & 1)) continue;
    const float d[3] = {t->pos[0] - c.pos[0], t->pos[1] - c.pos[1], t->pos[2] - c.pos[2]};
    const double d2 = double(d[2] * d[2] + d[0] * d[0] + d[1] * d[1]);
    if (!(d2 < double(r * r))) continue;
    if (0.0f < speed && !(0.0f <= fx * d[0] + fz * d[2])) continue;  // DAT_801A9090
    if (arc != 0) {
      const int a = int(std::uint16_t(gc::fn_8000ABDC(t->pos[0] - c.pos[0], t->pos[2] - c.pos[2])));
      const int diff = angle_diff(c.yaw_want, std::uint16_t(a));  // 800CFF58(+0x1068, a)
      if (diff < -arc || arc < diff) continue;
    }
    if (d2 < best) {
      pick = t;
      best = d2;
    }
  }
  dist2 = float(best);
  return pick;
}

// 800ECE68(r, c, turn, mode): the attack's target. +0x678 / +0x640 cleared. A player with mode 0 and the stick pushed:
// 800ECAE8 -> +0x678 (2). Without one: +0x2F4 (an AI's list: not kept, none) within its +0x2F8 (1). A player then the
// nearest Force object within r (in front unless mode 2) -> +0x640 (3), else 800ECC68(r, c, 0x2000) -> +0x678 (2;
// none keeps the result). Others: Force objects only with +0xF24 bit 0x2000000 (not kept: none). turn: with no
// creature target, the stick pushed and +0x7C4, +0x1068 = +0x792. Returns 0..3.
int pick_attack_target(Creature& c, float r, bool turn, int mode) {
  CreatureAI& ai = c.ai;
  ai.x678 = nullptr;
  ai.x640 = -1;
  int ret = 0;
  const bool player = (c.f20c & 0x1000000u) != 0;
  const float speed = ai.pad ? ai.pad->speed : 0.0f;
  bool search = player;  // (+0xF24 bit 0x2000000 for the others: not kept)
  if (player && mode == 0 && 0.0f < speed) {
    ai.x678 = team_target_behind(c, r);
    if (ai.x678) ret = 2;
  }
  // (LAB_800ECF14: +0x2F4 none.)
  if (search) {
    double best = double(r * r);
    ai.x640 = nearest_force_object(c, best, mode == 2);
    if (ai.x640 != -1) {
      g_pick_dist2 = float(best);
      ret = 3;
    } else {
      float d2 = 0.0f;
      ai.x678 = plain_target(c, r, 0x2000, d2);
      if (ai.x678) {
        ret = 2;
        g_pick_dist2 = d2;
      }
    }
  }
  if (turn && !ai.x678 && 0.0f < speed && ai.x7c4) c.yaw_want = std::uint16_t(ai.want_yaw);
  if (trace_attacks())
    std::fprintf(stderr, "[attack] creature %p picks: %d (creature %p, Force object %d, d2 %.3f)\n", static_cast<void*>(&c),
                 ret, static_cast<void*>(ai.x678), ai.x640, g_pick_dist2);
  return ret;
}

// 800E356C(c, n): the jump sounds by name (8006DCD4): none with char flag 0x40; without flags 0x2000008
// "Jp_Ami_Jump" at the position (+0x6C); else at the foot (+0x1AC) by n: 0 "Jp_OQ_Jump", 1 "Jp_OQ_DJump",
// 2 "Jp_OQ_BackF" (Grievous, type 0x4A: "GrievRollBack"), 3 "JumpLunge" ("GrievJumpSlam"), 4 "JumpSlam" ("GrievX2Slam").
void jump_sound(const Creature& c, int n) {
  const std::uint32_t f = c.chr->flags();
  if (f & 0x40) return;
  if (!(f & 0x2000008)) {
    SfxPlayName("Jp_Ami_Jump", c.pos);
    return;
  }
  const bool g = c.type == 0x4A;
  const char* s = nullptr;
  switch (n) {
    case 0: s = "Jp_OQ_Jump"; break;
    case 1: s = "Jp_OQ_DJump"; break;
    case 2: s = g ? "GrievRollBack" : "Jp_OQ_BackF"; break;
    case 3: s = g ? "GrievJumpSlam" : "JumpLunge"; break;
    case 4: s = g ? "GrievX2Slam" : "JumpSlam"; break;
    default: break;
  }
  if (s) SfxPlayName(s, c.foot);
}

// The back flip (800F08B0 in a block with an attacker, 800F22E4 in a combo's window): A pressed with anim 0x14.
// 800ECE68(1, c, 0, 1); up at info +0x40, state 0 kind 2, +0x7A0 = -1, (a player: +0xF24 |= 0x80000: not kept),
// off the ground (+0x1064 / +0x285 0), +0x768 / +0x6C8 / +0x728 = 0, +0x7C3 = 1, +0x7D8 = 0, 800E356C(c, 2); anim
// 0x14 backward (+0x7BF 0), or (type 8 in a combo on anim 0x3C) 0xE forward (+0x7BF 1).
void back_flip(Creature& c, bool forward) {
  CreatureAI& ai = c.ai;
  pick_attack_target(c, 1.0f, false, 1);  // DAT_801A91F4 / DAT_801A9298
  c.vel[1] = info_f(c, 0x40);
  ai.state = 0;
  ai.x7a0 = -1;
  c.sweep_r0 = 0;
  c.grounded = 0;
  ai.x7be = 2;
  ai.x768 = 0.0f;
  ai.skid = 0.0f;
  ai.x7c3 = 1;
  ai.x728 = 0.0f;
  ai.x7d8 = 0;
  jump_sound(c, 2);  // 800E356C
  AnimStateInit(c.anim, forward ? 0xE : 0x14);
  ai.x7bf = forward ? 1 : 0;
  if (trace_attacks()) std::fprintf(stderr, "[attack] creature %p flips back (up %.3f)\n", static_cast<void*>(&c), c.vel[1]);
}

// The weapon's sounds (800EFE7C / 800F01C4 / 800F22E4 / 800F99D4, 8006DCD4 at +0x90): char flag 8 "SaberOn" /
// "SaberOff" (not in area 9 for a non-player), type 0x3E "SBD_ArmOut" / "SBD_ArmUp", flag 0x80 "JgBlastD" /
// "JgBlastH". plain: the anim-driven branches of 800EFE7C / 800F01C4, which test neither the type nor flag 0x80.
void weapon_sound(const Creature& c, bool on, bool plain = false) {
  const std::uint32_t f = c.chr->flags();
  if (f & 8) {
    const LevelWorld* w = CurrentWorld();
    if ((w && w->area == 9) && c.player == -1) return;  // (PTR_DAT_80409410 +0x19C)
    SfxPlayName(on ? "SaberOn" : "SaberOff", c.mid);
  } else if (plain) {
    SfxPlayName(on ? "JgBlastD" : "JgBlastH", c.mid);
  } else if (c.type == 0x3E) {
    SfxPlayName(on ? "SBD_ArmOut" : "SBD_ArmUp", c.mid);
  } else if (f & 0x80) {
    SfxPlayName(on ? "JgBlastD" : "JgBlastH", c.mid);
  }
}

// 800EFE7C, state 8 (drawing the weapon): the stick pushed (+0x61C +0x28 > 0) -> +0x7CC = 1 (800ED214 fades it in),
// sound when +0x6BC <= 0, state -1. Else while anim 0x13 plays (+0x42, or blended to +0x40): +0x6B8 counts down; on
// it +0x6BC follows the anim from its event 0 to its event 1 (each at least 1; event 1 missing or before event 0: the
// anim's length), or 1 - +0x6B8 / its time when the events are unusable or 0x13 isn't the anim asked for; sound as it
// rises past 0. Run out: state -1, +0x7B4 = 1, +0x6BC = 1. Another anim: +0x6BC = 0.
void weapon_draw(Creature& c, float dt) {
  CreatureAI& ai = c.ai;
  if (ai.state != 8) return;
  if (0.0f < ai.pad->speed) {
    ai.x7cc = 1;
    if (ai.x6bc <= 0.0f) weapon_sound(c, true);
    ai.state = -1;
    return;
  }
  const int playing = c.anim.blending ? c.anim.to : c.anim.cur;
  if (playing != 0x13) {
    ai.x6bc = 0.0f;
    return;
  }
  ai.x6b8 -= dt;
  if (ai.x6b8 <= 0.0f) {
    ai.state = -1;
    ai.saber = 1;
    ai.x6bc = 1.0f;
    if (trace_attacks()) std::fprintf(stderr, "[attack] creature %p: weapon drawn\n", static_cast<void*>(&c));
    return;
  }
  const float before = ai.x6bc;
  float e0 = std::max(anim_event(c, 0x13, 0), 1.0f), e1 = std::max(anim_event(c, 0x13, 1), 1.0f);
  if (e1 <= 1.0f || e1 < e0) e1 = NuAnimLength(*c.slot->data[0x13]);  // 800215F0
  if (e0 < 1.0f || e1 <= 1.0f || c.anim.want != 0x13) {
    ai.x6bc = 1.0f - ai.x6b8 / anim_time(c, 0x13);
  } else {
    const float t = c.anim.blending ? c.anim.to_time : c.anim.time;
    ai.x6bc = t < e0 ? 0.0f : (e1 <= t ? 1.0f : (t - e0) / (e1 - e0));
  }
  if (before <= 0.0f && 0.0f < ai.x6bc) weapon_sound(c, true, true);
}

// 800F01C4, state 7 (putting it away): the mirror image with anim 0x12 (+0x7CC = 2 on the stick, sound when +0x6BC
// >= 1; +0x6BC from 1 down to 0, +0x6B8 / its time when the events are unusable). Run out: state -1, +0x7B4 = 0,
// +0x6BC = 0. Another anim: +0x6BC = 1.
void weapon_put_away(Creature& c, float dt) {
  CreatureAI& ai = c.ai;
  if (ai.state != 7) return;
  if (0.0f < ai.pad->speed) {
    ai.x7cc = 2;
    if (1.0f <= ai.x6bc) weapon_sound(c, false);
    ai.state = -1;
    return;
  }
  const int playing = c.anim.blending ? c.anim.to : c.anim.cur;
  if (playing != 0x12) {
    ai.x6bc = 1.0f;
    return;
  }
  ai.x6b8 -= dt;
  if (ai.x6b8 <= 0.0f) {
    ai.state = -1;
    ai.saber = 0;
    ai.x6bc = 0.0f;
    if (trace_attacks()) std::fprintf(stderr, "[attack] creature %p: weapon put away\n", static_cast<void*>(&c));
    return;
  }
  const float before = ai.x6bc;
  float e0 = std::max(anim_event(c, 0x12, 0), 1.0f), e1 = std::max(anim_event(c, 0x12, 1), 1.0f);
  if (e1 <= 1.0f || e1 < e0) e1 = NuAnimLength(*c.slot->data[0x12]);
  if (e0 < 1.0f || e1 <= 1.0f || c.anim.want != 0x12) {
    ai.x6bc = ai.x6b8 / anim_time(c, 0x12);
  } else {
    const float t = c.anim.blending ? c.anim.to_time : c.anim.time;
    ai.x6bc = t < e0 ? 1.0f : (e1 <= t ? 0.0f : 1.0f - (t - e0) / (e1 - e0));
  }
  if (1.0f <= before && ai.x6bc < 1.0f) weapon_sound(c, false, true);
}

// 800ED214: +0x7CC 1 / 2 moves +0x6BC toward 1 / 0 at 5 a second (DAT_801A90E4); there, +0x7B4 = 1 / 0, +0x7CC = 0.
void weapon_fade(Creature& c, float dt) {
  CreatureAI& ai = c.ai;
  if (ai.x7cc != 1 && ai.x7cc != 2) return;
  const float to = ai.x7cc == 1 ? 1.0f : 0.0f;
  if (to < ai.x6bc) ai.x6bc = std::max(to, ai.x6bc - dt * 5.0f);
  else if (ai.x6bc < to) ai.x6bc = std::min(to, ai.x6bc + dt * 5.0f);
  if (ai.x7cc == 1 ? 1.0f <= ai.x6bc : ai.x6bc <= 0.0f) {
    ai.saber = ai.x7cc == 1 ? 1 : 0;
    ai.x7cc = 0;
  }
}

// 800F0504, state 0xA (type 8's spin after a combo on anim 0x3C): +0x6D0 += dt; the yaw +0x27E / +0x1066 / +0x1068 =
// +0x78C +- (+0x6D0 / +0x6D4) x 0x8000 by +0x7B9. At the end: attack held -> 0x1C (0.3, DAT_801A91DC), else -1.
void spin_state(Creature& c, bool attack_held, float dt) {
  CreatureAI& ai = c.ai;
  if (ai.state != 0xA) return;
  ai.x6d0 += dt;
  float r = 1.0f;
  if (ai.x6d0 < ai.x6d4) r = ai.x6d0 / ai.x6d4;
  else if (!attack_held) ai.state = -1;
  else enter_attack(c, 0.3f);
  const std::int16_t d = std::int16_t(int(r * 32768.0f));  // DAT_801A91E4
  c.ry = std::uint16_t(ai.x7b9 == 1 ? ai.x78c + d : ai.x78c - d);
  c.yaw = c.ry;
  c.yaw_want = c.ry;
}

// 800F06D8: the block state 0xD with a random attack anim (+0x796), +0x7C1 = 0; a bullet (+0x684) -> +0x688, 0.3 s;
// else +0x644 -> +0x648, 0.3 s; else the attacker (+0x680) -> +0x67C, 0.1 s, +0x7BB = its combo count + 1. "SaberMove01".
void block_start(Creature& c) {
  CreatureAI& ai = c.ai;
  enter_attack(c, 0.0f);  // (its pick, sound; state and time set below)
  ai.state = 0xD;
  ai.x7c1 = 0;
  if (ai.x684) {
    ai.x688 = ai.x684;
    ai.x67c = nullptr;
    ai.x648 = nullptr;
    ai.x6f4 = 0.3f;  // DAT_801A91E8
    ai.x7bb = 0;
  } else if (ai.x644) {
    ai.x688 = nullptr;
    ai.x67c = nullptr;
    ai.x648 = ai.x644;
    ai.x6f4 = 0.3f;
    ai.x7bb = 0;
  } else {
    ai.x688 = nullptr;
    ai.x67c = ai.x680;
    ai.x648 = nullptr;
    ai.x6f4 = 0.1f;  // DAT_801A91EC
    ai.x7bb = std::uint8_t(ai.x67c->ai.x7e2 + 1);
  }
  if (trace_attacks())
    std::fprintf(stderr, "[attack] creature %p blocks (attacker %p, anim 0x%X)\n", static_cast<void*>(&c),
                 static_cast<void*>(ai.x67c), ai.x796);
}

// 800F08B0(c, attack pressed, attack held, jump pressed): the block. With the weapon out (+0x7CC 0) and an attack anim
// (0x1D..0x1F): +0x684 = the nearest bolt heading at it (800BA480 over 803E8690, blasts.cpp), +0x680 =
// a creature in combo state 5 (window shut: +0x7B6 / +0x7B8 0) aiming at it (+0x678); without either, a player's
// +0x644 = 800B99D0's pick (a part flying at it, by velocity; flags 0x800A). Any -> +0x7C2 = 1 in state -1.
// State 0xD: an attacker (+0x67C) and A pressed with anim 0x14 -> the back flip. Else before +0x7C1: the timer
// (+0x6F4) runs to +0x7C1 = 1 (+0x6F4 = 0.2) unless an attacker with +0x7BB, which is cleared once the attacker isn't
// swinging past it (+0x7BB < its +0x7E2 + 1). After: B pressed with a target -> another block (800F06D8); else (B held
// with a bullet: +0x6F4 = 0.2) the timer, then B held -> 0x1C (0.3, DAT_801A91FC), else -1.
void block_state(Creature& c, bool attack_pressed, bool attack_held, bool jump_pressed, float dt) {
  CreatureAI& ai = c.ai;
  const bool has = slot_has(c, 0x1D) || slot_has(c, 0x1E) || slot_has(c, 0x1F);
  if (ai.saber && !ai.x7cc) {
    ai.x684 = has ? BlastHeadingAt(c) : nullptr;  // 800BA480
    if (ai.x684 && trace_attacks()) {  // (not in the original)
      const Blast* b = static_cast<const Blast*>(ai.x684);
      std::fprintf(stderr, "[attack] creature %p: bolt %d heading at it (%.2f away, kind %d)\n", static_cast<void*>(&c),
                   int(b - BlastAt(0)), std::sqrt((b->pos[0] - c.mid[0]) * (b->pos[0] - c.mid[0]) +
                   (b->pos[1] - c.mid[1]) * (b->pos[1] - c.mid[1]) + (b->pos[2] - c.mid[2]) * (b->pos[2] - c.mid[2])), b->kind);
    }
    ai.x680 = nullptr;
    if (has) {
      for (int i = 0; i < CreatureCount(); ++i) {
        Creature* t = CreatureAt(i);
        if (!t || t == &c || !(t->f20c & 0x80000u)) continue;
        if (t->ai.state == 5 && !t->ai.x7b6 && !t->ai.x7b8 && t->ai.x678 == &c) {
          ai.x680 = t;
          break;
        }
      }
    }
    if (!ai.x684 && !ai.x680) {
      // A player (+0x284) with the block anims (slot +0x0C data +0x74 / +0x78 / +0x7C): the part flying at it,
      // 800B99D0(max(+0x1EC, +0x1F0), 0 (DAT_801A91F0: by velocity), c, centre +0x90, flags 0x800A); else none.
      if (c.player != -1 && has) {
        const float r = c.box_r < c.box_h ? c.box_h : c.box_r;
        ai.x644 = PartPick(r, 0.0f, &c, c.mid, 0x800Au);
      } else {
        ai.x644 = nullptr;
      }
    }
    if (!ai.x7c2 && (ai.x684 || ai.x680 || ai.x644) && ai.state == -1) ai.x7c2 = 1;
  }
  if (ai.state != 0xD) return;
  if (ai.x67c && jump_pressed && slot_has(c, 0x14)) {
    back_flip(c, false);
    return;
  }
  if (!ai.x7c1) {
    if (!ai.x67c || !ai.x7bb) {
      ai.x6f4 -= dt;
      if (ai.x6f4 <= 0.0f) {
        ai.x7c1 = 1;
        ai.x6f4 = 0.2f;  // DAT_801A91F8
      }
    } else {
      const Creature* t = ai.x67c;
      if (!(t->f20c & 0x80000u) || t->ai.state != 5 || int(ai.x7bb) < t->ai.x7e2 + 1) ai.x7bb = 0;
    }
  } else if (!attack_pressed || (!ai.x684 && !ai.x680 && !ai.x644)) {
    if (!attack_held || !ai.x684) {
      ai.x6f4 -= dt;
      if (ai.x6f4 <= 0.0f) {
        if (!attack_held) ai.state = -1;
        else enter_attack(c, 0.3f);
      }
    } else {
      ai.x6f4 = 0.2f;
    }
  } else {
    block_start(c);
  }
}

// 800F3608(c, attack pressed, attack held): the attack behind. State 0x13: anim +0x7A6 hits at its first event (>= 1);
// +0x714 counts down, then -1, +0x7B0 |= 0x20000000 (no combo this frame), and on anim 0x2D with B held 0x1C (0.3).
// Entry: weapon out, +0x7CC 0, B pressed, +0x7E0 6, on the ground, state -1 / 1..4, 800ECE68(0.6, c, 0, 2) gives a
// Force object (3) (or +0x2F4: 1); its offset turned by -+0x1068 behind (z < 0) within 0.7 (Grievous 0.9) -- unless
// the stick is pushed and it is more to the side -> anim 0x2D: +0x714 = its time; state 0x13, +0x7D2 = 0, sound, rumble.
void attack_behind(Creature& c, bool attack_pressed, bool attack_held, float dt) {
  CreatureAI& ai = c.ai;
  if (ai.state == 0x13) {
    const float* t = anim_time_of(c, ai.x7a6);
    if (!t) return;
    const float e = anim_event(c, ai.x7a6, 0);
    if (!ai.x7d2 && 1.0f <= e && e <= *t) swing_hit(c, 1);  // DAT_801A92BC
    ai.x714 -= dt;
    if (0.0f < ai.x714) return;
    ai.state = -1;
    ai.x7b0 |= 0x20000000u;
    if (ai.x7a6 != 0x2D || !attack_held) return;
    enter_attack(c, 0.3f);  // DAT_801A92C4
    return;
  }
  if (!ai.saber || ai.x7cc || !attack_pressed || ai.x7e0 != 6 || !c.grounded) return;
  const int st = ai.state;
  if (st != -1 && st != 1 && st != 2 && st != 4 && st != 3) return;
  const int k = pick_attack_target(c, 0.6f, false, 2);  // DAT_801A92C8
  if (k != 1 && k != 3) return;
  const float* p = nullptr;
  if (ai.x678) p = ai.x678->pos;
  else if (ai.x640 != -1) p = ForceObjects()[std::size_t(ai.x640)].cur;
  if (!p) return;
  const float lim = c.type == 0x4A ? 0.81f : 0.49f;  // DAT_801A92CC / DAT_801A92D0
  const float d[3] = {p[0] - c.pos[0], p[1] - c.pos[1], p[2] - c.pos[2]};
  const float sy = NuSin(c.yaw_want), cy = NuCos(c.yaw_want);
  const float lx = d[0] * cy - d[2] * sy, lz = d[2] * cy + d[0] * sy;  // 8000C8BC(-+0x1068)
  int kind = 0;
  if (0.0f < ai.pad->speed && std::fabs(lz) < std::fabs(lx)) kind = 2;
  else if (lz < 0.0f && g_pick_dist2 < lim) kind = 1;
  if (kind != 1) return;
  ai.x7a6 = 0x2D;
  if (!slot_has(c, 0x2D)) return;
  ai.x714 = anim_time(c, 0x2D);
  if (!(0.0f < ai.x714)) return;
  ai.state = 0x13;
  ai.x7d2 = 0;
  SfxPlayName("SaberMove01", c.mid);  // 8006DCD4(.., +0x90)
  CreatureRumble(&c, 0.4f);  // 800ABFCC (DAT_801A92D4)
  if (trace_attacks())
    std::fprintf(stderr, "[attack] creature %p attacks behind (anim 0x2D, %.2f s)\n", static_cast<void*>(&c), ai.x714);
}

// 800F22E4(c, attack pressed, attack held, jump pressed, Force pressed): the combo (state 5), drawing and putting
// away the weapon. +0x7B7 / +0x7B5 = 0 first.
void combo(Creature& c, bool attack_pressed, bool attack_held, bool jump_pressed, bool force_pressed, float dt) {
  CreatureAI& ai = c.ai;
  ai.x7b5 = 0;
  const int st = ai.state;
  if (st == 5) {
    // (A player: +0xF24 |= 0x80000: not kept.)
    if (ai.x7b6) {
      // The window after a swing: B pressed (or queued: +0x7C8) -> the next swing, up to three (+0x7E2 0..2).
      if ((attack_pressed || ai.x7c8) && ai.x7e2 <= 1) {
        pick_attack_target(c, 1.0f, true, 0);  // DAT_801A9298
        SfxPlayName("SaberMove01", c.mid);  // 8006DCD4(.., +0x90)
        const bool fast = (ai.x7b0 & 0x2000000u) != 0;
        if (ai.x7e2 == 0) {
          ai.x7e2 = 1;
          ai.x7b6 = 0;
          if (c.type == 0x71) ai.x7c7 = 2;
          else if (!fast) {
            ai.x7c7 = 2;
            CreatureRumble(&c, 0.35f);  // 800ABFCC (DAT_801A92A0)
          } else {
            ai.x7c7 = 3;
            CreatureRumble(&c, 0.5f);  // 800ABFCC (DAT_801A929C)
            SfxPlayName("ComboSaber2", c.mid);  // 8006DCD4(.., +0x90)
          }
        } else {
          ai.x7e2 = 2;
          ai.x7b6 = 0;
          CreatureRumble(&c, 0.35f);  // 800ABFCC (DAT_801A92A0)
          if (c.type == 0x71) ai.x7c7 = 4;
          else if (ai.x7c7 == 2) ai.x7c7 = fast ? 5 : 4;
          else if (fast) {
            ai.x7c7 = 7;
            CreatureRumble(&c, 0.6f);  // 800ABFCC (DAT_801A92A4)
            SfxPlayName("ComboSaber1", c.mid);  // 8006DCD4(.., +0x90)
          } else {
            ai.x7c7 = 6;
          }
        }
        ai.x798 = std::int16_t(ai.x79a + ai.x7c7);
        ai.x7b0 |= 0x2000000u;
        ai.x7c8 = 0;
        ai.x7cd = 0;
        ai.x7d2 = 0;
        if (trace_attacks())
          std::fprintf(stderr, "[attack] creature %p swings again: combo %d (anim 0x%X)\n", static_cast<void*>(&c),
                       ai.x7e2, ai.x798);
        return;
      }
      // LAB_800F2560: the window's time (+0x6CC); then -1 (+0x7B5 = 1): type 8 on anim 0x3C spins (state 0xA, for
      // min(anim 0x1C's blend in, the swing's blend out): 80095510), else B held -> 0x1C (0.3, DAT_801A92AC).
      const bool spin = c.type == 8 && ai.x798 == 0x3C;
      ai.x6cc -= dt;
      if (ai.x6cc <= 0.0f) {
        ai.state = -1;
        ai.x7b5 = 1;
        if (spin) {
          float t = 0.0f;  // DAT_8019DFAC
          if (slot_has(c, ai.x798) && slot_has(c, 0x1C))
            t = std::min(c.slot->anims[0x1C]->f[0], c.slot->anims[ai.x798]->f[1]);
          if (0.0f < t) {
            ai.state = 0xA;
            ai.x78c = std::int16_t(c.ry);
            ai.x6d0 = 0.0f;
            ai.x6d4 = t;
            ai.x7b9 = 1;
            return;
          }
        }
        if (attack_held) enter_attack(c, 0.3f);
        return;
      }
      if (1 < ai.x7e2 || !jump_pressed || !slot_has(c, 0x14)) return;
      back_flip(c, spin);
      return;
    }
    const bool playing = c.anim.cur == ai.x798 && !c.anim.blending && c.anim.want == c.anim.cur;
    if (playing && ai.x7e2 != 2 && (c.anim.flags & 1)) {
      // A swing ended (not the last): the window opens for 0.2 s (DAT_801A92B4); +0x7D0 |= 2; the hit if not yet.
      ai.x7b6 = 1;
      ai.x6cc = 0.2f;
      if (ai.x678 && (ai.x678->ai.state == 0xD || ai.x678->ai.state == 0x1C)) SfxPlayName("SaberSaber01", c.mid);  // 8006DCD4(.., +0x90)
      ai.x7d0 |= 2;
      if (!ai.x7d2) swing_hit(c, 1);
      return;
    }
    if (playing && ai.x7e2 == 2) {
      // The last swing: hit at event 0 (+0x7D1 3 for combo 7), event 1 -> +0x7B8; ends with the anim or inside its
      // blend out (+0x10): -1 (+0x7B5); hit then if not yet; B held -> 0x1C (0.3); rumble at the hit.
      const std::uint8_t had = ai.x7d2;
      const CharAnim& r = *c.slot->anims[ai.x798];
      const float t = c.anim.time;
      const std::uint8_t v = ai.x7c7 == 7 ? 3 : 1;
      if (!ai.x7d2 && 0.0f < r.f[6] && r.f[6] <= t) swing_hit(c, v);
      if (0.0f < r.f[7] && r.f[7] <= t) ai.x7b8 = 1;
      if ((c.anim.flags & 1) || (0.0f < r.f[1] && anim_left(c, ai.x798, t) < r.f[1])) {
        ai.state = -1;
        ai.x7b5 = 1;
      }
      ai.x7d0 |= 2;
      if (!ai.x7d2 && ((ai.x7b8 && anim_event(c, ai.x798, 0) == 0.0f) || ai.x7b5)) swing_hit(c, v);
      if (ai.state == -1 && attack_held) enter_attack(c, 0.3f);
      if (ai.x7d2 && !had) CreatureRumble(&c, ai.x7c7 == 7 ? 0.7f : 0.35f);  // 800ABFCC (DAT_801A92A0 / 92B0)
      return;
    }
    // LAB_800F2D98: the swing on its way in: its hit at event 0 (+0x7D1 2 for combo 3), event 1 -> +0x7CD; less than
    // 0.1 s left (DAT_801A92B8) -> +0x7C2 = 1 and B pressed queues the next (+0x7C8), earlier B clears +0x7B0's fast bit.
    bool near_end = false;
    if (const float* t = anim_time_of(c, ai.x798)) {
      const float e0 = anim_event(c, ai.x798, 0), e1 = anim_event(c, ai.x798, 1);
      if (!ai.x7d2 && 0.0f < e0 && e0 <= *t) swing_hit(c, ai.x7c7 == 3 ? 2 : 1);
      if (!ai.x7cd && 0.0f < e1 && e1 <= *t) ai.x7cd = 1;
      if (anim_left(c, ai.x798, *t) < 0.1f) near_end = true;
    }
    if (near_end) ai.x7c2 = 1;
    if (attack_pressed && !ai.x7c8) {
      if (!near_end) ai.x7b0 &= ~0x2000000u;
      else ai.x7c8 = 1;
    }
    ai.x7d0 |= 3;
    return;
  }
  if (attack_pressed && st != 0x19 && st != 0x17 && st != 7 && st != 8 && st != 9) {
    if (!ai.saber && !ai.x7cc) {
      // Draw: on the ground, still, in state -1 / 1..4 with anim 0x13 -> state 8 (+0x6B8 = its time, +0x6BC = 0);
      // else +0x7CC = 1 (800ED214 fades it in; sound when +0x6BC <= 0).
      const bool ok_state = st == -1 || st == 1 || st == 2 || st == 4 || st == 3;
      if (!slot_has(c, 0x13) || !c.grounded || ai.pad->speed != 0.0f || !ok_state) {
        ai.x7cc = 1;
        if (ai.x6bc <= 0.0f) weapon_sound(c, true);
      } else {
        ai.state = 8;
        ai.x6b8 = anim_time(c, 0x13);
        ai.x6bc = 0.0f;
      }
      if (trace_attacks())
        std::fprintf(stderr, "[attack] creature %p draws its weapon (state %d, +0x7CC %d)\n", static_cast<void*>(&c),
                     ai.state, ai.x7cc);
    }
    const bool in_jump = ai.x7d4 && ai.state == 0 && ai.x7a0 != 0x4F && !ai.x684 && !ai.x680;
    if (!ai.saber || ai.x7cc || ai.x7e0 != 6 || (ai.x7b0 & 0x20000000u)) return;
    if (!c.grounded && !in_jump) return;
    const int s = ai.state;
    if (!in_jump && s != -1 && s != 1 && s != 2 && s != 4 && s != 3) return;
    if (ai.x684 || ai.x680 || ai.x644) {
      block_start(c);
      return;
    }
    // The combo's first swing: players (or char flag 4, +0xF24 0x400000 (not kept), DAT_804093AC 0x7B (not kept)).
    if (!(c.f20c & 0x1000000u) && !(c.chr->flags() & 4)) return;
    pick_attack_target(c, 1.0f, true, 0);
    ai.state = 5;
    ai.x6cc = 0.0f;
    ai.x7e2 = 0;
    if (c.type == 0x71 || c.type == 6) ai.x7e3 = 1;
    const bool alt = ai.x7e3 != 0;
    ai.x7e3 = alt ? 0 : 1;
    ai.x79a = alt ? 0x32 : 0x3A;
    ai.x7c7 = 1;
    ai.x798 = std::int16_t(ai.x79a + ai.x7c7);
    ai.saber = 1;
    ai.x6bc = 1.0f;
    ai.x7cc = 0;
    ai.x7b6 = 0;
    ai.x7b8 = 0;
    ai.x7b0 |= 0x2000000u;
    ai.x7c8 = 0;
    ai.x7cd = 0;
    ai.x7d2 = 0;
    c.vel[1] = 0.0f;
    SfxPlayName("SaberMove01", c.mid);  // 8006DCD4(.., +0x90)
    if (!slot_has(c, ai.x798)) ai.state = -1;
    if (trace_attacks())
      std::fprintf(stderr, "[attack] creature %p swings: anim 0x%X (state %d)\n", static_cast<void*>(&c), ai.x798, ai.state);
    return;
  }
  // Putting it away: pad flag 0x2000 (+0x58 word) or the Force button.
  if (!(ai.pad->flags & 0x2000) && !force_pressed) return;
  if (!ai.saber || ai.x7cc) return;
  if (st == 7 || st == 8 || st == 0x16 || st == 0x1F || st == 0x21) return;
  if (st == 0 && (ai.x7be == 3 || ai.x7be == 4)) return;
  if (st == 0xE || st == 0xF || st == 0xD || st == 0x1C) return;
  const bool ok = slot_has(c, 0x12) && c.grounded && ai.pad->speed == 0.0f && (st == -1 || (state_flags(st) & 4));
  bool to_state = ok;
  if (!ok) {
    if (st == 9 || st == 0x1F || st == 0x21) return;
    if (c.type == 0xF && st == 0) return;
    to_state = c.type == 0x4A && st != -1 && (state_flags(st) & 4) && slot_has(c, 0x12);
    if (!to_state) {
      if (c.type == 0x71) return;
      ai.x7cc = 2;
      if (1.0f <= ai.x6bc) weapon_sound(c, false);
    }
  }
  if (to_state) {
    ai.state = 7;
    ai.x6b8 = anim_time(c, 0x12);
    ai.x6bc = 1.0f;
    if (c.type == 0x3E) weapon_sound(c, false);
  }
  if (trace_attacks())
    std::fprintf(stderr, "[attack] creature %p puts its weapon away (state %d, +0x7CC %d)\n", static_cast<void*>(&c),
                 ai.state, ai.x7cc);
}

// 80103914 / 80103944: +0x28A / +0x28B (800A76AC stores them after each move; read live here): in water (+0x287 1)
// with the centre at or below the surface (+0x224) / the box's bottom..top straddling it.
bool water_deep(const Creature& c) { return c.flagged_type == 1 && c.mid[1] <= c.flagged; }
bool water_feet(const Creature& c) {
  return c.flagged_type == 1 && c.flagged <= c.box_max[1] && !(c.flagged < c.box_min[1]);
}

// 800CFBFC(v, angle, axis): v turned about the axis (normalized in place first, 8000CB74) by the u16 angle.
void turn_about(float v[3], std::uint32_t angle, float n[3]) {
  const float l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
  if (l > 0.0f) n[0] /= l, n[1] /= l, n[2] /= l;
  const float c = NuCos(angle), sn = NuSin(angle), t = 1.0f - c;  // (DAT_801A4F94)
  const float x = n[0], y = n[1], z = n[2], v0 = v[0], v1 = v[1], v2 = v[2];
  v[2] = (t * z * z + c) * v2 + (t * y * z + x * sn) * v1 + (t * x * z - y * sn) * v0;
  v[0] = (t * x * z + y * sn) * v2 + (t * x * y - z * sn) * v1 + (t * x * x + c) * v0;
  v[1] = (t * y * z - x * sn) * v2 + (t * y * y + c) * v1 + (t * x * y + z * sn) * v0;
}

bool trace_surface_fx() {
  static const bool t = std::getenv("LSW_TRACE_EFFECTS") != nullptr;  // (not in the original)
  return t;
}

// 801DCB2A: the flagged types' flags (8 bytes each, the halfword at +2); bit 1: a drop (safe_position keeps no safe
// spot over it, 8010A0D8 leaves no trail).
static const std::uint16_t kFlaggedTypeFlags[16] = {0, 0, 0, 1, 0, 0x40, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0};
static bool flagged_type_bit1(int t) { return t >= 0 && t < 16 && (kFlaggedTypeFlags[t] & 1); }
static const std::uint16_t* flagged_type_table() { return kFlaggedTypeFlags; }

// 801DEC0C..801DEC28: the pod trail's debris instances, 4 a player (players 0 / 1): [locator k] effect 0x36's,
// [2 + locator k] effect 0x37's; -1 none. 8010BD90 forgets them (800B4DF0 for the pod races, their block start).
int g_pod_trail_inst[8] = {-1, -1, -1, -1, -1, -1, -1, -1};

// 80109C50 (8010A0D8 in area 3): the pod's ground trail, with a floor (+0x220 not 2000000) and level effect 0x17.
// - Points: for locators 1 and 2 (DAT_804098FC) when posed last frame (+0x290) and the slot has them: the locator's
//   world matrix (AI +0x194 + 0x40 i) translation x / z at the floor + 0.1 (DAT_801AA084). A player (+0x20C
//   0x1000000) who is player 1 or 2 (801D5338) also places its two instances there (8010BD90's table): effect 0x36's
//   (started at 0 when -1, 80060120) gets the locator's rows {0, 2, -1, 3}, effect 0x37's the floor flat one: rows
//   (-cos y, 0, sin y), (-sin y, 0, -cos y), (0, 1, 0), (x, floor + 0.1, z) (y = +0x27E; the w's the locator's,
//   row 2's negated) (80064670: matrix and origin). No points: the centre (+0x90, +0x220, +0x98).
// - Each point trails from point + (+0x9C - +0x6C) (last frame's) to point at 100 (DAT_80409904) x DAT_8040AFE8 x (1 -
//   (+0x18C box bottom - floor) / 2 (DAT_80409908)) a second (800957E0); each particle one 80063E40 (count 1) at a
//   random fraction (GameRand x 1/65536).
static void pod_trail(Creature& c, float dt) {
  const LevelWorld* w = CurrentWorld();
  const EffectTable* t = w ? LevelEffects(*w) : nullptr;
  if (c.floor == 2000000.0f || EffectId(t, 0x17) == -1) return;
  static const int kLocs[2] = {1, 2};  // DAT_804098FC
  float pts[2][3];
  int n = 0;
  for (int k = 0; k < 2; ++k) {
    const int l = kLocs[k];
    if (!c.posed || !c.slot || !c.slot->locators[l]) continue;
    const float(&L)[4][4] = c.ai.loc[l];
    pts[n][0] = L[3][0], pts[n][1] = c.floor + 0.1f, pts[n][2] = L[3][2];
    ++n;
    if (!(c.f20c & 0x1000000u) || !(&c == g_players[0] || &c == g_players[1])) continue;
    const int base = (&c == g_players[0] ? 0 : 4) + k;
    const float zero[3] = {0.0f, 0.0f, 0.0f};
    float m[4][4] = {{L[0][0], L[0][1], L[0][2], L[0][3]},
                     {L[2][0], L[2][1], L[2][2], L[2][3]},
                     {-L[1][0], -L[1][1], -L[1][2], -L[1][3]},
                     {L[3][0], L[3][1], L[3][2], L[3][3]}};
    if (g_pod_trail_inst[base] == -1) DebrisInstStart(zero, g_pod_trail_inst[base], EffectId(t, 0x36));
    else DebrisInstSetMatrixAt(g_pod_trail_inst[base], m);  // 80064670
    if (g_pod_trail_inst[base + 2] == -1) {
      DebrisInstStart(zero, g_pod_trail_inst[base + 2], EffectId(t, 0x37));
    } else {
      const float cy = NuCos(c.ry), sy = NuSin(c.ry);  // 8000B144 / 8000B080 (+0x27E)
      m[0][0] = -cy, m[0][1] = 0.0f, m[0][2] = sy;
      m[1][0] = -sy, m[1][1] = 0.0f, m[1][2] = -cy;
      m[2][0] = 0.0f, m[2][1] = 1.0f, m[2][2] = 0.0f;
      m[3][1] = c.floor + 0.1f;
      DebrisInstSetMatrixAt(g_pod_trail_inst[base + 2], m);
    }
  }
  if (n == 0) {
    pts[0][0] = c.mid[0], pts[0][1] = c.floor, pts[0][2] = c.mid[2];
    n = 1;
  }
  const float d[3] = {c.prev_pos[0] - c.pos[0], c.prev_pos[1] - c.pos[1], c.prev_pos[2] - c.pos[2]};  // 8000EDF8
  const float rate = 100.0f * g_speed_sum * (1.0f - (c.box_min[1] - c.floor) / 2.0f);
  static const bool trace = std::getenv("LSW_TRACE_TRAIL") != nullptr;  // (not in the original)
  for (int i = 0; i < n; ++i) {
    const float from[3] = {pts[i][0] + d[0], pts[i][1] + d[1], pts[i][2] + d[2]};  // 8000EDD4
    for (int cnt = EffectCountPerFrame(rate, dt); 0 < cnt; --cnt) {
      const float f = float(GameRand()) * 1.5259022e-05f;
      const float p[3] = {(pts[i][0] - from[0]) * f + from[0], (pts[i][1] - from[1]) * f + from[1],
                          (pts[i][2] - from[2]) * f + from[2]};
      if (trace)
        std::fprintf(stderr, "[trail] pod creature %d point %d/%d rate %.2f at (%.2f %.2f %.2f)\n", c.index, i, n, rate,
                     p[0], p[1], p[2]);
      EffectTrail(t, 0x17, p, 1, 0, 0);  // 80063E40(effect, p, 1, 0, 0)
    }
  }
}

// 8010A0D8 (800D197C, after 8010980C; both creature loops): a ground trail, when AI +0x7D5 is 0 and the creature is
// not over a flagged type with bit 1. Area 3 (the pods): 80109C50 (pod_trail). Area 10 (the gunship levels):
// level effect 0x2B (when the table has it), with a floor (+0x220 not 2000000) and a run speed (info +0x18) above
// 0, at 75 (DAT_80409910) x +0x230 (the horizontal speed) / info +0x18 a second (x min(1, 1.0): DAT_801AA09C, a dead
// clamp) by 800957E0. Each is one 80063E40 (count 1) at a random point (GameRand x 1/65536, DAT_801AA0B8) between
// last frame's floor point (+0x9C, +0x21C, +0xA4; this frame's when +0x21C is 2000000) and this frame's (+0x6C,
// +0x220, +0x74). Other areas: nothing (effect -1).
void gunship_trail(Creature& c, float dt) {
  // (800D197C's callers' tests: the spawned in area 3 alive; the players in a vehicle area, DAT_8040AFB8, alive,
  // drawn (+0x28C), without AI +0x7B0 0x4000000.)
  if (c.ai.x7d5 != 0 || flagged_type_bit1(std::int8_t(c.flagged_type))) return;
  const LevelWorld* w = CurrentWorld();
  if (!w) return;
  if (w->area == 3) {
    pod_trail(c, dt);  // 80109C50
    return;
  }
  if (w->area != 10) return;
  const EffectTable* t = LevelEffects(*w);
  const float run = c.chr ? bef32(c.chr->info()->raw + 0x18) : 0.0f;
  if (EffectId(t, 0x2B) == -1 || c.floor == 2000000.0f || !(0.0f < run)) return;
  const float rate = 75.0f * (c.hspeed / run) * 1.0f;
  if (!(0.0f <= rate)) return;
  const float cur[3] = {c.pos[0], c.floor, c.pos[2]};
  float prev[3] = {cur[0], cur[1], cur[2]};
  if (c.prev_floor != 2000000.0f) prev[0] = c.prev_pos[0], prev[1] = c.prev_floor, prev[2] = c.prev_pos[2];
  static const bool trace = std::getenv("LSW_TRACE_TRAIL") != nullptr;  // (not in the original)
  for (int n = EffectCountPerFrame(rate, dt); 0 < n; --n) {
    const float f = float(GameRand()) * 1.5259022e-05f;
    const float p[3] = {(cur[0] - prev[0]) * f + prev[0], (cur[1] - prev[1]) * f + prev[1],
                        (cur[2] - prev[2]) * f + prev[2]};
    if (trace)
      std::fprintf(stderr, "[trail] creature %d type 0x%X rate %.2f at (%.2f %.2f %.2f)\n", c.index, c.type, rate, p[0],
                   p[1], p[2]);
    EffectTrail(t, 0x2B, p, 1, 0, 0);  // 80063E40(effect, p, 1, 0, 0)
  }
}

// 8010980C (800D197C, after 800D149C; both creature loops): the level config's effects at a creature, when the
// world has entries (+0x758) and the creature is alive (+0x28F 0).
// - Touching a wall (+0x107C 1) whose terrain type (+0x650) is 0xC or 0xD (not 0x18): force-field sparks. The
//   rate is 100 x the pad's speed (AI +0x61C +0x28) / info +0x18 (at least 0.5) a second (800957E0). Each is effect
//   DAT_8040B1A0[1] on the contact point (+0x638) facing the wall's normal (+0x644, 8010B940), flags 0xF, its
//   velocity (ny, -nz, -nx) x dt turned about the normal by a random angle (800B9ED4, 800CFBFC). "SabFField" at the
//   contact point when AI +0x830 is 0, then +0x830 = 0.5 (DAT_804098F8). +0x830 counts down by dt while touching.
// - Else in water at the feet (+0x28B) and drawn (+0x28C): ripples, at 20 x speed / info +0x18 (at least 1) a
//   second. Each is effect DAT_8040B1A0[0] flat (normal (0, 1, 0), DAT_801D597C) at the centre (+0x90) +-0.075
//   (two GameRand()s: (r / 65535 - 0.5) x 0.15, DAT_804098EC) in x / z and the water's height (+0x224) in y; scale
//   +0x1EC x 0.5 -> +0x1EC x 3 (DAT_804098F0), flags 7, no velocity. (The matrix's translation is the
//   original's uninitialized local plus the pos; the row is overwritten: the port starts from 0.)
// Without an AI record (+0xEEC 0) the rate is 0 (here: no pad record).
void surface_effects(Creature& c, float dt) {
  if (c.dead) return;
  if (!LevelEffectsPresent()) return;  // (world +0x758 == 0)
  const CharInfo* ci = c.chr ? c.chr->info() : nullptr;
  const float top = ci ? bef32(ci->raw + 0x18) : 1.0f;
  if (c.contact == 1) {
    const std::uint8_t type = CreatureContactType(c);
    if (type != 0x18 && unsigned(type - 0xC) < 2) {
      float rate = 0.0f;  // DAT_801AA05C
      if (c.ai.pad) {
        rate = 100.0f * (c.ai.pad->speed / top);  // DAT_804098F4
        if (rate < 0.5f) rate = 0.5f;             // DAT_801AA060
      }
      const int n = EffectCountPerFrame(rate, dt);
      float at[3] = {c.contact_rec[0], c.contact_rec[1], c.contact_rec[2]};
      if (0 < n) {
        float nrm[3] = {c.contact_rec[3], c.contact_rec[4], c.contact_rec[5]};
        float m[4][4];
        EffectMatrix(m, nrm, at);  // 8010B940
        const float base[3] = {nrm[1] * dt, -(nrm[2] * dt), -(nrm[0] * dt)};
        for (int i = 0; i < n; ++i) {
          const std::uint32_t a = std::uint16_t(GameRand());
          float v[3] = {base[0], base[1], base[2]};
          turn_about(v, a, nrm);  // 800CFBFC
          if (const LevelEffect* e = LevelEffectOfType(1))
            EffectAdd(e->start_radius, e->end_radius, e->life, 0.0f, m, e->start_colour, e->end_colour, 0xF, e->mtl, v);
        }
        if (trace_surface_fx()) {
          static int k = 0;
          if (k++ < 5)
            std::fprintf(stderr, "[effects] creature %p sparks x%d at %.2f %.2f %.2f (wall type 0x%X, rate %.2f)\n",
                         static_cast<void*>(&c), n, at[0], at[1], at[2], type, rate);
        }
      }
      if (c.ai.x830 <= 0.0f) {
        SfxPlayName("SabFField", at);  // 8006DCD4
        c.ai.x830 = 0.5f;
      }
    }
    if (0.0f < c.ai.x830) c.ai.x830 -= dt;
  } else if (water_feet(c) && c.drawn) {
    float rate = 0.0f;
    if (c.ai.pad) {
      rate = c.ai.pad->speed / top * 20.0f;  // DAT_801AA064
      if (rate < 1.0f) rate = 1.0f;          // DAT_801AA068
    }
    const int n = EffectCountPerFrame(rate, dt);
    if (0 < n) {
      static const float up[3] = {0.0f, 1.0f, 0.0f};  // DAT_801D597C
      static const float zero[3] = {0.0f, 0.0f, 0.0f};
      float m[4][4];
      EffectMatrix(m, up, zero);
      const float s0 = c.box_r * 0.5f;  // +0x1EC x DAT_801AA060
      for (int i = 0; i < n; ++i) {
        m[3][0] = (float(int(GameRand())) * 1.5259022e-05f + -0.5f) * 0.15f + c.mid[0];
        m[3][1] = c.flagged;  // +0x224
        const float z = (float(int(GameRand())) * 1.5259022e-05f + -0.5f) * 0.15f + c.mid[2];
        m[3][2] = z;
        const float s1 = c.box_r + c.box_r + c.box_r;  // DAT_804098F0
        if (const LevelEffect* e = LevelEffectOfType(0))
          EffectAdd(s0, s1, e->life, 0.0f, m, e->start_colour, e->end_colour, 7, e->mtl, nullptr);
      }
      if (trace_surface_fx()) {
        static int k = 0;
        if (k++ < 5)
          std::fprintf(stderr, "[effects] creature %p ripples x%d at %.2f %.2f %.2f (rate %.2f, scale %.3f)\n",
                       static_cast<void*>(&c), n, m[3][0], m[3][1], m[3][2], rate, s0);
      }
    }
  }
}

// 800E6208(c, kind): 1 "JediLunge", 2 "JediSlam", 3 "Grv_GrievAngryJump" at the centre; else out of the water (the
// short at +0x28A zero) by the char's flag 0x10 "FS_DLandM/S", or kind 0 "FS_JLandM/S" at the feet (M: the level
// entry's flag 0x20000, or the area 7 for the jump).
void landing_sound(Creature& c, int kind) {
  if (kind == 1) return SfxPlayName("JediLunge", c.mid);
  if (kind == 2) return SfxPlayName("JediSlam", c.mid);
  if (kind == 3) return SfxPlayName("Grv_GrievAngryJump", c.mid);
  if (water_deep(c) || water_feet(c)) return;
  const LevelWorld* w = CurrentWorld();
  const bool m = w && w->entry && (w->entry->flags() & 0x20000u);
  if (c.chr->flags() & 0x10u) SfxPlayName(m ? "FS_DLandM" : "FS_DLandS", c.foot);
  else if (kind == 0) SfxPlayName((w && w->area == 7) || m ? "FS_JLandM" : "FS_JLandS", c.foot);
}

// 800E36B4: a footstep at the feet (+0x1AC). In water (the short at +0x28A) "FS_WaterWade"; else by type: 0x2B
// "FS_PWalkM", 0x5D "Kas_Walker_FS", 0x2E / 0x34 "FS_CreaRun"; the char's flag 0x10 or type 0x4A (Grievous)
// "FS_DWalkM/S", others "FS_JWalkM/S". M: level 0x45 with the player's sock (+0x601) 1, level 0x46 with sock 8 past
// 4.53 along it (+0x62C), area 7, or the level entry's flag 0x20000.
void footstep_sound(Creature& c) {
  const LevelWorld* w = CurrentWorld();
  int sock = 0xFF;
  float along = 0.0f;
  if (c.player >= 0 && c.player < 2) {  // (+0x600: the player's sock record; others keep 0xFF, 800D197C)
    const std::uint32_t rec = SockTrackOf(c.player).rec;
    if (rec) sock = gc::load<std::uint8_t>(rec + 1), along = gc::load<float>(rec + 0x2C);
  }
  bool m = false;
  if (w) {
    m = (w->level == 0x45 && sock == 1) || (w->level == 0x46 && sock == 8 && 4.53f < along) ||  // DAT_801A5F18
        w->area == 7 || (w->entry && (w->entry->flags() & 0x20000u));
  }
  const char* n;
  if (water_deep(c) || water_feet(c)) n = "FS_WaterWade";
  else if (c.type == 0x2B) n = "FS_PWalkM";
  else if (c.type == 0x5D) n = "Kas_Walker_FS";
  else if (c.type == 0x2E || c.type == 0x34) n = "FS_CreaRun";
  else if ((c.chr->flags() & 0x10u) || c.type == 0x4A) n = m ? "FS_DWalkM" : "FS_DWalkS";
  else n = m ? "FS_JWalkM" : "FS_JWalkS";
  SfxPlayName(n, c.foot);
}

// 8010B35C (800A76AC, after the anim's advance): while not blending (+0x45) an anim with "footsteps" (list record
// flag 0x100) steps at its event frames (+0x24.., at least 1): frame3= / frame4= (+0x2C / +0x30), and frame1= /
// frame2= too for types 2 / 0x3F / 0x40 / 0x41. A frame is crossed when prev < f <= time, or, wrapped (prev > time), f <= time or prev < f.
void footsteps(Creature& c) {
  const AnimState& a = c.anim;
  if (a.blending || a.cur == -1 || !c.slot) return;
  if (a.cur >= kCharAnims || !c.slot->data[a.cur] || !c.slot->anims[a.cur]) return;
  const CharAnim& r = *c.slot->anims[a.cur];
  if (!(r.flags & 0x100) || a.time == a.prev) return;
  const bool four = c.type == 2 || c.type == 0x3F || c.type == 0x41 || c.type == 0x40;
  bool step = false;
  for (int k = 0; k < 4; ++k) {
    if (k < 2 && !four) continue;
    const float f = r.f[6 + k];
    if (!(1.0f <= f)) continue;  // DAT_801AA128
    if (a.prev < a.time) {
      if (a.prev < f && f <= a.time) step = true;
    } else if (f <= a.time || a.prev < f) {
      step = true;
    }
  }
  if (step) footstep_sound(c);
}

// 800E3824: the death sound: info +0xBC (sfx_die) by id, else the char flags / variant (+0xE5): 0x20000 "PodX_Crash",
// variant 8 "GC_GunshipDeath", 1 "Ami_Death", 0 "Obi_Death", flag 0x20 "C3_Death", 0x4010 "DroidDie01", else
// "FallApart01"; at the centre.
void death_sound(Creature& c) {
  const std::uint8_t* ti = c.chr->info()->raw;
  const int id = std::int16_t(be16(ti + 0xBC));
  if (id != -1) return SfxPlayId(id, c.mid);
  const std::uint32_t f = c.chr->flags();
  const char* n;
  if (f & 0x20000u) n = "PodX_Crash";
  else if (ti[0xE5] == 8) n = "GC_GunshipDeath";
  else if (ti[0xE5] == 1) n = "Ami_Death";
  else if (ti[0xE5] == 0) n = "Obi_Death";
  else if (f & 0x20u) n = "C3_Death";
  else if (f & 0x4010u) n = "DroidDie01";
  else n = "FallApart01";
  SfxPlayName(n, c.mid);
}

// 800FC5C0: a fall ended on the ground: state -1, +0x7CB 0, on the ground, +0x286 0 (not kept: 0), still, +0x778 (the
// fall anim's time) >= 0.2 (DAT_8040987C) -> 800E6208 (landing sound), +0x7A2 = Grievous unarmed 0x59, type 7 or no
// anim 0xC 8, else 0xC (none in the slot: -1 and nothing else); state 1, anim reset, +0x778 = 0, +0x6E4 = its time.
void fall_landing(Creature& c) {
  CreatureAI& ai = c.ai;
  if (ai.state != -1 || ai.x7cb || !c.grounded || ai.pad->speed != 0.0f || ai.fall_t < 0.2f) return;
  landing_sound(c, 0);  // 800E6208(c, 0)
  std::int16_t a;
  if (c.type == 0x4A && !ai.saber) a = 0x59;
  else if (c.type == 7 || !slot_has(c, 0xC)) a = 8;
  else a = 0xC;
  ai.forced = a;
  if (!slot_has(c, a)) {
    ai.forced = -1;
    return;
  }
  ai.state = 1;
  AnimStateInit(c.anim, -1);
  ai.fall_t = 0.0f;
  ai.x6e4 = anim_time(c, a);
}

// 800ED648's hit (the lunge's landing, state 0xE, at its anim's first event; type 6 at the landing): +0x7D2 = 1,
// +0x7D0 |= 5, +0x7D1 = 1 (the attack flags, read by the attack code: not ported), and "SaberSaber01" when the
// target creature (+0x678) is blocking (state 0xD / 0x1C).
void lunge_hit(Creature& c) {
  CreatureAI& ai = c.ai;
  ai.x7d2 = 1;
  ai.x7d0 |= 5;
  ai.x7d1 = 1;
  if (ai.x678 && (ai.x678->ai.state == 0xD || ai.x678->ai.state == 0x1C)) SfxPlayName("SaberSaber01", c.mid);  // 8006DCD4(.., +0x90)
  if (trace_zipups()) std::fprintf(stderr, "[jump] creature %p: the lunge hits (+0x7D0 = 0x%X)\n", static_cast<void*>(&c), ai.x7d0);
}

// 800ED648's lunge (kind 3): the nearest creature within 2 (x / z) in front (yaw +0x1068) with flag 0x80000 and the
// other team (+0x208 bit 0) -> +0x678; for a player without one, the nearest Force object within 2 (3-D, from the
// collision centre +0x90) in front, not hidden (+0x20 bit 2), its entry with bit 30 (+0x34), drawn (+0xC0), not on the
// creature's own platform -> +0x640 (index).
void lunge_target(Creature& c) {
  CreatureAI& ai = c.ai;
  const float fx = NuSin(c.yaw_want), fz = NuCos(c.yaw_want);  // 8000C8BC((0, 0, 1) of 801D5988, +0x1068)
  double best = 100000000.0;  // DAT_801A9154
  Creature* pick = nullptr;
  for (int i = 0; i < CreatureCount(); ++i) {
    Creature* t = CreatureAt(i);
    if (!t || t == &c || !(t->f20c & 0x80000u) || t->dead || (t->f208 & 1) == (c.f208 & 1)) continue;
    const float dx = t->pos[0] - c.pos[0], dz = t->pos[2] - c.pos[2];
    const double d2 = double(dz * dz + dx * dx);  // 8000CDFC
    if (0.0 < d2 && d2 < 4.0 && 0.0f < dx * fx + dz * fz && d2 < best) {  // DAT_801A9158
      pick = t;
      best = d2;
    }
  }
  if (pick) {
    ai.x678 = pick;
  } else if (c.f20c & 0x1000000u) {
    best = 4.0;
    ai.x640 = nearest_force_object(c, best, false);
  }
  if (trace_zipups())
    std::fprintf(stderr, "[jump] creature %p lunges (up %.3f): target creature %p, Force object %d\n",
                 static_cast<void*>(&c), c.vel[1], static_cast<void*>(ai.x678), ai.x640);
}

// 800ED648 from LAB_800EE9A4: the jump. mode = the caller's byte (the generic callback 0; the jedi's 800FCD28 0xB,
// type 0x71 0): 1 keeps +0x7BD (jumping again within +0x6EC of a landing makes a second jump: up at info +0x40,
// anim 0xB), 2 the flip (on a skid, +0x6C8 > 0, or a jump again on landing turned round: flip_again), 4 kind 5,
// 0x10 the variant +0x7D4 (jump not pressed). Else kind 0, +0x7BD = 1, up at info +0x34, anim 7 from its start.
// The flip: Grievous state 0x25 (800ED4A0 below), others kind 1, anim 0xE, up at info +0x40.
void jump_start(Creature& c, unsigned mode, bool flip_again, bool jump_pressed) {
  CreatureAI& ai = c.ai;
  if (ai.state == 8) {
    ai.x7cc = 1;  // (weapon away: sounds when +0x6BC <= 0, not ported)
  } else if (ai.state == 7) {
    ai.x7cc = 2;  // (weapon out: sounds when +0x6BC >= 1, not ported)
  }
  ai.x7d4 = 0;
  if (ai.x6ec <= 0.0f) ai.x7bd = 0;
  const bool grievous = c.type == 0x4A && ai.saber == 0;
  if (!(mode & 2) || (ai.skid <= 0.0f && !flip_again)) {
    ai.x7be = (mode & 4) ? 5 : 0;
    if (!jump_pressed && (mode & 0x10)) ai.x7d4 = std::uint8_t(int(GameRand()) / 0x5556 + 1);
    if (!(mode & 1)) ai.x7bd = 0;
    ai.x7bd += 1;
    if (ai.x7bd < 2) {
      c.vel[1] = info_f(c, 0x34);
      if (ai.x7be != 5) AnimStateInit(c.anim, 7);  // 80095558(c + 8, 7)
    } else {
      c.vel[1] = info_f(c, 0x40);
      AnimStateInit(c.anim, 0xB);
      ai.x7ce = 0;
    }
  } else if (c.type == 0x4A) {
    // Grievous' flip: the spin (state 0x25), driven by 800ED4A0.
    ai.state = 0x25;
    AnimStateInit(c.anim, -1);
    ai.x7a6 = ai.saber ? 0xE : 0x57;
    ai.x714 = anim_time(c, ai.x7a6);
    if (ai.x714 <= 0.0f) ai.x714 = 1.0f;  // DAT_801A9164
    ai.x7a0 = -1;
    ai.skid = 0.0f;
    ai.x7c3 = 1;
    ai.x728 = 0.0f;
    ai.x7d8 = 0;
    jump_sound(c, 2);  // 800E356C
    if (trace_zipups())
      std::fprintf(stderr, "[jump] creature %p spins (state 0x25, anim 0x%X, %.2f s)\n", static_cast<void*>(&c), ai.x7a6,
                   ai.x714);
    return;
  } else {
    AnimStateInit(c.anim, 0xE);
    c.vel[1] = info_f(c, 0x40);
    ai.x7be = 1;
  }
  ai.x768 = 0.0f;
  ai.state = 0;
  ai.x7a0 = -1;
  if (ai.x7d4 == 0) {
    if (ai.x7be == 0) {
      if (ai.x7bd < 2) {
        if (grievous && slot_has(c, 0x55)) ai.x7a0 = 0x55;
      } else if (grievous && slot_has(c, 0x56)) {
        ai.x7a0 = 0x56;
      }
    } else if (ai.x7be == 1) {
      ai.x7a0 = (grievous && slot_has(c, 0x57)) ? 0x57 : 0xE;
    }
  }
  c.grounded = 0;     // +0x285
  c.sweep_r0 = 0;     // +0x1064 (halfword)
  c.sweep_ground = 0;
  ai.skid = 0.0f;     // +0x6C8
  ai.x7c3 = 1;
  ai.x76c = c.box_min[1];  // +0x76C = +0x18C
  if (mode & 4) {  // kind 5: the hover's time, info +0x64 (x 1.5, DAT_801A9168, not a player); +0x7CB 1
    ai.x6fc = info_f(c, 0x64) * ((c.f20c & 0x1000000u) ? 1.0f : 1.5f);
    ai.x7cb = 1;
  }
  ai.x728 = 0.0f;
  ai.x7d8 = 0;
  jump_sound(c, 1 < ai.x7bd ? 1 : 0);  // 800E356C
  if (c.chr->flags() & 0x2000000u)  // 800958F8(world +0x1B8, 0x28 (JAR_JUMP), +0x1AC)
    if (const LevelWorld* w = CurrentWorld()) EffectAt(LevelEffects(*w), 0x28, c.foot);
  // (In water (+0x287 == 1 and the box below +0x224): a splash, "FS_WaterOut", rumble: no water here.)
  if (trace_zipups())
    std::fprintf(stderr, "[jump] creature %p jumps at (%.3f %.3f %.3f): kind %d, jump %d, up %.3f, anim %d\n",
                 static_cast<void*>(&c), c.pos[0], c.pos[1], c.pos[2], ai.x7be, ai.x7bd, c.vel[1],
                 ai.x7a0 != -1 ? ai.x7a0 : -1);
}

// 800ED648 (the jump): (c, jump pressed, jump held = pad 0x20, mode, attack pressed / held = 0x40, param_7).
// param_7 (the jedi's 800AC658 / info +0xE4 value: the slam's +0x7E1 and its debris). +0x6EC / +0x700 count
// down. Landing states 1..4: jump pressed jumps again, else (stick idle) +0x6E4 runs out, or (stick moved) back to
// -1. The plain state, 7, 8: jump pressed on the ground or within +0x6E8 (0.2 s after leaving it) jumps. State 0
// (in the air): +0x768 += dt; landed = on the ground and 0.1 s up (DAT_801A913C; kinds 3 / 4 also after 3 s,
// DAT_801A9140). In the air: mode 8, jump pressed, kind 0, the first jump, rising faster than -1.25 (DAT_801A915C):
// the air jump, up at sqrt(-2 x gravity (info +0x20) x (info +0x48 - the height risen since the jump)). Landings by
// kind: 2 state 4, 1 state 3, 0 after a second jump state 2, 0 / 6 state 1 (each with its anim and the stick idle),
// else -1; jump held (released since the jump) jumps again (800D1174, 80108DB4), as a flip when kind 1 / 2 landed
// with the stick turned (from / toward +0x792). The end: +0x7A2 back to -1 unless flag 4 / 0xE / 0xF.
}  // namespace
static void safe_position(Creature& c, float dt);
namespace {
// 800ED36C(c, a, b): the slam's two ground points. a = (x, z) of slot locator info +0xD2 (posed this frame (+0x290),
// a slot (+0x60) with that locator: AI +0x1C4 + idx x 0x40, row 3), type 0x4A the centre (+0x90 / +0x98), else the
// position (+0x6C / +0x74); a's y = the floor (+0x220) in every case. b (when asked) = locator info +0xD3's whole
// point the same way, else a copy of a.
bool slam_locator(const Creature& c, int off, int& idx) {
  idx = std::int8_t(c.chr->info()->raw[off]);
  return idx != -1 && c.posed && c.slot && c.slot->locators[idx];
}
void slam_points(const Creature& c, float a[3], float* b) {
  int i;
  if (c.type == 0x4A) {
    a[0] = c.mid[0];
    a[2] = c.mid[2];
  } else if (slam_locator(c, 0xD2, i)) {
    a[0] = c.ai.loc[i][3][0];
    a[2] = c.ai.loc[i][3][2];
  } else {
    a[0] = c.pos[0];
    a[2] = c.pos[2];
  }
  a[1] = c.floor;
  if (!b) return;
  if (slam_locator(c, 0xD3, i))
    for (int k = 0; k < 3; ++k) b[k] = c.ai.loc[i][3][k];
  else
    std::memcpy(b, a, 3 * sizeof(float));
}
// 800ED648's state 0xF while its time (+0x6E4) runs: n = 800957E0(25.0, dt) (DAT_801A9124), the points (800ED36C),
// then 800959D4(world +0x1B8, param_7, a, 800957E0(20.0, dt) (DAT_801A9128), 0, 0) and n single ones at random points
// of a..b: f = GameRand() x 1/65535 (DAT_801A9138), a + (b - a) x f (fmadds).
void slam_debris(const Creature& c, int p7, float dt) {
  const int n = EffectCountPerFrame(25.0f, dt);
  float a[3], b[3];
  slam_points(c, a, b);
  const LevelWorld* w = CurrentWorld();
  const EffectTable* t = w ? LevelEffects(*w) : nullptr;
  const int m = EffectCountPerFrame(20.0f, dt);
  if (std::getenv("LSW_TRACE_SLAM_DEBRIS"))  // (not in the original)
    std::fprintf(stderr, "[slam debris] type %d effect %d: %d + %d at (%.2f %.2f %.2f)..(%.2f %.2f %.2f)\n", c.type, p7, m,
                 n, a[0], a[1], a[2], b[0], b[1], b[2]);
  EffectTrail(t, p7, a, m, 0, 0);
  for (int k = n; 0 < k; --k) {
    const float f = float(double(int(GameRand()))) * (1.0f / 65535.0f);
    float q[3];
    for (int j = 0; j < 3; ++j) q[j] = std::fmaf(b[j] - a[j], f, a[j]);
    EffectTrail(t, p7, q, 1, 0, 0);
  }
}
void jump_states(Creature& c, bool jump_pressed, bool jump_held, unsigned mode, bool attack_pressed,
                 bool attack_held, int p7, float dt) {
  CreatureAI& ai = c.ai;
  const float speed = ai.pad ? ai.pad->speed : 0.0f;  // (+0x61C +0x28)
  if (0.0f < ai.x6ec) ai.x6ec -= dt;
  if (0.0f < ai.x700) ai.x700 -= dt;
  const int st = ai.state;
  const bool grievous = c.type == 0x4A && ai.saber == 0;
  bool jump = false, flip_again = false;
  if ((1 <= st && st <= 4) || st == 0xE || st == 0xF) {
    // The lunge's landing (0xE) hits at anim 0x24's first event. 0xE / 0xF run their anim time (+0x6E4) out
    // whatever the stick; then attack held -> the attack state 0x1C (+0x796 = one of anims 0x1D..0x1F the slot
    // has, not the last one; +0x6F4 = 0.3, DAT_801A9120), else -1. 0xF (not types 0xF / 0x4A / 0x71) throws
    // debris while it runs: slam_debris.
    if (st == 0xE && !ai.x7d2) {
      const float e = anim_event(c, 0x24, 0);
      const float* t = anim_time_of(c, 0x24);
      if (0.0f < e && t && e <= *t) lunge_hit(c);
    }
    if (st == 0xE || st == 0xF) {
      ai.x6e4 -= dt;
      if (0.0f < ai.x6e4) {
        if (st == 0xF && c.type != 0xF && c.type != 0x4A && c.type != 0x71)
          slam_debris(c, p7, dt);
      } else {
        if (st == 0xE && !ai.x7d2) lunge_hit(c);
        if (attack_held) {
          ai.state = 0x1C;
          int list[3], n = 0;
          for (int a = 0x1D; a <= 0x1F; ++a)
            if (slot_has(c, a)) list[n++] = a;
          int v = n ? list[0] : 0x1D;  // (none: the original reads an unset slot; STAND-IN 0x1D)
          if (1 < n) {
            do v = list[int(GameRand()) / (0xFFFF / n + 1)];
            while (v == ai.x796);
          }
          ai.x796 = std::int16_t(v);
          ai.x6f4 = 0.3f;
          SfxPlayName("SaberMove01", c.mid);  // 8006DCD4(.., +0x90)
        } else {
          ai.state = -1;
        }
        if (trace_zipups())
          std::fprintf(stderr, "[jump] creature %p leaves state 0x%X: state %d (anim %d)\n", static_cast<void*>(&c), st,
                       ai.state, ai.x796);
      }
    } else if (jump_pressed) {
      jump = true;
    } else if (speed <= 0.0f) {  // (DAT_801A911C)
      ai.x6e4 -= dt;
      if (ai.x6e4 <= 0.0f) ai.state = -1;
    } else {
      ai.state = -1;
    }
  } else if (st != 0) {
    const bool m10 = (mode & 0x10) != 0;
    const bool no_press = (!jump_pressed || (m10 && (st == 7 || !ai.saber || ai.x7cc == 2))) &&
                          (!m10 || !ai.saber || ai.x7cc != 0 || st == 7 || speed <= 0.0f);
    const bool skip = no_press || (c.grounded == 0 && ai.x6e8 <= 0.0f) || (st != -1 && st != 7 && st != 8) ||
                      ((mode & 4) && 0.0f < ai.x700);
    jump = !skip;
  } else {
    if (ai.x7c3 && !jump_held) ai.x7c3 = 0;
    if (ai.x7be == 5 && ai.x7cb == 2 && 0.0f < ai.x6fc) {  // kind 5 hovering: +0x6FC runs out -> 3
      ai.x6fc -= dt;
      if (ai.x6fc <= 0.0f) ai.x7cb = 3;
    }
    ai.x768 += dt;  // (time in the air)
    int landed;
    if (ai.x7be == 5) {
      landed = (c.grounded & 1) ? 1 : 0;
    } else {
      landed = (c.grounded != 0 && 0.1f <= ai.x768) ? 1 : 0;  // DAT_801A913C
    }
    if (landed == 0 && (ai.x7be == 3 || ai.x7be == 4) && 3.0f <= ai.x768) landed = 2;  // DAT_801A9140
    if (landed == 0) {
      if (!attack_pressed || !ai.saber || ai.x7cc != 0 || ai.x7d4 != 0 || 2 < ai.x7be) {
        if ((mode & 8) && jump_pressed && ai.x7be == 0 && ai.x7bd < 2 && -1.25f < c.vel[1]) {
          // The air jump (DAT_801A915C, DAT_801A9160 = -2).
          const float h = info_f(c, 0x48) - (c.box_min[1] - ai.x76c);
          c.vel[1] = float(gc::fn_8000ECA4(info_f(c, 0x20) * -2.0f * h));
          ai.x7bd += 1;
          ai.x7be = 0;
          ai.x768 = 0.0f;
          ai.x7c3 = 1;
          ai.x7ce = 1;
          ai.x7d4 = 0;
          ai.x7a0 = -1;
          if (grievous && slot_has(c, 0x56)) ai.x7a0 = 0x56;
          jump_sound(c, 1);  // 800E356C
          if (trace_zipups())
            std::fprintf(stderr, "[jump] creature %p jumps again in the air at y %.3f (risen %.3f): up %.3f\n",
                         static_cast<void*>(&c), c.pos[1], c.box_min[1] - ai.x76c, c.vel[1]);
        }
      } else if (ai.x7bd < 2 && c.type != 0x71 && ai.x7be != 1 && ai.x7be != 2) {
        // With the weapon out (+0x7B4), +0x7CC 0, +0x7D4 0, attack pressed, the first jump of kind 0, not
        // falling yet (+0x7D8): the lunge (kind 3, anim 0x23), up at info +0x58, at the target (lunge_target).
        if (!ai.x7d8 && slot_has(c, 0x23)) {
          ai.x678 = nullptr;
          ai.x640 = -1;
          ai.x7be = 3;
          ai.x768 = 0.0f;
          ai.x7a0 = -1;
          // (a player: +0xF24 |= 0x80000: not kept)
          ai.x7bd = 0;
          c.vel[1] = info_f(c, 0x58);
          SfxPlayName("SaberMove01", c.mid);  // 8006DCD4(.., +0x90)
          jump_sound(c, 3);  // 800E356C
          CreatureRumble(&c, 0.5f);  // 800ABFCC (DAT_801A9148)
          lunge_target(c);
        }
      } else if (!ai.x7d8 && slot_has(c, 0x25)) {
        // Else (a second jump, type 0x71, or a flip) the slam (kind 4, anim 0x25), up at info +0x5C. A flip's anim
        // is reset; a back flip (kind 2 with +0x7BF 0) turns round first.
        if (ai.x7be == 1 || ai.x7be == 2) {
          AnimStateInit(c.anim, -1);
          if (ai.x7be == 2 && ai.x7bf == 0) {  // (the halfword +0x7BE == 0x200)
            c.ry = std::uint16_t(c.ry - 0x8000);
            c.yaw = std::uint16_t(c.yaw - 0x8000);
            c.yaw_want = std::uint16_t(c.yaw_want - 0x8000);
          }
        }
        ai.x7be = 4;
        ai.x768 = 0.0f;
        ai.x7a0 = -1;
        ai.x7bd = 0;
        c.vel[1] = info_f(c, 0x5C);
        SfxPlayName("SaberMove01", c.mid);  // 8006DCD4(.., +0x90)
        jump_sound(c, 4);  // 800E356C
        CreatureRumble(&c, 0.5f);  // 800ABFCC (DAT_801A9148)
        if (trace_zipups())
          std::fprintf(stderr, "[jump] creature %p slams (up %.3f)\n", static_cast<void*>(&c), c.vel[1]);
      }
    } else {
      // Landed. Jump held (+0x7C3 clear: released since the jump began), kinds other than 3 / 4 / 5, jumps again;
      // kind 1 landing with the stick turned from +0x792 by more than 0x6AAA, or kind 2 within 0x1555, as a flip.
      const int k = ai.x7be;
      bool again = false;
      if (jump_held && !ai.x7c3 && k != 3 && k != 4 && k != 5) {
        const int turned = std::abs(angle_diff(c.yaw_want, ai.want_yaw));  // 800CFF58(+0x1068, +0x792)
        if ((k == 1 && 0.0f < speed && ai.x7c4 && 0x6AAA < turned) ||
            (k == 2 && 0.0f < speed && ai.x7c4 && turned < 0x1555))
          flip_again = true;
        again = true;
      }
      const char* what = "";
      int snd = 0;  // (uVar9: 800E6208's kind)
      if (k == 3 && slot_has(c, 0x24)) {
        // The lunge's landing: state 0xE for anim 0x24's time (type 6 hits at once).
        CreatureRumble(&c, 0.6f);  // 800ABFCC (DAT_801A9144)
        ai.state = 0xE;
        ai.x6e4 = anim_time(c, 0x24);
        ai.x6ec = 0.0f;
        ai.x7d2 = 0;
        if (!again) AnimStateInit(c.anim, -1);
        if (c.type == 6) lunge_hit(c);
        what = "lunge", snd = 1;
      } else if (k == 4 && slot_has(c, 0x26)) {
        // The slam's landing: state 0xF for anim 0x26's time; +0x7E1 = 3 with DAT_801D59B6 (0 in the data, never
        // written), Grievous 1 / 2 at random, else param_7 (-1: 1).
        GameCameraShake(0.5f, 0, nullptr);  // 800AFFD8 (DAT_801A9148, 800ED648)
        CreatureRumble(&c, 0.75f);  // 800ABFCC (DAT_801A914C)
        if (ExtraOn(2)) ai.x7e1 = 3;
        else if (c.type == 0x4A) ai.x7e1 = GameRand() < 0x8000 ? 1 : 2;
        else ai.x7e1 = std::uint8_t(p7 == -1 ? 1 : p7);
        ai.state = 0xF;
        ai.x6e4 = anim_time(c, 0x26);
        ai.x6ec = 0.0f;
        if (!again) AnimStateInit(c.anim, -1);
        what = "slam", snd = 2;
      } else if (k == 2 && slot_has(c, 0x15)) {
        // The back flip (kind 2, from 800F08B0 / 800F22E4: not ported): +0x7BF 0 turns round.
        if (ai.x7bf == 0) {
          c.ry = std::uint16_t(c.ry - 0x8000);
          c.yaw = std::uint16_t(c.yaw - 0x8000);
          c.yaw_want = std::uint16_t(c.yaw_want - 0x8000);
          if (!again) AnimStateInit(c.anim, -1);
        }
        ai.x6ec = 0.0f;
        if (speed == 0.0f) {
          ai.state = 4;
          ai.x6e4 = anim_time(c, (ai.x7bf == 0 || !slot_has(c, 0xF)) ? 0x15 : 0xF);
        } else {
          ai.state = -1;
        }
        what = "flip (kind 2)";
      } else if (k == 1 && slot_has(c, 0xF)) {
        ai.x6ec = 0.0f;
        if (speed == 0.0f) {
          ai.state = 3;
          ai.x6e4 = anim_time(c, 0xF);
          if (!again) AnimStateInit(c.anim, -1);
        } else {
          ai.state = -1;
        }
        what = "flip (kind 1)";
      } else {
        const bool second = k == 0 && ai.x7bd >= 2 &&
                            (slot_has(c, 0xC) || (ai.x7ce && slot_has(c, 0x17)));
        if (second) {
          ai.x6ec = 0.0f;
          if (speed == 0.0f) {
            ai.state = 2;
            ai.forced = -1;
            if (!ai.x7ce || !slot_has(c, 0x17)) {
              ai.x6e4 = anim_time(c, 0xC);
            } else {
              ai.x6e4 = anim_time(c, 0x17);
              ai.forced = 0x17;
            }
            if (!again) AnimStateInit(c.anim, -1);
            if (ai.forced == -1) ai.forced = (grievous && slot_has(c, 0x59)) ? 0x59 : 0xC;
          } else {
            ai.state = -1;
          }
          what = "second jump";
        } else if ((k == 0 || k == 6) && slot_has(c, 8) && speed == 0.0f) {
          ai.state = 1;
          ai.x6e4 = anim_time(c, 8);
          ai.x6ec = 0.2f;  // DAT_801A9150
          if (!again) AnimStateInit(c.anim, -1);  // 80095558(c + 8, -1)
          ai.forced = (grievous && slot_has(c, 0x58)) ? 0x58 : 8;
        } else {
          ai.state = -1;
          ai.x6ec = 0.2f;
          if (k == 5) ai.x700 = 0.0f;  // DAT_804097AC
        }
      }
      landing_sound(c, snd);  // 800E6208(c, uVar9)
      if (trace_zipups())
        std::fprintf(stderr, "[jump] creature %p lands at (%.3f %.3f %.3f) after %.2f s: kind %d %s, state %d%s%s\n",
                     static_cast<void*>(&c), c.pos[0], c.pos[1], c.pos[2], ai.x768, k, what, ai.state,
                     again ? ", again" : "", flip_again ? " (flip)" : "");
      if (again) {
        safe_position(c, dt);  // 800D1174
        if (c.f20c & 0x1000000u) obstacles_landed_on(c);  // 80108DB4
        jump = true;
      }
    }
  }
  if (jump) jump_start(c, mode, flip_again, jump_pressed);
  if (ai.forced != -1 && !(state_flags(ai.state) & 4) && ai.state != 0xE && ai.state != 0xF) ai.forced = -1;
}

// 800ED4A0 (the jedi callback, Grievous only, before 800ED648): the spin (state 0x25). +0x7C3 cleared once jump is
// released; while the anim +0x7A6 plays (or the slot lacks it) +0x714 counts down; at 0: jump held (released
// since) spins again, else state -1 and the speed across stops.
void grievous_spin(Creature& c, bool jump_held, float dt) {
  CreatureAI& ai = c.ai;
  if (ai.state != 0x25) return;
  if (ai.x7c3 && !jump_held) ai.x7c3 = 0;
  if (slot_has(c, ai.x7a6) && c.anim.cur != ai.x7a6) return;  // 800956C0(c + 8)
  ai.x714 -= dt;
  if (0.0f < ai.x714) return;  // DAT_801A9108
  ai.state = -1;
  if (jump_held && !ai.x7c3) {
    ai.state = 0x25;
    AnimStateInit(c.anim, -1);
    ai.x7a6 = ai.saber ? 0xE : 0x57;
    ai.x714 = anim_time(c, ai.x7a6);
    if (ai.x714 <= 0.0f) ai.x714 = 1.0f;  // DAT_801A910C
    ai.x7a0 = -1;
    ai.skid = 0.0f;
    ai.x7c3 = 1;
    ai.x728 = 0.0f;
    ai.x7d8 = 0;
    jump_sound(c, 2);  // 800E356C
    return;
  }
  c.vel[2] = 0.0f;
  c.vel[0] = 0.0f;
}

// 800EB958 (the generic control callback after the jump, for characters with char flag 0x1000000 "zipup"):
// in a zip-up (0x14) the creature climbs until within 0.1 of point 1 (squared 0.01, DAT_801A9018), then jumps
// off toward point 2 (state 0, kind 6: up at info +0x34, across at its x / z distance / info +0x38). Else (plain
// state, a state with flag 4, 7, 8) the nearest enabled zip-up whose point 0 is within radius + 0.25 is kept
// (+0x62C); the button (pad bit 0x80) takes it, facing point 1 and pitched along the line.
void zipup_use(Creature& c, bool pressed, float dt) {
  CreatureAI& ai = c.ai;
  const std::vector<Zipup>& zs = Zipups();
  float p0[3], p1[3], p2[3];
  if (ai.state == 0x14) {
    if (ai.zipup < 0 || std::size_t(ai.zipup) >= zs.size()) return;  // (the original reads the record kept)
    const NuSpline& sp = *zs[std::size_t(ai.zipup)].spline;
    sp.point(1, p1);
    if (0.01f <= dist2(c.pos, p1)) {
      ai.x714 += dt;
      return;
    }
    ai.state = 0;
    ai.x7a0 = -1;
    c.grounded = 0;     // +0x285
    c.sweep_r0 = 0;     // +0x1064 (a halfword: +0x1065 too)
    c.sweep_ground = 0;
    ai.x7be = 6;
    ai.x768 = 0.0f;     // DAT_801A901C
    c.vel[1] = info_f(c, 0x34);
    ai.skid = 0.0f;     // +0x6C8
    ai.x7c3 = 1;
    ai.x728 = 0.0f;
    ai.x7d8 = 0;
    ai.x7bd = 1;
    jump_sound(c, 0);  // 800E356C (800EB958)
    sp.point(2, p2);
    const float dx = c.pos[0] - p2[0], dz = c.pos[2] - p2[2];  // 8000CD68 (x / z)
    ai.x6f0 = std::sqrt(dx * dx + dz * dz) / info_f(c, 0x38);
    if (trace_zipups())
      std::fprintf(stderr, "[zipup] creature %p tops zip-up %d at (%.3f %.3f %.3f) after %.2f s: off at %.3f, up %.3f\n",
                   static_cast<void*>(&c), ai.zipup, c.pos[0], c.pos[1], c.pos[2], ai.x714, ai.x6f0, c.vel[1]);
    return;
  }
  if (!(ai.state == -1 || (state_flags(ai.state) & 4) || ai.state == 7 || ai.state == 8)) return;
  const float reach = c.radius + 0.25f;  // DAT_801A9020
  float best = 1000000.0f;               // DAT_801A9024
  int pick = -1;
  for (std::size_t i = 0; i < zs.size(); ++i) {
    if (!zs[i].on || !zs[i].spline) continue;
    zs[i].spline->point(0, p0);
    const float d = dist2(c.pos, p0);
    if (d < reach * reach && (pick < 0 || d < best)) {
      pick = static_cast<int>(i);
      best = d;
    }
  }
  ai.zipup = pick;
  if (pick < 0) return;
  const NuSpline& sp = *zs[std::size_t(pick)].spline;
  sp.point(0, p0);
  sp.point(1, p1);
  if (!pressed) {
    // 80103680(2, 1, 2, c, the spline's point 1 (points + stride), 3) (DAT_801A902C / 9028).
    CreatureLookAt(c, sp.points + sp.stride, p1, 2.0f, 1.0f, 2.0f, 3);
    return;
  }
  if (c.f20c & 0x1000000u) {  // the zip-up hint seen (800D99C8), ended if up (800D99AC / 800D9A60)
    HintMarkSeen(0x274);
    if (HintCurrent() == 0x274) HintHide();
  }
  ai.state = 0x14;
  c.yaw_want = std::uint16_t(NuAtan2D(p1[0] - p0[0], p1[2] - p0[2]));
  c.vel[1] = 0.0f;
  if (c.type != 7) {
    ai.saber = 1;  // +0x7B4
    ai.x7cc = ai.x6bc < 1.0f;
  }
  ai.x714 = 0.0f;
  SfxPlayName("ZipUp", c.mid);  // 8006DCD4(.., +0x90)
  jump_sound(c, 0);  // 800E356C (800EB958)
  ai.x7cb = 0;
  const float hx = p1[0] - p0[0], hz = p1[2] - p0[2];
  const int a = int(NuAtan2D(p1[1] - p0[1], std::sqrt(hx * hx + hz * hz)));
  const unsigned m = unsigned(a >> 31) & 0xFFFF;
  std::int16_t s = std::int16_t(0x4000 - int(((m ^ (unsigned(a) & 0xFFFF)) - m) & 0xFFFF));
  if (a < 0) s = std::int16_t(-s);
  ai.x794 = s;
  if (trace_zipups())
    std::fprintf(stderr, "[zipup] creature %p takes zip-up %d at (%.3f %.3f %.3f): to (%.3f %.3f %.3f) yaw 0x%04X pitch 0x%04X\n",
                 static_cast<void*>(&c), pick, c.pos[0], c.pos[1], c.pos[2], p1[0], p1[1], p1[2], c.yaw_want,
                 std::uint16_t(s));
}

// 800FB024 (the generic anim callback in state 0): the jump's anim (+0x7A0 when set; else by kind: 3 0x23,
// 4 0x25, 2 0xE / 0x14, 1 0xE, else +0x7BD < 2: 7 (+0x7D4 1 / 2 / 3: 4 / 0x1A / 0x21), else 0xB or 0x10),
// the fall anim (6, Grievous unarmed 0x54) once +0x7D8 is set: after the jump anim has ended for 0.1 s
// (DAT_80409854) unless +0x760 (the floor below, 800D51E4) is within 0.35.
void jump_anim(Creature& c, float dt) {
  CreatureAI& ai = c.ai;
  std::int16_t& want = c.anim.want;
  if (ai.x7d8) {
    if (c.type == 0x4A && ai.saber == 0 && slot_has(c, 0x54)) {
      want = 0x54;
      return;
    }
    if (slot_has(c, 6)) {
      want = 6;
      return;
    }
  }
  if (ai.x7a0 == -1) {
    if (ai.x7be == 3) want = 0x23;
    else if (ai.x7be == 4) want = 0x25;
    else if (ai.x7be == 2) want = ai.x7bf == 0 ? 0x14 : 0xE;
    else if (ai.x7be == 1) want = 0xE;
    else if (ai.x7bd < 2) want = ai.x7d4 == 1 ? 4 : ai.x7d4 == 2 ? 0x1A : ai.x7d4 == 3 ? 0x21 : 7;
    else want = (ai.x7ce && slot_has(c, 0x10)) ? 0x10 : 0xB;
  } else {
    want = ai.x7a0;
  }
  if (ai.x7d8 || ai.x7a0 == 0x4F || (1 < ai.x7be && ai.x7be != 6)) return;
  float t = 0.0f;  // DAT_801A95AC
  if (!c.anim.blending && c.anim.cur == want && (c.anim.flags & 1)) t = ai.x728 + dt;
  ai.x728 = t;
  if (0.1f <= ai.x728) {
    if (ai.x760 != 2000000.0f && ai.x760 <= 0.35f) return;  // DAT_801A95B0 / B4
    ai.x7d8 = 1;
  }
}

// --- The weapon's hits (part 34): 800F13BC and the damage chain ---

bool live(const Creature& c) { return (c.f20c & 0x80080000u) == 0x80080000u; }

bool is_player(const Creature* c) { return c && (c->f20c & 0x1000000u); }

// 801261FC(c, p2): a state's special part undone, then 80103590 (only for the states below; any other state: just
// +0x650 cleared). State 9 (the Force use): the camera back for a player (800B00B8 over 1 s), the record in use
// (+0x620) loses +0x20 bit 2 (type 8: every record of its group, +0x6C; part 445). 0x1F (the grip): the creature it holds (+0x678)
// leaves state 0x20. 0x21 (a part held by the Force, +0x64C): this player's bit off the part's +0x1EA (none left:
// 0xFF), its gravity -2.5 (DAT_80409710). 0x22 (ForceFreeze): the victim (+0x650) back to -1, +0x73C = 0, then
// (with 0x27, the lightning) +0x654 cleared and 80103590 again. 0x28: the state -1, +0x6E8 = 0 (no 80103590).
// Every path ends with +0x650 = 0.
void special_cancel(Creature& c, int p2) {
  CreatureAI& ai = c.ai;
  (void)p2;
  switch (ai.state) {
    case 9: {
      if (c.f20c & 0x1000000u) GameCameraBlend(1.0f, 0.0f);  // 800B00B8(DAT_801ACD64, DAT_801ACD68)
      std::vector<ForceObj>& objs = ForceObjects();
      if (0 <= ai.force_target && ai.force_target < int(objs.size())) {
        ForceObj& r = objs[std::size_t(ai.force_target)];
        if (ForceTable()[std::size_t(r.entry)].type == 8) {  // every record of its group (+0x6C) loses bit 2
          static const bool trace = std::getenv("LSW_TRACE_SPECIAL_CANCEL") != nullptr;  // (not in the original)
          if (trace) {
            const std::vector<int>* g = ForceGroupMembers(ai.force_target);
            int on = 0;
            if (g) for (int k : *g) if (0 <= k && std::size_t(k) < objs.size() && (objs[std::size_t(k)].flags & 2)) ++on;
            std::fprintf(stderr, "[special cancel] creature %d: group of record %d, %d members, %d with bit 2\n", c.index,
                         ai.force_target, g ? int(g->size()) : 0, on);
          }
          if (const std::vector<int>* g = ForceGroupMembers(ai.force_target))
            for (int k : *g)
              if (0 <= k && std::size_t(k) < objs.size() && (objs[std::size_t(k)].flags & 2)) objs[std::size_t(k)].flags ^= 2;
        } else if (r.flags & 2) {
          r.flags ^= 2;
        }
      }
      CreatureSpecialEnd(c);  // 80103590
      break;
    }
    case 0x1F:
      if (ai.x678) {
        if (ai.x678->ai.state == 0x20) {
          ai.x678->ai.state = -1;
          ai.x678->ai.x678 = nullptr;
        }
        ai.x678 = nullptr;
      }
      CreatureSpecialEnd(c);
      break;
    case 0x21:
      if (Part* p = ai.x64c) {
        p->x1ea = std::uint8_t(p->x1ea & ~(1u << (c.player & 0x1F)));
        if (p->x1ea == 0) p->x1ea = 0xFF;
        p->gravity = -2.5f;  // DAT_80409710
        ai.x64c = nullptr;
      }
      ai.state = -1;
      CreatureSpecialEnd(c);
      break;
    case 0x22:
      if (ai.x650) {
        ai.x650->ai.state = -1;
        ai.x650 = nullptr;
      }
      ai.x73c = 0.0f;
      CreatureSpecialEnd(c);
      [[fallthrough]];
    case 0x27:
      ai.x654 = nullptr;
      CreatureSpecialEnd(c);
      break;
    case 0x28:
      ai.state = -1;
      ai.x6e8 = 0.0f;
      break;
    default:
      break;
  }
  ai.x650 = nullptr;
}

// 800A2F94: the AI's state reset (after a hit or a death).
void ai_reset(Creature& c) {
  CreatureAI& ai = c.ai;
  ai.x6bc = ai.saber ? 1.0f : 0.0f;  // (DAT_8019FB10 / DAT_8019FB0C)
  ai.x7be = 0;
  ai.state = -1;
  ai.x7cc = 0;
  ai.x6ac = 0.0f;
  ai.x7bd = 0;
  ai.x6ec = 0.0f;
  ai.x768 = 0.0f;
  ai.force_target = -1;  // (+0x620 = 0)
  if (ai.pad) ai.pad->flags &= ~0x2000;
  int r = int(GameRand());
  ai.x7e3 = std::uint8_t(r >> 15);
  ai.x79a = 0;
  ai.x7cb = 0;
  ai.x796 = -1;
  ai.x7e2 = -1;
  ai.x798 = -1;
  ai.x6b0 = 0.0f;
  ai.x7a0 = -1;
  ai.x7e4 = -1;          // (+0x7E4 = 0xFF)
  ai.x704 = 0.0f;
  ai.x754 = 0.0f;
  ai.x6b4 = 0.0f;
  ai.x690 = -1;          // (+0x690 = 0: no record)
  ai.fall_t = 0.0f;      // +0x778
  ai.forced = -1;        // +0x7A2
  ai.x6e0 = 0.0f;
  ai.run_hold = -1;      // +0x79E
  ai.x758 = 0.0f;
  ai.force_fade = 0.0f;  // +0x75C
  ai.x774 = 0.0f;
  // +0x594 = 1000 (DAT_8019FB14): the first float of matrix modes 4 / 5's matrix (+0x594), which their movers
  // rewrite before use. (+0x71C = 0: not kept.)
  ai.x594[0][0] = 1000.0f;
}

// 80103EA8: the Force highlight's reset: +0x788 / +0x740 / +0x744 = 0 (DAT_801A9A44), +0x748 = 0.2 (DAT_801A9A48),
// +0x6A4 / +0x6A0 none.
static void force_highlight_reset(Creature& c) {
  CreatureAI& ai = c.ai;
  ai.x788 = ai.x740 = ai.x744 = 0.0f;
  ai.x748 = 0.2f;
  ai.look_target = -1;  // +0x6A4 = 0
  ai.x6a0 = -1;         // +0x6A0 = 0
}

// 800A30A8(ai, entry): the AI record's spawn set-up (from 800A3224): +0x7AA / +0x7AC / +0x7AE = 0, +0x6C4 / +0x6C8 /
// +0x6E8 = 0, the AI reset (800A2F94), the pad record's buttons / directions (+0x04..+0x20) and +0x40..+0x4C (not
// kept) cleared, its flags 0x4000 / 0x2000 off and its target (+0x54) none; the 16 locator shadows' floors (+0x04 +
// 0x14 i, written from +0x130 down) = 2000000 (none, DAT_8019FB1C); +0x720 / +0x730 / +0x738 / +0x73C / +0x750 = 0;
// +0x7CF (the tube) = 0xFF; +0x658..+0x664 (not kept), +0x694 / +0x698 none; +0x7C0 = 0; +0x7E6 = 0xFF; 80103EA8;
// +0x77C = 0, +0x7B0 bit 31 off, +0x760 = 2000000, +0x824 = 0.
static void ai_record_reset(Creature& c) {
  CreatureAI& ai = c.ai;
  ai.x7ae = 0, ai.x7aa = 0, ai.x7ac = 0;
  ai.x6c4 = 0.0f, ai.x6e8 = 0.0f, ai.skid = 0.0f;
  ai_reset(c);  // 800A2F94
  if (GamePad* g = ai.pad) {
    g->held = g->pressed = g->dirs = g->dirs_new = g->dirs_prev = g->cdirs = g->cdirs_new = g->cdirs_prev = 0;
    g->flags &= ~0x6000;
    g->target = nullptr;
    g->rumble_strength = g->rumble_time = g->rumble_dur = g->rumble_buzz = 0.0f;  // +0x40..+0x4C (DAT_8019FB18)
  }
  for (auto& s : ai.loc_shadow) s.y = 2000000.0f;
  ai.x720 = 0.0f, ai.x738 = 0.0f, ai.x750 = 0.0f, ai.x730 = 0.0f, ai.x73c = 0.0f;
  ai.tube = 0xFF;
  ai.x698 = -1;          // (+0x698 = 0)
  ai.force_near = -1;    // (+0x694 = 0)
  ai.x7c0 = 0;
  ai.x7e6 = -1;
  force_highlight_reset(c);  // 80103EA8
  ai.x77c = 0.0f;
  ai.x7b0 &= 0x7FFFFFFFu;
  ai.x760 = 2000000.0f;
  ai.x824 = 0.0f;
}

// 800ABC50: the sizes from the character entry: +0x1087 = info +0xE0 (not kept), +0xB8 the scale (+0x38),
// +0x1028 the radius (+0x2C), +0x1014 / +0x101C the bottom (+0x30), +0x1018 / +0x1020 the top (+0x34); then the
// cylinder (800D4D64, with 800D5090's yscale).
static void entry_sizes(Creature& c) {
  const CharEntry& e = *c.chr;
  c.scale = e.scale();
  const float r = bef32(e.raw + 0x2C), lo = bef32(e.raw + 0x30), hi = bef32(e.raw + 0x34);
  c.radius = r * c.scale;
  c.height = lo;
  c.yscale = (hi - lo) / (r + r);
  c.top = hi;
}

}  // namespace

void CreatureBoxSize(Creature& c) {  // 800D4CD0
  const CharInfo* ci = c.chr ? c.chr->info() : nullptr;
  if (c.age != 0 && ci && c.ai.x6ac == 1.0f) {  // DAT_801A523C
    const int loc = std::int8_t(ci->raw[0xDC]);
    if (loc != -1 && c.slot && loc >= 0 && loc < 16 && c.slot->locators[loc] && c.posed != 0) {
      // +0x1024 (1, or 1 - +0x1034 / +0x1038 while +0x28F is 1: 800D197C) x info +0x6C.
      c.box_r = c.box_h = c.x1024 * bef32(ci->raw + 0x6C);
      static const bool trace = std::getenv("LSW_TRACE_BOX") != nullptr;  // (not in the original)
      if (trace && c.x7de_box != 1) std::fprintf(stderr, "[box] creature %d type 0x%X: shield up, box %.3f (cylinder %.3f x %.3f)\n", c.index, c.type, c.box_r, c.radius, c.radius * c.yscale);
      c.x7de_box = 1;
      return;
    }
  }
  c.x7de_box = 0;
  c.box_r = c.radius;             // +0xBC
  c.box_h = c.radius * c.yscale;  // +0xC0
}

namespace {

// 800D3704: a non-player's hit reaction. With anim 0x43 (+0x7CB 1: 0x44): it plays, the state is 0x19 for the
// anim's time (80092E18 mode 1; <= 0 -> 1), +0x7CB kept. Without it: only with +0xF24 bit 2 the reset.
void hit_react(Creature& c) {
  if (c.player != -1) return;
  CreatureAI& ai = c.ai;
  if (c.slot && c.slot->anims[0x43]) {
    const std::uint8_t keep = ai.x7cb;
    ai.x7a6 = keep == 1 ? 0x44 : 0x43;
    AnimStateInit(c.anim, -1);  // 80095558(c + 8, -1)
    special_cancel(c, 0);       // 800ABA78
    ai_reset(c);
    ai.state = 0x19;
    ai.x714 = anim_time(c, ai.x7a6);
    if (ai.x714 <= 0.0f) ai.x714 = 1.0f;  // DAT_801A510C / DAT_801A5110
    ai.x7cb = keep;
  } else if (c.f24 & 2) {
    AnimStateInit(c.anim, -1);
    special_cancel(c, 0);
    ai_reset(c);
  }
}

// 800D05E0: a creature taken out of the world (the others' awareness / ignore bits of it cleared; +0x200 / +0x204:
// not kept), its record cleared (80095128) and the count recomputed.
void creature_remove(Creature& c) {
  if (c.ai.pad) c.ai.pad->flags &= ~0x8000;
  AIAwareForget(c);
  if (trace_attacks()) std::fprintf(stderr, "[attack] creature %d (type 0x%X) removed\n", c.index, c.type);
  c = Creature{};
  g_count = 0;
  for (int k = 0; k < kCreatureMax; ++k)
    if (g_creatures[k].f20c & 0x80000000u) g_count = k + 1;
}

// 800D3054(c, how): a creature dies. how 5: no effects; else the type's death effect (800958F8 ids: 0x50 0x21,
// 0x1F 0xF, 0x22 / 0x78 0x20, 0x36 0x1A, 0x4F 0x22, 0x5D 0x2D, 0x52 0x1F, 0x26 / 0x59 / 0x77 0x1B, 0x5E 0x24 + a
// part effect), 800E3824 unless +0x7D5, players 800D4E70. Velocity x / z 0, +0x28F = 3 (how 3 / 4 / 5) else 1,
// hit points 0, +0x7B4 by states 8 / 7, 801261FC, 800A2F94, +0x1034 = 0, +0x1038 = 0.5 (0 for 3). A player in a
// vehicle area (DAT_8040AFB8): the death cut, then the mode restarts. Any other player (+0x284) in area 0x12 (the
// Darth Vader chapter) or on level 0x5B (Cruiser_D) while its lift chases (DAT_80409330): the mode restarts at once
// as a world start (0x77, DAT_80409158), the pick-ups taken kept (8013DE58). Others holding it (+0x678) let go.
void creature_kill(Creature& c, int how) {
  CreatureAI& ai = c.ai;
  int fx = -1, part = -1;
  if (how != 5) {
    switch (c.type) {
      case 0x50: fx = 0x21; break;
      case 0x1F: fx = 0xF; break;
      case 0x22: case 0x78: fx = 0x20; break;
      case 0x36: fx = 0x1A; break;
      case 0x4F: fx = 0x22; break;
      case 0x5D: fx = 0x2D; break;
      case 0x52: fx = 0x1F; break;
      case 0x26: case 0x59: case 0x77: fx = 0x1B; break;
      case 0x5E: fx = 0x24; part = 0; break;  // (TRAINING_P)
      default: break;
    }
    if (!ai.x7d5) death_sound(c);  // 800E3824
    // A player: 800D4E70 = rumble (800ABFCC(1.0, DAT_801A5240), then 800AC020(0.5): sustain = fade = 0, none); in area 3
    // AI +0x708 = 0 (DAT_801A50FC).
    if (c.f20c & 0x1000000u) {
      CreatureRumble(&c, 1.0f);
      if (const LevelWorld* w = CurrentWorld(); w && w->area == 3) ai.x708 = 0.0f;
    }
    if (fx != -1)  // 800958F8(world +0x1B8, fx, +0x90)
      if (const LevelWorld* w = CurrentWorld()) EffectAt(LevelEffects(*w), fx, c.mid);
    if (part != -1)  // 8010B780(world +0x1BC, part, +0x90)
      if (const LevelWorld* w = CurrentWorld()) PartEffectAt(LevelPartEffects(*w), part, c.mid);
  }
  ai.x7d5 = 0;
  c.vel[0] = 0.0f;
  c.vel[2] = 0.0f;
  c.dead = std::uint8_t((how == 3 || how == 4 || how == 5) ? 3 : 1);
  c.x1085 = 0;
  if (ai.state == 8 || ai.x7cc == 1) ai.saber = 1;
  else if (ai.state == 7 || ai.x7cc == 2) ai.saber = 0;
  special_cancel(c, 0);  // 800ABA78
  ai_reset(c);
  // A player: the camera blends over 1 s (800B00B8(DAT_801A5100, 0)); it is put back at once at its respawn point
  // (+0x9C = +0x6C = +0x1C4: the last safe ground, or the checkpoint), its box (800D3814) and the link it is on
  // (8008A04C(world +0x2E8, c, +0x2A0, 0xFF, 1)) redone.
  if (c.f20c & 0x1000000u) {
    GameCameraBlend(1.0f, 0.0f);
    std::memcpy(c.prev_pos, c.x1c4, sizeof c.prev_pos);
    std::memcpy(c.pos, c.x1c4, sizeof c.pos);
    creature_box(c, 0.0f);
    if (AiSys* s = AISys()) AITrackLinks(*s, c, 0xFF, 1);
    if (trace_attacks())
      std::fprintf(stderr, "[attack] player %d died: back at (%.2f %.2f %.2f)\n", c.player, c.pos[0], c.pos[1], c.pos[2]);
  }
  c.x1034 = 0.0f;
  c.x1038 = c.dead == 3 ? 0.0f : 0.5f;  // DAT_801A50FC / DAT_801A5104
  // The awareness cleared (+0x390 groups, +0x1081: not ported).
  c.x318 = 0;
  c.x310 = c.x300 = 3.4028235e38f;  // DAT_801A5108
  c.x440 &= 0xFFF4FFFFu;
  c.xf00 = 0.0f;
  c.x2f4 = c.x2fc = c.x30c = c.x304 = c.xefc = nullptr;
  c.f24 &= 0xFFCFFFFFu;
  // A player in a vehicle area: the area's death cut (area 3, the pod race: 0x1E, 0x1F when the clock ran out
  // (DAT_80409C98); area 10: 0x3A; area 13: 0x43), DAT_8040B1B8 = the player (the cut's model swaps). With no cut
  // (none for the area, or not in the level: 8011E9C4 fails) the mode restarts at once (800B9D2C(DAT_8040AFF4),
  // DAT_80408F2C = 1); the cut's own end restarts it (its new_mode flag). DAT_8040915C |= 0x67: the mode start's
  // AI / scripts, hearts 4, 2.5 s of no hits, obstacles and force objects reset.
  if ((c.f20c & 0x1000000u) && AreaFlag1()) {
    const LevelWorld* w = CurrentWorld();
    const int area = w ? w->area : -1;
    int cut = -1;
    if (area == 3) cut = PodRaceOutOfTime() ? 0x1F : 0x1E;
    else if (area == 10) cut = 0x3A;
    else if (area == 13) cut = 0x43;
    g_death_cut_player = &c;  // DAT_8040B1B8
    if (cut == -1 || !MinicutRequest(cut)) {
      GameSetNextMode(GameMode());  // 800B9D2C(DAT_8040AFF4)
      FrameEndRequestCopy(1);       // DAT_80408F2C
    }
    GameModeFlagsAdd(0x67);
    if (trace_attacks())
      std::fprintf(stderr, "[attack] player %d died in a vehicle area (%d): death cut 0x%X (how %d), mode restart\n", c.player,
                   area, cut, how);
  } else if (c.player != -1) {
    // 800D3054: world +0x19C 0x12, or world +0x198 0x5B with DAT_80409330: 800B9D2C(DAT_8040AFF4), DAT_8040915C |= 0x77
    // (bit 0x10: the players placed at the start, 800A39A8), DAT_80408F2C = 1, DAT_80409158 = 1, 8013DE58(world).
    if (const LevelWorld* w = CurrentWorld(); w && (w->area == 0x12 || (w->level == 0x5B && CruiserDLiftChase()))) {
      GameSetNextMode(GameMode());
      GameModeFlagsAdd(0x77);
      FrameEndRequestCopy(1);
      GameWorldStartRequest();
      PickupsStore(*w);
      if (trace_attacks())
        std::fprintf(stderr, "[attack] player %d died (area 0x%X, level 0x%X, how %d): mode restart\n", c.player, w->area,
                     w->level, how);
    }
  }
  for (int i = 0; i < g_count; ++i) {
    Creature& o = g_creatures[i];
    if (!live(o) || &o == &c) continue;
    if (o.ai.state == 0x1F) {
      if (o.ai.x678 != &c) continue;
      special_cancel(o, 0);
    }
    if (o.ai.x678 == &c) o.ai.x678 = nullptr;
  }
  if (trace_attacks())
    std::fprintf(stderr, "[attack] creature %d (type 0x%X) dies (+0x28F %d)\n", c.index, c.type, c.dead);
}

// 80092F94(slot, anim state +8, world +0xC8, joints, 0, 0, 0, layer mask) as 800D3C18 calls it: the pose of the
// creature's anim state in model space, with no joint turns (its sixth / seventh arguments 0) and no anim-record
// flag-0x20 test. Blending (+0x3D): from (+0x3E) at +0x10 and to (+0x40) at +0x14, weight +8 / +0xC (80019F30);
// with one missing, to alone at +0x14, else from alone at +0x10 (80019F08). Not blending: +0x42 at +0 (80019F08). Else
// the rest pose (80018F78). (Its layer list only decides that a model with no layer in the mask gets no pose; the
// optional record list (+0x10, 80019634) is not asked for here.)
static void pose_no_turns(const Creature& c, NuHGobj& hg, float (*joints)[4][4]) {
  auto data_of = [&](int idx) -> const NuAnim* {
    return 0 <= idx && idx < kCharAnims ? c.slot->data[idx] : nullptr;
  };
  auto single = [&](const NuAnim* d, float t) {
    if (d->ani4) {
      NuAnimPose(hg, *d, t, joints);
    } else if (!NuAnimPoseCan(hg, *d, t, joints)) {
      stub_hit(0x80016A98, "creature draw: old-format anim (not .can; none on the disc: LSW_CHAR_SURVEY)");
      NuHGobjRestPose(hg, joints);
    }
  };
  const AnimState& a = c.anim;
  if (a.blending) {
    const NuAnim* from = data_of(a.from);
    const NuAnim* to = data_of(a.to);
    if (from && to) {
      if (!NuAnimPoseBlend(hg, *from, a.from_time, *to, a.to_time, a.blend_t / a.blend_len, joints)) {
        stub_hit(0x80019A54, "creature draw: blend of old-format / mixed-format anims (none on the disc: LSW_CHAR_SURVEY)");
        NuHGobjRestPose(hg, joints);
      }
    } else if (to) {
      single(to, a.to_time);
    } else if (from) {
      single(from, a.from_time);
    } else {
      NuHGobjRestPose(hg, joints);
    }
  } else if (const NuAnim* d = data_of(a.cur)) {
    single(d, a.time);
  } else {
    NuHGobjRestPose(hg, joints);
  }
}

// 8000C844 / 8000C8BC / 8000C934 on host vectors (gc_lib's arithmetic): v turned about x / y / z.
static void vrot_x(float v[3], std::uint32_t a) {
  const double c = NuCos(a), s = NuSin(a);
  const float y = v[1], z = v[2];
  v[1] = static_cast<float>(y * c - static_cast<double>(static_cast<float>(z * s)));
  v[2] = static_cast<float>(y * s + static_cast<double>(static_cast<float>(z * c)));
}
static void vrot_y(float v[3], std::uint32_t a) {
  const double c = NuCos(a), s = NuSin(a);
  const float x = v[0], z = v[2];
  v[0] = static_cast<float>(x * c + static_cast<double>(static_cast<float>(z * s)));
  v[2] = static_cast<float>(z * c - static_cast<double>(static_cast<float>(x * s)));
}
static void vrot_z(float v[3], std::uint32_t a) {
  const double c = NuCos(a), s = NuSin(a);
  const float x = v[0], y = v[1];
  v[0] = static_cast<float>(x * c - static_cast<double>(static_cast<float>(y * s)));
  v[1] = static_cast<float>(x * s + static_cast<double>(static_cast<float>(y * c)));
}

// 800D3C18(c, only, except, light_flags): the Lego pieces of a creature flying off (not type 0x5E). The pose above at
// the layers of info +0xAC (layers_dead, 8009536C: the mask's set bits below the model's layer count); for each of those layers
// with a rigid-special list (layer record +4), each joint's piece, numbered across the layers in order (joints with no
// piece counted too): taken when only is -1 or the number, and except is -1 or not the number. Each is a part
// (80072410) at joint x the creature's matrix (8000D134), velocity (0, y, 0) turned:
// - area 3 (world +0x19C): y = 4 + 4 r (801A513C, r = rand / 65535, 801A5138), about x by int(16384 r - 8192)
//   (801A5140 / 44), then about y by a rand;
// - else y = 1.0 (801A514C) without entry flag 0x20, with it 5 r (801A5148); about z then x by a rand each (8000C934,
//   8000C844); with only set y += 1.0 after.
// Radii 0.1 (801A5150), gravity -5 (801A5128; 0 with entry flag 0x20), the special = the piece (its three words
// copied), flags 0x90 with light_flags, else 0x480, [0x23] = the frame's dt, 8013F24C / 8013F1B0 / 8013F1DC, the
// lights [0x25] = the creature's light sample (+0x468), or with silhouettes (DAT_801D59A6) 803EAB80 (a record
// cleared, all black). The part's +0x138 is the piece record itself; the port points it at the part's own copy.
void death_debris(Creature& c, int only, int except, int light_flags) {
  if (c.type == 0x5E) return;
  if (!c.slot || !c.slot->model || !c.chr || !c.chr->info()) return;
  const LevelWorld* w = CurrentWorld();
  if (!w) return;
  NuHGobj& hg = *c.slot->model;
  const bool calm = !(w->entry && (w->entry->flags() & 0x20));  // bVar1
  const float gravity = calm ? -5.0f : 0.0f;  // DAT_801A5128 / 801A5124
  const std::uint32_t mask = c.chr->info()->layers_dead;  // info +0xAC
  short layers[32];
  int nl = 0;
  for (int l = 0; l < 32 && l < hg.nlayers; ++l)
    if (mask & (1u << l)) layers[nl++] = short(l);
  if (nl < 1) return;  // (80092F94 returns at once with no layer)
  if (std::getenv("LSW_TRACE_DEATH_DEBRIS_LAYERS")) {  // (not in the original)
    for (int l = 0; l < hg.nlayers; ++l) {
      const std::uint8_t* rec = hg.layers + l * 0x14;
      int n4 = 0, nc = 0;
      const std::uint8_t* l4 = hg.At(be32(rec + 4));
      const std::uint8_t* lc = hg.At(be32(rec + 0xC));
      for (int j = 0; j < hg.njoints; ++j) n4 += l4 && be32(l4 + j * 4), nc += lc && be32(lc + j * 4);
      std::fprintf(stderr, "[death debris] type 0x%X layer %d%s: rigid +4 %d, +0xC %d, skinned %d %d\n", c.type, l,
                   (mask >> l) & 1 ? " (mask)" : "", n4, nc, be32(rec + 8) != 0, be32(rec + 0x10) != 0);
    }
  }
  std::vector<float> jbuf(std::size_t(hg.njoints ? hg.njoints : 1) * 16);
  auto* joints = reinterpret_cast<float(*)[4][4]>(jbuf.data());
  pose_no_turns(c, hg, joints);
  static const RtlSample black{};  // 803EAB80 (cleared, 80155D54)
  static const bool trace = std::getenv("LSW_TRACE_DEATH_DEBRIS") != nullptr;  // (not in the original)
  const float k = 1.5259022e-05f;  // DAT_801A5138
  int number = 0, taken = 0, made = 0;
  for (int i = 0; i < nl; ++i) {
    const std::uint8_t* rec = hg.layers + layers[i] * 0x14;
    const std::uint8_t* list = hg.At(be32(rec + 4));
    if (!list || hg.njoints == 0) continue;
    for (int j = 0; j < hg.njoints; ++j, ++number) {
      const std::uint8_t* sp = hg.At(be32(list + j * 4));
      if (!sp || !(only == -1 || number == only) || !(except == -1 || number != except)) continue;
      ++taken;
      float vel[3] = {0.0f, 0.0f, 0.0f};
      if (w->area == 3) {
        vel[1] = float(GameRand()) * k * 4.0f + 4.0f;
        const int ax = int(float(GameRand()) * k * 16384.0f - 8192.0f);
        vrot_x(vel, std::uint32_t(ax));  // 8000C844
        vrot_y(vel, GameRand());         // 8000C8BC
      } else {
        vel[1] = calm ? 1.0f : float(GameRand()) * k * 5.0f;
        vrot_z(vel, GameRand());  // 8000C934
        vrot_x(vel, GameRand());  // 8000C844
        if (only != -1) vel[1] += 1.0f;
      }
      float m[4][4];
      NuMtxMul(m, joints[j], c.world);  // 8000D134
      // The piece's special: {-> scene record, 0, -> instance} (the model's display scene).
      NuSpecial piece;
      if (!be32(sp + 4)) {
        piece.scene = &hg.scn;
        piece.inst = const_cast<std::uint8_t*>(hg.At(be32(sp + 8)));
      } else {
        stub_hit(0x80027688, "special of a non-display scene (none in the 133 models: LSW_CHAR_SURVEY)");
      }
      PartDesc d;
      d.mtx = m;
      d.vel = vel;
      d.r = 0.1f, d.coll_r = 0.1f;  // DAT_801A5150
      d.gravity = gravity;
      d.special = &piece;
      d.x28 = 0;
      d.flags = light_flags != 0 ? 0x90u : 0x480u;
      d.hit_ground = PartPieceLand;  // 8013F24C
      d.stop = PartLifeStop;         // 8013F1B0
      d.filter = PartLifeBlink;      // 8013F1DC
      d.fade = g_frame_dt;           // [0x23] = DAT_80408E9C
      d.lights = ExtraOn(1) ? &black : &c.rtl;  // [0x25]
      if (Part* p = PartAdd(d)) {
        p->special_ptr = &p->special;
        ++made;
      }
    }
  }
  if (trace)
    std::fprintf(stderr, "[death debris] creature %d (type 0x%X) only %d except %d: %d pieces taken of %d, %d parts\n", c.index,
                 c.type, only, except, taken, number, made);
}

// 800D407C(attacker, t, dmg): a hit. Returns 2 when it kills, 1 when it hurts, 0 otherwise.
int take_hit(Creature* a, Creature& t, int dmg) {
  const bool tusk_hit = g_pod_tusk_hit;  // DAT_80409448 (r25), cleared at once
  g_pod_tusk_hit = false;
  if (a && !(a->f20c & 0x80000000u)) a = nullptr;
  if (a && (a->f20c & 0x1000000u)) AIPlayerAttacked(*a);  // 8012CD28
  if (0 < dmg || dmg == -1) t.f24 |= 0x80000000u;
  // NPC on NPC: no damage (unless DAT_804093AC == 0x7B); none on a player during a camera cut (DAT_8040AFA8); t's
  // pad being 800AFF48's: not ported.
  if (a && !is_player(a) && !is_player(&t)) dmg = 0;
  if (GameCameraCut() != 0 && (t.f20c & 0x1000000u)) dmg = 0;
  if (AIScriptGotoState(t.script, "TakenHit"))  // 8007EBD0, then 8007F354 at once
    AIScriptTick(g_frame_dt, AISys(), &t.script, t.script);
  SfxPlayName((a && a->type == 0x71) ? "Grv_GuardImpact" : "SaberSmack01", t.mid);  // 8006DCD4(.., +0x90)
  int result = 0;
  if (0.0f < t.x102c || (t.f28 & 0x10)) {
    if (t.f28 & 0x8000) hit_react(t);
    return 0;
  }
  if (t.ai.state == 0x19) {
    t.x102c = 2.0f;  // DAT_801A51D4
    return 0;
  }
  if (dmg != -1 && 0.0f < t.x1044 && !is_player(a)) return 0;
  // One pad player (DAT_80409008, 800ABCC8: the second pad player, none) and t in state 0x22: hint 0x26B seen and
  // ended.
  const bool two = g_players[0] && g_players[1] && (g_players[0]->f20c & 0x1000000u) && (g_players[1]->f20c & 0x1000000u);
  if (!two && t.ai.state == 0x22) {
    HintMarkSeen(0x26B);
    if (HintCurrent() == 0x26B) HintHide();
  }
  int n = 0;
  bool hurt = false;
  if (dmg != -1) {
    if (t.x1085 == 0 || ((t.f20c & 0x1000000u) && ExtraOn(0))) {  // (extra 0: invincibility, DAT_801D5996)
      t.x1044 = 0.4f;  // DAT_801A51D8
      t.ai.x7dd = 0;
      hit_react(t);
      if (is_player(&t)) CreatureRumble(&t, 0.666f);  // 800ABFCC (DAT_801A51DC; then 800AC020: none)
      hurt = true;
      result = 0;
    } else {
      n = t.x1085 - dmg;
    }
  }
  if (!hurt) {
    if (0 < n || (t.f24 & 2)) {
      if (is_player(&t)) CreatureRumble(&t, 0.666f);  // 800ABFCC (DAT_801A51DC; then 800AC020: none)
      t.x1085 = std::int8_t(n);
      t.x1044 = 0.4f;
      result = 1;
      t.ai.x7dd = 0;
      hit_react(t);
      if (t.player != -1 && 0 < dmg) {
        t.ai.x7d7 = std::uint8_t(t.ai.x7d7 - dmg);
        if (t.ai.x7d7 == 0) t.ai.x7d7 = 1;
      }
      if (t.type == 0x71 && t.x1085 == 1) death_debris(t, 0x3C, -1, 1);  // 800D3C18(t, DAT_80409444 = 60, -1, 1)
      else if (t.type == 0x3F && t.x1085 == 1) SfxPlayName("Drd_UhOh", t.mid);
    } else {
      t.x1085 = 0;
      result = 2;
      // The studs thrown (800D407C): an AI's info +0xB8 and a heart by 8013EDCC; a player's own studs, 2000 at
      // most from AI +0x140, in tens (none with invincibility, DAT_801D5996), with the HUD bar shown.
      int studs = 0, hearts = 0;
      if (t.player == -1) {
        if (t.chr && t.chr->info()) {  // info +0xB8 (u16, big-endian)
          const std::uint8_t* r = t.chr->info()->raw;
          studs = (int(r[0xB8]) << 8) | r[0xB9];
        }
        hearts = PickupsHeartsForKill();       // 8013EDCC
      } else if (is_player(&t)) {
        const unsigned have = unsigned(t.ai.x140);
        if (have != 0 && !ExtraOn(0)) {
          studs = 2000;
          if (have < 2000) t.ai.x140 = 0, studs = int(have);
          else t.ai.x140 = int(have - 2000);
          if (0 < studs) studs = studs / 10 * 10;
        }
        HudStudsLost();  // DAT_8040B1BC / B1C0 / B1C4
      }
      // (In a vehicle area, DAT_8040AFB8, only a non-player's (+0x284 -1).)
      if ((0 < studs || hearts != 0) && (!AreaFlag1() || t.player == -1))
        PickupsSpawn(1.0f, 2000000.0f, studs, hearts, t.mid, nullptr, a ? a->player : -1, a, 1);  // (f1 2)
      if (!(t.f28 & 0x800000)) {
        death_debris(t, -1, t.type == 0x71 ? 0x3C : -1, 1);  // 800D3C18 (Grievous: all but piece DAT_80409444)
        creature_kill(t, 3);  // 800D3054
      }
      if (is_player(&t)) GameCameraShake(0.2f, 0, nullptr);  // 800AFFD8 (DAT_801A51F0)
    }
  }
  // The hurt sound, unless DAT_80409448 was set at entry (a pod race Tusken's shot: "Pod_TuskHit" played instead;
  // 800D4748): info +0xBE (sfx_hurt) by id, else by the char flags / variant (+0xE5): 0x20000 "PodX_Collide",
  // variant 1 "Ami_Hurt", 0 "Obi_Hurt", flag 0x40 "R2Panic".
  if (!tusk_hit && result != 2) {
    const std::uint8_t* ti = t.chr->info()->raw;
    const int id = std::int16_t(be16(ti + 0xBE));
    if (id != -1) {
      SfxPlayId(id, t.mid);  // 8006DE5C
    } else if (t.chr->flags() & 0x20000) {
      SfxPlayName("PodX_Collide", t.mid);
    } else if (ti[0xE5] == 1) {
      SfxPlayName("Ami_Hurt", t.mid);
    } else if (ti[0xE5] == 0) {
      SfxPlayName("Obi_Hurt", t.mid);
    } else if (t.chr->flags() & 0x40) {
      SfxPlayName("R2Panic", t.mid);
    }
  }
  if (trace_attacks())
    std::fprintf(stderr, "[attack] creature %d (type 0x%X) hit for %d: hp %d, result %d\n", t.index, t.type, dmg,
                 t.x1085, result);
  return result;
}

// 800D4810(attacker, t, dmg): a hit on a deka shield (+0x6AC 1): +0x7D6 hits left; out -> "DDekaFlicker",
// +0x6B0 0.5, +0x6AC 0; else "DDekaHit", +0x6B0 = 0.1. Non-player attackers do nothing while it flickers.
void deka_hit(Creature* a, Creature& t, int dmg) {
  if (a && !(a->f20c & 0x80000000u)) a = nullptr;
  if (t.ai.x6ac == 1.0f && 0.0f < t.ai.x6b0) {
    if (a && !is_player(a)) dmg = 0;
  }
  // A player attacker: the baddies near it get aware (8012CD28(a, a + 0x90), part 442); the impact sound at t: a
  // type-0x71 attacker "Grv_GuardImpact", else (also with none) "SaberSmack01" (8006DCD4(.., t + 0x90)).
  if (a && is_player(a)) AIPlayerAttacked(*a);
  SfxPlayName((a && a->type == 0x71) ? "Grv_GuardImpact" : "SaberSmack01", t.mid);
  if (GameCameraCut() != 0 && (t.f20c & 0x1000000u)) dmg = 0;  // (DAT_8040AFA8)
  if (t.ai.x7d6 != 0 && 0 < dmg) {
    if ((t.f20c & 0x1000000u) && ExtraOn(0)) dmg = 0;  // (invincibility: a hit that takes nothing)
    int n = int(t.ai.x7d6) - dmg;
    if (n < 1) {
      SfxPlayName("DDekaFlicker", t.mid);  // (r4 = +0x90 still)
      t.ai.x6b0 = 0.5f;  // DAT_801A5218
      t.ai.x7d6 = 0;
      t.ai.x6ac = 0.0f;
    } else {
      SfxPlayName("DDekaHit", t.mid);
      t.ai.x7d6 = std::uint8_t(n);
      t.ai.x6b0 = 0.1f;  // DAT_8040972C
    }
    if (a) {  // 800ABFCC: a flicker 0.8 then 0.3 (DAT_801A521C / 5220), a hit 0.5 (5218)
      CreatureRumble(a, n < 1 ? 0.8f : 0.5f);
      if (n < 1) CreatureRumble(a, 0.3f);
    }
  }  // (else 800AC020 for a: no rumble)
  if (trace_attacks())
    std::fprintf(stderr, "[attack] creature %d's shield hit for %d: %d left\n", t.index, dmg, t.ai.x7d6);
}

// 800F0E34(c, t, mode): the blade's hit on t.
void creature_hit(Creature& c, Creature& t, int mode) {
  const int dmg = (mode == 0 && t.player == -1 && !(t.f24 & 2)) ? c.ai.x7d1 : 1;
  int shield = mode != 0 ? dmg : c.ai.x7d1;
  CreatureRumble(&c, 0.75f);  // 800ABFCC (DAT_801A9200)
  if (!live(t) || t.dead) return;
  CreatureRumble(&t, 0.75f);  // 800ABFCC (DAT_801A9200)
  const int d = std::int16_t(std::uint16_t(t.yaw - c.yaw));  // 800CFF58(c +0x1068, t +0x1068)
  const bool open = mode != 0 || (t.ai.state != 0xD && t.ai.state != 0x1C) || std::abs(d) < 0x4001 ||
                    (c.ai.state == 5 && c.ai.x7c7 == 7);
  if (open) {
    if (t.ai.x6ac == 1.0f) {
      if (mode != 0) shield = 0;
      else if (c.ai.state == 5 && c.ai.x7c7 == 7) shield = t.ai.x7d6;
      deka_hit(&c, t, shield);
    } else if (take_hit(&c, t, dmg) == 2) {
      // 800D4F18: empty in this build.
    }
  } else if (t.ai.state == 0x1C) {
    int list[3], n = 0;
    for (int a = 0x1D; a <= 0x1F; ++a)
      if (t.slot && t.slot->anims[a]) list[n++] = a;
    int v = list[0];
    if (1 < n) {
      do v = list[int(GameRand()) / (0xFFFF / n + 1)];
      while (v == t.ai.x796);
    }
    if (n) t.ai.x796 = std::int16_t(v);
    if (trace_attacks()) std::fprintf(stderr, "[attack] creature %d blocks (anim 0x%X)\n", t.index, t.ai.x796);
  }
}

// 800F10B4(c, ab, k, &kk): blade k's two slot locators (info +0xD2 + 2kk / +0xD3 + 2kk); kk = k except for type 8
// in state 5 with its spin anims or in a kind-4 jump (blades swapped). Needs a pose this frame and last.
bool blade(const Creature& c, int ab[2], int k, int& kk) {
  const CreatureAI& ai = c.ai;
  if (!c.posed || !ai.x7de) return false;
  const unsigned u = std::uint16_t(ai.x798);
  if (c.type == 8 && ((ai.state == 5 && (u - 0x33 < 2 || u == 0x36 || u == 0x37 || u == 0x38 || u == 0x39 ||
                                         u == 0x3B || u == 0x3D || u == 0x3E || u == 0x41)) ||
                      (ai.state == 0 && ai.x7be == 4)))
    kk = k == 1 ? 0 : 1;
  else
    kk = k;
  const std::uint8_t* info = c.chr->info()->raw;
  ab[0] = std::int8_t(info[0xD2 + 2 * kk]);
  if (ab[0] == -1 || !c.slot->locators[ab[0]]) return false;
  ab[1] = std::int8_t(info[0xD3 + 2 * kk]);
  return ab[1] != -1 && c.slot->locators[ab[1]] != nullptr;
}

float g_sparks_timer = 0.0f;  // DAT_80409734 (counted down by 8009FB78: CreatureSparksTick)

// 800F1ECC (800FCD28 at 800FD4DC; 800FDA20, not ported, at 800FDD90): the player's light (+0x820) follows
// the saber. Off when the blade is in (+0x6BC <= 0) or for type 0x71; else radius 0..+0x6BC x 1.25 x k (k = 2 for
// types 8 / 0x4A, else 1, x scale) and the colour: type 0x4A between (0.1176, 0.749, 0.0588) and (0, 0.749, 1)
// by (sin(fmod(mode time, 2) x 0.5 turns) + 1) / 2, else info +0xC5..+0xC7 / 255 (DAT_801D59B6 != 0: 803E26F9..FB,
// never: 0 in the data). Placed (and switched on) only while +0x7D0 != 0: at the average of the blades' middles
// (blade 0; type 8 also 1, type 0x4A also 3, as the test 800F21E4 reads), from the locators' last matrices.
void saber_light(Creature& c) {
  CreatureAI& ai = c.ai;
  const int i = ai.x820;
  if (i == -1) return;
  if (ai.x6bc <= 0.0f || c.type == 0x71) {  // DAT_801A9250
    RtlDynSetOn(i, false);
    return;
  }
  const float k = ((c.type == 8 || c.type == 0x4A) ? 2.0f : 1.0f) * c.scale;  // DAT_801A9254 / 9258, +0xB8
  RtlDynSetRadius(k * 0.0f, ai.x6bc * 1.25f * k, i);  // DAT_801A925C
  float col[3];
  if (ExtraOn(2)) {
    const std::uint8_t* info = Char(0x23).info()->raw;  // 803E26F9..FB
    for (int n = 0; n < 3; ++n) col[n] = float(info[0xC5 + n]) / 255.0f;
  } else if (c.type == 0x4A) {
    const float a[3] = {0.11764706f, 0.74901962f, 0.05882353f};  // DAT_801A926C / 9270 / 9274
    const float b[3] = {0.0f, 0.74901962f, 1.0f};
    const double m = double(float(double(g_mode_time) - double(float(double(float(int(double(g_mode_time) / 2.0))) * 2.0))));  // 8000B2C4 (fmod)
    const int ang = int(float(m * 0.5) * 65536.0f);       // DAT_801A9278 / 927C
    const float f = float(double(float(double(NuSin(std::uint32_t(ang) & 0xFFFF)) + 1.0)) * 0.5);
    for (int n = 0; n < 3; ++n) col[n] = (b[n] - a[n]) * f + a[n];
  } else {
    const std::uint8_t* info = c.chr->info()->raw;
    for (int n = 0; n < 3; ++n) col[n] = float(info[0xC5 + n]) / 255.0f;  // DAT_801A9268
  }
  RtlDynSetColours(i, col, nullptr);
  if (!ai.x7d0) return;  // +0x7D0 (2000)
  float sum[3] = {0.0f, 0.0f, 0.0f};  // DAT_801D5964..596C
  float cnt = 0.0f;
  for (int kk = 0; kk < 4; ++kk) {
    bool take = kk < 1;
    if (!take) {
      if (c.type == 0x4A) take = 1u < unsigned(kk - 1);
      else if (c.type == 8) take = kk < 2;
    }
    if (!take) continue;
    int ab[2], dummy = 0;
    if (!blade(c, ab, kk, dummy)) continue;  // 800F10B4(c, ab, k, 0)
    cnt += 1.0f;
    for (int n = 0; n < 3; ++n) sum[n] += (ai.loc[ab[0]][3][n] + ai.loc[ab[1]][3][n]) * 0.5f;  // +0x1C4 + idx x 0x40
  }
  if (0.0f < cnt) {
    for (float& v : sum) v = float(double(v) * (1.0f / cnt));  // 8000CA1C(1 / n)
    RtlDynSetOn(i, true);
    RtlDynSetPos(i, sum);
  }
  static const bool trace = std::getenv("LSW_TRACE_DYNLIGHTS") != nullptr;  // (not in the original)
  static int frames = 0;
  if (trace && (++frames % 10) == 0)
    std::fprintf(stderr, "[dynlight] creature %d light %d: blades %d at (%.2f %.2f %.2f) radius %.2f colour (%.2f %.2f %.2f)\n",
                 c.index, i, int(cnt), sum[0], sum[1], sum[2], ai.x6bc * 1.25f * k, col[0], col[1], col[2]);
}

bool sparks_state(int s) { return s != 5 && s != 0x13 && s != 0xE && s != 0xF && s != 0xD && s != 0x1C; }

// 800F13BC(c, k, fx): blade k's hits.
void weapon_hits(Creature& c, int k, int fx) {
  CreatureAI& ai = c.ai;
  if (ai.x6bc < 1.0f) return;  // DAT_801A9218
  if (k == 0) {
    if (!ai.x7c2 && ai.state == 5 && ai.x7b6) ai.x7c2 = 1;
    const int s = ai.state;
    if ((s == 0 && (ai.x7be == 2 || ai.x7be == 4)) || s == 4 || s == 0x13 || (s == 0xE && c.type != 6) || s == 0xF)
      ai.x7d0 |= 2;
  }
  if (ai.state == 0x24 && ai.x7db == 1) ai.x7d0 |= 2;
  if (!ai.x7d0) return;
  int ab[2], kk;
  if (!blade(c, ab, k, kk)) return;
  ai.x7e8[k] = 0;
  float pts[3][3];  // a, b, the middle
  for (int i = 0; i < 3; ++i) {
    pts[0][i] = ai.loc[ab[0]][3][i];
    pts[1][i] = ai.loc[ab[1]][3][i];
  }
  if (ai.x7d0 & 2) {
    // The trail's colour: the info record's streak colour (+0xC5..+0xC8: R G B A, 803E06B5..B8 + type x 0xEC) of
    // type 0x23 with purple (+0x7E8 = 4), of type 0xF for type 0x4A's blades 1 / 2, type 0x75 with +0xF28 0x40000
    // or 800AC658 (type 0xD in areas 9 / 0xB) (+0x7E8 = 2), else the creature's own. +0x7E8 still 0: the strongest
    // channel (1 red, 2 green, 4 blue, 3 otherwise).
    const LevelWorld* w = CurrentWorld();
    int ty;
    if (ExtraOn(2)) {
      ai.x7e8[k] = 4, ty = 0x23;
    } else if ((c.type == 0x4A && unsigned(k - 1) < 2u) || (c.type == 0x75 && (c.f28 & 0x40000u)) ||
               (c.type == 0xD && w && (w->area == 9 || w->area == 0xB))) {
      ty = 0xF, ai.x7e8[k] = 2;
    } else {
      ty = c.type;
    }
    const std::uint8_t* si = Char(ty).info()->raw;
    const unsigned r = si[0xC5], g = si[0xC6], b = si[0xC7], a = si[0xC8];
    if (ai.x7e8[k] == 0) {
      if (g < r && b < r) ai.x7e8[k] = 1;
      else if (r < g && b < g) ai.x7e8[k] = 2;
      else if (g < r && g < b) ai.x7e8[k] = 4;
      else ai.x7e8[k] = 3;
    }
    // Drawn (+0x28C) and (type 0x71, or neither brushes nor tea cups): 8010A318(info +0x68 streak_time, the two
    // ends, colour, +0x658 + i x 8, 0, c); with a reflection (+0x107F, +0x1040 != 2000000) the ends mirrored in
    // y about +0x1040 into +0x65C + i x 8 with material 1.
    if ((c.type == 0x71 || (!ExtraOn(6) && !ExtraOn(5))) && c.drawn) {
      const std::uint32_t col = a << 24 | b << 16 | g << 8 | r;
      const float time = bef32(c.chr->info()->raw + 0x68);
      const float p[6] = {pts[0][0], pts[0][1], pts[0][2], pts[1][0], pts[1][1], pts[1][2]};
      TrailAdd(time, p, col, &ai.trails[kk][0], 0, &c);
      const float y = c.refl_plane;
      if (c.refl_axis != 0 && y != 2000000.0f) {  // DAT_801A921C
        const float q[6] = {p[0], y - (p[1] - y), p[2], p[3], y - (p[4] - y), p[5]};
        TrailAdd(time, q, col, &ai.trails[kk][1], 1, &c);
      }
    }
  }
  if (!(ai.x7d0 & 7)) return;
  if (c.type == 0x4A) fx = (k == 0 || k == 3) ? 2 : 1;
  float ab_d[3] = {pts[0][0] - pts[1][0], pts[0][1] - pts[1][1], pts[0][2] - pts[1][2]};  // 8000CCA4
  const float len = std::sqrt(ab_d[0] * ab_d[0] + ab_d[1] * ab_d[1] + ab_d[2] * ab_d[2]);
  for (int i = 0; i < 3; ++i) pts[2][i] = ab_d[i] * 0.5f + pts[1][i];  // DAT_801A9220
  ai.x6c0 = len * 0.25f;          // DAT_801A9224
  const float half = len * 1.5f;  // DAT_801A9228
  float lo[3], hi[3];
  for (int i = 0; i < 3; ++i) lo[i] = pts[2][i] - half, hi[i] = pts[2][i] + half;
  if (ai.x7d0 & 5) {
    Creature* best = nullptr;
    int best_k = 0;
    double best_d = 1000000.0;  // DAT_801A922C
    for (int i = 0; i < g_count; ++i) {
      Creature& t = g_creatures[i];
      if (&t == &c || !live(t) || t.age < 2 || t.dead) continue;
      // (The attacker's own box against the blade's: 800F13BC reads param_1's +0x188..+0x19C.)
      if (!(c.box_min[0] <= hi[0] && lo[0] <= c.box_max[0] && c.box_min[2] <= hi[2] && lo[2] <= c.box_max[2] &&
            c.box_min[1] <= hi[1] && lo[1] <= c.box_max[1]))
        continue;
      const float r1 = t.box_r, r2 = t.box_h;  // +0x1EC / +0x1F0
      for (int p = 2; p >= 0; --p) {
        const float* q = pts[p];
        // 800CFEE8(r1, r2, x6c0, x6c0, t +0x90, q)
        float dy = q[1] - t.mid[1];
        const float rr = r1 + ai.x6c0;
        if (r1 != r2) dy *= rr / (r2 + ai.x6c0);
        const float dx = q[0] - t.mid[0], dz = q[2] - t.mid[2];
        if (!(dz * dz + dx * dx + dy * dy <= rr * rr)) continue;
        if (ai.x7d0 & 1) {
          if (!(t.f20c & 0x40000000u)) {
            float dir[3] = {t.mid[0] - c.mid[0], t.mid[1] - c.mid[1], t.mid[2] - c.mid[2]};  // 8000EDF8
            if (dir[0] == 0.0f && dir[2] == 0.0f) {
              dir[0] = float(int(GameRand())) * (1.0f / 65535.0f) - 0.5f;
              dir[2] = float(int(GameRand())) * (1.0f / 65535.0f) - 0.5f;
            }
            const float l = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);  // 8000CB74
            if (0.0f < l) for (float& v : dir) v /= l;
            const std::uint8_t* ti = t.chr->info()->raw;
            const float kb = bef32(ti + 0x14), cap = bef32(ti + 0x18);
            t.push[0] = dir[0] * kb + t.vel[0];
            t.push[1] = dir[2] * kb + t.vel[2];
            const float m2 = t.push[0] * t.push[0] + t.push[1] * t.push[1];
            if (cap * cap < m2) {
              const float m = std::sqrt(m2);  // 8000ECA4
              t.push[0] *= cap / m;
              t.push[1] *= cap / m;
            }
          }
          if (const LevelWorld* w = CurrentWorld())  // 800959D4(world +0x1B8, fx, q, 800957E0(10, dt), 0, 0)
            EffectTrail(LevelEffects(*w), fx, q, EffectCountPerFrame(10.0f, g_frame_dt), 0, 0);
          // 800ABFCC on both: rand / 65535 x 0.3 (DAT_801A9240 / 9248)
          CreatureRumble(&c, float(int(GameRand())) * (1.0f / 65535.0f) * 0.3f);
          CreatureRumble(&t, float(int(GameRand())) * (1.0f / 65535.0f) * 0.3f);
          if (g_sparks_timer <= 0.0f && !c.anim.blending && sparks_state(ai.state) && sparks_state(t.ai.state)) {
            SfxPlayName("SaberSparks", q);  // 8006DCD4 (the trail point)
            g_sparks_timer = float(int(GameRand())) * (1.0f / 65535.0f) * 0.3f + 0.3f;
          }
        }
        const double d = dist2(c.mid, t.mid);
        if (d < best_d) {
          best = &t;
          best_k = p;
          best_d = d;
        }
      }
    }
    if (best && (ai.x7d0 & 4)) {
      if (const LevelWorld* w = CurrentWorld()) EffectAt(LevelEffects(*w), fx, pts[best_k]);  // 800958F8
      if (trace_attacks())
        std::fprintf(stderr, "[attack] creature %d's blade %d touches creature %d (type 0x%X, point %d, fx %d)\n",
                     c.index, k, best->index, best->type, best_k, fx);
      if (best->ai.state != 0x24) creature_hit(c, *best, 0);  // 800D5408
      else {  // 800ABFCC on both (DAT_801A9220)
        CreatureRumble(&c, 0.5f);
        CreatureRumble(best, 0.5f);
      }
      return;
    }
    const bool pl = (c.f20c & 0x1000000u) != 0;
    if ((pl || (c.f24 & 0x2000000u)) && (ai.x7d0 & 4)) {
      if (pl || c.drawn) {
        const int r = ForceWeaponHit(&c, ai.x6c0, pts, 3, lo, hi, 0, 0);
        if (r != -1) {
          if (const LevelWorld* w = CurrentWorld())  // 800958F8 at each of the three points
            for (int i = 0; i < 3; ++i) EffectAt(LevelEffects(*w), fx, pts[i]);
          CreatureRumble(&c, 0.75f);  // 800ABFCC (DAT_801A924C)
          if (trace_attacks())
            std::fprintf(stderr, "[attack] creature %d's blade %d smacks Force object %d\n", c.index, k, r);
          return;
        }
      } else if (ai.x640 != -1) {
        ForceSmack(&c, ai.x640, 0, -1);
      }
    }
  }
  // 80074A1C(+0x6C0, c, pts, 3, lo, hi, 8): the first part (8040AEFC, DAT_80408888 records of 500 bytes) alive
  // (+0x128 < 0), not c's (+0xD4), with all of flags 8 (+0x104), whose box (+0x8C..+0xA0) meets the blade's and with a
  // point (2, 1, 0) within its +0xDC + the blade's radius of its position (+0x30) -> 800B8DD0(5, -2.5, part, c, 0, fx):
  // blocked by the blade.
  if (ai.x7d0 & 6) {
    for (int i = 0; i < PartsCount(); ++i) {
      Part* pp = PartAt(i);
      if (!pp) continue;
      Part& p = *pp;
      if (!(p.state & 0x80000000u) || p.owner == &c || (p.flags & 8u) != 8u) continue;
      if (!(p.box_min[0] <= hi[0] && lo[0] <= p.box_max[0] && p.box_min[2] <= hi[2] && lo[2] <= p.box_max[2] &&
            p.box_min[1] <= hi[1] && lo[1] <= p.box_max[1]))
        continue;
      const float r = p.r_full + ai.x6c0;
      bool touch = false;
      for (int j = 2; j >= 0 && !touch; --j) {
        const float dx = pts[j][0] - p.m[3][0], dy = pts[j][1] - p.m[3][1], dz = pts[j][2] - p.m[3][2];  // 8000EDF8
        touch = dz * dz + dx * dx + dy * dy <= r * r;
      }
      if (!touch) continue;
      if (trace_attacks())
        std::fprintf(stderr, "[attack] creature %d's blade %d blocks part %d\n", c.index, k, p.index);
      PartBlockedBy(p, c, fx);
      break;
    }
  }
}

// 800FCD28 after 800FC5C0: the blades by type.
void jedi_blades(Creature& c, int fx) {
  CreatureAI& ai = c.ai;
  bool b13 = false;
  const int s = ai.state;
  if ((c.type == 0x23 || c.type == 0x53 || c.type == 0x4A || c.type == 0xE || c.type == 6) && s == 0 &&
      ai.x7be == 3) {
    ai.x7d0 |= 2;
  } else if (c.type == 0x4A && (s == 0x1C || s == 0xD) && ai.x796 == 0x1D) {
    ai.x7d0 |= 2;
    b13 = true;
  } else if (c.type == 0x71 && (s == 0x1C || s == 0xD) && unsigned(std::uint16_t(ai.x796) - 0x1D) < 2) {
    ai.x7d0 |= 2;
  }
  const std::uint8_t f = ai.x7d0;
  std::uint8_t f2 = f & 2;
  if (c.type == 0x4A) {
    int p0 = -1, p1 = -1;
    const bool no4 = !(f & 4);
    if (!no4) {
      const int a = ai.x798;
      if (s == 0xE || a == 0x38 || a == 0x36 || a == 0x37 || a == 0x39) p0 = 0, p1 = 2;
      else if (s == 0x13 || a == 0x3C || a == 0x3D) p0 = 2, p1 = 3;
      else if (a == 0x35 || a == 0x34) p0 = 3;
      else if (a == 0x33) p0 = 0;
      else if (a == 0x3B) p0 = 0, p1 = 1;
      else if (a == 0x3E || a == 0x3F || a == 0x40 || a == 0x41) p0 = 2;
    }
    for (int k = 0; k < 4; ++k) {
      if (b13 && k == 2) f2 = 0;  // (stays 0 for blade 3 too)
      ai.x7d0 = f2 | 1;
      if (!no4 && (k == p0 || k == p1)) ai.x7d0 |= f & 4;
      if (ai.state == 0x13) {
        if (unsigned(k - 2) < 2) ai.x7d0 |= 2;
        else ai.x7d0 &= 0xFD;
      }
      weapon_hits(c, k, fx);
    }
  } else if (c.type == 8) {
    weapon_hits(c, 0, fx);
    ai.x7d0 = 1;
    weapon_hits(c, 1, fx);
  } else if (c.type == 0x71) {
    std::uint8_t b[2] = {f, f};
    if (s == 5) {
      if (f & 4) {
        if (ai.x7e2 == 2) b[0] &= 0xFB, b[1] |= 4;
        else b[0] |= 4, b[1] &= 0xFB;
      }
    } else if (s == 0 && ai.x7be == 4) {
      b[0] |= 2, b[1] |= 2;
    }
    for (int k = 0; k < 2; ++k) {
      ai.x7d0 = b[k];
      weapon_hits(c, k, fx);
    }
  } else {
    weapon_hits(c, 0, fx);
  }
  saber_light(c);  // 800F1ECC
  // (Then +0x1083 = 0, 800FB6B0 / 800FBB08, 800FBF98, 800FC1BC: CreatureJointTurns, from control_force.)
}

constexpr std::uint32_t kControlJedi = 0x800FCD28;
// 800FCD28's param_7 (local_30): DAT_801D59B6 (0 in the data) -> 3; type 0x75 800AC534 (CreatureAttackValues); else
// 800AC658 (type 0xD in areas 9 / 0xB, free play (DAT_804091F8) off) -> 1, else info +0xE4 (signed).
int jedi_p7(const Creature& c) {
  if (ExtraOn(2)) return 3;
  if (c.type == 0x75) return CreatureAttackValues(0x75, (c.f28 & 0x40000u) != 0).kind;
  const LevelWorld* w = CurrentWorld();
  if (c.type == 0xD && w && (w->area == 9 || w->area == 0xB)) return 1;
  return int(std::int8_t(c.chr->info()->raw[0xE4]));
}
// 800FCD28's Force special (local_2c, for 800F3A84 / 800F7B44): DAT_801D59B6 (0) -> 0xF2; type 0x75 800AC534's second
// value; 800AC658 -> 0xEC; type 0x4A -1; else info +0xC0 (signed short).
int jedi_force_special(const Creature& c) {
  if (ExtraOn(2)) return 0xF2;
  if (c.type == 0x75) return CreatureAttackValues(0x75, (c.f28 & 0x40000u) != 0).special;
  const LevelWorld* w = CurrentWorld();
  if (c.type == 0xD && w && (w->area == 9 || w->area == 0xB)) return 0xEC;
  if (c.type == 0x4A) return -1;
  const std::uint8_t* r = c.chr->info()->raw + 0xC0;
  return int(std::int16_t(std::uint16_t((r[0] << 8) | r[1])));
}
// 800AC058(pad, n): the shot's rumble (n 1 ships, else 2).
// It passes 80044F28 (n / 60, 0, 0): sustain and fade 0, so no rumble.
void shot_rumble(const Creature& c, int kind) {
  (void)c;
  (void)kind;
}

// 800F99D4(c, fire = pressed 0x40, put_away = pressed 0x80, p4 = 1, p5 = 1, p6 = 0) from 800FC72C: the generic
// characters' shooting. Kind (the bolt's): type 0x5E 8, type 1 4, type 0xC in area 3 6, without char flag 4 (and not
// types 0x21 / 0x7C) 2, types 0x24 / 0x25 / 0x38 7, else 3 (type 0x43 with +0xF28 0x40000: 9). +0x6E0 counts down
// to the next shot. State 0xB (a shot's second half): at the anim's event 1 (> 1) the second shot (both muzzles);
// +0x6DC runs out -> -1. Not firing (or in a state that can't): putting the weapon away (pad flag 0x2000 or the
// put-away press; anim 0x12 -> state 7, else +0x7CC = 2). Firing: drawing it first (anim 0x13 -> state 8, else +0x7CC
// = 1), then, drawn, out of time, +0x7E0 6, alive, on the ground (in the air only from state 0 with p5): anim 0x19
// (0x42 after a jump, p6 2) and +0x6E0 = its length; shooting while the anim blends or isn't the walk / run kept by
// types 2 / 0x3F..0x41 (cur 4), 0x1A or 7 -> state 0xB for the rest past the record's +0x10 (one muzzle now, the
// second at event 1), else both at once; standing still otherwise (velocity x / z 0). +0x7BC = the kind: 800F9374
// fires it. Then the wait: 800B9ED4 x 1/65535 x 0.3 + 0.2 (type 0x3C 0.7).
void generic_attacks(Creature& c, bool fire, bool put_away, int p4, int p5, int p6, float dt) {
  CreatureAI& ai = c.ai;
  static float last_f1 = 0.0f;  // DAT_8040AF3C (80092E18's last record +0x10; kept when the anim is missing)
  int kind;
  const LevelWorld* w = CurrentWorld();
  if (c.type == 0x5E) kind = 8;
  else if (c.type == 1) kind = 4;
  else if (c.type == 0xC && w && w->area == 3) kind = 6;
  else {
    const int t = c.type;
    if (!(c.chr->flags() & 4) && t != 0x21 && t != 0x7C) kind = 2;
    else if (t == 0x24 || t == 0x25 || t == 0x38) kind = 7;
    else kind = (t == 0x43 && (c.f28 & 0x40000u)) ? 9 : 3;
  }
  if (0.0f < ai.x6e0) ai.x6e0 -= dt;
  int st = ai.state;
  if (st == 0xB) {
    const float* t = anim_time_of(c, ai.x79c);
    if (!t) return;
    const float e1 = anim_event(c, ai.x79c, 1);
    if (1.0f < e1 && !ai.x7c6 && e1 <= *t) {
      shot_rumble(c, kind);
      ai.x7bc = std::uint8_t(kind);
      ai.x7c5 = 3;
      c.f24 |= 0x80000u;
      ai.x7c6 = 1;
    }
    ai.x6dc -= dt;
    if (0.0f < ai.x6dc) return;
    ai.state = -1;
    return;
  }
  const bool stand = st == -1 || (state_flags(st) & 4);
  if (!fire || st == 0x19 || st == 0x17 || st == 7 || st == 8 || st == 0x12 || st == 0x14 || st == 0x10 ||
      st == 0x11 || st == 0x1B || st == 0x20) {
    // Putting the weapon away.
    if (!p4) return;
    if (!(ai.pad->flags & 0x2000) && !put_away) return;
    if (!ai.saber || ai.x7cc) return;
    st = ai.state;
    if (st == 7 || st == 8 || st == 0x14) return;
    if (c.type == 7 && ai.x7cb == 1) return;
    if (p4 == 2) {
      ai.saber = 0;
      ai.x6bc = 0.0f;
      return;
    }
    if (slot_has(c, 0x12) && c.grounded && ai.pad->speed == 0.0f && stand) {
      ai.state = 7;
      ai.x6b8 = anim_time(c, 0x12);
      ai.x6bc = 1.0f;
      if (c.type == 0x3E) weapon_sound(c, false);
    } else {
      ai.x7cc = 2;
      if (1.0f <= ai.x6bc) weapon_sound(c, false);
    }
    if (trace_attacks())
      std::fprintf(stderr, "[shoot] creature %d puts its weapon away (state %d, +0x7CC %d)\n", c.index, ai.state, ai.x7cc);
    return;
  }
  if (p4 && !ai.saber && !ai.x7cc) {
    // Drawing it.
    if (p4 == 2) {
      ai.saber = 1;
      ai.x6bc = 1.0f;
    } else if (slot_has(c, 0x13) && c.grounded && ai.pad->speed == 0.0f && stand) {
      ai.state = 8;
      ai.x6b8 = anim_time(c, 0x13);
      ai.x6bc = 0.0f;
    } else {
      ai.x7cc = 1;
      if (ai.x6bc <= 0.0f) weapon_sound(c, true);
    }
    if (trace_attacks())
      std::fprintf(stderr, "[shoot] creature %d draws its weapon (state %d, +0x7CC %d)\n", c.index, ai.state, ai.x7cc);
  }
  if (ai.state == -1 && ai.x7cb == 1) p6 = 2;
  if (p4 && (!ai.saber || ai.x7cc)) return;
  if (0.0f < ai.x6e0) return;
  if (ai.x7e0 != 6 || c.dead) return;
  if (p6 == 0 && !c.grounded) {
    if (ai.state != 0 || !p5) return;
  }
  ai.x79c = p6 == 2 ? 0x42 : 0x19;
  ai.x6e0 = anim_left(c, ai.x79c, 0.0f);  // 80092E18(0, 0, type, anim, 0)
  if (slot_has(c, ai.x79c)) last_f1 = c.slot->anims[ai.x79c]->f[1];
  ai.x7ba = 0;
  ai.x7c6 = 0;
  const int t = c.type, cur = c.anim.cur;
  const bool kept = ((t == 2 || t == 0x3F || t == 0x40 || t == 0x41) && cur == 4) || (cur == 0x1A && slot_has(c, 0x1A)) ||
                    (cur == 7 && slot_has(c, 7));
  bool skip = false;
  if (t == 0x1F || c.anim.blending || !kept) {
    const int playing = c.anim.blending ? c.anim.to : c.anim.cur;  // 800956C0
    if (t == 0x3E && playing == 0x1A) {
      skip = true;
    } else {
      const float f = ai.x6e0 - last_f1;
      std::uint8_t n = 1;
      if (0.0f < f) {
        ai.state = 0xB;
        ai.x6dc = f;
        AnimStateInit(c.anim, -1);
        c.anim.flags |= 0x10;
        n = anim_event(c, ai.x79c, 1) <= 1.0f ? 1 : 2;
      }
      shot_rumble(c, kind);
      ai.x7bc = std::uint8_t(kind);
      ai.x7c5 = n;
    }
  } else {
    shot_rumble(c, kind);
    ai.x7bc = std::uint8_t(kind);
    ai.x7c5 = 1;
    c.vel[0] = 0.0f;
    c.vel[2] = 0.0f;
  }
  if (!skip) c.f24 |= 0x80000u;
  if (trace_attacks())
    std::fprintf(stderr, "[shoot] creature %d (type 0x%X) shoots: kind %d anim 0x%X muzzles %d state %d next %.3f\n",
                 c.index, c.type, kind, ai.x79c, ai.x7c5, ai.state, ai.x6e0);
  if (ai.x6e0 <= 0.0f)
    ai.x6e0 = float(int(GameRand())) * 1.5259e-5f * 0.3f + (c.type == 0x3C ? 0.7f : 0.2f);  // DAT_801A9520..952C
}

constexpr std::uint32_t kControlGeneric = 0x800FC72C;
constexpr std::uint32_t kControlYoda = 0x800FDA20;
constexpr std::uint32_t kControlDroid = 0x800FEBEC;  // the battle droids (types 2, 0x3F..0x41)
constexpr std::uint32_t kControlGungan = 0x800FE2A0;  // the Gungans (Jar Jar 9, gungan 0xB, Tarpals 0x20)
constexpr std::uint32_t kControlR2 = 0x800FE5B0;  // R2-D2 (0xA) and R4-P17 (0x2C)
constexpr std::uint32_t kControlProtocol = 0x800FFD70;  // C-3PO (0x1D) and TC-14 (0x1E)
constexpr std::uint32_t kControlGonk = 0x80101F04;  // the Gonk droid (0x4D)
constexpr std::uint32_t kControlBoy = 0x800FF9FC;  // Anakin_Boy (0x14) and BobaFett_Boy (0x35)
constexpr std::uint32_t kControlDeka = 0x800FF374;  // the destroyer droid (droideka)
constexpr std::uint32_t kControlPod = 0x80100478;  // the pods (podrace.c; part 150)
constexpr std::uint32_t kControlPK = 0x800FF014;    // the PK droid (0x2B)
constexpr std::uint32_t kControlWalker = 0x801025A8;     // the clone walker (Kashyyyk)
constexpr std::uint32_t kControlPalpatine = 0x8010286C;  // Palpatine (Cruiser)
constexpr std::uint32_t kControlGeonosian = 0x80101B58;  // the Geonosian (0xA6, Factory)
constexpr std::uint32_t kControlKaminoan = 0x801013FC;   // the Kaminoans (Kamino, LamaSu, TaunWe)
constexpr std::uint32_t kControlGunship = 0x80100FCC;    // RepublicGunship / _Green (Gunship_A / B)
constexpr std::uint32_t kControlSuperDroid = 0x801016E8;  // SuperBattleDroid (0xA2)
constexpr std::uint32_t kControlStap = 0x80100218;        // the STAP (0x7B)
constexpr std::uint32_t kControlKaminoDroid = 0x80101520; // KaminoanDroid (record 801D3EB0)
constexpr std::uint32_t kControlRemote = 0x801026C4;     // trainingremote (record 801D4840)
constexpr std::uint32_t kControlWa7 = 0x80104F50;        // WA-7 (0x7F)
constexpr std::uint32_t kControlDexter = 0x80104EB4;     // Dexter (0x6A)
constexpr std::uint32_t kControlKaadu = 0x80100A30;      // the Kaadu (0x8C, Gungan_A wildlife)
constexpr std::uint32_t kControlFalumpaset = 0x80100C38; // the Falumpaset (0x8F, Gungan_A wildlife)
constexpr std::uint32_t kControlJumbo = 0x80102400;      // JumboHomingDroid (type 0x52)
constexpr std::uint32_t kControlHailFire = 0x80102258;   // HailFireDroid (type 0x4F)
constexpr std::uint32_t kControlFighter = 0x800FF784;    // the starfighters (Dogfight_A; part 448)

// 800FAE64(c, pressed): the battle droid commander's walkie-talkie. The button in the plain state with anim 0x1B:
// state 0x1E, +0x714 = its length (80092E18). In state 0x1E, while 0x1B plays: +0x6B4 (the walkie's scale, drawn
// by 800AA2F4) by the anim's event times e0..e3 (80095724: record +0x24; any below 1 -> left as it is): rising
// (t - e0) / (e1 - e0) from e0 to e1, 1 to e2, falling 1 - (t - e2) / (e3 - e2) to e3, else 0; +0x714 counts down
// to -1 with +0x6B4 0.
void walkie_talkie(Creature& c, bool pressed, float dt) {
  CreatureAI& ai = c.ai;
  if (ai.state != 0x1E) {
    if (!pressed || ai.state != -1 || !slot_has(c, 0x1B)) return;
    ai.state = 0x1E;
    ai.x714 = anim_time(c, 0x1B);
    return;
  }
  const float* t = anim_time_of(c, 0x1B);  // 80095630(c + 8, 0x1B, 1, 0)
  if (!t) return;
  if (slot_has(c, 0x1B)) {
    const float e0 = anim_event(c, 0x1B, 0), e1 = anim_event(c, 0x1B, 1), e2 = anim_event(c, 0x1B, 2),
                e3 = anim_event(c, 0x1B, 3);
    if (1.0f <= e0 && 1.0f <= e1 && 1.0f <= e2 && 1.0f <= e3) {  // (DAT_801A95A4)
      const float f = *t;
      if (e0 < f && f < e1) ai.x6b4 = (f - e0) / (e1 - e0);
      else if (e0 < f && f < e2) ai.x6b4 = 1.0f;
      else if (e0 < f && f < e3) ai.x6b4 = 1.0f - (f - e2) / (e3 - e2);
      else ai.x6b4 = 0.0f;
    }
  }
  ai.x714 -= dt;
  if (ai.x714 <= 0.0f) {
    ai.state = -1;
    ai.x6b4 = 0.0f;
  }
}


// 800EF000(c, jump pressed, attack pressed): the hover jump of Yoda (800FDA20, the saber away) and type 7 (800FC72C,
// attack 0). States 2 / 0x1D (type 7: also 1): the landing anim's time (+0x6E4) runs out -> -1, +0x7A2 -1.
// Hovering (+0x7CB 1): jump or attack in the plain state ends it: state 0, kind 0, +0x768 0, +0x7BD 2, +0x7CE 0;
// with jump and anim 0x4F the out-of-hover jump (up at info +0x34, +0x7A0 0x4F, "Yoda_OutHover"), else -1.
// State 0x17 (the into-hover anim 0x4E playing): Yoda's jump before its frame 18 (not blending) hops (up at 3.1,
// DAT_804097B4); else +0x714 runs out -> hovering, state -1 (type 7: up at info +0x34, +0x7CC 1). The plain state,
// 7, 8 or a flag-4 state with jump on the ground (or within +0x6E8): Yoda only without the saber, not from 8 and
// +0x7CC != 1; +0x7CC 2 (from 7, or Yoda) / 1 (from 8); +0x714 = anim 0x4E's length: 0 hovers at once, else state
// 0x17 ("Yoda_IntoHover"); +0x780 = 2000000. In the air (state 0): Yoda's jump while rising faster than -1.25 with no
// second jump yet hops (up at 2, DAT_804097B8, anim reset); else landing on the ground: anim 0x50 (after 0x4F's
// jump, state 0x1D) or 0xC (state 2) by its length, -1 when 0, the landing sound. The end: +0x7A2 back to -1 unless
// flag 4 / 0xE / 0xF. (The saber / blaster / arm sounds: no sound.)
void hover_jump(Creature& c, bool jump, bool attack, float dt) {
  CreatureAI& ai = c.ai;
  const bool yoda = c.type == 0xF;
  const int st = std::int8_t(ai.state);
  auto hop = [&](float up) {
    ai.state = 0;
    ai.x7a0 = 0xB;
    ai.x7cb = 0;
    ai.x728 = 0.0f;
    ai.x7d8 = 0;
    ai.x7bd = 2;
    c.vel[1] = up;
    ai.x7be = 0;
    ai.x768 = 0.0f;
    ai.x7c3 = 1;
    ai.x7ce = 1;
    ai.x7d4 = 0;
    ai.x7a0 = -1;
    jump_sound(c, 1);
  };
  auto hovering = [&]() {
    ai.x7cb = 1;
    if (!yoda) {
      jump_sound(c, 0);
      c.vel[1] = info_f(c, 0x34);
      if (c.type == 7) ai.x7cc = 1;  // (with +0x6BC <= 0: a weapon sound)
    }
  };
  if (st == 2 || st == 0x1D || (c.type == 7 && st == 1)) {
    ai.x6e4 -= dt;
    if (ai.x6e4 <= 0.0f) {
      ai.state = -1;
      ai.forced = -1;
    }
  } else if (st != 0) {
    if (ai.x7cb == 1) {
      if ((jump || attack) && st == -1) {
        ai.x7cb = 0;
        ai.state = 0;
        ai.x7be = 0;
        ai.x768 = 0.0f;
        ai.x7bd = 2;
        ai.x7ce = 0;
        if (!attack && slot_has(c, 0x4F)) {
          ai.x7d8 = 0;
          c.vel[1] = info_f(c, 0x34);
          ai.x7a0 = 0x4F;
          if (yoda) SfxPlayName("Yoda_OutHover", c.mid);  // 8006DCD4(.., +0x90)
          else jump_sound(c, 0);
        } else {
          ai.state = -1;
          ai.x7a0 = -1;
        }
        if (c.type == 7) jump_sound(c, 1);
      }
    } else if (st == 0x17) {
      if (anim_time_of(c, 0x4E)) {  // 80095630(c + 8, 0x4E, 1, 0)
        if (yoda && jump && !c.anim.blending && c.anim.time < 18.0f) {  // (DAT_801A919C)
          hop(3.1f);
          goto end;
        }
        ai.x714 -= dt;
        if (ai.x714 <= 0.0f) {
          hovering();
          ai.state = -1;
        }
      }
    } else if (jump && (c.grounded || 0.0f < ai.x6e8)) {
      if (st == -1 || st == 7 || st == 8 || (state_flags(st) & 4)) {
        if (!yoda || (st != 8 && ai.saber == 0 && ai.x7cc != 1)) {
          if (st == 7 || yoda) ai.x7cc = 2;  // (with +0x6BC >= 1: SaberOff / SBD_ArmUp / JgBlastH)
          else if (st == 8) ai.x7cc = 1;     // (with +0x6BC <= 0: SaberOn / SBD_ArmOut / JgBlastD)
          ai.x714 = anim_time(c, 0x4E);      // 80092E18(0, 0, type, 0x4E, 1)
          if (ai.x714 == 0.0f) {
            hovering();
          } else {
            ai.state = 0x17;
            if (yoda) SfxPlayName("Yoda_IntoHover", c.mid);  // 8006DCD4(.., +0x90)
          }
          ai.x780 = 2000000.0f;  // (DAT_801A91A4)
        }
      }
    }
  } else if (yoda && jump && -1.25f < c.vel[1] && ai.x7ce == 0) {  // (DAT_801A9198)
    AnimStateInit(c.anim, -1);  // 80095558(c + 8, -1)
    hop(2.0f);
  } else if (c.grounded) {
    ai.x6e4 = 0.0f;
    if (ai.x7a0 == 0x4F && slot_has(c, 0x50)) {
      ai.x6e4 = anim_time(c, 0x50);
      if (0.0f < ai.x6e4) ai.state = 0x1D;
    } else {
      ai.x6e4 = anim_time(c, 0xC);
      if (0.0f < ai.x6e4) ai.state = 2;
    }
    if (ai.x6e4 <= 0.0f) ai.state = -1;
    else AnimStateInit(c.anim, -1);
    landing_sound(c, 0);  // 800E6208(c, 0)
  }
end:
  if (ai.forced != -1 && !(state_flags(ai.state) & 4) && ai.state != 0xE && ai.state != 0xF) ai.forced = -1;
}

// 800FDA20's test: Yoda's saber away (the plain state after the out-of-hover jump, landing 0x1D, state 7, saber
// in, or +0x7CC 2): the hover jump instead of 800ED648.
bool yoda_hovers(const Creature& c) {
  const CreatureAI& ai = c.ai;
  return (ai.state == 0 && ai.x7a0 == 0x4F) || ai.state == 0x1D || ai.state == 7 || ai.saber == 0 || ai.x7cc == 2;
}

// The callbacks' gravity arguments (800E6638's first): Yoda 0.175 (DAT_80409888) while hovering (+0x7CB 1, or
// state 0x17 in anim 0x4E) with the saber away; type 7 (generic) 0.25 (DAT_80409880) hovering; else 0.
// 8000E318 / 8000E498 / 8000E608: the matrix turned about its own x / y / z axis (rows 0..2; as parts.cpp's).
void own_turn_x(float m[4][4], int a) {
  const double c = NuCos(std::uint32_t(a)), s = NuSin(std::uint32_t(a));
  const float r1[3] = {m[1][0], m[1][1], m[1][2]}, r2[3] = {m[2][0], m[2][1], m[2][2]};
  for (int k = 0; k < 3; ++k) {
    m[2][k] = float(c * double(r2[k]) - double(float(s * double(r1[k]))));
    m[1][k] = float(c * double(r1[k]) + double(float(s * double(r2[k]))));
  }
}
void own_turn_y(float m[4][4], int a) {
  const double c = NuCos(std::uint32_t(a)), s = NuSin(std::uint32_t(a));
  const float r0[3] = {m[0][0], m[0][1], m[0][2]}, r2[3] = {m[2][0], m[2][1], m[2][2]};
  for (int k = 0; k < 3; ++k) {
    m[2][k] = float(s * double(r0[k]) + double(float(c * double(r2[k]))));
    m[0][k] = float(c * double(r0[k]) - double(float(s * double(r2[k]))));
  }
}
void own_turn_z(float m[4][4], int a) {
  const double c = NuCos(std::uint32_t(a)), s = NuSin(std::uint32_t(a));
  const float r0[3] = {m[0][0], m[0][1], m[0][2]}, r1[3] = {m[1][0], m[1][1], m[1][2]};
  for (int k = 0; k < 3; ++k) {
    m[1][k] = float(c * double(r1[k]) - double(float(s * double(r0[k]))));
    m[0][k] = float(c * double(r0[k]) + double(float(s * double(r1[k]))));
  }
}

float pod_hover(const Creature& c);  // (80100478, below)
float gunship_hover(const Creature& c);  // (80100FCC, below)
float control_hover(const Creature& c) {
  const std::uint32_t cb = be32(c.chr->raw + 0x14);
  if (cb == kControlYoda && yoda_hovers(c) &&
      (c.ai.x7cb == 1 || (c.ai.state == 0x17 && anim_time_of(c, 0x4E))))
    return 0.175f;
  if (cb == kControlGeneric && c.type == 7 && c.ai.x7cb == 1) return 0.25f;
  if (cb == kControlGeonosian && c.ai.x7cb == 1) return 0.25f;  // (80101B58: DAT_804098B0, else DAT_801A9948 0)
  if (cb == kControlPod) return pod_hover(c);  // (80100478)
  if (cb == kControlGunship) return gunship_hover(c);  // (80100FCC)
  if (cb == kControlRemote) return c.ai.state == 0x1B ? 0.0f : 0.15f;  // (801026C4: DAT_801A9974 / DAT_804098B4)
  if (cb == kControlKaminoDroid) return c.ai.state == 0x1B ? 0.0f : 0.1f;  // (80101520: DAT_801A9924 / DAT_804098AC)
  if (cb == kControlStap) return 0.1f;  // (80100218: DAT_8040988C; rate 8, DAT_801A97C4)
  return 0.0f;
}

// 801044F0 / 801045E4: the protocol droids' knocked-down (0x48 / 0x49 / 0x4A) and panel (0x4B / 0x4C / 0x4D) anims
// into +0x7A6 by their health +0x7D7 3 / 2 / 1 (else left as it is).
void protocol_down_anim(Creature& c) {
  const int h = c.ai.x7d7;
  if (h == 3) c.ai.x7a6 = 0x48;
  else if (h == 2) c.ai.x7a6 = 0x49;
  else if (h == 1) c.ai.x7a6 = 0x4A;
}
void protocol_panel_anim(Creature& c) {
  const int h = c.ai.x7d7;
  if (h == 3) c.ai.x7a6 = 0x4B;
  else if (h == 2) c.ai.x7a6 = 0x4C;
  else if (h == 1) c.ai.x7a6 = 0x4D;
}

// 800D4FDC(t, c): see CreatureKnockDown in creature.hpp.
void knock_down(Creature& c, float t) {
  CreatureAI& ai = c.ai;
  if (ai.state == 0x1B) return;
  const float keep = ai.x6ac;
  special_cancel(c, 0);  // 800ABA78
  ai_reset(c);           // 800A2F94
  ai.x6ac = keep;
  ai.state = 0x1B;
  ai.x714 = t;
  ai.x7a6 = 0x47;
  if (unsigned(c.type - 0x1D) < 2) protocol_down_anim(c);  // 801044F0
  // (800AC020: sustain = fade = 0, no rumble)
}

// 800FAB34(c, pressed, mask): a droid's panel (R2: mask 0x10). +0x758 counts down. The button in the plain state:
// the panel 800FA8A8 finds (+0x68C) -> facing along its lock spline (+0x1068 = the angle of point 0 -> 1), state
// 0xC with anim 0x1B (+0x7A6) for its length (80092E18); "R2D2_VLA" (types 0x1D / 0x1E: 801045E4's anim and "TC14_VLA");
// +0x758 = 0; a player's hint 0x276 (800CC284(c, 6)) or 0x25E (800CC284(c, 7)) through 800D99C8 / 800D9A60. None:
// a protocol droid player says "TC14_VLN" (every 0.5 s). In state 0xC, while the anim plays (or is missing),
// +0x714 counts down; at 0: the door unlocks (+0x18 bit 8 off) and, unless door_become_normal, opens and stays
// open (80106A30(0, door, 1, 0), | 0x20); a gadget starts (80107A6C(gadget, 0)); state -1 (rumble 0.1, or 0.5
// without a panel: 800AC020 (never rumbles) / 800ABFCC, not ported).
void droid_panel(Creature& c, bool pressed, std::uint32_t mask, float dt) {
  CreatureAI& ai = c.ai;
  if (0.0f < ai.x758) ai.x758 -= dt;
  if (ai.state == 0xC) {
    if (slot_has(c, ai.x7a6) && !anim_time_of(c, ai.x7a6)) return;
    ai.x714 -= dt;
    if (0.0f < ai.x714) {
      if (unsigned(c.type - 0x1D) < 2) protocol_panel_anim(c);  // 801045E4
      return;
    }
    Obstacle* o = ai.x68c;
    const LevelWorld* w = CurrentWorld();
    if (!o) {
      if (ai.pad) CreatureRumble(&c, 0.5f);  // 800ABFCC
    } else {
      if (o->type == 1) {
        o->flags &= ~8u;  // (unlocked)
        if (!(o->flags & 0x4000000u)) {
          if (w) ObstacleOpen(*w, 0.0f, o, 1, 0);  // 80106A30
          o->flags |= 0x20;
        }
      } else if (w) {
        GadgetStart(*w, *o, 0);  // 80107A6C
      }
      // (800AC020: sustain = fade = 0, no rumble)
    }
    if (trace_attacks())
      std::fprintf(stderr, "[attack] creature %p: panel %s done\n", static_cast<void*>(&c), o ? o->name : "(none)");
    ai.state = -1;
    return;
  }
  if (!pressed || ai.state != -1 || mask == 0) return;
  ai.x68c = ObstaclePanelFind(c, mask);  // 800FA8A8
  Obstacle* o = ai.x68c;
  if (!o) {
    if ((c.f20c & 0x1000000u) && unsigned(c.type - 0x1D) < 2 && ai.x758 <= 0.0f) {
      SfxPlayName("TC14_VLN", c.mid);  // 8006DCD4(.., +0x90)
      ai.x758 = 0.5f;  // DAT_801A95A0
    }
    return;
  }
  float p0[3], p1[3];
  o->lock->point(0, p0);
  o->lock->point(1, p1);
  c.yaw_want = std::uint16_t(NuAtan2D(p1[0] - p0[0], p1[2] - p0[2]));  // 8000ABDC
  ai.state = 0xC;
  ai.x714 = anim_time(c, 0x1B);
  ai.x7a6 = 0x1B;
  if (unsigned(c.type - 0x1D) < 2) {
    protocol_panel_anim(c);  // 801045E4
    SfxPlayName("TC14_VLA", c.mid);  // 8006DCD4(.., +0x90)
  } else {
    SfxPlayName("R2D2_VLA", c.mid);  // 8006DCD4(.., +0x90)
  }
  ai.x758 = 0.0f;
  if (c.f20c & 0x1000000u) {
    // The panel hint seen and ended: 0x276 for char flag 0x40 (800CC284(c, 6): 801D63BC), else 0x25E for 0x20 (7).
    const std::uint32_t fl = c.chr ? c.chr->flags() : 0u;
    const int id = (fl & 0x40u) ? 0x276 : (fl & 0x20u) ? 0x25E : -1;
    if (id != -1) {
      HintMarkSeen(id);
      if (HintCurrent() == id) HintHide();
    }
  }
  if (trace_attacks())
    std::fprintf(stderr, "[attack] creature %p: panel %s (%.2f s)\n", static_cast<void*>(&c), o->name, ai.x714);
}

// 800FA340(c, pressed): R2's zap. The button in the plain state on the ground with anim 0x19: +0x678 = the nearest
// creature (8000CD08 under 0.36, DAT_801A9550) ahead of the facing that is active (+0x20C 0x80000), alive, has the
// character flag 0x10, is type 0x5E or has anim 0x47 (types 0x1D / 0x1E also 0x48..0x4A) and is not in state 0x19 /
// 0x1B; state 0x1A, +0x714 = the anim's length, +0x7D2 = 0. In state 0x1A, while 0x19 plays, once (+0x7D2) at its
// event 0 (or at once when that is below 1): effect 2 at the locator info +0xCC (or the centre); rumble 0.1;
// "R2Zap"; with a target, effect 2 at its edge toward R2 (its radius, its centre's height), the flyer "X" (800D5680
// 0.25, 0, 0, white, flags 0x87) and the knock-down for 8 s (800D4FDC). +0x714 counts down to -1.
void r2_zap(Creature& c, bool pressed, float dt) {
  CreatureAI& ai = c.ai;
  const LevelWorld* w = CurrentWorld();
  if (ai.state == 0x1A) {
    const float* t = anim_time_of(c, 0x19);  // 80095630(c + 8, 0x19, 1, 0)
    if (!t) return;
    if (ai.x7d2 == 0) {
      const float e = anim_event(c, 0x19, 0);  // 800956DC
      if (e < 1.0f || e <= *t) ai.x7d2 = 1;  // (DAT_801A953C)
      if (ai.x7d2 != 0) {
        Creature* tg = ai.x678;
        const int loc = std::int8_t(c.chr->info()->raw[0xCC]);
        const float* at = (loc == -1 || !c.drawn) ? c.mid : ai.loc[loc][3];  // (+0x90, or AI +0x1C4 + loc x 0x40)
        if (w) EffectAt(LevelEffects(*w), 2, at);  // 800958F8
        // (800AC020: sustain = fade = 0, no rumble)
        SfxPlayName("R2Zap", c.mid);  // 8006DCD4(.., +0x90)
        if (tg) {
          const std::uint32_t a = NuAtan2D(c.mid[0] - tg->mid[0], c.mid[2] - tg->mid[2]);
          const float p[3] = {NuSin(a) * tg->radius + tg->mid[0], tg->mid[1], NuCos(a) * tg->radius + tg->mid[2]};
          if (w) EffectAt(LevelEffects(*w), 2, p);
          HudFlyerAdd(0.25f, 0.0f, 0.0f, "X", p, nullptr, 0xFF, 0xFF, 0xFF, 0x87);  // (DAT_801A9538, 9544, 9548)
          knock_down(*tg, 8.0f);  // 800D4FDC (DAT_801A954C)
        }
        if (trace_attacks())
          std::fprintf(stderr, "[attack] creature %p: zap at %.2f, target %p\n", static_cast<void*>(&c), *t,
                       static_cast<void*>(tg));
      }
    }
    ai.x714 -= dt;
    if (ai.x714 <= 0.0f) ai.state = -1;
    return;
  }
  if (!pressed || !c.grounded || ai.state != -1 || !slot_has(c, 0x19)) return;
  ai.x678 = nullptr;
  float best = 0.36f;  // DAT_801A9550
  const float fx = NuSin(c.yaw_want), fz = NuCos(c.yaw_want);  // 8000C8BC((0, 0, 1), +0x1068)
  for (int i = 0; i < CreatureCount(); ++i) {
    Creature* o = CreatureAt(i);
    if (!o || o == &c || !(o->f20c & 0x80000u) || o->dead || !(o->chr->flags() & 0x10)) continue;
    if (o->type != 0x5E && !slot_has(*o, 0x47)) continue;
    if (unsigned(o->type - 0x1D) < 2 && !(slot_has(*o, 0x48) && slot_has(*o, 0x49) && slot_has(*o, 0x4A))) continue;
    if (o->ai.state == 0x19 || o->ai.state == 0x1B) continue;
    const float d[3] = {o->mid[0] - c.mid[0], o->mid[1] - c.mid[1], o->mid[2] - c.mid[2]};  // 8000CD08
    const float d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
    if (trace_attacks() && d2 < 4.0f)  // (not in the original)
      std::fprintf(stderr, "[attack]   zap candidate %p type 0x%02X: distance^2 %.3f, ahead %.3f\n",
                   static_cast<void*>(o), o->type, d2, d[0] * fx + d[2] * fz);
    if (d2 < best && 0.0f < d[0] * fx + d[2] * fz) ai.x678 = o, best = d2;
  }
  ai.state = 0x1A;
  ai.x714 = anim_time(c, 0x19);
  ai.x7d2 = 0;
  if (trace_attacks())
    std::fprintf(stderr, "[attack] creature %p: zap starts (%.2f s), target %p\n", static_cast<void*>(&c), ai.x714,
                 static_cast<void*>(ai.x678));
}

}  // namespace

// 8000E318 / 8000E498 for other files.
void MtxTurnX(float m[4][4], int a) { own_turn_x(m, a); }
void MtxTurnY(float m[4][4], int a) { own_turn_y(m, a); }

void CreatureKill(Creature& c, int how) { creature_kill(c, how); }  // 800D3054
const Creature* CreatureDeathCutPlayer() { return g_death_cut_player; }  // DAT_8040B1B8

void CreatureRemove(Creature& c) { creature_remove(c); }  // 800D05E0
int CurrentLevelId();  // main.cpp: DAT_804093AC
namespace {

// DAT_8040B15C: a vent in use (800EB3B8 sets it; level 0x38's 800BFDFC / 800BFF08 clear and recompute it: not
// ported). DAT_8040A728: the end 800EB1F0 last took (0 point 0, 1 point 3).
std::uint8_t g_vent_used = 0;
std::uint8_t g_vent_end = 0;

// 800EB1F0: the nearest teleport (world +0x220) whose special (+0x10) is none, has no animation, or has one
// stopped away from time 1.0; by its centre's (+0x90) distance squared to point 0 and, unless one way, the last
// point, within range= (flag 2) or (2 x radius)^2.
const Teleport* vent_find(const Creature& c) {
  const std::vector<Teleport>& ts = Teleports();
  const float r = c.radius + c.radius;  // (+0xBC)
  const float def = r * r;
  int best = -1;
  float best_d = 1.0e8f;  // DAT_801A8FDC
  for (int i = 0; i < int(ts.size()); ++i) {
    const Teleport& t = ts[std::size_t(i)];
    if (NuSpecialExists(&t.special)) {  // 800130F4
      const NuInstAnim* a = NuSpecialAnim(t.special);  // 8001384C
      if (a && !(!(a->flags & 0x80000000u) && a->time != 1.0f)) continue;  // (DAT_801A8FE0)
    }
    const float lim = (t.flags & 2) ? t.range2 : def;
    for (int end = 0; end < 2; ++end) {
      if (end == 1 && (t.flags & 1)) break;
      float p[3];
      t.spline->point(end == 0 ? 0 : t.spline->count - 1, p);
      const float dx = p[0] - c.mid[0], dy = p[1] - c.mid[1], dz = p[2] - c.mid[2];
      const float d = dx * dx + dy * dy + dz * dz;  // 8000CD08
      if (d < lim && (best == -1 || d < best_d)) {
        g_vent_end = std::uint8_t(end);
        best = i;
        best_d = d;
      }
    }
  }
  return best == -1 ? nullptr : &ts[std::size_t(best)];
}

bool trace_vents() {  // (not in the original)
  static const bool on = std::getenv("LSW_TRACE_VENTS") != nullptr;
  return on;
}

// 800EB3B8(c, pressed): the vents (the boys). In the plain state or 1..4 with a button: on level 0x38 while a
// vent is in use "MenuNoEntry"; else 800EB1F0's vent: state 0x12, +0x7C9 = the end, +0x7CA = 1, +0x714 = anim
// 0x30's length (1 without), the jump sound 800E356C(c, 0), facing (point 3 -> 2 from end 0, 0 -> 1 from end 1),
// velocity 0; a player's hint 0x279 (800D99C8 / 800D99AC / 800D9A60). State 0x12:
// 1: while anim 0x30 plays (or it has none) +0x714 counts down; at 0 stage 2 for 2 s (DAT_80409794) at the end
//    entered (+0x9C = +0x6C), anim reset (80095558(-1)), the camera 800B00B8(0.5, 0, 803E0118);
// 2: the position from the end entered to the other by 1 - +0x714 / 2; at 0 stage 3: +0x714 = anim 0x31's length
//    (1 without), "AnakinOVent", the camera again, anim reset, facing turned 0x8000, the floor 8005A470(0, 5,
//    +0x6C, -1) -> +0x220 taken before the move, and the position's y = floor - +0x101C x +0xB8;
// 3: +0x714 counts down; at 0 the plain state, the landing sound 800E6208(c, 0).
// The velocity is 0 in each stage's step.
void vent_crawl(Creature& c, std::uint32_t pressed, float dt) {
  CreatureAI& ai = c.ai;
  const int st = ai.state;
  if (st == 0x12) {
    g_vent_used = 1;
    const Teleport* t = ai.x628;
    if (!t) return;  // (the original reads through it)
    if (ai.x7ca == 2) {
      float f;
      bool out = false;
      float floor = 2000000.0f;  // (DAT_801A9004)
      ai.x714 -= dt;
      if (0.0f < ai.x714) {
        f = 1.0f - ai.x714 / 2.0f;
      } else {
        ai.x7ca = 3;
        f = 1.0f;
        ai.x714 = slot_has(c, 0x31) ? anim_time(c, 0x31) : 1.0f;  // 80092E18(0, 0, type, 0x31, 1)
        SfxPlayName("AnakinOVent", c.mid);  // 8006DCD4(.., +0x90)
        GameCameraBlend(0.5f, 0.0f);         // 800B00B8(DAT_801A9000, DAT_801A8FFC, 803E0118)
        AnimStateInit(c.anim, -1);  // 80095558(c + 8, -1)
        const std::uint16_t y = std::uint16_t(c.yaw_want - 0x8000);
        c.yaw_want = c.ry = c.yaw = y;
        floor = TerrainFloor(c.pos);  // 8005A470(0, 5, +0x6C, -1)
        c.floor = floor;
        out = true;
      }
      float a[3], b[3];
      t->spline->point(ai.x7c9 ? 3 : 0, a);
      t->spline->point(ai.x7c9 ? 0 : 3, b);
      for (int k = 0; k < 3; ++k) c.pos[k] = (b[k] - a[k]) * f + a[k];
      c.vel[0] = c.vel[1] = c.vel[2] = 0.0f;  // (DAT_801D5964)
      if (out && floor != 2000000.0f) c.pos[1] = floor - c.height * c.scale;
      if (trace_vents())
        std::fprintf(stderr, "[vents] creature %d: crawling %.2f -> (%.3f %.3f %.3f)%s\n", c.index, f, c.pos[0],
                     c.pos[1], c.pos[2], out ? " out" : "");
    } else if (ai.x7ca == 1) {
      if (!slot_has(c, 0x30) || anim_playing(c.anim) == 0x30) {
        ai.x714 -= dt;
        if (ai.x714 <= 0.0f) {
          ai.x7ca = 2;
          ai.x714 = 2.0f;  // DAT_80409794
          t->spline->point(ai.x7c9 ? 3 : 0, c.pos);  // (+0x9C too: not kept)
          c.vel[0] = c.vel[1] = c.vel[2] = 0.0f;
          AnimStateInit(c.anim, -1);
          GameCameraBlend(0.5f, 0.0f);  // 800B00B8(DAT_801A9000, DAT_801A8FFC, 803E0118)
          if (trace_vents()) std::fprintf(stderr, "[vents] creature %d: in\n", c.index);
        }
      }
    } else if (ai.x7ca == 3) {
      ai.x714 -= dt;
      if (ai.x714 <= 0.0f) {
        ai.state = -1;
        landing_sound(c, 0);  // 800E6208(c, 0)
        c.vel[0] = c.vel[1] = c.vel[2] = 0.0f;
        if (trace_vents()) std::fprintf(stderr, "[vents] creature %d: out\n", c.index);
      }
    }
    return;
  }
  if (!pressed || !(st == -1 || (1 <= st && st <= 4))) return;
  if (CurrentLevelId() == 0x38 && g_vent_used) {
    SfxPlayName("MenuNoEntry", nullptr);  // 8006DCD4(.., 0)
    return;
  }
  const Teleport* t = vent_find(c);
  ai.x628 = t;
  if (!t) return;
  g_vent_used = 1;
  if (c.f20c & 0x1000000u) {  // the vent hint seen and ended
    HintMarkSeen(0x279);
    if (HintCurrent() == 0x279) HintHide();
  }
  ai.state = 0x12;
  ai.x7c9 = g_vent_end;
  ai.x7ca = 1;
  ai.x714 = slot_has(c, 0x30) ? anim_left(c, 0x30, 0.0f) : 1.0f;  // 80092E18(0, 0, type, 0x30, 0)
  jump_sound(c, 0);  // 800E356C
  float a[3], b[3];
  t->spline->point(ai.x7c9 ? 0 : 3, a);
  t->spline->point(ai.x7c9 ? 1 : 2, b);
  c.yaw_want = std::uint16_t(NuAtan2D(b[0] - a[0], b[2] - a[2]));  // 8000ABDC
  c.vel[0] = c.vel[1] = c.vel[2] = 0.0f;
  if (trace_vents())
    std::fprintf(stderr, "[vents] creature %d (type 0x%02X): vent %d from end %d, facing 0x%04X, %.2f s (lengths 0x30 %.1f, 0x31 %.1f, 1 %.1f)\n",
                 c.index, c.type, int(t - Teleports().data()), ai.x7c9, c.yaw_want, ai.x714,
                 slot_has(c, 0x30) ? NuAnimLength(*c.slot->data[0x30]) : -1.0f,
                 slot_has(c, 0x31) ? NuAnimLength(*c.slot->data[0x31]) : -1.0f,
                 slot_has(c, 1) ? NuAnimLength(*c.slot->data[1]) : -1.0f);
}

// 800FB364: the droideka's roll. In the plain state on the ground, the stick at the run speed (info +0x18 - 0.1 or
// more) starts the roll (state 0x10); below it, in the fall anim (6), the fold (state 0x11). Rolling ("DDekaRoll"
// every frame), once anim 4 plays unblended and the stick is let go: anim reset, then on the ground with anim 0x27
// the fold for its length ("DDekaFold"), else the plain state. Folding counts +0x714 down to the plain state.
void deka_roll(Creature& c, float dt) {
  CreatureAI& ai = c.ai;
  if (ai.state == 0x11) {
    ai.x714 -= dt;
    if (ai.x714 <= 0.0f) ai.state = -1;  // (DAT_801A95D0)
    return;
  }
  auto fold = [&] {
    ai.state = 0x11;
    ai.x714 = anim_time(c, 0x27);  // 80092E18(0, 0, type, 0x27, 1)
    SfxPlayName("DDekaFold", c.mid);  // 8006DCD4(.., +0x90)
  };
  if (ai.state == 0x10) {
    SfxPlayName("DDekaRoll", c.mid);  // 8006DCD4(.., +0x90)
    if (c.anim.cur == 4 && !c.anim.blending && ai.pad->speed == 0.0f) {
      AnimStateInit(c.anim, -1);  // 80095558(c + 8, -1)
      if (!c.grounded || !slot_has(c, 0x27)) ai.state = -1;
      else fold();
    }
  } else if (ai.state == -1 && c.grounded) {
    if (ai.pad->speed < bef32(c.chr->info()->raw + 0x18) - 0.1f) {  // (DAT_801A95D4)
      if (anim_playing(c.anim) == 6) fold();  // 800956C0
    } else {
      ai.state = 0x10;
    }
  }
}

// 800FB548: the droideka's shield (+0x6AC) toward 1 (with hits left +0x7D6, on the ground or +0x6E8 > 0, not in anim
// 4 / 0x27 / 6, not rolling, folding or knocked down 0x1B), else toward 0, at 5 a second; "DDekaShOn" as it
// leaves 0 or 1.
void deka_shield(Creature& c, float dt) {
  CreatureAI& ai = c.ai;
  float target = 0.0f;  // (DAT_801A95E4)
  if (ai.x7d6 != 0) {
    const int a = anim_playing(c.anim);  // 800956C0
    if ((c.grounded || 0.0f < ai.x6e8) && a != 4 && a != 0x27 && a != 6 && ai.state != 0x10 && ai.state != 0x11 &&
        ai.state != 0x1B)
      target = 1.0f;  // (DAT_801A95E8)
  }
  const float was = ai.x6ac;
  if (target < was) {
    ai.x6ac = was - dt * 5.0f;  // (DAT_801A95EC)
    if (ai.x6ac < target) ai.x6ac = target;
  } else if (was < target) {
    ai.x6ac = dt * 5.0f + was;
    if (target < ai.x6ac) ai.x6ac = target;
  }
  if ((was == 0.0f && 0.0f < ai.x6ac) || (was == 1.0f && ai.x6ac < 1.0f)) SfxPlayName("DDekaShOn", c.mid);  // 8006DCD4(.., +0x90)
  // LSW_TRACE_DEKA (not in the original): each droideka's state / anim / shield changes.
  static const bool trace = std::getenv("LSW_TRACE_DEKA") != nullptr;
  if (trace && (was != ai.x6ac ? (ai.x6ac == 0.0f || ai.x6ac == 1.0f) : false))
    std::fprintf(stderr, "[deka] creature %d: shield %.0f (state %d anim %d)\n", c.index, ai.x6ac, ai.state,
                 anim_playing(c.anim));
}

// The droideka trace's per-frame part (not in the original): state / anim changes with the stick speed.
void trace_deka(const Creature& c) {
  static const bool trace = std::getenv("LSW_TRACE_DEKA") != nullptr;
  if (!trace) return;
  static int last_state[64], last_anim[64];
  static bool init = false;
  if (!init) {
    for (int k = 0; k < 64; ++k) last_state[k] = last_anim[k] = -99;
    init = true;
  }
  const int k = c.index & 63, st = c.ai.state, an = anim_playing(c.anim);
  if (st == last_state[k] && an == last_anim[k]) return;
  last_state[k] = st, last_anim[k] = an;
  const std::uint8_t* info = c.chr->info()->raw;
  std::fprintf(stderr, "[deka] creature %d type 0x%02X (player %d): state %d anim %d speed %.2f pos (%.2f %.2f %.2f) "
               "shield %.2f (info speeds %.2f %.2f %.2f)\n",
               c.index, c.type, c.player, st, an, c.ai.pad ? c.ai.pad->speed : -1.0f, c.pos[0], c.pos[1], c.pos[2],
               c.ai.x6ac, bef32(info + 0x10), bef32(info + 0x14), bef32(info + 0x18));
}

// The control callbacks (char +0x14) control_force ports.
bool control_ported(std::uint32_t cb) {
  return cb == kControlJedi || cb == kControlGeneric || cb == kControlYoda || cb == kControlDroid ||
         cb == kControlGungan || cb == kControlR2 || cb == kControlProtocol || cb == kControlGonk || cb == kControlBoy ||
         cb == kControlDeka || cb == kControlPK || cb == kControlPod || cb == kControlWalker ||
         cb == kControlPalpatine || cb == kControlGeonosian ||
         cb == kControlKaminoan || cb == kControlGunship || cb == kControlJumbo || cb == kControlHailFire ||
         cb == kControlWa7 || cb == kControlDexter || cb == kControlRemote ||
         cb == kControlKaminoDroid || cb == kControlStap || cb == kControlSuperDroid || cb == kControlKaadu ||
         cb == kControlFalumpaset || cb == kControlFighter;
}

// 800F77A4 (every control callback's shared step): the Force push-back. In state 0x28, +0x714 counts down by
// the frame time (DAT_80408E9C) to 0; once it is 0 and the creature is outside radius + 0.2 (DAT_801A9430) of
// the source (or there is none), back to -1 with +0x6E8 = 0. Otherwise (any other state), a creature other
// than the source inside radius - 0.2 is caught: its special part undone (800ABA78), the AI reset (800A2F94),
// state 0x28 for at least 0.5 (DAT_801A9434). Distances between the centres (+0x90), squared (8000CD08; no
// source: 1000000, DAT_801A9428). In state 0x28 the mover faces the source and backs off (800E8B1C), the state's
// flags give the fall anim, and the gravity hovers at 0.2.
void force_back_step(Creature& c, float dt) {
  CreatureAI& ai = c.ai;
  const Creature* src = g_force_back;
  float d2 = 1000000.0f;
  if (src) d2 = dist2(c.mid, src->mid);
  const float r = g_force_back_r;
  if (ai.state == 0x28) {
    if (0.0f < ai.x714) {
      ai.x714 -= dt;  // (DAT_80408E9C, the frame time)
      if (ai.x714 < 0.0f) ai.x714 = 0.0f;
    }
    const bool outside = !src || (r + 0.2f) * (r + 0.2f) < d2;
    if (outside && ai.x714 <= 0.0f) {
      ai.state = -1;
      ai.x6e8 = 0.0f;
    }
  } else if (src && &c != src && d2 < (r - 0.2f) * (r - 0.2f)) {
    special_cancel(c, 0);  // 800ABA78 -> 801261FC(c, 0)
    ai_reset(c);           // 800A2F94
    ai.state = 0x28;
    ai.x714 = 0.5f;
    // LSW_TRACE_FORCE_BACK (not in the original): each creature caught.
    static const bool trace = std::getenv("LSW_TRACE_FORCE_BACK") != nullptr;
    if (trace)
      std::fprintf(stderr, "[force back] type 0x%02X caught at %.2f from type 0x%02X (radius %.2f)\n", c.type,
                   std::sqrt(d2), src->type, r);
  }
}

}  // namespace

// 8010BA24 (from 800F9374 for a creature whose +0x7E1 isn't -1: the slam's landing sets it, 800A76AC clears it every
// frame): the slam's blast, 800BA2E8(0.6, 0.4 (DAT_801AA148 / 14C), 800ED36C's ground point, c, +0x7E1, 800B836C);
// then for type 0xF (R2-D2) on a type-1 flagged surface (+0x287) above that point (+0x224 > its y): a splash, effect
// 0xB of the world's table (8009595C) at (x, +0x224, z), "FS_WaterJump" at +0x90, rumble 0.5 (DAT_801AA150) and
// 800AC058(pad, 1).
void CreatureSlamBlast(Creature& c) {
  float at[3];
  slam_points(c, at, nullptr);  // 800ED36C(c, at, 0)
  ExplosionAdd(0.6f, 0.4f, at, &c, std::int8_t(c.ai.x7e1), ExplosionSlam, 0);
  if (c.type == 0xF && c.flagged_type == 1 && double(at[1]) < double(c.flagged)) {
    const float q[3] = {at[0], c.flagged, at[2]};
    if (const LevelWorld* w = CurrentWorld()) EffectAt(LevelEffects(*w), 0xB, q);  // 8009595C(.., world +0x1B8, 0xB)
    SfxPlayName("FS_WaterJump", c.mid);  // 8006DCD4 (s_FS_WaterJump_801AA118)
    CreatureRumble(&c, 0.5f);           // 800ABFCC
    shot_rumble(c, 1);                  // 800AC058(pad, 1)
  }
}
float g_rejoin_t = 0.0f;  // DAT_804099B0
extern int g_creature_frames;
namespace {
bool trace_big_jump() {  // LSW_TRACE_BIGJUMP (not in the original)
  static const bool t = std::getenv("LSW_TRACE_BIGJUMP") != nullptr;
  return t;
}

// 800EFB08 (800A76AC after the control callback, characters without char flag 0x4000000): the big jump (state 0x24,
// started by 800EF8F4). +0x1E8 = 0. Phase 1 (+0x7DB): +0x714 += dt; while below +0x718 the
// position is the straight line start -> end at f = +0x714 / +0x718 raised by 2 sin(f x 0x8000) x info +0x48 x +0xF30,
// the velocity (pos - +0x9C) x 1 / dt. At its end: with the fall anim (6: no flight anim) the state ends (-1); else the
// landing: the anim reset (80095558(-1)), +0x7A0 0x14 -> turned round (never: 800EF8F4 sets -1), phase 2, anim 0x15 /
// 0xC / 8 (the first the slot has) for its time (80092E18 mode 1; 0 -> 1.0), +0x714 = 0; a boss (+0xF24 & 2) or a
// slam (+0xF28 0x4000): the camera shake 800AFFD8(-0.3, 803E0118) and 800E6208(c, 3), else 800E6208(c, 0); the rumble
// 800AC0C0(0.6, 0); velocity 0; start = the position; a slam's blast 800ED36C + 800BA2E8(2.0, 0.4, .., +0x7E1,
// 800B836C) (blasts.cpp ExplosionSlam). Phase 2: +0x714 += dt, at +0x718 -1. While still in a state, +0x440 |= 0x20 (no reader found).
void big_jump_step(Creature& c, float dt) {
  CreatureAI& ai = c.ai;
  if (ai.state != 0x24) return;
  c.x1e8 = 0.0f;  // DAT_801A91B0
  if (ai.x7db == 2) {
    ai.x714 += dt;  // DAT_80408E9C
    if (ai.x718 <= ai.x714) ai.state = -1;
  } else if (ai.x7db == 1) {
    ai.x714 += dt;
    if (ai.x714 < ai.x718) {
      const float f = ai.x714 / ai.x718;
      for (int k = 0; k < 3; ++k) c.pos[k] = (ai.x5f8[k] - ai.x5ec[k]) * f + ai.x5ec[k];
      const float up = NuSin(std::uint32_t(int(f * 32768.0f))) * bef32(c.chr->info()->raw + 0x48);  // DAT_801A91C8
      c.pos[1] = (up + up) * c.xf30 + c.pos[1];
      for (int k = 0; k < 3; ++k) c.vel[k] = (c.pos[k] - c.prev_pos[k]) * (1.0f / dt);  // 8000EDF8, 8000CA1C
    } else if (ai.x7a6 == 6) {
      ai.state = -1;
    } else {
      AnimStateInit(c.anim, -1);  // 80095558(c + 8, -1)
      if (ai.x7a0 == 0x14) {
        c.yaw = std::uint16_t(c.yaw - 0x8000);
        c.yaw_want = std::uint16_t(c.yaw_want - 0x8000);
        c.ry = std::uint16_t(c.ry - 0x8000);
      }
      ai.x7db = 2;
      ai.x7a6 = slot_has(c, 0x15) ? 0x15 : slot_has(c, 0xC) ? 0xC : 8;
      ai.x718 = anim_time(c, ai.x7a6);
      if (ai.x718 == 0.0f) ai.x718 = 1.0f;  // DAT_801A91B4
      ai.x714 = 0.0f;
      if (!(c.f24 & 2u) && !(c.f28 & 0x4000u)) {
        landing_sound(c, 0);  // 800E6208
      } else {
        GameCameraShake(-0.3f, 0, nullptr);  // 800AFFD8 (DAT_801A91B8, 800EFB08)
        landing_sound(c, 3);  // 800E6208
      }
      PlayersRumble(0.6f);  // 800AC0C0 (DAT_801A91BC)
      c.vel[0] = c.vel[1] = c.vel[2] = 0.0f;
      std::memcpy(ai.x5ec, c.pos, sizeof ai.x5ec);
      if (c.f28 & 0x4000u) {
        float at[3];
        slam_points(c, at, nullptr);                                       // 800ED36C(c, at, 0)
        ExplosionAdd(2.0f, 0.4f, at, &c, std::int8_t(ai.x7e1), ExplosionSlam, 0);  // 800BA2E8 (DAT_801A91C0 / C4)
      }
      if (trace_big_jump())
        std::fprintf(stderr, "[bigjump] frame %d: creature %d lands at (%.2f %.2f %.2f), anim 0x%X for %.2f s\n",
                     g_creature_frames, c.index, c.pos[0],
                     c.pos[1], c.pos[2], ai.x7a6, ai.x718);
    }
  }
  if (ai.state != -1) c.x440 |= 0x20u;
}

// 800D01C4(r, p, plane): the plane test. q = p (r == 0, DAT_801A4FB8) or p + r x normal; true when (q - centre) . normal
// <= 0 (outside: the normals point into the view).
bool plane_out(const float p[3], int plane, float r) {
  const float* pl = CameraViewPlane(plane);
  float q[3] = {p[0], p[1], p[2]};
  if (r != 0.0f) q[0] += pl[3] * r, q[1] += pl[4] * r, q[2] += pl[5] * r;
  return !(0.0f < (q[2] - pl[2]) * pl[5] + (q[0] - pl[0]) * pl[3] + (q[1] - pl[1]) * pl[4]);
}

// 800A616C: the rail camera's (mode 6) view keeping. For the top (3, 803E8340), right (2, 8328), left (1, 8310) and
// bottom (4, 8358) planes in turn, when the centre (+0x90) is outside (800D01C4, r 0): n = the rail's forward 803E8388
// turned about y (8000C8BC) by 0x6000 / 0xA000 / 0x2000 / 0xE000; v = vel + n (n . -vel) + n x info +0x18 x 5
// (DAT_8019FC54) (x / z kept), the count + 1. With a count: the push (+0x210 / +0x218) = the LAST such v x (1 / count)
// (not a sum: the earlier hits are overwritten).
void keep_on_rail(Creature& c) {
  const float speed = info_f(c, 0x18) * 5.0f;
  const float* dir = CameraRailDir();
  static const int planes[4] = {3, 2, 1, 4};
  static const std::uint32_t turns[4] = {0x6000, 0xA000, 0x2000, 0xE000};
  float count = 0.0f, rx = 0.0f, rz = 0.0f;
  int hits = 0;  // (the trace's)
  for (int i = 0; i < 4; ++i) {
    if (!plane_out(c.mid, planes[i], 0.0f)) continue;
    float n[3] = {dir[0], dir[1], dir[2]};
    rot_y(n, std::uint16_t(turns[i]));
    const float d = n[2] * -c.vel[2] + n[0] * -c.vel[0] + n[1] * -c.vel[1];
    rx = n[0] * speed + n[0] * d + c.vel[0];
    rz = n[2] * speed + n[2] * d + c.vel[2];
    count = float(count + 1.0f);
    hits |= 1 << planes[i];
  }
  if (0.0f < count) {
    c.push[1] = rz * float(1.0 / count);
    c.push[0] = rx * float(1.0 / count);
    static const bool trace = std::getenv("LSW_TRACE_VIEW_KEEP") != nullptr;  // (not in the original)
    if (trace)
      std::fprintf(stderr, "[keep] rail: player %d at (%.2f %.2f %.2f): planes 0x%02X push (%.2f %.2f)\n", c.player, c.mid[0],
                   c.mid[1], c.mid[2], hits, c.push[0], c.push[1]);
  }
}

// 800A647C (800D197C, each creature after its sock record copy): the view keeps a player in. AI +0x770 = 0 first
// (the old value kept). Nothing more with DAT_80409118, in a vehicle area (DAT_8040AFB8) except level 0x4C, for
// non-players, the dead, AI +0x7D5, without +0xF28 0x100 (drawn once), in states 0x12 / 0x14 / 0x24, during a camera
// cut (DAT_8040AFA8) or a menu (800B2ED4). Level 0x4C runs 800A616C instead, only in camera mode 6 (803E028C, the
// rail), and nothing else. With two players, both must be players without
// AI +0x7D5. Then the velocity's x / z (+0x78 / +0x80) are taken; for each plane hit, v = v - n (v . n) + n x info
// +0x14 (the velocity's own along the normal replaced by the walk speed into the view; y left out of the result):
// - the centre (+0x90) behind the near plane (0, 803E82F8);
// - within the radius (+0x1EC) of the right side (2, 8328), else of the left (1, 8310);
// - below the bottom (4, 8358) -> the far plane's normal (5), or the near's (0) when 803E01EC (the camera matrix's
//   [2][2]) <= 0; else above the top (3, 8340) -> the near's, or the far's when [2][2] <= 0.
// With any: the push (+0x210 / +0x218) = the result, AI +0x770 = old + dt; else AI +0x770 = 0.
void keep_in_view(Creature& c, float dt) {
  const float held = c.ai.x770;
  c.ai.x770 = 0.0f;
  if (MapIntroActive()) return;  // DAT_80409118
  const LevelWorld* w = CurrentWorld();
  if (!w) return;
  if (AreaFlag1() && w->level != 0x4C) return;  // (DAT_8040AFB8)
  if (!(c.f20c & 0x1000000u) || c.dead || c.ai.x7d5 != 0 || !(c.f28 & 0x100u)) return;
  if (c.ai.state == 0x12 || c.ai.state == 0x14 || c.ai.state == 0x24) return;
  if (GameCameraCut() != 0 || MenuCurrent() != -1) return;
  if (w->level == 0x4C) {
    if (GameCameraMode() == 6) keep_on_rail(c);  // (DAT_803E028C)
    return;
  }
  for (int i = 0; i < 2; ++i) {
    Creature* o = g_players[1 - i];
    if (&c == g_players[i] && o && (!(o->f20c & 0x1000000u) || o->ai.x7d5 != 0)) return;
  }
  const float walk = info_f(c, 0x14);
  float vx = c.vel[0], vz = c.vel[2];
  bool any = false;
  int hits = 0;  // (the trace's)
  auto slide = [&](int plane) {
    hits |= 1 << plane;
    const float* n = CameraViewPlane(plane) + 3;
    const float d = n[2] * -c.vel[2] + n[0] * -c.vel[0] + n[1] * -c.vel[1];
    vx = n[0] * walk + n[0] * d + c.vel[0];
    vz = n[2] * walk + n[2] * d + c.vel[2];
    any = true;
  };
  if (plane_out(c.mid, 0, 0.0f)) slide(0);
  if (plane_out(c.mid, 2, -c.box_r)) slide(2);  // (+0x1EC)
  else if (plane_out(c.mid, 1, -c.box_r)) slide(1);
  const float fwd = GameCamera().mtx[2][2];  // (DAT_803E01EC)
  int pick = -1;
  if (plane_out(c.mid, 4, 0.0f)) pick = fwd <= 0.0f ? 0 : 5;
  else if (plane_out(c.mid, 3, 0.0f)) pick = fwd <= 0.0f ? 5 : 0;
  if (pick != -1) slide(pick);
  static const bool trace = std::getenv("LSW_TRACE_VIEW_KEEP") != nullptr;  // (not in the original)
  if (any) {
    c.push[0] = vx, c.push[1] = vz;
    c.ai.x770 = held + dt;
    if (trace)
      std::fprintf(stderr, "[keep] player %d at (%.2f %.2f %.2f): planes 0x%02X push (%.2f %.2f), held %.2f\n", c.player, c.mid[0],
                   c.mid[1], c.mid[2], hits, vx, vz, c.ai.x770);
  }
}

void script_to_base(Creature& c);       // 800AB98C (below)
bool swap_roles(Creature& a, Creature& b);  // 800EC68C (below)

// DAT_804099B0 (g_rejoin_t, defined before this namespace): the rejoin timer (2 s, DAT_804099A8, after a drop;
// 0.01 to rejoin at once; counted down in 8009F224).

// -1 <= x, y <= 1 (DAT_801A50C8 / 801A50B8).
bool within1(const Creature& c) {
  return -1.0f <= c.ai.scr[0] && c.ai.scr[0] <= 1.0f && -1.0f <= c.ai.scr[1] && c.ai.scr[1] <= 1.0f;
}

// -lim < x, y < lim (DAT_801A50BC / 801A50C0, DAT_8019EB00 / EB04: 0.85).
bool on_screen(const Creature& c, float lim) {
  return -lim < c.ai.scr[0] && c.ai.scr[0] < lim && -lim < c.ai.scr[1] && c.ai.scr[1] < lim;
}

// 801040CC / 80104054 (a vehicle area's player dropping out / joining): with the slot's anim 0x31 / 0x30, state 0x2A /
// 0x29 for that anim's whole length (+0x714 = 80092E18(0, 0, type, anim, 1): DAT_801A9A5C / 9A58 0) and the anim
// state reset (80095558(c + 8, -1)). The gunship's callbacks play the anim (801048A8) and count the state out
// (80100FCC). Without the anim, nothing.
void vehicle_leave(Creature& c, int state, int anim) {
  if (!slot_has(c, anim)) return;
  c.ai.state = std::int8_t(state);
  c.ai.x714 = anim_time(c, anim);
  AnimStateInit(c.anim, -1);
  static const bool trace = std::getenv("LSW_TRACE_JOIN") != nullptr;  // (not in the original)
  if (trace) {
    const CharAnim& r = *c.slot->anims[anim];
    std::fprintf(stderr, "[join] creature %d type 0x%X: state 0x%X, anim 0x%X for %.3f s (length %.2f, rate %.2f, +0x10 %.3f)%s",
                 c.index, c.type, state, anim, c.ai.x714, NuAnimLength(*c.slot->data[anim]), r.f[2], r.f[1], "\n");
  }
}

// 800D1840(slot, menu): the player of that slot drops out: +0x20C 0x1000000 cleared, 800AB98C (script to Base), (the
// vehicle area, DAT_8040AFB8: 801040CC), DAT_8040AFBC[slot] = +0x1085 (+0x1084 when dead), a camera blend 1 s (0.5 there;
// 800B00B8), with menu 800A1C18 (the pause closed: the pause menu's drop-out), and when the line from the eye (803E01F4) to the other slot's
// player's centre is blocked (80059C44) the camera reset (800AFF58).
void drop_out(int slot, bool menu = false) {
  Creature* c = g_players[slot];
  if (!c) return;
  c->f20c &= ~0x1000000u;
  script_to_base(*c);
  if (AreaFlag1()) vehicle_leave(*c, 0x2A, 0x31);  // 801040CC
  g_drop_hp[slot] = c->dead ? c->x1084 : c->x1085;
  GameCameraBlend(AreaFlag1() ? 0.5f : 1.0f, 0.0f);  // (DAT_801A509C / 801A50A4, 801A50A0)
  if (menu) PauseClose();  // 800A1C18
  if (Creature* o = g_players[slot == 0 ? 1 : 0]) {
    const float* eye = GameCamera().mtx[3];
    const float from[3] = {eye[0], eye[1], eye[2]};
    float move[3] = {o->mid[0] - eye[0], o->mid[1] - eye[1], o->mid[2] - eye[2]};
    if (TerrainLineCheck(from, move, nullptr))
      if (const LevelWorld* w = CurrentWorld()) GameCameraReset(*w);
  }
  static const bool trace = std::getenv("LSW_TRACE_JOIN") != nullptr;  // (not in the original)
  if (trace) std::fprintf(stderr, "[join] player %d drops out (hp %d kept)\n", slot, g_drop_hp[slot]);
}

bool trace_bump() {  // (not in the original)
  static const bool t = std::getenv("LSW_TRACE_BUMP") != nullptr;
  return t;
}

// 8009083C(a, b): two creatures at the same spot last frame (+0xA8 x / z) with no move (+0x84 / +0x8C 0): a random
// direction u = (int)(8000C038() x 65536) & 0xFFFF (DAT_8019DE4C). One heavy (+0x20C 0x40000000), the other not: the
// other goes (sin u, cos u) x 4 (DAT_8019DE50); else a goes 2 (sin u, cos u), b the opposite. Velocities (+0x78 / +0x80)
// and pushes (+0x210 / +0x218) both written.
void bump_split(Creature& a, Creature& b) {
  const std::uint32_t u = std::uint32_t(int(ScriptRand01() * 65536.0f)) & 0xFFFFu;
  const bool ha = (a.f20c & 0x40000000u) != 0, hb = (b.f20c & 0x40000000u) != 0;
  if (ha != hb) {
    Creature& m = ha ? b : a;  // (the one that moves)
    Creature& s = ha ? a : b;
    m.vel[0] = float(NuSin(u)) * 4.0f;
    const float z = float(NuCos(u)) * 4.0f;
    m.push[1] = z, m.push[0] = m.vel[0], m.vel[2] = z;
    s.push[0] = s.vel[0], s.push[1] = s.vel[2];
    return;
  }
  const float s = float(NuSin(u));
  a.vel[0] = s + s;
  const float c = float(NuCos(u));
  a.vel[2] = c + c;
  a.push[0] = a.vel[0], a.push[1] = a.vel[2];
  b.vel[0] = -a.vel[0], b.push[0] = -a.vel[0];
  b.push[1] = -a.vel[2], b.vel[2] = -a.vel[2];
}

// The weights by mass (+0xB4): k1 = 2 a / (a + b) (b's share of a's change), k2 = 2 - k1; 1 / 1 with no mass.
void bump_weights(const Creature& a, const Creature& b, float& k1, float& k2) {
  const float m = a.mass + b.mass;
  k1 = k2 = 1.0f;  // DAT_8019DE5C
  if (0.0f < m) {
    const float f = a.mass / m;
    k1 = f + f;
    k2 = 2.0f - k1;  // DAT_8019DE58
  }
}

// The overlap bits: true when either already had the other's (overlapping last frame too); both get them now.
bool bump_mark(Creature& a, Creature& b) {
  const bool was = (a.touching & b.own_bit) != 0 || (b.touching & a.own_bit) != 0;
  a.touching |= b.own_bit;
  b.touching |= a.own_bit;
  return was;
}

// 8009098C(a, b): the plain pair callback (x / z). Either with +0x208 0x80 does nothing; both at the same spot with no
// move -> 8009083C.
// - Still overlapping: a separating move. The pair's average move (+0x84 / +0x8C x 0.5), its length clamped to
//   0.333..0.666 (DAT_80408DDC / DE0) x 3 / 2.1 (DAT_8019DE64 / 68) along the unit line between last frame's centres
//   (+0xA8 / +0xB0): a = average - that, b = average + that; one heavy: only the other moves, by twice that.
// - First contact: each one's move projected on the line (unit move . line x its length) is exchanged by the weights:
//   a += (B - A) k2, b += (A - B) k1 (fused); one heavy: only the other changes, by twice that.
// Both write +0x210 / +0x218 = their new +0x78 / +0x80.
void bump_plain(Creature& a, Creature& b) {
  const bool was = bump_mark(a, b);
  float k1, k2;
  bump_weights(a, b, k1, k2);
  if ((a.f208 & 0x80u) || (b.f208 & 0x80u)) return;
  const float* pa = a.prev_mid;
  const float* pb = b.prev_mid;
  if (pa[0] == pb[0] && pa[2] == pb[2] && a.v84[0] == 0.0f && a.v84[2] == 0.0f && b.v84[0] == 0.0f &&
      b.v84[2] == 0.0f) {
    bump_split(a, b);
    return;
  }
  const bool ha = (a.f20c & 0x40000000u) != 0, hb = (b.f20c & 0x40000000u) != 0;
  if (was) {
    const float avx = (a.v84[0] + b.v84[0]) * 0.5f, avz = (a.v84[2] + b.v84[2]) * 0.5f;  // DAT_8019DE60
    if (pa[0] == pb[0] && pa[2] == pb[2]) return;
    float nx = pb[0] - pa[0], nz = pb[2] - pa[2];
    const float inv = float(gc::fn_8000ED58(1.0, gc::fn_8000ECA4(std::fmaf(nx, nx, nz * nz))));  // DAT_8019DE5C
    nx *= inv, nz *= inv;
    float s = float(gc::fn_8000ECA4(std::fmaf(avx, avx, avz * avz)));
    if (s < 0.333f) s = 0.333f;       // DAT_80408DDC
    else if (0.666f < s) s = 0.666f;  // DAT_80408DE0
    s *= 3.0f / 2.1f;
    const float ex = nx * s, ez = nz * s;
    if (ha && !hb) {
      b.vel[0] = avx + (ex + ex), b.vel[2] = avz + (ez + ez);
    } else if (!ha && hb) {
      a.vel[0] = avx - (ex + ex), a.vel[2] = avz - (ez + ez);
    } else {
      a.vel[0] = avx - ex, a.vel[2] = avz - ez;
      b.vel[0] = avx + ex, b.vel[2] = avz + ez;
    }
  } else {
    float nx = pb[0] - pa[0], nz = pb[2] - pa[2];
    const float l = float(gc::fn_8000ECA4(std::fmaf(nx, nx, nz * nz)));
    float inv = l == 0.0f ? 0.0f : 1.0f / l;
    nx *= inv, nz *= inv;
    const float la = float(gc::fn_8000ECA4(std::fmaf(a.v84[0], a.v84[0], a.v84[2] * a.v84[2])));
    inv = la == 0.0f ? 0.0f : 1.0f / la;
    const float ax = a.v84[0] * inv, az = a.v84[2] * inv;
    const float lb = float(gc::fn_8000ECA4(std::fmaf(b.v84[0], b.v84[0], b.v84[2] * b.v84[2])));
    inv = lb == 0.0f ? 0.0f : 1.0f / lb;
    const float bx = b.v84[0] * inv, bz = b.v84[2] * inv;
    const float fa = std::fmaf(ax, nx, az * nz) * la;
    const float Az = nz * fa, Ax = nx * fa;
    const float fb = std::fmaf(bx, nx, bz * nz) * lb;
    const float Bz = nz * fb, Bx = nx * fb;
    if (ha && !hb) {
      const float dx = (Ax - Bx) * k1, dz = (Az - Bz) * k1;
      b.vel[0] = b.vel[0] + (dx + dx), b.vel[2] = b.vel[2] + (dz + dz);
    } else if (!ha && hb) {
      const float dx = (Bx - Ax) * k2, dz = (Bz - Az) * k2;
      a.vel[0] = a.vel[0] + (dx + dx), a.vel[2] = a.vel[2] + (dz + dz);
    } else {
      a.vel[0] = std::fmaf(Bx - Ax, k2, a.vel[0]), a.vel[2] = std::fmaf(Bz - Az, k2, a.vel[2]);
      b.vel[0] = std::fmaf(Ax - Bx, k1, b.vel[0]), b.vel[2] = std::fmaf(Az - Bz, k1, b.vel[2]);
    }
  }
  a.push[0] = a.vel[0], a.push[1] = a.vel[2];
  b.push[0] = b.vel[0], b.push[1] = b.vel[2];
}

// 8000CB74 on a 3-vector (0 below the length threshold 8018EF44 = 0).
void bump_unit(float v[3]) {
  const double l = gc::fn_8000ECA4(double(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
  double s = 0.0;
  if (s < l) s = float(1.0 / l);
  for (int k = 0; k < 3; ++k) v[k] = float(double(v[k]) * s);
}

// 800902C0(a, b): the same in 3D (level flag 0x20), on +0x78..+0x80 itself, no pushes written and no 8009083C.
// Still overlapping: av = the average velocity, a = av - n, b = av + n (one heavy: only the other, once), n = the unit
// line x clamp(|av|) x 3 / 2.1. First contact: the projections exchanged as in 2D (NuVecDot, fused adds).
void bump_3d(Creature& a, Creature& b) {
  const bool was = bump_mark(a, b);
  float k1, k2;
  bump_weights(a, b, k1, k2);
  if ((a.f208 & 0x80u) || (b.f208 & 0x80u)) return;
  const bool ha = (a.f20c & 0x40000000u) != 0, hb = (b.f20c & 0x40000000u) != 0;
  const float* pa = a.prev_mid;
  const float* pb = b.prev_mid;
  float n[3] = {pb[0] - pa[0], pb[1] - pa[1], pb[2] - pa[2]};  // 8000EDF8
  if (was) {
    const float av[3] = {(a.vel[0] + b.vel[0]) * 0.5f, (a.vel[1] + b.vel[1]) * 0.5f, (a.vel[2] + b.vel[2]) * 0.5f};
    if (pa[0] == pb[0] && pa[1] == pb[1] && pa[2] == pb[2]) return;
    bump_unit(n);
    float s = float(gc::fn_8000ECA4(std::fmaf(av[2], av[2], std::fmaf(av[0], av[0], av[1] * av[1]))));
    if (s < 0.333f) s = 0.333f;
    else if (0.666f < s) s = 0.666f;
    const double k = s * (3.0f / 2.1f);
    for (int i = 0; i < 3; ++i) n[i] = float(double(n[i]) * k);  // 8000CA1C
    for (int i = 0; i < 3; ++i) {
      if (ha && !hb) b.vel[i] = av[i] + n[i];
      else if (!ha && hb) a.vel[i] = av[i] - n[i];
      else a.vel[i] = av[i] - n[i], b.vel[i] = av[i] + n[i];
    }
    return;
  }
  bump_unit(n);
  const float la = float(gc::fn_8000ECA4(std::fmaf(a.vel[2], a.vel[2], std::fmaf(a.vel[0], a.vel[0], a.vel[1] * a.vel[1]))));
  float inv = la == 0.0f ? 0.0f : 1.0f / la;
  const float ua[3] = {a.vel[0] * inv, a.vel[1] * inv, a.vel[2] * inv};
  const float lb = float(gc::fn_8000ECA4(std::fmaf(b.vel[2], b.vel[2], std::fmaf(b.vel[0], b.vel[0], b.vel[1] * b.vel[1]))));
  inv = lb == 0.0f ? 0.0f : 1.0f / lb;
  const float ub[3] = {b.vel[0] * inv, b.vel[1] * inv, b.vel[2] * inv};
  const float fa = float(ua[2] * n[2] + ua[0] * n[0] + ua[1] * n[1]) * la;  // 8000CA78
  const float fb = float(ub[2] * n[2] + ub[0] * n[0] + ub[1] * n[1]) * lb;
  const float A[3] = {n[0] * fa, n[1] * fa, n[2] * fa}, B[3] = {n[0] * fb, n[1] * fb, n[2] * fb};
  for (int i = 0; i < 3; ++i) {
    if (ha && !hb) {
      const float d = (A[i] - B[i]) * k1;
      b.vel[i] = b.vel[i] + (d + d);
    } else if (!ha && hb) {
      const float d = (B[i] - A[i]) * k2;
      a.vel[i] = a.vel[i] + (d + d);
    } else {
      a.vel[i] = std::fmaf(B[i] - A[i], k2, a.vel[i]);
      b.vel[i] = std::fmaf(A[i] - B[i], k1, b.vel[i]);
    }
  }
}

// 80104144(c, hurt, 1): hurt -> 800D407C(0, c, 1); the rumble 800D4EC8(0.7 (DAT_801A9A60), c); AI +0x708 x 0.5
// (DAT_801A9A64), at least 0.333 (DAT_80409890).
void pod_bump(Creature& c, bool hurt) {
  if (hurt) CreatureTakeHit(nullptr, c, 1);
  CreatureRumble(&c, 0.7f);
  c.ai.x708 *= 0.5f;
  if (c.ai.x708 < 0.333f) c.ai.x708 = 0.333f;
}

// 800D28A0(a, b): area 3's pair callback (the pods; +0x0 is the creature itself). Still overlapping: each player
// (+0x20C 0x1000000) rumbles for GameRand / 65536 x 0.7 s (DAT_801A50E0 / E4). First contact: each player gets the
// sustain 0.1 (DAT_801A50D4, 800AC020) and 80104144 against the other: with the other's +0xF28 0x400 it is hurt and
// the other dies (800D3054(other, 2)), else only the slow-down.
void bump_pods(Creature& a, Creature& b) {
  if (bump_mark(a, b)) {
    for (Creature* c : {&a, &b})
      if (c->f20c & 0x1000000u) CreatureRumble(c, float(int(GameRand())) * 1.5259022e-05f * 0.7f);
    return;
  }
  for (int i = 0; i < 2; ++i) {
    Creature& c = i ? b : a;
    Creature& o = i ? a : b;
    if (!(c.f20c & 0x1000000u)) continue;
    CreatureRumbleSustain(&c, 0.1f);
    if (o.f28 & 0x400u) {
      pod_bump(c, true);
      CreatureKill(o, 2);
    } else {
      pod_bump(c, false);
    }
  }
}

// 800D2AF0 (800D197C after the creature loops): the creatures that bump each other. Not in area 10. The list: in use
// (+0x20C 0x80080000), drawn (+0x28C), not dead (+0x28F), placed over a frame ago (+0x107D > 1), not in state 0x24 with
// AI +0x7DB 1, not AI +0x7B0 0x4000000 (up to 64, with copies of their boxes +0x188 / +0x194). Then 80090FB0 over every
// pair (a = the earlier, b = the later): +0x298 linking either to the other (no writer but 800A3650's 0: never), or
// boxes apart -> both lose the other's bit from +0x200 (no longer touching); else when the centres (+0x90, the y
// difference scaled by (ra + rb) / (ha + hb) unless both boxes are round, +0x1EC / +0x1F0) are within ra + rb (fused
// sum dy^2 + dx^2 + dz^2), the callback: area 3 800D28A0, level flag 0x20 800902C0, else 8009098C.
void creatures_bump() {
  const LevelWorld* w = CurrentWorld();
  if (!w || w->area == 10) return;
  Creature* list[0x40];
  float lo[0x40][3], hi[0x40][3];
  int n = 0;
  for (int i = 0; i < CreatureCount() && n < 0x40; ++i) {
    Creature& c = g_creatures[i];
    if ((c.f20c & 0x80080000u) != 0x80080000u || !c.drawn || c.dead || c.age <= 1) continue;
    if (c.ai.state == 0x24 && c.ai.x7db == 1) continue;
    if (c.ai.x7b0 & 0x4000000u) continue;
    std::memcpy(lo[n], c.box_min, sizeof lo[n]);
    std::memcpy(hi[n], c.box_max, sizeof hi[n]);
    list[n++] = &c;
  }
  void (*cb)(Creature&, Creature&) = w->area == 3 ? bump_pods : (w->flags & 0x20u) ? bump_3d : bump_plain;
  for (int i = 1; i < n; ++i) {
    for (int j = 0; j < i; ++j) {
      Creature& a = *list[j];
      Creature& b = *list[i];
      bool apart = hi[i][0] < lo[j][0] || hi[j][0] < lo[i][0] || hi[i][2] < lo[j][2] || hi[j][2] < lo[i][2] ||
                   hi[i][1] < lo[j][1] || hi[j][1] < lo[i][1];
      if (!apart) {
        const float dx = b.mid[0] - a.mid[0], dz = b.mid[2] - a.mid[2];
        float dy = b.mid[1] - a.mid[1];
        if (a.box_r != a.box_h || b.box_r != b.box_h) dy *= (a.box_r + b.box_r) / (a.box_h + b.box_h);
        const float rr = a.box_r + b.box_r;
        apart = rr * rr <= std::fmaf(dz, dz, std::fmaf(dx, dx, dy * dy));
      }
      if (apart) {
        a.touching &= ~b.own_bit;
        b.touching &= ~a.own_bit;
        continue;
      }
      if (trace_bump())
        std::fprintf(stderr, "[bump] %d (type 0x%X) and %d (type 0x%X)%s\n", a.index, a.type, b.index, b.type,
                     ((a.touching & b.own_bit) || (b.touching & a.own_bit)) ? " (still)" : " (first contact)");
      cb(a, b);
    }
  }
}

// 800D197C after 800D2AF0: the drop-out pick. Not in a vehicle area (DAT_8040AFB8), a minicut (DAT_8040AFAC), a camera cut
// (DAT_8040AFA8), DAT_80409118, menus 0x16 / 0x17, or level 0x7B with a library menu (80078F68). For slots 0 / 1 with a
// creature alive, AI +0x7D5 0, not state 0x24:
// - not dropped (+0xF28 0x20 clear): picked when both slots are players and it has been held in by the view for 2 s
//   (AI +0x770, 800A647C) or is not drawn with its centre off the screen (AI +0x5E0 / +0x5E4 outside -1..1);
// - dropped, off the inner screen (outside -0.85..0.85): with AI +0x770 < 2, drawn or within -1..1, and +0xF24 & 0xC
//   0: DAT_804099B0 = 0.01 (DAT_801A50CC: rejoin now);
// - dropped, inside it: +0xF28 0x20 cleared on every player.
// The last slot picked: DAT_804099B0 = 2 (DAT_804099A8), 800D1840(slot, 0), +0xF28 |= 0x20.
void drop_out_pick() {
  if (AreaFlag1()) return;  // (DAT_8040AFB8)
  if (MinicutActive() || GameCameraCut() != 0 || MapIntroActive()) return;  // (DAT_80409118)
  const int menu = MenuCurrent();
  if (menu == 0x16 || menu == 0x17) return;
  const LevelWorld* w = CurrentWorld();
  if (w && w->level == 0x7B && MenuIsLibrary()) return;  // 80078F68
  // The screen positions: 80023E9C(AI +0x5E0, +0x90, 1, 0), each creature at the end of its update.
  for (int i = 0; i < g_count; ++i)
    if (live(g_creatures[i])) GameCameraProject(g_creatures[i].mid, g_creatures[i].ai.scr);
  int pick = -1;
  for (int i = 0; i < 2; ++i) {
    Creature* c = g_players[i];
    if (!c || c->dead || c->ai.x7d5 != 0 || c->ai.state == 0x24) continue;
    if (!(c->f28 & 0x20u)) {
      const bool both = g_players[0] && (g_players[0]->f20c & 0x1000000u) && g_players[1] &&
                        (g_players[1]->f20c & 0x1000000u);
      if (both && (2.0f <= c->ai.x770 || (!c->drawn && !within1(*c))))
        pick = i;
    } else if (!on_screen(*c, 0.85f)) {
      if (c->ai.x770 < 2.0f && (c->drawn || within1(*c)) && !(c->f24 & 0xCu)) g_rejoin_t = 0.01f;
    } else {
      for (Creature* p : g_players)
        if (p) p->f28 &= ~0x20u;
    }
  }
  if (pick != -1) {
    g_rejoin_t = 2.0f;
    drop_out(pick);
    g_players[pick]->f28 |= 0x20u;
  }
}

bool pad_lost_ok(int i);
bool pause_start(int i, Creature* c);

// 8009F224. (First, with DAT_80408C48 and DAT_80408BF0 (the memory card gone; their writers are not ported: 0): with no
// requests, no wipe, no cut and not the hub's intro, the pause opened for the first player in, or 80075D00(0x3F3) over
// a game menu.) Then, with no pause and no menu: DAT_804099B0 counts down; on reaching 0 with a player flagged +0xF28
// 0x20, "rejoin now" (bVar5). Then per pad i (8009ED84 >= 1 read) and slot i's creature c (not with DAT_80409118 or in
// the hub's intro, area 0x15 with 803E028C == 5: the first modelled):
// - not read: 8009F0B8(i) for a player with no camera cut (the pause for a removed pad: never in this build);
// - (pad 0 in the attract demo (DAT_80408EF8, DAT_80408EEC): 80039CAC (empty) on A / a dead player: no writer;)
// - joining: when its Start was pressed (record +8 0x4000, no camera cut), the timer runs, or rejoin now, with no
//   pause, no menu and c not a player:
//   - outside a vehicle area (DAT_8040AFB8), a minicut, the arrival camera (DAT_8040AFA8 2) and +0xF24 & 0xC, not states
//     0x2A / 0x24: c itself when drawn and on the inner screen (-0.85..0.85, DAT_8019EB00 / EB04) or rejoin now, and
//     (rejoin now, +0x285 != 0, or AI +0x7CB 1 for types 7 / 0xF / 0x43);
//   - in a vehicle area: c itself, with no other test;
//   - else another character (slots 2..7) drawn, on the inner screen, with +0x285 or the hover rule, by 800EC9B8 (c's
//     role swapped to it, the player bits left off).
//   The one found: +0x20C |= 0x1000000, AI +0x6F8 = 2, +0x764 = 1, the rumble stopped (80044FD4), the HUD clock DAT_8040AFA0 = 0, +0x1085 = DAT_8040AFBC[i] (800ABCAC; not level 0x72), 80126F7C, +0xF20 = 0, +0xF28 &= ~0xC0,
//   a camera blend 1 s unless the arrival camera (in a vehicle area 80104054 instead), +0xF28 |= 0x100000, "SwChar",
//   DAT_804099B0 = 0, rejoin now off. None: DAT_804099B0 = 2 when it was 0 (and not rejoin now); with Start pressed
//   +0xF28 |= 0x20;
// - the pause's Start (pause_start), unless a pad joined or opened the pause earlier this frame (bVar6 is not reset
//   between the pads).
void players_join(const int pads[2], float dt) {
  bool now = false;
  bool done = false;  // bVar6
  if (!PauseActive() && MenuCurrent() == -1 && 0.0f < g_rejoin_t) {
    g_rejoin_t -= dt;
    if (g_rejoin_t < 0.0f) {
      g_rejoin_t = 0.0f;
      for (Creature* p : g_players)
        if (p && (p->f28 & 0x20u)) now = true;
    }
  }
  const LevelWorld* w = CurrentWorld();
  static const bool trace = std::getenv("LSW_TRACE_JOIN") != nullptr;  // (not in the original)
  auto fit = [](const Creature& c) {
    return !AreaFlag1() && !MinicutActive() && GameCameraCut() != 2 && !(c.f24 & 0xCu) && c.ai.state != 0x2A && c.ai.state != 0x24;
  };
  auto stands = [](const Creature& c) {
    return c.grounded != 0 || (c.ai.x7cb == 1 && (c.type == 7 || c.type == 0xF || c.type == 0x43));
  };
  for (int i = 0; i < 2; ++i) {
    Creature* c = g_players[i];
    if (MapIntroActive()) continue;  // DAT_80409118
    if (pads[i] < 1) {
      if (c && (c->f20c & 0x1000000u) && GameCameraCut() == 0 && pad_lost_ok(i)) PauseOpen(i);  // 8009F0B8
      continue;
    }
    const bool start = (GamePadRecord(i).pressed & 0x4000u) && GameCameraCut() == 0;
    if (trace && (GamePadRecord(i).pressed & 0x4000u))
      std::fprintf(stderr, "[join] pad %d Start: cut %d, creature %p (playing %d), pause %d, menu %d, area flag %d%s", i,
                   GameCameraCut(), static_cast<void*>(c), c ? int((c->f20c >> 24) & 1) : -1, int(PauseActive()),
                   MenuCurrent(), int(AreaFlag1()), "\n");
    if ((start || 0.0f < g_rejoin_t || now) && c && !PauseActive() && MenuCurrent() == -1 &&
        !(c->f20c & 0x1000000u)) {
      Creature* who = nullptr;
      // (A vehicle area: c itself, unchecked (LAB_8009F680). The port took it as "another character" before.)
      if (AreaFlag1() || (fit(*c) && ((c->drawn && on_screen(*c, 0.85f)) || now) && (now || stands(*c)))) who = c;
      if (!who) {
        for (int k = 2; k < 8 && !who; ++k) {
          Creature* o = g_players[k];
          if (!o) continue;
          if (!fit(*o) || !o->drawn || !stands(*o) || !on_screen(*o, 0.85f)) continue;
          Creature* t = CreatureTagSwap(*c, o);  // 800EC9B8
          if (!t) continue;
          who = t;
        }
      }
      if (who) {
        who->f20c |= 0x1000000u;
        who->ai.x6f8 = 2.0f;  // (DAT_8019EB08)
        who->ai.x764 = 1.0f;  // (DAT_8040902C)
        NuPadRumbleStopAll();  // 80044FD4
        HudBlinkReset();      // DAT_8040AFA0 = 0
        if (!w || w->level != 0x72) {  // 800ABCAC
          who->x1085 = g_drop_hp[i];
          if (std::uint8_t(who->x1084) < std::uint8_t(who->x1085)) who->x1085 = who->x1084;
        }
        ForceCreatureReset(*who);  // 80126F7C
        who->xf20 = 0.0f;
        who->f28 &= ~0xC0u;
        if (AreaFlag1()) vehicle_leave(*who, 0x29, 0x30);  // 80104054
        else if (GameCameraCut() != 2) GameCameraBlend(1.0f, 0.0f);  // (DAT_8019EB0C)
        who->f28 |= 0x100000u;
        SfxPlayName("SwChar", who->mid);  // 8006DCD4
        g_rejoin_t = 0.0f;
        now = false;
        done = true;
        if (trace) std::fprintf(stderr, "[join] pad %d joins as creature %d (type %d, hp %d)\n", i, who->index, who->type, who->x1085);
      } else {
        if (g_rejoin_t == 0.0f && !now) g_rejoin_t = 2.0f;
        if (GamePadRecord(i).pressed & 0x4000u) c->f28 |= 0x20u;
      }
    }
    if (!done) done = pause_start(i, c);
  }
}

// 8009F0B8's tests after the caller's (a removed pad, 800A1B50(i, 1): false in this build): no pause, no requests, no
// wipe (-0.1, DAT_8019EAEC), DAT_80408EA8 / 80409118 0, no camera cut, not the hub's intro, the area record without
// flag 4, the level without flag 0x1000, no menu, no minicut (or 8011EAA8: always 0) and no cut stream wait (AFB4).
bool pad_lost_ok(int i) {
  if (PauseActive() || !GamePadRemoved(i, 1)) return false;
  if (GameNextMode() != -1 || GameNextLevel() != -1 || WipeValue() != -0.1f || GameCameraCut() != 0) return false;
  if (MapIntroActive()) return false;  // DAT_80409118
  const LevelWorld* w = CurrentWorld();
  if (!w) return false;
  if (w->area != -1 && (AreaFlags(w->area) & 4)) return false;
  if (w->entry && (w->entry->flags() & 0x1000)) return false;
  return MenuCurrent() == -1 && !MinicutActive() && !MinicutWaiting();
}

// 8009F224's Start (LAB_8009F900): for c a player, not in state 0x29 (or with no creature in the slot: nothing), with
// the Nu pad's Start (+0x64 0x4000), no requests, no wipe, no DAT_80408EA8, the mode clock above 0 (DAT_803E04A8) and
// not the titles (0x7C):
// - no pause: opened (8009EC80) when there is no menu, no cut stream wait (AFB4), no minicut (or 8011EAA8: always 0),
//   no camera cut, no other screen (DAT_80408BE0 0, BE8 / BE4 not above 0: no writers ported) and a frame drawn
//   since the mode start (DAT_8040AFC4 > 0);
// - the pause up: closed by its player (DAT_80408F98, or anyone with -1): 800A1C18's steps, then the options'
//   DAT_8040AFC8 / AFCC, effects and music volumes (800B9DC8, 800B9D44(803E029C)) = OptionsApply.
// True when the pause opened.
bool pause_start(int i, Creature* c) {
  if (!c || !(c->f20c & 0x1000000u) || c->ai.state == 0x29) return false;
  const GamePad& g = GamePadRecord(i);
  if (!g.pad || !(g.pad->pressed & 0x4000u)) return false;
  const LevelWorld* w = CurrentWorld();
  if (GameNextMode() != -1 || GameNextLevel() != -1 || WipeValue() != -0.1f) return false;
  if (!(0.0f < g_mode_time) || (w && w->level == kLevelTitles)) return false;
  if (!PauseActive()) {
    if (MenuCurrent() != -1 || MinicutWaiting() || MinicutActive() || GameCameraCut() != 0) return false;
    if (!(0 < g_creature_frames)) return false;
    PauseOpen(i);  // 8009EC80
    return true;
  }
  if (PausePlayer() == -1 || i == PausePlayer()) {
    PauseClose();
    OptionsApply();
  }
  return false;
}

// The swap trails (803FFE2C, one per player slot 0 / 1, 0x38 bytes): +0 the creature swapped from, +4 .. +0x24 the
// three streams' last points, +0x28 .. +0x30 their heights (fractions of the box), +0x34 the timer (0.5 = none).
struct SwapTrail {
  Creature* from = nullptr;
  float pt[3][3] = {};
  float h[3] = {};
  float t = 0.5f;  // (DAT_80409798)
};
SwapTrail g_swap_trail[2];

void swap_mode_start() { g_swap_trail[0].t = g_swap_trail[1].t = 0.5f; }  // 8010403C

// 800EC1C8(from, to): to's slot's trail starts at from: timer 0 (DAT_801A9038), three heights 0.4 + 0.4 x
// GameRand() / 65535 (DAT_801A904C, 801A9048), each stream's point = from's (+0x90 x, +0x18C + (+0x198 - +0x18C) x
// h, +0x98 z).
void swap_trail_start(Creature& from, const Creature& to) {
  if (to.player < 0 || to.player > 1) return;
  SwapTrail& r = g_swap_trail[to.player];
  r.from = &from;
  r.t = 0.0f;
  for (int k = 0; k < 3; ++k) {
    r.h[k] = float(int(GameRand())) * 1.5259022e-05f * 0.4f + 0.4f;
    r.pt[k][0] = from.mid[0];
    r.pt[k][2] = from.mid[2];
    r.pt[k][1] = (from.box_max[1] - from.box_min[1]) * r.h[k] + from.box_min[1];
  }
}

// 800EC2F4: per player slot 0 / 1 with a player (else timer 0.5): while the timer is below 0.5 it grows by dt (past
// 0.5: 0.5). f = timer / 0.5; three streams from the old creature to the player at their heights, f taken through
// (in turn, each from the last: the original reuses the register) stream 0 f, stream 1 sin(f x 0x4000), stream 2
// 1 - sin(f x 0x4000 + 0x4000) (DAT_801A9050); stream 1's height + sin(f x 0x10000) x 0.005 (801A9058 / 905C), stream
// 2's + cos(f x 0x8000) x 0.01 (801A9060 / 9064). 800957E0(180, dt) sparkles (effect 0x25 / 0x26, 800959D4 one each)
// spread from the stream's last point to its new one (1 / n apart, the last at the new point), then the point kept.
void swap_trails(float dt) {
  const LevelWorld* w = CurrentWorld();
  for (int i = 0; i < 2; ++i) {
    SwapTrail& r = g_swap_trail[i];
    Creature* p = g_players[i];
    if (!p) {
      r.t = 0.5f;
      continue;
    }
    if (!(r.t < 0.5f)) continue;
    r.t += dt;
    if (0.5f < r.t) {
      r.t = 0.5f;
      continue;
    }
    if (!r.from) continue;
    const Creature& a = *r.from;
    double f = double(r.t / 0.5f);
    for (int k = 0; k < 3; ++k) {
      if (k == 1) f = NuSin(std::uint32_t(int(f * 16384.0)));
      else if (k == 2) f = float(1.0 - NuSin(std::uint32_t(int(f * 16384.0 + 16384.0))));
      const float hk = r.h[k];
      const double ya = double((a.box_max[1] - a.box_min[1]) * hk + a.box_min[1]);
      const float yb = (p->box_max[1] - p->box_min[1]) * hk + p->box_min[1];
      const float x = float(double(p->mid[0] - a.mid[0]) * f + double(a.mid[0]));
      float y = float(double(float(double(yb) - ya)) * f + ya);
      const float z = float(double(p->mid[2] - a.mid[2]) * f + double(a.mid[2]));
      if (k == 1) y = float(double(NuSin(std::uint32_t(int(f * 65536.0)))) * 0.005 + double(y));
      else if (k == 2) y = float(double(NuCos(std::uint32_t(int(f * 32768.0)))) * 0.01 + double(y));
      const int n = EffectCountPerFrame(180.0f, dt);  // 800957E0 (DAT_801A9068)
      if (0 < n && w) {
        float step = 0.0f, at = 1.0f;  // (DAT_801A9078, 801A9054)
        if (1 < n) step = at = 1.0f / float(n);
        for (int m = 0; m < n; ++m) {
          const float q[3] = {(x - r.pt[k][0]) * at + r.pt[k][0], (y - r.pt[k][1]) * at + r.pt[k][1],
                              (z - r.pt[k][2]) * at + r.pt[k][2]};
          at += step;
          EffectTrail(LevelEffects(*w), i == 0 ? 0x25 : 0x26, q, 1, 0, 0);  // 800959D4(world +0x1B8, ..)
        }
      }
      r.pt[k][0] = x, r.pt[k][1] = y, r.pt[k][2] = z;
      static const bool trace = std::getenv("LSW_TRACE_SWAP") != nullptr;  // (not in the original)
      if (trace && k == 0)
        std::fprintf(stderr, "[swap] trail %d t %.3f: %d sparkles to (%.2f %.2f %.2f)\n", i, r.t, n, x, y, z);
    }
  }
}

// 800AB98C: a creature's script context back to its script's Base (8007ECB8(aisys, +0x2A0, +0x2A0, 0, 0, 0, 0,
// script, script +0x38)), +0x2D8 (the context's depth) = 0. Nothing without a script.
void script_to_base(Creature& c) {
  Script* sc = c.script.first;
  if (!sc) return;
  AIScriptSet(AISys(), &c.script, c.script, nullptr, nullptr, nullptr, false, sc, sc->base);
  c.script.depth = 0;
}

// The two-player swap request (DAT_8040979C / A0 / A4 / A8: 80102BE0 asks, 800D197C's tail swaps).
Creature* g_swap_req[2] = {};
float g_swap_req_t = 0.0f;
bool g_swap_req_both = false;

// 800EC68C(a, b): a gives its player role to b. False only with DAT_8040B238 (only ever 0). Exchanged: the pad records
// (AI +0x61C), +0x20C 0x1000000, AI +0x140 / +0x144 / +0x148 (the studs, their scale and coin), the player slots
// (+0x284), AI +0x81C (the Force timer tables), +0x208 bits 0x46F8, +0xEF4. Then 800AB98C(a); both: AI +0x764 = 1
// (DAT_8040902C), +0xF28 |= 0x100000; AI +0x6F8 a 0, b 2 (the blink); the rumble 0.1 on b's pad (800AC020: never
// rumbles). Each with a slot is 801D5338[slot] (and +0x1084 = 4 unless level 0x72), else +0x1084 = info +0xC2. b's
// +0x1085 = a's old one, at most b's +0x1084, at least 1 when that isn't 0. a's +0x1085: level 0x72 or a player: b's
// old one; else types 0x1D / 0x1E AI +0x7D7, others +0x1084. 80126F7C(b); b: +0xF28 &= ~0xC0, +0xF20 = 0, AI +0x754 =
// 0.5 (DAT_80409798). A pending request from a (DAT_8040979C) not to b is dropped.
// 800EC9B8(c, o): o, if in use (+0x20C 0x80080000), not c, alive (+0x28F 0), not a player (+0x20C 0x1000000) and
// not untaggable (+0xF24 8), else the first such of the 8 slots; none = 0. Then 800EC68C swaps c's role with it
// (0 = failed) and the two exchange their player bit (+0x20C 0x1000000).
Creature* tag_swap_impl(Creature& c, Creature* o) {
  auto ok = [&](Creature* x) {
    return x && (x->f20c & 0x80080000u) == 0x80080000u && x != &c && !x->dead && !(x->f20c & 0x1000000u) &&
           !(x->f24 & 8u);
  };
  Creature* t = ok(o) ? o : nullptr;
  if (!t)
    for (Creature* x : g_players)
      if (ok(x)) { t = x; break; }
  if (!t) return nullptr;
  const std::uint32_t bc = c.f20c & 0x1000000u, bt = t->f20c & 0x1000000u;
  if (!swap_roles(c, *t)) return nullptr;  // 800EC68C
  t->f20c = (t->f20c & ~0x1000000u) | bc;
  c.f20c = (c.f20c & ~0x1000000u) | bt;
  return t;
}

bool swap_roles(Creature& a, Creature& b) {
  std::swap(a.ai.pad, b.ai.pad);
  const std::uint32_t pa = a.f20c & 0x1000000u, pb = b.f20c & 0x1000000u;
  a.f20c = (a.f20c & ~0x1000000u) | pb;
  b.f20c = (b.f20c & ~0x1000000u) | pa;
  const std::int8_t hp_a = a.x1085, hp_b = b.x1085;
  std::swap(a.ai.x140, b.ai.x140);
  std::swap(a.ai.x144, b.ai.x144);
  std::swap(a.ai.x148, b.ai.x148);
  std::swap(a.player, b.player);
  std::swap(a.ai.force_timers, b.ai.force_timers);
  const std::uint32_t fa = a.f208;
  a.f208 = (a.f208 & 0xFFFFB907u) | (b.f208 & 0x46F8u);
  b.f208 = (b.f208 & 0xFFFFB907u) | (fa & 0x46F8u);
  std::swap(a.xef4, b.xef4);
  script_to_base(a);  // 800AB98C
  a.ai.x6f8 = 0.0f, a.ai.x764 = 1.0f, a.f28 |= 0x100000u;
  b.ai.x6f8 = 2.0f, b.ai.x764 = 1.0f, b.f28 |= 0x100000u;
  const int level = CurrentLevelId();
  auto max_hp = [&](Creature& c) {
    if (c.player == -1) c.x1084 = std::int8_t(c.chr->info()->raw[0xC2]);
    else {
      g_players[c.player] = &c;
      if (level != 0x72) c.x1084 = 4;
    }
  };
  max_hp(a);
  max_hp(b);
  b.x1085 = hp_a;
  if (std::uint8_t(b.x1084) < hp_a) b.x1085 = b.x1084;
  if (b.x1085 == 0 && b.x1084 != 0) b.x1085 = 1;
  if (level == 0x72 || (a.f20c & 0x1000000u)) a.x1085 = hp_b;
  else if (std::uint16_t(a.type - 0x1D) < 2) a.x1085 = std::int8_t(a.ai.x7d7);
  else a.x1085 = a.x1084;
  ForceCreatureReset(b);  // 80126F7C
  b.f28 &= ~0xC0u;
  b.xf20 = 0.0f;
  b.ai.x754 = 0.5f;
  if (&a == g_swap_req[0] && &b != g_swap_req[1]) {
    g_swap_req_t = 0.0f, g_swap_req_both = false;
    g_swap_req[0] = g_swap_req[1] = nullptr;
  }
  static const bool trace = std::getenv("LSW_TRACE_SWAP") != nullptr;  // (not in the original)
  if (trace)
    std::fprintf(stderr, "[swap] %d (type %d) -> %d (type %d): slot %d, hp %d / %d\n", a.index, a.type, b.index, b.type,
                 b.player, b.x1085, b.x1084);
  return true;
}

// The swap's common part (80102BE0 / 800D197C): "SwChar" at the first's centre, a camera blend of 0.5 (800B00B8),
// 800AB428(0, player 1's type, player 2's type).
void swap_effects(const Creature& at) {
  SfxPlayName("SwChar", at.mid);  // 8006DCD4
  GameCameraBlend(0.5f, 0.0f);    // 800B00B8(DAT_801A99C8, DAT_801A99B4)
  const LevelWorld* w = CurrentWorld();
  CharPickPlayers(false, g_players[0] ? g_players[0]->type : -1, g_players[1] ? g_players[1]->type : -1,
                  w && w->entry ? w->entry->flags() : 0u);  // 800AB428
}

bool swap_ok(const Creature* c) {
  return c && (c->f20c & 0x80080000u) == 0x80080000u && !c->dead && !(c->f24 & 8u);
}

// 800D197C's tail: the two-player swap. No both-asked flag: nothing while DAT_804097A4 <= 0; while it stays >= 0
// after - dt and both creatures are fit (in use, alive, not +0xF24 8) it counts down; else the request is dropped.
// Both asked: the two fit and different -> 800EC68C(a, b), the effects, 800EC1C8 both ways, both AI +0x6F8 = 2
// (DAT_801A50C4). Then the request is cleared.
void two_player_swap(float dt) {
  if (!g_swap_req_both) {
    if (g_swap_req_t <= 0.0f) return;
    if (0.0f <= g_swap_req_t - dt && g_swap_req[0] && g_swap_req[1] && swap_ok(g_swap_req[0]) && swap_ok(g_swap_req[1])) {
      g_swap_req_t -= dt;
      return;
    }
  } else if (Creature *a = g_swap_req[0], *b = g_swap_req[1]; a && b && a != b && swap_ok(a) && swap_ok(b) &&
                                                               swap_roles(*a, *b)) {
    swap_effects(*a);
    swap_trail_start(*a, *b);
    swap_trail_start(*b, *a);
    a->ai.x6f8 = b->ai.x6f8 = 2.0f;
  }
  g_swap_req_both = false;
  g_swap_req_t = 0.0f;
  g_swap_req[0] = g_swap_req[1] = nullptr;
}

// 80102BE0 (from 800A76AC each frame, before the creature's callback). +0x7E0 = -1, then 6 at the end unless in
// state 7 / 8 / 0x11. For a creature with a player slot (+0x284 != -1):
// - The swap (+0x7E4 = -1 first): a player (+0x20C 0x1000000), alive, not +0x20C 0x800000, AI +0x754 <= 0, not the
//   vehicle area (DAT_8040AFB8), the pad's pressed 0x10, and DAT_8040B238 0 (only ever written 0; else AI +0x6F8 = 2
//   and +0x764 = DAT_8040902C). In a state with flag 4 (801DE6D5) or none: the nearest creature in use (+0x20C
//   0x80080000), not this one, alive, not +0xF24 8, within 0.7 (squared 0.49, DAT_801A99C0) and in front (the offset
//   self - other turned by -+0x27E has z < 0). On level 0x7B (DAT_804093AC) any creature (DAT_80409430, DAT_8040B058),
//   else only the 8 players (801D5338, and not type 0x7F) -> +0x7E4 = its slot. Then if either isn't a player:
//   800EC68C(self, other) and on success "SwChar", a camera blend 0.5 (800B00B8), 800AB428(0, p1 type, p2 type),
//   800EC1C8(self, other) (the trail). Two players: the request DAT_8040979C / A0 (other, self)
//   with DAT_804097A4 = 1, or DAT_804097A8 = 1 when the other asked for this one within that second (read by 800D197C's
//   two-player swap).
// - The marker: no two-player demo, no wipe (DAT_80408F00 == -0.1), a player, and either +0xF28 0x40 (hidden from the
//   camera for 0.5 s, 800AD23C) or AI +0x6F8 > 0 and (>= 2 or fmod(+0x6F8, 0.4) >= 0.2) (the blink after a switch):
//   two HUD flyers (800D5680, flags 0x87, scale 2 x DAT_804094D8 = 0.32, no move) at (+0x90 x, +0x198 + 0.1, +0x90 z):
//   the character's icon (its table entry's +0x3E) at depth offset 0.001 (0.003 for player 1), then the back 0xC9
//   (player 0) / 0xC8 at 0.002 (0.004).
void player_marker(Creature& c) {
  c.ai.x7e0 = -1;
  if (c.player != -1) {
    c.ai.x7e4 = -1;
    if ((c.f20c & 0x1000000u) && !c.dead && !(c.f20c & 0x800000u) && c.ai.x754 <= 0.0f && !AreaFlag1() &&
        c.ai.pad && (c.ai.pad->pressed & 0x10u)) {
      Creature* self = nullptr;
      Creature* other = nullptr;
      if (c.ai.state == -1 || (state_flags(c.ai.state) & 4)) {
        float best = 3.4028235e38f;
        auto take = [&](Creature* o) {
          if (!o || (o->f20c & 0x80080000u) != 0x80080000u || o == &c || o->dead || (o->f24 & 8u)) return false;
          float d[3] = {c.pos[0] - o->pos[0], c.pos[1] - o->pos[1], c.pos[2] - o->pos[2]};
          const float dd = d[2] * d[2] + d[0] * d[0] + d[1] * d[1];
          if (!(dd < best) || !(dd < 0.49f)) return false;
          const std::uint16_t a = std::uint16_t(0u - c.ry);  // (+0x27E)
          const float z = d[2] * NuCos(a) - d[0] * NuSin(a);  // (8000C8BC)
          if (!(z < 0.0f)) return false;
          best = dd;
          return true;
        };
        if (CurrentLevelId() == 0x7B) {
          self = &c;
          for (int i = 0; i < CreatureCount(); ++i)
            if (take(CreatureAt(i))) other = CreatureAt(i);
        } else {
          int slot = -1;
          for (int i = 0; i < 8; ++i) {
            Creature* o = g_players[i];
            if (o && o->type == 0x7F) continue;
            if (take(o)) slot = i;
          }
          c.ai.x7e4 = std::int8_t(slot);
          if (slot >= 0) other = g_players[slot], self = &c;
        }
      }
      if (self && other) {
        if (!(self->f20c & 0x1000000u) || !(other->f20c & 0x1000000u)) {
          if (swap_roles(*self, *other)) {  // 800EC68C
            swap_effects(*self);
            swap_trail_start(*self, *other);  // 800EC1C8
          }
        } else if (g_swap_req_t <= 0.0f || g_swap_req[0] != self || g_swap_req[1] != other) {
          g_swap_req_t = 1.0f, g_swap_req[0] = other, g_swap_req[1] = self;  // (DAT_801A99C4)
        } else {
          g_swap_req_both = true;
        }
      }
    }
    const float h = c.ai.x6f8;
    const bool blink = 0.0f < h && (2.0f <= h || 0.2f <= h - float(int(h / 0.4f)) * 0.4f);  // 8000B2C4
    if (!AreaFlag1() && WipeValue() == -0.1f && (c.f20c & 0x1000000u) && ((c.f28 & 0x40u) || blink)) {  // (DAT_8040AFB8 0)
      const float at[3] = {c.mid[0], c.box_max[1] + 0.1f, c.mid[2]};  // DAT_801A99D8
      HudFlyerNext& n = HudFlyerArgs();
      const std::uint8_t* r = Char(c.type).raw + 0x3E;
      n.special = std::int16_t(std::uint16_t((r[0] << 8) | r[1]));
      n.x70 = c.player == 1 ? 0.001f + 0.002f : 0.001f;  // DAT_801A99DC (+ DAT_801A99E0)
      HudFlyerAdd(0.32f, 0.0f, 0.0f, nullptr, at, nullptr, 0, 0, 0, 0x87);
      n.special = c.player == 0 ? 0xC9 : 0xC8;
      n.x70 = c.player == 1 ? 0.004f : 0.002f;
      HudFlyerAdd(0.32f, 0.0f, 0.0f, nullptr, at, nullptr, 0, 0, 0, 0x87);
      static const bool trace = std::getenv("LSW_TRACE_MARKER") != nullptr;  // (not in the original)
      static int nn = 0;
      if (trace && nn++ % 60 == 0)
        std::fprintf(stderr, "[marker] player %d type %d at (%.2f %.2f %.2f) %s\n", c.player, c.type, at[0], at[1], at[2],
                     (c.f28 & 0x40u) ? "hidden" : "blink");
    }
  }
  if (std::uint8_t(c.ai.state) - 7u > 1u && std::uint8_t(c.ai.state) != 0x11) c.ai.x7e0 = 6;
}


// ---- The pods' control callback 80100478 (char +0x14; podrace.c's pods, part 150) ----
// 800E6638's hover for a pod: 0.15 (DAT_80409754); player 2 (801D533C) with a playing player 1 within 2 (squared
// distance between their +0x6C under 4, DAT_801A984C): 0.15 + 0.5 x sin16(int((1 - d x 0.5) x 16384)) (the pods lift
// apart when close). Rate 8 (DAT_801A985C).
float pod_hover(const Creature& c) {
  float h = 0.15f;  // DAT_80409754
  const Creature* p1 = g_players[0];
  if (&c == g_players[1] && p1 && (p1->f20c & 0x1000000u)) {
    const float d2 = (p1->pos[0] - c.pos[0]) * (p1->pos[0] - c.pos[0]) + (p1->pos[1] - c.pos[1]) * (p1->pos[1] - c.pos[1]) +
                     (p1->pos[2] - c.pos[2]) * (p1->pos[2] - c.pos[2]);  // 8000CD08
    if (d2 < 4.0f) {  // DAT_801A984C
      const float d = std::sqrt(d2);  // 8000ECA4
      h = NuSin(std::uint32_t(int((1.0f - d * 0.5f) * 16384.0f))) * 0.5f + 0.15f;  // DAT_801A9850 / 9854 / 9858
    }
  }
  return h;
}

// 800FC39C: the boost. A player off the boost (AI +0x7B0 0x4000000 (800E7400's two-player hold), a surface other
// than 0x11, or its box bottom (+0x18C) 1 (DAT_80409878) or more above the floor (+0x220)): the boost sound flag
// (+0x7B0 bit 31) cleared and AI +0x774 down by dt to 0 (DAT_801A963C). On it: rumble 0.1 (800AC020: sustain only,
// which 80044F28 takes as none) and 0.5 (800ABFCC), AI +0x708 = 2 (DAT_80409874), +0x774 = 1 (DAT_801A9638),
// "PodX_Booster" at +0x90 once (bit 31). Then a factor above 1 rumbles by the excess (800ABFCC).
void pod_boost(Creature& c, float dt) {
  if (c.player == -1) return;
  CreatureAI& ai = c.ai;
  if ((ai.x7b0 & 0x4000000u) || c.surface != 0x11 || 1.0f <= c.box_min[1] - c.floor) {
    ai.x7b0 &= 0x7FFFFFFFu;
    if (0.0f < ai.x774) {
      ai.x774 -= dt;
      if (ai.x774 < 0.0f) ai.x774 = 0.0f;
    }
  } else {
    CreatureRumble(&c, 0.5f);  // 800ABFCC (DAT_801A9634)
    ai.x708 = 2.0f;
    ai.x774 = 1.0f;
    if (!(ai.x7b0 & 0x80000000u)) {
      SfxPlayName("PodX_Booster", c.mid);  // 8006DCD4
      ai.x7b0 |= 0x80000000u;
    }
  }
  if (1.0f < ai.x708) CreatureRumble(&c, ai.x708 - 1.0f);
}

// 800E7238(0.025, 3, c, 0): the catch-up. AI +0x724 = 0; for a player in a sock whose partner (the other of
// 801D5338 / 801D533C) is in the same sock (and plays when this one does): d = this one's place along the sock
// (creature +0x630 = sock record +0x30) - the partner's; on a closed sock (sock +0x2F) wrapped into -0.5..0.5. Behind
// (d < 0): +0x724 = -d / 0.025, at most 3 (the scroll push x (1 + +0x724)).
void pod_catch_up(Creature& c, float k = 0.025f, float most = 3.0f) {
  if (c.player == -1) return;
  c.ai.x724 = 0.0f;
  const int sock = vehicle_sock(c);
  if (sock == -1 || !SocksWorld()) return;
  Creature* other = nullptr;
  if (&c == g_players[0]) other = g_players[1];
  else if (&c == g_players[1]) other = g_players[0];
  if (!other) return;
  if ((c.f20c & 0x1000000u) && !(other->f20c & 0x1000000u)) return;
  if (vehicle_sock(*other) != sock) return;
  const bool closed = gc::load<std::uint8_t>(SocksEntry(sock) + 0x2F) != 0;
  const float mine = gc::load<float>(SockTrackOf(c.player).rec + 0x30);
  const float theirs = gc::load<float>(SockTrackOf(other->player).rec + 0x30);
  float d = mine - theirs;
  if (closed) {
    if (0.5f <= d) d -= 1.0f;
    else if (d <= -0.5f) d += 1.0f;
  }
  if (d < 0.0f) {
    c.ai.x724 = -d / k;  // DAT_801A9870 (the pods)
    if (most < c.ai.x724) c.ai.x724 = most;  // DAT_801A986C
  }
}

// 80100378: a wall hit. After the mode's first second (DAT_803E8420 >= 1), a playing player touching a wall
// (+0x107C) whose contact normal's y (+0x648) is within -+0.574: DAT_8040A71C = (1 / AI +0x824) x AI +0x828 (the
// speeds before / after 800A76AC, which 800D197C measures (8000ECA4 of +0x78..+0x80) only in a vehicle area,
// DAT_8040AFB8: else 0, and the ratio is NaN: nothing happens). Under 1: under 0.999 (DAT_80409894) a hit (800D407C(0, c, 1)); the factor halved,
// at least 0.333 (DAT_80409890).
float g_pod_wall_ratio = 0.0f;  // DAT_8040A71C
void pod_wall(Creature& c) {
  if (!(1.0f <= g_creature_clock.time)) return;  // DAT_803E8420
  if (c.player == -1 || !(c.f20c & 0x1000000u) || c.contact == 0) return;
  const float ny = c.contact_rec[4];
  if (!(ny <= 0.574f && -0.574f <= ny)) return;
  g_pod_wall_ratio = (1.0f / c.ai.x824) * c.ai.x828;
  if (g_pod_wall_ratio < 1.0f) {
    if (g_pod_wall_ratio < 0.999f) take_hit(nullptr, c, 1);
    c.ai.x708 *= 0.5f;  // DAT_801A97E4
    if (c.ai.x708 < 0.333f) c.ai.x708 = 0.333f;
  }
}

// DAT_80409898 / 8040989C: the engine pitch of player 1's / the other's pod (variant 6).
// Both start at 1.0 (.data); the port had them at 0 until part 327. The gunships (80100FCC) use the same two words.
float g_pod_pitch[2] = {1.0f, 1.0f};

// ---- RepublicGunship's control callback 80100FCC (char +0x14; Gunship_A / Gunship_B) ----
// 800E6638's hover: 2.0 (DAT_804098A0) on level 0x4C (Gunship_A, world +0x198), else 1.25 (DAT_804098A4); with +0x284
// (the player number, a signed byte) under 2 -- every creature -- and both players playing (801D5338 / 801D533C
// +0x20C 0x1000000): player 1 +0.8, any other -0.8 (DAT_804098A8). Rate 8 (DAT_801A98F4).
float gunship_hover(const Creature& c) {
  float h = (CurrentWorld() && CurrentWorld()->level == 0x4C) ? 2.0f : 1.25f;
  if (std::int8_t(c.player) < 2) {
    const Creature* p1 = g_players[0];
    const Creature* p2 = g_players[1];
    if (p1 && (p1->f20c & 0x1000000u) && p2 && (p2->f20c & 0x1000000u)) h += (&c == p1) ? 0.8f : -0.8f;
  }
  return h;
}

// 80100FCC after 800E6BF8 and the gravity:
// - states 0x29 / 0x2A: +0x714 down by dt; at 0 the state -1. (Then it rereads the state, now 0xFF, against 0x2A to copy
//   the other player's +0x6C..+0x74 onto this one: never true, dead.)
// - state 0x19: +0x714 down by dt, at 0 the state -1;
// - +0x6E0 (the shot timer) down by dt while above 0;
// - +0x7E0 6 and alive (+0x28F 0): fire pressed (pad +0x08 0x40), or held (+0x04) with +0x6E0 run out: 800AC058(pad, 1)
//   (no rumble, see shot_rumble), +0x7BC = 1 (the bolt kind; 800F9374 fires it), +0x7C5 = 1, +0xF24 |= 0x80000,
//   +0x6E0 = 0.3 (DAT_801A98FC), +0x7DC toggled (info +0xE5 9: the muzzle skipped);
// - playing (+0x20C 0x1000000): 800F3A84(c, 0, 0, -1, 0); still playing: the engine pitch. a = pad +0x26, v = pad
//   +0x28 - 6 (DAT_801A9900); f = |sin16 a| x v / 48 (DAT_801A9904), on level 0x4C + cos16 a x v / 12 (DAT_801A9908);
//   f = f x 0.25 + 0.7 (DAT_801A990C / 9910); P (DAT_80409898 for player 1, else 8040989C) += 2 x ((f + 1) x 0.5 - P)
//   x dt (DAT_801A9914 / 9918); "GC_GunshipEngineLp" at +0x90 with pitch P (8006DD70).
// 80102400 (JumboHomingDroid) / 80102258 (HailFireDroid), the same code (their constants DAT_801A9968 / 996C and
// 801A9960 / 9964 equal): before 800E6BF8 the weapon out (+0x7B4 = 1, +0xF24 |= 0x10000000); the gravity
// 800E6638(0, 0); the shot timer +0x6E0 down by dt while above 0; with +0x7E0 6 and alive, fire pressed (pad +0x08 0x40)
// or held (+0x04) with the timer out: 800AC058(pad, 1), +0x7BC = 1, +0x7C5 = 1, +0xF24 |= 0x80000, +0x6E0 = 0.2,
// +0x7DC toggled; state 0x19 counts +0x714 down to -1; a playing player 800F3A84(c, 0, 0, -1, 0). (80100FCC's
// shooting with a shorter timer and no hover, states 0x29 / 0x2A or engine.)
// 800FA720(c, y = pad pressed 0x10) from 800FC72C for type 7 (JangoFett): the rocket. State 0x18: with the anim +0x79C
// playing (80095630(c + 8, +0x79C, 1, 0)), not yet fired (+0x7BA 0) and its time between 1 (DAT_801A9560) and the anim
// record's event 0 (800956DC(slot, +0x79C, 0)) -- the decompile reads it as e <= time; the order is 1 <= e <= time --
// +0x7BA = 1, +0x7B0 |= 0x8000000 (800F9374's 80072410) and "JgRocket" at +0x90 (8006DCD4); +0x714 down by dt, at 0
// (DAT_801A9564) the state -1. Otherwise, only with Y, state -1 and no player number (+0x284 -1, an AI): +0x79C = 3 on
// the ground (+0x285 != 0), else 0x5C; +0x714 = its length (80092E18(0, 0, type, anim, 1)), +0x7BA = 0; a length above
// 0 -> state 0x18.
void jango_rocket(Creature& c, bool y, float dt) {
  CreatureAI& ai = c.ai;
  static const bool trace = std::getenv("LSW_TRACE_JANGO_ROCKET") != nullptr;  // (not in the original)
  if (ai.state == 0x18) {
    const float* t = anim_time_of(c, ai.x79c);
    if (!t) return;
    if (ai.x7ba == 0) {
      const float e = anim_event(c, ai.x79c, 0);
      if (1.0f <= e && e <= *t) {
        ai.x7ba = 1;
        ai.x7b0 |= 0x8000000u;
        SfxPlayName("JgRocket", c.mid);  // 8006DCD4
        if (trace) std::fprintf(stderr, "[jango rocket] creature %p fires at anim time %.2f (event %.2f)\n", static_cast<void*>(&c), *t, e);
      }
    }
    ai.x714 -= dt;
    if (ai.x714 <= 0.0f) ai.state = -1;
    return;
  }
  static const bool force_y = std::getenv("LSW_JANGO_ROCKET_TEST") != nullptr;  // (test only: Y pressed every frame)
  if (force_y) y = true;
  if (!y || ai.state != -1 || std::int8_t(c.player) != -1) return;
  ai.x79c = c.grounded != 0 ? 3 : 0x5C;
  ai.x714 = anim_time(c, ai.x79c);  // 80092E18(0, 0, type, anim, 1)
  ai.x7ba = 0;
  if (trace) std::fprintf(stderr, "[jango rocket] creature %p: anim 0x%X for %.2f s\n", static_cast<void*>(&c), ai.x79c, ai.x714);
  if (ai.x714 <= 0.0f) return;
  ai.state = 0x18;
}

void droid_gun_control(Creature& c, float dt) {
  CreatureAI& ai = c.ai;
  if (0.0f < ai.x6e0) ai.x6e0 -= dt;
  if (ai.x7e0 == 6 && c.dead == 0 && ai.pad) {
    const std::uint32_t held = ai.pad->held, pressed = ai.pad->pressed;
    if ((pressed & 0x40u) || ((held & 0x40u) && ai.x6e0 <= 0.0f)) {
      shot_rumble(c, 1);  // 800AC058(pad, 1)
      ai.x7bc = 1;
      ai.x7c5 = 1;
      c.f24 |= 0x80000u;
      ai.x6e0 = 0.2f;
      ai.x7dc = ai.x7dc == 0;
      static const bool trace = std::getenv("LSW_TRACE_DROID_GUN") != nullptr;  // (not in the original)
      if (trace)
        std::fprintf(stderr, "[droid gun] creature %p (0x%X) fires (muzzle skipped %d)\n", static_cast<void*>(&c), c.type,
                     ai.x7dc);
    }
  }
  if (ai.state == 0x19) {
    ai.x714 -= dt;
    if (ai.x714 <= 0.0f) ai.state = -1;
  }
  if (c.f20c & 0x1000000u) ForcePlayerUse(c, 0, 0, -1, 0);  // 800F3A84
}

// 800FF784 (the starfighters, Dogfight_A) after 800E6BF8 and the gravity (0, 0: DAT_801A9794):
// - state 0x19: +0x714 down by dt, at 0 the state -1;
// - the shot timer +0x6E0 down by dt while above 0; with +0x7E0 6 and alive (+0x28F 0), fire pressed (pad +0x08 0x40)
//   or held (+0x04) with the timer out: 800AC058(pad, 1), +0x7BC = 1, +0x7C5 = 1, +0xF24 |= 0x80000, +0x6E0 = 0.3
//   (DAT_801A9798), +0x7DC toggled;
// - the speed factor +0x708 eases to 1 (DAT_801A97A0) by dt a frame (x 0.25, DAT_801A979C, on level 0x1D with race
//   number 1), not passing it;
// - 800E7238(0.01, 2, c, 0) (DAT_801A97A4 / 97A8): the catch-up;
// - a playing player (+0x20C 0x1000000): 800F3A84(c, 0, 0, -1, 0); still playing: the engine loop at +0x90 (8006DCD4),
//   "Dog_JediStFighterEngLp" on level 0x56, else "FighterEngine".
void fighter_control(Creature& c, float dt) {
  CreatureAI& ai = c.ai;
  if (ai.state == 0x19) {
    ai.x714 -= dt;
    if (ai.x714 <= 0.0f) ai.state = -1;
  }
  if (0.0f < ai.x6e0) ai.x6e0 -= dt;
  static const bool trace = std::getenv("LSW_TRACE_FIGHTER") != nullptr;  // (not in the original)
  if (ai.x7e0 == 6 && c.dead == 0 && ai.pad) {
    const std::uint32_t held = ai.pad->held, pressed = ai.pad->pressed;
    if ((pressed & 0x40u) || ((held & 0x40u) && ai.x6e0 <= 0.0f)) {
      shot_rumble(c, 1);  // 800AC058(pad, 1)
      ai.x7bc = 1;
      ai.x7c5 = 1;
      c.f24 |= 0x80000u;
      ai.x6e0 = 0.3f;
      ai.x7dc = ai.x7dc == 0;
      if (trace)
        std::fprintf(stderr, "[fighter] creature %p (0x%X) fires (muzzle skipped %d)\n", static_cast<void*>(&c), c.type,
                     ai.x7dc);
    }
  }
  const int level = CurrentWorld() ? CurrentWorld()->level : -1;
  const float step = (level == 0x1D && CreatureRace() == 1) ? dt * 0.25f : dt;
  if (1.0f < ai.x708) {
    ai.x708 -= step;
    if (ai.x708 < 1.0f) ai.x708 = 1.0f;
  } else if (ai.x708 < 1.0f) {
    ai.x708 += step;
    if (1.0f < ai.x708) ai.x708 = 1.0f;
  }
  pod_catch_up(c, 0.01f, 2.0f);  // 800E7238
  if (!(c.f20c & 0x1000000u)) return;
  ForcePlayerUse(c, 0, 0, -1, 0);  // 800F3A84
  if (!(c.f20c & 0x1000000u)) return;
  SfxPlayName(level == 0x56 ? "Dog_JediStFighterEngLp" : "FighterEngine", c.mid);  // 8006DCD4
  if (trace) std::fprintf(stderr, "[fighter] player %d: speed factor %.3f catch-up %.3f\n", c.player, ai.x708, ai.x724);
}

void gunship_control(Creature& c, float dt) {
  CreatureAI& ai = c.ai;
  if (std::uint8_t(ai.state) - 0x29u < 2u) {
    ai.x714 -= dt;
    if (ai.x714 <= 0.0f) ai.state = -1;
  }
  if (ai.state == 0x19) {
    ai.x714 -= dt;
    if (ai.x714 <= 0.0f) ai.state = -1;
  }
  if (0.0f < ai.x6e0) ai.x6e0 -= dt;
  static const bool trace = std::getenv("LSW_TRACE_GUNSHIP") != nullptr;  // (not in the original)
  if (ai.x7e0 == 6 && c.dead == 0 && ai.pad) {
    const std::uint32_t held = ai.pad->held, pressed = ai.pad->pressed;
    if ((pressed & 0x40u) || ((held & 0x40u) && ai.x6e0 <= 0.0f)) {
      shot_rumble(c, 1);  // 800AC058(pad, 1)
      ai.x7bc = 1;
      ai.x7c5 = 1;
      c.f24 |= 0x80000u;
      ai.x6e0 = 0.3f;
      ai.x7dc = ai.x7dc == 0;
      if (trace)
        std::fprintf(stderr, "[gunship] creature %p fires (muzzle skipped %d)\n", static_cast<void*>(&c), ai.x7dc);
    }
  }
  if (!(c.f20c & 0x1000000u)) return;
  ForcePlayerUse(c, 0, 0, -1, 0);  // 800F3A84
  if (!(c.f20c & 0x1000000u) || !ai.pad) return;
  const std::uint16_t a = std::uint16_t(ai.pad->angle);
  const float v = ai.pad->speed - 6.0f;
  float f = (std::fabs(NuSin(a)) * v) / 48.0f;  // 8000B080, 8000ED40
  if (CurrentWorld() && CurrentWorld()->level == 0x4C) f += (NuCos(a) * v) / 12.0f;  // 8000B144
  f = f * 0.25f + 0.7f;
  float& P = g_pod_pitch[&c == g_players[0] ? 0 : 1];
  const float step = ((f + 1.0f) * 0.5f - P) * dt;
  P = P + step + step;
  SfxPlayNamePitch(P, "GC_GunshipEngineLp", c.mid);  // 8006DD70
  if (trace)
    std::fprintf(stderr, "[gunship] player %d pad angle 0x%04X speed %.2f: pitch %.3f\n", c.player, a, ai.pad->speed, P);
}

// 80100478 after the gravity (800E6638(pod_hover, 8, c, 0, 0) runs before, as for every callback):
// - state 0x19: +0x714 down by dt, at 0 the state -1 (as the other callbacks);
// - a player's speed factor AI +0x708 eases toward t = (2 - b) x AI +0x774 + b at 3 / s (5 / s holding A, pad held
//   0x20), b = 1 holding A, else 0.333 (DAT_80409890) when there is no wipe (DAT_80408F00 -0.1) and no camera cut
//   (DAT_8040AFA8), or with race number -1 (DAT_8040B068); else 1. (The start countdown, 8014E468, holds it at 0.)
// - 800FC39C (boost), 800E7238 (catch-up), a playing player's Force use 800F3A84(c, 0, 0, -1, 0), 80100378 (walls);
// - the engine: variant 6 (info +0xE5: the players' own pod) only while playing: its pitch eases (x dt x 1.5) toward
//   0.5 x ((-|sin16(pad +0x26)| x (pad speed - 6)) / 96 + b2), b2 = DAT_8040AFE8 + 1 under 1.1, else 2, then
//   "PodX_EngAnakin_Lp" at +0x90 with that pitch (8006DD70). Others: in front of the listener (the frame camera's row 2
//   80313288 against its eye 80313298: dot < 0) the loop by type at pitch 0.7 (8006DD70), else plain (8006DCD4):
//   Sebulba (0x28) "PodX_EngSebulba_Lp", 0x29 / 0x83 "PodX_EngGeneric2_Lp", 0x84 "PodX_EngGeneric3_Lp", else
//   "PodX_EngGeneric1_Lp".
void pod_control(Creature& c, float dt) {
  CreatureAI& ai = c.ai;
  if (ai.state == 0x19) {
    ai.x714 -= dt;
    if (ai.x714 <= 0.0f) ai.state = -1;
  }
  if (c.player != -1 && ai.pad) {
    const bool go = (ai.pad->held & 0x20u) != 0;
    float b = 1.0f;  // DAT_801A9854
    if (!go && ((WipeValue() == -0.1f && GameCameraCut() == 0) || CreatureRace() == -1)) b = 0.333f;
    const float target = (2.0f - b) * ai.x774 + b;  // DAT_80409874
    const float rate = go ? 5.0f : 3.0f;  // DAT_801A9868 / 986C
    if (ai.x708 > target) {
      ai.x708 -= dt * rate;
      if (ai.x708 < target) ai.x708 = target;
    } else if (ai.x708 < target) {
      ai.x708 += dt * rate;
      if (target < ai.x708) ai.x708 = target;
    }
  }
  pod_boost(c, dt);
  pod_catch_up(c);
  if (c.f20c & 0x1000000u) ForcePlayerUse(c, 0, 0, -1, 0);  // 800F3A84
  pod_wall(c);
  if (c.chr->info()->raw[0xE5] == 6) {
    if (!(c.f20c & 0x1000000u) || !ai.pad) return;
    const float s = std::fabs(NuSin(std::uint16_t(ai.pad->angle)));  // 8000B080, 8000ED40
    const float b2 = g_speed_sum < 1.1f ? g_speed_sum + 1.0f : 2.0f;  // DAT_801A987C / 9880
    float& p = g_pod_pitch[&c == g_players[0] ? 0 : 1];
    const float want = ((-s * (ai.pad->speed - 6.0f)) / 96.0f + b2) * 0.5f;  // DAT_801A9874 / 9878 / 9850
    p += (want - p) * dt * 1.5f;  // DAT_801A9884
    SfxPlayNamePitch(p, "PodX_EngAnakin_Lp", c.mid);
    return;
  }
  const char* name = "PodX_EngGeneric1_Lp";
  if (c.type == 0x28) name = "PodX_EngSebulba_Lp";
  else if (c.type == 0x29 || c.type == 0x83) name = "PodX_EngGeneric2_Lp";
  else if (c.type == 0x84) name = "PodX_EngGeneric3_Lp";
  const float (*m)[4] = NuSfxListener();
  float side = 0.0f;
  if (m)
    side = (c.mid[2] - m[3][2]) * m[2][2] + (c.mid[0] - m[3][0]) * m[2][0] + (c.mid[1] - m[3][1]) * m[2][1];
  if (side < 0.0f) SfxPlayNamePitch(0.7f, name, c.mid);  // DAT_801A9888
  else SfxPlayName(name, c.mid);
}

void control_force(Creature& c, float dt) {
  const std::uint32_t cb = be32(c.chr->raw + 0x14);
  if (!control_ported(cb)) return;
  if (cb == kControlR2 || cb == kControlBoy) {
    // 800FE5B0's / 800FF9FC's first lines (before 800E6BF8): no weapon (+0x7B4 = 0, +0xF24 &= ~0x10000000).
    c.ai.saber = 0;
    c.f24 &= ~0x10000000u;
  }
  const bool yoda_hover = cb == kControlYoda && yoda_hovers(c);  // (800FDA20 tests before 800E6BF8)
  if (cb == kControlJumbo || cb == kControlHailFire) {  // (80102400 / 80102258, before 800E6BF8: the weapon out)
    c.ai.saber = 1;
    c.f24 |= 0x10000000u;
  }
  if (cb == kControlGeonosian) c.ai.saber = 1;  // (80101B58: +0x7B4 = 1 after 800E6BF8, which doesn't read it)
  // 800E6BF8, the control callbacks' first call (before the gravity: nothing between reads these): the
  // parts kept here. +0x5D4..+0x5DC get three draws of 800B9ED4 (the saber glow's jitter, 800A9794),
  // the look-at (+0x7DA) and its record (+0x6A4) are cleared. (+0x7C2, +0x644, +0x680, +0x684, +0x7B0 bits,
  // +0x7BC, +0x7E1, +0x7E8..+0x7EB and +0x7CB: not ported; its last step, the +0x820 light off, below. The hover
  // height +0x738 = 0 is cleared before the gravity: see the call.)
  for (int k = 0; k < 3; ++k)  // (DAT_801A8E40 / 8E44 / 8E48)
    c.ai.x5d4[k] = float(int(GameRand())) * 1.5259022e-5f * 0.03f - 0.015f;
  // (Also cleared there: +0x7C2, +0x684 / +0x680 / +0x644, +0x7E1 = -1, +0x7B0 bits 0x8000000 / 0x20000000.)
  c.ai.x7c2 = 0;
  c.ai.x7d0 = 1;  // (+0x7D0 = 1 every frame; +0x7BC / +0x7DA / +0x6A4 = 0)
  c.ai.x7bc = 0;
  c.ai.x684 = nullptr;
  c.ai.x680 = nullptr;
  c.ai.x644 = nullptr;
  c.ai.x7e1 = 0xFF;
  c.ai.x7b0 &= ~0x28000000u;
  // +0x7CB = 0 unless type 7 / 0x43 / 0xF or the character flag 0x40 (R2 has it: his hover's stage stays).
  if (c.type != 7 && c.type != 0x43 && c.type != 0xF && !(c.chr->flags() & 0x40)) c.ai.x7cb = 0;
  player_marker(c);  // 80102BE0 (800A76AC, just before the callback)
  // +0x6E8: 0.2 (DAT_804097B0) on the ground, else counted down to 0; +0x760 = 800D51E4's height above the floor.
  if (c.grounded == 0) {
    if (0.0f < c.ai.x6e8) c.ai.x6e8 -= dt;
  } else {
    c.ai.x6e8 = 0.2f;
  }
  c.ai.x760 = c.floor == 2000000.0f ? 2000000.0f : c.height * c.scale + c.pos[1] - c.floor;
  if (c.ai.x820 != -1) RtlDynSetOn(c.ai.x820, false);  // (800E6BF8's end: 80071D08(+0x820, 0))
  // 80104F50 (WA-7) / 80104EB4 (Dexter): 800E6BF8 (above) and the gravity (0, 0: DAT_801A9AEC / AE4; hover 0, so
  // the rate isn't read) only: no timers, no push-back (800F77A4), no 800EC0A0, no buttons.
  if (cb == kControlWa7 || cb == kControlDexter) return;
  if (cb == kControlStap) {
    // 80100218 (the STAP): the pad's pressed bits read first; after 800E6BF8 and the gravity (0.1, 8), the weapon
    // out (+0x7B4 = 1, +0xF24 |= 0x10000000); state 0x19 counts +0x714 down to -1; state 0x26 counts it down and,
    // at 0 on the ground, -1 with the velocity's x / z 0; 800F77A4; 800F99D4(c, pressed 0x40, pressed 0x80, 0, 0,
    // 1); with +0x20C 0x1000000 800F3A84(c, 0, 0, -1, 0). No state 0x1B timer, tube, jump or landing.
    CreatureAI& ai = c.ai;
    const int st0 = ai.state;
    ai.saber = 1;
    c.f24 |= 0x10000000u;
    if (ai.state == 0x19) {
      ai.x714 -= dt;
      if (ai.x714 <= 0.0f) ai.state = -1;
    }
    if (ai.state == 0x26) {
      if (0.0f < ai.x714) ai.x714 -= dt;
      if (ai.x714 <= 0.0f && c.grounded != 0) {
        ai.state = -1;
        c.vel[2] = 0.0f, c.vel[0] = 0.0f;
      }
    }
    force_back_step(c, dt);  // 800F77A4
    if (ai.pad) generic_attacks(c, ai.pad->pressed & 0x40, ai.pad->pressed & 0x80, 0, 0, 1, dt);  // 800F99D4
    if (c.f20c & 0x1000000u) ForcePlayerUse(c, 0, 0, -1, 0);                                       // 800F3A84
    static const bool strace = std::getenv("LSW_TRACE_STAP") != nullptr;  // (not in the original)
    if (strace && st0 != ai.state)
      std::fprintf(stderr, "[stap] creature %p state %d -> %d (+0x714 %.2f, player %d)\n", static_cast<void*>(&c), st0,
                   ai.state, ai.x714, int((c.f20c & 0x1000000u) != 0));
    return;
  }
  if (cb == kControlRemote || cb == kControlKaminoDroid) {
    // 80101520 (KaminoanDroid): the same as the remote's below with hover 0.1 (DAT_804098AC), the weapon out (+0x7B4
    // = 1, +0xF24 |= 0x10000000, after the gravity) and 800F77A4 (the push-back) after the state 0x26 timer.
    // 801026C4 (trainingremote): after 800E6BF8, the gravity (hover 0 in state 0x1B, else 0.15 (DAT_804098B4); rate
    // 8); state 0x26 counts +0x714 down and, at 0 on the ground, -1 with the velocity's x / z 0; state 0x1B (anim
    // +0x7A6 missing or playing) counts it down (types 0x1D / 0x1E: 801044F0 meanwhile) to -1; 800F99D4(c, pressed
    // 0x40, 0, 0, 0, 1); with +0x20C 0x1000000 800F3A84(c, 0, 0, -1, 0). The weapon isn't forced out, no push-back,
    // jump or landing.
    CreatureAI& ai = c.ai;
    const int st0 = ai.state;
    const bool kamino = cb == kControlKaminoDroid;
    if (kamino) {
      ai.saber = 1;
      c.f24 |= 0x10000000u;
    }
    if (ai.state == 0x26) {
      if (0.0f < ai.x714) ai.x714 -= dt;
      if (ai.x714 <= 0.0f && c.grounded != 0) {
        ai.state = -1;
        c.vel[2] = 0.0f, c.vel[0] = 0.0f;
      }
    }
    if (kamino) force_back_step(c, dt);  // 800F77A4
    if (ai.state == 0x1B && (!slot_has(c, ai.x7a6) || anim_time_of(c, ai.x7a6))) {
      ai.x714 -= dt;
      if (0.0f < ai.x714) {
        if (unsigned(c.type - 0x1D) < 2) protocol_down_anim(c);  // 801044F0 (never this type)
      } else {
        ai.state = -1;
      }
    }
    if (ai.pad) generic_attacks(c, ai.pad->pressed & 0x40, false, 0, 0, 1, dt);  // 800F99D4
    if (c.f20c & 0x1000000u) ForcePlayerUse(c, 0, 0, -1, 0);                      // 800F3A84
    static const bool rtrace = std::getenv("LSW_TRACE_REMOTE") != nullptr;  // (not in the original; both types)
    if (rtrace && st0 != ai.state)
      std::fprintf(stderr, "[remote] creature %p (0x%X) state %d -> %d (+0x714 %.2f)\n", static_cast<void*>(&c), c.type,
                   st0, ai.state, ai.x714);
    return;
  }
  if (cb == kControlPod) {  // 80100478: the rest is its own (no push-back, tubes or buttons)
    pod_control(c, dt);
    return;
  }
  if (cb == kControlGunship) {  // 80100FCC: its own too
    gunship_control(c, dt);
    return;
  }
  if (cb == kControlFighter) {  // 800FF784: its own too
    fighter_control(c, dt);
    return;
  }
  if (cb == kControlJumbo || cb == kControlHailFire) {  // 80102400 / 80102258: their own too
    droid_gun_control(c, dt);
    return;
  }
  if (cb == kControlWalker) {
    // 801025A8 (the clone walker): after 800E6BF8 and the gravity (0, 0), the weapon out (+0x7B4 = 1, +0xF24 |=
    // 0x10000000); the head only (+0x1083 = 0, 800FB6B0 / 800FBB08: no cloak joints); state 0x19 counts +0x714 down
    // to -1; 800F99D4(c, attack pressed, 0, 0, 0, 0); with +0x20C 0x1000000 800F3A84(c, 0, 0, -1, 0). No push-back,
    // tube, state 0x26, jump or landing.
    CreatureAI& ai = c.ai;
    ai.saber = 1;
    c.f24 |= 0x10000000u;
    CreatureHeadTurn(c, dt);
    if (ai.state == 0x19) {
      ai.x714 -= dt;
      if (ai.x714 <= 0.0f) ai.state = -1;
    }
    if (ai.pad) generic_attacks(c, ai.pad->pressed & 0x40, false, 0, 0, 0, dt);  // 800F99D4
    if (c.f20c & 0x1000000u) ForcePlayerUse(c, 0, 0, -1, 0);                      // 800F3A84
    return;
  }
  // After the gravity, all three: state 0x19 counts +0x714 down to -1; state 0x26 counts it down and, on the
  // ground at 0, -1 with the velocity's x / z 0.
  if (c.ai.state == 0x19) {
    c.ai.x714 -= dt;
    if (c.ai.x714 <= 0.0f) c.ai.state = -1;
  }
  if (c.ai.state == 0x26) {
    if (0.0f < c.ai.x714) c.ai.x714 -= dt;
    if (c.ai.x714 <= 0.0f && c.grounded != 0) {
      c.ai.state = -1;
      c.vel[2] = 0.0f, c.vel[0] = 0.0f;
    }
  }
  force_back_step(c, dt);  // 800F77A4
  // 800EC0A0 (every control callback, every type; the boys' after their Force use, below).
  if (cb != kControlBoy) tube_check(c);
  if (cb == kControlGeneric && c.ai.pad) {
    // 800FC72C: the jump (800ED648; type 7: 800EF000, not ported), then the zip-ups (char flag 0x1000000);
    // after the Force use the weapon's draw (800EFE7C / 800F01C4 / 800ED214), 800F99D4, (type 7) 800FA720 and
    // the fall's landing (800FC5C0).
    const std::uint32_t pressed = c.ai.pad->pressed, held = c.ai.pad->held;
    if (c.type == 7) hover_jump(c, pressed & 0x20, false, dt);  // 800EF000(c, jump, 0, 0)
    else jump_states(c, pressed & 0x20, held & 0x20, 0, pressed & 0x40, held & 0x40, -1, dt);
    if (c.chr->flags() & 0x1000000u) zipup_use(c, pressed & 0x80, dt);  // 800EB958
  }
  if (cb == kControlJedi && c.ai.pad) {
    // 800FCD28: (type 0x71: +0x7B4 = 1 first, with +0xF24 0x10000000), Grievous' spin (800ED4A0), then the
    // jump with mode 0xB (type 0x71: 0): double jumps, flips, the air jump, the lunge and slam. The states
    // 0x19 / 0x26 timers before: not ported.
    const std::uint32_t pressed = c.ai.pad->pressed, held = c.ai.pad->held;
    if (c.type == 0x71) c.ai.saber = 1;
    // Test hook (not in the original): LSW_WEAPON_OUT=1 keeps the players' weapon out (+0x7B4).
    static const bool weapon_out = std::getenv("LSW_WEAPON_OUT") != nullptr;
    if (weapon_out && c.player >= 0) c.ai.saber = 1;
    if (c.type == 0x4A) grievous_spin(c, held & 0x20, dt);
    jump_states(c, pressed & 0x20, held & 0x20, c.type == 0x71 ? 0u : 0xBu, pressed & 0x40, held & 0x40,
                jedi_p7(c), dt);
  }
  c.ai.look_on = 0;
  c.ai.look_target = -1;
  if (cb == kControlJedi) {
    // For all but types 0x4A / 0x71 / 0x75: the Force lightning (800F72B8, character flag 4), ForceFreeze (800F68D8),
    // the Force on a part (800F4E8C), the grip (800F5504), the throw (800F5C34) (part 160).
    if (c.type != 0x4A && c.type != 0x71 && c.type != 0x75) {
      const bool fp = (c.ai.pad->pressed & 0x80) != 0, fh = (c.ai.pad->held & 0x80) != 0;
      if (c.chr->flags() & 4) ForceLightning(c);
      ForceFreeze(c);
      ForceLift(c, fp, fh);
      ForceGrip(c, fp, fh);
      ForceThrow(c, fp);
    }
    if (c.type != 0x75)
      ForcePlayerUse(c, c.ai.pad->pressed & 0x80, c.ai.pad->held & 0x80, -1,  // (anim: 800AC658's, unused)
                     (c.type != 0x4A && c.type != 0x71) ? 1 : 0);
    if (c.type != 0x75 || ExtraOn(2)) ForceHighlight(c, jedi_force_special(c));  // 800F7B44
    // Then the spin (800F0504),
    // the weapon's draw (not type 0x71: 800EFE7C, 800F01C4, 800ED214), the state 0x1C timer (+0x6F4; once out,
    // attack released -> -1), the block (800F08B0), the attack behind (800F3608), the combo / drawing / putting
    // away (800F22E4), the fall's landing (800FC5C0), then the blades' hits (800F13BC by type).
    CreatureAI& ai = c.ai;
    if (ai.pad) {
      const std::uint32_t pressed = ai.pad->pressed, held = ai.pad->held;
      spin_state(c, held & 0x40, dt);
      if (c.type != 0x71) {
        weapon_draw(c, dt);
        weapon_put_away(c, dt);
        weapon_fade(c, dt);
      }
      if (ai.state == 0x1C) {
        if (0.0f < ai.x6f4) ai.x6f4 -= dt;  // DAT_801A9694
        else if (!(held & 0x40)) ai.state = -1;
      }
      block_state(c, pressed & 0x40, held & 0x40, pressed & 0x20, dt);
      attack_behind(c, pressed & 0x40, held & 0x40, dt);
      combo(c, pressed & 0x40, held & 0x40, pressed & 0x20, pressed & 0x80, dt);
      fall_landing(c);
      jedi_blades(c, jedi_p7(c));  // (800F13BC per blade, part 34)
    }
    CreatureJointTurns(c, dt);  // (800FCD28's end: the joint turns, part 158)
  } else if (cb == kControlKaminoan || cb == kControlKaadu || cb == kControlFalumpaset) {
    // 801013FC (the Kaminoans), 80100A30 (the Kaadu), 80100C38 (the Falumpaset): 800E6BF8, the gravity (0, 8:
    // DAT_801A98B0 / B4, C8 / CC for the animals), the timers, 800F77A4, 800EC0A0 (all above), then with +0x20C
    // 0x1000000 800F3A84(c, 0, 0, -1, 0). No buttons, no landing, no joint turns.
    if (c.f20c & 0x1000000u) ForcePlayerUse(c, 0, 0, -1, 0);  // 800F3A84
    if (cb == kControlKaadu) {
      // 80100A30's end: the call wait +0x77C. At or below 0: a new wait of rand x 1.5259022e-5 (800B9ED4; 0..1 s,
      // DAT_801A98C0) and no call. Else counted down by dt; reaching 0: KaaduBark (rand below 0x8000) or KaaduGrowl
      // at the centre (+0x90, 8006DCD4), then a wait of 1.5 + rand x 1.5259022e-5 x 1.5 (DAT_801A98C4).
      CreatureAI& ai = c.ai;
      if (ai.x77c <= 0.0f) {
        ai.x77c = float(int(GameRand())) * 1.5259022e-5f;
      } else {
        ai.x77c -= dt;
        if (ai.x77c <= 0.0f) {
          SfxPlayName(int(GameRand()) < 0x8000 ? "KaaduBark" : "KaaduGrowl", c.mid);
          ai.x77c = float(int(GameRand())) * 1.5259022e-5f * 1.5f + 1.5f;
          static const bool ktrace = std::getenv("LSW_TRACE_KAADU") != nullptr;  // (not in the original)
          if (ktrace) std::fprintf(stderr, "[kaadu] creature %p calls, next in %.2f s\n", static_cast<void*>(&c), ai.x77c);
        }
      }
    }
  } else if (cb == kControlSuperDroid) {
    // 801016E8 (SuperBattleDroid): the pad's pressed bits read first; 800E6BF8, the gravity (0, 8: DAT_801A992C /
    // 30), the states 0x19 / 0x26 timers, 800F77A4 and 800EC0A0 (all above); state 0x1B (anim +0x7A6 missing or
    // playing) counts +0x714 down to -1 (types 0x1D / 0x1E: 801044F0 meanwhile, never this type); the weapon's draw
    // (800EFE7C / 800F01C4 / 800ED214); 800F99D4(c, pressed 0x40, pressed 0x80, 1, 0, 0); with +0x20C 0x1000000
    // 800F3A84(c, 0, 0, -1, 0); 800FC5C0. No jump, no joint turns.
    CreatureAI& ai = c.ai;
    const int st0 = ai.state;
    if (ai.state == 0x1B && (!slot_has(c, ai.x7a6) || anim_time_of(c, ai.x7a6))) {
      ai.x714 -= dt;
      if (0.0f < ai.x714) {
        if (unsigned(c.type - 0x1D) < 2) protocol_down_anim(c);  // 801044F0
      } else {
        ai.state = -1;
      }
    }
    if (ai.pad) {
      weapon_draw(c, dt);      // 800EFE7C
      weapon_put_away(c, dt);  // 800F01C4
      weapon_fade(c, dt);      // 800ED214
      generic_attacks(c, ai.pad->pressed & 0x40, ai.pad->pressed & 0x80, 1, 0, 0, dt);  // 800F99D4
    }
    if (c.f20c & 0x1000000u) ForcePlayerUse(c, 0, 0, -1, 0);  // 800F3A84
    fall_landing(c);                                            // 800FC5C0
    static const bool strace = std::getenv("LSW_TRACE_SUPER_DROID") != nullptr;  // (not in the original)
    if (strace && st0 != ai.state)
      std::fprintf(stderr, "[super droid] creature %p state %d -> %d (weapon %d, level %.2f)\n", static_cast<void*>(&c),
                   st0, ai.state, int(ai.saber), ai.x6bc);
  } else if (cb == kControlGeonosian) {
    // 80101B58 (the Geonosian): after the timers, 800F77A4 and 800EC0A0: the hover jump 800EF000(c, jump pressed,
    // 0, 0), 800F99D4(c, attack pressed, Force pressed, 0, 1, 0), with +0x20C 0x1000000 800F3A84(c, 0, 0, -1, 0),
    // 800FC5C0, then while hovering (+0x7CB 1) the wings' loop "GeonWingsLp" at the centre (8006DCD4, +0x90).
    // No weapon draw / put-away, no joint turns.
    if (c.ai.pad) {
      const std::uint32_t pressed = c.ai.pad->pressed;
      hover_jump(c, pressed & 0x20, false, dt);                              // 800EF000
      generic_attacks(c, pressed & 0x40, pressed & 0x80, 0, 1, 0, dt);       // 800F99D4
    }
    if (c.f20c & 0x1000000u) ForcePlayerUse(c, 0, 0, -1, 0);                // 800F3A84
    fall_landing(c);                                                         // 800FC5C0
    if (c.ai.x7cb == 1) SfxPlayName("GeonWingsLp", c.mid);                  // 8006DCD4
    static const bool gtrace = std::getenv("LSW_TRACE_GEONOSIAN") != nullptr;  // (not in the original)
    if (gtrace && c.ai.pad && (c.ai.pad->pressed & 0xE0))
      std::fprintf(stderr, "[geonosian] creature %p pressed 0x%X: state %d x7cb %d y %.2f vy %.2f\n",
                   static_cast<void*>(&c), c.ai.pad->pressed, c.ai.state, c.ai.x7cb, c.pos[1], c.vel[1]);
  } else if (cb == kControlGeneric) {
    if (c.f20c & 0x1000000u) ForcePlayerUse(c, 0, 0, -1, 0);
    if (c.ai.pad) {
      weapon_draw(c, dt);
      weapon_put_away(c, dt);
      weapon_fade(c, dt);
      generic_attacks(c, c.ai.pad->pressed & 0x40, c.ai.pad->pressed & 0x80, 1, 1, 0, dt);  // 800F99D4
      if (c.type == 7) jango_rocket(c, c.ai.pad->pressed & 0x10, dt);  // 800FA720(c, pressed 0x10)
      fall_landing(c);
    }
    CreatureJointTurns(c, dt);  // (800FC72C's end: the joint turns, part 158)
  } else if (cb == kControlYoda && c.ai.pad) {
    // 800FDA20 (Yoda): param_7 = info +0xE4 (DAT_801D59B6 0: else 3), the Force's anim info +0xC0 (else 0xF2).
    // Saber away the hover jump 800EF000(c, jump, attack), else 800ED648 with mode 0x18 and param_7 1; the Force
    // (800F68D8 / 800F4E8C / 800F5504; 800F5C34; 800F3A84 with 1; 800F7B44); the spin, the weapon's
    // draw, the state 0x1C timer, the block, the attack behind, the combo; the slam's blade flag (state 0 kind 3:
    // +0x7D0 |= 2); the blade's hits 800F13BC(c, 0, param_7), the saber light, then the fall's landing.
    CreatureAI& ai = c.ai;
    const std::uint32_t pressed = ai.pad->pressed, held = ai.pad->held;
    const int p7 = ExtraOn(2) ? 3 : int(std::int8_t(c.chr->info()->raw[0xE4]));
    if (!yoda_hover) jump_states(c, pressed & 0x20, held & 0x20, 0x18, pressed & 0x40, held & 0x40, 1, dt);
    else hover_jump(c, pressed & 0x20, pressed & 0x40, dt);
    ForceFreeze(c);                                          // 800F68D8
    ForceLift(c, (pressed & 0x80) != 0, (held & 0x80) != 0);  // 800F4E8C
    ForceGrip(c, (pressed & 0x80) != 0, (held & 0x80) != 0);  // 800F5504
    ForceThrow(c, (pressed & 0x80) != 0);  // 800F5C34
    ForcePlayerUse(c, pressed & 0x80, held & 0x80, -1, 1);  // 800F3A84 (anim info +0xC0: unused)
    {
      const std::uint8_t* r = c.chr->info()->raw + 0xC0;  // (purple, DAT_801D59B6: 0xF2)
      ForceHighlight(c, ExtraOn(2) ? 0xF2 : int(std::int16_t(std::uint16_t((r[0] << 8) | r[1]))));  // 800F7B44
    }
    spin_state(c, held & 0x40, dt);
    weapon_draw(c, dt);
    weapon_put_away(c, dt);
    weapon_fade(c, dt);
    if (ai.state == 0x1C) {
      if (0.0f < ai.x6f4) ai.x6f4 -= dt;
      else if (!(held & 0x40)) ai.state = -1;
    }
    block_state(c, pressed & 0x40, held & 0x40, pressed & 0x20, dt);
    attack_behind(c, pressed & 0x40, held & 0x40, dt);
    combo(c, pressed & 0x40, held & 0x40, pressed & 0x20, pressed & 0x80, dt);
    if (ai.state == 0 && ai.x7be == 3) ai.x7d0 |= 2;
    weapon_hits(c, 0, p7);  // 800F13BC
    saber_light(c);         // 800F1ECC
    fall_landing(c);        // 800FC5C0
    CreatureJointTurns(c, dt);  // (+0x1083 = 0, 800FB6B0 / 800FBB08, 800FBF98, 800FC1BC: part 158)
  } else if (cb == kControlDroid) {
    // 800FEBEC (the battle droids): weapon always out (+0x7B4 = 1, +0xF24 |= 0x10000000, after the gravity); state
    // 0x1B (an anim +0x7A6, held while it plays or when it is missing) counts +0x714 down to -1 (types 0x1D / 0x1E:
    // 801044F0 meanwhile, never these); 800F99D4(c, attack pressed, 0, 0, 0, 0); the commander (0x3F): the
    // walkie-talkie 800FAE64 on the Force button; with +0x20C 0x1000000 800F3A84(c, 0, 0, -1, 0); then 800FC5C0.
    CreatureAI& ai = c.ai;
    ai.saber = 1;
    c.f24 |= 0x10000000u;
    if (ai.state == 0x1B && (!slot_has(c, ai.x7a6) || anim_time_of(c, ai.x7a6))) {
      ai.x714 -= dt;
      if (ai.x714 <= 0.0f) ai.state = -1;
      else if (unsigned(c.type - 0x1D) < 2) protocol_down_anim(c);  // 801044F0
    }
    if (ai.pad) {
      generic_attacks(c, ai.pad->pressed & 0x40, false, 0, 0, 0, dt);  // 800F99D4
      if (c.type == 0x3F) walkie_talkie(c, ai.pad->pressed & 0x80, dt);  // 800FAE64
    }
    if (c.f20c & 0x1000000u) ForcePlayerUse(c, 0, 0, -1, 0);
    fall_landing(c);
  } else if (cb == kControlDeka) {
    // 800FF374 (the droideka): guns always out (+0x7B4 = 1, after 800E6BF8; +0xF24 untouched); after the gravity
    // (0, 8), the states 0x19 / 0x26 timers, 800F77A4 and the tube: state 0x1B as the battle droids'; 800F99D4(c,
    // pressed 0x40, pressed 0x80, 0, 0, 0); with +0x20C 0x1000000 800F3A84(c, 0, 0, -1, 0); the roll 800FB364; the
    // shield 800FB548; then 800FC5C0. No jump.
    CreatureAI& ai = c.ai;
    ai.saber = 1;
    if (ai.state == 0x1B && (!slot_has(c, ai.x7a6) || anim_time_of(c, ai.x7a6))) {
      ai.x714 -= dt;
      if (ai.x714 <= 0.0f) ai.state = -1;
      else if (unsigned(c.type - 0x1D) < 2) protocol_down_anim(c);  // 801044F0 (never this type)
    }
    if (ai.pad) generic_attacks(c, ai.pad->pressed & 0x40, ai.pad->pressed & 0x80, 0, 0, 0, dt);  // 800F99D4
    if (c.f20c & 0x1000000u) ForcePlayerUse(c, 0, 0, -1, 0);
    if (ai.pad) deka_roll(c, dt);  // 800FB364
    deka_shield(c, dt);            // 800FB548
    fall_landing(c);
    trace_deka(c);
  } else if (cb == kControlPalpatine) {
    // 8010286C (Palpatine): after the gravity (0, 8), the states 0x19 / 0x26 timers, 800F77A4 and the tube: the jump
    // 800ED648(c, jump pressed, jump held, 0, 0, 0, -1); with +0x20C 0x1000000 the Force 800F3A84(c, pressed 0x80,
    // held 0x80, 0xEE, 1) and 800F7B44(c, 0xEE) (0xF2 with DAT_801D59B6, 0 in the data); the fall's landing
    // (800FC5C0); then the joint turns (+0x1083 = 0, 800FB6B0 / 800FBB08, 800FBF98, 800FC1BC). No attack.
    if (c.ai.pad) {
      const std::uint32_t pressed = c.ai.pad->pressed, held = c.ai.pad->held;
      jump_states(c, pressed & 0x20, held & 0x20, 0, false, false, -1, dt);  // 800ED648
      if (c.f20c & 0x1000000u) {
        const int sp = ExtraOn(2) ? 0xF2 : 0xEE;  // (purple, DAT_801D59B6)
        ForcePlayerUse(c, pressed & 0x80, held & 0x80, sp, 1);  // 800F3A84
        ForceHighlight(c, sp);                                   // 800F7B44
      }
    }
    fall_landing(c);  // 800FC5C0
    CreatureJointTurns(c, dt);
  } else if (cb == kControlPK) {
    // 800FF014 (the PK droid): after the gravity (0, 8), the states 0x19 / 0x26 timers, 800F77A4 and the tube: state
    // 0x1B as the battle droids'; with +0x20C 0x1000000 800F3A84(c, 0, 0, -1, 0); then 800FC5C0. No weapon flag, no
    // jump, no attack, no buttons.
    CreatureAI& ai = c.ai;
    if (ai.state == 0x1B && (!slot_has(c, ai.x7a6) || anim_time_of(c, ai.x7a6))) {
      ai.x714 -= dt;
      if (ai.x714 <= 0.0f) ai.state = -1;
      else if (unsigned(c.type - 0x1D) < 2) protocol_down_anim(c);  // 801044F0 (never this type)
    }
    if (c.f20c & 0x1000000u) ForcePlayerUse(c, 0, 0, -1, 0);
    fall_landing(c);
  } else if (cb == kControlR2) {
    // 800FE5B0 (R2-D2, R4-P17): after the gravity (0, 8), the states 0x19 / 0x26 timers, 800F77A4 and the tube:
    // state 0x1B (knocked down: anim +0x7A6, held while it plays or when it is missing) counts +0x714 down to -1
    // (types 0x1D / 0x1E: 801044F0 meanwhile, never these); the jump 800ED648 with mode 4 (kind 5: the hover) and
    // param_7 -1, no attack; buttons 0x40 / 0x80 pressed: a panel (800FAB34, mask 0x10), else the zap (800FA340);
    // with +0x20C 0x1000000 800F3A84(c, 0, 0, -1, 0); 800FC5C0; then the beep: +0x77C counts down, at 0 "R2D201"
    // (8006DCD4, no sound), and a new wait 800B9ED4 x 1/65535 x 10 + 20 s.
    CreatureAI& ai = c.ai;
    if (ai.state == 0x1B && (!slot_has(c, ai.x7a6) || anim_time_of(c, ai.x7a6))) {
      ai.x714 -= dt;
      if (ai.x714 <= 0.0f) ai.state = -1;
      else if (unsigned(c.type - 0x1D) < 2) protocol_down_anim(c);  // 801044F0
    }
    if (ai.pad) {
      const std::uint32_t pressed = ai.pad->pressed, held = ai.pad->held;
      jump_states(c, pressed & 0x20, held & 0x20, 4, false, false, -1, dt);
      droid_panel(c, pressed & 0xC0, 0x10, dt);  // 800FAB34
      r2_zap(c, pressed & 0xC0, dt);             // 800FA340
    }
    if (c.f20c & 0x1000000u) ForcePlayerUse(c, 0, 0, -1, 0);
    fall_landing(c);
    if (0.0f < ai.x77c) {
      ai.x77c -= dt;
      if (0.0f < ai.x77c) return;
      SfxPlayName("R2D201", c.mid);  // 8006DCD4(.., +0x90)
    }
    ai.x77c = float(int(GameRand())) * 1.5259022e-5f * 10.0f + 20.0f;  // (DAT_801A9710 / 9714 / 9718)
  } else if (cb == kControlProtocol || cb == kControlGonk) {
    // 800FFD70 (C-3PO, TC-14): after the gravity (0, 8), the states 0x19 / 0x26 timers, 800F77A4 and the tube:
    // state 0x1B (knocked down) as R2's, with 801044F0 (the anim by health) meanwhile for types 0x1D / 0x1E; the
    // panel 800FAB34 with mask 0x410 on buttons 0x40 / 0x80; with +0x20C 0x1000000 800F3A84(c, 0, 0, -1, 0); then
    // 800FC5C0. No jump, no attack. 80101F04 (the Gonk droid) is the same without the panel (gravity 0, 8:
    // DAT_801A9954 / 9958).
    CreatureAI& ai = c.ai;
    if (ai.state == 0x1B && (!slot_has(c, ai.x7a6) || anim_time_of(c, ai.x7a6))) {
      ai.x714 -= dt;
      if (ai.x714 <= 0.0f) ai.state = -1;
      else if (unsigned(c.type - 0x1D) < 2) protocol_down_anim(c);  // 801044F0
    }
    if (cb == kControlProtocol && ai.pad) droid_panel(c, ai.pad->pressed & 0xC0, 0x410, dt);  // 800FAB34
    if (c.f20c & 0x1000000u) ForcePlayerUse(c, 0, 0, -1, 0);
    fall_landing(c);
  } else if (cb == kControlBoy) {
    // 800FF9FC (Anakin_Boy, BobaFett_Boy): no weapon; after the gravity (0, 8), the states 0x19 / 0x26 timers and
    // 800F77A4: with +0x20C 0x1000000 800F3A84(c, 0, 0, -1, 0), then the tube 800EC0A0, the jump 800ED648 with
    // mode 0 and no attack (param_7 -1), the vents 800EB3B8 on buttons 0x40 / 0x80, then 800FC5C0.
    if (c.f20c & 0x1000000u) ForcePlayerUse(c, 0, 0, -1, 0);
    tube_check(c);
    if (c.ai.pad) {
      jump_states(c, c.ai.pad->pressed & 0x20, c.ai.pad->held & 0x20, 0, 0, 0, -1, dt);
      vent_crawl(c, c.ai.pad->pressed & 0xC0, dt);  // 800EB3B8
    }
    fall_landing(c);
  } else if (cb == kControlGungan) {
    // 800FE2A0 (the Gungans): after the gravity (0, 8), the states 0x19 / 0x26 timers, 800F77A4 and the tube: the
    // jump 800ED648 with mode 9 (the double jump and the air jump; no flip or slam) and param_7 -1; with +0x20C
    // 0x1000000 800F3A84(c, 0, 0, -1, 0); then 800FC5C0. No attack.
    if (c.ai.pad)
      jump_states(c, c.ai.pad->pressed & 0x20, c.ai.pad->held & 0x20, 9, c.ai.pad->pressed & 0x40,
                  c.ai.pad->held & 0x40, -1, dt);
    if (c.f20c & 0x1000000u) ForcePlayerUse(c, 0, 0, -1, 0);
    fall_landing(c);
  }
}
}  // namespace

std::uint8_t CreatureStateFlags(int state) { return state_flags(state); }
void CreatureDeathDebris(Creature& c, int only, int except, int light_flags) {  // 800D3C18
  death_debris(c, only, except, light_flags);
}
// 800D532C(c, light_flags): all of c's pieces, Grievous (0x71) below 2 hit points without piece DAT_80409444 (60, the
// one 800D407C threw at 1). (Its callers, 800A76AC's deadly surfaces and falls, are not ported.)
void CreatureDebrisAll(Creature& c, int light_flags) {
  death_debris(c, -1, c.type == 0x71 && c.x1085 < 2 ? 0x3C : -1, light_flags);
}

// 800AC534(type, &kind, &special, alt): a table by creature type of the saber kind (blocks, sparks, 800FCD28's
// param_7) and the Force special (local_2c). Types 3 / 0xF / 0x6D / 0x70 and 0x75 with alt (+0xF28 0x40000, the coin
// flip at creation) -> 1 / 0xEC; 4 / 5 / 0xD / 0x5B / 0x5C / 0x61 / 0x6E / 0x6F and 0x75
// without -> 2 / 0xF0; 0x23 / 0x53 / 0x71 -> 3 / 0xF2; 6 / 8 / 0xE / 0x4A / 0x4E -> 0 / 0xEE; others -1 / -1. Every
// caller passes 0x75.
CreatureAttack CreatureAttackValues(int type, bool alt) {
  static const bool trace = std::getenv("LSW_TRACE_ATTACK_VALUES") != nullptr;  // (not in the original)
  static int n = 0;
  if (trace && n++ < 12) std::fprintf(stderr, "[attack values] type 0x%X alt %d\n", type, int(alt));
  const auto in = [type](int lo, int hi) { return lo <= type && type <= hi; };
  if (type == 3 || type == 0xF || type == 0x6D || type == 0x70 || (type == 0x75 && alt)) return {1, 0xEC};
  if (in(4, 5) || type == 0xD || in(0x5B, 0x5C) || type == 0x61 || in(0x6E, 0x6F) || type == 0x75) return {2, 0xF0};
  if (type == 0x23 || type == 0x53 || type == 0x71) return {3, 0xF2};
  if (type == 6 || type == 8 || type == 0xE || type == 0x4A || type == 0x4E) return {0, 0xEE};
  return {-1, -1};
}
bool g_pod_tusk_hit = false;  // DAT_80409448
int CreatureTakeHit(Creature* attacker, Creature& t, int dmg) { return take_hit(attacker, t, dmg); }  // 800D407C
void CreatureShieldHit(Creature* attacker, Creature& t, int dmg) { deka_hit(attacker, t, dmg); }  // 800D4810
void CreatureKnockDown(Creature& c, float t) { knock_down(c, t); }  // 800D4FDC
void CreatureSpecialCancel(Creature& c, int p2) { special_cancel(c, p2); }  // 801261FC

// 800F1220: sparks along the saber after a block: effect info +0xE4 (type 0x75: 800AC534's first value) at each
// blade's two locators and their middle (8000EDD4 + 8000CA1C x 0.5, DAT_801A9208) on world +0x1B8 (800958F8).
// Blades: type 0x4A four (effect 2 for blades 0 / 3, 1 for 1 / 2), type 8 two, else one; 800F10B4(c, ab, k, 0).
void CreatureSaberSparks(Creature& c) {
  int fx = std::int8_t(c.chr->info()->raw[0xE4]);
  if (c.type == 0x75) fx = CreatureAttackValues(0x75, (c.f28 & 0x40000u) != 0).kind;
  const int n = c.type == 0x4A ? 4 : c.type == 8 ? 2 : 1;
  const LevelWorld* w = CurrentWorld();
  for (int k = 0; k < n; ++k) {
    if (c.type == 0x4A) fx = (k == 0 || k == 3) ? 2 : 1;
    int ab[2], kk = 0;
    if (!blade(c, ab, k, kk)) continue;
    float pts[3][3];
    for (int m = 0; m < 3; ++m) {
      pts[0][m] = c.ai.loc[ab[0]][3][m];  // +0x1C4 + idx x 0x40
      pts[2][m] = c.ai.loc[ab[1]][3][m];
      pts[1][m] = (pts[0][m] + pts[2][m]) * 0.5f;
    }
    if (w)
      for (const auto& q : pts) EffectAt(LevelEffects(*w), fx, q);
  }
}

bool CreatureHasAnim(const Creature& c, int idx) { return slot_has(c, idx); }

// 800EF8F4(factor, c, target, slam): the big jump started (not for characters with char flag 0x4000000). The state
// cancelled (800ABA78) and the AI reset (800A2F94); +0x7A0 / +0x7A2 = -1; state 0x24 phase 1 (+0x7DB); the flight
// anim 0x14 / 0xB / 7 (the first the slot has) for its time (80092E18 mode 1), no such anim -> 1.0 s with the fall
// anim (6), else the anim reset (80095558(-1)); +0x714 = 0; start = the position, end = the target (type 0xF: y less
// +0x101C x +0xB8); facing (+0x27E / +0x1068 / +0x1066) toward it (8000ABDC); +0xF28 bit 0x4000 = slam; the jump
// sound 800E356C(c, 2); +0xF30 = factor (below 0: 0); +0x440 |= 0x20.
void CreatureBigJump(Creature& c, float factor, const float target[3], unsigned slam) {
  if (c.chr->flags() & 0x4000000u) return;
  special_cancel(c, 0);  // 800ABA78
  ai_reset(c);           // 800A2F94
  CreatureAI& ai = c.ai;
  ai.x7a0 = -1;
  ai.forced = -1;
  ai.state = 0x24;
  ai.x7db = 1;
  ai.x7a6 = slot_has(c, 0x14) ? 0x14 : slot_has(c, 0xB) ? 0xB : 7;
  ai.x718 = anim_time(c, ai.x7a6);  // 80092E18(0, 0, type, anim, 1)
  if (ai.x718 == 0.0f) {
    ai.x718 = 1.0f;  // DAT_801A91AC
    ai.x7a6 = 6;
  } else {
    AnimStateInit(c.anim, -1);
  }
  ai.x714 = 0.0f;
  std::memcpy(ai.x5ec, c.pos, sizeof ai.x5ec);
  std::memcpy(ai.x5f8, target, sizeof ai.x5f8);
  if (c.type == 0xF) ai.x5f8[1] -= c.height * c.scale;
  const std::uint16_t a = std::uint16_t(NuAtan2D(target[0] - ai.x5ec[0], target[2] - ai.x5ec[2]));
  c.ry = a;
  c.yaw_want = a;
  c.f28 = ((slam & 1u) << 14) | (c.f28 & ~0x4000u);
  c.yaw = a;
  jump_sound(c, 2);  // 800E356C (big jump)
  c.xf30 = factor < 0.0f ? 0.0f : factor;
  c.x440 |= 0x20u;
  if (trace_big_jump())
    std::fprintf(stderr, "[bigjump] frame %d: creature %d (type 0x%X) from (%.2f %.2f %.2f) to (%.2f %.2f %.2f), anim 0x%X %.2f s, "
                 "factor %.2f%s\n", g_creature_frames, c.index, c.type, ai.x5ec[0], ai.x5ec[1], ai.x5ec[2], ai.x5f8[0], ai.x5f8[1],
                 ai.x5f8[2], ai.x7a6, ai.x718, c.xf30, slam ? ", slam" : "");
}

static void spawn_resets(Creature& c);

// 8012A718(c, node): an AI on a special link put at a node when it is out of view. Only without +0x208 0x400 and
// either not drawn for 1 s (+0xF34 >= DAT_804099AC) or, not drawn and without +0xF24 8, while the player swap timer
// DAT_804099B0 runs (8012A76C). The test: the sphere of radius +0x1F0 (radius x yscale) at the node
// raised by it (80023F80 with the identity 801B0F08) outside the view. Then the position (+0x2F0 = the creature: its
// +0x6C), +0xA8 / +0x90 / +0x9C (also 803E04C4) = it, velocity 0 (801D5964), the floor probe (800A34B0) and snap
// (800ABA9C(c, 0)), +0x347 = 0, +0x108A / +0x108B = 0, +0x108C = 0 (DAT_801ACF0C), the state cancelled (800ABA78) and
// the AI reset (800A2F94). True when moved.
bool CreatureWarpToNode(Creature& c, const float node[3]) {
  if (c.f208 & 0x400u) return false;
  const float swap_timer = g_rejoin_t;  // DAT_804099B0
  if (!(1.0f <= c.xf34 || (!c.drawn && !(c.f24 & 8u) && 0.0f < swap_timer))) return false;
  const float hy = c.box_h;  // +0x1F0
  const float p[3] = {node[0], node[1] + hy, node[2]};
  if (!NuViewSphereOutside(hy, p, nullptr)) return false;
  std::memcpy(c.pos, node, sizeof c.pos);
  std::memcpy(c.mid, c.pos, sizeof c.mid);
  std::memcpy(c.prev_pos, c.pos, sizeof c.prev_pos);
  c.vel[0] = c.vel[1] = c.vel[2] = 0.0f;
  CreatureFloorProbe(c);         // 800A34B0
  CreatureSnapToFloor(c, 0);     // 800ABA9C
  c.x347 = 0;
  c.x108a = c.x108b = 0;
  c.x108c = 0.0f;
  special_cancel(c, 0);  // 800ABA78
  ai_reset(c);           // 800A2F94
  if (std::getenv("LSW_TRACE_SPECIAL_LINKS"))  // (not in the original)
    std::fprintf(stderr, "[speclink] frame %d: creature %d (type 0x%X) warped to (%.2f %.2f %.2f)\n", g_creature_frames,
                 c.index, c.type, node[0], node[1], node[2]);
  return true;
}

// 8012A2EC (DAT_80408D30, 8008794C before the script): an AI stuck at a wall for 2 s (+0x1E8 > DAT_801ACEF8) back to
// its checkpoint (+0x1DC, set by 800D1174 with +0x20C 0x40000): alive, off a path link (+0x3B8 0x8000), char flag
// 0x8000000 clear. With char flag 0x4000000 it is put there (+0x9C / +0x6C, velocity 0, 800A3224, +0x1E8 = 0),
// else the big jump there (800EF8F4(0.5, c, +0x1DC, 0)). Always returns 0.
void CreatureStuckReturn(Creature& c) {
  if (c.dead || (c.x3b8 & 0x8000u) || !(c.f20c & 0x40000u) || (c.chr->flags() & 0x8000000u)) return;
  if (!(2.0f < c.x1e8)) return;
  if (std::getenv("LSW_TRACE_SPECIAL_LINKS"))  // (not in the original)
    std::fprintf(stderr, "[speclink] frame %d: creature %d (type 0x%X) stuck %.2f s: back to (%.2f %.2f %.2f)\n",
                 g_creature_frames, c.index, c.type, c.x1e8, c.x1dc[0], c.x1dc[1], c.x1dc[2]);
  if (!(c.chr->flags() & 0x4000000u)) {
    CreatureBigJump(c, 0.5f, c.x1dc, 0);  // DAT_801ACEFC
    return;
  }
  std::memcpy(c.prev_pos, c.x1dc, sizeof c.prev_pos);
  std::memcpy(c.pos, c.x1dc, sizeof c.pos);
  c.vel[0] = c.vel[1] = c.vel[2] = 0.0f;
  spawn_resets(c);  // 800A3224
  c.x1e8 = 0.0f;    // DAT_801ACF00
}

// 80103DC0: +0x796 = one of 0x1D / 0x1E / 0x1F the slot has (in that order), by 800B9ED4 / (0xFFFF / n + 1) and
// not the last one when there are two or more. (None: the original keeps an unset stack word; STAND-IN 0x1D.)
void CreaturePickBlockAnim(Creature& c) {
  int list[3], n = 0;
  for (int a = 0x1D; a <= 0x1F; ++a)
    if (slot_has(c, a)) list[n++] = a;
  int v = n ? list[0] : 0x1D;
  if (1 < n) {
    do v = list[int(GameRand()) / (0xFFFF / n + 1)];
    while (v == c.ai.x796);
  }
  c.ai.x796 = std::int16_t(v);
}

static void spawn_resets(Creature& c);

// The surface table's flags (801DCA34: 8 bytes per surface, u16 at +6): 8 darker and 0x10 brighter light
// (800D149C), the others used by code not ported.
static unsigned SurfaceFlags(int s);
namespace { unsigned SurfaceFlagsOf(int s) { return SurfaceFlags(s); } }
unsigned CreatureSurfaceFlags(int s) { return SurfaceFlags(s); }
static unsigned SurfaceFlags(int s) {
  static const std::uint16_t kFlags[30] = {0x0, 0x1, 0x2, 0x8, 0x0, 0x0, 0x10, 0x0, 0x0, 0x12, 0xA, 0x3, 0x20, 0x20, 0x0,
                                           0x8, 0x0, 0x0, 0x21, 0x0, 0x0, 0x0, 0x80, 0x100, 0x20, 0x22, 0x0, 0x2, 0x200, 0x280};
  return (s >= 0 && s < 30) ? kFlags[s] : 0u;
}

// 800D1174 (800D197C every frame; also at a landing that jumps again): the last safe position. Not dead, +0x7D5 0,
// not resting (+0x20C 0x20000000): +0x1D0 = the position. On the ground (or char flag 0x10000 with +0x7CB 1), with a
// floor, no platforms (+0x107A, +0x282), the foot (+0x1B0) above floor - 0.1 (DAT_801A5080), a surface without flags
// 0x81 (801DCA34 +6) and a flagged type without bit 1 (801DCB28 +2): +0x1C4 = the position, +0x750 = 0; on a path
// link (+0x3B8 0x8000) whose record's +4 / +8 are 0 the checkpoint (+0x1DC, +0x20C |= 0x40000, DAT_80409434 + 1 for
// non-players); players 0 / 1 with sock records also copy it to the AI's +0x610 (not ported: no reader
// here). Otherwise (in the air, or the tests failing): a player over a flagged type with bit 1 keeps +0x750 counting
// (at its start +0x780 = y), else +0x750 = 0; with level flag 0x20, or in area 3 / level 0x4D over a floor, +0x1C4 = the
// position. Last: with +0x20C 0x40000 and not a player, +0x1C4 = +0x1DC.
static void safe_position(Creature& c, float dt) {
  auto type_bit1 = flagged_type_bit1;  // 801DCB2A
  CreatureAI& ai = c.ai;
  if (!c.dead && ai.x7d5 == 0 && !(c.f20c & 0x20000000u)) {
    std::memcpy(c.x1d0, c.pos, sizeof c.x1d0);
    const int ft = std::int8_t(c.flagged_type);
    const int sf = std::int8_t(c.surface);
    bool safe = false;
    if (c.grounded || ((c.chr->flags() & 0x10000u) && ai.x7cb == 1)) {
      safe = c.floor != 2000000.0f && c.floor_platform == -1 && c.platform == -1 && c.floor - 0.1f < c.foot[1] &&
             sf != -1 && !(SurfaceFlags(sf) & 0x81) && !type_bit1(ft);
    }
    if (safe) {
      std::memcpy(c.x1c4, c.pos, sizeof c.x1c4);
      ai.x750 = 0.0f;
      if (c.x3b8 & 0x8000u) {
        // On a link (+0x3B0) whose +4 / +8 are both 0: the checkpoint.
        const AiSys* s = AISys();
        const AiLink* l = nullptr;
        if (s && 0 <= c.x3ac && std::size_t(c.x3ac) < s->paths.size()) {
          const AiPath& p = s->paths[std::size_t(c.x3ac)];
          if (0 <= c.x3b0 && std::size_t(c.x3b0) < p.links.size()) l = &p.links[std::size_t(c.x3b0)];
        }
        if (l && l->f4 == 0 && l->f8 == 0) {
          std::memcpy(c.x1dc, c.pos, sizeof c.x1dc);
          const std::uint32_t was = c.f20c;
          c.f20c |= 0x40000u;
          static int checkpoints = 0;  // DAT_80409434 (its readers not looked for)
          if (!(was & 0x1000000u)) ++checkpoints;
        }
      }
    } else {
      if ((c.f20c & 0x1000000u) && type_bit1(ft)) {
        if (ai.x750 <= 0.0f) ai.x780 = c.pos[1];
        ai.x750 += dt;
      } else {
        ai.x750 = 0.0f;
      }
      const LevelWorld* w = CurrentWorld();
      const std::uint32_t lf = (w && w->entry) ? w->entry->flags() : 0;
      if ((lf & 0x20) || (((w && w->area == 3) || (w && w->level == 0x4D)) && c.floor != 2000000.0f))
        std::memcpy(c.x1c4, c.pos, sizeof c.x1c4);
    }
  }
  if ((c.f20c & 0x1040000u) == 0x40000u) std::memcpy(c.x1c4, c.x1dc, sizeof c.x1c4);
}

// 801038E8(a, b, rate): a eased toward b by min(rate x dt, 1) (DAT_801A9A10).
static float ease(float a, float b, float rate, float dt) {
  float k = float(double(rate) * dt);
  if (1.0f < k) k = 1.0f;
  return float(double(float(b - a)) * k + a);
}

void CreatureLightUpdate(Creature& c, float dt) {  // 800D149C
  const LevelWorld* w = CurrentWorld();
  RtlSampleAt(1.0f, w ? w->rtl.get() : nullptr, &c.rtl, c.mid, nullptr, -1);  // DAT_801A5088, at +0x90
  // The surface fades: targets 1 on a floor whose surface (801DCA34 + 8 x +0x289, u16 at +6) has flag 8 (+0x70C)
  // or 0x10 (+0x710), else 0; 3 per second (DAT_801A5094).
  float t70c = 0.0f, t710 = 0.0f;
  if (c.floor != 2000000.0f) {  // DAT_801A508C
    const unsigned f = SurfaceFlags(std::int8_t(c.surface));
    if (f & 8) t70c = 1.0f;
    if (f & 0x10) t710 = 1.0f;
  }
  auto fade = [&](float& v, float to) {
    if (to < v) {
      v = v - dt * 3.0f;
      if (v < to) v = to;
    } else if (v < to) {
      v = dt * 3.0f + v;
      if (to < v) v = to;
    }
  };
  fade(c.ai.x70c, t70c);
  fade(c.ai.x710, t710);
  const bool snap = (c.f28 & 0x100000u) != 0;  // (set by 800A3224)
  for (int k = 0; k < 3; ++k)
    c.light_amb[k] = snap ? c.rtl.amb[k] : ease(c.light_amb[k], c.rtl.amb[k], 5.0f, dt);  // DAT_801A5098
  for (int i = 0; i < 3; ++i) {
    for (int k = 0; k < 3; ++k) {
      c.light_col[i][k] = snap ? c.rtl.col[i][k] : ease(c.light_col[i][k], c.rtl.col[i][k], 5.0f, dt);
      c.light_dir[i][k] = snap ? c.rtl.dir[i][k] : ease(c.light_dir[i][k], c.rtl.dir[i][k], 5.0f, dt);
    }
    float* d = c.light_dir[i];
    if (d[0] == 0.0f && d[1] == 0.0f && d[2] == 0.0f) d[0] = c.rtl.dir[i][0], d[1] = c.rtl.dir[i][1], d[2] = c.rtl.dir[i][2];
    else {  // 8000CB74
      const double l = gc::fn_8000ECA4(double(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
      double sc = 0.0;
      if (sc < l) sc = float(1.0 / l);
      for (int k = 0; k < 3; ++k) d[k] = float(double(d[k]) * sc);
    }
  }
  c.f28 &= ~0x100000u;
}

int g_creature_frames = 0;  // DAT_8040AFC4

// 800D3ACC: the fade +0x1050 = 0 on the mode's first frame (DAT_8040AFC4 0) or at the level entry's +0x84 and
// beyond, 1 within +0x80, else 1 - (d - near) / (far - near). Then (from the second frame, not type 0x75) the
// draw layers +0x1060: dead (+0x28F) the info's +0xAC (layers_dead) when not 0, else by the camera distance
// +0x1048: the info's +0xA0 (high) up to +0xB0, +0xA4 (medium) up to +0xB4, else +0xA8 (low). Type 0x43 adds 0x40
// (0x20 with +0xF28 0x40000); type 0x71 below 2 hit points (+0x1085) drops 0x10.
static void creature_fade(Creature& c) {
  const std::uint8_t* e = CurrentWorld() && CurrentWorld()->entry ? CurrentWorld()->entry->raw : nullptr;
  float f = 0.0f;  // (801A511C)
  if (g_creature_frames != 0 && e) {
    const float d = c.cam_d, nearz = bef32(e + 0x80), farz = bef32(e + 0x84);
    if (d < farz) f = nearz < d ? 1.0f - (d - nearz) / (farz - nearz) : 1.0f;  // (801A5120)
  }
  c.fade = f;
  if (g_creature_frames < 1 || c.type == 0x75) return;
  // (The dead branch reads the info of the slot's type (+0x60's first short, table DAT_80408DF0 +0x20 x 0x48):
  // the creature's own.)
  const CharInfo* ci = c.chr->info();
  std::uint32_t l = c.dead ? ci->layers_dead : 0u;
  if (!c.dead || l == 0) {
    const float d = c.cam_d;
    if (bef32(ci->raw + 0xB4) < d) l = ci->layers_low;
    else if (bef32(ci->raw + 0xB0) < d) l = ci->layers_medium;
    else l = ci->layers_high;
  }
  static const bool trace_layers = std::getenv("LSW_TRACE_LAYERS") != nullptr;  // (not in the original)
  if (trace_layers && l != c.layers)
    std::fprintf(stderr, "[layers] creature %d (type 0x%X) at %.2f: 0x%X -> 0x%X\n", c.index, c.type, c.cam_d, c.layers, l);
  c.layers = l;
  if (c.type == 0x43) {
    c.layers |= (c.f28 & 0x40000u) ? 0x20u : 0x40u;
  } else if (c.type == 0x71 && c.x1085 < 2) {
    c.layers &= ~0x10u;
  }
}

// ---- Free play's character switch (800A5DBC, 800A41D8) ----

void CreatureSetCharacter(Creature& c, int type, int old_type) {  // 800A41D8
  if (type == c.type || type < 0 || type >= 0x85 || !CharModelLoaded(type)) return;
  // Kept across: the link (+0x3AC..+0x3C0), +0x1085 / +0x1084, +0x20C 0x40000, +0xF28 0x20, +0x40A / +0x40B, +0x450,
  // +0xF2C, the vertical speed (+0x7C) unless set on the floor, +0xF38.
  const int x3ac = c.x3ac, x3b0 = c.x3b0;
  const std::uint8_t x3b4 = c.x3b4;
  const std::uint32_t x3b8 = c.x3b8;
  const float x3bc = c.x3bc, x3c0 = c.x3c0;
  const std::int8_t hp = c.x1085, hp0 = c.x1084;
  const std::uint32_t f20c = c.f20c, f28 = c.f28, x450 = c.x450, xf2c = c.xf2c;
  const std::uint8_t x40a = c.x40a, x40b = c.x40b;
  const float vy = c.vel[1];
  const int xf38 = c.xf38;
  const CharEntry& e = Char(type);
  c.type = type;
  c.slot = CharModelSlot(type);  // +0x60
  c.chr = &e;                    // +0x64
  CreatureAIReset(c);            // 800A3650
  c.x3ac = x3ac, c.x3b0 = x3b0, c.x3b4 = x3b4, c.x3b8 = x3b8, c.x3bc = x3bc, c.x3c0 = x3c0;
  c.f28 = (f28 & 0x20u) | (c.f28 & ~0x20u);
  c.x40a = x40a, c.x40b = x40b;
  c.x450 = x450;
  c.xf2c = xf2c;
  c.xf38 = xf38;
  c.layers = e.info()->layers_high;  // +0x1060 = info +0xA0 (+0x1024 = 1)
  c.ai.x7d6 = e.info()->raw[0xC3];
  c.ai.x7d7 = 4;
  special_cancel(c, 0);  // 801261FC
  spawn_resets(c);       // 800A3224 (its 800ABC50: the entry's scale and cylinder)
  AnimStateInit(c.anim, -1);  // 80095558(c + 8, -1)
  ai_reset(c);                // 800A2F94
  CreatureBoxSize(c);  // 800D5090 / 800D4CD0
  c.ai.x6f8 = 2.0f;   // (DAT_8019FB68)
  c.ai.x764 = 1.0f;   // (DAT_8040902C)
  c.f28 |= 0x100000u;
  CreatureFloorProbe(c);  // 800A34B0
  // On the floor (level flag 0x20 off, a floor): type 0xF (the hover) sits its height lower; from 0xF, the box's
  // bottom (+0x18C) less the height + 0.1; at or under the floor + 0.1: on it (+0.1). Then +0x7C = -1.
  bool on_floor = false;
  const LevelWorld* w = CurrentWorld();
  if (!(w && (w->flags & 0x20)) && c.floor != 2000000.0f) {  // (DAT_8019FB6C)
    const float h = c.height * c.scale;
    if (type == 0xF) c.pos[1] -= h, c.mid[1] -= h;
    if (old_type == 0xF) c.pos[1] = c.mid[1] = c.box_min[1] - h + 0.1f;  // (+0x94 / +0x70 / +0xAC)
    if (h + c.pos[1] <= c.floor + 0.1f) {  // (DAT_8019FB70)
      on_floor = true;
      c.pos[1] = c.mid[1] = c.floor - h + 0.1f;
    }
    c.vel[1] = -1.0f;  // (DAT_8019FB74)
  }
  ForceCreatureReset(c);  // 80126F7C
  c.x1085 = hp;
  c.f28 &= ~0x80u;
  c.x1084 = hp0;
  c.f20c = (f20c & 0x40000u) | (c.f20c & ~0x40000u);
  // +0xF20 = 0 (not kept); AI +0x6BC 1 with the saber, else 0; +0x7CC 0.
  c.ai.x6bc = c.ai.saber ? 1.0f : 0.0f;
  c.ai.x7cc = 0;
  if (on_floor) c.ai.x6e8 = 0.2f;  // (DAT_804097B0)
  else c.vel[1] = vy;
  if (type == 0x75) random_looks_0x75(c);  // 800A2D48
  else if (type == 0x43) c.f28 = (GameRand() < 0x8000 ? 0x40000u : 0u) | (c.f28 & ~0x40000u);
}

namespace {
// 801D5358: free play's switch order, {type, 0} x 56.
const std::uint8_t kSwitchOrder[56] = {
    0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x61, 0x07, 0x08, 0x09, 0x0A, 0x0D, 0x5B, 0x0E, 0x0F, 0x12, 0x21, 0x14, 0x35,
    0x15, 0x16, 0x17, 0x18, 0x19, 0x1C, 0x1D, 0x1E, 0x23, 0x53, 0x2C, 0x3E, 0x48, 0x63, 0x4A, 0x4E, 0x5F, 0x62, 0x64,
    0x65, 0x66, 0x67, 0x68, 0x69, 0x2B, 0x4D, 0x3F, 0x40, 0x41, 0x06, 0x6D, 0x6E, 0x6F, 0x70, 0x71, 0x7C, 0x43};
bool trace_switch() {
  static const bool on = std::getenv("LSW_TRACE_SWITCH") != nullptr;  // (not in the original)
  return on;
}
}  // namespace

void CreatureFreePlaySwitch(Creature& c, int dir, bool sound, float dt) {  // 800A5DBC
  const LevelWorld* w = CurrentWorld();
  if (!w || w->area == kAreaMap) return;  // (world +0x19C == 0x15)
  if (AreaFlag1()) return;  // (DAT_8040AFB8)
  if (!GameFreePlay()) return;  // DAT_804091F8
  CreatureAI& ai = c.ai;
  const bool minicut = GameCameraCut() != 0;  // DAT_8040AFA8
  // 800AFF48's pad (801D5768: none here), states 0x12 / 0x24, dead: the repeat reset.
  if ((minicut && (c.f20c & 0x1800000u) == 0x1000000u) || c.dead || !ai.pad || ai.state == 0x12 ||
      ai.state == 0x24) {
    ai.x764 = 1.0f;  // (DAT_8040902C)
    return;
  }
  const int old_type = c.type;
  bool back = false, on = false;
  float keep;
  if (dir != 0) {
    if (dir <= 1) back = true;
    else on = true;
    keep = ai.x764;
  } else {
    const GamePad& g = *ai.pad;
    back = (g.pressed & 0x100u) != 0, on = (g.pressed & 0x400u) != 0;  // L / R (+0x08)
    if (back && on) back = on = false;
    if (!back && !on && (c.f20c & 0x1000000u)) {
      back = (g.held & 0x100u) != 0, on = (g.held & 0x400u) != 0;  // held (+0x04)
      if (back && on) back = on = false;
      if (back || on) {
        ai.x764 -= dt;  // (DAT_80408E9C)
        if (0.0f < ai.x764) back = on = false;  // (DAT_8019FC50)
        else ai.x764 = 0.25f;  // (DAT_80409030)
      } else {
        ai.x764 = 1.0f;
      }
    }
    keep = ai.x764;
  }
  if (!back && !on) return;
  int i = 0;
  while (i < 56 && kSwitchOrder[i] != c.type) ++i;
  if (i >= 56) return;
  bool found = false;
  int steps = 0, t = c.type;
  do {
    if (back) i = i == 0 ? 55 : i - 1;
    else i = i == 55 ? 0 : i + 1;
    ++steps;
    t = kSwitchOrder[i];
    // The model loaded; then (the 801D5359 byte 0) a hub character (800AC340) that is unlocked (800AC304).
    found = CharModelLoaded(t) && CharHubIndex(t) != -1 && CharUnlocked(t);
  } while (steps <= 0x38 && !found && t != c.type);
  if (steps > 0x37) return;
  CreatureSetCharacter(c, t, old_type);  // 800A41D8
  const Creature* p0 = g_players[0];  // (801D5338 / 801D533C)
  const Creature* p1 = g_players[1];
  CharPickPlayers(false, p0 ? p0->type : -1, p1 ? p1->type : -1, w->entry ? w->entry->flags() : 0u);  // 800AB428
  ai.x764 = keep;
  if (trace_switch())
    std::fprintf(stderr, "[switch] creature %d: type 0x%02X -> 0x%02X (%s)\n", c.index, old_type, c.type,
                 back ? "back" : "on");
  if (sound) SfxPlayName("ToggleChar", c.mid);  // 8006DCD4(.., +0x90)
}

// 80128D58 after each creature's 8008794C. Not the pad's creature, not hovering (+0x347): pushing (+0xF24 0x20000) or
// on its link (+0x3B8 0x8000) longer than 0.1 s against a wall (+0x1E8, DAT_804099B8): a character of category 0, 1
// or 3-6 (800CC284) jumps (pad +0x08 |= 0x20, +0x1E8 = 0); others mark the route closed (+0x440 0x100). The pad's
// creature only jumps (after 0.1 s). Then, outside free play or for a script creature: closed -> the next path set
// (8008F660). In free play (not the pad's creature, AI state not 0xC): no set chosen this frame (+0x440 0x400) ->
// +0x40A = 0xFF, +0x1076 = -1, +0xF2C = 0; not closed -> +0x1076 = -1, +0xF2C = 0, +0xF28 &= ~0x200000; closed by
// other flags than the last (+0x450 against +0xF2C) or not tried (+0x1076 -1): +0x1076 = the type, +0x1089 = +0x40B,
// AI +0x764 = 0; then AI +0x764 counts down: at 0 the next character (800A5DBC(c, 1)), +0x764 = 0 (0.25 drawn);
// back at the first type: the one before (800A5DBC(c, -1)), the next set, and with the sets round too (+0x1089 =
// +0x40B) +0xF28 |= 0x200000 (gave up). Closed again by other flags after giving up: reset.
void AIStuckLink(Creature& c, float dt) {
  // LSW_TRACE_PATH_SETS (not in the original): the closed route's changes (+0x440 0x100 against last frame's).
  static const bool tr = std::getenv("LSW_TRACE_PATH_SETS") != nullptr;
  static std::uint8_t closed_was[256] = {};
  if (tr && c.index >= 0 && c.index < 256) {
    const std::uint8_t now = (c.x440 & 0x100u) ? 1 : 0;
    if (now != closed_was[c.index])
      std::fprintf(stderr, "[pathset] creature %d type %d: route %s (link %d flags %08X set %d)\n", c.index, c.type,
                   now ? "closed" : "open", c.x3b0, c.x450, c.x40a == 0xFF ? -1 : int(c.x40a));
    closed_was[c.index] = now;
  }
  bool jump = false;
  if (!(c.f20c & 0x1000000u)) {
    if (c.x347 == 0 && ((c.f24 & 0x20000u) || ((c.x3b8 & 0x8000u) && 0.1f < c.x1e8))) {  // DAT_804099B8
      if (CreatureCategory(c, 0) || CreatureCategory(c, 1) || CreatureCategory(c, 3) || CreatureCategory(c, 4) ||
          CreatureCategory(c, 5) || CreatureCategory(c, 6))
        jump = true;
      else
        c.x440 |= 0x100u;
    }
  } else if (0.1f < c.x1e8) {
    jump = true;
  }
  if (jump) {
    if (c.ai.pad) c.ai.pad->pressed |= 0x20u;
    c.x1e8 = 0.0f;  // DAT_801ACE90
  }
  if (!GameFreePlay() || (c.f208 & 0x400u)) {
    if (c.x440 & 0x100u) AIPickPathSet(c);
    return;
  }
  if ((c.f20c & 0x1000000u) || c.ai.state == 0xC) return;
  if (c.x440 & 0x400u) {
    c.x40a = 0xFF;
    c.x1076 = -1;
    c.xf2c = 0;
  } else if (!(c.x440 & 0x100u)) {
    c.x1076 = -1;
    c.xf2c = 0;
    c.f28 &= ~0x200000u;
  } else if (!(c.f28 & 0x200000u)) {
    if (c.x1076 == -1 || c.xf2c != c.x450) {
      c.x1076 = std::int16_t(c.type);
      c.x1089 = c.x40b;
      c.ai.x764 = 0.0f;  // DAT_801ACE90
      c.xf2c = c.x450;
    }
    c.ai.x764 -= dt;  // DAT_80408E9C
    if (c.ai.x764 <= 0.0f) {
      CreatureFreePlaySwitch(c, 1, false, dt);
      c.ai.x764 = c.drawn ? 0.25f : 0.0f;  // DAT_801ACEA0 / DAT_801ACE90
      if (c.x1076 == std::int16_t(c.type)) {
        CreatureFreePlaySwitch(c, -1, false, dt);
        c.x1076 = std::int16_t(c.type);
        AIPickPathSet(c);
        if (c.x1089 == c.x40b) c.f28 |= 0x200000u;
      }
    }
  } else if (c.xf2c != c.x450) {
    c.x1076 = -1;
    c.f28 &= ~0x200000u;
    c.xf2c = 0;
  }
}

void CreatureUpdate(float dt) {  // 800D197C's pass
  ForceNearby();  // 801269AC (800D197C's first call)
  // 800ABCC8 (the pad players), then 80128D58 (the AI): aisys +0x1380 / +0x1384 (800875F8: its antinode
  // follow in AIAwareBegin; the rest of it not ported), then 8008794C per live creature with an AI record: of it only the script part is ported.
  if (AiSys* s = AISys()) {
    s->p1 = s->p2 = nullptr;
    for (int k = 0; k < 2; ++k)
      if (g_players[k] && (g_players[k]->f20c & 0x1000000u)) (s->p1 ? s->p2 : s->p1) = g_players[k];
    AIAwareBegin(*s);
    for (int i = 0; i < g_count; ++i) {
      Creature& c = g_creatures[i];
      if ((c.f20c & 0x80080000u) != 0x80080000u || c.dead) {
        AIAwareMark(c);
        continue;
      }
      AIPrepare(c);
      AIMoveTrack(*s, c, dt);  // (8008794C's first part)
      // 8008794C: once (+0x440 0x4000) the state "Initialise" runs one tick, then the state before it again.
      if (!(c.x440 & 0x4000u)) {
        ScpState* was = c.script.state;
        if (AIScriptGotoState(c.script, "Initialise")) {
          AIScriptTick(0.0f, s, &c.script, c.script);
          if (was) {  // 800838EC
            c.script.pending = nullptr;
            c.script.state = was;
            c.script.action = was->actions.empty() ? -1 : 0;
            if (!was->actions.empty()) c.script.flags |= 0x80000000u;
          }
        }
        c.x440 |= 0x4000u;
      }
      // 8012A2EC (DAT_80408D30) first (it always returns 0); the script not for a pad's creature.
      CreatureStuckReturn(c);
      if ((c.f20c & 0x1800000u) != 0x1000000u && c.script.script) AIScriptTick(dt, s, &c.script, c.script);
      AIMoveUpdate(dt, *s, c, (CurrentWorld()->flags & 0x20) != 0);
      AIStuckLink(c, dt);  // (80128D58 after 8008794C)
      AIButtons(c, dt);
      AIAwareMark(c);
    }
    AIAwareEnd(dt);  // 8008FCD0, the crowd 80088CD8 / 8008911C (+ 80088AAC), 80127FF8
  }
  // 800D197C's first two loops: +0x102C, +0x1044 and AI +0x6B0 count down.
  for (int i = 0; i < g_count; ++i) {
    Creature& c = g_creatures[i];
    if (!live(c)) continue;
    // 800D197C's first loop (+0x208 0x400 or no AI record): +0x7E5 = +0x7E6, or DAT_8040B004 when it is -1.
    if (c.f208 & 0x400u) c.ai.move_type = std::uint8_t(c.ai.x7e6 == -1 ? g_playtype : c.ai.x7e6);
    if (0.0f < c.x102c) c.x102c -= dt;
    if (0.0f < c.x1044) c.x1044 -= dt;
    if (0.0f < c.ai.x6b0) c.ai.x6b0 -= dt;
  }
  // 800D197C's players (801D5338, 8): AI +0x6F8 (the icon's highlight: 2 s after a character switch) and +0x754 (the
  // swap's 0.5 s lock, 800EC68C; 800D1B50) count down. First AI +0x7B0 bit 0x4000000 = a vehicle area (DAT_8040AFB8) and slot 0 / 1 without the
  // player bit (the dropped-out one is left out of the play), else cleared.
  for (Creature* p : g_players) {
    if (!p || (p->f20c & 0x80080000u) != 0x80080000u) continue;
    const bool off = AreaFlag1() && p->player < 2 && !(p->f20c & 0x1000000u);
    p->ai.x7b0 = (p->ai.x7b0 & ~0x4000000u) | (off ? 0x4000000u : 0u);
    if (0.0f < p->ai.x6f8) p->ai.x6f8 -= dt;
    if (0.0f < p->ai.x754) p->ai.x754 -= dt;
  }
  // 800D197C's order: first the creatures with +0x208 0x400 (spawned; or no AI record) by index, then the player
  // list 801D5338 (8 entries) in its order; each gets 800A696C. (No live creature is neither on the disc. The port
  // keeps the later all-creature loop's steps (80106398 .. 8010A0D8) in this one, so they follow this order too.)
  Creature* order[kCreatureMax + 8];
  int norder = 0;
  for (int i = 0; i < g_count; ++i)
    if (g_creatures[i].f208 & 0x400u) order[norder++] = &g_creatures[i];
  for (Creature* p : g_players)
    if (p && !(p->f208 & 0x400u)) order[norder++] = p;
  for (int oi = 0; oi < norder; ++oi) {
    Creature& c = *order[oi];
    if ((c.f20c & 0x80080000u) != 0x80080000u || !c.slot || !c.chr) continue;
    const CharInfo* ci = c.chr->info();
    const bool controlled = (c.f20c & 0x1800000u) == 0x1000000u && c.ai.pad;
    if (c.ai.pad) {
      // 800D197C: the free-play character switch (800A5DBC) first: for its player (+0x20C 0x1000000; after 800ABD50,
      // the pad's rumble record aged) with the sound, for others with a Nu pad without.
      if (c.ai.pad->pad && (c.f20c & 0x1000000u)) GamePadRumbleAge(*c.ai.pad, dt);
      if (c.ai.pad->pad) CreatureFreePlaySwitch(c, 0, (c.f20c & 0x1000000u) != 0, dt);
      // 800A696C: the stick (the pad's, or the AI's toward +0x330), then the mover by +0x7E5. First, for every
      // creature, dead or not: AI +0x7C4 = 0, the previous position / centre / floor / ground, the pad's previous
      // angle, +0xF28 0x2000 cleared, +0xF34 and AI +0x784; then the dead (+0x28F) return.
      c.ai.x7c4 = 0;                                         // (800A696C: AI +0x7C4 = 0)
      std::memcpy(c.prev_pos, c.pos, sizeof c.prev_pos);   // (800A696C: +0x9C = +0x6C)
      std::memcpy(c.prev_mid, c.mid, sizeof c.prev_mid);   // (800A696C: +0xA8 = +0x90)
      c.prev_floor = c.floor, c.prev_grounded = c.grounded;  // (800A696C: +0x21C = +0x220, +0x286 = +0x285)
      c.ai.pad->prev_angle = c.ai.pad->angle;              // (800A696C: pad +0x58 = +0x26)
      c.f28 &= ~0x2000u;                     // (800A696C: +0xF28 0x2000 cleared every frame)
      c.xf34 = c.drawn ? 0.0f : c.xf34 + dt;  // (800A696C: +0xF34, DAT_8019FC64 while drawn)
      if (c.ai.x7d5 != 0) c.ai.x784 += dt;  // (AI +0x784 while going down in a hazard; DAT_80408E9C)
      if (c.dead) continue;  // (800A696C returns here for the dead)
      // +0xF28 0x800 (a pod record's creature, 8014F3EC): 800A696C jumps to its end (80094FA0, 800D3814): no stick,
      // no mover, the matrix mode (+0x107E 5) kept (800D3814 below).
      if (!(c.f28 & 0x800u)) {
      c.f28 &= ~0x20000u;  // (800A696C, after the +0x28F return)
      if (controlled) pad_stick(c, *c.ai.pad, dt);
      else ai_stick(c, *c.ai.pad);
      if (0.0f < c.ai.pad->speed) c.ai.pad->last_speed = c.ai.pad->speed;  // +0x34
      c.mode = 2;                // +0x107E
      c.own_platform = -1;       // +0x1090 (800A696C, before 801031E0)
      PushersApply(c);  // 801031E0
      // Level 0x56 (Dogfight_A) ships, types 0x54 / 0x55: 80141E64 only. Else 800EAD30 first (the play-type-4
      // mover): when it moves the creature, no other mover.
      const LevelWorld* dw = CurrentWorld();
      if (dw && dw->level == 0x56 && unsigned(c.type) - 0x54u < 2u) {
        move_dogfight(c, dt);
      } else if (move_sock_frame(c, dt)) {
      } else if (c.ai.move_type == 1) {
        // +0x351 ("rotational", set by 80139710 / 8013301C / 80133278 / 8014F86C) 1, or a non-player of type 0x36:
        // 800EA630; area 3 (DAT_804093C8): 800E83E4 (pods); else 800E7CE0.
        const LevelWorld* mw = CurrentWorld();
        if (c.x351 == 1) move_rot(c, dt);
        else if (mw && mw->area == 3) move_pod(c, dt);
        else if (!(c.f20c & 0x1000000u) && c.type == 0x36) move_rot(c, dt);
        else move_fly(c, dt);
      } else if (c.ai.move_type == 2) {
        move_pivot(c, dt);  // 800EA4B4
      } else if (!move_circle(c, dt)) {  // 800EA994 (play type 3 in a type-3 sock)
        move_on_foot(c, dt);
      }
      }  // (+0xF28 0x800)
      // 800A696C's end: +0x84..+0x8C = 0; with +0x270..+0x278 not all 0, and a blend (+0x45) from an anim record
      // with flag 0x20 (+0x46) to one without (+0x48), +0x84 = +0x78 x (+0x10 / +0x14); +0x270 = 0. Then +0x84 all 0
      // -> +0x84 = +0x78 and +0x20C |= 0x8000, else +0x20C &= ~0x8000. Only the flag-0x20 pose callbacks write a
      // creature's +0x270 (80093D84 via 80095B58 / 80095B7C, 80093F68: 80094C70 / 80094AC4 test the flag), and no
      // anim record on the disc has it (LSW_CHAR_SURVEY): +0x84 = +0x78 (creature_box reads vel) and the bit set.
      // (No reader of +0x20C bit 0x8000 found in the DOL.)
      c.f20c |= 0x8000u;
      std::memcpy(c.v84, c.vel, sizeof c.v84);  // +0x84 = +0x78
      CreatureSpeeds(c);  // 80094FA0
      creature_box(c, dt);  // 800D3814
    }
  }
  // 800D197C between the two halves: 80103D18 (the players' speed sum, DAT_8040AFE8; the callbacks below read it).
  speed_sum();
  // 800D197C's third and fourth loops, in the same order: 800A76AC (the position: the control and anim callbacks)
  // and what follows it. The third (the spawned creatures, by index) clears each index's +0xF24 bit 31 (the hit of
  // this frame) and counts +0xF08 down after it, spawned or not; the age (+0x107D, up to 0xFF) and the fade
  // (800D3ACC) end each creature's step.
  // LAB_800A8C08 (800A76AC, every creature with an AI record): +0x4C = +0x4A (the last anim = the one playing), then
  // the anim callback (char +0x18) and the override pair.
  auto anim_callback = [&](Creature& c, float dt) {
    c.anim.last = c.anim.cur;
    const std::uint32_t cb = be32(c.chr->raw + 0x18);
    if (cb == kAnimJedi || cb == kAnimGeneric || cb == kAnimYoda || cb == kAnimDroid || cb == kAnimGungan ||
        cb == kAnimR2 || cb == kAnimProtocol || cb == kAnimGonk || cb == kAnimBoy || cb == kAnimDeka ||
        cb == kAnimPK || cb == kAnimWalker || cb == kAnimJumbo || cb == kAnimHailFire || cb == kAnimGunship || cb == kAnimPalpatine || cb == kAnimKaminoan ||
        cb == kAnimGeonosian || cb == kAnimPod || cb == kAnimWa7 || cb == kAnimDexter || cb == kAnimRemote ||
        cb == kAnimKaminoDroid || cb == kAnimStap || cb == kAnimSuperDroid || cb == kAnimKaadu ||
        cb == kAnimFalumpaset || cb == kAnimFighter)
      choose_anim(c, cb, dt);
    else stub_hit(cb, "character anim callback (char +0x18; types 0x36 / 0x50 / 0x51 / 0x56..0x58 / 0x60: never with a pad)");
    // OverrideAnimation's pair (+0x342 / +0x344, 80082C18): a wanted anim (+0x4E) equal to +0x342, or any with 0x60,
    // becomes +0x344.
    if (c.x342 != 0xFFFF && (c.x342 == kCharAnims || std::uint16_t(c.anim.want) == c.x342)) c.anim.want = std::int16_t(c.x344);
  };
  // 800A76AC for a dead creature (+0x28F): a pod record's creature (+0xF28 0x800) takes the floor under its centre,
  // then LAB_800A8C08. The anim advances (80093654) and the footsteps (8010B35C) run only with a slot and +0x28F 0 or
  // (+0x1038 != 0 and +0x28F != 1): for the dead only kind 3 with +0x1038 set (800D3054 gives kind 3 0). Then +0xEF8
  // = 0, pad +0x54 = 0, pad +0x58 &= ~0x6000 (8000C9AC's facing: read live).
  auto dead_position = [&](Creature& c, float dt) {
    if (c.f28 & 0x800u) floor_under_mid(c);
    anim_callback(c, dt);
    if (c.x1038 != 0.0f && c.dead != 1) {
      const CharInfo* ci = c.chr->info();
      const float sign = (c.f28 & 0x2000) ? -1.0f : 1.0f;
      const float aspeed = (c.ai.pad->speed == 0.0f && g_sock_speed != 0.0f) ? bef32(ci->raw + 0x10) : c.ai.pad->last_speed;
      AnimStateUpdate(c.anim, *c.slot, dt * 30.0f, sign * aspeed, dt, bef32(ci->raw + 0x1C));
      footsteps(c);  // 8010B35C
    }
    c.pulled = false;                 // +0xEF8 = 0
    c.ai.pad->target = nullptr;       // +0x54 = 0
    c.ai.pad->flags &= ~0x6000;       // +0x58 & ~0x6000
  };
  // 800D197C after the sock record, in both loops: 800D1174; the player list only: 800A647C, 80106398, 800C9AF4,
  // 8013EFD8 / 8013E34C; both: 800D149C (drawn), the sizes, 8010980C, 8010A0D8 (the spawned: area 3, alive; the
  // players: a vehicle area (DAT_8040AFB8), alive, drawn, AI +0x7B0 without 0x4000000).
  auto after_position = [&](Creature& c, float dt, bool listed) {
    safe_position(c, dt);  // 800D1174
    if (listed) {
      keep_in_view(c, dt);   // 800A647C
      obstacles_touched(c);  // 80106398
      LevelDoorsCheck(c);    // 800C9AF4
      CreaturePickups(c, dt);  // 8013EFD8, 8013E34C
    }
    if (c.drawn) CreatureLightUpdate(c, dt);  // 800D149C when +0x28C
    // The sizes (inline): +0x1024 = 1 - +0x1034 / +0x1038 while +0x28F is 1 (a dying creature shrinks to nothing as
    // +0x1034 counts up to +0x1038 in 800D0964), else 1; +0xB8 = +0x1024 x entry +0x38, +0xBC = +0x1028 (entry
    // +0x2C) x +0xB8, +0xC4 = (+0x1018 - +0x1014) x +0x1024 (read as (top - height) x +0x1024); +0xB4 / +0xC0 not
    // kept. Then the box size (800D4CD0's test inline).
    c.x1024 = c.dead == 1 ? 1.0f - c.x1034 / c.x1038 : 1.0f;
    c.scale = c.x1024 * c.chr->scale();
    c.mass = bef32(c.chr->raw + 0x28) * c.scale;  // +0xB4
    c.radius = bef32(c.chr->raw + 0x2C) * c.scale;
    CreatureBoxSize(c);
    surface_effects(c, dt);  // 8010980C
    const LevelWorld* w = CurrentWorld();
    if (listed ? (AreaFlag1() && !c.dead && c.drawn && !(c.ai.x7b0 & 0x4000000u)) : (w && w->area == 3 && !c.dead))
      gunship_trail(c, dt);  // 8010A0D8
  };
  // 800D197C's third and fourth loops, in the same order: 800A76AC (the position: the control and anim callbacks;
  // for the dead only its tail) and what follows it. The third (the spawned creatures, by index) clears each index's
  // +0xF24 bit 31 (the hit of this frame) and counts +0xF08 down after it, spawned or not; the age (+0x107D, up to
  // 0xFF) and the fade (800D3ACC) end each creature's step.
  auto after_move = [&](Creature& c, bool listed) {
    if ((c.f20c & 0x80080000u) != 0x80080000u) return;
    if (c.slot && c.chr) [&] {
    const CharInfo* ci = c.chr->info();
    if (c.ai.pad) {
      if (AreaFlag1()) c.ai.x824 = std::sqrt(c.vel[0] * c.vel[0] + c.vel[1] * c.vel[1] + c.vel[2] * c.vel[2]);
      if (c.dead) {
        dead_position(c, dt);  // 800A76AC (dead)
      } else {
      position(c, dt);  // 800A76AC
      c.pulled = false;  // (800A76AC's end: +0xEF8 = 0)
      // The control callback (char +0x14: the jedi's 800FCD28 = jump, attacks, block, force; 800FC72C the
      // generic one): its first part, the gravity (800E6638), ported; the buttons not.
      c.ai.x738 = 0.0f;  // (800E6BF8, the callback's first call: the hover height, DAT_801A8E4C; the gravity sets it
                         //  again on the frames it hovers, 800D3814 reads it the next frame)
      gravity(c, dt, control_hover(c));
      if (!control_ported(be32(c.chr->raw + 0x14)))
        stub_hit(be32(c.chr->raw + 0x14), "character control callback (char +0x14; types 0x36 / 0x50 / 0x51 / 0x56..0x58 / 0x60: never with a pad)");
      control_force(c, dt);
      if (!(c.chr->flags() & 0x4000000u)) big_jump_step(c, dt);  // 800EFB08 (800A76AC, after the callback)
      anim_callback(c, dt);  // LAB_800A8C08
      // 80093654(dt x 30, sign x speed, dt, info +0x1C, slot, c + 8): speed = the pad's +0x34, or info +0x10 when
      // +0x28 is 0 and DAT_8040B000 (the scroll speed) != 0; sign -1 in water.
      const float sign = (c.f28 & 0x2000) ? -1.0f : 1.0f;
      const float aspeed = (c.ai.pad->speed == 0.0f && g_sock_speed != 0.0f) ? bef32(ci->raw + 0x10) : c.ai.pad->last_speed;
      AnimStateUpdate(c.anim, *c.slot, dt * 30.0f, sign * aspeed, dt, bef32(ci->raw + 0x1C));
      footsteps(c);  // 8010B35C
      c.ai.pad->target = nullptr;      // +0x54 = 0 (800A76AC's end)
      c.ai.pad->flags &= ~0x6000;      // +0x58 & ~0x6000
      }
      if (AreaFlag1()) c.ai.x828 = std::sqrt(c.vel[0] * c.vel[0] + c.vel[1] * c.vel[1] + c.vel[2] * c.vel[2]);  // (800D197C)
      // 800D197C after 800A76AC: with socks and the player bit (+0x20C 0x1000000; or DAT_8040AFB8 for all), the
      // player's sock record (+0x600) follows its position (80098190), the AI's +0x14C angles (80098858) and
      // +0x730 = the sock's current_speed; else +0x601 = 0xFF, +0x602 = 0xFFFF. (The original's test is +0xF24 0x4000
      // for every creature; the port keeps the player bit for the players and takes 0x4000 for others, e.g. Sebulba's
      // pod (8014F86C sets it).)
      if (!(c.player >= 0 && c.player < 2)) {
        const int key = SockKeyOf(-1, c.index);
        if (SocksWorld() && (c.f24 & 0x4000u)) c.ai.x730 = SocksTrack(key, c.pos);
        else SocksUntrack(key);
      }
      if (c.player >= 0 && c.player < 2) {
        if (SocksWorld() && ((c.f20c & 0x1000000u) || AreaFlag1())) c.ai.x730 = SocksTrack(c.player, c.pos);
        else SocksUntrack(c.player);
        // The first player (801D5338) sets DAT_8040B004: its sock's +0x68, outside the socks the level entry's +0x43
        // (DAT_8040B000 = the sock +0x6C / entry +0x64 speed with it: its reader, 80093654's, not ported). Every
        // player then takes it as +0x7E5 for the next frame's mover.
        if (&c == g_players[0]) {
          const int sk = SocksPlayerSock(0);
          const LevelWorld* w = CurrentWorld();
          g_playtype = sk == -1 ? (w ? w->playtype : 0) : int(gc::load<std::uint8_t>(SocksEntry(sk) + 0x68));
          g_sock_speed = sk == -1 ? (w && w->entry ? bef32(w->entry->raw + 0x64) : 0.0f)
                                  : gc::load<float>(SocksEntry(sk) + 0x6C);  // DAT_8040B000
          // LSW_PLAYTYPE=<n> (test hook, not in the original): every player's play type forced to n.
          static const int forced = std::getenv("LSW_PLAYTYPE") ? std::atoi(std::getenv("LSW_PLAYTYPE")) : -1;
          if (forced >= 0) g_playtype = forced;
        }
        c.ai.move_type = std::uint8_t(g_playtype);
      }
      static const bool trace = std::getenv("LSW_TRACE_PLAYER") != nullptr;
      static long frame = 0;
      int flag_how = 0;
      if (trace && c.player == 0 && (frame++ % 15) == 0)
        std::fprintf(stderr, "[player] pos (%.3f %.3f %.3f) vel (%.3f %.3f) pad speed %.3f angle 0x%04X yaw 0x%04X "
                     "want 0x%04X cam 0x%04X anim %d (want %d) t %.2f ground %d/%d/%d vy %.3f floor %.3f flagged %.3f (%d)\n", c.pos[0], c.pos[1],
                     c.pos[2], c.vel[0], c.vel[2], c.ai.pad->speed, std::uint16_t(c.ai.pad->angle), c.yaw, c.yaw_want,
                     GameCameraYaw(), c.anim.cur, c.anim.want, c.anim.time, c.grounded, c.sweep_ground, c.contact,
                     c.vel[1], c.floor, TerrainFlaggedFloor(&flag_how), flag_how);
      after_position(c, dt, listed);
      return;
    }
    // (Every creature has a pad record now; kept for safety.) The anim advances at info +0x10.
    const float speed = bef32(ci->raw + 0x10), back = bef32(ci->raw + 0x1C);
    AnimStateUpdate(c.anim, *c.slot, dt * 30.0f, speed, dt, back);
    creature_box(c, dt);  // 800D3814 (800A696C's end, run for every creature; this pad-less path is never taken)
    after_position(c, dt, listed);
    }();
    if (c.age < 0xFF) ++c.age;
    creature_fade(c);  // 800D3ACC (its draw-layer choice not ported)
  };
  for (int i = 0; i < g_count; ++i) {
    Creature& c = g_creatures[i];
    if (c.f208 & 0x400u) after_move(c, false);
    c.f24 &= 0x7FFFFFFFu;  // (the hit of this frame)
    if (0.0f < c.xf08) c.xf08 -= dt;
  }
  for (Creature* p : g_players)
    if (p && !(p->f208 & 0x400u)) after_move(*p, true);
  creatures_bump();  // 800D2AF0
  drop_out_pick();  // 800D197C after 800D2AF0 (800D1840)
  two_player_swap(dt);  // 800D197C's end
}

// 800D0964: the dead (+0x28F). The +0xEF4 callback first (each frame). With +0x103C > 0 it counts
// down, then the creature stands up again where it was placed (+0x1C4). Else +0x1034 counts up to +0x1038, then:
// without +0x208 0x4000 it leaves its group and is removed (800D05E0); a spawn record's creature (0x4000 | 0x400:
// AddCreature(type, 1)) waits to be placed again or is done; a player (0x4000 only): +0x103C = 2.
void CreatureDeadStep(Creature& c, float dt) {
  static const bool trace = std::getenv("LSW_TRACE_AI") != nullptr;
  if (c.xef4) c.xef4(c);  // (+0xEF4)
  if (0.0f < c.x103c) {
    c.x103c -= dt;
    if (0.0f < c.x103c) return;
    const std::uint32_t keep = c.f20c & 0x40000u;
    std::memcpy(c.pos, c.x1c4, sizeof c.pos);  // (+0x9C = +0x6C = +0x1C4)
    creature_box(c, 0.0f);  // 800D3814
    c.vel[0] = c.vel[2] = 0.0f;
    c.vel[1] = -0.1f;  // DAT_801A506C
    spawn_resets(c);   // 800A3224
    c.dead = 0;
    c.f20c = (c.f20c & ~0x40000u) | keep;
    c.x1085 = c.x1084;
    c.ai.x7d6 = c.chr->info()->raw[0xC3];
    c.ai.x7d7 = 4;
    c.ai.x7d5 = 0;
    c.f28 &= ~0x100000u;
    if (c.player != -1) c.x102c = 2.5f;  // DAT_80409440: hits ignored (and the blink) for 2.5 s
    if (AiSys* s = AISys()) AITrackLinks(*s, c, 0xFF, 1);  // 8008A04C(world +0x2E8, c, +0x2A0, 0xFF, 1)
    if (trace) std::fprintf(stderr, "[ai] %d stands up again at (%.3f %.3f %.3f)\n", c.index, c.pos[0], c.pos[1], c.pos[2]);
    return;
  }
  c.x1034 += dt;
  if (c.x1038 > c.x1034) return;
  c.x1034 = c.x1038;
  if (!(c.f208 & 0x4000)) {
    if (AiGroup* g = c.group) {
      bool empty = true;
      for (const AiGroup::Row& row : g->row)
        if (row.placed) empty = false;
      if (empty) {
        AIGroupFree(g);  // 8008F1F0 (the creature's +0x390 and the other members' keep pointing at the slot)
        if (trace) std::fprintf(stderr, "[ai] %d: its group freed (no row placed)\n", c.index);
      }
      else
        for (int k = 0; k < g->count; ++k)
          if (g->members[k] == &c) g->members[k] = nullptr;
    }
    creature_remove(c);  // 800D05E0
    return;
  }
  if (!(c.f208 & 0x400)) {
    c.x103c = 2.0f;  // DAT_801A5070: it stands up again at +0x1C4 (above)
    return;
  }
  AiSys* sys = AISys();
  if (!sys || c.x346 >= sys->spawns.size()) return;
  const AiSpawn& r = sys->spawns[c.x346];
  const int diff = g_progress[1];  // DAT_803E0298 byte 1
  std::uint32_t again = (c.f24 >> 7) & 1;
  bool done = false;
  if (!(c.f24 & 0x100)) {
    // The times it may be placed: unlimited with +0x8A == -1 (or a locator to go to), else +0x89 .. +0x8A by
    // the difficulty.
    int limit;
    if (r.x8a == -1 || 0 <= c.x404) limit = c.x454;
    else limit = ((int(r.x8a) - int(r.x89)) * (diff - 1)) / 9 + int(r.x89);
    if (unsigned(limit + 1) <= unsigned(c.x454)) {
      c.x40c = 3;
      c.f20c &= ~0x80000u;
      done = true;
    } else {
      again = 1;
    }
  }
  if (!done) {
    if (again == 0) {
      c.x103c = 1.0f;  // DAT_801A5074: stands up again here
    } else {
      c.x40c = 1;
      c.f20c &= ~0x80000u;
      const float t = 1.0f - (float(diff) - 1.0f) / 9.0f;  // DAT_801A5078
      c.x458 = r.x90 * t + r.x8c * (1.0f - t);
    }
  }
  if (trace)
    std::fprintf(stderr, "[ai] %d (%s) dead: %s (placed %d times)\n", c.index, r.name.c_str(),
                 done ? "done" : again ? "placed again after a wait" : "stands up again", c.x454);
  // (Every creature's +0x200 / +0x204, +0x318 / +0x31C and +0x658 / +0x65C bits of this one cleared: not in the
  // port.)
}



// 800CF9D8(plane, m, axis, out): m mirrored in the plane axis = plane (1 x, 2 y, 3 z): the axis's column of the
// rotation negated, its translation p -> plane - (p - plane). 0 (out untouched) for another axis.
static bool mirror_matrix(float plane, const float (*m)[4], int axis, float (*out)[4]) {
  if (axis < 1 || 3 < axis) return false;
  std::memcpy(out, m, sizeof(float) * 16);
  const int k = axis - 1;
  out[3][k] = float(double(plane) - double(float(double(out[3][k]) - double(plane))));
  out[0][k] = -out[0][k], out[1][k] = -out[1][k], out[2][k] = -out[2][k];
  return true;
}

void CreatureUpdateMatrices() {  // 800A8FF4
  for (int i = 0; i < g_count; ++i) {
    Creature& c = g_creatures[i];
    c.f208 |= 0x800;
    if ((c.f20c & 0x80080000u) != 0x80080000u) continue;
    c.ai.x7de = c.posed;  // (AI +0x7DE = +0x290, then 0)
    c.posed = 0;
    // Hidden: the dead unless still fading (+0x103C <= 0 and +0x1038 set) or a variant 8 (info +0xE5) with AI +0x7D5;
    // a player dropped out of a vehicle area (AI +0x7B0 0x4000000) in the plain state (AI +0x7DF -1); state 0x12
    // with AI +0x7CA 2.
    const bool dead_hidden = c.dead && !(c.x103c <= 0.0f && c.x1038 != 0.0f) &&
                             !(c.chr->info()->raw[0xE5] == 8 && c.ai.x7d5 != 0);
    if (dead_hidden || ((c.ai.x7b0 & 0x4000000u) && c.ai.state == -1) || (c.ai.state == 0x12 && c.ai.x7ca == 2)) {
      c.drawn = false;
      continue;
    }
    c.f28 &= ~0x200u;  // (the shadow matrix of this frame: none yet)
    float t[3] = {c.pos[0], c.pos[1], c.pos[2]};
    // +0x208 0x100 (set by 800D3814; cleared by 800A39A8 / 8012C1C8 until the next one): the matrix's y lowered to
    // the cylinder's bottom, + +0x101C x +0xB8 (+0x101C = entry +0x30, -radius or miny=; pos is the cylinder's centre).
    // LSW_NO_HEIGHT_OFFSET (test hook, not in the original): the matrix at pos, as before part 480.
    static const bool no_offset = std::getenv("LSW_NO_HEIGHT_OFFSET") != nullptr;
    if ((c.f208 & 0x100) && !no_offset) t[1] += c.height * c.scale;
    // LSW_HEIGHT_CENSUS (test hook, not in the original): each type with a non-zero offset, once.
    if (static const bool census = std::getenv("LSW_HEIGHT_CENSUS") != nullptr; census && (c.f208 & 0x100) && c.height != 0.0f) {
      static std::uint8_t seen[0x100] = {};
      if (!seen[c.type & 0xFF]++)
        std::fprintf(stderr, "[height] type 0x%X: +0x101C %.3f x scale %.3f = %.3f\n", c.type, c.height, c.scale, c.height * c.scale);
    }
    c.drawn = true;
    // (+0xF24 & 0x40: the portal test 8001E430 / 8001FAEC: not set.)
    float m[4][4] = {{c.scale, 0, 0, 0}, {0, c.scale, 0, 0}, {0, 0, c.scale, 0}, {0, 0, 0, 1}};  // 8000DCE0
    // The order by +0x107E (NuMtxRotateY 8000E3C0, RotX 8000E250, RotZ 8000E540; a turn of 0 skipped):
    // 0: Y(0x8000), X(rx), Y(ry), Z(rz); 1: Y(ry + 0x8000), X(rx), Z(rz); 3: Y(0x8000), Z(rz), X(rx), Y(ry);
    // 2 and others: Y(ry + 0x8000), Z(rz), X(rx); 4 / 5: AI +0x594's matrix, its rows scaled (8000E1BC), turned
    // 0x8000 about its own y (8000E498). Then the position (8000DEF0; not for 5: the matrix holds it).
    bool place = true;
    switch (c.mode) {
      case 0:
        NuMtxRotateY(m, 0x8000);
        if (c.rx) NuMtxRotateX(m, c.rx);
        if (c.ry) NuMtxRotateY(m, c.ry);
        if (c.rz) NuMtxRotateZ(m, c.rz);
        break;
      case 1:
        NuMtxRotateY(m, std::uint32_t(c.ry) + 0x8000);
        if (c.rx) NuMtxRotateX(m, c.rx);
        if (c.rz) NuMtxRotateZ(m, c.rz);
        break;
      case 3:
        NuMtxRotateY(m, 0x8000);
        if (c.rz) NuMtxRotateZ(m, c.rz);
        if (c.rx) NuMtxRotateX(m, c.rx);
        if (c.ry) NuMtxRotateY(m, c.ry);
        break;
      case 4:
      case 5:
        std::memcpy(m, c.ai.x594, sizeof m);
        for (int r = 0; r < 3; ++r)
          for (int k = 0; k < 3; ++k) m[r][k] *= c.scale;  // 8000E1BC
        own_turn_y(m, 0x8000);
        place = c.mode != 5;
        break;
      case 2:
      default:
        NuMtxRotateY(m, std::uint32_t(c.ry) + 0x8000);
        if (c.rz) NuMtxRotateZ(m, c.rz);
        if (c.rx) NuMtxRotateX(m, c.rx);
        break;
    }
    if (place) for (int k = 0; k < 3; ++k) m[3][k] += t[k];  // 8000DEF0
    // The AI's extra turns about the matrix's own axes: +0x7AA z (8000E608), +0x7AC x (8000E318), +0x7AE y (8000E498).
    if (c.ai.x7aa) own_turn_z(m, c.ai.x7aa);
    if (c.ai.x7ac) own_turn_x(m, c.ai.x7ac);
    if (c.ai.x7ae) own_turn_y(m, c.ai.x7ae);
    std::memcpy(c.world, m, sizeof m);
    c.f208 ^= 0x800;
    // The reflection +0x148: +0x1080 = 0, then with a mirror (+0x107F, +0x1040 != 2000000) and the camera within
    // the level entry's +0x88: 800CF9D8(+0x1040, the matrix, axis) (1 when the axis is 1..3).
    c.refl = 0;
    const std::uint8_t* le = CurrentWorld() && CurrentWorld()->entry ? CurrentWorld()->entry->raw : nullptr;
    if (c.refl_axis && c.refl_plane != 2000000.0f && le && c.cam_d < bef32(le + 0x88))
      c.refl = mirror_matrix(c.refl_plane, m, c.refl_axis, c.refl_m) ? 1 : 0;
    static const bool trace_refl = std::getenv("LSW_TRACE_REFLECT") != nullptr;  // (not in the original)
    static int refl_frames = 0;
    if (trace_refl && c.refl && (refl_frames++ % 120) == 0)
      std::fprintf(stderr, "[reflect] creature %d (type 0x%X) axis %d plane %.3f surface %d cam %.2f (max %.2f)\n", c.index,
                   c.type, c.refl_axis, c.refl_plane, c.surface, c.cam_d, le ? bef32(le + 0x88) : 0.0f);
    // The shadow's matrix +0x108 (alive, a floor, +0x208 0x40, no locator shadows (info +0xBA)): RotZ(+0x106C),
    // RotX(+0x106A) when not 0, at (x, the floor + 0.005 (DAT_8040904C), z); +0xF28 |= 0x200.
    if (!c.dead && c.floor != 2000000.0f && (c.f208 & 0x40) && be16(c.chr->info()->raw + 0xBA) == 0) {
      float s[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
      if (c.tilt[1]) NuMtxRotateZ(s, c.tilt[1]);
      if (c.tilt[0]) NuMtxRotateX(s, c.tilt[0]);
      s[3][0] = c.pos[0], s[3][1] = c.floor + 0.005f, s[3][2] = c.pos[2];
      std::memcpy(c.shadow_m, s, sizeof s);
      c.f28 |= 0x200u;
    }
  }
}

// 800A8DAC's shadow: the matrix made this frame (+0xF28 0x200), the level's shadow byte (entry +0x42), faded
// (+0x1050), a floor facing up (+0xF4C), and +0x224 = -1 or a flagged type without the table's bit 0. Alpha
// byte = info +0xC4 (0xFF: the entry's +0x42) x +0x1050 x +0xF4C; radius info +0x94 (99 and up: char +0x2C) x
// +0xB8.
static void main_shadow(Creature& c) {
  static const bool no = std::getenv("LSW_NO_CREATURE_SHADOWS") != nullptr;  // (not in the original)
  if (no) return;
  const std::uint8_t* e = CurrentWorld() && CurrentWorld()->entry ? CurrentWorld()->entry->raw : nullptr;
  if (!e || (c.chr->flags() & 0x40000) || !(c.f28 & 0x200u) || e[0x42] == 0 || !(0.0f < c.fade) ||
      !(0.0f < c.floor_n[1]))
    return;
  if (!(c.flagged == -1.0f || !flagged_no_shadow(std::int8_t(c.flagged_type)))) return;
  const std::uint8_t* info = c.chr->info()->raw;
  const std::uint8_t a = info[0xC4] < 0xFF ? info[0xC4] : e[0x42];
  if (a == 0) return;
  float r = bef32(info + 0x94);
  if (99.0f <= r) r = bef32(c.chr->raw + 0x2C);  // (8019FD04)
  if (!(0.0f < r)) return;
  float p[3] = {c.shadow_m[3][0], c.shadow_m[3][1], c.shadow_m[3][2]};
  NuShadowAdd(r * c.scale, p, int(float(a) * c.fade * c.floor_n[1]));
}


// ---- 800AA4A8: the parts drawn after a creature (sabers, the deka shield, the walkie-talkie, the moustache)

// 800BA014(id, m): NuSpecialDraw(world specials[id], m); 1 for id -1, 0 when the special is not loaded (world
// +0x774 + id x 0x10).
static bool special_loaded(int id) {
  const LevelWorld* w = CurrentWorld();
  return w && 0 <= id && id < LevelWorld::kSpecials && w->specials[id].inst != nullptr;
}
static int draw_special(int id, const float m[4][4]) {
  if (id == -1) return 1;
  static const bool trace = std::getenv("LSW_TRACE_PARTS") != nullptr;  // (not in the original)
  if (trace)
    std::fprintf(stderr, "[parts] special 0x%X %s at (%.2f %.2f %.2f) scale %.2f\n", id,
                 special_loaded(id) ? "drawn" : "not loaded", m[3][0], m[3][1], m[3][2], std::sqrt(m[0][0] * m[0][0] + m[0][1] * m[0][1] + m[0][2] * m[0][2]));
  if (!special_loaded(id)) return 0;
  return NuSpecialDraw(CurrentWorld()->specials[id], m);
}
// Test hook (not in the original): LSW_PARTS_FULL=1 draws the hand-held weapons fully out (+0x6BC taken as 1).
static bool parts_full() {
  static const bool on = std::getenv("LSW_PARTS_FULL") != nullptr;
  return on;
}
// The reflection of a part, as every part does it: 800CF9D8(+0x1040, m, +0x107F) then 8001AF60(0), 800BA014(the
// "_ref" special, or the part itself when that is -1 or not loaded), 8001AF70.
static void draw_special_refl(const Creature& c, int id, int refl_id, const float m[4][4]) {
  float out[4][4];
  if (!mirror_matrix(c.refl_plane, m, c.refl_axis, out)) return;
  draw_special(refl_id != -1 && special_loaded(refl_id) ? refl_id : id, out);
}
// The extras flags, bytes at 801D59A6 + i x 0x10 = extra i + 1 (1 purple, 2 moustaches, 4 tea cups, 5 brushes, 6 / 7
// / 8 big / classic / silly blasters): 0 in the data, set by the extras menu (800B0B64).
static bool extra_on(int i) { return ExtraOn(i + 1); }
// 8000E1BC: rows 0..2 x s[row].
static void scale_rows(float m[4][4], float sx, float sy, float sz) {
  const float s[3] = {sx, sy, sz};
  for (int r = 0; r < 3; ++r)
    for (int k = 0; k < 4; ++k) m[r][k] *= s[r];
}
static bool slot_locator(const Creature& c, int loc) {
  return loc != -1 && 0 <= loc && loc < 16 && c.slot && c.slot->locators[loc] != nullptr;
}

// 800A9794(c, refl): the hand-held weapons at the info's locators +0xCC + k (k 0; type 7 also 1; type 0x4A all
// four): a[0..3] = {handle, blade, glow, glow2}, a[4..7] their "_ref" specials (table 801D5AA0).
static void draw_sabers(Creature& c, bool refl) {
  const CreatureAI& ai = c.ai;
  const std::uint8_t* info = c.chr->info()->raw;
  const LevelWorld* w = CurrentWorld();
  for (int k = 0; k < 4; ++k) {
    if (!(k < 1 || (c.type == 7 && k < 2) || c.type == 0x4A)) break;
    const int loc = std::int8_t(info[0xCC + k]);
    if (!slot_locator(c, loc)) continue;
    int a[8] = {-1, -1, -1, -1, -1, -1, -1, -1};  // DAT_8019FD18..24
    bool saber = false, gun = false;
    int handle = -1;
    unsigned rot = 0;
    enum { kNone, kRed, kGreen, kBlue, kPurple, kAAC, kAFC, kB8C } path = kNone;
    switch (c.type) {
      case 0: case 0x62: case 0x65: case 0x66: case 0x67: case 0x68: case 0x69:
        a[0] = 0x22, a[4] = 0x4A, gun = true;  // blaster_blue (be4)
        break;
      case 3: case 0xF: case 0x4A: case 0x6D: case 0x70: path = kAAC; break;
      case 4: case 5: case 0xD: case 0x5B: case 0x5C: case 0x61: case 0x6E: case 0x6F: case 0x75: path = kAFC; break;
      case 6: case 8: case 0xE: case 0x4E: path = kRed; break;
      case 7: a[0] = 6, a[4] = 0x2E, gun = true; break;  // pistolgrey (c1c)
      case 0x12: case 0x16: case 0x1C: case 0x21: case 0x5F: case 0x7C:
        a[0] = 2, a[4] = 0x2A, gun = true;  // blaster (bf0)
        break;
      case 0x15: case 0x17: case 0x18: case 0x19: a[0] = 7, a[4] = 0x2F, gun = true; break;  // pistolchrome (bfc)
      case 0x23: case 0x53: path = kB8C; break;
      case 0x48: case 99: a[0] = 0x21, a[4] = 0x49, gun = true; break;  // bowcaster (c14)
      default: break;
    }
    if (path == kAAC) path = (c.type == 0x4A && (k == 0 || k == 3)) ? kBlue : kGreen;
    if (path == kAFC) {
      bool green = c.type == 0x75 && (c.f28 & 0x40000u);
      if (!green) green = /* free play DAT_804091F8 == 0 && */ c.type == 0xD && w && (w->area == 9 || w->area == 0xB);
      path = green ? kGreen : kBlue;
    }
    bool bb4 = false;
    if (path == kRed) {
      if (c.type == 8) {
        a[0] = 9, a[4] = 0x31;  // doublelightsabrehandle
        if (extra_on(1)) path = kPurple;
        else if (!c.dead) a[1] = 0x1E, a[2] = 0x1F, a[5] = 0x46, a[6] = 0x47, bb4 = true, path = kNone;
        else path = kNone, saber = true;
      } else {
        if (c.type == 0xE) a[0] = 0x20, a[4] = 0x48;  // bentlightsabre
        else a[0] = 8, a[4] = 0x30;
        if (extra_on(1)) path = kPurple;
        else if (!c.dead) a[1] = 0x16, a[2] = 0x17, a[5] = 0x3E, a[6] = 0x3F, bb4 = true, path = kNone;
        else path = kNone, saber = true;
      }
    } else if (path == kGreen || path == kBlue || path == kB8C) {
      a[0] = 8, a[4] = 0x30;
      if (path == kB8C || extra_on(1)) path = kPurple;
      else if (c.dead) path = kNone, saber = true;
      else {
        if (path == kGreen) a[1] = 0x18, a[2] = 0x19, a[5] = 0x40, a[6] = 0x41;
        else a[1] = 0x1A, a[2] = 0x1B, a[5] = 0x42, a[6] = 0x43;
        bb4 = true, path = kNone;
      }
    }
    if (path == kPurple) {  // (b98)
      if (!c.dead) a[1] = 0x1C, a[2] = 0x1D, a[5] = 0x44, a[6] = 0x45, bb4 = true;
      else saber = true;
    }
    if (bb4) {
      if (ai.x7c2 != 0) a[3] = a[2], a[7] = a[6];
      saber = true;
    }
    if (saber) handle = a[0];  // (bdc)
    // c28: the extras.
    if (saber && (extra_on(4) || extra_on(5))) {
      handle = -1;
      a[0] = a[4] = a[2] = a[6] = a[3] = a[7] = -1;
      if (extra_on(5)) a[1] = 0x26, a[5] = 0x4E;  // brush
      else {
        a[1] = 0x25, a[5] = 0x4D;  // mug, cup_ref
        if (c.type == 0x4A && (k == 1 || k == 3)) continue;
      }
    } else if (gun) {
      bool any = true;
      if (extra_on(4)) a[0] = 0x25, a[4] = 0x4D;
      else if (extra_on(6)) a[0] = 0x27, a[4] = 0x4F;
      else if (extra_on(7)) a[0] = 0x28, a[4] = 0x50;
      else if (extra_on(8)) a[0] = 0x29, a[4] = 0x51;
      else any = false;
      if (any && c.type == 7) rot = unsigned((-65 << 16) / 360) & 0xFFFFu;  // (DAT_80409050 = -65)
    }
    // d68: the draw.
    if (a[0] == -1 && a[1] == -1 && a[2] == -1) continue;
    float m[4][4], h[4][4], m0[4][4];
    std::memcpy(m, ai.loc[loc], sizeof m);
    const float s = parts_full() ? 1.0f : ai.x6bc;
    if (handle != -1) {
      std::memcpy(h, m, sizeof h);
      const float hs = std::min(2.0f * s, 1.0f);
      scale_rows(h, hs, hs, hs);
    }
    if (rot) {  // 8000E318(m, rot): rows 1 / 2 turned (m = RotX(rot) x m)
      const float cs = NuCos(rot), sn = NuSin(rot);  // 8000B144 / 8000B080
      for (int n = 0; n < 3; ++n) {
        const float r1 = m[1][n], r2 = m[2][n];
        m[2][n] = cs * r2 - sn * r1;
        m[1][n] = cs * r1 + sn * r2;
      }
    }
    scale_rows(m, s, s, s);
    std::memcpy(m0, m, sizeof m0);
    bool first = true;
    for (;;) {
      for (int i = 0; i < 4; ++i) {
        if (!((first || a[i] != handle) && a[i] != -1)) continue;
        if (i == 3)
          for (int j = 0; j < 3; ++j) m[3][j] += ai.x5d4[j];
        const float (*mat)[4] = a[i] == handle ? h : m;
        draw_special(a[i], mat);
        if (refl) draw_special_refl(c, a[i], a[i + 4], mat);
      }
      if (first && c.type == 8 && (extra_on(1) || extra_on(5))) {
        std::memcpy(m, m0, sizeof m);
        scale_rows(m, 1.0f, -1.0f, 1.0f);  // (DAT_8019FD28 / FD2C)
        first = false;
        continue;
      }
      break;
    }
  }
}

// 800AA178(c, refl): the deka shield at locator info +0xDC. Up (+0x7D6 hits left, or info +0xC3 == 0, or no hit
// flash +0x6B0): scaled by +0x6AC; flashing after a hit: shown 2 frames in 4 (DAT_803E04B4 & 3) at 1. Special 4
// (destroyershield_red) while +0x6B0 > 0, else 3; reflections 0x2C / 0x2B.
static void draw_deka_shield(Creature& c, bool refl) {
  const CreatureAI& ai = c.ai;
  const std::uint8_t* info = c.chr->info()->raw;
  const int loc = std::int8_t(info[0xDC]);
  if (!slot_locator(c, loc)) return;
  float s;
  if (ai.x7d6 != 0 || info[0xC3] == 0 || ai.x6b0 <= 0.0f) {
    s = ai.x6ac;
    if (s <= 0.0f) return;
  } else {
    if ((g_mode_frames & 3) > 1) return;
    s = 1.0f;
  }
  float m[4][4] = {{s, 0, 0, 0}, {0, s, 0, 0}, {0, 0, s, 0}, {0, 0, 0, 1}};  // 8000DCE0
  for (int j = 0; j < 3; ++j) m[3][j] = ai.loc[loc][3][j];               // 8000DEF0
  const int id = ai.x6b0 > 0.0f ? 4 : 3;
  draw_special(id, m);
  if (refl) draw_special_refl(c, id, id == 4 ? 0x2C : 0x2B, m);
}

// 800AA2F4(c, refl): the walkie-talkie (special 5, reflection 0x2D) at locator info +0xE1 for types 2 and
// 0x3F..0x41, scaled by +0x6B4 when not 1 (DAT_8019FD38).
static void draw_walkie(Creature& c, bool refl) {
  const CreatureAI& ai = c.ai;
  if (!(c.type == 2 || (0x3F <= c.type && c.type <= 0x41))) return;
  const int loc = std::int8_t(c.chr->info()->raw[0xE1]);
  if (!slot_locator(c, loc)) return;
  float m[4][4];
  std::memcpy(m, ai.loc[loc], sizeof m);
  if (ai.x6b4 != 1.0f) scale_rows(m, ai.x6b4, ai.x6b4, ai.x6b4);
  draw_special(5, m);
  if (refl) draw_special_refl(c, 5, 0x2D, m);
}

// 800AAA2C: the vehicle model for the creature's type (world +0x1CC 0x24, +0x1D8 0x38, +0x1E4 0x39 / 0x79, +0x1F0 0x1B,
// +0x1FC 0x5A; 800AC248) drawn at its world matrix and, with a reflection, at that matrix too.
static void draw_vehicle_model(const Creature& c) {
  int slot;
  switch (c.type) {
    case 0x24: slot = 0; break;
    case 0x38: slot = 1; break;
    case 0x39: case 0x79: slot = 2; break;
    case 0x1B: slot = 3; break;
    case 0x5A: slot = 4; break;
    default: return;
  }
  LevelWorld* w = CurrentWorld();
  if (!w) return;
  const NuSpecial& sp = w->vehicle_models[slot].sp;
  if (!NuSpecialExists(&sp)) return;  // 800130F4
  NuSpecialDraw(sp, c.world);                   // 80013070
  if (c.refl) NuSpecialDraw(sp, c.refl_m);
}

// 800944CC's pose for another slot's model (800A8DAC with no creature: no turns, no locators, no light callback): the
// creature's anim state with the slot's own anim data; the rest pose where a branch has none.
static void pose_other(const CharSlot& sl, NuHGobj& hg, const AnimState& a, float (*joints)[4][4]) {
  auto data_of = [&](int idx) -> const NuAnim* {
    return idx >= 0 && idx < kCharAnims && sl.anims[idx] ? sl.data[idx] : nullptr;
  };
  auto single = [&](int idx, float t) {
    const NuAnim* d = data_of(idx);
    if (!d || (sl.anims[idx]->flags & 0x20)) {
      if (d) stub_hit(0x800944CC, "creature draw: anim record flag 0x20 (none on the disc: LSW_CHAR_SURVEY)");
      NuHGobjRestPose(hg, joints);
    } else if (!d->ani4) {
      if (!NuAnimPoseCan(hg, *d, t, joints)) {
        stub_hit(0x80016A98, "creature draw: old-format anim (not .can; none on the disc: LSW_CHAR_SURVEY)");
        NuHGobjRestPose(hg, joints);
      }
    } else {
      NuAnimPose(hg, *d, t, joints);
    }
  };
  if (a.x52 != -1) {
    // +0x52 (the second set): +0x46 and +0x52 both at +0x10, blended by +0x54 (80019F30, no record flag 0x20 test),
    // else the rest pose (80018F78); as the creature's own pose, with this slot's data. (Unreachable: only the pods'
    // callback 80100910 sets +0x52, and only Yoda's state draws another slot (the saucer). 800944CC's end then sets
    // +0x52 = -1: the creature's own pose has already done so.)
    const NuAnim* d0 = data_of(a.want);
    const NuAnim* d1 = data_of(a.x52);
    if (d0 && d1) {
      if (!NuAnimPoseBlend(hg, *d0, a.from_time, *d1, a.from_time, a.x54, joints)) {
        stub_hit(0x80019A54, "creature draw: blend of old-format / mixed-format anims (none on the disc: LSW_CHAR_SURVEY)");
        NuHGobjRestPose(hg, joints);
      }
    } else {
      NuHGobjRestPose(hg, joints);
    }
  } else if (a.blending) {
    const NuAnim* from = data_of(a.from);
    const NuAnim* to = data_of(a.to);
    if (from && to) {
      if (!NuAnimPoseBlend(hg, *from, a.from_time, *to, a.to_time, a.blend_t / a.blend_len, joints)) {
        stub_hit(0x80019A54, "creature draw: blend of old-format / mixed-format anims (none on the disc: LSW_CHAR_SURVEY)");
        NuHGobjRestPose(hg, joints);
      }
    } else if (to) {
      single(a.to, a.to_time);
    } else if (from) {
      single(a.from, a.from_time);
    } else {
      NuHGobjRestPose(hg, joints);
    }
  } else {
    single(a.cur, a.time);
  }
}

// 800AA4A8's last part, type 0xF (Yoda): the model of type 0x49 (the Saucer: system record +0x1C, the s16 type -> slot
// table, +0x92) in anims 0x11 / 0x4E / 0x5D / 0x4F / 0x29 that model has (not blending: +0x42; blending: +0x3E and +0x40
// both). Unless anim 0x4F plays (80095630(c + 8, 0x4F, 1, 1): +0x42, or +0x40 / +0x3E while blending) AI +0x150 = the
// world matrix (+0xC8) and +0x190 = the mirror plane (+0x1040 with +0x1080 and +0x107F 2, else 2000000). Then
// 800A8DAC(slot, c + 8, AI +0x150, 0, the matrix mirrored in y at +0x190 (800CF9D8) unless 2000000, 0, 0, 1): posed with
// the creature's anim state, drawn (layer 0) if its box is in view, again at the mirror (forced LOD 1); no shadow.
static void draw_saucer(Creature& c) {
  CharSlot* sl = CharModelSlot(0x49);
  if (!sl || !sl->model) return;
  const AnimState& a = c.anim;
  auto chair = [](int x) { return x == 0x11 || x == 0x4E || x == 0x5D || x == 0x4F || x == 0x29; };
  auto has = [&](int x) { return x >= 0 && x < kCharAnims && sl->data[x] != nullptr; };
  if (!a.blending) {
    if (!chair(a.cur) || !has(a.cur)) return;
  } else {
    if (!chair(a.from) || !has(a.from) || !chair(a.to) || !has(a.to)) return;
  }
  CreatureAI& ai = c.ai;
  const bool jumping = a.blending ? (a.to == 0x4F || a.from == 0x4F) : a.cur == 0x4F;
  if (!jumping) {
    std::memcpy(ai.x150, c.world, sizeof ai.x150);
    ai.x190 = (c.refl && c.refl_axis == 2) ? c.refl_plane : 2000000.0f;  // (DAT_8019FD40)
  }
  float mirror[4][4];
  const bool refl = ai.x190 != 2000000.0f && mirror_matrix(ai.x190, ai.x150, 2, mirror);
  NuHGobj& hg = *sl->model;
  std::vector<float> jbuf(std::size_t(hg.njoints ? hg.njoints : 1) * 16);
  auto* joints = reinterpret_cast<float(*)[4][4]>(jbuf.data());
  pose_other(*sl, hg, a, joints);
  static const bool trace = std::getenv("LSW_TRACE_SAUCER") != nullptr;  // (not in the original)
  static long n = 0;
  if (trace && (n++ % 30) == 0)
    std::fprintf(stderr, "[saucer] anim %d%s at (%.2f %.2f %.2f)%s%s\n", a.blending ? a.to : a.cur, a.blending ? " (blend)" : "",
                 ai.x150[3][0], ai.x150[3][1], ai.x150[3][2], jumping ? " kept (0x4F)" : "", refl ? " + mirror" : "");
  if (!NuDlFrustumTest(0.0f, hg.bmin, hg.bmax, ai.x150)) return;
  short layers[1] = {0};
  const int nl = 0 < hg.nlayers ? 1 : 0;
  hg.x81 = 1;  // (800A8DAC with no creature)
  NuHGobjDraw(hg, ai.x150, nl, layers, joints, nullptr);
  if (refl) {
    NuDlSetForcedLod(1);
    NuHGobjDraw(hg, mirror, nl, layers, joints, nullptr);
    NuDlSetForcedLod(0);
  }
}

// 800AA4A8 (800AA92C, after a drawn creature).
static void draw_parts(Creature& c) {
  CreatureAI& ai = c.ai;
  const bool refl = c.refl != 0;
  draw_vehicle_model(c);  // 800AAA2C(world, +0x1074, +0xC8, +0x1080 ? +0x148 : 0)
  if (0.0f < ai.x6bc || parts_full()) draw_sabers(c, refl);  // (DAT_8019FD3C = 0)
  if (0.0f < ai.x6ac || 0.0f < ai.x6b0) draw_deka_shield(c, refl);
  if (0.0f < ai.x6b4) draw_walkie(c, refl);
  ForceHighlightDraw(c);  // 800F78FC (+0x740 > 0, +0x74C > 0, specials[+0x7A8] loaded)
  // The moustache: DAT_8040AFB8 == 0, extras 2, special 0x100 loaded (world +0x1774), not type 0x71 under 2 hit
  // points, at locator info +0xDE (its reflection: 0x100 again at the mirrored matrix).
  const int mloc = std::int8_t(c.chr->info()->raw[0xDE]);
  if (!AreaFlag1() && extra_on(2) && special_loaded(0x100) && (c.type != 0x71 || 1 < c.x1085) && slot_locator(c, mloc)) {
    draw_special(0x100, ai.loc[mloc]);
    if (refl) draw_special_refl(c, 0x100, -1, ai.loc[mloc]);
  }
  if (c.type == 0xF) draw_saucer(c);  // (the Saucer under Yoda)
}

// 800AA92C's body for one creature: 800A8DAC (the pose, the draw, the shadow) and, when drawn, 800AA4A8.
static void draw_one(Creature& c, bool render) {
  if (!c.slot || !c.slot->model) return;
  NuHGobj& hg = *c.slot->model;
  // 800A8DAC -> 800944CC: the simple path (no second set, not blending): anim +0x42 at the state's time
  // (80019F08 -> 80019248 -> 8001BD70 / 8001B22C) unless its record has flag 0x20; no anim -> the rest pose
  // (80018F78). The layers = the set bits of +0x1060 below the model's layer count.
  std::vector<float> jbuf(std::size_t(hg.njoints ? hg.njoints : 1) * 16);
  auto* joints = reinterpret_cast<float(*)[4][4]>(jbuf.data());
  const AnimState& a = c.anim;
  auto anim_data = [&](int idx) -> const NuAnim* {
    return idx >= 0 && idx < kCharAnims && c.slot->anims[idx] ? c.slot->data[idx] : nullptr;
  };
  // The single pose (80019F08; with record flag 0x20, 80019248 with the callback 80095B7C (+0x200) or
  // 80095B58: not ported) of anim idx at t.
  auto pose_single = [&](int idx, float t) {
    const NuAnim* data = anim_data(idx);
    if (c.slot->anims[idx]->flags & 0x20) {
      stub_hit(0x800944CC, "creature draw: anim record flag 0x20 (none on the disc: LSW_CHAR_SURVEY)");
      NuHGobjRestPose(hg, joints, c.turns, c.nturns);
    } else if (!data->ani4) {
      if (!NuAnimPoseCan(hg, *data, t, joints, c.turns, c.nturns)) {
        stub_hit(0x80016A98, "creature draw: old-format anim (not .can; none on the disc: LSW_CHAR_SURVEY)");
        NuHGobjRestPose(hg, joints, c.turns, c.nturns);
      }
    } else {
      NuAnimPose(hg, *data, t, joints, c.turns, c.nturns);
    }
  };
  const NuAnim* data = anim_data(a.cur);
  if (a.x52 != -1) {
    // +0x52 (the pods, 80100910): +0x46 and +0x52 both at +0x10, blended by +0x54 (80019F30; no record flag 0x20
    // test), else the rest pose (80018F78). 800944CC's end then sets +0x52 = -1 (DAT_80408E04 = DAT_80409048:
    // never written, 0).
    const NuAnim* d0 = anim_data(a.want);
    const NuAnim* d1 = anim_data(a.x52);
    if (d0 && d1) {
      if (!NuAnimPoseBlend(hg, *d0, a.from_time, *d1, a.from_time, a.x54, joints, c.turns, c.nturns)) {
        stub_hit(0x80019A54, "creature draw: blend of old-format / mixed-format anims (none on the disc: LSW_CHAR_SURVEY)");
        NuHGobjRestPose(hg, joints, c.turns, c.nturns);
      }
    } else {
      NuHGobjRestPose(hg, joints, c.turns, c.nturns);
    }
    c.anim.x52 = -1;
  } else if (a.blending) {
    // Both anims: blended at their own times by +8 / +0xC (80019F30; with either record's flag 0x20, 80019A54
    // with the callback 80093F68: not ported). Else the new one alone at +0x14, else the old one at +0x10.
    const NuAnim* from = anim_data(a.from);
    const NuAnim* to = anim_data(a.to);
    if (from && to) {
      if ((c.slot->anims[a.from]->flags | c.slot->anims[a.to]->flags) & 0x20)
        stub_hit(0x80093F68, "creature draw: blend with anim record flag 0x20 (none on the disc: LSW_CHAR_SURVEY)");
      if (!NuAnimPoseBlend(hg, *from, a.from_time, *to, a.to_time, a.blend_t / a.blend_len, joints, c.turns,
                           c.nturns)) {
        stub_hit(0x80019A54, "creature draw: blend of old-format / mixed-format anims (none on the disc: LSW_CHAR_SURVEY)");
        NuHGobjRestPose(hg, joints, c.turns, c.nturns);
      }
      // LSW_TRACE_BLEND (not in the original): each blended pose.
      static const bool trace_blend = std::getenv("LSW_TRACE_BLEND") != nullptr;
      if (trace_blend) {
        // With the largest joint-element distance from each anim's own single pose.
        std::vector<float> pa(jbuf.size()), pb(jbuf.size());
        auto* ja = reinterpret_cast<float(*)[4][4]>(pa.data());
        auto* jb = reinterpret_cast<float(*)[4][4]>(pb.data());
        if (from->ani4) {
          NuAnimPose(hg, *from, a.from_time, ja);
          NuAnimPose(hg, *to, a.to_time, jb);
        } else {
          NuAnimPoseCan(hg, *from, a.from_time, ja);
          NuAnimPoseCan(hg, *to, a.to_time, jb);
        }
        float da = 0.0f, db = 0.0f;
        for (std::size_t e = 0; e < jbuf.size(); ++e) {
          da = std::max(da, std::fabs(jbuf[e] - pa[e]));
          db = std::max(db, std::fabs(jbuf[e] - pb[e]));
        }
        std::fprintf(stderr, "[blend] type 0x%02X anim %d (t %.2f) -> %d (t %.2f) w %.3f (%.3f / %.3f) off old %.3f new %.3f\n",
                     c.type, a.from, a.from_time, a.to, a.to_time, a.blend_t / a.blend_len, a.blend_t, a.blend_len,
                     da, db);
      }
    } else if (to) {
      pose_single(a.to, a.to_time);
    } else if (from) {
      pose_single(a.from, a.from_time);
    } else {
      NuHGobjRestPose(hg, joints, c.turns, c.nturns);
    }
  } else if (!data) {
    NuHGobjRestPose(hg, joints, c.turns, c.nturns);
  } else if (c.slot->anims[a.cur]->flags & 0x20) {
    stub_hit(0x800944CC, "creature draw: anim record flag 0x20 (none on the disc: LSW_CHAR_SURVEY)");
    NuHGobjRestPose(hg, joints, c.turns, c.nturns);
  } else if (!data->ani4) {
    if (!NuAnimPoseCan(hg, *data, a.time, joints, c.turns, c.nturns)) {
      stub_hit(0x80016A98, "creature draw: old-format anim (not .can; none on the disc: LSW_CHAR_SURVEY)");
      NuHGobjRestPose(hg, joints, c.turns, c.nturns);
    } else {
      // LSW_TRACE_CAN (not in the original): the .can pose's joints vs the rest pose, every 15th draw.
      static const bool trace_can = std::getenv("LSW_TRACE_CAN") != nullptr;
      static long can_draws = 0;
      if (trace_can && (can_draws++ % 15) == 0) {
        std::vector<float> rbuf(jbuf.size());
        auto* rest = reinterpret_cast<float(*)[4][4]>(rbuf.data());
        NuHGobjRestPose(hg, rest);
        int bad = 0;
        float far = 0.0f, diff = 0.0f;
        for (int j = 0; j < hg.njoints; ++j) {
          for (int e = 0; e < 16; ++e) {
            const float v = (&joints[j][0][0])[e];
            if (!std::isfinite(v)) ++bad;
            diff = std::max(diff, std::fabs(v - (&rest[j][0][0])[e]));
          }
          far = std::max(far, std::sqrt(joints[j][3][0] * joints[j][3][0] + joints[j][3][1] * joints[j][3][1] +
                                        joints[j][3][2] * joints[j][3][2]));
        }
        std::fprintf(stderr, "[can] type 0x%02X anim %d t %.2f joints %d bad %d farthest %.3f max diff vs rest %.3f\n",
                     c.type, a.cur, a.time, hg.njoints, bad, far, diff);
      }
    }
  } else {
    NuAnimPose(hg, *data, a.time, joints, c.turns, c.nturns);
  }
  // 800944CC's end: the slot locators (+0x14) in the world for this pose (8002B49C) -> AI +0x194 + i x 0x40.
  for (int k = 0; k < 16; ++k)
    if (c.slot->locators[k]) NuHGobjLocatorMatrix(hg, k, c.world, joints, c.ai.loc[k]);
  c.posed = 1;  // (+0x290)
  if (!render) {
    c.drawn = true;  // (STAND-IN: the headless runs draw nothing; the original's +0x28C = drawn)
    return;
  }
  short layers[32];
  int n = 0;
  for (int l = 0; l < 32 && l < hg.nlayers; ++l)
    if (c.layers & (1u << l)) layers[n++] = short(l);
  // 800944CC: unless +0x208 0x200, the model's box (+0x48 / +0x54) at the creature's matrix against the view
  // (80023628, DAT_8019DFA4 = 0); outside (and no shadow to draw) it returns 0 at once, so an unseen creature
  // never reaches the light callback and leaves the light state as it was. Else the character system's light
  // callback (+0x34 = 8013F548) on the creature before its layers.
  if (!(c.f208 & 0x200) && !NuDlFrustumTest(0.0f, hg.bmin, hg.bmax, c.world)) {
    c.drawn = false;
    return;
  }
  static const bool no_rtl = std::getenv("LSW_NO_RTL") != nullptr;  // (not in the original)
  if (!no_rtl) RtlCreatureLights(c);
  // 800A8DAC: the model's +0x81 (its shadow records skipped) = 0 only for a character with flag 0x40000 and no
  // reflection matrix (both draws then skip them).
  static const bool no_refl0 = std::getenv("LSW_NO_REFLECTIONS") != nullptr;  // (not in the original)
  hg.x81 = (c.chr && (c.chr->flags() & 0x40000) && !(c.refl && !no_refl0)) ? 0 : 1;
  static const bool all = std::getenv("LSW_JOINT_SHADOW_ALL") != nullptr;  // (not in the original: test hook)
  if (all && !(c.refl && !no_refl0)) hg.x81 = 0;
  c.drawn = NuHGobjDraw(hg, c.world, n, layers, joints, nullptr) != 0;
  // 800944CC's end, with a reflection (800AA92C passes +0x148 when +0x1080): the layers again at the mirrored
  // matrix, the skinned copies reused (8001AF60 / 8001AF70: the port makes them again, the same), the forced LOD
  // DAT_80407D6C = 1 around it unless +0x208 0x1000, and the model's +0x81 = 1 (set above). Drawn while the
  // creature itself is in view, whatever the first draw returned.
  static const bool no_refl = std::getenv("LSW_NO_REFLECTIONS") != nullptr;  // (not in the original)
  if (c.refl && !no_refl) {
    if (!(c.f208 & 0x1000)) NuDlSetForcedLod(1);
    NuHGobjDraw(hg, c.refl_m, n, layers, joints, nullptr);
    NuDlSetForcedLod(0);
  }
  if (c.drawn) main_shadow(c);  // (800A8DAC after 800944CC)
  static const bool no_parts = std::getenv("LSW_NO_PARTS") != nullptr;  // (not in the original)
  if (c.drawn && !no_parts) draw_parts(c);   // 800AA4A8 (800AA92C, when drawn)
  if (c.drawn) c.f28 |= 0x100u;  // (800AA92C: drawn at least once; 800A647C needs it)
}

// The character table's draw callbacks (char +0x1C), run by 800AA92C after each creature's draw (drawn or not).
// Only two types have one: Jango Fett's jetpack (800FCC00) and the astromechs' thrusters (800FEA64).
constexpr std::uint32_t kDrawJango = 0x800FCC00;  // char +0x1C of Jango Fett (7)
constexpr std::uint32_t kDrawR2 = 0x800FEA64;     // char +0x1C of R2-D2 (0xA) and R4-P17 (0x2C)

static void draw_callback(Creature& c) {
  if (!c.chr) return;
  const std::uint32_t cb = be32(c.chr->raw + 0x1C);
  if (cb != kDrawJango && cb != kDrawR2) return;
  CreatureAI& ai = c.ai;
  const LevelWorld* w = CurrentWorld();
  const EffectTable* t = w ? LevelEffects(*w) : nullptr;  // (DAT_80409410 +0x1B8)
  const float dt = g_frame_dt;                            // (DAT_80408E9C)
  if (cb == kDrawJango) {
    // 800FCC00: alive (+0x28F 0), in the plain state, the flying shot (0x19 with anim 0x44), the shots 0x18 /
    // 0xB with anims 0x5C / 0x42, flying (+0x7CB 1) and posed (+0x290): effect 0x19 at the locators 7 and 8
    // (AI +0x384 / +0x3C4: their matrices' translation rows), 100 a second (800957E0), angle 0, the facing
    // (+0x1066) (800959D4), and "JgThrust".
    if (c.dead) return;
    const int st = ai.state;
    if (!(st == -1 || (st == 0x19 && ai.x7a6 == 0x44) || (st == 0x18 && ai.x79c == 0x5C) ||
          (st == 0xB && ai.x79c == 0x42)))
      return;
    if (ai.x7cb != 1 || !c.posed) return;
    const int n = EffectCountPerFrame(100.0f, dt);  // (DAT_80409884)
    if (slot_locator(c, 7)) EffectTrail(t, 0x19, ai.loc[7][3], n, 0, c.yaw);
    if (slot_locator(c, 8)) EffectTrail(t, 0x19, ai.loc[8][3], n, 0, c.yaw);
    SfxPlayName("JgThrust", c.mid);  // 8006DCD4(.., +0x90)
    return;
  }
  // 800FEA64: alive, in state 0 (the jump and its hover), drawn (+0x28C) and posed, and either not the hover's end
  // (+0x7CB not 3: rate 1) or, at its end, holding pad button 0x20 (rate 0.25): effect 10 at the locators 2 and 3
  // (AI +0x244 / +0x284), rate a second (80095750), angles 0x71C7 / 0x8E38 and the facing (800959D4); then
  // "R2Thrust" at volume 1 (0.5 at the hover's end) (8006DD1C). Else on the ground (+0x285), in the plain state
  // and the stick pushed (pad +0x28 > 0): "R2Move".
  bool on = !c.dead && ai.state == 0 && c.drawn && c.posed;
  float rate = 1.0f;  // (DAT_801A9738)
  if (on && ai.x7cb == 3) {
    rate = 0.25f;  // (DAT_801A9734)
    on = ai.pad && (ai.pad->held & 0x20u);
  }
  if (on) {
    const int n = EffectCount(rate, dt);
    if (0 < n) {
      if (slot_locator(c, 2)) EffectTrail(t, 10, ai.loc[2][3], n, 0x71C7, c.yaw);
      if (slot_locator(c, 3)) EffectTrail(t, 10, ai.loc[3][3], n, 0x8E38, c.yaw);
    }
    SfxPlayNameVol(ai.x7cb == 3 ? 0.5f : 1.0f, "R2Thrust", c.mid);  // (DAT_801A973C / DAT_801A9738)
  } else if (c.grounded && ai.state == -1 && ai.pad && 0.0f < ai.pad->speed) {  // (DAT_801A9740)
    SfxPlayName("R2Move", c.mid);
  }
}

void CreatureDraw(bool render) {  // 800AA92C
  for (int i = 0; i < g_count; ++i) {
    Creature& c = g_creatures[i];
    if (c.f208 & 0x800) continue;
    draw_one(c, render);
    draw_callback(c);  // (unless DAT_8040912C: not set by the port)
  }
}

// 800D5264 (8009FB78, after the camera): the distance from the frame camera's eye (803E01F4) to each creature in
// the world: +0x104C squared, +0x1048.
void CreatureFloorAngles(const float n[3], std::uint16_t& a, std::uint16_t& b) { floor_angles(n, a, b); }

void CreatureCameraDistances(const float eye[3]) {
  for (int i = 0; i < g_count; ++i) {
    Creature& c = g_creatures[i];
    if ((c.f20c & 0x80080000u) != 0x80080000u) continue;
    const float dy = eye[1] - c.pos[1], dx = eye[0] - c.pos[0], dz = eye[2] - c.pos[2];
    c.cam_d2 = dz * dz + dx * dx + dy * dy;
    c.cam_d = std::sqrt(c.cam_d2);  // 8000ECA4
  }
}

namespace {
bool locator_skipped(const Creature& c, int i) {  // (800A2498 / 800A2A9C's shared rule)
  if (c.type == 0xF)
    return i == 6 && !anim_time_of(c, 1) && !anim_time_of(c, 5) && !anim_time_of(c, 0xD);  // 80095630(.., 1, 0)
  if (c.type == 0x1D || c.type == 0x1E) return i == 5 && c.ai.x7d7 <= 2;
  return false;
}
bool locator_gates(const Creature& c) {
  return (c.f20c & 0x80080000u) == 0x80080000u && !c.dead && c.slot && c.chr && !(c.chr->flags() & 0x40000) &&
         c.drawn && 0.0f < c.fade;
}
}  // namespace

// 800A2498 (800A0474, before 800F9374): the creatures whose info +0xBA names locators get one shadow per locator:
// +0x1072 = the mask (type 1 in anims 4 / 6: 0x20; type 0xF in 0x11 / 0x5D / 0x29 / 0x4E: 0x80), +0x1054 the
// radius (info +0x94, 99 and up: char +0x2C; char +0x2C (x 1.5) for those anims). Each frame every record takes
// its locator's x / z (none: y = 2000000), and one locator (AI +0x7C0, round robin) probes the floor below it.
void CreatureLocatorShadowProbe() {
  for (int ci = 0; ci < g_count; ++ci) {
    Creature& c = g_creatures[ci];
    if (!locator_gates(c) || c.age == 0) continue;
    const std::uint8_t* info = c.chr->info()->raw;
    const std::int16_t mask0 = std::int16_t(be16(info + 0xBA));
    if (mask0 == 0) continue;
    c.loc_shadow_mask = std::uint16_t(mask0);
    const float r = bef32(info + 0x94);
    c.loc_shadow_r = 99.0f <= r ? bef32(c.chr->raw + 0x2C) : r;  // (8019FA84)
    const int a = anim_playing(c.anim);  // 800956C0
    if (c.type == 1 && (a == 4 || a == 6)) {
      c.loc_shadow_mask = 0x20;
      c.loc_shadow_r = bef32(c.chr->raw + 0x2C);
    } else if (c.type == 0xF && (a == 0x11 || a == 0x5D || a == 0x29 || a == 0x4E)) {
      c.loc_shadow_mask = 0x80;
      c.loc_shadow_r = bef32(c.chr->raw + 0x2C) * 1.5f;  // (8019FA88)
    }
    auto& ai = c.ai;
    bool set[16];
    for (int i = 0; i < 16; ++i) {
      set[i] = ((c.loc_shadow_mask >> i) & 1) && c.slot->locators[i];
      if (set[i]) ai.loc_shadow[i].x = ai.loc[i][3][0], ai.loc_shadow[i].z = ai.loc[i][3][2];
      else ai.loc_shadow[i].y = 2000000.0f;
    }
    if (c.f20c & 0x20000000u) continue;
    int n = 0;
    do {
      if (++ai.x7c0 == 16) ai.x7c0 = 0;
      ++n;
    } while (n < 0x11 && (!((c.loc_shadow_mask >> ai.x7c0) & 1) || !c.slot->locators[ai.x7c0]));
    if (0x11 <= n) continue;
    const int i = ai.x7c0;
    if (locator_skipped(c, i)) continue;
    CreatureAI::LocShadow& rec = ai.loc_shadow[i];
    if (!(c.f20c & 0x8000000u)) {
      const float p[3] = {ai.loc[i][3][0], ai.loc[i][3][1], ai.loc[i][3][2]};
      float h = TerrainFloor(p);  // 8005A470(0, 5, p, -1)
      rec.y = h;
      if (h != 2000000.0f) {
        const int t = TerrainFlaggedType();  // 8005A5E0
        const float fl = TerrainFlaggedFloor();
        if (fl != 2000000.0f && -1 < t && t < 7 && flagged_no_shadow(t) && (h < fl || p[1] + 0.075f < h)) {
          rec.y = 2000000.0f;  // (8019FA98)
          h = 2000000.0f;
        }
        if (h != 2000000.0f) {
          float nrm[3];
          TerrainFloorNormal(nrm);  // (DAT_80348074)
          rec.k = nrm[1];
          floor_angles(nrm, rec.ax, rec.az);
        }
      }
    } else {
      rec.y = c.floor, rec.k = 1.0f, rec.ax = rec.az = 0;  // (DAT_8019FA90)
    }
    // The creature's own vertical move since last frame carries the other records along (on the ground both
    // frames, or a change under 0.1).
    if (c.floor != 2000000.0f && c.prev_floor != 2000000.0f &&
        ((c.grounded && c.prev_grounded) || std::fabs(c.floor - c.prev_floor) < 0.1f)) {
      const float d = c.floor - c.prev_floor;
      if (d != 0.0f)
        for (int k = 0; k < 16; ++k)
          if (set[k] && k != i) ai.loc_shadow[k].y += d;
    }
  }
}

// 800A2A9C (800A0474, after 800F9374): the locator shadows queued: per record with a floor, a strength and the
// floor at most 0.025 above its locator, radius +0x1054 x +0xB8 at (x, y + 0.005, z), alpha byte (info +0xC4, 0xFF:
// entry +0x42) x +0x1050 x the record's strength.
void CreatureLocatorShadows() {
  static const bool no = std::getenv("LSW_NO_CREATURE_SHADOWS") != nullptr;  // (not in the original)
  if (no) return;
  const std::uint8_t* e = CurrentWorld() && CurrentWorld()->entry ? CurrentWorld()->entry->raw : nullptr;
  if (!e) return;
  for (int ci = 0; ci < g_count; ++ci) {
    Creature& c = g_creatures[ci];
    if (!locator_gates(c) || c.loc_shadow_mask == 0) continue;
    const std::uint8_t* info = c.chr->info()->raw;
    const std::uint8_t a = info[0xC4] < 0xFF ? info[0xC4] : e[0x42];
    if (a == 0 || !(0.0f < c.loc_shadow_r)) continue;
    for (int i = 0; i < 16; ++i) {
      if (!((c.loc_shadow_mask >> i) & 1) || !c.slot->locators[i] || locator_skipped(c, i)) continue;
      const CreatureAI::LocShadow& rec = c.ai.loc_shadow[i];
      if (rec.y == 2000000.0f || !(0.0f < rec.k) || !(rec.y <= c.ai.loc[i][3][1] + 0.025f)) continue;  // (8019FAB4)
      float p[3] = {rec.x, rec.y + 0.005f, rec.z};
      static const bool trace = std::getenv("LSW_TRACE_SHADOWS") != nullptr;  // (not in the original)
      static long n = 0;
      if (trace && (n++ % 120) == 0)
        std::fprintf(stderr, "[shadows] locator: type 0x%X mask 0x%X i %d at (%.3f %.3f %.3f) r %.3f alpha %d\n",
                     c.type, c.loc_shadow_mask, i, p[0], p[1], p[2], c.loc_shadow_r * c.scale,
                     int(float(a) * c.fade * rec.k));
      NuShadowAdd(c.loc_shadow_r * c.scale, p, int(float(a) * c.fade * rec.k));
    }
  }
}

// 800A3224: push 0, +0x6F8 / +0x764 (AI), +0xF28 |= 0x100000, anim 1, +0x285 / +0x286 = 0, +0x102C / +0x1044 /
// +0x1E8 = 0, +0xF28 &= ~0x10, AI +0x7DD = 0, AI +0x144, +0x20C &= ~0x40000, 800ABEB0 (idle reset); 800A30A8 (the AI record)
// first, 800ABC50 (the entry's sizes) after the anim.
static void spawn_resets(Creature& c) {
  ai_record_reset(c);  // 800A30A8
  c.ai.x144 = 1.0f;  // (AI +0x144 = DAT_8019FB24)
  c.ai.x764 = 1.0f;  // (AI +0x764 = DAT_8040902C)
  c.push[0] = c.push[1] = 0.0f;
  c.f28 = (c.f28 | 0x100000u) & ~0x10u;
  AnimStateInit(c.anim, 1);  // 80095558(c + 8, 1)
  idle_reset(c, 2);          // 800ABEB0(c, 2) (800A3224, before 80095558)
  AnimStateRandomTime(c.anim, c.slot);  // 800955A8 (after both: idle_reset doesn't touch the time)
  c.grounded = 0;
  entry_sizes(c);  // 800ABC50
  c.x102c = 0.0f;
  c.x1044 = 0.0f;
  c.ai.x7dd = 0;
  c.x1e8 = 0.0f;
  c.f20c &= ~0x40000u;
  if (c.f208 & 0x400u) c.ai.x7e6 = 0;  // 800A3224: a script creature walks ("default")
}

// 800A4E68(c, aisys): a creature from its spawn record placed. 800A3650 (the AI's flags +0x44C from the character)
// and 800A3224's AI part (800A30A8, 800ABC50) are ported in spawn_resets.
float g_default_move_range = 0.0f;  // DAT_8040900C

// 800A3650: the AI's flags and state reset from the character (c + 0x64), then the route reset 800ABB94.
// (The port keeps node / link references as indices, -1 none, where the original keeps pointers, 0 none.)
void CreatureAIReset(Creature& c) {
  const std::uint8_t* ch = c.chr->raw;
  // +0x44C: the link flags it may use: entry +0x40 | 0x200000C0 (0x20000140 with +0x208 bit 0), and by entry +0x04:
  // 8 without 0x4000000 -> 0x1000, 0x200000 -> 0x20, 0x400000 -> 0x10, 0x40 -> 4, 0x1000000 -> 8.
  std::uint32_t m = be32(ch + 0x40) | ((c.f208 & 1u) ? 0x20000140u : 0x200000C0u);
  const std::uint32_t f = be32(ch + 4);
  if ((f & 0x4000008u) == 8u) m |= 0x1000u;
  if (f & 0x200000u) m |= 0x20u;
  if (f & 0x400000u) m |= 0x10u;
  if (f & 0x40u) m |= 4u;
  if (f & 0x1000000u) m |= 8u;
  c.x44c = m;
  // +0x348 / +0x34C: the path sets. Outside free play (DAT_804091F8) or for a script creature (+0x208 0x400): the
  // character's file name (entry +0x0C) through DAT_80408D08 (8012CD50, installed by 8012A5D0 at the game's start):
  // 0xFF none (0), below 0x40 that bit (8015AA00: the 64-bit shift), else (0x40, "Everyone") all ones. Free play:
  // all ones.
  c.x440 &= ~0x4000u;
  c.x348 = 0;
  if (!GameFreePlay() || (c.f208 & 0x400u)) {
    const int k = c.chr->file ? CharScriptIndex(c.chr->file) : 0xFF;
    if (k != 0xFF) c.x348 = k < 0x40 ? (std::uint64_t(1) << k) : ~std::uint64_t(0);
  } else {
    c.x348 = ~std::uint64_t(0);
  }
  c.x1082 = 0;
  // DAT_8040900C (the default movement range: SetDefaultMovementRange, 8013A264; 0 from each NewMode) to +0x448;
  // +0x440 bit 8 when it is above 0 (DAT_8019FB3C = 0).
  const float leash = g_default_move_range;  // DAT_8040900C
  c.f24 = (c.f24 & 0xE87FFFFCu) | 0x60000000u;
  c.f28 &= 0x3673FFu;
  c.x1058 = 3.4028235e38f;  // DAT_8019FB40
  c.xf10 = 0.0f, c.xf14 = 0.0f;  // DAT_8019FB3C
  c.xf38 = -1;  // +0xF38 = 0
  c.x448 = leash;
  c.x440 = (c.x440 & ~0x1Cu) | (leash <= 0.0f ? 0u : 8u);
  c.xf04 = 1.0f;  // DAT_8019FB44
  c.f24 &= 0xFFFFF9FFu;
  if (c.type == 0x2B || !(c.f208 & 4u)) c.f24 &= ~0x100u;
  else c.f24 |= 0x100u;
  // The awareness fields (+0x2F4 / +0x2FC / +0x304 / +0x30C / +0x318 / +0x658 / +0xEFC 0, +0x300 / +0x310 FLT_MAX).
  c.xefc = nullptr;
  c.x2f4 = c.x2fc = c.x304 = c.x30c = nullptr;
  c.x318 = 0;
  c.x658 = 0;
  c.x1081 = -1;
  c.f24 &= 0x7FC7FF63u;
  c.x310 = 3.4028235e38f;
  c.x440 &= 0xFFF4FFFFu;
  c.xf08 = 0.0f, c.xf00 = 0.0f;
  c.x300 = 3.4028235e38f;
  c.x3e0 = 0.0f;
  // +0xF60 cleared for 0x68 bytes (the first two joint turns).
  c.turns[0] = NuJointTurn{};
  c.turns[1] = NuJointTurn{};
  // +0x388 / +0x38C / +0x298 = 0 (not kept).
  c.nturns = 0;         // +0x1083
  c.look_key = nullptr;  // +0xFFC
  // +0x20C 0x40000000 for a character with entry flag 0x8000 that is not a player; 0x100000 cleared.
  if ((f & 0x8000u) && c.player == -1) c.f20c |= 0x40000000u;
  else c.f20c &= ~0x40000000u;
  c.f20c &= ~0x100000u;
  // 800ABB94: the route reset.
  c.x3e4 = c.x3e8 = -1;  // (0: no link pair)
  c.x342 = c.x344 = 0xFFFF;
  c.x3d8 = -1;           // (0: no special node)
  c.x108a = c.x108b = 0;
  c.x450 = 0;
  c.xf2c = 0;
  c.x440 &= 0xF9BFFFFFu;
  c.x108c = 0.0f;  // DAT_8019FE9C
  c.f28 &= ~0x20u;
  c.x3ac = c.x3b0 = -1;  // +0x3AC..+0x3C3 cleared (0x18 bytes: path, link none)
  c.x3b4 = 0;
  c.x3b8 = 0;
  c.x3bc = c.x3c0 = 0.0f;
  c.x40b = 0;
  c.x40a = 0xFF;
  c.x340 = -1;
  if (AiSys* s = AISys()) AITrackLinks(*s, c, 0xFF, 1);  // 8008A04C(world +0x2E8, c, c + 0x2A0, 0xFF, 1)
}

void CreatureAISpawn(Creature& c, AiSys& s) {
  if (c.x346 >= s.spawns.size()) return;
  CreatureAIReset(c);  // 800A3650
  spawn_resets(c);  // 800A3224
  special_cancel(c, 0);  // 801261FC
  ai_reset(c);           // 800A2F94
  c.x1085 = c.x1084 = std::int8_t(c.chr->info()->raw[0xC2]);
  c.ai.x7d6 = c.chr->info()->raw[0xC3];
  c.ai.x7d7 = 4;
  const AiSpawn& r = s.spawns[c.x346];
  if (r.flags & 1) c.x440 |= 0x1000000u;
  else c.x440 &= ~0x1000000u;
  c.x440 &= ~0x1000u;
  for (int k = 0; k < 4; ++k) c.x234[k] = r.x98[k];
  // The formation offset: x = dx x ((col + 1) >> 1) (odd columns to the other side), z = -dz x row; turned by the
  // record's (or the locator's) angle and added to its position.
  float off[3];
  off[0] = r.dx * float((c.x395 + 1) >> 1);
  if (c.x395 & 1) off[0] = -off[0];
  off[1] = 0.0f;
  off[2] = -r.dz * float(c.x396);
  std::uint32_t angle;
  const float* base;
  int path, link, path_b;
  if (c.x454 == 0 || c.x404 < 0 || c.x404 >= int(s.locators.size())) {
    angle = std::uint32_t(r.angle);
    base = r.pos;
    path = r.path, link = r.link, path_b = r.x48;
  } else {
    const AiLocator& l = s.locators[std::size_t(c.x404)];
    if (std::getenv("LSW_TRACE_RESPAWN_LOCATOR"))  // (not in the original)
      std::fprintf(stderr, "[respawn locator] creature %d respawns at locator %d (%s)\n", c.index, c.x404, l.name.c_str());
    angle = std::uint32_t(l.angle);
    base = l.pos;
    c.x404 = -1;
    path = l.path, link = l.link, path_b = l.x28;
  }
  const float sn = NuSin(angle), cs = NuCos(angle);  // 8000C8BC
  const float x = off[0];
  off[0] = x * cs + off[2] * sn;
  off[2] = off[2] * cs - x * sn;
  for (int k = 0; k < 3; ++k) c.pos[k] = off[k] + base[k];  // 8000EDD4
  std::memcpy(c.mid, c.pos, sizeof c.mid);  // (+0xA8 / +0x90 / +0x9C)
  c.vel[0] = c.vel[1] = c.vel[2] = 0.0f;    // DAT_801D5964
  CreatureFloorProbe(c);     // 800A34B0
  CreatureSnapToFloor(c, 0);  // 800ABA9C(c, 0)
  c.ry = std::uint16_t(angle);
  c.yaw = c.yaw_want = std::uint16_t(angle);
  // 8000C9AC(1.0, +0xF54, angle): not ported. 8008F57C(rec, path), 8008B204(rec, +0x6C, link, n).
  AIRecSetPath(c, path);
  AIRecSetLink(c, c.pos, link, unsigned(std::uint8_t(path_b)));
  c.dead = 0;
  // 8007ECB8(aisys, rec, rec, the record, its script name, no state (Base), default).
  AIScriptSet(&s, &c.script, c.script, &r, r.script.c_str(), nullptr, true, nullptr, nullptr);
  c.x40b = 0;
  c.x40a = 0xFF;
  c.x340 = -1;
  AnimStateInit(c.anim, 1);  // 80095558(c + 8, 1)
  AnimStateRandomTime(c.anim, c.slot);  // 800955A8
  std::memcpy(c.x320, c.pos, sizeof c.x320);
  c.f24 |= 0x60;
  c.x440 &= ~0x40u;
  // (+0x108A / +0x108B = 0, +0x108C / +0x32C = 0, +0x3D8 = 0: fields not in the port.)
  c.x1078 = 0xFFFF;  // 8001E430(scene, +0x90): portal rooms not ported
  c.f20c |= 0x80000u;
  ++c.x454;
  c.x40c = 2;
  if (AiGroup* g = c.group) {
    g->placed |= 1u << c.x394;  // (8015AA00(0, 1, n) = the 64-bit 1 << n: its low word)
    AiGroup::Row& row = g->row[c.x396 & 3];
    row.placed |= std::uint8_t(1u << (c.x394 - c.x396 * r.cols));
    if (c.x395 == 0) {
      std::memcpy(row.pos, c.pos, sizeof row.pos);
      // Row +0x00..+0x14 = the creature's +0x3AC..+0x3C0.
      row.path = c.x3ac, row.link = c.x3b0, row.dir = c.x3b4, row.x0c = c.x3b8, row.t = c.x3bc, row.across = c.x3c0;
      row.angle = c.ry;
      row.next = -1;
      row.x30 &= ~0x40000000u;
    }
  }
  std::memcpy(c.x1c4, c.pos, sizeof c.x1c4);
  // (No 800D3814 here: 800A4E68 leaves the box from the creature's last update until its next 800A696C; nothing reads
  // it in between.)
  static const bool trace = std::getenv("LSW_TRACE_AI") != nullptr;
  if (trace)
    std::fprintf(stderr, "[ai] placed %d %s (%s, type 0x%02X) member %d at (%.3f %.3f %.3f) angle 0x%04X floor %.3f\n",
                 c.index, r.name.c_str(), r.char_name.c_str(), c.type, c.x394, c.pos[0], c.pos[1], c.pos[2], c.ry,
                 c.floor);
}

// 8012C1C8(type, pos, angle, script, path ref, group, no_snap): a creature made by the game for an AI script (the
// diner's customers, Dexter, the waitress; 800BC1A8 / 800C28AC / 800C3054 too). Nothing while DAT_80408FB4 (0 here).
// AddCreature(type, 0); +0x208 |= 0x400 (| 4 / | 1 by the character's flags 0x200 / 4); +0x105C 1 / 4 by 0x400 /
// 0x2000; the view / hearing distances +0x234.. from info +0x84..; the awareness fields cleared (+0x2F4 / +0x2FC /
// +0x304 / +0x30C / +0xEFC 0, +0x300 / +0x310 FLT_MAX, +0x318 0), +0x440 &= 0xFFF4FFFF, +0x1081 = -1, +0x3E0 / +0xF00 /
// +0xF08 = 0, +0xF24 &= 0x7FC7FFFF; 800A3650; the position and angle (+0x27E / +0x1066 / +0x1068); 800A3224; +0xA8 /
// +0x90 / +0x9C = it, velocity 0; the collision (800D5090 / 800D4CD0: AddCreature's cylinder here); the .rtl sample
// (8013FB54); +0x28C = 1, +0x290 / +0x107D = 0, +0xF28 &= ~0x100; the floor probe and (unless no_snap) snap; 800AC728(1,
// 1, -1) (+0xF24 0x60, +0x1078); +0x1024 = 1, dead 0, AI +0x7D5 = 0, +0x28D = 0, +0x268 / +0x26C = 0, +0x20C &=
// ~0x20000000, +0x208 &= ~0x100, +0x260 / +0x264 = FLT_MAX; the path fields +0x3AC.. cleared, +0x340 = -1, +0x40A = 0xFF,
// +0x40B = 0; with a path ref its path and link (8008F57C / 8008B204), else tracked (8008A04C, n 0xFF); the script at
// its Base (8007ECB8); +0x21C = 2e6; 800E6BF8; +0x1C4 = the position.
Creature* CreatureScriptSpawn(int type, const float pos[3], int angle, const char* script, const AiPathRef* ref,
                              bool no_snap, AiGroup* group) {
  AiSys* s = AISys();
  if (!pos || !s) return nullptr;
  Creature* cp = AddCreature(type, 0);
  if (!cp) return nullptr;
  Creature& c = *cp;
  const std::uint32_t ef = c.chr->flags();  // (the type's entry +0x04)
  c.f208 |= 0x400;
  if (ef & 0x200) c.f208 |= 0x404;
  else if (ef & 4) c.f208 |= 0x401;
  if (ef & 0x400) c.f105c |= 1;
  if (ef & 0x2000) c.f105c |= 4;
  for (int k = 0; k < 4; ++k) c.x234[k] = bef32(c.chr->info()->raw + 0x84 + k * 4);
  c.x2f4 = c.x2fc = c.x304 = c.x30c = c.xefc = nullptr;
  c.x300 = c.x310 = 3.4028235e38f;  // DAT_801ACF84
  c.x318 = 0;
  c.x440 &= 0xFFF4FFFFu;
  c.x1081 = -1;
  c.xf00 = c.x3e0 = c.xf08 = 0.0f;
  c.f24 &= 0x7FC7FFFFu;
  CreatureAIReset(c);  // 800A3650
  // 80069810 (the 0x40 records at 80399DAC: their objects' +0x44 / +0x4C / +0x50 reset): not ported.
  std::memcpy(c.pos, pos, sizeof c.pos);
  c.ry = c.yaw = c.yaw_want = std::uint16_t(angle);
  // A group (param_6): c joins it (800868B4) and moves to its place in the formation: across = dx (+0x128) x
  // ((column + 1) >> 1), negative for odd columns (+0x395), back = -dz (+0x12C) x row (+0x396), turned by the angle
  // (8000C8BC) and added to the position.
  if (group) {
    AIGroupAdd(group, c);
    float off[3] = {group->dx * float((c.x395 + 1) >> 1), 0.0f, -group->dz * float(c.x396)};  // DAT_801ACF80 (0)
    if (c.x395 & 1) off[0] = -off[0];
    const float sn = NuSin(std::uint32_t(angle) & 0xFFFF), cs = NuCos(std::uint32_t(angle) & 0xFFFF);
    const float x = off[0] * cs + off[2] * sn, z = off[2] * cs - off[0] * sn;
    c.pos[0] += x, c.pos[2] += z;
  }
  spawn_resets(c);  // 800A3224
  std::memcpy(c.mid, c.pos, sizeof c.mid);
  std::memcpy(c.prev_pos, c.pos, sizeof c.prev_pos);
  std::memcpy(c.prev_mid, c.pos, sizeof c.prev_mid);  // (+0xA8)
  c.vel[0] = c.vel[1] = c.vel[2] = 0.0f;  // DAT_801D5964
  CreatureBoxSize(c);  // 800D5090 / 800D4CD0
  if (c.ai.pad) GamePadRumbleClear(*c.ai.pad);  // 800ABF60 (the pad record's rumble record)
  // The sock record (+0x601 / +0x602 = -1, 80098190 /
  // 80098858 with socks, 800A333C's AI +0x730): the port's socks are the players' only.
  RtlSampleInit(c.pos, c.rtl);  // 8013FB54(+0x6C, +0x468)
  // 8000C9AC(1.0, +0xF54, angle) and AI +0x724 = 0: not ported.
  c.age = 0;     // +0x107D
  c.posed = 0;   // +0x290
  c.drawn = true;  // +0x28C
  c.f28 &= ~0x100u;
  CreatureFloorProbe(c);  // 800A34B0
  if (!no_snap) CreatureSnapToFloor(c, 0);  // 800ABA9C(c, 0)
  c.f24 = (c.f24 & ~0x20u) | 0x60u;  // 800AC728(c, 1, 1, -1)
  c.x1078 = 0xFFFF;  // (8001E430(scene, +0x90): portal rooms not ported)
  c.dead = 0;
  c.ai.x7d5 = 0;
  c.f20c &= ~0x20000000u;
  c.f208 &= ~0x100u;
  // (+0x1024 = 1, +0x28D = 0, +0x268 / +0x26C = 0, +0x260 / +0x264 = FLT_MAX: not in the port.)
  c.x3ac = c.x3b0 = -1;  // 80155D54(+0x3AC, 0, 0x18)
  c.x3b4 = 0;
  c.x3b8 = 0;
  c.x3bc = c.x3c0 = 0.0f;
  c.x340 = -1;
  c.x40a = 0xFF;
  c.x40b = 0;
  if (!ref) {
    AITrackLinks(*s, c, 0xFF, std::int8_t(c.grounded));  // 8008A04C
  } else {
    AIRecSetPath(c, ref->path);  // 8008F57C
    AIRecSetLink(c, c.pos, ref->link, ref->x28 & 0xFF);  // 8008B204
  }
  AIScriptSet(s, &c.script, c.script, nullptr, script, nullptr, true, nullptr, nullptr);  // 8007ECB8
  c.prev_floor = 2000000.0f;  // +0x21C (DAT_801ACF9C)
  // 800E6BF8 (the control callbacks' first call: runs with the creature's control each frame here).
  std::memcpy(c.x1c4, c.pos, sizeof c.x1c4);
  // (No 800D3814 here: the box stays AddCreature's (800A55D4, at the start-position slot) until the creature's next
  // 800A696C; the bolts' and explosions' hit tests (800B6078, 800B87BC) and the Force highlight (800F7B44) may read
  // it in between.)
  if (std::getenv("LSW_TRACE_AI"))  // (not in the original)
    std::fprintf(stderr, "[ai] script spawn %d: type 0x%02X (%s) at (%.3f %.3f %.3f) angle 0x%04X, path %d link %d\n",
                 c.index, c.type, script ? script : "", c.pos[0], c.pos[1], c.pos[2], c.ry, c.x3ac, c.x3b0);
  return cp;
}

void CreatureRumble(const Creature* c, float x) {  // 800ABFCC
  if (c && c->ai.pad && c->ai.pad->pad) NuSoundRumble(0.0f, x, c->ai.pad->pad);
}
// 800AC020(x, pad): 80044F28 with f2 = f3 = DAT_8019FEEC (0) and x in f1, which 80044F28 does not read; its test
// (f2 > 0 or f3 > 0, DAT_801940FC) fails, so it never rumbles. Kept as the call the original makes.
void CreatureRumbleSustain(const Creature* c, float x) {
  (void)x;
  if (c && c->ai.pad && c->ai.pad->pad) NuSoundRumble(0.0f, 0.0f, c->ai.pad->pad);
}
void PlayersRumble(float x) {  // 800AC0C0
  for (const Creature* c : g_players)
    if (c && (c->f20c & 0x1000000u)) CreatureRumble(c, x);
}

void CreatureSwapModeStart() { swap_mode_start(); }
void CreatureSparksTick(float dt) {  // 8009FB78 after 8007373C (DAT_8019EB10 = 0.0)
  if (0.0f < g_sparks_timer) g_sparks_timer -= dt;  // DAT_80409734
}

void CreatureSwapTrails(float dt) { swap_trails(dt); }

void CreaturePlayersJoin(const int pads[2], float dt) { players_join(pads, dt); }

bool CreatureBothPlayersIn() {
  return g_players[0] && (g_players[0]->f20c & 0x1000000u) && g_players[1] && (g_players[1]->f20c & 0x1000000u);
}

void CreaturePauseQuitDropOut(int slot) {
  if (0 <= slot && slot < 8 && g_players[slot]) {
    Creature& c = *g_players[slot];
    c.f20c &= ~0x1000000u;
    script_to_base(c);  // 800AB98C
    if (GameCameraCut() != 2) GameCameraBlend(1.0f, 0.0f);  // 800B00B8(DAT_801A018C, DAT_801A0190)
  }
  PauseClose();  // 800A1C18
}

void CreatureDropOutMenu(int slot) {
  if (0 <= slot && slot < 2) drop_out(slot, true);  // 800D1840(slot, 1)
}

// 8009EC80: DAT_8040912C = 1; 80075D00(2, 0) (0x3F3 with DAT_80408C48 / BF0: not ported); the pause clock 803E0108 set
// to 0 (800B9928; ticked while paused, read by nothing else: not kept); the sound effects stopped (8006DEE4), the music
// paused (8006E11C), "MenuSelect" (8006DCD4), the rumble stopped (80044FD4); the HUD clock DAT_8040AFA0 and the hint fade
// DAT_80409578 = 0; DAT_80408F98 = player; each of the eight players' AI +0x6F8 = 0, +0x764 = DAT_8040902C (1);
// 800CC6C4 (the hub signs); the pod race's pulse DAT_8040AFA4 = 0.
void PauseOpen(int player) {
  PauseFlagSet(true);
  MenuSet(2, 0);
  MusicStopEffects();  // 8006DEE4
  MusicPause();        // 8006E11C
  SfxPlayName("MenuSelect", nullptr);
  NuPadRumbleStopAll();  // 80044FD4
  HudBlinkReset();     // DAT_8040AFA0 = 0
  HintAlphaReset();    // DAT_80409578 = 0
  PausePlayerSet(player);
  for (Creature* p : g_players)
    if (p) p->ai.x6f8 = 0.0f, p->ai.x764 = 1.0f;
  HubSignsReset();     // 800CC6C4
  PodRacePulseReset(); // DAT_8040AFA4 = 0
  static const bool trace = std::getenv("LSW_TRACE_PAUSE") != nullptr;  // (not in the original)
  if (trace) std::fprintf(stderr, "[pause] opened by player %d (menu %d)\n", player, MenuCurrent());
}

void PauseClose() {  // 800A1C18
  PauseFlagSet(false);
  MenuSaveCursor();  // 80078E90(803D906C + depth x 0xE0)
  MenuReset();       // 80078E40
  // 8006DF18: empty.
  MusicResume();     // 8006E184
  SfxPlayName("MenuBack", nullptr);
  static const bool trace = std::getenv("LSW_TRACE_PAUSE") != nullptr;  // (not in the original)
  if (trace) std::fprintf(stderr, "[pause] closed\n");
}

void PodTrailReset() {  // 8010BD90
  for (int& id : g_pod_trail_inst) id = -1;
}

// 800B44EC's creature parts, after the players are placed (800A39A8): 80103D18 (the speed sum) and 800ABCC8 (the
// pad players, aisys +0x1380 / +0x1384: player 1 / 2 slots as CreatureUpdate fills them).
void CreaturesModeStartPlayers() {
  speed_sum();  // 80103D18
  CreaturesPadPlayers();  // 800ABCC8
}

Creature* CreatureTagSwap(Creature& c, Creature* o) { return tag_swap_impl(c, o); }  // 800EC9B8

void CreaturesPadPlayers() {  // 800ABCC8
  if (AiSys* s = AISys()) {
    s->p1 = s->p2 = nullptr;
    for (int k = 0; k < 2; ++k)
      if (g_players[k] && (g_players[k]->f20c & 0x1000000u)) (s->p1 ? s->p2 : s->p1) = g_players[k];
  }
}

// 800E82B8: the pods' wanted throttle (80409760 [2]) and throttle (80409768 [2]) = 0 (DAT_801A8EC4), the rate
// (80409770 [2]) = 1.0 (DAT_801A8EC8), plus (when L, the animation length 800215F0 of DAT_80408DF0 +0x1C's +0x44
// record, is above 0) GameRand() x 1/65535 (DAT_801A8ED8) x (L - 1). The record = type 0x22's model slot (DAT_80408DF0
// +0x1C's +0x44, slot table +0x18 x 0x54) anim 1 (+0xC [1]): pod_anim1. In the pod races L = 147, so each pod's clock
// starts at a random frame.
void CreaturePodsModeStart() {
  const NuAnim* an = pod_anim1();
  const float len = an ? NuAnimLength(*an) : 0.0f;
  for (int i = 0; i < 2; ++i) {
    g_pod[1 + i] = 0.0f;
    g_pod[3 + i] = 0.0f;
    g_pod_rate[i] = 1.0f;
    if (0.0f < len) g_pod_rate[i] += float(int(GameRand())) * (1.0f / 65535.0f) * (len - 1.0f);  // (800B9ED4)
  }
}

void CreaturePodsAreaStart() {
  if (const NuAnim* an = pod_anim1()) g_pod[0] = NuAnimLength(*an);
}

// 800B44EC's end: every creature with +0x20C 0x80080000 (in use and 0x80000) gets +0xF28 |= 0x100000.
void CreaturesModeStartFlags() {
  for (int i = 0; i < g_count; ++i) {
    Creature& c = g_creatures[i];
    if ((c.f20c & 0x80080000u) == 0x80080000u) c.f28 |= 0x100000u;
  }
}

}  // namespace lsw
