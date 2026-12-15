// The level world: two 0x1AB8-byte records (8031FBC8 and 80321680) so the next level can load while one plays
// (TOT's level streaming). LevelStart 8010A8B4 picks one, WorldInit 80036D58 resets it, WorldLoad 80037388 loads.
#pragma once
#include <cstdint>
#include <memory>
#include <string>

namespace tot {

struct NuGScn;
struct RtlSet;
struct LevelEntry;
struct AreaEntry;
struct EpisodeEntry;

struct World {
  std::string dir;        // +0x00: "levels\<dir>"
  std::string path;       // +0x80: "levels\<dir>\<name>"
  int configLen = 0;      // +0x10C: the config text's length (0: none)
  int loaded = 0;         // +0x110
  int level = -1;         // +0x11C
  int area = -1;          // +0x120
  int episode = -1;       // +0x124
  int episodeSlot = -1;   // +0x128
  LevelEntry* levelEntry = nullptr;      // +0x12C
  AreaEntry* areaEntry = nullptr;        // +0x130
  EpisodeEntry* episodeEntry = nullptr;  // +0x134
  int saveSlot = -1;      // +0x138: the area's save record (8033B7F8 + slot x 0x3E0; the level's +0x31 < 12)
  std::unique_ptr<NuGScn> scene;  // +0x144
  std::string scenePath;  // (PC: the scene file asked for)
  std::unique_ptr<RtlSet> rtl;     // +0x113C: the level's light set (800E0778)
  int rtl_main_index = -1;         // +0x1140: its light with id 1
  const float* rtl_main = nullptr; // +0x1144: that light's direction
  World();
  ~World();
  World(World&&) noexcept;
  World& operator=(World&&) noexcept;
};

World& WorldA();  // 8031FBC8
World& WorldB();  // 80321680
extern World* g_worldCur;   // PTR_DAT_80400DB0
extern World* g_worldNext;  // PTR_DAT_80400DB4
extern int g_language;      // DAT_8040117C (1 English, 2 French, 3 Spanish, 4 German, 5 Italian, 8 Danish)
extern int g_levelToLoad;   // DAT_80404254
extern int g_loadAbort;     // DAT_80404258 (set by a load that fails: the world is freed)

// 8010A8B4: the world for g_levelToLoad (the other one when the same is in use, unless the area streams (flag 8)),
// reset and loaded.
void LevelStart();
// 80036D58: 0 when the world already holds this level; else frees it, resets it and fills its paths and tables.
int WorldInit(World& w, int level);
// 80037388 (as far as ported: the config text, its settings, the scene file).
void WorldLoad(World& w);
// 8009DFF8: "<path>.txt" (or levels\status\status.txt for status levels) into the text buffer, comments removed.
void LevelLoadConfigText(World& w);

}  // namespace tot
