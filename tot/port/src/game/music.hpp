// The music list (audio\music.txt), read at boot by 800667E4: TOT-only (LSW1 had its music table in the DOL).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace tot {

// One stream: two per "music" / "cutscene" line (the _L and _R halves). 5 words in the original.
struct MusicEntry {
  std::string path;              // +0x00: "audio\_music\<name>_L" (or _R; "audio\_cutscenes\..." for cutscenes)
  std::uint32_t w1 = 0xEB3;      // +0x04
  std::uint32_t kind = 0;        // +0x08: 0 music, 1 cutscene
  std::uint32_t w3 = 0x3FFF;     // +0x0C
  std::uint32_t w4 = 0;          // +0x10
};
// quiactpair "<quiet>" "<action>" t0 .. t4 (7 words: two entry indices, the time count, up to 5 times).
struct MusicPair {
  std::int16_t quiet = -1, action = -1;
  int count = 0;
  float times[5] = {};
};
// quiambpair "<quiet>" "<ambience>" (one word: two entry indices).
struct MusicAmbPair {
  std::int16_t quiet = -1, ambience = -1;
};

struct MusicList {
  std::vector<MusicEntry> entries;   // (returned; ends with a 0 word)
  std::vector<MusicPair> actPairs;   // DAT_804037D0 (ends with 0xFFFF)
  std::vector<MusicAmbPair> ambPairs;  // DAT_804037D8 (ends with 0xFFFF)
  bool loaded = false;
};
extern MusicList g_music;  // DAT_80404244 (the entries) and the two pair lists

// 800667E4: reads the list file (DAT_80402888 / DAT_8040288C set: no list).
void MusicListLoad(const char* name);
// 80068A70: the first entry whose path contains name (case-folded), -1 when none. count < 0 = to the list's end.
int MusicIndex(const char* name, int count = -1);

}  // namespace tot
