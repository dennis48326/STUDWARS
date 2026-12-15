// Checks run after boot (PC tooling): the tables as GameDataInit / ChapterInfoLoad leave them, and the disc.
#include "game/boot_checks.hpp"

#include "game/chapter.hpp"
#include "game/tables.hpp"
#include "nu2/nufile.hpp"
#include "platform/gcm_disc.hpp"

#include <cstdio>
#include <string>
#include <vector>

namespace tot {

bool RunBootChecks() {
  int passed = 0, failed = 0;
  auto check = [&](bool ok, const std::string& what) {
    std::fprintf(stderr, "[check] %s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    (ok ? passed : failed)++;
  };
  check(Disc().game_id() == "GL7E64", "disc is GL7E64 (" + Disc().game_id() + ")");
  // every level but titles / credits / status is in exactly one area's list, and its slot points back at it
  int inArea = 0, backOk = 0;
  for (int i = 0; i < kLevelCount; ++i) {
    const LevelEntry& lv = Level(i);
    if (lv.area() < 0) continue;
    ++inArea;
    if (Area(lv.area()).list[lv.area_slot()] == i) ++backOk;
  }
  check(inArea == kLevelCount - 3 && backOk == inArea && Level(kLevelTitles).area() == -1,
        "levels in an area: " + std::to_string(inArea) + " (177 expected), slots right: " + std::to_string(backOk));
  int episodes = 0, levels = 0;
  for (int a = 0; a < kAreaCount; ++a) episodes += Area(a).episode() != -1, levels += Area(a).level_count();
  check(episodes == 27 && levels == 177, "areas in an episode: " + std::to_string(episodes) +
                                             " (27), level counts sum " + std::to_string(levels) + " (177)");
  int expected = 0;
  for (int a = 0; a < kAreaCount - 1; ++a)
    if (!(Area(a).flags() & 2) &&
        NuFileSize((std::string("levels\\") + Area(a).dir + "\\" + Area(a).name + ".txt").c_str()) > 0)
      ++expected;
  const AreaEntry& br = Area(0);
  check(g_chapterFilesRead == expected && expected > 20,
        "chapter files read: " + std::to_string(g_chapterFilesRead) + " of " + std::to_string(expected) +
            "; " + br.name + ": story coins " + std::to_string(br.story_coins()) + ", free play " +
            std::to_string(br.freeplay_coins()) + ", time trial " + std::to_string(br.timetrial()));
  // a scene file: the 02UN container (version 2) as in LSW1
  std::vector<unsigned char> buf(0x40000);
  const int n = NuFileLoadBuffer("chars\\droidstarfighter\\droidstarfighter.csc", buf.data(), int(buf.size()));
  check(n > 16 && buf[0] == '0' && buf[1] == '2' && buf[2] == 'U' && buf[3] == 'N' && be32(&buf[8]) == 2,
        "scene file container 02UN v2 (" + std::to_string(n) + " bytes)");
  std::fprintf(stderr, "[check] %d passed, %d failed\n", passed, failed);
  return failed == 0;
}

}  // namespace tot
