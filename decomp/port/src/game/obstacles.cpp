// Obstacles (obstacle.c) and ConfigureLevel's obstacle section (config.c). See obstacles.hpp.
#include "game/obstacles.hpp"
#include "game/level_sounds.hpp"
#include "nu2/gcutscn.hpp"
#include "game/sfx.hpp"
#include "game/main.hpp"
#include "game/pushers.hpp"

#include "game/camera.hpp"
#include "game/character.hpp"
#include "game/creature.hpp"
#include "game/force.hpp"
#include "game/gc_lib.hpp"
#include "game/gcmem.hpp"
#include "game/level.hpp"
#include "game/minicut.hpp"
#include "game/pickups.hpp"
#include "game/socksys.hpp"
#include "game/terrain.hpp"
#include "lsw/port.hpp"
#include "nu2/nuanim.hpp"
#include "nu2/nugscn.hpp"
#include "nu2/numath.hpp"
#include "nu2/nuportal.hpp"
#include "nu2/nustring.hpp"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace lsw {
namespace {

std::vector<Obstacle> g_list;  // world +0x238 (records) / +0x23C (count)
ObstacleChains g_chains;       // world +0x250 / +0x290

const char* const kCutNames[0x60] = {  // 801DF4E0: the cut-scene records' names
#include "game/cut_names.inc"
};

bool trace() {
  static const bool t = std::getenv("LSW_TRACE_OBSTACLES") != nullptr;
  return t;
}

bool alnum_(unsigned c) { return c - 'a' < 26 || c - 'A' < 26 || c - '0' < 10 || c == '_'; }

// The quoted-name reader the section repeats: characters while allowed (letters, digits, '_', and ' ' when
// spaces), up to max + 1 of them, stopping at '"'. Returns the length.
int read_name(const char* p, char* out, int max, bool spaces) {
  int n = 0;
  unsigned c = static_cast<unsigned char>(*p);
  if (c != '"') {
    while (alnum_(c) || (spaces && c == ' ')) {
      out[n] = p[n];
      ++n;
      if (max < n) break;
      c = static_cast<unsigned char>(p[n]);
      if (c == '"') break;
    }
  }
  out[n] = 0;
  return n;
}

// The float reader (digits, one '.', a '-' only first; 800077E8). False when no character was taken.
bool read_float(const char* p, float& v, int* len = nullptr) {
  char buf[64];
  int n = 0;
  bool dot = false;
  for (;;) {
    const unsigned char c = static_cast<unsigned char>(p[n]);
    if (9 < unsigned(c - '0') && (c != '.' || dot)) {
      if (n != 0) break;
      if (c != '-') return false;
    }
    if (c == '.') dot = true;
    if (n == 63) break;
    buf[n] = static_cast<char>(c);
    ++n;
  }
  buf[n] = 0;
  v = static_cast<float>(std::atof(buf));
  if (len) *len = n;
  return true;
}

// The integer reader: a first character (a digit or '-') and the digits after it (80007FF8). False when
// the first character is neither.
bool read_int(const char* p, int& v, int* len = nullptr) {
  const unsigned char c0 = static_cast<unsigned char>(*p);
  if (9 < unsigned(c0 - '0') && c0 != '-') return false;
  char buf[32];
  int n = 0;
  do {
    buf[n] = p[n];
    ++n;
  } while (n < 31 && unsigned(static_cast<unsigned char>(p[n]) - '0') < 10);
  buf[n] = 0;
  v = std::atoi(buf);
  if (len) *len = n;
  return true;
}

void malformed(const char* key, const Obstacle& o) {
  std::fprintf(stderr, "[obstacles] obstacle %d (%s): %s without a number (its last value taken)\n",
               static_cast<int>(g_list.size()), o.name, key);
}

// key=<float>: true when the key is there; v (ConfigureLevel's shared word local_12c) takes the number when one
// follows, else keeps its last value, which the field then takes (e.g. range= 8010FC88: set either way). None on the disc.
bool key_float(const char* text, const char* key, float& v, const Obstacle& o) {
  const char* p = NuStrIStr(text, key);
  if (!p) return false;
  if (!read_float(p + std::strlen(key), v)) malformed(key, o);
  return true;
}

// key="<name>": the name (length > 0) or empty.
std::string key_name(const char* text, const char* key, int max, bool spaces) {
  const char* p = NuStrIStr(text, key);
  if (!p) return {};
  char buf[0x48];
  return read_name(p + std::strlen(key), buf, max, spaces) > 0 ? std::string(buf) : std::string();
}

// up to n comma-separated integers after key (chain= / chain_interface=); returns how many.
int key_ints(const char* text, const char* key, int* v, int n) {
  const char* p = NuStrIStr(text, key);
  if (!p) return -1;
  p += std::strlen(key);
  int i = 0;
  while (i < n) {
    int len = 0;
    if (!read_int(p, v[i], &len)) break;
    ++i;
    if (p[len] != ',') break;
    p += len + 1;
  }
  return i;
}

const NuSpline* spline_key(const LevelWorld& w, const char* text, const char* key) {
  const std::string s = key_name(text, key, 0x1E, false);
  return s.empty() ? nullptr : NuSplineFind(w.scene.get(), s.c_str());
}

// The part flag suffixes after obj="<name>" (each must start right where the last one ended).
const struct {
  const char* key;
  std::uint8_t bit;
} kPartFlags[] = {{",no_collision", 1}, {",ter_collision", 2}, {",stop", 4}, {",trigger", 8},
                  {",anim_trigger", 0x10}, {",cam_follow", 0x20}, {",shove", 0x40}};

// The record flags (+0x18) set by a key anywhere in the block (plain case-folded substring: "locked" also
// matches inside sfx_locked=", as in the original).
const struct {
  const char* key;
  std::uint32_t bit;
} kObstacleKeys[] = {
    {"any_contact", 1},           {"non_tiptoe", 0x4000},           {"no_player_collision", 2},
    {"sfx_loop", 4},              {"locked", 8},                    {"lock=interface", 0x10},
    {"check_ground", 0x40},       {"stay_open", 0x100},             {"droid", 0x200},  // (whole word)
    {"protocol", 0x600},          {"dooranim_waitoff", 0x800},      {"auto_start", 0x40000},
    {"players_only", 0x80000},    {"active_players_only", 0x100000}, {"players_1_and_2_only", 0x200000},
    {"relock", 0x400000},         {"all_players", 0x800000},        {"force_complete", 0x1000000},
    {"no_camera_trigger", 0x2000000}, {"door_become_normal", 0x4000000},
};

// 8006B244: a sound's id by name (-1 when missing); the name is kept in sfx_name.
std::int16_t sound_id(const char* name) { return std::int16_t(SfxFind(name)); }

void parse(const LevelWorld& w, const char* text, Obstacle& o) {
  // The parts: obj="<special>"[,flag...] in order (at most 0xFE).
  for (const char* q = text; o.parts.size() < 0xFF;) {
    std::uint8_t pflags = 0;  // (abStack_35D0[count x 0x34] = 0)
    const char* p = NuStrIStr(q, "obj=\"");
    if (!p) break;
    p += 5;
    char name[0x40];
    const int n = read_name(p, name, 0x1E, false);
    if (n < 1) {
      // The original goes back to the "obj=" it found (iVar17 + 0) and finds it again forever: an empty
      // obj="" hangs the load. The port reports it and stops reading parts.
      std::fprintf(stderr, "[obstacles] obstacle %d: obj=\" without a name (the original never returns)\n",
                   static_cast<int>(g_list.size()));
      break;
    }
    NuSpecial sp;
    const bool found = NuSpecialFind(w.scene.get(), &sp, name, 1);
    q = p + n + 1;
    if (!found) continue;
    for (;;) {
      std::uint8_t bit = 0;
      std::size_t len = 0;
      for (const auto& f : kPartFlags)
        if (NuStrIStr(q, f.key) == q) {
          bit = f.bit, len = std::strlen(f.key);
          break;
        }
      if (!bit) break;
      pflags |= bit;
      q += len;
    }
    ObstaclePart part;
    part.sp = sp;
    part.flags = pflags;
    o.parts.push_back(part);
  }
  // Defaults (LAB_8010EC10); 80108700 zeroes +0x10 / +0x14.
  for (const auto& k : kObstacleKeys) {
    const char* p = NuStrIStr(text, k.key);
    if (!p) continue;
    if (k.bit == 0x200) {  // "droid": no letter, digit or '_' before or after
      if ((p > text && alnum_(static_cast<unsigned char>(p[-1]))) || alnum_(static_cast<unsigned char>(p[5])))
        continue;
    }
    o.flags |= k.bit;
  }
  if (NuStrIStr(text, "type=door")) o.type = 1;
  else if (NuStrIStr(text, "type=gadget")) o.type = 2;
  if (const char* p = NuStrIStr(text, "ter_type=")) {
    int v = 0;
    if (read_int(p + 9, v)) {
      if (0 <= v) o.ter_type = static_cast<std::uint8_t>(v);
    } else {
      malformed("ter_type=", o);
    }
  }
  const std::string nm = key_name(text, "name=\"", 0xE, false);
  if (!nm.empty()) std::memcpy(o.name, nm.c_str(), nm.size() + 1);
  // Sounds: "null" gives -2 (0xFFFE) for sfx= / sfx_open= / sfx_close=.
  const struct {
    const char* key;
    int slot;
    bool null_ok;
  } kSfx[] = {{"sfx=\"", 0, true},        {"sfx_open=\"", 0, true},       {"sfx_open1=\"", 1, false},
              {"sfx_close=\"", 2, true},  {"sfx_locked=\"", 3, false},    {"sfx_animating=\"", 4, false},
              {"sfx_animating_reverse=\"", 5, false}};
  for (const auto& s : kSfx) {
    const std::string v = key_name(text, s.key, 0x1E, true);
    if (v.empty()) continue;
    if (s.null_ok && NuStrICmp(v.c_str(), "null") == 0) {
      o.sfx[s.slot] = -2;
    } else {
      o.sfx[s.slot] = sound_id(v.c_str());
      o.sfx_name[s.slot] = v;
    }
  }
  if (const NuSpline* sp = spline_key(w, text, "camera_spline=\"")) o.camera = sp->count == 2 ? sp : nullptr;
  float& v = ConfigNumberWord();  // local_12c
  if (key_float(text, "cam_start_time=", v, o) && 0.0f <= v) o.cam_start = o.cam_end = v;
  if (key_float(text, "cam_end_time=", v, o) && o.cam_start <= v) o.cam_end = v;
  if (key_float(text, "cam_blend_in_time=", v, o) && 0.0f <= v) o.blend_in = v;
  if (key_float(text, "cam_blend_out_time=", v, o) && 0.0f <= v) o.blend_out = v;
  if (key_float(text, "range=", v, o)) {
    if (v < 0.0f) v = 0.0f;
    o.range = v, o.range2 = v * v;
  }
  if (key_float(text, "door_close_delay=", v, o)) o.close_delay = std::fabs(v);  // (8000ED40)
  if (const NuSpline* sp = spline_key(w, text, "lock_spline=\"")) o.lock = sp->count == 2 ? sp : nullptr;
  if (const NuSpline* sp = spline_key(w, text, "magnet_spline=\"")) o.magnet = sp->count < 2 ? nullptr : sp;
  if (NuStrIStr(text, "on_anim_start")) o.flags |= 0x8000;
  if (NuStrIStr(text, "reset_anims")) o.flags |= 0x10000;
  {
    const std::string cs = key_name(text, "cut_scene=\"", 0x3E, false);
    if (!cs.empty()) {
      for (int i = 0; o.cut == 0xFF && i <= 0x5F; ++i)  // (the first record whose name contains it)
        if (NuStrIStr(kCutNames[i], cs.c_str())) o.cut = static_cast<std::uint8_t>(i);
    }
  }
  if (const char* p = NuStrIStr(text, "trigger_sock=")) {  // sock index, time
    p += std::strlen("trigger_sock=");
    float t[2] = {};
    int i = 0;
    while (i < 2) {
      int n = 0;
      if (!read_float(p, t[i], &n)) break;
      ++i;
      if (p[n] != ',') break;
      p += n + 1;
    }
    if (i == 2) {
      const unsigned s = static_cast<unsigned>(static_cast<int>(t[0]));
      const std::uint32_t socks = SocksWorld();
      const std::uint32_t arr = socks ? gc::load<std::uint32_t>(socks) : 0;
      if (s < 0x20 && arr && gc::load<char>(arr + s * 0x104 + 0x2E) != 0 && 0.0f <= t[1]) {
        o.sock = static_cast<std::uint8_t>(s);
        o.sock_time = t[1];
      }
    }
  }
  {
    int c[3] = {};
    const int n = key_ints(text, "chain=", c, 3);
    if (1 < n && 0 < c[0] && c[0] < 0x41 && 0 < c[1] && c[1] < 0x80) {
      o.chain[0] = static_cast<std::uint8_t>(c[0] - 1);
      o.chain[1] = static_cast<std::uint8_t>(c[1] - 1);
      if (2 < n && 0 < c[2] && c[2] < 0x80) o.chain[2] = static_cast<std::uint8_t>(c[2] - 1);
    }
  }
  {
    int c[2] = {};
    const int n = key_ints(text, "chain_interface=", c, 2);
    if (n == 2 && 0 < c[0] && c[0] < 0x41 && 0 < c[1] && c[1] < 0x80) {
      o.chain_if[0] = static_cast<std::uint8_t>(c[0] - 1);
      o.chain_if[1] = static_cast<std::uint8_t>(c[1] - 1);
    }
  }
  if (key_float(text, "start_wait=", v, o)) o.start_wait = std::fabs(v);
}

// The parts' boxes and the record's centre / radius (after the keys).
void measure(Obstacle& o) {
  float lo[3] = {}, hi[3] = {};
  int n = 0;
  for (ObstaclePart& p : o.parts) {
    p.anim = NuSpecialAnim(p.sp);  // 8001384C
    float a[3], b[3];
    NuSpecialBox(p.sp, a, b);  // 80013618
    for (int k = 0; k < 3; ++k) p.c[k] = (a[k] + b[k]) * 0.5f;  // DAT_801AAE90
    p.ex = b[0] - p.c[0];
    const float ratio = p.ex != 0.0f ? (b[1] - p.c[1]) / p.ex : 0.0f;  // (0 = DAT_801AAE78)
    p.ey = p.ex * ratio;
    float m[4][4];
    NuSpecialMatrix(p.sp, m);  // 80013380: the matrix's translation row (8000EDD4)
    for (int k = 0; k < 3; ++k) p.c[k] += m[3][k];
    if (p.flags & 1) continue;  // (no_collision parts don't count)
    const float plo[3] = {p.c[0] - p.ex, p.c[1] - p.ey, p.c[2] - p.ex};
    const float phi[3] = {p.c[0] + p.ex, p.c[1] + p.ey, p.c[2] + p.ex};
    for (int k = 0; k < 3; ++k) {
      if (n == 0 || plo[k] < lo[k]) lo[k] = plo[k];
      if (n == 0 || hi[k] < phi[k]) hi[k] = phi[k];
    }
    ++n;
  }
  if (n == 0) {
    // Part 0's box. (With no parts at all the original reads whatever the arena held there; the port: 0.)
    if (!o.parts.empty()) {
      const ObstaclePart& p = o.parts[0];
      lo[0] = p.c[0] - p.ex, lo[1] = p.c[1] - p.ey, lo[2] = p.c[2] - p.ex;
      hi[0] = p.c[0] + p.ex, hi[1] = p.c[1] + p.ey, hi[2] = p.c[2] + p.ex;
    }
  }
  float h[3];
  for (int k = 0; k < 3; ++k) o.c[k] = (lo[k] + hi[k]) * 0.5f, h[k] = hi[k] - o.c[k];
  float r = h[0];
  if (r < h[1]) r = h[1];
  if (r < h[2]) r = h[2];
  o.r = std::sqrt(r * r + r * r + r * r);  // (8000ECA4)
}

}  // namespace

std::vector<Obstacle>& Obstacles() { return g_list; }

void ObstaclesFree() {
  g_list.clear();
  g_chains = ObstacleChains{};
}

ObstacleChains& ObstacleChainState() { return g_chains; }

void ObstaclesConfigure(LevelWorld& w) {
  g_list.clear();
  const char* text = ConfigText();
  if (!text) return;
  // Blocks "obstacle_start" .. "obstacle_end": one whose end is missing, or with another start before its
  // end, is skipped (the search goes on after its start).
  static const char kStart[] = "obstacle_start", kEnd[] = "obstacle_end";
  const char* q = text;
  while (g_list.size() != 0x100) {
    const char* s = NuStrIStr(q, kStart);
    if (!s) break;
    const char* body = s + std::strlen(kStart);
    const char* next = NuStrIStr(body, kStart);
    const char* end = NuStrIStr(body, kEnd);
    if (!end || (next && next < end)) {
      q = body;
      continue;
    }
    const std::string block(body, end);  // (the original writes a 0 at the end, then restores it)
    Obstacle o;
    parse(w, block.c_str(), o);
    measure(o);
    // 800E3928(world, +0x38, 0, id) for each sound id other than -1: the level's sound users.
    for (std::int16_t id : o.sfx)
      if (id != -1) LevelSoundUserAdd(w, o.c, nullptr, id);
    g_list.push_back(std::move(o));
    q = end + std::strlen(kEnd);
  }
  if (trace()) {
    int i = 0;
    for (const Obstacle& o : g_list) {
      std::fprintf(stderr, "[obstacles] %d \"%s\" type %d flags %08X parts %d centre (%.3f %.3f %.3f) r %.3f range %.2f "
                   "chain %d,%d,%d sock %d cut %d\n", i++, o.name, o.type, o.flags, int(o.parts.size()), o.c[0], o.c[1],
                   o.c[2], o.r, o.range, o.chain[0], o.chain[1], o.chain[2], o.sock == 0xFF ? -1 : o.sock,
                   o.cut == 0xFF ? -1 : o.cut);
      for (const ObstaclePart& p : o.parts)
        std::fprintf(stderr, "[obstacles]    part %s flags %02X anim %s centre (%.3f %.3f %.3f) ext %.3f %.3f\n",
                     reinterpret_cast<const char*>(Rel(p.sp.inst + 0xB4)), p.flags, p.anim ? "yes" : "no", p.c[0],
                     p.c[1], p.c[2], p.ex, p.ey);
    }
  }
  std::fprintf(stderr, "[obstacles] %d obstacles, %d parts\n", static_cast<int>(g_list.size()), [] {
    int n = 0;
    for (const Obstacle& o : g_list) n += static_cast<int>(o.parts.size());
    return n;
  }());
}

void ObstaclesLockTargets(const LevelWorld&) {  // 801056B0
  // A door locked by an interface (type 1, flag 0x10) with a lock spline marks the obstacle whose centre is
  // nearest its first point (within 0.2 on each axis and a squared distance under 1.0) as its interface.
  constexpr float kBox = 0.2f;   // DAT_801A9B48
  constexpr float kDist = 1.0f;  // DAT_801A9B4C (squared distance, 8000CD08)
  for (std::size_t i = 0; i < g_list.size(); ++i) {
    const Obstacle& o = g_list[i];
    if (o.type != 1 || !(o.flags & 0x10) || !o.lock) continue;
    float pt[3];
    o.lock->point(0, pt);
    Obstacle* best = nullptr;
    double best_d = kDist;
    for (std::size_t j = 0; j < g_list.size(); ++j) {
      Obstacle& t = g_list[j];
      if (j == i) continue;
      if (!(pt[0] - kBox <= t.c[0] && t.c[0] <= pt[0] + kBox && pt[1] - kBox <= t.c[1] && t.c[1] <= pt[1] + kBox &&
            pt[2] - kBox <= t.c[2] && t.c[2] <= pt[2] + kBox))
        continue;
      const float dx = t.c[0] - pt[0], dy = t.c[1] - pt[1], dz = t.c[2] - pt[2];
      const double d = dx * dx + dy * dy + dz * dz;
      if (d < best_d) best = &t, best_d = d;
    }
    if (best) best->flags |= 0x10000000;
    if (trace())
      std::fprintf(stderr, "[obstacles] lock door %d \"%s\": spline %s (%.3f %.3f %.3f) -> %d\n", int(i), o.name,
                   o.lock->name, pt[0], pt[1], pt[2], best ? int(best - g_list.data()) : -1);
  }
}

void ObstaclesChainsReset() {  // 8010500C
  g_chains = ObstacleChains{};  // (two 0x40-byte memsets, 80155D54)
  for (Obstacle& o : g_list) {
    if (o.chain[0] == 0xFF) continue;
    // A chain's first link (b = 0) is shown and ready; the later links wait hidden (0x20000).
    const bool first = o.chain[1] == 0;
    if (first) o.flags &= ~0x20000u;
    else o.flags |= 0x20000u;
    for (ObstaclePart& p : o.parts)
      if (!(p.flags & 0x18)) NuSpecialSetVisible(p.sp, first ? 1 : 0);  // 80013200
    // The chain's length: the largest link + 1 (bytes signed in the original: chains below 0x40, links
    // below 0x7F).
    std::uint8_t& len = g_chains.len[static_cast<std::int8_t>(o.chain[0])];
    const int link = static_cast<std::int8_t>(o.chain[1]) + 1;
    if (int(len) < link) len = static_cast<std::uint8_t>(link);
  }
}

void ObstaclesLevelStart(const LevelWorld& w) {  // 80105884
  for (Obstacle& o : g_list) {
    for (ObstaclePart& p : o.parts) {
      if (p.flags & 0x18) continue;  // (trigger / anim_trigger parts)
      if (!p.anim) {
        // 80013350: the instance's +0x30 (its matrix's translation row).
        for (int k = 0; k < 3; ++k) p.pos[k] = p.sp.inst ? bef32(p.sp.inst + 0x30 + k * 4) : 0.0f;
        continue;
      }
      for (int k = 0; k < 3; ++k) p.pos[k] = p.anim->mtx[3][k];  // (record +0x30)
      if (o.type == 1) p.anim->flags &= ~0x18000000u;  // doors: not looping, not 0x08000000
      p.anim->flags &= ~0x80000000u;  // stopped: the obstacle's own update starts it
    }
    o.f88 = 3.0f;  // DAT_801A9B50
    if (o.type == 2) {
      // Gadgets: the room of the magnet spline's first point (0xFF when none).
      int room = -1;
      if (w.scene && o.magnet) {
        float pt[3];
        o.magnet->point(0, pt);
        room = NuPortalRoomOfPoint(w.scene->portals, pt);  // 8001E430
      }
      o.portal = static_cast<std::uint8_t>(room);
    }
  }
  ObstaclesChainsReset();
  if (trace()) {
    int i = 0;
    for (const Obstacle& o : g_list) {
      if (o.flags & 0x10000000) std::fprintf(stderr, "[obstacles] level start: %d \"%s\" is a lock interface\n", i, o.name);
      if (o.type == 2 && o.magnet) {
        float pt[3];
        o.magnet->point(0, pt);
        std::fprintf(stderr, "[obstacles] level start: %d \"%s\" magnet %s (%.3f %.3f %.3f) portal %d (%d rooms)\n", i,
                     o.name, o.magnet->name, pt[0], pt[1], pt[2], o.portal, w.scene ? w.scene->portals.room_count : 0);
      } else if (o.type == 2) {
        std::fprintf(stderr, "[obstacles] level start: %d \"%s\" portal %d\n", i, o.name, o.portal);
      }
      if (o.flags & 0x20000) std::fprintf(stderr, "[obstacles] level start: %d \"%s\" waits in chain %d\n", i, o.name, o.chain[0]);
      ++i;
    }
    for (int c = 0; c < 0x40; ++c)
      if (g_chains.len[c]) std::fprintf(stderr, "[obstacles] chain %d: %d links\n", c, g_chains.len[c]);
  }
}

// ---- Doors (801070BC and its callees) ----
namespace {

// 8006DCD4 (a sound by name at a point) / 8006DE5C (by id).
void play_sound(const char* name, int id, const float* at) {
  if (name) SfxPlayName(name, at);
  else SfxPlayId(id, at);
}

// The instance animation's own length (scene +0x50[record +0x5C]: the format-2 animation's first float).
float anim_end(const NuSpecial& sp, const NuInstAnim& a) {
  const NuGScn* s = sp.scene;
  if (!s || std::size_t(a.anim) >= s->anims.size() || !s->anims[std::size_t(a.anim)]) return 0.0f;
  return bef32(s->anims[std::size_t(a.anim)]);
}

// The level-0x14 doors (803EAE44 / 803EAE48 / 803EAE4C: Map_E's three obstacles, found by its start 800C7DB4, not
// ported; Maul_B's 800BDF60 fills the same slots with its own doors on its level): null, so the level-0x14 branch
// below never matches.
Obstacle* g_level_doors[3] = {};
bool is_level_door(const Obstacle& o) {
  for (Obstacle* d : g_level_doors)
    if (d == &o) return true;
  return false;
}

}  // namespace

void ObstacleCameraTrigger(const LevelWorld& w, Obstacle& o) {  // 80106128
  if (!o.camera || !(0.0f < o.cam_end - o.cam_start)) return;  // (DAT_801A9B60)
  if (o.cam_start == 0.0f && o.blend_in == 0.0f) GameCameraReset(w);  // 800AFF58(803E0118)
  // The first cam_follow part (flag 0x20) gives the camera a point to watch.
  int follow = -1;
  for (std::size_t i = 0; i < o.parts.size(); ++i)
    if (o.parts[i].flags & 0x20) {
      follow = static_cast<int>(i);
      break;
    }
  // 800B0120(start, end, blend in, blend out, spline, 1) / 800B01C4(..., spline point 0, the part's position
  // (80013380), 1, 1).
  if (follow < 0) GameCameraSpline(o.cam_start, o.cam_end, o.blend_in, o.blend_out, o.camera, 1);
  else GameCameraScriptedSpecial(o.cam_start, o.cam_end, o.blend_in, o.blend_out, o.camera, &o.parts[follow].sp, 1);
}

void ObstacleStart(Obstacle& o, Creature* c) {  // 8010624C
  o.b1F = 1;
  for (ObstaclePart& p : o.parts) {
    if (p.flags & 0x18) continue;  // (trigger / anim_trigger parts)
    NuSpecialSetTranslation(p.sp, p.pos);  // 80013380 = +0x10
    // 800BA1E8: the special exists and has an animation record -> it plays (+0x50 | 0x80000000), state 1.
    if (NuSpecialExists(&p.sp))
      if (NuInstAnim* a = NuSpecialAnim(p.sp)) {
        a->flags |= 0x80000000u;
        p.state = 1;
      }
    // 8006DE5C(+0x24 / +0x26, +0x38): the start sounds, once per part (+0x24 neither -1 nor -2).
    if (o.sfx[0] != -1 && o.sfx[0] != -2) play_sound(nullptr, o.sfx[0], o.c);
    if (o.sfx[1] != -1) play_sound(nullptr, o.sfx[1], o.c);
  }
  if (const LevelWorld* w = CurrentWorld()) ObstacleCameraTrigger(*w, o);
  if (trace())
    std::fprintf(stderr, "[obstacles] %s started by %s %d\n", o.name, c ? "type" : "none", c ? c->type : -1);
  if (!c) return;
  // Without an AI record (+0xEEC; every creature in the port has one) the camera shakes (800AFFD8(0.5, 803E0118, 0,
  // 0)); a door rumbles the AI pad (800ABFCC(0.5)); else 800D4E70 = 800ABFCC(1.0) + 800AC020(0.5) (DAT_801A5240 /
  // DAT_801A5244).
  if (o.type == 1) {
    CreatureRumble(c, 0.5f);  // DAT_801A9B64
  } else {
    CreatureRumble(c, 1.0f);
    CreatureRumbleSustain(c, 0.5f);
  }
}

void ObstacleOpen(const LevelWorld& w, float delay, Obstacle* o, int camera, int keep) {  // 80106A30
  if (!o || (o->flags & 8)) return;  // (locked: nothing)
  if (delay <= 0.0f) {  // DAT_801A9BA4
    bool started = false;
    for (ObstaclePart& p : o->parts) {
      if (p.flags & 0x18) continue;
      NuInstAnim* a = p.anim;
      if (!a) continue;
      if ((a->flags & 0x80000000u) || 1.0f < a->time) {  // DAT_801A9BA8
        // Already moving or open: only dooranim_waitoff (0x800) turns a part forward again before its end.
        if (!(o->flags & 0x800) || anim_end(p.sp, *a) <= a->time) continue;
        a->rate = a->rate0;
      } else {
        started = true;
        a->rate = a->rate0;
      }
      a->flags |= 0x80000000u;
    }
    if (started && !(o->flags & 0x80)) {
      const int id = o->sfx[0];
      if (id != -2) {
        if (id != -1) play_sound(nullptr, id, o->c);
        else if (o->flags & 0x10000000) play_sound("DPanelAct", -1, o->c);
        else if (!(o->flags & 0x40) || 0.25f <= o->range) play_sound("DoorOpen", -1, o->c);  // DAT_801A9BAC
        else play_sound("SwPPad", -1, o->c);
      }
      if (o->sfx[1] != -1) play_sound(nullptr, o->sfx[1], o->c);
    }
    const std::uint32_t f = o->flags;
    o->flags = f | 0x80;
    if (keep || (f & 0x100)) o->flags = f | 0xA0;  // (stay_open: 0x20, the update leaves it open)
    o->f90 = o->close_delay;
  } else {
    o->f8C = delay;
  }
  if (camera) ObstacleCameraTrigger(w, *o);  // 80106128
}

void ObstacleClose(Obstacle* o, float dt) {  // 80106CD8
  if (!o) return;
  if ((o->flags & 0x1000) && 0.0f < o->f90) {  // (open: waits door_close_delay; DAT_801A9BC8)
    o->f90 -= dt;
    return;
  }
  bool started = false;
  o->flags = (o->flags & ~0x80u) & ~0x1020u;
  for (ObstaclePart& p : o->parts) {
    if (p.flags & 0x18) continue;
    NuInstAnim* a = p.anim;
    if (!a) continue;
    if ((a->flags & 0x80000000u) || a->time <= 1.0f) {  // DAT_801A9BCC
      if (!(o->flags & 0x800) || a->time <= 1.0f) continue;
    } else {
      started = true;
    }
    a->rate = -a->rate0;
    a->flags |= 0x80000000u;
  }
  // (The original tests 0x80 after clearing it: always passes.)
  if (started && !(o->flags & 0x80)) {
    const int id = o->sfx[2];
    if (id != -2) {
      if (id != -1) play_sound(nullptr, id, o->c);
      else if (o->flags & 0x10000000) play_sound("DPanelDis", -1, o->c);
      else if (!(o->flags & 0x40) || 0.25f <= o->range) play_sound("DoorClose", -1, o->c);  // DAT_801A9BD0
    }
  }
}

Obstacle* ObstacleReset(Obstacle* o) {  // 80105DEC (by record; the by-name lookup 80007DA4 is ObstacleFind)
  if (!o) return nullptr;
  o->flags &= ~0x20u;
  o->b23 = 0;
  o->f90 = 0.0f;  // DAT_801A9B58
  o->opener = nullptr;
  o->b1F = 0, o->b20 = 0;
  for (ObstaclePart& p : o->parts) {
    if (p.flags & 0x18) continue;
    // A part held by the force (world +0x58C: a record with the same special, of type 0x19 / 0x1A) is left
    // as it is.
    {
      const int f = ForceFindSpecial(p.sp);
      if (f >= 0) {
        const int t = ForceTable()[std::size_t(ForceObjects()[std::size_t(f)].entry)].type;
        if (t == 0x19 || t == 0x1A) continue;
      }
    }
    // 800BA244: the animation stopped at its start (+0x4C = 1.0, DAT_801A1A08), then evaluated there.
    if (NuSpecialExists(&p.sp) && p.anim) {
      NuInstAnim& a = *p.anim;
      a.time = 1.0f;
      a.flags &= 0x7FFFFFFFu;
      const NuGScn* s = p.sp.scene;
      const std::uint8_t* anim = std::size_t(a.anim) < s->anims.size() ? s->anims[std::size_t(a.anim)] : nullptr;
      if (anim) {
        NuAnimTime at;
        NuAnimTimeOf(1.0f, anim, at);  // 80016944(DAT_801A9B5C)
        if (const std::uint8_t* node = NuAnimFirstNode(anim, at)) NuAnimNodeMatrix(node, at, a.out);  // 80018558
        a.last = 1.0f;
        std::memcpy(a.mtx, a.out, sizeof a.mtx);
        for (int k = 0; k < 3; ++k) a.mtx[3][k] += bef32(p.sp.inst + 0x30 + k * 4);  // (800133E4: the instance)
      }
    }
    p.state = 0;
  }
  if (TerrainActive())  // world +0x1C4
    for (ObstaclePart& p : o->parts) {
      p.platform = NuSpecialExists(&p.sp) ? static_cast<std::int16_t>(NuSpecialPlatform(p.sp)) : -1;  // 800135B0
      if (trace() && (p.flags & 0x40))
        std::fprintf(stderr, "[obstacles] %s: shove part %d platform %d\n", o->name,
                     static_cast<int>(&p - o->parts.data()), p.platform);
    }
  return o;
}

// 80106EE8: all_players doors (0x800000) open when every player is near and close when every player is far.
void ObstacleAllPlayers(const LevelWorld& w, Obstacle& o, float dt) {
  float r = o.range;
  if (r <= 0.0f) r = o.r;  // DAT_801A9BD4
  const float hi = r + r * 0.1f, lo = r - r * 0.1f;  // DAT_801A9BD8
  bool close = false, open = false;
  int inside = 0, outside = 0, n = 0;
  const int ter = static_cast<std::int8_t>(o.ter_type);
  for (int i = 0; i < CreatureCount(); ++i) {
    const Creature& c = *CreatureAt(i);
    if (!(c.f20c & 0x80000000u) || c.player == -1 || !(c.f105c & 1)) continue;
    ++n;
    if ((o.flags & 0x40) && c.grounded == 0 && c.ai.x7cb != 1) {
      close = true;
      break;
    }
    if (ter == -1) {
      const float dx = c.pos[0] - o.c[0], dy = c.pos[1] - o.c[1], dz = c.pos[2] - o.c[2];
      const double d = dx * dx + dy * dy + dz * dz;  // 8000CD08
      if (lo * lo <= d) {
        if (hi * hi < d) ++outside;
      } else {
        ++inside;
      }
    } else if (c.contact == 0 || CreatureContactType(c) != ter) {
      close = true;
      break;
    }
  }
  if (!close) {
    if (inside == n) open = true;
    else if (outside == n) close = true;
  }
  if (open) ObstacleOpen(w, 0.0f, &o, 1, 0);
  else if (close) ObstacleClose(&o, dt);
}

namespace {

// The camera record 803E0118: +0x174 its mode (byte, -1 none), +0xDC its position.
int camera_mode() { return gc::load<std::int8_t>(0x803E028Cu); }
void camera_pos(float out[3]) {
  for (int k = 0; k < 3; ++k) out[k] = gc::load<float>(0x803E01F4u + k * 4);
}

// The part of 801070BC that picks who opens a door and opens or closes it (from LAB_80107240's f8C test).
void door_near(const LevelWorld& w, Obstacle& o, float dt, const Creature*& who, bool& level_door_opened) {
  const float* cand = nullptr;
  float cam[3];
  double best;
  if (camera_mode() == -1 || o.parts.empty() || (o.flags & 0x2000040)) {
    best = 100000000.0;  // DAT_801A9BE0
  } else {
    // A camera in a mode counts as a creature: doors open ahead of it.
    camera_pos(cam);
    cand = cam;
    const float dx = cam[0] - o.c[0], dy = cam[1] - o.c[1], dz = cam[2] - o.c[2];
    best = dx * dx + dy * dy + dz * dz;  // 8000CD08
  }
  bool found = false;
  const int ter = static_cast<std::int8_t>(o.ter_type);
  for (int i = 0; i < CreatureCount(); ++i) {
    const Creature& c = *CreatureAt(i);
    if (!(c.f20c & 0x80000000u) || !(c.f105c & 1)) continue;
    const std::uint32_t f = o.flags;
    bool ok = false;
    if (!(f & 0x40)) {
      ok = (!(f & 0x80000) || c.player != -1) &&                        // players_only
           (!(f & 0x200000) || c.player == 0 || c.player == 1) &&        // players_1_and_2_only
           (!(f & 0x100000) || (c.player != -1 && (c.f20c & 0x1000000))); // active_players_only
    } else if (c.grounded == 0 && c.ai.x7cb != 1) {
      // check_ground and off the floor: only on one of the door's platforms.
      for (const ObstaclePart& p : o.parts)
        if (!(p.flags & 0x18) && p.platform != -1 && c.platform == p.platform) {
          ok = true;
          break;
        }
    } else {
      ok = true;
    }
    if (!ok) continue;
    // door_become_normal (0x4000000) without locked lets anyone through; else droid (0x200) / protocol (0x400)
    // doors want the character flags 0x10 / 0x20.
    const std::uint32_t cf = c.chr ? c.chr->flags() : 0;
    if (!((f & 0x4000008) == 0x4000000 || ((!(f & 0x400) || (cf & 0x20)) && (!(f & 0x200) || (cf & 0x10)))))
      continue;
    if (ter == -1) {
      if (!o.parts.empty()) {
        const float dy = o.c[1] - c.foot[1], dx = o.c[0] - c.foot[0], dz = o.c[2] - c.foot[2];
        const double d = dz * dz + dx * dx + dy * dy;
        if (d < best) cand = c.pos, found = true, who = &c, best = d;
      }
    } else if ((c.contact != 0 && CreatureContactType(c) == ter) || (c.grounded != 0 && c.ai.x7e7 == ter)) {
      found = true;
      who = &c;
      break;
    }
  }
  if (ter != -1) {
    if (found) {
      o.opener = who;
      ObstacleOpen(w, 0.0f, &o, 1, 0);
    } else {
      ObstacleClose(&o, dt);
    }
    return;
  }
  if (!cand) {
    ObstacleClose(&o, dt);
    return;
  }
  float r = o.range;
  if (r <= 0.0f) r = o.r;
  const float hi = r + r * 0.1f, lo = r - r * 0.1f;  // DAT_801A9BE4
  if (w.level == 0x14 && (gc::load<std::int32_t>(0x8040AFA8u) != 0 || level_door_opened) && is_level_door(o))
    best = 1000000.0;  // DAT_801A9BE8
  if (lo * lo <= best) {
    if (hi * hi < best) ObstacleClose(&o, dt);  // (between: as it is)
  } else {
    o.opener = who;
    ObstacleOpen(w, 0.0f, &o, 1, 0);
    if (w.level == 0x14 && is_level_door(o)) level_door_opened = true;
  }
}

}  // namespace

void ObstaclesPushers(const LevelWorld&) {  // 8010682C
  // Test hook (not in the original): LSW_OBSTACLE_RESET=<name> resets that obstacle (80105DEC) on the first frame,
  // so its part platforms are set (the original sets them only in a reset).
  static const char* reset_name = std::getenv("LSW_OBSTACLE_RESET");
  static const LevelWorld* reset_done = nullptr;
  if (reset_name && reset_done != CurrentWorld()) {
    reset_done = CurrentWorld();
    for (Obstacle& o : g_list)
      if (NuStrICmp(o.name, reset_name) == 0) {
        ObstacleReset(&o);
        std::fprintf(stderr, "[obstacles] test: %s reset\n", o.name);
      }
  }
  // The per-obstacle "sound started" words: memset(local, 0, 0xFF) clears only the first 63 of 257, the rest is
  // whatever lies on the stack. STAND-IN: all 0 (it only gates the animating sound of obstacles past index 62).
  std::vector<int> started(g_list.size(), 0);
  for (std::size_t i = 0; i < g_list.size(); ++i) {
    Obstacle& o = g_list[i];
    if (o.flags & 0x20000) continue;  // waiting in its chain
    if (o.b1F != 0) {
      // Parts in state 1 (set only by 8010624C ObstacleStart: from 800BC4FC, 80106398, 80108DB4) count; those whose animation
      // has stopped go to state 2 and +0x20 + 1. All counted ones done: +0x1F = 2, sound +0x28.
      unsigned counted = 0;
      for (ObstaclePart& p : o.parts)
        if (!(p.flags & 0x18) && p.state == 1) {
          ++counted;
          if (!(p.anim->flags & 0x80000000u)) {  // (+0x0C read without a null test)
            p.state = 2;
            ++o.b20;
          }
        }
      if (o.b20 == counted && o.b1F != 2) {
        o.b1F = 2;
        if (o.sfx[2] != -1 && o.sfx[2] != -2) play_sound(nullptr, o.sfx[2], o.c);  // 8006DE5C (+0x28)
        if (trace()) std::fprintf(stderr, "[obstacles] %s done (%u parts)\n", o.name, counted);
      }
    }
    bool playing = false;
    for (ObstaclePart& p : o.parts) {
      if ((p.flags & 0x18) || !p.anim || !(p.anim->flags & 0x80000000u)) continue;
      playing = true;
      if (p.platform != -1 && (p.flags & 0x40)) {
        PushersAdd(p.sp, p.platform);  // 8010439C
        if (trace() && !p.traced) {
          p.traced = true;
          std::fprintf(stderr, "[obstacles] %s: part %d pushes (platform %d)\n", o.name,
                       static_cast<int>(&p - o.parts.data()), p.platform);
        }
      }
    }
    if (playing && started[i] == 0) {
      started[i] = 1;
      if (o.sfx[4] != -1 && !(o.flags & 0x8000000)) {
        o.flags |= 0x8000000;
        play_sound(nullptr, o.sfx[4], o.c);  // 8006DE5C (+0x2C)
      }
    }
  }
}

void ObstaclesUpdateDoors(const LevelWorld& w, float dt) {  // 801070BC
  const Creature* who = nullptr;  // (iVar13: kept from one door to the next, as in the original)
  bool level_door_opened = false;
  for (Obstacle& o : g_list) {
    if (o.type != 1 || (o.flags & 0x20000)) continue;  // (doors, not waiting in a chain)
    o.opener = nullptr;
    // The parts' instances get +0xB8 bit 0x80 while any part animates.
    bool flagged = false, playing = false;
    for (ObstaclePart& p : o.parts) {
      if (p.flags & 0x18) continue;
      if (NuSpecialMoving(p.sp)) flagged = true;
      if (p.anim && (p.anim->flags & 0x80000000u)) playing = true;
    }
    if (playing != flagged)
      for (ObstaclePart& p : o.parts)
        if (!(p.flags & 0x18)) NuSpecialSetMoving(p.sp, playing);
    bool state = true;  // (LAB_8010768C)
    if ((o.flags & 0x401000) == 0x401000) {  // relock and open: locked again
      ObstacleReset(&o);
      o.flags = (o.flags & 0xFFFFEF5Fu) | 0x2008;
    } else if (o.range == 0.0f) {
      if (o.flags & 0x1000) ObstacleClose(&o, dt);
      state = false;  // (straight to the state below)
    }
    if (state) {
      if (!(o.flags & 0x20)) {  // (stay_open once opened: left alone)
        if (o.flags & 8) {      // locked
          ObstacleClose(&o, dt);
          continue;
        }
        if (0.0f < o.f8C) {  // an open delayed by 80106A30
          o.f8C -= dt;
          if (o.f8C <= 0.0f) ObstacleOpen(w, o.f8C, &o, 0, 0);
          continue;
        }
        if (o.flags & 0x800000) ObstacleAllPlayers(w, o, dt);  // all_players
        else door_near(w, o, dt, who, level_door_opened);
      }
    }
    // The state: nothing while a part plays; else 0x1000 (open: the last animated part past its start) or 0x2000.
    std::uint32_t bits = 0;
    bool moving = false;
    for (const ObstaclePart& p : o.parts) {
      if ((p.flags & 0x18) || !p.anim) continue;
      if (p.anim->flags & 0x80000000u) {
        moving = true;
        break;
      }
      bits = p.anim->time <= 1.0f ? 0x2000u : 0x1000u;  // DAT_801A9BEC
    }
    if (!moving) o.flags |= bits;
  }
  if (trace()) {  // (not in the original) a line whenever a door's state bits change
    static int frame = 0;
    static std::vector<std::uint32_t> last;
    last.resize(g_list.size(), 0);
    int i = 0;
    for (const Obstacle& o : g_list) {
      const std::uint32_t st = o.flags & 0x30A0u;
      if (o.type == 1 && st != last[i])
        std::fprintf(stderr, "[obstacles] frame %d door %d \"%s\" flags %08X%s\n", frame, i, o.name, o.flags,
                     o.opener ? (o.opener->player >= 0 ? " (by a player)" : " (by a creature)") : "");
      last[i++] = st;
    }
    ++frame;
  }
}


// ---- Door triggers (config.c 80118478, obstacle.c 80107828) and the unlock cheat (80107740) ----
namespace {

// World +0x248 / +0x24C: the door triggers, records of 0x14 + 4 x count bytes (+0x04 their size).
struct DoorTrigger {
  int door = -1;               // +0x00: the door (door=": an obstacle by name, 80108E6C)
  std::uint8_t flags = 0;      // +0x07: 1 = no_finish
  std::uint8_t freeplay = 0;   // +0x08: freeplay_count= (only read in free play)
  int force[2] = {-1, -1};     // +0x0C / +0x10: force_name=" (8012724C: force objects; -1 = null)
  std::vector<int> triggers;   // +0x14..: trigger=" obstacles (+0x06 the count)
};
std::vector<DoorTrigger> g_triggers;

// DAT_804091F8: free play (toggled by the debug menu 800B14B8 case 5, set by the free-play select 800DFC04).

int obstacle_index(const char* name) { return ObstacleIndex(name); }

}  // namespace

int DoorTriggerFind(const char* door_name) {  // 80109128
  for (std::size_t i = 0; i < g_triggers.size(); ++i) {
    const int d = g_triggers[i].door;
    if (d >= 0 && std::size_t(d) < g_list.size() && NuStrICmp(door_name, g_list[std::size_t(d)].name) == 0)
      return int(i);
  }
  return -1;
}

void DoorTriggerReset(const char* door_name, float dt) {  // 801091AC
  const int t = DoorTriggerFind(door_name);
  if (t < 0) return;
  const DoorTrigger& r = g_triggers[std::size_t(t)];
  Obstacle& d = g_list[std::size_t(r.door)];
  d.flags = (d.flags & ~0x20u) | 8u;
  ObstacleClose(&d, dt);  // 80106CD8 (f1: the caller's frame time)
  for (int k : r.triggers)
    if (k >= 0 && std::size_t(k) < g_list.size()) g_list[std::size_t(k)].flags &= ~0x20u;
}

int DoorTriggerDoor(int t) {
  return t < 0 || std::size_t(t) >= g_triggers.size() ? -1 : g_triggers[std::size_t(t)].door;
}

const std::vector<int>* DoorTriggerPads(int t) {
  return t < 0 || std::size_t(t) >= g_triggers.size() ? nullptr : &g_triggers[std::size_t(t)].triggers;
}

bool DoorTriggerOpenedBy(int t, const Creature* a, const Creature* b) {  // 80136DA8 / 80136E04's loop
  if (t < 0 || std::size_t(t) >= g_triggers.size()) return false;
  for (int k : g_triggers[std::size_t(t)].triggers) {
    if (k < 0 || std::size_t(k) >= g_list.size()) continue;
    const Creature* o = g_list[std::size_t(k)].opener;
    if (o == a || (b && o == b)) return true;
  }
  return false;
}

void ObstaclesDoorTriggersConfigure(const LevelWorld& w) {  // 80118478
  g_triggers.clear();
  const char* text = ConfigText();
  if (!text || !w.scene) return;  // (world +0x1C0: the level scene)
  static const char kStart[] = "doortrigger_start", kEnd[] = "doortrigger_end";
  const char* q = text;
  for (;;) {
    const char* s = NuStrIStr(q, kStart);
    if (!s) break;
    const char* body = s + std::strlen(kStart);
    const char* next = NuStrIStr(body, kStart);
    const char* end = NuStrIStr(body, kEnd);
    if (!end || (next && next < end)) {
      q = body;
      continue;
    }
    q = end + std::strlen(kEnd);
    const std::string block(body, end);  // (the original writes a 0 at the end, then restores it)
    const char* b = block.c_str();
    char name[0x40];
    const char* d = NuStrIStr(b, "door=\"");
    if (!d || read_name(d + 6, name, 0x1E, false) <= 0) continue;
    DoorTrigger t;
    t.door = obstacle_index(name);
    if (t.door < 0) continue;  // (no record)
    // trigger=" names, in order; unknown names are skipped. (An empty name: the original searches again from
    // the same match, forever; the port moves on.)
    for (const char* p = b; (p = NuStrIStr(p, "trigger=\"")) != nullptr;) {
      p += 9;
      const int n = read_name(p, name, 0x1E, false);
      if (n < 1) continue;
      const int i = obstacle_index(name);
      if (i >= 0) t.triggers.push_back(i);
      p += n + 1;
    }
    // Up to two force_name=" objects (8012724C; unknown names stay null, which the update treats as ready).
    int nforce = 0;
    for (const char* p = b; (p = NuStrIStr(p, "force_name=\"")) != nullptr;) {
      p += 12;
      const int n = read_name(p, name, 0x1E, false);
      if (n < 1) continue;
      if (nforce < 2) t.force[nforce++] = ForceFind(name);
      p += n + 1;
    }
    if (NuStrIStr(b, "no_finish")) t.flags |= 1;
    if (GameFreePlay()) {
      // freeplay_count=N: triggers from N on are hidden and dropped (DAT_80409930 = the key's position).
      if (const char* f = NuStrIStr(b, "freeplay_count=")) {
        int v = 0;
        if (read_int(f + 15, v)) {
          t.freeplay = static_cast<std::uint8_t>(v);
          for (std::size_t k = t.freeplay; k < t.triggers.size(); ++k)
            for (ObstaclePart& p : g_list[std::size_t(t.triggers[k])].parts) NuSpecialSetVisible(p.sp, 0);  // 80013200
          if (t.freeplay < t.triggers.size()) t.triggers.resize(t.freeplay);
        }
      }
    }
    g_triggers.push_back(std::move(t));
  }
  if (trace())
    for (const DoorTrigger& t : g_triggers) {
      std::fprintf(stderr, "[obstacles] door trigger \"%s\"%s:", g_list[std::size_t(t.door)].name,
                   (t.flags & 1) ? " no_finish" : "");
      for (int i : t.triggers) std::fprintf(stderr, " \"%s\"", g_list[std::size_t(i)].name);
      for (int f : t.force)
        if (f >= 0) std::fprintf(stderr, " force \"%s\"", ForceObjects()[std::size_t(f)].name);
      std::fprintf(stderr, "\n");
    }
  if (!g_triggers.empty())
    std::fprintf(stderr, "[obstacles] %d door triggers\n", static_cast<int>(g_triggers.size()));
}

void ObstaclesUpdateDoorTriggers(const LevelWorld& w, float dt) {  // 80107828
  for (const DoorTrigger& t : g_triggers) {
    Obstacle& door = g_list[std::size_t(t.door)];
    if (door.flags & 0x20) continue;  // (finished: kept open)
    for (int i : t.triggers) {
      float& v = g_list[std::size_t(i)].fA4;
      v -= dt;
      if (v < 0.0f) v = 0.0f;  // DAT_801A9BF4
    }
    // Every trigger opening (0x80: a pad pressed); in free play with freeplay_count, at least that many.
    bool ready;
    if (GameFreePlay() && t.freeplay) {
      int n = 0;
      for (int i : t.triggers) n += (g_list[std::size_t(i)].flags & 0x80) ? 1 : 0;
      ready = t.freeplay <= n;
    } else {
      ready = true;
      for (int i : t.triggers)
        if (!(g_list[std::size_t(i)].flags & 0x80)) ready = false;
    }
    if (!ready) continue;
    // The force objects must be done (+0x20 bit 0; null ones pass). Players using the Force is not ported, so
    // a trigger with force objects waits.
    bool forced = true;
    for (int f : t.force)
      if (f >= 0 && !(ForceObjects()[std::size_t(f)].flags & 1)) forced = false;
    if (!forced) continue;
    if (door.flags & 8) door.flags ^= 8;  // unlocked
    if (!(t.flags & 1)) door.flags |= 0x20;
    ObstacleOpen(w, 0.0f, &door, 1, 0);
    if (!(t.flags & 1))
      for (int i : t.triggers) {
        Obstacle& o = g_list[std::size_t(i)];
        o.flags |= 0x20;  // (the pads stay down)
        ObstacleOpen(w, 0.0f, &o, 1, 0);
      }
    if (trace())
      std::fprintf(stderr, "[obstacles] door trigger: \"%s\" opens (%d triggers)\n", door.name,
                   static_cast<int>(t.triggers.size()));
  }
}

void ObstaclesUnlockAll() {  // 80107740 (debug menu 800B14B8, entry 4, not on level 0x7B)
  for (Obstacle& o : g_list) {
    if (o.type != 1 || !(o.flags & 8)) continue;
    if (o.flags & 0x4000000) {  // door_become_normal: just unlocked
      o.flags &= ~8u;
      continue;
    }
    for (ObstaclePart& p : o.parts)
      if (!(p.flags & 0x18) && p.anim) {
        p.anim->flags |= 0x80000000u;
        p.anim->time = 3.4028235e38f;  // DAT_801A9BF0 (FLT_MAX: straight to the end)
      }
    o.flags |= 0xA8;
  }
}


// ---- Gadgets (80107DA4, 80107A6C) and chain steps (801052F0, 80105194) ----
namespace {

// DAT_8040B10C: an obstacle the gadget update skips (PodRace_C's avalanche, set by 800B4DF0's level switch; the
// original keeps the record's address, the port its index), -1 none.
int g_skip_gadget = -1;

// 801093A4(world, o): the plain parts' (not trigger / anim_trigger) force records (the record holding the same
// special, 80013890) made usable again (8011FB44).
void release_parts(const Obstacle& o) {
  for (const ObstaclePart& p : o.parts)
    if (!(p.flags & 0x18))
      if (const int f = ForceFindSpecial(p.sp); f >= 0) ForceRelease(f);
}

// The sock a player stands in (creature +0x601) and how long (+0x62C): the player's sock record (+0x600).
bool player_sock(int player, int& sock, float& time) {
  const std::uint32_t rec = SockTrackOf(player).rec;
  if (!rec) return false;
  sock = gc::load<std::uint8_t>(rec + 1);
  time = gc::load<float>(rec + 0x2C);
  return true;
}

}  // namespace

void GadgetStart(const LevelWorld& w, Obstacle& o, int automatic) {  // 80107A6C
  if (o.b23 == 0 && 0.0f < o.start_wait) {  // DAT_801A9BF8: start_wait= delays it (+0x8C)
    o.f8C = o.start_wait;
    o.b23 = 1;
    return;
  }
  o.b23 = 1;
  for (ObstaclePart& p : o.parts) {
    if (!(p.flags & 8)) {
      if (p.anim) {
        if (!automatic || !(p.flags & 4)) p.anim->flags |= 0x80000000u;  // (auto_start: not the "stop" parts)
        p.anim->rate = p.anim->rate0;
      }
    } else if (trace() && (o.flags & 0x1000000) && (!NuSpecialExists(&p.sp) || p.force < 0)) {
      std::fprintf(stderr, "[obstacles] gadget \"%s\" force_complete: part special %s, force object %d\n", o.name,
                   NuSpecialExists(&p.sp) ? "found" : "missing", p.force);
    } else if (NuSpecialExists(&p.sp) && (o.flags & 0x1000000)) {
      // force_complete: the part's force object (+0x04; none: 801268CC returns) completed (801268CC): done
      // (+0x20 0x100, 0x1000 off), its user let go (AI +0x620 = 0, 80103590(c, 0)); a type 8 record: its whole group.
      const unsigned before = p.force >= 0 ? ForceObjects()[std::size_t(p.force)].flags : 0u;
      ForceComplete(p.force);
      if (trace() && p.force >= 0)
        std::fprintf(stderr, "[obstacles] gadget \"%s\" completes force object %d (flags %04X -> %04X)\n", o.name,
                     p.force, before, unsigned(ForceObjects()[std::size_t(p.force)].flags));
    }
  }
  if (o.cut != 0xFF) {
    if (o.cut == 0x33) gc::store<std::uint32_t>(0x8040B18Cu, 1);  // DAT_8040B18C
    else MinicutRequest(o.cut);  // 8011E9C4 (DAT_80409940 = cut when world +0x5EC[cut] != -1)
  }
  ObstacleCameraTrigger(w, o);  // 80106128
  if (trace()) std::fprintf(stderr, "[obstacles] gadget \"%s\" starts%s (obstacle %d, flags %08X, %d parts)\n", o.name, automatic ? " (auto_start)" : "",
                            int(&o - g_list.data()), unsigned(o.flags), int(o.parts.size()));
  if (1u < std::uint16_t(o.sfx[0] + 2)) play_sound(nullptr, o.sfx[0], o.c);  // (not -1 / -2)
  if (o.sfx[1] != -1) play_sound(nullptr, o.sfx[1], o.c);
  if (o.magnet) o.w10 = o.w14 = 0;  // (the creatures the magnet has hit, by creature index)
}

void ObstaclesUpdateGadgets(const LevelWorld& w, float dt) {  // 80107DA4
  for (Obstacle& o : g_list) {
    if (int(&o - g_list.data()) == g_skip_gadget || o.type != 2 || (o.flags & 0x20000)) continue;  // (gadgets, not waiting)
    // LSW_GADGET_START=<name> or #<index> (not in the original): that gadget started once and held on (its trigger parts never
    // stop it: they are still at rest).
    static const char* test_start = std::getenv("LSW_GADGET_START");
    static int test_held = -1;
    if (test_start && o.b23 == 0 &&
        (test_start[0] == '#' ? std::atoi(test_start + 1) == int(&o - g_list.data()) : std::strcmp(o.name, test_start) == 0)) {
      GadgetStart(w, o, 0);
      test_start = nullptr;
      test_held = int(&o - g_list.data());
    }
    if (int(&o - g_list.data()) == test_held) goto active;
    if (0.0f < o.f8C) {  // a delayed start (DAT_801A9C3C)
      o.f8C -= dt;
      if (o.f8C <= 0.0f) GadgetStart(w, o, 0);
    } else if (o.flags & 0x40000) {  // auto_start
      if (o.b23 == 0) GadgetStart(w, o, 1);
    } else if (o.sock == 0xFF) {
      // Triggered by its trigger parts: every anim_trigger part's animation at its end (or, once active, back
      // at its start), and every trigger part's force object done.
      int triggers = 0, ready = 0;
      int plain = static_cast<int>(o.parts.size()), plain_done = 0;
      for (ObstaclePart& p : o.parts) {
        if ((p.flags & 0x10) && p.anim) {
          ++triggers;
          const NuInstAnim& a = *p.anim;
          const bool playing = (a.flags & 0x80000000u) != 0;
          if (o.b23 == 0) {
            if (!playing && 1.0f < a.time && anim_end(p.sp, a) <= a.time) ++ready;  // DAT_801A9C40
          } else if (!playing && a.time <= 1.0f) {
            ++ready;
          }
        }
        if ((p.flags & 8) && p.force >= 0) {  // the part's force object (+0x04, 80105A04)
          ++triggers;
          const ForceObj& f = ForceObjects()[std::size_t(p.force)];
          const NuInstAnim* a = NuSpecialAnim(f.sp);
          if (o.b23 == 0) {
            if (!a) {
              if (f.flags & 0x101) ++ready;
            } else if (!(a->flags & 0x80000000u) && 1.0f < a->time && (f.flags & 0x101)) {
              ++ready;
            } else if (anim_end(f.sp, *a) - 1.0f <= a->time && (f.flags & 2) &&
                       (ForceTable()[std::size_t(f.entry)].bits14 & 0x100000)) {
              ++ready;
            } else if ((o.flags & 0x8000) && (a->flags & 0x80000000u)) {
              ++ready;
            }
          } else if (!a ? (f.flags & 0x100) != 0 : (!(a->flags & 0x80000000u) && a->time <= 1.0f)) {
            ++ready;
          }
        }
        if (o.b23 == 0 || (p.flags & 0x18)) {
          --plain;
        } else if (p.anim && !(p.anim->flags & 0x80000000u) && anim_end(p.sp, *p.anim) <= p.anim->time) {
          ++plain_done;
        }
      }
      if (0 < triggers && ready == triggers) {
        if (o.b23 == 0) {
          GadgetStart(w, o, 0);
        } else {  // back: the gadget stops (reset_anims: to the start)
          o.b23 = 0;
          for (ObstaclePart& p : o.parts)
            if (!(p.flags & 0x18) && p.anim) {
              p.anim->flags &= 0x7FFFFFFFu;
              if (o.flags & 0x10000) p.anim->time = 1.0f;
            }
          if (std::uint16_t(o.sfx[2] + 2) < 2) play_sound(o.magnet ? "NegC_MagnetCoilS" : "DoorClose", -1, o.c);
          else play_sound(nullptr, o.sfx[2], o.c);
        }
      }
      if (0 < plain_done && 0 < plain && plain_done == plain && (o.flags & 0x8000000) && o.sfx[2] != 0 &&
          o.sfx[2] != -2) {
        play_sound(nullptr, o.sfx[2], o.c);
        o.flags &= ~0x8000000u;  // (the animating sound ends)
      }
    } else if (o.b23 == 0) {
      // trigger_sock=sock,time: an active player standing in that sock for at least the time.
      for (int i = 0; i < 8; ++i) {
        const Creature* c = g_players[i];
        if (!c || !(c->f20c & 0x1000000)) continue;
        int sock = 0xFF;
        float t = 0.0f;
        if (player_sock(c->player, sock, t) && sock == o.sock && o.sock_time <= t) GadgetStart(w, o, 0);
      }
    }
  active:
    if (o.b23 == 0) continue;
    // Active.
    if (!o.magnet) {
      if (o.sfx[4] != -1)  // sfx_animating=: once, while the first playing part is past its start
        for (const ObstaclePart& p : o.parts) {
          if ((p.flags & 0x18) || !p.anim) continue;
          if ((p.anim->flags & 0x80000000u) && 1.0f < p.anim->time) {
            if (SfxLoops(o.sfx[4]) != 0 || !(o.flags & 0x8000000)) {  // 8006DEB8: looped samples every frame
              play_sound(nullptr, o.sfx[4], o.c);
              o.flags |= 0x8000000;
            }
            break;
          }
        }
    } else {
      play_sound("NegC_MagnetCoil", -1, o.c);  // 8006DCD4 at +0x38
      // The pull: every creature in use (+0x20C 0x80080000), alive (+0x28F 0), not type 1, with character flag 0x10
      // (+0x64 -> +4). With 3 points or more the creature's box (+0x18C..+0x198) must reach from the second point's
      // height up to the third's. Within the range (+0x4C, squared) of the second point in x / z: +0x210 / +0x218 =
      // (sin, cos) of the angle to it (8000ABDC, 8000B080 / 8000B144), +0xEF8 = the point. A hit (once per creature:
      // bit +0x291 in +0x10 / +0x14): touching (+0x107C) a wall (|contact normal y| below cos 80 degrees, 0x38E3)
      // within 0.35 (squared 0.1225, DAT_801A9C44) whose normal faces away from the point (normal . dir < -cos 10
      // degrees, 0x71C): "NegC_MagnetCoilH" at the creature (+0x90).
      const NuSpline& sp = *o.magnet;
      float p1[3], p2[3] = {};
      sp.point(1, p1);
      if (2 < sp.count) sp.point(2, p2);
      for (int i = 0; i < CreatureCount(); ++i) {
        Creature* c = CreatureAt(i);
        if (!c || (c->f20c & 0x80080000u) != 0x80080000u || c->dead != 0 || c->type == 1 || !c->chr ||
            !(c->chr->flags() & 0x10u))
          continue;
        if (2 < sp.count && !(c->box_min[1] <= p2[1] && p1[1] <= c->box_max[1])) continue;
        const float dz = p1[2] - c->mid[2], dx = p1[0] - c->mid[0];
        const float d2 = dx * dx + dz * dz;
        if (!(d2 < o.range2)) continue;
        const std::uint32_t a = std::uint32_t(gc::fn_8000ABDC(dx, dz));
        c->push[0] = float(gc::fn_8000B080(a));
        c->push[1] = float(gc::fn_8000B144(a));
        static unsigned seen[256] = {};  // (the trace: a creature's first pull, then every 120th frame)
        if (trace() && (seen[c->index & 0xFF]++ % 120) == 0)
          std::fprintf(stderr, "[obstacles] magnet \"%s\" pulls creature %d type 0x%X state %d at (%.2f %.2f %.2f), d %.2f\n",
                       o.name, c->index, c->type, int(c->ai.state), c->mid[0], c->mid[1], c->mid[2], std::sqrt(d2));
        c->pulled = true;
        std::memcpy(c->xef8, p1, sizeof p1);
        // (the bit word: +0x10 + (index >> 5) x 4; the port keeps the first two words, as the record has them)
        const unsigned idx = unsigned(c->index) & 0xFFu;
        std::uint32_t* bits = idx < 32 ? &o.w10 : idx < 64 ? &o.w14 : nullptr;
        if (!bits || (*bits & (1u << (idx & 31))) || !c->contact || !(d2 < 0.1225f)) continue;  // DAT_801A9C44
        if (!(std::fabs(c->contact_rec[4]) < float(gc::fn_8000B144(0x38E3)))) continue;     // 8000ED40
        const float k = 1.0f / std::sqrt(d2);                                                 // DAT_801A9C40, 8000ECA4
        if (c->contact_rec[3] * (dx * k) + c->contact_rec[5] * (dz * k) < -float(gc::fn_8000B144(0x71C))) {
          play_sound("NegC_MagnetCoilH", -1, c->mid);
          *bits |= 1u << (idx & 31);
          if (trace()) std::fprintf(stderr, "[obstacles] magnet \"%s\" hits creature %d\n", o.name, c->index);
        }
      }
    }
  }
}

bool ObstacleChainLinkDone(const Obstacle& o) {  // 80105194
  int looping = 0;
  for (const ObstaclePart& p : o.parts) {
    if (p.flags & 0x18) continue;
    if (!p.anim) {
      // A part without an animation: held while a blowup record (world +0x5D4, 801177C0) whose force object
      // has the same special lacks +0x20 bit 0x100.
      for (const Blowup& b : Blowups()) {
        const ForceObj& f = ForceObjects()[std::size_t(b.force)];
        if (f.sp.inst != p.sp.inst || f.sp.scene != p.sp.scene) continue;
        if (!(f.flags & 0x100)) return false;
        break;  // (the first match decides)
      }
      continue;
    }
    if (p.anim->flags & 0x10000000u) {
      ++looping;
    } else if ((p.anim->flags & 0x80000000u) || p.anim->time <= 1.0f) {  // DAT_801A9B44
      return false;
    }
  }
  return looping < static_cast<int>(o.parts.size());
}

void ObstaclesUpdateChains(const LevelWorld& w) {  // 801052F0
  (void)w;
  for (std::size_t k = 0; k < g_list.size(); ++k) {
    Obstacle& o = g_list[k];
    if (o.chain[0] == 0xFF || (o.flags & 0x20000) || !ObstacleChainLinkDone(o)) continue;
    // The next link: chain='s third number, else this link + 1.
    const int next = o.chain[2] != 0xFF ? static_cast<std::int8_t>(o.chain[2]) : static_cast<std::int8_t>(o.chain[1]) + 1;
    Obstacle* n = nullptr;
    for (Obstacle& c : g_list)
      if (c.chain[0] == o.chain[0] && static_cast<std::int8_t>(c.chain[1]) == next) {
        n = &c;
        break;
      }
    if (!n) continue;  // (the chain's last link stays)
    o.flags |= 0x20000;  // waits, hidden
    for (ObstaclePart& p : o.parts)
      if (!(p.flags & 0x18)) NuSpecialSetVisible(p.sp, 0);
    if (1u < std::uint16_t(o.sfx[2] + 2)) play_sound(nullptr, o.sfx[2], o.c);
    ObstacleReset(&o);  // 80105DEC
    n->flags &= ~0x20000u;
    for (ObstaclePart& p : n->parts)
      if (!(p.flags & 0x18)) NuSpecialSetVisible(p.sp, 1);
    release_parts(*n);  // 801093A4
    g_chains.step[o.chain[0]] = static_cast<std::uint8_t>(next);  // world +0x250
    if (trace())
      std::fprintf(stderr, "[obstacles] chain %d: \"%s\" -> link %d \"%s\"\n", o.chain[0], o.name, next, n->name);
  }
}

}  // namespace lsw

namespace lsw {

int ObstacleIndex(const char* name) {  // 80108E6C (case-folded compare 80007DA4)
  for (std::size_t i = 0; i < g_list.size(); ++i)
    if (NuStrICmp(g_list[i].name, name) == 0) return static_cast<int>(i);
  return -1;
}

void ObstaclesLinkForce(const LevelWorld& w) {  // 80105A04
  for (Obstacle& o : g_list) {
    for (ObstaclePart& p : o.parts) {
      if (!(p.flags & 8)) continue;
      p.force = ForceFindSpecial(p.sp);  // 8012724C(world, 0, special)
      if (p.force < 0) p.sp.inst = nullptr;  // (words +4 / +8 cleared: no special)
    }
    if (o.type == 2) o.b23 = 0;
  }
  // World +0x1B4: the obstacles done at the level's last end (80105C74; at most 0x100) put back: a door unlocked
  // (0x4000000: 8 cleared) or open (80108878: parts' animations at their end, playing, +0x18 |= 0xA8); a gadget set
  // going (80107BFC(w, o, 0)); others done (+0x1F 2, parts (not 0x18) state 2, animations stopped at their end). Then
  // every chain (0..0x3F) set to its saved step (80105500) and world +0x250 = it.
  LevelState* st = LevelStateOf(w);
  if (!st || g_list.empty()) return;
  for (std::size_t i = 0; i < g_list.size() && i < 0x100; ++i) {
    if (!((st->obstacles[i >> 6] >> (i & 0x3F)) & 1u)) continue;  // 8015B004
    Obstacle& o = g_list[i];
    if (o.type == 1) {
      if (o.flags & 0x4000000u) {
        o.flags &= ~8u;
      } else {  // 80108878
        for (ObstaclePart& p : o.parts)
          if (!(p.flags & 0x18) && p.anim) {
            p.anim->flags |= 0x80000000u;
            p.anim->time = 3.4028235e38f;  // DAT_801A9CA0
          }
        o.flags |= 0xA8u;
      }
    } else if (o.type == 2) {
      ObstacleAnimStart(w, &o, nullptr);  // 80107BFC
    } else {
      o.b1F = 2;
      for (ObstaclePart& p : o.parts) {
        if (p.flags & 0x18) continue;
        p.state = 2;
        if (NuSpecialExists(&p.sp))  // 800130F4
          if (NuInstAnim* a = NuSpecialAnim(p.sp)) {  // 8001384C
            a->time = 3.4028235e38f;  // DAT_801A9B54
            a->flags &= 0x7FFFFFFFu;
          }
      }
    }
    if (trace()) std::fprintf(stderr, "[obstacles] \"%s\" put back done (level state)\n", o.name);
  }
  for (int c = 0; c < 0x40; ++c) {
    ObstacleChainSet(w, c, st->chains[c]);  // 80105500(w, c, step, 1)
    g_chains.step[c] = st->chains[c];
  }
}

void ObstaclesStoreState(const LevelWorld& w) {  // 80105C74
  LevelState* st = LevelStateOf(w);
  if (!st) return;
  for (std::uint64_t& b : st->obstacles) b = 0;
  std::memset(st->chains, 0, sizeof st->chains);
  if (g_list.empty()) return;  // (world +0x238)
  for (std::size_t i = 0; i < g_list.size() && i < 0x100; ++i) {
    const Obstacle& o = g_list[i];
    bool done;
    if (o.type == 1) done = (o.flags & 0x4000008u) == 0x4000000u || (o.flags & 0x20u);
    else if (o.type == 2) done = o.b23 != 0;
    else done = o.b1F != 0;
    if (done) st->obstacles[i >> 6] |= 1ull << (i & 0x3F);
  }
  std::memcpy(st->chains, g_chains.step, sizeof st->chains);  // world +0x250
}

// ---- Tubes and zip-ups (config.c 8011A0EC / 80118A44; obstacle.c 80109314 / 8010443C) ----
namespace {

std::vector<Tube> g_tubes;    // world +0x230 / +0x234
std::vector<Zipup> g_zipups;  // world +0x228 / +0x22C
std::vector<Teleport> g_teleports;  // world +0x220 / +0x224

// The blocks "<start> .. <end>" (an end missing, or another start first: skipped, searching on after the start).
template <class F>
void each_block(const char* text, const char* start, const char* end_key, F f) {
  const char* q = text;
  for (;;) {
    const char* s = NuStrIStr(q, start);
    if (!s) break;
    const char* body = s + std::strlen(start);
    const char* next = NuStrIStr(body, start);
    const char* end = NuStrIStr(body, end_key);
    if (!end || (next && next < end)) {
      q = body;
      continue;
    }
    q = end + std::strlen(end_key);
    const std::string block(body, end);  // (the original writes a 0 at the end, then restores it)
    f(block.c_str());
  }
}

// A name after key (letters, digits, '_'; at most max characters): its length, 0 none.
int key_word(const char* b, const char* key, char* out, int max) {
  const char* p = NuStrIStr(b, key);
  if (!p) return 0;
  p += std::strlen(key);
  int n = 0;
  while (n < max) {
    const unsigned char c = static_cast<unsigned char>(p[n]);
    if (c == '"' || !(std::isalnum(c) || c == '_')) break;
    out[n] = static_cast<char>(c);
    ++n;
  }
  out[n] = 0;
  return n;
}

// trigger_chain=a,b (two numbers, each digits or '-' then digits): a 1..64 and b 1..127 give chain a - 1,
// link b - 1; else none.
void trigger_chain(const char* b, std::int8_t& chain, std::int8_t& link) {
  chain = -1;
  const char* p = NuStrIStr(b, "trigger_chain=");
  if (!p) return;
  p += 14;
  int v[2] = {}, n = 0;
  while (n < 2) {
    int len = 0;
    if (!read_int(p, v[n], &len)) break;
    ++n;
    if (p[len] != ',') break;
    p += len + 1;
  }
  if (n == 2 && 0 < v[0] && v[0] < 0x41 && 0 < v[1] && v[1] < 0x80) {
    chain = static_cast<std::int8_t>(v[0] - 1);
    link = static_cast<std::int8_t>(v[1] - 1);
  }
}

bool force_ready(int rec) {
  if (rec < 0) return true;
  const std::vector<ForceObj>& objs = ForceObjects();
  return std::size_t(rec) >= objs.size() || (objs[std::size_t(rec)].flags & 0x101) != 0;
}

bool chain_at(std::int8_t chain, std::int8_t link) {
  return chain == -1 || std::int8_t(g_chains.step[std::uint8_t(chain)]) == link;  // 80108DA8
}

bool trace_tubes() {
  static const bool t = std::getenv("LSW_TRACE_TUBES") != nullptr;
  return t;
}

}  // namespace

const std::vector<Tube>& Tubes() { return g_tubes; }

Obstacle* ObstaclePanelFind(const Creature& c, std::uint32_t mask) {  // 800FA8A8
  Obstacle* best = nullptr;
  float best_d = 1.0e8f;  // DAT_801A956C
  const float fx = NuSin(c.yaw_want), fz = NuCos(c.yaw_want);  // 8000C8BC((0, 0, 1), +0x1068)
  for (Obstacle& o : g_list) {
    if (std::uint8_t(o.type - 1) >= 2) continue;
    bool ok;
    if (o.chain_if[0] == 0xFF) {
      if (o.type == 1) {
        if (!(o.flags & 8)) continue;  // (not locked)
        ok = !(o.flags & 0x20);
      } else {
        ok = o.b23 == 0;
      }
    } else {
      ok = chain_at(std::int8_t(o.chain_if[0]), std::int8_t(o.chain_if[1]));  // 80108DA8
    }
    if (!ok || !o.lock) continue;
    bool blocked = false;
    for (const ObstaclePart& part : o.parts)
      if ((part.flags & 8) && part.force >= 0 && !force_ready(part.force)) blocked = true;  // (+0x20 & 0x101)
    if (blocked || (o.flags & 0x410) != mask) continue;
    float p0[3], p1[3];
    o.lock->point(0, p0);
    o.lock->point(1, p1);
    if (trace())  // (not in the original)
      std::fprintf(stderr, "[obstacles] panel test %d \"%s\": points (%.3f %.3f %.3f) (%.3f %.3f %.3f), creature (%.3f %.3f %.3f) "
                   "box y %.3f..%.3f facing (%.2f %.2f)\n", int(&o - g_list.data()), o.name, p0[0], p0[1], p0[2], p1[0],
                   p1[1], p1[2], c.pos[0], c.pos[1], c.pos[2], c.box_min[1], c.box_max[1], fx, fz);
    if (p1[1] < c.box_min[1] || c.box_max[1] < p1[1]) continue;  // (+0x18C / +0x198)
    const float dx = p0[0] - c.pos[0], dz = p0[2] - c.pos[2];
    const float d = dx * dx + dz * dz;
    if (!(d < 0.25f)) continue;  // DAT_801A9568
    const float vx = p1[0] - c.pos[0], vz = p1[2] - c.pos[2];
    if (!(0.0f < fx * vx + fz * vz)) continue;  // DAT_801A9570
    float e[3] = {p1[0] - p0[0], 0.0f, p1[2] - p0[2]};
    const float n = std::sqrt(e[0] * e[0] + e[2] * e[2]);  // 8000CB74
    if (0.0f < n) e[0] /= n, e[2] /= n;
    if (-c.box_r < e[0] * vx + e[2] * vz && d < best_d) best = &o, best_d = d;
  }
  return best;
}
const std::vector<Zipup>& Zipups() { return g_zipups; }
const std::vector<Teleport>& Teleports() { return g_teleports; }

namespace {
// 8010CD84's number after a key: digits (one '.', a leading '-'), ended by anything else; true when the key is
// there (n = the digits read; 0: the value is left as it was).
bool key_number(const char* b, const char* key, float& v) {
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
  if (k > 0) v = static_cast<float>(std::atof(buf));
  return true;
}
}  // namespace

float g_config_word = 0.0f;  // local_12c
float& ConfigNumberWord() { return g_config_word; }

void TeleportsConfigure(const LevelWorld& w) {  // 8010CD84's teleport section
  g_teleports.clear();
  const char* text = ConfigText();
  if (trace_tubes() && text && NuStrIStr(text, "teleport_start"))  // (not in the original)
    std::fprintf(stderr, "[tubes] teleport blocks present (scene %s)\n", w.scene ? "yes" : "none");
  if (!text || !w.scene) return;  // (world +0x1C0)
  // local_12c: duration= and range= share ConfigureLevel's stack word, kept across blocks and from its earlier
  // sections (keywords, settings, obstacles). range= without digits squares whatever it last held.
  float& v = g_config_word;
  each_block(text, "teleport_start", "teleport_end", [&](const char* b) {
    char name[0x40];
    if (key_word(b, "spline=\"", name, 0x1F) < 1) return;
    const NuSpline* sp = NuSplineFind(w.scene.get(), name);  // 800138D4
    if (!sp || sp->count != 4) {
      if (trace_tubes()) std::fprintf(stderr, "[tubes] teleport %s: no 4-point spline (%d points)\n", name, sp ? sp->count : -1);
      return;
    }
    Teleport t;
    t.spline = sp;
    if (key_number(b, "duration=", v) && 0.0f < v) t.duration = v;  // (DAT_801AAE78)
    if (key_number(b, "range=", v)) {
      t.flags |= 2;
      t.range2 = v * v;
    }
    if (NuStrIStr(b, "1_way")) t.flags |= 1;
    char oname[0x40];
    if (key_word(b, "obj=\"", oname, 0x1F) > 0) NuSpecialFind(w.scene.get(), &t.special, oname, 1);  // 80012D00
    if (trace_tubes()) {
      float a[3], d[3];
      sp->point(0, a), sp->point(3, d);
      std::fprintf(stderr, "[tubes] teleport %d %s: (%.3f %.3f %.3f) -> (%.3f %.3f %.3f) duration %.2f flags %d range %.3f obj %s\n",
                   static_cast<int>(g_teleports.size()), name, a[0], a[1], a[2], d[0], d[1], d[2], t.duration, t.flags,
                   std::sqrt(t.range2), NuSpecialExists(&t.special) ? oname : "-");
    }
    g_teleports.push_back(t);
  });
}

void TubesConfigure(const LevelWorld& w) {  // 8011A0EC
  g_tubes.clear();
  const char* text = ConfigText();
  if (!text) return;
  each_block(text, "tube_start", "tube_end", [&](const char* b) {
    char name[0x80];
    const int n = key_word(b, "spline=\"", name, 0x7F);
    if (n < 1) return;
    const NuSpline* sp = NuSplineFind(w.scene.get(), name);  // (world +0x1C0)
    if (!sp || sp->count != 3) {
      if (trace_tubes()) std::fprintf(stderr, "[tubes] tube %s: no 3-point spline (%d points)\n", name, sp ? sp->count : -1);
      return;
    }
    Tube t;
    if (n <= 14) std::memcpy(t.name, name, std::size_t(n) + 1);
    float p0[3], p1[3], p2[3];
    sp->point(0, p0), sp->point(1, p1), sp->point(2, p2);
    t.x = p1[0];
    t.z = p1[2];
    t.y0 = p1[1];
    t.y1 = p2[1];
    t.r2 = (p1[0] - p0[0]) * (p1[0] - p0[0]) + (p1[2] - p0[2]) * (p1[2] - p0[2]);  // 8000CDFC -> 8000EE58
    // speed=: digits (one '.', a leading '-'), ended by anything else. A key with no number gives the
    // original an uninitialised stack word: STAND-IN 1.0 (logged).
    if (const char* s = NuStrIStr(b, "speed=")) {
      s += 6;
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
      if (k > 0) t.speed = static_cast<float>(std::atof(buf));
      else std::fprintf(stderr, "[tubes] %s: speed= without a number (the original reads a stale word)\n", name);
    }
    char fname[0x40];
    if (key_word(b, "trigger_force=\"", fname, 0x3F) > 0) t.force = ForceFind(fname);
    trigger_chain(b, t.chain, t.link);
    if (trace_tubes())
      std::fprintf(stderr, "[tubes] tube %d %s: centre (%.3f %.3f) r %.3f y %.3f..%.3f speed %.2f force %d chain %d,%d\n",
                   static_cast<int>(g_tubes.size()), name, t.x, t.z, std::sqrt(t.r2), t.y0, t.y1, t.speed, t.force,
                   t.chain, t.link);
    g_tubes.push_back(t);
  });
}

void ZipupsConfigure(const LevelWorld& w) {  // 80118A44
  g_zipups.clear();
  const char* text = ConfigText();
  if (!text || !w.scene) return;  // (world +0x1C0)
  each_block(text, "zipup_start", "zipup_end", [&](const char* b) {
    char name[0x40];
    if (key_word(b, "spline=\"", name, 0x1F) < 1) return;
    const NuSpline* sp = NuSplineFind(w.scene.get(), name);
    if (!sp || sp->count != 3) {
      if (trace_tubes()) std::fprintf(stderr, "[tubes] zip-up %s: no 3-point spline (%d points)\n", name, sp ? sp->count : -1);
      return;
    }
    Zipup z;
    z.spline = sp;
    char fname[0x40];
    if (key_word(b, "force=\"", fname, 0x1F) > 0) z.force = ForceFind(fname);
    trigger_chain(b, z.chain, z.link);
    if (trace_tubes()) {
      float a[3], q[3], d[3];
      sp->point(0, a), sp->point(1, q), sp->point(2, d);
      std::fprintf(stderr, "[tubes] zip-up %d %s: (%.3f %.3f %.3f) -> (%.3f %.3f %.3f) -> (%.3f %.3f %.3f) force %d chain %d,%d\n",
                   static_cast<int>(g_zipups.size()), name, a[0], a[1], a[2], q[0], q[1], q[2], d[0], d[1], d[2],
                   z.force, z.chain, z.link);
    }
    g_zipups.push_back(z);
  });
}

void TubesUpdate() {  // 80109314
  for (Tube& t : g_tubes) t.on = force_ready(t.force) && chain_at(t.chain, t.link);
}

void ZipupsUpdate() {  // 8010443C
  for (Zipup& z : g_zipups) z.on = force_ready(z.force) && chain_at(z.chain, z.link);
}

namespace {
struct ObstacleWorldState {
  std::vector<Obstacle> list;
  ObstacleChains chains;
  std::vector<DoorTrigger> triggers;
  std::vector<Tube> tubes;
  std::vector<Zipup> zipups;
  std::vector<Teleport> teleports;
};
ObstacleWorldState g_obst_slots[2];
}  // namespace

void ObstaclesWorldSwitch(int from, int to) {
  if (from >= 0 && from < 2) {
    ObstacleWorldState& s = g_obst_slots[from];
    s.list = std::move(g_list), s.chains = g_chains, s.triggers = std::move(g_triggers);
    s.tubes = std::move(g_tubes), s.zipups = std::move(g_zipups), s.teleports = std::move(g_teleports);
  }
  ObstacleWorldState& s = g_obst_slots[to & 1];
  g_list = std::move(s.list), g_chains = s.chains, g_triggers = std::move(s.triggers);
  g_tubes = std::move(s.tubes), g_zipups = std::move(s.zipups), g_teleports = std::move(s.teleports);
  s = ObstacleWorldState{};
}
void ObstaclesWorldReset() {
  g_list.clear(), g_chains = ObstacleChains{}, g_triggers.clear();
  g_tubes.clear(), g_zipups.clear(), g_teleports.clear();
}

void ObstacleSetSkippedGadget(int index) { g_skip_gadget = index; }

void ObstacleChainSet(const LevelWorld& w, int chain, int link) {  // 80105500
  Obstacle* shown = nullptr;
  for (Obstacle& o : g_list) {
    if (o.chain[0] != std::uint8_t(chain)) continue;
    ObstacleReset(&o);  // 80105DEC
    release_parts(o);   // 801093A4
    if (std::int8_t(o.chain[1]) != link) {
      o.flags |= 0x20000u;
      for (ObstaclePart& p : o.parts)
        if (!(p.flags & 0x18)) NuSpecialSetVisible(p.sp, 0);  // 80013200(.., 0)
    } else {
      shown = &o;
    }
  }
  if (!shown) return;
  shown->flags &= ~0x20000u;
  for (ObstaclePart& p : shown->parts)
    if (!(p.flags & 0x18)) NuSpecialSetVisible(p.sp, 1);
  if ((shown->flags & 0x40000) && int(std::int8_t(shown->chain[1])) + 1 == int(g_chains.len[shown->chain[0] & 0x3F]) &&
      shown->type == 2)
    ObstacleAnimStart(w, shown, nullptr);  // 80107BFC(world, o, 0)
  if (trace())
    std::fprintf(stderr, "[obstacles] chain %d set to link %d: \"%s\"\n", chain, link, shown->name);
}

namespace {
Obstacle* by_name(Obstacle* o, const char* name) {  // (80107BFC / 80108EEC with no record: 80007DA4 by name)
  if (o) return o;
  const int i = name ? ObstacleIndex(name) : -1;
  return i >= 0 ? &g_list[std::size_t(i)] : nullptr;
}
}  // namespace

void ObstacleAnimStart(const LevelWorld& w, Obstacle* o, const char* name) {  // 80107BFC
  (void)w;
  o = by_name(o, name);
  if (!o) return;
  o->b23 = 1;
  for (ObstaclePart& p : o->parts) {
    if (!(p.flags & 8)) {
      if (p.anim) {
        p.anim->flags |= 0x80000000u;
        // A gadget's looping animation plays from 1.0 (DAT_801A9C10); others go straight to their end (FLT_MAX,
        // DAT_801A9C14).
        p.anim->time = (o->type == 2 && (p.anim->flags & 0x10000000u)) ? 1.0f : 3.4028235e38f;
      }
    } else if (NuSpecialExists(&p.sp) && (o->flags & 0x1000000) && p.force >= 0) {
      ForceComplete(p.force);  // 801268CC
    }
  }
  if (o->cut != 0xFF) {
    if (NuGCutInstance* in = MinicutInstance(o->cut); in && o->cut != 0x33) NuGCutFinish(*in);  // 8003B118
    MinicutSetPlayed(o->cut, 1);  // 803EACC4[cut] = 1
  }
  if (trace()) std::fprintf(stderr, "[obstacles] \"%s\" set going (80107BFC)\n", o->name);
}

void ObstacleAnimStop(const LevelWorld& w, Obstacle* o, const char* name) {  // 80108EEC
  (void)w;
  o = by_name(o, name);
  if (!o) return;
  o->b23 = 0;
  for (ObstaclePart& p : o->parts)
    if (!(p.flags & 0x18) && p.anim) {
      p.anim->flags &= 0x7FFFFFFFu;
      p.anim->time = 1.0f;  // DAT_801A9CA8
    }
  if (o->cut != 0xFF) {
    if (NuGCutInstance* in = MinicutInstance(o->cut)) NuGCutReset(*in);  // 8003AD00
    MinicutSetPlayed(o->cut, 0);
  }
  if (trace()) std::fprintf(stderr, "[obstacles] \"%s\" stopped (80108EEC)\n", o->name);
}

// 80108930(o, a, b) (part 458): with no record, the first obstacle whose chain= pair (+0x71 / +0x72) is (a, b) (none:
// nothing). Every part that is no trigger (+0x30 & 0x18 clear) with an animation: playing (+0x50 bit 31), and no
// longer waiting (0x20000000), looping (0x10000000) or 0x08000000: it plays on to its end once.
void ObstacleEndLooping(Obstacle* o, int a, int b) {
  if (!o) {
    for (Obstacle& q : g_list)
      if (q.chain[0] == a && q.chain[1] == b) {
        o = &q;
        break;
      }
    if (!o) return;
  }
  for (ObstaclePart& p : o->parts)
    if (!(p.flags & 0x18) && p.anim) {
      p.anim->flags |= 0x80000000u;
      p.anim->flags &= ~0x20000000u;
      p.anim->flags &= ~0x10000000u;
      p.anim->flags &= ~0x08000000u;
    }
  if (trace()) std::fprintf(stderr, "[obstacles] \"%s\" looping ended (80108930)\n", o->name);
}

void ObstacleHold(const char* name) {  // 801088F4
  const int i = ObstacleIndex(name);
  if (i < 0) return;
  Obstacle* o = ObstacleReset(&g_list[std::size_t(i)]);  // 80105DEC(0, name)
  o->flags = (o->flags & 0xFFFFEF5Fu) | 0x2008u;
  if (trace()) std::fprintf(stderr, "[obstacles] \"%s\" held (801088F4)\n", o->name);
}

void ObstacleHoldRecord(Obstacle* o) {  // 801088F4(o, 0)
  if (!o) return;
  ObstacleReset(o);  // 80105DEC(o, 0)
  o->flags = (o->flags & 0xFFFFEF5Fu) | 0x2008u;
  if (trace()) std::fprintf(stderr, "[obstacles] \"%s\" held (801088F4)\n", o->name);
}

void ObstaclesResetAll(const LevelWorld& w) {  // 80109458
  (void)w;
  for (Obstacle& o : g_list) {
    ObstacleReset(&o);  // 80105DEC
    release_parts(o);   // (801093A4's loop, inline)
  }
}

}  // namespace lsw
