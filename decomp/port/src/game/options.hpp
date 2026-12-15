// lego: the game options and the options menu (game menu 4) (port).
//
// The options are 0xC bytes at 803E029C (kept) with a working copy at 803E04B8 (the menu edits it):
//   +0 rumble (default DAT_80409143 = 1), +1 (0), +2 effects volume (10), +3 music volume (10), +4 audio volume
//   (0..10, 10), +5 music on (1), +6 / +7 (0; mirrored into DAT_8040AFC8 / AFCC), +8 reverse up / down (0).
//   Defaults set by 800B3D88 (from the boot-argument pass 8009CC00). Effects volume = +2 / 10 x +4 / 10
//   (800B9DC8 -> 8006DEB0), music volume = +3 / 10 x +4 / 10 (800B9D44 -> 8006DF68).
// Menu 4: enter 800B2F60 (the working copy from the kept one when entered from menu 1 or 2), draw 800B08D8,
// update 800B05CC, exit 800B2FB8 (-> 800A20AC: the kept options applied again).
//   Items: "Rumble: On/Off" (729: 722 / 723), "Audio Volume: n/10" (848, left / right), "Music: On/Off" (734),
//   in area 0xD "Reverse up/down: Yes/No" (54: 717 / 721), then "Accept" (725) when the copy differs from the
//   kept options (flashing when not selected) else "Back" (727). On the titles the list is scaled 0.9 and
//   starts at y -0.5. A toggles; A on the last item keeps the copy (800E5C14 after); B leaves without keeping.
//   While the menu runs, the copy's volumes are live (music off on the titles = music volume 0).
#pragma once
#include <cstdint>

namespace lsw {

struct MenuRecord;

struct GameOptions {
  std::uint8_t b[0xC] = {};
  std::uint8_t& rumble() { return b[0]; }
  std::uint8_t& volume() { return b[4]; }
  std::uint8_t& music_on() { return b[5]; }
  std::uint8_t& reverse() { return b[8]; }
};

extern GameOptions g_options;       // 803E029C
extern GameOptions g_options_edit;  // 803E04B8
// The volumes handed to the sound code (8006DEB0 / 8006DF68; no audio is ported: kept here), 0..1.
extern float g_sfx_volume, g_music_volume;

void OptionsDefaults();  // 800B3D88's part
void OptionsApply();     // 800A20AC
// 8009FAD8: DAT_8040AFD0 / AFD4 eased toward DAT_8040AFC8 / AFCC; true when either moved.
bool OptionsEaseOffsets();

void OptionsEnter(MenuRecord* m);   // 800B2F60
void OptionsDraw(MenuRecord* m);    // 800B08D8
void OptionsUpdate(MenuRecord* m);  // 800B05CC
void OptionsExit(MenuRecord* m);    // 800B2FB8

// 800B4C28 (800B4DF0, every mode start): the area's volumes written into the kept options (+2 effects 8, +3 music 9;
// area 9: 7 / 9; area 3: music 5; area 0xD: music 10; the level's entry flag 0x4000: music 4) and the sounds' near /
// far distances (2 / 15; area 3: 10 / 50; area 10: 100 / 150; area 0xD: 100 / 250), then both volumes applied (x the
// audio volume +4 / 10).
void OptionsLevelVolumes(int area, std::uint32_t entry_flags);

}  // namespace lsw
