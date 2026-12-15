// main 80004218 (GL7E64) as far as it is ported: the boot set-up, then the level loop ("NewLevel") whose level load
// is not ported yet, so the run shows empty frames until it ends.
#include "game/main.hpp"

#include "game/boot_checks.hpp"
#include "game/chapter.hpp"
#include "game/gamedata.hpp"
#include "game/tables.hpp"
#include "nu2/nustring.hpp"

#include <cstdio>

namespace tot {

int g_level = -1;      // DAT_80400D34: the level to play (-1 at power-on: the titles)
int g_area = -1;       // DAT_80400D58: its area
int g_lastArea = -1;   // DAT_80404248

namespace {

void GameInit() {  // 8010A434
  for (std::uint32_t a : {0x800E3AC0u, 0x80152168u, 0x80109D3Cu, 0x8010A08Cu, 0x801CD874u, 0x8013E9F4u}) stub_hit(a);
  GameDataInit();  // 8001C890
  for (std::uint32_t a : {0x8012F4B8u, 0x800511D0u, 0x800F2038u, 0x800B2DDCu, 0x80128614u}) stub_hit(a);
}

void ListsInit() {  // 80035C74
  stub_hit(0x800A5F64);
  stub_hit(0x80035C74, "character / unlock lists (the character table is not loaded)");
  ChapterInfoLoad();  // 800AD48C
  // Status levels (flags 0x40) and the one after each get the "wstatusscreen" music (80068A70: not ported).
  stub_hit(0x80068A70, "music id by name (audio\\music.txt not loaded)");
}

}  // namespace

int GameMain(const GameMainOptions& opt) {  // 80004218
  for (std::uint32_t a : {0x801C6334u, 0x801C248Cu, 0x801197A4u}) stub_hit(a);
  GameInit();  // 8010A434
  for (std::uint32_t a : {0x801B5A14u, 0x8015FA88u, 0x8011AD2Cu, 0x8001D4C8u}) stub_hit(a);
  stub_hit(0x800667E4, "audio\\music.txt");
  stub_hit(0x80186F18, "Audio\\Audio.cfg");
  stub_hit(0x801B326C, "APICharacterSysInit (240 characters)");
  for (std::uint32_t a : {0x801B0FE8u, 0x800F29B4u, 0x800F0A84u}) stub_hit(a);
  ListsInit();  // 80035C74
  if (!RunBootChecks()) std::fprintf(stderr, "[tot] boot checks failed (continuing)\n");  // (PC tooling)
  for (std::uint32_t a : {0x800F2B44u}) stub_hit(a);
  if (opt.level >= 0) g_level = opt.level;  // (PC: --level <index or name>)
  if (g_level == -1) g_level = kLevelTitles;
  g_lastArea = -1;
  g_area = Level(g_level).area();
  std::fprintf(stderr, "[tot] start level %d %s (area %d %s)\n", g_level, Level(g_level).name, g_area,
               g_area >= 0 ? Area(g_area).name : "none");
  // The level loop ("NewLevel": 800052F4 / 800052A8) and its mode loop ("NewMode") are not ported: the level
  // load is the first thing to port next.
  stub_hit(0x800052F4, "NewLevel: level load not ported");
  for (long f = 0; opt.frames < 0 || f < opt.frames; ++f)
    if (!PcFrameBoundary()) break;
  return 0;
}

int LevelByName(const char* name) {  // (PC helper for --level; same search as 80038DB0 with no area filter)
  for (int i = 0; i < kLevelCount; ++i)
    if (!NuStrICmp(Level(i).name, name)) return i;
  return -1;
}

}  // namespace tot
