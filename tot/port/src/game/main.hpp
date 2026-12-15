#pragma once

namespace tot {

struct GameMainOptions {
  long frames = -1;  // stop after this many frames (-1: run until the window closes)
  int level = -1;    // PC: start at this level (--level)
};

extern int g_level, g_area, g_lastArea;
extern int g_musicTitles, g_musicEndCredits[3];  // (music list indices)

int GameMain(const GameMainOptions& opt);  // 80004218
int LevelByName(const char* name);

}  // namespace tot
