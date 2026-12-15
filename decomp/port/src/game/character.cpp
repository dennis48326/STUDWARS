// gameapi characters (port, the model side). See character.hpp.
#include "game/character.hpp"
#include "game/sfx.hpp"

#include "game/apisave.hpp"
#include "game/gamemenu.hpp"
#include "game/gcmem.hpp"
#include "game/force.hpp"
#include "game/creature.hpp"
#include "game/level.hpp"
#include "game/main.hpp"
#include "lsw/port.hpp"
#include "nu2/nuanim.hpp"
#include "nu2/nufile.hpp"
#include "nu2/nuhgobj.hpp"
#include "nu2/nustring.hpp"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace lsw {

namespace {

// The anim lists (+0x10), then the character table 801D2DD0 (char_tables.inc).
#define AREA_LEVELS(i, ...)
#define AREA_MODELS(i, ...)
#define AREA_RAW(i, ...)
#define CHAR(t, dir, file, ...)
#define INFO_DEFAULT(...)
#define LM(i, ...)
#define CHAR_ANIMS(t, ...) CharAnim kAnims_##t[] = {__VA_ARGS__};  // (bsa_default= writes them)
#include "game/char_tables.inc"
#undef CHAR_ANIMS
#undef CHAR
#define CHAR_ANIMS(t, ...)
#define CHAR(t, dir, file, ...) {t, dir, file, kAnims_##t[0].name ? kAnims_##t : nullptr, {__VA_ARGS__}},
CharEntry kChars[kCharTypes] = {
#include "game/char_tables.inc"
};
#undef CHAR
#define CHAR(t, dir, file, ...)
#undef INFO_DEFAULT
#define INFO_DEFAULT(...) {__VA_ARGS__}
const std::uint8_t kInfoDefault[0xEC] =
#include "game/char_tables.inc"
;
#undef INFO_DEFAULT
#define INFO_DEFAULT(...)
#undef CHAR_ANIMS
#undef CHAR
#undef AREA_LEVELS
#undef AREA_MODELS
#undef AREA_RAW
#undef LM

// The area table 801DC074: each area's level list (+0x00) and model list (+0x04).
#define CHAR_ANIMS(t, ...)
#define CHAR(t, dir, file, ...)
#define INFO_DEFAULT(...)
#define LM(i, ...)
#define AREA_RAW(i, ...)
#define AREA_MODELS(i, ...)
#define AREA_LEVELS(i, ...) const std::int16_t kAreaLevels_##i[] = {__VA_ARGS__};
#include "game/char_tables.inc"
#undef AREA_LEVELS
#define AREA_LEVELS(i, ...)
#undef AREA_MODELS
#define AREA_MODELS(i, ...) const std::uint8_t kAreaModels_##i[] = {__VA_ARGS__};
#include "game/char_tables.inc"
#undef AREA_MODELS
#define AREA_MODELS(i, ...)
#undef AREA_LEVELS
#define AREA_LEVELS(i, ...) {kAreaLevels_##i, kAreaModels_##i},
struct AreaLists { const std::int16_t* levels; const std::uint8_t* models; };
const AreaLists kAreas[kAreaCount] = {
#include "game/char_tables.inc"
};
#undef AREA_LEVELS
#define AREA_LEVELS(i, ...)
#undef AREA_RAW
#define AREA_RAW(i, ...) {__VA_ARGS__},
const std::uint8_t kAreaRaw[kAreaCount][0x68] = {  // the records themselves (0x68 bytes, in area order)
#include "game/char_tables.inc"
};
#undef AREA_LEVELS
#undef AREA_MODELS
#undef AREA_RAW
#undef LM
#undef INFO_DEFAULT
#undef CHAR
#undef CHAR_ANIMS

CharInfo g_info[kCharTypes];                    // 803E05F0
CharSlot g_slots[kCharSlots];                   // system [6]
std::int16_t g_type_slot[kCharTypes];           // system [7]
std::uint32_t g_flags[kCharTypes];              // entry +0x04 (the original writes the table)
int g_kept = 0;                                 // system [3]
int g_used = 0;                                 // system [4]
bool g_keep_next = false;                       // DAT_80408DF4

// The anim cache (system [9]: 0x380 entries of 0x34 bytes {path, -> data}; [0xB] used, [0xA] loaded with
// keep, [0xC] misses). (Nothing here trims it: the original's trim is elsewhere, not found yet.)
constexpr int kAnimCacheMax = 0x380;
struct AnimCacheEntry {
  std::string path;
  std::unique_ptr<NuAnim> data;
};
std::vector<AnimCacheEntry> g_anim_cache;
int g_anim_cache_kept = 0, g_anim_cache_misses = 0;

// The per-file branch of 80092230: the cache entry for path (stricmp), else a load into a new entry.
const NuAnim* anim_cached(const std::string& path, bool keep) {
  for (const AnimCacheEntry& e : g_anim_cache)
    if (NuStrICmp(path.c_str(), e.path.c_str()) == 0) return e.data.get();
  if (int(g_anim_cache.size()) >= kAnimCacheMax) {
    ++g_anim_cache_misses;
    return nullptr;
  }
  auto a = NuAnimLoad(path.c_str());  // 80018CDC
  if (!a) return nullptr;              // (the entry's name is written but not counted)
  if (keep) ++g_anim_cache_kept;
  g_anim_cache.push_back({path, std::move(a)});
  return g_anim_cache.back().data.get();
}

// config_80114874: one key's mask. The first hit of key outside an anim_start..anim_end block; up to 8
// comma-separated ints after it; mask = OR of 1 << n (n < 32); written only when one int was read.
void read_mask(const char* text, const char* key, std::uint32_t& out) {
  const std::size_t klen = std::strlen(key);
  for (const char* p = std::strstr(text, key); p; p = std::strstr(p + 1, key)) {
    // Inside a block: the last anim_start before p comes after the last anim_end before p.
    const char* last_start = nullptr;
    const char* last_end = nullptr;
    for (const char* q = std::strstr(text, "anim_start"); q && q < p; q = std::strstr(q + 1, "anim_start"))
      last_start = q;
    for (const char* q = std::strstr(text, "anim_end"); q && q < p; q = std::strstr(q + 1, "anim_end"))
      last_end = q;
    if (last_start && (!last_end || last_end < last_start)) continue;
    const char* s = p + klen;
    std::uint32_t mask = 0;
    int n = 0;
    for (int i = 0; i < 8; ++i) {
      char* e = nullptr;
      const long v = std::strtol(s, &e, 10);
      if (e == s) break;
      ++n;
      if (v >= 0 && v < 32) mask |= 1u << v;
      s = e;
      while (*s == ' ' || *s == '\t') ++s;
      if (*s != ',') break;
      ++s;
    }
    if (n) out = mask;
    return;
  }
}

// The key table 801DEE38 (config_80114AE8's main pass): {key, handler 8011AFE0.., value kind}. Kinds: 2 a
// float, 1 an int, 4 the text after the key, 0 none. The handlers write the character entry (8040A758: no
// test) or its info record (8040A75C: only when the entry's info is not the shared default 801D2CE4,
// 8040A764; every type has its own copy here, so always).
void put_f(std::uint8_t* p, float v) {
  std::uint32_t u;
  std::memcpy(&u, &v, 4);
  p[0] = std::uint8_t(u >> 24), p[1] = std::uint8_t(u >> 16), p[2] = std::uint8_t(u >> 8), p[3] = std::uint8_t(u);
}

enum KeyAct : std::uint8_t {
  kEntF,       // entry float at off
  kRadius,     // entry +0x2C = |v|, +0x30 = -|v|, +0x34 = |v| (8000ED40 fabs)
  kFlag,       // entry +0x04 |= bits
  kLoc,        // info byte = v when 0 <= v <= 15
  kPos,        // info byte = v when v > 0
  kByte255,    // info byte = clamp(v, 0, 255)
  kInfoF,      // info float
  kAbsF,       // info float = |v| (stop_speed)
  kMinSpeed,   // info +0x08 = v when v <= +0x0C
  kMaxSpeed,   // info +0x0C = v when v >= +0x08
  kAirGrav,    // info +0x20 / +0x28 / +0x2C
  kGtZero,     // info float = v when v > 0 (801ABE3C.. are 0)
  kHover,      // info +0x64 = max(v, 0)
  kDeg,        // info float = v x pi / 180
  kCoins,      // info s16 +0xB8 = clamp(v, 0, 10000) / 10 x 10
  kMedRes,     // info +0xB0 = |v|; +0xB4 raised to it
  kLowRes,     // info +0xB0 = v when larger
  kVariant,    // info byte +0xE5 = bits
  kBsa,        // every anim list record: flag 8 set (bits 1) / cleared (bits 0)
  kSfx,        // info s16 = 8006B244("NAME") of a quoted, upper-cased name
};

struct KeyEntry {
  const char* key;
  std::uint8_t kind;  // 801DEE38 +8
  KeyAct act;
  std::uint16_t off;
  std::uint32_t bits;
};

const KeyEntry kKeys[] = {
    {"mass=", 2, kEntF, 0x28, 0}, {"radius=", 2, kRadius, 0, 0}, {"miny=", 2, kEntF, 0x30, 0},
    {"maxy=", 2, kEntF, 0x34, 0}, {"scale=", 2, kEntF, 0x38, 0},
    {"collision_locator=", 1, kLoc, 0xE0, 0}, {"weapon_locator=", 1, kLoc, 0xCC, 0},
    {"weapon_locator_1=", 1, kLoc, 0xCC, 0}, {"weapon_locator_2=", 1, kLoc, 0xCD, 0},
    {"weapon_locator_3=", 1, kLoc, 0xCE, 0}, {"weapon_locator_4=", 1, kLoc, 0xCF, 0},
    {"weapon_shoot_locator=", 1, kLoc, 0xD0, 0}, {"weapon_shoot_locator_1=", 1, kLoc, 0xD0, 0},
    {"weapon_shoot_locator_2=", 1, kLoc, 0xD1, 0}, {"shield_locator=", 1, kLoc, 0xDC, 0},
    {"shield_hit_points=", 1, kPos, 0xC3, 0}, {"plasma_bolt_locator=", 1, kLoc, 0xDD, 0},
    {"tag_locator=", 1, kLoc, 0xDF, 0}, {"head_locator=", 1, kLoc, 0xDE, 0}, {"head_joint=", 1, kLoc, 0xC9, 0},
    {"cloak_joint=", 1, kLoc, 0xCA, 0}, {"cloak_joint2=", 1, kLoc, 0xCB, 0},
    {"stop_speed=", 2, kAbsF, 0x00, 0}, {"min_speed=", 2, kMinSpeed, 0x08, 0}, {"max_speed=", 2, kMaxSpeed, 0x0C, 0},
    {"tiptoe_speed=", 2, kInfoF, 0x10, 0}, {"walk_speed=", 2, kInfoF, 0x14, 0}, {"run_speed=", 2, kInfoF, 0x18, 0},
    {"backwards_factor=", 2, kInfoF, 0x1C, 0}, {"air_gravity=", 2, kAirGrav, 0x20, 0},
    {"water_gravity=", 2, kInfoF, 0x24, 0}, {"lunge_gravity=", 2, kInfoF, 0x28, 0},
    {"slam_gravity=", 2, kInfoF, 0x2C, 0}, {"jump_speed=", 2, kInfoF, 0x34, 0},
    {"jump_2_speed=", 2, kInfoF, 0x40, 0}, {"acceleration=", 2, kInfoF, 0x4C, 0},
    {"bsa_default=on", 0, kBsa, 0, 1}, {"bsa_default=off", 0, kBsa, 0, 0},
    {"streak_r=", 1, kByte255, 0xC5, 0}, {"streak_g=", 1, kByte255, 0xC6, 0}, {"streak_b=", 1, kByte255, 0xC7, 0},
    {"streak_a=", 1, kByte255, 0xC8, 0}, {"streak_time=", 2, kGtZero, 0x68, 0},
    {"hit_points=", 1, kByte255, 0xC2, 0}, {"lunge_speed=", 2, kInfoF, 0x54, 0},
    {"lunge_jumpspeed=", 2, kInfoF, 0x58, 0}, {"slam_jumpspeed=", 2, kInfoF, 0x5C, 0},
    {"rocket_locator=", 1, kLoc, 0xDA, 0}, {"rocket_locator_2=", 1, kLoc, 0xDB, 0},
    {"baddie", 0, kFlag, 0, 4}, {"jedi", 0, kFlag, 0, 8}, {"droid", 0, kFlag, 0, 0x10},
    {"heavy_robot", 0, kFlag, 0, 0x80010}, {"protocol", 0, kFlag, 0, 0x30}, {"astromech", 0, kFlag, 0, 0x50},
    {"blaster", 0, kFlag, 0, 0x80}, {"high_jump", 0, kFlag, 0, 0x200000}, {"teleport", 0, kFlag, 0, 0x400000},
    {"zipup", 0, kFlag, 0, 0x1000000}, {"untargetable", 0, kFlag, 0, 0x800000}, {"sphere", 0, kFlag, 0, 0x1000},
    {"orientate", 0, kFlag, 0, 0x100}, {"neutral", 0, kFlag, 0, 0x200}, {"pod", 0, kFlag, 0, 0x20000},
    {"complex_shadow", 0, kFlag, 0, 0x40000}, {"can_open_doors", 0, kFlag, 0, 0x400},
    {"can_shoot_offscreen", 0, kFlag, 0, 0x2000}, {"big_vehicle", 0, kFlag, 0, 0x4000},
    {"dontpush", 0, kFlag, 0, 0x8000}, {"jetpack", 0, kFlag, 0, 0x10000}, {"non_stick", 0, kFlag, 0, 0x800},
    {"jump_speed_double=", 2, kInfoF, 0x60, 0}, {"blobshadow_size=", 2, kGtZero, 0x94, 0},
    {"blobshadow_alpha=", 1, kByte255, 0xC4, 0}, {"hover_time=", 2, kHover, 0x64, 0},
    {"coinvalue=", 1, kCoins, 0xB8, 0}, {"maxheadturn=", 2, kDeg, 0x70, 0}, {"maxheadtilt=", 2, kDeg, 0x74, 0},
    {"headrotrate=", 2, kDeg, 0x78, 0}, {"headmovement2", 0, kFlag, 0, 0x100000}, {"gungan", 0, kFlag, 0, 0x2000000},
    {"cannotbigjump", 0, kFlag, 0, 0x4000000}, {"no_offpath_respawn", 0, kFlag, 0, 0x8000000},
    {"variant=obiwankenobi", 0, kVariant, 0xE5, 0}, {"variant=padme", 0, kVariant, 0xE5, 1},
    {"variant=anakin", 0, kVariant, 0xE5, 2}, {"variant=macewindu", 0, kVariant, 0xE5, 3},
    {"variant=clone", 0, kVariant, 0xE5, 4}, {"variant=battle", 0, kVariant, 0xE5, 5},
    {"variant=anakinspod", 0, kVariant, 0xE5, 6}, {"variant=naboostarfighter", 0, kVariant, 0xE5, 7},
    {"variant=republicgunship", 0, kVariant, 0xE5, 8}, {"variant=jedistarfighterep3", 0, kVariant, 0xE5, 9},
    {"cloak_up_angle=", 2, kDeg, 0x7C, 0}, {"cloak_down_angle=", 2, kDeg, 0x80, 0},
    {"viewrange=", 2, kInfoF, 0x84, 0}, {"heardistance=", 2, kInfoF, 0x88, 0},
    {"max_viewheight=", 2, kInfoF, 0x8C, 0}, {"min_viewheight=", 2, kInfoF, 0x90, 0},
    {"mediumres_swapdist=", 2, kMedRes, 0xB0, 0}, {"lowres_swapdist=", 2, kLowRes, 0xB0, 0},
    {"thingy_locator=", 1, kLoc, 0xE1, 0}, {"podengine_damage=", 1, kLoc, 0xE2, 0},
    {"podengine_damage_2=", 1, kLoc, 0xE3, 0}, {"turn_rate=", 2, kGtZero, 0x98, 0},
    {"sfx_die=", 4, kSfx, 0xBC, 0}, {"sfx_hurt=", 4, kSfx, 0xBE, 0},
};

// 80007CA8: strstr, case-insensitive.
const char* stristr(const char* s, const char* k) {
  for (; *s; ++s) {
    const char* a = s;
    const char* b = k;
    while (*b && *a && std::tolower(std::uint8_t(*a)) == std::tolower(std::uint8_t(*b))) ++a, ++b;
    if (!*b) return s;
  }
  return nullptr;
}

// 80114AE8's backward search: the occurrence of k that ends at or before at (case-sensitive; a mismatch
// restarts the match one character further back without re-testing it).
const char* rfind_back(const char* begin, const char* at, const char* k) {
  const int n = int(std::strlen(k));
  const char* p = at;
  for (int i = n - 1; i >= 0; --i) {
    if (p < begin) return nullptr;
    if (*p != k[i]) i = n;
    --p;
  }
  return p + 1;
}

void apply_key(int t, const KeyEntry& k, float fv, int iv, const char* sv) {
  std::uint8_t* ent = kChars[t].raw;
  CharInfo& ci = g_info[t];
  std::uint8_t* inf = ci.raw;
  auto getf = [&](int off) { return bef32(inf + off); };
  switch (k.act) {
    case kEntF: put_f(ent + k.off, fv); break;
    case kRadius: {
      const float r = std::fabs(fv);
      put_f(ent + 0x34, r), put_f(ent + 0x30, -r), put_f(ent + 0x2C, r);
      break;
    }
    case kFlag: g_flags[t] |= k.bits; break;
    case kLoc: if (iv >= 0 && iv <= 15) inf[k.off] = std::uint8_t(iv); break;
    case kPos: if (iv > 0) inf[k.off] = std::uint8_t(iv); break;
    case kByte255: inf[k.off] = std::uint8_t(iv > 255 ? 255 : iv < 0 ? 0 : iv); break;
    case kInfoF: put_f(inf + k.off, fv); break;
    case kAbsF: put_f(inf + k.off, std::fabs(fv)); break;
    case kMinSpeed: if (fv <= getf(0x0C)) put_f(inf + 0x08, fv); break;
    case kMaxSpeed: if (fv >= getf(0x08)) put_f(inf + 0x0C, fv); break;
    case kAirGrav: put_f(inf + 0x2C, fv), put_f(inf + 0x20, fv), put_f(inf + 0x28, fv); break;
    case kGtZero: if (fv > 0.0f) put_f(inf + k.off, fv); break;
    case kHover: put_f(inf + k.off, fv < 0.0f ? 0.0f : fv); break;
    case kDeg: put_f(inf + k.off, (fv * 3.1415927f) / 180.0f); break;
    case kCoins: {
      const int v = iv > 10000 ? 10000 : iv < 0 ? 0 : iv;
      const int c = (v / 10) * 10;
      inf[k.off] = std::uint8_t(c >> 8), inf[k.off + 1] = std::uint8_t(c);
      break;
    }
    case kMedRes: {
      const float v = std::fabs(fv);
      put_f(inf + 0xB0, v);
      if (getf(0xB4) < v) put_f(inf + 0xB4, v);
      break;
    }
    case kLowRes: if (fv > getf(0xB0)) put_f(inf + 0xB0, fv); break;
    case kVariant: inf[k.off] = std::uint8_t(k.bits); break;
    case kBsa:
      if (CharAnim* a = const_cast<CharAnim*>(kChars[t].anims))
        for (; a->name; ++a) a->flags = k.bits ? (a->flags | 8) : (a->flags & ~8u);
      break;
    case kSfx: {
      if (*sv != '"') break;
      char name[64];
      int n = 0;
      for (++sv; *sv && *sv != '"' && n < 63; ++sv) name[n++] = char(std::toupper(std::uint8_t(*sv)));
      name[n] = 0;
      const int id = SfxFind(name);  // 8006B244
      inf[k.off] = std::uint8_t(id >> 8), inf[k.off + 1] = std::uint8_t(id);
      break;
    }
  }
}

// config_80114AE8's key pass: each key's FIRST hit (case-insensitive); skipped when that hit sits in an
// anim_start..anim_end block (no later hit is tried). Values: floats take digits, one '.', a leading '-';
// ints digits with a leading '-'; nothing read = the handler isn't called.
int read_keys(int t, const char* text) {
  int used = 0;
  for (const KeyEntry& k : kKeys) {
    const char* hit = stristr(text, k.key);
    if (!hit) continue;
    const char* sb = rfind_back(text, hit, "anim_start");
    const char* eb = rfind_back(text, hit, "anim_end");
    const char* sa = stristr(hit, "anim_start");
    const char* ea = stristr(hit, "anim_end");
    const bool outside = !sb || (eb && sb < eb) || !ea || (sa && sa < ea);
    if (!outside) continue;
    const char* v = hit + std::strlen(k.key);
    char buf[32];
    int n = 0;
    float fv = 0.0f;
    int iv = 0;
    if (k.kind == 2) {
      bool dot = false;
      for (;; ++n) {
        const char ch = v[n];
        if (!(ch >= '0' && ch <= '9') && (ch != '.' || dot)) {
          if (n == 0 && ch == '-') {
          } else {
            break;
          }
        }
        if (ch == '.') dot = true;
        if (n < 31) buf[n] = ch;
      }
      if (!n) continue;
      buf[n < 31 ? n : 31] = 0;
      fv = float(std::atof(buf));  // 800077E8
    } else if (k.kind == 1) {
      if (v[0] == '-') buf[n] = v[n], ++n;
      while (v[n] >= '0' && v[n] <= '9' && n < 31) buf[n] = v[n], ++n;
      if (!n) continue;
      buf[n] = 0;
      iv = std::atoi(buf);  // 80007FF8
    }
    apply_key(t, k, fv, iv, v);
    ++used;
  }
  return used;
}

}  // namespace

std::uint8_t g_area15_players[8] = {3, 4, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};  // 8040B024 (8 bytes)
std::uint8_t g_area15_models[7] = {3, 1, 4, 1, 0x49, 1, 0xFF};  // 8040B048
std::uint8_t g_area15_pick[2] = {3, 4};                         // DAT_80409074 / DAT_80409078

// --- the character unlocks ---

const std::uint8_t kHubChars[57] = {0x03, 0x04, 0x1E, 0x09, 0x19, 0x1C, 0x17, 0x0A, 0x14, 0x05, 0x2C, 0x0D, 0x18, 0x1D,
                                    0x23, 0x16, 0x0F, 0x61, 0x5B, 0x64, 0x67, 0x48, 0x63, 0x4E, 0x5F, 0x4D, 0x2B, 0x40,
                                    0x02, 0x3F, 0x01, 0x12, 0x15, 0x08, 0x00, 0x43, 0x41, 0x3E, 0x07, 0x35, 0x6D, 0x6F,
                                    0x70, 0x6E, 0x0E, 0x71, 0x4A, 0x65, 0x66, 0x68, 0x69, 0x53, 0x62, 0x06, 0x21, 0x7C,
                                    0xFF};
std::uint8_t g_unlocked[0x40] = {3, 4, 0xFF};  // 801D56C8 (the data's start)
int g_unlocked_count = 0;                      // DAT_8040B044 (.bss)

namespace {

constexpr int kUnlockBits = 0x1D8;  // 803E0470 = the progress block 803E0298 + 0x1D8: 5 words, bit t = type t

void unlock_bit_set(int t) {
  g_progress[kUnlockBits + (t >> 5) * 4 + 3 - ((t & 0x1F) >> 3)] |= std::uint8_t(1u << (t & 7));
}
bool unlock_bit(int t) {
  return (g_progress[kUnlockBits + (t >> 5) * 4 + 3 - ((t & 0x1F) >> 3)] >> (t & 7)) & 1;
}
int hub_index(int t) {  // the record index in 801D53C8, or -1
  for (int i = 0; kHubChars[i] != 0xFF; ++i)
    if (kHubChars[i] == t) return i;
  return -1;
}
bool trace_unlocks() {
  static const bool on = std::getenv("LSW_TRACE_UNLOCKS") != nullptr;
  return on;
}

}  // namespace

int CharHubIndex(int t) { return hub_index(t); }  // 800AC340
bool CharUnlocked(int t) {  // 800AC304
  for (int i = 0; g_unlocked[i] != 0xFF; ++i)
    if (g_unlocked[i] == t) return true;
  return false;
}

int CharUnlock(int t) {  // 800AAE44
  if (CharUnlocked(t) || hub_index(t) == -1 || g_unlocked_count == 0x3F) return 0;
  g_unlocked[g_unlocked_count] = std::uint8_t(t);
  g_unlocked[g_unlocked_count + 1] = 0xFF;
  ++g_unlocked_count;
  unlock_bit_set(t);
  if (trace_unlocks()) std::fprintf(stderr, "[unlock] 0x%02X (%d unlocked)\n", t, g_unlocked_count);
  return 1;
}

void CharUnlocksRebuild() {  // 800AC384
  g_unlocked[0] = 0xFF;
  g_unlocked_count = 0;
  for (int t = 0; t < 0x85; ++t)
    if (unlock_bit(t)) CharUnlock(t);
  int n = 0;  // the count again: up to the 0xFF, at most 0x3F
  while (g_unlocked[n] != 0xFF && ++n < 0x3F) {
  }
  g_unlocked_count = n;
}

void CharUnlockRange(int start, int n) {  // 800AC444 (no 0x3F test, as in the original)
  if (n <= 0) return;
  int done = 0;
  for (const std::uint8_t* p = kHubChars + start; *p != 0xFF; ++p) {
    const std::uint8_t t = *p;
    ++done;
    if (!CharUnlocked(t)) {
      g_unlocked[g_unlocked_count++] = t;
      unlock_bit_set(t);
      g_unlocked[g_unlocked_count] = 0xFF;
      if (trace_unlocks()) std::fprintf(stderr, "[unlock] 0x%02X (range, %d unlocked)\n", t, g_unlocked_count);
    }
    if (done >= n) return;
  }
}

int CharHubCount() {  // DAT_8040B054 (800B3D88): the hub table's records up to type 0x5F, + 1
  int i = 0;
  while (kHubChars[i] != 0x5F) ++i;
  return i + 1;
}

void CharPickPlayers(bool force, int a, int b, std::uint32_t level_flags) {  // 800AB428
  if (AreaFlag1()) return;  // (DAT_8040AFB8: not in a vehicle area)
  if (!force && (level_flags & 0x5002) != 2) return;
  const int want[2] = {a, b};
  for (int i = 0; i < 2; ++i) {
    const int v = want[i];
    if (v == -1 || v == g_area15_pick[i]) continue;
    if (CharUnlocked(v) && v != g_area15_pick[(i + 1) & 1]) g_area15_pick[i] = std::uint8_t(v);
  }
  if (a != b && a == g_area15_pick[1] && b == g_area15_pick[0]) {  // swapped: put back in order
    g_area15_pick[0] = std::uint8_t(a);
    g_area15_pick[1] = std::uint8_t(b);
  }
}

void CharUnlockTestHook() {
  // LSW_UNLOCK_CHARS=N (test hook, not in the original: stands in for the debug menu's 800AC444 and the level-end
  // rewards / Dexter's shop, not ported): the first N hub characters unlocked after a new game's reset.
  static const int n = [] { const char* v = std::getenv("LSW_UNLOCK_CHARS"); return v ? std::atoi(v) : 0; }();
  if (n > 0) CharUnlockRange(0, n);
}

void CharPickTestHook() {
  // LSW_PICK1=<type, hex> (test hook, not in the original: stands in for picking a character in the hub): after a new
  // game's reset, the hub's player 1 pick through 800AB428 (so the type must be unlocked: LSW_UNLOCK_CHARS).
  static const char* v = std::getenv("LSW_PICK1");
  if (v) CharPickPlayers(true, int(std::strtol(v, nullptr, 16)), -1, 0);
}

// 800B3D88 (its area part). The port keeps the levels' areas in its own tables (SetLevelArea); the game's records
// get the boot bytes the original writes:
// - each episode record (801DC9C4 + e x 0x10) +0xC = its areas before 0xFF (at most 8);
// - each of the 0x16 area records (801DC074 + a x 0x68): +0x3A = its levels before -1, +0x3B / +0x3C = 0xFF, then
//   the first episode (0..2) listing the area and its index there; +0x2C (the name's text) 1 when -1.
//   (+0x40 = 803E03A8 + a x 8, the progress pointer, is the port's g_progress: not stored.)
// The hub (0x15) and the bonus areas are in no episode: +0x3B stays -1, which 800C9AF4 tests for the episode doors.
void AreaAssignLevels() {
  for (int a = 0; a < kAreaCount; ++a)
    for (int i = 0; kAreas[a].levels[i] != -1; ++i) SetLevelArea(kAreas[a].levels[i], a, i);
  if (!gc::InitMemory()) return;
  for (int e = 0; e < 3; ++e) {
    const std::uint32_t rec = 0x801DC9C4u + std::uint32_t(e) * 0x10u;
    std::uint8_t n = 0;
    while (std::int8_t(gc::load<std::uint8_t>(rec + 4u + n)) != -1) {
      ++n;
      if (7 < n) break;
    }
    gc::store<std::uint8_t>(rec + 0xCu, n);
  }
  for (int a = 0; a < kAreaCount; ++a) {
    const std::uint32_t rec = 0x801DC074u + std::uint32_t(a) * 0x68u;
    int n = 0;
    while (kAreas[a].levels[n] != -1) ++n;
    gc::store<std::uint8_t>(rec + 0x3Au, std::uint8_t(n));
    std::int8_t ep = -1, idx = -1;
    for (int e = 0; e < 3 && ep == -1; ++e) {
      const std::uint32_t er = 0x801DC9C4u + std::uint32_t(e) * 0x10u;
      const int cnt = gc::load<std::uint8_t>(er + 0xCu);
      for (int i = 0; i < cnt && ep == -1; ++i)
        if (std::int8_t(gc::load<std::uint8_t>(er + 4u + std::uint32_t(i))) == a) ep = std::int8_t(e), idx = std::int8_t(i);
    }
    gc::store<std::uint8_t>(rec + 0x3Bu, std::uint8_t(ep));
    gc::store<std::uint8_t>(rec + 0x3Cu, std::uint8_t(idx));
    if (gc::load<std::int16_t>(rec + 0x2Cu) == -1) gc::store<std::int16_t>(rec + 0x2Cu, 1);
  }
}

void CharArea15Lists() {  // 800AB9F4
  g_area15_players[0] = g_area15_pick[0];
  g_area15_players[1] = g_area15_pick[1];
  g_area15_players[2] = 0xFF;
  g_area15_models[0] = g_area15_pick[0];
  g_area15_models[1] = 1;
  g_area15_models[2] = g_area15_pick[1];
  g_area15_models[3] = 1;
  g_area15_models[4] = 0x49;
  g_area15_models[5] = 1;
  g_area15_models[6] = 0xFF;
}

// --- free play's team (800BA87C) ---

std::uint8_t g_free_list[0x42] = {0xFF};  // 803E82B4: {type, 1} pairs, 0xFF ends (at most 0x20)
int g_free_count = 0;                     // DAT_80409200
int g_free_extra = 0;                     // DAT_8040B144: the ability characters added
int g_free_area = 0;                      // DAT_8040B148: the area list's entries

namespace {

// 800BA87C's add: the first two also go to the player list 8040B024; a type already listed isn't added again.
bool free_add(int t) {
  if (g_free_count >= 0x20) return false;
  if (g_free_count < 2) g_area15_players[g_free_count] = std::uint8_t(t);
  for (int i = 0; i < g_free_count; ++i)
    if (g_free_list[i * 2] == std::uint8_t(t)) return false;
  g_free_list[g_free_count * 2] = std::uint8_t(t);
  g_free_list[g_free_count * 2 + 1] = 1;
  g_free_list[(g_free_count + 1) * 2] = 0xFF;
  ++g_free_count;
  return true;
}

std::uint32_t char_word(int t, int off) { return gc::load<std::uint32_t>(0x801D2DD0u + std::uint32_t(t) * 0x48u + off); }

// The 0x4A quirk of 800BA87C / 800BA74C: type 0x4A doesn't count for abilities 0xC (801D63A8) or 8 (801D63A4).
bool ability_excluded(std::uint32_t mask, int t) {
  return t == 0x4A && (mask == gc::load<std::uint32_t>(0x801D63A8) || mask == gc::load<std::uint32_t>(0x801D63A4));
}

// 800BA74C(mask): an unlocked character (of the 0x85) with all of the mask's ability bits (table +0x04), not one
// with info 801D2CE4 (+0x20) or callback 80103988 (+0x14), at random (800B9ED4 / (0xFFFF / n + 1)); -1 none.
int random_with_ability(std::uint32_t mask) {
  int found[0x85];
  int n = 0;
  for (int t = 0; t < 0x85; ++t) {
    if (char_word(t, 0x20) == 0x801D2CE4u || char_word(t, 0x14) == 0x80103988u) continue;
    if ((char_word(t, 0x04) & mask) != mask || !CharUnlocked(t)) continue;
    if (!ability_excluded(mask, t)) found[n++] = t;
  }
  if (n < 1) return -1;
  if (n == 1) return found[0];
  return found[int(GameRand()) / (0xFFFF / n + 1)];
}

}  // namespace

void CharFreePlayList(int a, int b, int area, int level) {  // 800BA87C
  g_free_extra = 0, g_free_count = 0, g_free_area = 0;
  const int want[2] = {a, b};
  for (int i = 0; i < 2; ++i) {
    int t = want[i];
    if (t == -1) {
      const Creature* c = g_players[i];  // 801D5338[i] +0x1074
      if (!c || c->type == -1) continue;
      t = c->type;
    }
    free_add(t);
  }
  if (g_free_count < 2) {
    // Fewer than two: the level's own pair (entry +0x34 / +0x35) when it has two different ones, else 3 / 4.
    int p0 = 3, p1 = 4;
    if (level != -1) {
      const int l0 = gc::load<std::uint8_t>(0x801D6914u + std::uint32_t(level) * 0xA8u);
      const int l1 = gc::load<std::uint8_t>(0x801D6915u + std::uint32_t(level) * 0xA8u);
      if (l0 != 0xFF && l1 != 0xFF && l0 != l1) p0 = l0, p1 = std::int8_t(l1);
    }
    g_area15_players[0] = std::uint8_t(p0);
    g_free_list[0] = std::uint8_t(p0), g_free_list[1] = 1, g_free_list[2] = 0xFF;
    g_free_count = 1;
    if (p1 != -1 && p1 != p0) {
      g_area15_players[1] = std::uint8_t(p1);
      g_free_list[2] = std::uint8_t(p1), g_free_list[3] = 1, g_free_list[4] = 0xFF;
      g_free_count = 2;
    }
  }
  g_area15_players[2] = 0xFF;  // DAT_8040B026
  // The area's character list (record +0x08: {type, flag} pairs, 0xFF ends).
  if (area != -1) {
    if (std::uint32_t lst = gc::load<std::uint32_t>(0x801DC07Cu + std::uint32_t(area) * 0x68u)) {
      for (std::uint8_t t; (t = gc::load<std::uint8_t>(lst)) != 0xFF; lst += 2) {
        free_add(t);
        ++g_free_area;
      }
    }
  }
  // Not in the attract demo (DAT_80408FE0 == 0): each ability (801D63A4[0..7], not [2]) the team lacks gets a random
  // unlocked character with it.
  for (int k = 0; k < 8; ++k) {
    if (k == 2) continue;
    const std::uint32_t mask = gc::load<std::uint32_t>(0x801D63A4u + std::uint32_t(k) * 4u);
    bool have = false;
    for (int i = 0; g_free_list[i * 2] != 0xFF; ++i) {
      const int t = g_free_list[i * 2];
      if (CharUnlocked(t) && (char_word(t, 0x04) & mask) == mask && !ability_excluded(mask, t)) {
        have = true;
        break;
      }
    }
    if (have) continue;
    const int t = random_with_ability(mask);
    if (t == -1) continue;
    free_add(t);
    ++g_free_extra;
  }
  // 80095AF8(list, 0xF): with type 0xF, also 0x49.
  for (int i = 0; g_free_list[i * 2] != 0xFF; ++i)
    if (g_free_list[i * 2] == 0xF) {
      free_add(0x49);
      break;
    }
}

int EpisodeArea(int e, int i) {  // 801DC9C8 + e x 0x10 + i
  if (e < 0 || e > 2 || i < 0 || i > 7) return -1;
  return std::int8_t(gc::load<std::uint8_t>(0x801DC9C8u + std::uint32_t(e) * 0x10u + std::uint32_t(i)));
}
int EpisodeAreaCount(int e) {  // record +0xC (801DC9D0), counted by 800B3D88: the areas before 0xFF, at most 8
  int n = 0;
  while (n < 8 && EpisodeArea(e, n) != -1) ++n;
  return n;
}
int EpisodeOpenAreas(int e) {  // 800CC6FC: the episode's areas with the open byte (803E03A8 + area x 8)
  int open = 0;
  for (int i = 0; i < EpisodeAreaCount(e); ++i)
    if (g_progress[0x110 + EpisodeArea(e, i) * 8]) ++open;
  return open;
}
const std::int16_t* AreaLevels(int area) { return area >= 0 && area < kAreaCount ? kAreas[area].levels : nullptr; }
std::uint8_t AreaFlags(int area) {
  return area >= 0 && area < kAreaCount ? kAreaRaw[area][0x32] : 0;
}
const std::uint8_t* AreaModels(int area) { return area >= 0 && area < kAreaCount ? kAreas[area].models : nullptr; }

std::uint32_t CharEntry::flags() const { return g_flags[type]; }
float CharEntry::scale() const { return bef32(raw + 0x38); }
CharInfo* CharEntry::info() const { return &g_info[type]; }

CharSlot::~CharSlot() = default;

const CharEntry& Char(int type) { return kChars[type]; }

void APICharacterSysInit() {  // 80091FC0
  for (int i = 0; i < kCharTypes; ++i) {
    g_type_slot[i] = -1;
    g_flags[i] = be32(kChars[i].raw + 4);
  }
  for (CharSlot& s : g_slots) {
    s.type = -1;
    s.model.reset();
  }
  g_kept = g_used = 0;
}

void CharInfoInit() {  // 800A2100
  for (int t = 0; t < kCharTypes; ++t) {
    CharInfo& ci = g_info[t];
    std::memcpy(ci.raw, kInfoDefault, sizeof ci.raw);
    // (+0x00 text id -1 -> 1, the callbacks -> 80103988 / 801039D0: kept in raw, not read here.)
    std::uint8_t saber = 0xFF;
    std::uint16_t text = 0xFFFF;
    switch (t) {
      case 0x4E: case 6: case 8: case 0xE: case 0x4A: saber = 0, text = 0xEE; break;
      case 3: case 0xF: case 0x6D: case 0x70: saber = 1, text = 0xEC; break;
      case 4: case 5: case 0xD: case 0x5B: case 0x5C: case 0x61: case 0x6E: case 0x6F: case 0x75:
        saber = 2, text = 0xF0; break;
      case 0x23: case 0x53: case 0x71: saber = 3, text = 0xF2; break;
      default: break;
    }
    ci.saber = saber;
    ci.saber_text = text;
    ci.raw[0xE4] = saber;  // (803E06D4 + type x 0xEC: the record's own bytes, read as info +0xE4 / +0xC0)
    ci.raw[0xC0] = std::uint8_t(text >> 8), ci.raw[0xC1] = std::uint8_t(text);
    ci.layers_special = be32(ci.raw + 0x9C);
    ci.layers_high = be32(ci.raw + 0xA0);
    ci.layers_medium = be32(ci.raw + 0xA4);
    ci.layers_low = be32(ci.raw + 0xA8);
    ci.layers_dead = be32(ci.raw + 0xAC);
  }
}

// 80114AE8's number readers: a float (digits, one '.', a leading '-'; 800077E8) or an int (a leading '-', digits;
// 80007FF8) right after key. Nothing read leaves the value as it was (the original's running local).
bool block_float(const char* v, float& out) {
  char buf[32];
  int n = 0;
  bool dot = false;
  for (;; ++n) {
    const char ch = v[n];
    if (!(ch >= '0' && ch <= '9') && (ch != '.' || dot)) {
      if (n == 0 && ch == '-') {
      } else {
        break;
      }
    }
    if (ch == '.') dot = true;
    if (n < 31) buf[n] = ch;
  }
  if (!n) return false;
  buf[n < 31 ? n : 31] = 0;
  out = float(std::atof(buf));
  return true;
}
bool block_int(const char* v, int& out) {
  char buf[32];
  int n = 0;
  if (v[0] == '-') buf[n] = v[n], ++n;
  while (v[n] >= '0' && v[n] <= '9' && n < 31) buf[n] = v[n], ++n;
  if (!n) return false;
  buf[n] = 0;
  out = std::atoi(buf);
  return true;
}

// Inside an effect_start .. effect_end block (the anim block's own text from begin): the same test as the keys'
// anim_start .. anim_end one.
bool in_effect(const char* begin, const char* hit) {
  const char* sb = rfind_back(begin, hit, "effect_start");
  const char* eb = rfind_back(begin, hit, "effect_end");
  const char* sa = stristr(hit, "effect_start");
  const char* ea = stristr(hit, "effect_end");
  return !(!sb || (eb && sb < eb) || !ea || (sa && sa < ea));
}

// 80114AE8 with an anim list (param_5): every anim_start="<name>" (letters, digits, '_', up to 31, then '"') whose block
// ends (anim_end) before the next anim_start=" and whose name matches a record of the list (80007DA4, ignoring case)
// sets that record from the block (cut at anim_end while it is read; char flag 1 skips the reading):
//   bsa=on / bsa=off flag 8; fpsec= +0x14; blend_in= / blend_out= +0x0C / +0x10 (absolute); speedmul_speed= +0x18 when
//   > 0 (then its 'e' is turned into 'x' so speed= can't find it, and back after); speedmul_maxfps= +0x1C; cycle=on /
//   cycle=off flag 2 (loops); type=normal clears 0x10, else type=idle sets 0x10, else translate 0x20; can_play_backwards
//   0x80; footsteps 0x100; minreps= / maxreps= +0x0A / +0x0B when > 0; no_headturn / headturn_off 0x40; speed= +0x20;
//   the events (+0x24..+0x30, outside effect_start .. effect_end): frame= (any value), else frame1= or frame_hit= (>= 1);
//   frame2= or frame_end= (>= 1); frame3= (>= 1); frame4= (>= 1); priority= +0x07 (0..255).
// A key with no number keeps the last number read (floats across blocks; ints from the name's length).
// The effect blocks (config_801132E8, with param_6): not ported.
int anim_blocks(int t, std::vector<char>& text, bool skip) {
  CharAnim* list = const_cast<CharAnim*>(kChars[t].anims);
  if (!list) return 0;
  int set = 0;
  float ac = 0.0f;  // (the original's running float: the key pass's last one; STAND-IN 0)
  static const char kStart[] = "anim_start=\"";
  char* p = text.data();
  for (;;) {
    char* hit = const_cast<char*>(stristr(p, kStart));
    if (!hit) break;
    char* body = hit + std::strlen(kStart);
    char* next = const_cast<char*>(stristr(body, kStart));
    char* end = const_cast<char*>(stristr(body, "anim_end"));
    p = body;
    if (!end || (next && next < end)) continue;
    char name[32];
    int n = 0;
    if (body[0] != '"') {
      for (;;) {
        const char ch = body[n];
        if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_')) break;
        name[n] = ch;
        ++n;
        if (30 < n || body[n] == '"') break;
      }
    }
    name[n] = 0;
    if (n <= 0 || body[n] != '"') continue;
    CharAnim* a = list;
    for (; a->name; ++a) {
      const char* x = a->name;
      const char* y = name;
      while (*x && *y && std::tolower(std::uint8_t(*x)) == std::tolower(std::uint8_t(*y))) ++x, ++y;
      if (std::tolower(std::uint8_t(*x)) == std::tolower(std::uint8_t(*y))) break;
    }
    if (!a->name) continue;
    const char saved = *end;
    *end = 0;
    char* b = body + n + 1;
    if (!skip) {
      ++set;
      int iv = n;
      auto key = [&](const char* k) -> const char* {
        const char* h = stristr(b, k);
        if (h) block_float(h + std::strlen(k), ac);
        return h;
      };
      auto ikey = [&](const char* k) -> bool {
        const char* h = stristr(b, k);
        if (h) block_int(h + std::strlen(k), iv);
        return h != nullptr;
      };
      if (stristr(b, "bsa=on")) a->flags |= 8;
      if (stristr(b, "bsa=off")) a->flags &= ~8u;
      if (key("fpsec=")) a->f[2] = ac;
      if (key("blend_in=")) a->f[0] = std::fabs(ac);
      if (key("blend_out=")) a->f[1] = std::fabs(ac);
      char* sms = const_cast<char*>(stristr(b, "speedmul_speed="));
      if (key("speedmul_speed=") && 0.0f < ac) a->f[3] = ac;
      if (sms) sms[0xB] = 'x';
      if (key("speedmul_maxfps=")) a->f[4] = ac;
      if (stristr(b, "cycle=on")) a->flags |= 2;
      if (stristr(b, "cycle=off")) a->flags &= ~2u;
      if (stristr(b, "type=normal")) a->flags &= ~0x10u;
      else if (stristr(b, "type=idle")) a->flags |= 0x10;
      else if (stristr(b, "translate")) a->flags |= 0x20;
      if (stristr(b, "can_play_backwards")) a->flags |= 0x80;
      if (stristr(b, "footsteps")) a->flags |= 0x100;
      if (ikey("minreps=") && 0 < iv) a->minreps = std::uint8_t(iv);
      if (ikey("maxreps=") && 0 < iv) a->maxreps = std::uint8_t(iv);
      if (stristr(b, "no_headturn") || stristr(b, "headturn_off")) a->flags |= 0x40;
      if (key("speed=")) a->f[5] = ac;
      if (sms) sms[0xB] = 'e';
      // The events.
      const char* h = key("frame=");
      if (h && !in_effect(b, h)) {
        a->f[6] = ac;
      } else {
        h = key("frame1=");
        if (h && 1.0f <= ac && !in_effect(b, h)) {
          a->f[6] = ac;
        } else {
          h = key("frame_hit=");
          if (h && 1.0f <= ac && !in_effect(b, h)) a->f[6] = ac;
        }
      }
      h = key("frame2=");
      if (h && 1.0f <= ac && !in_effect(b, h)) {
        a->f[7] = ac;
      } else {
        h = key("frame_end=");
        if (h && 1.0f <= ac && !in_effect(b, h)) a->f[7] = ac;
      }
      h = key("frame3=");
      if (h && 1.0f <= ac && !in_effect(b, h)) a->f[8] = ac;
      h = key("frame4=");
      if (h && 1.0f <= ac && !in_effect(b, h)) a->f[9] = ac;
      if (ikey("priority=")) a->priority = std::uint8_t(iv < 0 ? 0 : (0xFF < iv ? 0xFF : iv));
      if (std::getenv("LSW_TRACE_ANIM_BLOCKS"))  // (not in the original)
        std::fprintf(stderr, "[character] type 0x%02X anim %s (%d): flags 0x%X blend %.2f / %.2f fpsec %.2f events %.1f %.1f %.1f %.1f\n",
                     t, a->name, a->index, a->flags, a->f[0], a->f[1], a->f[2], a->f[6], a->f[7], a->f[8], a->f[9]);
    }
    // (With param_6: the block's effects, config_801132E8: not ported.)
    *end = saved;
    p = end + std::strlen("anim_end");
  }
  return set;
}

// config_80114AE8's number lists: [-]digits (80007FF8) separated by commas, at most max; the count read.
int read_ints(const char* p, int* out, int max) {
  int n = 0;
  while (n < max) {
    int len = 0;
    if (p[0] == '-' || (unsigned(p[0] - '0') < 10)) {
      len = 1;
      while (unsigned(p[len] - '0') < 10) ++len;
    }
    if (len == 0) break;
    out[n++] = std::atoi(std::string(p, std::size_t(len)).c_str());
    if (p[len] != ',') break;
    p += len + 1;
  }
  return n;
}

// The last s ending at or before p (the original's backward search from p), null none.
const char* last_before(const char* text, const char* p, const char* s) {
  const char* best = nullptr;
  for (const char* q = std::strstr(text, s); q && q <= p; q = std::strstr(q + 1, s)) best = q;
  return best;
}

// config_80114AE8 after the layer keys: "shadow_locators=" (outside an anim block: a list of slots < 16 -> the mask
// at info +0xBA) and, with the character's own info record (8040A764: always here), "streak_%i_locators=" (i 1..4:
// two slots -> info +0xD2 + 2(i - 1) / +0xD3 + 2(i - 1), each only when < 16; the blades' ends, 800F10B4).
void read_locator_keys(const char* text, CharInfo& ci) {
  int v[16];
  if (const char* p = std::strstr(text, "shadow_locators=")) {
    const char* sb = last_before(text, p, "anim_start");
    const char* eb = last_before(text, p, "anim_end");
    const char* sa = std::strstr(p, "anim_start");
    const char* ea = std::strstr(p, "anim_end");
    const bool inside = !(sb == nullptr || (eb != nullptr && sb < eb) || ea == nullptr || (sa != nullptr && sa < ea));
    if (!inside) {
      const int n = read_ints(p + std::strlen("shadow_locators="), v, 16);
      if (0 < n) {
        unsigned m = 0;
        for (int i = 0; i < n; ++i)
          if (unsigned(v[i]) < 0x10) m |= 1u << v[i];
        ci.raw[0xBA] = std::uint8_t(m >> 8), ci.raw[0xBB] = std::uint8_t(m);
      }
    }
  }
  for (int i = 0; i < 4; ++i) {
    char key[32];
    std::snprintf(key, sizeof key, "streak_%i_locators=", i + 1);
    const char* p = std::strstr(text, key);
    if (!p) continue;
    if (read_ints(p + std::strlen(key), v, 2) == 2) {
      if (unsigned(v[0]) < 0x10) ci.raw[0xD2 + i * 2] = std::uint8_t(v[0]);
      if (unsigned(v[1]) < 0x10) ci.raw[0xD3 + i * 2] = std::uint8_t(v[1]);
    }
  }
}

void CharConfigLoad() {  // 80116FEC(1)
  int loaded = 0, keys = 0, blocks = 0;
  for (int t = 0; t < kCharTypes; ++t) {
    const CharEntry& c = kChars[t];
    if (!c.dir || !*c.dir || !c.file || !*c.file) continue;
    const std::string path = std::string("chars\\") + c.dir + "\\" + c.file + ".txt";
    const int size = NuFileSize(path.c_str());
    if (size <= 0) continue;
    std::vector<char> text(std::size_t(size) + 1, 0);
    if (NuFileLoadBuffer(path.c_str(), text.data(), size) <= 0) continue;
    ++loaded;
    // config_80114AE8: the key table first (char flag 1 skips it), then the layer keys.
    const bool skip = (g_flags[t] & 1) != 0;
    if (!skip) keys += read_keys(t, text.data());
    // The layer keys; each copied down to the later fields before those are read.
    CharInfo& ci = g_info[t];
    read_mask(text.data(), "layers_special=", ci.layers_special);
    ci.layers_high = ci.layers_medium = ci.layers_low = ci.layers_dead = ci.layers_special;
    read_mask(text.data(), "layers_high=", ci.layers_high);
    ci.layers_medium = ci.layers_low = ci.layers_high;
    read_mask(text.data(), "layers_medium=", ci.layers_medium);
    ci.layers_low = ci.layers_medium;
    read_mask(text.data(), "layers_low=", ci.layers_low);
    read_mask(text.data(), "layers_dead=", ci.layers_dead);
    read_locator_keys(text.data(), ci);  // (shadow_locators, streak_%i_locators)
    // Then the anim blocks; the entry gets flag 1 (read).
    blocks += anim_blocks(t, text, skip);
    g_flags[t] |= 1;
  }
  std::fprintf(stderr, "[character] %d .txt files read, %d keys, %d anim blocks\n", loaded, keys, blocks);
}

// LSW_CHAR_SURVEY=1 (test hook, not in the original): every character's anim list after the .txt files: each file
// a list record would load (.ca3 / .can, .cbs) opened and its format counted (ANI4, ANI5, .can format 2, other =
// the "old format" 80016A98 / 80019A54 would need), and the records with flag 0x20 (the 800944CC / 80093F68 path).
int CharSurvey() {
  int models = 0, parts = 0, other_scene = 0, mixed = 0, recs = 0, f20 = 0, ani4 = 0, ani5 = 0, can2 = 0, other = 0, missing = 0, cbs = 0;
  for (int t = 0; t < kCharTypes; ++t) {
    const CharEntry& c = kChars[t];
    if (!c.dir || !*c.dir || !c.file || !*c.file) continue;
    const std::string dir = std::string("chars" "\\") + c.dir + "\\";
    const int a4 = ani4, c2 = can2;
    for (const CharAnim* r = c.anims; r && r->name; ++r) {
      ++recs;
      if (r->flags & 0x20) {
        ++f20;
        std::fprintf(stderr, "[charsurvey] type 0x%02X %s anim %s index %d flags 0x%X: flag 0x20%s", t, c.file, r->name,
                     r->index, unsigned(r->flags), "\n");
      }
      if (r->flags & 0x8000) continue;
      if (r->flags & 4) {
        std::string path = dir + r->name + ".ca3";
        if (NuFileSize(path.c_str()) <= 0) path = dir + r->name + ".can";
        const int size = NuFileSize(path.c_str());
        if (size < 4) {
          ++missing;
        } else {
          std::vector<std::uint8_t> buf(static_cast<std::size_t>(size));
          const std::uint8_t* head = buf.data();
          if (NuFileLoadBuffer(path.c_str(), buf.data(), size) <= 0) {
            ++missing;
          } else {
            const std::uint32_t m = std::uint32_t(head[0]) << 24 | head[1] << 16 | head[2] << 8 | head[3];
            if (m == 0x414E4934) ++ani4;
            else if (m == 0x414E4935) ++ani5;
            else if (m == 2) ++can2;
            else {
              ++other;
              std::fprintf(stderr, "[charsurvey] type 0x%02X %s: %s magic 0x%08X (old format)%s", t, c.file,
                           path.c_str(), unsigned(m), "\n");
            }
          }
        }
      }
      if ((r->flags & 8) && NuFileSize((dir + r->name + ".cbs").c_str()) > 0) ++cbs;
    }
    // The model's layers' rigid lists (+4): a special whose +4 (its scene) is set (8009226C's 80027688 case).
    if (auto hg = NuGHGRead((dir + c.file + ".chg").c_str())) {
      ++models;
      for (int l = 0; l < hg->nlayers; ++l) {
        const std::uint8_t* list = hg->At(be32(hg->layers + l * 0x14 + 4));
        if (!list) continue;
        for (int j = 0; j < hg->njoints; ++j) {
          const std::uint8_t* sp = hg->At(be32(list + j * 4));
          if (!sp) continue;
          ++parts;
          if (be32(sp + 4)) {
            ++other_scene;
            std::fprintf(stderr, "[charsurvey] type 0x%02X %s: layer %d joint %d special of another scene\n",
                         t, c.file, l, j);
          }
        }
      }
    }
    if (ani4 != a4 && can2 != c2) {
      ++mixed;
      std::fprintf(stderr, "[charsurvey] type 0x%02X %s: mixed, %d ANI4 + %d .can%s", t, c.file, ani4 - a4, can2 - c2,
                   "\n");
    }
  }
  std::fprintf(stderr, "[charsurvey] %d anim records, %d with flag 0x20; files: %d ANI4, %d ANI5, %d .can format 2, "
               "%d other, %d missing; %d .cbs; %d characters mixed; %d models, %d rigid parts, %d of another scene%s", recs, f20,
               ani4, ani5, can2, other, missing, cbs, mixed, models, parts, other_scene, "\n");
  return 0;
}

void CharLoadModels(const std::uint8_t* list, int keep, int anims) {  // 80092230
  if (!g_keep_next) {
    for (int t = 0; t < kCharTypes; ++t)
      if (!(g_flags[t] & 2)) g_type_slot[t] = -1;
    // The kept slots drop their anims without the permanent flag (1).
    for (int i = 0; i < g_kept; ++i)
      for (int k = 0; k < kCharAnims; ++k) {
        CharSlot& sl = g_slots[i];
        if ((sl.data[k] || sl.blends[k]) && sl.anims[k] && !(sl.anims[k]->flags & 1))
          sl.anims[k] = nullptr, sl.data[k] = nullptr, sl.blends[k] = nullptr;
      }
    for (int i = g_kept; i < kCharSlots; ++i) {
      g_slots[i].model.reset();
      g_slots[i].type = -1;
    }
    g_used = g_kept;
  }
  g_keep_next = false;
  if (!list) return;
  for (; *list != 0xFF && g_used < kCharSlots; list += 2) {
    const int type = list[0];
    const CharEntry& c = kChars[type];
    const std::string dir = std::string("chars\\") + c.dir + "\\";
    bool fresh = false;
    if (g_type_slot[type] == -1) {
      std::fprintf(stderr, "[character] Load new model %s\n", c.file);  // line 0x8AD
      CharSlot& s = g_slots[g_used];
      s.type = -1;
      for (int k = 0; k < kCharAnims; ++k) s.anims[k] = nullptr, s.data[k] = nullptr, s.blends[k] = nullptr;
      s.model = NuGHGRead((dir + c.file + ".chg").c_str());
      for (auto& l : s.locators) l = nullptr;
      if (!s.model) continue;
      // 8002B518 x 16: the model's locators by slot (+0x14; the saber's ends, info +0xD2..: 800F10B4).
      for (int k = 0; k < 16; ++k) s.locators[k] = NuHGobjLocator(*s.model, k);
      fresh = true;
    } else {
      std::fprintf(stderr, "[character] Model already loaded %s\n", c.file);  // line 0x8A7
    }
    // The animations (only with anims and the pair's flag): <file>.fpk when it opens (800092F0: no character
    // has one on the disc), else each list record not skipped (0x8000) whose permanent flag (1) matches keep.
    CharSlot& s = fresh ? g_slots[g_used] : g_slots[g_type_slot[type]];
    if (anims && list[1] && c.anims) {
      if (NuFileSize((dir + c.file + ".fpk").c_str()) > 0) stub_hit(0x80092230, "character .fpk animation pack");
      for (const CharAnim* r = c.anims; r->name; ++r) {
        if (r->flags & 0x8000) continue;
        if (keep ? !(r->flags & 1) : (r->flags & 1)) continue;
        const int k = r->index;
        if (k < 0 || k >= kCharAnims) continue;
        if ((r->flags & 4) && !s.data[k]) {
          const std::string ca3 = dir + r->name + ".ca3";
          if (NuFileSize(ca3.c_str()) > 0) s.data[k] = anim_cached(ca3, keep);  // (8000A3D0: it opens)
          if (!s.data[k]) s.data[k] = anim_cached(dir + r->name + ".can", keep);
          if (s.data[k]) s.anims[k] = r;
        }
        if ((r->flags & 8) && !s.blends[k]) {
          s.blends[k] = anim_cached(dir + r->name + ".cbs", keep);
          if (s.blends[k]) s.anims[k] = r;
        }
      }
      int na = 0, nb = 0, old = 0;
      for (int k = 0; k < kCharAnims; ++k) {
        na += s.data[k] != nullptr, nb += s.blends[k] != nullptr;
        old += s.data[k] && !s.data[k]->ani4;
      }
      std::fprintf(stderr, "[character] %s: %d anims (%d old format), %d .cbs\n", c.file, na, old, nb);
    }
    if (fresh) {
      s.type = type;
      g_type_slot[type] = std::int16_t(g_used);
      if (keep) {
        ++g_kept;
        g_flags[type] |= 2;
      }
      ++g_used;
    }
  }
}

void GameLoadCharacterModels(const std::uint8_t* list, int permanent) {  // 800AB7A0
  // -> 80092230(list, permanent, &80408F7C (the load buffer), ..., 1).
  CharLoadModels(list, permanent, 1);
}

void CharModelsFree() {
  for (CharSlot& sl : g_slots) {
    sl.model.reset();
    sl.type = -1;
  }
  for (auto& t : g_type_slot) t = -1;
  g_kept = g_used = 0;
  g_anim_cache.clear();
}

void CharKeepNextLoad() { g_keep_next = true; }  // DAT_80408DF4 = 1

void CharDropLevelModels() {
  // 800A1EE8 empties the buffer the kept slots' non-permanent anims live in.
  for (int i = 0; i < g_kept; ++i)
    for (int k = 0; k < kCharAnims; ++k) {
      CharSlot& sl = g_slots[i];
      if ((sl.data[k] || sl.blends[k]) && sl.anims[k] && !(sl.anims[k]->flags & 1))
        sl.anims[k] = nullptr, sl.data[k] = nullptr, sl.blends[k] = nullptr;
    }
  for (int i = g_kept; i < g_used && i < kCharSlots; ++i) {
    g_slots[i].model.reset();  // 8002B3A0
    g_slots[i].type = -1;
  }
  // (The original leaves the type -> slot table, +0x1C, as it is until the next 80092230 resets it; the port
  // forgets the dropped slots now, so a lookup never reaches a freed model.)
  for (int t = 0; t < kCharTypes; ++t)
    if (g_type_slot[t] >= g_kept) g_type_slot[t] = -1;
  if (std::getenv("LSW_TRACE_CHAR_DROP"))  // (not in the original)
    std::fprintf(stderr, "[character] level models dropped: %d (slots %d..%d), %d kept\n", g_used - g_kept, g_kept,
                 g_used - 1, g_kept);
  g_used = g_kept;
}

bool CharModelLoaded(int type) { return type >= 0 && type < kCharTypes && g_type_slot[type] != -1; }

CharSlot* CharModelSlot(int type) {
  if (!CharModelLoaded(type)) return nullptr;
  return &g_slots[g_type_slot[type]];
}

CharSlot* CharSlotAt(int i) { return 0 <= i && i < kCharSlots ? &g_slots[i] : nullptr; }

namespace {
const std::uint8_t* g_level_models = nullptr;  // DAT_804093E8
const std::uint8_t* g_script_list = nullptr;   // DAT_804093EC
}
const std::uint8_t* CharLevelModelList() { return g_level_models; }
void CharSetLevelModelList(const std::uint8_t* list) { g_level_models = list; }
const std::uint8_t* CharScriptList() { return g_script_list; }
void CharSetScriptList(const std::uint8_t* list) { g_script_list = list; }

// 8012CD50 (DAT_80408D08, installed by 8012A5D0): "Everyone" 0x40; else the index in DAT_804093EC's {type, ..} pairs
// (to 0xFF, at most 0x40) whose type's file name (+0x0C) is the name (80007DA4, case-insensitive); none 0xFF.
int CharScriptIndex(const char* name) {
  auto same = [](const char* a, const char* b) {
    for (; *a && *b; ++a, ++b)
      if (std::tolower(static_cast<unsigned char>(*a)) != std::tolower(static_cast<unsigned char>(*b))) return false;
    return *a == *b;
  };
  if (same(name, "Everyone")) return 0x40;
  const std::uint8_t* l = g_script_list;
  if (!l || l[0] == 0xFF) return 0xFF;
  for (int i = 0; l[i * 2] != 0xFF && i < 0x40; ++i)
    if (l[i * 2] < kCharTypes && Char(l[i * 2]).file && same(name, Char(l[i * 2]).file)) return i;
  return 0xFF;
}
// 8012CE4C (DAT_80408D10): the index's type (byte i x 2), 0xFF for none.
int CharScriptType(int index) {
  if (index == 0xFF || !g_script_list) return 0xFF;
  return g_script_list[index * 2];
}

}  // namespace lsw

namespace lsw {
namespace {
int g_root_moving = 0;  // DAT_80409000 (800AC7AC: anims whose root sits off 0 by more than 0.1 in x or z)
}

void CharAnimRootOffsets() {
  // 800A2370: slots 0..0x1E (the last slot is skipped), anim indices below 0x60 (DAT_80408DF0 + 8).
  for (int i = 0; i < kCharSlots - 1; ++i) {
    CharSlot* s = CharSlotAt(i);
    for (int j = 0; j < kCharAnims; ++j) {
      if (!s->model || !s->data[j]) continue;
      float p[3];
      float r[3] = {0.0f, 0.0f, 0.0f};  // local_58..50
      // 80019248(0.0 (8019FA7C), model, data[j], 0, 0, joints, 800AC7AC, ctx).
      if (NuAnimRootOut(*s->model, *s->data[j], 0.0f, p)) {
        // 800AC7AC: x, 0, z; |x| or |z| over 0.1 (8019FF14) counts; both 0 -> x = 1e-11 (8019FF18).
        r[0] = p[0];
        r[1] = 0.0f;
        r[2] = p[2];
        if (std::fabs(p[0]) > 0.1f || std::fabs(p[2]) > 0.1f) ++g_root_moving;
        if (r[0] == 0.0f && r[2] == 0.0f) r[0] = 1e-11f;
      }
      if (!s->anims[j]) continue;  // (the original writes the record unconditionally)
      CharAnim* rec = const_cast<CharAnim*>(s->anims[j]);  // (the list tables are writable; slots keep them const)
      rec->f[10] = r[0];
      rec->f[11] = r[1];
      rec->f[12] = r[2];
    }
  }
  if (std::getenv("LSW_TRACE_ROOT"))  // (not in the original)
    std::fprintf(stderr, "[root] %d anims with a moving root\n", g_root_moving);
}

}  // namespace lsw
