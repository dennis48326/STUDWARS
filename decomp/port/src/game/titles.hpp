// lego: the titles level's code (port): its level-entry callbacks 800BB5A8 (start, +0x18), 800BB6D8
// (each game update, +0x20) and 800BB7CC (each draw, +0x28), which fly the "title" special (the logo) in
// and fade it with the front-end menu.
#pragma once

namespace lsw {

void TitlesStart();   // 800BB5A8
void TitlesUpdate();  // 800BB6D8
void TitlesDraw();    // 800BB7CC
// 800CB8F0's titles branch after the start callback (frontend.cpp FrontEndStart: menu 1).
void LevelTitlesStarted();

}  // namespace lsw
