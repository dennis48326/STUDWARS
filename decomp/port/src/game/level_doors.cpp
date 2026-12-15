// The level doors (world +0x240). See level_doors.hpp.
#include "game/level_doors.hpp"
#include "game/credits.hpp"
#include "game/level_cbs.hpp"
#include "game/frame_end.hpp"
#include "game/sfx.hpp"
#include "game/minicut.hpp"
#include "game/freeplay_menu.hpp"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "game/apisave.hpp"
#include "game/character.hpp"
#include "game/creature.hpp"
#include "game/gamemenu.hpp"
#include "game/gamepad.hpp"
#include "game/gametext.hpp"
#include "game/gcmem.hpp"
#include "game/hub_doors.hpp"
#include "game/hud.hpp"
#include "game/level.hpp"
#include "game/pickups.hpp"
#include "game/main.hpp"
#include "game/obstacles.hpp"
#include "game/status.hpp"
#include "lsw/port.hpp"
#include "nu2/nugscn.hpp"
#include "nu2/numath.hpp"
#include "nu2/nustring.hpp"

namespace lsw {

namespace {

std::vector<LevelDoor> g_doors;  // world +0x240 / +0x244
LevelDoorTravel g_travel;
int g_podrace_count = 0;  // DAT_8040B108, the pod race lap: 1 at an area change (800C9238), + 1 at PodRace_A -> B
int g_hub_level = -1;     // DAT_8040B1B0: the level a hub door leads to (for the chapter menu)
const LevelDoor* g_door_used = nullptr;  // DAT_8040B190: the last door gone through (800C9648's end)
const LevelDoor* g_checkpoint = nullptr;  // DAT_8040B110 (800CC3FC)
// 800E2770's DAT_8040B0D8 / DA (the players' types) and DAT_8040B0DC / DD (their pad bits). (The shop keeps its own
// copy of the same globals, shop.cpp.)
std::int16_t g_ptype[2] = {-1, -1};
bool g_pshown[2] = {};
// The chapter menu (0x18): DAT_8040A6DC state (0 choosing, 1 story chosen, 2 back), DAT_8040A6E0 / E4 its timer and
// end, DAT_8040B1FC the cursor (0 story, 1 free play).
int g_cm_state = 0;
float g_cm_t = 0.0f, g_cm_end = 0.0f;
int g_cm_cursor = 0;

// 800E2770: the players' types (+0x1074, -1 for none) and their pad bits (+0x20C 0x1000000) for the menu's icons.
void player_icons_impl() {
  for (int i = 0; i < 2; ++i) {
    const Creature* c = g_players[i];
    g_ptype[i] = c ? c->type : -1;
    g_pshown[i] = c && (c->f20c & 0x1000000u);
  }
}

bool trace() {
  static const bool t = std::getenv("LSW_TRACE_DOORS") != nullptr;
  return t;
}

// The key's value: letters, digits, '_' (at most max), ended by '"' or anything else; -1 when the key is missing.
int key_word(const char* b, const char* key, char* out, int max) {
  const char* p = NuStrIStr(b, key);
  if (!p) return -1;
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

// 8010CD84's float reader (800077E8): digits, one '.', a leading '-'; the value goes to the shared stack word
// (local_12c) when there are digits. True when the key is there.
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

// 8010CD84's integer reader (80007FF8): a leading '-' then digits; *v set only when digits were read. True when the
// key is there.
bool key_int(const char* b, const char* key, int& v) {
  const char* s = NuStrIStr(b, key);
  if (!s) return false;
  s += std::strlen(key);
  char buf[0x40];
  int k = 0;
  if (s[0] == '-') buf[k++] = '-';
  while (k < 0x3F && s[k] >= '0' && s[k] <= '9') buf[k] = s[k], ++k;
  buf[k] = 0;
  if (k > 0) v = std::atoi(buf);
  return true;
}

// 8011E9F8: the minicut named n: the table 801DF4E0 (0x60 records of 0x40, a path at +0x00 "cut\<name>"), -1 none.
int minicut_index(const char* n) {
  if (!gc::InitMemory()) return -1;
  for (int i = 0; i < 0x60; ++i) {
    const std::uint32_t a = gc::load<std::uint32_t>(0x801DF4E0u + std::uint32_t(i) * 0x40u);
    if (!a) continue;
    const char* path = reinterpret_cast<const char*>(gc::host(a, 1));
    const char* p = NuStrIStr(path, "cut\\");  // (DAT_801ACA30)
    if (p && NuStrICmp(p + 4, n) == 0) return i;
  }
  return -1;
}

// The area record (801DC074 + area x 0x68, world +0x1AC), 0 none.
std::uint32_t area_record(int area) { return area < 0 ? 0u : 0x801DC074u + std::uint32_t(area) * 0x68u; }

// The first level of the area's list (record +0x00 -> shorts, count +0x3A) with flag 0x4000 (its status level),
// -1 none.
int area_status_level(int area) {
  const std::uint32_t rec = area_record(area);
  if (!rec || !gc::InitMemory()) return -1;
  const std::uint32_t list = gc::load<std::uint32_t>(rec);
  const int n = gc::load<std::uint8_t>(rec + 0x3A);
  for (int i = 0; i < n; ++i) {
    const int l = gc::load<std::int16_t>(list + std::uint32_t(i) * 2u);
    if (Level(l).flags() & 0x4000) return l;
  }
  return -1;
}

// 800CC6FC(e): episode e's areas (801DC9C8 + e x 0x10: area bytes; count at +8, boot-written) with the progress byte
// (803E03A8 + area x 8) set.
// (The count is the boot's (800B3D88); the port read the DOL's 0 before part 106, so no episode door opened.)
int episode_open(int e) { return gc::InitMemory() ? EpisodeOpenAreas(e) : 0; }

// 800CCA80(world, area): the first door not do_not_use whose level is in that area.
LevelDoor* door_to_area(int area) {
  for (LevelDoor& d : g_doors)
    if (!(d.flags & 8) && d.level != -1 && Level(d.level).area() == area) return &d;
  return nullptr;
}

// The camera part of a door (800CC31C / 800C9648's tail): its cam_spline's two points, or the name for the next
// level to look up (801DC9A4); cam_wait / cam_blend_time; cam_lookatplayers.
void keep_camera(const LevelDoor& d, bool hub) {
  if (!d.cam) {
    if (!d.cam_name[0]) {
      if (hub) g_travel.cam_mode = 0;  // (800CC31C returns here; 800C9648 skips the rest)
      return;
    }
    g_travel.cam_mode = 1;
    std::snprintf(g_travel.object, sizeof g_travel.object, "%s", d.cam_name);
  } else {
    d.cam->point(0, g_travel.cam[0]);
    d.cam->point(1, g_travel.cam[1]);
    g_travel.cam_mode = 1;
  }
  g_travel.cam_wait = d.cam_wait;
  g_travel.cam_blend = d.cam_blend;
  g_travel.look = d.flags & 4;
}

// 800C8CE4: when the travel names a door here, its points 4, 6, .. 18 are the 8 start positions, each facing the
// point after it (8000ABDC); past the spline's end the previous one is repeated. Else the name is cleared.
bool arrive_at_door() {
  g_travel.arrived = false;
  if (!g_travel.door[0]) return false;
  for (const LevelDoor& d : g_doors) {
    if (!d.spline || NuStrICmp(d.name, g_travel.door) != 0) continue;
    for (int n = 0; n < 8; ++n) {
      const int pt = 4 + n * 2, dir = 5 + n * 2;
      if (dir < d.spline->count) {
        float p[3], q[3];
        d.spline->point(pt, p);
        d.spline->point(dir, q);
        CreatureSetStart(n, p, std::uint16_t(NuAtan2D(q[0] - p[0], q[2] - p[2])));  // 8000EDF8 then 8000ABDC
      } else if (n > 0) {
        CreatureSetStart(n, CreatureStartPos(n - 1), CreatureStartAngle(n - 1));
      }
      // (n == 0 with 5 points or fewer: the original copies 803E8280, the word before the table. STAND-IN: the
      // position is left as it was.)
    }
    g_travel.arrived = true;
    if (trace()) {
      const float* p = CreatureStartPos(0);
      std::fprintf(stderr, "[doors] arrived through %s: start 0 at (%.2f %.2f %.2f) angle 0x%04X\n", d.name, p[0], p[1],
                   p[2], CreatureStartAngle(0));
    }
    return true;
  }
  if (trace()) std::fprintf(stderr, "[doors] arrival door %s not here\n", g_travel.door);
  g_travel.door[0] = 0;
  return false;
}

}  // namespace

void LevelCheckpoint(LevelDoor* d) {  // 800CC3FC
  if (!d || d == g_checkpoint) return;
  std::snprintf(g_travel.door, sizeof g_travel.door, "%s", d->name);  // 80007B6C(DAT_801DC964, door)
  arrive_at_door();  // 800C8CE4
  g_checkpoint = d;
  g_door_used = d;
  if (trace()) std::fprintf(stderr, "[doors] checkpoint %s\n", d->name);
}
const LevelDoor* LevelCheckpointDoor() { return g_checkpoint; }
void LevelCheckpointClear() { g_checkpoint = nullptr; }

std::vector<LevelDoor>& LevelDoors() { return g_doors; }
const LevelDoorTravel& LevelDoorTravelState() { return g_travel; }
LevelDoorTravel& LevelDoorTravelEdit() { return g_travel; }
// 800C9238's part (the main loop, when the area changes): the arrival camera is dropped unless it is the hub's
// (area 0x15, mode 2).
void LevelDoorsAreaChange(int area) {
  ClockSet(g_area_clock, 0.0f);  // (800C9238: 800B9928(DAT_801A4C24 = 0.0, 803EAB70))
  MinicutsAreaChange();  // (800C9238: 803EACC4 cleared)
  ConveyorReset();       // (800C9238: DAT_8040B18C = 0)
  LevelStatesClear();    // (800C9238: 800C910C)
  g_podrace_count = 1;   // (800C9238: DAT_8040B108 = 1)
  if (const char* e = std::getenv("LSW_PODRACE_LAP")) g_podrace_count = std::atoi(e);  // test hook (not in the original)
  CreatureSetRace(1);    // (800C9238: DAT_8040B068 = 1; its area-3 DAT_8040975C: main.cpp, after the models load)
  if (area != 0x15 || g_travel.cam_mode != 2) g_travel.cam_mode = 0;
  ProgressSnapshot();  // (800C9238: 803E0298 -> 803EA890, 0x210 bytes, before 800E6320)
}

// ConfigureLevel 8010CD84, the door section ("door_start .. door_end", from the config text's start; a block with no
// end, or another start first, is skipped from its start). Each block:
// - spline=" (126 characters) names the scene spline (800138D4); it needs 4 points or more and no other door on it;
// - level=" is required: "map" = 0x7B, else the level table's name (80007DA4, the first 0x7F);
// - then +0x84 / +0x85 / +0x86 / +0x80 = -1, the level (none: skipped), its area (entry +0x44) and the area record's
//   +0x3B; next_sock -1, cam_wait 0 (DAT_801AAE78), cam_blend_time 1 (DAT_801AAE88), flags 0, no camera;
// - cam_spline=" (31 characters): a 2-point spline, else (none in the scene) its name kept for the next level;
// - cam_wait= / cam_blend_time= (> 0) through the shared word local_12c (a key with no digits takes its last value);
// - next_sock= (0..31): through local_114, which without digits still holds the last name's length;
// - 1_way 1, cam_lookatplayers 4, do_not_use 8; cut_scene=" (8011E9F8).
void LevelDoorsConfigure(const LevelWorld& w) {
  g_doors.clear();
  const char* text = ConfigText();
  if (!text || !*text || !w.scene) return;  // (world +0x1C0)
  float& word = ConfigNumberWord();  // local_12c (left by the earlier sections)
  int len = 0;                       // local_114
  const char* q = text;
  for (;;) {
    const char* s = NuStrIStr(q, "door_start");
    if (!s) break;
    const char* body = s + std::strlen("door_start");
    const char* next = NuStrIStr(body, "door_start");
    const char* end = NuStrIStr(body, "door_end");
    if (!end || (next && next < end)) {
      q = body;
      continue;
    }
    q = end + std::strlen("door_end");
    const std::string block_s(body, end);
    const char* b = block_s.c_str();
    LevelDoor d;
    char buf[0x80];
    len = key_word(b, "spline=\"", buf, 0x7E);
    if (len < 0) continue;
    if (len < 1) continue;
    std::snprintf(d.name, sizeof d.name, "%s", buf);
    d.spline = NuSplineFind(w.scene.get(), d.name);
    if (!d.spline || d.spline->count < 4) continue;
    bool dup = false;
    for (const LevelDoor& o : g_doors) dup = dup || o.spline == d.spline;
    if (dup) continue;
    len = key_word(b, "level=\"", buf, 0x7F);
    if (len < 1) continue;
    if (NuStrICmp(buf, "map") == 0) {
      d.level = 0x7B;
    } else {
      for (int i = 0; i < 0x7F && d.level == -1; ++i)
        if (Level(i).name && NuStrICmp(Level(i).name, buf) == 0) d.level = std::int16_t(i);
      if (d.level == -1) continue;
    }
    d.area = std::int8_t(Level(d.level).area());
    d.area_x = d.area == -1 ? -1 : std::int8_t(gc::InitMemory() ? gc::load<std::uint8_t>(area_record(d.area) + 0x3B) : 0xFF);
    const int l = key_word(b, "cam_spline=\"", buf, 0x1F);
    if (l >= 0) {
      len = l;
      if (l > 0) {
        d.cam = NuSplineFind(w.scene.get(), buf);
        if (!d.cam) std::snprintf(d.cam_name, sizeof d.cam_name, "%s", buf);
        else if (d.cam->count != 2) d.cam = nullptr;
      }
    }
    if (key_float(b, "cam_wait=", word) && 0.0f < word) d.cam_wait = word;
    if (key_float(b, "cam_blend_time=", word) && 0.0f < word) d.cam_blend = word;
    if (key_int(b, "next_sock=", len) && 0 <= len && len < 0x20) d.next_sock = std::int8_t(len);
    if (NuStrIStr(b, "1_way")) d.flags |= 1;
    if (NuStrIStr(b, "cam_lookatplayers")) d.flags |= 4;
    if (NuStrIStr(b, "do_not_use")) d.flags |= 8;
    const int c = key_word(b, "cut_scene=\"", buf, 0x7F);
    if (c > 0) {
      len = c;
      d.cut = std::int8_t(minicut_index(buf));
    }
    g_doors.push_back(d);
    if (trace())
      std::fprintf(stderr, "[doors] %s: level 0x%X (area %d, %d) sock %d flags %d cut %d cam %s%s wait %.2f blend %.2f, %d points\n",
                   d.name, d.level, d.area, d.area_x, d.next_sock, d.flags, d.cut, d.cam ? "spline" : "-", d.cam_name,
                   d.cam_wait, d.cam_blend, d.spline->count);
  }
}

// 800C9490: centre = the mean of points 0-3 (x 0.25, DAT_801A4C28), radius = the farthest of them x 1.01
// (DAT_801A4C2C), plane normal 8000CBF4(p0, p1, p3) = (p0 - p3) x (p0 - p1), normalised.
void LevelDoorsWorldStart() {
  MinicutsWorldStart();  // (800CB8F0: 803ED44C cleared)
  for (LevelDoor& d : g_doors) {
    float p[4][3];
    for (int i = 0; i < 4; ++i) d.spline->point(i, p[i]);
    for (int k = 0; k < 3; ++k) d.centre[k] = (((p[0][k] + p[1][k]) + p[2][k]) + p[3][k]) * 0.25f;
    d.radius = 0.0f;
    for (int i = 0; i < 4; ++i) {
      const float dx = d.centre[0] - p[i][0], dy = d.centre[1] - p[i][1], dz = d.centre[2] - p[i][2];
      const float r = std::sqrt(dz * dz + dx * dx + dy * dy);
      if (i == 0 || d.radius < r) d.radius = r;
    }
    d.radius *= 1.01f;
    const float a[3] = {p[0][0] - p[1][0], p[0][1] - p[1][1], p[0][2] - p[1][2]};
    const float b[3] = {p[0][0] - p[3][0], p[0][1] - p[3][1], p[0][2] - p[3][2]};
    float n[3] = {b[1] * a[2] - a[1] * b[2], b[2] * a[0] - a[2] * b[0], b[0] * a[1] - a[0] * b[1]};
    const float l = std::sqrt(n[2] * n[2] + n[0] * n[0] + n[1] * n[1]);
    if (0.0f < l) n[0] /= l, n[1] /= l, n[2] /= l;  // (8018EF4C / 8018EF50: 1 / |n| above the threshold)
    std::memcpy(d.normal, n, sizeof n);
    if (trace())
      std::fprintf(stderr, "[doors] %s: centre (%.2f %.2f %.2f) radius %.2f normal (%.2f %.2f %.2f)\n", d.name,
                   d.centre[0], d.centre[1], d.centre[2], d.radius, d.normal[0], d.normal[1], d.normal[2]);
  }
}

std::uint32_t LevelAreaRecord(int area) { return area_record(area); }

int LevelAreaExitLevel(const LevelWorld& w) {  // 800CC450 (DAT_80408F2C = 1; DAT_8040AF64 -1: no DAT_8040AF94)
  constexpr bool kDemo = false;  // DAT_80408FE0
  if (kDemo || !area_record(w.area)) return 0x7E;
  const int s = area_status_level(w.area);
  return s != -1 ? s : 0x7B;
}

LevelDoor* LevelDoorFind(const char* name) {  // 800CCA04
  for (LevelDoor& d : g_doors)
    if (NuStrICmp(name, d.name) == 0) return &d;
  return nullptr;
}

// 800C8E38's door part. In the hub (area 0x15) come from another area (DAT_8040AF98): the first time episodes 2/3
// open (progress byte 3 (803E0298 +3) clear and 803E03A9 set), the door "door_open_e2_e3" is the arrival (its camera
// kept by 800CC31C, cam_mode 2), and byte 3 set; else the first door into the area left. Then 800C8CE4, and the
// object named by the last door's cam_spline (801DC9A4): its first two points the arrival camera, else no camera.
void LevelDoorsArrival(const LevelWorld& w) {
  const int prev = GamePrevArea();
  if (w.area == kAreaMap && prev != kAreaMap) {
    if (g_progress[3] == 0 && g_progress[0x111] != 0) {
      if (LevelDoor* d = LevelDoorFind("door_open_e2_e3")) {
        std::snprintf(g_travel.door, sizeof g_travel.door, "%s", d->name);
        keep_camera(*d, true);  // 800CC31C
        if (g_travel.cam_mode != 0) g_travel.cam_mode = 2;
      }
      g_progress[3] = 1;
    } else if (prev != -1) {
      if (LevelDoor* d = door_to_area(prev)) std::snprintf(g_travel.door, sizeof g_travel.door, "%s", d->name);
    }
  }
  arrive_at_door();
  if (g_travel.object[0]) {
    const NuSpline* sp = w.scene ? NuSplineFind(w.scene.get(), g_travel.object) : nullptr;  // DAT_80409090
    if (!sp) {
      g_travel.cam_mode = 0;
    } else {
      sp->point(0, g_travel.cam[0]);
      sp->point(1, g_travel.cam[1]);
    }
  }
  g_travel.object[0] = 0;
}

// 800C9648(door, force). Not while a level is asked for (DAT_804093B0). force: DAT_80408F2C = 1 (the frame's end,
// not ported). A door with a level: its name kept (DAT_801DC964). With no minicut (+0x84 -1), or one already
// played (803EACC4), or one the level doesn't hold (world +0x5EC[cut] == -1):
// - its level is this one: the players back at this door (800C8CE4) and the mode restarted (800B9D2C);
// - PodRace_B from PodRace_A on its third use (DAT_8040B108 == 3): PodRace_Outro1 (0x1E), or in free play the area's
//   status level;
// - "map" (0x7B), or in free play a level with flag 0x1000: the area's status level (first of its list with flag
//   0x4000), else the map; in the attract demo (DAT_80408FE0) or with no area record: status (0x7E);
// - else that level; leaving the hub (area 0x15) for another area: that area's first level (801DC074 +0x00);
//   PodRace_B from PodRace_A counts DAT_8040B108.
// Else the minicut plays (8011E9C4, which goes through the door when it ends: 8011D78C).
// Then: the sock (DAT_804093DC); on Vader_A with DAT_802E0BC4 == 0, 800C62A0; the camera (800CC31C's part).
// Last: DAT_8040915C |= 8; a level other than this one asked for: from the hub, into an area: the chapter menu
// (800E2770, DAT_8040B1B0 = the level, no level asked, 80075D00(0x18), fades 0, 800B9B6C, DAT_80408F2C = 1);
// else into this area: DAT_8040AF90 = 1. DAT_8040B190 = the door.
void LevelDoorGo(LevelDoor& d, bool force) {
  if (GameNextLevel() != -1) return;
  const LevelWorld* w = CurrentWorld();
  if (!w) return;
  const bool kFreePlay = GameFreePlay();  // DAT_804091F8
  constexpr bool kDemo = false;      // DAT_80408FE0
  int next = -1;
  if (trace()) std::fprintf(stderr, "[doors] through %s (level 0x%X, force %d)\n", d.name, d.level, int(force));
  if (d.level != -1) {
    std::snprintf(g_travel.door, sizeof g_travel.door, "%s", d.name);
    const bool cut_missing = d.cut == -1 || MinicutPlayed(d.cut) || !w->minicuts || w->minicuts->slot_of[d.cut] == -1;
    if (cut_missing) {
      const int lvl = d.level;
      if (lvl == w->level) {
        arrive_at_door();          // 800C8CE4
        GameSetNextMode(GameMode());  // 800B9D2C(DAT_8040AFF4): the mode restarts (players at the start positions)
      } else if (lvl == 0x1B && w->level == 0x1D && g_podrace_count == 3) {
        if (!kFreePlay) {
          next = 0x1E;
        } else {
          next = 0x7E;
          if (!kDemo && area_record(w->area)) {
            const int s = area_status_level(w->area);
            next = s != -1 ? s : 0x7B;
          }
        }
      } else if (lvl == 0x7B || (kFreePlay && (Level(lvl).flags() & 0x1000))) {
        next = 0x7E;
        if (!kDemo && area_record(w->area)) {
          const int s = area_status_level(w->area);
          next = s != -1 ? s : 0x7B;
        }
      } else {
        next = lvl;
        const int a = Level(next).area();
        if (w->area == kAreaMap && a != kAreaMap) {
          next = gc::InitMemory() ? gc::load<std::int16_t>(gc::load<std::uint32_t>(area_record(a))) : next;
        } else if (lvl == 0x1B && w->level == 0x1D) {
          ++g_podrace_count;
        }
      }
      if (next != -1) GameSetNextLevel(next);
    } else {
      MinicutRequest(d.cut);  // 8011E9C4 (its end goes through this door: 8011D78C)
    }
    g_travel.sock = d.next_sock;
    if (w->level == 0x70 && VaderARoofStage() == 0) VaderARoofStart();  // 800C62A0
    g_travel.cam_mode = 0;
    keep_camera(d, false);
  }
  next = GameNextLevel();
  if (next != -1 && next != w->level) {
    if (w->area == kAreaMap) {
      if (Level(next).area() != -1) {
        player_icons_impl();  // 800E2770
        g_hub_level = next;
        GameSetNextLevel(-1);
        MenuSet(0x18, -1);  // 80075D00(0x18, -1, -1)
        ScreenLevelTarget(0.0f);  // DAT_8040AF88 = 0 (DAT_801A4C30) (and DAT_8040A6B4 = 0)
        FadeColoursReset();  // 800B9B6C
      }
    } else if (Level(next).area() == w->area) {
      g_travel.same_area = true;
    }
  }
  g_door_used = &d;  // DAT_8040B190
  if (trace())
    std::fprintf(stderr, "[doors] -> next level %d (hub level %d), sock %d, camera %d\n", GameNextLevel(), g_hub_level,
                 g_travel.sock, g_travel.cam_mode);
}

// 800C9AF4(c): for a player (+0x20C 0x1000000) or a downed creature (+0x28F), with no level asked for: the segment
// from the frame's start (+0x9C) to now (+0x6C), both raised by half the height ((+0x101C + +0x1020) x +0xB8 x 0.5),
// against each door not do_not_use. In the hub a door needs its area open (803E03A8 + area x 8), or for the episode
// doors (area 0x15, record +0x86 == -1) door_to_e1..3 that episode's areas (800CC6FC); area 0x14 always. On
// Vader_A while InControlRoom == 1 the spline "door_control" ends the test. A crossing from the plane's back to its
// front (or, unless 1_way, front to back), with the crossing point within the radius of the centre, goes through.
void LevelDoorsCheck(const Creature& c) {
  if (!((c.f20c & 0x1000000u) || c.dead) || GameNextLevel() != -1 || g_doors.empty()) return;
  const LevelWorld* w = CurrentWorld();
  if (!w) return;
  const float h = (c.height + c.top) * c.scale * 0.5f;  // DAT_801A4C68
  float old_p[3] = {c.prev_pos[0], c.prev_pos[1] + h, c.prev_pos[2]};
  float cur[3] = {c.pos[0], c.pos[1] + h, c.pos[2]};
  // Test hook (not in the original): LSW_DOOR_TEST="<door>@<n>" makes player 1's n-th test a step through that
  // doorway's centre (0.3 behind the plane to 0.3 in front).
  if (const char* e = std::getenv("LSW_DOOR_TEST"); e && &c == g_players[0]) {
    static int calls = 0;
    char name[0x80] = {};
    int at = 0;
    if (std::sscanf(e, "%127[^@]@%d", name, &at) == 2 && ++calls == at)
      if (const LevelDoor* d = LevelDoorFind(name)) {
        for (int k = 0; k < 3; ++k) old_p[k] = d->centre[k] - d->normal[k] * 0.3f, cur[k] = d->centre[k] + d->normal[k] * 0.3f;
        // (and, as if the player had stood at the door: its chapter sign's area, DAT_8040B174)
        if (d->level != -1) HubSetSignArea(Level(d->level).area());
      }
  }
  // Test hook (not in the original): LSW_OPEN_AREAS="a,b,..." marks those areas open (803E03A8 + area x 8) once;
  // "a+" also completed (803E03A9) and "a*" completed with the true-jedi flag (803E03AA).
  static bool opened = false;
  if (const char* e = std::getenv("LSW_OPEN_AREAS"); e && !opened) {
    opened = true;
    for (const char* p = e; p && *p; p = std::strchr(p, ',') ? std::strchr(p, ',') + 1 : nullptr) {
      const int a = std::atoi(p);
      if (0 <= a && a < 0x20) {
        g_progress[0x110 + a * 8] = 1;
        const char* q = p;
        while (*q >= '0' && *q <= '9') ++q;
        if (*q == '+' || *q == '*') g_progress[0x111 + a * 8] = 1;
        if (*q == '*') g_progress[0x112 + a * 8] = 1;
      }
    }
  }
  for (LevelDoor& d : g_doors) {
    if (d.flags & 8) continue;
    if (w->area == kAreaMap) {
      bool shut;
      if (d.area_x == -1 && d.area != 0x14) {
        if (d.area != 0x15 || (NuStrICmp(d.name, "door_to_e1") == 0 && episode_open(0) == 0) ||
            (NuStrICmp(d.name, "door_to_e2") == 0 && episode_open(1) == 0))
          continue;
        shut = NuStrICmp(d.name, "door_to_e3") == 0 && episode_open(2) == 0;
      } else {
        shut = g_progress[0x110 + d.area * 8] == 0;  // (803E03A8 + area x 8; area -1 reads the byte before)
      }
      if (shut) continue;
    }
    // (Vader_A, level 0x70: the record DAT_802E0BBC (its InControlRoom message) belongs to callbacks not ported:
    // null, so the spline "door_control" is never held shut here.)
    const float a[3] = {old_p[0] - d.centre[0], old_p[1] - d.centre[1], old_p[2] - d.centre[2]};
    const float b[3] = {cur[0] - d.centre[0], cur[1] - d.centre[1], cur[2] - d.centre[2]};
    float da = d.normal[2] * a[2] + d.normal[0] * a[0] + d.normal[1] * a[1];
    float db = d.normal[2] * b[2] + d.normal[0] * b[0] + d.normal[1] * b[1];
    int kind = 0;
    if (da < 0.0f && 0.0f <= db) kind = 1;
    else if (!(d.flags & 1) && 0.0f <= da && db < 0.0f) kind = 2;
    if (!kind) continue;
    da = std::fabs(da), db = std::fabs(db);
    const float t = da / (da + db);
    const float x[3] = {(cur[0] - old_p[0]) * t + old_p[0], (cur[1] - old_p[1]) * t + old_p[1],
                        (cur[2] - old_p[2]) * t + old_p[2]};
    const float dx = x[0] - d.centre[0], dy = x[1] - d.centre[1], dz = x[2] - d.centre[2];
    const float dist2 = dz * dz + dx * dx + dy * dy;
    if (trace())
      std::fprintf(stderr, "[doors] %s crossed (%s) at (%.2f %.2f %.2f), %.2f from the centre (radius %.2f)\n", d.name,
                   kind == 1 ? "forward" : "back", x[0], x[1], x[2], std::sqrt(dist2), d.radius);
    if (dist2 < d.radius * d.radius) {
      LevelDoorGo(d, true);
      return;
    }
  }
}

// ---- The chapter menu (0x18; table 801D576C: enter 800B3668 -> 800E27CC, draw 800B36A8 -> 800DF8A8, update 800B3688
// -> 800DF360). A hub door into an area opens it (800C9648) with DAT_8040B1B0 = the level: "story" plays it, "free
// play" (only once the chapter is completed) goes to the character select (0x19), back returns to the door.

namespace {

int cm_area() { return g_hub_level < 0 ? -1 : Level(g_hub_level).area(); }  // (char)801D6924[DAT_8040B1B0 x 0xA8]
// Area record (801DC074 + area x 0x68) +0x32 bit 1: a one-level area (no free-play row).
bool cm_single(int a) { return (gc::load<std::uint8_t>(0x801DC0A6 + a * 0x68) & 1) != 0; }
// 803E03A9 + area x 8: the area completed (story done: free play open).
bool cm_done(int a) { return g_progress[0x111 + a * 8] != 0; }

void cm_sound(const char* name) {  // 8006DCD4(name, 0)
  if (trace()) std::fprintf(stderr, "[chapter] sound %s\n", name);
  SfxPlayName(name, nullptr);
}

// 800DF8A8's scale: 1 while choosing; once chosen (states 1 / 2), 1 - sin(t / end x 0x4000) for t < 0.5
// (DAT_801A58E0), then 0. draw: false when nothing is drawn.
float cm_scale(bool& draw) {
  const bool choosing = 1u < unsigned(g_cm_state - 1);
  // Once chosen, only with no wipe (DAT_80408F00 <= DAT_801A58D8): else nothing is drawn.
  if (!choosing && !(WipeValue() <= -0.1f)) {
    draw = false;
    return 0.0f;
  }
  float s = 1.0f;  // DAT_801A58DC
  if (!choosing) {
    s = 0.0f;  // DAT_801A58D4
    if (g_cm_t < 0.5f) s = 1.0f - NuSin(std::uint32_t(int(g_cm_t / g_cm_end * 16384.0f)));
  }
  draw = 0.0f < s;
  return s;
}

// 800E2398(s, area)'s text: the area's name (record +0x2C) and, before it's completed, "Chapter n" (text 0x12C and
// record +0x3C + 1; area 0x14: text 0x23B); after, the minikit count (800E2220's "%i/%i", x -0.3 with the true-jedi
// bar, 803E03AA).
void cm_area_text(float s, int a) {
  const unsigned al = unsigned(int(s * 128.0f)) & 0xFF;  // DAT_801A59F4
  const unsigned r = 0xFF, g = 0xBF, b = 0x00;           // DAT_80409393 / 97 / 9B
  const char* name = GameText(gc::load<std::int16_t>(0x801DC0A0 + a * 0x68));
  if (name) GameTextDraw(0.0f, -0.745f, 1.0f, 0.6f, 0.6f, name, 0, r, g, b, al);  // DAT_80409388 / 8C
  if (!cm_done(a)) {
    char buf[136] = {};
    if (a == 0x14) {
      if (const char* t = GameText(0x23B)) std::snprintf(buf, sizeof buf, "%s", t);  // DAT_803DF674
    } else {
      const char* t = GameText(0x12C);  // DAT_803DF238
      std::snprintf(buf, sizeof buf, "%s %i", t ? t : "", int(gc::load<std::int8_t>(0x801DC0B0 + a * 0x68)) + 1);
    }
    GameTextDraw(0.0f, -0.595f, 1.0f, 0.5f, 0.5f, buf, 0, r, g, b, al);  // DAT_80409380 / 84
  } else {
    const int total = gc::load<std::int8_t>(0x801DC0A7 + a * 0x68);
    if (total != 0)  // 800E2220(x, s, 803E03AC, record +0x33)
      HudKitsCountText(g_progress[0x112 + a * 8] ? -0.3f : 0.0f, s, int(g_progress[0x114 + a * 8]), total);  // -DAT_80409690
  }
}

// 800DF6A0(s, live): the rows: story (text 0x337, or 0x33F once completed) and, unless a one-level area, free play
// (0x338, alpha 0x20 until completed); from y 0.125 (DAT_80409664) + 0.1 with two rows, -0.2 apart, scale 0.7. Colour
// DAT_80408A88..; the cursor's row (live only) DAT_80408A8E.., flashing DAT_80408A8B...
void cm_rows(float s, bool live) {
  const int a = cm_area();
  const bool done = cm_done(a);
  const int text[2] = {done ? 0x33F : 0x337, 0x338};
  const int alpha[2] = {0x80, done ? 0x80 : 0x20};
  const int n = cm_single(a) ? 1 : 2;
  float y = n == 2 ? 0.125f - (-0.2f * 0.5f) : 0.125f;  // DAT_801A58B8 / BC
  for (int i = 0; i < n; ++i) {
    unsigned r = 0x00, g = 0x7F, b = 0xFF;  // DAT_80408A88..8A
    if (live && g_cm_cursor == i) {
      r = 0x7F, g = 0x00, b = 0xFF;  // DAT_80408A8E..90
      if (MenuFlash()) r = 0x00, g = 0xFF, b = 0xFF;  // DAT_8040AF10: DAT_80408A8B..8D
    }
    const unsigned al = unsigned(int(float(alpha[i]) * s)) & 0xFF;
    if (const char* t = GameText(text[i])) GameTextDraw(0.0f, y, 1.0f, 0.7f, 0.7f, t, 0, r, g, b, al);  // DAT_801A58C8..D0
    y += -0.2f;
  }
}

}  // namespace

// 800E27CC: the cursor on free play when the area is completed (and has the row), else on story; state 0.
void ChapterMenuEnter(MenuRecord*) {
  const int a = cm_area();
  g_cm_cursor = (!cm_single(a) && cm_done(a)) ? 1 : 0;
  g_cm_state = 0;
}

// 800DF360 (with no wipe, DAT_80408F00 <= -0.1, and DAT_8040AF74 <= 0: the second not modelled, taken):
// - state 0: for the joined players (DAT_8040B0DC/DD) in turn, pads 803D9A58 + i x 0x5C: A (pressed 0x20) chooses, B
//   (0x10) goes back; else, with a free-play row, up / down (dirs_new or pressed, bits 1 / 2) move the cursor
//   ("MenuMove"; down only to a completed area's free play). A: "MenuSelect"; story -> state 1; free play -> 800E283C +
//   menu 0x19. B: "MenuBack", state 2. Both start the timer (0, end 0.6 s: DAT_801A58AC / B0).
// - state 1, at the timer's end: free play off (DAT_804091F8), the next level DAT_8040B1B0, the screen covered
//   (DAT_80408F00 = 1), DAT_80408F1C / 804093FC / 80408ED4 / 80408F18 = 1, DAT_804091FC = 0.
// - state 2, at the end: the menu closed, DAT_8040AFA0 = 0, the players back at the door used (DAT_8040B190 ->
//   DAT_801DC964, 800C8CE4) and the mode restarted (800B9D2C(DAT_8040AFF4)), DAT_80408F2C = 1.
void ChapterMenuUpdate(MenuRecord*) {
  if (!(WipeValue() <= -0.1f)) return;  // (DAT_801A58A8)
  if (g_cm_state == 1) {
    g_cm_t += g_frame_dt;  // DAT_80408E9C
    if (g_cm_end <= g_cm_t) {
      if (GameNextLevel() == -1) {
        if (trace()) std::fprintf(stderr, "[chapter] story: level %d\n", g_hub_level);
        GameSetNextLevel(g_hub_level);
      }
      GameSetFreePlay(false);  // DAT_804091F8 = 0 (DAT_804091FC = 0: not ported)
      WipeSet(1.0f);      // DAT_80408F00 = DAT_801A58B4 (1: covered, so no wipe starts)
      WipeSkipDraw();     // DAT_80408F1C = 1
      WipeSnapSet(true);  // DAT_80408F18 = 1
      // (DAT_804093FC, DAT_80408ED4 = 1: not ported.)
    }
    return;
  }
  if (g_cm_state == 2) {
    g_cm_t += g_frame_dt;
    if (g_cm_end <= g_cm_t) {
      LevelDoorReturn();
    }
    return;
  }
  if (g_cm_state != 0) return;
  const int a = cm_area();
  bool sel = false, back = false, up = false, down = false;
  for (int i = 0; i < 2; ++i) {
    if (g_pshown[i]) {
      const GamePad& p = GamePadRecord(i);
      if (p.pressed & 0x20) sel = true;
      else if (p.pressed & 0x10) back = true;
      else if (!cm_single(a)) {
        if ((p.dirs_new & 1) || (p.pressed & 1)) up = true;
        else if ((p.dirs_new & 2) || (p.pressed & 2)) down = true;
      }
    }
    if (sel || back) break;
  }
  if (sel) {
    cm_sound("MenuSelect");
    if (g_cm_cursor == 1) {
      FreePlayMenuSetup();  // 800E283C
      MenuSet(0x19, -1);  // 80075D00(0x19, -1, -1)
      return;
    }
    if (g_cm_cursor != 0) return;
    g_cm_state = 1;
  } else if (back) {
    cm_sound("MenuBack");
    g_cm_state = 2;
  } else {
    if (up) {
      if (g_cm_cursor < 1) return;
      cm_sound("MenuMove");
      --g_cm_cursor;
    } else if (down) {
      if (0 < g_cm_cursor || !cm_done(a)) return;
      cm_sound("MenuMove");
      ++g_cm_cursor;
    }
    return;
  }
  g_cm_t = 0.0f;    // DAT_801A58AC
  g_cm_end = 0.6f;  // DAT_801A58B0
  if (trace()) std::fprintf(stderr, "[chapter] %s (cursor %d)\n", sel ? "select" : "back", g_cm_cursor);
}

// 800E2398's 3D part (the true-jedi bar, the minikit model) for a completed area.
void AreaInfo3D(const LevelWorld& w, float s, int a) {  // 800E2398's 3D part
  if (a < 0 || !cm_done(a)) return;
  if (g_progress[0x112 + a * 8]) HudJediBar(w, 0.0f, -0.595f, NuSin(std::uint32_t(int(s * 16384.0f))), 1.0f, 100, 100);
  if (gc::load<std::int8_t>(0x801DC0A7 + a * 0x68) != 0)  // 800E2220's model
    HudKitsCountModel(w, g_progress[0x112 + a * 8] ? -0.3f : 0.0f, s);
}
void AreaInfoText(float s, int a) {  // 800E2398's text
  if (a >= 0) cm_area_text(s, a);
}
// 800E2398(s, DAT_8040B174): the area of the chapter sign last shown (hub_doors.cpp).
void ChapterAreaInfoText(float s) { AreaInfoText(s, HubSignArea()); }
void ChapterAreaInfo3D(const LevelWorld& w, float s) { AreaInfo3D(w, s, HubSignArea()); }
void MenuPlayerIcons() { player_icons_impl(); }

int LevelDoorHubLevel() { return g_hub_level; }
std::int16_t* MenuPlayerTypes() { return g_ptype; }
bool* MenuPlayersJoined() { return g_pshown; }

// The way back to the door used (800DF360 / 800DFC04 state 2): the menu closed, DAT_8040AFA0 = 0, the door's name ->
// DAT_801DC964, 800C8CE4, 800B9D2C(DAT_8040AFF4). (DAT_80408F2C = 1: the frame's end, not ported.)
void LevelDoorReturn() {
  MenuSet(-1, -1);
  HudBlinkReset();
  if (g_door_used) std::snprintf(g_travel.door, sizeof g_travel.door, "%s", g_door_used->name);
  arrive_at_door();
  GameSetNextMode(GameMode());
  if (trace()) std::fprintf(stderr, "[chapter] back to %s\n", g_travel.door);
}

// 800DF8A8's 2D part: 800E2398's text, the rows (800DF6A0(s, 1): DAT_8040AF74 isn't modelled, taken as 0, so the
// fading branch for 0 < it < 1 never runs), and the A / B prompts (800D6C50: texts 0x2D6 / 0x2D7) while choosing at
// full size.
void ChapterMenuDraw(MenuRecord*) {
  bool draw;
  const float s = cm_scale(draw);
  if (!draw || g_hub_level < 0) return;
  ChapterAreaInfoText(s);
  cm_rows(s, true);
  if (g_cm_state == 0 && s == 1.0f)
    HudPrompts(1.0f, 1.0f, g_pshown[0], 0x2D6, -1, 0x2D7, g_pshown[1], 0x2D6, -1, 0x2D7);
}

// 800DF8A8's 3D part: the players' icons (800D6968: back 0xC9 / 200, x -+0.775, y 0.745, scale 0.16; alpha x 0.25
// for a player not joined) and, for a completed area, 800E2398's true-jedi bar (800D7274) and the minikit model
// (800E2220). 800E2398 takes DAT_8040B174, the area of the hub's chapter sign (hub_doors.cpp).
void ChapterMenuDraw3D(const LevelWorld& w) {
  bool draw;
  const float s = cm_scale(draw);
  if (!draw || g_hub_level < 0) return;
  ChapterAreaInfo3D(w, s);
  const float a0 = g_pshown[0] ? s : s * 0.25f, a1 = g_pshown[1] ? s : s * 0.25f;  // DAT_804094A8
  HudIcon(w, -0.775f, 0.745f, 0.0f, 0.16f, a0, a0, g_ptype[0], 0xC9, true);  // DAT_804094DC / D0 / D8
  HudIcon(w, 0.775f, 0.745f, 0.0f, 0.16f, a1, a1, g_ptype[1], 200, true);
}

// 800E2894 (menu 0x17's update, through 800B3648): with no control-room area (DAT_8040B0A8 -1), or when a shown
// player (DAT_8040B0DC / DD) presses B (pad record +8 & 0x10, 803D9A60 + i x 0x5C), "MenuBack" (8006DCD4(.., 0)),
// the menu stack emptied (80078E40) and the control room left (DAT_8040B0A8 -1, DAT_8040B178 / 17C 0).
void ControlMenuUpdate(MenuRecord*) {
  bool leave = true;
  if (HubControlArea() != -1) {
    leave = false;
    for (int i = 0; i < 2 && !leave; ++i)
      if (g_pshown[i] && (GamePadRecord(i).pressed & 0x10)) leave = true;
  }
  if (!leave) return;
  SfxPlayName("MenuBack", nullptr);
  MenuReset();  // 80078E40
  HubControlLeave();
  if (trace()) std::fprintf(stderr, "[control] menu left\n");
}

// 800B2ADC's text part: the players' prompts (800D6C50(1, 1, DAT_8040B0DC, -1, -1, 0x2C5, DAT_8040B0DD, -1, -1, 0x2C5):
// only the third slot, text 0x2C5).
void ControlMenuDraw(MenuRecord*) {
  HudPrompts(1.0f, 1.0f, g_pshown[0], -1, -1, 0x2C5, g_pshown[1], -1, -1, 0x2C5);
}

// 800B2ADC's icons: 800D6968(-+0.775 (DAT_804094DC), 0.745 (D0), 0 (DAT_801A03C0), 0.16 (D8), a, a, type, 0xC9 / 200,
// 1), a = 1 (DAT_801A03BC) for a shown player, else 0.25 (DAT_804094A8).
void ControlMenuDraw3D(const LevelWorld& w) {
  const float a0 = g_pshown[0] ? 1.0f : 0.25f, a1 = g_pshown[1] ? 1.0f : 0.25f;
  HudIcon(w, -0.775f, 0.745f, 0.0f, 0.16f, a0, a0, g_ptype[0], 0xC9, true);
  HudIcon(w, 0.775f, 0.745f, 0.0f, 0.16f, a1, a1, g_ptype[1], 200, true);
}

namespace {
std::vector<LevelDoor> g_door_slots[2];
}  // namespace

void LevelDoorsWorldSwitch(int from, int to) {
  if (from >= 0 && from < 2) g_door_slots[from] = std::move(g_doors);
  g_doors = std::move(g_door_slots[to & 1]);
  g_door_slots[to & 1].clear();
}
void LevelDoorsWorldReset() { g_doors.clear(); }

int PodRaceCount() { return g_podrace_count; }

}  // namespace lsw
