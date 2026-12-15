// gameapi gui/gamemenu/apimenu.c + lego's menu glue (port): the menu stack.
//
// Menus are table entries (0x1C bytes): +0x00 id, +0x04 enter, +0x08 draw (lists the items with
// MenuItem; also run once at set-up to count them), +0x0C update, +0x10 exit, +0x14 / +0x16 the saved cursor
// x / y (-1 = not kept), +0x18 byte: the cursor wraps. The library's own 24 (ids 1000..1023, 801BB52C) come
// first; the game appends its 28 (801D576C, ids 0..) with apimenu_80078D08 (count 80408A2C).
// The stack (depth DAT_80408A24, at most 9) holds one 0xE0 record per level (803D906C):
//   +0x00 time in the menu, +0x04 time since the cursor moved, +0x08 / +0x0A cursor x / y,
//   +0x0C / +0x0E / +0x10 / +0x12 first x / first y / last x / last y, +0x14 table slot (s16, -1 none),
//   +0x16 the previous slot, +0x17 the menu to go to when the fade (+0x18 toward +0x1C) ends,
//   +0x20..+0x2C held-direction repeat timers, +0x34 / +0x38 the cursor y / x this frame, +0x3C the old one,
//   +0x40 / +0x44 held / pressed buttons, +0x48 / +0x4C the x / y counts, +0x50 the sound to play,
//   +0x58..+0x64 up / down / left / right pressed, +0x68 select (0x20, A), +0x6C 0x10 (Y), +0x70..+0x7C held
//   directions after repeat, +0x80 Start (0x4000), +0x84 Z (0x8000), +0x88 / +0x8C 0x100 / 0x400,
//   +0x90 the item being listed, +0x98 / +0x9C / +0xA0 its position, +0xA8 half the list's height,
//   +0xB0 the player, +0xC8 / +0xCC the shadow offset and its scale (no writer), +0xD4 / +0xD8 item scale / line step (0 = 0.5 /
//   -0.10664).
#pragma once
#include <cstdint>

namespace lsw {

struct MenuRecord {
  float time = 0, since_move = 0;                                  // +0x00 / +0x04
  std::int16_t cur_x = 0, cur_y = 0;                               // +0x08 / +0x0A
  std::int16_t min_x = 0, min_y = 0, max_x = 0, max_y = 0;         // +0x0C .. +0x12
  std::int16_t slot = -1;                                          // +0x14
  std::int8_t prev_slot = -1, next_menu = -1;                      // +0x16 / +0x17
  float fade_t = 0, fade_end = 0;                                  // +0x18 / +0x1C
  float repeat[4] = {};                                            // +0x20..+0x2C
  int y = 0, x = 0, old = 0;                                       // +0x34 / +0x38 / +0x3C
  std::uint32_t held = 0, pressed = 0;                             // +0x40 / +0x44
  int count_x = 0, count_y = 0;                                    // +0x48 / +0x4C
  int sound = -1;                                                  // +0x50
  int u54 = 0;                                                     // +0x54
  std::uint32_t up = 0, down = 0, left = 0, right = 0;             // +0x58..+0x64
  std::uint32_t select = 0, back = 0;                              // +0x68 / +0x6C
  std::uint32_t rep_up = 0, rep_down = 0, rep_left = 0, rep_right = 0;  // +0x70..+0x7C
  std::uint32_t start = 0, z = 0, b100 = 0, b400 = 0;              // +0x80..+0x8C
  int item = 0;                                                    // +0x90
  float u94 = 0, item_x = 0, item_y = 0, item_z = 0, ua4 = 0, half_h = 0;  // +0x94..+0xA8
  int player = 0;                                                  // +0xB0
  int b4 = 0, b8 = 0, bc = 0, c0 = 0, c4 = 0;                      // +0xB4..+0xC4
  const float* shadow = nullptr;                                   // +0xC8 (no writer: always null)
  float shadow_scale = 0;                                          // +0xCC
  float item_scale = 0, item_step = 0;                             // +0xD4 / +0xD8
};

// 80075D00: go to menu id with the cursor on item `cursor` (-1 = the saved one); an id not in the table
// clears the current level. (Port: a menu whose code is not ported is refused, see gamemenu.cpp.)
void MenuSet(int id, int cursor);
// 800CB8F0's store before its 80075D00: the current level's slot = -1 (803D9080[depth] = 0xFFFF), so the menu it
// leaves keeps no cursor.
void MenuClearTop();
// 80078E40: the stack emptied (records cleared, slot -1, depth 0).
void MenuReset();
// 80076034: back one level (exit callback, saved cursor).
void MenuPop();
// 80076194: back one level without the lower menu's enter callback (the popped menu's exit still runs).
void MenuPopQuiet();
// The current level's record (803D906C + depth x 0xE0).
MenuRecord* MenuTop();
// The menu fade-in restarted (DAT_80408A54 = 0, DAT_80408A50 = 0).
void MenuFadeRestart();
// DAT_803D992C + DAT_8040A618..620: the menu title drawn over the menu by 80078EE4 (cleared before each draw).
void MenuTitle(const char* text, unsigned r, unsigned g, unsigned b);
// 800B2ED4: the current menu's id, -1 for none.
int MenuCurrent();
// 800B203C: the frame's menu input and update (pads 803D9A58 / 803D9AB4 -> 800762B0).
void MenuInput();
// 80076B94: draw the current menu (lists its items through its draw callback).
void MenuDraw(int player);
// 800769B4: one item of the menu being listed (text, alpha 0..0x80).
void MenuItem(MenuRecord* m, const char* text, unsigned alpha);
// 800B2F10: the id of the menu one level below the current one, -1 for none.
int MenuBelow();
// DAT_80408A98: the next item's scale (reset to 1 after each item).
void MenuItemScale(float s);
// DAT_8040AF10: the selected item's flash phase (true for 0.1 s of every 0.2 s).
bool MenuFlash();
// DAT_803E839C: the flash clock (time mod 1 s, 800B3980).
float MenuFlashClock();
// DAT_80408A54: the menus' fade-in (0..128), DAT_80408A50 its clock.
extern int g_menu_alpha;
// DAT_80408A30: set when a menu wants the front end reset (not set by anything ported).
extern int g_menu_reset;

// The in-game pause: DAT_8040912C (the menu flag: set by 8009EC80, cleared by 800A1C18, 8009F224's close, the mode
// start and the level end) and DAT_80408F98 (the player who opened it; -1 in .sdata, only 8009EC80 writes it).
bool PauseActive();
int PausePlayer();
void PauseFlagSet(bool on);
void PausePlayerSet(int player);
// 80078E90(top record): the current menu's cursor kept in its table entry (+0x14 / +0x16, where not -1).
void MenuSaveCursor();
// 80078F68: the current menu is a library one (id - 1000 < 0x18). With no menu (slot -1) it reads the word before
// the table (801BB510, 0 in .data, no writer): false.
bool MenuIsLibrary();

}  // namespace lsw
