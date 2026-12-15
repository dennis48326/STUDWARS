// Checks run after boot (PC tooling): the tables as GameDataInit / ChapterInfoLoad leave them, and the disc.
#include "game/boot_checks.hpp"

#include "game/chapter.hpp"
#include "game/music.hpp"
#include "game/tables.hpp"
#include "nu2/nufile.hpp"
#include "nu2/nustring.hpp"
#include "platform/gcm_disc.hpp"

#include <cstdio>
#include <string>
#include <vector>

#include "game/world.hpp"
#include "nu2/nugscn.hpp"

#include <memory>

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
  // the chapters' resident characters, matched in the character table 8022250C
  int residents = 0;
  for (int a = 0; a < kAreaCount; ++a)
    if (!Area(a).characters.empty()) residents += int(Area(a).characters.size()) - 1;
  const auto& brc = Area(0).characters;
  check(brc.size() == 13 && brc[0] >= 0 && !NuStrICmp(Character(brc[0]).name, "rebelscum") && residents > 200,
        "chapter residents: " + std::to_string(residents) + " in all; " + br.name + " " +
            std::to_string(brc.empty() ? 0 : int(brc.size()) - 1) + ", first " +
            (brc.empty() ? std::string("none") : std::string(Character(brc[0]).name)));
  // the music list (audio\music.txt) and the chapters' music= names found in it
  const int qui = MusicIndex("Qui_BR_Tantive");
  check(g_music.entries.size() > 100 && !g_music.actPairs.empty() && qui >= 0 && Area(0).music() == qui &&
            Level(2).music() == qui,
        "music list: " + std::to_string(g_music.entries.size()) + " streams, " +
            std::to_string(g_music.actPairs.size()) + " action pairs, " + std::to_string(g_music.ambPairs.size()) +
            " ambience pairs; " + Area(0).name + " music " + std::to_string(Area(0).music()) + " = " +
            (qui >= 0 ? g_music.entries[qui].path : std::string("?")));
  // a scene file: the 02UN container (version 2) as in LSW1
  std::vector<unsigned char> buf(0x40000);
  const int n = NuFileLoadBuffer("chars\\droidstarfighter\\droidstarfighter.csc", buf.data(), int(buf.size()));
  check(n > 16 && buf[0] == '0' && buf[1] == '2' && buf[2] == 'U' && buf[3] == 'N' && be32(&buf[8]) == 2,
        "scene file container 02UN v2 (" + std::to_string(n) + " bytes)");
  // a level's scene through the scene loader 8013FF10 / NuGScnRead 80140B20: every top-level block walked, the
  // walk ends at the file's end, and the blocks the reader keeps are found
  {
    World w;
    WorldInit(w, 2);  // BlockadeRunner_A
    std::unique_ptr<NuGScn> s(NuGScnLoad((w.path + ".gsc").c_str()));
    int sum = 16;
    std::string tags;
    if (s)
      for (const auto& b : s->blocks) {
        sum += b.second;
        tags += std::string{char(b.first >> 24), char(b.first >> 16), char(b.first >> 8), char(b.first)} + " ";
      }
    check(s && s->version == 2 && sum == int(s->data.size()) && s->names >= 0 && s->display >= 0 &&
              s->bdnsCount1 > 0 && s->animCount > 0,
          "scene " + (s ? s->path : w.path + ".csc (missing)") + ": " + std::to_string(s ? s->blocks.size() : 0) +
              " blocks to byte " + std::to_string(sum) + " of " + std::to_string(s ? s->data.size() : 0) + " (" +
              tags + "), " + std::to_string(s ? s->animCount : 0) + " library animations");
  }
  std::fprintf(stderr, "[check] %d passed, %d failed\n", passed, failed);
  return failed == 0;
}

}  // namespace tot
