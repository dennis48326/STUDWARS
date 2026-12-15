// force.c: the Force objects, and config.c's blowup records (801177C0). See force.hpp.
#include "game/frame_end.hpp"
#include "game/force.hpp"
#include "game/level_sounds.hpp"
#include "game/head_turn.hpp"
#include "game/sfx.hpp"

#include "game/pickups.hpp"

#include "game/camera.hpp"
#include "game/character.hpp"
#include "game/creature.hpp"
#include "game/blasts.hpp"
#include "game/debris.hpp"
#include "game/emitters.hpp"
#include "game/gamepad.hpp"
#include "game/gcmem.hpp"
#include "game/hud.hpp"

#include "game/level.hpp"
#include "game/main.hpp"
#include "game/obstacles.hpp"
#include "game/parts.hpp"
#include "game/pushers.hpp"
#include "game/terrain.hpp"
#include "lsw/port.hpp"
#include "nu2/nufile.hpp"
#include "nu2/nugscn.hpp"
#include "nu2/numath.hpp"
#include "nu2/nuportal.hpp"
#include "nu2/nustring.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <array>
#include <string>

namespace lsw {

int CurrentLevelId();  // main.cpp: DAT_804093AC

namespace {

bool g_enabled = false;              // !world +0x57C
std::vector<ForceEntry> g_table;     // world +0x580 (+0x584 the count, +0x588 the type-6 count)
int g_type6 = 0;
std::vector<ForceObj> g_objs;        // world +0x58C / +0x590
std::vector<int> g_b_list;           // world +0x59C / +0x5A0: records with a "b" part
std::uint64_t g_visible[6] = {};     // world +0x5A8: the records' visibility at the first reset (0x180 bits)
bool g_visible_taken = false;        // world +0x5C8
int g_retake_group114 = -1, g_retake_group118 = -1;  // DAT_8040B114 / 118 (the original: group addresses)
int g_retake_shutter = -1;  // DAT_8040B11C (the obstacle shutter3; the port: its index)
std::vector<Blowup> g_blowups;       // world +0x5D4 / +0x5D8
float g_player_times[2][0x180] = {};  // world +0x5CC / +0x5D0 (the players' AI +0x81C)
int g_blowup_minikits = 0;           // world +0x5DC
// world +0x598: the type 8 groups (0xC0 x 0x210 bytes: 0x80 record pointers, +0x200 the count, +0x204 the
// centre). A type 8 record joins the group its entry's +8 names (8011F17C).
struct ForceGroup {
  std::vector<int> members;
  float centre[3] = {};
};
ForceGroup g_groups[0xC0];
std::uint8_t g_group_seen[0xC0];     // DAT_8040052C: a group's update ran this frame (8012228C clears it)
// The slide areas (types 10, 0x14..0x18), world +0x594: 8 x 0x14 bytes, by the entry's +8 (+0xA as a short).
struct ForceArea {
  std::uint8_t state = 0;    // +0x00: 3 busy (a record moving), 0 free; 1 / 2 (see area_push / area_pop)
  std::uint8_t count = 0;    // +0x01: records stacked
  std::uint8_t members = 0;  // +0x02: records in the area (8011F17C)
  std::uint8_t full = 0;     // +0x03: count == members
  float len = 0.0f;          // +0x04: the stacked records' sizes summed
  int top = -1;              // +0x08: the stack's top record (-1 none)
  Creature* user = nullptr;  // +0x10: the creature moving one (its +0xEEC)
};
ForceArea g_areas[8];
std::vector<int> g_area_list[8];     // DAT_8040049C (8 shorts an area) / DAT_8040051C (the counts)
std::uint64_t g_broken[6] = {};      // DAT_803ED4B0: records broken (80120EF8) since the level started (800CB8F0)
std::uint16_t g_saved_minikits = 0;  // world +0x1B4 +0x70: the blowup minikits found (saved state, idem)

void force_break(ForceObj& r, bool effects, int player);  // 80120EF8 (below)

bool trace() {
  static const bool t = std::getenv("LSW_TRACE_FORCE") != nullptr;
  return t;
}

// The display scene's instance i (0xD0 bytes) and its name (+0xB4).
const std::uint8_t* disp_inst(const NuGScn& s, int i) { return Rel(s.disp + 0x70) + i * 0xD0; }
int disp_count(const NuGScn& s) { return std::int32_t(be32(s.disp + 0x6C)); }
const char* inst_name(const std::uint8_t* inst) { return reinterpret_cast<const char*>(Rel(inst + 0xB4)); }

// 800133E4 -> +0x30: the instance's translation (its +0x00 matrix's fourth row).
void inst_pos(const NuSpecial& sp, float p[3]) {
  for (int k = 0; k < 3; ++k) p[k] = bef32(sp.inst + 0x30 + k * 4);
}

// 80066498: the display-scene instance whose name matches the first 0x13 characters (800076E4), -1 none.
int instance_by_name(const NuGScn* s, const char* name) {
  if (!s || !s->disp) return -1;
  const int n = disp_count(*s);
  for (int i = 0; i < n; ++i)
    if (std::strncmp(inst_name(disp_inst(*s, i)), name, 0x13) == 0) return i;
  return -1;
}

// The .for stream (8006F0BC, mode 1 with the byte swap on: the file is little-endian).
struct Stream {
  const std::uint8_t* p;
  const std::uint8_t* end;
  bool ok = true;
  std::uint32_t u32() {
    if (end - p < 4) return ok = false, 0u;
    const std::uint32_t v = p[0] | p[1] << 8 | p[2] << 16 | std::uint32_t(p[3]) << 24;
    p += 4;
    return v;
  }
  int i32() { return static_cast<std::int32_t>(u32()); }  // 8006F37C
  float f32() {                                            // 8006F28C
    const std::uint32_t v = u32();
    float f;
    std::memcpy(&f, &v, 4);
    return f;
  }
  std::uint8_t u8() {  // 8006F71C
    if (p >= end) return ok = false, 0;
    return *p++;
  }
  void bytes(void* dst, int n) {  // 8006F7E8
    if (end - p < n) {
      ok = false;
      std::memset(dst, 0, std::size_t(n));
      p = end;
      return;
    }
    std::memcpy(dst, p, std::size_t(n));
    p += n;
  }
};

// 80127770: the .for table.
void read_table(const LevelWorld& w) {
  const std::string name = w.base + ".for";
  const int size = NuFileSize(name.c_str());
  if (size <= 0) return;
  std::vector<std::uint8_t> buf(static_cast<std::size_t>(size));
  if (NuFileLoadBuffer(name.c_str(), buf.data(), size) != size) return;
  Stream s{buf.data(), buf.data() + buf.size()};
  const int version = s.i32();
  if (0x12 < version) {  // (the reader accepts below 0x13; the disc's files are 0x12)
    std::fprintf(stderr, "[force] %s: version %d not read\n", name.c_str(), version);
    return;
  }
  int count = s.i32();
  if (0x180 - static_cast<int>(g_table.size()) < count) count = 0x180 - static_cast<int>(g_table.size());
  const std::size_t first = g_table.size();
  for (int i = 0; i < count && s.ok; ++i) {
    ForceEntry e;
    char nm[20];
    s.bytes(nm, 20);
    nm[19] = 0;
    e.inst = instance_by_name(w.scene.get(), nm);
    e.type = s.i32();
    if (e.type == 6) ++g_type6;
    e.param = s.i32();
    if (e.type == 3) e.param = e.param / 10 * 10;
    if (1 < version) e.f0C = s.f32(), e.f10 = s.f32();
    if (2 < version) {
      static const int kBits[5] = {31, 30, 29, 28, 22};
      for (int b : kBits)
        if (s.u8()) e.bits14 |= 1u << b;
      e.f18 = s.f32();
      e.f1C = s.f32();
      e.f20 = s.f32();
      e.studs = s.i32();
      e.b28 = s.u8();
      if (e.f1C <= 0.0f) e.f1C = 0.4f;
    }
    if (version < 4) {
      e.range = 3.0f;
    } else {
      e.range = s.f32();
      if (e.range < 0.25f) e.range = 0.25f;
      if (100.0f < e.range) e.range = 100.0f;
    }
    if (4 < version)
      for (int b = 31; b >= 28; --b)
        if (s.u8()) e.bits34 |= 1u << b;
    if (6 <= version && s.u8()) e.bits34 |= 1u << 27;
    if (7 <= version) {
      if (s.u8()) e.bits34 |= 1u << 26;
      if (s.u8()) e.bits34 |= 1u << 25;
    }
    if (14 <= version && s.u8()) e.bits34 |= 1u << 24;
    if (version < 15) {
      e.bits14 |= 1u << 19;
    } else {
      if (s.u8()) e.bits14 |= 1u << 19;
      if (s.u8()) e.bits14 |= 1u << 18;
    }
    if (16 <= version) {
      if (s.u8()) e.bits14 |= 1u << 17;
      if (s.u8()) e.bits14 |= 1u << 16;
    }
    if (9 < version)
      for (float& f : e.f38) f = s.f32();
    e.f30 = version < 11 ? 100.0f : s.f32();
    if (12 <= version && s.u8()) e.bits14 |= 1u << 20;
    e.f44 = version < 13 ? 1.0f : s.f32();
    e.f48 = version < 17 ? 0.0f : s.f32();
    if (18 <= version) e.top4C = std::uint32_t(s.u8()) << 28;
    g_table.push_back(e);
  }
  if (!s.ok) std::fprintf(stderr, "[force] %s: ends early (%d entries)\n", name.c_str(), int(g_table.size() - first));
  // The studs (+0x24): to tens, 0..100000 (the first count entries of the table).
  for (std::size_t i = 0; i < g_table.size() && i < std::size_t(count); ++i) {
    int& v = g_table[i].studs;
    v = v / 10 * 10;
    if (v < 0) v = 0;
    if (100000 < v) v = 100000;
  }
}

bool find_special(const LevelWorld& w, NuSpecial& sp, const std::string& name) {
  return NuSpecialFind(w.scene.get(), &sp, name.c_str(), 1);  // (warns when missing, as the original)
}

bool area_type(int t) { return t == 10 || (0x14 <= t && t <= 0x18); }

}  // namespace

bool ForceEnabled() { return g_enabled; }
std::vector<ForceObj>& ForceObjects() { return g_objs; }
const std::vector<ForceEntry>& ForceTable() { return g_table; }
const std::vector<Blowup>& Blowups() { return g_blowups; }
int BlowupMinikits() { return g_blowup_minikits; }

void ForceWorldStart() {  // 800CB8F0: DAT_803ED4B0 (0x30 bytes) cleared
  std::memset(g_broken, 0, sizeof g_broken);
}

void ForceFree() {
  g_table.clear();
  g_objs.clear();
  g_b_list.clear();
  g_blowups.clear();
  g_type6 = g_blowup_minikits = 0;
  g_visible_taken = false;
  std::memset(g_visible, 0, sizeof g_visible);
}

float* ForcePlayerTimes(int player) { return g_player_times[player & 1]; }

void ForceLoad(const LevelWorld& w) {  // 801271A0 + 801270F8
  ForceFree();
  g_enabled = !(w.flags & 0x5000);  // world +0x57C
  // (world +0x1B4, the level's saved state: kept per level load here, no saves.)
  g_saved_minikits = 0;
  for (ForceArea& ar : g_areas) ar = ForceArea{};  // (world +0x594: allocated with the level, zeroed)
  if (!g_enabled) return;
  // 801270F8: +0x5A8 cleared, +0x5C8 = 0, the table reset (80127FBC: inst = type = -1, +0x584 = +0x588 = 0),
  // then "<base>.for".
  read_table(w);
  std::fprintf(stderr, "[force] %s.for: %d entries (%d of type 6)\n", w.base.c_str(), int(g_table.size()), g_type6);
}

void ForceBuild(const LevelWorld& w) {  // 8011F17C
  if (!g_enabled) return;
  g_objs.clear();  // (the records zeroed, their +0xE0..+0xE8 kept: not used here)
  g_b_list.clear();
  if (!w.scene || !w.scene->disp) return;
  // 80126A54(+0x594): each area's count, members, full and length cleared (not its state, top, user).
  for (ForceArea& ar : g_areas) ar.count = ar.members = ar.full = 0, ar.len = 0.0f;
  // The +0x598 groups cleared.
  for (ForceGroup& g : g_groups) g = ForceGroup{};
  for (std::size_t i = 0; i < g_table.size() && g_objs.size() != 0x180; ++i) {
    const ForceEntry& e = g_table[i];
    if (e.inst == -1) continue;
    const char* name = inst_name(disp_inst(*w.scene, e.inst));
    ForceObj r;
    r.index = static_cast<std::int16_t>(i);
    if (!NuSpecialFind(w.scene.get(), &r.sp, name, 1)) continue;
    r.name = name;
    r.entry = static_cast<int>(i);
    inst_pos(r.sp, r.pos);
    NuInstAnim* a = NuSpecialAnim(r.sp);
    if (a) {
      a->flags &= 0x07FFFFFFu;
      a->time = 1.0f;  // DAT_801ACB80
      a->rate = a->rate0;
    }
    r.flags &= 0xFEFC;
    r.portal = static_cast<std::uint8_t>(NuPortalRoomOfPoint(w.scene->portals, r.pos));  // 8001E430
    float lo[3], hi[3];
    NuSpecialBox(r.sp, lo, hi);  // 80013618
    for (int k = 0; k < 3; ++k)  // + the translation: the animation record's (+0x30), else the instance's
      r.half[k] = (hi[k] - lo[k]) * 0.5f + (a ? a->mtx[3][k] : r.pos[k]);
    r.range2 = e.range < 0.25f ? 0.0625f : (e.range <= 100.0f ? e.range * e.range : 10000.0f);
    NuSpecial s;
    if (find_special(w, s, std::string(name) + "_shadow")) {
      r.shadow = s;
      inst_pos(r.shadow, r.shadow_pos);  // (+0x40)
    }
    if (find_special(w, s, std::string(name) + "_decal")) {
      r.decal = s;
      NuSpecialSetVisible(r.decal, 0);
      r.flags &= 0xFDFF;
    }
    if (e.type == 0xB) {
      // The name up to and including its first '_' (all of it without one), then "b".
      std::string b;
      for (const char* p = name; *p; ++p) {
        b += *p;
        if (*p == '_') break;
      }
      b += "b";
      if (find_special(w, s, b)) {
        r.flags |= 4;
        r.part_b = s;
        NuSpecialSetVisible(r.part_b, 0);
        g_b_list.push_back(static_cast<int>(g_objs.size()));
      }
    }
    if (area_type(e.type)) {  // slides: offsets 0, size = the box's, +0xB0 none; the area's members + 1
      for (int k = 0; k < 3; ++k) r.slide[k] = 0.0f, r.size[k] = hi[k] - lo[k];
      r.area_next = -1;
      if (std::uint32_t(e.param) < 8) {
        ++g_areas[e.param].members;
        g_areas[e.param].top = -1;
      }
    }
    if (e.type == 8) {  // the group of the entry's +8 (at most 0x80 records); +0x6C = its address
      if (e.param != -1 && e.param < 0xC0 && g_groups[e.param].members.size() < 0x80)
        g_groups[e.param].members.push_back(static_cast<int>(g_objs.size()));
      r.group = e.param;
    }
    g_objs.push_back(r);
  }
}

namespace {
void area_push(ForceObj& r, ForceArea& ar, int type);  // 80126A84 (below)

// 8011F8E4: a record's animation record (its special +0x04, then its shadow +0x34) posed at its animation's last frame
// (the anim's +0x00 end time: 80016944 + 80018558 on the time's block's first node; identity without animation
// data), translated to the special's drawn position (80013550 +0x30), time (+0x4C) = that end. Quirks kept: the
// shadow's pose is computed but not stored (only its translation and time are), and both ends are read from the MAIN
// special's scene (+0x04's +0x50) by each record's own index.
void pose_end(ForceObj& r) {
  const NuGScn* main_scene = r.sp.scene;
  auto end_of = [&](const NuInstAnim& a) -> float {
    if (!main_scene || std::size_t(a.anim) >= main_scene->anims.size() || !main_scene->anims[std::size_t(a.anim)]) return 0.0f;
    return bef32(main_scene->anims[std::size_t(a.anim)]);
  };
  for (int pass = 0; pass < 2; ++pass) {
    NuSpecial& sp = pass == 0 ? r.sp : r.shadow;
    NuInstAnim* a = NuSpecialAnim(sp);  // 8001384C
    if (!NuSpecialExists(&sp) || !a) continue;
    float m[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};  // 8000DC10
    const NuGScn* s = sp.scene;
    const std::uint8_t* anim = s && std::size_t(a->anim) < s->anims.size() ? s->anims[std::size_t(a->anim)] : nullptr;
    if (anim) {
      NuAnimTime at;
      NuAnimTimeOf(bef32(anim), anim, at);  // 80016944(the end)
      if (const std::uint8_t* node = NuAnimFirstNode(anim, at)) NuAnimNodeMatrix(node, at, m);  // 80018558
    }
    if (pass == 0) std::memcpy(a->mtx, m, sizeof a->mtx);
    float d[4][4];
    NuSpecialMatrix(sp, d);  // 80013550
    for (int k = 0; k < 3; ++k) a->mtx[3][k] = d[3][k];
    a->time = end_of(*a);
  }
}

// 8012073C(r, 0): a record done. Type 8: every member of its group done (+0x20 |= 0x101) with its animation at the
// end and stopped (+0x4C = FLT_MAX, DAT_801ACC00). Else +0x20 |= 1 and, with an animation, the same; a slide type
// (10, 0x14..0x18) with an area (entry +8 >= 0) drawn at its build position (+0x10) moved by the area's length (+0x04):
// 0x14 +x, 0x15 -x, 10 +y, 0x16 -y, 0x17 +z, 0x18 -z.
void complete(ForceObj& r) {
  const ForceEntry& e = g_table[std::size_t(r.entry)];
  auto stop_at_end = [](NuSpecial& sp) {
    if (NuInstAnim* a = NuSpecialAnim(sp)) {
      a->time = 3.4028235e38f;
      a->flags &= 0x7FFFFFFFu;
      return true;
    }
    return false;
  };
  if (e.type == 8) {
    if (r.group >= 0 && r.group < 0xC0)
      for (int m : g_groups[r.group].members) {
        ForceObj& o = g_objs[std::size_t(m)];
        o.flags |= 0x101;
        stop_at_end(o.sp);
      }
    return;
  }
  r.flags |= 1;
  if (!stop_at_end(r.sp)) return;
  if (e.param < 0 || !area_type(e.type) || 8 <= e.param) return;
  const float L = g_areas[e.param].len;  // (world +0x594 + param x 0x14 +4)
  float m[4][4];
  NuSpecialMatrix(r.sp, m);  // 80013550
  for (int k = 0; k < 3; ++k) m[3][k] = r.pos[k];
  switch (e.type) {
    case 0x14: m[3][0] += L; break;
    case 0x15: m[3][0] -= L; break;
    case 10: m[3][1] += L; break;
    case 0x16: m[3][1] -= L; break;
    case 0x17: m[3][2] += L; break;
    case 0x18: m[3][2] -= L; break;
  }
  NuSpecialSetMatrix(r.sp, m);
}
}  // namespace

void ForceReset(const LevelWorld& w) {  // 8011FCCC
  if (!g_enabled) return;
  for (std::vector<int>& l : g_area_list) l.clear();  // DAT_8040049C (-1) / 8040051C (0)
  ForceBuild(w);  // 8011F17C (+0x5A0 = 0 first)
  if (!g_visible_taken) {  // the first time: which records are drawn (800131B8)
    for (std::size_t i = 0; i < g_objs.size(); ++i)
      if (g_objs[i].sp.inst && (be32(g_objs[i].sp.inst + 0xB8) & 2)) g_visible[i >> 6] |= 1ull << (i & 63);
    g_visible_taken = true;
  }
  for (std::size_t i = 0; i < g_objs.size(); ++i) {
    ForceObj& r = g_objs[i];
    NuSpecialSetVisible(r.sp, (g_visible[i >> 6] >> (i & 63)) & 1);
    // 80013550: the drawn matrix (instance +0x40) put back at the record's position.
    for (int k = 0; k < 3; ++k) {
      std::uint32_t v;
      std::memcpy(&v, &r.pos[k], 4);
      std::uint8_t* d = r.sp.inst + 0x70 + k * 4;
      d[0] = std::uint8_t(v >> 24), d[1] = std::uint8_t(v >> 16), d[2] = std::uint8_t(v >> 8), d[3] = std::uint8_t(v);
    }
    for (NuSpecial* sp : {&r.sp, &r.shadow})
      if (NuInstAnim* a = NuSpecialAnim(*sp)) {
        a->time = 1.0f;  // DAT_801ACBF0
        a->flags &= 0x07FFFFFFu;
      }
    if (NuSpecialExists(&r.decal)) {
      NuSpecialSetVisible(r.sp, 1);
      NuSpecialSetVisible(r.decal, 0);
    }
    r.flags = static_cast<std::uint16_t>(((r.flags | 3) ^ 3) | 0x4000);
    // +0x1C, +0x50..+0x58, +0x70, +0xA4, +0xF0 zeroed, +0xBD = 0xFF, +0xBE = 0, +0x68 = the entry's +0x20.
    // +0x22: -1, or with terrain (world +0x1C4) the platform built on its instance (800135B0 -> 8005A5F8).
    r.platform = TerrainActive() ? static_cast<std::int16_t>(TerrainPlatformOfId(NuSpecialPlatform(r.sp))) : -1;
    r.factor = 0.0f;
    r.slide[0] = r.slide[1] = r.slide[2] = 0.0f;
    r.t70 = 0.0f;
    r.bd = -1;
    r.be = 0;
    r.t68 = g_table[std::size_t(r.entry)].f20;
    r.user = nullptr;
    // A slide record joins its area's list (the original writes past 8 entries unchecked: not on the disc).
    if (const ForceEntry& e = g_table[std::size_t(r.entry)]; area_type(e.type) && std::uint32_t(e.param) < 8)
      g_area_list[e.param].push_back(static_cast<int>(&r - g_objs.data()));
  }
  for (int i : g_b_list) NuSpecialSetVisible(g_objs[std::size_t(i)].sp, 1);
  ObstaclesLinkForce(w);  // 80105A04
  // World +0x1B4 (801205AC's at the level's last end): a record whose +0xE0 bit is set is put back: types 0x19 /
  // 0x1A (or entry bits14 0x40000 with its +0x110 broken bit) broken again without effects (80120EF8(r, 0, -1)),
  // type 0xB hidden + 0x100, others done (8012073C(r, 0)). Then each area's saved stack (+0x140 / +0x150, bottom first)
  // is rebuilt: the first record whose entry +0x00 is the id (at most 0x180 looked at) posed at its end (8011F8E4),
  // after the first moved by the sizes below it summed (0x14 / 0x15: x by +0x5C, the shadow too; 10 / 0x16: y by +0x60;
  // 0x17 / 0x18: z by +0x64, the shadow too), stacked (80126A84) and done (+0x20 |= 1).
  if (LevelState* st = LevelStateOf(w)) {
    int put = 0, stacked = 0;
    for (std::size_t i = 0; i < g_objs.size(); ++i) {
      if (!((st->force_done[(i >> 6) & 3] >> (i & 0x3F)) & 1u)) continue;  // 8015B004
      ForceObj& r = g_objs[i];
      const ForceEntry& e = g_table[std::size_t(r.entry)];
      if (e.type == 0x19 || ((e.bits14 & 0x40000) && ((st->broken[(i >> 6) % 6] >> (i & 0x3F)) & 1u)) || e.type == 0x1A) {
        force_break(r, false, -1);  // 80120EF8(r, 0, -1)
      } else if (e.type == 0xB) {
        NuSpecialSetVisible(r.sp, 0);  // 80013200
        r.flags |= 0x100;
      } else {
        complete(r);  // 8012073C(r, 0)
      }
      ++put;
      if (trace()) std::fprintf(stderr, "[force] %d \"%s\" type %d put back done (level state)\n", r.index, r.name, e.type);
    }
    for (int a = 0; a < 8; ++a) {
      float acc = 0.0f;  // DAT_801ACBEC
      ForceObj* prev = nullptr;
      for (int k = 0; k < st->stack_n[a] && k < 8; ++k) {
        const int id = st->stack[a][k];
        if (id == -1) continue;
        std::size_t j = 0;
        while (j < g_objs.size() && g_table[std::size_t(g_objs[j].entry)].inst != id) ++j;
        if (0x180 <= j || j >= g_objs.size()) continue;
        ForceObj& r = g_objs[j];
        pose_end(r);  // 8011F8E4
        const int type = g_table[std::size_t(r.entry)].type;
        if (prev) {
          int axis = -1;
          bool shadow = false;
          if (type == 0x14 || type == 0x15) acc += prev->size[0], axis = 0, shadow = true;
          else if (type == 10 || type == 0x16) acc += prev->size[1], axis = 1;
          else if (type == 0x17 || type == 0x18) acc += prev->size[2], axis = 2, shadow = true;
          if (axis >= 0) {
            float m[4][4];
            NuSpecialMatrix(r.sp, m);  // 80013550
            m[3][axis] += acc;
            NuSpecialSetMatrix(r.sp, m);
            if (shadow && NuSpecialExists(&r.shadow)) {
              NuSpecialMatrix(r.shadow, m);
              m[3][axis] += acc;
              NuSpecialSetMatrix(r.shadow, m);
            }
          }
        }
        area_push(r, g_areas[a], type);  // 80126A84(r, areas, a, type)
        r.flags |= 1;
        prev = &r;
        ++stacked;
      }
    }
    if (trace() && (put || stacked))
      std::fprintf(stderr, "[force] reset: %d records put back done, %d restacked (level state)\n", put, stacked);
  }
  if (trace())
    for (const ForceObj& r : g_objs)
      std::fprintf(stderr, "[force] %d \"%s\" type %d param %d range %.2f portal %d flags %04X at (%.3f %.3f %.3f) "
                   "bits %08X/%08X wait %.2f push %.2f%s%s%s\n", r.index,
                   r.name, g_table[std::size_t(r.entry)].type, g_table[std::size_t(r.entry)].param,
                   g_table[std::size_t(r.entry)].range, r.portal == 0xFF ? -1 : r.portal, r.flags, r.pos[0], r.pos[1],
                   r.pos[2], g_table[std::size_t(r.entry)].bits14, g_table[std::size_t(r.entry)].bits34, g_table[std::size_t(r.entry)].f20, g_table[std::size_t(r.entry)].f30,
                   NuSpecialExists(&r.shadow) ? " shadow" : "", NuSpecialExists(&r.decal) ? " decal" : "",
                   (r.flags & 4) ? " b" : "");
  std::fprintf(stderr, "[force] %d force objects\n", static_cast<int>(g_objs.size()));
}

void ForceStoreState(const LevelWorld& w) {  // 801205AC
  if (!g_enabled) return;  // (world +0x57C)
  LevelState* st = LevelStateOf(w);
  if (!st) return;
  for (std::uint64_t& b : st->force_done) b = 0;
  std::memset(st->stack, 0, sizeof st->stack);
  std::memset(st->stack_n, 0, sizeof st->stack_n);
  for (std::size_t i = 0; i < g_objs.size(); ++i)
    if (g_objs[i].flags & 0x101) st->force_done[(i >> 6) & 3] |= 1ull << (i & 0x3F);
  for (int a = 0; a < 8; ++a) {
    const ForceArea& ar = g_areas[a];
    st->stack_n[a] = ar.count;
    int r = ar.top;
    for (int k = int(ar.count) - 1; r >= 0 && std::size_t(r) < g_objs.size() && k >= 0; --k) {
      if (k < 8) st->stack[a][k] = std::int16_t(g_table[std::size_t(g_objs[std::size_t(r)].entry)].inst);
      r = g_objs[std::size_t(r)].area_next;  // (+0xB0)
    }
  }
  if (trace()) {
    int n = 0;
    for (std::uint64_t b : st->force_done)
      for (int k = 0; k < 64; ++k) n += int((b >> k) & 1u);
    int k = 0;
    for (std::uint8_t c : st->stack_n) k += c;
    std::fprintf(stderr, "[force] level end: %d records done kept, %d stacked\n", n, k);
  }
}

int ForceFind(const char* name) {  // 8012724C (by name: 80007DA4)
  if (!g_enabled || !name) return -1;
  for (std::size_t i = 0; i < g_objs.size(); ++i)
    if (g_objs[i].name && NuStrICmp(g_objs[i].name, name) == 0) return static_cast<int>(i);
  return -1;
}

int ForceFindSpecial(const NuSpecial& sp) {  // 8012724C (by special: 80013890)
  if (!g_enabled || !sp.inst) return -1;
  for (std::size_t i = 0; i < g_objs.size(); ++i)
    if (g_objs[i].sp.inst == sp.inst && g_objs[i].sp.scene == sp.scene) return static_cast<int>(i);
  return -1;
}

// ---- 801177C0: blowup_start .. blowup_end ----
namespace {

bool alnum_(unsigned c) { return c - 'a' < 26 || c - 'A' < 26 || c - '0' < 10 || c == '_'; }

int read_name(const char* p, char* out) {  // (up to 0x1F characters, stopping at '"')
  int n = 0;
  unsigned c = static_cast<unsigned char>(*p);
  if (c != '"')
    while (alnum_(c)) {
      out[n] = p[n];
      ++n;
      if (0x1E < n) break;
      c = static_cast<unsigned char>(p[n]);
      if (c == '"') break;
    }
  out[n] = 0;
  return n;
}

// key<float> (800077E8's reader: digits, one '.', '-' first). False when no number follows.
bool key_float(const char* text, const char* key, float& v) {
  const char* p = NuStrIStr(text, key);
  if (!p) return false;
  p += std::strlen(key);
  char buf[64];
  int n = 0;
  bool dot = false;
  for (;;) {
    const unsigned char c = static_cast<unsigned char>(p[n]);
    if (9 < unsigned(c - '0') && (c != '.' || dot)) {
      if (n != 0) break;
      if (c != '-') {
        std::fprintf(stderr, "[force] blowup %s without a number (the original reuses a stale value)\n", key);
        return false;
      }
    }
    if (c == '.') dot = true;
    if (n == 63) break;
    buf[n] = static_cast<char>(c);
    ++n;
  }
  buf[n] = 0;
  v = static_cast<float>(std::atof(buf));
  return true;
}

// key"name": the name when one follows.
bool key_name(const char* text, const char* key, char* out) {
  const char* p = NuStrIStr(text, key);
  return p && read_name(p + std::strlen(key), out) > 0;
}

// "<str>" at exactly p (80007CA8 finds it there).
bool at(const char* p, const char* str) { return NuStrIStr(p, str) == p; }

}  // namespace

void BlowupsConfigure(LevelWorld& w) {  // 801177C0
  g_blowups.clear();
  g_blowup_minikits = 0;
  const char* text = ConfigText();
  if (!text || !g_enabled) return;  // (the records need force objects: none without the Force)
  static const char kStart[] = "blowup_start", kEnd[] = "blowup_end";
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
    q = end;  // (the search goes on from the end marker)
    const std::string block(body, end);  // (the original writes a 0 at the end, then restores it)
    const char* b = block.c_str();
    char name[0x20];
    Blowup r;
    if (!key_name(b, "force_name=\"", name)) continue;
    r.force = ForceFind(name);
    if (r.force < 0) continue;  // (the record is dropped)
    // obj="<name>" then any of ,off ,on ,obstacle_trigger ,force_trigger.
    for (const char* p = b; (p = NuStrIStr(p, "obj=\"")) != nullptr;) {
      const char* n0 = p + 5;
      const int n = read_name(n0, name);
      if (n <= 0) {
        p = n0;
        continue;
      }
      BlowupPart part;
      const char* t = n0 + n + 1;
      for (;;) {
        if (at(t, ",off")) part.flags |= 1, t += 4;
        else if (at(t, ",on")) part.flags |= 2, t += 3;
        else if (at(t, ",obstacle_trigger")) part.flags |= 4, t += 17;
        else if (at(t, ",force_trigger")) part.flags |= 8, t += 14;
        else break;
      }
      bool exists;
      if (part.flags & 4) {
        part.obstacle = ObstacleIndex(name);  // 80108E6C
        exists = part.obstacle >= 0;
      } else if (part.flags & 8) {
        part.force = ForceFind(name);  // 8012724C
        exists = part.force >= 0;
      } else {
        exists = NuSpecialFind(w.scene.get(), &part.sp, name, 1);
      }
      if (exists) r.parts.push_back(part);  // 800130F4 (+0x08 += 0x10, +0x0A += 1)
      p = n0 + n + 1;
    }
    if (key_name(b, "sfx=\"", name)) r.sfx = SfxFind(name);  // 8006B244
    if (key_name(b, "deb_name=\"", name) && name[0])  // (a name of 1 or more characters)
      r.debris = static_cast<std::int16_t>(EffectFind(LevelEffects(w), name));  // 8009587C(world +0x1B8)
    if (key_name(b, "part_effect_name=\"", name) && name[0])
      r.effect = static_cast<std::int16_t>(PartEffectFind(LevelPartEffects(w), name));  // 8010B6FC(world +0x1BC)
    float v;
    if (key_float(b, "player_speed=", v)) r.player_speed = v;
    if (key_float(b, "magnitude=", v) && 0.0f < v) r.magnitude = v;
    if (key_float(b, "gravity=", v)) r.gravity = v;
    if (NuStrIStr(b, "no_terrain")) r.flags |= 1;
    if (NuStrIStr(b, "sphere")) r.flags |= 2;
    if (key_float(b, "add_within_bounds=", v)) r.within = std::fabs(v);
    if (NuStrIStr(b, "add_explosion")) r.flags |= 4;
    if (NuStrIStr(b, "add_push_explosion")) r.flags |= 0x14;
    if (key_float(b, "explode_radius=", v)) r.radius = std::fabs(v);
    if (NuStrIStr(b, "minikit")) {
      r.flags |= 8;
      ++g_blowup_minikits;
    }
    // sfx != -1: 800E3928(world, the record's +0x10, 0, sfx), the level's sound users.
    if (r.sfx != -1 && r.force >= 0 && std::size_t(r.force) < g_objs.size())
      LevelSoundUserAdd(w, g_objs[std::size_t(r.force)].pos, nullptr, r.sfx);
    g_blowups.push_back(std::move(r));
  }
  if (trace())
    for (const Blowup& r : g_blowups) {
      std::fprintf(stderr, "[force] blowup \"%s\" flags %02X parts", g_objs[std::size_t(r.force)].name, r.flags);
      for (const BlowupPart& p : r.parts)
        std::fprintf(stderr, " %s(%02X)",
                     (p.flags & 4) ? Obstacles()[std::size_t(p.obstacle)].name
                     : (p.flags & 8) ? g_objs[std::size_t(p.force)].name
                                     : reinterpret_cast<const char*>(Rel(p.sp.inst + 0xB4)),
                     p.flags);
      std::fprintf(stderr, "\n");
    }
  if (!g_blowups.empty())
    std::fprintf(stderr, "[force] %d blowups (%d minikits)\n", static_cast<int>(g_blowups.size()), g_blowup_minikits);
}

// ---- Part 20: the Force use (force.c 8012228C, 80125108, 80124930, 801258B4, 801269AC; 800F3A84) ----
namespace {

std::uint32_t g_rand = 0x3039;     // DAT_80409134
float g_dt = 1.0f / 60.0f;         // DAT_80408E9C (set by ForceUpdate each frame)
std::vector<int> g_nearby;         // DAT_803FFE9C / DAT_8040B23C (801269AC)
std::uint8_t g_sound_once[0x180];  // DAT_804011EC: a record's done sound played (by entry index)
// 801237E4's "played" flags: DAT_804005EC by record index, DAT_80400BEC by group (type 8; 8012184C clears it by
// the record's +0xAC); both cleared by 80126FDC (ForceBuildLevel).
std::int32_t g_rec_played[0x180];
std::int32_t g_group_played[0x180];
// World +0x1E04: the level's default Force sounds by entry +0x4C's top nibble (0 sfx_default=, 1 sfx_default_form=,
// 2 sfx_default_switch=, 3 sfx_default_null=), copied from the world by ForceSoundsConfigure.
int g_sfx_default[4] = {};

const ForceEntry& entry_of(const ForceObj& r) { return g_table[std::size_t(r.entry)]; }
bool valid(int i) { return 0 <= i && std::size_t(i) < g_objs.size(); }

void put_bef32(std::uint8_t* p, float v) {
  std::uint32_t u;
  std::memcpy(&u, &v, 4);
  p[0] = std::uint8_t(u >> 24), p[1] = std::uint8_t(u >> 16), p[2] = std::uint8_t(u >> 8), p[3] = std::uint8_t(u);
}

// The instance animation's own length (scene +0x50[record +0x5C]: the format-2 animation's first float).
float anim_end(const NuSpecial& sp, const NuInstAnim& a) {
  const NuGScn* s = sp.scene;
  if (!s || std::size_t(a.anim) >= s->anims.size() || !s->anims[std::size_t(a.anim)]) return 0.0f;
  return bef32(s->anims[std::size_t(a.anim)]);
}
bool playing(const NuInstAnim& a) { return (a.flags & 0x80000000u) != 0; }
bool sp_drawn(const NuSpecial& sp) { return sp.inst && (be32(sp.inst + 0xB8) & 2); }  // 800131B8
bool anim_data(const NuSpecial& sp, const NuInstAnim& a) {  // scene +0x50[record +0x5C] != 0
  const NuGScn* s = sp.scene;
  return s && std::size_t(a.anim) < s->anims.size() && s->anims[std::size_t(a.anim)];
}

// +0x6C: a type 8 record's group. (An entry +8 of -1 or past 0xBF gives an address outside the table, whose
// count the original reads from whatever lies there: STAND-IN, no group.)
ForceGroup* group_of(const ForceObj& r) {
  return (r.group >= 0 && r.group < 0xC0) ? &g_groups[r.group] : nullptr;
}

// 80013550 -> +0x30: the drawn translation (instance +0x70); 80126EC8: put at base + d along the type's axis
// (10 +y, 0x14 +x, 0x15 -x, 0x16 -y, 0x17 +z, 0x18 -z; other types: base).
void place(NuSpecial& sp, const float base[3], float d, int type) {
  if (!sp.inst) return;
  float p[3] = {base[0], base[1], base[2]};
  switch (type) {
    case 10: p[1] += d; break;
    case 0x14: p[0] += d; break;
    case 0x15: p[0] -= d; break;
    case 0x16: p[1] -= d; break;
    case 0x17: p[2] += d; break;
    case 0x18: p[2] -= d; break;
    default: break;
  }
  for (int k = 0; k < 3; ++k) put_bef32(sp.inst + 0x70 + k * 4, p[k]);
}
// 80126E74: the drawn translation (+0x70) = the instance's own (+0x30).
void place_own(NuSpecial& sp) {
  if (!sp.inst) return;
  for (int k = 0; k < 3; ++k) put_bef32(sp.inst + 0x70 + k * 4, bef32(sp.inst + 0x30 + k * 4));
}

// The slide offset this type uses (the others are zeroed): +0x54 (y) for types below 0x14, 0x16 and above
// 0x18; +0x50 (x) for 0x14 / 0x15; +0x58 (z) for 0x17 / 0x18.
float& slide_of(ForceObj& r, int type) {
  if (type == 0x14 || type == 0x15) {
    r.slide[1] = r.slide[2] = 0.0f;
    return r.slide[0];
  }
  if (type == 0x17 || type == 0x18) {
    r.slide[0] = r.slide[1] = 0.0f;
    return r.slide[2];
  }
  r.slide[0] = r.slide[2] = 0.0f;
  return r.slide[1];
}

// +0x1C toward a target at 5 a second (DAT_801ACC8C / DAT_801ACCF8), not past it.
void ease(float& f, float target) {
  if (f <= target) {
    if (f < target) {
      f += g_dt * 5.0f;
      if (target < f) f = target;
    }
  } else {
    f -= g_dt * 5.0f;
    if (f < target) f = target;
  }
}

// Test hook (not in the original): LSW_TRACE_FORCE_SOUNDS prints the Force records' plays.
bool trace_sounds() {
  static const bool t = std::getenv("LSW_TRACE_FORCE_SOUNDS") != nullptr;
  return t;
}

void sound(int id, const float* at, const char* what) {  // 8006DE5C(id, at) (mostly the record's centre, +0xD4)
  if (trace_sounds() && id != -1) std::fprintf(stderr, "[force sound] %d (%s)\n", id, what);
  if (id != -1) SfxPlayId(id, at);
}
void sound_name(const char* name, const float* at, const char* what) {  // 8006DCD4(name, at)
  if (trace_sounds()) std::fprintf(stderr, "[force sound] \"%s\" (%s)\n", name, what);
  SfxPlayName(name, at);
}

// World +0x1E04 + n x 4. (n > 3 reads on into the world: +0x1E14, its last word, is 0; no entry was seen with one.)
int default_sfx(std::uint32_t top4C) {
  const std::uint32_t n = top4C >> 28;
  return n < 4 ? g_sfx_default[n] : 0;
}
// World +0x598 + g x 0x210 + 0x204: the group's centre (8012228C).
const float* group_centre(int g) {
  static const float none[3] = {};
  return (0 <= g && g < 0xC0) ? g_groups[g].centre : none;
}

// 801236A8(i, rec, once): a moving group member (type 8) with no sound of its own (+0xE0 -1): the level's default
// sound of its kind at the group's centre, once per group a frame (once[] by the entry's +8) for a looped sample,
// once until it stops for a one-shot (by record); none -> "LegoForm" at the record's centre, once per group.
void group_default_sound(int i, ForceObj& r, std::int16_t* once) {
  const ForceEntry& e = entry_of(r);
  const int g = e.param;
  const int id = default_sfx(e.top4C);
  if (id == -1) {
    if (once[g]) return;
    sound_name("LegoForm", r.half, "Force group form");  // 8006DCD4(s_LegoForm_801ACCA0, +0xD4)
  } else if (!SfxLoops(id)) {  // 8006DEB8
    if (g_rec_played[i]) return;
    sound(id, group_centre(g), "Force group default");
    g_rec_played[i] = 1;
    return;
  } else {
    if (once[g]) return;
    sound(id, group_centre(g), "Force group default (loop)");
  }
  once[g] = 1;
}

// 801237E4(i, rec, once) (8012228C, each record after its place): the record's moving sound. Only type 0x19 or
// entries with +0x34 bits 0x90000000 and without +0x14 bit 0x400000 (else 0). While its animation plays (+0x50 < 0)
// past time 1 (DAT_801ACCAC; type 0x19 also when not playing): its own sound (+0xE0) -- a looped sample every frame
// (type 8: once per group a frame, at the group's centre), a one-shot once (per record; type 8 per group) until
// the record stops, which clears the flag. Without its own sound: the level's default by entry +0x4C's top nibble
// (3 = none; type 8 by 801236A8); a default of -1 plays "LegoForm" every frame.
int record_sounds(int i, ForceObj& r, std::int16_t* once) {
  const ForceEntry& e = entry_of(r);
  const bool not19 = e.type != 0x19;
  if (not19 && (!(e.bits34 & 0x90000000u) || (e.bits14 & 0x400000u))) return 0;
  const NuInstAnim* a = NuSpecialAnim(r.sp);  // 8001384C
  if (!a && not19) return 1;
  if (r.snd_e0 == -1) {
    if ((e.top4C >> 28) == 3) return 1;
    if (!a) return 1;
    if (playing(*a)) {
      if (a->time <= 1.0f) return 1;  // DAT_801ACCAC
      if (e.type == 8) {
        group_default_sound(i, r, once);  // 801236A8
        return 1;
      }
      const int id = default_sfx(e.top4C);
      if (id == -1) {
        sound_name("LegoForm", r.half, "Force form");  // 8006DCD4
        return 1;
      }
      if (SfxLoops(id)) {
        sound(id, r.half, "Force default (loop)");
        return 1;
      }
      if (g_rec_played[i]) return 1;
      sound(id, r.half, "Force default");
      g_rec_played[i] = 1;
      return 1;
    }
  } else {
    if ((a && playing(*a)) || !not19) {
      if ((!a || a->time <= 1.0f) && not19) return 1;
      if (SfxLoops(r.snd_e0)) {
        if (e.type != 8) {
          sound(r.snd_e0, r.half, "Force moving (loop)");
          return 1;
        }
        if (once[e.param]) return 1;
        sound(r.snd_e0, group_centre(e.param), "Force group moving (loop)");
        once[e.param] = 1;
        return 1;
      }
      if (e.type == 8) {
        if (g_group_played[e.param & 0x17F]) return 1;
        sound(r.snd_e0, group_centre(e.param), "Force group moving");
        g_group_played[e.param & 0x17F] = 1;
        return 1;
      }
      if (g_rec_played[i]) return 1;
      sound(r.snd_e0, r.half, "Force moving");
      g_rec_played[i] = 1;
      return 1;
    }
    if (!a || playing(*a)) return 1;
  }
  // Stopped: its flag cleared (type 8: the group's).
  if (e.type == 8) g_group_played[e.param & 0x17F] = 0;
  else g_rec_played[i] = 0;
  return 1;
}

// 8013CBAC from a Force record (80121698 / 80123D94 / 801240F4 / 80124B88 / 80125298 / 801257F8 / 80125E48):
// with the entry's studs (+0x24) or its +0x28 byte: the entry's studs and a heart by 8013EDCC, from the box centre
// (+0xD4) about the entry's normal (+0x38), scaled by its +0x44, at random by its bit 19. (f1 5 / 0: unused.)
void throw_studs(ForceObj& r, int player) {
  const ForceEntry& e = entry_of(r);
  if (0 < e.studs || e.b28)
    PickupsSpawn(e.f44, 2000000.0f, e.studs, PickupsHeartsForKill(), r.half, e.f38, player, nullptr,
                 int((e.bits14 >> 19) & 1));
}

// The studs once (+0xAF); in a vehicle area (DAT_8040AFB8) not when the record's broken bit (803ED4B0 by +0xAC,
// 8015B004: a 64-bit shift) is set.
bool broken_bit(int idx) {
  const int w = (idx < 0 ? idx + 0x3F : idx) >> 6;
  return ((g_broken[w] >> (idx & 0x3F)) & 1u) != 0;
}
void give_studs(ForceObj& r) {
  if (AreaFlag1() && broken_bit(r.index)) return;
  if (r.studs_given) return;
  throw_studs(r, -1);
  r.studs_given = 1;
}

// The user let go (80124930 / 80125108): rumble (800AC020) for a player's first completion, 80103590(c, 0),
// its +0x620 = 0, +0xA8 = 0.
void release_user(ForceObj& r) {
  Creature* c = r.user;
  if (!c) return;
  if (!(r.flags & 0x80) && (c->f20c & 0x1000000u) && !(r.flags & 1)) {}  // (800AC020: sustain = fade = 0, no rumble)
  CreatureSpecialEnd(*c);  // 80103590(c, 0)
  c->ai.force_target = -1;
  r.user = nullptr;
}

// The shadow follows (80124930 / 8012228C): playing at the record's factor, at its position + the slide
// (not for types 10 / 0x16).
void shadow_follow(ForceObj& r, float d, int type) {
  if (!NuSpecialExists(&r.shadow)) return;
  NuInstAnim* s = NuSpecialAnim(r.shadow);
  if (!s) return;
  s->flags |= 0x80000000u;
  s->rate = s->rate0 * r.factor;
  if (type != 10 && type != 0x16) place(r.shadow, r.shadow_pos, d, type);
}

// 80124930: a type 5 / 9 record held (its animation to the end, then done). Only types 5 / 9 come here, so
// the slide-area branches (types 10, 0x14..0x18) are dead.
void hold_anim(ForceObj& r, float& slide) {
  NuInstAnim* a = NuSpecialAnim(r.sp);
  const ForceEntry& e = entry_of(r);
  const int type = e.type;
  const float end = anim_end(r.sp, *a);
  if (r.flags & 0x80) {  // (already at its end when taken: back toward the start)
    if (a->time <= 1.0f || (r.flags & 1)) return;
    a->flags |= 0x80000000u;
    slide = 0.0f;
    ease(r.factor, -1.0f);  // DAT_801ACD00
    a->rate = a->rate0 * r.factor;
    place(r.sp, r.pos, slide, type);
    shadow_follow(r, slide, type);
    return;
  }
  if (playing(*a) || a->time < end) {
    if (r.flags & 1) return;
    a->flags |= 0x80000000u;
    ease(r.factor, 1.0f);  // DAT_801ACCF0
    slide = 0.0f;
    a->rate = a->rate0 * r.factor;
    shadow_follow(r, slide, type);
    g_sound_once[std::size_t(r.index) & 0x17F] = 0;
    return;
  }
  if (!(r.flags & 1)) {  // stopped at its end: done
    r.t68 = e.f20;
    if (!(e.bits14 & 0x100000)) {
      release_user(r);
      r.flags = static_cast<std::uint16_t>((r.flags & 0xFF05) | 1);
    } else {
      r.flags |= 1;
    }
    if (trace()) std::fprintf(stderr, "[force] %d \"%s\" done (held; back after %.2f)\n", r.index, r.name, r.t68);
    give_studs(r);
    if (r.snd_e4 != -1 && !g_sound_once[std::size_t(r.index) & 0x17F]) {
      g_sound_once[std::size_t(r.index) & 0x17F] = 1;
      sound(r.snd_e4, r.half, "Force object done");
    }
  }
  if (!(e.bits14 & 0x100000)) r.flags &= 0xFFFD;
}

// 80126D14(0, 0, 0): the record shaken by up to 0.025 around its position (800B9ED4 x 1/65536 x 0.05 - 0.025),
// with "LegShakeL" (or +0xE0).
void shake(ForceObj& r) {
  if (!r.sp.inst) return;
  for (int k = 0; k < 3; ++k) {
    const float j = float(GameRand()) * 1.5259022e-05f * 0.05f - 0.025f;  // DAT_801ACDA0 / A4 / A8
    put_bef32(r.sp.inst + 0x70 + k * 4, r.pos[k] + j);
  }
  if (r.snd_e0 == -1) SfxPlayName("LegShakeL", r.cur);  // 8006DCD4(.., +0x78)
  else sound(r.snd_e0, r.cur, "Force shake");  // (+0x78)
}

// A group member let go and put back to its start (8012184C): done for a moment (the user released as
// 80124930 does), then 0xFEFE clears it again, its animation played backward at factor 0.
void group_member_back(ForceObj& o) {
  release_user(o);
  o.flags = static_cast<std::uint16_t>((o.flags & 0xFF05) | 1);
  o.flags &= 0xFEFE;
  if (NuInstAnim* b = NuSpecialAnim(o.sp)) {
    b->flags |= 0x80000000u;
    b->rate = -b->rate0;
    o.factor = 0.0f;  // DAT_801ACC58
  }
}

// 8012184C: a type 8 record's group, once a frame per group (8012228C, DAT_8040052C), from any member.
void group_update(ForceObj& r) {
  if (!sp_drawn(r.sp)) return;
  ForceGroup* g = group_of(r);
  NuInstAnim* a = NuSpecialAnim(r.sp);
  const ForceEntry& e = entry_of(r);
  if ((e.bits34 & 0x90000000u) && 0 <= e.param && e.param < 0xC0) g_group_seen[e.param] = 1;
  if (!a || !g || g->members.empty()) return;
  const std::uint16_t f = r.flags;
  if (!(f & 1)) {
    if (!(e.bits34 & 0x90000000u) || (f & 3)) return;
    if (!playing(*a)) {
      if (1.0f < a->time && !r.user) {  // DAT_801ACC60: stopped past the start, nobody on it: all back
        for (int m : g->members) {
          ForceObj& o = g_objs[std::size_t(m)];
          if (NuInstAnim* b = NuSpecialAnim(o.sp)) {
            o.flags &= 0xFFFE;
            b->flags |= 0x80000000u;
            b->rate = -b->rate0;
            o.factor = -1.0f;  // DAT_801ACC64
          }
        }
        return;
      }
      if (!(f & 0x4000) && a->time <= 1.0f) {
        r.flags = f | 0x4000;
        sound(r.snd_e8, r.half, "Force group back");
        g_rec_played[std::size_t(r.index) & 0x17F] = 0;  // DAT_804005EC / 80400BEC[+0xAC] = f & 0x4000 (0)
        g_group_played[std::size_t(r.index) & 0x17F] = 0;
      }
      // Every drawn member stopped past its start (the user's group, or none at the start):
      int drawn = 0, past = 0;
      ForceObj* last = nullptr;
      for (int m : g->members) {
        ForceObj& o = g_objs[std::size_t(m)];
        if (sp_drawn(o.sp)) ++drawn;
        if (NuInstAnim* b = NuSpecialAnim(o.sp); b && 1.0f < b->time) ++past;
        last = &o;
      }
      NuInstAnim* la = NuSpecialAnim(last->sp);
      if (past != drawn || drawn == 0) return;
      if (!(g_objs[std::size_t(g->members[0])].flags & 2)) {
        // Not held (the first member's +0x20 & 2): back. The original restarts the LAST member's animation
        // for every member (its loop keeps the one record), and zeroes each member's factor.
        for (int m : g->members) {
          if (la) {
            la->flags |= 0x80000000u;
            la->rate = -la->rate0;
          }
          g_objs[std::size_t(m)].factor = 0.0f;  // DAT_801ACC58
        }
        return;
      }
      // Held: members at their ends are done (the user let go); every animation set backward (not started).
      for (int m : g->members) {
        ForceObj& o = g_objs[std::size_t(m)];
        o.flags &= 0xFFFC;
        if (NuInstAnim* b = NuSpecialAnim(o.sp); b && anim_data(o.sp, *b)) {
          if (anim_end(o.sp, *b) <= b->time) {
            release_user(o);
            o.flags = static_cast<std::uint16_t>((o.flags & 0xFF05) | 1);
            if (trace()) std::fprintf(stderr, "[force] %d \"%s\" done (group %d)\n", o.index, o.name, o.group);
          }
          b->rate = -b->rate0;
        }
        o.factor = 0.0f;
      }
      return;
    }
    // Playing: each member (once by entry) moving while it plays, eased back (-1, 5 a second) when free.
    // (Level 0x39 with DAT_803EAEC4's group first clamps the factor to 0: DAT_803EAEC4 is set by nothing
    // ported, so never.)
    std::uint8_t seen[0x180] = {};
    for (int m : g->members) {
      ForceObj& o = g_objs[std::size_t(m)];
      if (seen[std::size_t(o.index) % 0x180]) continue;
      NuInstAnim* b = NuSpecialAnim(o.sp);
      NuSpecialSetMoving(o.sp, (b && playing(*b)) ? 1 : 0);  // 80013268
      if ((o.flags & 3) == 0 && b && playing(*b)) {
        ease(o.factor, -1.0f);  // DAT_801ACC64 at DAT_801ACC68
        b->rate = b->rate0 * o.factor;
        seen[std::size_t(o.index) % 0x180] = 1;
      }
    }
    return;
  }
  // Done: wait while the user holds the button (+0x61C +4 & 0x80) or is in state 9.
  if (!r.user) {
    if (f & 2) r.flags = f & 0xFFFC;
    place_own(r.sp);  // 80126E74
  } else {
    if (r.user->ai.pad && (r.user->ai.pad->held & 0x80)) return;
    if (r.user->ai.state == 9) return;
    if (!(r.flags & 2)) place_own(r.sp);
  }
  if (e.f20 <= 0.0f) {  // (DAT_801ACC58) no wait: all back now
    for (int m : g->members) group_member_back(g_objs[std::size_t(m)]);
    if (trace()) std::fprintf(stderr, "[force] group %d goes back\n", r.group);
    return;
  }
  std::uint8_t seen[0x180] = {};
  int n = 0;
  for (int m : g->members) {  // each member's +0x68 runs down (once by entry); all out: all back
    ForceObj& o = g_objs[std::size_t(m)];
    if (seen[std::size_t(o.index) % 0x180]) continue;
    o.t68 -= g_dt;
    seen[std::size_t(o.index) % 0x180] = 1;
    if (o.t68 <= 0.0f) ++n;
  }
  if (n == static_cast<int>(g->members.size()) && 0 < n) {
    for (int m : g->members) group_member_back(g_objs[std::size_t(m)]);
    if (trace()) std::fprintf(stderr, "[force] group %d goes back (after its wait)\n", r.group);
  }
}

// 80123B34: a type 8 record held (80125108): every member of its group follows the held one's +0x20 & 2 and
// plays forward (factor eased to +1 at 5 a second) until it stops past its start; then done.
void group_hold(ForceObj& r) {
  ForceGroup* g = group_of(r);
  if (!g) return;
  bool sounded = false;
  for (int m : g->members) {
    ForceObj& o = g_objs[std::size_t(m)];
    o.flags = (r.flags & 2) ? static_cast<std::uint16_t>(o.flags | 0x1002) : static_cast<std::uint16_t>(o.flags & 0xEFFD);
    NuInstAnim* b = NuSpecialAnim(o.sp);
    if (!b) continue;
    // (DAT_80409980 = (time - 1) / (end - 1), the progress: read by nothing ported.)
    const ForceEntry& oe = entry_of(o);
    if (!(oe.bits34 & 0xB0000000u) || playing(*b) || b->time <= 1.0f) {  // DAT_801ACCB4
      if (o.flags & 1) continue;
      o.flags &= 0xBFFF;
      b->flags |= 0x80000000u;
      // (Level 0x39 with r == DAT_803EAEC4: the factor 1 at once; DAT_803EAEC4 is 0 here.)
      ease(o.factor, 1.0f);  // DAT_801ACCB4 at DAT_801ACCBC
      b->rate = b->rate0 * o.factor;
      continue;
    }
    if (o.flags & 1) continue;
    if (0.0f < oe.f20) o.t68 = oe.f20;  // DAT_801ACCB0
    if (!(oe.bits14 & 0x100000)) {
      release_user(o);  // (rumble DAT_801ACCB8 = 0.1)
      o.flags = static_cast<std::uint16_t>((o.flags & 0xFF05) | 1);
      if (oe.f20 == 0.0f) o.flags |= 0x100;
    } else {
      o.flags |= 1;
    }
    if (trace()) std::fprintf(stderr, "[force] %d \"%s\" done (group %d held)\n", o.index, o.name, o.group);
    give_studs(o);
    if (r.snd_e4 != -1 && !sounded) {
      sounded = true;
      sound(r.snd_e4, r.half, "Force group done");
    }
  }
}

// 80125108: a record being used (from 800F3A84's hold each frame, and 8012228C on hits).
// 801276E4: the blowup of a record (word 0 == the record) and its minikit ordinal (the blowups with flag 8
// before it; -1 when it has no flag 8 or there is none).
Blowup* blowup_of(const ForceObj& r, int& minikit) {
  minikit = -1;
  const int idx = static_cast<int>(&r - g_objs.data());
  int n = 0;
  for (Blowup& b : g_blowups) {
    if (b.force == idx) {
      if (b.flags & 8) minikit = n;
      return &b;
    }
    if (b.flags & 8) ++n;
  }
  return nullptr;
}

// 80120EF8(rec, effects, player): a record broken. From the push (801220A8), the breakable hit (80125108),
// the reset (8011FCCC, saved records: effects 0), 800B4DF0 and 80140504 (not ported).
void force_break(ForceObj& r, bool effects, int player) {
  if (!g_enabled) return;  // world +0x57C
  const std::uint16_t before = r.flags;
  const int idx = r.index;
  const int w = (idx < 0 ? idx + 0x3F : idx) >> 6;
  const std::uint64_t bit = 1ull << (idx & 0x3F);
  // (80120FAC: only the LOW word of the 64-bit mask is tested, so records 32..63 of a word never count as
  // broken here.)
  const bool was_broken = (std::uint32_t(g_broken[w]) & std::uint32_t(bit)) != 0;
  // World +0x1B4 +0x110 |= bit (the original has no null test; the port writes only with a record).
  if (const LevelWorld* cw = CurrentWorld())
    if (LevelState* st = LevelStateOf(*cw)) st->broken[w] |= bit;
  NuSpecialSetVisible(r.sp, 0);  // 80013200
  r.flags = static_cast<std::uint16_t>((r.flags & 0xEFFD) | 0x101);
  if (NuSpecialExists(&r.decal)) {
    NuSpecialSetVisible(r.decal, 1);
    r.decal_t = 0.1f;  // DAT_801ACC24
    // 80013550: the decal's drawn matrix translation (+0x30 of instance +0x40) = 0 (DAT_801D5964..6C).
    std::memset(r.decal.inst + 0x70, 0, 12);
  }
  // The push: the user's velocity (+0xA8 -> creature +0x78), else zero (DAT_801D5964..6C).
  float push[3] = {0.0f, 0.0f, 0.0f};
  if (r.user)
    for (int k = 0; k < 3; ++k) push[k] = r.user->vel[k];
  int minikit = -1;
  if (Blowup* b = blowup_of(r, minikit)) {
    const float within = b->within;
    if (effects) {
      if (b->debris != -1)  // 800958F8(world +0x1B8, debris, +0x78)
        if (const LevelWorld* w = CurrentWorld()) EffectAt(LevelEffects(*w), b->debris, r.cur);
      if (b->effect != -1) EmitterStartAt(b->effect, r.cur, 1);  // 80074D14(effect, +0x78, 1)
      if (b->sfx != -1) SfxPlayId(b->sfx, r.cur);  // 8006DE5C(id, +0x78)
    }
    // within > 0 (DAT_801ACC20; with effects): the special's rotation (800133FC) and box (80013618) give the random
    // points below, inside the middle "within" of the box.
    float ref_m[4][4] = {}, lo[3] = {}, hi[3] = {}, size[3] = {};
    float scale = 0.0f, offset = 0.0f;  // (DAT_801ACC20 unless set)
    if (effects && 0.0f < within) {
      NuSpecialMatrix(r.sp, ref_m);
      NuSpecialBox(r.sp, lo, hi);
      for (int k = 0; k < 3; ++k) size[k] = hi[k] - lo[k];  // 8000EDF8
      scale = within;
      offset = (1.0f - within) * 0.5f;  // DAT_801ACC28 / 2C
    }
    const float k16 = 1.0f / 65535.0f;  // DAT_801ACC38
    for (BlowupPart& part : b->parts) {
      if (part.flags & 0xC) continue;  // (the obstacle / Force triggers: nothing here)
      if (part.flags & 3) {  // ,off hides, ,on shows
        if (NuSpecialExists(&part.sp)) NuSpecialSetVisible(part.sp, (part.flags ^ 1) & 1);
        continue;
      }
      if (!effects) continue;
      // A plain part flies off as a Lego piece (80072410), as in 80120AEC: random turns about x, y, z; at the
      // record's +0x78, or a random point of its box; velocity a scatter about the entry's +0x38 normal with the
      // magnitude (1.0 = the entry's +0x44), or "sphere" (flag 2) (0, 2 r, 0) turned about z and x; + the push x
      // player_speed; radii 0.075 (DAT_801ACC3C), gravity, flags 0x90 (0x491 no_terrain), 8013F24C / 1B0 / 1DC.
      float m[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
      NuMtxRotateX(m, GameRand());  // 8000DD40
      NuMtxRotateY(m, GameRand());  // 8000E3C0
      NuMtxRotateZ(m, GameRand());  // 8000E540
      if (within <= 0.0f) {
        for (int k = 0; k < 3; ++k) m[3][k] += r.cur[k];  // 8000DEF0
      } else {
        float p[3], q[3];
        for (int k = 0; k < 3; ++k) p[k] = size[k] * (float(GameRand()) * k16) * scale + size[k] * offset + lo[k];
        for (int k = 0; k < 3; ++k) q[k] = p[0] * ref_m[0][k] + p[1] * ref_m[1][k] + p[2] * ref_m[2][k];  // 8000C700
        for (int k = 0; k < 3; ++k) m[3][k] = q[k] + r.cur[k];  // 8000EDD4
      }
      float vel[3];
      const ForceEntry& e = entry_of(r);  // (+0x4C)
      if (!(b->flags & 2)) {
        const float mag = b->magnitude == 1.0f ? e.f44 : b->magnitude;
        PartScatterVelocity(mag, vel, e.f38);  // 800B8BD4(mag, v, entry +0x38)
      } else {
        vel[0] = 0.0f, vel[2] = 0.0f;
        vel[1] = float(GameRand()) * k16 * 2.0f;
        {  // 8000C934 (about z)
          const std::uint32_t a = GameRand();
          const float c = NuCos(a), s = NuSin(a);
          const float x = vel[0] * c - vel[1] * s, y = vel[0] * s + vel[1] * c;
          vel[0] = x, vel[1] = y;
        }
        {  // 8000C844 (about x)
          const std::uint32_t a = GameRand();
          const float c = NuCos(a), s = NuSin(a);
          const float y = vel[1] * c - vel[2] * s, z = vel[1] * s + vel[2] * c;
          vel[1] = y, vel[2] = z;
        }
      }
      if (b->player_speed != 0.0f)
        for (int k = 0; k < 3; ++k) vel[k] += push[k] * b->player_speed;
      PartDesc d;
      d.mtx = m;
      d.vel = vel;
      d.r = 0.075f, d.coll_r = 0.075f;
      d.gravity = b->gravity;
      d.special = &part.sp;
      d.x28 = 0;
      d.flags = (b->flags & 1) ? 0x491u : 0x90u;
      d.hit_ground = PartPieceLand;  // 8013F24C
      d.stop = PartLifeStop;         // 8013F1B0
      d.filter = PartLifeBlink;      // 8013F1DC
      d.fade = g_frame_dt;           // [0x23] = DAT_80408E9C
      PartAdd(d);
    }
    if (effects) {
      // A minikit blowup broken for the first time: the minikit picked up at the record (8014165C(+0x78)).
      if (!was_broken && (b->flags & 8) && !(before & 0x101))
        if (const LevelWorld* w = CurrentWorld()) HudMinikitPickup(*w, r.cur);
      if (b->flags & 4)  // 800BA2E8(radius +0x20, 0.5 (DAT_801ACC2C), the blowup record's +0x78, 0, 0xFF, 800B87BC,
                         // flags & 0x10)
        ExplosionAdd(b->radius, 0.5f, r.cur, nullptr, 0xFF, ExplosionBlast, b->flags & 0x10);
      sound(r.snd_e4, r.half, "Force record broken");
    }
    if ((b->flags & 8) && minikit != -1) g_saved_minikits |= std::uint16_t(1u << (minikit & 0x3F));
  }
  // The studs once (in a vehicle area, DAT_8040AFB8, not when already broken), from the player given.
  if (effects && !r.studs_given && !(AreaFlag1() && broken_bit(idx))) {
    const ForceEntry& e = entry_of(r);
    (void)e;
    throw_studs(r, player);  // 80121698 (r7 = the player given)
    r.studs_given = 1;
  }
  g_broken[w] |= bit;
  if (trace())
    std::fprintf(stderr, "[force] %d \"%s\" broken (effects %d, player %d, minikit %d)\n", idx, r.name, effects ? 1 : 0,
                 player, minikit);
}

// 801220A8: a type 0x1A record pushed (+0x20 & 2). Its animation plays to the end with the factor eased toward
// 1, then it breaks; with no animation it breaks after the entry's +0x20 (+0x68 counting down), or at once.
void force_push(ForceObj& r) {
  if (r.flags & 0x100) return;
  bool broke = false;
  const int player = r.user ? r.user->player : -1;
  NuInstAnim* a = NuSpecialExists(&r.sp) ? NuSpecialAnim(r.sp) : nullptr;
  if (a) {
    if (a->time < anim_end(r.sp, *a)) {
      a->flags |= 0x80000000u;
      ease(r.factor, 1.0f);  // DAT_801ACC70 at 5 a second (DAT_801ACC74)
      a->rate = a->rate0 * r.factor;
      return;
    }
    broke = true;
  } else if (entry_of(r).f20 <= 0.0f) {
    broke = true;
  } else {
    r.t68 -= g_dt;
    if (0.0f < r.t68) return;
    broke = true;
  }
  if (broke) {
    force_break(r, true, player);
    GameCameraShake(AreaFlag1() ? -0.4f : -0.2f, 2, nullptr);  // 800AFFD8(-0.2 (-0.4 with DAT_8040AFB8), 803E0118, 2, 0)
  }
}

// The record's area (entry +8, read as +0xA's short by some callers: the same for 0..7), null when outside the
// table (STAND-IN: the original indexes past it; no disc record does).
ForceArea* area_of(const ForceEntry& e) {
  return area_type(e.type) && std::uint32_t(e.param) < 8 ? &g_areas[e.param] : nullptr;
}
// The record's size along its slide axis (+0x5C x for 0x14 / 0x15, +0x60 y for 10 / 0x16, +0x64 z for 0x17 /
// 0x18; 0 otherwise).
float area_size(const ForceObj& r, int type) {
  if (type == 0x14 || type == 0x15) return r.size[0];
  if (type == 10 || type == 0x16) return r.size[1];
  if (type == 0x17 || type == 0x18) return r.size[2];
  return 0.0f;
}
// 80126A84: a record goes on its area's stack (unless full): +0xBD = its place, +0xB8 = the length below it.
// Quirk kept: the state written (1) is the FIRST area's (stb to the table base).
void area_push(ForceObj& r, ForceArea& ar, int type) {
  if (ar.full) return;
  r.bd = static_cast<std::int8_t>(ar.count);
  if (++ar.count == ar.members) ar.full = 1;
  r.area_next = ar.top;
  ar.top = static_cast<int>(&r - g_objs.data());
  r.tb8 = ar.len;
  ar.len += area_size(r, type);
  g_areas[0].state = 1;
}
// 80126B44: the top comes off (the record's own size off the length; the new top is the OLD top's +0xB0).
// Quirk kept: state 2 goes to the first area.
void area_pop(ForceObj& r, ForceArea& ar, int type) {
  if (ar.count == 0) return;
  ar.full = 0;
  ar.len -= area_size(r, type);
  --ar.count;
  ar.top = (ar.count != 0 && valid(ar.top)) ? g_objs[std::size_t(ar.top)].area_next : -1;
  g_areas[0].state = 2;
}
// +0xBE = 0, and the area is free (state 0) when none of its records moves (+0xBE).
void area_settle(ForceObj& r, ForceArea& ar) {
  r.be = 0;
  const int list = entry_of(r).param;
  int still = 0;
  for (int m : g_area_list[list])
    if (g_objs[std::size_t(m)].be == 0) ++still;
  if (still == ar.members) ar.state = 0;
}
// DAT_8040997C / 80409984 / 80409988: how far the animation is, 0 at frame 1 .. 1 at its end.
float anim_frac(const ForceObj& r, const NuInstAnim& a) {
  const float end = anim_end(r.sp, a);
  return (1.0f / (end - 1.0f)) * (a.time - 1.0f);
}

// 80123E98: a slide record held from its start: forward (factor -> 1, offset = how far x the area's length);
// at its end it goes on the area's stack, done, the user let go. (Other types reach it only through 80125108's
// slide branch: none.)
void area_hold_forward(ForceObj& r, float& slide) {
  NuInstAnim* a = NuSpecialAnim(r.sp);
  const ForceEntry& e = entry_of(r);
  const int type = e.type;
  ForceArea* ar = area_of(e);
  float L = 0.0f;  // DAT_801ACCC4
  if (ar) L = (r.flags & 0x80) ? r.tb8 : ar->len;
  const float frac = anim_frac(r, *a);
  if (playing(*a) || a->time <= 1.0f) {
    if (r.flags & 1) return;
    a->flags |= 0x80000000u;
    ease(r.factor, 1.0f);  // DAT_801ACCC8 at 5 (DAT_801ACCD0)
    slide = area_type(type) ? frac * L : 0.0f;
    a->rate = a->rate0 * r.factor;
    shadow_follow(r, slide, type);
    r.be = 1;
    r.flags &= 0xBFFF;
    if (ar) ar->state = 3;
    return;
  }
  if (!(r.flags & 1)) {
    if (ar) area_push(r, *ar, type);
    else if (!area_type(type)) r.t68 = e.f20;
    if (!(e.bits14 & 0x100000)) {
      release_user(r);  // (rumble 800AC020 0.1 for a player's first completion, 80103590, +0x620 = 0)
      r.flags = static_cast<std::uint16_t>((r.flags & 0xFF05) | 1);
      give_studs(r);
      sound(r.snd_e4, r.half, "Force slide done");
      if (trace()) std::fprintf(stderr, "[force] %d \"%s\" slid on (place %d, offset %.3f)\n", r.index, r.name, r.bd, r.tb8);
    }
    if (ar) {
      area_settle(r, *ar);
      ar->user = nullptr;
    }
  }
  r.flags &= 0xFFFD;
}

// 80124438: a slide record taken at its end (+0x80) and held: backward (factor -> -1, offset = how far x its
// own +0xB8); back at its start it comes off the area's stack (+0xBD = -1), the user let go.
void area_hold_back(ForceObj& r, float& slide) {
  NuInstAnim* a = NuSpecialAnim(r.sp);
  const ForceEntry& e = entry_of(r);
  const int type = e.type;
  ForceArea* ar = area_of(e);
  float L = 0.0f;  // DAT_801ACCD8
  if (ar) L = (r.flags & 0x80) ? r.tb8 : ar->len;
  const float frac = anim_frac(r, *a);
  if (!playing(*a) && a->time <= 1.0f) {
    if (!(r.flags & 1)) {
      if (ar) {
        area_pop(r, *ar, type);
        r.bd = -1;
      } else if (!area_type(type)) {
        r.t68 = e.f20;
      }
      if (!(e.bits14 & 0x100000)) {
        release_user(r);
        r.flags = static_cast<std::uint16_t>((r.flags & 0xFF05) | 1);
        r.flags &= 0xFFFE;
        sound(r.snd_e4, r.half, "Force slide back");
        if (trace()) std::fprintf(stderr, "[force] %d \"%s\" slid back off its area\n", r.index, r.name);
      }
      if (ar) {
        area_settle(r, *ar);
        ar->user = nullptr;
      }
    }
    r.flags &= 0xFFFD;
    return;
  }
  if (r.flags & 1) return;
  a->flags |= 0x80000000u;
  ease(r.factor, -1.0f);  // DAT_801ACCE4 at 5 (DAT_801ACCE8)
  slide = area_type(type) ? frac * L : 0.0f;
  a->rate = a->rate0 * r.factor;
  shadow_follow(r, slide, type);
  r.be = 1;
  r.flags &= 0x7FFF;
  if (ar) ar->state = 3;
}

// 80126BF0: an area's top record, done, made to come back: +0x20 & ~1, playing, factor 0, & ~0x100 | 0x80.
void area_rereverse(ForceArea& ar) {
  if (!valid(ar.top)) return;  // (the original reads a null record)
  ForceObj& t = g_objs[std::size_t(ar.top)];
  t.flags &= 0xFFFE;
  if (NuInstAnim* a = NuSpecialAnim(t.sp)) a->flags |= 0x80000000u;
  t.factor = 0.0f;  // DAT_801ACD90
  t.flags = static_cast<std::uint16_t>((t.flags & 0xFEFF) | 0x80);
}

void force_hold(ForceObj& r) {
  if (r.flags & 0x100) return;
  const ForceEntry& e = entry_of(r);
  const int type = e.type;
  float& slide = slide_of(r, type);
  bool anim_used = false;  // (iVar9: the animation record, when a branch read it)
  if (!(r.flags & 4)) {
    if (type == 0x19 || (r.flags & 0x800)) {
      force_break(r, true, r.user ? r.user->player : -1);  // (80125108)
    } else if (type == 9 || type == 5) {
      if (NuSpecialAnim(r.sp)) {
        anim_used = true;
        hold_anim(r, slide);
      }
    } else if (type == 8) {
      if (NuSpecialAnim(r.sp)) group_hold(r);
    } else if (area_type(type)) {
      if (NuSpecialAnim(r.sp)) {
        anim_used = true;
        // The area is taken by this user (state 3, +0x10); busy with another creature: no move.
        ForceArea* ar = area_of(e);
        bool move = true;
        if (ar) {
          if (ar->state == 3) move = ar->user == r.user;
          else ar->state = 3, ar->user = r.user;
        }
        if (move) {
          if (!(r.flags & 0x80)) area_hold_forward(r, slide);  // 80123E98
          else area_hold_back(r, slide);                       // 80124438
        }
      }
    }
  } else if (sp_drawn(r.sp)) {  // a "b" part: the record goes, the b part shows later (80126C6C)
    NuSpecialSetVisible(r.sp, 0);
    r.t68 = e.f20;
    give_studs(r);
    if (r.user) {}  // (800AC020: sustain = fade = 0, no rumble)
    r.flags = static_cast<std::uint16_t>((r.flags & 0xEFFF) | 0x100);
    sound(r.snd_e4, r.half, "Force b part");
  }
  if (r.flags & 0x100) return;
  if (r.user && r.user->ai.force_time <= 0.0f) r.user->ai.force_time = e.f1C;
  // A slide moving or done: put at its offset (80126EC8's axes).
  if (area_type(type) && ((anim_used && playing(*NuSpecialAnim(r.sp))) || (r.flags & 1))) {
    place(r.sp, r.pos, slide, type);
    return;
  }
  if (!(r.flags & 2)) return;
  if (r.flags & 0x38) {  // (+0x20 as a word & 0x380000: hit by a blaster / saber)
    if (r.t70 <= 0.0f) {
      r.t70 = 0.0f;
      place_own(r.sp);
      return;
    }
    r.t70 -= g_dt;
    if (0.0f < r.t70) return;
    place(r.sp, r.pos, slide, type);
    r.flags ^= 2;
    return;
  }
  if (type != 0) return;
  // Type 0: shaken while the user's +0x82C runs down (the entry's +0x1C), then done and released.
  shake(r);
  if (!r.user) return;
  r.user->ai.force_time -= g_dt;
  if (0.0f < r.user->ai.force_time) return;
  give_studs(r);
  release_user(r);
  r.flags = static_cast<std::uint16_t>((r.flags & 0xFF05) | 1);
  sound(r.snd_e4, r.half, "Force object done");
  r.flags |= 0x100;
}

// 800F3A84's stop: the target's +0x20 & 0xEFBC (a type 8 target: every record of its entry's group),
// +0x6A0 / +0x7DA / +0x6A4 cleared, the state -1, the camera back (800B00B8). +0x620 is kept.
void stop_use(Creature& c) {
  CreatureAI& ai = c.ai;
  if (valid(ai.force_target)) {
    ForceObj& t = g_objs[std::size_t(ai.force_target)];
    if (entry_of(t).type == 8) {
      if (ForceGroup* g = group_of(t))
        for (int m : g->members) g_objs[std::size_t(m)].flags &= 0xEFBC;
    } else {
      t.flags &= 0xEFBC;
    }
  }
  ai.x6a0 = -1;
  ai.look_on = 0;
  ai.look_target = -1;
  ai.state = -1;
  GameCameraBlend(0.5f, 0.0f);  // 800B00B8(DAT_804097C0 (never written), DAT_801A92E4, 803E0118), whoever it was
}

}  // namespace

std::uint32_t GameRand() {  // 800B9ED4
  g_rand = (g_rand * 0x24CD + 1) & 0xFFFF;
  return g_rand;
}

void ForceCreatureReset(Creature& c) {  // 80126F7C
  if (!c.ai.force_timers) return;
  std::memset(c.ai.force_blocked, 0xFF, sizeof c.ai.force_blocked);
  std::fill_n(c.ai.force_timers, 0x180, 0.0f);
}

void ForceComplete(int i) {  // 801268CC (a type 8 record: every record of its group)
  if (!valid(i)) return;
  auto one = [](ForceObj& r) {
    r.flags = static_cast<std::uint16_t>((r.flags & 0xEFFF) | 0x100);
    if (r.user) {
      r.user->ai.force_target = -1;
      CreatureSpecialEnd(*r.user);  // 80103590(c, 0)
      r.user = nullptr;
    }
  };
  ForceObj& r = g_objs[std::size_t(i)];
  if (entry_of(r).type == 8) {
    if (ForceGroup* g = group_of(r))
      for (int m : g->members) one(g_objs[std::size_t(m)]);
  } else {
    one(r);
  }
}

static void ForceRelease1(ForceObj& r);  // one record of 8011FB44

int ForceRelease(int i) {  // 8011FB44
  if (!valid(i)) return -1;
  ForceObj& r0 = g_objs[std::size_t(i)];
  if (entry_of(r0).type == 8) {  // (+0x6C set: every record of the group, the same way; returns 1)
    if (ForceGroup* g = group_of(r0))
      for (int m : g->members) ForceRelease1(g_objs[std::size_t(m)]);
    return 1;
  }
  ForceRelease1(r0);
  return 0;
}

static void ForceRelease1(ForceObj& r) {
  const ForceEntry& e = entry_of(r);
  r.studs_given = 0;
  r.flags &= 0xFC7C;
  r.factor = 0.0f;  // DAT_801ACBE4
  r.slide[0] = r.slide[1] = r.slide[2] = 0.0f;
  r.t68 = e.f20;
  r.t70 = e.f1C;
  r.decal_t = 0.0f;
  r.tb8 = 0.0f;  // (+0xB4, +0xBC zeroed: not kept)
  r.area_next = -1;  // +0xB0
  if (NuInstAnim* a = NuSpecialAnim(r.sp)) {
    a->flags &= 0x07FFFFFFu;
    a->time = 1.0f;  // DAT_801ACBE8
  }
  if (trace()) std::fprintf(stderr, "[force] %d \"%s\" released for reuse (8011FB44)\n", r.index, r.name);
}

// ---- Part 34: the weapon's hits on Force objects (force.c 801259FC, 80125EA8) ----

// 801259FC(c, rec, p3, holder, mode): a record smacked by a weapon. Only type 0x19, entry +0x14 bit 0x40000 or
// +0x34 bits 0x60000000. A blowup whose trigger part isn't ready yet keeps it: an obstacle trigger on a gadget
// (+0x22 as a word 0x200) or on a door (+0x22 byte 1) without +0x18 bit 0x20; a Force trigger whose record has no
// +0x20 & 0x101. Then +0x20 |= 2, +0x70 = entry +0x1C (the hit timer), "SaberSmack01" ("Grv_GuardImpact" for
// type 0x71). mode 2 (a Force push): type 0 -> 0x100, | 8, bit 0x40000: | 0x180A and 80125108 (held), rumble,
// the studs once (8013CBAC, +0xAF). p3 0 (a weapon): only with +0x34 bit 0x40000000: type 0 -> 0x100, | 0x10,
// bit 0x40000: | 0x1812 and 80125108, rumble 0.7, the studs once. p3 != 0 (another holder, +0x34 0x20000000): the
// same with | 8 / 0x180A and the holder's rumble. Any of these: a camera shake (-0.2, 800AFFD8).
void ForceSmack(Creature* c, int rec, int p3, int mode, Creature* holder, int holder_kind) {
  std::vector<ForceObj>& objs = g_objs;
  if (rec < 0 || rec >= int(objs.size())) return;
  ForceObj& r = objs[std::size_t(rec)];
  const ForceEntry& e = entry_of(r);
  if (e.type != 0x19 && !(e.bits14 & 0x40000u) && !(e.bits34 & 0x60000000u)) return;
  int minikit = -1;
  if (const Blowup* b = blowup_of(r, minikit)) {
    for (const BlowupPart& part : b->parts) {
      bool blocked = false;
      if (part.flags & 4) {
        if (part.obstacle >= 0 && part.obstacle < int(Obstacles().size())) {
          const Obstacle& o = Obstacles()[std::size_t(part.obstacle)];
          if (o.type == 2 && o.b23 == 0) blocked = true;
          else if (o.type == 1) blocked = !(o.flags & 0x20);
        }
      } else if (part.flags & 8) {
        if (part.force >= 0 && part.force < int(objs.size()))
          blocked = (objs[std::size_t(part.force)].flags & 0x101) == 0;
      }
      if (blocked) return;
    }
  }
  r.flags |= 2;
  r.t70 = e.f1C;
  SfxPlayName((c && c->type == 0x71) ? "Grv_GuardImpact" : "SaberSmack01", r.cur);  // 8006DCD4(.., +0x78)
  bool shake = false;
  auto studs = [&]() {
    if (r.studs_given) return;
    throw_studs(r, -1);
    r.studs_given = 1;
  };
  if (mode == 2) {
    if (e.type == 0) r.flags |= 0x100;
    r.flags |= 8;
    if (e.bits14 & 0x40000u) {
      r.flags |= 0x180A;
      force_hold(r);  // 80125108
    }
    CreatureRumble(c, 0.7f);  // 800ABFCC (DAT_801ACD38)
    studs();
    shake = true;
  } else if (p3 == 0) {
    if (e.bits34 & 0x40000000u) {
      if (e.type == 0) r.flags |= 0x100;
      r.flags |= 0x10;
      if (e.bits14 & 0x40000u) {
        r.flags |= 0x1812;
        force_hold(r);
      }
      CreatureRumble(c, 0.7f);  // 800ABFCC (DAT_801ACD38)
      studs();
      shake = true;
    }
  } else if (e.bits34 & 0x20000000u) {
    if (e.type == 0) r.flags |= 0x100;
    r.flags |= 8;
    if (e.bits14 & 0x40000u) {
      r.flags |= 0x180A;
      force_hold(r);
    }
    if (holder && (holder->f20c & 0x1000000u))  // the holder's owner: 800ABFCC (DAT_801ACD38; its kind 1: 801ACD44)
      CreatureRumble(holder, holder_kind == 1 ? 0.4f : 0.7f);
    studs();
    shake = true;
  }
  if (shake) GameCameraShake(AreaFlag1() ? -0.4f : -0.2f, 2, nullptr);  // 800AFFD8 (-0.4 with DAT_8040AFB8)
  if (trace()) std::fprintf(stderr, "[force] %d smacked (mode %d): flags 0x%X\n", r.index, mode, r.flags);
}

// 80125EA8(r, c, points, n, lo, hi, p7, p8, mode): the nearest drawn record (+0xC0) a weapon's points touch, with the
// Force on (world +0x57C 0). p7 0: records not hit (+0x20 & 2), not of types 10 / 0x14..0x18, +0x70 <= 0 and not
// animating (8001384C's +0x50 >= 0, or none); else unused ones (+0x22 == -1, a word: its platform). mode 1: entry
// +0x34 bit 0x20000000; mode 2: type 0x19. Its box (+0x84 / +0x90) against lo / hi, then the points from the last:
// within r + the instance's sphere radius (800136CC: +0xAC) of +0x78 (800CFE9C); the nearest to c's +0x90 by
// 8000CD08 (from 1e6). p7 0 smacks it (801259FC(c, rec, 0, p8, mode)); else only one that is not a candidate.
int ForceRecordOnPlatform(int platform) {  // 8012647C
  if (!g_enabled) return -1;
  for (std::size_t i = 0; i < g_objs.size(); ++i) {
    const ForceObj& o = g_objs[i];
    if (o.flags & 2) continue;
    const int t = entry_of(o).type;
    if (t == 10 || (0x14 <= t && t <= 0x18) || 0.0f < o.t70) continue;  // (DAT_801ACD6C = 0)
    NuInstAnim* a = NuSpecialAnim(o.sp);
    if (a && (a->flags & 0x80000000u)) continue;
    if (o.platform == platform) return int(i);
  }
  return -1;
}

int ForceAimTarget(float max_d2, const float from[3], const float dir[3]) {  // 80126584
  if (!g_enabled) return -1;  // world +0x57C
  int best = -1;
  float best_d2 = 100000000.0f;  // DAT_801ACD70
  for (std::size_t i = 0; i < g_objs.size(); ++i) {
    const ForceObj& o = g_objs[i];
    if (!o.drawn) continue;
    const ForceEntry& e = entry_of(o);
    if (!(e.bits34 & 0x20000000u) || (o.flags & 0x101)) continue;
    const int t = e.type;
    bool skip = (o.flags & 2) || t == 10 || (0x14 <= t && t <= 0x18) || 0.0f < o.t70;  // (DAT_801ACD74 = 0)
    if (!skip) {
      NuInstAnim* a = NuSpecialAnim(o.sp);  // 8001384C
      skip = a && (a->flags & 0x80000000u);
    }
    if (skip) continue;
    // 8000CD08: d = +0x78 - from, |d|^2 (8000EE58: paired singles).
    float d[3] = {o.cur[0] - from[0], o.cur[1] - from[1], o.cur[2] - from[2]};
    const float d2 = std::fmaf(d[2], d[2], d[0] * d[0]) + d[1] * d[1];
    if (!(d2 < max_d2)) continue;
    // 8000CB74: d normalised (unchanged at length 0, 8018EF44 / 8018EF48 = 0 / 1).
    const float l = std::sqrt(std::fmaf(d[2], d[2], d[0] * d[0]) + d[1] * d[1]);
    if (0.0f < l) {
      const float s = static_cast<float>(1.0 / static_cast<double>(l));
      for (float& v : d) v *= s;
    }
    const float dot = std::fmaf(d[2], dir[2], std::fmaf(d[0], dir[0], d[1] * dir[1]));  // 8000CA78
    const std::uint32_t ang = d2 < 0.25f ? 0x38E3u : (d2 < 1.0f ? 0x238Eu : 0xE38u);  // DAT_801ACD78 / 7C
    if (NuCos(ang) < dot && d2 < best_d2) {  // 8000B144
      best = int(i);
      best_d2 = d2;
    }
  }
  if (best != -1 && std::getenv("LSW_TRACE_FORCE_AIM"))  // (not in the original)
    std::fprintf(stderr, "[force aim] record %d (%s) at %.2f\n", best, g_objs[std::size_t(best)].name ? g_objs[std::size_t(best)].name : "?",
                 std::sqrt(best_d2));
  return best;
}

int ForceWeaponHit(Creature* c, float r, const float (*pts)[3], int n, const float lo[3], const float hi[3], int p7,
                   int mode, Creature* holder, int holder_kind) {
  if (!g_enabled) return -1;
  auto candidate = [&](const ForceObj& o) {
    if (o.flags & 2) return false;
    const int t = entry_of(o).type;
    if (t == 10 || (0x14 <= t && t <= 0x18)) return false;
    if (0.0f < o.t70) return false;
    NuInstAnim* a = NuSpecialAnim(o.sp);
    return !a || !(a->flags & 0x80000000u);
  };
  int best = -1;
  float best_d = 1000000.0f;  // DAT_801ACD50
  for (std::size_t i = 0; i < g_objs.size(); ++i) {
    const ForceObj& o = g_objs[i];
    if (!o.drawn) continue;
    const bool ok = p7 == 0 ? candidate(o) : o.platform == -1;
    if (!ok) continue;
    const ForceEntry& e = entry_of(o);
    if (mode == 1 && !(e.bits34 & 0x20000000u)) continue;
    if (mode == 2 && e.type != 0x19) continue;
    if (!(o.box_lo[0] <= hi[0] && lo[0] <= o.box_hi[0] && o.box_lo[2] <= hi[2] && lo[2] <= o.box_hi[2] &&
          o.box_lo[1] <= hi[1] && lo[1] <= o.box_hi[1]))
      continue;
    if (n < 1 || !o.sp.inst) continue;
    const float rad = bef32(o.sp.inst + 0xAC);  // 800136CC
    for (int k = n - 1; k >= 0; --k) {
      const float* q = pts[k];
      const float dx = q[0] - o.cur[0], dy = q[1] - o.cur[1], dz = q[2] - o.cur[2];
      const float rr = rad + r;
      if (dz * dz + dx * dx + dy * dy <= rr * rr) {
        const float* from = c ? c->mid : q;
        const float ex = from[0] - o.cur[0], ey = from[1] - o.cur[1], ez = from[2] - o.cur[2];
        const float d = ex * ex + ey * ey + ez * ez;  // 8000CD08
        if (d < best_d) {
          best = int(i);
          best_d = d;
        }
        break;
      }
    }
  }
  if (best < 0) return -1;
  if (p7 != 0 && !candidate(g_objs[std::size_t(best)])) return best;
  ForceSmack(c, best, p7, mode, holder, holder_kind);
  return best;
}

void ForceMarkDrawn() {  // 801258B4
  if (!g_enabled) return;
  for (ForceObj& r : g_objs) {
    const int type = entry_of(r).type;
    const NuSpecial* sp = &r.sp;
    if (type == 0x19 && (r.flags & 0x101)) sp = nullptr;  // (broken: none)
    else if ((r.flags & 0x104) == 0x104) sp = &r.part_b;  // (gone with a b part: the b part)
    // 800130F4, 80013310 (1 for display-scene specials), 800131B8. (+0x9C, the screen position 80023E9C, is
    // for the on-screen marker: not kept.)
    r.drawn = (sp && NuSpecialExists(sp) && sp_drawn(*sp)) ? 1 : 0;
  }
}

void ForceDrawBParts() {  // 80126C6C
  if (!g_enabled) return;  // world +0x57C
  for (int i : g_b_list) {
    ForceObj& r = g_objs[std::size_t(i)];
    if (sp_drawn(r.sp) || !(r.flags & 0x100)) continue;  // 800131B8(+0x04), +0x20 & 0x100
    float m[4][4];
    NuSpecialMatrix(r.sp, m);  // 80013550(+0x04)
    NuSpecialDraw(r.part_b, m);  // 80013070(+0x28, it)
  }
}

void ForceNearby() {  // 801269AC
  g_nearby.clear();
  if (!g_enabled) return;
  for (std::size_t i = 0; i < g_objs.size(); ++i)
    if (g_objs[i].drawn || entry_of(g_objs[i]).type == 0x1A) g_nearby.push_back(static_cast<int>(i));
}

void ForceUpdate(float dt) {  // 8012228C
  g_dt = dt;
  if (!g_enabled) return;
  std::memset(g_group_seen, 0, sizeof g_group_seen);  // DAT_8040052C
  float sum[0xC0][3] = {};  // the group centres (+0x204): the members' +0xD4 summed in record order
  std::int16_t once[0x180] = {};  // (the 0x300-byte stack table: a group's looped sound played this frame)
  std::uint8_t counted[0xC0] = {};
  for (std::size_t i = 0; i < g_objs.size(); ++i) {
    ForceObj& r = g_objs[i];
    const ForceEntry& e = entry_of(r);
    const int type = e.type;
    if (r.flags & 0x2000) continue;
    // Types 0x19 / 0x1A: once the record is broken (not drawn), its decal grows in over 0.1 s: the decal's base
    // matrix (800133E4) with rows 0-2 scaled by 1 - 10 x timer (8000E07C scales the translation too; the caller
    // puts it back) written as its drawn matrix (80013454). At 0 the flag 0x200 ends it (last scale kept).
    if (type - 0x19u < 2 && NuSpecialExists(&r.decal) && !(r.flags & 0x200) && !sp_drawn(r.sp)) {
      if (r.decal_t <= 0.0f) r.flags |= 0x200;
      else {
        r.decal_t -= dt;
        float m[4][4];
        NuSpecialBaseMatrix(r.decal, m);
        const float k = 1.0f - r.decal_t * 10.0f;  // DAT_801ACC88 - timer x DAT_801ACC84
        for (int row = 0; row < 3; ++row)
          for (int col = 0; col < 3; ++col) m[row][col] *= k;
        NuSpecialSetMatrix(r.decal, m);
        static const bool tr = std::getenv("LSW_TRACE_DECAL_GROW") != nullptr;
        static int n = 0;
        if (tr && n < 40) {
          ++n;
          std::fprintf(stderr, "[decal grow] record %d type 0x%X timer %.3f scale %.3f at %.1f %.1f %.1f\n", r.index,
                       type, r.decal_t, k, m[3][0], m[3][1], m[3][2]);
        }
      }
    }
    // Type 0xB: the record comes back after the entry's +0x20.
    if (type == 0xB && !sp_drawn(r.sp) && 0.0f < e.f20) {
      r.t68 -= dt;
      if (r.t68 <= 0.0f) {
        NuSpecialSetVisible(r.sp, 1);
        r.flags &= 0xFEE7;
      }
    }
    if (r.flags & 0x100) continue;
    NuInstAnim* a = NuSpecialAnim(r.sp);
    // A record on a platform, drawn and animating (+0x50 < 0), pushes creatures (8010439C) unless entry +0x14 & 0x10000.
    if (r.platform != -1 && sp_drawn(r.sp) && a && (a->flags & 0x80000000u) && !(entry_of(r).bits14 & 0x10000u))
      PushersAdd(r.sp, r.platform);
    // The players' per-record timers (DAT_801D5338 / 533C: +0x81C[i] += dt).
    for (Creature* c : {g_players[0], g_players[1]})
      if (c && c->ai.force_timers && i < 0x180) c->ai.force_timers[i] += dt;
    float& slide = slide_of(r, type);
    if (r.flags & 0x18) force_hold(r);  // (+0x20 as a word & 0x180000: hit)
    if (r.t70 <= 0.0f) {
      r.t70 = 0.0f;
    } else {
      r.t70 -= dt;
      if (r.t70 <= 0.0f) {
        place(r.sp, r.pos, r.slide[1], type);  // (+0x54)
        r.flags &= 0xFFFD;
      }
    }
    if (type == 8) {
      if (a && !(0 <= e.param && e.param < 0xC0 && g_group_seen[e.param])) group_update(r);
    } else if (type == 0x1A) {
      if (r.flags & 2) force_push(r);  // 801220A8
    } else {  // (the slide types too, with their area's parts: 80122F10 etc.)
      ForceArea* ar = area_of(e);
      const bool slide_type = area_type(type);
      NuSpecialSetMoving(r.sp, (a && playing(*a)) ? 1 : 0);  // 80013268
      const std::uint16_t f = r.flags;
      if (!(f & 1)) {
        if ((f & 3) == 0 && a) {
          const float end = anim_end(r.sp, *a);
          (void)end;
          if (!(f & 0x80)) {
            if (playing(*a)) {  // let go before the end: eased back (-1) to the start
              // (a slide: offset = how far x its area's length; +0xBE = 1, the area busy)
              float L = 0.0f;
              if (slide_type && ar) {
                L = ar->len;
                r.be = 1;
                ar->state = 3;
              }
              slide = anim_frac(r, *a) * L;
              ease(r.factor, -1.0f);  // DAT_801ACC90
              a->rate = a->rate0 * r.factor;
              place(r.sp, r.pos, slide, type);
              shadow_follow(r, slide, type);
            } else if (a->time <= 1.0f) {  // at the start
              if (!(f & 0x4000)) {
                r.flags = f | 0x4000;
                sound(r.snd_e8, r.half, "Force object back");
              }
              if (slide_type && ar) {  // back at its start: off the stack if on top, the area maybe free
                if (r.bd != -1 && r.bd == ar->count - 1) area_pop(r, *ar, type);  // 80126B44
                r.be = 0;
                r.tb8 = 0.0f;
                r.flags &= 0xFFFE;
                area_settle(r, *ar);
                r.bd = -1;
              }
            } else {  // stopped past the start: back
              r.flags = f & 0xFFFE;
              a->flags |= 0x80000000u;
              a->rate = -a->rate0;
              if (slide_type) r.factor = -1.0f;  // DAT_801ACC90
            }
          } else {
            if (playing(*a)) {  // taken at its end and let go: eased forward (+1) again
              float L = 0.0f;  // (a slide: x its own +0xB8)
              if (slide_type && ar) {
                r.be = 1;
                L = r.tb8;
                ar->state = 3;
              }
              slide = anim_frac(r, *a) * L;
              ease(r.factor, 1.0f);  // DAT_801ACC88
              a->rate = a->rate0 * r.factor;
              place(r.sp, r.pos, slide, type);
              shadow_follow(r, slide, type);
              sound(r.snd_e0, r.half, "Force object moving");
            } else if (a->time <= 1.0f) {  // at the start: forward
              r.flags = f & 0xFFFE;
              a->flags |= 0x80000000u;
              a->rate = a->rate0;
              if (slide_type) r.factor = 1.0f;  // DAT_801ACC88
            } else {  // stopped at the end: done
              r.flags = f | 1;
              if (trace()) std::fprintf(stderr, "[force] %d done (let go at its end)\n", r.index);
              a->flags &= 0x7FFFFFFFu;
              if (slide_type && ar) {  // the area free again (state 0, then by its records' +0xBE)
                ar->state = 0;
                area_settle(r, *ar);
              }
              if (!(r.flags & 0x8000)) {
                r.flags |= 0x8000;
                if (r.snd_e8 != -1) sound(r.snd_e4, r.half, "Force object done");
              }
            }
          }
        }
      } else {  // done
        if (f & 2) r.flags = f & 0xFFFC;
        if (type == 9 && 0.0f <= r.t68 && a) {  // a lever goes back after the entry's +0x20
          r.t68 -= dt;
          if (r.t68 <= 0.0f) {
            r.flags &= 0xFFFE;
            a->flags |= 0x80000000u;
            a->rate = -a->rate0;
            if (trace()) std::fprintf(stderr, "[force] %d goes back (no longer done)\n", r.index);
          }
        }
      }
      if (type != 0 && type != 0x10 && !slide_type) place_own(r.sp);  // 80126E74 (not 0 / 0x10 / the slide types)
    }
    // The record's place this frame: +0x78 (the animation's translation, else the drawn one, + the instance's
    // sphere centre (800136CC)), its box (+0x84 / +0x90) there, its centre (+0xD4).
    if (!r.sp.inst) continue;
    float t[3], lo[3], hi[3];
    for (int k = 0; k < 3; ++k) t[k] = a ? a->mtx[3][k] : bef32(r.sp.inst + 0x70 + k * 4);
    NuSpecialBox(r.sp, lo, hi);  // 80013618
    for (int k = 0; k < 3; ++k) {
      r.box_lo[k] = lo[k] + t[k];
      r.box_hi[k] = hi[k] + t[k];
      r.cur[k] = t[k] + bef32(r.sp.inst + 0xA0 + k * 4);
      r.half[k] = (hi[k] - lo[k]) * 0.5f + lo[k] + (a ? a->mtx[3][k] : bef32(r.sp.inst + 0x30 + k * 4));
    }
    if (ForceGroup* g = group_of(r)) {  // (by the entry's +0xA, the low half of +8)
      const int gi = r.group;
      for (int k = 0; k < 3; ++k) sum[gi][k] += r.half[k];
      if (static_cast<std::size_t>(++counted[gi]) == g->members.size())
        for (int k = 0; k < 3; ++k) g->centre[k] = sum[gi][k] / float(g->members.size());
    }
    record_sounds(int(i), r, once);  // 801237E4
  }
  // Test hook (not in the original): LSW_WATCH_FORCE=<record>[:<every>] prints that record's group (or the
  // record) every <every> frames (15): flags, animation time / end / rate, factor, +0x68, user.
  static const char* watch = std::getenv("LSW_WATCH_FORCE");
  static int frame = 0;
  if (watch) {
    int rec = -1, every = 15;
    std::sscanf(watch, "%d:%d", &rec, &every);
    if (valid(rec) && every > 0 && frame % every == 0) {
      std::vector<int> list{rec};
      if (ForceGroup* g = group_of(g_objs[std::size_t(rec)])) list = g->members;
      for (int m : list) {
        const ForceObj& o = g_objs[std::size_t(m)];
        const NuInstAnim* b = NuSpecialAnim(o.sp);
        std::fprintf(stderr, "[force] f%d %d \"%s\" flags %04X time %.3f/%.3f rate %.3f %s factor %.3f t68 %.2f%s%s\n",
                     frame, o.index, o.name, o.flags, b ? b->time : 0.0f, b ? anim_end(o.sp, *b) : 0.0f,
                     b ? b->rate : 0.0f, (b && playing(*b)) ? "playing" : "stopped", o.factor, o.t68,
                     o.user ? " user" : "", sp_drawn(o.sp) ? " drawn" : "");
        if (const ForceArea* ar = area_of(entry_of(o)))
          std::fprintf(stderr, "[force]   slide %.3f place %d below %d offset %.3f moving %d; area %d state %d count %d/%d "
                       "full %d len %.3f top %d\n", o.slide[1], o.bd, o.area_next, o.tb8, o.be, entry_of(o).param, ar->state,
                       ar->count, ar->members, ar->full, ar->len, ar->top);
      }
    }
  }
  ++frame;
}

// 800F3A84: a player (or an AI with its pad's 0x2000) using the Force.
void ForcePlayerUse(Creature& c, int pressed, int held, int /*anim*/, int can_use) {
  if (!g_enabled) return;
  // (DAT_80409B98: not set by anything ported.)
  CreatureAI& ai = c.ai;
  if (!ai.pad) return;
  const bool cannot = can_use == 0;
  const bool ai_flag = (ai.pad->flags & 0x2000) != 0;  // (+0x58 as a word & 0x2000)
  const bool player = (c.f20c & 0x1000000u) != 0;
  int pushes = 0;
  ai.force_near = -1;
  if (!cannot) {  // "JForceUse" fades in (1 a second) while the state is 9
    const float target = ai.state == 9 ? 1.0f : 0.0f;  // DAT_801A92E8 / E4
    if (ai.force_fade <= target) {
      if (ai.force_fade < target) {
        ai.force_fade += g_dt;
        if (target < ai.force_fade) ai.force_fade = target;
      }
    } else {
      ai.force_fade -= g_dt;
      if (ai.force_fade < target) ai.force_fade = target;
    }
    if (0.0f < ai.force_fade) SfxPlayNameVol(ai.force_fade, "JForceUse", c.mid);  // 8006DD1C(fade, .., +0x90)
  }
  if (ai.state == 9) {
    if (0.0f < ai.force_hold) ai.force_hold -= g_dt;
    if ((!ai_flag && (held == 0 || !player)) || cannot) {
      if (ai.force_hold <= 0.0f) stop_use(c);  // (let go)
    } else if (ai.force_hold < 0.2f) {  // DAT_801A92EC
      ai.force_hold = 0.2f;
    }
    // (A player who is drawn and whose +0x5E8 > 0 with +0x5E0 outside -0.85..0.85 also stops, unless the level
    // is 0x72: +0x5E0 / +0x5E8 are not kept here.)
    if (valid(ai.force_target) && !sp_drawn(g_objs[std::size_t(ai.force_target)].sp)) stop_use(c);
    if (ai.state == 9 && !valid(ai.force_target)) stop_use(c);  // (the original would read a null record)
    if (ai.state == 9) {
      ForceObj& r = g_objs[std::size_t(ai.force_target)];
      const ForceEntry& e = entry_of(r);
      r.user = &c;
      if (NuInstAnim* a = NuSpecialAnim(r.sp); a && playing(*a)) CreatureRumble(&c, float(int(GameRand())) * (1.0f / 65535.0f) * 0.5f);  // 800ABFCC (rand x 0.5, DAT_801A9304)
      const std::uint32_t cf = c.chr->flags(), b34 = e.bits34;
      const bool able = (((cf & 8) || c.type == 0x2B) && std::int32_t(b34) < 0) ||
                        ((cf & 0xC) == 0xC && (b34 & 0x90000000u)) || (c.type == 100 && (b34 & 0x10000000u));
      if (able) {
        if (ForceArea* ar = area_of(e)) {  // a stacked slide: its area's top record is the one moved
          if (r.bd != -1 && valid(ar->top)) ai.force_target = ar->top;
          if (g_objs[std::size_t(ai.force_target)].flags & 1) area_rereverse(*ar);  // 80126BF0
        }
        ForceObj& r = g_objs[std::size_t(ai.force_target)];
        const ForceEntry& e = entry_of(r);
        if (!(r.flags & 0x100)) {
          r.user = &c;
          if (e.type == 8)
            if (ForceGroup* g = group_of(r))
              for (int m : g->members) g_objs[std::size_t(m)].user = &c;
          r.flags |= 0x40 | 2 | 0x1000;
          r.flags &= 0xBFFF;
          r.flags &= 0x7FFF;
          force_hold(r);
          ai.look_on = 1;
          ai.look_target = ai.force_target;
          ai.x7b3 = 0;
          CreatureRumble(&c, float(int(GameRand())) * (1.0f / 65535.0f) * 0.3f);  // 800ABFCC (rand x 0.3, DAT_801A9308)
        }
      }
      if (valid(ai.force_target)) {
        ForceObj& t = g_objs[std::size_t(ai.force_target)];
        if ((t.flags & 1) && !(entry_of(t).bits14 & 0x100000)) stop_use(c);  // done: let go
      }
      return;
    }
    // Stopped this frame: the record is let go (once: while it has a user).
    if (!valid(ai.force_target)) return;
    ForceObj& r = g_objs[std::size_t(ai.force_target)];
    if (!r.user) return;
    r.user = nullptr;
    r.flags &= 0xFFFD;
    r.flags &= 0xEFFF;
    const int type = entry_of(r).type;
    float& slide = slide_of(r, type);
    if (type != 10 && type != 0x16) place(r.sp, r.pos, slide, type);  // 80126EC8
    if (type == 8)  // the group: every member let go, the others' +0x20 & 0xEFFD
      if (ForceGroup* g = group_of(r))
        for (int m : g->members) {
          ForceObj& o = g_objs[std::size_t(m)];
          o.user = nullptr;
          if (&o != &r) o.flags &= 0xEFFD;
        }
    return;
  }
  if (ai.x7b0 & 0x4000000u) return;
  int pick = -1;
  if (ai_flag) pick = ai.force_target;  // (an AI's own choice)
  if (pick == -1) {
    if (ai.look_on != 0 || (c.f208 & 0x400)) return;
    const float sx = NuSin(c.yaw_want), cz = NuCos(c.yaw_want);  // (+0x1068)
    bool only_push;  // (in the air, or in a state without flag 4: only type 0x1A records)
    if (c.grounded == 0 && !AreaFlag1()) {  // (+0x285 0 and DAT_8040AFB8 0)
      only_push = !(c.type == 0xF && ai.state == -1 && ai.x7cb == 1);
    } else if (ai.state != -1 && !(CreatureStateFlags(ai.state) & 4)) {
      only_push = !(c.type == 0xF && ai.state == -1 && ai.x7cb == 1);
    } else {
      only_push = false;
    }
    const bool no_timers = !ai.force_timers || AreaFlag1();  // (AI +0x81C 0, or DAT_8040AFB8)
    struct Cand {
      float d2;
      int n, rec, type;
    };
    std::vector<Cand> cands;
    for (int n = 0; n < static_cast<int>(g_nearby.size()); ++n) {
      ForceObj& r = g_objs[std::size_t(g_nearby[std::size_t(n)])];
      const ForceEntry& e = entry_of(r);
      const int type = e.type;
      if (type == 0x19 || (r.flags & 0x102)) continue;
      if (type != 0x1A && only_push) continue;
      if (area_type(type)) {
        if ((r.flags & 1) && 0.0f < e.f20) continue;
      } else if (r.flags & 1) {
        if (!(e.bits14 & 0x100000) && e.f20 == 0.0f) continue;
        if (0.0f < e.f20) continue;
      }
      if (!sp_drawn(r.sp)) continue;
      bool ok;
      if (type == 0x1A) {
        ok = true;
      } else if (c.type == 100) {
        // (Only four records of level 0x6D (803EAEC8..D4, set by a level set-up not ported): none here.)
        ok = false;
      } else {
        const std::uint32_t cf = c.chr->flags(), b = e.bits34 & 0x90000000u;
        ok = (std::int32_t(e.bits34) >= 0 || (cf & 0x208)) && (b != 0x10000000u || (cf & 0xC) == 0xC) && b != 0;
      }
      if (!ok) continue;
      if (e.bits14 & 0x400000) continue;
      // Not a record on the platform the creature stands on (+0x22 vs +0x282).
      if (r.platform != -1 && r.platform == c.platform) continue;
      // A slide whose area is busy (state 3) is skipped.
      if (const ForceArea* ar = area_of(e); ar && ar->state == 3) continue;
      const float range2 = type == 0x1A ? e.f30 * e.f30 : r.range2;
      const float d[3] = {c.mid[0] - r.half[0], c.mid[1] - r.half[1], c.mid[2] - r.half[2]};
      const float d2 = d[2] * d[2] + d[0] * d[0] + d[1] * d[1];
      if (!(d2 < range2)) continue;
      if (type == 0x1A) {
        ++pushes;
        r.user = &c;
        r.flags |= 0x1002;
      } else if (!player || d[0] * sx + d[2] * cz < 0.0f) {  // (a player: only in front)
        cands.push_back({d2, n, g_nearby[std::size_t(n)], type});
      } else if (!no_timers) {
        if (ai.force_timers && unsigned(n) < 0x180u) ai.force_timers[n] = 0.0f;
        ai.force_blocked[n >> 5] &= ~(1u << (n & 31));
      }
    }
    if (!no_timers) {
      // The candidate checked longest ago gets its line of sight checked again.
      float most = 0.0f;
      const Cand* best = nullptr;
      for (const Cand& k : cands) {
        const float tm = ai.force_timers && unsigned(k.n) < 0x180u ? ai.force_timers[k.n] : 0.0f;
        if (most < tm) {
          most = tm;
          best = &k;
        }
      }
      if (best) {
        const int n = best->n;
        ai.force_blocked[n >> 5] &= ~(1u << (n & 31));
        if (best->type != 0x1A && !(entry_of(g_objs[std::size_t(best->rec)]).bits34 & 0x1000000u)) {
          // The line from +0x90 to the record (its animation's matrix's translation, else its own: 800133FC)
          // through the terrain (80059C44, radius 0): a hit on another platform than the record's (8005A82C vs
          // +0x22; static terrain = -1) blocks it. A type 8 record: blocked unless some member of its group is on
          // the hit platform.
          ForceObj& r = g_objs[std::size_t(best->rec)];
          float m[4][4];
          if (const NuInstAnim* a = NuSpecialAnim(r.sp)) std::memcpy(m, a->mtx, sizeof m);
          else NuSpecialMatrix(r.sp, m);
          float mv[3] = {m[3][0] - c.mid[0], m[3][1] - c.mid[1], m[3][2] - c.mid[2]};  // 8000EDF8
          int plat = -1;
          if (TerrainLineCheck(c.mid, mv, &plat)) {
            bool block;
            if (best->type == 8) {
              block = true;
              if (const ForceGroup* gr = group_of(r))
                for (int k : gr->members)
                  if (g_objs[std::size_t(k)].platform == plat) block = false;
            } else {
              block = r.platform != plat;
            }
            if (block) ai.force_blocked[n >> 5] |= 1u << (n & 31);
            if (trace()) std::fprintf(stderr, "[force] sight %s: hit platform %d (own %d)%s\n", r.name ? r.name : "?", plat,
                                      r.platform, block ? " blocked" : "");
          }
        }
        if (ai.force_timers && unsigned(n) < 0x180u) ai.force_timers[n] = 0.0f;
      }
    }
    float nearest = 1000000.0f;  // DAT_801A930C
    for (const Cand& k : cands) {
      const bool blocked = !no_timers && (ai.force_blocked[k.n >> 5] & (1u << (k.n & 31)));
      if (!blocked && k.d2 < nearest) {
        pick = k.rec;
        nearest = k.d2;
      }
    }
    if (pick == -1) {
      if (0 < pushes) {
        CreatureRumble(&c, 0.7f);  // 800ABFCC ("333JForcePush" bits 0.7)
        if (c.ai.x730 != 0.0f) GameCameraShake(0.2f, 0, nullptr);  // 800AFFD8 (DAT_801A92EC; AI +0x730 vs DAT_801A92E4 0)
      }
      return;
    }
  }
  if (!valid(pick)) return;
  // Retake_F (DAT_804093AC 0x28): a record of the platter8 / goblet8 groups (DAT_8040B114 / 118, set by 800B4DF0) is
  // not picked while the obstacle shutter3 (DAT_8040B11C) lacks +0x18 bit 0x1000.
  if (CurrentLevelId() == 0x28 && g_retake_group118 != -1 && g_retake_group114 != -1 && g_retake_shutter != -1) {
    const int gr = g_objs[std::size_t(pick)].group;
    if (gr != -1 && (gr == g_retake_group118 || gr == g_retake_group114) &&
        std::size_t(g_retake_shutter) < Obstacles().size() &&
        !(Obstacles()[std::size_t(g_retake_shutter)].flags & 0x1000u))
      return;
  }
  // A stacked slide: its area's top record instead.
  if (const ForceArea* ar = area_of(entry_of(g_objs[std::size_t(pick)])); ar && g_objs[std::size_t(pick)].bd != -1 &&
                                                                       valid(ar->top))
    pick = ar->top;
  ai.force_near = pick;
  if (!cannot) {
    ai.look_on = 1;
    ai.look_target = pick;
    ai.x7b3 = 0;
    if (valid(pick)) {  // 80103680(2, 5, 10, c, record +0x78, 0) (DAT_801A9310..18)
      const ForceObj& lr = g_objs[std::size_t(pick)];
      CreatureLookAt(c, lr.cur, lr.cur, 2.0f, 5.0f, 10.0f, 0);
    }
    if ((pressed && player) || ai_flag) {
      if (ai.state != 0x16) ai.state = 9;
      ForceObj& r = g_objs[std::size_t(pick)];
      ai.force_target = pick;
      r.flags |= 2 | 0x1000;
      ai.force_hold = 0.5f;  // DAT_801A9304
      GameCameraBlend(0.5f, 0.0f);  // 800B00B8(DAT_804097C0, DAT_801A92E4, 803E0118), whoever it is
      // 8012708C: the yaw from the creature's +0x6C to the record (the animation's translation, else +0x70).
      NuInstAnim* a = NuSpecialAnim(r.sp);
      const float tx = a ? a->mtx[3][0] : bef32(r.sp.inst + 0x70), tz = a ? a->mtx[3][2] : bef32(r.sp.inst + 0x78);
      ai.force_yaw = static_cast<std::int16_t>(NuAtan2D(tx - c.pos[0], tz - c.pos[2]));
      if (a && anim_end(r.sp, *a) <= a->time) r.flags |= 0x80;  // (already at its end)
      if (trace())
        std::fprintf(stderr, "[force] player %d uses %d \"%s\" (type %d)\n", c.player, r.index, r.name,
                     entry_of(r).type);
    }
  }
  if (0 < pushes) {  // (LAB_800F4E14)
    CreatureRumble(&c, 0.7f);  // 800ABFCC ("333JForcePush" bits 0.7)
    if (c.ai.x730 != 0.0f) GameCameraShake(0.2f, 0, nullptr);  // 800AFFD8 (DAT_801A92EC; AI +0x730 vs DAT_801A92E4 0)
  }
}

void BlowupSpawn(const Blowup& b, const float pos[3], const NuSpecial& ref) {  // 80120AEC
  if (const LevelWorld* w = CurrentWorld())
    if (b.debris != -1) EffectAt(LevelEffects(*w), b.debris, pos);  // 800958F8(world +0x1B8, +0x04, pos)
  if (b.effect != -1) EmitterStartAt(b.effect, pos, 1);  // 80074D14(+0x06, pos, 1)
  if (b.sfx != -1) SfxPlayId(b.sfx, pos);                // 8006DE5C(+0x0C, pos)
  float ref_m[4][4] = {}, lo[3] = {}, hi[3] = {}, size[3] = {};
  float scale = 1.0f, offset = 1.0f;  // DAT_801ACC08
  if (0.0f < b.within) {  // DAT_801ACC04
    NuSpecialMatrix(ref, ref_m);  // 800133FC
    NuSpecialBox(ref, lo, hi);    // 80013618
    for (int k = 0; k < 3; ++k) size[k] = hi[k] - lo[k];  // 8000EDF8
    scale = b.within;
    offset = (1.0f - b.within) * 0.5f;  // DAT_801ACC0C
  }
  const float k16 = 1.0f / 65535.0f;  // DAT_801ACC18
  for (const BlowupPart& part : b.parts) {
    if (part.flags & 0xF) continue;
    float m[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
    NuMtxRotateX(m, GameRand());  // 8000DD40 (identity x RotX)
    NuMtxRotateY(m, GameRand());  // 8000E3C0
    NuMtxRotateZ(m, GameRand());  // 8000E540
    if (b.within <= 0.0f) {
      for (int k = 0; k < 3; ++k) m[3][k] += pos[k];  // 8000DEF0
    } else {
      float p[3];
      for (int k = 0; k < 3; ++k) p[k] = size[k] * (float(GameRand()) * k16) * scale + size[k] * offset + lo[k];
      float q[3];
      for (int k = 0; k < 3; ++k) q[k] = p[0] * ref_m[0][k] + p[1] * ref_m[1][k] + p[2] * ref_m[2][k];  // 8000C700
      for (int k = 0; k < 3; ++k) m[3][k] = q[k] + pos[k];  // 8000EDD4
    }
    float vel[3];
    if (!(b.flags & 2)) {
      static const float kUp[3] = {0.0f, 1.0f, 0.0f};  // DAT_801D597C
      PartScatterVelocity(b.magnitude, vel, kUp);       // 800B8BD4
    } else {
      vel[0] = 0.0f, vel[2] = 0.0f;
      vel[1] = float(GameRand()) * k16 * 2.0f;
      {  // 8000C934 (about z)
        const std::uint32_t a = GameRand();
        const float c = NuCos(a), s = NuSin(a);
        const float x = vel[0] * c - vel[1] * s, y = vel[0] * s + vel[1] * c;
        vel[0] = x, vel[1] = y;
      }
      {  // 8000C844 (about x)
        const std::uint32_t a = GameRand();
        const float c = NuCos(a), s = NuSin(a);
        const float y = vel[1] * c - vel[2] * s, z = vel[1] * s + vel[2] * c;
        vel[1] = y, vel[2] = z;
      }
    }
    PartDesc d;
    d.mtx = m;
    d.vel = vel;
    d.r = 0.075f, d.coll_r = 0.075f;  // DAT_801ACC1C
    d.gravity = b.gravity;
    d.special = &part.sp;
    d.x28 = 0;
    d.flags = (b.flags & 1) ? 0x491u : 0x90u;
    d.hit_ground = PartPieceLand;  // 8013F24C
    d.stop = PartLifeStop;         // 8013F1B0
    d.filter = PartLifeBlink;      // 8013F1DC
    d.fade = g_frame_dt;           // [0x23] = DAT_80408E9C
    PartAdd(d);
  }
}

void ForceBreak(int rec, bool effects, int player) {  // 80120EF8 by record index
  if (rec >= 0 && std::size_t(rec) < g_objs.size()) force_break(g_objs[std::size_t(rec)], effects, player);
}

// ---- Part 118: the records' sounds (config.c 80119B00) ----

namespace {

bool sfx_char(unsigned char c) { return (c - 'a' < 26u) || (c - 'A' < 26u) || (c - '0' < 10u) || c == '_'; }

// One `key"name"` after from: 0 when the key is missing; else, with a name (letters, digits, '_', at most 31),
// field = 8006B244(name) and the text after the name, without one the key's position.
const char* sfx_key(const char* from, const char* key, int& field) {
  if (!from) return nullptr;
  const char* k = NuStrIStr(from, key);
  if (!k) return nullptr;
  const char* p = k + std::strlen(key);
  char name[0x40];
  int n = 0;
  while (n < 0x1F) {
    const unsigned char c = static_cast<unsigned char>(p[n]);
    if (c == '"' || !sfx_char(c)) break;
    name[n] = static_cast<char>(c);
    ++n;
  }
  name[n] = 0;
  if (n < 1) return k;
  field = -1;
  field = SfxFind(name);  // 8006B244
  return p + n;
}

}  // namespace

void ForceClearPlayed() {  // 80126FDC (after 8011F17C)
  std::memset(g_rec_played, 0, sizeof g_rec_played);
  std::memset(g_group_played, 0, sizeof g_group_played);
  std::memset(g_sound_once, 0, sizeof g_sound_once);
}

void ForceSoundsConfigure(LevelWorld& w) {  // 80119B00
  for (int k = 0; k < 4; ++k) g_sfx_default[k] = w.sfx_default[k];  // (world +0x1E04, read in place by 801237E4)
  for (ForceObj& r : g_objs) r.snd_e0 = r.snd_e4 = r.snd_e8 = -1;
  const char* text = ConfigText();
  if (!text) return;
  bool done[0x80] = {};  // (the original's 0x200-byte stack table, by the group number)
  const char* q = text;
  for (;;) {
    const char* s = NuStrIStr(q, "forcesfx_start");
    if (!s) break;
    const char* body = s + std::strlen("forcesfx_start");
    const char* next = NuStrIStr(body, "forcesfx_start");
    const char* end = NuStrIStr(body, "forcesfx_end");
    if (!end || (next && next < end)) {
      q = body;
      continue;
    }
    q = end + std::strlen("forcesfx_end");
    const std::string block(body, end);  // (the original writes a 0 at the end, then restores it)
    const char* cur = block.c_str();
    if (trace()) std::fprintf(stderr, "[force] forcesfx block (%d bytes)\n", int(block.size()));
    static const char kName[] = "forcename=\"";
    const int klen = int(std::strlen(kName));
    while (cur) {
      const char* f = NuStrIStr(cur, kName);
      if (!f) break;
      const char* p = f + klen;
      char name[0x20];
      int n = 0;
      unsigned char c = static_cast<unsigned char>(p[0]);
      if (c != '"') {
        while (sfx_char(c)) {  // (at most 21 characters)
          name[n] = p[n];
          ++n;
          if (0x14 < n || (c = static_cast<unsigned char>(p[n])) == '"') break;
        }
      }
      name[n] = 0;
      if (n < 1) {
        cur = p + n + 1;
        continue;
      }
      const int rec = ForceFind(name);  // 8012724C(world, name, 0)
      cur = p + std::strlen(name);
      if (rec < 0 || rec >= int(g_objs.size())) {
        if (trace()) std::fprintf(stderr, "[force] forcesfx: no record \"%s\"\n", name);
        continue;
      }
      ForceObj& r = g_objs[std::size_t(rec)];
      // Each key is searched only after the one before it was found (a missing one ends the block).
      const char* a = sfx_key(cur, "processsfx=\"", r.snd_e0);
      const char* b = sfx_key(a, "completesfx=\"", r.snd_e4);
      cur = sfx_key(b, "returnsfx=\"", r.snd_e8);
      for (int id : {r.snd_e0, r.snd_e4, r.snd_e8})
        if (id != -1) LevelSoundUserAdd(w, r.pos, nullptr, id);  // 800E3928(world, +0x10, 0, id)
      if (trace())
        std::fprintf(stderr, "[force] %d \"%s\" sounds: process %d, complete %d, return %d\n", r.index, r.name,
                     r.snd_e0, r.snd_e4, r.snd_e8);
      // A type 8 group's first record with sounds gives them to its other records that have none. (The test is
      // +0xE8 != 0, not != -1: as the original.)
      const ForceEntry& e = entry_of(r);
      if ((r.snd_e0 != -1 || r.snd_e4 != -1 || r.snd_e8 != 0) && e.type == 8 && e.param >= 0 && e.param < 0x80 &&
          !done[e.param]) {
        if (r.group >= 0 && r.group < 0xC0)
          for (int m : g_groups[r.group].members) {
            if (m == rec) continue;
            ForceObj& o = g_objs[std::size_t(m)];
            if (o.snd_e0 == -1 && r.snd_e0 != -1) o.snd_e0 = r.snd_e0;
            if (o.snd_e4 == -1 && r.snd_e4 != -1) o.snd_e4 = r.snd_e4;
            if (o.snd_e8 == -1 && r.snd_e8 != -1) o.snd_e8 = r.snd_e8;
          }
        done[e.param] = true;
      }
    }
  }
}

void ForceHold(int rec) {  // 80125108
  if (rec >= 0 && std::size_t(rec) < g_objs.size()) force_hold(g_objs[std::size_t(rec)]);
}

namespace {
struct ForceWorldState {
  bool enabled = false;
  std::vector<ForceEntry> table;
  int type6 = 0;
  std::vector<ForceObj> objs;
  std::vector<int> b_list;
  std::uint64_t visible[6] = {};
  bool visible_taken = false;
  std::vector<Blowup> blowups;
  int blowup_minikits = 0;
  float player_times[2][0x180] = {};
  // (Also world parts: the groups +0x598, the areas +0x594, the saved state +0x1B4 and the default sounds +0x1E04,
  // which a level loaded ahead (800CC0F8) must not overwrite in the playing world.)
  ForceGroup groups[0xC0];
  ForceArea areas[8];
  std::vector<int> area_list[8];
  std::uint16_t saved_minikits = 0;
  int sfx_default[4] = {};
};
ForceWorldState g_force_slots[2];

void force_save(ForceWorldState& s) {
  s.enabled = g_enabled, s.table = std::move(g_table), s.type6 = g_type6, s.objs = std::move(g_objs);
  s.b_list = std::move(g_b_list);
  for (int i = 0; i < 6; ++i) s.visible[i] = g_visible[i];
  s.visible_taken = g_visible_taken, s.blowups = std::move(g_blowups), s.blowup_minikits = g_blowup_minikits;
  std::memcpy(s.player_times, g_player_times, sizeof g_player_times);
  for (int i = 0; i < 0xC0; ++i) s.groups[i] = std::move(g_groups[i]);
  for (int i = 0; i < 8; ++i) s.areas[i] = g_areas[i], s.area_list[i] = std::move(g_area_list[i]);
  s.saved_minikits = g_saved_minikits;
  for (int i = 0; i < 4; ++i) s.sfx_default[i] = g_sfx_default[i];
}
void force_restore(ForceWorldState& s) {
  g_enabled = s.enabled, g_table = std::move(s.table), g_type6 = s.type6, g_objs = std::move(s.objs);
  g_b_list = std::move(s.b_list);
  for (int i = 0; i < 6; ++i) g_visible[i] = s.visible[i];
  g_visible_taken = s.visible_taken, g_blowups = std::move(s.blowups), g_blowup_minikits = s.blowup_minikits;
  std::memcpy(g_player_times, s.player_times, sizeof g_player_times);
  for (int i = 0; i < 0xC0; ++i) g_groups[i] = std::move(s.groups[i]);
  for (int i = 0; i < 8; ++i) g_areas[i] = s.areas[i], g_area_list[i] = std::move(s.area_list[i]);
  g_saved_minikits = s.saved_minikits;
  for (int i = 0; i < 4; ++i) g_sfx_default[i] = s.sfx_default[i];
}
}  // namespace

void ForceWorldSwitch(int from, int to) {
  if (from >= 0 && from < 2) force_save(g_force_slots[from]);
  force_restore(g_force_slots[to & 1]);
  g_force_slots[to & 1] = ForceWorldState{};
}
void ForceWorldReset() {
  ForceWorldState empty;
  force_restore(empty);
}

void CreatureSpecialEnd(Creature& c) {  // 80103590
  CreatureAI& ai = c.ai;
  if (0 <= ai.force_target && std::size_t(ai.force_target) < g_objs.size()) {
    ForceObj& r = g_objs[std::size_t(ai.force_target)];
    if (entry_of(r).type == 8) {
      if (0 <= r.group && r.group < 0xC0)
        for (int m : g_groups[r.group].members)
          if (0 <= m && std::size_t(m) < g_objs.size()) g_objs[std::size_t(m)].flags &= 0xEFBCu;
    } else {
      r.flags &= 0xEFBCu;
    }
  }
  ai.x6a0 = -1;
  ai.look_on = 0;
  ai.look_target = -1;  // (+0x6A4 = 0: none)
  ai.state = -1;        // (+0x7DF = 0xFF)
  GameCameraBlend(0.5f, 0.0f);  // 800B00B8(DAT_804097C0, DAT_801A99EC, 803E0118)
}

void BlowupsShow(const LevelWorld& w) {  // 801209A4
  (void)w;
  if (!ForceEnabled()) return;
  unsigned n = 0;  // the minikit ordinal
  for (Blowup& b : g_blowups) {
    const bool kit = (b.flags & 8) != 0;
    const bool found = kit && ((g_saved_minikits >> (n & 0x3F)) & 1u);
    for (BlowupPart& p : b.parts) {
      if (p.flags & 0xC) continue;
      bool set = false, on = false;
      if (kit) set = true, on = !found;
      else if (p.flags & 3) set = true, on = (p.flags & 1) != 0;
      if (set && NuSpecialExists(&p.sp)) NuSpecialSetVisible(p.sp, on ? 1 : 0);  // 800130F4 / 80013200
    }
    if (kit) {
      if (found && 0 <= b.force && std::size_t(b.force) < g_objs.size()) g_objs[std::size_t(b.force)].flags |= 0x101;
      ++n;
    }
  }
}

void ForceRetakeFSetup() {
  char name[16];
  for (int i = 1; i <= 8; ++i) {
    std::snprintf(name, sizeof name, "platter%d", i);
    const int r = ForceFind(name);
    if (r < 0) continue;
    ForceObj& o = g_objs[std::size_t(r)];
    if (0 <= o.entry && std::size_t(o.entry) < g_table.size()) g_table[std::size_t(o.entry)].bits34 |= 0x1000000u;
    if (i == 8 && o.group != -1) g_retake_group114 = o.group;
  }
  if (const int r = ForceFind("goblet8"); r >= 0 && g_objs[std::size_t(r)].group != -1)
    g_retake_group118 = g_objs[std::size_t(r)].group;
  g_retake_shutter = ObstacleIndex("shutter3");
}

// 800F7B44 (kind 0).
bool ForceObjHighlightBox(int rec, float centre[3], float ext[3]) {
  if (!valid(rec)) return false;
  ForceObj& r = g_objs[std::size_t(rec)];
  const ForceEntry& e = entry_of(r);
  float m[4][4], lo[3], hi[3];
  NuSpecialMatrix(r.sp, m);  // 800133FC
  NuSpecialBox(r.sp, lo, hi);  // 80013618 (the special's own frame)
  float pos[3] = {m[3][0], m[3][1], m[3][2]};
  bool merged = false;
  if (e.type == 8)
    if (ForceGroup* g = group_of(r)) {
      // The group's members (world +0x598 + group x 0x210): those with entry +0x34 & 0x90000000 and not +0x14
      // 0x400000 give their positions; one with +0x14 0x20000 makes the box the union below.
      const std::size_t n = g->members.size();
      std::vector<std::array<float, 3>> at(n);
      std::vector<char> used(n, 0);
      float sum[3] = {};
      int count = 0;
      for (std::size_t i = 0; i < n; ++i) {
        ForceObj& o = g_objs[std::size_t(g->members[i])];
        const ForceEntry& oe = entry_of(o);
        if (!(oe.bits34 & 0x90000000u) || (oe.bits14 & 0x400000u)) continue;
        float om[4][4];
        NuSpecialMatrix(o.sp, om);
        for (int k = 0; k < 3; ++k) at[i][std::size_t(k)] = om[3][k], sum[k] += om[3][k];
        if (oe.bits14 & 0x20000u) merged = true;
        used[i] = 1;
        ++count;
      }
      if (merged) {
        for (int k = 0; k < 3; ++k) pos[k] = sum[k] / float(count);
        for (int k = 0; k < 3; ++k) lo[k] = 10000.0f, hi[k] = -10000.0f;  // DAT_801A9468 / 6C
        for (std::size_t i = 0; i < n; ++i) {
          if (!used[i]) continue;
          float l[3], h[3];
          NuSpecialBox(g_objs[std::size_t(g->members[i])].sp, l, h);
          for (int k = 0; k < 3; ++k) {
            const float d = at[i][std::size_t(k)] - pos[k];
            lo[k] = std::min(lo[k], l[k] + d);
            hi[k] = std::max(hi[k], h[k] + d);
          }
        }
      }
    }
  float c[3];
  for (int k = 0; k < 3; ++k) ext[k] = hi[k] - lo[k], c[k] = ext[k] * 0.5f + lo[k];  // DAT_801A9458
  if (!merged)  // 8000C700: v x the 3x3 rows
    for (int k = 0; k < 3; ++k) centre[k] = c[0] * m[0][k] + c[1] * m[1][k] + c[2] * m[2][k];
  else
    for (int k = 0; k < 3; ++k) centre[k] = c[k];
  for (int k = 0; k < 3; ++k) centre[k] += pos[k];  // 8000EDD4
  return true;
}

// 801276E4(world, rec, 0) != null.
bool ForceAreaFull(int area) { return 0 <= area && area < 8 && g_areas[area].full != 0; }
int ForceAreaTop(int area) { return 0 <= area && area < 8 ? g_areas[area].top : -1; }
int ForceAreaNext(int rec) { return valid(rec) ? g_objs[std::size_t(rec)].area_next : -1; }

void ForceAreaTestPush(int rec) {
  if (!valid(rec)) return;
  ForceObj& r = g_objs[std::size_t(rec)];
  const ForceEntry& e = entry_of(r);
  if (ForceArea* ar = area_of(e); ar && !ar->full) area_push(r, *ar, e.type);
}

bool ForceAreaStackedInOrder(const int* recs, int n) {  // 8012676C
  if (n <= 0 || !valid(recs[0])) return false;
  const ForceEntry& e = entry_of(g_objs[std::size_t(recs[0])]);
  if (std::uint32_t(e.param) > 0x7F || !area_type(e.type)) return false;
  const ForceArea* ar = area_of(e);
  if (!ar || !ar->full) return false;
  int top = ar->top;          // +8
  int i = int(ar->count) - 1;  // +1 - 1
  if (top != -1) {
    if (i < 0) return true;
    if (i < n && top == recs[i]) {
      do {
        top = g_objs[std::size_t(top)].area_next;  // +0xB0
        --i;
        if (top == -1) break;
        if (i < 0) return true;
      } while (i < n && top == recs[i]);  // (the original reads past its 803EAEC4 list for a deeper stack)
    }
  }
  return i < 0;
}

void BlowupPartsByRecord(int rec) {  // 80127518
  if (rec < 0 || rec >= int(g_objs.size())) return;
  int minikit = -1;
  const Blowup* b = blowup_of(g_objs[std::size_t(rec)], minikit);
  if (!b) return;
  const std::uint16_t f = g_objs[std::size_t(rec)].flags;  // (*b +0x20)
  for (const BlowupPart& p : b->parts) {
    if ((p.flags & 0xC) || !(p.flags & 3)) continue;
    if (!NuSpecialExists(&p.sp)) continue;  // 800130F4
    const unsigned v = (p.flags & 1) ? (f ^ 0x100u) : f;
    NuSpecialSetVisible(const_cast<NuSpecial&>(p.sp), int((v >> 8) & 1u));  // 80013200
  }
}

bool ForceHasBlowup(int rec) {
  if (rec < 0 || rec >= int(g_objs.size())) return false;
  int minikit = -1;
  return blowup_of(g_objs[rec], minikit) != nullptr;
}

// 801275D4(world): the minikit blowups' beacons. In a vehicle area (DAT_8040AFB8), with no screen wipe (DAT_80408F00
// == -0.1, DAT_801ACDB4), the extra DAT_801D59D6 on (0 on the disc) and the mode clock's
// fmod(803E04B0, 0.2) < 0.1 (DAT_801ACDB8 / BC): each blowup record (world +0x5D4, +0x5D8 of them, each +8 bytes long)
// with flag 8 (minikit) whose force object (+0) is neither done nor released (+0x20 & 0x101) gets 8013F050 at its
// drawn position (+0x78) 0.6 (DAT_801ACDC0) up: a "#" fly-to item, style 4, flags 0x83, as the pick-ups' beacon.
void ForceMinikitBeacons() {  // 801275D4
  if (!AreaFlag1() || WipeValue() != -0.1f) return;
  if (!gc::InitMemory() || gc::load<std::uint8_t>(0x801D59D6u) == 0) return;
  if (!(std::fmod(g_mode_clock, 0.2f) < 0.1f)) return;  // 8000B2C4
  for (const Blowup& b : g_blowups) {
    if (!(b.flags & 8) || b.force < 0 || std::size_t(b.force) >= g_objs.size()) continue;
    const ForceObj& o = g_objs[std::size_t(b.force)];
    if (o.flags & 0x101) continue;
    const float at[3] = {o.cur[0], o.cur[1] + 0.6f, o.cur[2]};
    HudFlyerArgs().style = 4;  // 8013F050: DAT_80409488 = 4, 800D5680(.., "#" DAT_801AEDA8, at, 0, white, 0x83)
    HudFlyerAdd(0.4f, 0.0f, 0.0f, "#", at, nullptr, 0xFF, 0xFF, 0xFF, 0x83);
  }
}

// The test of 80136240 / 8012D420 / 80135AB8: record m is record r, or with r in a group (+0x6C) one of its members
// (world +0x598 + group x 0x210, the 0x80 pointers up to +0x200's count).
const std::vector<int>* ForceGroupMembers(int r) {
  if (r < 0 || std::size_t(r) >= g_objs.size()) return nullptr;
  const ForceGroup* g = group_of(g_objs[std::size_t(r)]);
  return g ? &g->members : nullptr;
}

bool ForceRecordIn(int r, int m) {
  if (r < 0 || std::size_t(r) >= g_objs.size()) return false;
  const ForceGroup* g = group_of(g_objs[std::size_t(r)]);
  if (!g) return m == r;
  for (int k : g->members)
    if (k == m) return true;
  return false;
}

}  // namespace lsw
