// main 80004218 (GL7E64) as far as it is ported: the boot set-up, then the level loop ("NewLevel") whose level load
// is not ported yet, so the run shows empty frames until it ends.
#include "game/main.hpp"

#include "game/music.hpp"
#include "game/world.hpp"
#include "platform/scene_view.hpp"

#include "game/boot_checks.hpp"
#include "game/chapter.hpp"
#include "game/gamedata.hpp"
#include "game/tables.hpp"
#include "nu2/nustring.hpp"

#include <cstdio>

namespace tot {

int g_worldPreloaded = -1;  // DAT_80400D4C: the level a world already holds (streaming), -1 none
int g_level = -1;      // DAT_80400D34: the level to play (-1 at power-on: the titles)
int g_area = -1;       // DAT_80400D58: its area
int g_lastArea = -1;   // DAT_80404248
int g_musicTitles = -1, g_musicEndCredits[3] = {-1, -1, -1};

namespace {

void GameInit() {  // 8010A434
  for (std::uint32_t a : {0x800E3AC0u, 0x80152168u, 0x80109D3Cu, 0x8010A08Cu, 0x801CD874u, 0x8013E9F4u}) stub_hit(a);
  GameDataInit();  // 8001C890
  for (std::uint32_t a : {0x8012F4B8u, 0x800511D0u, 0x800F2038u, 0x800B2DDCu, 0x80128614u}) stub_hit(a);
}

void ListsInit() {  // 80035C74
  stub_hit(0x800A5F64);
  stub_hit(0x80035C74, "character / unlock lists (80227578)");
  ChapterInfoLoad();  // 800AD48C
  // Levels flagged 0x40 and the status level 0xB3 get the status screen music ("wstatusscreen" + 1).
  bool prev = false;
  for (int i = 0; i < kLevelCount; ++i) {
    if (prev || (Level(i).flags() & 0x40)) put_be16(Level(i).raw + 0x2C, std::uint16_t(MusicIndex("statusscreen")));
    prev = i + 1 == kLevelStatus;
  }
}

}  // namespace

int GameMain(const GameMainOptions& opt) {  // 80004218
  for (std::uint32_t a : {0x801C6334u, 0x801C248Cu, 0x801197A4u}) stub_hit(a);
  GameInit();  // 8010A434
  for (std::uint32_t a : {0x801B5A14u, 0x8015FA88u, 0x8011AD2Cu, 0x8001D4C8u}) stub_hit(a);
  MusicListLoad("audio\\music.txt");  // 800667E4 (DAT_80404244)
  stub_hit(0x801889C4, "music player set-up (MusicSetTable in LSW1)");
  stub_hit(0x80186F18, "Audio\\Audio.cfg");
  g_musicTitles = MusicIndex("titles");             // DAT_8022E3C8
  g_musicEndCredits[0] = MusicIndex("Ep4_EndCredits");  // DAT_80401420
  g_musicEndCredits[1] = MusicIndex("Ep5_EndCredits");  // DAT_80401422
  g_musicEndCredits[2] = MusicIndex("Ep6_EndCredits");  // DAT_80401424
  stub_hit(0x801B326C, "APICharacterSysInit: the system record (the character table 8022250C itself is static data)");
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
  // The level loop ("NewLevel": 800052F4 / 800052A8), as far as ported: the world load. 800363F8 (chapter
  // characters), 80035FD8 and the rest are not ported yet.
  stub_hit(0x800363F8, "NewLevel: 800363F8 (chapter characters, camera, ...)");
  if (g_worldPreloaded == -1 || g_worldPreloaded != g_level) {  // DAT_80400D4C: a level streamed in ahead
    g_levelToLoad = g_level;
    g_loadAbort = 0;
    LevelStart();  // 8010A8B4(0)
  }
  g_worldPreloaded = -1;
  g_worldCur = g_worldNext;
  stub_hit(0x80037E74, "NewLevel: WorldLoadAnm and the mode loop");
  for (long f = 0; opt.frames < 0 || f < opt.frames; ++f) {
    if (!PcFrameBoundary()) break;
    // (PC aid, not in the original: the level's scene from an orbit camera until the mode loop is ported.)
    if (g_worldCur && g_worldCur->scene) SceneViewFrame(*g_worldCur->scene, f);
  }
  return 0;
}

int LevelByName(const char* name) {  // (PC helper for --level; same search as 80038DB0 with no area filter)
  for (int i = 0; i < kLevelCount; ++i)
    if (!NuStrICmp(Level(i).name, name)) return i;
  return -1;
}

}  // namespace tot
