// The jedi control callback's other Force moves: ForceFreeze (800F68D8), the Force on a part (800F4E8C), the Force
// grip (800F5504), the Force lightning (800F72B8) with its part's callbacks (800F6C98 / 800F7160 / 800B96A8), the
// part pick (800B99D0) and ForceFreeze's target (801034C4). See force_moves.hpp.
#include "game/blasts.hpp"
#include "game/frame_end.hpp"
#include "game/force_moves.hpp"

#include "game/aiaware.hpp"
#include "game/aisys.hpp"
#include "game/camera.hpp"
#include "game/character.hpp"
#include "game/creature.hpp"
#include "game/debris.hpp"
#include "game/force.hpp"
#include "game/head_turn.hpp"
#include "game/hints.hpp"
#include "game/level.hpp"
#include "game/level_cbs.hpp"
#include "game/main.hpp"
#include "game/parts.hpp"
#include "game/sfx.hpp"
#include "lsw/port.hpp"
#include "nu2/nugscn.hpp"
#include "nu2/numath.hpp"
#include "nu2/nuspecial.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace lsw {

std::uint8_t CreatureStateFlags(int state);

namespace {

bool trace() {
  static const bool t = std::getenv("LSW_TRACE_FORCE_MOVES") != nullptr;  // (not in the original)
  return t;
}

int info_b(const Creature& c, int off) { return std::int8_t(c.chr->info()->raw[off]); }

// The state a move may start from: the plain one, a state with flag 4 (801DE6D5), 7 or 8.
bool state_ok(int s) { return s == -1 || (CreatureStateFlags(s) & 4) || s == 7 || s == 8; }

// 800B9ED4 / 65536 x k (800ABFCC's rumble).
float rand_k(float k) { return float(int(GameRand())) * 1.52590219e-05f * k; }

bool live(const Creature* t) { return t && (t->f20c & 0x80000000u); }

// The hand point (800F72B8 / 800F6C98 inline it): the centre (+0x90); posed (+0x290) with the info's locator +0xCC
// in the slot, that locator (AI +0x194 + i x 0x40, row 3), or half way to the second (+0xCD) when it is there too.
void hand_point(const Creature& c, float out[3]) {
  out[0] = c.mid[0], out[1] = c.mid[1], out[2] = c.mid[2];
  if (!c.posed || !c.slot) return;
  const int a = info_b(c, 0xCC);
  if (a < 0 || 16 <= a || !c.slot->locators[a]) return;
  const int b = info_b(c, 0xCD);
  const float* la = c.ai.loc[a][3];
  if (b < 0 || 16 <= b || !c.slot->locators[b]) {
    out[0] = la[0], out[1] = la[1], out[2] = la[2];
    return;
  }
  const float* lb = c.ai.loc[b][3];
  for (int i = 0; i < 3; ++i) out[i] = (la[i] + lb[i]) * 0.5f;  // 8000EDD4, 8000CA1C(0.5)
}

void normalize(float v[3]) {  // 8000CA1C
  const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
  if (0.0f < l) v[0] /= l, v[1] /= l, v[2] /= l;
}

// 800F7160, the lightning part's filter: the caster's (+0xD4) hand point (info +0xCC / +0xCD locators, their middle
// x 0.5 DAT_801A940C; else the centre +0x90) and the distance to the part (8000CCA4: a local only) go to 800282DC
// with the bolt's settings (DAT_804097E8..F8, colour 0xFF808040). 800282DC is an empty function in this build
// (blr; so are its neighbours 800282E0, from the level draw 800A0474, and 800282E4, from 8010BC24): the bolt draw is
// compiled out and nothing is drawn. The part itself is not drawn (0).
int lightning_filter(Part& p) {
  (void)p;
  return 0;
}

// 800F6C98(dt, p): the lightning part flies at its target's hands (2.5 a second, DAT_804097E0); held by players
// (+0x1EA bits 1 / 2 / 4: 800F4E8C), toward half way to its owner's (one) or the owner's (two or more).
void lightning_move(float dt, Part& p) {
  Creature* t = p.target;
  Creature* o = p.owner;
  if (!t || !o) {
    PartRemove(p, 0);  // 80074880
    return;
  }
  const float* pos = p.m[3];
  if (!(p.flags & 0x8000)) {
    const float d[3] = {pos[0] - o->mid[0], pos[1] - o->mid[1], pos[2] - o->mid[2]};  // 8000CD08
    if (0.25f < d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) p.flags |= 0x8000;  // DAT_801A93F4
  }
  int holders = 0;
  if (p.x1ea != 0xFF) holders = int((p.x1ea & 1) != 0) + int((p.x1ea & 2) != 0) + int((p.x1ea & 4) != 0);
  float aim[3];
  hand_point(*t, aim);
  if (holders) {
    float h[3];
    hand_point(*o, h);
    if (holders < 2) {
      for (int i = 0; i < 3; ++i) aim[i] = (aim[i] + h[i]) * 0.5f;
    } else {
      aim[0] = h[0], aim[1] = h[1], aim[2] = h[2];
    }
  }
  for (int i = 0; i < 3; ++i) p.vel[i] = aim[i] - pos[i];  // 8000CCA4
  normalize(p.vel);
  for (int i = 0; i < 3; ++i) p.vel[i] *= 2.5f;  // 8000ED58(DAT_804097E0)
  const float step[3] = {p.vel[0] * dt, p.vel[1] * dt, p.vel[2] * dt};
  for (int i = 0; i < 3; ++i) p.m[3][i] += step[i];
  SfxPlayName("Dooku_LightningLp", p.m[3]);
  // The level table's entry 0x29 (+0x334): its effect trailed along the step, 150 a second (DAT_804097E4).
  const LevelWorld* w = CurrentWorld();
  const EffectTable* tab = w ? LevelEffects(*w) : nullptr;
  if (EffectId(tab, 0x29) == -1) return;
  const int n = EffectCountPerFrame(150.0f, g_frame_dt);
  if (n <= 0) return;
  const float prev[3] = {p.m[3][0] - step[0], p.m[3][1] - step[1], p.m[3][2] - step[2]};
  const float f = 1.0f / float(n);
  float k = f;
  for (int i = 0; i < n; ++i, k += f) {
    const float q[3] = {(p.m[3][0] - prev[0]) * k + prev[0], (p.m[3][1] - prev[1]) * k + prev[1],
                        (p.m[3][2] - prev[2]) * k + prev[2]};
    EffectTrail(tab, 0x29, q, n, 0, 0);  // 80063E40
  }
}

}  // namespace

// 800B96A8(p, why): the lightning part's remove callback: whoever holds it by the Force (+0x64C) lets go; a hit
// (why 1) on a part players held rumbles them (bit 1 the first player, 2 the second).
void ForceLiftPartRemove(Part& p, int why) {
  if (trace())
    std::fprintf(stderr, "[force moves] lightning part %d removed (why %d, +0x1EA 0x%X) at (%.2f %.2f %.2f)\n", p.index, why,
                 p.x1ea, p.m[3][0], p.m[3][1], p.m[3][2]);
  for (int i = 0; i < CreatureCount(); ++i) {
    Creature* cr = CreatureAt(i);
    if (cr && (cr->f20c & 0x80000000u) && cr->ai.x64c == &p) CreatureSpecialCancel(*cr, 0);  // 801261FC
  }
  if (why != 1 || p.x1ea == 0xFF) return;
  for (int b = 0; b < 2; ++b) {
    if (!(p.x1ea & (1 << b)) || !g_players[b]) continue;
    CreatureRumbleSustain(g_players[b], 0.2f);  // 800AC020
    CreatureRumble(g_players[b], 0.8f);
  }
}

Part* PartPick(float radius, float mode, const Creature* c, const float pos[3], unsigned flags) {
  Part* best = nullptr;
  float best_d2 = mode;
  for (int i = 0; i < PartsCount(); ++i) {
    Part* p = PartAt(i);
    if (!p || !(p->state & 0x80000000u) || p->owner == c || (p->flags & flags) != flags) continue;
    const float d[3] = {p->m[3][0] - pos[0], p->m[3][1] - pos[1], p->m[3][2] - pos[2]};
    const float d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
    if (mode <= 0.0f) {  // DAT_801A19BC
      // 8000CB50 |vel|, 8000CA1C dir = vel x 1 / |vel|; within half its speed (DAT_801A19C8) and heading at pos
      // (800D02E4 with radius^2): taken without comparing (the last such part wins).
      const float v = std::sqrt(p->vel[0] * p->vel[0] + p->vel[1] * p->vel[1] + p->vel[2] * p->vel[2]);
      if (d2 < (v * 0.5f) * (v * 0.5f)) {
        const float dir[3] = {p->vel[0] * (1.0f / v), p->vel[1] * (1.0f / v), p->vel[2] * (1.0f / v)};
        const float from[3] = {p->m[3][0], p->m[3][1], p->m[3][2]};
        if (RayPointNear(radius * radius, from, dir, pos)) {
          best_d2 = d2;
          best = p;
        }
      }
    } else if (d2 < best_d2) {
      best_d2 = d2;
      best = p;
    }
  }
  return best;
}

void ForceFreezeSetTarget(Creature& c, Creature* target) {
  if (c.ai.state != 0x22 && !c.ai.x650) c.ai.x650 = target;
  AiSys* s = AISys();
  if (!GameFreePlay() && !(s && s->p2) && !HintSeen(0x26B)) HintShow(0x26B, false);
}

void ForceFreeze(Creature& c) {
  CreatureAI& ai = c.ai;
  AiSys* s = AISys();
  float f1 = 3.0f, f2 = 2.0f;  // DAT_801A93B8 / BC
  if (s && s->p2) f1 = 0.2f, f2 = 2.0f;  // DAT_804097D4 / D8
  Creature* v = ai.x650;
  if (v && v->dead) CreatureSpecialCancel(c, 0);  // 800ABA78
  v = ai.x650;
  if (ai.state == 0x22) {
    if (!v) return;  // (the original reads through a cleared victim)
    ai.look_on = 1;
    ai.look_target = v->index;
    ai.x7b3 = 1;
    CreatureLookAt(c, v->mid, v->mid, 1.0f, 0.0f, 0.0f, 1);  // 80103680
    CreatureRumble(v, rand_k(0.6f));
    if (ai.x718 <= 0.0f) {
      ai.x714 += g_frame_dt;
      if (f2 <= ai.x714 || v->dead || v->ai.state != 0x23) ai.x718 = 0.2f;
    } else {
      ai.x718 -= g_frame_dt;
      if (ai.x718 <= 0.0f) {
        CreatureTakeHit(&c, *v, 1);  // 800D407C (2: 800D4F18, empty)
        if (trace()) std::fprintf(stderr, "[force moves] freeze: %d hits %d\n", c.type, v->type);
        ai.state = -1;
        ai.x73c = 0.0f;
        v->ai.state = -1;
        ai.x650 = nullptr;
      }
    }
    return;
  }
  if (!v) {
    ai.x73c = 0.0f;
    return;
  }
  CreatureRumble(v, rand_k(0.4f));
  ai.look_on = 1;
  ai.look_target = v->index;
  ai.x7b3 = 1;
  CreatureLookAt(c, v->mid, v->mid, 1.0f, 0.0f, 0.0f, 1);
  ai.x73c += g_frame_dt;
  if (!(f1 <= ai.x73c) || !c.grounded || !state_ok(ai.state)) return;
  if (!v->grounded && v->ai.x7cb != 1) return;
  ai.state = 0x22;
  ai.x714 = 0.0f;
  ai.x718 = 0.0f;
  CreatureSpecialCancel(*v, 0);
  v->ai.state = 0x23;
  v->ai.x7cb = 0;
  if (trace()) std::fprintf(stderr, "[force moves] freeze: %d holds %d\n", c.type, v->type);
  if (HintCurrent() == 0x26B) HintHide();
}

void ForceLift(Creature& c, bool pressed, bool held) {
  CreatureAI& ai = c.ai;
  const float dt = g_frame_dt;
  if (ai.state == 0x21) {
    ai.look_on = 1;
    ai.x714 += dt;
    if (c.f20c & 0x1000000u) CreatureRumble(&c, rand_k(0.6f));
    if (Part* p = ai.x64c) {
      const bool boulder = PartIsKashyyykBoulder(*p);  // (move == 800C5640)
      if (!boulder) {
        if (ai.x714 < 0.2f) {
          float k = 6.0f * dt;  // (DAT_804097C8 + itself) x dt
          if (1.0f < k) k = 1.0f;
          p->vel[1] += (4.0f * 0.5f - p->vel[1]) * k;
        }
        float dir[3];
        const Creature* o = p->owner;
        if (!o || o->player != -1) {
          dir[0] = NuSin(c.yaw), dir[1] = 0.0f, dir[2] = NuCos(c.yaw);  // 8000C8BC((0, 0, 1), +0x1066)
        } else {
          for (int i = 0; i < 3; ++i) dir[i] = o->mid[i] - p->m[3][i];  // 8000EDF8
          normalize(dir);
        }
        float k = 3.0f * dt;  // DAT_804097C8
        if (1.0f < k) k = 1.0f;
        for (int i = 0; i < 3; ++i) p->vel[i] += (dir[i] * 4.0f - p->vel[i]) * k;  // x DAT_804097C4
      }
      ai.look_target = p->index;
      ai.x7b3 = 2;
      CreatureLookAt(c, &p->m[3], p->m[3], 1.0f, 0.0f, 0.0f, 1);
      if (PartIsJangoRocket(*p)) {  // (move == 800F8FA0: Jango's rocket, 800F9374) held: it tumbles
        p->move = nullptr;
        p->x19c = nullptr;
        p->flags = (p->flags & ~0x4000u) | 0x80u;
        PartRollSpinAxes(*p);  // 80074934
        if (trace()) std::fprintf(stderr, "[force moves] %d holds Jango's rocket (part %d)\n", c.type, p->index);
      } else if (boulder && 0.5f <= ai.x714) {
        KashyyykBoulderShot(*p);  // 800C582C(p, 0)
        GameCameraBlend(0.5f, 0.0f);
      }
    }
    if ((held || (c.f28 & 0x80000u)) && ai.x64c && 0.2f <= ai.x718 && ai.x714 < 1.0f) {
      ai.x718 -= dt;
      if (ai.x718 <= 0.2f) ai.x718 = 0.2f;
      return;
    }
    ai.x718 -= dt;
    if (ai.x718 <= 0.0f) CreatureSpecialCancel(c, 0);
    return;
  }
  Part* p = nullptr;
  if (!(c.f20c & 0x1000000u)) {
    AiSys* s = AISys();
    if ((c.f28 & 0x80000u) && s && s->p1) p = s->p1->ai.x64c;
    if (!p) return;
  }
  if (!(c.grounded || (c.type == 0xF && ai.x7cb == 1)) || !state_ok(ai.state)) return;
  const bool picked = !p;
  if (!p) {
    const float rx = c.box_r, ry = c.box_h;  // +0x1EC / +0x1F0
    p = PartPick(rx < ry ? ry : rx, 4.0f, &c, c.mid, 0x800A);  // DAT_801A9350
  }
  if (!p) return;
  ai.look_on = 1;
  ai.look_target = p->index;
  ai.x7b3 = 2;
  CreatureLookAt(c, &p->m[3], p->m[3], 1.0f, 0.0f, 0.0f, 1);
  if (!pressed && picked) return;
  ai.x64c = p;
  ai.state = 0x21;
  ai.x714 = 0.0f;
  ai.x718 = 0.3f;  // DAT_801A9354
  ai.x678 = nullptr;
  ai.x640 = -1;
  const LevelWorld* w = CurrentWorld();
  if (!(w && w->level == 0x67 && KashyyykDBallIndex(*p) != -1)) {  // (803ED320..28: Kashyyyk_D's balls kept)
    p->gravity = 0.0f;
    p->flags |= 0x10000;
    const int sh = c.player & 0x3F;  // (slw: 32 and up give 0: an AI (player -1) adds no bit)
    const std::uint8_t bit = sh < 32 ? std::uint8_t(1u << sh) : std::uint8_t(0);
    p->x1ea = p->x1ea == 0xFF ? bit : std::uint8_t(p->x1ea | bit);
  }
  if (trace()) std::fprintf(stderr, "[force moves] lift: %d (player %d) takes part %d (+0x1EA 0x%X)\n", c.type,
                            c.player, p->index, p->x1ea);
  GameCameraBlend(0.5f, 0.0f);  // 800B00B8(DAT_804097C0, 0)
  SfxPlayName("JForcePush", c.mid);
}

void ForceGrip(Creature& c, bool pressed, bool held) {
  CreatureAI& ai = c.ai;
  const float dt = g_frame_dt;
  if (ai.state != 0x1F) {
    if (!(c.f20c & 0x1000000u) || !c.grounded || !state_ok(ai.state)) return;
    Creature* best = nullptr;
    float best_d2 = 1.5625f;  // DAT_801A9388
    const bool both = (c.chr->flags() & 0xC) == 0xC;
    for (int i = 0; i < CreatureCount(); ++i) {
      Creature* t = CreatureAt(i);
      if (!t || (t->f20c & 0x80080000u) != 0x80080000u || t->player != -1 || t->dead || !t->drawn || t->type == 0x1F ||
          t->ai.state == 0x1B || !CreatureHasAnim(*t, 0x2F))
        continue;
      const std::uint32_t tf = t->chr->flags();
      if (!((tf & 0x80010) == 0x10 || t->type == 0x2B || t->type == 0x4D || t->type == 0x43 || (t->type == 0x21 && both)))
        continue;
      const float d[3] = {c.mid[0] - t->mid[0], c.mid[1] - t->mid[1], c.mid[2] - t->mid[2]};  // 8000CD08
      const float d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
      if (!(d2 < best_d2)) continue;
      if (!(d[0] * NuSin(c.ry) + d[2] * NuCos(c.ry) < 0.0f)) continue;  // +0xF54 / +0xF5C: in front
      if (t->type != 0x2B && t->type != 0x4D && !AISenses(c, *t)) continue;  // 8015B004
      best = t;
      best_d2 = d2;
    }
    if (!best) return;
    ai.look_on = 1;
    ai.look_target = best->index;
    ai.x7b3 = 1;
    CreatureLookAt(c, best->mid, best->mid, 1.0f, 0.0f, 0.0f, 1);
    if (!pressed) return;
    ai.x678 = best;
    ai.x640 = -1;
    ai.state = 0x1F;
    ai.x714 = 0.0f;
    ai.x718 = 0.3f;  // DAT_801A938C
    GameCameraBlend(0.5f, 0.0f);
    best->ai.x678 = &c;
    best->ai.state = 0x20;
    if (trace()) std::fprintf(stderr, "[force moves] grip: %d grips %d\n", c.type, best->type);
    SfxPlayName("JForcePush", c.mid);
    return;
  }
  ai.look_on = 1;
  Creature* v = ai.x678;
  if (v && (!live(v) || !(v->f20c & 0x80000u) || v->dead || v->ai.state != 0x20)) {
    ai.x678 = nullptr;
    if (live(v) && v->ai.state == 0x20) {  // (alive but no longer held: let it go)
      v->ai.x678 = nullptr;
      CreatureSpecialEnd(*v);  // (inlined: the Force record's flags & 0xEFBC, +0x6A0 / +0x7DA / +0x6A4, state, camera)
    }
  }
  if (Creature* t = ai.x678) {
    ai.look_target = t->index;
    ai.x7b3 = 1;
    CreatureLookAt(c, t->mid, t->mid, 1.0f, 0.0f, 0.0f, 1);
    if (!CreatureHasAnim(*t, 0x2F) || (t->anim.blending ? t->anim.to : t->anim.cur) == 0x2F) ai.x714 += dt;  // 800956C0
    CreatureRumble(&c, rand_k(0.4f));
    const float limit = v->type == 0x5E ? 0.5f : 0.8f;  // DAT_801A9370 / 74
    bool hit = limit <= ai.x714;
    if (!hit && 0.2f <= ai.x714 && v->contact)
      hit = v->type == 0x5E || std::fabs(v->contact_rec[4]) < NuCos(0x2AAA);  // 8000ED40, 8000B144
    if (hit) {
      if (t->type == 0x4D || 1 < std::uint8_t(t->x1084)) {
        CreatureKnockDown(*t, 8.0f);  // 800D4FDC(DAT_801A937C)
        CreatureRumbleSustain(&c, 0.1f);  // 800AC020
      } else {
        CreatureTakeHit(&c, *t, t->x1085);  // 800D407C (2: 800D4F18, empty)
      }
      if (trace()) std::fprintf(stderr, "[force moves] grip: %d hurts %d\n", c.type, t->type);
      ai.x718 = 0.0f;
    }
  }
  if (ai.x718 < 0.2f || !held || !ai.x678) {
    ai.x718 -= dt;
    if (ai.x718 <= 0.0f) {
      Creature* t = ai.x678;
      if (trace()) std::fprintf(stderr, "[force moves] grip: %d lets go after %.2f s (victim %d)\n",
                              c.type, ai.x714, t ? t->type : -1);
      if (0.4f <= ai.x714 && t && live(t) && !t->dead &&
          (t->type == 2 || t->type == 0x40 || t->type == 0x41 || t->type == 0x2B || t->type == 0x4D || t->type == 0x3C)) {
        CreatureKnockDown(*t, 4.0f);  // DAT_801A9384
        CreatureRumble(&c, 0.5f);
      }
      CreatureSpecialCancel(c, 0);
    }
  } else {
    ai.x718 -= dt;
    if (ai.x718 <= 0.2f) ai.x718 = 0.2f;
  }
}

void ForceLightning(Creature& c) {
  CreatureAI& ai = c.ai;
  if (ai.state != 0x27) {
    if (ai.x654 && c.grounded && state_ok(ai.state)) {
      ai.state = 0x27;
      ai.x714 = 0.0f;
      ai.x7db = 1;
    }
    return;
  }
  ai.x714 += g_frame_dt;
  if (ai.x7db == 1) {
    if (!(1.0f <= ai.x714) || !ai.x654) return;  // DAT_804097FC
    LevelWorld* w = CurrentWorld();
    NuSpecial sp;
    const bool has_sp = w && NuSpecialFind(w->scene.get(), &sp, "target_a2", 1) && NuSpecialExists(&sp);
    float a[3], b[3], vel[3];
    hand_point(c, a);
    hand_point(*ai.x654, b);
    for (int i = 0; i < 3; ++i) vel[i] = b[i] - a[i];  // 8000CCA4
    normalize(vel);
    for (int i = 0; i < 3; ++i) vel[i] *= 2.5f;  // DAT_804097E0
    float m[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {a[0], a[1], a[2], 1}};  // 8000DC80
    PartDesc d;
    d.mtx = m;
    d.vel = vel;
    d.owner = &c;
    d.target = ai.x654;
    d.r = 0.15f;  // DAT_801A9420
    d.coll_r = 0.15f;
    d.gravity = 0.0f;
    if (has_sp) {
      d.special = &sp;
      d.x28 = 0;
    }
    d.flags = 0x29B;
    d.move = lightning_move;
    d.filter = lightning_filter;
    d.collide = PartCollideCreatures;  // 800B9164
    d.remove = ForceLiftPartRemove;    // 800B96A8
    d.fade = g_frame_dt;
    Part* p = PartAdd(d);
    if (!p) {
      ai.state = -1;
      ai.x654 = nullptr;
      return;
    }
    p->x1ea = 8;
    ai.x7db = 2;
    if (trace()) std::fprintf(stderr, "[force moves] lightning: %d at %d\n", c.type, d.target->type);
    return;
  }
  if (ai.x7db != 2) return;
  if (ai.x654 && !ai.x654->dead) {
    for (int i = 0; i < PartsCount(); ++i) {
      const Part* p = PartAt(i);
      if (p && (p->state & 0x80000000u) && p->x1ea != 0xFF && (p->x1ea & 8)) return;  // (still flying)
    }
  }
  ai.state = -1;
  ai.x654 = nullptr;
}

// ---- The Force highlight (800F7B44 / 800F78FC) ----

// 800F7B44(c, idx): the highlight on what c's Force holds. +0x6A4 / +0x7B3 (look_target / x7b3: the target and its
// kind, 0 a Force record, 1 a creature, 2 a part) are latched into +0x6A0 / +0x7B2 while the fade (+0x740) is 0;
// the fade rises at 1 / s to 0.1 (DAT_80409808) while the latched target is still the target (an AI not in state 9
// only while anim 0xD or 0x2B plays, blended to or from: 80095630(.., 1, 1); for kind 0 only), holds 0.333 s at full
// (DAT_80409804) after it goes, then falls at 0.5 / s (DAT_801A9458). After a drop a 0.2 s delay (DAT_801A9454).
// idx = the world special (world +0x76C, its +0x774 loaded); the box gives +0x604 (centre) and +0x74C (size).
void ForceHighlight(Creature& c, int idx) {
  CreatureAI& ai = c.ai;
  if (c.dead || WipeValue() != -0.1f) {  // (dead, or a screen wipe: DAT_80408F00 != -0.1)
    ai.look_target = -1;
    ai.x788 = ai.x740 = ai.x744 = 0.0f;  // DAT_801A9450
    ai.x6a0 = -1;
    ai.x748 = 0.2f;  // DAT_801A9454
    return;
  }
  const float dt = g_frame_dt;  // DAT_80408E9C
  if (0.0f < ai.x748) {
    ai.x748 -= dt;
    return;
  }
  if (ai.x740 == 0.0f) {
    ai.x6a0 = ai.look_target;
    ai.x7b2 = ai.x7b3;
  }
  const float full = 0.1f;  // DAT_80409808
  float t = full;
  // (The original compares pointers; the port compares index and kind.)
  if (ai.x6a0 == -1 || ai.x6a0 != ai.look_target || ai.x7b2 != ai.x7b3) {
    t = 0.0f;
    if (ai.x740 == full && 0.0f < ai.x788) {
      ai.x788 -= dt;
      t = full;
    }
  } else if (!(c.f20c & 0x1000000u) && ai.x7b2 == 0 && ai.state != 9) {
    auto playing = [&](int a) {  // 80095630(c + 8, a, 1, 1)
      if (!c.anim.blending) return c.anim.cur == a;
      return c.anim.to == a || c.anim.from == a;
    };
    if (!playing(0xD) && !playing(0x2B)) t = 0.0f;
  }
  const float was = ai.x740;
  if (was == ai.x744) {
    ai.x744 = t;
  } else {
    if (was <= ai.x744) {
      ai.x740 = was + dt;
      if (ai.x744 < ai.x740) ai.x740 = ai.x744;
    } else {
      ai.x740 = was - dt * 0.5f;  // DAT_801A9458
      if (ai.x740 < 0.0f) ai.x740 = 0.0f;
    }
    if (ai.x740 == full && was != full) ai.x788 = 0.333f;  // DAT_80409804
  }
  if (0.0f < ai.x740 && ai.x6a0 == -1) {
    ai.x788 = 0.0f;
    ai.look_target = -1;
    ai.x740 = ai.x744 = 0.0f;
    ai.x748 = 0.2f;
  }
  if (ai.x740 <= 0.0f) return;
  ai.x74c = 0.0f;
  const LevelWorld* w = CurrentWorld();
  if (idx == -1 || !w || idx < 0 || LevelWorld::kSpecials <= idx || !w->specials[idx].inst) return;
  float centre[3], ext[3];
  if (ai.x7b2 == 1) {
    const Creature* v = CreatureAt(ai.x6a0);
    if (!v) return;
    for (int k = 0; k < 3; ++k) {  // box_min / box_max (+0x188 / +0x194) about mid (+0x90)
      const float lo = v->box_min[k] - v->mid[k], hi = v->box_max[k] - v->mid[k];
      ext[k] = hi - lo;
      centre[k] = ext[k] * 0.5f + lo + v->mid[k];
    }
  } else if (ai.x7b2 == 2) {
    const Part* p = PartAt(ai.x6a0);
    if (!p) return;
    for (int k = 0; k < 3; ++k) {  // +0x8C / +0x98 about m[3] (+0x30)
      const float lo = p->box_min[k] - p->m[3][k], hi = p->box_max[k] - p->m[3][k];
      ext[k] = hi - lo;
      centre[k] = ext[k] * 0.5f + lo + p->m[3][k];
    }
  } else if (!ForceObjHighlightBox(ai.x6a0, centre, ext)) {
    return;
  }
  // The size: the largest extent, or the mean of all three when it is over 3 x the middle one (DAT_801A9470), x 1.125
  // (DAT_80409800), at most 1 (DAT_801A9474).
  float x[3] = {ext[0], ext[1], ext[2]};
  std::sort(x, x + 3);  // small, middle, big
  float big = x[2];
  if (x[1] * 3.0f < big) big = (x[0] + x[1] + x[2]) / 3.0f;
  ai.x74c = std::min(1.0f, big * 1.125f);
  ai.x7a8 = std::int16_t(idx);
  for (int k = 0; k < 3; ++k) ai.x604[k] = centre[k];
  if (trace()) {
    static int last_kind = -1, last_target = -2;
    if (last_kind != ai.x7b2 || last_target != ai.x6a0) {
      std::fprintf(stderr, "[force-moves] highlight on %s %d (special 0x%X): fade %.3f size %.3f at %.1f %.1f %.1f\n",
                   ai.x7b2 == 1 ? "creature" : ai.x7b2 == 2 ? "part" : "record", ai.x6a0, idx, ai.x740, ai.x74c,
                   centre[0], centre[1], centre[2]);
      last_kind = ai.x7b2, last_target = ai.x6a0;
    }
  }
}

// 800F78FC(size, alpha, pos, idx), from 800AA4A8 when +0x740 > 0, +0x74C > 0 and specials[+0x7A8] is loaded (alpha
// = +0x740 / 0.1): special idx as a camera-facing billboard of that size spinning about the view axis (one turn in
// 20 s, DAT_801A9440, backward), pulled toward the camera by up to its size (not closer than 0.2, DAT_801A9438;
// the size scaled by the distance kept); special idx + 1, if loaded, the same way turning forward once in 16.777 s
// (DAT_801A9448).
void ForceHighlightDraw(const Creature& c) {
  const CreatureAI& ai = c.ai;
  const LevelWorld* w = CurrentWorld();
  const int idx = ai.x7a8;
  if (!(0.0f < ai.x740) || !(0.0f < ai.x74c) || !w || idx < 0 || LevelWorld::kSpecials <= idx ||
      !w->specials[idx].inst)
    return;
  const float alpha = ai.x740 / 0.1f;  // DAT_80409808
  const float(&cm)[4][4] = GameCamera().mtx;  // DAT_8040AF5C +0x30 (the eye), DAT_803E0158 (the rotation)
  float v[3] = {ai.x604[0] - cm[3][0], ai.x604[1] - cm[3][1], ai.x604[2] - cm[3][2]};  // 8000EDF8
  const float d = std::sqrt(v[2] * v[2] + v[0] * v[0] + v[1] * v[1]);
  if (0.0f < d) for (float& x : v) x /= d;  // 8000CB74
  float size = ai.x74c;
  float pull = size;
  const float room = d - 0.2f;
  if (room <= size) pull = d < 0.2f ? 0.0f : room;  // DAT_801A943C
  float at[3];
  for (int k = 0; k < 3; ++k) at[k] = ai.x604[k] - v[k] * pull;  // 8000CA1C, 8000EDF8
  if (pull != 0.0f) size = size * (d - pull) / d;
  auto draw = [&](int id, float period, float sign) {
    float m[4][4] = {{size, 0, 0, 0}, {0, size, 0, 0}, {0, 0, size, 0}, {0, 0, 0, 1}};  // 8000DCE0
    const float f = std::fmod(g_mode_time, period);  // 8000B2C4 (DAT_803E04A8)
    NuMtxRotateZ(m, std::uint32_t(int(sign * (f / period * 65536.0f))));  // DAT_801A9444
    float r[4][4] = {};  // 8000EFE0: the 3 x 3 product, translation 0
    for (int i = 0; i < 3; ++i)
      for (int j = 0; j < 3; ++j) r[i][j] = m[i][0] * cm[0][j] + m[i][1] * cm[1][j] + m[i][2] * cm[2][j];
    r[3][3] = 1.0f;
    for (int k = 0; k < 3; ++k) r[3][k] += at[k];  // 8000DEF0
    NuSpecialDrawAlpha(alpha, w->specials[id], r);  // 800272A0
  };
  draw(idx, 20.0f, -1.0f);
  if (idx + 1 < LevelWorld::kSpecials && w->specials[idx + 1].inst) draw(idx + 1, 16.777f, 1.0f);
}

}  // namespace lsw
