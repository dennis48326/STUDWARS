// The Force throw (800F5C34), UseForce (80134574), RemoveThrownForceObjects (80139C90) and the thrown part's remove
// callback (800B97DC). See force_throw.hpp.
#include "game/camera.hpp"
#include "game/force_throw.hpp"

#include "game/aiscript.hpp"
#include "game/aisys.hpp"
#include "game/character.hpp"
#include "game/creature.hpp"
#include "game/debris.hpp"
#include "game/emitters.hpp"
#include "game/force.hpp"
#include "game/head_turn.hpp"
#include "game/gamepad.hpp"
#include "game/level.hpp"
#include "game/main.hpp"
#include "game/obstacles.hpp"
#include "game/parts.hpp"
#include "game/sfx.hpp"
#include "lsw/port.hpp"
#include "nu2/nugscn.hpp"
#include "nu2/numath.hpp"
#include "nu2/nuspecial.hpp"
#include "nu2/nustring.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace lsw {

void ForceThrowPartRemove(Part& p, int why);

namespace {

bool trace() {
  static const bool t = std::getenv("LSW_TRACE_FORCE_THROW") != nullptr;
  return t;
}

bool same_special(const NuSpecial& a, const NuSpecial& b) { return a.inst && a.inst == b.inst && a.scene == b.scene; }  // 80013890

ForceObj* obj(int i) {
  std::vector<ForceObj>& v = ForceObjects();
  return (0 <= i && std::size_t(i) < v.size()) ? &v[std::size_t(i)] : nullptr;
}
const ForceEntry* entry(const ForceObj& r) {
  const std::vector<ForceEntry>& t = ForceTable();
  return (0 <= r.entry && std::size_t(r.entry) < t.size()) ? &t[std::size_t(r.entry)] : nullptr;
}
// The record's special for its matrix: the "b" part (+0x28) with flags 0x104 both set, else its own (+0x04).
const NuSpecial& matrix_special(const ForceObj& r) { return (r.flags & 0x104) == 0x104 ? r.part_b : r.sp; }

// 801D63A4 / A8 (8, 0xC) and 800CC284(c, i): the character flags hold all of the entry's bits, and c is not
// Grievous (type 0x4A).
bool jedi_kind(const Creature& c, int i) {
  static const std::uint32_t kBits[2] = {8, 0xC};
  return (c.chr->flags() & kBits[i]) == kBits[i] && c.type != 0x4A;
}

// The anim playing (800956C0: the blend's target while blending).
int anim_playing(const Creature& c) { return c.anim.blending ? c.anim.to : c.anim.cur; }

// 80103680(2, 5, 10, c, record +0x78, 0) (DAT_801A93AC..B4): the head turned to the record.
void look_at(Creature& c, int rec) {
  CreatureAI& ai = c.ai;
  ai.look_on = 1;      // +0x7DA
  ai.look_target = rec;  // +0x6A4
  ai.x7b3 = 0;
  const std::vector<ForceObj>& objs = ForceObjects();
  if (rec < 0 || int(objs.size()) <= rec) return;
  CreatureLookAt(c, objs[std::size_t(rec)].cur, objs[std::size_t(rec)].cur, 2.0f, 5.0f, 10.0f, 0);
}

// The weapon sounds 800F5C34 plays as the anim starts: drawing (on) or putting away (off): a saber (char flag 8:
// "SaberOn" / "SaberOff", not in area 9 for an AI), the type 0x3E droid's arm, a blaster (flag 0x80).
void weapon_sound(const Creature& c, bool on) {
  const std::uint32_t f = c.chr->flags();
  if (f & 8) {
    const LevelWorld* w = CurrentWorld();
    if (!(w && w->area == 9 && c.player == -1)) SfxPlayName(on ? "SaberOn" : "SaberOff", c.mid);  // 8006DCD4(.., +0x90)
  } else if (c.type == 0x3E) {
    SfxPlayName(on ? "SBD_ArmOut" : "SBD_ArmUp", c.mid);
  } else if (f & 0x80) {
    SfxPlayName(on ? "JgBlastD" : "JgBlastH", c.mid);
  }
}

// The throw (state 0x16, +0x714 crossing 1): the part from the record's matrix toward the target.
void throw_part(Creature& c) {
  CreatureAI& ai = c.ai;
  const LevelWorld* w = CurrentWorld();
  // Speed and gravity by level: Maul_F (0x31) 1 / -0.5 (DAT_8040971C / 18), Dooku_C (0x51) 2.5 / -1.25
  // (DAT_80409724 / 20), else 5 / -2.5 (DAT_80409714 / 10).
  float speed = 5.0f, g = -2.5f;
  if (w && w->level == 0x31) speed = 1.0f, g = -0.5f;
  else if (w && w->level == 0x51) speed = 2.5f, g = -1.25f;
  float m[4][4];
  if (ai.x630_fixed) {
    // 8000DC80(802E1CDC, 801DE700): a translation to (19.05, 4.0, -105.23).
    static const float kAt[3] = {19.05f, 4.0f, -105.23f};
    for (int i = 0; i < 4; ++i)
      for (int k = 0; k < 4; ++k) m[i][k] = i == k ? 1.0f : 0.0f;
    std::memcpy(m[3], kAt, sizeof kAt);
  } else if (const NuInstAnim* a = NuSpecialAnim(ai.x630_sp)) {  // 8001384C
    std::memcpy(m, a->mtx, sizeof m);
  } else {
    NuSpecialMatrix(ai.x630_sp, m);  // 800133FC
  }
  const float* p = m[3];
  // The target point: its +0x90. (Three rounds of 8000CA44 lead it by DAT_801D5964 = (0, 0, 0): unchanged.)
  float t[3] = {0.0f, 0.0f, 0.0f};
  if (ai.x69c) std::memcpy(t, ai.x69c->mid, sizeof t);
  const float dx = t[0] - p[0], dz = t[2] - p[2];
  const float dist = std::sqrt(dx * dx + dz * dz);  // 8000CD68(t, p, 0): across
  const float time = dist / speed + g_frame_dt;
  const std::uint16_t yaw = std::uint16_t(NuAtan2D(dx, dz));  // 8000ABDC
  float vel[3];
  vel[0] = NuSin(yaw) * speed;  // 8000B080
  vel[1] = (t[1] - p[1]) / time - g * 0.5f * (dist / speed);  // (DAT_801A93A4)
  vel[2] = NuCos(yaw) * speed;  // 8000B144
  // The part: template 801BB478, the matrix, the velocity, owner c, radii 0.15 (DAT_801A93B8), the level's gravity,
  // the record's special (the copy +0x634), flags 0x839B, collide 800B9164, remove 800B97DC, [0x23] = dt.
  PartDesc d;
  d.mtx = m;
  d.vel = vel;
  d.owner = &c;
  d.r = 0.15f, d.coll_r = 0.15f;
  d.gravity = g;
  d.special = &ai.x634;
  d.flags = 0x839B;
  d.collide = PartCollideCreatures;
  d.remove = ForceThrowPartRemove;
  d.fade = g_frame_dt;
  Part* part = PartAdd(d);  // 80072410
  CreatureRumble(&c, 0.5f);  // 800ABFCC (DAT_801A93A4)
  SfxPlayName("JForcePush", c.mid);  // 8006DCD4(.., +0x90)
  if (trace())
    std::fprintf(stderr, "[force throw] creature %d throws record %d from (%.2f %.2f %.2f) at creature %d: vel (%.2f %.2f %.2f) -> part %d\n",
                 c.index, ai.x690, p[0], p[1], p[2], ai.x69c ? ai.x69c->index : -1, vel[0], vel[1], vel[2],
                 part ? part->index : -1);
  // The record: hidden (80013200), done (+0x20 = (+0x20 & ~2) | 1), complete (801268CC); the obstacle with a plain
  // part (+0xD8 & 0x18 clear) on its special: its chain (+0x71) set to link 0 (80105500), else reset (80105DEC).
  ForceObj* r = obj(ai.x690);
  if (!r) return;
  NuSpecialSetVisible(r->sp, 0);
  r->flags = std::uint16_t((r->flags & ~2u) | 1u);
  ForceComplete(ai.x690);
  for (Obstacle& o : Obstacles()) {
    bool found = false;
    for (const ObstaclePart& op : o.parts)
      if (!(op.flags & 0x18) && same_special(op.sp, r->sp)) found = true;
    if (!found) continue;
    if (o.chain[0] != 0xFF) {
      if (w) ObstacleChainSet(*w, o.chain[0], 0);
    } else {
      ObstacleReset(&o);
    }
    if (trace()) std::fprintf(stderr, "[force throw] record %d: obstacle %s %s\n", ai.x690, o.name, o.chain[0] != 0xFF ? "chain set" : "reset");
    return;
  }
}

// 800F5C34's pick: the record to throw. With the pad's 0x2000 and the record +0x620 throwable (entry +0x34 bits
// 0x2000000 and 0x10000000, not done / hit / held (+0x20 & 0x103)), that one; else with the Force on, the nearest
// throwable record (char flag 4; entry +0x14 without 0x400000; drawn (+0xC0); on no platform or another than c's)
// within its range (+0x74, squared) of c's +0x90, below 1000000 (DAT_801A93BC). -1 none; spec = its matrix special.
int pick(Creature& c, const NuSpecial** spec) {
  CreatureAI& ai = c.ai;
  if (ai.pad && (ai.pad->flags & 0x2000)) {
    if (const ForceObj* r = obj(ai.force_target)) {
      const ForceEntry* e = entry(*r);
      if (e && (e->bits34 & 0x12000000u) == 0x12000000u && !(r->flags & 0x103)) {
        *spec = &matrix_special(*r);
        return ai.force_target;
      }
    }
  }
  if (!ForceEnabled()) return -1;  // world +0x57C
  int best = -1;
  float best_d = 1000000.0f;
  std::vector<ForceObj>& v = ForceObjects();
  for (std::size_t i = 0; i < v.size(); ++i) {
    const ForceObj& r = v[i];
    if (r.flags & 0x103) continue;
    const ForceEntry* e = entry(r);
    if (!e || !(e->bits34 & 0x2000000u) || !(e->bits34 & 0x10000000u)) continue;
    if (!(c.chr->flags() & 4) || (e->bits14 & 0x400000u) || !r.drawn) continue;
    if (r.platform != -1 && r.platform == c.platform) continue;
    const float d2 = (c.mid[0] - r.cur[0]) * (c.mid[0] - r.cur[0]) + (c.mid[1] - r.cur[1]) * (c.mid[1] - r.cur[1]) +
                     (c.mid[2] - r.cur[2]) * (c.mid[2] - r.cur[2]);  // 8000CD08(+0x90, +0x78)
    if (d2 < r.range2 && d2 < best_d) {
      best = int(i);
      best_d = d2;
      *spec = &matrix_special(r);
    }
  }
  return best;
}

}  // namespace


// 800F5C34(c, force_pressed).
void ForceThrow(Creature& c, bool force_pressed) {
  CreatureAI& ai = c.ai;
  if (ai.state == 0x16) {
    // Wait for the throw anim (+0x7A4) when c has it.
    if (CreatureHasAnim(c, ai.x7a4) && anim_playing(c) != ai.x7a4) return;
    const float before = ai.x714;
    ai.x714 -= g_frame_dt;
    if (ai.x714 <= 0.0f) {  // DAT_801A9390
      ai.state = -1;
      return;
    }
    CreatureRumble(&c, float(int(GameRand())) * 1.5259022e-05f * 0.5f);  // 800ABFCC(rand / 65535 x 0.5)
    if (1.0f < ai.x714 && 0 <= ai.x698) look_at(c, ai.x698);  // DAT_801A93A8
    if (before <= 1.0f || 1.0f < ai.x714) return;
    throw_part(c);
    return;
  }
  if (!c.grounded) return;  // +0x285
  const int st = ai.state;
  if (st != -1 && !(CreatureStateFlags(st) & 4) && st != 7 && st != 8) return;
  ai.x698 = -1;
  int rec = -1;
  const NuSpecial* spec = nullptr;
  if (!ai.look_on && c.player == -1 && (c.chr->flags() & 4) && c.x2f4 && !c.x2f4->dead) rec = pick(c, &spec);
  if (rec != -1) {
    ai.x698 = rec;
    look_at(c, rec);
  }
  if (rec == -1) return;
  // Thrown when the Force button is pressed by a player creature (+0x20C 0x1000000) or the pad has 0x2000 (UseForce).
  if (!((force_pressed && (c.f20c & 0x1000000u)) || (ai.pad && (ai.pad->flags & 0x2000)))) return;
  if (!c.x2f4 || c.x2f4->dead) {
    // (Not reached: the pick needs a live +0x2F4.) The weapon away: +0x7CC = 2 and, with the hum up, its sound.
    ai.x7cc = 2;
    if (1.0f <= ai.x6bc) weapon_sound(c, false);
    return;
  }
  // The target: +0x2F4, or with the pad's 0x2000 the nearer of the two players (DAT_80409004 / 08, by +0x6C).
  const AiSys* s = AISys();
  Creature* p1 = s ? s->p1 : nullptr;
  Creature* p2 = s ? s->p2 : nullptr;
  if (!(ai.pad && (ai.pad->flags & 0x2000)) || !p1) {
    ai.x69c = c.x2f4;
  } else if (!p2) {
    ai.x69c = p1;
  } else {
    auto d2 = [&](const Creature* o) {
      const float a = c.pos[0] - o->pos[0], b = c.pos[1] - o->pos[1], e = c.pos[2] - o->pos[2];
      return a * a + b * b + e * e;
    };
    ai.x69c = d2(p1) <= d2(p2) ? p1 : p2;
  }
  ai.state = 0x16;
  ai.x714 = 2.0f;  // DAT_801A93AC
  // The anim (+0x7A4): the state was just set, so (as written) only +0x7CC decides: 1 drawing (on sound with the
  // hum down) 0x2B; 2 putting away (off sound with the hum up) 0xD; else 0x2B with the weapon out, 0xD without.
  std::int16_t anim;
  if (ai.state == 8 || ai.x7cc == 1) {
    ai.x7cc = 1;
    if (ai.x6bc <= 0.0f) weapon_sound(c, true);
    anim = 0x2B;
  } else if (ai.state == 7 || ai.x7cc == 2) {
    ai.x7cc = 2;
    if (1.0f <= ai.x6bc) weapon_sound(c, false);
    anim = 0xD;
  } else {
    anim = ai.saber ? 0x2B : 0xD;
  }
  if (anim == 0x2B && !CreatureHasAnim(c, 0x2B)) anim = 0xD;
  ai.x7a4 = anim;
  ai.x690 = rec;
  ai.x7d3 = 0;
  ai.x630_sp = spec ? *spec : NuSpecial{};
  ai.x634 = obj(rec)->sp;
  const LevelWorld* w = CurrentWorld();
  ai.x630_fixed = w && w->level == 0x31;  // DAT_804093AC: Maul_F's start (802E1CDC)
  if (trace())
    std::fprintf(stderr, "[force throw] creature %d (type 0x%X) picks record %d \"%s\", target creature %d, anim 0x%X\n",
                 c.index, c.type, rec, obj(rec)->name ? obj(rec)->name : "", ai.x69c ? ai.x69c->index : -1, anim);
}

// 800B97DC, the thrown part's remove callback: by level, the debris effect (800958F8 on world +0x1B8) and the part
// effect (8010B780 on world +0x1BC): Maul_F (0x31) part effect 3 / 4 / 5 for throw_object1 / 2 / 3 (803EAD24 / 30 /
// 3C, by the part's special +0x12C), 3 for any other; Maul_A (0x2D) debris 0x2E + part effect 1 (ENG_POP); Dooku_C
// (0x51) debris 0x35 + part effect 2 (DOOKU_PART). Then every player's rumble 0.7 (800AC0C0, DAT_801A19A8 / AC) and
// the camera shake 800AFFD8(-0.4, 803E0118, 2, 0) (not ported).
void ForceThrowPartRemove(Part& p, int why) {

  const LevelWorld* w = CurrentWorld();
  int debris = -1, part = -1;
  if (w && w->level == 0x31) {
    for (int i = 0; i < 3 && part == -1; ++i) {
      const NuSpecial* sp = MaulThrownObject(i);
      if (sp && NuSpecialExists(sp) && same_special(p.special, *sp)) part = 3 + i;
    }
    if (part == -1) part = 3;
  } else if (w && w->level == 0x2D) {
    debris = 0x2E, part = 1;
  } else if (w && w->level == 0x51) {
    debris = 0x35, part = 2;
  }
  if (w && debris != -1) EffectAt(LevelEffects(*w), debris, p.m[3]);  // 800958F8
  if (w && part != -1) PartEffectAt(LevelPartEffects(*w), part, p.m[3]);  // 8010B780
  PlayersRumble(0.7f);  // 800AC0C0
  GameCameraShake(-0.4f, 2, nullptr);  // 800AFFD8 (DAT_801A19B0)
  if (trace()) std::fprintf(stderr, "[force throw] part %d removed (why %d): debris %d, part effect %d\n", p.index, why, debris, part);
}

bool PartIsForceThrow(const Part& p) { return p.remove == ForceThrowPartRemove; }

// 80139C90.
int ForceThrowRemoveAll() {
  for (int i = 0; i < PartsCount(); ++i)
    if (Part* p = PartAt(i); p && (p->state & 0x80000000u) && p->remove == ForceThrowPartRemove) PartRemove(*p, 0);
  return 1;
}

// 80134574 UseForce: on the first run +0xB4 = none and the arguments: "throwable" sets +0xB2, "inrange" +0xB3
// (bytes kept on the record), anything else is a record name (after "name=" when it has one; 8012724C by name),
// up to 16; one at random (8000C0C0), or none named: 801272FC (the nearest record; throwable: entry bits
// 0x2000000 | 0x10000000, char flag 4, another platform; without "inrange" any distance, else within its range).
// Then with a record (and its special): a character without the Force (800CC284 for 8 and 0xC both false) in free
// play (DAT_804091F8) presses 0x100 every 0.5 s (ctx +0x40); else +0x19C = the record's position, the pad's 0x2000
// and +0x620 = the record; throwable: done (1), keeping them while c knows an enemy (+0x2F4), else clearing them.
int ForceUseAction(Creature& c, float& timer, const std::vector<std::string>& args, bool first) {
  if (first) {
    c.x354 = -1;
    int list[16];
    int n = 0;
    for (const std::string& s : args) {
      const char* a = s.c_str();
      const char* name = nullptr;
      if (NuStrICmp(a, "throwable") == 0) {
        c.x352 = 1;
      } else if (NuStrICmp(a, "inrange") == 0) {
        c.x353 = 1;
      } else {
        const char* p = NuStrIStr(a, "name");
        name = p ? p + 5 : a;
      }
      if (name && n < 16) {
        const int r = ForceFind(name);
        if (r != -1) list[n++] = r;
      }
    }
    if (n == 0) {
      // 801272FC(world, c, throwable, !inrange).
      const bool throwable = c.x352 != 0, any_range = c.x353 == 0;
      int best = -1;
      float best_d = 1000000.0f;  // DAT_801ACDB0
      if (ForceEnabled()) {
        std::vector<ForceObj>& v = ForceObjects();
        for (std::size_t i = 0; i < v.size(); ++i) {
          const ForceObj& r = v[i];
          if (r.flags & 3) continue;
          if (throwable) {
            const ForceEntry* e = entry(r);
            if (!e || !(e->bits34 & 0x2000000u) || !(e->bits34 & 0x10000000u) || !(c.chr->flags() & 4)) continue;
            if (r.platform != -1 && r.platform == c.platform) continue;
          }
          const float d2 = (r.cur[0] - c.mid[0]) * (r.cur[0] - c.mid[0]) + (r.cur[1] - c.mid[1]) * (r.cur[1] - c.mid[1]) +
                           (r.cur[2] - c.mid[2]) * (r.cur[2] - c.mid[2]);
          if ((any_range || d2 < r.range2) && d2 < best_d) best = int(i), best_d = d2;
        }
      }
      c.x354 = best;
    } else {
      c.x354 = list[AIRandomStep() % std::uint32_t(n)];
    }
    if (trace()) {
      const ForceObj* t = obj(c.x354);
      std::fprintf(stderr, "[force throw] UseForce: creature %d record %d (%d named) \"%s\": special %d, enemy %d\n",
                   c.index, c.x354, n, t && t->name ? t->name : "", t ? int(NuSpecialExists(&t->sp)) : -1,
                   c.x2f4 ? c.x2f4->index : -1);
    }
  }
  ForceObj* r = obj(c.x354);
  if (!r) return 1;
  if (!NuSpecialExists(&r->sp)) return 1;  // 800130F4
  if (!jedi_kind(c, 0) && !jedi_kind(c, 1)) {
    if (GameFreePlay()) {  // DAT_804091F8
      timer -= g_frame_dt;
      if (timer < 0.0f) {  // DAT_801AD860
        timer = 0.5f;      // DAT_801AD864
        if (c.ai.pad) c.ai.pad->pressed |= 0x100;
      }
    }
    return 0;
  }
  float m[4][4];
  NuSpecialMatrix(r->sp, m);  // 800133FC: +0x19C = its +0x30
  std::memcpy(c.use_force_at, m[3], sizeof c.use_force_at);
  c.x43c = c.use_force_at;
  if (c.ai.pad) c.ai.pad->flags |= 0x2000;
  c.ai.force_target = c.x354;
  if (c.x352) {
    if (c.x2f4) return 1;
    if (c.ai.pad) c.ai.pad->flags &= ~0x2000;
    c.ai.force_target = -1;
    return 1;
  }
  return 0;
}

}  // namespace lsw
