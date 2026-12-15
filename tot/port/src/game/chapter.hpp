#pragma once

namespace tot {

// 800AD48C: reads every area's Levels\<dir>\<name>.txt (characters_start / end, story_coins=, freeplay_coins=,
// timetrial_time=, music=) into the area table and its levels.
void ChapterInfoLoad();
extern char g_text[];  // DAT_8033E9D4 (0x11800 + 1): the config text, comments removed
extern int g_chapterFilesRead;  // (PC: for the boot checks)

}  // namespace tot
