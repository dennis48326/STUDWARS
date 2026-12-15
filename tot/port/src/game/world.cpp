#include "game/world.hpp"

#include "game/chapter.hpp"
#include "game/main.hpp"
#include "game/rtl.hpp"
#include "game/tables.hpp"
#include "nu2/nufile.hpp"
#include "nu2/nugscn.hpp"
#include "nu2/nustring.hpp"
#include "tot/port.hpp"

#include <cstdio>
#include <cstring>
#include <vector>

namespace tot {

namespace {
World g_worldA, g_worldB;
}  // namespace

World& WorldA() { return g_worldA; }
World& WorldB() { return g_worldB; }
World* g_worldCur = &g_worldA;
World* g_worldNext = &g_worldA;
int g_language = 1;
int g_levelToLoad = -1;
int g_loadAbort = 0;

namespace {

void WorldFree(World& w) {  // 80038670
  stub_hit(0x80038670, "WorldFree (the level's resources)");
  w.scene.reset();
}

// The "<key><number>" reads of 8009E150 (one shared local: a key with no number keeps the last value).
bool config_number(const char* key, int* value) {
  const char* at = NuStrIStr(g_text, key);
  if (!at) return false;
  const char* p = at + std::strlen(key);
  char num[0x20];
  int n = 0;
  unsigned c = static_cast<unsigned char>(*p);
  if (c - '0' < 10 || c == '-') {
    do num[n] = p[n], ++n, c = static_cast<unsigned char>(p[n]);
    while (c - '0' < 10 && n < int(sizeof num) - 1);
  }
  if (n) num[n] = 0, *value = NuStrAToI(num);
  return true;
}

// 8009E150: the config text's level settings (not for levels flagged 1).
void LevelConfigSettings(World& w) {
  static int value = 0;  // (local_30: uninitialised in the original)
  if (w.configLen <= 0 || (w.levelEntry->flags() & 1)) return;
  std::uint8_t* r = w.levelEntry->raw;
  if (config_number("mipmapmode=", &value)) r[0x2E] = std::uint8_t(value);
  if (NuStrIStr(g_text, "fix_strobing_anims")) put_be32(r + 4, be32(r + 4) | 0x100);
  if (config_number("max_ter_groups=", &value)) put_be16(r + 0x4C, std::uint16_t(value));
  if (config_number("max_ter_platforms=", &value)) put_be16(r + 0x4A, std::uint16_t(value));
}

}  // namespace

void LevelLoadConfigText(World& w) {  // 8009DFF8
  g_text[0] = 0;
  const std::string name =
      (w.levelEntry->flags() & 0x40) ? std::string("levels\\status\\status.txt") : w.path + ".txt";
  std::vector<char> src(0x11800 + 1);  // (loaded at the world's heap pointer +0x104)
  const int n = NuFileLoadBuffer(name.c_str(), src.data(), 0x11800);
  if (n <= 0) return;
  src[n] = 0;
  const char* p = src.data();
  const char* end = p + std::strlen(p);
  char* dst = g_text;
  int count = 0;
  for (; p <= end; ++p) {  // (comments removed as in ChapterInfoLoad: a lone '/' is dropped)
    if (*p == ';' || (*p == '/' && *++p == '/')) {
      ++p;
      while (*p != '\r' && *p != '\n' && *p) ++p;
    }
    ++count;
    *dst++ = *p;
  }
  *dst = 0;
  w.configLen = count;
}

int WorldInit(World& w, int level) {  // 80036D58
  if (w.loaded) {
    if (w.level == level && Level(level).area() != -1 /* && !DAT_80400B78 */) return 0;
    WorldFree(w);
  }
  // (DAT_80400B78 set: the other world is freed too when it holds this level; never set yet)
  w = World{};  // (memset 0x1AB8, keeping the heap pointers)
  w.level = level;
  if (level != -1) {
    LevelEntry& lv = Level(level);
    w.levelEntry = &lv;
    w.area = lv.area();
    if (w.area == -1) {
      w.episode = w.episodeSlot = -1;
    } else {
      w.areaEntry = &Area(w.area);
      w.episode = w.areaEntry->episode();
      w.episodeSlot = w.areaEntry->episode_slot();
    }
    if (w.episode != -1) w.episodeEntry = &Episode(w.episode);
    // (+0x89C / +0x894 = -1)
    const int slot = lv.area_slot();
    w.saveSlot = (slot == -1 || slot > 0xB) ? -1 : slot;
    w.dir = std::string("levels\\") + lv.dir;
    w.path = w.dir + "\\" + lv.name;
    // 80068B90: clears the table at +0x15A8 (0x40 entries; not kept yet)
  }
  return 1;
}

World::World() = default;
World::~World() = default;
World::World(World&&) noexcept = default;
World& World::operator=(World&&) noexcept = default;

void WorldLoad(World& w) {  // 80037388
  LevelLoadConfigText(w);  // 8009DFF8
  if (!g_loadAbort) LevelConfigSettings(w);  // 8009E150
  if (g_loadAbort) {
    WorldFree(w), WorldInit(w, -1);
    return;
  }
  if (w.levelEntry->flags() & 4) {  // the level has a scene
    std::string name;
    if (w.level == kLevelTitles) {
      name = "levels\\titles\\";
      // (DAT_80400964 == 0: Spanish / French / German get their own title scene; Italian only when it is set)
      switch (g_language) {
        case 2: name += "titles_french"; break;
        case 3: name += "titles_spanish"; break;
        case 4: name += "titles_german"; break;
        default: name += "titles"; break;
      }
    } else if (w.level == kLevelStatus) {
      name = "levels\\status\\";
      switch (g_language) {
        case 2: name += "status_french"; break;
        case 3: name += "status_spanish"; break;
        case 4: name += "status_german"; break;
        case 5: name += "status_italian"; break;
        case 8: name += "status_danish"; break;
        default: name += "status"; break;
      }
    } else {
      name = w.path;
    }
    name += ".gsc";
    w.scenePath = name;
    // DAT_80401D90 = the level's mipmap mode (+0x2E) + 1 while the scene loads (for its textures)
    if (!(w.level == kLevelStatus /* && DAT_80400964 == 0 */)) w.scene.reset(NuGScnLoad(name.c_str()));  // 801411D4
    stub_hit(0x80036FA4, "WorldLoad: the scene's animation set (+0x148)");
    stub_hit(0x800F43D8, "WorldLoad: +0x150");
    RtlLevelLoad(w);  // 800E0778 (with the light lookup: +0x113C / +0x1140 / +0x1144)
  }
  stub_hit(0x80037388, "WorldLoad: after the scene (effects, AI, terrain, creatures, ... not ported)");
  w.loaded = 1;  // +0x110 (PC: set although the rest of the load is not ported)
}

void LevelStart() {  // 8010A8B4
  if (g_worldNext == g_worldCur) {
    bool swap = true;
    if (g_area != -1) swap = !(Area(g_area).flags() & 8);  // (DAT_80400D58)
    if (swap) {
      const bool wasA = g_worldNext == &g_worldA;
      g_worldNext = wasA ? &g_worldB : &g_worldA;
    }
  }
  if (WorldInit(*g_worldNext, g_levelToLoad)) WorldLoad(*g_worldNext);  // (DAT_8040427C = the level meanwhile)
}

}  // namespace tot
