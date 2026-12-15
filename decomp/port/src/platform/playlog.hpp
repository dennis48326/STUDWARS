// The play log (port tooling, not in the original): a text file of one play session in the window, for finding what
// a real play-through reaches that isn't ported. Everything the port prints to stderr (unported functions and script
// conditions / actions, "not ported" menus, unknown commands, crash reports) goes to the file as well, each line
// stamped with the time, the frame, the level, and player 1's character, position and hearts. The log adds its own
// "[play]" lines: player 1's character changes, lost hearts, a heartbeat every 30 s, F9 markers (with a screenshot),
// and at the end every unported function reached with how often it ran.
//
// On in window runs, into <decomp>\playlogs\play-<date>-<time>.txt (LSW_PLAYLOG_DIR another folder); LSW_PLAYLOG=<file>
// one file (headless runs too); LSW_NO_PLAYLOG off.
#pragma once

#include <string>

namespace lsw {

void PlayLogStart(bool headless);  // after the arguments: opens the file, routes stderr through it
void PlayLogStop();                // at the end: the summary, then stderr back
bool PlayLogOn();
void PlayLogTick();                // each frame (the game's thread): the stamp's snapshot and the "[play]" events
void PlayLogDrain();               // let the reader write what's waiting (the crash reporter, before the process ends)
std::string PlayLogMark();         // F9: a "[play] MARK" line; returns the screenshot's path ("" when the log is off)

}  // namespace lsw
