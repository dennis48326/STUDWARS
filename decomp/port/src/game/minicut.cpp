// lego: the minicuts, the loading part (see minicut.hpp).
#include "game/frame_end.hpp"
#include "game/minicut.hpp"
#include "game/loader.hpp"
#include "game/letterbox.hpp"
#include "game/debris.hpp"
#include "game/level_cbs.hpp"
#include "game/sfx.hpp"
#include "game/music.hpp"

#include "game/camera.hpp"
#include "game/creature.hpp"
#include "game/force.hpp"
#include "game/gamepad.hpp"
#include "platform/pc_frame.hpp"
#include "game/gcmem.hpp"
#include "game/hud.hpp"
#include "game/level_doors.hpp"
#include "game/level.hpp"
#include "game/main.hpp"
#include "lsw/port.hpp"
#include "nu2/gcutscn.hpp"
#include "nu2/nufile.hpp"
#include "nu2/numath.hpp"
#include "nu2/nustring.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace lsw {

namespace {

MinicutDef g_defs[kMinicuts];
bool g_defs_ready = false;
int g_request = -1;  // DAT_80409940
// The playback's globals.
bool g_active = false;          // DAT_8040AFAC
int g_active_slot = -1;         // DAT_8040AFB0 (the slot; 0 = none in the original)
bool g_flag2 = false;           // DAT_8040AFE0 (flag 2)
bool g_draw_world = false;      // DAT_8040AFEC (draw_world)
bool g_translate = false;       // DAT_8040B264 (translate)
bool g_lock_fog = false;        // DAT_8040B268 (lock_fog)
bool g_no_fog = false;          // DAT_8040B26C (no_fog)
int g_x10 = -1;                 // DAT_8040B270 (record +0x10)
bool g_stream = false;          // DAT_8040B274 (record +0x04 != -1: a streamed sound)
bool g_cam_only = false;        // DAT_8040B09C
bool g_cam_held = false;        // DAT_8040AF9C
bool g_cam_held_prev = false;   // DAT_8040B260
NuGCutInstance* g_ending = nullptr;  // DAT_8040A774 (the active cut that finished this frame)
int g_active_count = 0;         // DAT_8040A76C
int g_playing = 0;              // DAT_80409938
bool g_x9944 = false;           // DAT_80409944
bool g_wait_stream = false;     // DAT_8040A770
bool g_waiting = false;         // DAT_8040AFB4
int g_current = -1;             // DAT_8040B25C
bool g_ended_active = false;    // DAT_8040B0AC (the active cut ended: read and cleared by 8010B464, burnout.cpp)
int g_active_def = -1;          // (DAT_8040AFB0 +8: the active slot's record)
std::uint32_t g_texanm = 0;     // DAT_80408EFC: the texture animations' switches (to nutexanm 80015D40)
// DAT_8040B060 / B063 (cuts 0x1A / 0x45 and 0x39 ended): the level end states' bytes 0 and 3 (level_cbs.cpp).
std::uint8_t g_played[kMinicuts] = {};  // 803EACC4 (cleared at an area change)
std::uint8_t g_seen[kMinicuts] = {};    // 803ED44C (cleared at a world start)

void defs_init() {
  if (g_defs_ready || !gc::InitMemory()) return;
  g_defs_ready = true;
  for (int i = 0; i < kMinicuts; ++i) {
    const std::uint32_t e = 0x801DF4E0u + std::uint32_t(i) * 0x40u;
    MinicutDef& d = g_defs[i];
    const std::uint32_t name = gc::load<std::uint32_t>(e);
    if (name) d.path = reinterpret_cast<const char*>(gc::host(name, 1));
    d.x04 = gc::load<std::int16_t>(e + 4);
    d.x06 = gc::load<std::uint16_t>(e + 6);
    d.render_group = gc::load<std::uint8_t>(e + 8);
    d.next_cut = gc::load<std::int8_t>(e + 9);
    d.rotate = gc::load<std::uint16_t>(e + 0x0A);
    d.fpsec = gc::load<float>(e + 0x0C);
    d.x10 = gc::load<std::uint8_t>(e + 0x10);
    d.blob_alpha = gc::load<std::uint8_t>(e + 0x11);
    d.goto_level = gc::load<std::int16_t>(e + 0x12);
    d.blob_near = gc::load<float>(e + 0x14);
    d.blob_far = gc::load<float>(e + 0x18);
    d.reflect_range = gc::load<float>(e + 0x1C);
    for (int k = 0; k < 3; ++k) d.burnout[k] = gc::load<float>(e + 0x20 + std::uint32_t(k) * 4);
    for (int k = 0; k < 16; ++k) d.door[k] = char(gc::load<std::uint8_t>(e + 0x2C + std::uint32_t(k)));
    d.flags = gc::load<std::uint32_t>(e + 0x3C);
  }
}

// 801DF348: {keyword, handler, value kind (1 int, 2 float, 4 the text after it, 0 none)}.
struct Keyword {
  const char* name;
  int kind;
};
constexpr Keyword kKeywords[] = {
    {"fpsec=", 2},             {"lock_fog=on", 0},         {"lock_fog=off", 0},       {"no_fog", 0},
    {"translate", 2},          {"draw_world", 0},          {"blobshadow_alpha=", 1},  {"blobshadow_fadenear=", 2},
    {"blobshadow_fadefar=", 2}, {"reflect_range=", 2},     {"render_group=", 1},      {"deb_page=level", 0},
    {"deb_page=character", 0}, {"snap_out", 0},            {"wipe_out", 0},           {"new_mode", 0},
    {"cam_only", 0},           {"replace_players", 0},     {"burnout_threshold=", 2}, {"burnout_intensity=", 2},
    {"burnout_flare=", 2},     {"looping", 0},             {"go_through_door=", 4},   {"rotate=", 1},
};

bool name_char(unsigned c) { return c - 'a' < 26u || c - 'A' < 26u || c - '0' < 10u || c == '_'; }

// The handlers 8011BE44..8011C13C (DAT_8040A768 = the record).
void apply(MinicutDef& d, int k, float f, int n, const char* text) {
  switch (k) {
    case 0: d.fpsec = f; break;
    case 1: d.flags |= 0x20; break;
    case 2: d.flags &= ~0x20u; break;
    case 3: d.flags |= 0x40; break;
    case 4: d.flags |= 8; break;  // (its value is not used)
    case 5: d.flags |= 4; break;
    case 6: d.blob_alpha = std::uint8_t(0xFE < n ? 0xFE : n < 0 ? 0 : n); break;
    case 7: d.blob_near = f >= 0.0f ? f : 0.0f; break;  // (801ABE74 = 0)
    case 8: d.blob_far = f >= 0.0f ? f : 0.0f; break;
    case 9: d.reflect_range = f >= 0.0f ? f : 0.0f; break;
    case 10: d.render_group = std::uint8_t(n); break;
    case 11: d.flags |= 0x80; break;
    case 12: d.flags &= ~0x80u; break;
    case 13: d.flags |= 0x100; break;
    case 14: d.flags |= 0x1000; break;
    case 15: d.flags |= 0x4000; break;
    case 16: d.flags |= 0x200; break;
    case 17: d.flags |= 0x400; break;
    case 18: case 19: case 20:  // 8000ED40 (|v|), flag 0x800
      d.burnout[k - 18] = std::fabs(f);
      d.flags |= 0x800;
      break;
    case 21: d.flags |= 0x2000; break;
    case 22: {  // 8011C090: a quoted name of up to 15 [A-Za-z0-9_]
      if (*text != '"') break;
      ++text;
      char buf[16];
      int i = 0;
      while (text[i] != '"' && name_char(std::uint8_t(text[i]))) {
        buf[i] = text[i];
        if (0xF <= ++i) break;
      }
      buf[i] = 0;
      if (0 < i) std::strcpy(d.door, buf);
      break;
    }
    case 23: d.rotate = std::uint16_t((n << 16) / 360); break;  // 8011C13C
  }
}

// 80117294's backward search: the last pat whose last character is at or before p, compared case for case as it
// walks (a mismatch restarts the pattern at the next character without checking this one again). Null for none.
const char* back_find(const char* buf, const char* p, const char* pat) {
  const int len = int(std::strlen(pat));
  int i = len;
  const char* q = p;
  while (0 <= --i) {
    if (q < buf) return nullptr;
    if (*q != pat[i]) i = len;
    --q;
  }
  return q + 1;
}

// A keyword between "sfx_start" and "sfx_end" belongs to the sound list (read elsewhere): skipped.
bool in_sfx(const char* buf, const char* at) {
  const char* sb = back_find(buf, at, "sfx_start");
  const char* eb = back_find(buf, at, "sfx_end");
  const char* sa = NuStrIStr(at, "sfx_start");
  const char* ea = NuStrIStr(at, "sfx_end");
  return !(!sb || (eb && sb < eb) || !ea || (sa && sa < ea));
}

// A quoted name after key (next_cut_scene=" / goto_level="): up to 0x2F of [A-Za-z0-9_]; empty for none.
std::string quoted(const char* text, const char* key) {
  const char* at = NuStrIStr(text, key);
  if (!at) return std::string();
  const char* p = at + std::strlen(key);
  char buf[0x40];
  int i = 0;
  if (*p != '"')
    while (name_char(std::uint8_t(p[i]))) {
      buf[i] = p[i];
      ++i;
      if (0x2E < i || p[i] == '"') break;
    }
  buf[i] = 0;
  return std::string(buf);
}

bool trace() {
  static const bool on = std::getenv("LSW_TRACE_MINICUTS") != nullptr;
  return on;
}

// 800D50B8(type, on): the first of 801D5338[0..7] in use (+0x20C 0x80080000) of that type (+0x1074 short) takes its
// saber out or puts it away: AI +0x7B4 = on, +0x6BC = 1 / 0 (DAT_801A525C / 60); out and not pad-controlled (+0x20C
// 0x1000000 clear): +0xF08 = 4 (DAT_804099A4, blocking).
void SaberOn(int type, int on) {
  Creature* c = nullptr;
  for (Creature* k : g_players)
    if (k && (k->f20c & 0x80080000u) == 0x80080000u && std::int16_t(k->type) == type) {
      c = k;
      break;
    }
  if (trace()) std::fprintf(stderr, "[minicut] 800D50B8(%d, %d): %s\n", type, on, c ? "found" : "none");
  if (!c) return;
  c->ai.saber = std::uint8_t(on);
  if (on == 0) {
    c->ai.x6bc = 0.0f;
    return;
  }
  c->ai.x6bc = 1.0f;
  if (!(c->f20c & 0x1000000u)) c->xf08 = 4.0f;
}

}  // namespace

MinicutDef& Minicut(int i) {
  defs_init();
  return g_defs[i];
}

MinicutSet::MinicutSet() { std::memset(slot_of, 0xFF, sizeof slot_of); }
MinicutSet::~MinicutSet() = default;

void MinicutConfig(int idx, const char* path) {  // config_801171A0
  static char text[0x8000 + 1];
  MinicutDef& d = Minicut(idx);  // DAT_8040A768
  const int n = NuFileLoadBuffer(path, text, 0x8000);
  if (n <= 0) return;
  text[n] = 0;
  if (d.flags & 0x10) return;
  d.blob_alpha = 0xFF;
  d.door[0] = 0;
  d.reflect_range = d.blob_near = d.blob_far = -1.0f;  // (DAT_801ABA48)
  d.flags &= ~0x2040u;
  for (int k = 0; k < int(sizeof kKeywords / sizeof kKeywords[0]); ++k) {
    const Keyword& kw = kKeywords[k];
    const char* at = NuStrIStr(text, kw.name);  // (the first occurrence only)
    if (!at || in_sfx(text, at)) continue;
    const char* v = at + std::strlen(kw.name);
    char buf[32];
    if (kw.kind & 4) {
      apply(d, k, 0.0f, 0, v);
    } else if (kw.kind & 1) {  // digits, or a '-' and digits (nustring_80007FF8)
      int i = 0;
      unsigned c = std::uint8_t(v[0]);
      bool got = false;
      if (c - '0' < 10u || c == '-') {
        for (;;) {
          do {
            buf[i] = v[i];
            ++i;
            c = std::uint8_t(v[i]);
          } while (c - '0' < 10u && i < 31);
          if (i != 0 || c != '-' || 31 <= i) break;
        }
        got = i != 0;
      }
      if (got) {
        buf[i] = 0;
        apply(d, k, 0.0f, std::atoi(buf), nullptr);
      }
    } else if (kw.kind & 2) {  // digits with one '.', a leading '-' (fn_800077E8)
      int i = 0;
      bool dot = false, got = false;
      for (; i < 31; ++i) {
        const unsigned b = std::uint8_t(v[i]);
        if (9u < b - '0' && (b != '.' || dot)) {
          if (i != 0) {
            got = true;
            break;
          }
          if (b != '-') break;
        }
        if (b == '.') dot = true;
        buf[i] = char(b);
      }
      if (got) {
        buf[i] = 0;
        apply(d, k, float(std::atof(buf)), 0, nullptr);
      }
    } else {
      apply(d, k, 0.0f, 0, nullptr);
    }
  }
  if (d.blob_far < d.blob_near) d.blob_near = d.blob_far;
  d.next_cut = -1;
  const std::string next = quoted(text, "next_cut_scene=\"");
  if (!next.empty()) d.next_cut = std::int8_t(MinicutFind(next.c_str()));
  d.goto_level = -1;
  const std::string lv = quoted(text, "goto_level=\"");
  if (!lv.empty()) {
    if (NuStrICmp("map", lv.c_str()) == 0) {
      d.goto_level = kLevelMap;
    } else {
      for (int i = 0; d.goto_level == -1 && i < kLevelCount; ++i)  // (801D68EC: the level names)
        if (NuStrICmp(Level(i).name, lv.c_str()) == 0) d.goto_level = std::int16_t(i);
    }
  }
}

int MinicutFind(const char* name) {  // 8011E9F8
  for (int i = 0; i < kMinicuts; ++i) {
    const char* s = NuStrIStr(Minicut(i).path.c_str(), "cut\\");
    if (s && NuStrICmp(s + 4, name) == 0) return i;
  }
  return -1;
}

void MinicutLoad(LevelWorld& w, int idx) {  // 8011C168
  MinicutSet& set = *w.minicuts;
  MinicutDef& d = Minicut(idx);
  if (!((!GameFreePlay() || (w.flags & 0x4000) || !(d.flags & 1)) && set.count < 8)) return;
  MinicutSlot& s = set.slots[set.count];
  // (The world's buffer +0x184 aligned to 0x40 first; the port allocates.)
  s.cut = NuGCutLoad((d.path + ".cc2").c_str());
  if (!s.cut) {
    s.cut = NuGCutLoad((d.path + ".cct").c_str());
    if (!s.cut) {
      if (trace()) std::fprintf(stderr, "[minicut] %d %s: no file\n", idx, d.path.c_str());
      return;
    }
  }
  MinicutConfig(idx, (d.path + ".txt").c_str());
  s.render_group = d.render_group;
  // The particle slot: the level's (+0x5E0) with deb_page=level, else DAT_804098E4 (stuff\char.ptl's: not kept).
  const int ptl = (d.flags & 0x80) ? w.ptl_slot : -1;
  // (The cut actors' callbacks: 8011E864 at boot, from 8009CC00.)
  NuGCutFixUp(*s.cut, w.scene.get(), 0, ptl);
  NuGCutFixUpThings(*s.cut, ThingsScene());  // (DAT_80408F60)
  const char* name = d.path.c_str();
  const int len = int(d.path.size());
  if (0 < len - 0x10) name += len - 0x10;
  s.inst = NuGCutInstanceCreate(s.cut.get(), name);
  if (s.inst) {
    s.def = idx;
    s.speed = d.fpsec;
    s.inst->rate = d.fpsec * g_frame_dt;  // (+0x98: x DAT_80408E98, the nominal frame time)
    set.slot_of[idx] = std::int8_t(set.count);
  }
  s.index = std::int8_t(idx);
  if (trace()) {
    const NuGCut& c = *s.cut;
    std::fprintf(stderr,
                 "[minicut] slot %d: %d %s v%d %u bytes, camera %s, rigid %d, characters %d, locators %d, triggers %d, "
                 "animations %d, bad pointers %d; fpsec %g group %d flags 0x%X next %d goto %d door \"%s\" near %g far %g "
                 "alpha %d\n",
                 set.count, idx, d.path.c_str(), c.version(), unsigned(c.size), c.word(4) ? "yes" : "no",
                 NuGCutRigidCount(c), NuGCutCharCount(c), NuGCutLocatorCount(c), NuGCutTriggerCount(c), c.animations,
                 c.bad_pointers, d.fpsec, d.render_group, d.flags, d.next_cut, d.goto_level, d.door, d.blob_near,
                 d.blob_far, d.blob_alpha == 0xFF ? -1 : d.blob_alpha);
    if (std::getenv("LSW_TRACE_MINICUTS")[0] == '2') {
      for (int i = 0; i < NuGCutRigidCount(c); ++i)
        std::fprintf(stderr, "[minicut]   rigid %d %s\n", i, NuGCutRigidName(c, i) ? NuGCutRigidName(c, i) : "-");
      for (int i = 0; i < NuGCutCharCount(c); ++i)
        std::fprintf(stderr, "[minicut]   character %d %s\n", i, NuGCutCharName(c, i) ? NuGCutCharName(c, i) : "-");
      for (int i = 0; i < NuGCutLocatorCount(c); ++i)
        std::fprintf(stderr, "[minicut]   locator %d %s\n", i,
                     NuGCutLocatorName(c, i) ? NuGCutLocatorName(c, i) : "-");
    }
  }
  ++set.count;
}

std::uint32_t MinicutTexAnimSwitches() { return g_texanm; }
void MinicutTexAnimSwitchesClear() { g_texanm = 0; }

void MinicutsLoad(LevelWorld& w) {  // 8011E8D4
  w.minicuts = std::make_unique<MinicutSet>();  // (+0x5EC.. = 0xFF, +0x70C = 0)
  if (!gc::InitMemory()) return;
  const std::uint32_t list = be32(w.entry->raw + 0x30);
  if (!list) return;
  for (std::uint32_t i = 0;; ++i) {
    const std::int8_t idx = gc::load<std::int8_t>(list + i);
    if (idx == -1) break;
    MinicutLoad(w, idx);
  }
}

bool MinicutRequest(int i) {  // 8011E9C4
  const LevelWorld* w = CurrentWorld();
  if (unsigned(i) < unsigned(kMinicuts) && w && w->minicuts && w->minicuts->slot_of[i] != -1) {
    g_request = i;
    return true;
  }
  return false;
}

int MinicutRequested() { return g_request; }

namespace {
int g_stream_busy = 0;  // DAT_80409970

// 8011F124 (the job): with a block still waiting (DAT_804081A8), the debug line "BGLoadStreamCutScene Serviced at
// %d" (DAT_8040AE04; not printed here) and 8003B5F8 loads it.
void stream_job(LoaderJob&) {
  if (NuGCutStreamRequest()) NuGCutStreamLoad();
}
// 8011F118 (its done function): DAT_80409970 = 0.
void stream_done(LoaderJob&) { g_stream_busy = 0; }
}  // namespace

void CutStreamService() {  // 8011EB18
  if (NuGCutStreamRequest() && g_stream_busy == 0) {
    g_stream_busy = 1;
    LoaderPost(stream_job, stream_done, nullptr, 0);  // 8009D160(8011F124, 8011F118, 0, 0)
  }
}

void MinicutsFree(LevelWorld& w) {  // 8011EB70
  if (!w.minicuts) return;  // (the port's world has no slots until 8011E8D4)
  for (MinicutSlot& s : w.minicuts->slots) s.inst.reset();  // 8003AA94
  for (MinicutSlot& s : w.minicuts->slots) s.cut.reset();   // 8003F1A8
}

namespace {

MinicutSet* world_cuts() {
  LevelWorld* w = CurrentWorld();
  return w ? w->minicuts.get() : nullptr;
}

// 8011D6A4(slot): the slot becomes the active cut.
void make_active(MinicutSet& set, int slot) {
  const MinicutDef& d = Minicut(set.slots[slot].def);
  g_active = true;
  g_flag2 = (d.flags & 2) != 0;
  g_draw_world = (d.flags & 4) != 0;
  g_translate = (d.flags & 8) != 0;
  g_lock_fog = (d.flags & 0x20) != 0;
  g_no_fog = (d.flags & 0x40) != 0;
  g_x10 = std::int8_t(d.x10);
  g_active_slot = slot;
  g_active_def = set.slots[slot].def;
  DebrisSetCurrentArea(std::int8_t(set.slots[slot].render_group));  // 8006497C(slot +0x10, signed byte)
  g_stream = d.x04 != -1;
}

// 8011E308's placement matrices for cuts 0x1E / 0x1F (the pod-race cuts) and 0x3A: a Y rotation (degrees, 8000DDD0)
// and a position (8000DEF0) by level (DAT_80409950.. and the tables 801DF480..).
bool special_place(int i, int level, float m[4][4]) {
  std::uint32_t angle_at = 0, pos_at = 0;
  if (unsigned(i - 0x1E) < 2) {
    if (level == 0x1D) angle_at = 0x80409950u, pos_at = 0x801DF480u;
    else if (level == 0x1B) angle_at = 0x80409952u, pos_at = 0x801DF48Cu;
    else angle_at = 0x80409954u, pos_at = 0x801DF498u;
  } else if (i == 0x3A) {
    if (level == 0x4C) angle_at = 0x80409956u, pos_at = 0x801DF4A4u;
    else angle_at = 0x80409958u, pos_at = 0x801DF4B0u;
  } else {
    return false;
  }
  const std::uint32_t deg = gc::load<std::uint16_t>(angle_at);
  const std::uint32_t a = (std::int32_t(deg << 16) / 0x168) & 0xFFFF;
  const float c = NuCos(a), sn = NuSin(a);  // 8000DDD0: a Y rotation matrix
  const float r[4][4] = {{c, 0, -sn, 0}, {0, 1, 0, 0}, {sn, 0, c, 0}, {0, 0, 0, 1}};
  for (int y = 0; y < 4; ++y)
    for (int x = 0; x < 4; ++x) m[y][x] = r[y][x];
  for (int k = 0; k < 3; ++k) m[3][k] += gc::load<float>(pos_at + std::uint32_t(k) * 4);  // 8000DEF0
  return true;
}

}  // namespace

bool MinicutStart(int i) {  // 8011E308
  if (i == -1) return false;
  LevelWorld* w = CurrentWorld();
  MinicutSet* set = world_cuts();
  if (!w || !set || unsigned(i) >= unsigned(kMinicuts)) return false;
  const int slot = set->slot_of[i];
  if (slot == -1) return false;
  MinicutSlot& sl = set->slots[slot];
  if (!sl.inst) return false;
  NuGCutInstance& in = *sl.inst;
  const MinicutDef& d = Minicut(sl.def);
  NuGCutReset(in);  // 8003AD00
  float m[4][4];
  if (d.rotate == 0) {
    if (special_place(i, w->level, m)) {
      NuGCutSetMatrix(in, m);  // 8003F31C
    } else if (d.flags & 8) {  // translate: the slot's own height (0, slot x 100 + 1000, 0) (801ACAC8 / 801ACACC)
      const float pos[3] = {0.0f, float(slot) * 100.0f + 1000.0f, 0.0f};
      NuGCutSetPosition(in, pos);  // 8003F2D0
    }
  } else {
    const float c = NuCos(d.rotate), sn = NuSin(d.rotate);  // 8000DDD0(m, rotate)
    const float r[4][4] = {{c, 0, -sn, 0}, {0, 1, 0, 0}, {sn, 0, c, 0}, {0, 0, 0, 1}};
    for (int y = 0; y < 4; ++y)
      for (int x = 0; x < 4; ++x) m[y][x] = r[y][x];
    NuGCutSetMatrix(in, m);
  }
  in.rate = sl.speed * g_frame_dt;  // (+0xC x DAT_80408E9C)
  NuGCutPlay(in);  // 8003AEA4
  if (d.flags & 0x2000) in.flags |= 0x10000000u;  // looping
  else in.flags &= ~0x10000000u;
  bool active_part = (d.flags & 1) != 0;
  const int kind = d.x06 != 0 ? 0xD : 0xB;  // (+6: the level music stays off after the cut)
  if (d.x04 == -1) {
    MusicStopEffects();     // 8006DEE4(0)
    MusicCutSilent(&in, kind);  // 8006E288
    in.rate = sl.speed * g_frame_dt;
    if (active_part) g_wait_stream = false, g_waiting = false;
  } else {
    // The cut's soundtrack (8006CF50(id, 0xB / 0xD, inst)): the cut waits for it (rate 0 until 8006CECC).
    MusicCutStream(d.x04, kind, &in);
    in.rate = 0.0f;  // (801ACABC)
    if (!active_part) {
      g_wait_stream = false;
    } else {
      g_waiting = true;
      MusicStopEffects();  // 8006DEE4(0)
      g_wait_stream = true;
    }
  }
  if (active_part) {
    HudReset();  // 800D97BC
    g_active_count = 0;
    if (g_seen[i] != 0xFF) ++g_seen[i];
    if (g_played[i] != 0xFF) ++g_played[i];
    for (int k = 0; k < set->count; ++k) {
      MinicutSlot& o = set->slots[k];
      if (!o.inst || !(o.inst->flags & 0x40000000u)) continue;
      o.inst->rate = 0.0f;
      if (k == slot || !(Minicut(o.def).flags & 1)) NuGCutPause(*o.inst, true);  // 8003F2C0(.., 1)
      else NuGCutStop(*o.inst);  // 8003ABC4
    }
    make_active(*set, slot);  // 8011D6A4
    g_playing = 1;
    LetterboxSet(1.0f);  // DAT_8040993C (801ACAD0)
    g_lock_fog = (d.flags & 0x20) != 0;
    g_x9944 = false;
    g_current = i;
  }
  if (trace()) std::fprintf(stderr, "[minicut] start %d %s (slot %d, flags 0x%X, rate %.3f, window frame %ld)\n", i, d.path.c_str(), slot,
                            d.flags, in.rate, PcFrameCount());
  switch (i) {  // the cut's own starts
    case 0x3B: GunshipBMinicut3BStart(); break;  // (8011E73C: Gunship_B's globe3 and poop parts hidden)
    case 0x31: g_texanm &= ~0x10u; break;
    case 5: SfxPlayName("SaberOn", nullptr); break;  // 8006DCD4(.., 0)
    case 0x25:
    case 0x5B: g_texanm &= ~2u; break;
    case 0x50: g_texanm &= ~4u; break;
    case 0x45: LevelSlotSpecialHide(); break;  // 803EAD24 hidden (800130F4 / 80013200(.., 0))
    case 0x54: g_texanm &= ~0x18u; break;
    default: break;
  }
  return true;
}

void MinicutsRequests() {  // 8011EA74
  if (g_request != -1) {
    MinicutStart(g_request);
    g_request = -1;
  }
}

float g_conveyor_at = 0.0f;  // DAT_8040B198

namespace {
bool g_skip_on = false;  // (PC: lsw.ini skipcuts=)

// PC addition: A (Nu pad bit 0x20) newly pressed on either pad record skips the active cut (see minicut.hpp). The
// cut's time goes to its last frame, so this frame's update (8003BA5C) ends it as if it had played through.
void skip_active(MinicutSlot& sl) {
  if (!g_skip_on || !sl.inst || !sl.inst->cut) return;
  if (!(GamePadRecord(0).pressed & 0x20u) && !(GamePadRecord(1).pressed & 0x20u)) return;
  const MinicutDef& d = Minicut(sl.def);
  if (d.flags & 0x2000) return;  // (a looping cut never ends by itself)
  NuGCutInstance& in = *sl.inst;
  const float len = NuGCutLength(in);
  if (len - 1.0f <= in.time) return;
  in.time = len - 1.0f;
  if (in.rate <= 0.0f) in.rate = sl.speed * g_frame_dt;  // (waiting for its soundtrack: rate 0)
  g_waiting = g_wait_stream = false;
  MusicCutSkip(&in);
  if (trace() || std::getenv("LSW_TRACE_CUT_SKIP"))
    std::fprintf(stderr, "[minicut] skipped %d %s (A, window frame %ld)\n", int(sl.index), d.path.c_str(), PcFrameCount());
}
}  // namespace

void MinicutSkipEnable(bool on) { g_skip_on = on; }

void MinicutsUpdate(int menu) {  // 8011D78C
  const int was_active = g_active_slot;
  g_x10 = -1;
  g_cam_held_prev = g_cam_held;
  g_ending = nullptr;
  g_active = false;
  g_cam_only = false;
  g_active_slot = -1;
  g_active_def = -1;
  g_flag2 = g_draw_world = g_stream = g_translate = false;
  g_cam_held = false;
  g_lock_fog = g_no_fog = false;
  // (DAT_8040B238 = 0.)
  MinicutSet* set = world_cuts();
  LevelWorld* w = CurrentWorld();
  if (!set || !w) return;
  int active = -1;
  for (int k = 0; k < 8; ++k) {
    MinicutSlot& sl = set->slots[k];
    if (!sl.inst || !(sl.inst->flags & 0x40000000u)) continue;
    const std::uint32_t f = Minicut(sl.def).flags;
    if (f & 1) {
      make_active(*set, k);
      ++g_active_count;
      active = k;
      break;
    }
    if (f & 0x200) g_cam_only = true;
  }
  if (active == -1) DebrisSetCurrentArea(1);  // 8006497C(1)
  g_playing = 0;
  bool stamp = false;
  NuGCutInstance* stamp_cut = nullptr;  // (iVar17: minicut 0x33 below frame 20 while the conveyor runs)
  for (int k = 0; k < 8; ++k) {
    MinicutSlot& sl = set->slots[k];
    if (!sl.inst || !(sl.inst->flags & 0x40000000u)) continue;
    NuGCutInstance& in = *sl.inst;
    const bool is_active = k == active;
    sl.time = in.time;  // (+0x14)
    if (active == -1 || is_active) {
      // A soundtrack not started yet (8006CECC() == 0) keeps the active cut waiting at rate 0.
      if (is_active && Minicut(sl.def).x04 != -1 && in.rate == 0.0f && g_wait_stream && !MusicCutStreamStarted()) {
        g_waiting = true;
        in.rate = 0.0f;
      } else {
        in.rate = sl.speed * g_frame_dt;
        if (is_active && g_waiting) g_waiting = g_wait_stream = false;
      }
      NuGCutPause(in, false);
      const float t = in.time;
      switch (sl.index) {  // effects by time (801ACA74.. thresholds)
        case 0x33:  // Factory_B's conveyor ('3'): running, note it below frame 20 (DAT_804092BC); stopped, held at
                    // the frame it stopped at (DAT_8040B198) with rate 0 (DAT_801ACA70).
          stamp = true;
          if (ConveyorState() == 1) {
            if (t < 20.0f) stamp_cut = &in;
          } else if (ConveyorState() == 2) {
            in.time = g_conveyor_at;
            in.rate = 0.0f;
          }
          break;
        case 0x25:
          if (!(g_texanm & 2) && gc::load<float>(0x801ACA74u) <= t) g_texanm |= 2;
          break;
        case 0x16: {  // a tremor peaking at frame 111 (DAT_80409948): 1 - |111 - t| / 110 (t from 1, DAT_801ACA84), less
                      // within 750 (DAT_8040994C) of (-110, -10, -455) (801DF474) by the camera's distance (803E01F4); the
                      // players' rumble x rand / 65535 (800AC0C0), the timed shake 2x for 0.1 s at 1.25 (800B02E0).
          float d = 111.0f - t;
          if (d < -(111.0f - 1.0f)) d = -(111.0f - 1.0f);
          float f = 1.0f - std::fabs(d) / (111.0f - 1.0f);
          if (gc::MemoryReady()) {
            const float cx = gc::load<float>(0x803E01F4u) + 110.0f, cy = gc::load<float>(0x803E01F8u) + 10.0f,
                        cz = gc::load<float>(0x803E01FCu) + 455.0f;
            const float dist = std::sqrt(cx * cx + cy * cy + cz * cz);  // 8000CCA4
            if (dist < 750.0f) f *= 1.0f - dist / 750.0f;
          }
          PlayersRumble(float(int(GameRand())) * 1.5259022e-05f * f);  // (DAT_801ACA90; second argument 0)
          GameCameraShakeTimed(f + f, 0.1f, 1.25f);  // (DAT_801ACA94 / 98)
          break;
        }
        case 0x31:
          if (!(g_texanm & 0x10) && gc::load<float>(0x801ACAA0u) <= t) g_texanm |= 0x10;
          break;
        case 0x54:
          if (!(g_texanm & 8) && gc::load<float>(0x801ACA7Cu) <= t) g_texanm |= 8;
          if (!(g_texanm & 0x10) && gc::load<float>(0x801ACA80u) <= t) g_texanm |= 0x10;
          break;
        case 0x50:
          if (!(g_texanm & 4) && gc::load<float>(0x801ACA78u) <= t) g_texanm |= 4;
          break;
        case 0x5B:
          if (!(g_texanm & 2) && gc::load<float>(0x801ACA9Cu) <= t) g_texanm |= 2;
          break;
        default: break;
      }
    } else {
      in.rate = 0.0f;
      NuGCutPause(in, true);
    }
    ++g_playing;
  }
  (void)stamp;  // (the original then tests stamp && the state != 2 and does nothing)
  if (active != -1) skip_active(set->slots[active]);  // (PC addition: A skips the cut)
  NuGCutUpdateAll(1.0f, menu, 0);  // 8003F02C(801ACA84 = 1)
  // The conveyor's cut crossed frame 20 this update: stopped there.
  if (stamp_cut && 20.0f <= stamp_cut->time) {
    gc::store<std::uint32_t>(0x8040B18Cu, 2);
    g_conveyor_at = stamp_cut->time;
    if (trace()) std::fprintf(stderr, "[minicut] conveyor stopped at frame %.2f\n", g_conveyor_at);
  }
  if (active != -1 && NuGCutFinished(*set->slots[active].inst)) {
    MinicutSlot& sl = set->slots[active];
    const MinicutDef& d = Minicut(sl.def);
    if (trace()) std::fprintf(stderr, "[minicut] end %d %s (window frame %ld)\n", int(sl.index), d.path.c_str(), PcFrameCount());
    switch (sl.index) {  // the cut's own ends
      case 0x31: g_texanm |= 0x10; break;
      case 0x1A:
      case 0x45: LevelEndStates()[0] = 1; break;
      case 5: SaberOn(3, 1), SaberOn(4, 1); break;  // 800D50B8
      case 0x25: g_texanm &= ~2u; break;
      case 0x2D: SaberOn(5, 1); break;  // 800D50B8
      case 0x50: g_texanm &= ~4u; break;
      case 0x39: LevelEndStates()[3] = 1; break;
      case 0x54: g_texanm &= ~0x18u; break;
      case 0x5B: g_texanm |= 2; break;
      default: break;
    }
    if (d.goto_level == -1) {
      const int next = d.next_cut;
      if (next != -1 && unsigned(next) < unsigned(kMinicuts) && set->slot_of[next] != -1) g_request = next;
      if (!(d.flags & 0x4000)) {
        if (d.door[0]) {
          char name[17] = {};
          std::memcpy(name, d.door, 16);
          if (LevelDoor* door = LevelDoorFind(name)) LevelDoorGo(*door, true);  // 800CCA04, 800C9648(door, 1)
        } else if (d.flags & 0x1000) {
          WipeMinicut();  // wipe_out: DAT_80408F00 = 1, F2C = 2, F04 = -1, ECC = 1, F14 = 1, sound "WipeScreen"
        }
      } else {
        GameSetNextMode(GameMode());  // new_mode: DAT_80408F2C = 1, DAT_8040913C = DAT_8040AFF4
      }
    } else {
      int lv = d.goto_level;
      if (Level(lv).area() == 0x15) {  // (801D6924: into the hub)
        const std::uint32_t rec = LevelAreaRecord(w->area);  // world +0x1AC
        if (!rec || !(gc::load<std::uint8_t>(rec + 0x32) & 4)) {
          lv = LevelAreaExitLevel(*w);  // 800CC450
        } else {
          lv = 0x7D;  // the credits (DAT_80408ED0 = 1: not ported)
          FrameWipeFlagSet(true);  // DAT_80408F14
        }
      }
      GameSetNextLevel(lv);  // DAT_80408F2C = 1 (DAT_8040AF64 -1: no loading line)
      if (d.flags & 0x100) WipeSnapSet(true);  // snap_out: DAT_80408F18 = 1
    }
    g_ending = sl.inst.get();
    g_no_fog = false;
    g_x10 = -1;
    g_lock_fog = false;
    sl.inst->flags |= 0x40000000u;  // (still playing until 8011E968)
  }
  if (was_active != -1 && g_active_slot == -1) g_ended_active = true;
}

void MinicutsFrameEnd() {  // 8011E968
  if (!g_ending) return;
  g_ending->flags &= ~0x40000000u;
  g_active = false;
  g_current = -1;
  // (DAT_8040AFA0 = 0 (801ACAF8).)
  if (const LevelWorld* w = CurrentWorld()) GameCameraReset(*w);  // 800AFF58(803E0118)
  g_ending = nullptr;  // (the original leaves DAT_8040A774 for 8011D78C to clear)
}

void MinicutsNewMode(bool world_started) {  // 8011D4F8
  // Each slot's character records holding 1 are rebound (8011C3A8(world, name, 0): a creature by its character
  // name) unless the record's +0x14 has 2: nothing writes 1 (the records hold a model slot or 0).
  g_wait_stream = false;
  g_current = -1;
  LetterboxSet(0.0f);  // DAT_8040993C (801ACA38)
  g_waiting = false;
  const LevelWorld* w = CurrentWorld();
  if (world_started && w && w->entry && w->minicuts) {
    const int cut = std::int8_t(w->entry->raw[0x40]);  // the level's intro cut
    constexpr bool kEF0 = false, kEEC = false;  // DAT_80408EF0 / 80408EEC (not set by the port)
    if (cut != -1 && w->minicuts->slot_of[cut] != -1 && !kEF0 && !kEEC && g_played[cut] == 0) {
      MinicutStart(cut);
      if (!(w->entry->flags() & 0x4000)) LetterboxSet(1.0f);  // DAT_8040993C (801ACA3C)
    }
  }
  g_cam_held_prev = false;  // (DAT_8040B260 = -1)
  g_x9944 = false;
  g_request = -1;
}

void MinicutsAreaChange() { std::memset(g_played, 0, sizeof g_played); }  // 800C9238's part
void MinicutsWorldStart() { std::memset(g_seen, 0, sizeof g_seen); }       // 800CB8F0's part
bool MinicutPlayed(int i) { return unsigned(i) < unsigned(kMinicuts) && g_played[i] != 0; }
NuGCutInstance* MinicutInstance(int i) {  // 8011EBF4
  MinicutSet* set = world_cuts();
  if (!set) return nullptr;
  for (int k = 0; k < set->count && k < 8; ++k)
    if (set->slots[k].index == i) return set->slots[k].inst.get();
  return nullptr;
}
int ConveyorState() { return int(gc::load<std::uint32_t>(0x8040B18Cu)); }  // DAT_8040B18C
void ConveyorReset() { gc::store<std::uint32_t>(0x8040B18Cu, 0); }        // (800C9238)
bool MinicutActive() { return g_active; }
bool MinicutCamOnly() { return g_cam_only; }
bool MinicutDrawWorld() { return g_draw_world; }
bool MinicutCameraHeld() { return g_cam_held; }
void MinicutSetCameraHeld() { g_cam_held = true; }
int MinicutCurrent() { return g_current; }
const MinicutDef* MinicutActiveDef() { return g_active_slot != -1 && g_active_def >= 0 ? &Minicut(g_active_def) : nullptr; }
bool MinicutEndedActive() { return g_ended_active; }
void MinicutSetEndedActive() { g_ended_active = true; }
void MinicutClearEndedActive() { g_ended_active = false; }
bool MinicutFlag2() { return g_flag2; }
bool MinicutWaiting() { return g_waiting; }
int MinicutsPlaying() { return g_playing; }

int MinicutSurvey() {
  int files = 0, bad = 0, listed = 0;
  std::string levels[kMinicuts];
  for (int lv = 0; lv < kLevelCount && gc::InitMemory(); ++lv) {
    const std::uint32_t list = be32(Level(lv).raw + 0x30);
    for (std::uint32_t i = 0; list; ++i) {
      const std::int8_t idx = gc::load<std::int8_t>(list + i);
      if (idx == -1) break;
      if (0 <= idx && idx < kMinicuts) levels[idx] += std::string(levels[idx].empty() ? "" : ",") + Level(lv).name;
      ++listed;
    }
  }
  for (int i = 0; i < kMinicuts; ++i) {
    MinicutDef& d = Minicut(i);
    std::unique_ptr<NuGCut> c = NuGCutLoad((d.path + ".cc2").c_str());
    if (!c) c = NuGCutLoad((d.path + ".cct").c_str());
    if (!c) {
      std::fprintf(stderr, "[minicut] %2d %s: no file (levels %s)\n", i, d.path.c_str(), levels[i].c_str());
      continue;
    }
    ++files;
    bad += c->bad_pointers;
    MinicutConfig(i, (d.path + ".txt").c_str());
    std::fprintf(stderr,
                 "[minicut] %2d %s v%d %u bytes cam %d rigid %d chars %d loc %d trig %d anims %d bad %d | fpsec %g group %d "
                 "flags 0x%X next %d goto %d door '%s' near %g far %g alpha %d rotate 0x%X | levels %s\n",
                 i, d.path.c_str(), c->version(), unsigned(c->size), c->word(4) ? 1 : 0, NuGCutRigidCount(*c),
                 NuGCutCharCount(*c), NuGCutLocatorCount(*c), NuGCutTriggerCount(*c), c->animations, c->bad_pointers,
                 d.fpsec, d.render_group, d.flags, d.next_cut, d.goto_level, d.door, d.blob_near, d.blob_far,
                 d.blob_alpha == 0xFF ? -1 : d.blob_alpha, d.rotate, levels[i].c_str());
  }
  std::fprintf(stderr, "[minicut] survey: %d of %d records with a file, %d bad pointers, %d listed by levels\n", files,
               kMinicuts, bad, listed);
  return 0;
}

void MinicutSetPlayed(int i, int v) {
  if (unsigned(i) < unsigned(kMinicuts)) g_played[i] = std::uint8_t(v);
}

}  // namespace lsw
