// lego: the level table and the world record (port). See level.hpp.
#include "game/sway.hpp"
#include "game/credits.hpp"
#include "game/turrets.hpp"
#include "game/level.hpp"
#include "game/hub_kits.hpp"
#include "game/fade_specials.hpp"
#include "game/pathcnx.hpp"
#include "game/effects.hpp"
#include "game/sfx.hpp"
#include "game/level_doors.hpp"
#include "game/minicut.hpp"
#include "game/gamemenu.hpp"
#include "game/main.hpp"
#include "game/level_cbs.hpp"
#include "game/pickups.hpp"
#include "game/rtl.hpp"
#include "game/obj_effects.hpp"
#include "game/debris.hpp"
#include "game/emitters.hpp"
#include "game/terrain.hpp"
#include "game/force.hpp"
#include "game/obstacles.hpp"
#include "game/level_sounds.hpp"
#include "game/aiscript.hpp"
#include "game/socksys.hpp"

#include "game/aiaware.hpp"
#include "game/burnout.hpp"
#include "game/character.hpp"
#include "game/creature.hpp"
#include "game/titles.hpp"
#include "game/status.hpp"

#include "nu2/nufile.hpp"
#include "game/aisys.hpp"
#include "game/gcmem.hpp"
#include "nu2/nudlist.hpp"
#include "nu2/nugscn.hpp"
#include "nu2/nuportal.hpp"
#include "nu2/nustring.hpp"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace lsw {

void LevelSceneLoaded() {}  // 800BA740: empty in this build (see its call in the level load)

namespace {

LevelEntry kLevels[kLevelCount] = {  // (+0x44 / +0x45 written at boot: SetLevelArea)
#define L(i, dir, name, ...) {i, dir, name, __VA_ARGS__},
#include "game/level_table.inc"
#undef L
};

char g_boot_level[0x40] = {};  // DAT_801DC9F4
LevelWorld g_worlds[2];        // 803DB158, 803DCF70
LevelWorld* g_current = nullptr;
std::vector<char> g_config(0x10001);  // 803ED4E0 (+ the terminator)

int nu_stricmp(const char* a, const char* b) { return NuStrICmp(a, b); }
const char* nu_stristr(const char* s, const char* sub) { return NuStrIStr(s, sub); }

// 8011A96C: the level's config text ("<base>.txt", or the status screen's) into 803ED4E0.
void load_config_text(LevelWorld& w) {
  const std::string name = (w.flags & 0x4000) ? std::string("levels\\status\\status.txt") : w.base + ".txt";
  const int n = NuFileLoadBuffer(name.c_str(), g_config.data(), 0x10000);
  w.config_len = n;
  if (n > 0) g_config[std::size_t(n)] = 0;
  std::fprintf(stderr, "[level] %s: config text %d bytes\n", name.c_str(), n);
  if (const char* dir = std::getenv("LSW_DUMP_CONFIG"); dir && n > 0) {  // (test hook, not in the original)
    std::string out = std::string(dir) + "/" + w.base.substr(w.base.find_last_of("\\/") + 1) + ".txt";
    if (FILE* f = std::fopen(out.c_str(), "wb")) std::fwrite(g_config.data(), 1, std::size_t(n), f), std::fclose(f);
  }
}

// 8010CB48: options from the config text: "mipmapmode=<n>" -> entry +0x41, "fix_strobing_anims" ->
// flag 0x80000.
void config_options(LevelWorld& w) {
  if (w.config_len <= 0 || (w.flags & 1)) return;
  if (const char* p = nu_stristr(g_config.data(), "mipmapmode=")) {
    p += std::strlen("mipmapmode=");
    char num[32];
    int n = 0;
    // (digits; a leading '-' is skipped over by the original's loop)
    while (*p == '-') ++p;
    while (n < 31 && *p >= '0' && *p <= '9') num[n++] = *p++;
    num[n] = 0;
    if (n) w.mipmap_mode = std::atoi(num) & 0xFF;  // 80007FF8
  }
  if (nu_stristr(g_config.data(), "fix_strobing_anims")) w.flags |= 0x80000;
}

const char* titles_scene(int lang) {  // 800CAEC0's language switch (titles)
  switch (lang) {
    case 1: return "titles_french";
    case 2: return "titles_german";
    case 3: return "titles_italian";
    case 4: return "titles_spanish";
    case 6: return "titles_dutch";
    default: return "titles";
  }
}
const char* status_scene(int lang) {  // (status, with the two-player flag DAT_80408FE0)
  switch (lang) {
    case 1: return "status_french";
    case 2: return "status_german";
    case 3: return "status_italian";
    case 4: return "status_spanish";
    case 5: return "status_danish";
    case 6: return "status_dutch";
    default: return "status";
  }
}

// 801D5A34: {scene (0 = the world's), name, minimum and maximum point counts (0 = any)} for +0x195C..
struct SplineName {
  const char* name;
  short min, max;
};
constexpr SplineName kSplineNames[9] = {
    {"start", 2, 0},       {"start_cam", 2, 0}, {"point_cam", 2, 2}, {"point_cam1", 2, 2},
    {"finish_line", 2, 2}, {"cam_start", 2, 2}, {"split", 2, 2},     {"map_cam", 2, 0},
    {"map_look", 2, 0},
};

void find_splines(LevelWorld& w) {  // 800B4758
  for (int i = 0; i < 9; ++i) {
    const SplineName& n = kSplineNames[i];
    const NuSpline* sp = w.scene ? NuSplineFind(w.scene.get(), n.name) : nullptr;
    if (sp) {
      if (n.min >= 1 && sp->count < n.min) sp = nullptr;
      else if (n.max > 0 && n.min <= n.max && n.max < sp->count) sp = nullptr;
    }
    w.splines[i] = sp;
  }
}

}  // namespace

int g_language = 0;
float g_frame_dt = 1.0f / 60.0f;
float g_mode_time = 0.0f;
float g_mode_clock = 0.0f;
int g_mode_frames = 0;
GameClock g_world_clock;
GameClock g_area_clock;
GameClock g_creature_clock;
GameClock g_save_icon_clock;

void ClockSet(GameClock& c, float t) {  // 800B9928
  c.time = t;
  c.prev = t;
  c.frac = float(std::fmod(double(t), 1.0));  // 8000B2C4 (DAT_801A19B4 = 1.0)
  c.frames = 0;
}

void ClockTick(GameClock& c, float dt) {  // (800B3980's per-clock step)
  const float t = c.time + dt;
  c.prev = c.time;
  for (c.frac += dt; 1.0f <= c.frac; c.frac -= 1.0f) {}  // DAT_801A0500
  ++c.frames;
  c.time = t;
}

const LevelEntry& Level(int index) { return kLevels[index]; }

void SetLevelArea(int index, int area, int pos) {  // 800B3D88's area pass
  kLevels[index].raw[0x44] = std::uint8_t(area);
  kLevels[index].raw[0x45] = std::uint8_t(pos);
}

namespace {
int g_coin_total = 0;     // DAT_8040B258 (written only)
bool g_no_sound = false;  // DAT_804086E8
}

int BootArgument(int& argc, const char* const*& argv) {  // 8011A83C
  g_coin_total = 0;
  if (nu_stricmp(argv[0], "COINTOTAL") == 0) {  // 80007DA4
    ++argv;
    if (--argc != 0) {
      g_coin_total = std::atoi(argv[0]);  // 80007FF8
      if (g_coin_total < 0) g_coin_total = 0;
      if (g_coin_total > 1000000000) g_coin_total = 1000000000;
    }
  } else if (nu_stricmp(argv[0], "LEVEL") == 0) {
    ++argv;
    if (--argc != 0) SetBootLevelName(argv[0]);  // 80007B6C(801DC9F4, ...)
  } else if (nu_stricmp(argv[0], "NOSOUND") == 0) {
    g_no_sound = true;
  } else {
    return 0;
  }
  return 1;
}

bool BootNoSound() { return g_no_sound; }

void SetBootLevelName(const char* name) {  // 8011A83C ("LEVEL")
  std::snprintf(g_boot_level, sizeof g_boot_level, "%s", name ? name : "");
}

int LevelFirst() {  // 800C9E44
  if (!g_boot_level[0]) return -1;
  if (nu_stricmp(g_boot_level, "map") == 0) return kLevelMap;
  // (Two passes over the localized titles, spaces removed, come first: not loaded yet, so they match
  // nothing, as with an empty title.)
  return LevelFind(g_boot_level);
}

int LevelFind(const char* name) {  // 800C9E44's last two passes
  for (int i = 0; i < kLevelCount; ++i)
    if (nu_stricmp(kLevels[i].name, name) == 0) return i;
  for (int i = 0; i < kLevelCount; ++i)
    if (nu_stristr(kLevels[i].name, name)) return i;
  return -1;
}

LevelWorld::~LevelWorld() = default;

LevelWorld& World(int i) { return g_worlds[i]; }
LevelWorld* CurrentWorld() { return g_current; }

namespace {
NuGScn* g_things = nullptr;  // DAT_80408F60 (never freed, as in the original)

// 800BA628: the specials named by table 801D5AA0 ({scene, name} x 0x11F, read from main.dol): scene 0 = the
// level's (+0x1C0), -1 = the vehicle things (+0x1C8), else a global's address (80408F60 things, 80408F5C
// ps2_bits: not loaded by the port). NuSpecialFind with its warning; a missing scene leaves the entry as it
// was (the port empties them first: its world records are reused).
void find_specials(LevelWorld& w) {
  for (NuSpecial& sp : w.specials) sp = NuSpecial{};
  if (!gc::InitMemory()) return;
  for (int i = 0; i < LevelWorld::kSpecials; ++i) {
    const std::uint32_t e = 0x801D5AA0u + std::uint32_t(i) * 8;
    const std::uint32_t sc = gc::load<std::uint32_t>(e), nm = gc::load<std::uint32_t>(e + 4);
    NuGScn* scene = nullptr;
    if (sc == 0) scene = w.scene.get();
    else if (sc == 0xFFFFFFFFu) scene = w.vehicle_scene.get();
    else if (sc == 0x80408F60u) scene = g_things;
    if (!scene || !nm) continue;
    char name[64];
    int k = 0;
    for (; k < 63; ++k) {
      name[k] = char(gc::load<std::uint8_t>(nm + std::uint32_t(k)));
      if (!name[k]) break;
    }
    name[k] = 0;
    // nuspecial_80012D00(.., 1): its "Unable to find special" warnings only with LSW_TRACE_SPECIALS=1 (not in
    // the original: about 300 a level).
    static const bool warn = std::getenv("LSW_TRACE_SPECIALS") != nullptr;
    NuSpecialFind(scene, &w.specials[i], name, warn ? 1 : 0);
  }
}

// 800BA6AC (from 800CB8F0): +0xC = -1, or for the level scene's specials (table scene 0) with the terrain
// (+0x1C4) the platform of the special's id (800135B0 -> 8005A5F8).
void special_platforms(LevelWorld& w) {
  for (int i = 0; i < LevelWorld::kSpecials; ++i) {
    w.special_platform[i] = -1;
    if (!TerrainActive() || !NuSpecialExists(&w.specials[i])) continue;
    if (gc::load<std::uint32_t>(0x801D5AA0u + std::uint32_t(i) * 8) != 0) continue;
    w.special_platform[i] = TerrainPlatformOfId(NuSpecialPlatform(w.specials[i]));
  }
}
}  // namespace

void ThingsLoad() {  // 800CA018's: NuGScnLoad("stuff\things.gsc")
  if (g_things) return;
  g_things = NuGScnLoad("stuff\\things.gsc").release();
  if (g_things) NuDlSetSnapshot(*g_things);  // 800CA308: its display scene's +0x74 |= 0x8000000
  if (!g_things) std::fprintf(stderr, "[level] stuff\\things.gsc: not loaded\n");
}
NuGScn* ThingsScene() { return g_things; }
void SetCurrentWorld(LevelWorld* w) { g_current = w; }
const char* ConfigText() { return g_config.data(); }

namespace {

// A string in main.dol's data at a pointer the DOL holds.
const char* dol_string(std::uint32_t ptr_addr) {
  const std::uint32_t a = gc::load<std::uint32_t>(ptr_addr);
  return a ? reinterpret_cast<const char*>(gc::host(a, 1)) : nullptr;
}

// 800AC248(arena, end, record, name, on): the record cleared; when on, chars\<name>\<name>.gsc loaded into the world's
// arena and its special <name> found (80012D00, warn 1). The record is {scene, 0, the special's instance or 0}.
void vehicle_model_load(LevelWorld::VehicleModel& m, const char* name, std::uint32_t on) {
  m = LevelWorld::VehicleModel{};
  if (!on) return;
  const std::string path = std::string("chars\\") + name + "\\" + name + ".gsc";
  m.scene = NuGScnLoad(path.c_str());
  if (!m.scene) std::fprintf(stderr, "[level] %s: not loaded\n", path.c_str());
  NuSpecialFind(m.scene.get(), &m.sp, name, 1);
  m.sp.scene = m.scene.get();  // (*record = the scene, set before 80012D00, which may clear its own copy)
  if (std::getenv("LSW_TRACE_VEHICLES"))  // (not in the original)
    std::fprintf(stderr, "[level] vehicle model %s: scene %s, special %s\n", name, m.scene ? "loaded" : "none",
                 NuSpecialExists(&m.sp) ? "found" : "none");
}

// 80141B38(model, area): levels\<area +0x10>\<area +0x14>\<area +0x14>.gsc (the chapter's minikit vehicle), when the
// area record names one; +9 = the area once loaded.
void kit_model_load(LevelWorld::StatusModel& m, int area) {
  m = LevelWorld::StatusModel{};
  if (area == -1 || !gc::InitMemory()) return;
  const std::uint32_t rec = 0x801DC074u + std::uint32_t(area) * 0x68u;
  const char* name = dol_string(rec + 0x14);
  const char* dir = dol_string(rec + 0x10);
  if (!name || !dir) return;
  const std::string path = std::string("levels\\") + dir + "\\" + name + "\\" + name + ".gsc";
  m.scene = NuGScnLoad(path.c_str());
  if (!m.scene) std::fprintf(stderr, "[level] %s: not loaded\n", path.c_str());
  else m.area = area;
}

// A piece found by name: its special and its matrix (800133FC) at the load.
bool find_piece(LevelWorld::StatusModel& m, const char* name, int side, int order) {
  LevelWorld::StatusPiece p;
  if (!NuSpecialFind(m.scene.get(), &p.sp, name, 0)) return false;  // 80012D00 (warn 1: its debug message, quiet here)
  NuSpecialMatrix(p.sp, p.mtx);
  p.side = std::uint8_t(side);
  p.order = std::uint8_t(order);
  m.pieces.push_back(p);
  return true;
}

// 80141358(model): for index 0..99 the specials "<name>_<side>_%.2i" for each side NegX, PosX, NegY, PosY, NegZ, PosZ
// (801E17A0), +0x67 = that side's count so far (804017F8[6]); an index with none of them takes "<name>_%.2i" (side 3,
// PosY; order 0). No scene: +9 = -1.
void kit_pieces(LevelWorld::StatusModel& m) {
  static const char* const kSide[6] = {"NegX", "PosX", "NegY", "PosY", "NegZ", "PosZ"};
  if (!m.scene) {
    m.area = -1;
    return;
  }
  const char* name = dol_string(0x801DC074u + std::uint32_t(m.area) * 0x68u + 0x14u);
  int count[6] = {};
  char buf[64];
  for (int i = 0; i < 100; ++i) {
    const std::size_t before = m.pieces.size();
    for (int s = 0; s < 6; ++s) {
      std::snprintf(buf, sizeof buf, "%s_%s_%.2i", name, kSide[s], i);
      if (find_piece(m, buf, s, count[s])) ++count[s];
    }
    if (m.pieces.size() == before) {
      std::snprintf(buf, sizeof buf, "%s_%.2i", name, i);
      find_piece(m, buf, 3, 0);
    }
  }
}

// 80141958(model): levels\bonus\mini_runner\mini_runner.gsc and, per gold brick (DAT_8040B0FC), the first of
// "mini_runner_<side>_%.2i" (1-based) by the sides in order; a brick with none keeps an empty record. (+0x67 is not
// written here: the level buffer's byte, taken as 0.)
void brick_pieces(LevelWorld::StatusModel& m) {
  static const char* const kSide[6] = {"NegX", "PosX", "NegY", "PosY", "NegZ", "PosZ"};  // 801AF19C
  m = LevelWorld::StatusModel{};
  m.scene = NuGScnLoad("levels\\bonus\\mini_runner\\mini_runner.gsc");
  if (!m.scene) {
    std::fprintf(stderr, "[level] levels\\bonus\\mini_runner\\mini_runner.gsc: not loaded\n");
    return;
  }
  char buf[64];
  const int n = StatusChapterCount();
  for (int i = 1; i <= n; ++i) {
    bool found = false;
    for (int s = 0; s < 6 && !found; ++s) {
      std::snprintf(buf, sizeof buf, "mini_runner_%s_%.2i", kSide[s], i);
      found = find_piece(m, buf, s, 0);
    }
    if (!found) m.pieces.emplace_back();
  }
}

}  // namespace

// ConfigureLevel 8010CD84, the keyword pass: for each entry of the table 801DEC64 (keyword, handler, flags) its FIRST
// occurrence in the config text (80007CA8), skipped when inside a block: for each of sock / obstacle / door /
// doortrigger / teleport / zipup / turret / blowup / settings, a "<b>_start" ending at or before it (searched
// backward) with no "<b>_end" after that start, and an "<b>_end" after it before any later "<b>_start". Flags 0 call
// the handler; 1 / 2 read an integer / a float after the keyword (the handler only when digits were read); 4
// (other_level=) its own path. Ported: "playtype=default / in / pivot / circle / twist" (8011AA7C / 8011AACC /
// 8011AB1C / 8011AB6C / 8011ABBC: entry +0x43 = 0..4 and every sock's +0x68). The others are counted.
namespace {
struct Keyword {
  const char* key;
  std::uint32_t fn;
  int flags;
};
const Keyword kKeywords[] = {
    {"fog=new", 0x8011A9FC, 0}, {"fog=old", 0x8011AA1C, 0}, {"current_speed=", 0x8011AA30, 2},
    {"playtype=default", 0x8011AA7C, 0}, {"playtype=in", 0x8011AACC, 0}, {"playtype=pivot", 0x8011AB1C, 0},
    {"playtype=circle", 0x8011AB6C, 0}, {"playtype=twist", 0x8011ABBC, 0}, {"start_x=", 0x8011AC0C, 2},
    {"start_y=", 0x8011AC18, 2}, {"start_z=", 0x8011AC24, 2}, {"campos_seek=", 0x8011AC30, 2},
    {"camang_seek=", 0x8011AC98, 2}, {"farclip_hack=", 0x8011AD00, 2}, {"blobshadow_alpha=", 0x8011AD30, 1},
    {"blobshadow_fadenear=", 0x8011AD58, 2}, {"blobshadow_fadefar=", 0x8011AD78, 2}, {"reflect_range=", 0x8011AD98, 2},
    {"space_based", 0x8011ADB8, 0}, {"metal", 0x8011ADCC, 0}, {"flat_terrain", 0x8011ADE0, 0},
    {"burnout_threshold=", 0x8011ADF4, 2}, {"burnout_intensity=", 0x8011AE5C, 2}, {"burnout_flare=", 0x8011AEC4, 2},
    {"cam_tilt=", 0x8011AF2C, 2}, {".obj", 0x8011AFA4, 0}, {".gra", 0x8011AFB8, 0}, {"use_fog", 0x8011AFCC, 0},
    {"waterripple_startcol_r=", 0x8011AF38, 1}, {"waterripple_startcol_g=", 0x8011AF44, 1},
    {"waterripple_startcol_b=", 0x8011AF50, 1}, {"waterripple_startcol_a=", 0x8011AF5C, 1},
    {"waterripple_endcol_r=", 0x8011AF68, 1}, {"waterripple_endcol_g=", 0x8011AF74, 1},
    {"waterripple_endcol_b=", 0x8011AF80, 1}, {"waterripple_endcol_a=", 0x8011AF8C, 1},
    {"waterripple_life=", 0x8011AF98, 2}, {"other_level=", 0x8010CCA0, 4},
};
const char* const kBlocks[] = {"sock", "obstacle", "door", "doortrigger", "teleport", "zipup", "turret", "blowup", "settings"};

// The backward search: the last occurrence of pat whose last character is at or before pos (npos: none).
std::size_t last_ending_at(const std::string& t, const std::string& pat, std::size_t pos) {
  if (pos + 1 < pat.size()) return std::string::npos;
  return t.rfind(pat, pos + 1 - pat.size());
}

bool inside_block(const std::string& t, std::size_t at) {
  for (const char* b : kBlocks) {
    const std::string st = std::string(b) + "_start", en = std::string(b) + "_end";
    const std::size_t s0 = last_ending_at(t, st, at), e0 = last_ending_at(t, en, at);
    const std::size_t s1 = t.find(st, at), e1 = t.find(en, at);
    const bool out = s0 == std::string::npos || (e0 != std::string::npos && s0 < e0) || e1 == std::string::npos ||
                     (s1 != std::string::npos && s1 < e1);
    if (!out) return true;
  }
  return false;
}
}  // namespace

namespace {
// The values after a keyword (8010CD84): flags 1, an integer: a first character that is a digit or '-', then digits
// (80007FF8 = atoi); flags 2, a float: digits and one '.', a '-' only first (800077E8 = atof). false: nothing read.
bool read_int(const char* p, int& v) {
  if (!(unsigned(p[0] - '0') < 10 || p[0] == '-')) return false;
  char num[64];
  int n = 0;
  do num[n] = p[n], ++n;
  while (n < 63 && unsigned(p[n] - '0') < 10);
  num[n] = 0;
  v = std::atoi(num);
  return true;
}
bool read_float(const char* p, float& v) {
  char num[64];
  int n = 0;
  bool dot = false;
  for (; n < 63; ++n) {
    const char ch = p[n];
    if (unsigned(ch - '0') >= 10 && (ch != '.' || dot)) {
      if (n != 0) break;
      if (ch != '-') return false;
    }
    if (ch == '.') dot = true;
    num[n] = ch;
  }
  num[n] = 0;
  v = float(std::atof(num));
  return true;
}
void put_bef32(std::uint8_t* p, float f) {
  std::uint32_t u;
  std::memcpy(&u, &f, 4);
  p[0] = std::uint8_t(u >> 24), p[1] = std::uint8_t(u >> 16), p[2] = std::uint8_t(u >> 8), p[3] = std::uint8_t(u);
}
}  // namespace

// ConfigureLevel's float word (local_12c, 0x366C on the stack), shared by all its sections: each flag-2 keyword's
// value when digits were read, then the settings, obstacle, teleport, turret and door keys (a key with no digits takes
// its last value). Never initialised in the original (stack data): the port starts it at 0 (ASSUMED; no key on the
// disc reads it before a number is written).
static float& g_key_float = ConfigNumberWord();

// 8010CCA0 (other_level=): a quoted name ('"', then letters, digits and '_' up to the closing '"', at most 0x7F)
// is looked up among the 0x7F level names (entry +0x0C, 80007DA4 case folded); the first match's index goes to
// the entry's +0x46 (s16: the level loaded ahead, part 254). No quote, an empty name or no match: unchanged.
static void other_level(std::uint8_t* entry, const char* p) {
  if (*p != '"') return;
  ++p;
  char name[128];
  int n = 0;
  unsigned ch = std::uint8_t(*p);
  if (ch != '"') {
    while (ch - 'a' < 26 || ch - 'A' < 26 || ch - '0' < 10 || ch == '_') {
      name[n] = p[n];
      ++n;
      if (n > 0x7E || (ch = std::uint8_t(p[n])) == '"') break;
    }
  }
  name[n] = 0;
  if (n <= 0) return;
  for (int i = 0; i < kLevelCount; ++i)
    if (NuStrICmp(kLevels[i].name, name) == 0) {
      entry[0x46] = std::uint8_t(i >> 8), entry[0x47] = std::uint8_t(i);
      return;
    }
}

static void level_keywords(LevelWorld& w) {
  if (w.config_len <= 0) return;
  const std::string text(ConfigText(), static_cast<std::size_t>(w.config_len));
  // The handlers write the current level's entry (DAT_8040B250), the table itself, as the original does.
  std::uint8_t* entry = (w.level >= 0 && w.level < kLevelCount) ? kLevels[w.level].raw : nullptr;
  static const bool trace = std::getenv("LSW_TRACE_LEVEL_KEYS") != nullptr;  // (not in the original)
  for (const Keyword& k : kKeywords) {
    const std::size_t at = text.find(k.key);
    if (at == std::string::npos || inside_block(text, at)) continue;
    const char* val = text.c_str() + at + std::strlen(k.key);
    if (k.flags == 2) {  // (8010CD84: the value read before the handler, into the shared word)
      float v;
      if (read_float(val, v)) g_key_float = v;
    }
    if (entry && k.fn == 0x8011AD30) {  // blobshadow_alpha=: +0x42 = the value clamped to 0..255
      int v;
      if (read_int(val, v)) entry[0x42] = std::uint8_t(v < 0x100 ? (v < 0 ? 0 : v) : 0xFF);
      if (trace) std::fprintf(stderr, "[level keys] %s -> entry +0x42 = %d\n", k.key, entry[0x42]);
      continue;
    }
    if (entry && (k.fn == 0x8011AD58 || k.fn == 0x8011AD78)) {  // blobshadow_fadenear= / fadefar=: +0x80 / +0x84, >= 0
      float v;
      const int off = k.fn == 0x8011AD58 ? 0x80 : 0x84;
      if (read_float(val, v)) put_bef32(entry + off, v < 0.0f ? 0.0f : v);  // (DAT_801ABE30 / 34: 0)
      if (trace) std::fprintf(stderr, "[level keys] %s -> entry +0x%X = %g\n", k.key, off, bef32(entry + off));
      continue;
    }
    if (entry && k.fn == 0x8011AD98) {  // reflect_range=: +0x88 = the value, at least 0 (DAT_801ABE38); creatures
      // get their mirror reflection (+0x148, 800CF9D8) while their camera distance (+0x1048) is below it (800A53DC).
      float v;
      if (read_float(val, v)) put_bef32(entry + 0x88, g_key_float < 0.0f ? 0.0f : g_key_float);
      if (trace) std::fprintf(stderr, "[level keys] %s -> entry +0x88 = %g\n", k.key, bef32(entry + 0x88));
      continue;
    }
    if (entry && k.fn == 0x8010CCA0) {  // other_level=: 8010CCA0(the text after the keyword)
      other_level(entry, val);
      if (trace) std::fprintf(stderr, "[level keys] %s -> entry +0x46 = %d\n", k.key, std::int16_t(be16(entry + 0x46)));
      continue;
    }
    if (entry && k.fn == 0x8011ADB8) {  // space_based: entry +0x04 |= 0x20 (8011ADB8; read as "space": creatures float,
      // no floor, blasts skip their tests, the aim turns)
      entry[7] |= 0x20;
      w.flags |= 0x20;
      if (trace) std::fprintf(stderr, "[level keys] %s -> entry +0x04 |= 0x20\n", k.key);
      continue;
    }
    if (entry && k.fn == 0x8011ADE0) {  // flat_terrain: entry +0x04 |= 0x200 (800A76AC: no terrain sweep)
      entry[6] |= 0x02;
      w.flags |= 0x200;
      if (trace) std::fprintf(stderr, "[level keys] %s -> entry +0x04 |= 0x200\n", k.key);
      continue;
    }
    if (entry && k.fn == 0x8011ADCC) {  // metal: entry +0x04 |= 0x20000 (the footsteps' / landings' metal sounds)
      entry[5] |= 0x02;
      w.flags |= 0x20000;
      if (trace) std::fprintf(stderr, "[level keys] %s -> entry +0x04 |= 0x20000\n", k.key);
      continue;
    }
    if (entry && (k.fn == 0x8011ADF4 || k.fn == 0x8011AE5C || k.fn == 0x8011AEC4)) {
      // burnout_threshold= / intensity= / flare=: entry +0x8C / +0x90 / +0x94 = |value| (8000ED40), then the same into
      // every camera sock record +0xF0 / +0xF4 / +0xF8 when the world has socks (+0x2DC). Only when a value was read.
      float v;
      if (!read_float(val, v)) continue;
      const int field = k.fn == 0x8011ADF4 ? 0 : k.fn == 0x8011AE5C ? 1 : 2;
      put_bef32(entry + 0x8C + field * 4, std::fabs(g_key_float));
      SocksSetBurnout(field, bef32(entry + 0x8C + field * 4));
      if (trace) std::fprintf(stderr, "[level keys] %s -> entry +0x%X = %g (socks %s)\n", k.key, 0x8C + field * 4,
                              bef32(entry + 0x8C + field * 4), SocksWorld() ? "set" : "none");
      continue;
    }
    if (entry && (k.fn == 0x8011AFA4 || k.fn == 0x8011AFB8)) {
      // .obj: entry +0x04 |= 0x8000 (800A0474 then loads "<level path>.obj", 80068F14); .gra: |= 0x10000 (no reader in this build: neither the
      // decompile nor a scan of the code tests the entry's bit 0x10000). The first occurrence anywhere outside the blocks,
      // so a file name in the text ("<name>.gra") sets it.
      const std::uint32_t bit = k.fn == 0x8011AFA4 ? 0x8000u : 0x10000u;
      for (int b = 0; b < 4; ++b) entry[4 + b] |= std::uint8_t(bit >> (24 - 8 * b));  // (big-endian word)
      w.flags |= bit;
      if (trace) std::fprintf(stderr, "[level keys] %s -> entry +0x04 |= 0x%X\n", k.key, unsigned(bit));
      continue;
    }
    if (entry && (k.fn == 0x8011A9FC || k.fn == 0x8011AA1C)) {
      // fog=new 8011A9FC: entry +0x04 |= 0x10 then ^= 0x10 (cleared); fog=old 8011AA1C: |= 0x10.
      // No code reads bit 0x10 (every load of world +0x1A8 / the entry's flags word scanned; only
      // ConfigureLevel's own copy is read, for bit 1): kept as the original leaves it.
      if (k.fn == 0x8011A9FC) {
        entry[7] &= static_cast<std::uint8_t>(~0x10);
        w.flags &= ~0x10u;
      } else {
        entry[7] |= 0x10;
        w.flags |= 0x10u;
      }
      if (trace) std::fprintf(stderr, "[level keys] %s -> entry +0x04 bit 0x10 %s\n", k.key,
                              k.fn == 0x8011A9FC ? "cleared" : "set");
      continue;
    }
    if (entry && k.fn == 0x8011AFCC) {  // use_fog: entry +0x04 |= 0x40000 (800A039C then sets the frame's fog)
      entry[5] |= 0x04;
      w.flags |= 0x40000;
      if (trace) std::fprintf(stderr, "[level keys] %s -> entry +0x04 |= 0x40000\n", k.key);
      continue;
    }
    if (entry && k.fn == 0x8011AF2C) {  // cam_tilt=: entry +0x98 = the value (only when one was read; 800AD4C4's roll)
      float v;
      if (read_float(val, v)) put_bef32(entry + 0x98, g_key_float);
      if (trace) std::fprintf(stderr, "[level keys] %s -> entry +0x98 = %g\n", k.key, bef32(entry + 0x98));
      continue;
    }
    if (std::strncmp(k.key, "playtype=", 9) == 0) {
      w.playtype = int(&k - kKeywords) - 3;  // (default 0 .. twist 4)
      SocksSetPlaytype(w.playtype);
      if (std::getenv("LSW_TRACE_PLAYTYPE"))  // (not in the original)
        std::fprintf(stderr, "[playtype] config \"%s\": entry +0x43 = %d\n", k.key, w.playtype);
      continue;
    }
    // The rest: plain setters of the entry (DAT_8040B250), each only when a value was read. None of these keywords
    // occurs outside a block in the disc's 74 config texts (campos_seek= / camang_seek= / current_speed= only in sock
    // blocks), so with the shipped data none runs.
    if (entry && k.fn == 0x8011AA30) {  // current_speed=: +0x64, and every sock record +0x6C
      float v;
      if (!read_float(val, v)) continue;
      put_bef32(entry + 0x64, g_key_float);
      SocksSetField(0x6C, g_key_float);
      if (trace) std::fprintf(stderr, "[level keys] %s -> entry +0x64 = %g\n", k.key, bef32(entry + 0x64));
      continue;
    }
    if (entry && (k.fn == 0x8011AC0C || k.fn == 0x8011AC18 || k.fn == 0x8011AC24)) {  // start_x= / y= / z=: +0x68..+0x70
      float v;
      const int off = k.fn == 0x8011AC0C ? 0x68 : k.fn == 0x8011AC18 ? 0x6C : 0x70;
      if (read_float(val, v)) put_bef32(entry + off, g_key_float);
      if (trace) std::fprintf(stderr, "[level keys] %s -> entry +0x%X = %g\n", k.key, off, bef32(entry + off));
      continue;
    }
    if (entry && (k.fn == 0x8011AC30 || k.fn == 0x8011AC98)) {
      // campos_seek= / camang_seek=: +0x74 / +0x78 = |value| (8000ED40), and every sock record +0x8C / +0x90
      float v;
      if (!read_float(val, v)) continue;
      const bool pos = k.fn == 0x8011AC30;
      put_bef32(entry + (pos ? 0x74 : 0x78), std::fabs(g_key_float));
      SocksSetField(pos ? 0x8Cu : 0x90u, std::fabs(g_key_float));
      if (trace) std::fprintf(stderr, "[level keys] %s -> entry +0x%X = %g\n", k.key, pos ? 0x74 : 0x78, std::fabs(g_key_float));
      continue;
    }
    if (entry && k.fn == 0x8011AD00) {  // farclip_hack=: +0x7C = the value clamped to 0.1 .. 50 (DAT_801ABE28 / 2C)
      float v;
      if (!read_float(val, v)) continue;
      float c = g_key_float;
      if (c < 0.1f) c = 0.1f;
      else if (50.0f < c) c = 50.0f;
      put_bef32(entry + 0x7C, c);
      if (trace) std::fprintf(stderr, "[level keys] %s -> entry +0x7C = %g\n", k.key, c);
      continue;
    }
    if (entry && 0x8011AF38 <= k.fn && k.fn <= 0x8011AF8C) {
      // waterripple_startcol_r= .. endcol_a= (8011AF38 + 0xC each): the byte +0x9C .. +0xA3 = the integer's low byte
      int v;
      const int off = 0x9C + int((k.fn - 0x8011AF38u) / 0xCu);
      if (read_int(val, v)) entry[off] = std::uint8_t(v);
      if (trace) std::fprintf(stderr, "[level keys] %s -> entry +0x%X = %d\n", k.key, off, entry[off]);
      continue;
    }
    if (entry && k.fn == 0x8011AF98) {  // waterripple_life=: +0xA4 = the value
      float v;
      if (read_float(val, v)) put_bef32(entry + 0xA4, g_key_float);
      if (trace) std::fprintf(stderr, "[level keys] %s -> entry +0xA4 = %g\n", k.key, bef32(entry + 0xA4));
      continue;
    }
    if (entry) stub_hit(k.fn, k.key);  // (every keyword above has its handler: none left)
  }
  // After the pass (LAB_8010DAD8): entry +0x80 (fade near) at most +0x84 (fade far).
  if (entry && bef32(entry + 0x84) < bef32(entry + 0x80)) put_bef32(entry + 0x80, bef32(entry + 0x84));
}

// ConfigureLevel 8010CD84, the settings section (8010DAF4..8010E7F8), unless the entry's +0x04 has bit 0 (read before
// the keyword pass). Only the FIRST "settings_start=" of the text (80007CA8, case folded); its block must end
// ("settings_end") before any later "settings_start=". The number after '=' (digits, or '-' then digits) must have
// digits, else nothing is read; the shared integer word (0x3684) starts as the COUNT of those digits. Inside the block
// (the end's character zeroed while it is read) each key is searched from after the number; a key found writes the
// entry (DAT_8040B250) from the shared word, which a value with digits replaced first:
//   farclip= +0x4C (clamped 10 .. 20000, DAT_801AAE7C / 80), nearclip= +0x48 (0.001 .. 1, 801AAE84 / 88),
//   fognear= +0x50, fogfar= +0x54 (floats, the float word from the keyword pass);
//   fogr= +0x58, fogg= +0x59, fogb= +0x5A, foga= +0x5B (at most 0x7F);
//   backr_top= +0x5C and +0x5F, backg_top= +0x5E and +0x5F, backb_top= +0x60 and +0x61,
//   backr_bottom= +0x5D, backg_bottom= +0x5F, backb_bottom= +0x61 (bytes; the offsets as the code has them).
// The settings blocks' other keys (haze*, *_x, *_gc, fogdensity, settings_y, ...) are not read here. DAT_80409930 /
// DAT_8040A754 keep the last key's match (written only, not ported).
static void level_settings(LevelWorld& w) {
  if (w.config_len <= 0 || w.level < 0 || w.level >= kLevelCount) return;
  std::uint8_t* entry = kLevels[w.level].raw;
  if (be32(entry + 4) & 1) return;
  const std::string text(ConfigText(), static_cast<std::size_t>(w.config_len));
  const char* st = NuStrIStr(text.c_str(), "settings_start=");
  if (!st) return;
  const char* body = st + std::strlen("settings_start=");
  const char* next = NuStrIStr(body, "settings_start=");
  const char* end = NuStrIStr(body, "settings_end");
  if (!end || (next && next < end)) return;
  int n = 0;
  while (unsigned(body[n] - '0') < 10 || (n == 0 && body[n] == '-')) ++n;
  if (n == 0) return;  // (8010DB74: a lone '-' counts: n = 1, the number reads as 0)
  const std::string block(body + n, end);
  const char* b = block.c_str();
  float& fw = g_key_float;  // (local_12c)
  int iw = n;
  static const bool trace = std::getenv("LSW_TRACE_SETTINGS") != nullptr;  // (not in the original)
  auto key_f = [&](const char* key) -> bool {
    const char* p = NuStrIStr(b, key);
    if (!p) return false;
    float v;
    if (read_float(p + std::strlen(key), v)) fw = v;
    return true;
  };
  auto key_i = [&](const char* key) -> bool {
    const char* p = NuStrIStr(b, key);
    if (!p) return false;
    int v;
    if (read_int(p + std::strlen(key), v)) iw = v;
    return true;
  };
  auto clampf = [](float v, float lo, float hi) { return v < lo ? lo : (hi < v ? hi : v); };
  if (key_f("farclip=")) put_bef32(entry + 0x4C, clampf(fw, 10.0f, 20000.0f));
  if (key_f("nearclip=")) put_bef32(entry + 0x48, clampf(fw, 0.001f, 1.0f));
  if (key_f("fognear=")) put_bef32(entry + 0x50, fw);
  if (key_f("fogfar=")) put_bef32(entry + 0x54, fw);
  if (key_i("fogr=")) entry[0x58] = std::uint8_t(iw);
  if (key_i("fogg=")) entry[0x59] = std::uint8_t(iw);
  if (key_i("fogb=")) entry[0x5A] = std::uint8_t(iw);
  if (key_i("foga=")) entry[0x5B] = std::uint8_t(0x7F < iw ? 0x7F : iw);
  if (key_i("backr_top=")) entry[0x5C] = entry[0x5F] = std::uint8_t(iw);
  if (key_i("backg_top=")) entry[0x5E] = entry[0x5F] = std::uint8_t(iw);
  if (key_i("backb_top=")) entry[0x60] = entry[0x61] = std::uint8_t(iw);
  if (key_i("backr_bottom=")) entry[0x5D] = std::uint8_t(iw);
  if (key_i("backg_bottom=")) entry[0x5F] = std::uint8_t(iw);
  if (key_i("backb_bottom=")) entry[0x61] = std::uint8_t(iw);
  if (trace)
    std::fprintf(stderr,
                 "[settings] %s: near %g far %g fog %g..%g rgba %d %d %d %d back %02X%02X%02X %02X%02X%02X\n",
                 kLevels[w.level].name, bef32(entry + 0x48), bef32(entry + 0x4C), bef32(entry + 0x50),
                 bef32(entry + 0x54), entry[0x58], entry[0x59], entry[0x5A], entry[0x5B], entry[0x5C], entry[0x5D],
                 entry[0x5E], entry[0x5F], entry[0x60], entry[0x61]);
}

// ConfigureLevel 8010CD84, the equivalentobject section (80110AB0..80110D70): world +0x2D0 = the arena, +0x2D4 = 0;
// while fewer than 0x40 groups, each "equivalentobject_start" .. "equivalentobject_end" block (case folded; a block
// whose end comes after the next start is skipped) is one group: each obj=" in it (at most 64 per group) names a
// special of the level scene (+0x1C0) by its letters, digits and '_' up to the quote (at most 31); found ones
// (80012D00, warn 1) are appended. A group is kept even when empty. (+0x2D0 = 0 when there is none.)
static void level_equivalents(LevelWorld& w) {
  w.equivalents.clear();
  if (w.config_len <= 0) return;
  const std::string text(ConfigText(), static_cast<std::size_t>(w.config_len));
  static const bool warn = std::getenv("LSW_TRACE_SPECIALS") != nullptr;  // (the original warns: quiet here)
  static const bool trace = std::getenv("LSW_TRACE_EQUIVALENTS") != nullptr;  // (not in the original)
  const char* p = text.c_str();
  const std::size_t start_len = std::strlen("equivalentobject_start");
  while (w.equivalents.size() != 0x40) {
    const char* s = NuStrIStr(p, "equivalentobject_start");
    if (!s) break;
    const char* body = s + start_len;
    const char* next = NuStrIStr(body, "equivalentobject_start");
    const char* end = NuStrIStr(body, "equivalentobject_end");
    if (!end || (next && next < end)) {
      p = body;  // (80110D3C: on past the start)
      continue;
    }
    const std::string block(body, end);
    std::vector<NuSpecial> group;
    const char* q = block.c_str();
    while (group.size() <= 0x3F) {
      const char* o = NuStrIStr(q, "obj=\"");
      if (!o) break;
      const char* name = o + 5;
      char buf[32];
      int k = 0;
      while (k < 0x1F && name[k] != '"' &&
             (unsigned((name[k] | 0x20) - 'a') < 26 || unsigned(name[k] - '0') < 10 || name[k] == '_'))
        buf[k] = name[k], ++k;
      buf[k] = 0;
      if (k <= 0) {
        // An empty name (or one starting with anything but a letter, digit or '_'): 80110C94 sets the search back to
        // this obj=" itself (r28 = r29 + 0), so 80007CA8 finds it again and the original never leaves the loop (no
        // count bounds it: the group grows only on a found special). PORT DIVERGENCE: the group ends here instead of
        // freezing. None of the disc's 34 blocks (84 obj=, 74 texts) has one.
        static bool told = false;
        if (!told && (told = true))
          std::fprintf(stderr, "[equivalents] an empty obj=\"\" (the original hangs here): group ended\n");
        break;
      }
      NuSpecial sp;
      if (NuSpecialFind(w.scene.get(), &sp, buf, warn ? 1 : 0)) group.push_back(sp);
      else if (trace) std::fprintf(stderr, "[equivalents] %s: not found\n", buf);
      q = name + k + 1;
    }
    if (trace) std::fprintf(stderr, "[equivalents] group %d: %d specials\n", int(w.equivalents.size()), int(group.size()));
    w.equivalents.push_back(std::move(group));
    p = end + std::strlen("equivalentobject_end");
  }
}

// ConfigureLevel 8010CD84, its last section (with config text only): world +0x1E04..+0x1E10 = -1, then each
// "default_sfx_start" .. "default_sfx_end" block (case-folded, 80007CA8; a start with no end before the next start
// is skipped) reads "sfx_default=", "sfx_default_form=", "sfx_default_switch=": an unquoted name of letters, digits
// and '_' (up to 31; a value starting '"' reads nothing) -> 8006B244. "sfx_default_null=" is never read (the loop's
// flag is set after the third key). A key read gives 800E3928(world, 0, 0) (the level's sound users).
static void level_default_sfx(LevelWorld& w) {
  if (w.config_len <= 0) return;
  for (int& id : w.sfx_default) id = -1;
  static const char* const keys[4] = {"sfx_default=", "sfx_default_form=", "sfx_default_switch=", "sfx_default_null="};
  std::string text(ConfigText(), static_cast<std::size_t>(w.config_len));
  const char* p = text.c_str();
  const std::size_t start_len = std::strlen("default_sfx_start");
  while (const char* s = NuStrIStr(p, "default_sfx_start")) {
    const char* body = s + start_len;
    const char* next = NuStrIStr(body, "default_sfx_start");
    char* end = const_cast<char*>(NuStrIStr(body, "default_sfx_end"));
    if (!end || (next && next < end)) {
      p = body;
      continue;
    }
    const char saved = *end;
    *end = 0;
    for (int k = 0; k < 3; ++k) {
      if (const char* v = NuStrIStr(body, keys[k])) {
        v += std::strlen(keys[k]);
        char name[0x40];
        int n = 0;
        unsigned c = static_cast<unsigned char>(v[0]);
        if (c != '"') {
          while (std::isalnum(static_cast<int>(c)) || c == '_') {
            name[n] = v[n];
            ++n;
            if (0x1E < n || (c = static_cast<unsigned char>(v[n])) == '"') break;
          }
        }
        name[n] = 0;
        if (0 < n) w.sfx_default[k] = SfxFind(name);  // 8006B244
        if (std::getenv("LSW_TRACE_LEVEL_KEYS"))  // (not in the original)
          std::fprintf(stderr, "[level keys] %s\"%s\" -> world +0x%X = %d\n", keys[k], name, 0x1E04 + k * 4,
                       w.sfx_default[k]);
      }
      if (w.sfx_default[k] != -1) LevelSoundUserAdd(w, nullptr, nullptr, w.sfx_default[k]);  // 800E3928(world, 0, 0, id)
    }
    *end = saved;
    p = end + std::strlen("default_sfx_end");
  }
}

namespace {
int g_chris_owner = 0;  // DAT_80409AF8: only ever written by 80147088 (to 0), so always 0
}  // namespace

// 80146018 (chris.c): +0x1980 = 1; levels 0x1B..0x1D take the pod race block (+0x198C, 0xB020 bytes) and level 0x56
// (Dogfight_A) its 0x63F40-byte block (+0x1984: +0x636D4 = 0x100, +0x636D0 = block + 0x5D6D0, +0x63728 = 1 (DAT_801AF65C)
// or the first sock's +0x6C / 11 (DAT_801AF664) when that is not 0, +0x63734 = 0), both 16-aligned from the world's
// arena (+0x184 / +0x188; "Out of mem for Chris S Level" past its end); any other level: +0x1980 = 0.
void ChrisLevelStart(LevelWorld& w) {
  w.chris_on = 1;
  if (0x1A < w.level && w.level < 0x1E) {
    w.chris_race = true;
    return;
  }
  if (w.level == 0x56) {
    LevelWorld::ChrisBlock& b = w.chris_block;
    b.on = true;
    b.mem.assign(LevelWorld::ChrisBlock::kSize, 0);  // (the arena's bytes: taken as zero)
    b.u(0x636D4) = 0x100;
    b.u(0x636D0) = 0x5D6D0;
    b.f(0x63728) = 1.0f;
    // (**(world +0x2DC) +0x6C: the original reads it unguarded; the port's socks may be missing.)
    if (const std::uint32_t sock = SocksEntry(0)) {
      const float v = gc::load<float>(sock + 0x6C);
      if (v != 0.0f) b.f(0x63728) = v / 11.0f;
    }
    b.u(0x63734) = 0;
    if (std::getenv("LSW_TRACE_CHRIS"))  // (not in the original)
      std::fprintf(stderr, "[chris] Dogfight block: +0x63728 = %g\n", b.f(0x63728));
    return;
  }
  w.chris_on = 0;
}

float g_chris_9b40[4] = {};
float g_chris_9b5c = 0.0f;

namespace {
// 80143468(t = block +0x34A0, block): DAT_802E9B40..4C = 4, 4, 4, 1 (DAT_801AF450 / 454); t +0x00..+0x0C = (-141,
// -121, -1034, 1) (DAT_801AF458..460, 454); t +0x10 = 0 on level 0x56, else &DAT_801E17C0 (kept as 1); the 0x100 x
// 0x60 table at +0x636D0 (block +0x5D6D0) zeroed and +0x636D8 = 0 when +0x636D4 != 0; t +0x2C = the block, +0x1C = 4,
// +0x18 = +0x14 = 0; block +0x63730 = +0x6372C = 1.
void chris_track_reset(LevelWorld& w) {
  LevelWorld::ChrisBlock& b = w.chris_block;
  const std::size_t t = 0x34A0;
  g_chris_9b40[0] = g_chris_9b40[1] = g_chris_9b40[2] = 4.0f;
  g_chris_9b40[3] = 1.0f;
  b.f(t + 0x00) = -141.0f;
  b.f(t + 0x04) = -121.0f;
  b.f(t + 0x08) = -1034.0f;
  b.f(t + 0x0C) = 1.0f;
  b.u(t + 0x10) = w.level == 0x56 ? 0 : 1;
  if (b.u(0x636D4) != 0) {
    std::memset(b.mem.data() + b.u(0x636D0), 0, std::size_t(b.u(0x636D4)) * 0x60);  // 80155D54
    b.u(0x636D8) = 0;
  }
  b.u(t + 0x2C) = 0;  // (the block's own address)
  b.u(t + 0x1C) = 4;
  b.u(t + 0x18) = 0;
  b.u(t + 0x14) = 0;
  b.f(0x63730) = 1.0f;
  b.f(0x6372C) = 1.0f;
}

// 801433C0(block, n): n records of 0x50 bytes from +0: +0x00..+0x0C = (80, 55, 200, 1) (DAT_801AF438..444),
// +0x18 = 200, +0x10 / +0x14 / +0x1C..+0x3C = 0, the shorts +0x40 / +0x42 = 0, +0x48 = 0xFFFFFF, +0x4C = 5 (DAT_801AF44C).
void chris_ship_slots(LevelWorld::ChrisBlock& b, int n) {
  for (int i = 0; i < n; ++i) {
    const std::size_t r = std::size_t(i) * 0x50;
    b.f(r + 0x00) = 80.0f;
    b.f(r + 0x04) = 55.0f;
    b.f(r + 0x08) = 200.0f;
    b.f(r + 0x0C) = 1.0f;
    b.f(r + 0x10) = 0.0f;
    b.f(r + 0x14) = 0.0f;
    b.f(r + 0x18) = 200.0f;
    for (std::size_t o = 0x1C; o <= 0x3C; o += 4) b.f(r + o) = 0.0f;
    b.at<std::uint16_t>(r + 0x40) = 0;
    b.at<std::uint16_t>(r + 0x42) = 0;
    b.u(r + 0x48) = 0xFFFFFF;
    b.f(r + 0x4C) = 5.0f;
  }
}
}  // namespace

// 801451A4: the reset. +0x636F0 = (-141, -121, -1034, 0) and +0x636E0 = (-1456.9, 326.5, -394, 0) (DAT_801AF580..598);
// +0x63700 = (F0 - E0) x 1.1 (DAT_801AF59C; 8000CA1C), F0 = E0 + it; +0x63710 = its length (8000CB50), +0x63714 = 1 /
// that, +0x63718 = 0. Then the players' sock times (creature +0x62C = the sock track's +0x2C; read unguarded): past 435
// (DAT_801AF5A4) for either player: s = 131.1 (DAT_801AF5A8); else past 196 (DAT_801AF5B4): s = 59.2 (DAT_801AF5B8);
// with s: +0x6371C = s, +0x63720 = s x 94.977 / 59.45 (DAT_801AF5AC / 5B0), +0x63724 = (that - dt) x 94.977 / 59.45;
// else the three are 0. The 8 records of 0x680 at +0xE0 (5 sub-records of 0x130: +0xD0 / +0xD4 / +0x110 = 0; the
// record's +0x708 = 0, +0x710 = 0xFF00, +0x714 = 0 from the 0x680 base), 80143468(+0x34A0), 801433C0(block, 2), the 0x60
// records of 0x130 at +0x564D0 (+0xD0 / +0xD4 / +0x110 = 0), the 0x100 records of 0x530 at +0x34D0 (+0x404 = +0x408,
// +0x518 = +0x514), DAT_80409B5C = random x 10 + 3 (8000C038; DAT_801AF5BC / 5C0).
void ChrisReset(LevelWorld& w) {
  LevelWorld::ChrisBlock& b = w.chris_block;
  if (!b.on) return;  // (the original dereferences the pointer: never null on Dogfight_A)
  b.f(0x636F0) = -141.0f;
  b.f(0x636F4) = -121.0f;
  b.f(0x636F8) = -1034.0f;
  b.f(0x636FC) = 0.0f;
  b.f(0x636E0) = -1456.9f;
  b.f(0x636E4) = 326.5f;
  b.f(0x636E8) = -394.0f;
  b.f(0x636EC) = 0.0f;
  float v[3];
  for (int k = 0; k < 3; ++k) v[k] = (b.f(0x636F0 + 4 * k) - b.f(0x636E0 + 4 * k)) * 1.1f;
  for (int k = 0; k < 3; ++k) {
    b.f(0x63700 + 4 * k) = v[k];
    b.f(0x636F0 + 4 * k) = b.f(0x636E0 + 4 * k) + v[k];
  }
  const float len = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
  b.f(0x63710) = len;
  b.f(0x63718) = 0.0f;
  b.f(0x63714) = 1.0f / len;
  float t[2];
  for (int i = 0; i < 2; ++i) t[i] = gc::load<float>(SockTrackOf(i).rec + 0x2C);  // (801D5338 / 533C +0x62C)
  float s = 0.0f;
  bool on = true;
  if (435.0f < t[0] || 435.0f < t[1]) s = 131.1f;
  else if (196.0f < t[0] || 196.0f < t[1]) s = 59.2f;
  else on = false;
  if (on) {
    const float s2 = s * 94.9774169921875f / 59.449684143066406f;
    b.f(0x6371C) = s;
    b.f(0x63720) = s2;
    b.f(0x63724) = (s2 - g_frame_dt) * 94.9774169921875f / 59.449684143066406f;
  } else {
    b.f(0x63724) = b.f(0x63720) = b.f(0x6371C) = 0.0f;
  }
  for (int i = 0; i < 8; ++i) {
    const std::size_t r = std::size_t(i) * 0x680;
    for (int j = 0; j < 5; ++j) {
      const std::size_t s5 = r + 0xE0 + std::size_t(j) * 0x130;
      b.u(s5 + 0x110) = 0;
      b.u(s5 + 0xD0) = 0;
      b.u(s5 + 0xD4) = 0;
    }
    b.u(r + 0x714) = 0;
    b.u(r + 0x710) = 0xFF00;
    b.u(r + 0x708) = 0;
  }
  chris_track_reset(w);
  chris_ship_slots(b, 2);
  for (int i = 0; i < 0x60; ++i) {
    const std::size_t r = 0x564D0 + std::size_t(i) * 0x130;
    b.u(r + 0x110) = 0;
    b.u(r + 0xD0) = 0;
    b.u(r + 0xD4) = 0;
  }
  for (int i = 0; i < 0x100; ++i) {
    const std::size_t r = 0x34D0 + std::size_t(i) * 0x530;
    b.u(r + 0x404) = b.u(r + 0x408);
    b.u(r + 0x518) = b.u(r + 0x514);
  }
  g_chris_9b5c = ScriptRand01() * 10.0f + 3.0f;
  if (std::getenv("LSW_TRACE_CHRIS"))  // (not in the original)
    std::fprintf(stderr, "[chris] reset: sock times %.2f %.2f -> speed %.2f / %.2f / %.2f, track length %.2f, 9B5C %.3f\n",
                 t[0], t[1], b.f(0x6371C), b.f(0x63720), b.f(0x63724), len, g_chris_9b5c);
}

// 80147088: clears the world's +0x1984 (80146018's block) and +0x1988; DAT_80409AF8 too when it matches +0x1988.
void ChrisLevelFree(LevelWorld& w) {
  w.chris_block = LevelWorld::ChrisBlock{};
  if (g_chris_owner == w.chris_1988) g_chris_owner = 0;
  w.chris_1988 = 0;
}

// 800AC698: the vehicle models' scenes freed (8002A3A8), +0x1FC first down to +0x1CC; each record's word 0 cleared.
// (Their +8, the special's instance, is left; the world's memory is cleared next load. The port drops the whole
// record, so no instance outlives its scene.)
void VehicleModelsFree(LevelWorld& w) {
  for (int i = 4; i >= 0; --i) w.vehicle_models[i] = LevelWorld::VehicleModel{};
}

void WorldFree(LevelWorld& w) {  // 800CBF60
  w.brick_model = LevelWorld::StatusModel{};  // 80141D20
  w.kit_model = LevelWorld::StatusModel{};    // 80141CD8
  VehicleModelsFree(w);  // 800AC698
  w.vehicle_scene.reset();  // 8002A3A8
  MinicutsFree(w);  // 8011EB70
  w.scene.reset();  // 800A1F54: the level scene (+0x1C0) freed (8002A3A8) and cleared
  if (w.anm_slot != -1) AnmFree(w.anm_slot), w.anm_slot = -1;  // 800663D8 + 800663F0(+0x5E8)
  DebrisLevelFree(w);  // (+0x5E0: 8006AE9C + 8006B03C; slots 2..7)
  ParLevelFree(w);     // (+0x5E4: 80075CD8 + 80075B44; then every .par file still on, 1..7)
  ChrisLevelFree(w);  // 80147088
  // (The terrain +0x1C4 lives in the world's memory, which 800CAC5C clears.)
  TerrainFree();
  SocksFree();
  ObstaclesFree();
  ForceFree();
}

int WorldSetLevel(LevelWorld& w, int level) {  // 800CAC5C
  if (w.loaded) {
    if (w.level == level && level != -1 && Level(level).area() != -1 && !GameRestart()) return 0;  // (DAT_804090E0)
    WorldFree(w);
  }
  if (GameRestart()) {  // the other world holding this level is freed too (its states switched in around it)
    LevelWorld& o = (&w == &World(0)) ? World(1) : World(0);
    if (o.loaded && o.level == level) {
      static const bool trace = std::getenv("LSW_TRACE_PRELOAD") != nullptr;  // (not in the original)
      if (trace) std::fprintf(stderr, "[preload] restart: the other world's level %d freed\n", level);
      LevelWorld* cur = CurrentWorld();
      if (cur && cur != &o) WorldStatesSwitch(WorldSlot(cur), WorldSlot(&o));
      WorldFree(o);  // 800CBF60
      if (cur && cur != &o) WorldStatesSwitch(WorldSlot(&o), WorldSlot(cur));
    }
  }
  w.scene.reset();  // the world's memory cleared (FUN_80155D54(world, 0, 0x1E18) and its arena)
  w.effects.reset();
  w.minicuts.reset();
  w.ptl_slot = -1;
  w.anm_slot = -1;  // (+0x5E8)
  w.vehicle_scene.reset();
  for (LevelWorld::VehicleModel& v : w.vehicle_models) v = LevelWorld::VehicleModel{};  // (+0x1CC..: arena scenes)
  w.chris_on = 0;      // (+0x1980)
  w.chris_race = false;  // (+0x198C)
  w.path.clear(), w.base.clear(), w.pad.clear();
  for (const NuSpline*& sp : w.splines) sp = nullptr;
  for (int& id : w.sfx_default) id = 0;
  for (LevelWorld::SoundUser& u : w.sound_users) u = LevelWorld::SoundUser{};
  w.sound_user_count = 0;
  for (std::uint16_t& m : w.sfx_mask) m = 0;  // (the world cleared: 0, not -1, when the level has no config text)
  w.config_len = 0, w.loaded = 0, w.started = 0, w.no_pickups = 0, w.area = -1, w.area_rec = 0, w.area_x = -1, w.area_y = -1, w.area_x_rec = 0, w.state_idx = -1, w.entry = nullptr, w.flags = 0, w.mipmap_mode = 0, w.playtype = 0;
  w.level = level;
  if (level != -1) {
    const LevelEntry& e = Level(level);
    w.entry = &e;
    w.flags = e.flags();
    w.mipmap_mode = e.raw[0x41];
    w.playtype = e.raw[0x43];
    w.area = e.area();
    if (w.area != -1) {
      w.area_rec = LevelAreaRecord(w.area);  // +0x1AC
      w.area_x = gc::InitMemory() ? std::int8_t(gc::load<std::uint8_t>(w.area_rec + 0x3B)) : -1;  // +0x1A0 (801DC0AF)
      w.area_y = gc::InitMemory() ? std::int8_t(gc::load<std::uint8_t>(w.area_rec + 0x3C)) : -1;  // +0x1A4 (801DC0B0)
    }
    if (w.area_x != -1) w.area_x_rec = 0x801DC9C4u + std::uint32_t(w.area_x) * 0x10u;  // +0x1B0
    {  // +0x1B4: entry +0x45, -1 or above 0x11 none
      const int n = std::int8_t(e.raw[0x45]);
      w.state_idx = (n == -1 || n > 0x11) ? -1 : n;
    }
    w.path = std::string("levels\\") + e.dir;
    w.base = w.path + "\\" + e.name;
    w.pad = w.base + ".pad";
    LevelSoundUsersReset(w);  // 800E64DC
  }
  return 1;
}

void WorldLoad(LevelWorld& w) {  // 800CAEC0
  load_config_text(w);  // 8011A96C
  config_options(w);    // 8010CB48 (DAT_8040AFF0, the load-abort flag, stays 0)
  if (w.flags & 4) {
    std::string name;
    if (w.level == kLevelTitles) name = std::string("levels\\titles\\") + titles_scene(g_language);
    else if (w.level == kLevelStatus /* && DAT_80408FE0 */) name = std::string("levels\\status\\") + status_scene(g_language);
    else name = w.base;
    name += ".gsc";
    // DAT_80407D60 = mip-map mode + 1 while the scene loads (read by the texture loader: not ported).
    w.scene = NuGScnLoad(name.c_str());  // 8002A4B0
    if (!w.scene) std::fprintf(stderr, "[level] %s: scene not loaded\n", name.c_str());
    // 800BA740: empty (a stack frame and nothing else). r3 still holds NuGScnLoad's scene, so the caller's store
    // world +0x1E14 = "its result" copies the scene pointer (+0x1C0). Nothing reads +0x1E14: a scan of every
    // load / store / addi displacement in the code finds only this store (800CB120), so the port keeps no field.
    LevelSceneLoaded();  // 800BA740
    // 8002171C / 80021738 / 8001384C: every instance's animation record keeps its rate (+0x54 = +0x40).
    if (w.scene)
      for (NuInstAnim& a : w.scene->inst_anims) a.rate0 = a.rate;
  }
  LoadingIconsOut();  // (DAT_8040AFF0 0: DAT_80408ED8 -> 8009D5D0(0.3, "icons", 1), 800A1C70(2))
  if (!(w.flags & 0x4000)) {
    // 800AC248 x 5 (each followed by a DAT_8040AFF0 test: a reset request leaves the load; not ported).
    static const struct { const char* name; std::uint32_t flag; } kVehicles[5] = {
        {"mtt", 0x80}, {"att", 0x100}, {"republicgunship", 0x400}, {"gunganbongo", 0x800}, {"royalnaboostarship", 0x2000}};
    for (int i = 0; i < 5; ++i) vehicle_model_load(w.vehicle_models[i], kVehicles[i].name, w.flags & kVehicles[i].flag);
  } else {
    if (w.area != -1) {
      kit_model_load(w.kit_model, w.area);  // 80141B38
      kit_pieces(w.kit_model);              // 80141358
    }
    brick_pieces(w.brick_model);  // 80141958
    if (std::getenv("LSW_TRACE_STATUS"))
      std::fprintf(stderr, "[status] models: kit area %d, %d pieces; bricks %d pieces\n", w.kit_model.area,
                   int(w.kit_model.pieces.size()), int(w.brick_model.pieces.size()));
  }
  // 800CB338: the vehicle things (stuff\vehicle_things.gsc, +0x1C8: the gunships' icons, ...) when the area's
  // record (801DC074 + area x 0x68) has flag 1 at +0x32 (DAT_8040AFB8, set by 800CA4AC: areas 3, 10 and 13) and
  // level flag 0x1000 is clear. (The other readers of DAT_8040AFB8, two-player paths, still take 0.)
  if (w.area != -1 && gc::InitMemory() && (gc::load<std::uint8_t>(0x801DC074u + std::uint32_t(w.area) * 0x68u + 0x32u) & 1) &&
      !(w.flags & 0x1000)) {
    w.vehicle_scene = NuGScnLoad("stuff\\vehicle_things.gsc");
    if (!w.vehicle_scene) std::fprintf(stderr, "[level] stuff\\vehicle_things.gsc: not loaded\n");
  }
  DebrisLevelLoad(w);  // 8010BC60 (+0x5E0, +0x1B8)
  MinicutsLoad(w);  // 8011E8D4 (world +0x5EC.., the minicut slots)
  SocksBuild(w);  // 80095BA0 when !(flags & 0x5000) (+0x2DC)
  find_splines(w);  // 800B4758
  find_specials(w);  // 800BA628
  // ConfigureLevel 8010CD84 (DAT_8040B250 = the entry, DAT_8040B254 = the world), as its sections:
  ConfigNumberWord() = 0.0f;  // (local_12c: stack data in the original, ASSUMED 0)
  level_keywords(w);  // its keyword pass (table 801DEC64)
  level_settings(w);  // its settings section (-> entry +0x48..+0x61)
  ObstaclesConfigure(w);  // ConfigureLevel's obstacle section (-> world +0x238 / +0x23C)
  level_equivalents(w);  // its equivalentobject section (-> world +0x2D0 / +0x2D4)
  TeleportsConfigure(w);  // its teleport section (-> world +0x220 / +0x224)
  TurretsConfigure(w);  // its turret section (-> world +0x578)
  LevelDoorsConfigure(w);  // its door section (-> world +0x240 / +0x244)
  SocksConfigure(w);  // 80098D48 (with config text), 80096824
  level_default_sfx(w);  // ConfigureLevel's default_sfx section (-> world +0x1E04)
  ObstaclesLockTargets(w);  // 801056B0
  ObstaclesLevelStart(w);   // 80105884 (-> 8010500C)
  if (w.area == 0x15) HubKitsLoad(w);  // 800E12F8 (the hub's minikit pieces)
  // 800A1D44: world +0x1C4 = 0, then with level flag 8 the terrain (8004C538 / 8005A3F8).
  if (w.flags & 8) TerrainLoad(w);
  ObjLevelLoad(w);  // 800A1DF4
  LevelParLoad(w);  // 8010BCF0 (+0x5E4 the level .par, +0x1BC its template table)
  ForceLoad(w);  // 801271A0 + 801270F8 when !(flags & 0x5000) (world +0x57C)
  if (!(w.flags & 0x5000)) {
    AISysLoad(w);  // 80086A04 (world +0x2E8: "ai", or "ai_freeplay" in free play)
    AISysCnxCreate(w, 0x20);  // 8012CA84(.., world +0x188, 0x20) -> world +0x570
    AIScriptsSoundUsers(w, nullptr);  // 8013560C(world, the global scripts DAT_8040AF30)
    if (AiSys* s = AISys()) AIScriptsSoundUsers(w, s);  // 8013560C(world, world +0x2E8 +0x18: the level's)
    AISysObjCtrlCreate(w, 0x10);  // 80108AAC(.., world +0x188, world +0x1C0, 0x10) -> world +0x574
  }
  AIAwareHeaderCreate();  // 80095038(0x1098, .., world +0x188) -> world +0x2E0 (the creature array's header)
  if (!(w.flags & 0x5000)) TurretsAllocate();  // 8014068C (world +0x578, unless ConfigureLevel made it)
  RtlLevelLoad(w);  // 8013F9E0 when flags & 4 (+ 80071668 / 80071CC8 -> +0x764 / +0x768), else none
  ForceBuild(w);  // 80126FDC when !(flags & 0x5000) (-> 8011F17C)
  ForceClearPlayed();  // (80126FDC after it: DAT_804005EC / 80400BEC / 804011EC)
  if (w.config_len > 0) {  // config passes
    BlowupsConfigure(w);  // 801177C0 (blowup_start)
    TubesConfigure(w);  // 8011A0EC (tube_start)
    ObstaclesDoorTriggersConfigure(w);  // 80118478 (doortrigger_start)
    ZipupsConfigure(w);  // 80118A44 (zipup_start)
  }
  EffectsConfigure(w);  // 80118E74 (rippleeffects_start)
  ForceSoundsConfigure(w);  // 80119B00
  LevelSfxRemoveConfigure(w, ConfigText());  // 8011A678(world, the config buffer: never null)
  // World +0x710 (800CAEC0): no pick-ups in an area whose record (+0x1AC) has +0x32 bit 1 (areas 3, 10, 13) or
  // with level flags 0x5000; else 8013EF38.
  w.no_pickups = ((w.area != -1 && (AreaFlags(w.area) & 1)) || (w.flags & 0x5000)) ? 1 : 0;
  if (!w.no_pickups) PickupsLoad(w);  // 8013EF38
  if (!(w.flags & 0x4000)) ChrisLevelStart(w);  // 80146018
  w.loaded = 1;  // +0x190
}

namespace {
std::uint8_t g_rooms_seen[0x101] = {};  // 802D9F18 (= [-1]) and PTR_DAT_80408F94 -> 802D9F19
}  // namespace

void LevelPortals(const LevelWorld& w) {  // 8009EB80 (its walk and copy)
  if (!w.scene) return;
  NuGScn& s = *w.scene;
  // DAT_8040AF9C (the camera took a minicut's matrix): the walk and the copy are skipped (the rooms stay as they
  // were), except that 800AD4C4 itself walked with a draw_world cut's camera, which is this one.
  if (MinicutCameraHeld() && !MinicutDrawWorld()) return;
  NuPortalItems items;
  items.count = s.bounds_count;
  items.spheres = s.bounds_a;
  items.boxes = s.bounds_b;
  items.always = s.disp ? Rel(s.disp + 0x88) : nullptr;
  NuPortalWalk(s.portals, items, NuDlCurrentCamera());  // 8001FAB8, 8001F804 (+0x1C0)
  g_rooms_seen[0] = 1;  // (DAT_802D9F18)
  std::memset(g_rooms_seen + 1, 0, 0x100);
  const NuPortalView& v = s.portals.view;
  for (int r = 0; r < s.portals.room_count && r < 0x100; ++r)
    g_rooms_seen[1 + r] = (std::size_t(r) < v.seen.size() && v.seen[std::size_t(r)]) ? 1 : 0;
  // (The rest of 8009EB80: 8002933C, the scene's draw, then 80043D8C / 80043328 / 80067114.)
  SwayDraw();  // 80043D8C / 80043328 (empty tables: sway.hpp)
}

bool LevelRoomSeen(int room) {
  if (NuPortalsOff()) return true;  // (LSW_NO_PORTALS: not in the original)
  return g_rooms_seen[1 + int(std::int8_t(room))] != 0;
}

void WorldStart(LevelWorld& w) {  // 800CB8F0
  PickupFlagsClear();  // (803EAF84, 0x80 bytes)
  RtlDynClear();       // 80071DA0 (at 800CBA88: the dynamic lights)
  SfxRequestReset();  // 8006DBE8
  LevelSoundRequests(w);  // 800E3DC4
  if (w.flags & 0x4000) CharDropLevelModels();  // 800D4C00(0), 800A1EE8(1)
  if (w.ptl_slot != -1) DebrisStartEmitters(int(std::int8_t(w.ptl_slot)));  // 8006AD0C(+0x5E3)
  if (w.par_file != -1) ParStart(w.par_file);  // 80075C78(+0x5E4)
  TerrainLevelStart(w);  // 8005A560, 8005A42C(+0x1C4), 8004D4D0, 8004D600, 8005A8D4(1.0)
  special_platforms(w);  // 800BA6AC
  TurretsWorldStart(w);  // 801407F8
  ObjWorldStart(w.scene.get());  // 800698B0 / 80066474 / 80066290 (80066484: world +0x1C4)
  // 8004D4D0, the scene at time 0 (80029050(0.0)), 80066524(0.0), 8004D600 (80043F58 / 80043484 between
  // them not ported).
  TerrainFrameBegin();
  if (w.scene) NuGScnUpdate(*w.scene, 0.0f);
  ObjUpdate(0.0f);  // 80066524(DAT_801A4EAC = 0)
  TerrainFrameEnd();
  CreatureStartPositions(w);  // 800C8E38
  LevelStateVisit(w);  // (world +0x1B4 +0x1D0 |= 0x80000000)
  CreaturesWorldStart();  // 800D4C88 (DAT_80409430 = world +0x2E0 +4 just before)
  CreatureSpawnPlayers(w);    // 800A489C
  PickupsWorldStart(w);  // 8013C620
  LevelDoorsWorldStart();  // 800C9490
  BurnoutWorldStart(w.entry);  // 8010BBD8(world +0x1A8)
  ForceWorldStart();  // (803ED4B0 cleared among 800CB8F0's 80155D54 calls)
  LevelCallbacksWorldStart();  // (80155D54(&DAT_8040B060, 0, 8))
  FadeSpecialsClear();  // (800CB8F0: 80155D54(802DA1F8, 0, 0x60), 80155D54(803EB044, 0, 0x40))
  // (The level's special records are cleared first: 803EAD24 0x120 bytes, ...)
  if (const std::uint32_t cb = w.entry ? w.entry->callback(0x18) : 0)
    if (!RunLevelCallback(cb)) stub_hit(cb, "level start callback (+0x18)");
  if (w.level == kLevelTitles) LevelTitlesStarted();  // (the titles branch after it: 8040B0BC = 1.0)
  // 80075D00(menu, cursor): the level's menu. A status level (flag 0x4000) or level 0x7E: menu 0x1B, the status
  // screen; credits 0x7D: 8010C8C8 (CreditsStart) then menu 0x1A; titles 0x7C: menu 1 or 0 by DAT_80408FE0 (with its
  // 8040B02C / 8040B0C0 / 800B9B6C / 800B43F0 part, in FrontEndStart); other levels -1: no menu (the stack's current
  // level cleared). In the hub area (world +0x19C = 0x15) first: DAT_8040B194 = 0, DAT_804091FC = 0 (the free-play
  // request: not ported), free play (DAT_804091F8) off. Before the call the current level's slot is set to -1.
  if (w.level != kLevelTitles) {
    int menu = -1;
    if ((w.flags & 0x4000) || w.level == kLevelStatus) menu = 0x1B;
    else if (w.level == kLevelCredits) {
      CreditsStart();  // 8010C8C8
      menu = 0x1A;
    }
    if (w.area == 0x15) {
      GameAfterLoadingClear();  // DAT_8040B194 = 0
      GameSetFreePlay(false);
    }
    MenuClearTop();  // (803D9080[DAT_80408A24] = 0xFFFF)
    MenuSet(menu, -1);
  }
  ClockSet(g_world_clock, 0.0f);  // 800B9928 (DAT_801A4EAC = 0.0, 803EAB60)
  if (w.anm_slot == -1) {  // 800A1E64: "%s.anm" (the level's base path) when it opens
    const std::string anm = w.base + ".anm";
    if (NuFileSize(anm.c_str()) > 0) w.anm_slot = AnmLoad(anm.c_str(), w.scene.get());  // (8006F8A8(1) around it)
  }
  w.started = 1;  // +0x194
  CreaturePlayerLights();  // 800A474C (at 800CBD30)
  FadeSpecialsHide();  // 800CC500
}

int LevelSurvey() {
  // (Before any level: the game's boot loads (800CA018), as a real boot does; WorldLoad's debris table reads them.)
  BootLoadsNow();
  int scenes = 0, missing = 0, config = 0, no_config = 0;
  long splines = 0, bad_splines = 0, named = 0;
  for (int i = 0; i < kLevelCount; ++i) {
    LevelWorld& w = World(0);
    WorldSetLevel(w, i);
    WorldLoad(w);
    const bool want = (w.flags & 4) != 0;
    if (w.config_len > 0) ++config;
    else ++no_config, std::fprintf(stderr, "[levels] %3d %s: no config text\n", i, Level(i).name);
    if (want && w.scene) {
      ++scenes;
      for (const NuSpline& sp : w.scene->splines) {
        ++splines;
        const bool inside = sp.points >= w.scene->file && sp.count >= 0 &&
                            sp.points + sp.count * 12 <= w.scene->file + w.scene->size && sp.name && sp.name[0];
        if (!inside) ++bad_splines, std::fprintf(stderr, "[levels] %3d %s: bad spline\n", i, Level(i).name);
      }
      for (const NuSpline* sp : w.splines) named += sp != nullptr;
    }
    if (want && !w.scene) ++missing, std::fprintf(stderr, "[levels] %3d %s: no scene\n", i, Level(i).name);
    WorldSetLevel(w, -1);
  }
  std::fprintf(stderr, "[levels] %d levels: %d with config text (%d without), %d scenes loaded, %d missing\n",
               kLevelCount, config, no_config, scenes, missing);
  std::fprintf(stderr, "[levels] %ld splines (%ld bad), %ld found by name (800B4758)\n", splines, bad_splines, named);
  return (missing || bad_splines) ? 1 : 0;
}

int WorldSlot(const LevelWorld* w) { return !w ? -1 : w == &World(0) ? 0 : 1; }

void WorldStatesSwitch(int from, int to) {
  ObstaclesWorldSwitch(from, to);
  TurretsWorldSwitch(from, to);
  EffectsWorldSwitch(from, to);
  ForceWorldSwitch(from, to);
  LevelDoorsWorldSwitch(from, to);
  PickupsWorldSwitch(from, to);
  AISysWorldSwitch(from, to);
  AIAwareWorldSwitch(from, to);
  TerrainWorldSwitch(from, to);
  SocksWorldSwitch(from, to);
}

void WorldStatesReset() {
  ObstaclesWorldReset();
  TurretsWorldReset();
  ForceWorldReset();
  LevelDoorsWorldReset();
  PickupsWorldReset();
  AISysWorldReset();
  AIAwareWorldReset();
}

}  // namespace lsw
