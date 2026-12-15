// The levels' own callbacks: Dooku_C, Dexter's Diner (Map_E).
#include "game/frame_end.hpp"
#include "game/level_cbs.hpp"
#include "game/effects.hpp"
#include "game/sfx.hpp"
#include "game/hub_doors.hpp"
#include "game/hub_kits.hpp"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "game/aimove.hpp"
#include "game/aiscript.hpp"
#include "game/aisys.hpp"
#include "game/level_doors.hpp"
#include "game/apisave.hpp"
#include "game/hints.hpp"
#include "game/gametext.hpp"
#include "game/character.hpp"
#include "game/creature.hpp"
#include "nu2/gcutscn.hpp"
#include "game/pickups.hpp"
#include "game/debris.hpp"
#include "game/emitters.hpp"
#include "game/gamemenu.hpp"
#include "game/force.hpp"
#include "game/hud.hpp"
#include "game/shop.hpp"
#include "game/level.hpp"
#include "game/fade_specials.hpp"
#include "game/level_sounds.hpp"
#include "game/minicut.hpp"
#include "game/gcmem.hpp"
#include "game/gc_lib.hpp"
#include "game/blasts.hpp"
#include "game/obstacles.hpp"
#include "game/parts.hpp"
#include "game/terrain.hpp"
#include "game/turrets.hpp"
#include "game/aiaware.hpp"
#include "game/camera.hpp"
#include "game/pathcnx.hpp"
#include "game/socksys.hpp"
#include "nu2/nugscn.hpp"
#include "game/main.hpp"
#include "lsw/port.hpp"
#include "nu2/nugscn.hpp"
#include "nu2/numath.hpp"
#include "nu2/nuspecial.hpp"
#include "nu2/nudlist.hpp"
#include "nu2/nufile.hpp"

namespace lsw {

int CurrentLevelId();  // main.cpp: DAT_804093AC

namespace {

int g_phase = 0;

// DAT_8040B060[8]: the level end states (0 waiting, 1 counting DAT_8040B0C8, 2 done), cleared by 800CB8F0.
std::uint8_t g_end[8] = {};
float g_end_time = 0.0f;  // DAT_8040B0C8

// 802E0B88 (0x14 bytes, cleared by 800CE1EC): +0 DookuFight's value, +4 ShowHearts' value, +8 the dooku_force special.
struct DookuRec {
  float* fight = nullptr;
  float* hearts = nullptr;
  NuSpecial force;
};
DookuRec g_dooku;

// 800D515C(type, 1, 1) with the level end's test: a boss (+0xF24 bit 2) that is dead (+0x28F) or out of hit points
// (+0x1085 == 0).
const Creature* boss_down(int type) {
  const Creature* c = CreatureFindType(type, 1, true);
  // Test hook (not in the original): LSW_BOSS_DOWN=<frames> takes the boss as down that many level updates on.
  static const int down_at = [] { const char* v = std::getenv("LSW_BOSS_DOWN"); return v ? std::atoi(v) : -1; }();
  static int calls = 0;
  if (c && (c->f24 & 2u) && 0 <= down_at && down_at <= ++calls) return c;
  if (!c || !(c->f24 & 2u) || (!c->dead && c->x1085 != 0)) return nullptr;
  return c;
}

// The level end's last step (800BB3FC / 800C4614): DAT_80408F2C = 1 (the frame's end, 8009E8B4: not ported), the next
// level; with a load under way (DAT_8040AF64 != -1: never here) DAT_8040AF94 = 1.
void level_done(int next) {
  GameSetNextLevel(next);  // DAT_804093B0
  if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] level end: next level 0x%X\n", next);
}

// 800BB20C(delay, e, first, n): free play's level end (Factory_G, Kashyyyk_D, 800C4C4C, 800C6094). End state e
// (DAT_8040B060 + e) 0: when the n force records (803EAEC4 + first) are all done / released (+0x20 & 0x101), each
// is completed (801268CC); with delay <= 0 (DAT_801A1AB8) state 2 at once, else state 1. In state 1 the shared
// timer (DAT_8040B0C8) runs to the delay, then state 2. At state 2 the level ends: DAT_80408F2C = 1, the next
// level = the area's status level (world +0x1AC: its first level with 801D68E4 flag 0x4000), else 0x7B; in the
// attract demo 0x7E (800CC450's rule); DAT_8040AF94 = 1 with a load under way (never here).
void level_end_free(float delay, int e, const int* recs, int n) {
  bool done = false;
  if (g_end[e] == 0) {
    bool all = true;
    for (int i = 0; i < n; ++i) {
      const int r = recs[i];
      if (r < 0 || std::size_t(r) >= ForceObjects().size() || !(ForceObjects()[std::size_t(r)].flags & 0x101)) {
        all = false;
        break;
      }
    }
    if (all) {
      for (int i = 0; i < n; ++i) ForceComplete(recs[i]);
      if (delay <= 0.0f) g_end[e] = 2, done = true;
      else g_end[e] = 1;
      if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] free play: records done (end %d)\n", e);
    }
  } else if (g_end[e] == 1) {
    g_end_time += g_frame_dt;
    if (delay <= g_end_time) g_end[e] = 2, done = true;
  }
  if (done)
    if (const LevelWorld* w = CurrentWorld()) level_done(LevelAreaExitLevel(*w));
}

// 80103F84(special): the Force push-back's bubble. Hidden with no source; else shown, at the source's (+0x1AC,
// +0x220 + 0.005 (DAT_8040904C), +0x1B4), scaled by the radius (8000DC80 then 8000E1BC on the instance's matrix).
void force_bubble(NuSpecial* sp) {
  if (!sp || !NuSpecialExists(sp)) return;
  float r = 0.0f;
  const Creature* src = CreatureForceBackSource(&r);
  if (!src) {
    NuSpecialSetVisible(*sp, 0);  // 80013200(sp, 0)
    return;
  }
  NuSpecialSetVisible(*sp, 1);
  float m[4][4] = {};
  m[0][0] = m[1][1] = m[2][2] = m[3][3] = 1.0f;  // 8000DC80: identity with the translation
  m[3][0] = src->foot[0];
  m[3][1] = src->floor + 0.005f;
  m[3][2] = src->foot[2];
  for (int i = 0; i < 3; ++i)
    for (int k = 0; k < 4; ++k) m[i][k] *= r;  // 8000E1BC(m, (r, r, r)): rows 0..2
  NuSpecialSetMatrix(*sp, m);
}

// 800CE1EC (Dooku_C +0x1C, the mode start): the record cleared, DookuFight = 0 (8008FA0C), ShowHearts found / made
// (8008FA44), the special "dooku_force" in the level scene (world +0x1C0).
void dooku_mode() {
  g_dooku = DookuRec{};
  g_dooku.fight = AIMessageValue("DookuFight");
  if (g_dooku.fight) *g_dooku.fight = 0.0f;  // DAT_801A4EE8
  g_dooku.hearts = AIMessageValue("ShowHearts");
  if (const LevelWorld* w = CurrentWorld())
    NuSpecialFind(w->scene.get(), &g_dooku.force, "dooku_force", 1);  // 80012D00(.., 1)
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Dooku_C mode start: dooku_force %s\n", g_dooku.force.inst ? "found" : "none");
}

// 800C4614 (Dooku_C +0x20, every frame): in free play (DAT_804091F8: not ported, 0) 800BB3FC(0, 0xE, 0); else when
// Dooku (type 0xE) is down, after DAT_801A2AFC (0) seconds, the level ends to 0x52 (Dooku_Outro). Then the bubble.
void dooku_update() {
  const float delay = 0.0f;  // DAT_801A2AFC
  bool done = false;
  if (LevelCallbacksTrace()) {  // (the boss's hit points / dead byte when they change: a trace, not in the original)
    static int last = -1000;
    if (const Creature* c = CreatureFindType(0xE, 1, true)) {
      const int now = c->x1085 * 16 + c->dead;
      if (now != last)
        std::fprintf(stderr, "[level cb] Dooku: hit points %d, dead %d, boss %d\n", c->x1085, c->dead, int(c->f24 & 2u));
      last = now;
    }
  }
  if (g_end[0] == 0) {
    if (boss_down(0xE)) {
      if (delay <= 0.0f) {  // (fVar2 <= DAT_801A2AFC: always)
        g_end[0] = 2;
        done = true;
      } else {
        g_end[0] = 1;
      }
    }
  } else if (g_end[0] == 1) {
    g_end_time += 0.0f;  // (+ DAT_80408E9C; unreachable with a 0 delay)
    if (delay <= g_end_time) g_end[0] = 2, done = true;
  }
  if (done) level_done(0x52);
  force_bubble(&g_dooku.force);  // 80103F84(&DAT_802E0B90)
}

// 800CE280 (Dooku_C +0x2C): Dooku's icon and hearts (800D95B8) while ShowHearts is 1.
void dooku_2d() {
  if (g_phase != 0) return;  // (specials: the port's phase 0)
  const Creature* c = CreatureFindType(0xE, 1, true);
  if (!c || !g_dooku.hearts || *g_dooku.hearts != 1.0f) return;  // DAT_801A4EEC
  if (const LevelWorld* w = CurrentWorld()) HudBossDraw(*w, *c);
}

// 803EACC4[0x60]: whether each minicut has played in this area (cleared at an area change, 800C9238; counted by
// 8011E308).
bool minicut_played(int cut) { return MinicutPlayed(cut); }

// 8011E9C4(cut): a minicut asked for (DAT_80409940 = cut when cut < 0x60 and world +0x5EC[cut] != -1).
void minicut_start(int cut, const char* what) {
  if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] minicut 0x%X (%s)\n", cut, what);
  MinicutRequest(cut);
}

// Grievous_A (General Grievous). 803EAD24 (the shared level special slot), DAT_80409348 (the boss), DAT_80409344
// (ShowHearts).
NuSpecial g_rocks;
const Creature* g_grievous = nullptr;  // DAT_80409348
float* g_grievous_hearts = nullptr;    // DAT_80409344

// 800CE834 (Grievous_A +0x18, the level start): the special "rocks_02" (80012D00(world +0x1C0, .., 1)) hidden
// (80013200(.., 0)) in free play (DAT_804091F8) or once minicuts 0x4B and 0x4C have played
// (DAT_803EAD0F / 10).
void grievous_start() {
  g_rocks = NuSpecial{};
  if (const LevelWorld* w = CurrentWorld()) NuSpecialFind(w->scene.get(), &g_rocks, "rocks_02", 1);
  const bool kFreePlay = GameFreePlay();  // DAT_804091F8
  if (NuSpecialExists(&g_rocks) && (kFreePlay || (minicut_played(0x4B) && minicut_played(0x4C))))
    NuSpecialSetVisible(g_rocks, 0);
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Grievous_A start: rocks_02 %s\n", g_rocks.inst ? "found" : "none");
}

// 800CE8C0 (+0x1C, the mode start): no boss yet, ShowHearts found / made (8008FA44(DAT_80408F58, .., 0)).
void grievous_mode() {
  g_grievous = nullptr;
  g_grievous_hearts = AIMessageValue("ShowHearts");
}

// 800C4EA0 (+0x20, every frame): the boss (type 0x4A, 800D515C(0x4A, 1, 1)) kept once found. In free play (not
// ported) 800BB3FC(0, 0x4A, 0). Else when Grievous is down, after DAT_801A2BA4 (0) seconds (the level end state
// DAT_8040B060), minicut 0x4D starts (8011E9C4).
void grievous_update() {
  if (!g_grievous) g_grievous = CreatureFindType(0x4A, 1, true);
  const float delay = 0.0f;  // DAT_801A2BA4
  bool done = false;
  if (g_end[0] == 0) {
    if (boss_down(0x4A)) {
      if (delay <= 0.0f) {  // (fVar2 <= DAT_801A2BA4: always)
        g_end[0] = 2;
        done = true;
      } else {
        g_end[0] = 1;
      }
    }
  } else if (g_end[0] == 1) {
    g_end_time += g_frame_dt;  // DAT_80408E9C (unreachable with a 0 delay)
    if (delay <= g_end_time) g_end[0] = 2, done = true;
  }
  if (done) minicut_start(0x4D, "Grievous_A: Grievous beaten, minicut 0x4D");
}

// 800CE8FC (+0x2C): the boss's icon and hearts (800D95B8(DAT_80409348)) while ShowHearts is 1 (DAT_801A4F00).
void grievous_2d() {
  if (g_phase != 0 || !g_grievous || !g_grievous_hearts || *g_grievous_hearts != 1.0f) return;
  if (const LevelWorld* w = CurrentWorld()) HudBossDraw(*w, *g_grievous);
}

// Maul_F (Darth Maul). DAT_80409240 / 44 (Stage / ShowHearts), 803EAD24 / 30 / 3C (throw_object1..3),
// DAT_803EAEC4..CC (the force records form_pipe_<i>_c_1), 803EAD48 / 54 / 60 (form_pipe_<i>_b_1), DAT_8040B154 (the
// sounds played, bits 0-5).
struct MaulRec {
  float* stage = nullptr;
  float* hearts = nullptr;
  NuSpecial thrown[3];
  int pipe_c[3] = {-1, -1, -1};
  NuSpecial pipe_b[3];
  std::uint32_t played = 0;
};
MaulRec g_maul;

// 8006DCD4: a sound by name at a point.
void sound_at(const char* name, const float* at) { SfxPlayName(name, at); }

// 800BE118 (Maul_F +0x18, the level start): the messages Stage / ShowHearts (8008FA44), the specials and the force
// records by name (80012D00 / 8012724C), the sound bits cleared.
void maul_start() {
  g_maul = MaulRec{};
  g_maul.stage = AIMessageValue("Stage");
  g_maul.hearts = AIMessageValue("ShowHearts");
  const LevelWorld* w = CurrentWorld();
  NuGScn* scn = w ? w->scene.get() : nullptr;
  char name[32];
  for (int i = 0; i < 3; ++i) {
    std::snprintf(name, sizeof name, "throw_object%d", i + 1);
    if (scn) NuSpecialFind(scn, &g_maul.thrown[i], name, 1);
    std::snprintf(name, sizeof name, "form_pipe_%d_c_1", i + 1);
    g_maul.pipe_c[i] = ForceFind(name);
    std::snprintf(name, sizeof name, "form_pipe_%d_b_1", i + 1);
    if (scn) NuSpecialFind(scn, &g_maul.pipe_b[i], name, 1);
  }
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Maul_F start: pipes c %d %d %d\n", g_maul.pipe_c[0], g_maul.pipe_c[1], g_maul.pipe_c[2]);
}

// 800BE284 (+0x20, every frame).
void maul_update() {
  // Stage 3 (DAT_801A217C) and Maul (type 8) down, once (DAT_8040B060 = 1): minicut 0x25. (In free play, not ported:
  // DAT_80408F2C = 1 and the next level 0x7B, or the first character of world +0x1AC with 801D68E4 flag 0x4000 /
  // 0x7E.)
  if (g_maul.stage && *g_maul.stage == 3.0f && g_end[0] == 0 && boss_down(8)) {
    g_end[0] = 1;
    minicut_start(0x25, "Maul_F: Maul beaten, minicut 0x25");
  }
  // The bent pipes (force records, their special +4): "Ep1_7_SteamPipeBend" once while animating (+0x50 bit 31),
  // re-armed when at rest at or before frame 1 (DAT_801A2180).
  const std::vector<ForceObj>& objs = ForceObjects();
  for (int i = 0; i < 3; ++i) {
    const int r = g_maul.pipe_c[i];
    if (r < 0 || std::size_t(r) >= objs.size()) continue;
    NuInstAnim* a = NuSpecialAnim(objs[std::size_t(r)].sp);
    if (!a) continue;
    const std::uint32_t bit = 1u << i;
    if (a->flags & 0x80000000u) {
      if (!(g_maul.played & bit)) g_maul.played |= bit, sound_at("Ep1_7_SteamPipeBend", a->mtx[3]);  // (+0x30)
    } else if (a->time <= 1.0f) {
      g_maul.played &= ~bit;
    }
  }
  // The pipes being built: "LegoForm" every frame while animating; past frame 1 at rest, "LegoClicks" once.
  for (int i = 0; i < 3; ++i) {
    if (!NuSpecialExists(&g_maul.pipe_b[i])) continue;
    NuInstAnim* a = NuSpecialAnim(g_maul.pipe_b[i]);
    if (!a) continue;
    const std::uint32_t bit = 8u << i;
    if (a->flags & 0x80000000u) sound_at("LegoForm", a->mtx[3]);
    else if (1.0f < a->time && !(g_maul.played & bit)) g_maul.played |= bit, sound_at("LegoClicks", a->mtx[3]);
  }
}

// ---- Part 119: the level callbacks' own sounds ----

// 800133FC's +0x30: the special's position (its animation record's matrix, else the instance's).
bool special_pos(const NuSpecial& sp, float at[3]) {
  if (!NuSpecialExists(&sp)) return false;
  float m[4][4];
  NuSpecialMatrix(sp, m);
  at[0] = m[3][0], at[1] = m[3][1], at[2] = m[3][2];
  return true;
}

// The instance animation's own length (scene +0x50[record +0x5C]: the format-2 animation's first float).
float special_anim_end(const NuSpecial& sp, const NuInstAnim& a) {
  const NuGScn* s = sp.scene;
  if (!s || std::size_t(a.anim) >= s->anims.size() || !s->anims[std::size_t(a.anim)]) return 0.0f;
  const std::uint8_t* p = s->anims[std::size_t(a.anim)];
  const std::uint32_t u = std::uint32_t(p[0]) << 24 | std::uint32_t(p[1]) << 16 | std::uint32_t(p[2]) << 8 | p[3];
  float f;
  std::memcpy(&f, &u, 4);
  return f;
}

// Maul_E. DAT_803EAEC4..E0: four pairs of force records (pot_shot / pot_shot8, pot_shot1 / pot_shot9, pot_shot2 /
// pot_shot10, pot_shot3 / pot_shot11); DAT_8040A680..83: each pair's laser gate still on.
struct MaulERec {
  int rec[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
  bool on[4] = {};
};
MaulERec g_maul_e;

// 800BE7E0 (+0x18): the gates on, the records by name (8012724C).
void maul_e_start() {
  g_maul_e = MaulERec{};
  for (bool& b : g_maul_e.on) b = true;
  static const char* const kNames[8] = {"pot_shot", "pot_shot8", "pot_shot1", "pot_shot9",
                                        "pot_shot2", "pot_shot10", "pot_shot3", "pot_shot11"};
  for (int i = 0; i < 8; ++i) g_maul_e.rec[i] = ForceFind(kNames[i]);
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Maul_E start: pots %d %d %d %d %d %d %d %d\n", g_maul_e.rec[0], g_maul_e.rec[1],
                 g_maul_e.rec[2], g_maul_e.rec[3], g_maul_e.rec[4], g_maul_e.rec[5], g_maul_e.rec[6], g_maul_e.rec[7]);
}

// 800BE8E8 (+0x20): a gate goes off when both its pots are done (+0x20 bit 1); a gate still on plays
// "Ep1_7_RedLaserGateLp" at its first pot's special (800133FC +0x30) every frame.
void maul_e_update() {
  const std::vector<ForceObj>& objs = ForceObjects();
  auto obj = [&](int r) -> const ForceObj* {
    return r >= 0 && std::size_t(r) < objs.size() ? &objs[std::size_t(r)] : nullptr;  // (the original: no test)
  };
  for (int i = 0; i < 4; ++i) {
    const ForceObj* a = obj(g_maul_e.rec[2 * i]);
    const ForceObj* b = obj(g_maul_e.rec[2 * i + 1]);
    if (a && b && (a->flags & 1) && (b->flags & 1) && g_maul_e.on[i]) {
      g_maul_e.on[i] = false;
      if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Maul_E: gate %d off\n", i);
    }
  }
  for (int i = 0; i < 4; ++i) {
    const ForceObj* a = obj(g_maul_e.rec[2 * i]);
    float at[3];
    if (g_maul_e.on[i] && a && special_pos(a->sp, at)) sound_at("Ep1_7_RedLaserGateLp", at);
  }
}

// Cruiser_G. DAT_803EAEC4: the force record "coin_door"; DAT_8040B154 bit 0: its sound played; DAT_80409340 / 41: the
// door's frame entered [35, 36) this frame / since it was last below 35 (both never reset by the level).
struct CruiserGRec {
  int door = -1;
  std::uint32_t bits = 0;
};
CruiserGRec g_cruiser_g;
bool g_coin_now = false, g_coin_in = false;  // DAT_80409340 / 80409341

// 800CE7F4 (+0x18).
void cruiser_g_start() {
  g_cruiser_g.door = ForceFind("coin_door");
  g_cruiser_g.bits = 1;
  if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Cruiser_G start: coin_door %d\n", g_cruiser_g.door);
}

// 800C4DAC (+0x20): while the coin door's special animates, "NegA_CoinMDoorUp" once each time its frame enters
// [35, 36) (DAT_8040933C, DAT_801A2B94).
void cruiser_g_update() {
  const std::vector<ForceObj>& objs = ForceObjects();
  const int r = g_cruiser_g.door;
  if (r < 0 || std::size_t(r) >= objs.size()) return;
  const ForceObj& o = objs[std::size_t(r)];
  const NuInstAnim* a = NuSpecialAnim(o.sp);
  if (!a || !(a->flags & 0x80000000u)) return;  // (the original reads a null record's +0x50)
  const float t = a->time;
  constexpr float kAt = 35.0f, kLen = 1.0f;
  if (kAt <= t && t < kAt + kLen && !g_coin_in) {
    g_coin_now = g_coin_in = true;
  } else {
    if (t < kAt) g_coin_in = false;
    g_coin_now = false;
  }
  if (g_coin_now) g_cruiser_g.bits &= ~1u;
  if (!(g_cruiser_g.bits & 1u)) {
    g_cruiser_g.bits |= 1u;
    float at[3];
    if (special_pos(o.sp, at)) sound_at("NegA_CoinMDoorUp", at);
  }
}

// Jedi_B (record 801D98C8; +0x24 800CE064 = a split preload). The arena: battle droids from 0x100 spawn records on a
// jittered grid, phases of named droids, rescues at pillars, then the boss. Its state, 802DA798 .. 802E0B88 (0x63F0
// bytes, all cleared by the start):
// - 802DA798: the spawn records (0x60 each, count DAT_802E0A98 <= 0x100): +0x00 the point, +0x0C the angle, +0x10
//   the character type (-1 not chosen), +0x14 the creature, +0x18 the linked record (a cluster's centre and its
//   members point at each other), +0x1C a locator (0x3C bytes: +0x2C its point, +0x38 its angle, +0x3C its path
//   ref, +0x48 its flags), +0x58 the saved draw layers (type 0x75), +0x5C flags (bit 31 died, 30 a cluster member,
//   29 the saved +0xF28 0x40000, 28 picked for this phase, 27 attacking).
// - 802E0798 (+0x6000): the phase droids (count DAT_802E0A9A <= 8): +0x10 type, +0x14 creature, +0x1C a copy of
//   the "phase%d_%d" locator.
// - DAT_802E0A9C the phase, DAT_802E0A9E the state (0 next phase, 1 running, 2 ending), DAT_802E0AA0 its timer,
//   DAT_802E0AA4 the grid's random seed, 802E0AA8 the pillars' specials (3 x 4), 802E0B38 the rescuees, 802E0B44..58
//   the script messages, 802E0B5C the six picked types, 802E0B68 their done bytes, 802E0B70 the boss, DAT_802E0B74
//   the attack timer, 802E0B78 / 7C the players' mask, DAT_802E0B80 bits 31 / 30 the two named droids (0x6D, 0x6E)
//   made.
// Port: a record's locator is an entry appended to the AI system's locators (unnamed), since the port's creature
// +0x39C is a locator index; the original points +0x39C at the record's own copy.
bool CaseEq(const char* a, const char* b) {  // (8008F720's case-insensitive compare)
  for (; *a && *b; ++a, ++b)
    if (std::tolower(static_cast<unsigned char>(*a)) != std::tolower(static_cast<unsigned char>(*b))) return false;
  return *a == *b;
}

struct JediBRec {
  float pos[3] = {};
  std::int32_t angle = 0;
  int type = 0;
  Creature* c = nullptr;
  int link = -1;
  int loc = -1;  // (+0x1C: the AI locator, by index)
  std::uint32_t loc_flags = 0;  // (+0x48)
  std::uint32_t layers = 0;  // +0x58
  std::uint32_t flags = 0;   // +0x5C
};
struct JediBPhase {
  int type = 0;
  Creature* c = nullptr;
  int loc = -1;  // (+0x1C: the "phase%d_%d" locator; the original's copy)
};
struct JediB {
  JediBRec rec[0x100];
  JediBPhase ph[8];
  int count = 0, count2 = 0;  // DAT_802E0A98 / 9A
  int phase = 0, state = 0;   // DAT_802E0A9C / 9E
  float timer = 0.0f;         // DAT_802E0AA0
  std::uint32_t seed = 0;     // DAT_802E0AA4
  NuSpecial pillar[3][4];     // 802E0AA8
  Creature* rescuee[3] = {};  // 802E0B38
  float* msg_phase = nullptr;     // DAT_802E0B44 "Phase"
  float* msg_complete = nullptr;  // DAT_802E0B48 "PhaseComplete"
  float* msg_left = nullptr;      // DAT_802E0B4C "ObjectivesLeft"
  float* msg_restrain[3] = {};    // DAT_802E0B50..58 "RestrainPadme", "RestrainAnakin", "RestrainObiWan"
  std::int16_t types[6] = {};     // 802E0B5C
  std::uint8_t done[6] = {};      // 802E0B68
  Creature* boss = nullptr;       // DAT_802E0B70
  float attack_timer = 0.0f;      // DAT_802E0B74
  std::uint64_t mask = 0;         // 802E0B78 / 7C
  std::uint32_t named = 0;        // DAT_802E0B80
  int column[4] = {-1, -1, -1, -1};  // 803EAEC4..D0
  int count_live = 0;             // DAT_80409310
};
JediB g_jedi_b;

// The three rescuees' types (801D6634), their offsets from a pillar (801D6604, 0.1 / -0.1) and angles (801D662A).
constexpr int kJediBRescuee[3] = {0x16, 0xD, 5};
constexpr float kJediBOffset[3][3] = {{0.1f, -0.1f, -0.1f}, {-0.1f, -0.1f, -0.1f}, {-0.1f, -0.1f, 0.1f}};
constexpr std::uint16_t kJediBAngle[3] = {0x6000, 0xA000, 0xE000};
// The phase lists (801D6544 / 84 / C4, via 801A2834..3C): {type, "phase_droids"} until -1.
constexpr int kJediBList[3][7] = {{1, 1, 0x40, 0x40, 0x40, 0x40, 0x40},
                                  {1, 1, 0x3E, 0x3E, 0x3E, 0x3E, 0x3E},
                                  {0x3E, 0x3E, 1, 1, 1, 1, 1}};

// 8000C0E4(&DAT_802E0AA4) / 8000C07C: the grid's own generator.
std::uint32_t jedi_b_step() { return g_jedi_b.seed = g_jedi_b.seed * 0x19660Du + 0x3C6EF35Fu; }
float jedi_b_rand01() {
  const std::uint32_t bits = (jedi_b_step() & 0x7FFFFFu) | 0x3F800000u;
  float f;
  std::memcpy(&f, &bits, 4);
  return f - 1.0f;
}
// 8000C8BC(out, in, angle): x' = x cos + z sin, z' = z cos - x sin.
void jedi_b_rot(float out[3], const float in[3], std::uint32_t a) {
  const float s = NuSin(a & 0xFFFF), c = NuCos(a & 0xFFFF);
  const float x = in[0] * c + in[2] * s, z = in[2] * c - in[0] * s;
  out[0] = x, out[1] = in[1], out[2] = z;
}
// 800D01C4(r, p, plane): true when p + r x normal is still outside the view's side plane (1 / 2).
bool jedi_b_out(const float p[3], int plane, float r) {
  const float* pl = CameraViewPlane(plane);
  const float q[3] = {p[0] + pl[3] * r, p[1] + pl[4] * r, p[2] + pl[5] * r};
  return !(0.0f < (q[2] - pl[2]) * pl[5] + (q[0] - pl[0]) * pl[3] + (q[1] - pl[1]) * pl[4]);
}
bool jedi_b_out_of_view(const float p[3], float r) { return jedi_b_out(p, 1, r) || jedi_b_out(p, 2, r); }

// 800C1DA8(radius, p, angle, locator): p pushed out of the first AI circle (aisys +0x1370 records, 0x4C: x, z, radius
// +0xC; radius 0 skipped) it is inside of (to radius + 1, DAT_801A2738), the locator cleared; inside the arena
// (x^2 + z^2 < radius^2): p on the floor (8005A470(0, 5, p, 0), 2e6 none keeps y), the locator's ref tracked on the
// current path (8008B4D8); on a link (+0x2C 0x8000) the locator's point = p, angle = the angle: 1. The port appends
// the locator to the AI system's (unnamed).
bool jedi_b_place(float radius, float p[3], std::int32_t angle, int& loc) {
  loc = -1;
  AiSys* s = AISys();
  if (s) {
    for (const AiRec4C& r : s->recs) {
      if (r.f[3] == 0.0f) continue;  // DAT_801A2734
      const float rr = r.f[3] + 1.0f;
      const float dz = p[2] - r.f[2], dx = p[0] - r.f[0];
      if (dx * dx + dz * dz < rr * rr) {
        const float k = rr / std::sqrt(dx * dx + dz * dz);  // NuFSqrt
        p[0] = dx * k + r.f[0];
        p[2] = dz * k + r.f[2];
        break;
      }
    }
  }
  if (!(p[0] * p[0] + p[2] * p[2] < radius * radius)) return false;
  const float y = TerrainFloorArg(p, 0);
  if (y != 2000000.0f) p[1] = y;
  if (!s) return false;
  AiPathRef ref;
  std::uint32_t flags = 0;
  if (!AILocatorTrack(*s, p, ref, flags)) return false;
  AiLocator l;
  std::memcpy(l.pos, p, sizeof l.pos);
  l.angle = angle;
  l.path = ref.path, l.link = ref.link, l.x28 = std::uint8_t(ref.x28), l.x30 = ref.x30, l.x34 = ref.x34;
  loc = int(s->locators.size());
  s->locators.push_back(l);
  return true;
}

void jedi_b_gone(Creature& c);

// 800C1F54 (+0x18): everything cleared, the seed 0x11 (DAT_804092F0). Over x and z from -8 to 8 (DAT_80409300) in
// steps of 2 (DAT_8040931C), each point jittered by +-0.5 (DAT_80409314, 8000C07C), y 0: inside the ring (3 < r < 8,
// DAT_80409308) and on the floor (y kept without one), 800C1DA8 with a random angle (8000C0E4) makes a record (up to
// 0x100; the angle +0xC stays 0), then a cluster around it: an offset (0, 0, 0.5) turned by a random angle, and
// 1 + rand % 2 (DAT_804092F8 / FC) members at a random angle stepping by 0x10000 / n (8000B00C), each at the centre
// + the offset turned by its angle, through 800C1DA8: flag 0x40000000, its angle, linked both ways. Then the Force
// records column_01..04 (803EAEC4..D0).
void jedi_b_start() {
  JediB& j = g_jedi_b;
  j = JediB{};
  j.seed = 0x11;
  const float R = 8.0f;
  for (float x = -R; x <= R; x += 2.0f) {
    for (float z = -R; z <= R; z += 2.0f) {
      float p[3];
      p[1] = 0.0f;
      p[0] = x + (0.5f - float(1.0 * double(jedi_b_rand01())));  // (DAT_80409314 x 2 x r)
      p[2] = z + (0.5f - float(1.0 * double(jedi_b_rand01())));
      const float d2 = p[0] * p[0] + p[2] * p[2];
      if (!(d2 < R * R && 3.0f * 3.0f < d2)) continue;
      const float y = TerrainFloorArg(p, 0);
      if (y != 2000000.0f) p[1] = y;
      int loc;
      if (!jedi_b_place(R, p, std::int32_t(jedi_b_step()), loc) || 0x100 <= j.count) continue;
      const int ci = j.count++;
      JediBRec& cr = j.rec[ci];
      std::memcpy(cr.pos, p, sizeof cr.pos);
      cr.loc = loc;
      cr.flags &= 0xBFFFFFFFu;
      std::uint32_t a = jedi_b_step();
      const std::uint32_t a2 = jedi_b_step();
      float off[3] = {0.0f, 0.0f, 0.5f};  // (DAT_80409318)
      jedi_b_rot(off, off, a2);
      const std::uint32_t u = jedi_b_step();
      const int n = 1 + int(u % std::uint32_t(3 - 1));
      for (int k = 0; k < n; ++k) {
        if (0xFF < j.count) break;
        if (k != 0) a = std::uint32_t(std::int32_t(std::int16_t(std::int32_t(a) + 0x10000 / n)));  // 8000B00C
        jedi_b_rot(p, off, a);
        for (int m = 0; m < 3; ++m) p[m] += cr.pos[m];
        int ml;
        if (!jedi_b_place(R, p, std::int32_t(a), ml)) continue;
        const int mi = j.count++;
        JediBRec& mr = j.rec[mi];
        mr.flags |= 0x40000000u;
        std::memcpy(mr.pos, p, sizeof mr.pos);
        mr.loc = ml;
        mr.angle = std::int32_t(a);
        mr.link = ci;
        cr.link = mi;
      }
    }
  }
  j.column[0] = ForceFind("column_01");
  j.column[1] = ForceFind("column_02");
  j.column[2] = ForceFind("column_03");
  j.column[3] = ForceFind("column_04");
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Jedi_B start (800C1F54): %d spawn records, columns %d %d %d %d\n", j.count,
                 j.column[0], j.column[1], j.column[2], j.column[3]);
}

// 800C239C (+0x1C): the records' types -1 and creatures cleared (+0x5C &= 0x67FFFFFF), the phase droids' too (bit 31
// cleared); 800AB85C (every creature in use made by a script, +0x208 0x400, taken out: 800D05E0); the pillars'
// specials pillar%d_01a / b / c / ba (d = 1..3) with the warning; in story mode each rescuee = the player creature
// (801D5338) of its type; the messages Phase, PhaseComplete, ObjectivesLeft, RestrainPadme / Anakin / ObiWan made
// and set to 0 (8008FA0C); the boss cleared, DAT_802E0B80 &= 0x3FFFFFFF.
void jedi_b_mode() {
  JediB& j = g_jedi_b;
  for (int i = 0; i < j.count; ++i) {
    j.rec[i].c = nullptr;
    j.rec[i].type = -1;
    j.rec[i].flags &= 0x67FFFFFFu;
  }
  for (int i = 0; i < j.count2; ++i) j.ph[i].c = nullptr;  // (+0x605C bit 31: not kept in the port)
  for (int i = 0; i < CreatureCount(); ++i) {  // 800AB85C
    Creature& c = *CreatureAt(i);
    if ((c.f20c & 0x80000000u) && (c.f208 & 0x400u)) CreatureRemove(c);
  }
  if (std::getenv("LSW_JEDI_B_FREEPLAY")) GameSetFreePlay(true);  // (test only: free play's rescuees)
  const LevelWorld* w = CurrentWorld();
  NuGScn* scn = w ? w->scene.get() : nullptr;
  static const char* const kFmt[4] = {"pillar%d_01a", "pillar%d_01b", "pillar%d_01c", "pillar%d_01ba"};
  for (int i = 0; i < 3; ++i) {
    for (int k = 0; k < 4; ++k) {
      char name[36];
      std::snprintf(name, sizeof name, kFmt[k], i + 1);
      NuSpecialFind(scn, &j.pillar[i][k], name, 1);
    }
    j.rescuee[i] = nullptr;
    if (!GameFreePlay())
      for (Creature* c : g_players)
        if (c && c->type == kJediBRescuee[i]) {
          j.rescuee[i] = c;
          break;
        }
  }
  float** msgs[6] = {&j.msg_phase, &j.msg_complete, &j.msg_left, &j.msg_restrain[0], &j.msg_restrain[1],
                     &j.msg_restrain[2]};
  static const char* const kMsg[6] = {"Phase", "PhaseComplete", "ObjectivesLeft", "RestrainPadme", "RestrainAnakin",
                                      "RestrainObiWan"};
  for (int k = 0; k < 6; ++k) {
    *msgs[k] = AIMessageValue(kMsg[k]);
    if (*msgs[k]) **msgs[k] = 0.0f;  // DAT_801A2828
  }
  j.boss = nullptr;
  j.named &= 0x3FFFFFFFu;
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Jedi_B mode (800C239C): rescuees %d %d %d\n", !!j.rescuee[0], !!j.rescuee[1],
                 !!j.rescuee[2]);
}

// A cluster member's type (800C267C / 800C3054): a centre record 0x75; in story mode the named droids first (0x6D,
// then 0x6E, once each by DAT_802E0B80 bits 31 / 30); else 0x41 or 0x43 (8000C038 < 0.5: 0x41). Then +0x58 = 0 and
// +0x5C &= 0xC7FFFFFF.
void jedi_b_pick_type(JediBRec& r) {
  JediB& j = g_jedi_b;
  if (!(r.flags & 0x40000000u)) {
    r.type = 0x75;
  } else if (!GameFreePlay() && !(j.named & 0x80000000u)) {
    r.type = 0x6D;
    j.named |= 0x80000000u;
  } else if (!GameFreePlay() && !(j.named & 0x40000000u)) {
    r.type = 0x6E;
    j.named |= 0x40000000u;
  } else {
    r.type = 0.5f <= ScriptRand01() ? 0x43 : 0x41;  // DAT_801A2830 / 801A28AC
  }
  r.layers = 0;
  r.flags &= 0xC7FFFFFFu;
}

// 800C267C (+0xEF4 of the droids, 800D0964: each frame while dead). A phase droid: its slot cleared; with none left
// the count = 0. A record's: the first picked type equal to its type not yet done marked done (the attack timer 0,
// DAT_801A282C); +0x5C |= 0x80000000 (died), the creature cleared, bits 27 / 28 cleared, a new type picked.
void jedi_b_gone(Creature& c) {
  JediB& j = g_jedi_b;
  for (int i = 0; i < j.count2; ++i) {
    if (j.ph[i].c != &c) continue;
    j.ph[i].c = nullptr;
    int left = 0;
    for (int k = 0; k < j.count2; ++k) left += j.ph[k].c != nullptr;
    if (left == 0) j.count2 = 0;
    if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Jedi_B: phase droid %d down, %d left\n", i, left);
    return;
  }
  for (int i = 0; i < j.count; ++i) {
    JediBRec& r = j.rec[i];
    if (r.c != &c) continue;
    for (int k = 0; k < 6; ++k)
      if (j.types[k] == r.type && !j.done[k]) {
        j.done[k] = 1;
        j.attack_timer = 0.0f;
        break;
      }
    r.flags |= 0x80000000u;
    r.c = nullptr;
    r.flags &= 0xE7FFFFFFu;
    jedi_b_pick_type(r);
    if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Jedi_B: record %d's droid down, next type 0x%X\n", i, r.type);
    return;
  }
}

// 800C28AC (state 0): after the first three phases, 3 s (DAT_801A284C) pass first. The next phase (6 -> 7). Phases
// 1-3: its list's droids at the locators "phase<p>_<n>" (8008F720; n = the count + 1, up to 8), each made by
// 8012C1C8(type, its point, angle, "phase_droids", its ref, 0, no snap) with +0x39C = the locator, +0xF24 |= 0x10,
// +0xEF4 = 800C267C (a missing locator or a failed spawn: the next entry tries the same name). Phases 4 / 5: the done
// bytes cleared, every record's bits 27 / 28 cleared, then six records picked: from rand % count (8000C124) the next
// cluster member not picked and not of the wanted type (phase 4: 0x40 x 6; 5: 0x40 x 3, then 0x3E x 3), its droid
// taken out (800D05E0, bit 31 cleared), the type set, kept in the six, bit 28; the attack timer 0. Then the timer 0,
// Phase = the phase, ObjectivesLeft = the count, PhaseComplete = 0, state 1.
void jedi_b_next_phase() {
  JediB& j = g_jedi_b;
  if (!(j.phase + 1 < 4 || 3.0f <= j.timer)) {
    j.timer += g_frame_dt;
    return;
  }
  if (++j.phase == 6) j.phase = 7;
  if (j.phase < 4) {
    if (0 < j.phase && kJediBList[j.phase - 1][0] != -1 && j.count2 < 8) {
      AiSys* s = AISys();
      for (int e = 0; e < 7 && j.count2 < 8; ++e) {
        char name[36];
        std::snprintf(name, sizeof name, "phase%d_%d", j.phase, j.count2 + 1);
        int li = -1;
        if (s)
          for (std::size_t k = 0; k < s->locators.size(); ++k)
            if (CaseEq(s->locators[k].name.c_str(), name)) {  // 8008F720
              li = int(k);
              break;
            }
        if (li < 0) continue;
        const AiLocator& l = s->locators[std::size_t(li)];
        JediBPhase& ph = j.ph[j.count2];
        ph.loc = li;
        AiPathRef ref;
        ref.path = l.path, ref.link = l.link, ref.x28 = l.x28, ref.x30 = l.x30, ref.x34 = l.x34;
        const int type = kJediBList[j.phase - 1][e];
        ph.c = CreatureScriptSpawn(type, l.pos, l.angle, "phase_droids", &ref, true);
        if (!ph.c) continue;
        ph.type = type;
        ph.c->x39c = li;
        ph.c->f24 |= 0x10u;
        ph.c->xef4 = jedi_b_gone;
        ++j.count2;
      }
    }
  } else if (j.phase < 7) {
    std::memset(j.done, 0, sizeof j.done);
    for (int i = 0; i < j.count; ++i) j.rec[i].flags &= 0xE7FFFFFFu;
    for (int k = 0; k < 6 && 0 < j.count; ++k) {
      int r = int(AIRandomInt()) % j.count;
      const int want = j.phase == 5 ? (k < 3 ? 0x40 : 0x3E) : 0x40;
      // (The original searches on without end when no record qualifies; the port stops after one pass.)
      int tries = 0;
      while (!(!(j.rec[r].flags & 0x10000000u) && (j.rec[r].flags & 0x40000000u) && j.rec[r].type != want)) {
        if (++r >= j.count) r = 0;
        if (++tries > j.count) break;
      }
      if (tries > j.count) break;
      JediBRec& rr = j.rec[r];
      if (rr.c) {
        CreatureRemove(*rr.c);
        rr.c = nullptr;
        rr.flags &= 0x7FFFFFFFu;
      }
      rr.type = want;
      j.types[k] = std::int16_t(rr.type);
      rr.flags |= 0x10000000u;
    }
    j.attack_timer = 0.0f;  // DAT_801A2850
  }
  j.timer = 0.0f;
  if (j.msg_phase) *j.msg_phase = float(j.phase);
  if (j.msg_left) *j.msg_left = float(j.count2);
  if (j.msg_complete) *j.msg_complete = j.timer;
  j.state = 1;
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Jedi_B: phase %d (%d phase droids; picked %X %X %X %X %X %X)\n", j.phase, j.count2,
                 j.types[0], j.types[1], j.types[2], j.types[3], j.types[4], j.types[5]);
}

// 800C2D14 (state 1): the timer runs. Phases 1-3: ObjectivesLeft = the count, done when PhaseComplete is 1. Phases 4 /
// 5: done when all six picked types are done; the attack timer runs, past 5 s (DAT_801A286C) the last picked record
// (bit 28) gets bit 27 (it attacks), unless one already has it; the timer back to 0. Phase 7: the boss (800D515C(7, 1,
// 1), kept once found) dead (+0x28F) or out of hit points. Done: state 2, timer 0.
void jedi_b_run_phase() {
  JediB& j = g_jedi_b;
  bool done = false;
  j.timer += g_frame_dt;
  // Test hook (not in the original): LSW_JEDI_B_SKIP=<s> ends each phase <s> seconds in (PhaseComplete 1, the six
  // picked types done, the boss down).
  static const float skip = [] { const char* v = std::getenv("LSW_JEDI_B_SKIP"); return v ? float(std::atof(v)) : -1.0f; }();
  if (0.0f <= skip && skip <= j.timer) {
    if (j.phase < 4 && j.msg_complete) *j.msg_complete = 1.0f;
    if (3 < j.phase && j.phase < 7) std::memset(j.done, 1, sizeof j.done);
    if (j.phase == 7) done = true;
  }
  if (j.phase < 7) {
    if (3 < j.phase) {
      done = true;
      for (int k = 0; k < 6; ++k)
        if (!j.done[k]) done = false;
      j.attack_timer += g_frame_dt;
      if (5.0f < j.attack_timer) {
        int pick = -1;
        for (int i = 0; i < j.count; ++i) {
          if (j.rec[i].flags & 0x08000000u) {
            pick = -1;
            break;
          }
          if (j.rec[i].flags & 0x10000000u) pick = i;
        }
        if (pick != -1) {
          j.rec[pick].flags |= 0x08000000u;
          if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Jedi_B: record %d attacks\n", pick);
        }
        j.attack_timer = 0.0f;
      }
    } else if (0 < j.phase) {
      if (j.msg_left) *j.msg_left = float(j.count2);
      if (j.msg_complete && *j.msg_complete == 1.0f) done = true;
    }
  } else if (j.phase == 7) {
    if (!j.boss) j.boss = CreatureFindType(7, 1, true);
    if (j.boss && (j.boss->dead || j.boss->x1085 == 0)) done = true;
  }
  if (done) {
    j.state = 2;
    j.timer = 0.0f;
  }
}

// 800C2F20 (state 2): 0.1 s (DAT_801A2874), then after phase 7 the level ends (DAT_80408F2C = 1; story: next level
// 0x4A; free play: the area's status level, 800BB20C's rule); state 0, timer 0.
void jedi_b_end_phase() {
  JediB& j = g_jedi_b;
  if (j.timer < 0.1f) {
    j.timer += g_frame_dt;
    return;
  }
  if (6 < j.phase) {
    if (!GameFreePlay()) level_done(0x4A);
    else if (const LevelWorld* w = CurrentWorld()) level_done(LevelAreaExitLevel(*w));
  }
  j.state = 0;
  j.timer = 0.0f;
}

// 800C3054 (+0x20, every frame).
// - The rescuees: in free play one is made at each shown pillar special of its column (8012C1C8(type, the special's
//   point, 0, "FreePlay_Rescuee", none, 0, no snap); every shown one, not just the first). While its Restrain message
//   is 1, it is put at each shown special + its offset, at its angle (+0x27E).
// - The players' mask (802E0B78 / 7C, 8015AA00): with the timer under 4 s (DAT_801A28A0) both players; phase 7 with
//   the boss: player 2 when the boss's opponent (+0x304) is player 2, else player 1; otherwise each player farther
//   than 9 (DAT_80409304) from the centre in x / z.
// - The state's step (800C28AC / 800C2D14 / 800C2F20).
// - The records (the live droids counted in DAT_80409310). Without a droid: unless attacking, a point beyond 1.5
//   (DAT_801A28A8) outside a side of the view waits; a record that died respawns at its point when that is beyond 0.5
//   outside the view, else at the point turned half round the centre (8000C8BC 0x8000); with no type yet one is
//   picked; 8012C1C8(type, that point, its angle, "gen_bdroids", the locator's ref, 0, no snap), +0x39C = its locator,
//   +0xEF4 = 800C267C; type 0x75 keeps its draw layers (+0x1060) and +0xF28 0x40000 across respawns. With a droid:
//   attacking, +0x39C = none and its opponent (+0x304) = player 1 if it may be fought, else player 2, else cleared;
//   otherwise when both the droid and its locator's point are beyond 2 (DAT_801A28A4) outside the view it is taken
//   out (800D05E0) with its point and angle kept; a droid without an opponent takes its linked record's droid. Each
//   live droid not attacking adds the mask to its ignore mask (+0x658).
// - 8012676C(9): the columns stacked in order -> pick-up flag 9.
bool jedi_b_fightable(const Creature* p, const Creature& d) {
  // (The availability test of 800C3054, as aiaware's: a character with flag 0x800000, type 9 not a pad's, or both
  // with info +0xE5 5. The original reads player 1's for two of player 2's tests.)
  const AiSys* s = AISys();
  const Creature* p1 = s ? s->p1 : nullptr;
  if (!p || !p1 || !p->chr || !p1->chr || !d.chr) return true;
  if (p->chr->flags() & 0x800000u) return false;
  if (p1->type == 9 && !(p1->f20c & 0x1000000u)) return false;
  if (p1->chr->info()->raw[0xE5] == 5 && d.chr->info()->raw[0xE5] == 5) return false;
  return true;
}

void jedi_b_update() {
  JediB& j = g_jedi_b;
  AiSys* s = AISys();
  Creature* p1 = s ? s->p1 : nullptr;  // DAT_80409004
  Creature* p2 = s ? s->p2 : nullptr;  // DAT_80409008
  for (int i = 0; i < 3; ++i) {
    if (GameFreePlay() && !j.rescuee[i]) {
      for (int k = 0; k < 4; ++k) {
        if (!NuSpecialVisible(j.pillar[i][k])) continue;
        float at[3];
        NuSpecialTranslation(j.pillar[i][k], at);
        j.rescuee[i] = CreatureScriptSpawn(kJediBRescuee[i], at, 0, "FreePlay_Rescuee", nullptr, true);
        if (LevelCallbacksTrace())
          std::fprintf(stderr, "[level cb] Jedi_B: free-play rescuee 0x%X at pillar %d/%d: %s\n", kJediBRescuee[i], i, k,
                       j.rescuee[i] ? "made" : "failed");
      }
    }
    if (!j.rescuee[i] || !j.msg_restrain[i] || *j.msg_restrain[i] != 1.0f) continue;  // DAT_801A289C
    for (int k = 0; k < 4; ++k) {
      if (!NuSpecialVisible(j.pillar[i][k])) continue;
      Creature& c = *j.rescuee[i];
      NuSpecialTranslation(j.pillar[i][k], c.pos);
      for (int m = 0; m < 3; ++m) c.pos[m] += kJediBOffset[i][m];
      c.ry = kJediBAngle[i];
    }
  }
  auto bit = [](const Creature* c) { return std::uint64_t(1) << unsigned(c->index & 0x3F); };
  std::uint64_t m = 0;
  if (4.0f <= j.timer) {
    if (j.phase == 7) {
      if (j.boss) m = (!p2 || j.boss->x304 != p2) ? (p1 ? bit(p1) : 0) : bit(p2);
    } else {
      if (p1 && 81.0f < p1->mid[0] * p1->mid[0] + p1->mid[2] * p1->mid[2]) m = bit(p1);
      if (p2 && 81.0f < p2->mid[0] * p2->mid[0] + p2->mid[2] * p2->mid[2]) m |= bit(p2);
    }
  } else {
    if (p1) m = bit(p1);
    if (p2) m |= bit(p2);
  }
  j.mask = m;
  if (j.state == 1) jedi_b_run_phase();
  else if (j.state == 0) jedi_b_next_phase();
  else if (j.state == 2) jedi_b_end_phase();
  j.count_live = 0;
  for (int i = 0; i < j.count; ++i) {
    JediBRec& r = j.rec[i];
    if (!r.c) {
      if (!(r.flags & 0x08000000u) && jedi_b_out_of_view(r.pos, 1.5f)) continue;
      float at[3] = {r.pos[0], r.pos[1], r.pos[2]};
      if ((r.flags & 0x80000000u) && !jedi_b_out_of_view(r.pos, 0.5f)) jedi_b_rot(at, at, 0x8000);
      if (r.type == -1) jedi_b_pick_type(r);
      AiPathRef ref;
      if (s && 0 <= r.loc && r.loc < int(s->locators.size())) {
        const AiLocator& l = s->locators[std::size_t(r.loc)];
        ref.path = l.path, ref.link = l.link, ref.x28 = l.x28, ref.x30 = l.x30, ref.x34 = l.x34;
      }
      r.c = CreatureScriptSpawn(r.type, at, r.angle, "gen_bdroids", &ref, true);
      if (!r.c) continue;
      r.c->x39c = r.loc;
      r.c->xef4 = jedi_b_gone;
      if (r.type == 0x75) {
        if (r.layers == 0) {
          r.layers = r.c->layers;
          if (r.c->f28 & 0x40000u) r.flags |= 0x20000000u;
        } else {
          r.c->layers = r.layers;
          if (r.flags & 0x20000000u) r.c->f28 |= 0x40000u;
        }
      }
    } else if (r.flags & 0x08000000u) {
      Creature& c = *r.c;
      c.x39c = -1;
      Creature* target = nullptr;
      if (!jedi_b_fightable(p1, c)) {
        if (c.x304 == p1) c.x304 = nullptr;
        if (p2) {
          if (!jedi_b_fightable(p2, c)) {
            if (c.x304 == p2) c.x304 = nullptr;
          } else {
            target = p2;
          }
        }
      } else {
        target = p1;
      }
      if (target) c.x304 = target;
    } else {
      const float* home = (s && 0 <= r.loc && r.loc < int(s->locators.size())) ? s->locators[std::size_t(r.loc)].pos : r.pos;
      if (jedi_b_out_of_view(r.c->pos, 2.0f) && jedi_b_out_of_view(home, 2.0f)) {
        std::memcpy(r.pos, r.c->pos, sizeof r.pos);
        r.angle = r.c->ry;
        CreatureRemove(*r.c);
        r.c = nullptr;
        continue;
      }
      if (!r.c->x304 && 0 <= r.link && j.rec[r.link].c) r.c->x304 = j.rec[r.link].c;
    }
    ++j.count_live;
    if (!(r.flags & 0x08000000u)) r.c->x658 |= j.mask;
  }
  if (!PickupFlag(9) && ForceAreaStackedInOrder(j.column, 4)) {
    PickupFlagSet(9);
    PickupsAppear(9);
    if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Jedi_B: columns in order, minikits 9 shown\n");
  }
  static const bool tr = std::getenv("LSW_TRACE_JEDI_B") != nullptr;
  static int frames = 0;
  if (tr && ++frames % 60 == 0)
    std::fprintf(stderr, "[jedi_b] phase %d state %d timer %.2f live %d phase droids %d\n", j.phase, j.state, j.timer,
                 j.count_live, j.count2);
}

// 800C38E8 (+0x2C), in state 1: phases 1-3 the phase droids' icons (up to 8, dimmed when down), or with none the
// phase's rescuee icon (0x16 / 0xD / 5); phases 4-6 the six picked types (dimmed when done); phase 7 the boss's hearts
// (800D95B8).
void jedi_b_2d() {
  if (g_phase != 0) return;  // (specials: the port's phase 0)
  const JediB& j = g_jedi_b;
  const LevelWorld* w = CurrentWorld();
  if (!w || j.state != 1) return;
  if (j.phase < 4) {
    if (j.phase <= 0) return;
    std::int16_t icons[8] = {};
    std::uint8_t dim[8] = {};
    int n = j.count2;
    if (n == 0) {
      n = 1;
      icons[0] = std::int16_t(kJediBRescuee[j.phase - 1]);
    } else {
      if (8 < n) n = 8;
      for (int k = 0; k < n; ++k) {
        icons[k] = std::int16_t(j.ph[k].type);
        if (!j.ph[k].c) dim[k] = 1;
      }
    }
    HudIconRow(*w, icons, dim, n);
  } else if (j.phase < 7) {
    HudIconRow(*w, j.types, j.done, 6);
  } else if (j.phase == 7 && j.boss) {
    HudBossDraw(*w, *j.boss);
  }
}

// Bonus_B (record 801DB848; only +0x18 and +0x20): the LEGO letters. 803EAEC4 .. 803EAF10 = the Force records L_1..L_5,
// E_1..E_5, G_1..G_5, O_1..O_5 (8012724C); 803ED350 = the special LEGO_pop (with the warning); DAT_8040A6AC = the
// letters done (8 L, 4 E, 2 G, 1 O); DAT_8040936C = LEGO_pop finished.
struct BonusB {
  int rec[20];
  NuSpecial pop;     // 803ED350
  int done = 0;      // DAT_8040A6AC
  bool popped = false;  // DAT_8040936C
};
BonusB g_bonus_b;

// 800C6AEC (+0x18).
void bonus_b_start() {
  BonusB& b = g_bonus_b;
  b = BonusB{};
  static const char kLetters[4] = {'L', 'E', 'G', 'O'};
  for (int i = 0; i < 20; ++i) {
    char name[8];
    std::snprintf(name, sizeof name, "%c_%d", kLetters[i / 5], i % 5 + 1);
    b.rec[i] = ForceFind(name);
  }
  if (const LevelWorld* w = CurrentWorld()) NuSpecialFind(w->scene.get(), &b.pop, "LEGO_pop", 1);
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Bonus_B start (800C6AEC): L_1 %d .. O_5 %d, LEGO_pop %d\n", b.rec[0], b.rec[19],
                 NuSpecialExists(&b.pop) ? 1 : 0);
}

// 800C6D24 (+0x20). While not all four letters are done: once slide areas 4..7 are all full (world +0x594 + i x 0x14
// +3), each area's stack (+8 the top, down through +0xB0) is read:
// - area 4 (L): the bottom record is L_1 -> 8;
// - area 5 (E): the 3rd record from the top is E_3, and the top / 5th are E_5 / E_1 or E_1 / E_5 -> 4;
// - area 6 (G): the 4th from the top is G_2, and the top / 5th are G_5 / G_1 or G_1 / G_5 -> 2;
// - area 7 (O): the top / 5th are O_5 / O_1 or O_1 / O_5 -> 1.
// (The original follows +0xB0 without null tests; full areas hold five.) With all four (0xF), LEGO_pop's animation
// is kept playing (+0x50 bit 31, rate +0x40 = the load rate +0x54) while it plays or its time is at or before 1.0
// (DAT_801A2F00); once it stops past that, DAT_8040936C = 1 and it is left alone.
void bonus_b_update() {
  BonusB& b = g_bonus_b;
  if (const char* t = std::getenv("LSW_BONUS_B_STACK")) {  // (test only: "<rec indices 0-19, comma-separated>@<call>")
    static int calls = 0;
    const char* at = std::strchr(t, '@');
    if (++calls == (at ? std::atoi(at + 1) : 1))
      for (const char* p = t; *p && *p != '@';) {
        const int i = std::atoi(p);
        if (0 <= i && i < 20) ForceAreaTestPush(b.rec[i]);
        while (*p && *p != ',' && *p != '@') ++p;
        if (*p == ',') ++p;
      }
  }
  auto nth = [](int r, int n) {  // n steps down through +0xB0
    for (int k = 0; k < n && r != -1; ++k) r = ForceAreaNext(r);
    return r;
  };
  if (std::int8_t(b.done) < 0xF) {
    if (!(ForceAreaFull(4) && ForceAreaFull(5) && ForceAreaFull(6) && ForceAreaFull(7))) return;
    const int before = b.done;
    int r = ForceAreaTop(4);
    while (r != -1 && ForceAreaNext(r) != -1) r = ForceAreaNext(r);
    if (r != -1 && r == b.rec[0]) b.done |= 8;
    {
      const int t = ForceAreaTop(5), m = nth(t, 2), e = nth(m, 2);
      if (m != -1 && m == b.rec[7] && ((e == b.rec[5] && t == b.rec[9]) || (t == b.rec[5] && e == b.rec[9]))) b.done |= 4;
    }
    {
      const int t = ForceAreaTop(6), m = nth(t, 3), e = nth(m, 1);
      if (m != -1 && m == b.rec[11] && ((e == b.rec[10] && t == b.rec[14]) || (t == b.rec[10] && e == b.rec[14])))
        b.done |= 2;
    }
    {
      const int t = ForceAreaTop(7), e = nth(t, 4);
      if (t != -1 && ((e == b.rec[15] && t == b.rec[19]) || (t == b.rec[15] && e == b.rec[19]))) b.done |= 1;
    }
    if (b.done != before && LevelCallbacksTrace())
      std::fprintf(stderr, "[level cb] Bonus_B (800C6D24): letters done 0x%X\n", b.done);
    return;
  }
  if (b.done != 0xF || !NuSpecialExists(&b.pop) || b.popped) return;
  NuInstAnim* a = NuSpecialAnim(b.pop);
  if (!a) return;
  if ((a->flags & 0x80000000u) || a->time <= 1.0f) {
    a->flags |= 0x80000000u;
    a->rate = a->rate0;
  } else {
    b.popped = true;
    if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Bonus_B (800C6D24): LEGO_pop finished\n");
  }
}

// Negotiations_B (record 801D6AD8). 800CCB4C (+0x18): the special force_field_move_a (802DA264, with the warning);
// DAT_8040A658 = the sample "FField" (8006B244); DAT_8040A65C = the special's position (800133FC + 0x30), 0 with none.
struct NegB {
  NuSpecial field;   // 802DA264
  int sfx = -1;      // DAT_8040A658
  bool pos = false;  // DAT_8040A65C != 0
};
NegB g_neg_b;

void neg_b_start() {
  g_neg_b = NegB{};
  if (const LevelWorld* w = CurrentWorld()) NuSpecialFind(w->scene.get(), &g_neg_b.field, "force_field_move_a", 1);
  g_neg_b.sfx = SfxFind("FField");
  g_neg_b.pos = NuSpecialExists(&g_neg_b.field);
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Negotiations_B start (800CCB4C): force_field_move_a %d, FField sample %d\n",
                 g_neg_b.pos ? 1 : 0, g_neg_b.sfx);
}

// 800CCBC0 (+0x24): 8006DE5C(FField, position) when the special exists and 800131B8 gives 1, with a sample and a
// position. For a display-scene special 800131B8 is +0xB8 & 2 (0 or 2), never 1: the sound never plays, in the
// original too (as Retake_E's second lift, 800BD594).
void neg_b_preload() {
  NegB& n = g_neg_b;
  if (!NuSpecialExists(&n.field)) return;
  const int v = NuSpecialVisible(n.field) ? 2 : 0;  // 800131B8: +0xB8 & 2
  if (v != 1 || n.sfx == -1 || !n.pos) return;
  float m[4][4];
  NuSpecialMatrix(n.field, m);
  SfxPlayId(n.sfx, m[3]);
}

// Negotiations_C (record 801D6B80; +0x24 800BBED0 = neg_c_preload). 800CCC24 (+0x18): the special pad_gate1c
// (802DA270, with the warning); DAT_8040A660 = the sample "FField" (8006B244, -1 missing); DAT_8040A664 = the special's
// matrix (800133FC) + 0x30, its position (a pointer: read when played), 0 with no special.
struct NegC {
  NuSpecial gate;  // 802DA270
  int sfx = -1;    // DAT_8040A660
  bool pos = false;  // DAT_8040A664 != 0
};
NegC g_neg_c;

void neg_c_start() {
  g_neg_c = NegC{};
  if (const LevelWorld* w = CurrentWorld()) NuSpecialFind(w->scene.get(), &g_neg_c.gate, "pad_gate1c", 1);
  g_neg_c.sfx = SfxFind("FField");
  g_neg_c.pos = NuSpecialExists(&g_neg_c.gate);
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Negotiations_C start (800CCC24): pad_gate1c %d, FField sample %d\n",
                 g_neg_c.pos ? 1 : 0, g_neg_c.sfx);
}

// The end of 800BBED0: while pad_gate1c exists and is not drawn (800131B8 false: hidden), with the sample and the
// position, 8006DE5C(FField, position) every frame.
void neg_c_extras() {
  NegC& n = g_neg_c;
  if (!NuSpecialExists(&n.gate) || NuSpecialVisible(n.gate) || n.sfx == -1 || !n.pos) return;
  float m[4][4];
  NuSpecialMatrix(n.gate, m);  // (800133FC + 0x30)
  if (LevelCallbacksTrace()) {
    static int k = 0;
    if (k++ < 2) std::fprintf(stderr, "[level cb] Negotiations_C (800BBED0): FField at %.2f %.2f %.2f\n", m[3][0], m[3][1], m[3][2]);
  }
  SfxPlayId(n.sfx, m[3]);
}

// Gungan_E (record 801D7018; +0x24 800CCF0C = a split preload). 800CCD4C (+0x18): 803EAEC4 / C8 / CC = the Force
// records statue_a, statue_b, statue_c (8012724C).
int g_gungan_e_statue[3] = {-1, -1, -1};

void gungan_e_start() {
  g_gungan_e_statue[0] = ForceFind("statue_a");
  g_gungan_e_statue[1] = ForceFind("statue_b");
  g_gungan_e_statue[2] = ForceFind("statue_c");
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Gungan_E start (800CCD4C): statues %d %d %d\n", g_gungan_e_statue[0],
                 g_gungan_e_statue[1], g_gungan_e_statue[2]);
}

// 800CCDC0 (+0x20): 8012676C(0x1B): until pick-up flag 0x1B (803EAF9F) is set, when statue_a's slide area is full and
// stacked statue_a, statue_b, statue_c from the bottom (force.cpp ForceAreaStackedInOrder), flag 0x1B set and its
// minikits shown (8013F0AC(0x1B)).
void gungan_e_update() {
  if (const char* t = std::getenv("LSW_GUNGAN_E_STACK")) {  // (test only: "<i>,<j>,<k>@<call>" statues pushed in order)
    static int calls = 0;
    const char* at = std::strchr(t, '@');
    if (++calls == (at ? std::atoi(at + 1) : 1))
      for (const char* p = t; *p && *p != '@'; ++p)
        if ('0' <= *p && *p <= '2') ForceAreaTestPush(g_gungan_e_statue[*p - '0']);
  }
  if (PickupFlag(0x1B)) return;
  if (!ForceAreaStackedInOrder(g_gungan_e_statue, 3)) return;
  PickupFlagSet(0x1B);
  PickupsAppear(0x1B);
  if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Gungan_E (800CCDC0): statues in order, minikits 0x1B shown\n");
}

// Factory_F (record 801D9628; +0x18 800C11AC, +0x24 800C12D0 = a split preload, its sound part below). The maze's
// laser gates: the specials maze_a1, maze_b1, maze_b2, maze_c1, maze_c2, maze_d1, maze_d2, maze_e1 (803EB12C .. 803EB180,
// found with the warning) and DAT_8040A68C, the count of those hidden (-1 once six were: kept from then on).
struct FactoryF {
  NuSpecial maze[8];
  std::int8_t hidden = 0;  // DAT_8040A68C
};
FactoryF g_factory_f;

// 800C11AC (+0x18).
void factory_f_start() {
  FactoryF& f = g_factory_f;
  f = FactoryF{};
  static const char* const kNames[8] = {"maze_a1", "maze_b1", "maze_b2", "maze_c1",
                                        "maze_c2", "maze_d1", "maze_d2", "maze_e1"};
  int found = 0;
  if (const LevelWorld* w = CurrentWorld())
    for (int i = 0; i < 8; ++i) found += NuSpecialFind(w->scene.get(), &f.maze[i], kNames[i], 1) ? 1 : 0;
  f.hidden = 0;
  if (std::getenv("LSW_TRACE_FACTORY_F"))
    for (int i = 0; i < 8; ++i) std::fprintf(stderr, "[factory_f] start %s shown %d\n", kNames[i], int(NuSpecialVisible(f.maze[i])));
  if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Factory_F start (800C11AC): %d maze specials\n", found);
}

// 800C12D0's part after the split preload: "Fac_LaserGateLoop" (8006DCD4) at (31.32, 15, -3.5) (801D6530) once the
// count is -1; otherwise at (31.32, 1.65, -3.5) (801D6524), then the count = the specials that exist and are hidden
// (800130F4 / 800131B8 == 0), six -> -1.
void factory_f_extras() {
  FactoryF& f = g_factory_f;
  // Test hook (not in the original): LSW_FACTORY_F_SHOWN="<hex mask>@<call>[,...]" sets the eight specials' shown bits
  // (bit i = maze special i) before that call's count.
  if (const char* t = std::getenv("LSW_FACTORY_F_SHOWN")) {
    static int calls = 0;
    ++calls;
    for (const char* p = t; p && *p; p = std::strchr(p, ',') ? std::strchr(p, ',') + 1 : nullptr) {
      const char* at = std::strchr(p, '@');
      if (!at || std::atoi(at + 1) != calls) continue;
      const unsigned mask = unsigned(std::strtoul(p, nullptr, 16));
      for (int i = 0; i < 8; ++i)
        if (NuSpecialExists(&f.maze[i])) NuSpecialSetVisible(f.maze[i], int((mask >> i) & 1));
    }
  }
  if (std::getenv("LSW_TRACE_FACTORY_F")) {  // (test only: the specials' shown bits)
    static int calls = 0;
    if (calls++ % 60 == 0) {
      std::fprintf(stderr, "[factory_f] call %d shown:", calls);
      for (int i = 0; i < 8; ++i) std::fprintf(stderr, " %d", NuSpecialExists(&f.maze[i]) ? int(NuSpecialVisible(f.maze[i])) : -1);
      std::fprintf(stderr, "\n");
    }
  }
  static const float kLow[3] = {31.32f, 1.65f, -3.5f};
  static const float kHigh[3] = {31.32f, 15.0f, -3.5f};
  if (f.hidden == -1) {
    sound_at("Fac_LaserGateLoop", kHigh);
    return;
  }
  sound_at("Fac_LaserGateLoop", kLow);
  const std::int8_t was = f.hidden;
  f.hidden = 0;
  for (int i = 0; i < 8; ++i)
    if (NuSpecialExists(&f.maze[i]) && !NuSpecialVisible(f.maze[i])) ++f.hidden;
  if (f.hidden == 6) f.hidden = -1;
  if (LevelCallbacksTrace() && f.hidden != was)
    std::fprintf(stderr, "[level cb] Factory_F (800C12D0): hidden gates %d\n", int(f.hidden));
}

// Rescue_C (record 801D7558; +0x24 800BC678 = a split preload, its sound part below). 800CD04C (+0x18): the specials
// ring_plat3c (803EB014), gate_lift1a (803EB020), gate_lift2a (803EB02C), found with the warning (80012D00(.., 1));
// the lifts' sound flags DAT_80409214 / 18 (lift 1 rise / lower) and DAT_8040921C / 20 (lift 2) = 0.
struct RescueC {
  NuSpecial ring, lift[2];
  int rise[2] = {0, 0};   // DAT_80409214 / DAT_8040921C
  int lower[2] = {0, 0};  // DAT_80409218 / DAT_80409220
};
RescueC g_rescue_c;

void rescue_c_start() {
  g_rescue_c = RescueC{};
  if (const LevelWorld* w = CurrentWorld()) {
    NuGScn* scn = w->scene.get();
    NuSpecialFind(scn, &g_rescue_c.ring, "ring_plat3c", 1);
    NuSpecialFind(scn, &g_rescue_c.lift[0], "gate_lift1a", 1);
    NuSpecialFind(scn, &g_rescue_c.lift[1], "gate_lift2a", 1);
  }
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Rescue_C start (800CD04C): ring_plat3c %d gate_lift1a %d gate_lift2a %d\n",
                 NuSpecialExists(&g_rescue_c.ring) ? 1 : 0, NuSpecialExists(&g_rescue_c.lift[0]) ? 1 : 0,
                 NuSpecialExists(&g_rescue_c.lift[1]) ? 1 : 0);
}

// The rest of 800BC678 (after the split preload), by the animations' time (+0x4C), playing or not:
// - ring_plat3c: "ResX_MarbColLp" at its position (800133FC + 0x30) every frame with the time in 6..27 or 38..59
//   (DAT_801A1D3C..48);
// - each gate lift: its rise flag cleared in 1..5 or 60..64 (DAT_801A1D4C..58), its lower flag in 28..37 (5C / 60);
//   then in 6..27 with the rise flag clear "ResX_PoleLift_Rise" once (flag set), in 38..59 with the lower flag clear
//   "ResX_PoleLift_Lower" once.
void rescue_c_extras() {
  RescueC& r = g_rescue_c;
  if (const char* s = std::getenv("LSW_RESCUE_C_TIME")) {  // (test only: "<0 ring, 1-2 lift>=<time>@<call>")
    static int calls = 0;
    const char* at = std::strchr(s, '@');
    const char* eq = std::strchr(s, '=');
    if (eq && ++calls == (at ? std::atoi(at + 1) : 1)) {
      const int i = std::atoi(s);
      NuSpecial& sp = i <= 0 ? r.ring : r.lift[i >= 2 ? 1 : 0];
      if (NuSpecialExists(&sp))
        if (NuInstAnim* a = NuSpecialAnim(sp)) a->time = float(std::atof(eq + 1));
    }
  }
  auto in = [](float t, float lo, float hi) { return lo <= t && t <= hi; };
  float at[3];
  if (NuSpecialExists(&r.ring))
    if (const NuInstAnim* a = NuSpecialAnim(r.ring); a && (in(a->time, 6.0f, 27.0f) || in(a->time, 38.0f, 59.0f)))
      if (special_pos(r.ring, at)) sound_at("ResX_MarbColLp", at);
  for (int i = 0; i < 2; ++i) {
    const NuSpecial& sp = r.lift[i];
    if (!NuSpecialExists(&sp)) continue;
    const NuInstAnim* a = NuSpecialAnim(sp);
    if (!a) continue;
    const float t = a->time;
    if (in(t, 1.0f, 5.0f) || in(t, 60.0f, 64.0f)) r.rise[i] = 0;
    if (in(t, 28.0f, 37.0f)) r.lower[i] = 0;
    if (r.rise[i] == 0 && in(t, 6.0f, 27.0f)) {
      if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Rescue_C (800BC678): lift %d ResX_PoleLift_Rise\n", i + 1);
      if (special_pos(sp, at)) sound_at("ResX_PoleLift_Rise", at);
      r.rise[i] = 1;
    }
    if (r.lower[i] == 0 && in(t, 38.0f, 59.0f)) {
      if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Rescue_C (800BC678): lift %d ResX_PoleLift_Lower\n", i + 1);
      if (special_pos(sp, at)) sound_at("ResX_PoleLift_Lower", at);
      r.lower[i] = 1;
    }
  }
}

// Rescue_E (record 801D7600; +0x24 800CD144 = a split preload). 800CD0DC (+0x18): DAT_803EAE44 / 48 / 4C = the
// obstacles left_nipple, middle_nipple, right_nipple (80108E6C). Nothing reads them on this level (it has no update;
// the other readers of 803EAE44.. are Gungan_B's 800BC4FC, 800BE054 and Map_E's 800C8014, for their own levels).
int g_rescue_e_nipple[3] = {-1, -1, -1};

void rescue_e_start() {
  static const char* const kNames[3] = {"left_nipple", "middle_nipple", "right_nipple"};
  for (int i = 0; i < 3; ++i) g_rescue_e_nipple[i] = ObstacleIndex(kNames[i]);
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Rescue_E start (800CD0DC): nipples %d %d %d\n", g_rescue_e_nipple[0],
                 g_rescue_e_nipple[1], g_rescue_e_nipple[2]);
}

// Retake_B (record 801D8128; +0x24 800BCED8 = a split preload, its sound part below).
// 803EAEC4: the Force record statue; 803EB038: the special shutter2; DAT_803EB044 .. 7C: the blowups of the 15 Force
// records window_{a,b,e,f,g}{14,15,17} (8012724C then 801276E4; kept as record indices, -1 none; 800CB8F0's
// 0x40-byte memset clears them at world start).
struct RetakeB {
  int statue = -1;
  NuSpecial shutter;
  int window[15] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
};
RetakeB g_retake_b;

// 800BCA74 (+0x18).
void retake_b_start() {
  RetakeB& b = g_retake_b;
  b.statue = ForceFind("statue");
  if (const LevelWorld* w = CurrentWorld()) NuSpecialFind(w->scene.get(), &b.shutter, "shutter2", 1);
  static const char kRows[5] = {'a', 'b', 'e', 'f', 'g'};
  static const int kCols[3] = {14, 15, 17};
  int found = 0;
  for (int i = 0; i < 15; ++i) {
    char name[16];
    std::snprintf(name, sizeof name, "window_%c%d", kRows[i / 3], kCols[i % 3]);
    const int rec = ForceFind(name);
    if (rec != -1 && ForceHasBlowup(rec)) b.window[i] = rec, ++found;  // 801276E4(world, rec, 0)
  }
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Retake_B start (800BCA74): statue %d, shutter2 %d, %d window blowups\n", b.statue,
                 NuSpecialExists(&b.shutter) ? 1 : 0, found);
}

// 800CD1F0 (+0x1C): 80127518 on the 15 window blowups (DAT_803EB044 .. 7C).
void retake_b_mode() {
  for (int r : g_retake_b.window) BlowupPartsByRecord(r);
}

// 800BCD9C (+0x20): until pick-up flag 10 (803EAF8E) is set: the statue record used (+0x20 & 0x101) -> completed
// (801268CC) and, with no delay (DAT_801A1E58 = 0), end state 2 at once (state 1 waits on DAT_8040B0C8 to 0); then
// flag 10 set and those minikits shown (8013F0AC(10)).
void retake_b_update() {
  static int calls = 0;  // LSW_RETAKE_B_STATUE=<call>: the statue marked used (+0x20 |= 1) at that call (test only)
  if (const char* e = std::getenv("LSW_RETAKE_B_STATUE"); e && ++calls == std::atoi(e) && g_retake_b.statue >= 0 &&
      std::size_t(g_retake_b.statue) < ForceObjects().size())
    ForceObjects()[std::size_t(g_retake_b.statue)].flags |= 1;
  if (PickupFlag(10)) return;
  bool done = false;
  if (g_end[0] == 0) {
    const std::vector<ForceObj>& objs = ForceObjects();
    const int r = g_retake_b.statue;
    if (r < 0 || std::size_t(r) >= objs.size() || !(objs[std::size_t(r)].flags & 0x101)) return;
    ForceComplete(r);
    g_end[0] = 2, done = true;  // (0 <= 0)
  } else if (g_end[0] == 1) {
    g_end_time += g_frame_dt;
    if (0.0f <= g_end_time) g_end[0] = 2, done = true;
  }
  if (!done) return;
  PickupFlagSet(10);
  PickupsAppear(10);
  if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Retake_B: statue used, minikits 10 shown\n");
}

// The rest of 800BCED8 (after the split preload): while shutter2's animation plays (+0x50 bit 31), "ResX_MarbColLp" at
// its position (800133FC + 0x30) every frame. (The original reads the animation without a null test.)
void retake_b_extras() {
  const NuSpecial& sp = g_retake_b.shutter;
  if (!NuSpecialExists(&sp)) return;
  const NuInstAnim* a = NuSpecialAnim(sp);
  if (!a || !(a->flags & 0x80000000u)) return;
  float at[3];
  if (special_pos(sp, at)) sound_at("ResX_MarbColLp", at);
}

// Retake_D (record 801D81D0). 800CD2B4 (+0x18): the specials "gate", "gate1", "gate2" (803EB084 / 90 / 9C) and
// "r2_lift" (803EB0A8), with the warning (80012D00(.., 1)); DAT_8040B154 (the gates' end bits), DAT_8040A668 / 6C
// (unused here) and DAT_8040A670 (the lift's sound played) = 0.
struct RetakeDRec {
  NuSpecial gate[3];       // 803EB084 / 90 / 9C
  NuSpecial lift;          // 803EB0A8
  unsigned ended = 0;      // DAT_8040B154: bit i, gate i's end sound played
  int lift_played = 0;     // DAT_8040A670
};
RetakeDRec g_retake_d;

void retake_d_start() {
  g_retake_d = RetakeDRec{};
  if (const LevelWorld* w = CurrentWorld()) {
    NuGScn* scn = w->scene.get();
    NuSpecialFind(scn, &g_retake_d.gate[0], "gate", 1);
    NuSpecialFind(scn, &g_retake_d.gate[1], "gate1", 1);
    NuSpecialFind(scn, &g_retake_d.gate[2], "gate2", 1);
    NuSpecialFind(scn, &g_retake_d.lift, "r2_lift", 1);
  }
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Retake_D start (800CD2B4): gate %d gate1 %d gate2 %d r2_lift %d\n",
                 NuSpecialExists(&g_retake_d.gate[0]) ? 1 : 0, NuSpecialExists(&g_retake_d.gate[1]) ? 1 : 0,
                 NuSpecialExists(&g_retake_d.gate[2]) ? 1 : 0, NuSpecialExists(&g_retake_d.lift) ? 1 : 0);
}

// The rest of 800BD1F4 (Retake_D's +0x24, after the split preload). Each gate with an animation: while it plays,
// "ResX_PortCulLp" at its position (800133FC + 0x30) every frame; at rest, once its time reaches its end
// (scene +0x50[+0x5C]) with bit i clear, bit i set and "ResX_PortCulEnd"; otherwise at or before frame 1.0
// (DAT_801A1EFC) bit i cleared. The lift: "Ep1_5_OutdoorPlatform" once when it starts playing (DAT_8040A670 = 1),
// re-armed at or before frame 1.0 or at its end.
void retake_d_extras() {
  RetakeDRec& r = g_retake_d;
  if (const char* s = std::getenv("LSW_RETAKE_D_ANIM")) {  // (test only: "<special 0-3>@<call>" set playing)
    static int calls = 0;
    const char* at = std::strchr(s, '@');
    if (++calls == (at ? std::atoi(at + 1) : 1)) {
      const int i = std::atoi(s);
      NuSpecial& sp = i < 3 ? r.gate[i < 0 ? 0 : i] : r.lift;
      if (NuSpecialExists(&sp))
        if (NuInstAnim* a = NuSpecialAnim(sp)) a->flags |= 0x80000000u;
    }
  }
  for (int i = 0; i < 3; ++i) {
    const NuSpecial& sp = r.gate[i];
    if (!NuSpecialExists(&sp)) continue;  // 800130F4
    const NuInstAnim* a = NuSpecialAnim(sp);  // 8001384C
    if (!a) continue;
    float at[3];
    const unsigned bit = 1u << i;
    if (a->flags & 0x80000000u) {
      if (special_pos(sp, at)) sound_at("ResX_PortCulLp", at);
    } else if (a->time < special_anim_end(sp, *a) || (r.ended & bit)) {
      if (a->time <= 1.0f) r.ended &= ~bit;
    } else {
      r.ended |= bit;
      if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Retake_D (800BD1F4): gate %d ResX_PortCulEnd\n", i);
      if (special_pos(sp, at)) sound_at("ResX_PortCulEnd", at);
    }
  }
  if (NuSpecialExists(&r.lift)) {
    if (const NuInstAnim* a = NuSpecialAnim(r.lift)) {
      if ((a->flags & 0x80000000u) && r.lift_played == 0) {
        r.lift_played = 1;
        if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Retake_D (800BD1F4): Ep1_5_OutdoorPlatform\n");
        float at[3];
        if (special_pos(r.lift, at)) sound_at("Ep1_5_OutdoorPlatform", at);
      } else if (a->time <= 1.0f || special_anim_end(r.lift, *a) <= a->time) {
        r.lift_played = 0;
      }
    }
  }
}

// Retake_E. 803EB0B4 / C0 / CC: the specials lift_r2_lift1, lift_r2_lift2, shutter; DAT_8040922C / 30 / 34: their
// sounds played.
struct RetakeERec {
  NuSpecial lift1, lift2, shutter;
  int lift1_played = 0, lift2_played = 0, shutter_done = 0;
};
RetakeERec g_retake_e;

// Retake_F (+0x18 800BD7BC; +0x1C 800CD484 (part 392); +0x24 800CD4C8 = a split preload). The Force records platform1..3 (8012724C)
// and their blowups (801276E4) into DAT_803EB044 / 48 / 4C; ray2a / ray3a into 803EAD24 / 803EAD30 and the fade
// specials 0 / 1 (802DA1F8 / 802DA204), drawn by 800CBD6C once their platform is done.
int g_retake_f_plat[3] = {-1, -1, -1};  // DAT_803EB044 / 48 / 4C (as records; 800CB8F0 clears them)

void retake_f_start() {
  const LevelWorld* w = CurrentWorld();
  if (!w) return;
  int plat[3];
  for (int i = 0; i < 3; ++i) {
    char name[16];
    std::snprintf(name, sizeof name, "platform%d", i + 1);
    const int rec = ForceFind(name);  // 8012724C(world, name, 0)
    plat[i] = (rec != -1 && ForceHasBlowup(rec)) ? rec : -1;  // 801276E4(world, rec, 0)
  }
  for (int i = 0; i < 3; ++i) g_retake_f_plat[i] = plat[i];
  NuGScn* scn = w->scene.get();
  NuSpecial ray2a, ray3a;
  NuSpecialFind(scn, &ray2a, "ray2a", 1);
  NuSpecialFind(scn, &FadeSpecial(0), "ray2a", 1);
  NuSpecialFind(scn, &ray3a, "ray3a", 1);
  NuSpecialFind(scn, &FadeSpecial(1), "ray3a", 1);
  FadeSpecialsRetakeF(plat, ray2a, ray3a);
}

// 800CD484 (+0x1C): 80127518 on the three platforms' blowups (their ,on / ,off parts by the records' released bit).
void retake_f_mode() {
  for (int r : g_retake_f_plat) BlowupPartsByRecord(r);
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Retake_F mode (800CD484): platform blowups %d %d %d\n", g_retake_f_plat[0],
                 g_retake_f_plat[1], g_retake_f_plat[2]);
}

// 800CD364 (+0x18).
void retake_e_start() {
  g_retake_e = RetakeERec{};
  if (const LevelWorld* w = CurrentWorld()) {
    NuGScn* scn = w->scene.get();
    NuSpecialFind(scn, &g_retake_e.lift1, "lift_r2_lift1", 1);
    NuSpecialFind(scn, &g_retake_e.lift2, "lift_r2_lift2", 1);
    NuSpecialFind(scn, &g_retake_e.shutter, "shutter", 1);
  }
}

// 800BD594 (+0x20). A lift: "Ep1_5_OutdoorPlatform" once when it starts animating, re-armed at rest at or before
// frame 1 (DAT_801A1F28) or at its end. Lift 2 only when 800131B8 gives 1, which for a display-scene special (its
// +0xB8 & 2) it never does: as the original. The shutter: "ResX_PortCulLp" every frame while it animates; at rest at
// its end, "ResX_PortCulEnd" once.
void retake_e_update() {
  RetakeERec& r = g_retake_e;
  auto lift = [](const NuSpecial& sp, int& played) {
    const NuInstAnim* a = NuSpecialAnim(sp);
    if (!a) return;
    if ((a->flags & 0x80000000u) && !played) {
      played = 1;
      float at[3];
      if (special_pos(sp, at)) sound_at("Ep1_5_OutdoorPlatform", at);
    } else if (a->time <= 1.0f || special_anim_end(sp, *a) <= a->time) {
      played = 0;
    }
  };
  if (NuSpecialExists(&r.lift1)) lift(r.lift1, r.lift1_played);
  if (NuSpecialExists(&r.lift2)) {
    const int v = NuSpecialVisible(r.lift2) ? 2 : 0;  // 800131B8: +0xB8 & 2
    if (v == 1) lift(r.lift2, r.lift2_played);
  }
  if (NuSpecialExists(&r.shutter)) {
    if (const NuInstAnim* a = NuSpecialAnim(r.shutter)) {
      float at[3];
      if (a->flags & 0x80000000u) {
        if (special_pos(r.shutter, at)) sound_at("ResX_PortCulLp", at);
      } else if (!r.shutter_done && special_anim_end(r.shutter, *a) <= a->time) {
        r.shutter_done = 1;
        if (special_pos(r.shutter, at)) sound_at("ResX_PortCulEnd", at);
      }
    }
  }
}

// Maul_A. 803EB0D8.. the specials right_droid_rack_b, left_droid_rack_b, starfighter_3b, starfighter_3c, door_left6,
// door_right6; DAT_803EAED0 the force record starfighter_1; DAT_80409238 / 3C the messages MaulOnTheRun / Hits;
// DAT_8040A674..7D the sounds' flags (cleared at the start).
struct MaulARec {
  NuSpecial rack_r, rack_l, sf3b, sf3c, door_l, door_r;
  int sf1 = -1;
  int engines[2] = {-1, -1};  // DAT_803EAEC4 / C8 (engine_1b / engine_2b, found when Maul runs)
  float* run = nullptr;
  float* hits = nullptr;
  bool rack_r_done = false, rack_l_done = false;  // 8040A674 / 75
  bool power = false, hover = false;              // 8040A676 / 77
  bool door_l_done = false, door_r_done = false;  // 8040A678 / 79
  bool sf1_landed = false, takeoff = false;       // 8040A67B / 7C
  bool sf1_hover = false;                         // 8040A67D
};
MaulARec g_maul_a;

// 800BD8E8 (+0x18).
void maul_a_start() {
  g_maul_a = MaulARec{};
  if (const LevelWorld* w = CurrentWorld()) {
    NuGScn* scn = w->scene.get();
    NuSpecialFind(scn, &g_maul_a.rack_r, "right_droid_rack_b", 1);
    NuSpecialFind(scn, &g_maul_a.rack_l, "left_droid_rack_b", 1);
    NuSpecialFind(scn, &g_maul_a.sf3b, "starfighter_3b", 1);
    NuSpecialFind(scn, &g_maul_a.sf3c, "starfighter_3c", 1);
    NuSpecialFind(scn, &g_maul_a.door_l, "door_left6", 1);
    NuSpecialFind(scn, &g_maul_a.door_r, "door_right6", 1);
  }
  g_maul_a.sf1 = ForceFind("starfighter_1");
  g_maul_a.run = AIMessageValue("MaulOnTheRun");
  g_maul_a.hits = AIMessageValue("Hits");
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Maul_A start: starfighter_1 %d, MaulOnTheRun %s\n", g_maul_a.sf1,
                 g_maul_a.run ? "found" : "none");
}

// 800BDA3C (+0x20).
void maul_a_update() {
  MaulARec& m = g_maul_a;
  const std::vector<ForceObj>& objs = ForceObjects();
  auto obj = [&](int r) -> const ForceObj* {
    return r >= 0 && std::size_t(r) < objs.size() ? &objs[std::size_t(r)] : nullptr;
  };
  // MaulOnTheRun set (!= 0, DAT_801A206C): after 2 s (DAT_801A2070) the obstacle groups 1 and 5 (80105500(world, g,
  // 10, 1)) and the engines' pops at their records' +0x78 (8010B780(world +0x1BC, 1, ..) and 800958F8(world +0x1B8,
  // 0x2E, ..)).
  if (g_end[0] == 0) {
    if (m.run && *m.run != 0.0f) g_end_time = 0.0f, g_end[0] = 1;
  } else if (g_end[0] == 1) {
    g_end_time += g_frame_dt;  // DAT_80408E9C
    if (2.0f <= g_end_time) {
      g_end[0] = 2;
      if (const LevelWorld* lw = CurrentWorld()) {
        ObstacleChainSet(*lw, 1, 10);  // 80105500(world, 1, 10, 1)
        ObstacleChainSet(*lw, 5, 10);
      }
      m.engines[0] = ForceFind("engine_1b");
      m.engines[1] = ForceFind("engine_2b");
      const LevelWorld* w = CurrentWorld();
      for (int r : m.engines)
        if (const ForceObj* o = obj(r); o && w) {
          PartEffectAt(LevelPartEffects(*w), 1, o->cur);  // 8010B780(world +0x1BC, 1, +0x78)
          EffectAt(LevelEffects(*w), 0x2E, o->cur);       // 800958F8(world +0x1B8, 0x2E, +0x78)
        }
      if (LevelCallbacksTrace())
        std::fprintf(stderr, "[level cb] Maul_A: Maul runs, engines %d %d\n", m.engines[0], m.engines[1]);
    }
  }
  float at[3];
  // The droid racks: "Ep1_7_BDroidPlatf" once each when animating past frame 80 (DAT_801A2074). (r28 keeps the
  // last rack animation read, used below: the left rack's when it exists, else the right's.)
  const NuInstAnim* r28 = nullptr;
  bool r28_set = false;
  auto rack = [&](const NuSpecial& sp, bool& done) {
    if (!NuSpecialExists(&sp)) return;
    const NuInstAnim* a = NuSpecialAnim(sp);
    r28 = a, r28_set = true;
    if (a && (a->flags & 0x80000000u) && 80.0f <= a->time && !done) {
      done = true;
      if (special_pos(sp, at)) sound_at("Ep1_7_BDroidPlatf", at);
    }
  };
  rack(m.rack_r, m.rack_r_done);
  rack(m.rack_l, m.rack_l_done);
  // starfighter_3b: animating = 1, from frame 24 (DAT_801A2078) 2. "Ep1_7_SFPowerUp" once when it starts; from 2 on,
  // "Ep1_7_SFHoverLp" every frame until the take-off.
  int st = 0;
  if (NuSpecialExists(&m.sf3b))
    if (const NuInstAnim* a = NuSpecialAnim(m.sf3b); a && (a->flags & 0x80000000u)) st = 24.0f <= a->time ? 2 : 1;
  if (st && !m.power) {
    m.power = true;
    if (special_pos(m.sf3b, at)) sound_at("Ep1_7_SFPowerUp", at);
  }
  if (st == 2) m.hover = true;
  if (m.hover && special_pos(m.sf3b, at)) sound_at("Ep1_7_SFHoverLp", at);
  // The doors: each once when it starts; both opened and stopped: "Ep1_7_SFTakeOff" at starfighter_3c, 3b's hover
  // off.
  auto moving = [](const NuSpecial& sp) {
    if (!NuSpecialExists(&sp)) return false;
    const NuInstAnim* a = NuSpecialAnim(sp);
    return a && (a->flags & 0x80000000u);
  };
  const bool dl = moving(m.door_l), dr = moving(m.door_r);
  if (!m.door_l_done && dl) {
    m.door_l_done = true;
    if (special_pos(m.door_l, at)) sound_at("Ep1_7_BigDoubleDoor", at);
  }
  if (!m.door_r_done && dr) {
    m.door_r_done = true;
    if (special_pos(m.door_r, at)) sound_at("Ep1_7_BiDoubleDoor", at);
  }
  if (m.door_l_done && !dl && m.door_r_done && !dr && !m.takeoff) {
    m.hover = false;
    m.takeoff = true;
    if (special_pos(m.sf3c, at)) sound_at("Ep1_7_SFTakeOff", at);
  }
  // starfighter_1 (the force record): at rest past frame 1 (DAT_801A207C) it has landed; then, once the rack
  // animation read above is at rest, "Ep1_7_SFHoverLp" at it every frame. (With no rack r28 is the caller's
  // register in the original; here nothing happens. A null rack animation would fault there; here nothing.)
  const ForceObj* sf1 = obj(m.sf1);
  if (sf1 && !m.sf1_landed)
    if (const NuInstAnim* a = NuSpecialAnim(sf1->sp); a && !(a->flags & 0x80000000u) && 1.0f < a->time)
      m.sf1_landed = true;
  if (m.sf1_landed && sf1 && r28_set && r28 && !(r28->flags & 0x80000000u)) m.sf1_hover = true;
  if (m.sf1_hover && sf1 && special_pos(sf1->sp, at)) sound_at("Ep1_7_SFHoverLp", at);
}

// 800CD608 (+0x2C): Maul (800D515C(8, 1, 1)) while MaulOnTheRun is 0 (DAT_801A4EC8): his hearts (800D95B8) drawn
// as 3 (+0x1084) with Hits (+0x1085) full, his own values put back after.
void maul_a_2d() {
  if (g_phase != 0) return;
  Creature* c = CreatureFindType(8, 1, true);
  if (!c || !g_maul_a.run || *g_maul_a.run != 0.0f || !g_maul_a.hits) return;
  const std::int8_t max = c->x1084, now = c->x1085;
  c->x1084 = 3;
  c->x1085 = std::int8_t(int(*g_maul_a.hits));
  if (const LevelWorld* w = CurrentWorld()) HudBossDraw(*w, *c);
  c->x1084 = max, c->x1085 = now;
}

// Factory_G (Obi-Wan held). DAT_803EAEC4..D0 the force records prison1..4; DAT_8040B164 Obi-Wan's creature;
// DAT_804092C4 the restraints done (-1: all four, the loop over).
struct FactoryGRec {
  int prison[4] = {-1, -1, -1, -1};
  Creature* obi = nullptr;
  int done = 0;
};
FactoryGRec g_factory_g;

// 800CDC84 (+0x18).
void factory_g_start() {
  g_factory_g.prison[0] = ForceFind("prison1");
  g_factory_g.prison[1] = ForceFind("prison2");
  g_factory_g.prison[2] = ForceFind("prison3");
  g_factory_g.prison[3] = ForceFind("prison4");
  g_factory_g.done = 0;
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Factory_G start: prisons %d %d %d %d\n", g_factory_g.prison[0],
                 g_factory_g.prison[1], g_factory_g.prison[2], g_factory_g.prison[3]);
}

// 800CDD18 (+0x1C): Obi-Wan looked up again, the end clock zeroed (DAT_801A4EDC).
void factory_g_mode() {
  g_factory_g.obi = nullptr;
  g_end_time = 0.0f;
}

// 800C1400 (+0x20).
void factory_g_update() {
  FactoryGRec& f = g_factory_g;
  std::vector<ForceObj>& objs = ForceObjects();
  auto obj = [&](int r) -> ForceObj* { return r >= 0 && std::size_t(r) < objs.size() ? &objs[std::size_t(r)] : nullptr; };
  if (GameFreePlay()) {  // DAT_804091F8
    level_end_free(2.0f, 0, f.prison, 4);  // 800BB20C(DAT_801A2678, 0, 0, 4)
  } else {
    // All four records used (+0x20 & 0x101): each completed (801268CC); with no delay (DAT_801A267C = 0) the end
    // at once: minicut 0x34 (8011E9C4).
    bool done = false;
    if (g_end[0] == 0) {
      bool all = true;
      for (int r : f.prison)
        if (const ForceObj* o = obj(r); !o || !(o->flags & 0x101)) all = false;
      if (all) {
        for (int r : f.prison) ForceComplete(r);
        g_end[0] = 2, done = true;  // (0 <= 0: the delay branch, state 1, is never taken)
      }
    } else if (g_end[0] == 1) {
      g_end_time += g_frame_dt;
      if (0.0f <= g_end_time) g_end[0] = 2, done = true;
    }
    if (done) minicut_start(0x34, "Factory_G: the prisons used, minicut 0x34");
  }
  // Obi-Wan ("AI_ObiWan", 8012D23C(aisys, .., 0)) held at (112.76, 0.75, -10.5) (DAT_801A2680..88), turning
  // -0x4000 + 30 degrees x sin(fmod(mode time, 2) x 0.5 turns) (8000B2C4, 8000B080).
  if (!f.obi) f.obi = AICreatureByName("AI_ObiWan", false);
  if (Creature* c = f.obi) {
    c->pos[0] = 112.76f, c->pos[1] = 0.75f, c->pos[2] = -10.5f;
    const double m = std::fmod(double(g_mode_time), 2.0);  // 8000B2C4
    const int a = int(float(m * 0.5) * 65536.0f);
    const int d = int(float(double(NuSin(std::uint32_t(a))) * 30.0) * 182.04445f);
    c->ry = std::uint16_t(std::int16_t(d) - 0x4000);
  }
  // "Fac_ObiRestraintLoop" at (112.77, 0.99, -10.52) (DAT_801A2648..50) every frame until all four records are done
  // (+0x20 bit 0).
  if (f.done != -1) {
    static const float kAt[3] = {112.77f, 0.99f, -10.52f};
    sound_at("Fac_ObiRestraintLoop", kAt);
    f.done = 0;
    for (int r : f.prison)
      if (const ForceObj* o = obj(r); o && (o->flags & 1)) ++f.done;  // (the original: no null test)
    if (f.done == 4) {
      f.done = -1;
      if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Factory_G: restraints all done\n");
    }
  }
}

// Factory_D (the buckets). 802DA750.. the specials pot_a, pot_b, pot_a1, pot_a2, pot_a3, pot_a4; DAT_8040B154 the
// sounds played (cleared at the start); DAT_804092E4..E7 pot_a3's / a4's re-arm latches (1 at boot, never reset).
struct FactoryDRec {
  NuSpecial a, b, a1, a2, a3, a4;
  std::uint32_t bits = 0;
};
FactoryDRec g_factory_d;
std::uint8_t g_fd_latch[4] = {1, 1, 1, 1};  // DAT_804092E4..E7

// 800CDDC4 (+0x18).
void factory_d_start() {
  g_factory_d = FactoryDRec{};
  if (const LevelWorld* w = CurrentWorld()) {
    NuGScn* scn = w->scene.get();
    NuSpecialFind(scn, &g_factory_d.a, "pot_a", 1);
    NuSpecialFind(scn, &g_factory_d.b, "pot_b", 1);
    NuSpecialFind(scn, &g_factory_d.a1, "pot_a1", 1);
    NuSpecialFind(scn, &g_factory_d.a2, "pot_a2", 1);
    NuSpecialFind(scn, &g_factory_d.a3, "pot_a3", 1);
    NuSpecialFind(scn, &g_factory_d.a4, "pot_a4", 1);
  }
}

// 800C169C (+0x20): each bucket's sounds by its animation frame. (The original reads the animation records without
// a null test where noted; here a missing one skips.)
void factory_d_update() {
  FactoryDRec& f = g_factory_d;
  std::uint32_t& bits = f.bits;
  float at[3];
  auto play = [&](const NuSpecial& sp, const char* name) {
    if (special_pos(sp, at)) sound_at(name, at);
  };
  // pot_a: past frame 64 (DAT_801A2718) while animating, "Fac_BucketGearUD" once (bit 0); then at rest,
  // "Fac_BucketArriveLock" once (bit 1).
  if (!(bits & 1) && NuSpecialExists(&f.a)) {
    const NuInstAnim* a = NuSpecialAnim(f.a);
    const int st = !a || !(a->flags & 0x80000000u) ? 0 : 64.0f <= a->time ? 2 : 1;
    if (st == 2) bits |= 1, play(f.a, "Fac_BucketGearUD");
  }
  if ((bits & 3) == 1)
    if (const NuInstAnim* a = NuSpecialAnim(f.a); a && !(a->flags & 0x80000000u))  // (no null test)
      bits |= 2, play(f.a, "Fac_BucketArriveLock");
  // pot_b while animating: bits 2..8 re-armed below frame 2 (DAT_801A271C); its sounds by frame (DAT_804092C8..E0):
  // 64 GearUD, 120 ArriveLock, the loop over (145, 258] and [310, 434), 258 Opens, past 434 ArriveLock, 446 GearUD,
  // past 520 ArriveLock.
  if (NuSpecialExists(&f.b))
    if (const NuInstAnim* a = NuSpecialAnim(f.b); a && (a->flags & 0x80000000u)) {  // (no null test)
      if (a->time < 2.0f) bits &= 0xFFFFFE03u;
      if (64.0f <= a->time && !(bits & 4)) bits |= 4, play(f.b, "Fac_BucketGearUD");
      if (!(bits & 8) && 120.0f <= a->time) bits |= 8, play(f.b, "Fac_BucketArriveLock");
      const float t = a->time;
      if ((145.0f < t && t <= 258.0f) || (310.0f <= t && t < 434.0f)) play(f.b, "Fac_BucketLp");
      if (258.0f <= a->time && !(bits & 0x20)) bits |= 0x20, play(f.b, "Fac_BucketOpens");
      if (434.0f < a->time && !(bits & 0x40)) bits |= 0x40, play(f.b, "Fac_BucketArriveLock");
      if (446.0f <= a->time && !(bits & 0x80)) bits |= 0x80, play(f.b, "Fac_BucketGearUD");
      if (520.0f < a->time && !(bits & 0x100)) bits |= 0x100, play(f.b, "Fac_BucketArriveLock");
    }
  // pot_a3 / pot_a4 while animating: "Fac_BucketGearUD" once (bits 9 / 10), re-armed every other frame while the
  // frame is in [1, 2) (a3, DAT_801A2724 / 271C) or [127, 129) (a4, DAT_801A2728 / 272C): as the original's latches.
  auto lifter = [&](const NuSpecial& sp, float lo, float hi, std::uint8_t& now, std::uint8_t& held, std::uint32_t bit) {
    if (!NuSpecialExists(&sp)) return;
    const NuInstAnim* a = NuSpecialAnim(sp);
    if (!a || !(a->flags & 0x80000000u)) return;  // (no null test)
    if (a->time < lo || hi <= a->time || (now = 1, held != 0)) now = 0, held = 0;
    if (now && !held) held = 1, bits &= ~bit;
    if (!(bits & bit)) bits |= bit, play(sp, "Fac_BucketGearUD");
  };
  lifter(f.a3, 1.0f, 2.0f, g_fd_latch[0], g_fd_latch[1], 0x200);
  lifter(f.a4, 127.0f, 129.0f, g_fd_latch[2], g_fd_latch[3], 0x400);
  // pot_a1 / pot_a2 (whatever their state): within (167, 248) (DAT_804092E8 + DAT_801A2730, DAT_804092EC)
  // "Fac_BucketGearUD" once (bits 11 / 12), at pot_a2 for both (as the original); the loop "Fac_BucketLp" over
  // [1, 125) and [248, the animation's end), which re-arms the bit.
  auto carrier = [&](const NuSpecial& sp, std::uint32_t bit) {
    if (!NuSpecialExists(&sp)) return;
    const NuInstAnim* a = NuSpecialAnim(sp);
    if (!a) return;  // (no null test)
    const float end = special_anim_end(sp, *a);
    if (125.0f + 42.0f < a->time && a->time < 248.0f && !(bits & bit)) bits |= bit, play(f.a2, "Fac_BucketGearUD");
    const float t = a->time;
    if ((1.0f <= t && t < 125.0f) || (248.0f <= t && t < end)) bits &= ~bit, play(sp, "Fac_BucketLp");
  };
  carrier(f.a1, 0x800);
  carrier(f.a2, 0x1000);
}

// Negotiations_A. DAT_803EAEC4..F0 the force records handle_lod4, 29, 11, 31, 17, 33 (group 0) and 36, 35, 38, 37,
// 40, 39 (group 1), coin_door; DAT_8040B154 bit 0 the door's sound played; DAT_80409208 / 09 its latches (never reset).
struct NegARec {
  int handle[12];
  int door = -1;
  std::uint32_t bits = 0;
};
NegARec g_neg_a;
bool g_nega_now = false, g_nega_in = false;  // DAT_80409208 / 80409209

// 800BB950 (+0x18). Minicut 5 already played in this area (803EACC9) and in the level (8011EBF4(world, 5)): its
// instance put at its end (8003B118).
void neg_a_start() {
  static const char* const kNames[12] = {"handle_lod4",  "handle_lod29", "handle_lod11", "handle_lod31",
                                         "handle_lod17", "handle_lod33", "handle_lod36", "handle_lod35",
                                         "handle_lod38", "handle_lod37", "handle_lod40", "handle_lod39"};
  for (int i = 0; i < 12; ++i) g_neg_a.handle[i] = ForceFind(kNames[i]);
  g_neg_a.door = ForceFind("coin_door");
  g_neg_a.bits = 1;
  if (MinicutPlayed(5))
    if (NuGCutInstance* in = MinicutInstance(5)) NuGCutFinish(*in);
  if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Negotiations_A start: coin_door %d\n", g_neg_a.door);
}

// 800BBAE4 (+0x20). Each group of six handles all used (+0x20 & 0x101): each completed (801268CC); with no delay
// (DAT_801A1BC8 = 0) at once pick-up flag 0 / 1 (803EAF84 / 85) set and those minikits shown (8013F0AC). The coin door
// as Cruiser_G's: "NegA_CoinMDoorUp" (at the animation record's +0x30) once each time its frame enters [35, 36)
// (DAT_80409204, DAT_801A1BCC).
void neg_a_update() {
  std::vector<ForceObj>& objs = ForceObjects();
  auto obj = [&](int r) -> ForceObj* { return r >= 0 && std::size_t(r) < objs.size() ? &objs[std::size_t(r)] : nullptr; };
  for (int g = 0; g < 2; ++g) {
    if (PickupFlag(g)) continue;
    bool done = false;
    if (g_end[g] == 0) {
      bool all = true;
      for (int k = 0; k < 6; ++k)
        if (const ForceObj* o = obj(g_neg_a.handle[6 * g + k]); !o || !(o->flags & 0x101)) all = false;
      if (all) {
        for (int k = 0; k < 6; ++k) ForceComplete(g_neg_a.handle[6 * g + k]);
        g_end[g] = 2, done = true;  // (0 <= 0)
      }
    } else if (g_end[g] == 1) {
      g_end_time += g_frame_dt;
      if (0.0f <= g_end_time) g_end[g] = 2, done = true;
    }
    if (done) {
      PickupFlagSet(g);
      PickupsAppear(g);
      if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Negotiations_A: handles %d used, minikits shown\n", g);
    }
  }
  const ForceObj* d = obj(g_neg_a.door);
  if (!d) return;
  const NuInstAnim* a = NuSpecialAnim(d->sp);
  if (!a || !(a->flags & 0x80000000u)) return;  // (the original reads a null record's +0x50)
  const float t = a->time;
  if (35.0f <= t && t < 36.0f && !g_nega_in) {
    g_nega_now = g_nega_in = true;
  } else {
    if (t < 35.0f) g_nega_in = false;
    g_nega_now = false;
  }
  if (g_nega_now) g_neg_a.bits &= ~1u;
  if (!(g_neg_a.bits & 1u)) {
    g_neg_a.bits |= 1u;
    sound_at("NegA_CoinMDoorUp", a->mtx[3]);
  }
}

// Factory_B's bonus game (minigame.c 8014C728..8014D01C). Three juice valves (obstacles red_juice / yellow_juice /
// blue_juice, 80407178); opening two mixes them (their pipe animations: specials red, yellow, blue, orange1, green1,
// purple at 8040710C, the mix = 3 orange (red + yellow), 4 green (yellow + blue), 5 purple (red + blue)). The wanted
// colour (DAT_8040B2AC, 3..5) shows as its button (but_orange / but_green / but_purple, 80407154). Three right in a
// row (DAT_8040B2BC) light the off_* lights (green_light_on2 drawn at them) and raise the force record mini_tube.
struct MixGame {
  NuSpecial line[6];             // 8040710C
  NuSpecial button[3];           // 80407154
  NuSpecial green;               // 80407184
  NuSpecial off[3];              // 80407190
  int valve[3] = {-1, -1, -1};   // 80407178 (obstacle indices)
  int hist[3] = {0, 0, 0};       // 80407100 (only [0] is ever set: the first target; -1 after a miss)
  int tube = -1;                 // DAT_8040B2B0
  int target = 3;                // DAT_8040B2AC
  int prev = 0;                  // DAT_8040A800
  int first = -1, second = -1;   // DAT_8040A804 / 808: the valves opened
  int v1 = -1, v2 = -1;          // DAT_8040B2D0 / D4
  int line_on = 0;               // DAT_8040B2C4: the mix's line special
  bool armed = false;            // DAT_8040A80C: valves taken, waiting for both to lock
  bool running = false;          // DAT_8040B2CC
  bool back = false;             // DAT_8040B2C0: draining back
  bool cycle_done = false;       // DAT_8040B2B8
  bool won = false;              // DAT_8040B2B4
  bool tube_sound = false;       // DAT_80409C8C
  int right = 0;                 // DAT_8040B2BC
};
MixGame g_mix;
float g_mix_speed = 0.0f;  // DAT_80409C78 (eased toward +-1, DAT_80409C7C, at 2.5 a second, 80409C80)
float g_mix_wait = 0.0f;   // DAT_80409C88 (1 s at the end of a pour, 80409C84)
// DAT_8040B19C: the AI message ConveyorStopped.
float* g_conveyor_msg = nullptr;

int mix_of(int a, int b) {
  if ((a == 0 && b == 1) || (a == 1 && b == 0)) return 3;
  if ((a == 2 && b == 1) || (a == 1 && b == 2)) return 4;
  if ((a == 0 && b == 2) || (a == 2 && b == 0)) return 5;
  return -1;
}

Obstacle* mix_valve(int i) {
  std::vector<Obstacle>& v = Obstacles();
  return i >= 0 && std::size_t(i) < v.size() ? &v[std::size_t(i)] : nullptr;
}

// 8014D01C(i): only button i shown (i < 3).
void mix_button(unsigned i) {
  if (2 < i) return;
  for (NuSpecial& b : g_mix.button)
    if (NuSpecialExists(&b)) NuSpecialSetVisible(b, 0);
  if (NuSpecialExists(&g_mix.button[i])) NuSpecialSetVisible(g_mix.button[i], 1);
}

// 8014C728(world): the level start.
void mix_start() {
  g_mix = MixGame{};
  g_mix.target = int(GameRand()) / 0x5556 + 3;  // 800B9ED4
  g_mix.hist[0] = g_mix.target;
  if (const LevelWorld* w = CurrentWorld()) {
    NuGScn* scn = w->scene.get();
    static const char* const kLines[6] = {"red", "yellow", "blue", "orange1", "green1", "purple"};  // 801E1924
    static const char* const kButtons[3] = {"but_orange", "but_green", "but_purple"};             // 801E1948
    static const char* const kOff[3] = {"off_purple", "off_green", "off_orange"};                  // 801E1954
    for (int i = 0; i < 6; ++i) NuSpecialFind(scn, &g_mix.line[i], kLines[i], 1);
    for (int i = 0; i < 3; ++i) NuSpecialFind(scn, &g_mix.button[i], kButtons[i], 1);
    mix_button(unsigned(g_mix.target - 3));
    static const char* const kValves[3] = {"red_juice", "yellow_juice", "blue_juice"};  // 801E193C
    for (int i = 0; i < 3; ++i) g_mix.valve[i] = ObstacleIndex(kValves[i]);  // 80108E6C
    g_mix.tube = ForceFind("mini_tube");
    NuSpecialFind(scn, &g_mix.green, "green_light_on2", 1);
    for (int i = 0; i < 3; ++i) NuSpecialFind(scn, &g_mix.off[i], kOff[i], 1);
  }
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Factory_B start: target %d, valves %d %d %d, mini_tube %d\n", g_mix.target,
                 g_mix.valve[0], g_mix.valve[1], g_mix.valve[2], g_mix.tube);
}

// Eased toward want at 2.5 a second; the line's rate = its load rate (+0x54) x that.
void mix_pour(NuInstAnim& a, float want) {
  const float dt = g_frame_dt;
  if (want < g_mix_speed) {
    g_mix_speed -= dt * 2.5f;
    if (g_mix_speed < want) g_mix_speed = want;
  } else if (g_mix_speed < want) {
    g_mix_speed += dt * 2.5f;
    if (want < g_mix_speed) g_mix_speed = want;
  }
  a.rate = a.rate0 * g_mix_speed;
}

// 8014C8B0: the mix's line pours to its end, waits 1 s, drains back to frame 1 (then the cycle is done).
void mix_line() {
  if (0.0f < g_mix_wait) {
    g_mix_wait -= g_frame_dt;
    if (g_mix_wait <= 0.0f) g_mix.back = true;
    return;
  }
  if (g_mix.line_on < 0 || 5 < g_mix.line_on) return;  // (the original indexes -1)
  const NuSpecial& sp = g_mix.line[g_mix.line_on];
  NuInstAnim* a = NuSpecialAnim(sp);  // DAT_8040B2C8
  if (!a) return;
  if (g_mix.back) {
    if (!(a->flags & 0x80000000u) && a->time <= 1.0f) {
      g_mix_speed = 0.0f;
      g_mix.cycle_done = true;
      g_mix.running = false;
      return;
    }
    if (a->time <= 0.0f) return;
    a->flags |= 0x80000000u;
    mix_pour(*a, -1.0f);
    return;
  }
  if (!(a->flags & 0x80000000u) && 1.0f < a->time) {
    g_mix_speed = 0.0f;
    g_mix_wait = 1.0f;
    return;
  }
  // (The length read through the target colour's special: the same scene.)
  if (special_anim_end(g_mix.line[std::size_t(g_mix.target) % 6], *a) <= a->time) return;
  a->flags |= 0x80000000u;
  mix_pour(*a, 1.0f);
  g_mix.cycle_done = false;
}

// 8014CAE8 (level 0x42 only).
void mix_update() {
  if (CurrentLevelId() != 0x42) return;
  MixGame& m = g_mix;
  if (!m.won) {
    if (!m.running) {
      if (!m.armed) {
        auto open = [](int i) { const Obstacle* o = mix_valve(g_mix.valve[i]); return o && (o->flags & 0x1000); };
        m.first = -1;
        for (int i = 0; i < 3; ++i)
          if (open(i)) {
            m.first = i;
            break;
          }
        if (m.first == -1) {
          m.second = -1;
        } else {
          m.v1 = m.valve[m.first];
          m.second = -1;
          for (int j = 0; j < 3; ++j)
            if (m.valve[j] != m.v1 && open(j)) {
              m.second = j;
              break;
            }
          if (m.second != -1) {
            m.v2 = m.valve[m.second];
            m.running = true;
            m.back = false;
            m.cycle_done = false;
            m.line_on = mix_of(m.first, m.second);
            // Both valves closed (80106CD8(0, o): its f1, the caller's leftover, is taken as 0) and locked
            // (80108710(0, o): +0x18 |= 8).
            ObstacleClose(mix_valve(m.v1), 0.0f);
            ObstacleClose(mix_valve(m.v2), 0.0f);
            if (Obstacle* o = mix_valve(m.v1)) o->flags |= 8u;
            if (Obstacle* o = mix_valve(m.v2)) o->flags |= 8u;
            m.armed = true;
            if (LevelCallbacksTrace())
              std::fprintf(stderr, "[level cb] Factory_B: valves %d + %d -> mix %d (wanted %d)\n", m.first, m.second,
                           m.line_on, m.target);
          }
        }
      } else {
        const Obstacle* a = mix_valve(m.v1);
        const Obstacle* b = mix_valve(m.v2);
        if (a && b && (a->flags & 8) && (b->flags & 8)) m.armed = m.running;
      }
    } else {
      mix_line();
      if (m.cycle_done) {
        if (mix_of(m.first, m.second) != m.target) {
          m.right = 0;
          for (int& h : m.hist) h = -1;  // 80155D54(80407100, 0xFF, 0xC)
        } else {
          float at[3];
          if (special_pos(m.button[0], at)) sound_at("Fac_BonusBeep", at);  // (at but_orange, whatever the colour)
          if (++m.right == 3) m.won = true;
        }
        if (LevelCallbacksTrace())
          std::fprintf(stderr, "[level cb] Factory_B: mix %s, %d right\n", m.right ? "right" : "wrong", m.right);
        m.first = -1;
        g_mix_wait = 0.0f;  // (DAT_801AFC4C)
        m.running = false;
        m.prev = m.target;
        m.second = -1;
        m.cycle_done = false;
        do {
          m.target = int(GameRand()) / 0x5556 + 3;
          for (int i = 0; i < m.right && i < 3; ++i)
            if (m.target == m.hist[i]) m.target = m.prev;
        } while (m.target == m.prev);
        mix_button(unsigned(m.target - 3));
        if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Factory_B: next target %d\n", m.target);
      }
    }
    if (!m.won) return;
  }
  // Won: mini_tube made used (+0x20 |= 0x2042) and held (80125108); "Fac_BonusCylUp" once.
  std::vector<ForceObj>& objs = ForceObjects();
  if (m.tube < 0 || std::size_t(m.tube) >= objs.size()) return;  // (no test in the original)
  ForceObj& r = objs[std::size_t(m.tube)];
  if (r.flags & 0x100) return;
  r.flags |= 0x2042;
  ForceHold(m.tube);
  if (LevelCallbacksTrace() && !m.tube_sound) std::fprintf(stderr, "[level cb] Factory_B: won, mini_tube used\n");
  if (!m.tube_sound) {
    m.tube_sound = true;
    float at[3];
    if (special_pos(r.sp, at)) sound_at("Fac_BonusCylUp", at);
  }
}

// 8014CFA4 (the level draw): green_light_on2 drawn at each of the first `right` off lights.
void mix_draw() {
  for (int i = 0; i < g_mix.right && i < 3; ++i)
    if (NuSpecialExists(&g_mix.off[i])) {
      float mtx[4][4];
      NuSpecialMatrix(g_mix.off[i], mtx);
      NuSpecialDraw(g_mix.green, mtx);
    }
}

// Factory_B: 800CDB98 (+0x18) = 8014C728; 800CDBBC (+0x1C) = 8014CF8C (the game's flags cleared) and the message
// ConveyorStopped; 800CDBF8 (+0x20) = 8014CAE8, "FacB_BeltLp" (no position) unless the conveyor is stopped, and
// ConveyorStopped = 1 when stopped, else 0 (DAT_801A4ED4 / ED8); 800CDC64 (+0x28) = 8014CFA4.
void factory_b_mode() {
  g_mix.right = 0;
  g_mix.cycle_done = false;
  g_mix.armed = false;
  g_mix.running = false;
  g_conveyor_msg = AIMessageValue("ConveyorStopped");
}
void factory_b_update() {
  mix_update();
  const int st = ConveyorState();
  if (st != 2) sound_at("FacB_BeltLp", nullptr);
  if (g_conveyor_msg) *g_conveyor_msg = st == 2 ? 1.0f : 0.0f;
}

// Cruiser_D (0x5B), the lift chase. 802E0BB0 the special "lift" (801A2B40), DAT_8040A6A0 its animation record,
// DAT_8040A694 its terrain platform (800135B0 -> 8005A5F8), DAT_803EAE44 the obstacle r2_lift (80108E6C),
// DAT_8040A698 / 8040A69C the indices of levels 0x5B / 0x5C (Cruiser_E) in the area's list (never reset),
// DAT_80409334 the lift's time (1.0 at boot), DAT_80409338 its direction (1 at boot; -1 once r2_lift opened),
// DAT_8040A690 the message LiftChase, DAT_80409330 the chase flag (read by 800D3054).
struct LiftChase {
  NuSpecial lift;
  NuInstAnim* anim = nullptr;
  int platform = -1;
  int obstacle = -1;
  int idx_5b = 0, idx_5c = 0;
  float saved = 1.0f;
  int dir = 1;
  float* msg = nullptr;
  bool chase = false;
};
LiftChase g_lift;

// 800C48A4 (+0x18).
void cruiser_d_start() {
  LiftChase& l = g_lift;
  const LevelWorld* w = CurrentWorld();
  if (!w) return;
  // World +0x1AC: the area record's level list (+0x00, count +0x3A); the port's copy of 801DC074 (AreaLevels).
  if (const std::int16_t* list = AreaLevels(w->area))
    for (int i = 0; list[i] != -1; ++i) {
      if (list[i] == 0x5B) l.idx_5b = i;
      if (list[i] == 0x5C) l.idx_5c = i;
    }
  l.anim = nullptr;
  if (NuSpecialFind(w->scene.get(), &l.lift, "lift", 1)) {  // 80012D00
    l.anim = NuSpecialAnim(l.lift);                           // 8001384C
    l.platform = TerrainPlatformOfId(NuSpecialPlatform(l.lift));
  }
  l.obstacle = ObstacleIndex("r2_lift");
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Cruiser_D start: lift %s, platform %d, r2_lift %d, Cruiser_E index %d\n",
                 l.anim ? "animated" : "none", l.platform, l.obstacle, l.idx_5c);
}

// 800C4978 (+0x1C). Cruiser_E visited (its state record +0x1D0 bit 31): the lift where it was left (going back:
// at the kept time, rate -0.1) or up (at its end, still); else it starts from frame 1 at 0.1 (DAT_8040932C).
void cruiser_d_mode() {
  LiftChase& l = g_lift;
  l.msg = AIMessageValue("LiftChase");
  if (NuSpecialExists(&l.lift) && l.anim) {
    NuInstAnim& a = *l.anim;
    if (LevelStateVisited(l.idx_5c)) {
      if (l.dir < 0) {
        a.rate = -0.1f;
        a.flags |= 0x80000000u;
        a.time = l.saved;
      } else {
        a.flags &= 0x7FFFFFFFu;
        a.time = special_anim_end(l.lift, a);
        a.rate = 0.1f;
      }
    } else {
      a.time = 1.0f;  // DAT_801A2B54
      l.saved = 1.0f;
      l.dir = 1;
      a.flags |= 0x80000000u;
      a.rate = 0.1f;
    }
    if (LevelCallbacksTrace())
      std::fprintf(stderr, "[level cb] Cruiser_D mode: Cruiser_E %s, lift time %.1f rate %.2f %s\n",
                   LevelStateVisited(l.idx_5c) ? "visited" : "not visited", a.time, a.rate,
                   (a.flags & 0x80000000u) ? "playing" : "still");
  }
  l.chase = false;
}

// 800C4A8C (+0x20). LiftChase = 0, or 1 while the lift rises; r2_lift opened sends it back down (rate -0.1). While
// it moves, every live player on its platform or past it (centre Z (+0x98) above the special's Z) dies (800D3054(c,
// 2)), and "Cru_HugeWallMoveLp" plays at it.
void cruiser_d_update() {
  LiftChase& l = g_lift;
  l.chase = false;
  if (!NuSpecialExists(&l.lift) || !l.anim || !l.msg) return;
  NuInstAnim& a = *l.anim;
  *l.msg = 0.0f;  // (DAT_801A2B6C)
  if (0 <= l.dir) {
    const std::vector<Obstacle>& os = Obstacles();
    if (l.obstacle >= 0 && std::size_t(l.obstacle) < os.size() && (os[std::size_t(l.obstacle)].flags & 0x1000)) {
      l.dir = -1;
      a.rate = -0.1f;
      a.flags |= 0x80000000u;
      if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Cruiser_D: r2_lift open, the lift goes back\n");
    }
  }
  if (a.flags & 0x80000000u) {
    float m[4][4];
    NuSpecialMatrix(l.lift, m);  // 80013380
    if (l.platform != -1) {
      if (0.0f <= float(l.dir)) {
        l.chase = true;
        *l.msg = 1.0f;  // (DAT_801A2B78)
      }
      for (Creature* c : g_players)
        if (c && c->dead == 0 && (c->platform == l.platform || m[3][2] < c->mid[2])) {
          if (LevelCallbacksTrace())
            std::fprintf(stderr, "[level cb] Cruiser_D: a player caught by the lift (platform %d, z %.2f / %.2f)\n",
                         c->platform, c->mid[2], m[3][2]);
          CreatureKill(*c, 2);
        }
    }
    if (a.flags & 0x80000000u) {
      sound_at("Cru_HugeWallMoveLp", m[3]);  // (80013380 again)
    }
  }
  l.saved = a.time;
}

// 800CD6A8 (+0x2C): Maul (800D515C(8, 1, 1)) with his hearts (800D95B8) while ShowHearts is 1 (DAT_801A4ECC).
void maul_2d() {
  if (g_phase != 0 || !g_maul.hearts || *g_maul.hearts != 1.0f) return;
  const Creature* c = CreatureFindType(8, 1, true);
  if (!c) return;
  if (const LevelWorld* w = CurrentWorld()) HudBossDraw(*w, *c);
}

// Kamino_E (Jango Fett). The record 802DA6D8 (0x78 bytes, cleared by KaminoEReset): +0x00..+0x10 the messages
// JangoFight / Slave1CanFire / ResetTurrets / ShowHearts / MiniCutStarted, +0x14 the world +0x70C list entry with '-'
// at +0x11, +0x18 the area "landing_pad" (8008F7A0; both unread here), +0x1C the special "slave1", +0x28 turret1..4,
// +0x38 the turret Slave I shoots at, +0x3C R4_door_20..23, +0x4C Slave I's position, +0x58 / +0x5C its pitch / yaw,
// +0x64 / +0x68 the hover point's x / y turns, +0x6C a timer, +0x70 the bob clock, +0x74 which gun, +0x75 the state,
// +0x76 its terrain platform.
struct JangoRec {
  float* fight = nullptr;
  float* can_fire = nullptr;
  float* reset_turrets = nullptr;
  float* hearts = nullptr;
  float* minicut = nullptr;
  NuSpecial slave1;
  Turret* turret[4] = {};
  Turret* target = nullptr;
  Obstacle* door[4] = {};
  float pos[3] = {};
  int pitch = 0, yaw = 0;
  int turn_x = 0, turn_y = 0;
  float timer = 0.0f;
  float clock = 0.0f;
  std::uint8_t gun = 0;
  std::uint8_t state = 0;
  std::int16_t platform = 0;
};
JangoRec g_jango;
int g_endblock = -1;  // DAT_803EAEC4

constexpr float kSlaveBase[3] = {56.5f, -2.89f, 8.0f};  // 801D64E4
constexpr float kSlaveGuns[2][3] = {{0.2f, -1.1f, 0.9f}, {-0.2f, -1.1f, 0.9f}};  // 801D64F0 / 801D64FC
constexpr float kToAngle = 10430.378f;  // DAT_801A25AC
constexpr float kDeg = 182.04445f;      // DAT_801A2590

// 800CFF84(rate, cur, want) with DAT_80408E9C.
int jturn(float rate, int cur, int want) {
  float f = rate * g_frame_dt;
  if (1.0f < f) f = 1.0f;
  int d = int(std::uint16_t(want)) - int(std::uint16_t(cur));
  if (d > 0x8000) d -= 0x10000;
  else if (d < -0x8000) d += 0x10000;
  return int(float(d) * f + float(std::uint16_t(cur))) & 0xFFFF;
}
// 8000E318 / 8000E498: turned about the matrix's own x / y axis.
void jturn_x(float m[4][4], int a) {
  const double c = NuCos(std::uint32_t(a)), s = NuSin(std::uint32_t(a));
  const float r1[3] = {m[1][0], m[1][1], m[1][2]}, r2[3] = {m[2][0], m[2][1], m[2][2]};
  for (int k = 0; k < 3; ++k) {
    m[2][k] = float(c * double(r2[k]) - double(float(s * double(r1[k]))));
    m[1][k] = float(c * double(r1[k]) + double(float(s * double(r2[k]))));
  }
}
void jturn_y(float m[4][4], int a) {
  const double c = NuCos(std::uint32_t(a)), s = NuSin(std::uint32_t(a));
  const float r0[3] = {m[0][0], m[0][1], m[0][2]}, r2[3] = {m[2][0], m[2][1], m[2][2]};
  for (int k = 0; k < 3; ++k) {
    m[2][k] = float(s * double(r0[k]) + double(float(c * double(r2[k]))));
    m[0][k] = float(c * double(r0[k]) - double(float(s * double(r2[k]))));
  }
}
// (sin(((t / T) x 180 - 90) degrees) + 1) / 2: the eases' 0..1.
float ease(float t, float period) {
  const int a = int(((t / period) * 180.0f - 90.0f) * kDeg);  // DAT_801A2598 / 259C
  return float(double(NuSin(std::uint32_t(a))) + 1.0) * 0.5f;  // 8000B080, DAT_801A2584 / 2594
}

// 800CD928 (Kamino_E +0x18, the level start): DAT_803EAEC4 = the force record "endblock_b08" (8012724C; unread by the
// callbacks).
void kamino_e_start() {
  g_endblock = ForceFind("endblock_b08");
  if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Kamino_E start: endblock_b08 %d\n", g_endblock);
}

// 800C0164 KaminoEReset (+0x1C, the mode start).
void kamino_e_mode() {
  g_jango = JangoRec{};
  const LevelWorld* w = CurrentWorld();
  // (+0x18: 8008F7A0(world +0x2E8, "landing_pad"), the AI area; unread.)
  if (w && NuSpecialFind(w->scene.get(), &g_jango.slave1, "slave1", 1))  // 80012D00(world +0x1C0, .., 1)
    g_jango.platform = std::int16_t(TerrainPlatformOfId(NuSpecialPlatform(g_jango.slave1)));  // 800135B0 -> 8005A5F8
  char name[32];
  for (int i = 0; i < 4; ++i) {
    std::snprintf(name, sizeof name, "turret%d", i + 1);
    g_jango.turret[i] = TurretFind(name);  // 8014085C
    if (!g_jango.turret[i]) std::fprintf(stderr, "KaminoEReset: cannot find turret %s\n", name);
    std::snprintf(name, sizeof name, "R4_door_2%d", i);
    const int d = ObstacleIndex(name);  // 80108E6C
    g_jango.door[i] = d < 0 ? nullptr : &Obstacles()[std::size_t(d)];
    if (!g_jango.door[i]) std::fprintf(stderr, "KaminoEReset: cannot find door : %s\n", name);
  }
  // 8008FA0C(0.0, DAT_80408F58, name, 0) (made and set to 0) / 8008FA44 (found or made).
  for (float** m : {&g_jango.fight, &g_jango.can_fire, &g_jango.reset_turrets}) {
    const char* n = m == &g_jango.fight ? "JangoFight" : m == &g_jango.can_fire ? "Slave1CanFire" : "ResetTurrets";
    *m = AIMessageValue(n);
    if (*m) **m = 0.0f;  // DAT_801A2544
  }
  g_jango.hearts = AIMessageValue("ShowHearts");
  g_jango.minicut = AIMessageValue("MiniCutStarted");
  // (+0x14: the first world +0x70C entry (0x18 bytes at +0x64C) whose +0x11 is '-'; unread.)
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Kamino_E mode start: slave1 %s (platform %d), turrets %d%d%d%d, doors %d%d%d%d\n",
                 g_jango.slave1.inst ? "found" : "none", g_jango.platform, !!g_jango.turret[0], !!g_jango.turret[1],
                 !!g_jango.turret[2], !!g_jango.turret[3], !!g_jango.door[0], !!g_jango.door[1], !!g_jango.door[2],
                 !!g_jango.door[3]);
}

// 800C0438 (ResetTurrets == 1): no target; each turret back to inactive (+0x6E &= ~0xC0, |= 1) with 10 hit points;
// each door closed (80106CD8(0, door)) and +0x18 = 0x18.
void jango_reset_turrets() {
  g_jango.target = nullptr;
  for (int i = 0; i < 4; ++i) {
    if (Turret* t = g_jango.turret[i]) {
      t->flags = std::uint16_t((t->flags & 0xFF3F) | 1);
      t->hp = 10;
    }
    if (Obstacle* d = g_jango.door[i]) {
      ObstacleClose(d, g_frame_dt);
      d->flags = 0x18;
    }
  }
}

// 800C04C4: Slave I. The hover point = (0, 0, 6.5) turned about x by +0x64 and about y by +0x68 from (56.5, -2.89, 8.0),
// bobbing up by 0.2 x (sin(360 t / 3) + 1) / 2 and along z by 0.2 x (sin(360 t / 4) + 1) / 2 (t the clock +0x70).
// MiniCutStarted > 0 shows the ship; from state 1 on "Kam_Slave1EngLp" plays at it. States (+0x75):
// 0 waiting at the start pose (y -2.8, pitch -0x4000, yaw 0, turns (-0xE38, 0x4000)) until JangoFight > 0, which opens
//   the gadget "slave1_debris" (80107A6C(o, 0));
// 1 rises over 4 s (ease) to the hover height; 2 for 4 s pitches level (rate = the time so far), 3 for 4 s yaws to
//   -0x4000 (idem, pitch at 4); 4 over 4 s moves to the hover point, pitch to 0xB60 and yaw to -0x4000 at 4;
// 5 hovers (lerp at 1), aiming at the turret a bolt on it named (+0x38, 800C03BC; its position + 0.5), else with
//   Slave1CanFire == 1 at the nearest player (+0x20C & 0x80080000 both set, no character flag 0x800000; its centre's
//   x / z, floor + 0.1): the hover point's y turn = 0x4000 + 30 degrees x (dz / 2.5, dz = z - 8 held to +-2.5); the
//   aim = target + (0, 1.1, -0.9) in the ship's frame; yaw = atan2(x, z), pitch = atan2(-y, |xz|). Every 0.15 s two
//   bolts (16 / 0.75, kind 3, flags 0x78, end effect 0x34, silent), one per gun alternately, from the gun's point
//   turned about y by atan2(-gun x, the first gun's distance to the target); then "Kam_Slave1BlasterFire". No target:
//   turn 0x4000, yaw -0x4000, pitch 0xB60.
// The ship's matrix = its position turned by yaw, then pitch (8000DC80 / 8000E498 / 8000E318); a found special makes it
// the turrets' target (80140918).
void slave1_update() {
  JangoRec& j = g_jango;
  float best = 3.4028235e+38f;  // DAT_801A2580
  if (j.reset_turrets && *j.reset_turrets == 1.0f) {  // DAT_801A2584
    jango_reset_turrets();
    *j.reset_turrets = 0.0f;
  }
  float m[4][4];
  NuSpecialMatrix(j.slave1, m);  // 800133FC
  float hover[3] = {0.0f, 0.0f, 6.5f};  // DAT_8040925C
  {
    const float c = NuCos(std::uint32_t(j.turn_x)), s = NuSin(std::uint32_t(j.turn_x));  // 8000C844
    const float y = hover[1], z = hover[2];
    hover[1] = float(double(y) * c - double(float(double(z) * s)));
    hover[2] = float(double(y) * s + double(float(double(z) * c)));
    const float c2 = NuCos(std::uint32_t(j.turn_y)), s2 = NuSin(std::uint32_t(j.turn_y));  // 8000C8BC
    const float x = hover[0];
    hover[0] = float(double(x) * c2 + double(float(double(hover[2]) * s2)));
    hover[2] = float(double(hover[2]) * c2 - double(float(double(x) * s2)));
    for (int k = 0; k < 3; ++k) hover[k] += kSlaveBase[k];  // 8000EDD4
  }
  j.clock += g_frame_dt;
  hover[1] = 0.2f * float(double(NuSin(std::uint32_t(int(((j.clock * 360.0f) / 3.0f) * kDeg)))) + 1.0) * 0.5f + hover[1];
  hover[2] = 0.2f * float(double(NuSin(std::uint32_t(int(((j.clock * 360.0f) / 4.0f) * kDeg)))) + 1.0) * 0.5f + hover[2];
  if (j.minicut && 0.0f < *j.minicut) NuSpecialSetVisible(j.slave1, 1);
  if (j.state != 0) sound_at("Kam_Slave1EngLp", j.pos);  // (802DA724: +0x4C)
  int yaw_rate_want = 0;
  float yaw_rate = 0.0f;
  bool yaw_tail = false;
  switch (j.state) {
    case 0:
      if (j.fight && 0.0f < *j.fight) {
        j.state = 1;
        j.timer = 0.0f;
        const int d = ObstacleIndex("slave1_debris");
        if (d >= 0)
          if (const LevelWorld* w = CurrentWorld()) GadgetStart(*w, Obstacles()[std::size_t(d)], 0);  // 80107A6C(o, 0)
      }
      j.pos[2] = kSlaveBase[2];
      j.turn_y = 0x4000;    // DAT_80409264
      j.pos[0] = kSlaveBase[0];
      j.pos[1] = -2.8f;     // DAT_8040927C
      j.pitch = -0x4000;    // DAT_80409280
      j.yaw = 0;            // DAT_80409284
      j.turn_x = -0xE38;    // DAT_80409260
      break;
    case 1: {
      j.timer += g_frame_dt;
      float f;
      if (4.0f <= j.timer) j.state = 2, j.timer = 0.0f, f = 1.0f;  // DAT_80409294
      else f = ease(j.timer, 4.0f);
      j.pos[1] = hover[1] * f + -2.8f * (1.0f - f);
      break;
    }
    case 2:
      j.timer += g_frame_dt;
      if (4.0f <= j.timer) {  // DAT_80409298
        j.pitch = jturn(4.0f, j.pitch, 0);  // (DAT_8040928A)
        j.state = 3;
        j.timer = 0.0f;
      } else {
        j.pitch = jturn(j.timer, j.pitch, 0);  // (the rate is the time so far: f1 still holds it)
      }
      break;
    case 3:
      j.timer += g_frame_dt;
      if (4.0f <= j.timer) {  // DAT_8040929C
        j.yaw = jturn(4.0f, j.yaw, -0x4000);  // DAT_8040928C
        j.state = 4;
        j.timer = 0.0f;
      } else {
        j.yaw = jturn(j.timer, j.yaw, -0x4000);
      }
      j.pitch = jturn(4.0f, j.pitch, 0);
      break;
    case 4: {
      j.timer += g_frame_dt;
      float f;
      if (4.0f <= j.timer) j.state = 5, j.timer = 0.0f, f = 1.0f;
      else f = ease(j.timer, 4.0f);
      j.pos[2] = hover[2] * f + kSlaveBase[2] * (1.0f - f);
      j.pos[0] = hover[0] * f + kSlaveBase[0] * (1.0f - f);
      j.pitch = jturn(4.0f, j.pitch, 0xB60);  // DAT_80409290
      yaw_rate = 4.0f, yaw_rate_want = -0x4000, yaw_tail = true;
      break;
    }
    case 5: {
      bool have = false;
      float tp[3] = {};
      if (!j.target) {
        if (j.can_fire && *j.can_fire == 1.0f) {
          const Creature* near = nullptr;
          for (int i = 0; i < 8; ++i) {
            const Creature* c = g_players[i];
            if (!c || (c->f20c & 0x80080000u) != 0x80080000u || (c->chr && (c->chr->flags() & 0x800000u))) continue;
            float r[3];
            for (int k = 0; k < 3; ++k) r[k] = c->mid[k] - m[3][k];  // 8000CD08
            const float d = r[0] * r[0] + r[1] * r[1] + r[2] * r[2];
            if (d < best) near = c, best = d;
          }
          if (near) {
            have = true;
            tp[0] = near->mid[0];
            tp[1] = near->floor + 0.1f;  // DAT_801A25A0
            tp[2] = near->mid[2];
          }
        }
      } else {
        have = true;
        float tm[4][4];
        NuSpecialMatrix(j.target->sp, tm);  // 80013380(+0x18)
        tp[0] = tm[3][0];
        tp[2] = tm[3][2];
        tp[1] = tm[3][1] + 0.5f;  // DAT_804092B8
      }
      j.turn_x = -0xE38;  // DAT_80409260
      int want_yaw, want_pitch;
      if (have) {
        float dz = tp[2] - kSlaveBase[2];
        float lim = 2.5f;  // DAT_801A25A4
        if (dz <= 2.5f) lim = dz < -2.5f ? -2.5f : dz;
        j.turn_y = 0x4000 + int(30.0f * (lim / 2.5f) * kDeg);  // DAT_804092A0
        const float off[3] = {0.0f, 1.1f, -0.9f};  // (0, -801D64F4, -801D64F8)
        float aim[3];
        for (int k = 0; k < 3; ++k) aim[k] = off[0] * m[0][k] + off[1] * m[1][k] + off[2] * m[2][k] + tp[k];  // 8000C700 + 8000EDD4
        const float d[3] = {aim[0] - j.pos[0], aim[1] - j.pos[1], aim[2] - j.pos[2]};
        want_yaw = int(std::atan2(d[0], d[2]) * kToAngle);
        want_pitch = int(std::atan2(-d[1], std::sqrt(d[0] * d[0] + d[2] * d[2])) * kToAngle);
        j.timer += g_frame_dt;
        if (0.15f < j.timer) {  // DAT_80409274
          j.timer = 0.0f;
          float muzzle[3] = {};
          float dist = 0.0f;
          for (int shot = 0; shot < 2; ++shot) {  // (DAT_80409278 = 1: two)
            float b[4][4];
            std::memcpy(b, m, sizeof b);
            const float* g = kSlaveGuns[j.gun];
            for (int k = 0; k < 3; ++k) muzzle[k] = g[0] * m[0][k] + g[1] * m[1][k] + g[2] * m[2][k] + m[3][k];  // 8000ED80
            if (shot == 0) {
              const float e[3] = {muzzle[0] - tp[0], muzzle[1] - tp[1], muzzle[2] - tp[2]};
              dist = std::sqrt(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);  // 8000CCA4
            }
            jturn_y(b, int(std::atan2(-g[0], dist) * kToAngle));
            BlastNextSilent();  // DAT_804091D8 = 1
            const int slot = BlastSpawn(16.0f, 0.75f, 0.0f, 0.0f, nullptr, muzzle, b, 3, 0x78);  // 8040926C / 70 / 68
            if (slot != -1) BlastSetEffect(slot, 0x34);
            j.gun = j.gun == 0;
          }
          sound_at("Kam_Slave1BlasterFire", muzzle);
          if (LevelCallbacksTrace())
            std::fprintf(stderr, "[level cb] Slave I fires at (%.2f %.2f %.2f)%s\n", tp[0], tp[1], tp[2], j.target ? " (a turret)" : "");
        }
      } else {
        j.turn_y = 0x4000;
        want_yaw = -0x4000;
        want_pitch = 0xB60;
      }
      float k = 1.0f * g_frame_dt;  // 8010388C(DAT_804092A4, ..): toward the hover point
      if (1.0f < k) k = 1.0f;     // (DAT_801A9A0C)
      for (int i = 0; i < 3; ++i) j.pos[i] = (hover[i] - j.pos[i]) * k + j.pos[i];
      j.pitch = jturn(1.0f, j.pitch, want_pitch);
      yaw_rate = 1.0f, yaw_rate_want = want_yaw, yaw_tail = true;
      break;
    }
    default:
      break;
  }
  if (yaw_tail) j.yaw = jturn(yaw_rate, j.yaw, yaw_rate_want);
  // LAB_800C0E44
  float n[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {j.pos[0], j.pos[1], j.pos[2], 1}};  // 8000DC80
  jturn_y(n, j.yaw);
  jturn_x(n, j.pitch);
  NuSpecialSetMatrix(j.slave1, n);
  if (NuSpecialExists(&j.slave1)) TurretsTarget(n[3]);  // 800130F4, 80140918
  if (LevelCallbacksTrace()) {
    static int last = -1;
    if (j.state != last)
      std::fprintf(stderr, "[level cb] Slave I state %d at (%.2f %.2f %.2f)\n", j.state, j.pos[0], j.pos[1], j.pos[2]);
    last = j.state;
  }
}

// 800C0EC0 (Kamino_E +0x20, every frame): in free play (not ported) 800BB3FC(0, 7, 0). Else when Jango (type 7) is
// down, after DAT_801A25B0 (0) seconds, the level ends: DAT_80408F2C = 1, the next level 0x3B. JangoFight still 0
// (not in free play) once minicut 0x2D has played (DAT_803EACF1): JangoFight = 1. Then Slave I (800C04C4); its turret
// target dropped once disabled or destroyed (+0x6E & 0xC0); each inactive turret (not disabled / destroyed) whose
// R4 door is open (+0x18 & 0x1000) made active.
void kamino_e_update() {
  const float delay = 0.0f;  // DAT_801A25B0
  bool done = false;
  if (g_end[0] == 0) {
    if (boss_down(7)) {
      if (delay <= 0.0f) g_end[0] = 2, done = true;
      else g_end[0] = 1;
    }
  } else if (g_end[0] == 1) {
    g_end_time += g_frame_dt;
    if (delay <= g_end_time) g_end[0] = 2, done = true;
  }
  if (done) level_done(0x3B);  // (DAT_80408F2C = 1)
  // LSW_JANGO_FIGHT=<s> (test hook, not in the original): minicut 0x2D counts as played after <s> seconds of level time.
  static const char* force = std::getenv("LSW_JANGO_FIGHT");
  static float force_t = 0.0f;
  bool cut = minicut_played(0x2D);
  if (force && !cut) cut = (force_t += g_frame_dt) >= float(std::atof(force));
  if (g_jango.fight && *g_jango.fight == 0.0f && cut) *g_jango.fight = 1.0f;  // DAT_801A25B4
  slave1_update();
  if (g_jango.target && (g_jango.target->flags & 0xC0)) g_jango.target = nullptr;
  for (int i = 0; i < 4; ++i) {
    Turret* t = g_jango.turret[i];
    const Obstacle* d = g_jango.door[i];
    if (!t || !d) continue;
    if (!(t->flags & 0xC0) && (t->flags & 1) && (d->flags & 0x1000)) {
      t->flags &= 0xFFFE;
      if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Kamino_E: %s active (its door open)\n", t->name);
    }
  }
}

// 800CD980 (+0x2C): Jango (800D515C(7, 1, 1)) with his hearts (800D95B8) while ShowHearts is 1 (DAT_801A4ED0).
void kamino_e_2d() {
  if (g_phase != 0 || !g_jango.hearts || *g_jango.hearts != 1.0f) return;
  const Creature* c = CreatureFindType(7, 1, true);
  if (!c) return;
  if (const LevelWorld* w = CurrentWorld()) HudBossDraw(*w, *c);
}

}  // namespace

// 800C03BC (from 800B5F34 on level 0x39, a bolt on a platform with no turret or Force record): on Slave I's platform
// (+0x76) the first turret neither disabled, destroyed nor inactive becomes its target (+0x38) when it has none.
bool CruiserDLiftChase() { return g_lift.chase; }  // DAT_80409330

bool KaminoEBoltOnPlatform(int platform) {
  if (platform != g_jango.platform) return false;
  for (int i = 0; i < 4; ++i) {
    Turret* t = g_jango.turret[i];
    if (!t || !g_jango.door[i]) continue;
    if (!(t->flags & 0xC0) && !(t->flags & 1) && !g_jango.target) g_jango.target = t;
  }
  return true;
}

bool LevelCallbacksTrace() {
  static const bool t = std::getenv("LSW_TRACE_LEVEL_CB") != nullptr;
  return t;
}

void LevelCallbacks2DPhase(int phase) { g_phase = phase; }

namespace {

// ---- Dexter's Diner (Map_E, level 0x7B) ----
// The block at 803ED35C (0xB0 bytes), cleared and filled by 800C6FB8 (from the level start 800C7DB4). Original
// pointers are indices here (-1 none; the creatures' +0x39C locators are indices too).
struct Diner {
  int area[5] = {-1, -1, -1, -1, -1};  // 803ED35C: the rooms' areas (8008F7A0 by the names 801D68B8)
  int path[5] = {-1, -1, -1, -1, -1};  // 803ED370: the rooms' paths (8008F820)
  int door[5][2] = {{-1, -1}, {-1, -1}, {-1, -1}, {-1, -1}, {-1, -1}};  // 803ED384: "<room>_0" / "<room>_1"
  int room = -1;                       // 803ED3AC (short; 0xFFFF until 800C78EC finds one)
  int customers = 0;                   // 803ED3AE (short)
  int tables = 0;                      // 803ED3B0 (short)
  int counters = 0;                    // 803ED3B2 (short)
  float timer = 0.0f;                  // 803ED3B4
  Creature* server = nullptr;          // 803ED3B8 (Dexter)
  Creature* waitress = nullptr;        // 803ED3BC
  Creature* customer = nullptr;        // 803ED3C0 (being served)
  float* area_msg = nullptr;           // 803ED3C4 (the message "Area")
  float* serving_msg = nullptr;        // 803ED3C8 ("ServingCustomer")
  int counter_a[4] = {-1, -1, -1, -1};  // 803ED3CC
  int counter_b[4] = {-1, -1, -1, -1};  // 803ED3DC
  int table[8] = {-1, -1, -1, -1, -1, -1, -1, -1};  // 803ED3EC
};
Diner g_diner;
const char* const kRooms[5] = {"MAINROOM", "EPISODE_1", "EPISODE_2", "EPISODE_3", "OUTSIDE"};  // 801D68B8
const int kRoomCustomers[5] = {4, 4, 4, 4, 9};                                                  // 801D68CC

bool diner_ieq(const char* a, const char* b) {  // 80007DA4
  for (;; ++a, ++b) {
    const int x = std::tolower(static_cast<unsigned char>(*a)), y = std::tolower(static_cast<unsigned char>(*b));
    if (x != y) return false;
    if (!x) return true;
  }
}
const char* diner_istrstr(const char* a, const char* b) {  // 80007CA8: case-insensitive strstr (none in "")
  if (!*a) return nullptr;
  for (; *a; ++a) {
    std::size_t k = 0;
    while (b[k] && std::toupper(static_cast<unsigned char>(a[k])) == std::toupper(static_cast<unsigned char>(b[k]))) ++k;
    if (!b[k]) return a;
  }
  return nullptr;
}
int diner_area(const AiSys* s, const char* n) {  // 8008F7A0
  for (std::size_t i = 0; s && i < s->areas.size(); ++i)
    if (diner_ieq(s->areas[i].name.c_str(), n)) return int(i);
  return -1;
}
int diner_path(const AiSys* s, const char* n) {  // 8008F820
  for (std::size_t i = 0; s && i < s->paths.size(); ++i)
    if (diner_ieq(s->paths[i].name.c_str(), n)) return int(i);
  return -1;
}
int diner_locator(const AiSys* s, const char* n) {  // 8008F720
  for (std::size_t i = 0; s && i < s->locators.size(); ++i)
    if (diner_ieq(s->locators[i].name.c_str(), n)) return int(i);
  return -1;
}
const char* diner_locator_name(const AiSys* s, int i) {
  return s && 0 <= i && i < int(s->locators.size()) ? s->locators[std::size_t(i)].name.c_str() : nullptr;
}

// 800C6FB8: the block cleared; per room its area, path and two door locators "%s_%d"; Room = 0xFFFF; the messages
// "Area" and "ServingCustomer" set to 0 (8008FA0C, kept); counter pairs CounterA_%d / CounterB_%d (up to 4, until
// one is missing); no tables yet.
void diner_init() {
  AiSys* s = AISys();
  g_diner = Diner{};
  for (int r = 0; r < 5; ++r) {
    g_diner.area[r] = diner_area(s, kRooms[r]);
    g_diner.path[r] = diner_path(s, kRooms[r]);
    for (int k = 0; k < 2; ++k) {
      char n[32];
      std::snprintf(n, sizeof n, "%s_%d", kRooms[r], k);
      g_diner.door[r][k] = diner_locator(s, n);
    }
  }
  g_diner.room = -1;
  g_diner.area_msg = AIMessageValue("Area");
  if (g_diner.area_msg) *g_diner.area_msg = 0.0f;  // DAT_801A2F74
  g_diner.serving_msg = AIMessageValue("ServingCustomer");
  if (g_diner.serving_msg) *g_diner.serving_msg = 0.0f;
  for (int i = 0; i < 4; ++i) {
    char n[32];
    std::snprintf(n, sizeof n, "CounterA_%d", i);
    g_diner.counter_a[i] = diner_locator(s, n);
    std::snprintf(n, sizeof n, "CounterB_%d", i);
    g_diner.counter_b[i] = diner_locator(s, n);
    if (g_diner.counter_a[i] < 0 || g_diner.counter_b[i] < 0) break;
    ++g_diner.counters;
  }
  g_diner.tables = 0;
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] diner: areas %d %d %d %d %d, paths %d %d %d %d %d, %d counter pairs\n",
                 g_diner.area[0], g_diner.area[1], g_diner.area[2], g_diner.area[3], g_diner.area[4], g_diner.path[0],
                 g_diner.path[1], g_diner.path[2], g_diner.path[3], g_diner.path[4], g_diner.counters);
}

// 800C88E0's first part: during the New Game intro (DAT_80409118, New Game) the text 803DEE64 (GameText(0x37)) at the
// middle of the two sign lines ((DAT_80409380 + DAT_80409388) x 0.5), scale 0.8, width 1.7, in the sign colour; its
// alpha by the intro clock T (DAT_8040911C): 0 before 2 s, 2(T - 2) to 2.5 s, 1 to 7.5 s, 1 - 2(T - 7.5) to 8 s, then 0
// (801A30A4..B8); drawn x 128 when above 0.
void map_intro_text() {
  if (!MapIntroActive()) return;
  const float t = MapIntroTime();
  float a;
  if (t < 2.0f || 8.0f <= t) a = 0.0f;
  else if (t < 2.5f) a = (t - 2.0f) + (t - 2.0f);
  else if (t < 7.5f) a = 1.0f;
  else a = 1.0f - ((t - 7.5f) + (t - 7.5f));
  if (0.0f < a)
    GameTextDrawLines(0.0f, (-0.595f + -0.745f) * 0.5f, 1.0f, 0.8f, 0.8f, 1.7f, GameText(0x37), 0, 0xFF, 0xBF, 0, 1,
                      int(double(a) * 128.0));
}

// 800C7DB4 (Map_E +0x18, the level start): per area the doors (80108E6C), the lock specials and the minikit camera
// spline (+0x28 "mini_cam_<e>_<c>" -> +0x64, 800138D4: HubDoorsStart), the episode doors and locks, 800CC6C4, 801474EC,
// 800E1F88, 800E1564, DAT_8040B0C8 = 3.0 (DAT_801A3078), 800C6FB8, then the window fade specials.
void diner_start() {
  // Test hook (not in the original): LSW_MAP_E_INTRO=1 starts the New Game intro as New Game does (a --level boot skips
  // the front end).
  if (std::getenv("LSW_MAP_E_INTRO")) MapIntroStart();
  if (const LevelWorld* w = CurrentWorld()) {
    HubDoorsStart(*w);  // the doors (80108E6C), 800CC6C4
    ShopSetup(*w);  // 801474EC
    HubLocksStart(*w);  // 800E1F88
  }
  if (LevelWorld* w = CurrentWorld()) HubKitsStart(*w);  // 800E1564
  g_end_time = 3.0f;  // DAT_8040B0C8 = DAT_801A3078
  diner_init();  // 800C6FB8
  if (const LevelWorld* w = CurrentWorld()) {  // then the fade specials 0..2 (802DA1F8 / 204 / 210)
    NuSpecialFind(w->scene.get(), &FadeSpecial(0), "fade_window1", 1);
    NuSpecialFind(w->scene.get(), &FadeSpecial(1), "fade_window2", 1);
    NuSpecialFind(w->scene.get(), &FadeSpecial(2), "fade_window3", 1);
  }
}

// 800CF1BC (Map_E +0x1C, the mode start): Room (DAT_803ED3AC) = 0xFFFF; the obstacle "jukebox1" (80108E6C): its chain
// (+0x71) set to link 0 (80105500(world, chain, 0)): every jukebox of that chain reset, all but link 0 hidden.
void diner_mode() {
  g_diner.room = -1;
  const LevelWorld* w = CurrentWorld();
  const int i = ObstacleIndex("jukebox1");
  if (w && i >= 0) ObstacleChainSet(*w, std::int8_t(Obstacles()[std::size_t(i)].chain[0]), 0);
}

// 8012C994(r, area, p): p inside the area's box (in its frame: x / z within +-half, y from -0.1 to half y), grown
// by r.
bool diner_in_area(float r, const AiArea& a, const float* p) {
  float l[3] = {p[0] - a.centre[0], p[1] - a.centre[1], p[2] - a.centre[2]};  // 8000EDF8
  const std::uint32_t ang = std::uint32_t(-int(a.angle));
  const float sn = NuSin(ang), cs = NuCos(ang);  // 8000C8BC
  const float x = l[0];
  l[0] = x * cs + l[2] * sn;
  l[2] = l[2] * cs - x * sn;
  return -a.half[0] <= l[0] + r && -0.1f <= l[1] + r && -a.half[2] <= l[2] + r && l[0] - r <= a.half[0] &&
         l[1] - r <= a.half[1] && l[2] - r <= a.half[2];  // DAT_801ACFA0
}

// 800C757C / 800C78EC's free characters: the system's per-type model table (+0x1C, 0x85 shorts: -1 none) copied, the
// types of the creatures in use taken out (+0x1074), and 1, 0x49, 0x5E, 0x6A (Dexter), 0x7F (the waitress).
void diner_free_types(bool free[0x85]) {
  for (int t = 0; t < 0x85; ++t) free[t] = CharModelLoaded(t);
  for (int i = 0; i < CreatureCount(); ++i) {
    const Creature& c = *CreatureAt(i);
    if ((c.f20c & 0x80000000u) && 0 <= c.type && c.type < 0x85) free[c.type] = false;
  }
  for (int t : {0x7F, 0x6A, 0x49, 0x5E, 1}) free[t] = false;
}
// One of them at random (8000C0C0 % count; -1 none).
int diner_pick(const bool free[0x85]) {
  int list[0x85], n = 0;
  for (int t = 0; t < 0x85; ++t)
    if (free[t]) list[n++] = t;
  if (n == 0) return -1;
  return list[AIRandomStep() % std::uint32_t(n)];
}
// 800CF198 (a customer's +0xEF4, called each frame while it is dead): the timer 0 (DAT_801A4F18), customers - 1.
void diner_customer_gone(Creature&) {
  g_diner.timer = 0.0f;
  --g_diner.customers;
}
// 8012C1C8(type, locator +0x10, locator +0x1C, script, ref, 0, 0); ref = the locator's +0x20 (its path, link, +0x28).
Creature* diner_spawn_at(int type, int loc, const char* script, bool with_ref) {
  const AiSys* s = AISys();
  if (!s || loc < 0 || loc >= int(s->locators.size())) return nullptr;
  const AiLocator& l = s->locators[std::size_t(loc)];
  AiPathRef ref;
  ref.path = l.path;
  ref.link = l.link;
  ref.x28 = l.x28;
  return CreatureScriptSpawn(type, l.pos, l.angle, script, with_ref ? &ref : nullptr, false);
}

// 800C78EC: the room holding player 1's start position (803E8284[DAT_80409004 +0x284]); when it changes: that room's
// path current (8008F294) and, if that changed, the players in use set to it (8008F57C) and tracked (8008A04C, n
// 0xFF); the creatures in use that are neither players nor from spawn records removed (+0xEF4 = 0, 800D05E0);
// customers / server / waitress / customer cleared, "ServingCustomer" 0, the room's customers spawned (8012C1C8),
// "Area" = the room, then its tables "Table_%d" (room 0) or "Table%d_%d" until one is missing (up to 8).
void diner_find_room() {
  AiSys* s = AISys();
  if (!s || !s->p1) return;
  const float* sp = CreatureStartPos(s->p1->player);
  int found = -1;
  for (int r = 0; r < 5; ++r) {
    const int ai = g_diner.area[r];
    if (sp && 0 <= ai && ai < int(s->areas.size()) && diner_in_area(0.0f, s->areas[std::size_t(ai)], sp)) {
      found = r;
      break;
    }
  }
  if (found == -1 || found == g_diner.room) return;
  g_diner.room = found;
  const int path = g_diner.path[found];
  if (path >= 0 && path != s->cur_path) {  // 8008F294: 1 when the current path changed
    s->cur_path = path;
    for (Creature* c : g_players) {
      if (!c || !(c->f20c & 0x80000000u)) continue;
      AIRecSetPath(*c, s->cur_path);
      AITrackLinks(*s, *c, 0xFF, std::int8_t(c->grounded));
    }
  }
  for (int i = 0; i < CreatureCount(); ++i) {
    Creature& c = *CreatureAt(i);
    if ((c.f20c & 0x80000000u) && c.player == -1 && c.x346 == 0xFF) CreatureRemove(c);
  }
  g_diner.customers = 0;
  g_diner.customer = g_diner.server = g_diner.waitress = nullptr;
  if (g_diner.serving_msg) *g_diner.serving_msg = 0.0f;  // DAT_801A2FF0
  // The room's customers: each a free character at a random point of a random link of the current path (node A +
  // (B - A) x 8000C038), at a random angle (8000C0C0), script "party", +0xEF4 = 800CF198, +0x105C |= 1.
  bool free[0x85];
  diner_free_types(free);
  for (int i = 0; i < kRoomCustomers[found]; ++i) {
    const int type = diner_pick(free);
    if (type == -1) break;
    float at[3] = {};  // (none on a path without links: the original's stack left as it was)
    if (0 <= s->cur_path && s->cur_path < int(s->paths.size())) {
      const AiPath& p = s->paths[std::size_t(s->cur_path)];
      if (!p.links.empty()) {
        const AiLink& k = p.links[AIRandomStep() % std::uint32_t(p.links.size())];
        const float* a = p.nodes[k.a].pos;
        const float* b = p.nodes[k.b].pos;
        const std::uint32_t bits = (AIRandomStep() & 0x7FFFFFu) | 0x3F800000u;  // 8000C038
        float r;
        std::memcpy(&r, &bits, 4);
        r -= 1.0f;
        for (int j = 0; j < 3; ++j) at[j] = (b[j] - a[j]) * r + a[j];
      }
    }
    const int angle = int(AIRandomStep());
    if (Creature* c = CreatureScriptSpawn(type, at, angle, "party", nullptr, false)) {
      c->xef4 = diner_customer_gone;
      c->f105c |= 1;
      free[type] = false;
      ++g_diner.customers;
    }
  }
  if (g_diner.area_msg) *g_diner.area_msg = float(found);
  g_diner.tables = 0;
  for (int i = 0; i < 8; ++i) {
    char n[32];
    if (found == 0) std::snprintf(n, sizeof n, "Table_%d", i);
    else std::snprintf(n, sizeof n, "Table%d_%d", found, i);
    g_diner.table[i] = diner_locator(s, n);
    if (g_diner.table[i] < 0) break;
    ++g_diner.tables;
  }
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] diner: room %d (%s), path %d, %d tables\n", found, kRooms[found], s->cur_path,
                 g_diner.tables);
}

// (kHubChars = 801D53C8, the unlocked list 801D56C8: character.cpp.)
int g_hub_pending = -1;  // DAT_8040907C (a model being loaded by the loader thread)
int g_hub_loaded = -1;   // DAT_80409080 (the model just loaded; 800C757C passes it to 800E3DC4)

// 800AB534 (from 800C8014 first, every frame): on level 0x7B, with no menu 0x16 / 0x18 / 0x19 up (800B2ED4), nothing
// pending or just loaded, the loader idle (8009D158) and 1 MB free in the load buffer (DAT_80408F80 - DAT_80408F7C):
// one model added (DAT_80408DF4 = 1). Dexter (0x6A) first, then the waitress (0x7F), then 0x5E, then one of the hub's characters that is
// unlocked and not loaded, at random (800B9ED4 / (0xFFFF / n + 1)). DAT_8040B020 = DAT_8019FE8C (0). With the loader
// thread (DAT_80408FD4 == 0 and DAT_80408FD8) it goes there (8009D160(800AC85C)); else at once: 80092230({type, 1,
// 0xFF}, 0, &DAT_80408F7C, .., 1) and DAT_80409080 = it. The port loads at once and has no load buffer (the memory
// test is taken as passed: STAND-IN, not in the original).
void hub_stream_model() {
  const int menu = MenuCurrent();  // 800B2ED4
  if (CurrentLevelId() != 0x7B || menu == 0x16 || menu == 0x18 || menu == 0x19) return;
  if (g_hub_pending != -1 || g_hub_loaded != -1) return;
  int list[0x85], n = 0;
  if (!CharModelLoaded(0x6A)) {  // 800952D8
    list[n++] = 0x6A;
  } else if (!CharModelLoaded(0x7F)) {
    list[n++] = 0x7F;
  } else if (!CharModelLoaded(0x5E)) {
    list[n++] = 0x5E;
  } else {
    for (int t = 0; t < 0x85; ++t) {
      bool shown = false, unlocked = false;
      for (int k = 0; kHubChars[k] != 0xFF; ++k) shown = shown || kHubChars[k] == t;
      unlocked = CharUnlocked(t);  // 800AC304
      if (shown && unlocked && !CharModelLoaded(t)) list[n++] = t;
    }
  }
  if (n <= 0) return;
  g_hub_pending = list[n < 2 ? 0 : int(GameRand()) / (0xFFFF / n + 1)];
  const std::uint8_t models[3] = {std::uint8_t(g_hub_pending), 1, 0xFF};
  CharKeepNextLoad();  // DAT_80408DF4 = 1
  CharLoadModels(models, 0, 1);  // 80092230
  if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] hub: model 0x%02X loaded\n", g_hub_pending);
  g_hub_loaded = g_hub_pending;
  g_hub_pending = -1;
}

// 800C8014 (Map_E +0x20, every frame): 800AB534, the character shop, the doors and signs (hub_doors.cpp), then
// 800E1850 and 800C757C.
// 800C757C: 800E3DC4 (the sound list) when DAT_80409080 != -1, and that cleared; 800C78EC while Room is 0xFFFF; every 5 s
// (DAT_8040937C) below the room's customer count a new one at a door (8012C1C8, script "party"); in the main room
// Dexter (0x6A, "dexter") at "Dexter_Origin" and the waitress (0x7F, "waitress") at its second door, each with that
// locator's path ref, and, with "ServingCustomer" 0, no customer being served.
void diner_update() {
  hub_stream_model();  // 800AB534
  if (const LevelWorld* w = CurrentWorld()) ShopHubUpdate(*w);  // the shop part
  HubDoorsUpdate(g_frame_dt);  // the doors and signs
  if (LevelWorld* w = CurrentWorld()) HubKitsUpdate(*w, g_frame_dt);  // 800E1850 (the minikit displays)
  if (g_hub_loaded != -1) {  // (800C757C's start)
    if (const LevelWorld* w = CurrentWorld()) LevelSoundRequests(*w);  // 800E3DC4 (the new model's characters)
    g_hub_loaded = -1;
  }
  if (g_diner.room == -1) diner_find_room();
  if (g_diner.room == -1) return;  // (the original indexes 801D68CC with -1 here: never, a room is found at once)
  g_diner.timer += g_frame_dt;  // DAT_80408E9C
  if (5.0f < g_diner.timer && g_diner.customers < kRoomCustomers[g_diner.room]) {
    g_diner.timer = 0.0f;
    bool free[0x85];
    diner_free_types(free);
    const int type = diner_pick(free);
    int door = -1;
    if (type != -1) {
      if (g_diner.room == 0) {
        door = g_diner.door[0][0];
      } else {  // a random one of the room's two doors, else the other
        const std::uint32_t r = AIRandomStep() & 1u;
        door = g_diner.door[g_diner.room][r];
        if (door < 0) door = g_diner.door[g_diner.room][(1 + r) % 2];
      }
    }
    if (door >= 0) {
      if (Creature* c = diner_spawn_at(type, door, "party", false)) {
        c->xef4 = diner_customer_gone;
        ++g_diner.customers;
      }
    }
  }
  if (g_diner.room == 0) {
    if (!g_diner.server && CharModelLoaded(0x6A)) {
      const int o = diner_locator(AISys(), "Dexter_Origin");
      if (o >= 0) g_diner.server = diner_spawn_at(0x6A, o, "dexter", true);
    }
    if (!g_diner.waitress && CharModelLoaded(0x7F) && g_diner.door[0][1] >= 0)
      g_diner.waitress = diner_spawn_at(0x7F, g_diner.door[0][1], "waitress", true);
    if (!g_diner.serving_msg || *g_diner.serving_msg == 0.0f) g_diner.customer = nullptr;
  }
}

// ---- Vader_C (Anakin, level callbacks 800C67B8 / 800CF02C / 800C6900 / 800CF03C) ----
// The record 802E0BE4 (0x98 bytes): +0x00 the message "FinalFight", +0x04 the AI locator "Bigjump_0", +0x08 the
// ten rocks' specials (0xC each), +0x80 their terrain platforms (shorts, -1 none), +0x94 the players on rocks
// (DAT_802E0C78, bit 1 player 0, bit 2 player 1).
struct Vader {
  float* final_fight = nullptr;  // 802E0BE4 (8008FA44: the message's value, +0x28)
  int bigjump = -1;              // 802E0BE8 (8008F720: the locator, an index here)
  NuSpecial rock[10];            // 802E0BEC
  std::int16_t platform[10] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1};  // 802E0C64
  unsigned on_rocks = 0;         // 802E0C78
};
Vader g_vader;

// 800C67B8 (+0x18, start): the record cleared; FinalFight (8008FA44) and the locator Bigjump_0 (8008F720 on world
// +0x2E8); the specials rock1..rock8, rock10, rock11 (80012D00(world +0x1C0, .., 1); the table at 801A2E48 skips
// rock9), each one's terrain platform (800135B0 -> 8005A5F8), 0xFFFF when it isn't there. DAT_8040B16C = 0 (no
// reader in the callbacks).
void vader_start() {
  static const char* const kRocks[10] = {"rock1", "rock2", "rock3", "rock4", "rock5",
                                         "rock6", "rock7", "rock8", "rock10", "rock11"};
  g_vader = Vader{};
  g_vader.final_fight = AIMessageValue("FinalFight");
  g_vader.bigjump = diner_locator(AISys(), "Bigjump_0");
  const LevelWorld* w = CurrentWorld();
  int found = 0;
  for (int i = 0; i < 10; ++i) {
    if (w && NuSpecialFind(w->scene.get(), &g_vader.rock[i], kRocks[i], 1)) {
      g_vader.platform[i] = std::int16_t(TerrainPlatformOfId(NuSpecialPlatform(g_vader.rock[i])));
      ++found;
      if (LevelCallbacksTrace()) {
        float m[4][4];
        NuSpecialMatrix(g_vader.rock[i], m);
        std::fprintf(stderr, "[level cb] Vader_C: %s at (%.2f %.2f %.2f), platform %d\n", kRocks[i], m[3][0], m[3][1],
                     m[3][2], g_vader.platform[i]);
      }
    } else {
      g_vader.platform[i] = -1;
    }
  }
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Vader_C: FinalFight %s, Bigjump_0 %d, %d rocks (platforms %d %d %d %d %d %d %d %d %d %d)\n",
                 g_vader.final_fight ? "found" : "none", g_vader.bigjump, found, g_vader.platform[0],
                 g_vader.platform[1], g_vader.platform[2], g_vader.platform[3], g_vader.platform[4],
                 g_vader.platform[5], g_vader.platform[6], g_vader.platform[7], g_vader.platform[8],
                 g_vader.platform[9]);
}

// Vader_B. DAT_80409368: the level script's message "VaderBComplete" (its value).
float* g_vader_b_done = nullptr;

// 800CEFAC (+0x1C, the mode start): the message made and set to 0 (8008FA0C(0.0 (DAT_801A4F08), DAT_80408F58, ..)).
void vader_b_mode() {
  g_vader_b_done = AIMessageValue("VaderBComplete");
  if (g_vader_b_done) *g_vader_b_done = 0.0f;
}

// 800CEFE8 (+0x20, every frame): at 1.0 (DAT_801A4F0C) the level ends into 0x72 (DAT_804093B0; DAT_80408F2C = 1,
// DAT_8040AF94 = 1 with a load under way).
void vader_b_update() {
  if (!g_vader_b_done || *g_vader_b_done != 1.0f) return;
  level_done(0x72);
}

// Bonus_A. DAT_8040A6A8: the level script's message "BonusLevelComplete" (its value).
float* g_bonus_done = nullptr;

// 800CF0C0 (+0x1C, the mode start): the message found / made (8008FA44(DAT_80408F58, .., 0)).
void bonus_mode() { g_bonus_done = AIMessageValue("BonusLevelComplete"); }

// 800CF0F4 (+0x20, every frame; no function record in the decompile: read from the disassembly): with the message at
// 1.0 (DAT_801A4F14) the level ends: the next level 0x7A (Bonus_Status), DAT_80408F2C = 1 (and DAT_8040AF94 = 1 with
// a load under way, DAT_8040AF64 != -1).
void bonus_update() {
  if (!g_bonus_done || *g_bonus_done != 1.0f) return;
  level_done(0x7A);
}

// 800CF02C (+0x1C, mode start): nobody on the rocks.
void vader_mode() { g_vader.on_rocks = 0; }

// A player standing on a rock (800C6900's test): grounded (+0x285) on that platform (+0x282), its feet (+0x70) not
// below the platform's current matrix height (terrain platform record +0x40 -> +0x34).
bool vader_on_rock(const Creature* c, int platform) {
  if (!c || platform == -1 || !c->grounded || c->platform != platform) return false;
  float old_m[16], m[16];
  if (!TerrainPlatformMatrices(c->platform, old_m, m)) return false;
  return m[13] <= c->pos[1];
}

// 800C6900 (+0x20, every frame): while FinalFight is 0 (DAT_801A2E88) and player 1 (DAT_80409004) stands on a
// platform: the locator Bigjump_0 is put at player 1's +0x1AC..+0x1B4 (the big jump's target follows the player);
// each player (801D5338 / 801D533C) on one of the rocks sets its bit (bits are kept). Both bits: FinalFight = 1
// (DAT_801A2E8C) and the world +0x240 entry (0x94 bytes, count +0x244) named "door_fight" (80007DA4) goes
// (800C9648(entry, 1): the level door, not ported).
void vader_update() {
  AiSys* s = AISys();
  if (!g_vader.final_fight || *g_vader.final_fight != 0.0f || g_vader.bigjump < 0 || !s || !s->p1 ||
      s->p1->platform == -1)
    return;
  AiLocator& loc = s->locators[std::size_t(g_vader.bigjump)];
  for (int k = 0; k < 3; ++k) loc.pos[k] = s->p1->foot[k];
  const unsigned before = g_vader.on_rocks;
  for (int i = 0; i < 10; ++i) {
    if (vader_on_rock(g_players[0], g_vader.platform[i])) g_vader.on_rocks |= 1;
    if (vader_on_rock(g_players[1], g_vader.platform[i])) g_vader.on_rocks |= 2;
  }
  if (LevelCallbacksTrace() && g_vader.on_rocks != before)
    std::fprintf(stderr, "[level cb] Vader_C: players on rocks %u\n", g_vader.on_rocks);
  if (g_vader.on_rocks == 3) {
    *g_vader.final_fight = 1.0f;
    if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Vader_C: FinalFight = 1, door_fight\n");
    if (LevelDoor* d = LevelDoorFind("door_fight")) LevelDoorGo(*d, true);  // (80007DA4 over world +0x240)
  }
}

// 800CF03C (+0x2C): while FinalFight is 1 (DAT_801A4F10) with no second player (DAT_80409008), the boss hearts
// (800D95B8) of the other pad player: 801D5338, or 801D533C when that one is player 1.
void vader_2d() {
  if (g_phase != 0 || !g_vader.final_fight || *g_vader.final_fight != 1.0f) return;
  const AiSys* s = AISys();
  if (!s || s->p2) return;
  const Creature* c = s->p1 == g_players[0] ? g_players[1] : g_players[0];
  if (!c) return;
  if (const LevelWorld* w = CurrentWorld()) HudBossDraw(*w, *c);
}


}  // namespace

// 800C72D4(dexter): the counter locator for a creature. The counters in use: creatures in use whose +0x39C names
// "CounterA_<n>" (80007CA8: case-insensitive, atoi). Dexter: from a random start the first counter in use, its CounterB; none: the random
// start's CounterB. Else from a random start the first counter not in use, its CounterA (none: 0).
int DinerCounterLocator(bool dexter) {
  const AiSys* s = AISys();
  const int n = g_diner.counters;
  if (n == 0) return -1;
  std::uint32_t used = 0;
  for (int i = 0; i < CreatureCount(); ++i) {
    const Creature& c = *CreatureAt(i);
    const char* ln = (c.f20c & 0x80000000u) ? diner_locator_name(s, c.x39c) : nullptr;
    const char* p = ln ? diner_istrstr(ln, "CounterA_") : nullptr;  // 80007CA8
    if (!p) continue;
    const int k = std::atoi(p + 9);  // 80007FF8
    if (0 <= k && k < n) used |= 1u << k;
  }
  const int start = int(AIRandomInt()) % n;
  for (int i = 0; i < n; ++i) {
    const int k = (i + start) % n;
    if (((used >> k) & 1u) == unsigned(dexter)) return dexter ? g_diner.counter_b[k] : g_diner.counter_a[k];
  }
  return dexter ? g_diner.counter_b[start] : -1;
}

// 800C71AC: the table locator: from a random start the first table not in use ("Table_<n>" in a creature's +0x39C).
// (Room 0's tables only match: the other rooms' names are "Table<room>_<n>", as in the original.)
int DinerTableLocator() {
  const AiSys* s = AISys();
  const int n = g_diner.tables;
  if (n == 0) return -1;
  std::uint32_t used = 0;
  for (int i = 0; i < CreatureCount(); ++i) {
    const Creature& c = *CreatureAt(i);
    const char* ln = (c.f20c & 0x80000000u) ? diner_locator_name(s, c.x39c) : nullptr;
    const char* p = ln ? diner_istrstr(ln, "Table_") : nullptr;
    if (!p) continue;
    const int k = std::atoi(p + 6);
    if (0 <= k && k < n) used |= 1u << k;
  }
  const int start = int(AIRandomInt()) % n;
  for (int i = 0; i < n; ++i) {
    const int k = (i + start) % n;
    if (!((used >> k) & 1u)) return g_diner.table[k];
  }
  return -1;
}

// 800C749C(c): with Dexter there and no customer being served, a creature at a CounterA locator is served:
// "ServingCustomer" = 1 (8008FA0C), the creature to "MainRoom_BeingServed", Dexter to "ServingCustomer" (8007EBD0),
// the customer kept and Dexter's locator the counter's CounterB.
void DinerServe(Creature& c) {
  if (!g_diner.server || g_diner.customer || c.x39c < 0) return;
  for (int i = 0; i < g_diner.counters; ++i) {
    if (g_diner.counter_a[i] != c.x39c) continue;
    if (g_diner.serving_msg) *g_diner.serving_msg = 1.0f;  // DAT_801A2FA4
    AIScriptGotoState(c.script, "MainRoom_BeingServed");
    AIScriptGotoState(g_diner.server->script, "ServingCustomer");
    g_diner.customer = &c;
    g_diner.server->x39c = g_diner.counter_b[i];
    return;
  }
}

namespace {

// Cruiser_A (+0x18 800CE2F8). DAT_803EAD24 / 30 the specials starfighter1 / 2; DAT_8040B060 (g_end[0]) = 2 in
// free play or once minicut 0x45 has played (803EAD09 = 803EACC4[0x45]), else 0.
struct CruiserARec {
  NuSpecial sf1, sf2;
};
CruiserARec g_cruiser_a;

void cruiser_a_start() {  // 800CE2F8
  g_cruiser_a = CruiserARec{};
  g_end[0] = 0;
  if (const LevelWorld* w = CurrentWorld()) {
    NuSpecialFind(w->scene.get(), &g_cruiser_a.sf1, "starfighter1", 1);
    NuSpecialFind(w->scene.get(), &g_cruiser_a.sf2, "starfighter2", 1);
  }
  if (GameFreePlay() || MinicutPlayed(0x45)) g_end[0] = 2;
}

}  // namespace

void LevelSlotSpecialHide() {
  if (!NuSpecialExists(&g_cruiser_a.sf1)) return;
  NuSpecialSetVisible(g_cruiser_a.sf1, 0);
  if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] minicut 0x45: 803EAD24 (starfighter1) hidden\n");
}

namespace {

// 800CE38C (+0x20): end state 1 -> 2, and starfighter1 / 2 shown (800130F4, 80013200(.., 1)).
void cruiser_a_update() {
  static int calls = 0;  // LSW_CRUISER_A_END=<call>: end state 1 at that update call, as minicut 0x45's end sets it (test)
  if (const char* e = std::getenv("LSW_CRUISER_A_END"); e && ++calls == std::atoi(e) && g_end[0] == 0) g_end[0] = 1;
  if (g_end[0] != 1) return;
  g_end[0] = 2;
  if (NuSpecialExists(&g_cruiser_a.sf1)) NuSpecialSetVisible(g_cruiser_a.sf1, 1);
  if (NuSpecialExists(&g_cruiser_a.sf2)) NuSpecialSetVisible(g_cruiser_a.sf2, 1);
  if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Cruiser_A: end state 2, starfighters shown\n");
}

// Temple_B (+0x18 800CEDC8). DAT_803EAEC4: the force record big_ball_a4.
int g_big_ball = -1;
void temple_b_start() { g_big_ball = ForceFind("big_ball_a4"); }  // 800CEDC8

// Temple_C (+0x18 800CEC90, +0x20 800C6094, +0x24 800C61DC). DAT_803EAEC4..D4 the force records force_end,
// dark_pullout, dark_pullout1..3 (no ported code reads the last four).
int g_temple_c[5] = {-1, -1, -1, -1, -1};
void temple_c_start() {  // 800CEC90
  static const char* const kNames[5] = {"force_end", "dark_pullout", "dark_pullout1", "dark_pullout2", "dark_pullout3"};
  for (int i = 0; i < 5; ++i) g_temple_c[i] = ForceFind(kNames[i]);  // 8012724C
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Temple_C start: force_end %d, dark_pullout %d %d %d %d\n", g_temple_c[0],
                 g_temple_c[1], g_temple_c[2], g_temple_c[3], g_temple_c[4]);
}

// 800C6094 (+0x20). Free play: 800BB20C(0.0, 0, 0, 1). Else: once force_end is done / released (+0x20 & 0x101) it is
// completed (801268CC); with no delay (DAT_801A2D2C = 0) end state 2 at once and minicut 0x54 (8011E9C4). (State 1,
// the shared timer to 0, is never entered.)
void temple_c_update() {
  if (GameFreePlay()) {  // DAT_804091F8
    level_end_free(0.0f, 0, g_temple_c, 1);
    return;
  }
  bool done = false;
  if (g_end[0] == 0) {
    const int r = g_temple_c[0];
    if (0 <= r && std::size_t(r) < ForceObjects().size() && (ForceObjects()[std::size_t(r)].flags & 0x101)) {
      ForceComplete(r);
      g_end[0] = 2, done = true;
    }
  } else if (g_end[0] == 1) {
    g_end_time += g_frame_dt;  // DAT_8040B0C8
    if (0.0f <= g_end_time) g_end[0] = 2, done = true;
  }
  if (done) minicut_start(0x54, "Temple_C: force_end done, minicut 0x54");
}

namespace {
// 800AAC04(out, rec): the players' centre: the mean position (+0x6C) of the player creatures (801D5338.., +0x20C
// 0x1000000; count from 0.0 by 1.0, DAT_8019FD54 / 58); none -> 0 (rec +1 = 0xFF). With rec, its sock (80098190
// over world +0x2DC from (-1, -1)).
bool players_centre(float out[3], int* sock, std::uint8_t* rec = nullptr) {
  float sum[3] = {0.0f, 0.0f, 0.0f}, n = 0.0f;
  for (Creature* c : g_players)
    if (c && (c->f20c & 0x1000000u)) {
      n += 1.0f;
      for (int i = 0; i < 3; ++i) sum[i] += c->pos[i];  // 8000EDD4
    }
  if (n <= 0.0f) {
    if (sock) *sock = 0xFF;
    if (rec) rec[1] = 0xFF;
    return false;
  }
  const float k = 1.0f / n;
  for (int i = 0; i < 3; ++i) out[i] = sum[i] * k;  // 8000CA1C
  if (sock || rec) {
    const int s = SocksAt(out, rec);
    if (sock) *sock = s;
  }
  return true;
}
// 800CFD4C(x, z, x0, z0, x1, z1): (x - x0)(z1 - z0) + (z - z0)(x0 - x1) >= 0.0 (DAT_801A4F98): which side of the
// line through the two points.
bool split_side(const NuSpline& sp, float x, float z) {
  float p0[3], p1[3];
  sp.point(0, p0), sp.point(1, p1);
  return 0.0f <= (x - p0[0]) * (p1[2] - p0[2]) + (z - p0[2]) * (p0[0] - p1[0]);
}
}  // namespace

// 800C61DC (+0x24, every unpaused frame). With the players' centre in a sock: socks 10..13 -> level 0x6E; else
// with the world's "split" spline (+0x1974) on its far side 0x6C, near side 0x6E. No centre, no sock (0xFF) or no
// spline: unchanged.
void temple_c_preload() {
  float c[3];
  int sock = 0xFF;
  const int before = g_preload_level;
  struct Trace {  // (LSW_TRACE_LEVEL_CB: the choice when it changes; not in the original)
    const float* c; const int& sock; int before;
    ~Trace() {
      if (LevelCallbacksTrace() && g_preload_level != before)
        std::fprintf(stderr, "[level cb] Temple_C preload %d -> %d (centre %.1f %.1f %.1f, sock %d)\n", before,
                     g_preload_level, c[0], c[1], c[2], sock);
    }
  } trace{c, sock, before};
  if (!players_centre(c, &sock) || sock == 0xFF) return;
  if (unsigned(sock - 10) > 3) {
    const LevelWorld* w = CurrentWorld();
    const NuSpline* sp = w ? w->splines[6] : nullptr;
    if (!sp) return;
    float c2[3];
    if (!players_centre(c2, nullptr)) return;
    if (split_side(*sp, c2[0], c2[2])) {
      g_preload_level = 0x6C;
      return;
    }
  }
  g_preload_level = 0x6E;
}

// Cruiser_F (+0x18 800CE490, +0x20 800C4C4C, +0x24 800CE6B4). DAT_803EAEC4 / EAEC8 the force records handle1 / handle2.
int g_cruiser_f_handles[2] = {-1, -1};
// 800CE6B4 (+0x24, every unpaused frame). With the world's "split" spline (+0x1974) and the players' centre
// (800AAC04): its far side (800CFD4C) -> level 0x5C (Cruiser_E), else 0x5F (Cruiser_Outro1), 0x61 (Cruiser_Status)
// in free play (DAT_804091F8). No spline or no centre: unchanged.
void cruiser_f_preload() {
  const int next = GameFreePlay() ? 0x61 : 0x5F;
  const LevelWorld* w = CurrentWorld();
  const NuSpline* sp = w ? w->splines[6] : nullptr;
  float c[3];
  if (!sp || !players_centre(c, nullptr)) return;
  const int before = g_preload_level;
  g_preload_level = split_side(*sp, c[0], c[2]) ? 0x5C : next;
  if (LevelCallbacksTrace() && g_preload_level != before)  // (not in the original)
    std::fprintf(stderr, "[level cb] Cruiser_F preload %d -> %d (centre %.1f %.1f %.1f)\n", before, g_preload_level,
                 c[0], c[1], c[2]);
}

// The other levels' +0x24 callbacks (part 137). Every one picks DAT_804093B8 (g_preload_level); some also run
// level-specific work, left as stubs. Most use the shape of 800CCDE4: with the world's "split" spline (+0x1974) and
// the players' centre (800AAC04), the far side of the line (800CFD4C) gives one level, the near side another
// (some with a free-play level, DAT_804091F8); without either, unchanged.
namespace {
void preload_set(const char* level, int v) {
  if (LevelCallbacksTrace() && g_preload_level != v)  // (not in the original)
    std::fprintf(stderr, "[level cb] %s preload %d -> %d\n", level, g_preload_level, v);
  g_preload_level = v;
}
// -1: no split spline or no centre; else 1 on the far side, 0 on the near.
int split_far() {
  const LevelWorld* w = CurrentWorld();
  const NuSpline* sp = w ? w->splines[6] : nullptr;
  float c[3];
  if (!sp || !players_centre(c, nullptr)) return -1;
  return split_side(*sp, c[0], c[2]) ? 1 : 0;
}
struct SplitPreload {
  std::uint32_t addr;
  const char* level;
  short near_story, near_free, far;
  std::uint32_t extra;     // the rest of the callback, not ported (0 none)
  const char* extra_what;
};
constexpr SplitPreload kSplitPreloads[] = {
    {0x800BC678, "Rescue_C", 0x14, 0x14, 0x12, 0, nullptr},  // (then rescue_c_extras, part 397)
    {0x800BCED8, "Retake_B", 0x26, 0x26, 0x24, 0, nullptr},  // (then retake_b_extras, part 395)
    {0x800BD1F4, "Retake_D", 0x27, 0x27, 0x25, 0, nullptr},  // (then retake_d_extras, part 393)
    {0x800BE6E4, "Maul_D", 0x30, 0x30, 0x2E, 0, nullptr},  // (then maul_d_extras, part 391)
    {0x800C10CC, "Kamino_E", 0x3B, 0x3D, 0x3A, 0, nullptr},  // (then kamino_e_extras, part 138)
    {0x800C12D0, "Factory_F", 0x46, 0x46, 0x44, 0, nullptr},  // (then factory_f_extras, part 403)
    {0x800CCDE4, "Gungan_B", 10, 10, 8, 0, nullptr},
    {0x800CCE78, "Gungan_C", 0xB, 0xB, 9, 0, nullptr},
    {0x800CCF0C, "Gungan_E", 0xC, 0xD, 10, 0, nullptr},
    {0x800CCFB8, "Rescue_B", 0x13, 0x13, 0x11, 0, nullptr},
    {0x800CD144, "Rescue_E", 0x15, 0x16, 0x13, 0, nullptr},
    {0x800CD3F0, "Retake_E", 0x28, 0x28, 0x26, 0, nullptr},
    {0x800CD4C8, "Retake_F", 0x29, 0x29, 0x27, 0, nullptr},
    {0x800CD55C, "Retake_G", 0x2A, 0x2B, 0x28, 0, nullptr},
    {0x800CD700, "Maul_B", 0x2F, 0x2F, 0x2D, 0, nullptr},
    {0x800CD804, "Maul_E", 0x31, 0x31, 0x2F, 0, nullptr},
    {0x800CD9DC, "Kamino_D", 0x37, 0x37, 0x36, 0, nullptr},
    {0x800CDA70, "Kamino_C", 0x3A, 0x3A, 0x38, 0, nullptr},
    {0x800CDB04, "Kamino_F", 0x39, 0x39, 0x37, 0, nullptr},
    {0x800CDD30, "Factory_B", 0x43, 0x43, 0x41, 0, nullptr},
    {0x800CDEA8, "Factory_D", 0x44, 0x44, 0x42, 0, nullptr},
    {0x800CDF3C, "Factory_E", 0x45, 0x45, 0x43, 0, nullptr},
    {0x800CDFD0, "Factory_G", 0x47, 0x47, 0x45, 0, nullptr},
    {0x800CE5C4, "Cruiser_D", 0x5A, 0x5A, 0x5C, 0, nullptr},
    {0x800CE760, "Cruiser_G", 0x59, 0x59, 0x58, 0, nullptr},
    {0x800CEAD4, "Kashyyyk_B", 0x66, 0x66, 100, 0, nullptr},
    {0x800CEB68, "Kashyyyk_C", 0x67, 0x67, 0x65, 0, nullptr},
    {0x800CEBFC, "Kashyyyk_D", 0x68, 0x68, 0x66, 0, nullptr},
    {0x800CED34, "Temple_B", 0x6B, 0x6B, 0x6D, 0, nullptr},
};

// 800BBE10 (Negotiations_A): the centre's sock (0xFF: unchanged); socks 3 / 7 / 8 with the split spline: far side
// -> 4 (Negotiations_C) (no spline: unchanged); else 3 (Negotiations_B).
void neg_a_preload() {
  float c[3];
  int sock = 0xFF;
  if (!players_centre(c, &sock) || sock == 0xFF) return;
  if (sock == 3 || sock == 7 || sock == 8) {
    const LevelWorld* w = CurrentWorld();
    const NuSpline* sp = w ? w->splines[6] : nullptr;
    if (!sp) return;
    if (split_side(*sp, c[0], c[2])) return preload_set("Negotiations_A", 4);
  }
  preload_set("Negotiations_A", 3);
}

// 800BBED0 (Negotiations_C): DAT_80408FE0 (the boot / attract flag: 0 in the port) 2 -> level 2; 1 -> with the
// split, near side 5, far side 2; else with the split, near side 5 (6 in free play), far side 2. Then special
// 802DA270's sound (not ported).
void neg_c_preload() {
  const int boot = 0;  // DAT_80408FE0 (frontend.cpp: 0)
  if (boot == 2) {
    preload_set("Negotiations_C", 2);
  } else {
    const int f = split_far();
    if (f == 0) preload_set("Negotiations_C", boot == 1 ? 5 : (GameFreePlay() ? 6 : 5));
    else if (f == 1) preload_set("Negotiations_C", 2);
  }
  neg_c_extras();  // (part 399)
}

// 800CE4EC (Cruiser_B): with a centre, sock 5..8 (unsigned) or sock 2 with record +0x2C < 8.125 (DAT_801A4EF4)
// -> 0x5E (Cruiser_G), else 0x5A (Cruiser_C).
void cruiser_b_preload() {
  float c[3];
  std::uint8_t rec[0x38];
  if (!players_centre(c, nullptr, rec)) return;
  const unsigned sock = rec[1];
  preload_set("Cruiser_B", (sock - 5 < 4 || (sock == 2 && bef32(rec + 0x2C) < 8.125f)) ? 0x5E : 0x5A);
}
// 800CE558 (Cruiser_C): sock 5, or sock 6 with 2.5 (DAT_801A4EF8) < record +0x2C -> 0x59 (Cruiser_B), else 0x5B.
void cruiser_c_preload() {
  float c[3];
  std::uint8_t rec[0x38];
  if (!players_centre(c, nullptr, rec)) return;
  const int sock = std::int8_t(rec[1]);
  preload_set("Cruiser_C", (sock == 5 || (sock == 6 && 2.5f < bef32(rec + 0x2C))) ? 0x59 : 0x5B);
}
// 800CE658 (Cruiser_E): with a centre 0x5D (Cruiser_F); sock 2 with record +0x2C < 5.25 (DAT_801A4EFC) -> 0x5B.
void cruiser_e_preload() {
  float c[3];
  std::uint8_t rec[0x38];
  if (!players_centre(c, nullptr, rec)) return;
  const int sock = std::int8_t(rec[1]);
  preload_set("Cruiser_E", (sock == 2 && bef32(rec + 0x2C) < 5.25f) ? 0x5B : 0x5D);
}
// 800CF138 (Bonus_A): with a centre in a sock: sock 3 with record +0x2A == 1 -> 0x7A (Bonus_Status), else 0x79.
void bonus_a_preload() {
  float c[3];
  std::uint8_t rec[0x38];
  if (!players_centre(c, nullptr, rec)) return;
  const int sock = std::int8_t(rec[1]);
  if (sock == -1) return;
  preload_set("Bonus_A", (sock == 3 && rec[0x2A] == 1) ? 0x7A : 0x79);
}
}  // namespace

// 800BE9B0 (Kamino_E's +0x24, after the preload level; Kamino_F's +0x20 800CD960 is just a call to it): one rain splash a frame. A random point in a 6-unit cube
// (DAT_80409248; three GameRand()s (800B9ED4) as r / 65535 x 6 - 6 x 0.5), turned by the camera's yaw (8000C8BC,
// 803E0118 +0x160), around the players' centre (800AAC04: x, z, and y added to the offset) or, in a minicut
// (DAT_8040AFAC), the camera's position + its forward row x 1.0 (DAT_80409250; +0x70 / +0x60 of the matrix copy;
// y not added). Its floor (8005A470(0, 5, p, -1)); with one, of surface type 0x18 / 0x19 (8005A5B0) and no flagged
// floor (8005A5E0 called, DAT_8040AE64 = 2000000), the splash goes 0.01 (DAT_8040924C) above it: 8010B940's matrix
// at p (normal 80348074) and 80141158 adds effect DAT_8040B1A0[1] of world +0x758 to the pool DAT_804098D8 (the
// level config's effects: not ported).
void kamino_e_rain() {
  const float half = -6.0f * 0.5f;  // -DAT_80409248 x DAT_801A2228
  float r[3];
  for (int i = 0; i < 3; ++i) r[i] = float(int(GameRand())) * (6.0f / 65535.0f) + half;  // (DAT_801A2238)
  float p[3];
  const std::uint32_t yaw = gc::MemoryReady() ? gc::load<std::uint32_t>(0x803E0278u) : 0;  // (the word at +0x160)
  {
    const float sn = NuSin(yaw), cs = NuCos(yaw);  // 8000C8BC(p, r, yaw)
    p[0] = r[0] * cs + r[2] * sn, p[1] = r[1], p[2] = r[2] * cs - r[0] * sn;
  }
  float c[3] = {0.0f, 0.0f, 0.0f};
  if (!MinicutActive()) {
    players_centre(c, nullptr);  // (no players: the original's centre is left unset; here 0)
    p[1] += c[1];
  } else if (gc::MemoryReady()) {
    for (int i = 0; i < 3; ++i)
      c[i] = gc::load<float>(0x803E0188u + i * 4) + gc::load<float>(0x803E0178u + i * 4) * 1.0f;
  }
  p[0] += c[0], p[2] += c[2];
  const float floor = TerrainFloor(p);
  if (floor == 2000000.0f) return;
  const int type = TerrainFloorType();
  if (unsigned(type - 0x18) >= 2) return;
  TerrainFlaggedType();  // 8005A5E0 (its result unused)
  if (TerrainFlaggedFloor() != 2000000.0f) return;
  p[1] = floor + 0.01f;
  if (LevelCallbacksTrace()) {  // (not in the original)
    static int n = 0;
    if (n++ < 3) std::fprintf(stderr, "[level cb] rain splash (800BE9B0) at %.2f %.2f %.2f (surface 0x%X)\n", p[0], p[1], p[2], type);
  }
  // 8010B940 on the floor normal (80348074) and 80141158 with the config's effect DAT_8040B1A0[1]: its radii,
  // life, no delay (DAT_801A223C), its colours, flags 0xF, its material, velocity DAT_801D5964 (0).
  const LevelEffect* e = LevelEffectOfType(1);
  if (!e) return;  // (the original reads world +0x758 regardless)
  float n[3], m[4][4];
  TerrainFloorNormal(n);
  EffectMatrix(m, n, p);
  EffectAdd(e->start_radius, e->end_radius, e->life, 0.0f, m, e->start_colour, e->end_colour, 0xF, e->mtl, nullptr);
}

// The rest of 800C10CC: DAT_8038E7A1, the emitter command 1 (debris.cpp, DAT_8038E7A0[1]), is on in a minicut
// (DAT_8040AFAC) or while the camera follows sock 0x1E (803E0199).
void kamino_e_extras() {
  kamino_e_rain();
  DebrisEmitterCommands()[1] = (MinicutActive() || GameCameraSock() == 0x1E) ? 1 : 0;
}
// Maul_B (record 801D8728; +0x24 800CD700 = a split preload): ten doors, all open -> minikits. 800BDF60 (+0x18):
// 803EAE44..68 = the obstacles a2, a3, a4, a5, a8, a9, a12, a13, a16, a17 (80108E6C; the port keeps indices, -1 none).
// (The same slots hold other levels' obstacles: Map_E's 800C7DB4 puts its doors in the first three.)
int g_maul_b_door[10] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1};

void maul_b_start() {
  static const char* const kNames[10] = {"a2", "a3", "a4", "a5", "a8", "a9", "a12", "a13", "a16", "a17"};
  int found = 0;
  for (int i = 0; i < 10; ++i) {
    g_maul_b_door[i] = ObstacleIndex(kNames[i]);
    if (g_maul_b_door[i] >= 0) ++found;
  }
  if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Maul_B start (800BDF60): %d of 10 doors\n", found);
}

// 800BE054 (+0x20): until pick-up flag 10 (803EAF8E): when every door found is open (+0x18 & 0x1000; none found counts
// as all), each is opened again with the camera and kept open (80106A30(0.0 (DAT_801A20A8), door, camera 1, keep 1)),
// then flag 10 set and its minikits shown (8013F0AC(10)).
void maul_b_update() {
  if (const char* t = std::getenv("LSW_MAUL_B_OPEN")) {  // (test only: "<call>" opens every door then, kept open)
    static int calls = 0;
    if (++calls == std::atoi(t))
      if (const LevelWorld* w = CurrentWorld())
        for (int d : g_maul_b_door)
          if (d >= 0) ObstacleOpen(*w, 0.0f, &Obstacles()[std::size_t(d)], 0, 1);
  }
  if (PickupFlag(10)) return;
  bool all = true;
  for (int d : g_maul_b_door)
    if (d >= 0 && !(Obstacles()[std::size_t(d)].flags & 0x1000)) all = false;
  if (!all) return;
  if (const LevelWorld* w = CurrentWorld())
    for (int d : g_maul_b_door)
      if (d >= 0) ObstacleOpen(*w, 0.0f, &Obstacles()[std::size_t(d)], 1, 1);
  PickupFlagSet(10);
  PickupsAppear(10);
  if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Maul_B (800BE054): all doors open, minikits 10 shown\n");
}

// Gungan_A (record 801D6E38): wildlife and droids walking the swamp, the falling tree. 800BC048 (+0x18): 803EAEC4 / C8 =
// the Force records target_a1 / trunk2_exp2 (8012724C); 802DA27C..387 cleared (0x10C bytes); the locator pairs
// origin_<i> / target_<i> (8008F720) into 802DA280[i] / 802DA300[i], counted (DAT_802DA27E) while both exist, up to
// 32; 802DA388 = the special branch1, DAT_8040B060 (here: the tree's shake done) = 0, DAT_80409210 (the fall sound
// played) = 0, 802DA394 = the special treebit_1a, DAT_8040B154 (the lift sound on) = 0.
struct GunganA {
  int rec[2] = {-1, -1};       // 803EAEC4 / C8
  std::int16_t count = 0;      // DAT_802DA27E
  int origin[32] = {};         // 802DA280 (locator indices)
  int target[32] = {};         // 802DA300
  float timer = 0.0f;          // DAT_802DA380
  std::int16_t next = 0;       // DAT_802DA384 (into 801D6400)
  NuSpecial branch;            // 802DA388 (branch1)
  NuSpecial treebit;           // 802DA394 (treebit_1a)
  int fell = 0;                // DAT_80409210
  std::uint32_t lift = 0;      // DAT_8040B154
};
GunganA g_gungan_a;
// 801D6400: the wildlife types in turn (0xFF ends the list).
const std::int16_t kGunganAWildlife[] = {0x2E, 0x0B, 0x34, 0x0B, 0xFF};

void gungan_a_start() {
  GunganA& g = g_gungan_a;
  g = GunganA{};
  g.rec[0] = ForceFind("target_a1");
  g.rec[1] = ForceFind("trunk2_exp2");
  const AiSys* s = AISys();
  char name[32];
  for (int i = 0; i < 32; ++i) {
    std::snprintf(name, sizeof name, "origin_%d", i);
    g.origin[i] = diner_locator(s, name);
    std::snprintf(name, sizeof name, "target_%d", i);
    g.target[i] = diner_locator(s, name);
    if (g.origin[i] < 0 || g.target[i] < 0) break;
    ++g.count;
  }
  const LevelWorld* w = CurrentWorld();
  NuGScn* scn = w ? w->scene.get() : nullptr;
  NuSpecialFind(scn, &g.branch, "branch1", 1);
  g_end[0] = 0;
  g.fell = 0;
  NuSpecialFind(scn, &g.treebit, "treebit_1a", 1);
  g.lift = 0;
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Gungan_A start (800BC048): records %d %d, %d locator pairs, branch %d, treebit %d\n",
                 g.rec[0], g.rec[1], g.count, int(NuSpecialExists(&g.branch)), int(NuSpecialExists(&g.treebit)));
}

// 800BC1A8 (+0x20).
// 1) For records i = 0, 1: one done or released (+0x20 & 0x101) with pick-up flag i (803EAF84 + i) still clear sets
//    the flag, shows its minikits (8013F0AC(i)), marks the record (+0x20 |= 1) and completes it (801268CC).
// 2) The spawn timer counts; with locator pairs and past 0.5 s (DAT_8040920C) a random pair (8000C124 modulo the
//    count; its bit test is of the constant 0, always clear) gets a creature at its origin (8012C1C8 with the locator's
//    position +0x10, angle +0x1C and path ref +0x20, no group, snapped): with fewer than 4 neutral creatures
//    (DAT_804099B4) the next wildlife type of 801D6400 with script Wildlife, else at random type 0x1F with STAP or type 2
//    with Battledroid; the creature's locator (+0x39C) = the pair's target. The timer goes back to 0.0.
// 3) branch1's animation (8001384C) at 241 (DAT_801A1C80) plays GunA_TreeFall once at the special.
// 4) treebit_1a's animation playing (+0x50 bit 31) -> DAT_8040B154 bit 0 -> GunA_TreeLift at the special.
// 5) branch1's animation at 322 (DAT_801A1C84), once (DAT_8040B060): a 0.3 s camera jolt about x (800AFFD8) and the
//    players' rumble 0.8 (800AC0C0).
void gungan_a_update() {
  GunganA& g = g_gungan_a;
  std::vector<ForceObj>& objs = ForceObjects();
  for (int i = 0; i < 2; ++i) {
    const int r = g.rec[i];
    if (r < 0 || std::size_t(r) >= objs.size() || PickupFlag(i) || !(objs[std::size_t(r)].flags & 0x101)) continue;
    PickupFlagSet(i);
    PickupsAppear(i);
    objs[std::size_t(r)].flags |= 1;
    ForceComplete(r);
    if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Gungan_A (800BC1A8): record %d done, minikits %d\n", r, i);
  }
  g.timer += g_frame_dt;
  AiSys* s = AISys();
  if (g.count != 0 && 0.5f < g.timer) {
    const int pair = int(AIRandomInt()) % int(g.count);
    int type;
    const char* script;
    if (AINeutralCount() < 4) {
      type = kGunganAWildlife[g.next];
      ++g.next;
      if (kGunganAWildlife[g.next] == 0xFF) g.next = 0;
      script = "Wildlife";
    } else if (AIRandomInt() & 1u) {
      type = 0x1F, script = "STAP";
    } else {
      type = 2, script = "Battledroid";
    }
    Creature* c = nullptr;
    if (s && 0 <= g.origin[pair] && std::size_t(g.origin[pair]) < s->locators.size()) {
      const AiLocator& l = s->locators[std::size_t(g.origin[pair])];
      AiPathRef ref;
      ref.path = l.path, ref.link = l.link, ref.x28 = l.x28, ref.x30 = l.x30, ref.x34 = l.x34;
      c = CreatureScriptSpawn(type, l.pos, l.angle, script, &ref, false);
    }
    if (c) c->x39c = g.target[pair];
    if (std::getenv("LSW_TRACE_GUNGAN_A"))
      std::fprintf(stderr, "[gungan_a] pair %d: type 0x%X %s -> %s (neutrals %d)\n", pair, type, script,
                   c ? "spawned" : "none", AINeutralCount());
    g.timer = 0.0f;
  }
  if (const char* t = std::getenv("LSW_GUNGAN_A_TREE")) {  // (test only: "<call>" starts branch1 and treebit_1a then)
    static int calls = 0;
    if (++calls == std::atoi(t)) {
      if (NuInstAnim* a = NuSpecialAnim(g.branch)) a->flags |= 0x80000000u;
      if (NuInstAnim* a = NuSpecialAnim(g.treebit)) a->flags |= 0x80000000u;
    }
  }
  float q[3];
  if (g.fell == 0 && NuSpecialExists(&g.branch)) {
    const NuInstAnim* a = NuSpecialAnim(g.branch);
    if (a && 241.0f <= a->time) {
      g.fell = 1;
      NuSpecialTranslation(g.branch, q);
      sound_at("GunA_TreeFall", q);
      if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Gungan_A (800BC1A8): tree falls\n");
    }
  }
  if (NuSpecialExists(&g.treebit))
    if (const NuInstAnim* a = NuSpecialAnim(g.treebit)) {
      if (a->flags & 0x80000000u) g.lift |= 1u;
      else g.lift &= ~1u;
      if (g.lift & 1u) {
        NuSpecialTranslation(g.treebit, q);
        sound_at("GunA_TreeLift", q);
      }
    }
  if (g_end[0] == 0 && NuSpecialExists(&g.branch)) {
    const NuInstAnim* a = NuSpecialAnim(g.branch);
    if (a && 322.0f <= a->time) {
      GameCameraShake(0.3f, 0, nullptr);
      PlayersRumble(0.8f);
      g_end[0] = 1;
      if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Gungan_A (800BC1A8): tree lands, camera jolt\n");
    }
  }
}

// Kamino_C (record 801D8D10; +0x24 800CDA70 = a split preload): the disco floor and the force field. 800BEE34 (+0x18):
// 802DA3A0..6CB cleared (0x32C bytes); the floor tiles: for n = 0.. (DAT_802DA6BC) the specials dot_off_<nn>,
// dot_flash_<nn>, dot_select_<nn>, dot_on_<nn> (nn = n + 1, "%d" with a leading 0 below 10; 80012D00) into 802DA3A4 /
// 464 / 524 / 5E4 + n x 0xC, counted while all four exist, up to 16 (800130F4); DAT_802DA3A0 = the AI area "DISCO"
// (8008F7A0; the port keeps index + 1); 802DA1F8 = the special fade_window; 803EAEC4 / C8 = the Force records
// turret01 / turret02 (8012724C); DAT_8040A688 (the last panel sound's position) = 0; DAT_8040B154 (sounds played) =
// 0; 802DA6CC = the special jangofield02.
struct KaminoC {
  int area = 0;                // DAT_802DA3A0 (index + 1)
  NuSpecial off[16], flash[16], select[16], on[16];  // 802DA3A4 / 464 / 524 / 5E4
  int n = 0;                   // DAT_802DA6BC
  NuSpecial fade_window;       // 802DA1F8
  NuSpecial field;             // 802DA6CC (jangofield02)
  int turret[2] = {-1, -1};    // 803EAEC4 / C8
  int sound_tile = -1;         // DAT_8040A688 (a pointer into dot_on_<tile>'s matrix; the port keeps the tile)
  std::uint32_t played = 0;    // DAT_8040B154
  std::int8_t state[16] = {};  // 802DA6AC (0 off, 1 flashing, 2 stood on, 3 on)
  std::int8_t stage = 0;       // DAT_802DA6BD (0 waiting, 1 playing, 2 done)
  std::int8_t pick[2] = {-1, -1};  // DAT_802DA6BE / BF
  float timer = 0.0f;          // DAT_802DA6C0
  float* next = nullptr;       // DAT_802DA6C4 (the message NextDiscoTile)
  float* complete = nullptr;   // DAT_802DA6C8 (the message DiscoComplete)
  int disco_off = -1;          // DAT_802DA6A4 (obstacle)
  int disco_on = -1;           // DAT_802DA6A8 (obstacle)
};
KaminoC g_kamino_c;

void kamino_c_start() {
  KaminoC& k = g_kamino_c;
  k = KaminoC{};
  const LevelWorld* w = CurrentWorld();
  NuGScn* scn = w ? w->scene.get() : nullptr;
  char name[40];
  for (k.n = 0; k.n < 16; ++k.n) {
    const int nn = k.n + 1;
    std::snprintf(name, sizeof name, nn - 1 < 9 ? "dot_off_0%d" : "dot_off_%d", nn);
    NuSpecialFind(scn, &k.off[k.n], name, 1);
    std::snprintf(name, sizeof name, nn - 1 < 9 ? "dot_flash_0%d" : "dot_flash_%d", nn);
    NuSpecialFind(scn, &k.flash[k.n], name, 1);
    std::snprintf(name, sizeof name, nn - 1 < 9 ? "dot_select_0%d" : "dot_select_%d", nn);
    NuSpecialFind(scn, &k.select[k.n], name, 1);
    std::snprintf(name, sizeof name, nn - 1 < 9 ? "dot_on_0%d" : "dot_on_%d", nn);
    NuSpecialFind(scn, &k.on[k.n], name, 1);
    if (!NuSpecialExists(&k.off[k.n]) || !NuSpecialExists(&k.flash[k.n]) || !NuSpecialExists(&k.select[k.n]) ||
        !NuSpecialExists(&k.on[k.n]))
      break;
  }
  k.area = diner_area(AISys(), "DISCO") + 1;
  NuSpecialFind(scn, &k.fade_window, "fade_window", 1);
  k.turret[0] = ForceFind("turret01");
  k.turret[1] = ForceFind("turret02");
  k.sound_tile = -1;
  k.played = 0;
  NuSpecialFind(scn, &k.field, "jangofield02", 1);
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Kamino_C start (800BEE34): %d tiles, area %d, turrets %d %d, field %d\n", k.n,
                 k.area - 1, k.turret[0], k.turret[1], int(NuSpecialExists(&k.field)));
}

// 800BF160 (+0x1C, and when the floor is left after it is done): the tile states (802DA6AC, 0x10 bytes) cleared,
// stage 0, timer 0.0 (DAT_801A2350), picks -1; each tile shows dot_off only (80013200; dot_select untouched); the
// messages NextDiscoTile / DiscoComplete made with 0.0 (8008FA0C); DAT_802DA6A4 / A8 = the obstacles disco_off /
// disco_on (80108E6C); disco_off's chain set to its own link (80105500(world, +0x71, +0x72, 0)) and started
// (80107A6C(o, 0)).
void kamino_c_mode() {
  KaminoC& k = g_kamino_c;
  std::memset(k.state, 0, sizeof k.state);
  k.stage = 0;
  k.timer = 0.0f;
  k.pick[0] = k.pick[1] = -1;
  for (int i = 0; i < k.n; ++i) {
    NuSpecialSetVisible(k.off[i], 1);
    NuSpecialSetVisible(k.flash[i], 0);
    NuSpecialSetVisible(k.on[i], 0);
  }
  k.next = AIMessageValue("NextDiscoTile");
  if (k.next) *k.next = 0.0f;
  k.complete = AIMessageValue("DiscoComplete");
  if (k.complete) *k.complete = 0.0f;
  k.disco_off = ObstacleIndex("disco_off");
  k.disco_on = ObstacleIndex("disco_on");
  if (k.disco_off >= 0)
    if (const LevelWorld* w = CurrentWorld()) {
      Obstacle& o = Obstacles()[std::size_t(k.disco_off)];
      ObstacleChainSet(*w, std::int8_t(o.chain[0]), std::int8_t(o.chain[1]));
      GadgetStart(*w, o, 0);
    }
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Kamino_C mode (800BF160): floor reset, disco_off %d, disco_on %d\n", k.disco_off,
                 k.disco_on);
}

// A random tile in the given state, skipping one (8000C124 modulo the count; -1 none).
int kamino_c_random(const KaminoC& k, int skip, int state) {
  int list[16], count = 0;
  for (int i = 0; i < k.n; ++i)
    if (i != skip && k.state[i] == state) list[count++] = i;
  if (count == 0) return -1;
  return list[int(AIRandomInt()) % count];
}

// The pair of flashing tiles (both from the off ones, the second not the first).
void kamino_c_pick(KaminoC& k) {
  k.pick[0] = std::int8_t(kamino_c_random(k, -1, 0));
  k.pick[1] = std::int8_t(kamino_c_random(k, k.pick[0], 0));
}

// Player 1 or 2 (DAT_80409004 / 08) inside the DISCO area (its creature bit, 8015AA00, in +0x30 / +0x34).
bool kamino_c_in_area(const KaminoC& k, const AiSys* s) {
  if (!s || k.area == 0 || std::size_t(k.area - 1) >= s->areas.size()) return false;
  const AiArea& a = s->areas[std::size_t(k.area - 1)];
  for (const Creature* c : {s->p1, s->p2}) {
    if (!c) continue;
    const int i = c->index;
    if (i < 32 ? (a.mask[1] >> i) & 1u : (a.mask[0] >> (i - 32)) & 1u) return true;
  }
  return std::getenv("LSW_KAMINO_C_ENTER") != nullptr;  // (test only: the floor counts as entered)
}

}  // namespace
int KaminoCDiscoStage() { return g_kamino_c.stage; }
namespace {

// 800BF2CC (+0x20). The messages NextDiscoTile and DiscoComplete set to 0.0 (DAT_801A23B8) every frame.
// Stage 0: player 1 or 2 in DISCO -> stage 1, timer 0, a pair picked; both found -> they flash (1).
// Stage 1: per picked tile (its previous state kept, now 1): the first of the 8 players (801D5338) that is a player
// (+0x20C & 0x80080000), grounded (+0x285) and within 0.2 (DAT_80409254) of its dot_flash stands on it (2; player 1's
// tile noted); a tile just stood on plays Kam_DiscoFloorPanelOn at its dot_on (8006DCD4). Unless both are stood on:
// the timer counts and past 2.5 s (DAT_80409258) goes to 0 and two random lit tiles (3) go off again; with one player
// creature (DAT_80409008 0) and the other pad player present, NextDiscoTile = 1 + the tile player 1 is not on (when
// player 1 is on one of the pair). Both stood on: they light (3), timer 0, a new pair from the off tiles; none left
// -> stage 2, every tile off, disco_on's chain set and started, Kam_DiscoFloorPanelDone at the last panel, pick-up flag
// 10 (803EAF8E) set and its minikits shown (8013F0AC); else the pair flashes.
// Stage 2: DiscoComplete = 1.0 (DAT_801A23C8); both players out of DISCO -> 800BF160 (and nothing more this frame).
// Then each tile shows one special by state (off / flash / select / on); emitter commands 2 / 1 (DAT_8038E7A2 / A1,
// debris.cpp) = turret01 / turret02 done or released; turret01 released (+0x20 & 0x100) once: Kam_ForceFieldOff at
// jangofield02; jangofield02 with either turret not released: Kam_ForceFieldLp there; Kam_SparkLp at turret01's special
// while command 1 is on and at turret02's while command 2 is on (crossed, as written).
void kamino_c_update() {
  KaminoC& k = g_kamino_c;
  const bool trace = std::getenv("LSW_TRACE_KAMINO_C") != nullptr;
  if (k.next) *k.next = 0.0f;
  if (k.complete) *k.complete = 0.0f;
  AiSys* s = AISys();
  Creature* p1 = s ? s->p1 : nullptr;
  Creature* p2 = s ? s->p2 : nullptr;

  if (k.stage == 1) {
    int mine = -1;
    int on[2] = {0, 0};
    for (int i = 0; i < 2; ++i) {
      const int t = k.pick[i];
      if (t < 0) continue;  // (the original indexes 802DA6AB: only with fewer than 2 tiles)
      const std::int8_t prev = k.state[t];
      k.state[t] = 1;
      float p[3];
      NuSpecialTranslation(k.flash[t], p);
      for (Creature* c : g_players) {
        if (!c || (c->f20c & 0x80080000u) != 0x80080000u || !c->grounded) continue;
        const float dx = p[0] - c->pos[0], dy = p[1] - c->pos[1], dz = p[2] - c->pos[2];
        if (!(dz * dz + dx * dx + dy * dy < 0.2f * 0.2f)) continue;
        on[i] = 1;
        k.state[t] = 2;
        if (c == p1) mine = t;
        break;
      }
      if (std::getenv("LSW_KAMINO_C_STEP")) {  // (test only: both tiles stood on, player 1 on the first)
        on[i] = 1, k.state[t] = 2;
        if (i == 0) mine = t;
      }
      if (prev != k.state[t] && k.state[t] == 2) {
        k.sound_tile = t;
        float q[3];
        NuSpecialTranslation(k.on[t], q);
        sound_at("Kam_DiscoFloorPanelOn", q);
      }
    }
    if (!on[0] || !on[1]) {
      k.timer += g_frame_dt;
      if (2.5f < k.timer) {
        k.timer = 0.0f;
        for (int j = 0; j < 2; ++j) {
          const int t = kamino_c_random(k, -1, 3);
          if (t != -1) k.state[t] = 0;
        }
      }
      if (!p2) {
        Creature* other = p1 == g_players[0] ? g_players[1] : g_players[0];
        if (other) {
          int t = -2;
          if (mine == k.pick[0]) t = k.pick[1];
          else if (mine == k.pick[1]) t = k.pick[0];
          if (t != -2 && k.next) *k.next = float(t + 1);
        }
      }
    } else {
      k.timer = 0.0f;
      k.state[k.pick[0]] = k.state[k.pick[1]] = 3;
      kamino_c_pick(k);
      if (trace) std::fprintf(stderr, "[kamino_c] pair lit, next pair %d %d\n", k.pick[0], k.pick[1]);
      if (k.pick[0] == -1 || k.pick[1] == -1) {
        k.stage = 2;
        std::memset(k.state, 0, std::size_t(k.n));
        const LevelWorld* w = CurrentWorld();
        if (k.disco_on >= 0 && w) {
          Obstacle& o = Obstacles()[std::size_t(k.disco_on)];
          ObstacleChainSet(*w, std::int8_t(o.chain[0]), std::int8_t(o.chain[1]));
          GadgetStart(*w, o, 0);
          if (k.sound_tile >= 0) {
            float q[3];
            NuSpecialTranslation(k.on[k.sound_tile], q);
            sound_at("Kam_DiscoFloorPanelDone", q);
          }
        }
        if (!PickupFlag(10)) {
          PickupFlagSet(10);
          PickupsAppear(10);
        }
        if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Kamino_C (800BF2CC): disco floor done, minikits 10\n");
      } else {
        k.state[k.pick[0]] = k.state[k.pick[1]] = 1;
      }
    }
  } else if (k.stage == 0) {
    if (kamino_c_in_area(k, s)) {
      k.stage = 1;
      k.timer = 0.0f;
      kamino_c_pick(k);
      if (k.pick[0] != -1 && k.pick[1] != -1) k.state[k.pick[0]] = k.state[k.pick[1]] = 1;
      if (LevelCallbacksTrace())
        std::fprintf(stderr, "[level cb] Kamino_C (800BF2CC): floor entered, pair %d %d\n", k.pick[0], k.pick[1]);
    }
  } else if (k.stage == 2) {
    if (k.complete) *k.complete = 1.0f;
    if (!kamino_c_in_area(k, s)) {
      kamino_c_mode();
      return;
    }
  }
  for (int i = 0; i < k.n; ++i) {
    NuSpecialSetVisible(k.off[i], 0);
    NuSpecialSetVisible(k.flash[i], 0);
    NuSpecialSetVisible(k.select[i], 0);
    NuSpecialSetVisible(k.on[i], 0);
    switch (k.state[i]) {
      case 0: NuSpecialSetVisible(k.off[i], 1); break;
      case 1: NuSpecialSetVisible(k.flash[i], 1); break;
      case 2: NuSpecialSetVisible(k.select[i], 1); break;
      case 3: NuSpecialSetVisible(k.on[i], 1); break;
      default: break;
    }
  }
  const std::vector<ForceObj>& objs = ForceObjects();
  auto rec = [&](int r) -> const ForceObj* { return r >= 0 && std::size_t(r) < objs.size() ? &objs[std::size_t(r)] : nullptr; };
  const ForceObj* t1 = rec(k.turret[0]);
  const ForceObj* t2 = rec(k.turret[1]);
  std::uint8_t* cmd = DebrisEmitterCommands();
  cmd[2] = t1 && (t1->flags & 0x101) ? 1 : 0;
  cmd[1] = t2 && (t2->flags & 0x101) ? 1 : 0;
  float q[3];
  if (t1 && (t1->flags & 0x100) && !(k.played & 1)) {
    k.played |= 1;
    NuSpecialTranslation(k.field, q);
    sound_at("Kam_ForceFieldOff", q);
    if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Kamino_C (800BF2CC): force field off\n");
  }
  if (NuSpecialExists(&k.field) && ((t1 && !(t1->flags & 0x100)) || (t2 && !(t2->flags & 0x100)))) {
    NuSpecialTranslation(k.field, q);
    sound_at("Kam_ForceFieldLp", q);
  }
  if (cmd[1] && t1) NuSpecialTranslation(t1->sp, q), sound_at("Kam_SparkLp", q);
  if (cmd[2] && t2) NuSpecialTranslation(t2->sp, q), sound_at("Kam_SparkLp", q);
}

// Kamino_D (record 801D8DA0; +0x24 800CD9DC = a split preload). 800BFDFC (+0x18): 803EAEC4..D8 = the Force records
// lightlever_off_01..06 (8012724C), DAT_8040B15C (in the pods) = 0, DAT_8040B160 = the AI area "InPods" (8008F7A0; the
// port keeps index + 1, 0 none), 803EAEDC = the Force record switch_lever_01b, 803EAE44 = the obstacle "close_vents"
// (80108E6C).
struct KaminoD {
  int lever[6] = {-1, -1, -1, -1, -1, -1};
  int switch_lever = -1;
  int area = 0;      // DAT_8040B160 (index + 1)
  int in_pods = 0;   // DAT_8040B15C
  int vents = -1;    // DAT_803EAE44 (obstacle index)
};
KaminoD g_kamino_d;

void kamino_d_start() {
  KaminoD& k = g_kamino_d;
  k = KaminoD{};
  static const char* const kLevers[6] = {"lightlever_off_01", "lightlever_off_02", "lightlever_off_03",
                                         "lightlever_off_04", "lightlever_off_05", "lightlever_off_06"};
  for (int i = 0; i < 6; ++i) k.lever[i] = ForceFind(kLevers[i]);
  k.in_pods = 0;
  k.area = diner_area(AISys(), "InPods") + 1;
  k.switch_lever = ForceFind("switch_lever_01b");
  k.vents = ObstacleIndex("close_vents");
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Kamino_D start (800BFDFC): levers %d %d %d %d %d %d, switch %d, area %d, vents %d\n",
                 k.lever[0], k.lever[1], k.lever[2], k.lever[3], k.lever[4], k.lever[5], k.switch_lever, k.area - 1,
                 k.vents);
}

// 800BFF08 (+0x20). 1) Until pick-up flag 0xF (803EAF93): end state 0 (DAT_8040B060) with all six levers' records
// done / released (+0x20 & 0x101): each completed (801268CC); the delay (DAT_801A246C) is 0.0, so state 2 at once
// (state 1 would count DAT_8040B0C8 up to it), then flag 0xF set and its minikits shown (8013F0AC(0xF)). 2) In the
// pods: 0 with no area; else 0 when the area holds no creature (+0x30 / +0x34 both 0) and neither player (801D5338 /
// 801D533C) has AI state (+0x7DF) 0x12, else 1. 3) The vents: out of the pods an open one (+0x18 & 0x1000) closes
// (80106CD8) and locks (80108710: |= 8); in the pods a closed or locked one (& 0x2008) unlocks (801087C4) and opens
// (80106A30(0.0, camera 1, keep 1)). 4) The emitter command 0xA (DAT_8038E7AA, debris.cpp) = switch_lever_01b's record
// done / released.
void kamino_d_update() {
  KaminoD& k = g_kamino_d;
  std::vector<ForceObj>& objs = ForceObjects();
  if (const char* t = std::getenv("LSW_KAMINO_D_LEVERS")) {  // (test only: "<call>" marks the six levers done then)
    static int calls = 0;
    if (++calls == std::atoi(t))
      for (int r : k.lever)
        if (r >= 0 && std::size_t(r) < objs.size()) objs[std::size_t(r)].flags |= 0x100;
  }
  auto done = [&](int r) { return r >= 0 && std::size_t(r) < objs.size() && (objs[std::size_t(r)].flags & 0x101); };
  if (!PickupFlag(0xF)) {
    const float delay = 0.0f;  // DAT_801A246C
    bool set = false;
    if (g_end[0] == 0) {
      bool all = true;
      for (int r : k.lever) all = all && done(r);
      if (all) {
        for (int r : k.lever) ForceComplete(r);
        if (delay <= 0.0f) g_end[0] = 2, set = true;
        else g_end[0] = 1;
      }
    } else if (g_end[0] == 1) {
      g_end_time += g_frame_dt;
      if (delay <= g_end_time) g_end[0] = 2, set = true;
    }
    if (set) {
      PickupFlagSet(0xF);
      PickupsAppear(0xF);
      if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Kamino_D (800BFF08): six levers done, minikits 0xF shown\n");
    }
  }
  const int was = k.in_pods;
  const AiSys* s = AISys();
  if (k.area == 0 || !s || std::size_t(k.area - 1) >= s->areas.size()) {
    k.in_pods = 0;
  } else {
    const AiArea& a = s->areas[std::size_t(k.area - 1)];
    const bool p0 = g_players[0] && g_players[0]->ai.state == 0x12;
    const bool p1 = g_players[1] && g_players[1]->ai.state == 0x12;
    k.in_pods = (a.mask[0] == 0 && a.mask[1] == 0 && !p0 && !p1) ? 0 : 1;
  }
  if (std::getenv("LSW_KAMINO_D_INPODS")) k.in_pods = std::atoi(std::getenv("LSW_KAMINO_D_INPODS"));  // (test only)
  if (LevelCallbacksTrace() && was != k.in_pods)
    std::fprintf(stderr, "[level cb] Kamino_D (800BFF08): in the pods %d\n", k.in_pods);
  if (k.vents >= 0) {
    Obstacle* o = &Obstacles()[std::size_t(k.vents)];
    if (k.in_pods == 0) {
      if (o->flags & 0x1000) {
        ObstacleClose(o, g_frame_dt);
        o->flags |= 8u;
        if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Kamino_D: close_vents closed and locked\n");
      }
    } else if (o->flags & 0x2008) {
      o->flags &= ~8u;
      if (const LevelWorld* w = CurrentWorld()) ObstacleOpen(*w, 0.0f, o, 1, 1);
      if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Kamino_D: close_vents unlocked and opened\n");
    }
  }
  DebrisEmitterCommands()[0xA] = done(k.switch_lever) ? 1 : 0;
}

// Kamino_A (record 801D8C68). 800CD898 (+0x18): DAT_803EAEC4 = the Force record "brush4" (8012724C) and, with one,
// DAT_802DA1E8 = its special's animation (8001384C). Both are in 800CB8F0's 0x30-byte memset at world start.
struct KaminoA {
  int brush = -1;              // DAT_803EAEC4
  NuInstAnim* anim = nullptr;  // DAT_802DA1E8
};
KaminoA g_kamino_a;
float g_kamino_a_studs = 0.0f;  // DAT_8040A684: the last table frame paid out (0.0 at an area change, 800C9238)

void kamino_a_start() {
  g_kamino_a = KaminoA{};
  g_kamino_a.brush = ForceFind("brush4");
  if (g_kamino_a.brush >= 0) g_kamino_a.anim = NuSpecialAnim(ForceObjects()[std::size_t(g_kamino_a.brush)].sp);
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Kamino_A start (800CD898): brush4 record %d, anim %s\n", g_kamino_a.brush,
                 g_kamino_a.anim ? "yes" : "none");
}

// 800BEC64 (+0x20): the rain splash (800BE9B0), then studs as the brush's animation passes each frame of the table
// 801D648C {frame, studs}: for each entry with DAT_8040A684 < frame <= anim time (+0x4C), DAT_8040A684 = frame and
// 8013CBAC(5.0 (unused), scale 1.0, kill y 2000000, studs, 8013EDCC's hearts, the special's position (80013380) with
// y = 0.1 (DAT_801A2248), normal (2r - 1, 2r + 3, 2r - 1) with r = GameRand() / 65535 (three calls in that order),
// no player (-1), no target, random 1).
void kamino_a_update() {
  kamino_e_rain();
  KaminoA& k = g_kamino_a;
  if (k.brush < 0 || !k.anim) return;
  if (const char* s = std::getenv("LSW_KAMINO_A_BRUSH")) {  // (test only: the brush animation's time)
    static int calls = 0;
    const char* at = std::strchr(s, '@');
    if (++calls == (at ? std::atoi(at + 1) : 1)) k.anim->time = float(std::atof(s));
  }
  static const struct { float frame; int studs; } kTable[10] = {
      {25.0f, 100}, {65.0f, 100}, {85.0f, 100}, {105.0f, 100}, {125.0f, 200},
      {145.0f, 200}, {165.0f, 200}, {185.0f, 500}, {205.0f, 500}, {225.0f, 500}};
  for (const auto& e : kTable) {
    if (!(g_kamino_a_studs < e.frame && e.frame <= k.anim->time)) continue;
    g_kamino_a_studs = e.frame;
    float m[4][4];
    NuSpecialMatrix(ForceObjects()[std::size_t(k.brush)].sp, m);  // 80013380
    const float pos[3] = {m[3][0], 0.1f, m[3][2]};
    float n[3];
    n[0] = float(int(GameRand())) * 1.5259022e-5f;
    n[0] = n[0] + n[0] - 1.0f;
    n[1] = float(int(GameRand())) * 1.5259022e-5f;
    n[1] = n[1] + n[1] + 3.0f;
    n[2] = float(int(GameRand())) * 1.5259022e-5f;
    n[2] = n[2] + n[2] - 1.0f;
    if (LevelCallbacksTrace())
      std::fprintf(stderr, "[level cb] Kamino_A brush (800BEC64): frame %.0f -> %d studs at %.2f %.2f %.2f\n", e.frame,
                   e.studs, pos[0], pos[1], pos[2]);
    PickupsSpawn(1.0f, 2000000.0f, e.studs, PickupsHeartsForKill(), pos, n, -1, nullptr, 1);
  }
}

// 800CD8E8 (Kamino_A's +0x24): the emitter command 1 on unless in a minicut or the camera follows sock 5 or 6.
void kamino_a_preload() {
  const int sock = GameCameraSock();
  DebrisEmitterCommands()[1] = (!MinicutActive() && sock != 5 && sock != 6) ? 1 : 0;
}

// Maul_D (record 801D87D0). 800CD794 (+0x18): the scene specials "path_1a" (a local) and "path_1b" (803EB120), both
// with the warning (80012D00(.., 1)); DAT_8040B158 = path_1a's matrix (800133FC) + 0x30, its translation row (kept
// as a pointer: the port reads the matrix when the sound plays); DAT_8040A67E = 0.
struct MaulD {
  NuSpecial path_a;       // (the pointer DAT_8040B158 points into its matrix)
  bool path_a_found = false;
  NuSpecial path_b;       // 803EB120
  bool rose = false;      // DAT_8040A67E
};
MaulD g_maul_d;

void maul_d_start() {
  g_maul_d = MaulD{};
  if (const LevelWorld* w = CurrentWorld()) {
    g_maul_d.path_a_found = NuSpecialFind(w->scene.get(), &g_maul_d.path_a, "path_1a", 1);
    NuSpecialFind(w->scene.get(), &g_maul_d.path_b, "path_1b", 1);
  }
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Maul_D start (800CD794): path_1a %s, path_1b %s\n",
                 g_maul_d.path_a_found ? "found" : "none", NuSpecialExists(&g_maul_d.path_b) ? "found" : "none");
}

// The rest of 800BE6E4 (Maul_D's +0x24, after the split preload): once path_1b's animation (8001384C) is playing
// (+0x50 bit 0x80000000) and DAT_8040A67E is 0, DAT_8040A67E = 1 and 8006DCD4 plays "Ep1_7_FloatPlatRise" at
// DAT_8040B158 (path_1a's position).
void maul_d_extras() {
  MaulD& m = g_maul_d;
  if (!NuSpecialExists(&m.path_b)) return;
  NuInstAnim* a = NuSpecialAnim(m.path_b);
  if (const char* s = std::getenv("LSW_MAUL_D_RISE")) {  // (test only: path_1b's animation set playing at this call)
    static int calls = 0;
    if (a && ++calls == std::atoi(s)) a->flags |= 0x80000000u;
  }
  if (!a || !(a->flags & 0x80000000u) || m.rose) return;
  m.rose = true;
  float mtx[4][4] = {};
  if (m.path_a_found) NuSpecialMatrix(m.path_a, mtx);  // (800133FC's row +0x30)
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Maul_D (800BE6E4): Ep1_7_FloatPlatRise at %.2f %.2f %.2f\n", mtx[3][0], mtx[3][1],
                 mtx[3][2]);
  sound_at("Ep1_7_FloatPlatRise", mtx[3]);
}

// The batch's dispatch (true: run).
bool level_preload(std::uint32_t addr) {
  for (const SplitPreload& e : kSplitPreloads) {
    if (e.addr != addr) continue;
    const int f = split_far();
    if (f >= 0) preload_set(e.level, f ? e.far : (GameFreePlay() ? e.near_free : e.near_story));
    if (e.extra) stub_hit(e.extra, e.extra_what);
    if (addr == 0x800C10CC) kamino_e_extras();
    if (addr == 0x800BE6E4) maul_d_extras();
    if (addr == 0x800BD1F4) retake_d_extras();
    if (addr == 0x800BCED8) retake_b_extras();
    if (addr == 0x800BC678) rescue_c_extras();
    if (addr == 0x800C12D0) factory_f_extras();
    return true;
  }
  switch (addr) {
    case 0x800BBE10: neg_a_preload(); return true;
    case 0x800BBED0: neg_c_preload(); return true;
    case 0x800CCBC0: neg_b_preload(); return true;  // Negotiations_B (part 400)
    case 0x800CE4EC: cruiser_b_preload(); return true;
    case 0x800CE558: cruiser_c_preload(); return true;
    case 0x800CE658: cruiser_e_preload(); return true;
    case 0x800CF138: bonus_a_preload(); return true;
    case 0x800CD8E8: kamino_a_preload(); return true;  // Kamino_A (part 138)
    case 0x800CE064: preload_set("Jedi_B", GameFreePlay() ? 0x4B : 0x4A); return true;   // 800CE064
    case 0x800CE2DC: preload_set("Dooku_C", GameFreePlay() ? 0x53 : 0x52); return true;  // 800CE2DC
    case 0x800CF0B4: preload_set("Vader_C", 0x73); return true;                          // 800CF0B4 (Vader_Status)
    case 0x8014FE74: preload_set("PodRace_A", PodRaceCount() > 2 ? 0x1E : 0x1B); return true;  // 8014FE74 (DAT_8040B108)
  }
  return false;
}

void cruiser_f_start() {  // 800CE490
  g_cruiser_f_handles[0] = ForceFind("handle1");
  g_cruiser_f_handles[1] = ForceFind("handle2");
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Cruiser_F start: handles %d %d\n", g_cruiser_f_handles[0], g_cruiser_f_handles[1]);
}

// 800C4C4C (+0x20). Free play: 800BB20C(2.0, 0, 0, 2). Else the same steps with its own end: both handles done /
// released (+0x20 & 0x101) -> completed (801268CC), end state 1; the shared timer to 2.0 (DAT_801A2B8C) -> state 2
// and the level ends: DAT_80408F2C = 1, the next level 0x5F (DAT_8040AF94 = 1 with a load under way: never here).
void cruiser_f_update() {
  if (GameFreePlay()) {  // DAT_804091F8
    level_end_free(2.0f, 0, g_cruiser_f_handles, 2);
    return;
  }
  bool done = false;
  if (g_end[0] == 0) {
    bool all = true;
    for (int r : g_cruiser_f_handles)
      if (r < 0 || std::size_t(r) >= ForceObjects().size() || !(ForceObjects()[std::size_t(r)].flags & 0x101)) {
        all = false;
        break;
      }
    if (all) {
      for (int r : g_cruiser_f_handles) ForceComplete(r);
      g_end[0] = 1;  // (2.0 <= 0.0 (DAT_801A2B90) untaken: not straight to 2)
      if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Cruiser_F: both handles done\n");
    }
  } else if (g_end[0] == 1) {
    g_end_time += g_frame_dt;  // DAT_8040B0C8
    if (2.0f <= g_end_time) g_end[0] = 2, done = true;
  }
  if (done) level_done(0x5F);
}

// Kashyyyk_D (+0x18 800C5498). DAT_803EAEC4 the force record pod_a1; 803EAD9C the special bit1; 803EAD24 + i x 0xC the
// specials ball1..3 (shown; their animation records at 802DA1E8[i]); 803ED320[i] each ball's part (cleared);
// DAT_8040A6A4 = 0.0 (DAT_801A2C68); DAT_8040935C = 0; DAT_803EAE44 the obstacle ball_stop; 803EADD8..FC the specials
// pod_cut1..4. Its update: 800C5B9C (part 127).
struct KashyyykDRec {
  int pod = -1;
  NuSpecial bit1;
  NuSpecial balls[3];
  NuInstAnim* ball_anim[3] = {};
  Part* parts[3] = {};      // 803ED320
  float old[3][3] = {};     // 803ED32C + i x 0xC: the part's position before this frame's copy
  float a6a4 = 0.0f;
  int x935c = 0;
  int ball_stop = -1;
  NuSpecial cuts[4];
};
KashyyykDRec g_kashyyyk_d;

void kashyyyk_d_start() {  // 800C5498
  KashyyykDRec& k = g_kashyyyk_d;
  k = KashyyykDRec{};
  const LevelWorld* w = CurrentWorld();
  if (!w) return;
  NuGScn* scn = w->scene.get();
  k.pod = ForceFind("pod_a1");
  NuSpecialFind(scn, &k.bit1, "bit1", 1);
  char name[16];
  for (int i = 0; i < 3; ++i) {
    k.parts[i] = nullptr;
    std::snprintf(name, sizeof name, "ball%i", i + 1);
    NuSpecialFind(scn, &k.balls[i], name, 1);
    if (NuSpecialExists(&k.balls[i])) {
      NuSpecialSetVisible(k.balls[i], 1);
      k.ball_anim[i] = NuSpecialAnim(k.balls[i]);  // 8001384C
    }
  }
  k.a6a4 = 0.0f;  // DAT_801A2C68
  k.x935c = 0;
  k.ball_stop = ObstacleIndex("ball_stop");
  for (int i = 0; i < 4; ++i) {
    std::snprintf(name, sizeof name, "pod_cut%d", i + 1);
    NuSpecialFind(scn, &k.cuts[i], name, 1);
  }
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Kashyyyk_D start: pod_a1 %d, ball_stop %d, balls %d%d%d, cuts %d%d%d%d\n", k.pod,
                 k.ball_stop, NuSpecialExists(&k.balls[0]), NuSpecialExists(&k.balls[1]), NuSpecialExists(&k.balls[2]),
                 NuSpecialExists(&k.cuts[0]), NuSpecialExists(&k.cuts[1]), NuSpecialExists(&k.cuts[2]),
                 NuSpecialExists(&k.cuts[3]));
}

// 803ED320's index of a part, else -1.
int kashyyyk_d_index(const Part& p) {
  for (int i = 0; i < 3; ++i)
    if (g_kashyyyk_d.parts[i] == &p) return i;
  return -1;
}

// 800C5640, the boulder part's move callback: the part follows its ball. Its old position kept (803ED32C), the
// ball's matrix (800133FC) copied over +0x00..+0x3C; once the part is a second old (+0xFC >= 1.0, DAT_801A2C7C)
// its velocity = the move / dt (8000EDF8, 8000CA1C(1 / DAT_80408E9C)), else (0, 0, 0) (DAT_801D5964). Removed
// (80074880(p, 0)) when the ball's animation is past 1.0 and stopped; while alive (+0x128 < 0) "Kas_BoulderLoop"
// plays at it. A part that isn't one of the three is removed.
void kashyyyk_d_boulder_move(float dt, Part& p) {
  (void)dt;
  KashyyykDRec& k = g_kashyyyk_d;
  const int i = kashyyyk_d_index(p);
  if (i < 0) {
    PartRemove(p, 0);
    return;
  }
  for (int a = 0; a < 3; ++a) k.old[i][a] = p.m[3][a];
  float m[4][4];
  if (const NuInstAnim* an = k.ball_anim[i]) std::memcpy(m, an->mtx, sizeof m);  // (the animated matrix)
  else NuSpecialMatrix(k.balls[i], m);
  std::memcpy(p.m, m, sizeof m);
  if (1.0f <= p.age) {
    for (int a = 0; a < 3; ++a) p.vel[a] = (p.m[3][a] - k.old[i][a]) * (1.0f / g_frame_dt);
  } else {
    p.vel[0] = p.vel[1] = p.vel[2] = 0.0f;
  }
  if (const NuInstAnim* an = k.ball_anim[i])
    if (1.0f < an->time && !(an->flags & 0x80000000u)) PartRemove(p, 0);
  if (p.state & 0x80000000u) sound_at("Kas_BoulderLoop", p.m[3]);  // 8006DCD4
  // Test hook (not in the original): LSW_BOLT_AT_BOULDER=1 fires one kind-3 bolt from 4 units east of a boulder
  // a second into its roll, at it (800B6BBC's hit).
  static const bool bolt_test = std::getenv("LSW_BOLT_AT_BOULDER") != nullptr;
  static bool fired[3] = {};
  if (bolt_test && 1.0f <= p.age && !fired[i]) {
    fired[i] = true;
    const float from[3] = {p.m[3][0] + 4.0f, p.m[3][1], p.m[3][2]};
    const std::uint16_t yaw = std::uint16_t(NuAtan2D(-4.0f, 0.0f));
    float m[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    NuMtxRotateY(m, yaw);
    const int slot = BlastSpawn(16.0f, 1.0f, 0.0f, 0.0f, nullptr, from, m, 3, 0);
    std::fprintf(stderr, "[level cb] Kashyyyk_D: test bolt at boulder %d -> slot %d\n", i, slot);
  }
}

// 800C582C, the boulder part's remove callback. When the special bit1 exists: 80120AEC's break-up (debris
// effect 0x38, sound "Kas_BoulderExplo", 0xF pieces of bit1 from inside the ball's box, at the part). The ball's animation stopped back at 1.0 (800BA244); the players' AI +0x64C (the boulder they ride,
// AI state 0x21: not ported, so never set here) cleared when it is this part; the slot freed.
void kashyyyk_d_boulder_remove(Part& p, int why) {
  (void)why;
  KashyyykDRec& k = g_kashyyyk_d;
  const int i = kashyyyk_d_index(p);
  if (i < 0) return;
  if (NuSpecialExists(&k.bit1)) {
    // The record on the stack: debris effect 0x38, no emitter, sound "Kas_BoulderExplo", 0xF pieces of bit1,
    // flags 0, magnitude 2.0 (DAT_801A2C94), push 0 (DAT_801A2C98), gravity -5.0 (2C9C), within 0.7 (2CA0),
    // radius 0 (2C98).
    Blowup b;
    b.debris = 0x38;
    b.effect = -1;
    b.sfx = std::int16_t(SfxFind("Kas_BoulderExplo"));  // 8006B244
    b.flags = 0;
    b.magnitude = 2.0f, b.player_speed = 0.0f, b.gravity = -5.0f, b.within = 0.7f, b.radius = 0.0f;
    b.parts.resize(0xF);
    for (BlowupPart& bp : b.parts) bp.sp = k.bit1, bp.flags = 0;
    BlowupSpawn(b, p.m[3], k.balls[i]);  // 80120AEC(rec, +0x30, ball)
  }
  if (NuSpecialExists(&k.balls[i]))
    if (NuInstAnim* a = k.ball_anim[i]) a->time = 1.0f, a->flags &= 0x7FFFFFFFu;  // 800BA244 (DAT_801A1A08)
  k.parts[i] = nullptr;
  if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Kashyyyk_D: boulder %d gone\n", i);
}

// 800C5A10(i): ball i (shown, with an animation record) restarted (800BA244 then 800BA1E8: time 1.0, playing) and a
// part riding it: template 801BB478 with the identity matrix (801B0F08), velocity (0, 0, 0), radii 0.3
// (DAT_80409360), gravity 0 (DAT_801A2CA4), the ball as its special, flags 0x80861A, move 800C5640, collide 800B9164,
// remove 800C582C, [0x23] = dt.
void kashyyyk_d_ball(int i) {
  KashyyykDRec& k = g_kashyyyk_d;
  if (!NuSpecialExists(&k.balls[i]) || !k.ball_anim[i]) return;
  NuInstAnim& a = *k.ball_anim[i];
  a.time = 1.0f, a.flags &= 0x7FFFFFFFu;  // 800BA244
  a.flags |= 0x80000000u;                 // 800BA1E8
  static const float kIdentity[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
  static const float kZero[3] = {0.0f, 0.0f, 0.0f};
  PartDesc d;
  d.mtx = kIdentity;
  d.vel = kZero;
  d.r = 0.3f, d.coll_r = 0.3f;
  d.gravity = 0.0f;
  d.special = &k.balls[i];
  d.x28 = 0;
  d.flags = 0x80861A;
  d.move = kashyyyk_d_boulder_move;
  d.collide = PartCollideCreatures;  // 800B9164
  d.remove = kashyyyk_d_boulder_remove;
  d.fade = g_frame_dt;  // [0x23] = DAT_80408E9C
  if (Part* p = PartAdd(d)) k.parts[i] = p;
  if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Kashyyyk_D: boulder %d rolls (%s)\n", i, k.parts[i] ? "part" : "no part");
}

// Kashyyyk_D's update (+0x20 800C5B9C). Free play: 800BB20C(2.0, 0, 0, 1) (the shared level end).
// Else end state 0: when pod_a1 is done / released (+0x20 & 0x101) it is completed (801268CC) and state 1; in 1
// the shared timer runs to 2.0 (DAT_801A2CA8), then state 2 and minicut 0x51. Then the boulders: the delay
// DAT_8040A6A4 runs down; at 0, unless the obstacle ball_stop is on (+0x18 & 0x80) or ball DAT_8040935C still has a
// part, that ball rolls (800C5A10), the next ball (of 3) is chosen and the delay is 8.0 (DAT_801A2CB0).
void kashyyyk_d_update() {  // 800C5B9C
  KashyyykDRec& k = g_kashyyyk_d;
  if (GameFreePlay()) {
    level_end_free(2.0f, 0, &k.pod, 1);  // 800BB20C(DAT_801A2CA8, 0, 0, 1)
  } else {
    bool done = false;
    if (g_end[0] == 0) {
      const bool all = 0 <= k.pod && std::size_t(k.pod) < ForceObjects().size() &&
                       (ForceObjects()[std::size_t(k.pod)].flags & 0x101);
      if (all) {
        ForceComplete(k.pod);
        g_end[0] = 1;  // (2.0 <= 0.0 untaken: not straight to 2)
        if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Kashyyyk_D: pod_a1 done\n");
      }
    } else if (g_end[0] == 1) {
      g_end_time += g_frame_dt;  // DAT_8040B0C8
      if (2.0f <= g_end_time) g_end[0] = 2, done = true;
    }
    if (done) minicut_start(0x51, "Kashyyyk_D: pod_a1 done, minicut 0x51");  // 8011E9C4
  }
  if (0.0f < k.a6a4) {
    k.a6a4 -= g_frame_dt;
  } else {
    const bool stopped = 0 <= k.ball_stop && std::size_t(k.ball_stop) < Obstacles().size() &&
                         (Obstacles()[std::size_t(k.ball_stop)].flags & 0x80);
    if (!stopped && !k.parts[k.x935c]) {
      kashyyyk_d_ball(k.x935c);  // 800C5A10 (its argument: DAT_8040935C)
      if (++k.x935c == 3) k.x935c = 0;
      k.a6a4 = 8.0f;
    }
  }
}

// Gunship_B (+0x18 800C3FB8, +0x1C 800CE144). DAT_803EAE44 the obstacle "poop"; 803EAE14 / 20 the specials globe2 /
// globe3; 803EAEC4..F0 twelve force records cube_<x>blow (the third is cube_b3blow, as the sixth: so in the
// original's strings); 803EAF14..30 the force records gun_a1..d2; the laser table 801D6774 (0x14 bytes each: name,
// two floats 1.0, +0xC a timer, +0x10 / +0x12 shorts) with their specials at 803EAD24 + i x 0xC; DAT_8040B168 a timer.
// (Its update 800C42A0, which uses them, is not ported.)
struct GunshipLaser {
  const char* name;
  float f4 = 1.0f, f8 = 1.0f;  // +0x04 / +0x08 (1.0 in the table)
  float timer = 0.0f;          // +0x0C (800C3A24)
  std::int16_t s10 = 0, s12 = 0;  // +0x10 / +0x12
  NuSpecial sp;                // 803EAD24 + i x 0xC
};
struct GunshipBRec {
  int poop = -1;
  NuSpecial globe2, globe3;
  int cubes[12] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
  int guns[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
  GunshipLaser lasers[8] = {{"laser_a1"}, {"laser_a2"}, {"laser_b1"}, {"laser_b2"},
                            {"laser_c1"}, {"laser_c2"}, {"laser_d1"}, {"laser_d2"}};
  float timer = 0.0f;  // DAT_8040B168
};
GunshipBRec g_gunship_b;

// 80108A34(o, on): the obstacle's plain parts (not trigger / anim_trigger) shown / hidden.
void obstacle_parts_visible(int index, int on) {
  if (index < 0 || std::size_t(index) >= Obstacles().size()) return;
  for (ObstaclePart& p : Obstacles()[std::size_t(index)].parts)
    if (!(p.flags & 0x18)) NuSpecialSetVisible(p.sp, on);
}

}  // namespace

void GunshipBMinicut3BStart() {  // 8011E73C (minicut 0x3B)
  GunshipBRec& g = g_gunship_b;
  if (NuSpecialExists(&g.globe3)) NuSpecialSetVisible(g.globe3, 0);
  obstacle_parts_visible(g.poop, 0);
  if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Gunship_B: minicut 0x3B start: globe3 / poop parts hidden\n");
}

namespace {
void gunship_b_start() {  // 800C3FB8
  GunshipBRec& g = g_gunship_b;
  g = GunshipBRec{};
  const LevelWorld* w = CurrentWorld();
  if (!w) return;
  NuGScn* scn = w->scene.get();
  g.poop = ObstacleIndex("poop");  // 80108E6C (DAT_801A29D4)
  NuSpecialFind(scn, &g.globe2, "globe2", 1);
  NuSpecialFind(scn, &g.globe3, "globe3", 1);
  static const char* const kCubes[12] = {"cube_a1blow", "cube_a2blow", "cube_b3blow", "cube_b1blow",
                                         "cube_b2blow", "cube_b3blow", "cube_c1blow", "cube_c2blow",
                                         "cube_c3blow", "cube_d1blow", "cube_d2blow", "cube_d3blow"};
  for (int i = 0; i < 12; ++i) g.cubes[i] = ForceFind(kCubes[i]);
  static const char* const kGuns[8] = {"gun_a1", "gun_a2", "gun_b1", "gun_b2", "gun_c1", "gun_c2", "gun_d1", "gun_d2"};
  for (int i = 0; i < 8; ++i) g.guns[i] = ForceFind(kGuns[i]);
  for (GunshipLaser& l : g.lasers) {
    NuSpecialFind(scn, &l.sp, l.name, 1);
    if (NuSpecialExists(&l.sp)) {
      NuSpecialSetVisible(l.sp, 0);
      l.s12 = 0;
    }
  }
  obstacle_parts_visible(g.poop, 0);  // 80108A34(DAT_803EAE44, 0) (the original has no null test)
  if (LevelCallbacksTrace()) {
    int cubes = 0, guns = 0, lasers = 0;
    for (int c : g.cubes) cubes += c >= 0;
    for (int c : g.guns) guns += c >= 0;
    for (const GunshipLaser& l : g.lasers) lasers += NuSpecialExists(&l.sp);
    std::fprintf(stderr, "[level cb] Gunship_B start: poop %d, globes %d%d, cubes %d, guns %d, lasers %d\n", g.poop,
                 NuSpecialExists(&g.globe2), NuSpecialExists(&g.globe3), cubes, guns, lasers);
  }
}

// 800C3A24(table): every laser whose special exists hidden, +0x10 / +0x12 = 0, +0xC = its start delay: on Gunship_B
// ((i & 1) + ((i / 2) & 1)) x 0.1 + 2.5 (DAT_801A2988 / 298C), elsewhere i x 0.1.
void lasers_reset(GunshipLaser* table, int n, int level) {
  for (int i = 0; i < n; ++i) {
    GunshipLaser& l = table[i];
    if (!NuSpecialExists(&l.sp)) continue;
    NuSpecialSetVisible(l.sp, 0);
    l.s12 = 0, l.s10 = 0;
    l.timer = level == 0x4D ? float(i & 1) * 0.1f + float((i / 2) & 1) * 0.1f + 2.5f : float(i) * 0.1f;
  }
}

// 800D5378(c, kind): a player's studs (AI +0x140) lose 2000 (kind 1) / 1000 (2), at most what it has; the loss
// rounded down to tens. Nothing with invincibility (DAT_801D5996).
int studs_lose(Creature& c, int kind) {
  if (ExtraOn(0)) return 0;
  unsigned loss = kind == 1 ? 2000u : kind == 2 ? 1000u : 0u;
  const unsigned have = unsigned(c.ai.x140);
  if (have < loss) loss = have, c.ai.x140 = 0;
  else c.ai.x140 = int(have - loss);
  return int(loss) > 0 ? int(loss) / 10 * 10 : int(loss);
}

// 800C3B54(table): the lasers. Per laser whose special exists:
// - on Gunship_B, its gun (DAT_803EAF14 + i) done / released (+0x20 & 0x101): the laser stays off (+0x12 = 1),
//   hidden;
// - while on (+0x12 0): the timer +0xC counts down; at 0 it flips (+0x10), takes +4 (now on) or +8 (now off), is
//   shown / hidden, and "GC_LaserBeam" plays at it when it comes on;
// - while lit (+0x10): each of players 1 / 2 (alive, AI +0x7D5 0, +0x1044 and +0x102C run out, +0xF28 bit 0x10
//   clear) whose centre (+0x90) lies within 0.5 (DAT_801D3E04) x width of the beam's line is hit (800D407C(0, c, 1));
//   unless killed: rumble 0.8 (800ABFCC; 800AC020 0.2: none), AI +0x7DD = 3 / 4 by its side, +0x78 / +0x80 = 0,
//   effect 0x40 at it (800958F8). The beam: Gunship_A (DAT_804093AC 0x4C) along z (0, 0, -1), width 0.75; elsewhere
//   from the origin through the laser (x / z, normalised; Gunship_B: players behind it skipped, the side measured
//   across it, 8000C8BC by 0x4000), width 1.25.
void lasers_update(GunshipLaser* table, int n, const int* guns, const LevelWorld& w) {
  for (int i = 0; i < n; ++i) {
    GunshipLaser& l = table[i];
    if (!NuSpecialExists(&l.sp)) continue;
    if (w.level == 0x4D && guns && guns[i] >= 0 && std::size_t(guns[i]) < ForceObjects().size() &&
        (ForceObjects()[std::size_t(guns[i])].flags & 0x101)) {
      l.s12 = 1;
      NuSpecialSetVisible(l.sp, 0);
    }
    if (l.s12 != 0) continue;
    float p[3] = {};
    special_pos(l.sp, p);  // 80013380
    l.timer -= g_frame_dt;
    if (l.timer <= 0.0f) {
      const bool was = l.s10 != 0;
      l.s10 = was ? 0 : 1;
      l.timer = was ? l.f8 : l.f4;
      NuSpecialSetVisible(l.sp, l.s10);
      if (l.s10 == 0) continue;
      sound_at("GC_LaserBeam", p);  // 8006DCD4
      if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] laser %s on\n", l.name);
    }
    if (l.s10 == 0) continue;
    float dir[3], width;
    if (CurrentLevelId() == 0x4C) {
      dir[0] = 0.0f, dir[1] = 0.0f, dir[2] = -1.0f;  // DAT_801A29A8
      width = 0.75f;                                 // DAT_801A29A4
    } else {
      dir[0] = p[0], dir[1] = 0.0f, dir[2] = p[2];
      const float len = std::sqrt(dir[0] * dir[0] + dir[2] * dir[2]);  // 8000CB74
      if (0.0f < len) dir[0] /= len, dir[2] /= len;
      width = 1.25f;  // DAT_801A29AC
    }
    for (int k = 0; k < 2; ++k) {
      Creature* c = g_players[k];
      if (!c || !(c->f20c & 0x1000000u) || c->dead || c->ai.x7d5 || 0.0f < c->x1044 || 0.0f < c->x102c ||
          (c->f28 & 0x10))
        continue;
      float d[3] = {c->mid[0] - p[0], c->mid[1] - p[1], c->mid[2] - p[2]};  // 8000EDF8
      float dot = d[0] * dir[0] + d[2] * dir[2];
      if (w.level == 0x4D) {
        if (dot < 0.0f) continue;
        const float x = d[0];
        d[0] = d[2], d[2] = -x;  // 8000C8BC(d, d, 0x4000)
        dot = d[0] * dir[0] + d[2] * dir[2];
      }
      if (!(std::fabs(dot) < 0.5f * width)) continue;  // 8000ED40
      if (CreatureTakeHit(nullptr, *c, 1) == 2) continue;  // 800D407C (2: 800D4F18, empty)
      CreatureRumble(c, 0.8f);  // 800ABFCC (800AC020(0.2): sustain 0, none)
      c->ai.x7dd = dot < 0.0f ? 3 : 4;
      c->vel[0] = 0.0f, c->vel[2] = 0.0f;  // +0x78 / +0x80
      EffectAt(LevelEffects(w), 0x40, c->mid);  // 800958F8(world +0x1B8, 0x40, +0x90)
      if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] laser %s hits player %d\n", l.name, k);
    }
  }
}

// 800C42A0 (Gunship_B +0x20).
// - The lasers (800C3B54).
// - Once DAT_8040B063 (minicut 0x39 ended): globe2 hidden, the poop obstacle's parts shown (80108A34(.., 1)).
// - State 0: after 15 s of the mode (DAT_803E04A8; with DAT_804093D4 > 2: 15 + it, at most 30; DAT_804093D4 has no
//   writer but 800CB8F0's 0) the poop gadget starts (80107A6C), the countdown is 45 s (DAT_8040B168), its display
//   reset to scale 1 / alpha 0, the camera shakes (800AFFD8(-0.3)) and the pads rumble (800AC0C0(0.8)); state 1.
// - State 1: the camera's +0x148..+0x150 = 1 (800B02E0). While the second state is 0, once all twelve cubes are done
//   / released they complete (801268CC) and the second state becomes 1; then after 1 s (DAT_8040B0C8) it is 2 and
//   minicut 0x3B is asked for. Else the countdown runs: each new second pulses the number (1.25) and ticks
//   (800E6484); at 0 both players die (800D3054(c, 2)) and lose 2000 studs (800D5378(c, 1)). Either way state 2.
int g_tock = 0;  // DAT_804096E8 (800E6484: tick / tock alternate)
void gunship_b_update() {  // 800C42A0
  GunshipBRec& g = g_gunship_b;
  const LevelWorld* w = CurrentWorld();
  if (!w) return;
  lasers_update(g.lasers, 8, g.guns, *w);
  if (g_end[3] != 0) {
    if (NuSpecialExists(&g.globe2)) NuSpecialSetVisible(g.globe2, 0);
    obstacle_parts_visible(g.poop, 1);
  }
  if (g_end[0] == 0) {
    const float limit = 15.0f;  // DAT_801A2AB0 (DAT_804093D4 > 2: + it, at most 30; never here)
    if (g.poop < 0 || std::size_t(g.poop) >= Obstacles().size()) return;
    if (g_mode_time < limit) return;
    g_end[0] = 1;
    GadgetStart(*w, Obstacles()[std::size_t(g.poop)], 0);  // 80107A6C
    g.timer = 45.0f;  // DAT_801A2AC4
    HudCountdownSet(1.0f, 0.0f);
    GameCameraShake(-0.3f, 0, nullptr);  // 800AFFD8 (DAT_801A2AD0)
    PlayersRumble(0.8f);  // 800AC0C0(0.8, 0.1)
    if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Gunship_B: countdown starts (45 s)\n");
    return;
  }
  if (g_end[0] != 1) return;
  GameCameraShakeTimed(1.0f, 1.0f, 1.0f);  // 800B02E0 (DAT_801A2AC8)
  bool done = false;
  if (g_end[1] == 0) {
    bool all = true;
    for (int r : g.cubes)
      if (r < 0 || std::size_t(r) >= ForceObjects().size() || !(ForceObjects()[std::size_t(r)].flags & 0x101)) {
        all = false;
        break;
      }
    if (all) {
      for (int r : g.cubes) ForceComplete(r);  // 801268CC
      g_end[1] = 1;  // (1.0 <= 0.0 untaken: not straight to 2)
      if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Gunship_B: all cubes done\n");
    }
  } else if (g_end[1] == 1) {
    g_end_time += g_frame_dt;  // DAT_8040B0C8
    if (1.0f <= g_end_time) g_end[1] = 2, done = true;
  }
  if (done) {
    minicut_start(0x3B, "Gunship_B: cubes done");  // 8011E9C4
  } else {
    const float t = g.timer - g_frame_dt;
    if (0.0f < t) {
      if (int(t) != int(g.timer)) {
        HudCountdownPulse(1.25f);  // DAT_801A2AE0
        g_tock = g_tock == 0 ? 1 : 0;
        SfxPlayName(g_tock != 0 ? "CountdownTimerTock" : "CountdownTimerTick", nullptr);  // 800E6484
      }
      g.timer = t;
      return;
    }
    g.timer = t;
    for (int k = 0; k < 2; ++k)
      if (Creature* c = g_players[k]) {
        CreatureKill(*c, 2);  // 800D3054(c, 2)
        if (c->f20c & 0x1000000u) studs_lose(*c, 1);
      }
    if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Gunship_B: countdown ran out\n");
  }
  g_end[0] = 2;
}

// 800CE18C (Gunship_B +0x2C): the countdown while running (state 1, more than 0 left): its whole seconds + 1.
void gunship_b_2d() {
  if (g_phase != 1) return;  // (text: the port's phase 1)
  if (g_end[0] == 1 && 0.0f < g_gunship_b.timer) HudCountdown(int(g_gunship_b.timer) + 1, 0, 0);
}

// Gunship_A (record 801D9AC0: +0x18 800CE080, +0x1C 800CE11C, +0x20 800C3EEC). The laser table 801D6648: 14 lasers
// laser1..laser15 without laser6 (on 1.0 s, off 1.0 s), their specials at 803EAD24 + i x 0xC.
GunshipLaser g_gunship_a[14] = {{"laser1"},  {"laser2"},  {"laser3"},  {"laser4"},  {"laser5"},
                                {"laser7"},  {"laser8"},  {"laser9"},  {"laser10"}, {"laser11"},
                                {"laser12"}, {"laser13"}, {"laser14"}, {"laser15"}};

// 800CE080 (+0x18): each laser's special (80012D00, warning) hidden with +0x12 = 0 when found.
void gunship_a_start() {
  const LevelWorld* w = CurrentWorld();
  int found = 0;
  for (GunshipLaser& l : g_gunship_a) {
    l.sp = NuSpecial{};
    if (w) NuSpecialFind(w->scene.get(), &l.sp, l.name, 1);
    if (NuSpecialExists(&l.sp)) {
      NuSpecialSetVisible(l.sp, 0);
      l.s12 = 0;
      ++found;
    }
  }
  if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Gunship_A start: %d lasers\n", found);
}

// 800CE11C (+0x1C): the lasers reset (800C3A24: hidden, the delays i x 0.1).
void gunship_a_mode() { lasers_reset(g_gunship_a, 14, 0x4C); }

// 800C3EEC (+0x20): the lasers (800C3B54). With the end state 0, the first player (801D5338, then 801D533C) on sock 0
// (+0x601) past 12.1 along it (+0x62C, DAT_801A29C8): the checkpoint door gunshipa_mid (800CCA04 -> 800CC3FC), end
// state 1, rumble (800AC0C0(0.0, 0.1): DAT_801A29CC / D0).
void gunship_a_update() {
  const LevelWorld* w = CurrentWorld();
  if (!w) return;
  lasers_update(g_gunship_a, 14, nullptr, *w);
  if (g_end[0] != 0) return;
  bool past = false;
  for (int k = 0; k < 2 && !past; ++k)
    past = g_players[k] && SocksPlayerSock(k) == 0 && 12.1f < SocksPlayerPlace(k);
  static int calls = 0;  // LSW_GUNSHIP_A_PAST=<call>: counted as past 12.1 at that call (test; not in the original)
  if (const char* e = std::getenv("LSW_GUNSHIP_A_PAST"); e && ++calls >= std::atoi(e)) past = true;
  if (!past) return;
  LevelCheckpoint(LevelDoorFind("gunshipa_mid"));
  g_end[0] = 1;
  PlayersRumble(0.0f);
  if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Gunship_A: past 12.1 on sock 0, checkpoint gunshipa_mid\n");
}

void gunship_b_mode() {  // 800CE144
  g_end[1] = 0, g_end[0] = 0;
  g_gunship_b.timer = 0.0f;  // DAT_801A4EE0
  lasers_reset(g_gunship_b.lasers, 8, 0x4D);
}

// Vader_A (level 0x70): the control room roof. Record 802E0BBC (0x28 bytes, cleared by the start): +0 InControlRoom,
// +4 the timer (802E0BC0), +8 the stage (short 802E0BC4: 0 not started, 1..2 collapsing, 3 down), +0xA the pulse flag
// (802E0BC6), +0x10..+0x1C the Force records prop_2/4/6/8, +0x20 the Bigjump_0 locator, +0x24 the mode flag (802E0BE0).
struct VaderA {
  float* in_control_room = nullptr;
  float timer = 0.0f;
  int stage = 0;
  int pulse = 0;
  int prop[4] = {-1, -1, -1, -1};
  int bigjump = -1;
  int mode = 0;
  int bolt[2] = {-1, -1};  // DAT_803EAEC4 / 803EAEC8
};
VaderA g_vader_a;
const float kVaderARoof[3] = {30.0f, 15.0f, 0.0f};  // DAT_801D687C: the start time, then the next collapse below

// The obstacle's chain set (80105500(world, +0x71, +0x72, 0)) and its gadget started (80107A6C).
void vader_a_collapse(const LevelWorld& w, const char* name) {
  const int i = ObstacleIndex(name);  // 80108E6C
  if (i < 0 || std::size_t(i) >= Obstacles().size()) return;
  Obstacle& o = Obstacles()[std::size_t(i)];
  ObstacleChainSet(w, std::int8_t(o.chain[0]), std::int8_t(o.chain[1]));
  GadgetStart(w, o, 0);
  if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Vader_A: %s\n", name);
}

// 800CEE40 (+0x18): the record cleared, Bigjump_0 (8008F720), InControlRoom = 0 (8008FA0C, 801A4F04), the Force
// records bolt_1 / bolt_2 (8012724C).
void vader_a_start() {
  g_vader_a = VaderA{};
  g_vader_a.bigjump = diner_locator(AISys(), "Bigjump_0");
  g_vader_a.in_control_room = AIMessageValue("InControlRoom");
  if (g_vader_a.in_control_room) *g_vader_a.in_control_room = 0.0f;
  g_vader_a.bolt[0] = ForceFind("bolt_1");
  g_vader_a.bolt[1] = ForceFind("bolt_2");
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Vader_A: Bigjump_0 %d, InControlRoom %s, bolts %d %d\n", g_vader_a.bigjump,
                 g_vader_a.in_control_room ? "found" : "none", g_vader_a.bolt[0], g_vader_a.bolt[1]);
}

}  // namespace

int StudsLose(Creature& c, int kind) { return studs_lose(c, kind); }  // 800D5378

// 800C62A0: the roof starts to fall (a level door into Vader_A with the stage 0, level_doors.cpp; the mode callback
// with it started). The current path's link Block1_a -> Block1_b (8008A6D4) gets 0x80000000 on its direction word;
// roof_colapse1; the Force records prop_2/4/6/8; stage 1, the timer 30 s (DAT_801D687C); InControlRoom = 1
// (DAT_801A2DB8); every special named with "wobble" (80012E94, up to 100) hidden (80013200).
int VaderARoofStage() { return g_vader_a.stage; }
void KaminoAAreaStart() { g_kamino_a_studs = 0.0f; }  // 800C9238's DAT_8040A684 = 0.0

void VaderARoofStart() {
  const LevelWorld* w = CurrentWorld();
  if (!w) return;
  if (AiSys* s = AISys(); s && std::size_t(s->cur_path) < s->paths.size()) {
    int dir = 0;
    const int li = AIPathFindLink(s, s->cur_path, "Block1_a", "Block1_b", &dir);
    if (li >= 0) {
      AiLink& l = s->paths[std::size_t(s->cur_path)].links[std::size_t(li)];
      std::int32_t& v = dir ? l.f8 : l.f4;
      v = std::int32_t(std::uint32_t(v) | 0x80000000u);
    }
  }
  vader_a_collapse(*w, "roof_colapse1");
  static const char* const kProps[4] = {"prop_2", "prop_4", "prop_6", "prop_8"};
  for (int i = 0; i < 4; ++i) g_vader_a.prop[i] = ForceFind(kProps[i]);
  g_vader_a.stage = 1;
  g_vader_a.timer = kVaderARoof[0];
  if (g_vader_a.in_control_room) *g_vader_a.in_control_room = 1.0f;
  static NuSpecial wobble[100];
  const int n = NuSpecialFindMulti(w->scene.get(), wobble, "wobble", 100);
  for (int i = 0; i < n; ++i) NuSpecialSetVisible(wobble[i], 0);
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Vader_A: roof starts (props %d %d %d %d), %d wobble specials hidden\n",
                 g_vader_a.prop[0], g_vader_a.prop[1], g_vader_a.prop[2], g_vader_a.prop[3], n);
}

namespace {

// 800CEEF0 (+0x1C): the countdown display reset (800D7ED8(0, 0, 1)); the roof again when started; the mode flag.
void vader_a_mode() {
  HudCountdown(0, 0, 1);
  if (g_vader_a.stage != 0) VaderARoofStart();
  g_vader_a.mode = 1;
}

// 800C6430 (+0x20):
// - After a mode start: each player with +0x20C negative (f20c bit 31) snapped to the floor (800ABA9C(c, 1)).
// - Bigjump_0 follows the lead player's feet (DAT_80409004 +0x1AC) while it stands on a platform (+0x282).
// - While the roof falls (stage 1..2) the timer runs down; each prop record used (+0x20 & 1) adds 20 s
//   (DAT_80409364), pulses the display and is dropped. Below the stage's mark (DAT_801D687C[stage]) the next part
//   falls: roof_colapse2, then roof_colapse3 with 2 s left (DAT_801A2DDC) and the scripted camera (800B01C4(0, 2,
//   0, 0.5, (0, 0.88, -12.4), (0, 2, -17.4), none, borders)); the stage goes up. A pulse or a new whole second
//   ticks (800E6484). Stage 3: at 0 the lead player dies (800D3054(c, 2)).
// - The end (DAT_8040B060): both bolt records used (+0x20 & 0x101): both completed (801268CC), state 2 at once
//   (the 1 branch needs 0 < 0: untaken).
void vader_a_update() {
  VaderA& v = g_vader_a;
  const LevelWorld* w = CurrentWorld();
  if (!w) return;
  if (v.mode != 0) {
    v.mode = 0;
    for (Creature* c : g_players)
      if (c && (c->f20c & 0x80000000u)) CreatureSnapToFloor(*c, 1);
  }
  static int calls = 0;  // LSW_VADER_A_ROOF=<call>: the roof started at that update call (test; not in the original)
  if (const char* e = std::getenv("LSW_VADER_A_ROOF"); e && ++calls == std::atoi(e) && v.stage == 0) VaderARoofStart();
  AiSys* s = AISys();
  Creature* lead = s ? s->p1 : nullptr;  // DAT_80409004
  if (v.bigjump >= 0 && lead && lead->platform != -1 && std::size_t(v.bigjump) < s->locators.size()) {
    AiLocator& loc = s->locators[std::size_t(v.bigjump)];
    for (int k = 0; k < 3; ++k) loc.pos[k] = lead->foot[k];
  }
  if (v.stage != 0) {
    const float before = v.timer;
    v.timer -= g_frame_dt;
    if (v.stage < 3) {
      for (int& r : v.prop)
        if (r >= 0 && std::size_t(r) < ForceObjects().size() && (ForceObjects()[std::size_t(r)].flags & 1)) {
          v.pulse = 1;
          v.timer += 20.0f;  // DAT_80409364
          if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Vader_A: prop %d used, +20 s\n", r);
          r = -1;
        }
      if (v.timer < kVaderARoof[v.stage]) {
        if (v.stage == 1) {
          vader_a_collapse(*w, "roof_colapse2");
        } else if (v.stage == 2) {
          v.timer = 2.0f;  // DAT_801A2DDC
          static const float kCam[3] = {0.0f, 0.88f, -12.4f}, kTgt[3] = {0.0f, 2.0f, -17.4f};  // 801D6888 / 94
          GameCameraScripted(0.0f, 2.0f, 0.0f, 0.5f, kCam, kTgt, nullptr, 1);
          vader_a_collapse(*w, "roof_colapse3");
        }
        ++v.stage;
      }
      if (v.pulse != 0 || (0.0f < v.timer && int(before) != int(v.timer))) {
        g_tock = g_tock == 0 ? 1 : 0;
        SfxPlayName(g_tock != 0 ? "CountdownTimerTock" : "CountdownTimerTick", nullptr);  // 800E6484
      }
    } else if (v.timer <= 0.0f && lead) {
      const bool was_dead = lead->dead;
      CreatureKill(*lead, 2);
      if (LevelCallbacksTrace() && !was_dead) std::fprintf(stderr, "[level cb] Vader_A: the roof is down, lead player killed\n");
    }
  }
  if (g_end[0] == 0) {
    for (int r : v.bolt)
      if (r < 0 || std::size_t(r) >= ForceObjects().size() || !(ForceObjects()[std::size_t(r)].flags & 0x101)) return;
    for (int r : v.bolt) ForceComplete(r);
    if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Vader_A: both bolts done\n");
  } else if (g_end[0] == 1) {
    g_end_time += g_frame_dt;  // DAT_8040B0C8
    if (g_end_time < 0.0f) return;
  } else {
    return;
  }
  g_end[0] = 2;
}

// 800CEF44 (+0x2C): while the roof falls (stage 1..2), its whole seconds + 1 with the pulse (800D7ED8), the pulse
// cleared.
void vader_a_2d() {
  if (g_phase != 1) return;  // (text: the port's phase 1)
  if (g_vader_a.stage != 0 && g_vader_a.stage < 3) {
    HudCountdown(int(g_vader_a.timer) + 1, g_vader_a.pulse, 0);
    g_vader_a.pulse = 0;
  }
}

// Cruiser_C (record 801DA3F0: +0x1C 800CE408, +0x20 800C4758, +0x24 800CE558, +0x2C 800CE43C). Record 802E0B9C
// (0x14 bytes): +0 the message DookuFight, +4 Dooku (type 0xE), +8 the message FreePalpatine, +0xC Palpatine (type
// 100), +0x10 the locator Palpatine. Each is looked up by the update while still 0.
struct CruiserC {
  float* dooku_fight = nullptr;
  Creature* dooku = nullptr;
  float* free_palpatine = nullptr;
  Creature* palpatine = nullptr;
  int locator = 0;  // (0 = not looked up, as the original's null pointer; else index + 1)
};
CruiserC g_cruiser_c;

// 800CE408 (+0x1C): the record cleared (80155D54(&DAT_802E0B9C, 0, 0x14)).
void cruiser_c_mode() { g_cruiser_c = CruiserC{}; }

// 800C4758 (+0x20): the lookups still missing: FreePalpatine (8008FA44), Palpatine (800D515C(100, 0, 1)), the locator
// Palpatine (8008F720), DookuFight, Dooku (800D515C(0xE, 1, 1)). Then, not in free play (DAT_804091F8), while
// FreePalpatine is below 2 (DAT_801A2B3C): Palpatine at the locator (+0x6C = locator +0x10..+0x18) facing its angle
// (+0x27E = locator +0x1E: the low half of the int16 read).
void cruiser_c_update() {
  CruiserC& c = g_cruiser_c;
  if (!c.free_palpatine) c.free_palpatine = AIMessageValue("FreePalpatine");
  if (!c.palpatine) c.palpatine = CreatureFindType(100, 0, true);
  AiSys* s = AISys();
  if (!c.locator) c.locator = diner_locator(s, "Palpatine") + 1;
  if (!c.dooku_fight) c.dooku_fight = AIMessageValue("DookuFight");
  if (!c.dooku) c.dooku = CreatureFindType(0xE, 1, true);
  static int traced = 0;
  if (LevelCallbacksTrace() && traced != (c.palpatine ? 1 : 0) + (c.dooku ? 2 : 0)) {
    traced = (c.palpatine ? 1 : 0) + (c.dooku ? 2 : 0);
    std::fprintf(stderr, "[level cb] Cruiser_C: Palpatine %s, locator %d, Dooku %s, FreePalpatine %g, DookuFight %g\n",
                 c.palpatine ? "found" : "none", c.locator - 1, c.dooku ? "found" : "none",
                 c.free_palpatine ? *c.free_palpatine : -1.0f, c.dooku_fight ? *c.dooku_fight : -1.0f);
  }
  if (GameFreePlay() || !c.palpatine || !c.locator || !c.free_palpatine || !(*c.free_palpatine < 2.0f)) return;
  if (!s || std::size_t(c.locator - 1) >= s->locators.size()) return;
  const AiLocator& loc = s->locators[std::size_t(c.locator - 1)];
  for (int k = 0; k < 3; ++k) c.palpatine->pos[k] = loc.pos[k];
  c.palpatine->ry = std::uint16_t(loc.angle);
}

// 800CE43C (+0x2C): Dooku found and DookuFight exactly 1.0 (DAT_801A4EF0): his boss icon and hearts (800D95B8(Dooku)).
void cruiser_c_2d() {
  if (g_phase != 0 || !g_cruiser_c.dooku || !g_cruiser_c.dooku_fight || *g_cruiser_c.dooku_fight != 1.0f) return;
  if (const LevelWorld* w = CurrentWorld()) HudBossDraw(*w, *g_cruiser_c.dooku);
}

// Kashyyyk_A (record 801DAA80). DAT_803EAEC4: the Force record mach_form_a1; DAT_8040934C / 50: the messages
// TotalWookies / WookiesToRescue; DAT_80409354: minicut 0x50's instance until it has finished.
struct KashA {
  int machine = -1;
  float* total = nullptr;
  float* rescued = nullptr;
  NuGCutInstance* cut = nullptr;
};
KashA g_kash_a;

// 800CE948 (+0x18): the Force record mach_form_a1 (8012724C).
void kash_a_start() {
  g_kash_a.machine = ForceFind("mach_form_a1");
  if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Kashyyyk_A start: mach_form_a1 %d\n", g_kash_a.machine);
}

// 800CE980 (+0x1C): the messages TotalWookies / WookiesToRescue (8008FA44, found or made) and minicut 0x50's
// instance (8011EBF4).
void kash_a_mode() {
  g_kash_a.total = AIMessageValue("TotalWookies");
  g_kash_a.rescued = AIMessageValue("WookiesToRescue");
  g_kash_a.cut = MinicutInstance(0x50);
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Kashyyyk_A mode: TotalWookies %s, WookiesToRescue %s, minicut 0x50 %s\n",
                 g_kash_a.total ? "found" : "none", g_kash_a.rescued ? "found" : "none", g_kash_a.cut ? "found" : "none");
}

// 800C4FDC (+0x20):
// - Until pick-up flag 0 (803EAF84) is set: the machine record used (+0x20 & 0x101) -> completed (801268CC), end state
//   2 at once (DAT_801A2BD8 = 0: state 1 would wait for DAT_8040B0C8); then flag 0 set and its minikits shown
//   (8013F0AC(0)).
// - Minicut 0x50 finished (+0x88 & 0x80000): every player (801D5338, 8 slots) of type 0xF gets its AI record's +0x7CB
//   = 0; the instance dropped.
void kash_a_update() {
  if (!PickupFlag(0)) {
    bool done = false;
    if (g_end[0] == 0) {
      const std::vector<ForceObj>& objs = ForceObjects();
      const int r = g_kash_a.machine;
      if (r >= 0 && std::size_t(r) < objs.size() && (objs[std::size_t(r)].flags & 0x101)) {
        ForceComplete(r);
        g_end[0] = 2, done = true;  // (0 <= 0)
      }
    } else if (g_end[0] == 1) {
      g_end_time += g_frame_dt;
      if (0.0f <= g_end_time) g_end[0] = 2, done = true;
    }
    if (done) {
      PickupFlagSet(0);
      PickupsAppear(0);
      if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Kashyyyk_A: mach_form_a1 used, minikits 0 shown\n");
    }
  }
  if (g_kash_a.cut && (g_kash_a.cut->flags & 0x80000u)) {
    for (Creature* c : g_players)
      if (c && c->type == 0xF) c->ai.x7cb = 0;
    g_kash_a.cut = nullptr;
    if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Kashyyyk_A: minicut 0x50 finished, type 0xF x7cb = 0\n");
  }
}

// 800C5174 (+0x2C): with TotalWookies above 0 (DAT_801A2BE8) and WookiesToRescue above 0: min(Total, 3) Wookiee icons
// (type 0x63, the shorts at DAT_801A2BDC), the first min(ToRescue, 3) at full alpha, the rest dimmed (the bytes at
// DAT_801A2BE2 = 1, 1, 1 with those cleared), 800D963C.
void kash_a_2d() {
  if (g_phase != 0) return;  // (specials: the port's phase 0)
  const KashA& k = g_kash_a;
  if (!k.total || !(0.0f < *k.total) || !k.rescued || !(0.0f < *k.rescued)) return;
  const int n = std::min(int(*k.total), 3);
  const int lit = std::min(int(*k.rescued), 3);
  const std::int16_t types[3] = {0x63, 0x63, 0x63};
  std::uint8_t dim[3] = {1, 1, 1};
  for (int i = 0; i < lit; ++i) dim[i] = 0;
  if (const LevelWorld* w = CurrentWorld()) HudIconRow(*w, types, dim, n);
}

// Retake_G (record 801D83C8; +0x24 800CD55C = a split preload).
struct RetakeG {
  int door = -1;            // DAT_803EAE44: the obstacle r2_door_01 (80108E6C)
  float* total = nullptr;   // DAT_80409224: the script message TotalGuards (8008FA44)
  float* rescue = nullptr;  // DAT_80409228: GuardsToRescue
};
RetakeG g_retake_g;

// 800CD280 (+0x18).
void retake_g_start() {
  g_retake_g.door = ObstacleIndex("r2_door_01");
  if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Retake_G start (800CD280): r2_door_01 %d\n", g_retake_g.door);
}

// 800CD234 (+0x1C).
void retake_g_mode() {
  g_retake_g.total = AIMessageValue("TotalGuards");
  g_retake_g.rescue = AIMessageValue("GuardsToRescue");
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Retake_G mode (800CD234): TotalGuards %s, GuardsToRescue %s\n",
                 g_retake_g.total ? "found" : "none", g_retake_g.rescue ? "found" : "none");
}

// 800BCFAC (+0x20). End state 0: once the door is open (obstacle +0x18 & 0x20), state 1 with the timer at 0.0
// (DAT_801A1E84). State 1: the timer runs (DAT_80408E9C); at 3.0 (DAT_801A1E88) state 2 and the level ends:
// DAT_80408F2C = 1 and, in story, level 0x2A; in free play the area's status level (else 0x7B; 0x7E in the demo).
void retake_g_update() {
  RetakeG& g = g_retake_g;
  if (const char* s = std::getenv("LSW_RETAKE_G_DOOR")) {  // (test only: the door opened at this call)
    static int calls = 0;
    if (++calls == std::atoi(s) && g.door >= 0) Obstacles()[std::size_t(g.door)].flags |= 0x20;
  }
  if (g_end[0] == 0) {
    if (g.door < 0 || !(Obstacles()[std::size_t(g.door)].flags & 0x20)) return;
    g_end[0] = 1;
    g_end_time = 0.0f;
    if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Retake_G (800BCFAC): r2_door_01 open\n");
    return;
  }
  if (g_end[0] != 1) return;
  g_end_time += g_frame_dt;
  if (g_end_time < 3.0f) return;
  g_end[0] = 2;
  if (!GameFreePlay()) {
    level_done(0x2A);
  } else if (const LevelWorld* w = CurrentWorld()) {
    level_done(LevelAreaExitLevel(*w));
  }
}

// 800BD100 (+0x2C): with TotalGuards and GuardsToRescue above 0.0 (DAT_801A1EA0), min(Total, 6) guard icons (type
// 0x12, the shorts at DAT_801A1E8C), the first min(ToRescue, 6) at full alpha, the rest dimmed (the bytes at
// DAT_801A1E98 = 1 x 6 with those cleared), 800D963C.
void retake_g_2d() {
  if (g_phase != 0) return;  // (specials: the port's phase 0)
  const RetakeG& g = g_retake_g;
  if (!g.total || !(0.0f < *g.total)) return;
  const int n = std::min(int(*g.total), 6);
  if (!g.rescue || !(0.0f < *g.rescue)) return;
  const int lit = std::min(int(*g.rescue), 6);
  const std::int16_t types[6] = {0x12, 0x12, 0x12, 0x12, 0x12, 0x12};
  std::uint8_t dim[6] = {1, 1, 1, 1, 1, 1};
  for (int i = 0; i < lit; ++i) dim[i] = 0;
  if (const LevelWorld* w = CurrentWorld()) HudIconRow(*w, types, dim, n);
}

// Kashyyyk_B (record 801DAB10). 803ED2C0 + i x 0xC: the specials mine_01..mine_06; DAT_803ED308 + i x 4: their
// antinodes (AIAntinodeAdd, radius DAT_80409358 = 0.75); 803EAD24: the special carrot_poop.
struct KashB {
  NuSpecial mine[6];
  AiAntinode* node[6] = {};
  NuSpecial poop;
};
KashB g_kash_b;

// 800CE9DC (+0x18): mine_0<i+1> found (80012D00, 801541B4 "mine_0%d") -> an antinode at its position (80013380,
// 8008EFD0(0.75)), else none; carrot_poop.
void kash_b_start() {
  const LevelWorld* w = CurrentWorld();
  g_kash_b = KashB{};
  if (!w) return;
  int n = 0;
  for (int i = 0; i < 6; ++i) {
    char name[16];
    std::snprintf(name, sizeof name, "mine_0%d", i + 1);
    if (NuSpecialFind(w->scene.get(), &g_kash_b.mine[i], name, 1)) {
      float p[3];
      NuSpecialTranslation(g_kash_b.mine[i], p);
      g_kash_b.node[i] = AIAntinodeAdd(0.75f, p);
      ++n;
    }
  }
  NuSpecialFind(w->scene.get(), &g_kash_b.poop, "carrot_poop", 1);
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Kashyyyk_B start: %d mines with antinodes, carrot_poop %s\n", n,
                 NuSpecialExists(&g_kash_b.poop) ? "found" : "none");
}

// 800C525C (+0x20):
// - While pick-up flag 0 (803EAF84) is clear: carrot_poop's animation stopped (+0x50 bit 31 clear) past frame 1.0
//   (DAT_801A2C04) -> pick-up flag 1 (803EAF85) set and the flag-0 minikits shown (8013F0AC(0)). (As written: the
//   test is flag 0 and the store flag 1, so it repeats every frame after.)
// - Each mine: drawn (800131B8) with no antinode -> one at its position (8008EFD0(0.75)); hidden with one -> freed
//   (8008F090).
void kash_b_update() {
  if (!PickupFlag(0) && NuSpecialExists(&g_kash_b.poop)) {
    const NuInstAnim* a = NuSpecialAnim(g_kash_b.poop);
    if (a && !(a->flags & 0x80000000u) && 1.0f < a->time) {
      PickupFlagSet(1);
      PickupsAppear(0);
      static bool once = false;
      if (LevelCallbacksTrace() && !once) {
        once = true;
        std::fprintf(stderr, "[level cb] Kashyyyk_B: carrot_poop done (frame %.2f), flag 1, minikits 0 shown\n", a->time);
      }
    }
  }
  for (int i = 0; i < 6; ++i) {
    if (NuSpecialVisible(g_kash_b.mine[i])) {
      if (!g_kash_b.node[i]) {
        float p[3];
        NuSpecialTranslation(g_kash_b.mine[i], p);
        g_kash_b.node[i] = AIAntinodeAdd(0.75f, p);
        if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Kashyyyk_B: mine %d shown, antinode made\n", i + 1);
      }
    } else if (g_kash_b.node[i]) {
      AIAntinodeRemove(g_kash_b.node[i]);
      g_kash_b.node[i] = nullptr;
      if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Kashyyyk_B: mine %d gone, antinode freed\n", i + 1);
    }
  }
}

// Kashyyyk_C (record 801DABD0). DAT_803EAEC4: the Force record raft1.
int g_kash_c_raft = -1;

// 800CEA9C (+0x18): the Force record raft1 (8012724C).
void kash_c_start() {
  g_kash_c_raft = ForceFind("raft1");
  if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Kashyyyk_C start: raft1 %d\n", g_kash_c_raft);
}

// 800C535C (+0x20): until pick-up flag 2 (803EAF86) is set: the raft record used (+0x20 & 0x101) -> completed
// (801268CC) and, with no delay (DAT_801A2C10 = 0), end state 2 at once (state 1 waits on DAT_8040B0C8 to 0); then
// flag 2 set and those minikits shown (8013F0AC(2)).
void kash_c_update() {
  static int calls = 0;  // LSW_KASH_C_RAFT=<call>: raft1 marked used (+0x20 |= 1) at that call (test; not in the original)
  if (const char* e = std::getenv("LSW_KASH_C_RAFT"); e && ++calls == std::atoi(e) && g_kash_c_raft >= 0 &&
      std::size_t(g_kash_c_raft) < ForceObjects().size())
    ForceObjects()[std::size_t(g_kash_c_raft)].flags |= 1;
  if (PickupFlag(2)) return;
  bool done = false;
  if (g_end[0] == 0) {
    const std::vector<ForceObj>& objs = ForceObjects();
    const int r = g_kash_c_raft;
    if (r < 0 || std::size_t(r) >= objs.size() || !(objs[std::size_t(r)].flags & 0x101)) return;
    ForceComplete(r);
    g_end[0] = 2, done = true;  // (0 <= 0)
  } else if (g_end[0] == 1) {
    g_end_time += g_frame_dt;
    if (0.0f <= g_end_time) g_end[0] = 2, done = true;
  }
  if (!done) return;
  PickupFlagSet(2);
  PickupsAppear(2);
  if (LevelCallbacksTrace()) std::fprintf(stderr, "[level cb] Kashyyyk_C: raft1 used, minikits 2 shown\n");
}

}  // namespace

// For 800B6BBC (a bolt against the parts): a boulder part is one with the move callback 800C5640; a bolt that hits
// one calls 800C582C(p, 0) directly (the part keeps its alive bit: its next move finds it gone and removes it).
int KashyyykDBallIndex(const Part& p) { return kashyyyk_d_index(p); }
Part* KashyyykDBallPart(int i) { return i < 0 || i > 2 ? nullptr : g_kashyyyk_d.parts[i]; }
bool PartIsKashyyykBoulder(const Part& p) { return p.move == kashyyyk_d_boulder_move; }
void KashyyykBoulderShot(Part& p) { kashyyyk_d_boulder_remove(p, 0); }

namespace {

// ---- The pod races (podrace.c: PodRace_A 0x1D, PodRace_B 0x1B, PodRace_C 0x1C; part 149) ----
// The race block DAT_80409C94 = world +0x198C (0xB020 bytes; "Podrace not working" when missing). The port keeps the
// fields read here: +0xB000 the start countdown, +0xB004 the race clock, +0xB008 the time left, +0xB00C the time limit,
// +0xB010 its most, +0xB014 its step, +0xB018 every how many runs out, +0xB01C how many ran out. +0xA600 holds 16
// pod records of 0xA0 (+0x94 in use: 8014DDEC each frame), filled by the pod creation 8014F3EC (8014F86C: not ported);
// +0x524 the splines (80142BA8; part 152). 8014D490 the mines (part 153).
struct PodRaceRec {  // DAT_80407300: 0x40 records of 0x1C, drawn by PodRace_A's draw callback with special DAT_804072F4
  int on = 0;                        // +0x00
  float pos[3] = {};                 // +0x04
  float t = 0.0f;                    // +0x10 (how long it has grown: 8014D7C8)
  float scale = 0.0f;                // +0x14
  std::uint16_t rx = 0, ry = 0;      // +0x18 / +0x1A
};
struct PodRace {
  float b000 = 0, b004 = 0, b008 = 0, b00c = 0, b010 = 0, b014 = 0;
  int b018 = 0, b01c = 0;
  bool block = false;                // (DAT_80409C94 != 0: set by a race's start)
  int out_of_time = 0;               // DAT_80409C98
  int shown_second = -1;             // DAT_8040A810
  float a814 = 0, a818 = 0, a81c = 0;  // DAT_8040A814 / 818 / 81C: the lap sign, the time left and the countdown fades
  Creature* lead = nullptr;          // DAT_80409C90 (the pacemaker pod: CreatePod)
  float afa4 = 0;                    // DAT_8040AFA4 (the lead marker's pulse)
  NuSpecial boosts[17];              // DAT_803EAD24 (0xC each; B: [0] collapsing_mush, C: boost01..boost010)
  NuSpecial marker;                  // DAT_804072F4 (the special "mine": 8014D490)
  PodRaceRec recs[0x40];
  float a00 = 0;                     // DAT_80407A00 (the marker's radius)
  int nomine[10] = {};               // DAT_80407A08 (the "nomine_%d" areas)
  int a30 = 0;                       // DAT_80407A30 (their count)
  int a32 = 0, a34 = 0;              // DAT_80407A32 / A34 (MINE_POP, POD_MINE_PART: -1 none)
  float a04 = 0, a38 = 0;            // DAT_80407A04 / 80407A38 (8014D0A8 .. 8014D7C8's)
  int b2dc = 0;                      // DAT_8040B2DC
  // PodRace_B's second-race cut machine: DAT_80409CF8 (minicut 0x17's instance), DAT_80409CFC (set by the script
  // action MushroomCollapse 8014EDCC, lap 2), DAT_80409D00 / D04 (65 / 85, the camera record's
  // +0xAC (803E01C4) past which minicut 0x17 / the end come), DAT_80409D08 / D0C / D10 / D14 (15 / 15 / 15 / 1: the
  // cut's time, its most, its timer, its step), DAT_8040A820 / A824 (the runs, every how many).
  NuGCutInstance* cut17 = nullptr;
  int cfc = 0;
  float d00 = 65.0f, d04 = 85.0f, d08 = 15.0f, d0c = 15.0f, d10 = 15.0f, d14 = 1.0f;
  int a820 = 0, a824 = 1;
};
PodRace g_podrace;
}  // namespace
Creature* PodRaceLead() { return g_podrace.lead; }  // DAT_80409C90
bool PodRaceOutOfTime() { return g_podrace.out_of_time != 0; }  // DAT_80409C98
namespace {
NuSpecial g_seb_mine;  // DAT_802E9C28 (8014F86C's "mine")

bool podrace_trace() {  // (not in the original)
  static const bool t = std::getenv("LSW_TRACE_PODRACE") != nullptr;
  return t;
}

// ---- The race splines and pods (part 152) ----
// The spline table at block +0x524 (32 entries of 0x530; 80142BA8(block, 0x20) from the level's .FSP): +0x000 the points
// {x, y, z, w} (at most 64), +0x400 their count, +0x408 a float, +0x40C a float (version 2), +0x410 the length,
// +0x414 the length to the end of each point's span (version 4: read; else measured), +0x514 / +0x51C / +0x520 ints
// (versions 2 / 3; before 3: +0x51C -1, +0x520 the index), +0x524 the id (spline_id=), +0x528 1.
struct PodSpline {
  float pts[64][4] = {};
  int count = 0;
  float x408 = 0, x40c = 0, length = 0;
  float cum[64] = {};
  int x514 = 0, x51c = 0, x520 = 0, id = 0, x528 = 0;
};
// A pod record (+0xA600, 16 of 0xA0): +0x00 its matrix, +0x40 the velocity, +0x50 the point aimed at, +0x60 the last
// step, +0x70 / +0x74 the pitch / yaw of 8014DB7C, +0x7C the speed, +0x80 the spline, +0x84 the parameter aimed at,
// +0x88 the type, +0x8C the start, +0x90 the creature, +0x94 in use.
struct PodRecord {
  float m[4][4] = {};
  float vel[4] = {}, target[4] = {}, step[4] = {};
  int pitch = 0, yaw = 0;
  float speed = 0;
  const PodSpline* spline = nullptr;
  float t = 0;
  int type = 0;
  float start = 0;
  Creature* c = nullptr;
  bool used = false;
};
PodSpline g_pod_splines[32];
PodRecord g_pod_recs[16];

// 801425D0(t, spline, out): the Catmull-Rom point at t (0..1 over count - 1 spans): u = t (count - 1), span i = (int)u,
// f = u - i; p0 = the point before (before the first: the first + 10 x the unit vector away from the second), p1, p2
// the span's ends, p3 the point after (past the last: the last + 10 x the unit vector from the one before it, its w);
// out = 0.5 (2 p1 + (p2 - p0) f + (2 p0 - 5 p1 + 4 p2 - p3) f^2 + (3 (p1 - p2) - p0 + p3) f^3), w from p1 to p2.
// (Past the end the original reads the entry beyond its points; here a zero point.)
void pod_spline_eval(float t, const PodSpline& s, float out[4]) {
  static const float kZero[4] = {};
  auto pt = [&](int i) -> const float* { return 0 <= i && i < 64 ? s.pts[i] : kZero; };
  auto unit10 = [](const float* a, const float* b, float* o) {  // 8000CB74 + 8000CA1C(10): 10 (a - b) / |a - b|
    float d[3] = {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
    const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    const float k = 0.0f < l ? 1.0f / l : 1.0f;  // (8000CB74's threshold: unchanged when 0)
    for (int k3 = 0; k3 < 3; ++k3) o[k3] = d[k3] * k * 10.0f;  // DAT_801AF3B8
  };
  const int n = s.count - 1;
  const float u = t * float(n);
  int i = int(u);
  const float f = u - float(i);
  float before[4], after[4];
  const float* p0;
  if (i < 1) {
    i = 0;
    unit10(pt(0), pt(1), before);
    for (int k = 0; k < 3; ++k) before[k] += pt(0)[k];
    before[3] = pt(0)[3];
    p0 = before;
  } else {
    if (n < i) i = s.count;
    p0 = pt(i - 1);
  }
  const float* p1 = pt(i);
  const float* p2 = pt(i + 1);
  const float* p3;
  if (i < s.count - 2) {
    p3 = pt(i + 2);
  } else {
    unit10(pt(s.count - 1), pt(s.count - 2), after);
    for (int k = 0; k < 3; ++k) after[k] += pt(s.count - 1)[k];
    after[3] = pt(s.count - 1)[3];
    p3 = after;
  }
  const float f2 = f * f, f3 = f2 * f;
  for (int k = 0; k < 3; ++k) {
    const float a = (p2[k] - p0[k]) * f;
    const float b = (p0[k] + p0[k] - p1[k] * 5.0f + p2[k] * 4.0f - p3[k]) * f2;  // DAT_801AF3BC / 801AF3C0
    const float c = ((p1[k] - p2[k]) * 3.0f - p0[k] + p3[k]) * f3;               // DAT_801AF3C4
    out[k] = (p1[k] + p1[k] + a + b + c) * 0.5f;                                 // DAT_801AF3C8
  }
  out[3] = f * (p2[3] - p1[3]) + p1[3];
}

// 80146B8C(distance, spline, out): the point that far along: the first span whose end length passes it gives
// t = (span + the part of it) / count (not count - 1, as written); at or past the length t = 1.
void pod_spline_at(float dist, const PodSpline& s, float out[4]) {
  float t = 1.0f;  // DAT_801AF6D4
  if (dist < s.length) {
    t = dist;  // (no span found: the distance itself, as written)
    for (int i = 0; i < s.count; ++i)
      if (dist < s.cum[i]) {
        const float prev = i ? s.cum[i - 1] : 0.0f;  // DAT_801AF6D8
        t = (float(i) + (dist - prev) / (s.cum[i] - prev)) / float(s.count);
        break;
      }
  }
  pod_spline_eval(t, s, out);
}

// 80142BA8(block, 0x20): the level's splines from "<world base>.FSP" (the stream with the byte swap: little-endian).
// Version, count (more than 32: "Too many splines in %s", 80009948), then each: points, a float, the id, (version 2:)
// a float and an int, (version 3:) two ints, the points {x, y, z, w}. Then the lengths: before version 4 measured by
// stepping t from 1 down to 0 by 0.01 (0.001 in area 3: DAT_80409B18 / B1C) over 801425D0; version 4 the length, the
// span lengths measured (80142A10: 10 steps a span); version 5 the length and the span ends read. The other entries
// of the table get no points. (The parse is shared with Dogfight_A's 80142BA8(block +0x34D0, 0x100): fsp_read.)
// Returns the splines read (-1 without a file).
int fsp_read(const LevelWorld& w, PodSpline* table, int max, const char* tag) {
  for (int i = 0; i < max; ++i) table[i] = PodSpline{};
  const std::string name = w.base + ".fsp";
  const int size = NuFileSize(name.c_str());
  if (size <= 0) return -1;
  std::vector<std::uint8_t> buf(static_cast<std::size_t>(size));
  if (NuFileLoadBuffer(name.c_str(), buf.data(), size) != size) return -1;
  const std::uint8_t* p = buf.data();
  const std::uint8_t* end = p + buf.size();
  auto u32 = [&]() -> std::uint32_t {
    if (end - p < 4) return 0u;
    const std::uint32_t v = p[0] | p[1] << 8 | p[2] << 16 | std::uint32_t(p[3]) << 24;
    p += 4;
    return v;
  };
  auto i32 = [&]() { return static_cast<std::int32_t>(u32()); };  // 8006F37C
  auto f32 = [&]() {                                                 // 8006F28C
    const std::uint32_t v = u32();
    float f;
    std::memcpy(&f, &v, 4);
    return f;
  };
  const int version = i32();
  int n = i32();
  if (max < n) {
    std::fprintf(stderr, "[%s] Too many splines in %s\n", tag, name.c_str());  // (80009948: the original goes on)
    n = max;
  }
  for (int i = 0; i < n; ++i) {
    PodSpline& s = table[i];
    s.count = i32();
    s.x408 = f32();
    s.id = i32();
    s.x528 = 1;
    if (version < 2) s.x40c = 0.0f, s.x514 = 0;
    else s.x40c = f32(), s.x514 = i32();
    if (version < 3) s.x520 = i, s.x51c = -1;
    else s.x51c = i32(), s.x520 = i32();
    const int pts = s.count < 64 ? s.count : 64;  // (the entry holds 64)
    for (int k = 0; k < s.count; ++k)
      for (int j = 0; j < 4; ++j) {
        const float v = f32();
        if (k < pts) s.pts[k][j] = v;
      }
  }
  const LevelWorld* cw = CurrentWorld();
  const float step = (cw && cw->area == 3) ? 0.001f : 0.01f;  // DAT_80409B1C / 80409B18 (DAT_804093C8 == 3)
  for (int i = 0; i < n; ++i) {
    PodSpline& s = table[i];
    if (version < 4) {
      float len = 0.0f, t = 1.0f, a[4], b[4];
      if (s.count != 0) {
        pod_spline_eval(t, s, a);
        do {
          std::memcpy(b, a, sizeof a);
          t -= step;
          if (t < 0.0f) t = 0.0f;
          pod_spline_eval(t, s, a);
          const float d[3] = {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
          len += std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);  // 8000CB50
        } while (0.0f < t);
      }
      s.length = len;
    } else {
      s.length = f32();
      if (version < 5) {  // 80142A10: each span in 10 steps, the running sum kept per span; the length its total
        float sum = 0.0f;
        for (int k = 0; k < s.count; ++k) {
          const float f0 = float(k);
          float a[4], b[4];
          pod_spline_eval(f0 / float(s.count), s, a);
          for (int j = 1; j <= 10; ++j) {
            pod_spline_eval((f0 + float(j) / 10.0f) / float(s.count), s, b);  // DAT_801AF3D8
            const float d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
            sum += std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            std::memcpy(a, b, sizeof a);
          }
          if (k < 64) s.cum[k] = sum;
        }
        s.length = sum;
      } else {
        for (int k = 0; k < s.count; ++k) {
          const float v = f32();
          if (k < 64) s.cum[k] = v;
        }
      }
    }
  }
  const bool trace = std::strcmp(tag, "podrace") == 0 ? podrace_trace() : std::getenv("LSW_TRACE_CHRIS") != nullptr;
  if (trace) {
    std::fprintf(stderr, "[%s] %s: version %d, %d splines\n", tag, name.c_str(), version, n);
    for (int i = 0; i < n; ++i)
      std::fprintf(stderr, "[%s]   spline id %d: %d points, length %.1f\n", tag, table[i].id, table[i].count,
                   table[i].length);
  }
  return n;
}

void pod_splines_load(const LevelWorld& w) { fsp_read(w, g_pod_splines, 32, "podrace"); }

// 80146D5C, Dogfight_A's start callback (entry 801DA150 +0x18): the reset 801451A4; every spline entry's count
// (block +0x34D0 + i x 0x530 + 0x400) = 0; on level 0x56 80142BA8(block +0x34D0, 0x100) (the same .FSP reader as
// the pod races, written at the entry's offsets: points +0x000, count +0x400, +0x408, +0x40C, length +0x410, the
// span ends +0x414, +0x514, +0x51C, +0x520, id +0x524, +0x528 = 1; entries past the file's count keep count 0); then
// each entry's +0x404 = +0x408 and +0x518 = +0x514.
// 801E1830..183C: the player ships' engine trails on Dogfight_A, debris instances (80060120 / 80064670), two a player
// (801D5338 [k / 2]); -1 none (80146D34 at the mode start).
int g_dogfight_trail[4] = {-1, -1, -1, -1};
long g_dogfight_draws = 0;  // (not in the original: the trace's draw count)

// 800BA014(idx, m): world special idx (world +0x76C + idx x 0x10) at m (80013070, through an aligned copy) when its
// +0x774 is set; 1 for idx -1, 0 when not loaded.
int world_special_draw(LevelWorld& w, int idx, const float m[4][4]) {
  if (idx == -1) return 1;
  if (idx < 0 || LevelWorld::kSpecials <= idx || !NuSpecialExists(&w.specials[idx])) return 0;
  return NuSpecialDraw(w.specials[idx], m);  // 80013070
}

// 80144A88, one fighter record's draw (part 451; record at block offset r):
// - model (short +0xFE) < 0: the world special -model (world +0x76C + -model x 0x10) at the record's matrix (80013070);
//   for -0x114 / -0x116 / -0x115 / -0x11E the matrix's three axis rows are first scaled by 1.15 (DAT_801AF560). A missile
//   (-0x11E) also emits level effect 0x32 (world +0x1B8 entries +0x3E8) at its position +0x30, 1 (80063E40).
// - model >= 0: a character model (DAT_80408DF0 +0x1C index table, +0x18 records of 0x54) drawn with no creature
//   (800A8DAC, anim short +0xFC; matrix scaled by +0xF0 when not 1, 8000EAB4). 80143828 takes the model from the
//   spline's id (84..87, 54 -> -0x114..-0x117; any other id: its low half); Dogfight_A's 170 splines all have those ids
//   (LSW_TRACE_DOGFIGHT lists them), and missiles are -0x11E: none on the disc (part 491).
// - Then a debug path line (80142F40) under DAT_80409B58, which has no writer: dead.
void chris_fighter_draw(LevelWorld& w, LevelWorld::ChrisBlock& b, std::size_t r) {
  const int model = b.at<std::int16_t>(r + 0xFE);
  if (0 <= model) {
    stub_hit(0x800A8DAC, "Dogfight_A fighter character model (none on the disc)");
    return;
  }
  float m[4][4];
  std::memcpy(m, &b.at<float>(r), sizeof m);
  if (model == -0x114 || model == -0x116 || model == -0x115 || model == -0x11E)
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 3; ++j) m[i][j] *= 1.15f;  // DAT_801AF560
  int drawn = -1;
  if (-model < LevelWorld::kSpecials) drawn = NuSpecialDraw(w.specials[-model], m);  // 80013070
  static const bool trace = std::getenv("LSW_TRACE_DOGFIGHT_DRAW") != nullptr;  // (not in the original)
  static long n = 0;
  if (trace && (n++ % 200) == 0)
    std::fprintf(stderr, "[dogfight draw] fighter model -0x%X at (%.1f %.1f %.1f): %s\n", -model, m[3][0], m[3][1], m[3][2],
                 drawn < 0 ? "no special" : drawn ? "drawn" : NuSpecialExists(&w.specials[-model]) ? "not in view" : "not loaded");
  if (model == -0x11E) {
    const float pos[3] = {b.f(r + 0x30), b.f(r + 0x34), b.f(r + 0x38)};
    EffectTrail(LevelEffects(w), 0x32, pos, 1, 0, 0);  // 80063E40 (entries +0x3E8)
  }
}

// 80146E94, Dogfight_A's level draw callback (part 449):
// - 80145BCC(world +0x1984). Unless DAT_80409AE8 (no writer: always 0): the two 0x50 records at +0 with the short +0x42
//   set: 8000ED80(+0x30, +0x10, 803E0158); the 8 groups of 0x680 at +0xA0 with +0x708 set: their 5 sub-records of 0x130
//   at +0xE0 with +0x110 set drawn by 80144A88, then the 0x60 records of 0x130 at +0x564D0 with +0x110 set; the 0x60-byte
//   records of the table at +0x636D0 (+0x636D4 of them) whose +0x50 is not 0 (DAT_801AF624): world specials
//   801E1810[+0x58] and 801E1820[+0x58] at the record (800BA014). Only 801451A4 (the reset, which clears these) and the
//   update 80146DF8 (part 450) write them (80144A88: part 451; 800BA014: part 452). Then the 4 trails: -1 -> started at 0 (80060120) with level effect 0x30
//   (world +0x1B8 entries +0x3C0); else the player's world matrix (+0xC8) as rows r0, r2, -r1, with the origin r3 +
//   0.15 (+-) r0 (minus for the odd trail) + 0.08 x (-r1) + 0.32 x r2 (DAT_801E1840 / 1844 / 1848) (80064670).
// - 80146588(world +0x2DC, DAT_80409AE0, 4, 5, 8) when DAT_80409AE0 and DAT_8040B27C: it only computes into its own
//   locals (8000CB50 lengths, 8000CA1C scales; the loop's last step is an empty count): nothing to port.
// - 801470AC: empty.
void dogfight_draw() {
  LevelWorld* w = CurrentWorld();
  if (!w || !w->chris_block.on) return;
  LevelWorld::ChrisBlock& b = w->chris_block;
  static const bool trace = std::getenv("LSW_TRACE_DOGFIGHT_DRAW") != nullptr;  // (not in the original)
  ++g_dogfight_draws;
  for (int i = 0; i < 2; ++i)
    // (+0x42: read here only; nothing in the original writes it, the block's reset 801451A4 included.)
    if (b.at<std::uint16_t>(std::size_t(i) * 0x50 + 0x42) != 0)
      stub_hit(0x8000ED80, "Dogfight_A ship slot (+0x42; none on the disc)");
  for (int g = 0; g < 8; ++g) {
    const std::size_t r = 0xA0 + std::size_t(g) * 0x680;
    if (b.u(r + 0x668) == 0) continue;
    for (int j = 0; j < 5; ++j)
      if (b.u(r + 0x150 + std::size_t(j) * 0x130) != 0) chris_fighter_draw(*w, b, r + 0x40 + std::size_t(j) * 0x130);
  }
  for (int i = 0; i < 0x60; ++i)
    if (b.u(0x565E0 + std::size_t(i) * 0x130) != 0) chris_fighter_draw(*w, b, 0x564D0 + std::size_t(i) * 0x130);
  for (std::uint32_t k = 0; k < b.u(0x636D4); ++k)
    if (b.f(b.u(0x636D0) + std::size_t(k) * 0x60 + 0x50) != 0.0f) {
      // The shot's bolt and glow (part 452): 801E1810 / 801E1820 [+0x58] = {0x11A, 0x11C, 0x118, 0x118} /
      // {0x11B, 0x11D, 0x119, 0x119} (blasterbolt_red / _blue / plain and their glows), each by 800BA014.
      static const int kBolt[4] = {0x11A, 0x11C, 0x118, 0x118}, kGlow[4] = {0x11B, 0x11D, 0x119, 0x119};
      const std::size_t s = b.u(0x636D0) + std::size_t(k) * 0x60;
      const std::uint32_t kind = b.u(s + 0x58);
      if (kind < 4) {
        float m[4][4];
        std::memcpy(m, &b.at<float>(s), sizeof m);
        const int db = world_special_draw(*w, kBolt[kind], m);
        const int dg = world_special_draw(*w, kGlow[kind], m);
        static long nb = 0, nd = 0;  // (not in the original)
        ++nb; if (db) ++nd;
        if (trace && db && (nd % 10) == 0)
          std::fprintf(stderr, "[dogfight draw] shot %u colour %u: bolt %d glow %d (%ld of %ld bolts drawn), draw call %ld\n", k, kind, db, dg, nd, nb, g_dogfight_draws);
      }
    }
  const EffectTable* t = LevelEffects(*w);
  for (int k = 0; k < 4; ++k) {
    if (g_dogfight_trail[k] == -1) {
      const float zero[3] = {0.0f, 0.0f, 0.0f};
      DebrisInstStart(zero, g_dogfight_trail[k], EffectId(t, 0x30));  // 80060120
      if (trace) std::fprintf(stderr, "[dogfight draw] trail %d started: instance %d\n", k, g_dogfight_trail[k]);
      continue;
    }
    const Creature* c = g_players[k >> 1];
    if (!c) continue;  // (read unguarded in the original)
    const float(&W)[4][4] = c->world;
    float m[4][4] = {{W[0][0], W[0][1], W[0][2], W[0][3]},
                     {W[2][0], W[2][1], W[2][2], W[2][3]},
                     {-W[1][0], -W[1][1], -W[1][2], -W[1][3]},
                     {0.0f, 0.0f, 0.0f, W[3][3]}};
    const float side = (k & 1) ? -0.15f : 0.15f;
    for (int a = 0; a < 3; ++a) m[3][a] = W[3][a] + (m[1][a] * 0.32f + side * m[0][a] + m[2][a] * 0.08f);
    DebrisInstSetMatrixAt(g_dogfight_trail[k], m);  // 80064670
    if (trace && (g_mode_frames % 60) == 0)
      std::fprintf(stderr, "[dogfight draw] trail %d at (%.2f %.2f %.2f)\n", k, m[3][0], m[3][1], m[3][2]);
  }
}

void dogfight_start() {
  LevelWorld* w = CurrentWorld();
  if (!w) return;
  ChrisReset(*w);
  LevelWorld::ChrisBlock& b = w->chris_block;
  if (!b.on) return;  // (never off on Dogfight_A)
  for (int i = 0; i < 0x100; ++i) b.u(0x34D0 + std::size_t(i) * 0x530 + 0x400) = 0;
  if (w->level == 0x56) {
    std::vector<PodSpline> tab(0x100);
    const int n = fsp_read(*w, tab.data(), 0x100, "chris");
    for (int i = 0; i < n; ++i) {
      const PodSpline& sp = tab[i];
      const std::size_t r = 0x34D0 + std::size_t(i) * 0x530;
      std::memcpy(&b.f(r), sp.pts, sizeof sp.pts);
      b.at<std::int32_t>(r + 0x400) = sp.count;
      b.f(r + 0x408) = sp.x408;
      b.f(r + 0x40C) = sp.x40c;
      b.f(r + 0x410) = sp.length;
      std::memcpy(&b.f(r + 0x414), sp.cum, sizeof sp.cum);
      b.at<std::int32_t>(r + 0x514) = sp.x514;
      b.at<std::int32_t>(r + 0x51C) = sp.x51c;
      b.at<std::int32_t>(r + 0x520) = sp.x520;
      b.at<std::int32_t>(r + 0x524) = sp.id;
      b.at<std::int32_t>(r + 0x528) = sp.x528;
      if (std::getenv("LSW_TRACE_DOGFIGHT"))  // (not in the original)
        std::fprintf(stderr, "[dogfight] spline %d: id %d (0x%X), %d points, start %g, interval %g\n", i, sp.id,
                     unsigned(sp.id), sp.count, sp.x408, sp.x40c);
    }
  }
  for (int i = 0; i < 0x100; ++i) {
    const std::size_t r = 0x34D0 + std::size_t(i) * 0x530;
    b.u(r + 0x404) = b.u(r + 0x408);
    b.u(r + 0x518) = b.u(r + 0x514);
  }
}

// The matrix helpers of 8014DB7C: 8000C7E0 (into the matrix's frame: the dot with each row), the turns about y / x / z
// (8000C8BC / 8000C844 / 8000C934) and the matrix's own-axis turns (8000E498 / 8000E318 / 8000E608, creature.cpp's).
void pod_into(const float m[4][4], const float v[3], float o[3]) {
  float r[3];
  for (int k = 0; k < 3; ++k) r[k] = v[2] * m[k][2] + v[0] * m[k][0] + v[1] * m[k][1];
  std::memcpy(o, r, sizeof r);
}
void pod_turn_y(float v[3], int a) {
  const float c = NuCos(std::uint32_t(a)), s = NuSin(std::uint32_t(a)), x = v[0];
  v[0] = x * c + v[2] * s, v[2] = v[2] * c - x * s;
}
void pod_turn_x(float v[3], int a) {
  const float c = NuCos(std::uint32_t(a)), s = NuSin(std::uint32_t(a)), y = v[1];
  v[1] = y * c - v[2] * s, v[2] = y * s + v[2] * c;
}
void pod_turn_z(float v[3], int a) {
  const float c = NuCos(std::uint32_t(a)), s = NuSin(std::uint32_t(a)), x = v[0];
  v[0] = x * c - v[1] * s, v[1] = x * s + v[1] * c;
}
void own_turn_x(float m[4][4], int a) {  // 8000E318 (as creature.cpp's)
  const double c = NuCos(std::uint32_t(a)), s = NuSin(std::uint32_t(a));
  const float r1[3] = {m[1][0], m[1][1], m[1][2]}, r2[3] = {m[2][0], m[2][1], m[2][2]};
  for (int k = 0; k < 3; ++k) {
    m[2][k] = float(c * double(r2[k]) - double(float(s * double(r1[k]))));
    m[1][k] = float(c * double(r1[k]) + double(float(s * double(r2[k]))));
  }
}
void own_turn_y(float m[4][4], int a) {  // 8000E498
  const double c = NuCos(std::uint32_t(a)), s = NuSin(std::uint32_t(a));
  const float r0[3] = {m[0][0], m[0][1], m[0][2]}, r2[3] = {m[2][0], m[2][1], m[2][2]};
  for (int k = 0; k < 3; ++k) {
    m[2][k] = float(s * double(r0[k]) + double(float(c * double(r2[k]))));
    m[0][k] = float(c * double(r0[k]) - double(float(s * double(r2[k]))));
  }
}
void own_turn_z(float m[4][4], int a) {  // 8000E608
  const double c = NuCos(std::uint32_t(a)), s = NuSin(std::uint32_t(a));
  const float r0[3] = {m[0][0], m[0][1], m[0][2]}, r1[3] = {m[1][0], m[1][1], m[1][2]};
  for (int k = 0; k < 3; ++k) {
    m[1][k] = float(c * double(r1[k]) - double(float(s * double(r0[k]))));
    m[0][k] = float(c * double(r0[k]) + double(float(s * double(r1[k]))));
  }
}
int pod_atan(float x, float z) { return std::int16_t(NuAtan2D(x, z)); }  // 8000ABDC (a short)

// 8014DB7C(roll factor, record, direction, level): the record's matrix turned toward the direction: its yaw in the
// matrix's frame (+0x74) about its own y, then the pitch (+0x70) about its own x (negated). Then (level 0) the bank:
// a side vector (1, 0, 0) turned about z by the point's w (+0x5C, an angle) + 0x4000, about x by the direction's
// -pitch, about y by its yaw, into the matrix's frame: its angle (x, y), clamped to +-24000 dt, x (2 - factor) when the
// factor is above 1 (none above 2), turned about the matrix's own z (negated). Level != 0: 0x200 about z.
void pod_orient(float roll, PodRecord& r, const float dir[3], int level, float dt) {
  float l[3];
  pod_into(r.m, dir, l);
  const int yaw = pod_atan(l[0], l[2]);
  r.yaw = yaw;
  pod_turn_y(l, -yaw);
  const int pitch = pod_atan(l[1], l[2]);
  r.pitch = pitch;
  own_turn_y(r.m, yaw);
  own_turn_x(r.m, -pitch);
  if (level != 0) {
    own_turn_z(r.m, 0x200);
    return;
  }
  const int s3 = pod_atan(dir[0], dir[2]);
  float a[3] = {dir[0], dir[1], dir[2]};
  pod_turn_y(a, -s3);
  const int s4 = pod_atan(a[1], a[2]);
  float side[3] = {1.0f, 0.0f, 0.0f};  // DAT_801AFD0C / 801AFD10
  pod_turn_z(side, std::int16_t(int(r.target[3])) + 0x4000);
  pod_turn_x(side, -s4);
  pod_turn_y(side, s3);
  pod_into(r.m, side, side);
  int bank = pod_atan(side[0], side[1]);
  if (dt * 24000.0f < float(bank)) bank = std::int16_t(int(dt * 24000.0f));     // DAT_801AFD20
  if (float(bank) < dt * -24000.0f) bank = std::int16_t(int(dt * -24000.0f));   // DAT_801AFD24
  float b = 0.0f;
  if (roll <= 2.0f) {  // DAT_801AFD28
    b = float(bank);
    if (1.0f < roll) b = float(bank) * (2.0f - roll);
  }
  own_turn_z(r.m, -std::int16_t(int(b)));
}

// --- Dogfight_A's level update callback 80146DF8 (part 450) ---
// The block (world +0x1984) keeps the original's bytes; a fighter record is 0x130 bytes (the 0x60 at +0x564D0):
// +0x00 its matrix (rows x / y / z, +0x30 the position), +0x60 velocity, +0x80 the spline point aimed at (w: the bank
// angle), +0x90 the last step, +0xB0 the dodge side, +0xC0 / +0xC4 pitch / yaw (801435B8), +0xCC the dodge amount,
// +0xD0 its group (none on Dogfight_A), +0xD4 the spline entry (a block offset here), +0xD8 the spline parameter, +0xDC
// the wait before its first shot, +0xE0 the shot timer, +0xE4 the death timer, +0xE8 / +0xEC the death spins, +0xF0 /
// +0xF4 the steering factor / speed, +0xF8 the spawn time, the shorts +0xFC (1), +0xFE the model (-0x114 .. -0x117,
// -0x11E a missile), +0x100 the target kind (-1 none, -2 a player, -3 straight ahead, else a fighter id), +0x102 the
// target known; +0x104 the target fighter, +0x108 its own id, +0x10C health, +0x110 alive, +0x118 hits taken (blasts.cpp
// fighter_hit), +0x11C fired, +0x120 done firing, +0x124 missiles. The shot table (+0x636D0 base, +0x636D4 count,
// +0x636D8 the next) holds 0x60-byte shots: +0x00 the matrix, +0x40 velocity, +0x50 life, +0x58 the colour (1 blue, ARC-170).
namespace {
using ChrisB = LevelWorld::ChrisBlock;

bool dogfight_trace() {  // (not in the original)
  static const bool on = std::getenv("LSW_TRACE_DOGFIGHT") != nullptr;
  return on;
}

float g_chris_9b50 = -3.0f;            // DAT_80409B50: a missile's lift along its y (2 once player 1 passes 435)
float g_chris_aim[4] = {}, g_chris_aim_v[4] = {};  // DAT_802E9B20 / 802E9B30: the player aimed at (-2)

void v3(ChrisB& b, std::size_t o, float out[3]) { out[0] = b.f(o), out[1] = b.f(o + 4), out[2] = b.f(o + 8); }
void v3set(ChrisB& b, std::size_t o, const float v[3]) { b.f(o) = v[0], b.f(o + 4) = v[1], b.f(o + 8) = v[2]; }
float dot3(const float a[3], const float c[3]) { return a[0] * c[0] + a[1] * c[1] + a[2] * c[2]; }
// 8000CB74: normalised (unchanged at length 0).
void norm3(float v[3]) {
  const float l = std::sqrt(dot3(v, v));
  if (0.0f < l) for (int k = 0; k < 3; ++k) v[k] /= l;
}
float (*mtx_at(ChrisB& b, std::size_t o))[4] { return reinterpret_cast<float(*)[4]>(&b.f(o)); }

// The spline entry (block +0x34D0 + i x 0x530) as a PodSpline for 801425D0.
void chris_spline_eval(ChrisB& b, std::size_t s, float t, float out[4]) {
  static PodSpline sp;
  std::memcpy(sp.pts, &b.f(s), sizeof sp.pts);
  sp.count = b.at<std::int32_t>(s + 0x400);
  pod_spline_eval(t, sp, out);
}

// 801435B8(factor, rec, dir, flat): the record's matrix turned toward dir (yaw +0xC4 about its own y, pitch +0xC0 about
// its own x, negated); flat: 0x200 about its own z; else the bank toward the point's w (+0x8C) as 8014DB7C's.
void chris_orient(ChrisB& b, std::size_t r, float factor, const float dir[3], bool flat, float dt) {
  float (*m)[4] = mtx_at(b, r);
  float l[3];
  pod_into(m, dir, l);
  const int yaw = pod_atan(l[0], l[2]);
  b.at<std::int32_t>(r + 0xC4) = yaw;
  pod_turn_y(l, -yaw);
  const int pitch = pod_atan(l[1], l[2]);
  b.at<std::int32_t>(r + 0xC0) = pitch;
  own_turn_y(m, yaw);
  own_turn_x(m, -pitch);
  if (flat) {
    own_turn_z(m, 0x200);
    return;
  }
  const int s3 = pod_atan(dir[0], dir[2]);
  float a[3] = {dir[0], dir[1], dir[2]};
  pod_turn_y(a, -s3);
  const int s4 = pod_atan(a[1], a[2]);
  float side[3] = {1.0f, 0.0f, 0.0f};  // DAT_801AF464 / 468
  pod_turn_z(side, std::int16_t(int(b.f(r + 0x8C))) + 0x4000);
  pod_turn_x(side, -s4);
  pod_turn_y(side, s3);
  pod_into(m, side, side);
  int bank = pod_atan(side[0], side[1]);
  if (dt * 24000.0f < float(bank)) bank = std::int16_t(int(dt * 24000.0f));    // DAT_801AF478
  if (float(bank) < dt * -24000.0f) bank = std::int16_t(int(dt * -24000.0f));  // DAT_801AF47C
  float k = 0.0f;
  if (factor <= 2.0f) {  // DAT_801AF480
    k = float(bank);
    if (1.0f < factor) k = float(bank) * (2.0f - factor);
  }
  own_turn_z(m, -std::int16_t(int(k)));
}

bool type_54_55(ChrisB& b, std::size_t r) {  // (the spline entry's type 0x54 / 0x55: neither hit nor shot)
  const std::uint32_t s = b.u(r + 0xD4);
  return s != 0 && b.u(s + 0x524) - 0x54u <= 1u;
}

// 80143828(rec, spline): a fighter at the spline's first point facing its second.
void chris_spawn(ChrisB& b, std::size_t r, std::size_t s) {
  if (b.at<std::int32_t>(s + 0x400) == 0) return;
  float (*m)[4] = mtx_at(b, r);
  for (int i = 0; i < 4; ++i)
    for (int j = 0; j < 4; ++j) m[i][j] = i == j ? 1.0f : 0.0f;  // 8000DC10
  for (int k = 0; k < 4; ++k) b.f(r + 0x30 + 4 * k) = b.f(s + 4 * k);
  const float d[3] = {b.f(s + 0x10) - b.f(s), b.f(s + 0x14) - b.f(s + 4), b.f(s + 0x18) - b.f(s + 8)};
  chris_orient(b, r, 1.0f, d, false, g_frame_dt);  // (DAT_801AF484)
  for (int k = 0; k < 4; ++k) b.f(r + 0x60 + 4 * k) = 0.0f;
  for (int k = 0; k < 4; ++k) b.f(r + 0x80 + 4 * k) = b.f(s + 4 * k);
  b.u(r + 0x10C) = 1;
  b.u(r + 0x120) = 0;
  b.f(r + 0xE0) = 0.0f;
  b.u(r + 0x110) = 1;
  b.u(r + 0xD0) = 0;
  b.u(r + 0xD4) = std::uint32_t(s);
  b.f(r + 0xD8) = 0.0f;
  b.u(r + 0x118) = 0;
  b.u(r + 0x11C) = 0;
  b.f(r + 0xDC) = 0.0f;
  const std::int32_t id = b.at<std::int32_t>(s + 0x524);
  std::int16_t model;
  if (id == 0x57) model = -0x114;
  else if (id == 0x56) model = -0x116;
  else if (id == 0x36) model = -0x115;
  else if (id == 0x55 || id == 0x54) model = -0x117;
  else model = std::int16_t(id);  // (the short +0x526: the id's low half)
  b.at<std::int16_t>(r + 0xFE) = model;
  b.at<std::int16_t>(r + 0xFC) = 1;
  b.f(r + 0xF0) = 1.0f;
  b.f(r + 0xF4) = 50.0f;  // DAT_801AF48C
  b.u(r + 0x108) = b.u(s + 0x520);
  b.u(r + 0x124) = 1;
  b.at<std::int16_t>(r + 0x100) = std::int16_t(b.at<std::int32_t>(s + 0x51C));  // (the short +0x51E)
  if (id == 0x36) b.f(r + 0xF0) = 2.0f;                                          // DAT_801AF494 (speed 50)
  else if (id == -1) b.f(r + 0xF4) = 33.0f;                                      // DAT_801AF498
  else if (id == 0x54 || id == 0x55 || id == 0x56 || id == 0x57) b.f(r + 0xF4) = 22.5f;  // DAT_801AF490
  if (dogfight_trace())
    std::fprintf(stderr, "[dogfight] fighter +0x%zX spawned on spline %d (id 0x%X, model %d, target %d) at (%.1f %.1f %.1f)\n",
                 r, int((s - 0x34D0) / 0x530), id, model, b.at<std::int16_t>(r + 0x100), b.f(r + 0x30), b.f(r + 0x34),
                 b.f(r + 0x38));
}

// 80143A54(speed, rec, vel out, mtx out): the aim. 1 nothing to aim at, 2 not lined up, 0 a shot: mtx = the record's
// matrix turned to the lead point (+ the dodge side x +0xCC), vel = (0, 0, speed) through it.
int chris_aim(ChrisB& b, std::size_t r, float speed, float vel[4], float mtx[4][4]) {
  const std::int16_t kind = b.at<std::int16_t>(r + 0x100);
  if (kind == -1) return 1;
  const float* tp = nullptr;
  float tv[3] = {};
  float other_p[3];
  if (kind == -2) {
    Creature* a = g_players[0];
    Creature* c = g_players[1];
    if (a && (a->f20c & 0x1000000u) && c && (c->f20c & 0x1000000u)) {
      const Creature* p = ScriptRand01() < 0.5f ? a : c;  // 8000C038, DAT_801AF49C
      for (int k = 0; k < 3; ++k) g_chris_aim[k] = p->mid[k], g_chris_aim_v[k] = p->vel[k];
    }
    tp = g_chris_aim;
    for (int k = 0; k < 3; ++k) tv[k] = g_chris_aim_v[k];
  } else if (kind != -3) {
    const std::uint32_t o = b.u(r + 0x104);
    if (o == 0 || b.u(o + 0x110) == 0) return 1;
    v3(b, o + 0x30, other_p);
    tp = other_p;
    v3(b, r + 0x60, tv);  // (the record's own velocity, as written)
  }
  std::memcpy(mtx, mtx_at(b, r), sizeof(float) * 16);
  if (tp) {
    float d[3] = {tp[0] - b.f(r + 0x30), tp[1] - b.f(r + 0x34), tp[2] - b.f(r + 0x38)};
    float fwd[3];
    v3(b, r + 0x20, fwd);
    const float along = dot3(d, fwd);  // 8000CA78
    if (along < 5.0f || 100.0f < along) return 1;  // DAT_80409B48 / B4C
    if ((along * along) / dot3(d, d) < 0.969f) return 2;  // DAT_801AF4A4
    const float tf = dot3(tv, fwd);
    if (50.0f - tf < 1.0f) return 2;  // DAT_801AF4A8 / 4AC
    const float lead = along / (50.0f - tf);
    for (int k = 0; k < 3; ++k) d[k] += tv[k] * lead;
    if (b.u(r + 0x11C) == 0) {
      float r0[3], r1[3];
      v3(b, r, r0);
      v3(b, r + 0x10, r1);
      const float a0 = std::fabs(dot3(d, r0)), a1 = std::fabs(dot3(d, r1)), a2 = std::fabs(dot3(d, fwd));  // 8000ED40
      const float* axis = fwd;
      if (a0 < a1) {
        if (a0 < a2) axis = r0;
      } else if (a1 < a2) {
        axis = r1;
      }
      float s[3] = {d[1] * axis[2] - d[2] * axis[1], d[2] * axis[0] - d[0] * axis[2], d[0] * axis[1] - d[1] * axis[0]};  // 8000EE1C
      norm3(s);
      v3set(b, r + 0xB0, s);
    }
    if (b.f(r + 0xCC) != 0.0f)
      for (int k = 0; k < 3; ++k) d[k] += b.f(r + 0xB0 + 4 * k) * b.f(r + 0xCC);
    float l[3];
    pod_into(mtx, d, l);  // 8000C7E0
    const int yaw = pod_atan(l[0], l[2]);
    pod_turn_y(l, -yaw);
    const int pitch = pod_atan(l[1], l[2]);
    own_turn_y(mtx, yaw);
    own_turn_x(mtx, -pitch);
  }
  const float v[3] = {0.0f, 0.0f, speed};
  for (int k = 0; k < 3; ++k) vel[k] = v[0] * mtx[0][k] + v[1] * mtx[1][k] + v[2] * mtx[2][k];  // 8000C700
  vel[3] = 0.0f;
  return 0;
}

// 8000DDD0: m = RotY(a) (as blasts.cpp's).
void mtx_rot_y_dog(float m[4][4], std::uint32_t a) {
  std::memset(m, 0, sizeof(float) * 16);
  const float c = NuCos(a), s = NuSin(a);
  m[0][0] = c, m[2][2] = c, m[1][1] = 1.0f, m[3][3] = 1.0f, m[0][2] = -s, m[2][0] = s;
}

bool near_eye(const float p[3], float r2) {
  const float* e = GameCamera().mtx[3];  // (80313298)
  const float dx = p[0] - e[0], dy = p[1] - e[1], dz = p[2] - e[2];
  return dz * dz + dx * dx + dy * dy < r2;
}

// 80142380(life, table, mtx, vel, arc, model): a shot in the first free slot (+0x50 = 0) from the table's next index
// (+0x636D8) on, wrapping; the gun sound within 200 of the eye; the shot's matrix turned 0x4000 about its own x.
int chris_shot(ChrisB& b, float life, float mtx[4][4], const float vel[4], int arc, int model) {
  const std::uint32_t base = b.u(0x636D0), n = b.u(0x636D4);
  std::uint32_t at = 0xFFFFFFFFu;
  for (std::uint32_t i = b.u(0x636D8); i < n && at == 0xFFFFFFFFu; ++i)
    if (b.f(base + i * 0x60 + 0x50) == 0.0f) at = i;
  for (std::uint32_t i = 0; i < b.u(0x636D8) && at == 0xFFFFFFFFu; ++i)
    if (b.f(base + i * 0x60 + 0x50) == 0.0f) at = i;
  if (at == 0xFFFFFFFFu) return 0;
  b.u(0x636D8) = at;
  const std::size_t s = base + std::size_t(at) * 0x60;
  std::memset(&b.f(s), 0, 0x60);  // 80155D54
  if (near_eye(mtx[3], 40000.0f)) {  // DAT_801AF3A8
    if (model == -0x116) SfxPlayName("Dog_TriFighterGuns", mtx[3]);
    else if (model == -0x117) SfxPlayName("Dog_CloneARC170Gun", mtx[3]);
    else if (-0x116 < model && model < -0x113) SfxPlayName("Dog_DroidFighterBlast", mtx[3]);
  }
  b.f(s + 0x50) = life;
  std::memcpy(&b.f(s), mtx, sizeof(float) * 16);
  own_turn_x(mtx_at(b, s), 0x4000);
  for (int k = 0; k < 4; ++k) b.f(s + 0x40 + 4 * k) = vel[k];
  b.u(s + 0x58) = std::uint32_t(arc);
  return 1;
}

std::size_t free_fighter(ChrisB& b) {
  for (std::size_t i = 0; i < 0x60; ++i)
    if (b.u(0x564D0 + i * 0x130 + 0x110) == 0) return 0x564D0 + i * 0x130;
  return 0;
}

// 80143ED8(rec, table): a fighter's frame. 1 while it flies on, 0 once dying / gone.
int chris_fighter(LevelWorld& w, std::size_t r, bool table) {
  ChrisB& b = w.chris_block;
  const float dt = g_frame_dt;
  const EffectTable* fx = LevelEffects(w);
  if (435.0f < gc::load<float>(SockTrackOf(0).rec + 0x2C)) g_chris_9b50 = 2.0f;  // (801D5338 +0x62C; DAT_801AF50C / 510)
  const bool inert = type_54_55(b, r);
  float pos[3];
  if (b.u(r + 0x118) != 0) {
    if (!inert) b.u(r + 0x10C) -= 1;
    else b.u(r + 0x10C) = 0;
    b.u(r + 0x118) -= 1;
    if (b.u(r + 0x10C) == 0) {
      b.f(r + 0xE4) = inert ? 1.0f : 2.0f;  // DAT_801AF514 / 510
      float d[3];
      if (b.u(r + 0xD0) == 0) {
        d[0] = 0.0f, d[1] = 1.0f, d[2] = 0.0f;  // DAT_801D597C (up)
      } else {
        stub_hit(0x80144D64, "Dogfight_A fighter group (+0xD0; none on the disc)");
        d[0] = d[1] = d[2] = 0.0f;
      }
      const float len = std::sqrt(dot3(d, d));  // 8000CB50
      if (len != 0.0f) {
        const float s = (float(int(GameRand())) * ((10.0f + 1.0f) / 65535.0f)) / len;  // 800B9ED4, DAT_80409B34
        for (int k = 0; k < 3; ++k) d[k] *= s;
      }
      for (int k = 0; k < 3; ++k) b.f(r + 0x60 + 4 * k) += d[k];
      b.f(r + 0xE8) = float(int(GameRand())) * 1.0000152587890625f - 32768.0f;  // DAT_801AF52C / 530
      b.f(r + 0xEC) = float(int(GameRand())) * 1.0000152587890625f - 32768.0f;
      v3(b, r + 0x30, pos);
      if (!inert) EffectAt(fx, 0x15, pos);  // 800958F8
      if (dogfight_trace()) std::fprintf(stderr, "[dogfight] fighter +0x%zX destroyed\n", r);
    }
    if (std::int32_t(b.u(r + 0x10C)) == -2) b.f(r + 0xE4) = 0.0f;
  }
  if (std::int32_t(b.u(r + 0x10C)) < 1 && !inert) {
    b.f(r + 0xE4) -= dt;
    v3(b, r + 0x30, pos);
    if (0.0f < b.f(r + 0xE4)) {
      own_turn_x(mtx_at(b, r), std::int16_t(int(b.f(r + 0xE8) * dt * 4.0f)));  // DAT_801AF534
      own_turn_z(mtx_at(b, r), std::int16_t(int(b.f(r + 0xEC) * dt * 4.0f)));
      for (int k = 0; k < 3; ++k) pos[k] += b.f(r + 0x60 + 4 * k) * dt;
      v3set(b, r + 0x30, pos);
      EffectTrail(fx, 0x31, pos, 1, 0, 0);  // 80063E40 (entries +0x3D4)
    } else {
      EffectAt(fx, 0x15, pos);
      b.u(r + 0x110) = 0;
    }
    return 0;
  }
  if (b.u(r + 0xD0) != 0) {  // (the formation branch: groups are made by 80144D64, never on Dogfight_A)
    stub_hit(0x80144D64, "Dogfight_A fighter group (+0xD0; none on the disc)");
    return 1;
  }
  const std::size_t s = b.u(r + 0xD4);
  if (s == 0) return 0;
  const std::int16_t model = b.at<std::int16_t>(r + 0xFE);
  bool gone = false;
  float d[3], tgt[4];
  auto diff = [&] {
    for (int k = 0; k < 3; ++k) d[k] = b.f(r + 0x80 + 4 * k) - b.f(r + 0x30 + 4 * k);
    return dot3(d, d);  // 8000EE58
  };
  float dsq = diff();
  if (0.0f <= b.f(r + 0xE4)) b.f(r + 0xE4) -= dt;
  while (dsq < 25.0f) {  // DAT_80409B3C
    const float t = b.f(r + 0xD8) + 0.01f;  // DAT_80409B18
    b.f(r + 0xD8) = t;
    if (t <= 1.0f) {
      chris_spline_eval(b, s, t, tgt);
      for (int k = 0; k < 4; ++k) b.f(r + 0x80 + 4 * k) = tgt[k];
      if (model == -0x11E)
        for (int k = 0; k < 3; ++k) b.f(r + 0x80 + 4 * k) += b.f(r + 0x10 + 4 * k) * g_chris_9b50;
      dsq = diff();
    } else {
      gone = true;
      b.f(r + 0xD8) = t - 1.0f;
      dsq = 1000000.0f;  // DAT_801AF53C
    }
  }
  v3(b, r + 0x30, pos);
  {
    const float(&cm)[4][4] = GameCamera().mtx;  // (80313288 row 2, 80313298 the eye)
    float f = (pos[2] - cm[3][2]) * cm[2][2] + (pos[0] - cm[3][0]) * cm[2][0] + (pos[1] - cm[3][1]) * cm[2][1];
    if (0.0f <= f) f = 1.0f;
    float pitch = 0.5f;                       // DAT_801AF544
    if (-2.0f <= f) pitch = f * 0.25f + 1.0f;  // DAT_801AF540 / 548
    const bool alive = 0 < std::int32_t(b.u(r + 0x10C));
    if (model == -0x116) {
      if (alive) SfxPlayNamePitch(pitch, "Dog_TriFighterEngLp", pos);  // 8006DD70
    } else if (model == -0x117) {
      SfxPlayNamePitch(pitch, "Dog_CloneARC170EngLp", pos);
    } else if (-0x116 < model && model < -0x113 && alive) {
      SfxPlayNamePitch(pitch, "Dog_DroidFighterEngLp", pos);
    }
  }
  if (gone) {
    b.u(r + 0x110) = 0;
    if (dogfight_trace()) std::fprintf(stderr, "[dogfight] fighter +0x%zX reached its spline's end\n", r);
  } else {
    const float len = std::sqrt(dsq);  // 8000ECA4
    if (len != 0.0f) {
      float mv[3];
      for (int k = 0; k < 3; ++k) b.f(r + 0x60 + 4 * k) = d[k] * (b.f(r + 0xF4) / len);
      for (int k = 0; k < 3; ++k) mv[k] = b.f(r + 0x60 + 4 * k) * dt, pos[k] += mv[k];
      v3set(b, r + 0x30, pos);
      chris_orient(b, r, len / 5.0f, mv, 0.0f < b.f(r + 0xE4), dt);  // DAT_80409B38
      v3set(b, r + 0x90, mv);
    }
  }
  b.f(r + 0x3C) = 1.0f;
  if (b.u(r + 0x120) != 0) return 1;
  if (b.f(r + 0xDC) != 0.0f) {
    b.f(r + 0xDC) -= dt;
    if (b.f(r + 0xDC) <= 0.0f) {
      b.f(r + 0xDC) = 0.0f;
      b.f(r + 0xCC) = 2.0f;  // DAT_80409B40
    }
    return 1;
  }
  if (b.at<std::int16_t>(r + 0x102) == 0) {
    const std::int32_t want = b.at<std::int32_t>(s + 0x51C);
    if (want == -1) {
      b.at<std::int16_t>(r + 0x100) = -1;
      b.u(r + 0x104) = 0;
      b.at<std::int16_t>(r + 0x102) = 0;
    } else if (want == -2 || want == -3) {
      b.at<std::int16_t>(r + 0x100) = std::int16_t(want);
      b.at<std::int16_t>(r + 0x102) = 1;
      b.u(r + 0x104) = 0;
    } else {
      b.at<std::int16_t>(r + 0x102) = 0;
      b.at<std::int16_t>(r + 0x100) = -1;
      for (std::size_t i = 0; i < 0x60; ++i) {
        const std::size_t o = 0x564D0 + i * 0x130;
        if (b.u(o + 0x110) != 0 && b.at<std::int32_t>(o + 0x108) == want) {
          b.at<std::int16_t>(r + 0x100) = std::int16_t(want);
          b.at<std::int16_t>(r + 0x102) = 1;
          b.u(r + 0x104) = std::uint32_t(o);
          break;
        }
      }
    }
    if (b.at<std::int16_t>(r + 0x102) == 0) return 1;
  }
  if (model == -0x11E) return 1;
  if (b.u(r + 0x11C) != 0 && 0.0f < b.f(r + 0xCC)) b.f(r + 0xCC) -= 2.0f * dt;  // DAT_80409B44
  if (0.0f < b.f(r + 0xE0)) {
    b.f(r + 0xE0) -= dt;
    return 1;
  }
  b.f(r + 0xE0) = ScriptRand01() * 0.2f + 0.2f;  // 8000C038, DAT_801AF54C
  if (!table) return 1;
  float vel[4], mtx[4][4];
  const int a = chris_aim(b, r, 75.0f, vel, mtx);  // DAT_801AF550
  if (a == 0) {
    if (b.u(r + 0x124) != 0 && !inert && ScriptRand01() < 0.2f) {
      if (const std::size_t m = free_fighter(b)) {
        b.u(r + 0x124) -= 1;
        std::memcpy(&b.f(m), &b.f(r), 0x130);
        b.at<std::int16_t>(m + 0xFE) = -0x11E;
        for (int k = 0; k < 3; ++k) b.f(m + 0x30 + 4 * k) += b.f(m + 0x10 + 4 * k) * g_chris_9b50;
        b.f(m + 0xF4) += 10.0f;  // DAT_801AF554
        float mp[3];
        v3(b, m + 0x30, mp);
        if (near_eye(mp, 40000.0f)) SfxPlayName("Ep3_1_ProtoXWingMissile", mp);  // 8006DCD4 (DAT_801AF558)
        if (dogfight_trace()) std::fprintf(stderr, "[dogfight] fighter +0x%zX fires a missile (+0x%zX)\n", r, m);
      }
    }
    chris_shot(b, 2.5f, mtx, vel, model == -0x117, model);  // DAT_801AF55C
    b.u(r + 0x11C) = 1;
    if (dogfight_trace()) std::fprintf(stderr, "[dogfight] fighter +0x%zX fires\n", r);
  } else if (a == 1 && b.u(r + 0x11C) != 0) {
    b.u(r + 0x120) = 1;
  }
  return 1;
}

// 80142168(table): the shots fly; within 1 of a playing player's position (+0xF8, the world matrix's row 3) the shot
// ends and the player takes a hit (800D407C(0, p, 1)); the life counts down to 0.
void chris_shots(ChrisB& b) {
  const std::uint32_t base = b.u(0x636D0), n = b.u(0x636D4);
  if (n == 0) return;
  const float dt = g_frame_dt;
  Creature* ps[2] = {g_players[0], g_players[1]};
  for (std::uint32_t i = 0; i < n; ++i) {
    const std::size_t s = base + std::size_t(i) * 0x60;
    if (b.f(s + 0x50) == 0.0f) continue;
    for (int k = 0; k < 3; ++k) b.f(s + 0x30 + 4 * k) += b.f(s + 0x40 + 4 * k) * dt;
    for (Creature* p : ps) {
      if (!p || !(p->f20c & 0x1000000u)) continue;
      const float dx = b.f(s + 0x30) - p->world[3][0], dy = b.f(s + 0x34) - p->world[3][1],
                  dz = b.f(s + 0x38) - p->world[3][2];
      static const bool near_trace = std::getenv("LSW_TRACE_DOGFIGHT_SHOTS") != nullptr;  // (not in the original)
      if (near_trace && dz * dz + dx * dx + dy * dy < 100.0f)
        std::fprintf(stderr, "[dogfight shots] shot %u within %.2f of player %d\n", i, std::sqrt(dz * dz + dx * dx + dy * dy), p->player);
      if (dz * dz + dx * dx + dy * dy < 1.0f) {  // DAT_801AF360
        b.f(s + 0x50) = 0.0f;
        CreatureTakeHit(nullptr, *p, 1);  // 800D407C
        if (dogfight_trace()) std::fprintf(stderr, "[dogfight] shot hits player %d\n", p->player);
      }
    }
    b.f(s + 0x50) -= dt;
    if (b.f(s + 0x50) < 0.0f) b.f(s + 0x50) = 0.0f;
  }
}

// 8014564C (area 0xD): the camera shakes near the terrain: 12 lines of 35 from the playing player (player 2 when 1
// isn't): along -+x, -+y, -+z, then the same turned by RotY(0x2000) x RotZ(0x2000) (8000DDD0 / 8000E540 / 8000E918),
// each 80059C44(0.5); the nearest hit d under 35: f = 1 - d / 35, 800B02E0(f x 0.5, 0.2, f x 5 + 1). DAT_80409B5C
// counts down; below 0 a jolt 800AFFD8(0.2, 803E0118, 2, 0) and 3 + 10 x random.
void chris_terrain_shake() {
  Creature* p = g_players[0];
  if (!p || !(p->f20c & 0x1000000u)) p = g_players[1];
  if (!p) return;  // (read unguarded in the original)
  float m[4][4];
  mtx_rot_y_dog(m, 0x2000);
  NuMtxRotateZ(m, 0x2000);
  float best = 35.0f;  // DAT_801AF5DC
  for (int i = 0; i < 12; ++i) {
    float v[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    v[(i % 6) / 2] = (i & 1) ? 35.0f : -35.0f;
    if (5 < i) {
      float o[4];
      for (int k = 0; k < 4; ++k) o[k] = v[3] * m[3][k] + v[2] * m[2][k] + v[0] * m[0][k] + v[1] * m[1][k];
      std::memcpy(v, o, sizeof o);
    }
    int plat = -1;
    float frac = 0.0f, n[3];
    if (TerrainLineCheckR(0.5f, p->pos, v, &plat, &frac, n)) {
      const float l = float(gc::fn_8000ECA4(double(v[2] * v[2] + v[0] * v[0] + v[1] * v[1])));
      if (l < best) best = l;
    }
  }
  if (best < 35.0f) {
    const float f = 1.0f - best / 35.0f;
    GameCameraShakeTimed(f * 0.5f + 0.0f, 0.2f, f * 5.0f + 1.0f);  // DAT_80409B68 / 6C, DAT_801AF5F0, DAT_80409B60 / 64
  }
  g_chris_9b5c -= g_frame_dt;
  if (g_chris_9b5c < 0.0f) {
    GameCameraShake(0.2f, 2, nullptr);  // 800AFFD8
    g_chris_9b5c = ScriptRand01() * 10.0f + 3.0f;
  }
}
}  // namespace

// 80146DF8, Dogfight_A's level update callback:
// - 80145F18(world, 801E184C): the speed table {58 0.5, 72 1, 174 0.5, 183 1, 207 0.5, 220 1, 313 0.5, 335 1} (ended by
//   0): a time inside (+0x63724, +0x63720] sets the wanted speed +0x6372C; +0x63730 eases to it by dt / 4 (DAT_80409B70);
//   the first sock's +0x6C = that x 20, and on level 0x56 (when not 0) +0x63728 = it / 11.
// - 80145914(block): +0x6371C += dt, +0x63724 = +0x63720, +0x63720 += dt x +0x63728 (the spawn clock); 80145430 (the
//   group script at +0x34A0: none on level 0x56, +0x10 = 0); the 8 groups (80144FD8; never active here); the shots
//   (80142168); each spline (+0x34D0, 0x100 of 0x530) with points and its next time +0x404 inside the clock's step spawns
//   a fighter (80143828) in the first free record (none: the original writes at address 0; skipped), then +0x404 += the
//   interval +0x40C (0: -1, done), counting +0x518 down when +0x514 is set; each live fighter's frame (80143ED8); past
//   435 / 196 on either player's sock the checkpoint door door_to_c / door_to_b (800CC3FC); area 0xD: 8014564C.
// - Once (DAT_8040B060 0, DAT_804093D0 / DAT_803E0411 0: no writers) after 3 s (DAT_801AF6FC, DAT_803E8420): hint 0x26A
//   (800D875C), DAT_8040B060 = 1.
void dogfight_update() {
  LevelWorld* w = CurrentWorld();
  if (!w || !w->chris_block.on) return;
  ChrisB& b = w->chris_block;
  const float dt = g_frame_dt;
  static const float kSpeeds[][2] = {{58, 0.5f}, {72, 1}, {174, 0.5f}, {183, 1}, {207, 0.5f}, {220, 1}, {313, 0.5f}, {335, 1}};
  for (const auto& e : kSpeeds)
    if (b.f(0x63724) < e[0] && e[0] <= b.f(0x63720)) b.f(0x6372C) = e[1];
  {
    const float want = b.f(0x6372C);
    float& cur = b.f(0x63730);
    if (cur < want) {
      cur += dt * 0.25f;
      if (want < cur) cur = want;
    } else if (want < cur) {
      cur -= dt * 0.25f;
      if (cur < want) cur = want;
    }
  }
  if (const std::uint32_t sock = SocksEntry(0)) {
    gc::store<float>(sock + 0x6C, b.f(0x63730) * 20.0f);  // DAT_801AF62C
    if (w->level == 0x56 && gc::load<float>(sock + 0x6C) != 0.0f) b.f(0x63728) = gc::load<float>(sock + 0x6C) / 11.0f;
  }
  b.f(0x6371C) += dt;
  b.f(0x63724) = b.f(0x63720);
  b.f(0x63720) += dt * b.f(0x63728);
  // The group script (+0x34A0 +0x10): 80143468 (from the reset 801451A4) sets it to 0 on level 0x56 and to 801E17C0
  // elsewhere, but the block exists only on level 0x56 (80146018). Groups are made only by that script (80144D64, its
  // one caller 80145430), so the groups, their frames (80144FD8) and draws never run: none on the disc (part 491).
  if (b.u(0x34A0 + 0x10) != 0) stub_hit(0x80145430, "Dogfight_A group script (none on the disc)");
  for (std::size_t g = 0; g < 8; ++g)
    if (b.u(0xA0 + g * 0x680 + 0x668) != 0) stub_hit(0x80144FD8, "Dogfight_A fighter group (none on the disc)");
  chris_shots(b);
  for (std::size_t i = 0; i < 0x100; ++i) {
    const std::size_t s = 0x34D0 + i * 0x530;
    if (b.at<std::int32_t>(s + 0x400) == 0) continue;
    const float t = b.f(s + 0x404);
    if (!(b.f(0x63724) < t && t <= b.f(0x63720))) continue;
    if (const std::size_t r = free_fighter(b)) {
      b.f(r + 0xF8) = t;
      chris_spawn(b, r, s);
    }
    int again;
    if (b.f(s + 0x40C) == 0.0f) again = 0;
    else if (b.at<std::int32_t>(s + 0x514) == 0) again = 1;
    else again = --b.at<std::int32_t>(s + 0x518);
    if (again == 0) b.f(s + 0x404) = -1.0f;  // DAT_801AF618
    else b.f(s + 0x404) = t + b.f(s + 0x40C);
  }
  for (std::size_t i = 0; i < 0x60; ++i) {
    const std::size_t r = 0x564D0 + i * 0x130;
    if (b.u(r + 0x110) != 0) chris_fighter(*w, r, true);
  }
  const float t0 = gc::load<float>(SockTrackOf(0).rec + 0x2C), t1 = gc::load<float>(SockTrackOf(1).rec + 0x2C);
  const char* door = nullptr;
  if (435.0f < t0 || 435.0f < t1) door = "door_to_c";  // DAT_801AF61C
  else if (196.0f < t0 || 196.0f < t1) door = "door_to_b";  // DAT_801AF620
  if (door)
    if (LevelDoor* d = LevelDoorFind(door)) LevelCheckpoint(d);  // 800CC3FC
  if (w->area == 0xD) chris_terrain_shake();
  std::uint8_t& shown = LevelEndStates()[0];  // DAT_8040B060
  if (shown == 0 && 3.0f <= g_creature_clock.time) {
    HintShow(0x26A, false);  // 800D875C
    shown = 1;
  }
}

// DAT_80409004 / DAT_80409008: the AI system's player 1 / 2 (the pad players, 800875F8).
Creature* pod_p1() { const AiSys* s = AISys(); return s ? s->p1 : nullptr; }
Creature* pod_p2() { const AiSys* s = AISys(); return s ? s->p2 : nullptr; }

// 800D4F70(c, how, force, 0): unless dead (+0x28F), +0x102C = 0 (DAT_801A5254) when forced (else nothing when +0x102C
// is above 0), then 800D3054(c, how) (CreatureKill).
void pod_force_kill(Creature& c, int how) {
  if (c.dead) return;
  c.x102c = 0.0f;  // DAT_801A5254
  CreatureKill(c, how);
}

// 80103BC8(speed, gravity, out, from, to, relvel): a lob from `from` to `to` moving at relvel: three times, the time
// to reach (the 2D distance from (from x, 0 (DAT_801A9A28), from z) / speed) and to' = to + relvel x it (8000CA44);
// then d = the x / z distance (8000CD68), time = d / speed + dt; out y = (to' y - from y) / time - gravity x 0.5
// (DAT_801A9A2C) x d / speed; out x / z = sin / cos (8000B080 / 8000B144) of atan2(dx, dz) (8000ABDC) x speed.
void pod_lob(float speed, float gravity, float out[3], const float from[3], const float to[3], const float relvel[3]) {
  float t[3] = {to[0], to[1], to[2]};
  for (int i = 0; i < 3; ++i) {
    const float f[3] = {from[0], 0.0f, from[2]};
    const float d[3] = {t[0] - f[0], t[1] - f[1], t[2] - f[2]};  // 8000EDF8
    const float len = std::sqrt(d[2] * d[2] + d[0] * d[0] + d[1] * d[1]);  // 8000CB50
    const float s = len / speed;
    for (int k = 0; k < 3; ++k) t[k] = to[k] + relvel[k] * s;  // 8000CA44
  }
  const float dx = t[0] - from[0], dz = t[2] - from[2];
  const float d = std::sqrt(dz * dz + dx * dx);  // 8000CD68 (y 0)
  const float time = d / speed + g_frame_dt;
  const std::uint32_t yaw = std::uint16_t(NuAtan2D(dx, dz));
  out[1] = (t[1] - from[1]) / time - gravity * 0.5f * (d / speed);
  out[0] = NuSin(yaw) * speed;
  out[2] = NuCos(yaw) * speed;
}

// 801501C8 (the record mines' remove callback): MINE_POP (DAT_80407A32) and POD_MINE_PART (DAT_80407A34) at the part
// (+0x30).
void pod_mine_part_removed(Part& p, int why) {
  (void)why;
  const PodRace& r = g_podrace;
  if (r.a32 != -1)
    if (const LevelWorld* w = CurrentWorld()) EffectAt(LevelEffects(*w), r.a32, p.m[3]);  // 800958F8
  if (r.a34 != -1) EmitterStartAt(r.a34, p.m[3], 1);  // 80074D14
}

// 8014D490 (the block start): DAT_804072F4.. 0x748 bytes cleared (the marker, the records, DAT_80407A00..A38); the
// special "mine" (801AFCB4) in the vehicle scene (world +0x1C8) into DAT_804072F4; with it: DAT_80407A00 = its radius
// (80013764), the areas "nomine_0".."nomine_9" (8008F7A0 on world +0x2E8: -1 for none) into DAT_80407A08[] (count
// DAT_80407A30), DAT_80407A32 = MINE_POP in the level's effects (world +0x1B8), DAT_80407A34 = POD_MINE_PART (80074B88).
void podrace_mines_setup() {
  PodRace& p = g_podrace;
  p.marker = NuSpecial{};
  for (PodRaceRec& r : p.recs) r = PodRaceRec{};
  p.a00 = 0.0f, p.a04 = 0.0f, p.a38 = 0.0f;
  p.a30 = 0, p.a32 = 0, p.a34 = 0;
  for (int& a : p.nomine) a = 0;
  const LevelWorld* w = CurrentWorld();
  if (!w || !NuSpecialFind(w->vehicle_scene.get(), &p.marker, "mine", 1)) return;
  p.a00 = NuSpecialRadius(p.marker);
  for (int i = 0; i < 10; ++i) {
    char name[36];
    std::snprintf(name, sizeof name, "nomine_%d", i);
    p.nomine[p.a30++] = diner_area(AISys(), name);
  }
  p.a32 = EffectFind(LevelEffects(*w), "MINE_POP");
  p.a34 = EmitterTemplateFind("POD_MINE_PART");
  if (podrace_trace())
    std::fprintf(stderr, "[podrace] mines: radius %.2f, MINE_POP %d, POD_MINE_PART %d\n", p.a00, p.a32, p.a34);
}

// 8014D5A0(point): a mine at the point: y = the floor under it (8005A470(0, 5, ..); 2000000 none: the point's y)
// + 0.5 x the radius (DAT_80409CC4); refused inside a nomine area (8012C994(radius x 1 (DAT_80409CC0), ..)) or when
// a line from 100 above player 1's centre (+0x90; DAT_801AFCF4) along the unit x / z direction to it (8000CD68) hits
// (8008FB18(0, radius + distance, ..): its step (DAT_80408DE8) above 1, so one 80059C44 over the unit line); then the
// first free record: on, the position, +0x14 = 0, +0x18 = rand % 0x2000 (DAT_80409CC8), +0x1A = rand (8000C0C0);
// DAT_8040B2DC + 1. The record (or none).
PodRaceRec* podrace_mine_place(const float pt[3]) {
  PodRace& p = g_podrace;
  float y = TerrainFloor(pt);  // 8005A470(0, 5, pt, -1)
  if (y == 2000000.0f) y = pt[1];  // DAT_801AFCEC
  const float pos[3] = {pt[0], 0.5f * p.a00 + y, pt[2]};
  const AiSys* s = AISys();
  for (int i = 0; i < p.a30; ++i) {
    const int a = p.nomine[i];
    if (s && 0 <= a && a < int(s->areas.size()) && diner_in_area(p.a00 * 1.0f, s->areas[std::size_t(a)], pos)) return nullptr;
  }
  Creature* p1 = pod_p1();  // DAT_80409004
  if (p1) {
    float d[3] = {pos[0] - p1->mid[0], 0.0f, pos[2] - p1->mid[2]};
    const float dist = std::sqrt(d[0] * d[0] + d[2] * d[2]);
    if (0.0f < dist) {
      for (float& v : d) v *= 1.0f / dist;  // 8000CA1C
      const float from[3] = {p1->mid[0], p1->mid[1] + 100.0f, p1->mid[2]};
      if (TerrainLineCheck(from, d, nullptr)) return nullptr;
    }
  }
  for (PodRaceRec& r : p.recs) {
    if (r.on) continue;
    r.on = 1;
    std::memcpy(r.pos, pos, sizeof r.pos);
    r.scale = 0.0f;
    r.rx = std::uint16_t(AIRandomStep() % 0x2000u);  // DAT_80409CC8
    r.ry = std::uint16_t(AIRandomStep());
    ++p.b2dc;
    if (podrace_trace())
      std::fprintf(stderr, "[podrace] mine %d at (%.1f %.1f %.1f)\n", int(&r - p.recs), pos[0], pos[1], pos[2]);
    return &r;
  }
  return nullptr;
}

// 8014DA40 (PodRace_A's update): on laps below 4 (DAT_8040B108) with no camera cut (DAT_8040AFA8), DAT_80407A38 += dt;
// past 1 (DAT_801AFCFC): DAT_80407A04 (FLT_MAX at the mode start) = the camera record's +0xAC (803E01C4, how far along)
// the first time; while that is below 100 (DAT_80409CB8) and at least DAT_80407A04: a point ((0.5 - rand) x 60, 0,
// 100) (DAT_80409CB0 / CB4) turned by player 1's sock yaw (+0x626) from its centre; a mine there (8014D5A0) moves
// DAT_80407A04 on by 801E1960[lap] = {0, 1.5, 0.75, 1.5}.
void podrace_mines_drop() {
  PodRace& p = g_podrace;
  const int lap = PodRaceCount();
  if (4 <= lap || GameCameraCut() != 0) return;
  p.a38 += g_frame_dt;
  if (p.a38 <= 1.0f) return;
  const float at = gc::load<float>(0x803E01C4u);
  if (p.a04 == 3.4028234663852886e+38f) p.a04 = at;  // DAT_801AFD00
  Creature* p1 = pod_p1();  // DAT_80409004
  if (!p1 || !(at < 100.0f && p.a04 <= at)) return;
  float pt[3] = {(30.0f + 30.0f) * (0.5f - ScriptRand01()), 0.0f, 100.0f};  // 8000C038
  int yaw = 0;
  float sp[3];
  SocksRecordPoint(SockKeyOf(p1->player, p1->index), sp, &yaw);
  pod_turn_y(pt, yaw);  // 8000C8BC
  for (int k = 0; k < 3; ++k) pt[k] += p1->mid[k];
  static const float kLapStep[4] = {0.0f, 1.5f, 0.75f, 1.5f};  // 801E1960
  if (podrace_mine_place(pt)) p.a04 = at + kLapStep[lap < 0 ? 0 : lap];
}

// 8014D7C8 (PodRace_A's update): the creatures in use (+0x20C 0x80080000) but the lead pod (DAT_80409C90); each mine
// in front of the camera (its offset from the eye 803E01F4 . the z axis 803E01E8 >= 0): +0x10 += dt, the scale (+0x14)
// = min(1 x +0x10 / 1, 1) (DAT_80409CC0 / CBC); each listed creature within (radius x scale + its +0x1EC) on x / z:
// a non-player is killed (800D4F70(c, 3, 1, 0)); a player sets it off: MINE_POP and POD_MINE_PART at it, 80104144(c, 1,
// 1) (800D407C(0, c, 1), the rumble 800D4EC8(0.7, c) and AI +0x708 x 0.5, at least 0.333), the record cleared
// (DAT_8040B2DC - 1; the next creatures test the cleared record) and the player kept in the list when alive. A mine
// behind the camera is cleared.
void podrace_mines_update() {
  PodRace& p = g_podrace;
  Creature* list[0x40];
  int n = 0;
  for (int i = 0; i < 0x40; ++i) {
    Creature* c = CreatureAt(i);
    if (c && (c->f20c & 0x80080000u) == 0x80080000u && c != p.lead) list[n++] = c;
  }
  const float (*cm)[4] = GameCamera().mtx;
  for (PodRaceRec& r : p.recs) {
    if (!r.on) continue;
    const float o[3] = {r.pos[0] - cm[3][0], r.pos[1] - cm[3][1], r.pos[2] - cm[3][2]};  // 8000EDF8
    if (o[2] * cm[2][2] + o[0] * cm[2][0] + o[1] * cm[2][1] < 0.0f) {  // DAT_801AFCF8
      r = PodRaceRec{};
      --p.b2dc;
      continue;
    }
    r.t += g_frame_dt;
    r.scale = 1.0f * r.t / 1.0f;
    if (1.0f < r.scale) r.scale = 1.0f;
    const float rad = p.a00 * r.scale;
    for (int i = 0; i < n; ++i) {
      Creature* c = list[i];
      if (!c) continue;
      const float dx = c->mid[0] - r.pos[0], dz = c->mid[2] - r.pos[2];
      const float reach = rad + c->box_r;  // (+0x1EC)
      if (!(dx * dx + dz * dz < reach * reach)) continue;
      if (c->player == -1) {
        if (podrace_trace()) std::fprintf(stderr, "[podrace] mine %d kills creature %d\n", int(&r - p.recs), c->index);
        pod_force_kill(*c, 3);  // 800D4F70(c, 3, 1, 0)
      } else {
        const LevelWorld* w = CurrentWorld();
        if (p.a32 != -1 && w) EffectAt(LevelEffects(*w), p.a32, r.pos);  // 800958F8
        if (p.a34 != -1) EmitterStartAt(p.a34, r.pos, 1);                // 80074D14
        if (podrace_trace()) std::fprintf(stderr, "[podrace] mine %d hits player %d\n", int(&r - p.recs), c->player);
        CreatureTakeHit(nullptr, *c, 1);  // 80104144: 800D407C(0, c, 1)
        CreatureRumble(c, 0.7f);          // 800D4EC8(0.7) (DAT_801A9A60; its 800AC020: never rumbles)
        c->ai.x708 *= 0.5f;               // DAT_801A9A64
        if (c->ai.x708 < 0.333f) c->ai.x708 = 0.333f;  // DAT_80409890
        r = PodRaceRec{};
        --p.b2dc;
        if (!c->dead) continue;
      }
      list[i] = nullptr;
    }
  }
}

// 8014DDEC's Sebulba part (PodRace_A, a record's creature of type 0x28, with the marker): its +0x108C -= dt; below 0,
// from = its position + 1 up (DAT_801AFD30); with player 1 (else nothing): when the 3D squared distance between their
// centres (8000CD08) is above 3 x 4 x 3 (DAT_80409CE0 / 801AFD40): the target = (3 - 6 rand, 0, 3) (DAT_80409CE4 /
// CE0) turned by player 1's sock yaw from its centre, relvel = (0, 0, DAT_8040B000) turned the same; the lob at 20 /
// -10 (80103BC8); above 10 squared (DAT_80409CDC) the lob normalised x 10, the target = from + it, and the lob again
// with no relvel. (Within 6 the velocity is left as the stack held: zero here.) The marker thrown (80072410: from's
// translation, radii = the marker's radius, gravity -10, flags 0x29A, 800B9164, remove 801501C8, life 5 (DAT_801AFD44));
// +0x108C = 2 x 1 x rand + (2 - 1) (DAT_80409CCC / CD0).
void pod_record_mines(Creature& c, float dt) {
  PodRace& p = g_podrace;
  c.x108c -= dt;
  if (!(c.x108c < 0.0f)) return;
  Creature* p1 = pod_p1();  // DAT_80409004
  const float from[3] = {c.pos[0], c.pos[1] + 1.0f, c.pos[2]};
  if (!p1) return;
  float vel[3] = {0.0f, 0.0f, 0.0f};
  const float d[3] = {p1->mid[0] - c.mid[0], p1->mid[1] - c.mid[1], p1->mid[2] - c.mid[2]};
  const float d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
  if (3.0f * 4.0f * 3.0f < d2) {
    int yaw = 0;
    float sp[3];
    SocksRecordPoint(SockKeyOf(p1->player, p1->index), sp, &yaw);
    float to[3] = {3.0f - (3.0f + 3.0f) * ScriptRand01(), 0.0f, 3.0f};
    pod_turn_y(to, yaw);
    for (int k = 0; k < 3; ++k) to[k] += p1->mid[k];
    float rel[3] = {0.0f, 0.0f, CreatureSockSpeed()};
    pod_turn_y(rel, yaw);
    pod_lob(20.0f, -10.0f, vel, from, to, rel);
    if (10.0f * 10.0f < d2) {
      const float l = std::sqrt(vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2]);  // 8000CB74
      if (l != 0.0f) for (float& v : vel) v *= 10.0f / l;
      for (int k = 0; k < 3; ++k) to[k] = from[k] + vel[k];
      const float zero[3] = {0.0f, 0.0f, 0.0f};
      pod_lob(20.0f, -10.0f, vel, from, to, zero);
    }
  }
  float m[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {from[0], from[1], from[2], 1}};  // 8000DC80
  const float r = NuSpecialRadius(p.marker);
  PartDesc pd;  // 801BB478
  pd.mtx = m;
  pd.vel = vel;
  pd.r = r, pd.coll_r = r;
  pd.gravity = -10.0f;  // DAT_80409CD8
  pd.special = &p.marker;
  pd.x28 = 0;
  pd.flags = 0x29A;
  pd.collide = PartCollideCreatures;  // 800B9164
  pd.remove = pod_mine_part_removed;  // 801501C8
  pd.fade = g_frame_dt;
  pd.life = 5.0f;  // DAT_801AFD44
  PartAdd(pd);  // 80072410
  if (podrace_trace()) std::fprintf(stderr, "[podrace] Sebulba's pod %d throws a mine\n", c.index);
  c.x108c = (1.0f + 1.0f) * ScriptRand01() + (2.0f - 1.0f);
}

}  // namespace

// 8014F86C (sebulba.scp's action): Sebulba racing the players (see level_cbs.hpp).
int PodRaceSebulba(Creature& c, float& timer, bool first) {
  if (first) {
    if (const LevelWorld* w = CurrentWorld()) NuSpecialFind(w->vehicle_scene.get(), &g_seb_mine, "mine", 1);  // DAT_802E9C28
    c.ai.x7e6 = 1;
    c.x351 = 1;
    c.xf04 = 1.0f;  // DAT_801AFF3C
    c.f24 |= 0x4400u;
  }
  Creature* t = nullptr;
  Creature* p1 = pod_p1();  // DAT_80409004
  Creature* p2 = pod_p2();  // DAT_80409008
  if (p1) {
    t = p2;
    if (!p2) t = p1;
    else {
      const float a = c.pos[2] - p1->pos[2], b = c.pos[0] - p1->pos[0];
      const float e = c.pos[2] - p2->pos[2], f = c.pos[0] - p2->pos[0];
      if (b * b + a * a < f * f + e * e) t = p1;
    }
  }
  const int key = SockKeyOf(c.player, c.index);
  float ahead[3];
  SocksAhead(key, 10.0f, ahead);  // 800984DC(DAT_804099FC, ..)
  float dest[3];
  if (!t) {
    c.xf04 = 1.0f;
    std::memcpy(dest, ahead, sizeof dest);
  } else {
    const int tkey = SockKeyOf(t->player, t->index);
    const float want = ((SocksDistance(tkey) - SocksDistance(key)) + 25.0f) / 10.0f + 1.0f;  // DAT_80409D34 / D1C
    const float w = want * CreatureSpeedSum();  // DAT_8040AFE8
    float& f = c.xf04;
    if (w < f) {
      f -= 0.01f;  // DAT_80409D20
      if (f < w) f = w;
    } else if (f < w) {
      f += 0.01f;
      if (w < f) f = w;
    }
    if (1.3f < f) f = 1.3f;       // DAT_80409D24
    else if (f < 0.5f) f = 0.5f;  // DAT_80409D28
    float tl[3], sl[3], sp[3];
    int ty = 0, sy = 0;
    SocksRecordPoint(tkey, sp, &ty);
    for (int k = 0; k < 3; ++k) tl[k] = t->pos[k] - sp[k];  // +0x6C - +0x608
    pod_turn_y(tl, -ty);
    SocksRecordPoint(key, sp, &sy);
    for (int k = 0; k < 3; ++k) sl[k] = c.pos[k] - sp[k];
    pod_turn_y(sl, -sy);
    dest[0] = sl[0] * 0.5f + tl[0] * (1.0f - 0.5f) + ahead[0];  // DAT_80409D18 (not turned back: as the original)
    dest[1] = 0.0f + ahead[1];
    dest[2] = 0.0f + ahead[2];
    timer += g_frame_dt;
    if (1.0f < timer) {  // DAT_80409D30
      // DAT_80409D2C is 0: thrown (its other branch, 8014D5A0 at the feet +0x1AC, never runs).
      if (NuSpecialExists(&g_seb_mine)) {
        const float from[3] = {c.pos[0], c.pos[1] + 1.0f, c.pos[2]};
        const float rel[3] = {t->vel[0] - c.vel[0], t->vel[1] - c.vel[1], t->vel[2] - c.vel[2]};
        float vel[3];
        pod_lob(20.0f, -10.0f, vel, from, t->mid, rel);  // DAT_80409CD4 / CD8
        for (int k = 0; k < 3; ++k) vel[k] += c.vel[k];
        float m[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {from[0], from[1], from[2], 1}};  // 8000DC80
        PartDesc pd;  // 801BB478
        pd.mtx = m;
        pd.vel = vel;
        pd.r = 0.1f, pd.coll_r = 0.1f;  // DAT_801AFF44
        pd.gravity = -10.0f;
        pd.special = &g_seb_mine;
        pd.x28 = 0;
        pd.flags = 0x29B;
        pd.collide = PartCollideCreatures;  // 800B9164
        pd.fade = g_frame_dt;
        PartAdd(pd);  // 80072410
        if (podrace_trace()) std::fprintf(stderr, "[podrace] Sebulba (%d) throws a mine at player %d\n", c.index, t->player);
        timer = 0.0f;
      }
    }
  }
  AISetDestination(0.0f, 0.0f, c, dest, nullptr, 1);  // 8008F45C(0, 0, ctx, dest, 0, 1)
  if (podrace_trace()) {  // (not in the original)
    static int n = 0;
    if (first || ++n % 150 == 0)
      std::fprintf(stderr, "[podrace] Sebulba %d at (%.1f %.1f %.1f) speed x%.2f, sock %.1f, target %d, dest (%.1f %.1f %.1f)%s\n",
                   c.index, c.pos[0], c.pos[1], c.pos[2], c.xf04, SocksDistance(key), t ? t->player : -1, dest[0],
                   dest[1], dest[2], c.dead ? " dead" : "");
  }
  return 0;
}

namespace {


// 8014DDEC (each frame, from 8014E468): a pod record follows its spline.
// - No creature, or it no longer in use (+0x20C bit 31) or dead (+0x28F): the record cleared.
// - Racing (countdown +0xB000 at or below 0): while the point aimed at (+0x50) is under 1 away or behind the matrix's
//   forward (+0x20), the parameter (+0x84) steps 0.001 (DAT_80409B1C) along the spline (801425D0), at most 1. Below 1
//   with the point away: the speed = +0x7C x (1.5 - progress), progress = clock / limit (at most 1); PodRace_B's first
//   lap (world +0x198 0x1B, DAT_8040B108 1) eases in: +0x7C / 0.995, and below 0.01 progress speed x progress / 0.01,
//   else x (1.5 - (progress - 0.01)); the velocity (+0x40) = toward the point x speed. Then (also at the end: the last
//   velocity) the step = velocity x dt onto the position, the turn toward it (8014DB7C(distance / 5, ..)), +0x60 = the
//   step.
// - Sebulba's pod (type 0x28) in PodRace_A with the special DAT_804072F4: its mines (pod_record_mines).
// - Always: +0x3C = 1; the matrix into the creature's AI +0x594 (matrix mode 5), its position (+0x6C) = the matrix's.
void pod_record_update(PodRecord& r, float dt) {
  if (!r.spline) return;
  Creature* c = r.c;
  if (!c || !(c->f20c & 0x80000000u) || c->dead) {
    r = PodRecord{};
    return;
  }
  const PodRace& p = g_podrace;
  if (p.b000 <= 0.0f) {  // DAT_801AFD2C
    float d[3] = {r.target[0] - r.m[3][0], r.target[1] - r.m[3][1], r.target[2] - r.m[3][2]};
    float d2 = d[2] * d[2] + d[0] * d[0] + d[1] * d[1];        // 8000EE58
    float fw = d[2] * r.m[2][2] + d[0] * r.m[2][0] + d[1] * r.m[2][1];  // 8000CA78
    if (r.t < 1.0f) {
      while (d2 < 1.0f || fw < 0.0f) {
        r.t += 0.001f;  // DAT_80409B1C
        if (1.0f < r.t) {
          r.t = 1.0f;
          break;
        }
        pod_spline_eval(r.t, *r.spline, r.target);
        for (int k = 0; k < 3; ++k) d[k] = r.target[k] - r.m[3][k];
        d2 = d[2] * d[2] + d[0] * d[0] + d[1] * d[1];
        fw = d[2] * r.m[2][2] + d[0] * r.m[2][0] + d[1] * r.m[2][1];
      }
    }
    const float dist = std::sqrt(d2);  // 8000ECA4
    bool move = true;
    if (r.t < 1.0f) {
      if (dist != 0.0f) {
        float speed = r.speed;
        float prog = p.b004 / p.b00c;
        if (1.0f < prog) prog = 1.0f;
        float v;
        const LevelWorld* cw = CurrentWorld();
        if (cw && cw->level == 0x1B && PodRaceCount() == 1) {
          speed /= 0.995f;  // DAT_801AFD34
          if (0.01f <= prog) v = speed * 1.5f - speed * (prog - 0.01f);  // DAT_801AFD38 / 801AFD3C
          else v = speed * prog / 0.01f;
        } else {
          v = speed * 1.5f - speed * prog;
        }
        for (int k = 0; k < 3; ++k) r.vel[k] = d[k] * (v / dist);  // 8000CA1C(v / dist, +0x40, d)
      } else {
        move = false;
      }
    }
    if (move) {
      float s[3];
      for (int k = 0; k < 3; ++k) s[k] = r.vel[k] * dt;  // 8000CA1C(DAT_80408E9C, step, +0x40)
      for (int k = 0; k < 3; ++k) r.m[3][k] += s[k];
      pod_orient(dist / 5.0f, r, s, 0, dt);  // DAT_80409B38
      std::memcpy(r.step, s, sizeof s);      // (+0x6C: the step's fourth word, left as it was)
    }
    const LevelWorld* sw = CurrentWorld();
    if (sw && sw->level == 0x1D && c->type == 0x28 && NuSpecialExists(&g_podrace.marker)) pod_record_mines(*c, dt);
  }
  r.m[3][3] = 1.0f;  // DAT_801AFD30
  std::memcpy(c->ai.x594, r.m, sizeof r.m);
  for (int k = 0; k < 3; ++k) c->pos[k] = r.m[3][k];  // (+0x6C = AI +0x5C4..)
}

// 8014F3EC, the script action CreatePod (first run): "spline_id=" (the spline entry with that id), "type=" (the
// name in the area's character list: DAT_80408D08 / D10 = 8012CD50 / 8012CE4C), "spline_start=" / "spline_end="
// (0 / 1, clamped to 0..1), "time_factor=" (1), "pacemaker" (the lead pod DAT_80409C90), "damaged" (+0xF28 0x400).
// With an id below 32, a type, a spline with points and start != end, the first free record: in use, the type, the
// spline, +0x84 = start, the speed +0x7C = length x (end - start) / (limit +0xB00C x time factor) (1 with no limit),
// the matrix the identity at the spline's point start x length (80146B8C) turned toward the point 0.001 further
// (8014DB7C(1, .., 0)), the velocity 0, the point aimed at = the start's, +0x8C = start; then the creature (8012C1C8
// (type, the spline's first point, 0, no script, no path, no group, no snap)) with +0xF28 |= 0x800 (its own movement
// off) and matrix mode +0x107E 5.
int PodRaceCreatePodImpl(int spline_id, int index, float start, float end, float time_factor, bool pacemaker,
                         bool damaged) {
  if (!(std::uint32_t(spline_id) < 0x20u) || index == 0xFF) return 1;
  const int type = CharScriptType(index);
  if (type == 0xFF) return 1;
  // The entry with that id (the search stops after 32 and keeps the last looked at).
  int e = 0;
  while (g_pod_splines[e].id != spline_id && e < 31) ++e;
  const PodSpline& s = g_pod_splines[e];
  start = (start < 0.0f || 1.0f < start) ? (start < 0.0f ? 0.0f : 1.0f) : start;  // DAT_801AFF34 / 801AFF38
  end = (end < 0.0f || 1.0f < end) ? (end < 0.0f ? 0.0f : 1.0f) : end;
  if (s.count == 0 || start == end) return 1;
  PodRecord* r = nullptr;
  for (PodRecord& q : g_pod_recs)
    if (!q.used) {
      r = &q;
      break;
    }
  if (!r) return 1;
  *r = PodRecord{};
  r->used = true;
  r->type = type;
  r->spline = &s;
  r->t = start;
  const float lim = g_podrace.b00c * time_factor;
  r->speed = 0.0f < lim ? s.length * (end - start) / lim : 1.0f;
  float a[4], b[4];
  pod_spline_at(start * s.length, s, a);
  pod_spline_at((start + 0.001f) * s.length, s, b);  // DAT_80409B1C
  for (int i = 0; i < 4; ++i)
    for (int k = 0; k < 4; ++k) r->m[i][k] = i == k ? 1.0f : 0.0f;  // 8000DC10
  for (int k = 0; k < 4; ++k) r->m[3][k] = a[k];
  const float dir[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
  pod_orient(1.0f, *r, dir, 0, g_frame_dt);  // (DAT_80408E9C)
  std::memcpy(r->target, a, sizeof a);
  r->start = start;
  Creature* c = CreatureScriptSpawn(type, s.pts[0], 0, nullptr, nullptr, true);
  r->c = c;
  if (c) {
    c->f28 |= 0x800u;
    c->mode = 5;
    if (pacemaker) g_podrace.lead = c;
    if (damaged) c->f28 |= 0x400u;
  }
  if (podrace_trace())
    std::fprintf(stderr, "[podrace] pod type 0x%02X on spline %d (%d points, length %.1f) %.2f..%.2f speed %.2f%s%s -> %d\n",
                 type, s.id, s.count, s.length, start, end, r->speed, pacemaker ? " pacemaker" : "",
                 damaged ? " damaged" : "", c ? c->index : -1);
  return 1;
}

// 8014FD18 / 8014FE90 / 8014F270's shared start: the block (world +0x198C) cleared, 80142BA8(block, 0x20),
// 8014D490 and 8010BD90 (the pod trail's instances forgotten).
void podrace_block_start() {
  PodTrailReset();  // 8010BD90
  PodRace& p = g_podrace;
  p.b000 = p.b004 = p.b008 = p.b00c = p.b010 = p.b014 = 0.0f;
  p.b018 = p.b01c = 0;
  // 8014FD18: DAT_80409C94 = world +0x198C; none -> "Podrace not working" (the assert handler 80009948).
  const LevelWorld* cw = CurrentWorld();
  p.block = cw && cw->chris_race;
  if (!p.block) std::fprintf(stderr, "[podrace] Podrace not working\n");
  for (PodRecord& r : g_pod_recs) r = PodRecord{};
  if (const LevelWorld* w = CurrentWorld()) pod_splines_load(*w);  // 80142BA8(block, 0x20)
  podrace_mines_setup();  // 8014D490
}

// The mode callbacks' shared part (8014ECEC / 8014EF58 / 8014FF48): the clock 0, +0xA600 cleared, DAT_80409C98 0,
// DAT_8040A810 -1, the race number DAT_8040B068 by DAT_8040B108 (the lap: 1..3; others leave it), the lead pod none.
void podrace_mode(int r1, int r2, int r3) {
  PodRace& p = g_podrace;
  p.b004 = 0.0f;  // DAT_801AFE14 / 801AFEA0 / 801AFF4C
  for (PodRecord& r : g_pod_recs) r = PodRecord{};  // (+0xA600 cleared)
  p.out_of_time = 0;
  p.shown_second = -1;
  const int lap = PodRaceCount();  // DAT_8040B108
  if (lap == 1) CreatureSetRace(r1);
  else if (lap == 2) CreatureSetRace(r2);
  else if (lap == 3) CreatureSetRace(r3);
  p.lead = nullptr;
  if (podrace_trace()) std::fprintf(stderr, "[podrace] mode: lap %d race %d\n", lap, CreatureRace());
}

// 8014EBBC (every update): with a lead pod (DAT_80409C90): with no wipe (DAT_80408F00 -0.1, DAT_801AFDF8) and the
// screen not frozen (DAT_80408F20, 8009E8B4), the pulse DAT_8040AFA4 += 2 dt (at most 1,
// DAT_801AFDFC) and, in the first 0.1 s of every 0.2 (fmod(803E04B0, 0.2): DAT_801AFE00 / FE04), a HUD flyer of the
// special 0xD1 (DAT_8040948C) at the lead pod's top (+0x1A0): 800D5680(0.08 (DAT_80409CF4), 0, 0, none, +0x1A0, none,
// 0xFF, 0x3F, 0x3F, 0x8083), its alpha (+0x90) = sin(pulse x 16384) x 128 (DAT_801AFE0C / FE10). Otherwise the pulse 0.
// The lead pod is the pacemaker (CreatePod). Special 0xD1 + lap is also the lap sign (8014E734).
void podrace_lead_marker(float dt) {
  PodRace& p = g_podrace;
  if (!p.lead) return;
  if (WipeValue() != -0.1f || FrameFrozen()) {
    p.afa4 = 0.0f;
    return;
  }
  p.afa4 += dt + dt;
  if (1.0f < p.afa4) p.afa4 = 1.0f;  // DAT_801AFDFC
  if (!(std::fmod(g_mode_clock, 0.2f) < 0.1f)) return;  // 8000B2C4
  HudFlyerArgs().special = 0xD1;  // DAT_8040948C
  if (HudFlyer* f = HudFlyerAdd(0.08f, 0.0f, 0.0f, nullptr, p.lead->head, nullptr, 0xFF, 0x3F, 0x3F, 0x8083))
    f->alpha = std::uint8_t(int(NuSin(std::uint32_t(int(p.afa4 * 16384.0f))) * 128.0f));  // 8000B080
}

// 8014E468 (every update): the start countdown, then the race clock.
// - Countdown (+0xB000 > 0): the time left = the limit, DAT_8040AFE8 (the scroll speed sum) 0 and both players'
//   (801D5338 / 801D533C, +0x20C 0x1000000) AI +0x708 0; the countdown runs down by dt with no wipe (DAT_80408F00
//   -0.1); crossing 2.9 / 1.5 "PodX_EngStartup1" / "PodX_EngStartup2"; then "Pod_Race_Light" at each whole second,
//   "Pod_Race_Go" at 0.
// - Race: the clock + dt; with a limit (+0xB00C > 0) the time left = limit - clock; at 0 (held at 0): each player
//   loses studs (800D5378(c, 1)), DAT_80409C98 = 1, 800D4F70(DAT_80409004, 3, 1, 0), and every +0xB018th
//   time the limit grows by +0xB014 up to +0xB010.
// - Then each pod record in use: 8014DDEC (none here).
void podrace_clock(float dt) {
  PodRace& p = g_podrace;
  const float prev = p.b000;
  if (prev <= 0.0f) {  // DAT_801AFDBC
    p.b004 += dt;
    if (0.0f < p.b00c && (p.b008 = p.b00c - p.b004) < 0.0f) {
      p.b008 = 0.0f;
      for (int i = 0; i < 2; ++i)
        if (Creature* c = g_players[i]; c && (c->f20c & 0x1000000u)) studs_lose(*c, 1);  // 800D5378
      p.out_of_time = 1;
      if (Creature* p1 = pod_p1()) pod_force_kill(*p1, 3);  // 800D4F70(DAT_80409004, 3, 1, 0)
      ++p.b01c;
      if (p.b00c < p.b010 && p.b018 != 0 && p.b01c % p.b018 == 0) {
        p.b00c += p.b014;
        if (p.b010 < p.b00c) p.b00c = p.b010;
      }
    }
  } else {
    p.b008 = p.b00c;
    CreatureSetSpeedSum(0.0f);  // DAT_8040AFE8
    for (int i = 0; i < 2; ++i)
      if (Creature* c = g_players[i]; c && (c->f20c & 0x1000000u)) c->ai.x708 = 0.0f;
    if (WipeValue() == -0.1f) p.b000 -= dt;  // (no wipe: DAT_80408F00 == DAT_801AFDC0)
    if (p.b000 < 2.9f && 2.9f <= prev) SfxPlayName("PodX_EngStartup1", nullptr);  // DAT_801AFDC4
    if (p.b000 < 1.5f && 1.5f <= prev) SfxPlayName("PodX_EngStartup2", nullptr);  // DAT_801AFDC8
    if (0.0f < p.b000) {
      if (int(p.b000) != int(prev)) SfxPlayName("Pod_Race_Light", nullptr);
    } else {
      SfxPlayName("Pod_Race_Go", nullptr);
    }
    if (podrace_trace() && int(p.b000) != int(prev))
      std::fprintf(stderr, "[podrace] countdown %.2f\n", p.b000);
  }
  for (PodRecord& r : g_pod_recs)
    if (r.used) pod_record_update(r, dt);  // 8014DDEC
  if (podrace_trace() && p.b000 <= 0.0f && int(p.b004 / 5.0f) != int((p.b004 - dt) / 5.0f))  // (not in the original)
    for (const PodRecord& r : g_pod_recs)
      if (r.used)
        std::fprintf(stderr, "[podrace] %5.1f s pod %d (type 0x%02X) t %.3f at (%.1f %.1f %.1f) speed %.1f\n", p.b004,
                     r.c ? r.c->index : -1, r.type, r.t, r.m[3][0], r.m[3][1], r.m[3][2],
                     std::sqrt(r.vel[0] * r.vel[0] + r.vel[1] * r.vel[1] + r.vel[2] * r.vel[2]));
}

// The boost specials (DAT_803EAD24, 0xC each) shown or hidden; 8014F270 hides the first 17 (to 803EADE5), the
// others show the first 10 (to 803EAD91).
void podrace_boosts(int n, bool on) {
  for (int i = 0; i < n; ++i)
    if (NuSpecialExists(&g_podrace.boosts[i])) NuSpecialSetVisible(g_podrace.boosts[i], on ? 1 : 0);  // 800130F4 / 80013200
}

// 8014FD18 (PodRace_A +0x18, the level start): the block start.
void podrace_a_start() { podrace_block_start(); }

// 8014ECEC (PodRace_A +0x1C, mode start): races 3 / 6 / 9; the records DAT_80407300 cleared, DAT_80407A04 FLT_MAX
// (DAT_801AFE18), DAT_80407A38 0, DAT_8040B2DC 0.
void podrace_a_mode() {
  podrace_mode(3, 6, 9);
  PodRace& p = g_podrace;
  for (PodRaceRec& r : p.recs) r = PodRaceRec{};
  p.a04 = 3.4028234663852886e+38f;
  p.a38 = 0.0f;
  p.b2dc = 0;
}

// 8014FD9C (PodRace_A +0x20): 8014EBBC, 8014E468, 8014DA40, 8014D7C8.
void podrace_a_update() {
  podrace_lead_marker(g_frame_dt);
  podrace_clock(g_frame_dt);
  podrace_mines_drop();    // 8014DA40
  podrace_mines_update();  // 8014D7C8
}

// 8014FDC8 (PodRace_A +0x24, the draw): with the special DAT_804072F4, each record in use drawn at its scale
// (8000DCE0), position (8000DEF0), turned about its x (+0x18) then y (+0x1A) (8000E318 / 8000E498).
void podrace_a_draw() {
  PodRace& p = g_podrace;
  if (!NuSpecialExists(&p.marker)) return;  // 800130F4
  for (const PodRaceRec& r : p.recs) {
    if (!r.on) continue;
    float m[4][4] = {{r.scale, 0, 0, 0}, {0, r.scale, 0, 0}, {0, 0, r.scale, 0}, {0, 0, 0, 1}};
    for (int k = 0; k < 3; ++k) m[3][k] += r.pos[k];
    jturn_x(m, r.rx);
    jturn_y(m, r.ry);
    NuSpecialDraw(p.marker, m);  // 80013070
  }
}

// 8014FE90 (PodRace_B +0x18): the block start; DAT_8040A820 0, DAT_8040A824 1, DAT_80409CFC 0; on the first two laps
// (DAT_8040B108 < 2: the first) the countdown +0xB000 = 3 (DAT_801AFF48).
void podrace_b_start() {
  podrace_block_start();
  PodRace& p = g_podrace;
  p.a820 = 0;
  p.a824 = 1;
  p.cfc = 0;
  if (PodRaceCount() < 2) p.b000 = 3.0f;
}

// 8014EF58 (PodRace_B +0x1C): races 1 / 4 / 7; the end states DAT_8040B060 / B061 0; DAT_80409CF8 = minicut 0x17's
// instance (8011EBF4); the level scene's "collapsing_mush" into DAT_803EAD24 (80012D00, warning); on laps 1..2 minicut
// 0x18's instance reset (8003AD00).
void podrace_b_mode() {
  podrace_mode(1, 4, 7);
  g_end[1] = 0, g_end[0] = 0;
  PodRace& p = g_podrace;
  p.cut17 = MinicutInstance(0x17);
  if (const LevelWorld* w = CurrentWorld(); w && w->scene)
    NuSpecialFind(w->scene.get(), &p.boosts[0], "collapsing_mush", 1);
  if (podrace_trace())
    std::fprintf(stderr, "[podrace] PodRace_B: collapsing_mush %s\n", NuSpecialExists(&p.boosts[0]) ? "found" : "missing");
  if (PodRaceCount() < 3)
    if (NuGCutInstance* in = MinicutInstance(0x18)) NuGCutReset(*in);
}

// 8014F058 (PodRace_B +0x20). On lap 2 after the clock's first second, with DAT_80409CFC (never set here), the cut
// machine on DAT_8040B061: 0 -> minicut 0x17 past +0xAC 65 (1); 1 -> when 0x17's instance switched camera (+0x88
// 0x80000), minicut 0x18 and its timer (2); 2 -> the timer down by dt: at 0 minicut 0x19, the runs + 1 (every
// DAT_8040A824th the time + step up to the most) and 4; else past 85, 3; 3 -> with "collapsing_mush" 800137D0(it,
// 800133FC(it)) false: 4. Then 8014EBBC, 8014E468; on lap 1 with end state 0, area 3's progress byte +1 0
// (803E03C1) and 3 s into the mode (DAT_801AFEAC): hint 0x27E (800D875C(0x27E, 0)) and end state 1.
void podrace_b_update() {
  PodRace& p = g_podrace;
  const float dt = g_frame_dt;
  if (PodRaceCount() == 2 && 1.0f < p.b004 && p.cfc != 0) {
    const float at = gc::load<float>(0x803E01C4u);  // the camera record 803E0118 +0xAC (its sock record +0x2C)
    std::uint8_t& st = g_end[1];
    if (st == 2) {
      p.d10 -= dt;
      if (p.d10 < 0.0f) {
        minicut_start(0x19, "PodRace_B: collapse");
        ++p.a820;
        if (0 < p.a824 && p.a820 % p.a824 == 0 && (p.d08 += p.d14, p.d0c < p.d08)) p.d08 = p.d0c;
        st = 4;
      } else if (p.d04 < at) {
        st = 3;
      }
    } else if (st < 3) {
      if (st == 0) {
        if (p.d00 < at) minicut_start(0x17, "PodRace_B: lap 2"), st = 1;
      } else if (st == 1 && p.cut17 && (p.cut17->flags & 0x80000u)) {
        minicut_start(0x18, "PodRace_B: lap 2 second cut");
        st = 2;
        p.d10 = p.d08;
      }
    } else if (st == 3 && NuSpecialExists(&p.boosts[0])) {  // 800130F4
      // 800137D0(sp, 800133FC(sp)): its box (a display instance: +0x80 / +0x90) through its matrix against the
      // camera (80023628 with DAT_8018F9EC = 0.0); out of view (0): 4.
      float lo[3], hi[3], m[4][4];
      NuSpecialBox(p.boosts[0], lo, hi);
      NuSpecialMatrix(p.boosts[0], m);
      if (NuDlFrustumTest(0.0f, lo, hi, m) == 0) {
        st = 4;
        if (podrace_trace()) std::fprintf(stderr, "[podrace] PodRace_B: collapsing_mush out of view\n");
      }
    }
  }
  podrace_lead_marker(dt);
  podrace_clock(dt);
  if (PodRaceCount() == 1 && g_end[0] == 0 && g_progress[0x110 + 3 * 8 + 1] == 0 && 3.0f <= g_mode_time) {
    HintShow(0x27E, false);  // 800D875C(0x27E, 0)
    if (podrace_trace()) std::fprintf(stderr, "[podrace] PodRace_B: hint 0x27E at %.2f s\n", g_mode_time);
    g_end[0] = 1;
  }
}

// 8014F270 (PodRace_C +0x18): the block start; end state 0; the level scene's "boost0%i" (i 1..10: boost01 ..
// boost09, boost010) into DAT_803EAD24.. (80012D00, warning). Out of free play (DAT_804091F8: not ported, 0) and with
// minicut 0x1A not played in the area (803EACDE): the first 17 hidden; else the first 10 shown and end state 2.
void podrace_c_start() {
  podrace_block_start();
  g_end[0] = 0;
  PodRace& p = g_podrace;
  if (const LevelWorld* w = CurrentWorld(); w && w->scene) {
    char name[16];
    for (int i = 1; i <= 10; ++i) {
      std::snprintf(name, sizeof name, "boost0%i", i);  // DAT_801AFEB0
      NuSpecialFind(w->scene.get(), &p.boosts[i - 1], name, 1);
    }
  }
  if (podrace_trace()) {
    int n = 0;
    for (int i = 0; i < 10; ++i) n += NuSpecialExists(&p.boosts[i]) ? 1 : 0;
    std::fprintf(stderr, "[podrace] PodRace_C: %d of 10 boost specials found\n", n);
  }
  constexpr bool kFreePlayOn = false;  // DAT_804091F8
  if (!kFreePlayOn && !MinicutPlayed(0x1A)) {
    podrace_boosts(17, false);
  } else {
    podrace_boosts(10, true);
    g_end[0] = 2;
  }
}

// PodRace_C's snipers (DAT_804071B4: 10 records of 0x20; DAT_8040B2D8 their count).
struct PodSniper {
  float from[3] = {};  // +0x00 (the muzzle: the spline's even point)
  float aim[3] = {};   // +0x0C (the spot watched: the odd point after it)
  float timer = 0.0f;  // +0x18
  float lock = 0.0f;   // +0x1C (aiming at a player while above 0)
};
PodSniper g_snipers[10];
int g_sniper_count = 0;  // DAT_8040B2D8
int g_sniper_turn = 0;   // DAT_80409CAC (which player, alternating with two)

// 8014D0A8 (PodRace_C's mode): DAT_8040B2D8 = 0; on a lap (DAT_8040B108 != 0) the level scene's (world +0x1C0) spline
// "Sniper%d" of the lap (800138D4): its points in pairs (muzzle, aim spot), up to 10, each timer 0.25 x 0.5 + rand x
// 0.25 (DAT_80409C9C / 801AFCA8), lock 0 (DAT_801AFCAC). (An odd last point would pair with the memory after it: the
// port stops there; not in the original.)
void podrace_snipers_setup() {
  g_sniper_count = 0;
  const int lap = PodRaceCount();
  if (lap == 0) return;
  const LevelWorld* w = CurrentWorld();
  if (!w || !w->scene) return;
  char name[20];
  std::snprintf(name, sizeof name, "Sniper%d", lap);
  const NuSpline* sp = NuSplineFind(w->scene.get(), name);
  if (!sp) return;
  for (int i = 0; i < sp->count && g_sniper_count < 10 && i + 1 < sp->count; i += 2) {
    PodSniper& r = g_snipers[g_sniper_count++];
    sp->point(i, r.from);
    sp->point(i + 1, r.aim);
    r.timer = 0.25f * 0.5f + ScriptRand01() * 0.25f;  // 8000C038
    r.lock = 0.0f;
  }
  if (podrace_trace()) std::fprintf(stderr, "[podrace] %s: %d snipers\n", name, g_sniper_count);
}

// 8014D1F8 (PodRace_C's update): per sniper, the players in use (801D5338, 2) within 90 (DAT_80409CA8) of its aim spot
// on x / z make it active; within 2.5 (DAT_80409CA4) the lock = 2 (DAT_80409CA0). Its timer += dt; active and past 0.25:
// timer 0, and a shot at: with the lock, a player (with two, DAT_80409CAC alternating) led by its velocity at 50
// (800BA584, DAT_804091B8), the lock -= dt (down to 0); else a random point within 2.5 of the aim spot (8000C038,
// 8000C8BC by a random angle). The bolt (800B6D94(50, 3 (DAT_804091BC), 0, 0, none, muzzle, RotX(atan2(-dy, d)) then
// RotY(atan2(dx, dz)), kind 6, 0)); the angles kept in DAT_8040B120 / DAT_8040B05C (the aim globals).
void podrace_snipers_update() {
  for (int i = 0; i < g_sniper_count; ++i) {
    PodSniper& r = g_snipers[i];
    bool near = false;
    for (int k = 0; k < 2; ++k) {
      const Creature* c = g_players[k];
      if (!c || (c->f20c & 0x80080000u) != 0x80080000u) continue;
      const float dx = c->mid[0] - r.aim[0], dz = c->mid[2] - r.aim[2];
      const float d2 = dx * dx + dz * dz;
      if (d2 < 90.0f * 90.0f) {
        near = true;
        if (d2 < 2.5f * 2.5f) r.lock = 2.0f;
      }
    }
    r.timer += g_frame_dt;
    if (!near || !(0.25f <= r.timer)) continue;
    r.timer = 0.0f;
    float at[3];
    if (0.0f < r.lock) {
      if (pod_p2()) g_sniper_turn = g_sniper_turn == 0;  // DAT_80409008
      else g_sniper_turn = 0;
      const Creature* t = g_sniper_turn ? pod_p2() : pod_p1();
      if (!t) continue;
      float p[3] = {t->mid[0], t->mid[1], t->mid[2]};  // 800BA584: three rounds of the time to it at 50
      for (int n = 0; n < 3; ++n) {
        const float d[3] = {p[0] - r.from[0], p[1] - r.from[1], p[2] - r.from[2]};
        const float tt = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) / 50.0f;
        for (int k = 0; k < 3; ++k) p[k] = t->mid[k] + t->vel[k] * tt;
      }
      std::memcpy(at, p, sizeof at);
      r.lock -= g_frame_dt;
      if (r.lock < 0.0f) r.lock = 0.0f;
    } else {
      at[0] = 0.0f, at[1] = 0.0f, at[2] = 2.5f * ScriptRand01();
      pod_turn_y(at, int(AIRandomStep()));  // 8000C8BC(.., 8000C0C0())
      for (int k = 0; k < 3; ++k) at[k] += r.aim[k];
    }
    const float d[3] = {at[0] - r.from[0], at[1] - r.from[1], at[2] - r.from[2]};  // 8000CCA4
    const float dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    const std::uint16_t yaw = std::uint16_t(NuAtan2D(d[0], d[2]));
    const std::uint16_t pitch = std::uint16_t(NuAtan2D(-d[1], dist));
    const float cp = NuCos(pitch), sn = NuSin(pitch);
    float m[4][4] = {{1, 0, 0, 0}, {0, cp, sn, 0}, {0, -sn, cp, 0}, {0, 0, 0, 1}};  // 8000DD40
    NuMtxRotateY(m, yaw);  // 8000E3C0
    BlastSpawn(50.0f, 3.0f, 0.0f, 0.0f, nullptr, r.from, m, 6, 0);  // DAT_804091B8 / BC
    if (podrace_trace())
      std::fprintf(stderr, "[podrace] sniper %d fires at (%.1f %.1f %.1f)%s\n", i, at[0], at[1], at[2],
                   0.0f < r.lock ? " (locked)" : "");
  }
}

// 8014FF48 (PodRace_C +0x1C): races 2 / 5 / 8; 8014D0A8 the snipers.
void podrace_c_mode() {
  podrace_mode(2, 5, 8);
  podrace_snipers_setup();  // 8014D0A8
}

// 8014FFE8 (PodRace_C +0x20): 8014EBBC, 8014E468, 8014D1F8; end state 1 shows the first 10 boosts (2).
void podrace_c_update() {
  podrace_lead_marker(g_frame_dt);
  podrace_clock(g_frame_dt);
  podrace_snipers_update();  // 8014D1F8
  if (g_end[0] == 1) {
    podrace_boosts(10, true);
    g_end[0] = 2;
  }
}

// 8014E734 (the three races' +0x2C, the 2D pass):
// - the lap sign: with DAT_8040A814 > 0 and the game special 0xD1 + lap (world +0x76C, +0x774 set), at (0, 0.6125
//   (DAT_8040953C), 1), scale 0.16 (DAT_80409CE8), alpha DAT_8040A814 (800D9264; specials: phase 0);
// - the time left (+0xB008 > 0 with DAT_8040A818 > 0) and the countdown (+0xB000 > 0 with DAT_8040A81C != 0): "%i" of
//   the whole seconds + 1 at (0, 0.425 (DAT_80409CEC), 1), scale 0.75 (DAT_80409CF0) x f, f = 1, or past 0.7 into the
//   second 1 + (frac - 0.7) / 0.3 (8000B2C4: fmod); orange (0xFF, 0x3F, 0) / green (0, 0xFF, 0), alpha fade x 128 (text:
//   phase 1).
void podrace_2d() {
  const LevelWorld* w = CurrentWorld();
  if (!w) return;
  PodRace& p = g_podrace;
  if (g_phase == 0) {
    const int idx = PodRaceCount() + 0xD1;
    if (0.0f < p.a814 && unsigned(idx) < unsigned(LevelWorld::kSpecials) && NuSpecialExists(&w->specials[idx]))
      HudSpecialAt(*w, idx, 0.0f, 0.6125f, 1.0f, 0.16f, 0.16f, 0.16f, p.a814);
    return;
  }
  const auto number = [](float v, float fade, unsigned r, unsigned g) {
    char text[16];
    std::snprintf(text, sizeof text, "%i", int(v) + 1);  // DAT_801AFDCC
    const float frac = std::fmod(v, 1.0f);
    float f = 1.0f;
    if (0.7f <= frac) f = (frac - 0.7f) / 0.3f + 1.0f;  // DAT_801AFDD8 / DAT_801AFDDC
    const float s = f * 0.75f;
    GameTextDraw(0.0f, 0.425f, 1.0f, s, s, text, 0, r, g, 0, unsigned(int(fade * 128.0f)) & 0xFF);
  };
  if (0.0f < p.a818 && 0.0f < p.b008) number(p.b008, p.a818, 0xFF, 0x3F);
  if (p.a81c != 0.0f && 0.0f < p.b000) number(p.b000, p.a81c, 0, 0xFF);
}

// 8014E9B8 (800D64B0's end: area 3, level flags without 0x5000).
// - With no wipe (DAT_80408F00 -0.1, DAT_801AFDE4), no camera cut (DAT_8040AFA8) and no pause
//   (DAT_8040AFAC: a minicut here): the lap sign's fade DAT_8040A814 moves by 2 dt toward 1 while an in-game menu is
//   up (DAT_8040912C: none ported) or on PodRace_B from 1 to 6 s into the mode (DAT_801AFDEC / F0), else toward 0.
//   Otherwise the three fades are 0.
// - With the block, no menu and under 10 s left (DAT_801AFDF4): DAT_8040A810 = the whole seconds left and the time
//   fade up by 2 dt to 1; else that fade 0. A new second > 0: the tick / tock (800E6484).
// - The countdown fade DAT_8040A81C up by 2 dt to 1 while +0xB000 > 0 (no menu, with the block).
void podrace_hud(const LevelWorld& w, float dt) {
  PodRace& p = g_podrace;
  const int prev = p.shown_second;
  const bool menu = PauseActive();  // DAT_8040912C
  if (WipeValue() == -0.1f && GameCameraCut() == 0 && !MinicutActive()) {
    float t = 0.0f;  // DAT_801AFDE8
    if (menu || (w.level == 0x1B && 1.0f <= g_mode_time && g_mode_time < 6.0f)) t = 1.0f;
    if (p.a814 <= t) {
      if (t > p.a814 && t < (p.a814 += dt + dt)) p.a814 = t;
    } else {
      p.a814 -= dt + dt;
      if (p.a814 < t) p.a814 = t;
    }
  } else {
    p.a81c = p.a814 = p.a818 = 0.0f;
  }
  if (menu || !p.block || 10.0f <= p.b008) {
    p.a818 = 0.0f;
  } else {
    p.shown_second = int(p.b008);
    if (p.a818 < 1.0f && 1.0f < (p.a818 += dt + dt)) p.a818 = 1.0f;
  }
  if (0 < p.shown_second && p.shown_second != prev) {
    g_tock = g_tock == 0 ? 1 : 0;
    SfxPlayName(g_tock != 0 ? "CountdownTimerTock" : "CountdownTimerTick", nullptr);  // 800E6484
  }
  if (!menu && p.block && 0.0f < p.b000 && p.a81c < 1.0f && 1.0f < (p.a81c += dt + dt)) p.a81c = 1.0f;
}

}  // namespace

void PodRaceHudTick(const LevelWorld& w, float dt) { podrace_hud(w, dt); }
int PodRaceCreatePod(int spline_id, int index, float start, float end, float time_factor, bool pacemaker,
                     bool damaged) {
  return PodRaceCreatePodImpl(spline_id, index, start, end, time_factor, pacemaker, damaged);
}
bool PodRaceLapTimeOpen() { return g_podrace.block && g_podrace.b00c == 0.0f; }  // (+0xB00C == DAT_801AFF70)
bool PodRaceMushroomArmed() { return g_podrace.cfc != 0; }
void PodRaceMushroomSet(int key, float v) {  // 8014EDCC (80083958 values)
  PodRace& p = g_podrace;
  switch (key) {
    case 0: p.d00 = v; break;
    case 1: p.d04 = v; break;
    case 2: p.d0c = v; break;
    case 3: p.d08 = v; break;
    case 4: p.d14 = v; break;
    case 5: p.a824 = int(v); break;
    default: break;
  }
  if (p.d0c < p.d08) p.d0c = p.d08;
}
void PodRaceMushroomArm() {
  g_podrace.cfc = 1;
  if (podrace_trace())
    std::fprintf(stderr, "[podrace] MushroomCollapse: crash at %.1f, collapse at %.1f, cut %.1f (most %.1f, +%.1f every %d)\n",
                 g_podrace.d00, g_podrace.d04, g_podrace.d08, g_podrace.d0c, g_podrace.d14, g_podrace.a824);
}

namespace {
float race_along() { return gc::load<float>(0x803E01C4u); }  // (the camera record's +0xAC)
int race_level() { const LevelWorld* w = CurrentWorld(); return w ? w->level : -1; }  // (world +0x198)
}  // namespace
bool PodRaceMusicTusken() {  // 8015015C
  if (race_level() != 0x1B || PodRaceCount() != 1) return false;
  const float at = race_along();
  return 182.0f < at && g_podrace.b004 < g_podrace.b00c - 2.8f + at - 182.0f;  // DAT_801AFF64 / 68
}
bool PodRaceMusicSebulba() {  // 801500F0
  if (race_level() != 0x1C || PodRaceCount() != 3) return false;
  const float at = race_along();
  return 195.0f < at && g_podrace.b004 < g_podrace.b00c - 2.8f + at - 195.0f;  // DAT_801AFF5C / 60
}
bool PodRaceMusicExplode() {  // 80150068
  if (race_level() != 0x1B || PodRaceCount() != 2 || !(1.0f < g_podrace.b004) || g_podrace.cfc == 0) return false;
  const float at = race_along();
  return g_podrace.d00 - 15.0f < at && at <= g_podrace.d00 + 5.0f;  // DAT_801AFF50 / 54 / 58
}

void PodRaceSetLapTimes(const float* maxlap, const float* lap, const int* attempts, const float* inc) {
  PodRace& p = g_podrace;
  if (maxlap) p.b010 = *maxlap;
  if (lap) p.b00c = *lap;
  if (attempts) p.b018 = *attempts;
  if (inc) p.b014 = *inc;
  if (p.b010 == 0.0f) p.b010 = p.b00c;
  if (podrace_trace())
    std::fprintf(stderr, "[podrace] lap time %.1f (most %.1f, +%.1f every %d)\n", p.b00c, p.b010, p.b014, p.b018);
}

std::uint32_t LevelModeSwitch(const LevelWorld& w) {  // 800B4DF0's switch on world +0x198
  std::uint32_t flags = 0;
  const int pod = PodRaceCount();  // DAT_8040B108
  switch (w.level) {
    case 0x4C:  // Gunship_A: end state 1 -> 2, the second cleared. With DAT_8040B110 (800CC3FC's checkpoint door, set by
                // its update 800C3EEC) 80105500(world, 0, 2, 1).
      if (g_end[0] == 1) g_end[0] = 2;
      g_end[1] = 0;
      if (LevelCheckpointDoor()) ObstacleChainSet(w, 0, 2);
      break;
    case 0x1D:  // PodRace_A: on the third race (DAT_8040B108 == 3) minicut 0x1B, once (803EACDF = 803EACC4[0x1B]).
      if (pod == 3 && !MinicutPlayed(0x1B)) {
        MinicutStart(0x1B);  // 8011E308
        MinicutSetPlayed(0x1B, 1);
      }
      PodTrailReset();  // 8010BD90 (first in the original: the pod trail's instances 801DEC0C..28 forgotten)
      flags |= 0x40;
      break;
    case 0x3A:  // Kamino_F: the obstacle lift_up reset (80105DEC(0, "lift_up")).
      if (const int i = ObstacleIndex("lift_up"); i >= 0) ObstacleReset(&Obstacles()[std::size_t(i)]);
      break;
    case 0x2D: {  // Maul_A: 800CC628: chains 1 and 5 to link 10 once MaulOnTheRun (DAT_80409238 +0x28) is set, else 0;
                  // chains 6 and 7 to link 10.
      const int l = (g_maul_a.run && *g_maul_a.run != 0.0f) ? 10 : 0;
      ObstacleChainSet(w, 1, l);
      ObstacleChainSet(w, 5, l);
      ObstacleChainSet(w, 6, 10);
      ObstacleChainSet(w, 7, 10);
      break;
    }
    case 0x42:  // Factory_B: the conveyor's minicut 0x33 (8011E308).
      MinicutStart(0x33);
      break;
    case 0x1B:  // PodRace_B: before the third race the obstacle collapsing_mush held (801088F4).
      if (pod < 3) ObstacleHold("collapsing_mush");
      PodTrailReset();  // 8010BD90 (as PodRace_A)
      flags |= 0x40;
      break;
    case 0x1C:  // PodRace_C: the avalanche stopped (80108EEC) before the third race, else set going (80107BFC);
                // minicut 0x1A once on the first; before the second, the gadget update skips it (DAT_8040B10C).
      if (pod < 3) ObstacleAnimStop(w, nullptr, "avalanche");
      else ObstacleAnimStart(w, nullptr, "avalanche");
      if (pod == 1 && !MinicutPlayed(0x1A)) {
        MinicutStart(0x1A);
        MinicutSetPlayed(0x1A, 1);
      }
      if (pod < 2) ObstacleSetSkippedGadget(ObstacleIndex("avalanche"));  // 80108E6C
      PodTrailReset();  // 8010BD90 (as PodRace_A)
      flags |= 0x40;
      break;
    case 0x58: {  // Cruiser_A: starfighter1 / 2 shown when the level's end state is 2 (80013200).
      const int on = g_end[0] == 2 ? 1 : 0;
      if (NuSpecialExists(&g_cruiser_a.sf1)) NuSpecialSetVisible(g_cruiser_a.sf1, on);
      if (NuSpecialExists(&g_cruiser_a.sf2)) NuSpecialSetVisible(g_cruiser_a.sf2, on);
      break;
    }
    case 0x6C:  // Temple_B: 800CEE00: big_ball_a4 not done / released (+0x20 & 0x101) made usable again (8011FB44).
      if (0 <= g_big_ball && std::size_t(g_big_ball) < ForceObjects().size() &&
          !(ForceObjects()[std::size_t(g_big_ball)].flags & 0x101))
        ForceRelease(g_big_ball);
      break;
    case 0x67:  // Kashyyyk_D: the specials pod_cut1..4 (803EADD8..FC, found by its start 800C5498) hidden.
      for (NuSpecial& sp : g_kashyyyk_d.cuts)
        if (NuSpecialExists(&sp)) NuSpecialSetVisible(sp, 0);
      break;
    case 0x4D:  // Gunship_B: its obstacle poop (DAT_803EAE44) reset (80105DEC), globe2 / globe3 (803EAE14 / 20) hidden.
      if (g_gunship_b.poop >= 0 && std::size_t(g_gunship_b.poop) < Obstacles().size())
        ObstacleReset(&Obstacles()[std::size_t(g_gunship_b.poop)]);
      if (NuSpecialExists(&g_gunship_b.globe2)) NuSpecialSetVisible(g_gunship_b.globe2, 0);
      if (NuSpecialExists(&g_gunship_b.globe3)) NuSpecialSetVisible(g_gunship_b.globe3, 0);
      flags |= 0x40;
      break;
    case 0x56:  // Dogfight_A: 80146D34: the engine trails' debris instances (801E1830..3C) forgotten.
      for (int& i : g_dogfight_trail) i = -1;
      break;
    default:
      break;
  }
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] mode start switch: level 0x%X, flags 0x%X\n", w.level, flags);
  return flags;
}

void LevelEndTimeClear() { g_end_time = 0.0f; }  // (800B9E4C: DAT_8040B0C8 = 0.0)

void LevelCallbacksWorldStart() {
  std::memset(g_end, 0, sizeof g_end);
  AIAntinodesWorldStart();  // (800CB8F0: 80155D54(&DAT_801BC3F8, 0, 0x40))
  LevelCheckpointClear();   // (800CB8F0: DAT_8040B110 = 0)
  for (int& r : g_retake_f_plat) r = -1;  // (800CB8F0: 80155D54(803EB044, 0, 0x40))
  for (int& r : g_retake_b.window) r = -1;  // (the same memset)
}

// Gungan_B (part 166): four columns that fall as a player walks the sock past them. 800CCC98 (+0x18): obstacles
// "column1".."column4" (80108E6C -> 803EAE44..50). 800CCD14 (+0x1C): the AI area "JarJarHint" (8008F7A0 -> 803EB004).
struct GunganB {
  int column[4] = {-1, -1, -1, -1};
  int hint_area = -1;
} g_gungan_b;
void gungan_b_start() {
  static const char* const kNames[4] = {"column1", "column2", "column3", "column4"};
  for (int i = 0; i < 4; ++i) g_gungan_b.column[i] = ObstacleIndex(kNames[i]);  // 80108E6C
}
void gungan_b_mode() {
  g_gungan_b.hint_area = diner_area(AISys(), "JarJarHint");  // 8008F7A0
  if (LevelCallbacksTrace())
    std::fprintf(stderr, "[level cb] Gungan_B: columns %d %d %d %d, JarJarHint area %d\n", g_gungan_b.column[0],
                 g_gungan_b.column[1], g_gungan_b.column[2], g_gungan_b.column[3], g_gungan_b.hint_area);
}
// 800BC4FC (+0x20): each column not started yet starts (8010624C, with the player) once a player (801D5338: both
// slots; +0x20C 0x1000000) in sock 1 (+0x601) is past its distance along it (+0x62C > 801D640C[i]: 5.245, 5.71,
// 6.1, 7.8). Out of free play (DAT_804091F8) with the area: column1 still standing -> hint 0x275 while Jar Jar
// (type 9, 800D515C(9, 0, 1)) is in the area (its 64-bit mask +0x30 / +0x34, bit +0x291); fallen -> the hint, if it
// is the one up (800D99AC), hidden (800D9A60) and marked seen (800D99C8).
void gungan_b_update() {
  static const float kAt[4] = {5.245f, 5.71f, 6.1f, 7.8f};  // 801D640C
  std::vector<Obstacle>& obs = Obstacles();
  auto column = [&](int i) -> Obstacle* {
    const int k = g_gungan_b.column[i];
    return 0 <= k && k < int(obs.size()) ? &obs[std::size_t(k)] : nullptr;
  };
  for (int i = 0; i < 4; ++i) {
    Obstacle* o = column(i);
    if (!o) continue;
    for (int p = 0; p < 2 && o->b1F == 0; ++p) {
      Creature* c = g_players[p];
      if (!c || !(c->f20c & 0x1000000u) || c->player < 0 || c->player > 1) continue;
      const std::uint32_t rec = SockTrackOf(c->player).rec;  // (+0x600)
      if (!rec || gc::load<std::uint8_t>(rec + 1) != 1) continue;
      if (kAt[i] < gc::load<float>(rec + 0x2C)) {
        ObstacleStart(*o, c);  // 8010624C
        if (LevelCallbacksTrace())
          std::fprintf(stderr, "[level cb] Gungan_B: column%d falls (player %d %.3f along sock 1)\n", i + 1, p,
                       gc::load<float>(rec + 0x2C));
      }
    }
  }
  const AiSys* s = AISys();
  const int a = g_gungan_b.hint_area;
  if (GameFreePlay() || !s || a < 0 || a >= int(s->areas.size())) return;
  Obstacle* first = column(0);  // (read without a test)
  if (first && first->b1F == 0) {
    if (const Creature* jj = CreatureFindType(9, 0, true)) {
      const AiArea& ar = s->areas[std::size_t(a)];
      const int b = jj->index;
      const bool in = b < 32 ? (ar.mask[1] >> b) & 1 : (ar.mask[0] >> (b - 32)) & 1;
      if (in) HintShow(0x275, false);  // 800D875C
    }
  } else if (HintCurrent() == 0x275) {
    HintHide();
    HintMarkSeen(0x275);
  }
}

bool LevelCallbacksRun(std::uint32_t addr) {
  if (level_preload(addr)) return true;  // the +0x24 batch (part 137)
  // Test hook (not in the original): LSW_SET_MESSAGE="<name>=<value>@<n>[;...]" sets each AI message once, at the
  // n-th level callback call.
  if (const char* v = std::getenv("LSW_SET_MESSAGE")) {
    static int calls = 0;
    ++calls;
    for (const char* p = v; p && *p;) {
      char name[64] = {};
      float value = 0.0f;
      int at = 0;
      if (std::sscanf(p, "%63[^=]=%f@%d", name, &value, &at) == 3 && calls == at) {
        if (float* m = AIMessageValue(name)) *m = value;
        std::fprintf(stderr, "[level cb] LSW_SET_MESSAGE: %s = %g\n", name, value);
      }
      const char* semi = std::strchr(p, ';');
      p = semi ? semi + 1 : nullptr;
    }
  }
  // Test hooks (not in the original): LSW_CB_ANIM="<special>@<n>[;...]" starts the scene special's animation (from
  // its start, at its load rate), LSW_FORCE_DONE="<record>@<n>[;...]" marks the force record used (+0x20 |= 0x101)
  // and starts its special's animation, each once at the n-th level callback call.
  for (const char* env : {"LSW_CB_ANIM", "LSW_FORCE_DONE"}) {
    const char* v = std::getenv(env);
    if (!v) continue;
    static int calls[2] = {};
    const bool force = env[4] == 'F';
    const int n = ++calls[force];
    for (const char* p = v; p && *p;) {
      char name[64] = {};
      int at = 0;
      if (std::sscanf(p, "%63[^@]@%d", name, &at) == 2 && n == at) {
        NuSpecial sp;
        bool found = false;
        if (force) {
          std::vector<ForceObj>& objs = ForceObjects();
          const int r = ForceFind(name);
          if (r >= 0 && std::size_t(r) < objs.size()) objs[std::size_t(r)].flags |= 0x101, sp = objs[std::size_t(r)].sp, found = true;
        } else if (const LevelWorld* w = CurrentWorld()) {
          found = NuSpecialFind(w->scene.get(), &sp, name, 0);
        }
        NuInstAnim* a = found ? NuSpecialAnim(sp) : nullptr;
        if (a) {
          a->flags = (a->flags | 0x80000000u) & ~0x60000000u;  // (not backwards, not waiting)
          a->time = 1.0f;
          if (a->rate == 0.0f) a->rate = a->rate0 != 0.0f ? a->rate0 : 1.0f;
        }
        std::fprintf(stderr, "[level cb] %s: %s %s (end %.1f, rate %.2f, flags %08X)\n", env, name,
                     !found ? "not found" : a ? "started" : "no animation", a ? special_anim_end(sp, *a) : 0.0f,
                     a ? a->rate : 0.0f, a ? a->flags : 0u);
      }
      const char* semi = std::strchr(p, ';');
      p = semi ? semi + 1 : nullptr;
    }
  }
  // Test hook (not in the original): LSW_OBST_OPEN="<obstacle>@<n>[;...]" sets the obstacle open (+0x18 |= 0x1000)
  // once at the n-th level callback call.
  if (const char* v = std::getenv("LSW_OBST_OPEN")) {
    static int calls = 0;
    const int n = ++calls;
    for (const char* p = v; p && *p;) {
      char name[64] = {};
      int at = 0;
      if (std::sscanf(p, "%63[^@]@%d", name, &at) == 2 && n == at) {
        // ("!<gadget>" starts the gadget instead: 80107A6C.)
        const bool gadget = name[0] == '!';
        const int i = ObstacleIndex(name + gadget);
        std::vector<Obstacle>& os = Obstacles();
        if (i >= 0 && std::size_t(i) < os.size()) {
          if (!gadget) os[std::size_t(i)].flags |= 0x1000u;
          else if (const LevelWorld* w = CurrentWorld()) GadgetStart(*w, os[std::size_t(i)], 0);
        }
        std::fprintf(stderr, "[level cb] LSW_OBST_OPEN: %s %s\n", name,
                     i < 0 ? "not found" : gadget ? "started" : "opened");
      }
      const char* semi = std::strchr(p, ';');
      p = semi ? semi + 1 : nullptr;
    }
  }
  switch (addr) {
    case 0x800CCC98: gungan_b_start(); return true;  // Gungan_B (part 166)
    case 0x800CCD14: gungan_b_mode(); return true;
    case 0x800BC4FC: gungan_b_update(); return true;
    case 0x800CE1EC: dooku_mode(); return true;
    // Dogfight_A's 2D callback (entry 801DA150 +0x2C): an empty function (a lone blr) in this build (part 336).
    case 0x80146F1C: return true;
    case 0x80146EF4: if (LevelWorld* w = CurrentWorld()) ChrisReset(*w); return true;  // Dogfight_A's mode (part 337)
    case 0x80146D5C: dogfight_start(); return true;  // Dogfight_A's start (part 338)
    case 0x80146E94: dogfight_draw(); return true;  // Dogfight_A's draw (part 449)
    case 0x80146DF8: dogfight_update(); return true;  // Dogfight_A's update (part 450)
    case 0x8014FD18: podrace_a_start(); return true;  // PodRace_A (part 149)
    case 0x8014ECEC: podrace_a_mode(); return true;
    case 0x8014FD9C: podrace_a_update(); return true;
    case 0x8014FDC8: podrace_a_draw(); return true;
    case 0x8014FE90: podrace_b_start(); return true;  // PodRace_B
    case 0x8014EF58: podrace_b_mode(); return true;
    case 0x8014F058: podrace_b_update(); return true;
    case 0x8014F270: podrace_c_start(); return true;  // PodRace_C
    case 0x8014FF48: podrace_c_mode(); return true;
    case 0x8014FFE8: podrace_c_update(); return true;
    case 0x8014E734: podrace_2d(); return true;  // (all three)
    case 0x800C4614: dooku_update(); return true;
    case 0x800CE280: dooku_2d(); return true;
    case 0x800CE408: cruiser_c_mode(); return true;  // Cruiser_C
    case 0x800C4758: cruiser_c_update(); return true;
    case 0x800CE43C: cruiser_c_2d(); return true;
    case 0x800CE948: kash_a_start(); return true;  // Kashyyyk_A
    case 0x800CE980: kash_a_mode(); return true;
    case 0x800C4FDC: kash_a_update(); return true;
    case 0x800C5174: kash_a_2d(); return true;
    case 0x800CE9DC: kash_b_start(); return true;  // Kashyyyk_B
    case 0x800C525C: kash_b_update(); return true;
    case 0x800CEA9C: kash_c_start(); return true;  // Kashyyyk_C
    case 0x800C535C: kash_c_update(); return true;
    case 0x800CEE40: vader_a_start(); return true;  // Vader_A
    case 0x800CEEF0: vader_a_mode(); return true;
    case 0x800C6430: vader_a_update(); return true;
    case 0x800CEF44: vader_a_2d(); return true;
    case 0x800CEFAC: vader_b_mode(); return true;  // Vader_B
    case 0x800CEFE8: vader_b_update(); return true;
    case 0x800CF0C0: bonus_mode(); return true;  // Bonus_A
    case 0x800CF0F4: bonus_update(); return true;
    case 0x800C67B8: vader_start(); return true;  // Vader_C (part 101)
    case 0x800CF02C: vader_mode(); return true;
    case 0x800C6900: vader_update(); return true;
    case 0x800CF03C: vader_2d(); return true;
    case 0x800CD928: kamino_e_start(); return true;  // Kamino_E (part 100)
    case 0x800C0164: kamino_e_mode(); return true;
    case 0x800C0EC0: kamino_e_update(); return true;
    case 0x800CD980: kamino_e_2d(); return true;
    case 0x800CE834: grievous_start(); return true;  // Grievous_A (part 98)
    case 0x800CE8C0: grievous_mode(); return true;
    case 0x800C4EA0: grievous_update(); return true;
    case 0x800CE8FC: grievous_2d(); return true;
    case 0x800BE118: maul_start(); return true;  // Maul_F
    case 0x800BE284: maul_update(); return true;
    case 0x800CD6A8: maul_2d(); return true;
    case 0x800BE7E0: maul_e_start(); return true;  // Maul_E (part 119)
    case 0x800BE8E8: maul_e_update(); return true;
    case 0x800CE7F4: cruiser_g_start(); return true;  // Cruiser_G (part 119)
    case 0x800C4DAC: cruiser_g_update(); return true;
    case 0x800CD364: retake_e_start(); return true;  // Retake_E (part 119)
    case 0x800BD594: retake_e_update(); return true;
    case 0x800BD7BC: retake_f_start(); return true;  // Retake_F (part 190)
    case 0x800BD8E8: maul_a_start(); return true;  // Maul_A (part 119)
    case 0x800CE2F8: cruiser_a_start(); return true;  // Cruiser_A (part 124)
    case 0x800CE38C: cruiser_a_update(); return true;
    case 0x800CEDC8: temple_b_start(); return true;   // Temple_B (part 124)
    case 0x800C5498: kashyyyk_d_start(); return true;  // Kashyyyk_D (part 125)
    case 0x800C5B9C: kashyyyk_d_update(); return true; // Kashyyyk_D (part 127)
    case 0x800CE490: cruiser_f_start(); return true;   // Cruiser_F (part 133)
    case 0x800C4C4C: cruiser_f_update(); return true;  // Cruiser_F (part 133)
    case 0x800CEC90: temple_c_start(); return true;    // Temple_C (part 134)
    case 0x800C6094: temple_c_update(); return true;   // Temple_C (part 134)
    case 0x800C61DC: temple_c_preload(); return true;  // Temple_C (part 135)
    case 0x800CE6B4: cruiser_f_preload(); return true; // Cruiser_F (part 136)
    case 0x800CD960: kamino_e_rain(); return true;  // Kamino_F (800BE9B0)
    case 0x800CD898: kamino_a_start(); return true;   // Kamino_A (part 390)
    case 0x800CD794: maul_d_start(); return true;     // Maul_D (part 391)
    case 0x800CD484: retake_f_mode(); return true;    // Retake_F (part 392)
    case 0x800CD2B4: retake_d_start(); return true;   // Retake_D (part 393)
    case 0x800CD280: retake_g_start(); return true;   // Retake_G (part 394)
    case 0x800BCA74: retake_b_start(); return true;   // Retake_B (part 395)
    case 0x800CD0DC: rescue_e_start(); return true;   // Rescue_E (part 396)
    case 0x800CD04C: rescue_c_start(); return true;   // Rescue_C (part 397)
    case 0x800CCD4C: gungan_e_start(); return true;   // Gungan_E (part 398)
    case 0x800CCC24: neg_c_start(); return true;      // Negotiations_C (part 399)
    case 0x800CCB4C: neg_b_start(); return true;      // Negotiations_B (part 400)
    case 0x800C6AEC: bonus_b_start(); return true;    // Bonus_B (part 401)
    case 0x800C6D24: bonus_b_update(); return true;   // Bonus_B (part 401)
    case 0x800C1F54: jedi_b_start(); return true;     // Jedi_B (part 402)
    case 0x800C239C: jedi_b_mode(); return true;      // Jedi_B (part 402)
    case 0x800C3054: jedi_b_update(); return true;    // Jedi_B (part 402)
    case 0x800C38E8: jedi_b_2d(); return true;        // Jedi_B (part 402)
    case 0x800C11AC: factory_f_start(); return true;  // Factory_F (part 403)
    case 0x800BFDFC: kamino_d_start(); return true;  // Kamino_D (part 404)
    case 0x800BFF08: kamino_d_update(); return true;
    case 0x800BEE34: kamino_c_start(); return true;  // Kamino_C (part 405)
    case 0x800BF160: kamino_c_mode(); return true;
    case 0x800BF2CC: kamino_c_update(); return true;
    case 0x800BC048: gungan_a_start(); return true;  // Gungan_A (part 406)
    case 0x800BC1A8: gungan_a_update(); return true;
    case 0x800BDF60: maul_b_start(); return true;  // Maul_B (part 408)
    case 0x800BE054: maul_b_update(); return true;
    case 0x800CCDC0: gungan_e_update(); return true;  // Gungan_E (part 398)
    case 0x800CD1F0: retake_b_mode(); return true;    // Retake_B (part 395)
    case 0x800BCD9C: retake_b_update(); return true;  // Retake_B (part 395)
    case 0x800CD234: retake_g_mode(); return true;    // Retake_G (part 394)
    case 0x800BCFAC: retake_g_update(); return true;  // Retake_G (part 394)
    case 0x800BD100: retake_g_2d(); return true;      // Retake_G (part 394)
    case 0x800BEC64: kamino_a_update(); return true;  // Kamino_A (part 390)
    case 0x800CE080: gunship_a_start(); return true;   // Gunship_A
    case 0x800CE11C: gunship_a_mode(); return true;
    case 0x800C3EEC: gunship_a_update(); return true;
    case 0x800C3FB8: gunship_b_start(); return true;   // Gunship_B (part 125)
    case 0x800CE144: gunship_b_mode(); return true;    // Gunship_B (part 125)
    case 0x800C42A0: gunship_b_update(); return true;  // Gunship_B (part 126)
    case 0x800CE18C: gunship_b_2d(); return true;
    case 0x800BDA3C: maul_a_update(); return true;
    case 0x800CD608: maul_a_2d(); return true;
    case 0x800CDC84: factory_g_start(); return true;  // Factory_G (part 119)
    case 0x800CDD18: factory_g_mode(); return true;
    case 0x800C1400: factory_g_update(); return true;
    case 0x800CDDC4: factory_d_start(); return true;  // Factory_D (part 119)
    case 0x800C169C: factory_d_update(); return true;
    case 0x800BB950: neg_a_start(); return true;  // Negotiations_A (part 119)
    case 0x800BBAE4: neg_a_update(); return true;
    case 0x800CDB98: mix_start(); return true;  // Factory_B (part 120)
    case 0x800CDBBC: factory_b_mode(); return true;
    case 0x800CDBF8: factory_b_update(); return true;
    case 0x800CDC64: mix_draw(); return true;
    case 0x800C48A4: cruiser_d_start(); return true;  // Cruiser_D (part 121)
    case 0x800C4978: cruiser_d_mode(); return true;
    case 0x800C4A8C: cruiser_d_update(); return true;
    case 0x800C7DB4: diner_start(); return true;
    case 0x800CF1BC: diner_mode(); return true;
    case 0x800C8014: diner_update(); return true;
    case 0x800CF214:  // Map_E +0x28 (the level draw): 8014BCCC, then 800E1D0C
      ShopDraw3D();
      HubKitsDraw();  // 800E1D0C (the minikit pieces)
      return true;
    case 0x800C88E0:  // Map_E +0x2C (2D): the 80409118 part, 8014BD04, the 8040A6B0 / 8040B170 / 8040B0A8 parts
      if (g_phase == 1) map_intro_text();  // DAT_80409118
      ShopDraw2D(g_phase);
      if (const LevelWorld* w = CurrentWorld()) HubDoorsDraw(*w, g_phase);  // 8040A6B0 / 8040B170 / 8040B0A8
      return true;
    default: return false;
  }
}

int DinerRoom() { return g_diner.room; }  // DAT_803ED3AC

int g_preload_level = -1;  // DAT_804093B8

std::uint8_t* LevelEndStates() { return g_end; }

// Maul_F's throw_object1..3 (803EAD24 / 30 / 3C), for 800B97DC.
const NuSpecial* MaulThrownObject(int i) { return (0 <= i && i < 3) ? &g_maul.thrown[i] : nullptr; }

void PodRacePulseReset() { g_podrace.afa4 = 0.0f; }  // (8009EC80)

}  // namespace lsw
