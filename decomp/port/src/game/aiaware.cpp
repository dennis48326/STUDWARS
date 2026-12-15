// Who the AI creatures notice and fight (gameapi ai: part 41). 80128D58 builds the sides' lists (goodies and
// baddies: +0x208 bit 0 the baddie side, bit 2 neutral and left out), then after the creatures' scripts:
// 8008FCD0 (the near table: who can sense whom by view distance, view heights and line of sight) and 80127FF8
// (who is aware of whom, the nearest, each baddie's target and so each creature's opponent, record +0x64).
// 8012CD28 (a player who hits something) makes the baddies around it aware of it.
#include "game/aiaware.hpp"
#include "game/force.hpp"
#include "game/head_turn.hpp"
#include "game/camera.hpp"

#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "game/aisys.hpp"
#include "game/character.hpp"
#include "game/creature.hpp"
#include "game/gamepad.hpp"
#include "game/level.hpp"
#include "lsw/port.hpp"
#include "game/terrain.hpp"
#include "nu2/numath.hpp"

namespace lsw {

int CurrentLevelId();  // main.cpp: DAT_804093AC

namespace {

// World +0x2E0's header (80095038, 0x218 bytes before the creature array): the near table (+0x08: bit j of
// near[i] = creature i senses creature j), the next pair to test (+0x208 the goodie, +0x20C the baddie) and +0x210
// (bit 31: DontRaycastLOS, no line-of-sight test).
struct NearTable {
  std::uint64_t near[kCreatureMax] = {};
  int g = 0, b = 0;
  std::uint32_t x210 = 0;
};
NearTable g_near;
std::uint8_t g_cursor = 0;   // aisys +0x1379: the goodie the awareness pass does next
bool g_changed = false;      // aisys +0x1378 bit 0x4000: a baddie's target changed during this round
Creature* g_attacker = nullptr;  // DAT_8040B010 (8012CD28: a player who hit something)
float g_attacker_at[3] = {};     // DAT_804017EC..F4 (its +0x90 then)

int g_neutrals = 0;  // DAT_804099B4: listed creatures of neither side (+0x208 bit 4), counted by 80128D58
std::vector<Creature*> g_goodies, g_baddies, g_listed;  // 80128D58's local_280 / local_180 / local_380
std::vector<Creature*> g_crowd;  // local_380 as the push loop fills it (+0x20C 0x80000, alive, +0xEF8 0)
std::uint64_t g_union = 0;  // the listed creatures' awareness masks (record +0x78 / +0x7C) OR-ed, before the scripts

std::uint64_t bit(const Creature* c) { return std::uint64_t(1) << unsigned(c->index); }  // 8015AA00(0, 1, +0x291)
bool has(std::uint64_t m, const Creature* c) { return (m & bit(c)) != 0; }                // 8015B004
void put(std::uint64_t& m, const Creature* c, bool on) {
  if (on) m |= bit(c);
  else m &= ~bit(c);
}
float dist3(const float* a, const float* b, float* v) {  // 8000CCA4: |a - b|, v = a - b
  for (int k = 0; k < 3; ++k) v[k] = a[k] - b[k];
  return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}
bool trace() {
  static const bool on = std::getenv("LSW_TRACE_AWARE") != nullptr;  // (not in the original)
  return on;
}

// +0xF54 / +0xF5C: the facing (8000C9AC(1.0, .., +0x27E) in 800A76AC: (sin, 0, cos) of the yaw).
float facing_dot(const Creature& c, float dx, float dz) {
  return NuSin(c.ry) * dx + NuCos(c.ry) * dz;
}

// 8008FB18(0.0, 100, from, move, 0): the terrain between (DAT_80408DEC = 1: in steps of 5, DAT_80408DE8; a
// move longer than 100 is not tested and counts as clear).
bool los_blocked(const float* from, const float* move) {
  const float d2 = move[2] * move[2] + move[0] * move[0] + move[1] * move[1];
  if (100.0f * 100.0f < d2) return false;  // DAT_8019DE30
  if (d2 < 5.0f * 5.0f) {
    float m[3] = {move[0], move[1], move[2]};
    return TerrainLineCheck(from, m, nullptr);
  }
  float len = std::sqrt(d2);
  const float k = 1.0f / len;  // 8000ED58(1.0, len)
  const float u[3] = {move[0] * k, move[1] * k, move[2] * k};
  float p[3] = {from[0], from[1], from[2]};
  while (0.0f < len) {
    float s;
    if (len < 5.0f) s = len, len = 0.0f;
    else s = 5.0f, len -= 5.0f;
    float step[3] = {u[0] * s, u[1] * s, u[2] * s};
    const float keep[3] = {step[0], step[1], step[2]};
    if (TerrainLineCheck(p, step, nullptr)) return true;
    for (int i = 0; i < 3; ++i) p[i] += keep[i];
  }
  return false;
}

// 8008FCD0(table, pairs, goodies, baddies): up to `pairs` (DAT_804099A0 = 2) goodie / baddie pairs a frame, in turn.
// G senses B: G's +0x20C 0x400000; or (either has 0x20000) already sensed and within G's view distance (+0x234) plus
// B's +0x244; or within that and B's height above G inside G's view heights (+0x240 < dy < +0x23C). The same the
// other way. Then the line of sight (from B's +0x90 to G's) unless DontRaycastLOS or either has 0x200000.
void near_pass() {
  int pairs = 2;  // DAT_804099A0
  const int ng = int(g_goodies.size()), nb = int(g_baddies.size());
  if (ng == 0 || nb == 0) return;
  NearTable& t = g_near;
  if (ng <= t.g) t.g = 0, ++t.b;
  if (nb <= t.b) t.b = 0;
  const int g0 = t.g, b0 = t.b;
  do {
    Creature* B = g_baddies[std::size_t(t.b)];
    do {
      Creature* G = g_goodies[std::size_t(t.g)];
      const float v[3] = {G->mid[0] - B->mid[0], G->mid[1] - B->mid[1], G->mid[2] - B->mid[2]};  // 8000EDF8
      const float d2 = v[2] * v[2] + v[0] * v[0] + v[1] * v[1];
      const float fg = G->x234[0] + B->x244, fb = B->x234[0] + G->x244;
      const bool sticky = ((G->f20c | B->f20c) & 0x20000u) != 0;
      std::uint64_t& ng_ = t.near[G->index];
      std::uint64_t& nb_ = t.near[B->index];
      bool bg, bb;
      if (G->f20c & 0x400000u) bg = true;
      else if (sticky && has(ng_, B) && d2 < fg * fg) bg = true;
      else bg = d2 < fg * fg && -v[1] < G->x234[2] && G->x234[3] < -v[1];
      if (B->f20c & 0x400000u) bb = true;
      else if (sticky && has(nb_, G) && d2 < fb * fb) bb = true;
      else bb = d2 < fb * fb && v[1] < B->x234[2] && B->x234[3] < v[1];
      if (bg || bb) {
        if ((t.x210 & 0x80000000u) || ((G->f20c | B->f20c) & 0x200000u) || !los_blocked(B->mid, v)) {
          put(ng_, B, bg);
          put(nb_, G, bb);
        } else {
          put(ng_, B, bg && (G->f20c & 0x200000u));
          put(nb_, G, bb && (B->f20c & 0x200000u));
        }
      } else {
        put(nb_, G, false);
        put(ng_, B, false);
      }
      --pairs;
      ++t.g;
      if (pairs == 0) return;
      if (g0 == t.g && b0 == t.b) return;
    } while (t.g < ng);
    t.g = 0;
    if (nb <= ++t.b) t.b = 0;
  } while (g0 != t.g || b0 != t.b);
}

// One side's look at the other (80127FF8's two halves): P (the looker) becomes aware of Q when Q is in P's near
// table and someone already knows of Q (the union mask), or P sees behind (+0x20C 0x100000), or Q is in front of P
// (+0xF54 / +0xF5C), or Q is within P's hearing (+0x238) and making noise (+0xF24 0x80000); never a player on level
// 0x7B. P loses Q beyond P's view distance plus Q's +0x244.
void look(Creature* P, Creature* Q, bool& known, float& d, float* v, bool flip) {
  // (v = B - G as in the original: 8000CCA4(B + 0x6C, G + 0x6C); flip = P is the baddie.)
  const float* bp = flip ? P->pos : Q->pos;
  const float* gp = flip ? Q->pos : P->pos;
  if (has(P->x318, Q)) {
    if (!known) d = dist3(bp, gp, v);
    known = true;
    if (P->x234[0] + Q->x244 <= d) put(P->x318, Q, false);
    return;
  }
  if (!has(g_near.near[P->index], Q)) return;
  if (!known) d = dist3(bp, gp, v);
  known = true;
  const float dx = flip ? -v[0] : v[0], dz = flip ? -v[2] : v[2];
  bool see;
  if (has(g_union, Q)) see = true;
  else if ((CurrentLevelId() == 0x7B && Q->player != -1) || !has(g_near.near[P->index], Q)) see = false;
  else see = (P->f20c & 0x100000u) || 0.0f <= facing_dot(*P, dx, dz) || (d < P->x234[1] && (Q->f24 & 0x80000u));
  if (see) put(P->x318, Q, true);
}

// 80127FF8(dt, aisys, listed, goodies, baddies, union): 0x20 pairs a frame, a goodie at a time (aisys +0x1379).
void aware_pass(float dt) {
  const int ng = int(g_goodies.size()), nb = int(g_baddies.size());
  if (ng == 0) return;
  // The player who hit something (8012CD28) when a goodie: baddies around it (B's hearing radius across, its view
  // heights) aware of it, it their +0xEFC for 5 s (DAT_801ACE88).
  if (g_attacker && !(g_attacker->f208 & 5u)) {
    for (Creature* B : g_baddies) {
      if (!has(B->x318, g_attacker)) {
        const float dx = g_attacker_at[0] - B->mid[0], dz = g_attacker_at[2] - B->mid[2];
        const float dy = g_attacker_at[1] - B->mid[1];
        if (!(dx < B->x234[1] && dz < B->x234[1] && dy < B->x234[2] && B->x234[3] < dy &&
              dx * dx + dz * dz < B->x234[1] * B->x234[1]))
          continue;
        B->xefc = g_attacker;
        put(B->x318, g_attacker, true);
      } else {
        B->xefc = g_attacker;
      }
      B->xf00 = 5.0f;
    }
    g_attacker = nullptr;
  }
  if (ng <= g_cursor) g_cursor = 0;
  int budget = 0x20;
  bool more = true, stable = nb == 0;
  if (!stable) {
    for (;;) {
      if (g_cursor < ng) {
        if (!more) break;
        do {
          Creature* G = g_goodies[g_cursor];
          Creature* best = nullptr;
          float bestd = FLT_MAX;  // DAT_801ACE8C
          for (Creature* B : g_baddies) {
            --budget;
            bool known = false;
            float d = 0.0f, v[3] = {};
            // G's look at B, then B's.
            if (!(B->f28 & 0x8000000u)) look(G, B, known, d, v, false);
            else put(G->x318, B, false);
            if (!(G->f28 & 0x8000000u)) {
              if (B->xefc == G) {  // the player that hit something near it: kept while near, +0xF00 runs down
                if (!known) d = dist3(B->pos, G->pos, v);
                put(B->x318, G, true);
                if (d < B->x234[0] + G->x244) {
                  B->xf00 -= dt;
                  if (B->xf00 < 0.0f) B->xefc = nullptr, B->xf00 = 0.0f;
                }
              } else {
                look(B, G, known, d, v, true);
              }
            } else {
              put(B->x318, G, false);
            }
            if (!has(G->x318, B) && !has(B->x318, G)) continue;
            if (!known) d = dist3(B->pos, G->pos, v);
            // B's choice: not of a goodie whose character has flag 0x800000, of type 9 unless a pad's, or when both
            // have info +0xE5 = 5; B with +0xF24 0x10 only of the players. Those go on B's ignore mask (+0x658).
            const bool can = G->chr && B->chr && !(G->chr->flags() & 0x800000u) && (G->type != 9 || (G->f20c & 0x1000000u)) &&
                             (G->chr->info()->raw[0xE5] != 5 || B->chr->info()->raw[0xE5] != 5);
            AiSys* s = AISys();
            if (!can || ((B->f24 & 0x10u) && (!s || (G != s->p1 && G != s->p2)))) {
              put(B->x658, G, true);
            } else if (!has(B->x658, G)) {
              if (d < B->x300) B->x2fc = G, B->x300 = d;
              const float dd = B->x304 == G ? d - 0.5f : d;  // DAT_80409994
              if (has(B->x318, G)) {
                if (!B->x30c) {
                  if ((!(B->x440 & 0x2000u) || has(g_near.near[B->index], G) || B->xefc == G) && dd < bestd)
                    best = B, bestd = d;
                } else if ((G->f20c & 0x1000000u) && (B->f28 & 0x40000000u)) {
                  // A player instead of a creature it has; of two players the nearer.
                  if (!(B->x30c->f20c & 0x1000000u) || dd < B->x310) best = B, bestd = d;
                }
              }
            }
            // G's nearest and its target.
            if (d < G->x300) G->x2fc = B, G->x300 = d;
            const float dg = G->x304 == B ? d - 0.5f : d;
            if (has(G->x318, B) && (!(G->x440 & 0x2000u) || has(g_near.near[G->index], B)) && dg < G->x310)
              G->x30c = B, G->x310 = d;
          }
          // The baddie for which G is the nearest new target takes it; G takes that baddie unless it chose one
          // nearer this round (+0x1A0 0x80000).
          if (best && best->x30c != G) {
            best->x30c = G;
            best->x310 = bestd;
            g_changed = true;
            if (has(G->x318, best) && (!(G->x440 & 0x80000u) || bestd < G->x310)) {
              G->x30c = best;
              G->x310 = bestd;
              G->x440 |= 0x80000u;
            }
          }
          if (ng <= ++g_cursor) {
            g_cursor = 0;
            stable = !g_changed;
            g_changed = false;
          }
          more = 0 < budget;
        } while (more);
      }
      if (!more || stable) break;
    }
    if (!stable) return;
  }
  // A round done with no change (or no baddies): each listed creature's opponent (+0x64 = its target, or AI +0x650
  // when set, +0x1A0 0x100000), its nearest (+0x54), the round's values reset; +0x1A0 0x10000 when someone knows of it.
  g_cursor = 0;
  for (Creature* c : g_listed) {
    if (Creature* f = c->ai.x650) {
      float v[3];
      c->x304 = f;
      c->x308 = dist3(c->pos, f->pos, v);
      c->x440 |= 0x100000u;
    } else {
      if (trace() && c->x304 != c->x30c)
        std::fprintf(stderr, "[aware] %d (type 0x%X): opponent %d -> %d (%.2f)\n", c->index, c->type,
                     c->x304 ? c->x304->index : -1, c->x30c ? c->x30c->index : -1, c->x310);
      c->x304 = c->x30c;
      c->x308 = c->x310;
      c->x440 = (((c->x440 >> 19) & 1u) << 20) | (c->x440 & 0xFFEFFFFFu);
    }
    c->x2f4 = c->x2fc;
    c->x2f8 = c->x300;
    c->x2fc = nullptr;
    c->x300 = FLT_MAX;
    c->x30c = nullptr;
    c->x310 = FLT_MAX;
    c->x440 &= 0xFFF7FFFFu;
    c->x440 = (c->x440 & 0xFFFCFFFFu) | (has(g_union, c) ? 0x10000u : 0u);
    c->f24 &= 0xFFF7FFFFu;
    c->x658 = 0;
  }
}

}  // namespace

void AIAwareReset() {
  g_cursor = 0;
  g_changed = false;
  g_attacker = nullptr;
  g_goodies.clear();
  g_baddies.clear();
  g_listed.clear();
}

namespace {
NearTable g_near_slots[2];  // the other world's header (world +0x2E0 of each world)
}  // namespace

void AIAwareHeaderCreate() { g_near = NearTable{}; }  // 80095038 (80155D54 over the 0x218 bytes)
void AIAwareWorldSwitch(int from, int to) {
  if (from >= 0 && from < 2) g_near_slots[from] = g_near;
  g_near = g_near_slots[to & 1];
  g_near_slots[to & 1] = NearTable{};
}
void AIAwareWorldReset() { g_near = NearTable{}; }

int AINeutralCount() { return g_neutrals; }

void AIAwareBegin(AiSys& s) {
  AIAntinodesFollow(s);  // (800875F8)
  g_crowd.clear();
  g_goodies.clear();
  g_baddies.clear();
  g_listed.clear();
  g_union = 0;
  g_neutrals = 0;
  // The players (801D5338, 8): the lead player first (DAT_80409004 = the second slot: the first two swapped).
  // Each one live (+0x20C 0x80080000), alive or waiting to come back (+0x103C), with an AI record, and on the inner
  // screen (AI +0x5E0 / +0x5E4 inside -0.85..0.85, DAT_801ACE94 / 801ACE98), or +0xF24 bit 3, or the rejoin timer
  // DAT_804099B0 at 0 or below (80128EA4). Otherwise it is not listed, and its round's picks are cleared: +0x30C,
  // +0x2F4, +0x2FC, +0x304 = none, +0x300 / +0x310 = FLT_MAX (DAT_801ACE9C), +0x440 bit 0x80000 off.
  const bool timer_out = g_rejoin_t <= 0.0f;
  for (int i = 0; i < 8; ++i) {
    Creature* c = g_players[i];
    if (i < 2 && s.p1 && g_players[1] == s.p1) c = i == 0 ? s.p1 : g_players[0];
    if (!c || (c->f20c & 0x80080000u) != 0x80080000u || (c->dead && !(0.0f < c->x103c))) continue;
    const float sx = c->ai.scr[0], sy = c->ai.scr[1];
    if (!((-0.85f < sx && sx < 0.85f && -0.85f < sy && sy < 0.85f) || (c->f24 & 8u) || timer_out)) {
      c->x30c = nullptr, c->x2f4 = nullptr, c->x2fc = nullptr, c->x304 = nullptr;
      c->x300 = 3.4028235e38f, c->x310 = 3.4028235e38f;
      c->x440 &= ~0x80000u;
      continue;
    }
    if (c->f208 & 1u) g_baddies.push_back(c);
    else if (!(c->f208 & 4u)) g_goodies.push_back(c);
    else ++g_neutrals;
  }
  // Then the AI creatures (+0x208 0x400).
  for (int i = 0; i < CreatureCount(); ++i) {
    Creature* c = CreatureAt(i);
    if (!c || (c->f20c & 0x80080000u) != 0x80080000u || c->dead) continue;
    if (c->f208 & 0x400u) {
      if (c->f208 & 1u) g_baddies.push_back(c);
      else if (!(c->f208 & 4u)) g_goodies.push_back(c);
    else ++g_neutrals;
    }
  }
  // The creatures the AI runs on (+0x20C 0x80000, alive; +0xEF8 0: not kept): their masks before the scripts.
  // (80128D58's first loop: +0x244 = 2 (DAT_804099BC) while someone knows of it (+0x440 0x30000), else 0.)
  for (int i = 0; i < CreatureCount(); ++i) {
    Creature* c = CreatureAt(i);
    if (!c || !(c->f20c & 0x80000u) || c->dead) continue;
    c->x244 = (c->x440 & 0x30000u) ? 2.0f : 0.0f;
    // During a camera cut (DAT_8040AFA8) a +0x20C 0x800000 creature's pad record keeps only bit 0x4000 (+4 / +8).
    if (GameCameraCut() != 0 && (c->f20c & 0x800000u) && c->ai.pad) c->ai.pad->held &= 0x4000u, c->ai.pad->pressed &= 0x4000u;
    g_listed.push_back(c);
    g_union |= c->x318;
  }
}

void AIAwareMark(Creature& c) {
  if (!(c.f20c & 0x80000u) || c.dead || c.pulled) {
    // Out of the list: its opponent dropped unless waiting to come back (+0x103C).
    if (c.x103c <= 0.0f) {
      c.x304 = nullptr;
      c.x2f4 = nullptr;
      c.x440 &= 0xFFFBFFFFu;
    } else {
      c.x440 |= 0x40000u;
    }
    return;
  }
  // Listed (local_380, the crowd's order): its priority (+0x294) and +0x296 = 0.
  g_crowd.push_back(&c);
  std::uint16_t pri = std::uint16_t(CreatureCount() - c.index);
  if (c.f20c & 0x40000000u) pri |= 0x8000u;
  if (std::int32_t(c.x444) < 0) pri |= 0x4000u;
  if (c.x440 & 1u) pri |= 0x2000u;
  if (c.x444 & 0x40000000u) pri |= 0x1000u;
  if (c.ai.pad && (c.ai.pad->flags & 0x4000u)) pri |= 0x800u;  // (AI +0x61C, its word +0x58)
  if (!(c.x3b8 & 0x8000u) || c.x3b0 < 0) pri |= 0x400u;
  if (c.x420 == 0.0f) pri |= 0x200u;
  c.x294 = pri;
  c.x296 = 0;
  c.x440 |= 0x40000u;
  // An opponent no longer live or not in the list loses it (DAT_801ACE9C).
  if (Creature* o = c.x304; o && (!(o->f20c & 0x80000000u) || !(o->x440 & 0x40000u))) {
    c.x304 = nullptr;
    c.x308 = FLT_MAX;
  }
}

// The crowd: the listed creatures' walk points (+0x330) kept apart, then steered round the antinodes (80088AAC).
//
// "Fixed" for a pair: the other is on its team masks (+0x388 / +0x38C: only 800A3650 writes them, 0), else the
// flag array 80128D58 passes (r1+0x20, 64 words): NO CODE WRITES IT, so the original reads stale stack there.
// STAND-IN: 0 (not fixed). A pad-controlled one (+0x20C 0x1000000) is always fixed. +0x298 (a partner never
// pushed) is only ever 0 (800A3650).
//
// coincident(): two walk points exactly equal (members of a spawn record past its group's 8 places, e.g.
// Negotiations_C's Creature13 x10, all placed on the record's point) give the original (sum - 0) / 0 = inf and a NaN
// walk point, and from it (800A696C) a NaN speed and position. That never shows in play, so for such pairs the
// original's stale flag words must say fixed; the port skips a pair at distance 0 (STAND-IN).
namespace {
bool team_hit(const Creature&, const Creature&) { return false; }  // (+0x388 / +0x38C & 8015AA00(0, 1, +0x291))

// 80088CD8: +0x3E0 counts down (not below 0, DAT_8019C840). Each pair with walk points within the sum of their
// steps (+0x33C) in x and z and y boxes overlapping: the higher priority (+0x294) is fixed (both when equal); the
// lower, when free and closer than the sum (2-D), is pushed out to it along the line, if the pusher's priority is
// above the highest that has pushed it (+0x296, then raised to it). Then their timers (+0x3E0) are shared (the
// longer, when either is over 1 s; else the running one's) with its side bit (+0x440 0x8000), and creatures of two
// sides (+0x208 bit 0) both get +0x440 0x20000 (0x10000 off).
void crowd_2d(float dt) {
  const int n = int(g_crowd.size());
  for (Creature* c : g_crowd) {
    c->x3e0 -= dt;
    if (c->x3e0 < 0.0f) c->x3e0 = 0.0f;
  }
  for (int i = 0; i + 1 < n; ++i) {
    Creature& A = *g_crowd[std::size_t(i)];
    for (int j = i + 1; j < n; ++j) {
      Creature& B = *g_crowd[std::size_t(j)];
      float d[3] = {A.x330[0] - B.x330[0], 0.0f, 0.0f};
      const float sum = A.x33c + B.x33c;
      if (!(d[0] <= sum && -sum <= d[0])) continue;
      d[2] = A.x330[2] - B.x330[2];
      if (!(d[2] <= sum && -sum <= d[2] && A.box_min[1] <= B.box_max[1] && B.box_min[1] <= A.box_max[1])) continue;
      int fa = team_hit(A, B) ? 1 : 0;  // (else the flag array's word i: STAND-IN 0)
      int fb = team_hit(B, A) ? 1 : 0;
      if (A.f20c & 0x1000000u) fa = 1;
      if (B.f20c & 0x1000000u) fb = 1;
      if (B.x294 < A.x294) {
        fa = 1;
      } else {
        if (B.x294 <= A.x294) fa = 1;
        fb = 1;
      }
      if (fa != 0 && fb != 0) continue;
      const float l = std::sqrt(d[0] * d[0] + d[2] * d[2]);
      if (!(l < sum)) continue;
      if (l == 0.0f) continue;  // STAND-IN (see coincident())
      const float k = (sum - l) / l;
      d[1] = 0.0f;
      if (fa == 0) {
        if (fb == 0) {
          stub_hit(0x80088CD8, "AI crowd: Should never reach here");  // (the original's own message)
          for (int m = 0; m < 3; ++m) B.x330[m] -= d[m] * k;
        } else if (A.x296 < B.x294) {
          for (int m = 0; m < 3; ++m) A.x330[m] += d[m] * k;
          A.x296 = B.x294;
        }
      } else if (B.x296 < A.x294) {
        for (int m = 0; m < 3; ++m) B.x330[m] -= d[m] * k;
        B.x296 = A.x294;
      }
      Creature* to = nullptr;
      const Creature* from = nullptr;
      if (A.x3e0 <= 1.0f || B.x3e0 <= 1.0f) {
        if (1.0f < B.x3e0) {
          A.x3e0 = B.x3e0, to = &A, from = &B;
        } else if (0.0f < A.x3e0) {
          B.x3e0 = A.x3e0, to = &B, from = &A;
        }
      } else if (A.x3e0 <= B.x3e0) {
        A.x3e0 = B.x3e0, to = &A, from = &B;
      } else {
        B.x3e0 = A.x3e0, to = &B, from = &A;
      }
      if (to) to->x440 = (from->x440 & 0x8000u) | (to->x440 & ~0x8000u);
      if ((A.f208 & 1u) != (B.f208 & 1u)) {
        A.x440 = (A.x440 & 0xFFFCFFFFu) | 0x20000u;
        B.x440 = (B.x440 & 0xFFFCFFFFu) | 0x20000u;
      }
    }
  }
}

// 8008911C (level flag 0x20): the same in 3-D (y too, no box test), without priorities or timer sharing; a pair
// where either is the other's partner (+0x298) is fixed. Both free: the second is pushed; one free: that one.
void crowd_3d(float dt) {
  const int n = int(g_crowd.size());
  for (Creature* c : g_crowd) {
    c->x3e0 -= dt;
    if (c->x3e0 < 0.0f) c->x3e0 = 0.0f;  // DAT_8019C844
  }
  for (int i = 0; i + 1 < n; ++i) {
    Creature& A = *g_crowd[std::size_t(i)];
    for (int j = i + 1; j < n; ++j) {
      Creature& B = *g_crowd[std::size_t(j)];
      const float sum = A.x33c + B.x33c;
      int fa = team_hit(A, B) ? 1 : 0;  // (else the flag array: STAND-IN 0)
      int fb = team_hit(B, A) ? 1 : 0;
      if (A.f20c & 0x1000000u) fa = 1;
      if (B.f20c & 0x1000000u) fb = 1;
      if (fa != 0 && fb != 0) continue;
      float d[3] = {A.x330[0] - B.x330[0], 0.0f, 0.0f};
      if (!(d[0] <= sum && -sum <= d[0])) continue;
      d[2] = A.x330[2] - B.x330[2];
      if (!(d[2] <= sum && -sum <= d[2])) continue;
      d[1] = A.x330[1] - B.x330[1];
      if (!(d[1] <= sum && -sum <= d[1])) continue;
      const float l = std::sqrt(d[2] * d[2] + (d[0] * d[0] + d[1] * d[1]));
      if (!(l < sum)) continue;
      if (l == 0.0f) continue;  // STAND-IN (see coincident())
      const float k = (sum - l) / l;
      if (fa == 0 && fb != 0) {
        for (int m = 0; m < 3; ++m) A.x330[m] += d[m] * k;
      } else {
        for (int m = 0; m < 3; ++m) B.x330[m] -= d[m] * k;
      }
      if ((A.f208 & 1u) != (B.f208 & 1u)) {
        A.x440 = (A.x440 & 0xFFFCFFFFu) | 0x20000u;
        B.x440 = (B.x440 & 0xFFFCFFFFu) | 0x20000u;
      }
    }
  }
}
}  // namespace

void AIAwareEnd(float dt) {
  near_pass();
  if (const LevelWorld* w = CurrentWorld(); w && (w->flags & 0x20u)) crowd_3d(dt);
  else crowd_2d(dt);
  AIAntinodePass(AISys(), g_crowd);
  aware_pass(dt);
}

bool AISenses(const Creature& c, const Creature& o) { return has(g_near.near[c.index], &o); }

// 801D63A4: the categories' character flag masks (names 801D63C4: Jedi, JediBaddie, Blaster, ZipUp, HighJump,
// Teleport, Astromech, Protocol).
const std::uint32_t kCategoryMask[8] = {0x8, 0xC, 0x80, 0x1000080, 0x200000, 0x400000, 0x40, 0x20};
const char* const kCategoryName[8] = {"Jedi", "JediBaddie", "Blaster", "ZipUp", "HighJump", "Teleport", "Astromech", "Protocol"};

bool CreatureCategory(const Creature& c, int i) {  // 800CC284
  if (!c.chr || i < 0 || 8 <= i) return false;
  const std::uint32_t m = kCategoryMask[i];
  const std::uint32_t u = c.chr->flags() & m;  // (character entry +4)
  if (u != m) return false;
  // Type 0x4A is no Jedi / JediBaddie (the masks of 801D63A8 / 801D63A4).
  return !((u == kCategoryMask[1] || u == kCategoryMask[0]) && c.type == 0x4A);
}

const char* CategoryName(int i) { return 0 <= i && i < 8 ? kCategoryName[i] : nullptr; }

bool CreatureFlag8(const Creature& c) { return CreatureCategory(c, 0); }  // 800CC284(c, 0)

void AIPrepare(Creature& c) {
  if (GamePad* p = c.ai.pad; p && !p->pad) {
    p->dirs = p->dirs_new = p->dirs_prev = p->cdirs = p->cdirs_new = p->cdirs_prev = 0;
    p->held = 0;
    p->pressed = 0;
  }
  c.xef0 = nullptr;
  const std::uint32_t f = c.f24;
  // (With 0x2000 also cleared, +0x684..+0x68C copied to +0x690..: not kept.)
  c.f24 = (((f >> 23) & 1u) << 22) | (f & ((f & 0x2000u) ? 0xF7BFDFFFu : 0xF7BFFFFFu));
  c.f24 &= 0xFFFFE7FFu;
}

void AIButtons(Creature& c, float dt) {
  CreatureAI& ai = c.ai;
  GamePad* pad = ai.pad;
  if (!pad) return;
  bool engaged = false;
  if ((c.f20c & 0x1800000u) == 0x1000000u) {  // a pad's creature: +0x400000 = the character's flag 0x80
    if (c.chr && (c.chr->flags() & 0x80u)) c.f20c |= 0x400000u;
    else c.f20c &= ~0x400000u;
    c.f28 &= ~0x4000000u;
  } else {
    c.f20c &= ~0x400000u;
    if (c.f24 & 0x4000000u) {  // attack at once
      c.f24 |= 0x400000u;
      engaged = true;
      pad->pressed |= 0x40u;
    } else if ((c.f24 & 0x1000000u) && c.x304) {
      // Attack when close (+0x68 < 4 x 2: DAT_80409194 x DAT_80409198) and facing the opponent: within 15 degrees
      // (0xAAA), 45 under 1 away (0x2000), 75 under 0.5 (0x3555), by the wanted yaw (+0x1068).
      engaged = true;
      if (c.x308 < 4.0f * 2.0f) {
        float v[3];
        for (int k = 0; k < 3; ++k) v[k] = (c.x304->mid[k] - c.mid[k]) * (1.0f / c.x308);  // 8000ED58, 8000CA1C
        const float dot = v[0] * NuSin(c.yaw_want) + v[2] * NuCos(c.yaw_want);  // 8000C8BC((0, 0, 1)), 8000CA78
        std::uint32_t a = 0x3555;
        if (0.5f <= c.x308) a = c.x308 < 1.0f ? 0x2000 : 0xAAA;  // DAT_801ACEA8, DAT_801ACEA4
        if (NuCos(a) < dot) {
          pad->pressed |= 0x40u;
          c.xef0 = c.x304;
        }
      }
    }
    if (c.f24 & 0x20000000u) {  // SetDefensive: block for 4 s (DAT_804099A4) after a hit or with an opponent
      if (CreatureFlag8(c) || c.type == 0x4A || c.type == 0x71) {
        bool set;
        if (CurrentLevelId() == 0x7B) set = (c.f24 & 0x80000000u) || ai.x7c2;
        else set = (c.f24 & 0x80000000u) || c.x304 || ai.x7c2;
        if (set) c.xf08 = 4.0f;
        if (0.0f < c.xf08) {
          engaged = true;
          if (ai.saber && ai.x7c2) pad->pressed |= 0x40u;
        }
      }
    }
    if (c.f28 & 0x80000000u) {
      engaged = true;
      if (ai.saber) {
        pad->pressed |= 0x40u;
        c.f28 &= 0x7FFFFFFFu;
      }
    }
    // The weapon: drawn (0x40) while engaged or +0xF24 0x18000000 (EngageOpponent), else put away (0x80).
    if (engaged || (c.f24 & 0x18000000u)) {
      if (!ai.saber && ai.state != 8 && ai.x7cc == 0) pad->pressed |= 0x40u;
    } else if (!(pad->pressed & 0x40u) && ai.saber && ai.state != 7 && ai.x7cc == 0) {
      pad->pressed |= 0x80u;
    }
    if (c.type == 1) {  // +0xB0 = 1 (walk) once it has attacked an opponent
      if (!c.x304) {
        c.f28 &= ~0x4000000u;
      } else {
        if (pad->pressed & 0x40u) c.f28 |= 0x4000000u;
        if (c.f28 & 0x4000000u) c.x350 = 1;
      }
    }
  }
  if (c.type == 0xF && !(c.f20c & 0x1000000u)) {
    // Its 0x20 toggle: wanted unless on level 0x51, engaged, armed or drawing (states 7 / 8, +0x7CC).
    const bool want = !(CurrentLevelId() == 0x51 || engaged || ai.saber || ai.state == 8 || ai.state == 7 ||
                        ai.x7cc != 0);
    if (ai.state == 0x17 || ai.x7cb == 1) {
      if (!want) pad->pressed |= 0x20u;
    } else if (ai.x7cb != 3 && want) {
      pad->pressed |= 0x20u;
    }
  } else if (c.type == 0x43 && !(c.f20c & 0x1000000u)) {
    // 0x20 after the stick has been under 0.5 for 0.1 s (+0x7CB 1) or over it for 1 s (DAT_801ACEAC / A4).
    float lim = -1.0f;
    if (ai.x7cb == 1) {
      if (pad->speed <= 0.5f) lim = 0.1f;
    } else if (0.5f < pad->speed) {
      lim = 1.0f;
    }
    if (lim < 0.0f) {
      ai.x704 = 0.0f;
    } else {
      ai.x704 += dt;
      if (lim < ai.x704) {
        pad->pressed |= 0x20u;
        ai.x704 = 0.0f;
      }
    }
  }
  // 80103680(1, 0, 0, c, ...) (DAT_801ACEA4 / 801ACE90): the opponent's centre (+0x90) with priority 1, then
  // the Force record being used (AI +0x620) while it has flag 0x1000, its +0x78 with priority 2.
  if (c.x304) CreatureLookAt(c, c.x304->mid, c.x304->mid, 1.0f, 0.0f, 0.0f, 1);
  const std::vector<ForceObj>& objs = ForceObjects();
  if (0 <= ai.force_target && ai.force_target < int(objs.size()) &&
      (objs[std::size_t(ai.force_target)].flags & 0x1000u)) {
    const ForceObj& r = objs[std::size_t(ai.force_target)];
    CreatureLookAt(c, r.cur, r.cur, 1.0f, 0.0f, 0.0f, 2);
  }
}

void AIPlayerAttacked(Creature& a) {  // 8012CD28(a, a + 0x90)
  g_attacker = &a;
  for (int k = 0; k < 3; ++k) g_attacker_at[k] = a.mid[k];
}

void AIPlayerAttackedAt(Creature& a, const float pos[3]) {  // 8012CD28
  g_attacker = &a;
  for (int k = 0; k < 3; ++k) g_attacker_at[k] = pos[k];
}

void AIDontRaycastLOS(bool on) {  // 8013C030
  g_near.x210 = on ? (g_near.x210 | 0x80000000u) : (g_near.x210 & 0x7FFFFFFFu);
}

void AIAwareForget(const Creature& c) {  // 800D05E0's part: every creature's bits of it cleared
  for (int i = 0; i < CreatureCount(); ++i) {
    Creature* o = CreatureAt(i);
    if (!o) continue;
    o->x318 &= ~bit(&c);
    o->x658 &= ~bit(&c);
  }
}

int AIBaddieCount() { return int(g_baddies.size()); }  // DAT_80408D04

}  // namespace lsw
