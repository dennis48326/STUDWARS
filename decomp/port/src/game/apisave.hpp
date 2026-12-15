// gameapi gui/gamemenu/apisave.c (port): the menus' save / load requests over the card driver.
//
// 8007ABA0 (from 800B3D88) registers the game's block: 3 slots, 0x210 bytes at 803E0298 (the progress; the
// options are its +4..+0xF, the studs its +0x204), the slot value callback 800BA734 (the studs), autosave on,
// the saving icon 800D5580. A buffer of size + 4 holds the block and its checksum (sum of its big-endian
// words). 8007AC0C, first thing in the menu input (800B203C), runs the card driver's frame (80042730) and
// then 8007A448: timers count down 1/60 per call, and the requests the menus set are started when the card
// is READY (status done 1, mounted, formatted) and finished when it is done again.
#pragma once
#include <cstdint>

namespace lsw {

struct ApiSave {
  int slots = 0;              // DAT_80408BA8
  int slot = 0;               // DAT_80408BB4
  int load = 0, loading = 0;  // DAT_80408BC0 / BC4: load requested / in flight
  int load_failed = 0;        // DAT_80408BC8
  int load_corrupt = 0;       // DAT_80408BCC
  int load_shown = 0;         // DAT_80408BA0 (1014's result fade, once)
  int save = 0, saving = 0;   // DAT_80408BD0 / BD4
  int save_failed = 0;        // DAT_80408BD8
  int autosave = 0, autosave_wait = 0, autosave_icon = 0;  // DAT_80408BDC / BE0 / BEC
  int autosave_on = 0;        // DAT_80408BF0
  int del = 0, deleting = 0;  // DAT_80408BF4 / BF8
  int format = 0, formatting = 0, format_failed = 0;  // DAT_80408BFC / C00 / C04
  int formatted = 0;          // DAT_80408C08
  int create = 0, creating = 0, create_failed = 0;  // DAT_80408C0C / C10 / C14
  // Timers (s): load c18 / c2c, save c1c / c30, autosave be4 / be8, format c20 / c34, create c24 / c38,
  // delete c28 / c3c, card changed c40 / c44.
  float t_load = 0, t_load2 = 0, t_save = 0, t_save2 = 0, t_auto = 0, t_auto2 = 0, t_format = 0, t_format2 = 0,
        t_create = 0, t_create2 = 0, t_delete = 0, t_delete2 = 0, t_changed = 0, t_changed2 = 0;
  int notice = 0;             // DAT_80408C48 (1010 seen)
  int card_changed = 0;       // DAT_80408C4C
  int need_blocks = 0;        // DAT_80408C54 (0 in this build)
  int file_blocks = 3;        // DAT_80408C50: the save file's size in blocks (8014C20C: 3; 1018 tests the free ones)
  int autosave_enabled = 0;   // DAT_80408C68
  int autosave_slot = -1;     // DAT_80408234 (only ever -1 in this build)
  int del_shown = 0, format_shown = 0;  // DAT_80408B90 / B8C
};
extern ApiSave g_save;

// 803E0298: the progress block (0x210 bytes, big-endian as in memory). +4..+0xF are the options (g_options,
// copied in and out here), +0x204 the studs.
extern std::uint8_t g_progress[0x210];
// DAT_803E049C = the progress block's +0x204: the studs total (the hub / vehicle levels' pick-ups and the status
// screen's count add to it).
std::uint32_t ProgressStuds();
void ProgressStudsAdd(int n);
// 800B43F0 (a new game): the progress block cleared but its +4..+0xF (the options), byte 1 (the difficulty,
// DAT_803E0298 byte 1: spawn records +0x88 above it are not made) = 5, episode 1's first chapter open, characters 3 / 4
// unlocked, the hub's player picks 3 / 4, DAT_804093E0 = 0 and the extras off.
void GameStateReset();

// 800B3D88's part: the card driver (800411EC) and the block (8007ABA0).
void ApiSaveInit();
// 8007AC0C.
void ApiSaveTick();
// 8007AC44: an autosave when one is set up (never in this build: the slot stays -1).
int ApiSaveAuto();

}  // namespace lsw
