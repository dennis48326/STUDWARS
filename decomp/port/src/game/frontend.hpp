// lego: the title front end (port): game menu 1 (New Game / Load Game / Options) under the logo.
//
// 800B11B4 (draw) lists texts 701 / 757 / 712 under the logo once the mode has run 2.5 s (a sine fade-in
// to 3 s), its alpha the menus' fade-in (DAT_80408A54) x the front end's fade (DAT_8040B0BC).
// 800B0DB8 (update), state DAT_8040B0C0:
//   0: the menu is live; pads used in the first 30 s after the mode's 3 s are marked (8040B02C); A on
//      New Game asks for level 0x7B (the map; DAT_80409118 = 1, "StatusAward"), Load Game goes to menu
//      0x3F4, Options to menu 4; after 30 s in the menu: state 2.
//   2: the fade goes to 0 at 2 per second with the music, then 0.1 s later (music 0) the sounds stop and the
//      attract demo plays (8010CA18: the HVQM4 movie demointro.h4m, its player 8004901C not ported), then
//      the titles' music again and state 1 with 0.5 s to wait.
//   1: after the wait the fade comes back at 2 per second, then state 0.
// Each update sets the music volume (8006DF68): the options' (800B9D44), or 0 on the titles with the music off.
// After a game was loaded (DAT_80408A30): level 0x7B, the characters unlocked, the options, 800CC8BC, fade 0.
#pragma once

namespace lsw {

struct MenuRecord;

void FrontEndDraw(MenuRecord* m);    // 800B11B4
void FrontEndUpdate(MenuRecord* m);  // 800B0DB8
// 800CB8F0's titles branch: state, pad marks, fade 1, menu 1 (cursor -1).
void FrontEndStart();
// DAT_8040B0BC: the front end's fade (the logo and the menu).
extern float g_frontend_fade;

}  // namespace lsw
