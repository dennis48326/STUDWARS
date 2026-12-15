#include "game/music.hpp"

#include "nu2/nufpar.hpp"
#include "nu2/nustring.hpp"
#include "tot/port.hpp"

namespace tot {

MusicList g_music;

namespace {
// The pair lines' entry search (inline in 800667E4): over the entries so far, case-folded substring.
int find_so_far(const std::vector<MusicEntry>& v, const char* name) {
  for (std::size_t i = 0; i < v.size(); ++i)
    if (NuStrIStr(v[i].path.c_str(), name)) return int(i);
  return -1;
}
}  // namespace

void MusicListLoad(const char* name) {  // 800667E4
  g_music = {};
  NuFPar* p = NuFParOpen(name);
  if (!p) {  // (no file: an empty list and empty pair lists)
    g_music.loaded = true;
    return;
  }
  while (NuFParGetLine(p)) {
    NuFParGetWord(p);
    if (!p->word[0]) continue;
    const std::string key = p->word;
    const bool music = !NuStrICmp(key.c_str(), "music"), cut = !NuStrICmp(key.c_str(), "cutscene");
    if (music || cut) {
      if (!NuFParGetWord(p)) continue;
      const std::string dir = music ? "audio\\_music\\" : "audio\\_cutscenes\\";
      for (const char* half : {"_L", "_R"}) {
        MusicEntry e;
        e.path = dir + p->word + half;
        e.kind = cut ? 1 : 0;
        g_music.entries.push_back(e);
      }
    } else if (!NuStrICmp(key.c_str(), "quiactpair")) {
      if (!NuFParGetWord(p)) continue;
      const int a = find_so_far(g_music.entries, p->word);
      if (a == -1 || !NuFParGetWord(p)) continue;
      const int b = find_so_far(g_music.entries, p->word);
      if (b == -1) continue;
      MusicPair pr;
      pr.quiet = std::int16_t(a), pr.action = std::int16_t(b);
      while (pr.count < 5 && NuFParGetWord(p)) pr.times[pr.count++] = NuFParAtof(p->word);
      if (pr.count == 0) pr.count = 1, pr.times[0] = 0.0f;  // (DAT_80204F08 = 0)
      g_music.actPairs.push_back(pr);
    } else if (!NuStrICmp(key.c_str(), "quiambpair")) {
      if (!NuFParGetWord(p)) continue;
      const int a = find_so_far(g_music.entries, p->word);
      if (a == -1 || !NuFParGetWord(p)) continue;
      const int b = find_so_far(g_music.entries, p->word);
      if (b != -1) g_music.ambPairs.push_back({std::int16_t(a), std::int16_t(b)});
    }
  }
  NuFParClose(p);
  g_music.loaded = true;
}

int MusicIndex(const char* name, int count) {  // 80068A70
  if (!g_music.loaded || count == 0) return -1;
  const int n = int(g_music.entries.size());
  for (int i = 0; (count > 0 && i < count) || (count < 0 && i < n); ++i)
    if (NuStrIStr(g_music.entries[i].path.c_str(), name)) return i;
  return -1;
}

}  // namespace tot
