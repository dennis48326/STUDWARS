// nu2api gamelib/ngc/saveload.c (port): the memory card driver.
//
// One card file "FILE_V6" (0x6000 bytes, slot A) holds three save slots, read whole when the card is mounted:
//   +0x000 / +0x020 comment lines (0x20 each: "LEGO STAR WARS", "SAVE GAME"), +0x040 icon (32 x 32 CI8, from
//   stuff\legoicon), +0x440 its RGB5A3 palette, +0x640 three slot-used words, +0x64C three slots of 0x1C04 bytes
//   ({word: the slot's summary value, 0x1C00 data}), +0x5A58 checksum = 0xDEADBEEF + the sum of every byte before it.
// A state machine (DAT_8040A434) advances once a frame (80042730) through the SDK's CARD calls (aurora's CARD here):
//   1 NULL, 2 MOUNT, 3 WAITMOUNT, 4 CHECK, 5 WAITCHECK, 6 OPENFILE, 7 READFILE, 8 WAITREADFILE, 9 CREATE,
//   0xA WAITCREATE, 0xB READY, 0xC LOAD, 0xD SAVE, 0xE WAITSAVE, 0xF SAVESTATUS, 0x10 WAITSAVESTATUS, 0x11 FORMAT,
//   0x12 WAITFORMAT, 0x13 DELETE, 0x14 WAITDELETE, 0x15 FATALERROR, 0x16 NOCARD, 0x17 BROKEN, 0x18 IOERROR,
//   0x19 WRONGDEVICE, 0x1A ENCODING. A changed probe result restarts at MOUNT.
// 800424F4 turns the state into the flags the menus read (CardStatus below).
#pragma once
#include <cstdint>

namespace lsw {

struct CardStatus {
  int done = 0;        // DAT_80408210: 1 idle / finished, 3 busy mounting / checking, 0 working
  int failed = 0;      // DAT_80408214: 3 when the last operation ended in an error state
  int free_blocks = 0; // DAT_80408218
  int card = -1;       // DAT_8040821C: 1 wrong device, 2 mounted, 3 I/O error (damaged), -1 none
  int formatted = 0;   // DAT_80408220
  int changed = 0;     // DAT_80408224: a (different) card was mounted since the last status
  int file = 0;        // DAT_8040822C: the save file is open
  int read = 0;        // DAT_80408230: the save file was read
  int busy_write = 0;  // DAT_80408238
  int corrupt = 0;     // DAT_8040AE0C: the save file's checksum is wrong
  int busy_mount = 0;  // DAT_8040ADF8
};
extern CardStatus g_card;
extern int g_card_slot_used[3];               // DAT_8034705C
extern std::uint32_t g_card_slot_value[3];    // DAT_80347068

// 800411EC: start the driver (CARDInit once), the file's comments (0x40 bytes) and icon name.
void CardInit(const char* icon_name, const char* comments);
// 800410B8 (from NuInitHardware): the icon and palette from the icon texture.
void CardLoadIcon();
// 80042730: one step of the state machine, then the status.
void CardTick();
// 80042E6C / 80042EE0: load / save slot `slot` (size <= 0x1C00) when READY (save also sets the slot's value).
void CardLoad(int slot, void* dst, int size);
void CardSave(int slot, const void* src, int size, std::uint32_t value);
void CardDeleteFile();  // 80042F58
void CardCreateFile();  // 80042F8C
void CardFormat();      // 80042E28 (only from READY, BROKEN or ENCODING)
// DAT_8040A434 (for logs and tests).
int CardState();

}  // namespace lsw
