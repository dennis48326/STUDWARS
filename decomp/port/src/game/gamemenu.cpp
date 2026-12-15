// See gamemenu.hpp.
#include "game/credits.hpp"
#include "game/frame_end.hpp"
#include "game/gamemenu.hpp"
#include "game/creature.hpp"
#include "game/sfx.hpp"
#include "game/freeplay_menu.hpp"
#include "game/level_doors.hpp"
#include "game/status.hpp"
#include "game/shop.hpp"

#include "game/apisave.hpp"
#include "game/cardmenus.hpp"
#include "game/frontend.hpp"
#include "game/gamepad.hpp"
#include "game/gametext.hpp"
#include "game/level.hpp"
#include "game/main.hpp"
#include "game/options.hpp"
#include "lsw/port.hpp"

#include <cstdint>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace lsw {

int g_menu_alpha = 0;  // DAT_80408A54
int g_menu_reset = 0;  // DAT_80408A30
int g_pause = 0;          // DAT_8040912C
int g_pause_player = -1;  // DAT_80408F98

namespace {

using MenuFn = void (*)(MenuRecord*);

constexpr bool kAttract = false;      // DAT_80408FE0 (the attract demo: set only by a boot path not taken)
constexpr bool kLegoOptions = false;  // DAT_804090F0 ("LEGO Options": 0 in .sdata, no writer)

// 800B2588: the pause menu (menu 2): 803DF890 (text 706), 803DF8A8 (712, Options), 803DF7E4 (663) unless the attract
// demo, then 803DFA54 (819) with both players in, else 803DF8B8 (716) in area 0x15 (DAT_804093C8), else 803DEE64
// (55; 803DF89C (709) in the attract demo); "LEGO Options" with DAT_804090F0 and no attract demo. Alpha DAT_80408A54.
void PauseDraw(MenuRecord* m) {
  const unsigned a = unsigned(g_menu_alpha) & 0xFF;
  MenuItem(m, GameText(706), a);
  MenuItem(m, GameText(712), a);
  if (!kAttract) MenuItem(m, GameText(663), a);
  const LevelWorld* w = CurrentWorld();
  int id = 819;
  if (!CreatureBothPlayersIn()) {
    id = 716;
    if (!w || w->area != 0x15) id = kAttract ? 709 : 55;
  }
  MenuItem(m, GameText(id), a);
  if (kLegoOptions && !kAttract) MenuItem(m, "LEGO Options", a);
}

// 800B26BC (menu 3's and, through 800B3414, menu 6's draw): the record's +0x9C moves down half a step (DAT_80408A84
// x 0.5), the title (into 803E04F0) drawn 1.5 steps above it at +0x98, z 1, scale 0.5, colour (0xFF, 0xBF, 0): 803DEE68
// (text 56; 803DF8A0 (710) in the attract demo), else by the menu's table id (when not 1): 3 -> 803DF898 (708), any
// other in area 0x15 (DAT_804093C8) -> 803DF8A4 (711); then the items 803DF8BC (717) and 803DF8CC (721).
void ConfirmDraw(MenuRecord* m) {
  int title = kAttract ? 710 : 56;
  const int id = MenuCurrent();
  const LevelWorld* w = CurrentWorld();
  if (id != -1 && id != 1) {
    if (id == 3) title = 708;
    else if (w && w->area == 0x15) title = 711;
  }
  const unsigned a = unsigned(g_menu_alpha) & 0xFF;
  m->item_y += -0.10664f * 0.5f;  // DAT_80408A84 x DAT_801A0364
  GameTextDraw(m->item_x, m->item_y - -0.10664f * 1.5f, 1.0f, 0.5f, 0.5f, GameText(title), 0, 0xFF, 0xBF, 0, a);
  MenuItem(m, GameText(717), a);
  MenuItem(m, GameText(721), a);
}

// 800B1318 (menu 6, the pause's quit): select on item 0 (Yes, "MenuSelect"):
// - both players in: the pause's player drops out and the pause closes (CreaturePauseQuitDropOut);
// - else: DAT_8040AFF8 / AFF0 = 1 when AFF8 was 0 (the background preload given up: 800CC0F8, not ported), 800CC2FC
//   (the door travel cleared: the door name, DAT_804093D8 0, the sock DAT_804093DC -1), the next level the titles (0x7C)
//   from area 0x15 or in the attract demo, else the map (0x7B), and DAT_804090E0 = 1 (the area restarted).
// Select on item 1 (No) or back: 80076034 (back to the pause), "MenuBack". The sound goes to +0x50.
void QuitUpdate(MenuRecord* m) {
  const char* snd;
  if (m->select && m->y == 0) {
    if (CreatureBothPlayersIn()) {
      CreaturePauseQuitDropOut(g_pause_player);
    } else {
      LevelDoorTravel& t = LevelDoorTravelEdit();  // 800CC2FC
      t.door[0] = 0;
      t.arrived = false;
      t.sock = -1;
      const LevelWorld* w = CurrentWorld();
      GameSetNextLevel(kAttract || (w && w->area == 0x15) ? kLevelTitles : kLevelMap);  // DAT_804093B0
      GameRestartSet();  // DAT_804090E0 = 1
      static const bool trace = std::getenv("LSW_TRACE_PAUSE") != nullptr;  // (not in the original)
      if (trace) std::fprintf(stderr, "[pause] quit to level %d\n", GameNextLevel());
    }
    snd = "MenuSelect";
  } else if (m->select || m->back) {
    MenuPop();  // 80076034
    snd = "MenuBack";
  } else {
    return;
  }
  m->sound = SfxFind(snd);
}

// 800B0C70 (menu 5, the extras): +0x9C = -(+0xA8 x DAT_804090E4 (0.8, no writer)), +0x94 = 0.8; then the ten extras
// "%s: %s" (801A0134) of the name (801D5994 + k x 16 +0) and, owned (803E0498 bit k), On / Off (803DF8D0 722 /
// 803DF8D4 723) at the full alpha (DAT_801A013C), else Locked (803DEE70, 58) at half (DAT_801A0140); each item at
// the +0x94 scale (DAT_80408A98).
void ExtrasDraw(MenuRecord* m) {
  constexpr float kE4 = 0.8f;  // DAT_804090E4
  m->item_y = -(m->half_h * kE4);
  m->u94 = kE4;
  static char line[256];  // 803E04F0
  auto text = [](int id) { const char* t = GameText(id); return t ? t : ""; };
  for (int k = 0; k < 10; ++k) {
    const char* state;
    float f = 0.5f;
    if (!ExtraOwned(k)) state = text(58);
    else state = text(ExtraOn(k) ? 722 : 723), f = 1.0f;
    std::snprintf(line, sizeof line, "%s: %s", text(ExtraText(k)), state);  // FUN_801541B4
    MenuItemScale(m->u94);
    MenuItem(m, line, unsigned(int(float(g_menu_alpha) * f)) & 0xFF);
  }
}

// 800B0B64 (menu 5): select on an owned extra (803E0498 bit +0x34) flips its on byte (801D5996 + k x 16),
// "MenuSelect" (8006DCD4); turned on, one of the blasters (7..9) turns the other two off. Not owned: "MenuNoEntry".
// Back: 80076034 and "MenuBack" into +0x50.
void ExtrasUpdate(MenuRecord* m) {
  if (!m->select) {
    if (m->back) {
      MenuPop();  // 80076034
      m->sound = SfxFind("MenuBack");
    }
    return;
  }
  const int k = m->y;
  if (!ExtraOwned(k)) {
    SfxPlayName("MenuNoEntry", nullptr);
    return;
  }
  ExtraSet(k, !ExtraOn(k));
  SfxPlayName("MenuSelect", nullptr);
  if (ExtraOn(k) && 6 < k && k < 10)
    for (int j = 7; j < 10; ++j)
      if (j != k) ExtraSet(j, false);
  static const bool trace = std::getenv("LSW_TRACE_PAUSE") != nullptr;  // (not in the original)
  if (trace) std::fprintf(stderr, "[pause] extra %d %s\n", k, ExtraOn(k) ? "on" : "off");
}

// 800B2414: on select (+0x68), "MenuSelect" (8006B244) into +0x50, then by the item (+0x34): 0 resume (800A1C18);
// 1 menu 4 (options); 2 menu 5 (not in the attract demo); the next (2 in the attract demo, else 3): with both players
// in 800D1840(DAT_80408F98, 1) (that player drops out, the pause closed) and +0xF28 0x20 cleared on all eight, else
// menu 6 with the cursor on 1; the one after with DAT_804090F0 and no attract demo: menu 7.
void PauseUpdate(MenuRecord* m) {
  if (!m->select) return;
  m->sound = SfxFind("MenuSelect");
  const int item = m->y;
  if (item == 0) {
    PauseClose();  // 800A1C18
    return;
  }
  int k = 2;
  if (item == 1) {
    MenuSet(4, -1);
    return;
  }
  if (!kAttract && (k = 3, item == 2)) {
    MenuSet(5, -1);
    return;
  }
  if (item != k) {
    if (kLegoOptions && !kAttract && item == k + 1) MenuSet(7, -1);
    return;
  }
  if (CreatureBothPlayersIn()) {
    CreatureDropOutMenu(g_pause_player);  // 800D1840(DAT_80408F98, 1)
    for (Creature* p : g_players)
      if (p) p->f28 &= ~0x20u;
    return;
  }
  MenuSet(6, 1);
}

struct MenuEntry {
  int id;
  MenuFn enter, draw, update, exit;  // +0x04 .. +0x10 (null = none, or not ported)
  std::uint32_t addr[4];             // the original functions (for the unported-function log)
  std::int16_t save_x, save_y;       // +0x14 / +0x16
  std::uint8_t wrap;                 // +0x18
  bool ported;
};

// 801BB52C (the library's, ids 1000..1023) + 801D576C (the game's, appended by apimenu_80078D08 from
// 800B4..: 28 entries; the ones after id 11 that matter are 22..27). Only menu 1 (the title front end) is
// ported, with menu 4 (options) and the library's memory card / load menus (cardmenus.cpp); the others keep
// their addresses for the log.
MenuEntry g_table[] = {
    {1000, SaveEnter, SaveDraw, SaveUpdate, nullptr, {0x80076CF0, 0x80079198, 0x800798EC, 0}, -1, 0, 0, true},
    {1001, nullptr, nullptr, nullptr, nullptr, {0, 0x80077274, 0x800799F0, 0}, -1, 0, 0, false},
    {1002, nullptr, SaveNoCardDraw, SaveNoCardUpdate, nullptr, {0, 0x80077340, 0x80079A30, 0}, -1, 0, 0, true},
    {1004, nullptr, NoCardDraw, NoCardUpdate, nullptr, {0, 0x8007922C, 0x80079AC4, 0}, -1, 0, 0, true},
    {1003, nullptr, SaveNoRoomDraw, SaveNoRoomUpdate, nullptr, {0, 0x80077480, 0x80079B58, 0}, -1, 0, 0, true},
    {1005, nullptr, NoSaveDraw, NoSaveUpdate, nullptr, {0, 0x80079304, 0x80079BDC, 0}, -1, 0, 0, true},
    {1006, nullptr, CorruptCardDraw, CorruptCardUpdate, nullptr, {0, 0x80077AD4, 0x80078658, 0}, -1, 0, 0, true},
    {1007, nullptr, FormattingDraw, FormattingUpdate, nullptr, {0, 0x800775B4, 0x80079E28, 0}, -1, 0, 0, true},
    {1008, ConfirmSaveEnter, ConfirmSaveDraw, ConfirmSaveUpdate, nullptr, {0x8007907C, 0x80077D54, 0x80079FA0, 0}, -1, 0, 0, true},
    {1009, nullptr, SavingDraw, SavingUpdate, nullptr, {0, 0x80077E9C, 0x8007A044, 0}, -1, 0, 0, true},
    {1010, nullptr, nullptr, nullptr, nullptr, {0x800790A4, 0x800795C0, 0x8007A138, 0}, -1, 0, 0, false},
    {1011, nullptr, nullptr, nullptr, nullptr, {0x800790B8, 0x800780C0, 0x8007A18C, 0}, -1, 0, 0, false},
    {1012, LoadEnter, LoadDraw, LoadUpdate, nullptr, {0x800790C8, 0x80079604, 0x80078A44, 0}, -1, 0, 0, true},
    {1013, nullptr, ConfirmLoadDraw, ConfirmLoadUpdate, nullptr, {0, 0x80079698, 0x8007A1E0, 0}, -1, 0, 0, true},
    {1014, nullptr, LoadingDraw, LoadingUpdate, nullptr, {0, 0x8007818C, 0x8007A288, 0}, -1, 0, 0, true},
    {1015, nullptr, DeletingDraw, DeletingUpdate, nullptr, {0, 0x80077770, 0x8007890C, 0}, -1, 0, 0, true},
    {1016, nullptr, AbortSaveDraw, AbortSaveUpdate, nullptr, {0, 0x8007975C, 0x8007A388, 0}, -1, 0, 0, true},
    {1017, nullptr, AbortLoadDraw, AbortLoadUpdate, nullptr, {0, 0x80079824, 0x8007A3E8, 0}, -1, 0, 0, true},
    {1018, BootCardEnter, BootCardDraw, BootCardUpdate, nullptr, {0x8007917C, 0x800783B8, 0x80078B5C, 0}, -1, 0, 0, true},
    {1019, nullptr, CreateFileDraw, CreateFileUpdate, nullptr, {0, 0x80077C34, 0x80079D48, 0}, -1, 0, 0, true},
    {1020, nullptr, CreatingDraw, CreatingUpdate, nullptr, {0, 0x800778F0, 0x80079EBC, 0}, -1, 0, 0, true},
    {1021, nullptr, CorruptFileDraw, CorruptFileUpdate, nullptr, {0, 0x800794E8, 0x800787B4, 0}, -1, 0, 0, true},
    {1022, nullptr, FormatWarnDraw, FormatWarnUpdate, nullptr, {0, 0x80079434, 0x80079C48, 0}, -1, 0, 0, true},
    {1023, CardChangedEnter, CardChangedDraw, CardChangedUpdate, nullptr, {0x80079188, 0x800793C0, 0x80079F68, 0}, -1, 0, 0, true},
    {0, nullptr, nullptr, nullptr, nullptr, {0, 0x800B3378, 0x800B326C, 0}, -1, 0, 0, false},
    {1, nullptr, FrontEndDraw, FrontEndUpdate, nullptr, {0, 0x800B11B4, 0x800B0DB8, 0}, -1, 0, 0, true},
    {2, nullptr, PauseDraw, PauseUpdate, nullptr, {0, 0x800B2588, 0x800B2414, 0}, -1, 0, 0, true},  // the pause
    {3, nullptr, nullptr, nullptr, nullptr, {0, 0x800B26BC, 0x800B30A0, 0}, -1, 0, 0, false},
    {4, OptionsEnter, OptionsDraw, OptionsUpdate, OptionsExit, {0x800B2F60, 0x800B08D8, 0x800B05CC, 0x800B2FB8}, 0, 0, 0, true},
    {5, nullptr, ExtrasDraw, ExtrasUpdate, nullptr, {0, 0x800B0C70, 0x800B0B64, 0}, 0, 0, 0, true},  // the extras
    {6, nullptr, ConfirmDraw, QuitUpdate, nullptr, {0, 0x800B3414, 0x800B1318, 0}, -1, 0, 0, true},  // the pause's quit
    {7, nullptr, nullptr, nullptr, nullptr, {0, 0x800B178C, 0x800B14B8, 0}, 0, 0, 1, false},
    {8, nullptr, nullptr, nullptr, nullptr, {0, 0x800B280C, 0x800B3190, 0}, -1, 0, 1, false},
    {9, nullptr, nullptr, nullptr, nullptr, {0x800B2FD8, 0x800B1CA4, 0x800B1B74, 0}, -1, 0, 0, false},
    {10, nullptr, nullptr, nullptr, nullptr, {0, 0x800B34A4, 0x800B320C, 0}, 0, 0, 1, false},
    {11, nullptr, nullptr, nullptr, nullptr, {0, 0x800B3434, 0x800B3134, 0}, -1, 0, 0, false},
    {22, nullptr, ShopMenuDraw, ShopMenuUpdate, nullptr, {0, 0x800B359C, 0x800B299C, 0}, -1, 0, 0, true},
    {23, nullptr, ControlMenuDraw, ControlMenuUpdate, nullptr, {0, 0x800B2ADC, 0x800B3648, 0}, -1, 0, 0, true},  // the hub's control room
    {24, ChapterMenuEnter, ChapterMenuDraw, ChapterMenuUpdate, nullptr, {0x800B3668, 0x800B36A8, 0x800B3688, 0}, -1, 0, 0, true},
    {25, nullptr, FreePlayMenuDraw, FreePlayMenuUpdate, nullptr, {0x800B36C8, 0x800B36EC, 0x800B36CC, 0}, -1, 0, 0, true},  // (enter 800B36C8: empty)
    {26, nullptr, CreditsDraw, CreditsUpdate, nullptr, {0, 0x800B370C, 0x800B2BB4, 0}, -1, 0, 0, true},  // the credits
    {27, nullptr, StatusDraw, StatusUpdate, nullptr, {0, 0x800B3754, 0x800B3734, 0}, -1, 0, 0, true},  // the status screen (801D594C)
};
constexpr int kEntries = int(sizeof g_table / sizeof g_table[0]);

MenuRecord g_stack[10];  // 803D906C
int g_depth = 0;         // DAT_80408A24
float g_fade = 0.0f;     // DAT_80408A50
constexpr int kFadeIn = 1;  // DAT_80408A58 (apimenu_80078D08's last argument: 1)
float g_a80 = 0.0f;      // DAT_80408A80
int g_return = 0;        // DAT_80408A34
std::uint32_t g_latch[4] = {};  // DAT_80408A70..7C (held directions to ignore until released)
// 800769B4's per-item globals: DAT_80408A98 scale, A94 x scale, A9C override colour (8040AF14..16).
float g_item_scale = 1.0f, g_item_xscale = 1.0f;
int g_item_override = 0;
std::uint8_t g_override_rgb[3] = {};
// DAT_8040AF10 = fmod(803E839C, 0.2) < 0.1 (the selected item's flash); 803E839C = time mod 1 (800B3980).
float g_flash_clock = 0.0f;  // DAT_803E839C

MenuRecord& top() { return g_stack[g_depth]; }

char g_title[256] = {};                        // DAT_803D992C
unsigned g_title_rgb[3] = {0x00, 0x7F, 0xFF};  // DAT_8040A618 / 61C / 620



// 800762B0: one frame of the current menu with the given buttons.
int menu_update(float dt, std::uint32_t held, std::uint32_t pressed, std::uint32_t sheld, std::uint32_t spressed,
                std::uint32_t sel_mask, std::uint32_t back_mask, std::uint32_t start_mask, std::uint32_t z_mask) {
  MenuRecord& m = top();
  g_return = 0;
  if (!kFadeIn) g_fade = 1.0f;
  else if (g_fade < 1.0f && (g_fade += dt + dt) > 1.0f) g_fade = 1.0f;
  g_menu_alpha = int(std::sin(float(int(g_fade * 16384.0f) & 0xFFFF) * (6.28318530718f / 65536.0f)) * 128.0f);
  if (g_a80 > 0.0f) g_a80 -= dt;
  if (m.slot == -1) return 0;
  int sound = -1;
  if (!(held & 0xF)) held |= sheld;
  if (!(pressed & 0xF)) pressed |= spressed;
  std::uint32_t up = pressed & 1, down = pressed & 2, left = pressed & 4, right = pressed & 8;
  std::uint32_t hup = held & 1, hdown = held & 2, hleft = held & 4, hright = held & 8;
  std::uint32_t* hs[4] = {&hup, &hdown, &hleft, &hright};
  for (int i = 0; i < 4; ++i)
    if (g_latch[i]) {
      if (!*hs[i]) g_latch[i] = 0;
      else *hs[i] = 0;
    }
  std::uint32_t select = pressed & sel_mask, back = pressed & back_mask, start = pressed & start_mask;
  std::uint32_t zb = pressed & z_mask, b100 = pressed & 0x100, b400 = pressed & 0x400;
  if (m.since_move == 0.0f) select = back = 0;
  if (up && down) up = down = 0;
  if (left && right) left = right = 0;
  if (hup && hdown) hup = hdown = 0;
  if (hleft && hright) hleft = hright = 0;
  if (b100 && b400) b100 = b400 = 0;
  std::uint32_t mup = up, mdown = down;  // (uVar17 / uVar11: cleared while +0xC8 is set)
  if (m.shadow) mup = mdown = 0, start = select = back = 0;
  // Held-direction repeat: 0.5 s, then every 0.1 s (DAT_8019B100 / B0FC).
  std::uint32_t* fire[4] = {&mup, &mdown, &left, &right};
  for (int i = 0; i < 4; ++i) {
    if (!*hs[i]) {
      m.repeat[i] = 0.5f;
    } else if (m.repeat[i] > 0.0f && (m.repeat[i] -= dt) <= 0.0f) {
      *fire[i] = 1;
      m.repeat[i] = 0.1f;
    }
  }
  const int min_y = m.min_y, max_y = m.max_y, max_x = m.max_x, min_x = m.min_x;
  int old = m.cur_y;
  const MenuEntry& e = g_table[m.slot];
  bool skip_x = false;
  if (m.fade_t < m.fade_end) {  // a fade to the next menu: no input
    select = back = 0;
    m.fade_t += dt;
    if (m.fade_end <= m.fade_t) {
      m.fade_t = m.fade_end;
      if (m.next_menu != -1) MenuSet(m.next_menu, -1);
    }
    skip_x = true;
  } else {
    bool clamped = false;
    if (old < min_y) m.cur_y = std::int16_t(min_y), clamped = true;
    else if (max_y < old) m.cur_y = std::int16_t(max_y), clamped = true;
    else if (!e.wrap) {
      if (mdown && old < max_y) ++m.cur_y;
      else if (mup && min_y < m.cur_y) --m.cur_y;
    } else if (mdown) {
      if (++m.cur_y > max_y) m.cur_y = std::int16_t(min_y);
    } else if (mup) {
      if (--m.cur_y < min_y) m.cur_y = std::int16_t(max_y);
    }
    if (m.cur_y != old) m.since_move = 0.0f;  // (sound = DAT_80408A40 = -1: 800B203C plays "MenuMove")
    (void)clamped;
    if (m.cur_y == m.max_y && m.cur_y > 0) skip_x = true;
  }
  if (!skip_x) {
    if (m.cur_x < m.min_x || m.max_x < m.cur_x) m.cur_x = m.cur_x < m.min_x ? m.min_x : m.max_x;
    old = m.cur_x;
    if (right && m.cur_x < m.max_x) ++m.cur_x;
    else if (left && m.min_x < m.cur_x) --m.cur_x;
    if (m.cur_x != old) m.since_move = 0.0f;
  }
  m.time += dt;
  m.since_move += dt;
  m.y = m.cur_y, m.x = m.cur_x, m.old = old;
  m.held = held, m.pressed = pressed;
  m.count_x = max_x - min_x + 1, m.count_y = max_y - min_y + 1;
  m.sound = sound;
  m.up = up, m.down = down, m.left = left, m.right = right;
  m.select = select, m.back = back;
  m.rep_up = hup, m.rep_down = hdown, m.rep_left = hleft, m.rep_right = hright;
  m.start = start, m.z = zb, m.b100 = b100, m.b400 = b400;
  if (e.update) e.update(&m);
  else if (e.addr[2]) stub_hit(e.addr[2], "menu update");
  if (m.sound != -1) {
    SfxPlayId(m.sound, nullptr);  // 8006DE5C(+0x50, 0)
    m.sound = -1;
  }
  return g_return;
}

}  // namespace

void MenuClearTop() { top().slot = -1; }

void MenuSet(int id, int cursor) {  // 80075D00
  int slot = -1;
  for (int i = 0; i < kEntries; ++i)
    if (g_table[i].id == id) {
      slot = i;
      break;
    }
  if (slot != -1 && !g_table[slot].ported) {
    // STAND-IN: a menu whose code is not ported would show nothing and could not be left; it is refused. None can
    // be opened (parts 505 / 513 / 532): 0 and 3 sit behind flags that never leave 0, 7-11 behind "LEGO Options"
    // (DAT_804090F0: no store in main.dol), 1001 has no opener, 1010 needs an autosave slot (DAT_80408234: -1, both
    // stores -1), 1011 needs DAT_80408BF0 = 1, set only when DAT_8040823C != 0, which has no store.
    static bool told[64] = {};  // (once per menu: a caller may retry every frame)
    if (!told[id & 63] && (told[id & 63] = true))
      std::fprintf(stderr, "[menu] menu %d not ported (draw %08X, update %08X)\n", id, g_table[slot].addr[1],
                 g_table[slot].addr[2]);
    stub_hit(g_table[slot].addr[1] ? g_table[slot].addr[1] : 0x80075D00, "menu (draw / update)");
    if (id != 0) return;
    slot = -1;
  }
  MenuRecord& cur = top();
  cur.c0 = 0;
  const std::int16_t old = cur.slot;
  if (old != -1) {
    if (g_table[old].save_x != -1) g_table[old].save_x = cur.cur_x;
    if (g_table[old].save_y != -1) g_table[old].save_y = cur.cur_y;
  }
  if (slot == -1) {
    top().slot = -1;
  } else {
    if (g_depth + 1 <= 9) ++g_depth;
    MenuRecord& m = top();
    const MenuEntry& e = g_table[slot];
    m.time = 0, m.since_move = 0;
    m.max_y = 0, m.u54 = 0;
    m.prev_slot = std::int8_t(old);
    g_text_counting = 1;
    m.min_x = m.min_y = m.max_x = 0;
    m.item = 0;
    m.bc = 1, m.b8 = 1, m.b4 = 0, m.c4 = 0;
    m.slot = std::int16_t(slot);
    if (e.draw) e.draw(&m);  // counts the items (text drawing is off)
    m.max_y = std::int16_t(m.item - 1);
    g_text_counting = 0;
    m.cur_y = (cursor < m.min_y || m.max_y < cursor) ? 0 : std::int16_t(cursor);
    m.cur_x = 0;
    if (e.enter) e.enter(&m);
    if (e.save_x != -1) m.cur_x = e.save_x;
    if (m.cur_x < m.min_x) m.cur_x = m.min_x;
    else if (m.max_x < m.cur_x) m.cur_x = m.max_x;
    if (cursor < m.min_y || m.max_y < cursor) {
      if (e.save_y != -1) m.cur_y = e.save_y;
      if (m.cur_y < m.min_y) m.cur_y = m.min_y;
      else if (m.max_y < m.cur_y) m.cur_y = m.max_y;
    } else {
      m.cur_y = std::int16_t(cursor);
    }
    m.next_menu = -1;
    m.fade_t = 0, m.time = 0, m.since_move = 0, m.fade_end = 0;
  }
  g_menu_alpha = 0;
  g_fade = 0.0f;
}


int MenuBelow() {  // 800B2F10
  if (g_depth < 2) return -1;
  const int s = g_stack[g_depth - 1].slot;
  return s != -1 ? g_table[s].id : -1;
}

void MenuItemScale(float s) { g_item_scale = s; }

bool MenuFlash() { return std::fmod(g_flash_clock, 0.2f) < 0.1f; }
float MenuFlashClock() { return g_flash_clock; }

void MenuReset() {  // 80078E40
  for (MenuRecord& r : g_stack) r = MenuRecord{};
  g_stack[0].slot = -1;
  g_depth = 0;
}

void MenuPop() {  // 80076034
  if (g_depth == 0) return;
  MenuRecord& m = top();
  if (m.slot != -1) {
    const MenuEntry& e = g_table[m.slot];
    if (e.exit) e.exit(&m);
    if (g_table[m.slot].save_x != -1) g_table[m.slot].save_x = m.cur_x;
    if (g_table[m.slot].save_y != -1) g_table[m.slot].save_y = m.cur_y;
  }
  m.slot = -1;
  m.b8 = 0, m.c0 = 0, m.bc = 1;
  --g_depth;
  MenuRecord& p = top();
  p.c4 = 0, p.b4 = 0, p.b8 = 1, p.bc = 1;
  p.time = 0;
  p.sound = -1;  // (+0x50 = DAT_80408A48)
  if (p.slot != -1 && g_table[p.slot].enter) g_table[p.slot].enter(&p);
  g_menu_alpha = 0;
  g_fade = 0.0f;
}

void MenuPopQuiet() {  // 80076194
  if (g_depth == 0) return;
  MenuRecord& m = top();
  if (m.slot != -1 && g_table[m.slot].exit) g_table[m.slot].exit(&m);
  if (m.slot != -1) {
    if (g_table[m.slot].save_x != -1) g_table[m.slot].save_x = m.cur_x;
    if (g_table[m.slot].save_y != -1) g_table[m.slot].save_y = m.cur_y;
  }
  m.bc = 1;
  m.slot = -1;
  m.b8 = 0, m.c0 = 0;
  --g_depth;
  MenuRecord& p = top();
  p.b8 = 1, p.bc = 1;
  g_fade = 0.0f;  // DAT_8019B0E8
  p.b4 = 0, p.c4 = 0;
  p.time = g_fade;
  p.sound = -1;  // (+0x50 = DAT_80408A48)
  g_menu_alpha = 0;
}

MenuRecord* MenuTop() { return &top(); }

void MenuFadeRestart() {
  g_menu_alpha = 0;
  g_fade = 0.0f;
}

void MenuTitle(const char* text, unsigned r, unsigned g, unsigned b) {
  std::snprintf(g_title, sizeof g_title, "%s", text ? text : "");  // (nustring 80007B6C)
  g_title_rgb[0] = r, g_title_rgb[1] = g, g_title_rgb[2] = b;
}

int MenuCurrent() {  // 800B2ED4
  const int s = top().slot;
  return s != -1 ? g_table[s].id : -1;
}

void MenuInput() {  // 800B203C
  ApiSaveTick();  // 8007AC0C
  const int menu = MenuCurrent();
  MenuRecord& m = top();
  // (A player's pad removed (800A1B50, then 80078FA4): the input skipped; 800A1B50 is false in this build.)
  // The pad: with the pause and its player (DAT_80408F98), that player's; both pads with no world, a menu on the
  // titles, or both players in; else pad 0, or pad 1 when only player 1 is in (by the players' +0x20C 0x1000000).
  // (Not ported: level 0x7D's DAT_8040B02C / B02D, flag-0x4000 levels' DAT_801DCFA8 / A9, menu 0x1A's DAT_8040B02C /
  // B02D, the attract demo's level 0x7E: pad 0 / one pad.)
  const LevelWorld* w = CurrentWorld();
  bool both = false;
  int pad = 0;  // 803D9A58
  if (g_pause && g_pause_player != -1) pad = g_pause_player;
  else if (!w || (menu != -1 && w->level == kLevelTitles) || CreatureBothPlayersIn()) both = true;
  else if (w->level != kLevelCredits && !(w->entry && (w->entry->flags() & 0x4000))) {
    const bool p0 = g_players[0] && g_players[1] && (g_players[0]->f20c & 0x1000000u);
    const bool p1 = g_players[0] && g_players[1] && (g_players[1]->f20c & 0x1000000u);
    if (!p0 && p1) pad = 1;  // 803D9AB4
  }
  // No wipe (DAT_80408F00 <= -0.1), 80408EA8 (never written), the mode / level requests.
  if (!w || (WipeValue() <= -0.1f && GameNextMode() == -1 && GameNextLevel() == -1)) {
    const GamePad &a = GamePadRecord(both ? 0 : pad), &b = GamePadRecord(1);
    std::uint32_t held, pressed, sheld, spressed;
    if (both) held = a.held | b.held, pressed = a.pressed | b.pressed, sheld = a.dirs | b.dirs,
              spressed = a.dirs_new | b.dirs_new;
    else held = a.held, pressed = a.pressed, sheld = a.dirs, spressed = a.dirs_new;
    const int y0 = m.y, x0 = m.x;
    const int r = menu_update(g_frame_dt, held, pressed, sheld, spressed, 0x20, 0x10, 0x4000, 0x8000);
    MenuRecord& t = top();
    if (t.sound == -1 && t.y != -1 && t.x != -1 && y0 != -1 && x0 != -1 && (t.y != y0 || t.x != x0) &&
        MenuCurrent() == menu)
      SfxPlayName("MenuMove", nullptr);  // 8006DCD4
    if (r == 1 && g_pause) PauseClose();  // 800A1C18 (backed out of the pause's first level)
  }
  // DAT_803E839C (800B3980): the flash clock, wrapped at 1 s; DAT_8040AF10 = fmod(clock, 0.2) < 0.1.
  for (g_flash_clock += g_frame_dt; g_flash_clock >= 1.0f;) g_flash_clock -= 1.0f;
}

// 8007BE44: text in the second font (DAT_80408C80) as 8007AC80 draws it, the current font (DAT_80408C7C) swapped
// in and back (8002CB8C). 8007BC74 makes that font only with DAT_80408C90, which is 0 in .sdata and has no writer:
// with no second font 8007BE44 draws nothing, so neither does the port.
void ShadowTextDraw(float, float, float, float, float, const char*, unsigned) {}

void MenuItem(MenuRecord* m, const char* text, unsigned alpha) {  // 800769B4
  if (alpha > 0x80) alpha = 0x80;
  const float scale = (m->item_scale != 0.0f ? m->item_scale : 0.5f) * g_item_scale;
  const float step = (m->item_step != 0.0f ? m->item_step : -0.10664f) * g_item_scale;  // DAT_80408A84
  // The item's shadow (+0xC8: an offset scaled by +0xCC): 8007BE44 at (+0x98 + off.x x +0xCC, +0x9C + off.y x
  // +0xCC, +0xA0), black, alpha / 4. (No code writes +0xC8: the stack is .bss and 80078E40 clears it.)
  if (m->shadow) {
    const float sx = m->item_x + m->shadow[0] * m->shadow_scale, sy = m->item_y + m->shadow[1] * m->shadow_scale;
    ShadowTextDraw(sx, sy, m->item_z, scale * g_item_xscale, scale, text, (alpha & 0xFF) >> 2);  // 8007BE44
  }
  const unsigned item = unsigned(m->item);
  if (unsigned(int(m->min_y)) <= item && item <= unsigned(int(m->max_y))) {
    std::uint8_t r, g, b;
    if (int(item) == m->cur_y) {
      const bool fl = std::fmod(g_flash_clock, 0.2f) < 0.1f;  // DAT_8040AF10
      if (fl) r = 0x00, g = 0xFF, b = 0xFF;  // DAT_80408A8B..8D
      else r = 0x7F, g = 0x00, b = 0xFF;     // DAT_80408A8E..90
    } else if (g_item_override) {
      r = g_override_rgb[0], g = g_override_rgb[1], b = g_override_rgb[2];  // DAT_8040AF14..16
    } else {
      r = 0x00, g = 0x7F, b = 0xFF;  // DAT_80408A88..8A
    }
    GameTextDraw(m->item_x, m->item_y, m->item_z, scale * g_item_xscale, scale, text, 0, r, g, b, alpha & 0xFF);
  }
  g_item_scale = 1.0f;
  ++m->item;
  m->item_y += step;
  g_item_override = 0;
  g_item_xscale = g_item_scale;
}

void MenuDraw(int player) {  // 80076B94
  // (DAT_80408BE0 / BE8 / BE4: another screen over the menus (8040 8C70's draw): not set by anything ported.)
  MenuRecord& m = top();
  if (m.slot == -1) return;
  g_title[0] = '\0';  // DAT_803D992C
  const float half = float(m.max_y - m.min_y) * -0.10664f * 0.5f;  // x DAT_80408A84 x 0.5
  m.item_x = 0.0f;
  m.item_z = 1.0f;
  m.player = player;
  m.item = m.min_y;
  m.item_y = -half;
  m.u94 = 1.0f;
  m.ua4 = 0.0f;
  m.half_h = half;
  const MenuEntry& e = g_table[m.slot];
  if (e.draw) e.draw(&m);
  // 80078EE4 (DAT_80408A64): the title, one line at (0, DAT_8040AF1C - 0.2), scale 0.5, at most 1.2 wide.
  GameTextDrawLines(0.0f, 0.8f - 0.2f, 1.0f, 0.5f, 0.5f, 1.2f, g_title, 0, g_title_rgb[0], g_title_rgb[1],
                    g_title_rgb[2], 1, unsigned(g_menu_alpha) & 0xFF);
}

bool PauseActive() { return g_pause != 0; }
int PausePlayer() { return g_pause_player; }
void PauseFlagSet(bool on) { g_pause = on ? 1 : 0; }
void PausePlayerSet(int player) { g_pause_player = player; }

void MenuSaveCursor() {  // 80078E90
  const MenuRecord& m = top();
  if (m.slot == -1) return;
  if (g_table[m.slot].save_x != -1) g_table[m.slot].save_x = m.cur_x;
  if (g_table[m.slot].save_y != -1) g_table[m.slot].save_y = m.cur_y;
}

bool MenuIsLibrary() {  // 80078F68
  const int s = top().slot;
  const int id = s == -1 ? 0 : g_table[s].id;  // (801BB510)
  return unsigned(id - 1000) < 0x18u;
}

}  // namespace lsw
