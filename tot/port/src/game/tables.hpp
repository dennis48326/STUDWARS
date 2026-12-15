// The level, area and episode tables (static data in main.dol, written at boot by GameDataInit 8001C890 and
// ChapterInfoLoad 800AD48C). Kept as the DOL's big-endian bytes so ported code reads and writes the original
// offsets; the pointer fields are resolved (strings, the areas' level lists) and run-time pointers live beside.
#pragma once
#include "tot/port.hpp"

#include <cstdint>
#include <vector>

namespace tot {

// 802290A4: 0xB4 entries x 0x78.
struct LevelEntry {
  int index;
  const char* dir;   // +0x08
  const char* name;  // +0x0C
  std::uint8_t raw[0x78];
  std::uint32_t flags() const { return be32(raw + 4); }       // +0x04 (0x40: a status level; 0x200 set at boot)
  int area() const { return std::int8_t(raw[0x30]); }         // +0x30 (GameDataInit)
  int area_slot() const { return std::int8_t(raw[0x31]); }    // +0x31: the index in the area's list
  std::int16_t music() const { return std::int16_t(be16(raw + 0x2C)); }  // +0x2C (ChapterInfoLoad)
};

// 8022E504: 0x1D entries x 0x6C.
struct AreaEntry {
  int index;
  std::vector<std::int16_t> list;  // +0x00: the area's levels, ending at -1
  const char* dir;                 // +0x04
  const char* name;                // +0x08
  const char* code;                // +0x0C ("e4_01")
  const char* control;             // +0x10
  const char* minicam;             // +0x14
  const char* lock;                // +0x1C
  std::uint8_t raw[0x6C];
  std::vector<std::int16_t> characters;  // +0x64 (run time: the chapter .txt's resident characters, ending at -1)
  std::uint8_t flags() const { return raw[0x2A]; }            // +0x2A (2: no chapter .txt; 4: vehicle / time trial)
  int level_count() const { return raw[0x37]; }               // +0x37 (GameDataInit)
  int episode() const { return std::int8_t(raw[0x38]); }      // +0x38 (GameDataInit)
  int episode_slot() const { return std::int8_t(raw[0x39]); } // +0x39
  int story_coins() const { return int(be32(raw + 0x2C)); }   // +0x2C
  int freeplay_coins() const { return int(be32(raw + 0x30)); }// +0x30
  int timetrial() const { return std::int16_t(be16(raw + 0x34)); }  // +0x34
  std::int16_t music() const { return std::int16_t(be16(raw + 0x68)); }  // +0x68
};

// 8022F1A0: 3 entries x 0x18. +0x04 the episode's areas (ending at 0xFF); set at boot by GameDataInit: +0x11 count,
// +0x12 story chapters (flags & 6 == 0), +0x13 / +0x14 its bonus areas (flags 4 without / with 1).
struct EpisodeEntry {
  int index;
  std::uint8_t raw[0x18];
  int count() const { return raw[0x11]; }
  int area(int k) const { return std::int8_t(raw[4 + k]); }
};

// 8022250C: the character table, 0xF0 entries x 0x48 (APICharacterSysInit 801B326C keeps its address at the
// character system's +0x20 and the count 0xF0 at +0x00).
struct CharEntry {
  int index;
  const char* dir;   // +0x08
  const char* name;  // +0x0C
  std::uint8_t raw[0x48];
  std::uint32_t flags() const { return be32(raw + 4); }  // +0x04 (0x2000 tested by 80035C74)
};
constexpr int kCharCount = 0xF0;
CharEntry& Character(int index);

constexpr int kLevelCount = 0xB4, kAreaCount = 0x1D, kEpisodeCount = 3;
constexpr int kLevelTitles = 0xB1, kLevelCredits = 0xB2, kLevelStatus = 0xB3;
constexpr int kAreaBonus = 0x1B, kAreaMap = 0x1C;

LevelEntry& Level(int index);
AreaEntry& Area(int index);
EpisodeEntry& Episode(int index);

}  // namespace tot
