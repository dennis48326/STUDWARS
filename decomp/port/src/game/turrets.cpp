// turret.c (port). See turrets.hpp.
#include "game/turrets.hpp"
#include "game/level_sounds.hpp"
#include "game/sfx.hpp"
#include "game/minicut.hpp"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "game/aiscript.hpp"
#include "game/blasts.hpp"
#include "game/camera.hpp"
#include "game/character.hpp"
#include "game/creature.hpp"
#include "game/force.hpp"
#include "game/level.hpp"
#include "game/obstacles.hpp"
#include "game/terrain.hpp"
#include "lsw/port.hpp"
#include "nu2/numath.hpp"
#include "nu2/nustring.hpp"

namespace lsw {

namespace {

std::vector<Turret> g_turrets;  // world +0x578 (+4: the records; at most 32)
bool g_alloc = false;           // world +0x578 != 0
std::uint32_t g_saved[0x12] = {};  // world +0x1B4 +0xD8: the destroyed turrets (the level state record; no saves)
constexpr float kNone = 3.4028235e+38f;  // DAT_801AEFF0
float g_target[3] = {kNone, 0.0f, 0.0f};  // DAT_801E1774..7C

bool trace() {  // LSW_TRACE_TURRETS=1 (not in the original)
  static const bool on = [] {
    const char* e = std::getenv("LSW_TRACE_TURRETS");
    return e && *e && *e != '0';
  }();
  return on;
}

std::uint32_t* saved_bits(const LevelWorld& w) {  // world +0x1B4 (800CAC5C: entry +0x45, -1 or > 0x11 none)
  if (!w.entry) return nullptr;
  const int i = std::int8_t(w.entry->raw[0x45]);
  if (i == -1 || 0x11 < i) return nullptr;
  return &g_saved[i];
}

// 8000E318 / 8000E498: the matrix turned about its own x / y axis (rows 0..2).
void turn_x(float m[4][4], int a) {
  const double c = NuCos(std::uint32_t(a)), s = NuSin(std::uint32_t(a));
  const float r1[3] = {m[1][0], m[1][1], m[1][2]}, r2[3] = {m[2][0], m[2][1], m[2][2]};
  for (int k = 0; k < 3; ++k) {
    m[2][k] = float(c * double(r2[k]) - double(float(s * double(r1[k]))));
    m[1][k] = float(c * double(r1[k]) + double(float(s * double(r2[k]))));
  }
}
void turn_y(float m[4][4], int a) {
  const double c = NuCos(std::uint32_t(a)), s = NuSin(std::uint32_t(a));
  const float r0[3] = {m[0][0], m[0][1], m[0][2]}, r2[3] = {m[2][0], m[2][1], m[2][2]};
  for (int k = 0; k < 3; ++k) {
    m[2][k] = float(s * double(r0[k]) + double(float(c * double(r2[k]))));
    m[0][k] = float(c * double(r0[k]) - double(float(s * double(r2[k]))));
  }
}
// 800CFF84(rate, cur, want): cur turned toward want by min(rate x DAT_80408E9C, 1) of the wrapped difference.
int turn_toward(float rate, int cur, int want) {
  float f = rate * g_frame_dt;
  if (1.0f < f) f = 1.0f;  // 801A4F9C
  int d = int(std::uint16_t(want)) - int(std::uint16_t(cur));
  if (d > 0x8000) d -= 0x10000;
  else if (d < -0x8000) d += 0x10000;
  return int(float(d) * f + float(std::uint16_t(cur))) & 0xFFFF;
}
// 8000B00C(a, 0): the angle wrapped to -0x8000..0x7FFF.
int wrap16(int a) {
  const unsigned u = unsigned(a) & 0xFFFFu;
  return u < 0x8000u ? int(u) : int(u) - 0x10000;
}

// 8010CD84's number after a key (the 800077E8 reader): digits, one '.', a leading '-'. The value lands in the
// shared stack word local_12c, which keeps its last value when the key has no digits.
bool key_float(const char* b, const char* key, float& word) {
  const char* s = NuStrIStr(b, key);
  if (!s) return false;
  s += std::strlen(key);
  char buf[0x40];
  int k = 0;
  bool dot = false;
  for (;;) {
    const char c = s[k];
    if (!((c >= '0' && c <= '9') || (c == '.' && !dot) || (c == '-' && k == 0)) || k == 0x3F) break;
    if (c == '.') dot = true;
    buf[k++] = c;
  }
  buf[k] = 0;
  if (k > 0) word = static_cast<float>(std::atof(buf));
  return true;
}

// obj=" / name=": letters, digits, '_' (sfx_fire=" also ' '), ended by '"' or anything else.
int key_name(const char* b, const char* key, char* out, int max, bool space) {
  const char* p = NuStrIStr(b, key);
  if (!p) return -1;
  p += std::strlen(key);
  int n = 0;
  while (n < max) {
    const unsigned char c = static_cast<unsigned char>(p[n]);
    if (c == '"' || !(std::isalnum(c) || c == '_' || (space && c == ' '))) break;
    out[n] = static_cast<char>(c);
    ++n;
  }
  out[n] = 0;
  return n;
}

// 800CC558 on level 0x39 (the caller's case): 1 in area 7 (world +0x19C) unless a minicut is active (DAT_8040AFAC)
// or the camera follows sock 0x1E (byte 1 of 803E0198, the camera record's sock record).
bool kamino_area_7(const LevelWorld& w) {
  return w.area == 7 && !MinicutActive() && GameCameraSock() != 0x1E;
}

void trace_turret(const char* what, const Turret& t) {
  std::fprintf(stderr,
               "[turret] %s %s: flags %#x hp %d type %d x %d..%d y %d..%d disabled (%d %d) view %.2f fire %.2f "
               "interval %.2f offsets (%.2f %.2f %.2f) (%.2f %.2f %.2f) platform %d sfx %d\n",
               what, t.name, t.flags, t.hp, t.type, t.min_x, t.max_x, t.min_y, t.max_y, t.disabled_x, t.disabled_y,
               t.view_range, t.fire_range, t.interval, t.offset[0][0], t.offset[0][1], t.offset[0][2], t.offset[1][0],
               t.offset[1][1], t.offset[1][2], t.platform, t.sfx);
}

}  // namespace

std::vector<Turret>& Turrets() { return g_turrets; }
bool TurretsAllocated() { return g_alloc; }
void TurretsAllocate() { g_alloc = true; }
void TurretsClear() {
  g_turrets.clear();
  g_alloc = false;
  g_target[0] = kNone;
}

// ConfigureLevel 8010CD84 from "turret_start" (after the teleports). Each block: obj=" names the special
// (8014072C: a record added only when the special is found, at most 32); name=" (15 characters), the floats
// view_range= (+0x64), fire_range= (+0x68), fire_interval= (+0x60), fire_offset_x/y/z= (+0x44..), fire_offset2_x/y/z=
// (+0x50.., each also flag 8), the flags can_hit_platforms 0x10, inactive 1, predictive 0x100, no_x_rot 2,
// snap_rot 4, disables 0x20, the limits range_x_rot= (+0x28 = v x 0.5 x 182.04445, +0x2C its negative), min_x_rot=
// (+0x2C), max_x_rot= (+0x28), the same for y (+0x34 / +0x38), disabled_rot_x/y= (+0x3C / +0x40), the bolt kind by
// TUSKENRAIDER 6 / SPACESHIP 1 / BADGUY 3, sfx_fire=". Then +0x74 = +0x73, +0x70 = +0x6E.
// Quirks kept: every float key shares one stack word (local_12c, also the teleports'), so a key with no digits
// stores the previous key's value; hitpoints= is searched in the WHOLE config text up to this block's end (the
// block is cut there with a 0), so every turret takes the first hitpoints= in the file; with no digits after it,
// +0x73 takes local_114, the length of the last name read.
void TurretsConfigure(LevelWorld& w) {
  TurretsClear();
  const char* text = ConfigText();
  if (!text || !*text) return;
  float& word = ConfigNumberWord();  // local_12c (left by the teleport section)
  int last_len = 0;                  // local_114
  const char* q = text;
  for (;;) {
    const char* s = NuStrIStr(q, "turret_start");
    if (!s) break;
    g_alloc = true;  // (8014068C on world +0x184 / +0x188 when +0x578 is 0)
    const char* body = s + std::strlen("turret_start");
    const char* next = NuStrIStr(body, "turret_start");
    const char* end = NuStrIStr(body, "turret_end");
    if (!end || (next && next < end)) {  // (LAB_80112768: searched on after the start)
      q = body;
      continue;
    }
    q = end + std::strlen("turret_end");
    const std::string block(body, end);
    const std::string upto(text, end);  // (the text as the 0 at the block's end leaves it)
    const char* b = block.c_str();
    char obj[0x40];
    const int on = key_name(b, "obj=\"", obj, 0x1F, false);
    if (on < 0) continue;
    last_len = on;
    if (on < 1 || g_turrets.size() >= 0x20 || !w.scene) continue;
    Turret t;
    if (!NuSpecialFind(w.scene.get(), &t.sp, obj, 1)) {  // 8014072C -> 80012D00(+0xF04, .., 1)
      if (trace()) std::fprintf(stderr, "[turret] obj \"%s\" not found\n", obj);
      continue;
    }
    char nm[0x20];
    const int nn = key_name(b, "name=\"", nm, 0xF, false);
    if (nn >= 0) {
      last_len = nn;
      if (nn > 0) std::memcpy(t.name, nm, std::size_t(nn) + 1);
    }
    if (key_float(b, "view_range=", word)) t.view_range = word;
    if (key_float(b, "fire_range=", word)) t.fire_range = word;
    if (key_float(b, "fire_interval=", word)) t.interval = word;
    if (const char* h = NuStrIStr(upto.c_str(), "hitpoints=")) {  // (&DAT_803ED4E0: the whole text)
      h += std::strlen("hitpoints=");
      char buf[0x40];
      int k = 0;
      if ((h[0] >= '0' && h[0] <= '9') || h[0] == '-') {
        buf[k] = h[k], ++k;
        while (k < 0x3F && h[k] >= '0' && h[k] <= '9') buf[k] = h[k], ++k;
      }
      buf[k] = 0;
      if (k != 0) last_len = std::atoi(buf);  // 80007FF8 (into local_114)
      t.hp = std::uint8_t(last_len);
    }
    if (key_float(b, "fire_offset_x=", word)) t.offset[0][0] = word;
    if (key_float(b, "fire_offset_y=", word)) t.offset[0][1] = word;
    if (key_float(b, "fire_offset_z=", word)) t.offset[0][2] = word;
    if (NuStrIStr(b, "can_hit_platforms")) t.flags |= 0x10;
    if (key_float(b, "fire_offset2_x=", word)) t.offset[1][0] = word, t.flags |= 8;
    if (key_float(b, "fire_offset2_y=", word)) t.offset[1][1] = word, t.flags |= 8;
    if (key_float(b, "fire_offset2_z=", word)) t.offset[1][2] = word, t.flags |= 8;
    if (NuStrIStr(b, "inactive")) t.flags |= 1;
    if (NuStrIStr(b, "predictive")) t.flags |= 0x100;
    if (NuStrIStr(b, "no_x_rot")) t.flags |= 2;
    if (NuStrIStr(b, "snap_rot")) t.flags |= 4;
    constexpr float kHalf = 0.5f, kDeg = 182.04445f;  // DAT_801AAE90 / DAT_801AAE98
    if (key_float(b, "range_x_rot=", word)) {
      const int r = int(word * kHalf * kDeg);
      t.max_x = r, t.min_x = -r;
    }
    if (key_float(b, "min_x_rot=", word)) t.min_x = int(word * kDeg);
    if (key_float(b, "max_x_rot=", word)) t.max_x = int(word * kDeg);
    if (key_float(b, "range_y_rot=", word)) {
      const int r = int(word * kHalf * kDeg);
      t.max_y = r, t.min_y = -r;
    }
    if (key_float(b, "min_y_rot=", word)) t.min_y = int(word * kDeg);
    if (key_float(b, "max_y_rot=", word)) t.max_y = int(word * kDeg);
    if (key_float(b, "disabled_rot_x=", word)) t.disabled_x = int(word * kDeg);
    if (key_float(b, "disabled_rot_y=", word)) t.disabled_y = int(word * kDeg);
    if (NuStrIStr(b, "disables")) t.flags |= 0x20;
    if (NuStrIStr(b, "TUSKENRAIDER")) t.type = 6;
    else if (NuStrIStr(b, "SPACESHIP")) t.type = 1;
    else if (NuStrIStr(b, "BADGUY")) t.type = 3;
    t.sfx = -1;
    char sfx[0x20];
    if (key_name(b, "sfx_fire=\"", sfx, 0x1F, true) > 0) {
      // 8006B244, then with an id 800E3928(world, the special's position, 0, id): the level's sound list (800E3DC4
      // gathers it to load the level's samples; the port loads them all).
      t.sfx = std::int16_t(SfxFind(sfx));
      if (t.sfx != -1) {  // 800E3928(world, 80013380(+0x18), 0, id)
        float at[3];
        NuSpecialTranslation(t.sp, at);
        LevelSoundUserAdd(w, at, nullptr, t.sfx);
      }
    }
    t.hp0 = t.hp;
    t.flags0 = t.flags;
    if (trace()) trace_turret("configured", t);
    g_turrets.push_back(t);
  }
}

void TurretsWorldStart(const LevelWorld& w) {  // 801407F8
  (void)w;
  for (Turret& t : g_turrets)  // (800135B0 -> 8005A5F8: no terrain gives -1 there too)
    t.platform = std::int16_t(TerrainPlatformOfId(NuSpecialPlatform(t.sp)));
}

// 801403BC: each turret back to its base pose (800133E4's matrix into 800133FC's), +0x24 = +0x30 = 0; destroyed in
// the level's state (+0xD8 bit i): +0x6E |= 0x80 and hidden; else hit points and flags as configured, shown.
void TurretsModeStart(const LevelWorld& w) {
  const std::uint32_t* bits = saved_bits(w);
  for (std::size_t i = 0; i < g_turrets.size(); ++i) {
    Turret& t = g_turrets[i];
    float m[4][4];
    NuSpecialBaseMatrix(t.sp, m);
    NuSpecialSetMatrix(t.sp, m);
    t.rot_x = t.rot_y = 0;
    if (!bits || !((*bits >> i) & 1u)) {
      t.hp = t.hp0;
      t.flags = t.flags0;
      NuSpecialSetVisible(t.sp, 1);
    } else {
      t.flags |= 0x80;
      NuSpecialSetVisible(t.sp, 0);
    }
  }
}

void TurretsStore(const LevelWorld& w) {  // 8014093C
  std::uint32_t* bits = saved_bits(w);
  if (!bits || !g_alloc) return;
  *bits = 0;
  for (std::size_t i = 0; i < g_turrets.size(); ++i)
    if (g_turrets[i].flags & 0x80) *bits |= 1u << i;
}

Turret* TurretFind(const char* name) {  // 8014085C (80007DA4 on +0x08)
  if (!g_alloc || !name) return nullptr;
  for (Turret& t : g_turrets)
    if (NuStrICmp(name, t.name) == 0) return &t;
  return nullptr;
}
Turret* TurretOnPlatform(int platform) {  // 801408D4 (+0x6C)
  if (!g_alloc) return nullptr;
  for (Turret& t : g_turrets)
    if (t.platform == platform) return &t;
  return nullptr;
}

void TurretsTarget(const float p[3]) {  // 80140918
  for (int k = 0; k < 3; ++k) g_target[k] = p[k];
}

// 80140504(list, t, the bolt's position (unused), player): an active turret with hit points loses one. At 0: the
// camera shake 800AFFD8(-0.4, 803E0118, 2, 0) and rumble 800AC0C0(1.0, 0); the first blowup (world +0x5D4) whose
// Force record has this special (80013890) is broken (80120EF8(rec, 1, player)); then with flag 0x20 ("disables")
// +0x6E |= 0x40 and shown, else hidden (unless a blowup broke) and +0x6E |= 0x80. Above 0: the player's rumble
// (0.1, 800AC020) when its +0x20C has 0x1000000.
void TurretHit(Turret& t, const float pos[3], int player) {
  (void)pos;
  if ((t.flags & 1) || t.hp == 0) return;
  if (--t.hp == 0) {
    GameCameraShake(-0.4f, 2, nullptr);  // 800AFFD8 (DAT_801AF000)
    PlayersRumble(1.0f);  // 800AC0C0 (DAT_801AF004)
    bool broke = false;
    const std::vector<ForceObj>& objs = ForceObjects();
    for (const Blowup& b : Blowups()) {
      if (b.force < 0 || std::size_t(b.force) >= objs.size()) continue;
      const NuSpecial& sp = objs[std::size_t(b.force)].sp;
      if (sp.inst == t.sp.inst && sp.scene == t.sp.scene) {
        broke = true;
        ForceBreak(b.force, true, player);
        break;
      }
    }
    if (!(t.flags & 0x20)) {
      if (!broke) NuSpecialSetVisible(t.sp, 0);
      t.flags |= 0x80;
    } else {
      t.flags |= 0x40;
      NuSpecialSetVisible(t.sp, 1);
    }
    if (trace()) std::fprintf(stderr, "[turret] %s destroyed (flags %#x, blowup %d)\n", t.name, t.flags, broke ? 1 : 0);
  } else {
    if (trace()) std::fprintf(stderr, "[turret] %s hit (%d left)\n", t.name, t.hp);
    if (player != -1 && player < 8 && g_players[player] && (g_players[player]->f20c & 0x1000000u))
      {}  // (800AC020: sustain = fade = 0, no rumble)
  }
}

// 8013FCA0(dt). Not on level 0x4D. Each turret not destroyed:
// - active (no flag 1) and not disabled (0x40): the shot timer +0x5C, when >= 0, counts down; below 0 it fires this
//   frame and restarts at (8000C038 + 0.5) x interval. The target: the point a level set (80140918) at its distance,
//   else, when the turret is in front of the camera (its position - the eye (803E01F4) . the view's z (803E01E8)
//   > 0), the nearest of the 8 players alive (+0x28F 0) without character flag 0x800000 whose centre (+0x90) is
//   within view range. Disabled: the pose (disabled_rot_x, disabled_rot_y). Inactive: (0, 0).
// - with a target: the bolt speed / life by kind (6: 50 / 3, 7: 50 / 0.75, 1: 40 / 4, else 4 / 2 (80409194..)); the
//   aim = target - position, or with "predictive" 800BA584 (three rounds led by the player's velocity +0x78), in
//   the base pose's frame (8000C7E0); yaw = atan2(-x, -z), pitch = atan2(y, |xz|) (x 10430.378, 8000B00C), each
//   held to its limits (a limit of 0 is none).
// - +0x24 / +0x30 eased toward pitch / yaw at 8 (800CFF84), or set ("snap_rot"); the matrix = the base pose turned
//   about its y by the yaw, then (unless "no_x_rot") its x by the pitch.
// - firing (target, the timer ran out, within fire range): the sound (+0x76: 8006DE5C at the position, the bolt
//   then silent), then per muzzle (2 with flag 8): from the matrix's position, or turned half round and moved by
//   the offset in its frame (8000DF24); the bolt's matrix = the turret's (with "no_x_rot" the pitch now added)
//   turned half round about y; 800B6D94(speed, life, 0, 0, no owner, muzzle, matrix, kind, 8 with
//   "can_hit_platforms" else 0). Level 0x39: 800CC558() == 0 gives the bolt end effect 0x34.
// The level's point is cleared after. (DAT_8040B278 = 0 when no target: written only here.)
void TurretsUpdate(const LevelWorld& w, float dt) {
  if (!g_alloc || w.level == 0x4D) return;
  const NuCamera& cam = GameCamera();
  for (Turret& t : g_turrets) {
    if (t.flags & 0x80) continue;
    float m[4][4], base[4][4];
    NuSpecialMatrix(t.sp, m);
    NuSpecialBaseMatrix(t.sp, base);
    const float* target = nullptr;
    const float* tvel = nullptr;
    float best = kNone;
    bool fire = false;
    int pitch = 0, yaw = 0;
    float rel[3] = {m[3][0] - cam.mtx[3][0], m[3][1] - cam.mtx[3][1], m[3][2] - cam.mtx[3][2]};
    if (!(t.flags & 1)) {
      if (!(t.flags & 0x40)) {
        if (0.0f <= t.timer && (t.timer = t.timer - dt) < 0.0f) {
          fire = true;
          t.timer = (ScriptRand01() + 0.5f) * t.interval;  // 8000C038, DAT_801AEFF4
        }
        if (g_target[0] == kNone) {
          if (0.0f < rel[2] * cam.mtx[2][2] + rel[0] * cam.mtx[2][0] + rel[1] * cam.mtx[2][1]) {
            for (int i = 0; i < 8; ++i) {
              const Creature* c = g_players[i];
              if (!c || c->dead || (c->chr && (c->chr->flags() & 0x800000u))) continue;
              for (int k = 0; k < 3; ++k) rel[k] = c->mid[k] - m[3][k];  // 8000CD08
              const float d = rel[0] * rel[0] + rel[1] * rel[1] + rel[2] * rel[2];
              if (d < t.view_range * t.view_range && d < best) {
                tvel = c->vel;
                target = c->mid;
                best = d;
              }
            }
          }
        } else {
          for (int k = 0; k < 3; ++k) rel[k] = g_target[k] - m[3][k];
          best = rel[0] * rel[0] + rel[1] * rel[1] + rel[2] * rel[2];
          tvel = nullptr;
          target = g_target;
        }
      } else {
        pitch = t.disabled_x;
        yaw = t.disabled_y;
      }
    }
    float speed = 4.0f, life = 2.0f;  // DAT_80409194 / 98
    if (target) {
      switch (t.type) {
        case 6: speed = 50.0f, life = 3.0f; break;   // DAT_804091B8 / BC
        case 7: speed = 50.0f, life = 0.75f; break;  // DAT_804091A4 / A8
        case 1: speed = 40.0f, life = 4.0f; break;   // DAT_804091B0 / B4
        default: break;
      }
      float v[3];
      if (!(t.flags & 0x100) || !tvel) {
        // (800BA584 with no velocity (the level's point): the original reads through a null pointer; STAND-IN:
        // the point itself.)
        for (int k = 0; k < 3; ++k) v[k] = target[k] - m[3][k];
      } else {  // 800BA584
        float p[3] = {target[0], target[1], target[2]};
        for (int n = 0; n < 3; ++n) {
          for (int k = 0; k < 3; ++k) v[k] = p[k] - m[3][k];
          const float tt = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]) / speed;
          for (int k = 0; k < 3; ++k) p[k] = tvel[k] * tt + target[k];  // 8000CA44
        }
        for (int k = 0; k < 3; ++k) v[k] = p[k] - m[3][k];
      }
      float l[3];  // 8000C7E0: into the base pose's frame
      for (int k = 0; k < 3; ++k) l[k] = v[2] * base[k][2] + v[0] * base[k][0] + v[1] * base[k][1];
      const float h = std::sqrt(l[0] * l[0] + l[2] * l[2]);  // 8000ECA4
      constexpr float kToAngle = 10430.378f;  // DAT_801AEFF8
      yaw = wrap16(int(std::atan2(-l[0], -l[2]) * kToAngle));
      if ((t.max_y != 0 && t.max_y < yaw) || (t.min_y != 0 && yaw < t.min_y)) yaw = (t.max_y != 0 && t.max_y < yaw) ? t.max_y : t.min_y;
      pitch = wrap16(int(std::atan2(l[1], h) * kToAngle));
      if ((t.max_x != 0 && t.max_x < pitch) || (t.min_x != 0 && pitch < t.min_x)) pitch = (t.max_x != 0 && t.max_x < pitch) ? t.max_x : t.min_x;
    }
    if (!(t.flags & 4)) {
      t.rot_x = turn_toward(8.0f, t.rot_x, pitch);  // DAT_801AEFFC
      t.rot_y = turn_toward(8.0f, t.rot_y, yaw);
    } else {
      t.rot_x = pitch;
      t.rot_y = yaw;
    }
    std::memcpy(m, base, sizeof m);
    turn_y(m, t.rot_y);
    if (!(t.flags & 2)) turn_x(m, t.rot_x);
    NuSpecialSetMatrix(t.sp, m);
    if (!target || !fire || !(best < t.fire_range * t.fire_range)) continue;
    const std::uint16_t bflags = (t.flags & 0x10) ? 8 : 0;
    const int n = (t.flags & 8) ? 2 : 1;
    if (t.sfx != -1) SfxPlayId(t.sfx, m[3]);  // 8006DE5C(id, the matrix +0x30) (DAT_804091D8 = 1: the bolt silent)
    for (int i = 0; i < n; ++i) {
      float b[4][4];
      std::memcpy(b, m, sizeof b);
      if (t.offset[i][0] != 0.0f || t.offset[i][1] != 0.0f || t.offset[i][2] != 0.0f) {
        turn_y(b, 0x8000);
        for (int k = 0; k < 3; ++k)  // 8000DF24
          b[3][k] += t.offset[i][2] * b[2][k] + t.offset[i][0] * b[0][k] + t.offset[i][1] * b[1][k];
      }
      float f[4][4];
      std::memcpy(f, m, sizeof f);
      if (t.flags & 2) turn_x(f, t.rot_x);
      turn_y(f, 0x8000);
      const int slot = BlastSpawn(speed, life, 0.0f, 0.0f, nullptr, b[3], f, t.type, bflags);
      if (trace())
        std::fprintf(stderr, "[turret] %s fires (slot %d) from (%.2f %.2f %.2f) at %.2f (yaw %d pitch %d)\n", t.name, slot,
                     b[3][0], b[3][1], b[3][2], std::sqrt(best), t.rot_y, t.rot_x);
      if (slot != -1 && w.level == 0x39 && !kamino_area_7(w)) BlastSetEffect(slot, 0x34);  // (803E8776)
    }
  }
  g_target[0] = kNone;
}

namespace {
struct TurretWorldState {
  std::vector<Turret> turrets;
  bool alloc = false;
};
TurretWorldState g_turret_slots[2];
}  // namespace

void TurretsWorldSwitch(int from, int to) {
  if (from >= 0 && from < 2) g_turret_slots[from].turrets = std::move(g_turrets), g_turret_slots[from].alloc = g_alloc;
  TurretWorldState& s = g_turret_slots[to & 1];
  g_turrets = std::move(s.turrets), g_alloc = s.alloc;
  s = TurretWorldState{};
}
void TurretsWorldReset() { g_turrets.clear(), g_alloc = false; }

}  // namespace lsw
