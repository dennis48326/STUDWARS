// See cardmenus.hpp.
#include "game/cardmenus.hpp"

#include "game/apisave.hpp"
#include "game/gamemenu.hpp"
#include "game/gametext.hpp"
#include "lsw/port.hpp"
#include "nu2/ngc_reset.hpp"
#include "nu2/ngc_saveload.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace lsw {

namespace {

constexpr float kTop = -0.8f;       // DAT_8040AF18
constexpr float kStep = -0.10664f;  // DAT_80408A84
int g_a3c = 0;                      // DAT_80408A3C (1018's state; the card menus over it set 3 to leave it)

// The library's texts (80408AA0..80408B88).
constexpr const char* kYes = "Yes";
constexpr const char* kNo = "No";
constexpr const char* kCancel = "Cancel";
constexpr const char* kRetry = "Retry";
constexpr const char* kSaveGame = "Save Game";
constexpr const char* kLoadGame = "Load Game";
constexpr const char* kDeleteGame = "Delete Game";
constexpr const char* kDoNotTouch = "Do not touch the Memory Card or the POWER button.";

unsigned alpha() { return unsigned(g_menu_alpha) & 0xFF; }

// The wrapped messages: z 1, scale 0.5, orange (0xFF, 0x7F, 0).
void message(float y, float width, const char* text, int maxlines) {
  GameTextDrawLines(0.0f, y, 1.0f, 0.5f, 0.5f, width, text, 0, 0xFF, 0x7F, 0x00, maxlines, alpha());
}
void line(float y, const char* text) { GameTextDraw(0.0f, y, 1.0f, 0.5f, 0.5f, text, 0, 0xFF, 0x7F, 0x00, alpha()); }

void title(const char* text) { MenuTitle(text, 0x00, 0x7F, 0xFF); }

// 800790C8's checks (also re-run by 8007890C on the menu under the delete).
void load_checks(MenuRecord* m) {
  m->max_y = 1;
  m->max_x = std::int16_t(g_save.slots - 1);
  g_menu_reset = 0;
  g_save.card_changed = 0;
  if (g_card.corrupt) MenuSet(0x3FD, -1);
  else if (g_card.card != 2) MenuSet(0x3EC, -1);
  else if (!g_card.formatted) MenuSet(0x3EE, 1);
  else if (!g_card.file || !g_card.read) MenuSet(0x3ED, -1);
}

// 800B02F0: slot `slot` at (x, y): "Game n", then the studs (thousands with commas) and "Studs", or "Empty".
void slot_draw(float x, float y, bool selected, int slot) {
  const float s = 0.75f * 0.5f;      // DAT_801A00C8 x DAT_801A00CC
  const float step = kStep * 0.75f;  // DAT_80408A84 x DAT_801A00C8
  char name[256];
  const char* game = GameText(700);
  if (slot == -1) std::snprintf(name, sizeof name, "%s", GameText(743) ? GameText(743) : "");
  else std::snprintf(name, sizeof name, "%s %i", game ? game : "", slot + 1);  // 801A00BC
  const bool flash = selected && MenuFlash();
  GameTextDraw(x, y - step * 1.5f, 1.0f, s, s, name, 0, flash ? 0x00 : 0xFF, flash ? 0xFF : 0x00, 0xFF, alpha());
  const char* text;
  unsigned r, g;
  float at;
  if (!g_card_slot_used[slot]) {
    const int cur = MenuCurrent();  // 8007900C: the save menus (0x3F4 < id < 0x3F7) never warn
    if (!(cur > 0x3F3 && cur < 0x3F7) && g_card.free_blocks < g_save.need_blocks) {  // (need_blocks is 0)
      GameTextDraw(x, y - step * 0.1f, 1.0f, s, s, GameText(847), 0, 0xFF, 0x00, 0x00, alpha());
      char kb[256];
      std::snprintf(kb, sizeof kb, GameText(857) ? GameText(857) : "", g_save.need_blocks);
      GameTextDraw(x, step * 1.1f + y, 1.0f, s, s, kb, 0, 0xFF, 0x00, 0x00, alpha());
      return;
    }
    text = GameText(753), r = 0x00, g = 0xFF, at = 0.5f;  // Empty
  } else {
    char num[64], commas[96];
    std::snprintf(num, sizeof num, "%d", int(g_card_slot_value[slot]));  // 801A00C4
    // 800E33CC: a comma before every group of three digits from the right.
    const int len = int(std::strlen(num));
    int o = 0;
    for (int i = 0; i < len; ++i) {
      commas[o++] = num[i];
      const int left = len - (i + 1);
      if (left != 0 && left % 3 == 0) commas[o++] = ',';
    }
    commas[o] = '\0';
    GameTextDraw(x, y - step * 0.1f, 1.0f, s, s, commas, 0, 0xFF, 0x7F, 0x00, alpha());
    text = GameText(853), r = 0xFF, g = 0x7F, at = 1.1f;  // Studs
  }
  GameTextDraw(x, step * at + y, 1.0f, s, s, text, 0, r, g, 0x00, alpha());
}

}  // namespace

void SlotsDraw(float y, MenuRecord* m) {  // 800B2E10
  float x = 0.0f - (0.5f + 0.5f) * 0.5f;  // DAT_801A03F0 - 2 DAT_80409104 x DAT_801A03EC
  y -= (0.0f + 0.0f) * 0.5f;              // (DAT_80409108 = 0)
  for (int i = 0; i < 3; ++i) {
    const bool selected = m->cur_y == m->min_y && m->cur_x == i;
    slot_draw(x, y, selected, i);
    x += 0.5f;
  }
}

// --- 1012 Load Game ---

void LoadEnter(MenuRecord* m) { load_checks(m); }  // 800790C8

void LoadDraw(MenuRecord* m) {  // 80079604
  title(kLoadGame);
  SlotsDraw(-0.5f, m);  // (PTR_80408A5C)
  ++m->item;
  m->item_y = kTop;
  MenuItem(m, kCancel, alpha());
}

void LoadUpdate(MenuRecord* m) {  // 80078A44
  if (!m->select) {
    if (m->back) MenuSet(0x3F9, 1);
    return;
  }
  if (m->cur_y < m->max_y) {
    if (g_save.card_changed) {
      MenuSet(0x3FF, -1);
    } else if (g_card.card == 2) {
      g_save.slot = m->cur_x - m->min_x;
      if (!g_card_slot_used[g_save.slot]) {
        m->sound = -1;  // DAT_80408A4C (-1)
        return;
      }
      MenuSet(0x3F5, 1);
      m->sound = -1;  // DAT_80408A44 (-1)
    } else {
      m->max_y = 1;
      m->max_x = std::int16_t(g_save.slots - 1);
      g_menu_reset = g_save.card_changed;
      MenuSet(g_card.corrupt ? 0x3FD : 0x3EC, -1);
    }
  } else {
    MenuSet(0x3F9, 1);
    m->sound = -1;  // DAT_80408A44
  }
}

// --- 1013 Confirm Load? ---

void ConfirmLoadDraw(MenuRecord* m) {  // 80079698
  title(kLoadGame);
  line(-0.3f, "Confirm Load?");
  m->item_y = kTop - kStep;
  MenuItem(m, kYes, alpha());
  MenuItem(m, kNo, alpha());
}

void ConfirmLoadUpdate(MenuRecord* m) {  // 8007A1E0
  if (!m->select) {
    if (m->back) MenuPop();
    return;
  }
  m->sound = -1;  // DAT_80408A44
  if (m->cur_y == 1) {
    MenuPop();
  } else if (g_save.card_changed) {
    MenuPopQuiet();
    MenuSet(0x3FF, -1);
  } else if (g_card.card != 2) {
    MenuPop();
  } else {
    g_save.load_corrupt = 0;
    g_save.load = 1;
    g_save.loading = 0;
    g_save.load_failed = 0;
    MenuPopQuiet();
    MenuSet(0x3F6, 0);
  }
}

// --- 1000 Save Game (part 447) ---

namespace {
int g_overwrite = 0;   // DAT_80408A38: the chosen slot holds a save (1008's enter)
int g_save_shown = 0;  // DAT_80408B98: 1009's result fade, once
}  // namespace

// 80076CF0: card_changed cleared, the slots across (+0x10 = slots - 1) and Cancel below (+0x12 = 1); no card (not 2)
// -> 1002; a corrupt save file -> 1021; unformatted -> 1006 (on Yes); no file: with fewer free blocks than the
// file's -> 1003, else 1019 (create); with a file: stays.
void SaveEnter(MenuRecord* m) {
  g_save.card_changed = 0;  // DAT_80408C4C
  m->max_x = std::int16_t(g_save.slots - 1);
  m->max_y = 1;
  if (g_card.card != 2) MenuSet(0x3EA, -1);
  else if (g_card.corrupt) MenuSet(0x3FD, -1);
  else if (!g_card.formatted) MenuSet(0x3EE, 1);
  else if (!g_card.file && g_card.free_blocks < g_save.file_blocks) MenuSet(0x3EB, -1);
  else if (!g_card.file) MenuSet(0x3FB, 1);
}

void SaveDraw(MenuRecord* m) {  // 80079198
  title(kSaveGame);
  SlotsDraw(-0.5f, m);  // (PTR_80408A5C, DAT_8019BA2C)
  ++m->item;
  m->item_y = kTop;
  MenuItem(m, kCancel, alpha());
}

// 800798EC: back or Cancel -> 1016 (abort?) on No; a changed card -> 1023; no card -> 80076CF0 again; an empty slot
// short of blocks: nothing (DAT_80408A4C); else the slot (DAT_80408BB4) -> 1008.
void SaveUpdate(MenuRecord* m) {
  const int slot = m->cur_x - m->min_x;
  if (!m->select) {
    if (m->back) MenuSet(0x3F8, 1);
    return;
  }
  if (m->cur_y == m->max_y) {
    MenuSet(0x3F8, 1);
  } else if (g_save.card_changed) {
    MenuSet(0x3FF, -1);
  } else if (g_card.card != 2) {
    SaveEnter(m);
  } else if (!g_card_slot_used[slot] && g_card.free_blocks < g_save.need_blocks) {
    m->sound = -1;  // DAT_80408A4C
  } else {
    g_save.slot = slot;
    MenuSet(0x3F0, 1);
    m->sound = -1;  // DAT_80408A44
  }
}

// --- 1008 Confirm Save? ---

void ConfirmSaveEnter(MenuRecord*) { g_overwrite = g_card_slot_used[g_save.slot] != 0; }  // 8007907C

void ConfirmSaveDraw(MenuRecord* m) {  // 80077D54
  title(kSaveGame);
  message(-0.3f, 1.2f, g_overwrite ? "Do you wish to overwrite previous data?" : "Confirm Save?", 2);
  m->item_y = kTop - kStep;
  MenuItem(m, kYes, alpha());
  MenuItem(m, kNo, alpha());
}

// 80079FA0: back / No: back; a changed card: back quietly -> 1023; no card: back; else the save requested
// (DAT_80408BD0 = 1, BD4 / BD8 = 0), back quietly -> 1009.
void ConfirmSaveUpdate(MenuRecord* m) {
  if (!m->select) {
    if (m->back) MenuPop();
    return;
  }
  m->sound = -1;  // DAT_80408A44
  if (m->cur_y == 1) {
    MenuPop();
  } else if (g_save.card_changed) {
    MenuPopQuiet();
    MenuSet(0x3FF, -1);
  } else if (g_card.card != 2) {
    MenuPop();
  } else {
    g_save.save_failed = 0;
    g_save.save = 1;
    g_save.saving = 0;
    MenuPopQuiet();
    MenuSet(0x3F1, 0);
  }
}

// --- 1009 Saving ---

void SavingDraw(MenuRecord*) {  // 80077E9C
  title(kSaveGame);
  ApiSave& s = g_save;
  if (s.save || s.saving || s.t_save > 0.0f) {
    g_save_shown = 0;
    line(0.0f, g_overwrite ? "Overwriting data..." : "Saving game...");
    message(-0.3f, 1.5f, kDoNotTouch, 3);
    return;
  }
  if (!g_save_shown) {
    g_save_shown = 1;
    MenuFadeRestart();
  }
  line(0.0f, !s.save_failed ? "Game Saved" : g_overwrite ? "Failed to Overwrite" : "Failed to Save");
}

// 8007A044: 1.5 s (DAT_8019BAD8) shown after the write; a changed card fails it; then back two levels (an autosave
// slot: to 1010, unreachable), or one on a failure.
void SavingUpdate(MenuRecord*) {
  ApiSave& s = g_save;
  if (s.save) s.t_save = 1.5f;
  if (s.save || s.saving || s.t_save > 0.0f) s.t_save2 = 1.5f;
  if (s.save && g_card.changed) s.save = 0, s.save_failed = 1;
  if (s.t_save2 > 0.0f) return;
  static const bool trace = std::getenv("LSW_TRACE_SAVE_MENU") != nullptr;  // (not in the original)
  if (trace) std::fprintf(stderr, "[save menu] slot %d: %s\n", s.slot, s.save_failed ? "failed" : "saved");
  if (s.save_failed) {
    MenuPop();
  } else if (!s.autosave_enabled || s.autosave_slot == -1) {
    MenuPopQuiet();
    MenuPop();
  } else {
    MenuPopQuiet();
    MenuPopQuiet();
    MenuSet(0x3F2, 1);
  }
}

// --- 1019 No file: create one? (part 447) ---

void CreateFileDraw(MenuRecord* m) {  // 80077C34
  title(kSaveGame);
  message(0.0f, 1.2f, "No file found on the Memory Card", 2);
  message(-0.3f, 1.2f, "Create a new file on the Memory Card?", 2);
  m->item_y = kTop - kStep;
  MenuItem(m, kYes, alpha());
  MenuItem(m, kCancel, alpha());
}

// 80079D48: back / Cancel: back quietly -> 1016 (abort?) on No; a changed card: back quietly -> 1023; no card: back;
// else the create request (DAT_80408C0C = 1, C10 / C14 = 0), back quietly -> 1020.
void CreateFileUpdate(MenuRecord* m) {
  if (!m->select) {
    if (m->back) {
      MenuPopQuiet();
      MenuSet(0x3F8, 1);
    }
    return;
  }
  m->sound = -1;  // DAT_80408A44
  if (m->cur_y == 1) {
    MenuPopQuiet();
    MenuSet(0x3F8, 1);
  } else if (g_save.card_changed) {
    MenuPopQuiet();
    MenuSet(0x3FF, -1);
  } else if (g_card.card != 2) {
    MenuPop();
  } else {
    g_save.create_failed = 0;
    g_save.create = 1;
    g_save.creating = 0;
    MenuPopQuiet();
    MenuSet(0x3FC, 0);
  }
}

// --- 1020 Creating file ---

namespace {
int g_create_shown = 0;  // DAT_80408B94
}  // namespace

void CreatingDraw(MenuRecord*) {  // 800778F0
  title(kSaveGame);
  ApiSave& s = g_save;
  if (s.creating || s.create || s.t_create > 0.0f) {
    g_create_shown = 0;
    line(0.0f, "Creating file...");
    message(-0.3f, 1.5f, kDoNotTouch, 3);
    return;
  }
  if (!g_create_shown) {
    g_create_shown = 1;
    MenuFadeRestart();
  }
  line(0.0f, s.create_failed ? "Failed to Create" : "File creation complete");
}

// 80079EBC: shown 1.5 s (DAT_8019BAD0) after the create; a changed card while requested: the request dropped, back
// quietly and 80076CF0 again on the save menu; then back (to the save menu, whose enter re-checks).
void CreatingUpdate(MenuRecord*) {
  ApiSave& s = g_save;
  if (s.create || s.creating || s.t_create > 0.0f) s.t_create2 = 1.5f;
  if (s.create && g_card.changed) {
    s.create = 0;
    MenuPopQuiet();
    if (MenuRecord* top = MenuTop()) SaveEnter(top);
  }
  if (s.t_create2 <= 0.0f) MenuPop();
}

// --- 1014 Loading ---

void LoadingDraw(MenuRecord*) {  // 8007818C
  title(kLoadGame);
  ApiSave& s = g_save;
  if (s.load || s.loading || s.t_load > 0.0f) {
    s.load_shown = 0;
    line(0.0f, "Loading game...");
    message(-0.3f, 1.5f, kDoNotTouch, 3);
    return;
  }
  const char* text = s.load_failed ? "Failed to Load" : s.load_corrupt ? "Load Corrupted" : "Game Loaded";
  if (!s.load_shown) {
    s.load_shown = 1;
    MenuFadeRestart();
  }
  line(0.0f, text);
}

void LoadingUpdate(MenuRecord*) {  // 8007A288
  ApiSave& s = g_save;
  if (s.load) s.t_load = 1.5f;
  if (s.load || s.loading || s.t_load > 0.0f) s.t_load2 = 1.5f;
  if (s.load && g_card.changed) s.load = 0, s.load_failed = 1;
  if (s.t_load2 > 0.0f) return;
  if (s.load_failed) {
    MenuPop();
  } else if (!s.autosave_enabled || s.autosave_slot == -1 || s.load_corrupt) {
    MenuPopQuiet();
    MenuPop();
  } else {
    MenuPopQuiet();
    MenuPopQuiet();
    MenuSet(0x3F2, 1);  // (1010, the autosave notice: unreachable, the slot is always -1)
  }
}

// --- 1018 the boot card check ---

void BootCardEnter(MenuRecord*) { g_save.card_changed = 0; }  // 8007917C (DAT_80408C4C; DAT_80408A3C starts at 0)

void BootCardDraw(MenuRecord* m) {  // 800783B8
  if (g_a3c == 0 && !g_text_counting) return;  // (DAT_80408A20: 80075D00's item count)
  if (g_a3c == 3 || g_a3c == 4) return;
  m->item_y = kTop - (kStep + kStep);  // DAT_8040945C - 2 DAT_80408A84
  const char* text = g_a3c == 2   ? "There is not enough free space on the Memory Card in Slot A."
                     : g_a3c == 1 ? "No Memory Card found in Slot A."
                     : g_a3c == 5 ? "Wrong device in Slot A. Please insert a Memory Card."
                     : g_a3c == 6 ? "The Memory Card in Slot A is damaged and cannot be used."
                                  : nullptr;
  // Red, at most 2 lines, from DAT_8040AF1C (0.8, 80078D08's DAT_80409458).
  if (text) GameTextDrawLines(0.0f, 0.8f, 1.0f, 0.5f, 0.5f, 1.5f, text, 0, 0xFF, 0x00, 0x00, 2, alpha());
  char need[132];
  std::snprintf(need, sizeof need, "%s requires 1 file and %i blocks to save.", "Game", g_save.file_blocks);  // (PTR_80408A68)
  message(0.25f, 1.5f, need, 3);
  message(-0.3f, 1.5f, "Do you want to start the game?", 3);
  MenuItem(m, kRetry, alpha());
  MenuItem(m, "Continue without Saving", alpha());
  if (g_a3c == 2) MenuItem(m, "Manage Memory Card", alpha());
}

void BootCardUpdate(MenuRecord* m) {  // 80078B5C
  const int s = g_a3c;
  m->old = s;  // (+0x3C)
  bool choices = s == 1 || s == 2 || s == 5 || s == 6;
  if (s == 0 && g_card.done == 1) {
    if (g_card.card == 1) g_a3c = 5;
    else if (g_card.card == 3) g_a3c = 6;
    else if (g_card.card != 2) g_a3c = g_card.done;  // (1: no card)
    else if (!g_card.formatted) MenuSet(0x3EE, 1);
    else if (g_card.corrupt) MenuSet(0x3FD, -1);
    else if (g_card.free_blocks < g_save.file_blocks && !g_card.file) g_a3c = g_card.card;  // (2: no room)
    else g_a3c = 3;
  }
  if (choices) {
    if (g_a3c == 1 || g_a3c == 2) m->max_y = std::int16_t(g_a3c);
    if (m->select) {
      m->sound = -1;  // DAT_80408A44
      if (m->y == 0) {  // Retry
        g_a3c = 0;
        g_save.card_changed = 0;  // DAT_80408C4C
      } else if (m->y == 1) {  // Continue without Saving
        g_a3c = 3;
      } else if (m->y == 2 && g_a3c == 2) {  // Manage Memory Card
        g_a3c = 4;
        NuResetToMenu();  // 800385A4: the screen and sound fade, then the console's menu (the port: the run ends)
      }
    }
  }
  if (g_a3c == 3) MenuPop();  // 80076034
  else if (g_a3c != m->old) m->since_move = 0.0f;  // (+4 = DAT_8019B934)
}

// --- 1002 no card (Save Game) / 1003 no room (part 513) ---
// Save Game's enter (80076CF0) opens them: 1002 when Slot A holds no usable card, 1003 when the card has no save file
// and fewer free blocks than the file needs. Both: Retry (back to Save Game, which runs its checks again) or Continue
// without Saving (1016, the abort, cursor on its second item); back = the same as Continue.

namespace {
void need_line(float y) {  // FUN_801541B4(PTR_80408B40, PTR_80408A68 "Game", DAT_80408C50)
  char need[132];
  std::snprintf(need, sizeof need, "%s requires 1 file and %i blocks to save.", "Game", g_save.file_blocks);
  message(y, 1.5f, need, 3);
}
}  // namespace

void SaveNoCardDraw(MenuRecord* m) {  // 80077340 (DAT_8019B83C.. : x 0, y 0.3 / -0.3, z 1, scale 0.5, width 1.5)
  const char* text = g_card.card == 1   ? "Wrong device in Slot A. Please insert a Memory Card."
                     : g_card.card == 3 ? "The Memory Card in Slot A is damaged and cannot be used."
                                        : "No Memory Card found in Slot A.";
  message(0.3f, 1.5f, text, 2);
  need_line(-0.3f);
  m->item_y = kTop - kStep;
  MenuItem(m, kRetry, alpha());
  MenuItem(m, "Continue without Saving", alpha());
}

void SaveNoCardUpdate(MenuRecord* m) {  // 80079A30
  if (m->back) {
    MenuPopQuiet();  // 80076194
    MenuSet(0x3F8, 1);
  }
  if (m->select) {
    if (m->cur_y == m->max_y) {
      MenuPopQuiet();
      MenuSet(0x3F8, 1);
    }
    if (m->select && m->cur_y == 0) MenuPop();  // 80076034
  }
}

void SaveNoRoomDraw(MenuRecord* m) {  // 80077480 (DAT_8019B84C..: the same placement)
  message(0.3f, 1.5f, "There is not enough free space on the Memory Card in Slot A.", 2);
  need_line(-0.3f);
  m->item_y = kTop - kStep;
  MenuItem(m, kRetry, alpha());
  MenuItem(m, "Continue without Saving", alpha());
}

void SaveNoRoomUpdate(MenuRecord* m) {  // 80079B58
  if (m->back) {
    MenuPopQuiet();
    MenuSet(0x3F8, 1);
  }
  if (m->select) {
    if (m->cur_y == 0) {
      MenuPop();
    } else if (m->cur_y == 1) {
      MenuPopQuiet();
      MenuSet(0x3F8, 1);
    }
  }
}

// --- 1004 no card ---

void NoCardDraw(MenuRecord* m) {  // 8007922C
  const char* text = g_card.card == 1   ? "Wrong device in Slot A. Please insert a Memory Card."
                     : g_card.card == 3 ? "The Memory Card in Slot A is damaged and cannot be used."
                                        : "No Memory Card found in Slot A.";
  message(0.3f, 1.5f, text, 2);
  m->item_y = kTop - kStep;
  MenuItem(m, kRetry, alpha());
  MenuItem(m, kCancel, alpha());
}

void NoCardUpdate(MenuRecord* m) {  // 80079AC4
  if (m->back) {
    MenuPopQuiet();
    MenuSet(0x3F9, 1);
  }
  if (m->select) {
    if (m->cur_y == m->max_y) {
      MenuPopQuiet();
      MenuSet(0x3F9, 1);
    }
    if (m->select && m->cur_y == 0) MenuPop();
  }
}

// --- 1005 no save data ---

void NoSaveDraw(MenuRecord* m) {  // 80079304
  message(0.0f, 1.5f, "No Save data present on the Memory Card inserted in Slot A", -1);
  m->item_y = kTop - kStep;
  MenuItem(m, kRetry, alpha());
  m->item_y = kTop;
  MenuItem(m, kCancel, alpha());
}

void NoSaveUpdate(MenuRecord* m) {  // 80079BDC
  if (m->select) {
    m->sound = -1;  // DAT_80408A44
    if (m->cur_y == 0) {
      MenuPop();
    } else {
      MenuPopQuiet();
      MenuPop();
    }
  }
  if (m->back) {
    MenuPopQuiet();
    MenuPop();
  }
}

// --- 1006 unformatted card ---

void CorruptCardDraw(MenuRecord* m) {  // 80077AD4
  message(0.0f, 1.5f, "The Memory Card in Slot A is corrupted and needs to be Formatted.", 2);
  message(-0.3f, 1.2f, "Do you want to Format?", 2);
  m->item_y = kTop - (kStep + kStep);
  MenuItem(m, kYes, alpha());
  MenuItem(m, kRetry, alpha());
  MenuItem(m, MenuBelow() == 0x3F4 ? kCancel : "Continue without Saving", alpha());
}

void CorruptCardUpdate(MenuRecord* m) {  // 80078658
  bool leave = false;
  if (m->select) {
    m->sound = -1;  // DAT_80408A44
    if (m->cur_y == 0) {
      if (!g_save.card_changed) {
        if (g_card.card != 2) {
          MenuPop();
        } else {
          MenuPopQuiet();
          MenuSet(0x3FE, 1);
        }
      } else if (MenuBelow() == 0x3FA) {
        MenuPop();
      } else {
        MenuPopQuiet();
        MenuSet(0x3FF, -1);
      }
      return;
    }
    if (m->cur_y == 1) {
      MenuPop();
      return;
    }
    leave = true;
  } else if (m->back) {
    leave = true;
  }
  if (!leave) return;
  const int below = MenuBelow();
  if (below == 1000) {
    MenuPopQuiet();
    MenuSet(0x3F8, 1);
  } else if (below == 0x3FA) {
    g_a3c = 3;
    MenuPop();
  } else {
    MenuPopQuiet();
    MenuSet(0x3F9, 1);
  }
}

// --- 1007 formatting ---

void FormattingDraw(MenuRecord*) {  // 800775B4
  ApiSave& s = g_save;
  if (s.formatting || s.format || s.t_format > 0.0f) {
    s.format_shown = 0;
    line(0.0f, "Formatting...");
    message(-0.3f, 1.5f, kDoNotTouch, 3);
    return;
  }
  if (!s.format_shown) {
    s.format_shown = 1;
    MenuFadeRestart();
  }
  line(0.0f, s.format_failed ? "Failed to Format" : "Formatting complete");
}

void FormattingUpdate(MenuRecord*) {  // 80079E28
  ApiSave& s = g_save;
  if (s.format || s.formatting || s.t_format > 0.0f) s.t_format2 = 1.5f;
  if (s.format && g_card.changed) {
    s.format = 0;
    MenuPop();
  }
  if (s.t_format2 <= 0.0f) MenuPop();
}

// --- 1015 deleting ---

void DeletingDraw(MenuRecord*) {  // 80077770
  title(kDeleteGame);
  ApiSave& s = g_save;
  if (!s.del && !s.deleting && s.t_delete <= 0.0f) {
    if (!s.del_shown) {
      s.del_shown = 1;
      MenuFadeRestart();
    }
    line(0.0f, "Delete complete");
    return;
  }
  s.del_shown = 0;
  line(0.0f, "Deleting...");
  message(-0.3f, 1.5f, kDoNotTouch, 3);
}

void DeletingUpdate(MenuRecord*) {  // 8007890C
  ApiSave& s = g_save;
  if (s.del || s.t_delete > 0.0f) s.t_delete2 = 1.5f;
  if (s.del && g_card.changed) {
    s.del = 0;
    MenuPopQuiet();
    load_checks(MenuTop());  // (800790C8's checks on the menu below, inlined)
  }
  if (s.t_delete2 <= 0.0f) MenuPop();
}

// --- 1016 / 1017 abort? ---

void AbortSaveDraw(MenuRecord* m) {  // 8007975C
  title(kSaveGame);
  line(-0.3f, "Do you want to abort the save?");
  m->item_y = -0.5f - m->half_h;
  MenuItem(m, kYes, alpha());
  MenuItem(m, kNo, alpha());
}

void AbortSaveUpdate(MenuRecord* m) {  // 8007A388
  if (!m->select) {
    if (!m->back) return;
  } else if (m->cur_y == 0) {
    MenuPopQuiet();
  }
  MenuPop();
  m->sound = -1;  // DAT_80408A44
}

void AbortLoadDraw(MenuRecord* m) {  // 80079824
  title(kLoadGame);
  line(-0.3f, "Do you want to abort the load?");
  m->item_y = -0.5f - m->half_h;
  MenuItem(m, kYes, alpha());
  MenuItem(m, kNo, alpha());
}

void AbortLoadUpdate(MenuRecord* m) {  // 8007A3E8
  if (!m->select) {
    if (!m->back) return;
  } else if (m->cur_y == 0) {
    MenuPopQuiet();
  }
  MenuPop();
  m->sound = -1;  // DAT_80408A44
}

// --- 1021 corrupt save file ---

void CorruptFileDraw(MenuRecord* m) {  // 800794E8
  char text[128];
  std::snprintf(text, sizeof text,
                "The %s file on Memory Card in Slot A is corrupted. This file needs to be deleted.", "Game");
  message(0.0f, 1.3f, text, 3);
  m->item_y = kTop - (kStep + kStep);
  MenuItem(m, kRetry, alpha());
  MenuItem(m, "Delete file", alpha());
  MenuItem(m, kCancel, alpha());
}

void CorruptFileUpdate(MenuRecord* m) {  // 800787B4
  bool leave = false;
  if (m->select) {
    m->sound = -1;  // DAT_80408A44
    if (m->cur_y == 0) {
      MenuPop();
      return;
    }
    if (m->cur_y == 1) {
      if (!g_save.card_changed) {
        if (g_card.card != 2) {
          MenuPop();
        } else {
          g_save.deleting = 0;
          g_save.del = 1;
          MenuPopQuiet();
          MenuSet(0x3F7, 0);
        }
      } else if (MenuBelow() == 0x3FA) {
        MenuPop();
      } else {
        MenuPopQuiet();
        MenuSet(0x3FF, -1);
      }
      return;
    }
    leave = true;
  } else if (m->back) {
    leave = true;
  }
  if (!leave) return;
  MenuPopQuiet();
  if (MenuCurrent() == 1000) {
    MenuSet(0x3F8, 1);
  } else if (MenuBelow() == 0x3FA) {
    g_a3c = 3;
    MenuPop();
  } else {
    MenuPop();
  }
}

// --- 1022 format warning ---

void FormatWarnDraw(MenuRecord* m) {  // 80079434
  message(0.0f, 1.5f, "Formatting the Memory Card will erase all previously saved data. Continue?", 3);
  m->item_y = kTop - kStep;
  MenuItem(m, kYes, alpha());
  MenuItem(m, kNo, alpha());
}

void FormatWarnUpdate(MenuRecord* m) {  // 80079C48
  bool no = false;
  if (m->select) {
    m->sound = -1;  // DAT_80408A44
    if (m->cur_y != 1) {
      if (!g_save.card_changed) {
        if (g_card.card != 2) {
          MenuPop();
        } else {
          g_save.formatting = 0;
          g_save.format = 1;
          g_save.format_failed = 0;
          MenuPopQuiet();
          MenuSet(0x3EF, 0);
        }
      } else if (MenuBelow() == 0x3FA) {
        MenuPop();
      } else {
        MenuPopQuiet();
        MenuSet(0x3FF, -1);
      }
      return;
    }
    no = true;
  } else if (m->back) {
    no = true;
  }
  if (no) {
    MenuPopQuiet();
    MenuSet(0x3EE, 1);
  }
}

// --- 1023 card changed ---

void CardChangedEnter(MenuRecord*) { g_save.t_changed = 1.5f; }  // 80079188

void CardChangedDraw(MenuRecord*) {  // 800793C0
  message(0.0f, 1.5f, "The Memory Card in Slot A has been changed.", 2);
}

void CardChangedUpdate(MenuRecord*) {  // 80079F68
  if (g_save.t_changed <= 0.0f) MenuPop();
}

}  // namespace lsw
