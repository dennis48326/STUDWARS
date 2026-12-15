#pragma once

namespace tot {

// 800AD48C: reads every area's Levels\<dir>\<name>.txt (characters_start / end, story_coins=, freeplay_coins=,
// timetrial_time=, music=) into the area table and its levels.
void ChapterInfoLoad();
extern int g_chapterFilesRead;  // (PC: for the boot checks)

}  // namespace tot
