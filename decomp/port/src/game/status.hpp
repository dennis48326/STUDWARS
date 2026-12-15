// lego: the level-end status screen (the "<chapter>_Status" levels, table flag 0x4000, and level 0x7E): menu 27
// (draw 800B3754 -> 800DD1C8, update 800B3734 -> 800DA478), set up by 800D9BB8 at the level change into it.
//
// The screen runs a list of steps (801DCF8C, 0xFF ends), each with its own sub-steps and timers:
//   1 the gold brick for the true-jedi studs, 2 the true-jedi bar not reached, 3 the studs counted into the total,
//   4 the minikits (and the 10-minikit award), 5 / 6 the characters unlocked, 7 the story's first chapter done,
//   8 every gold brick, 9 the bonus area, 10 the choice (story / free play), 11 a pause, 12 the autosave,
//   13 the exit, 14 / 15 / 16 an episode completed.
#pragma once
#include <cstdint>

namespace lsw {

// 800D9BB8(area, param): the screen set up for the chapter (area) just left; nothing (inactive) without two
// players. Called by the main loop's level change into level 0x7E or a status level.
void StatusSetup(int area, int param);
// The level change's read of the status record (801DCF5C): false when it is inactive (+0x00 0); else the two players'
// types (+0x0C / +0x0E, -1 none) and pad flags (+0x4C / +0x4D).
bool StatusCarry(int type[2], std::uint8_t human[2]);
// 800B3734 -> 800DA478: menu 27's update.
struct MenuRecord;
void StatusUpdate(MenuRecord* m);
// 800CC764(e): every chapter of episode e but its last done.
bool EpisodeDone(int e);
// 800B3754 -> 800DD1C8: menu 27's draw. The port draws it in two phases (as the 2D pass): StatusDraw (the menu's
// draw, phase 1) the text, StatusDraw3D (main.cpp pass_2d phase 0) the specials and models.
void StatusDraw(MenuRecord* m);
struct LevelWorld;
void StatusDraw3D(const LevelWorld& w);
// 800D6C50(a0, a1, show0, ta0, tb0, tc0, show1, ta1, tb1, tc1): the players' button prompts (text phase).
// 8009CD4C: a [BUTTON] name's glyph run, null when not a button.
const char* GameTextButton(const char* name);
void HudPrompts(float a0, float a1, bool show0, int ta0, int tb0, int tc0, bool show1, int ta1, int tb1, int tc1);
// 800DF1AC(s, b, player, pulse): a status rumble kick (player -1: both).
void StatusRumbleKick(float s, float b, int player, int pulse);
// 800CC8BC: DAT_804093E0 = every episode's chapters (but each episode's last) done.
void StatusEpisodesCheck();
// 800B4A88's status part (menu 0x1B): on the exit step (+0x30[+0x4E] = 13) the starfield's alpha becomes
// 1 - 2 x +0x44 below 0.5 (DAT_801A1650; 1.0 DAT_801A1654), else 0 (DAT_801A1658).
void StatusExitFade(float& a);
// DAT_804093E0 = 0 (800B43F0, a new game). Its one reader is 800CC8BC itself (the early return's value).
void StatusAllDoneClear();
// DAT_8040B0FC (800B3D88): the chapters that give a gold brick (episode areas without flag 4).
int StatusChapterCount();
// DAT_80409378: 1 when the first chapter was done for the first time, 2 when the last gold brick was won (read
// elsewhere: not ported).
extern int g_status_story;

}  // namespace lsw
