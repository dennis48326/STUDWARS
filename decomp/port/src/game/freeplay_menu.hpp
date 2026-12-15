// The free-play character select (menu 0x19; table 801D576C: enter 800B36C8 (empty), update 800B36CC -> 800DFC04,
// draw 800B36EC -> 800E0790). The chapter menu's "free play" (800DF360) sets it up (800E283C) and opens it. Each
// joined player moves a cursor over the character grid (800AAF44) and picks (A) then confirms (A again); when every
// joined player has confirmed, the team (800DFAB0 -> 800BA87C: the two picks, the area's characters and one
// character per missing ability) is shown and the area's first playable level starts in free play (DAT_804091F8).
// Back from the first pick returns to the door (as the chapter menu's back).
#pragma once

namespace lsw {

struct LevelWorld;
struct MenuRecord;

// 800E283C: 800DFAB0(-1, -1), state 0 (the grid slides in for 1 s), player 2's pick state 0.
void FreePlayMenuSetup();
void FreePlayMenuUpdate(MenuRecord*);  // 800DFC04
void FreePlayMenuDraw(MenuRecord*);    // 800E0790's text (800E2398's, the names, the prompts)
void FreePlayMenuDraw3D(const LevelWorld& w);  // 800E0790's icons and grid

}  // namespace lsw
