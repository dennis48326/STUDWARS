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
#include "nu2/ngc_mtl.hpp"
#include "nu2/nugscn.hpp"

#include <algorithm>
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
  // every scene on the disc through the scene loader 8013FF10 / NuGScnRead 80140B20: each walked block by block to its
  // last byte, and what the block readers keep agrees (texture mips inside the file, material texture / next
  // indices, texture-animation frames, 3ALA animations ANI4 / ANI3 (BILA keeps LSW1's format), portal indices)
  {
    int files = 0, walked = 0, bad = 0, textures = 0, materials = 0, anims = 0, portals = 0;
    std::string firstBad;
    std::vector<std::string> paths;
    for (const std::string& p : Disc().paths())
      if (p.size() > 4 && p.compare(p.size() - 4, 4, ".csc") == 0) paths.push_back(p);
    std::sort(paths.begin(), paths.end());
    for (const std::string& p : paths) {
      ++files;
      std::unique_ptr<NuGScn> s(NuGScnLoad(p.c_str()));
      if (!s) { ++bad; if (firstBad.empty()) firstBad = p + ": not loaded"; continue; }
      const std::uint8_t* lo = s->data.data();
      const std::uint8_t* hi = lo + s->data.size();
      const auto in = [&](const std::uint8_t* q, std::size_t n) { return q && q >= lo && q + n <= hi; };
      std::string why;
      int sum = 16;
      for (const auto& b : s->blocks) sum += b.second;
      if (s->version != 2 || sum != int(s->data.size())) why = "walk ends at " + std::to_string(sum);
      for (std::size_t i = 0; why.empty() && i < s->tids.size(); ++i) {
        const std::uint8_t* h = s->texHeaders + i * 0x3C;
        if (!in(h, 0x3C) || !s->tids[i] || !be16(h + 4) || !be16(h + 6) || be16(h + 0xA) > 11) why = "texture header";
        for (int m = 0; why.empty() && !(be32(h) & 8) && m < be16(h + 0xA); ++m)  // (flag 8: no image data)
          if (!in(Rel(h + 0xC + m * 4), 32)) why = "texture " + std::to_string(i) + " mip " + std::to_string(m);
      }
      for (const NuMtl* m : s->mtls) {
        const std::int32_t t = std::int32_t(be32(m->src + 0xFC)), n = std::int32_t(be32(m->src + 0xB4));
        if (why.empty() && ((t != -1 && (t < 0 || t >= int(s->tids.size()))) ||
                            (n != -1 && (n < 0 || n >= int(s->mtls.size())))))
          why = "material " + std::to_string(m->index);
      }
      for (const NuTexAnim& a : s->texAnims)
        for (int fr : a.frames)
          if (why.empty() && !fr) why = "texture animation frame";
      for (const NuSpline& sp : s->splines)
        if (why.empty() && (!in(sp.points, std::size_t(sp.count) * 12) || !in(reinterpret_cast<const std::uint8_t*>(sp.name), 1)))
          why = "spline";
      for (const std::uint8_t* a : s->anims)
        if (why.empty() && a && (!in(a, 8) || (s->animsAni4 && be32(a) != 0x414E4934 && be32(a) != 0x414E4933)))
          why = "animation tag";
      const NuPortalSet& ps = s->portals;
      for (int r = 0; why.empty() && r < ps.room_count; ++r) {
        const std::uint8_t* room = ps.rooms + r * 0x18;
        if (int(be32(room + 4)) + room[0xE] > ps.plane_count || int(be32(room + 8)) + room[0xF] > ps.list_b_count)
          why = "portal room " + std::to_string(r);
      }
      for (int k = 0; why.empty() && k < ps.portal_count; ++k) {
        const std::uint8_t* pt = ps.portals + k * 0x20;
        if (int(be32(pt + 0x10)) + std::int16_t(be16(pt + 0x14)) > ps.vert_count) why = "portal " + std::to_string(k);
      }
      if (why.empty() && s->disp && DispInstanceCount(*s) > 0 && !in(DispInstances(*s), std::size_t(DispInstanceCount(*s)) * 0xD0))
        why = "display instances";
      if (!why.empty()) {
        ++bad;
        if (firstBad.empty()) firstBad = p + ": " + why;
        continue;
      }
      ++walked;
      textures += int(s->tids.size()), materials += int(s->mtls.size()), anims += int(s->anims.size());
      portals += s->has_portals;
    }
    check(files > 50 && bad == 0,
          "scenes: " + std::to_string(walked) + " of " + std::to_string(files) + " .csc read and consistent (" +
              std::to_string(textures) + " textures, " + std::to_string(materials) + " materials, " +
              std::to_string(anims) + " animations, " + std::to_string(portals) + " portal sets)" +
              (firstBad.empty() ? "" : "; first bad " + firstBad));
  }
  {  // BlockadeRunner_A in detail
    World w;
    WorldInit(w, 2);
    std::unique_ptr<NuGScn> s(NuGScnLoad((w.path + ".gsc").c_str()));
    check(s && s->names && s->disp && s->bounds_count > 0 && s->anims.size() == 100 && s->animsAni4 && s->has_portals,
          std::string("scene ") + (s ? s->path : w.path) + ": " + std::to_string(s ? s->tids.size() : 0) + " textures, " +
              std::to_string(s ? s->mtls.size() : 0) + " materials, " + std::to_string(s ? s->splines.size() : 0) +
              " splines, " + std::to_string(s ? DispInstanceCount(*s) : 0) + " instances, " +
              std::to_string(s ? s->anims.size() : 0) + " 3ALA animations, " +
              std::to_string(s ? s->portals.room_count : 0) + " portal rooms");
  }
  std::fprintf(stderr, "[check] %d passed, %d failed\n", passed, failed);
  return failed == 0;
}

}  // namespace tot
