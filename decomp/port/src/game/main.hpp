#pragma once

namespace lsw {

struct GameMainOptions {
  long frames = -1;  // --frames N: stop after N frames (-1 = until the window closes)
  const char* scene = nullptr;  // --scene <path>: draw this scene instead of the level's (viewer)
  const char* level = nullptr;  // --level <name>: the boot argument "LEVEL <name>" (8011A83C -> 801DC9F4)
};

// lego main.c main (800A0844).
int GameMain(const GameMainOptions& opt);

// DAT_804093B0: ask for a level (the frame loop ends and main goes to it); -1 for none.
void GameSetNextLevel(int level);
// DAT_804090E0: the area quit or restarted (the pause's quit 800B1318, 800B1B74 / 800B3190, the status screen 800DA478):
// at the level's end the area's progress goes back to its entry snapshot (800C910C(area, 1)), both worlds are
// emptied and the next world loads afresh; cleared after the next world start.
void GameRestartSet();
bool GameRestart();
int GameNextLevel();
// DAT_8040AF98: the area of the level before this one (-1 none).
int GamePrevArea();
// DAT_8040B194: 0 from the loading screen until the level's first frame, then 1.
int GameAfterLoading();
// 800A1C70(n): n cleared frames (or the frozen frame with DAT_80408ED0), then DAT_80408ED0 = 0. False: the run ends.
bool GameBlankFrames(int n);
// The frame's end (80036858 + the swap 80025A70 + the port's frame boundary): false = the run ends.
bool GameFrameEnd();
// 800CB8F0 in the hub (area 0x15): DAT_8040B194 = 0.
void GameAfterLoadingClear();
int GamePrevLevel();  // DAT_804093B4: the previous level
// DAT_8040913C: the mode asked for, -1 for none.
int GameNextMode();
// DAT_8040AFF4: the mode played. 800B9D2C(mode): ask for a mode (the frame loop ends and the mode restarts).
int GameMode();
void GameSetNextMode(int mode);
// DAT_8040915C |= bits: the next mode start's flags (800D3054's restart after a player's death: 0x67 / 0x77).
void GameModeFlagsAdd(unsigned bits);
// DAT_8040915C as it stands (800A39A8 reads bit 2 before 800B4DF0 clears it).
unsigned GameModeFlagsPending();
// DAT_80409158 = 1 between modes (800D3054's restart in area 0x12 / on level 0x5B): the next mode start runs as a
// world start (800B9E4C's pick-ups / Force reset, 8011D4F8's minicuts).
void GameWorldStartRequest();
// DAT_804091F8: free play.
bool GameFreePlay();
void GameSetFreePlay(bool on);

// 800CAEC0, after the level scene (not when loading was aborted, DAT_8040AFF0): with the "icons" loading screen run
// (DAT_80408ED8), the icons fade out (8009D5D0(0.3, "icons", 1)), DAT_80408ED0 = 0 and two cleared frames (800A1C70(2)).
void LoadingIconsOut();
void StaticInitOnce();  // 8015A9C8: the start-up function table 8018CB00 (empty on the disc), once
// DAT_8040AFB8 (set by the loading screen 800CA4AC): the current area's record has flag 1 (+0x32: areas 3, 10, 13).
int AreaFlag1();
// 800CA018's loads at once on this thread (the surveys run before the boot: not in the original).
void BootLoadsNow();

}  // namespace lsw
