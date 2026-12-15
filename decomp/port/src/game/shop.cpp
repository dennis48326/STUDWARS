// lego: Dexter's shop (port). See shop.hpp.
#include "game/shop.hpp"
#include "game/sfx.hpp"

#include "game/apisave.hpp"
#include "game/camera.hpp"
#include "game/character.hpp"
#include "game/creature.hpp"
#include "game/gamemenu.hpp"
#include "game/gametext.hpp"
#include "game/gcmem.hpp"
#include "game/hints.hpp"
#include "game/hud.hpp"
#include "game/level.hpp"
#include "game/status.hpp"
#include "lsw/port.hpp"
#include "nu2/nugscn.hpp"
#include "nu2/numath.hpp"
#include "nu2/nuspecial.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace lsw {

namespace {

bool trace() {
  static const bool on = std::getenv("LSW_TRACE_SHOP") != nullptr;  // (not in the original)
  return on;
}

// A shop record (0x90 bytes): the sections 80402404 (4), the characters 8040275C, the extras 804018DC (10), the
// hints 80404BB0 (13).
struct Item {
  char name[0x40] = {};    // +0x00
  char icon[0x30] = {};    // +0x40
  std::uint16_t id = 0;    // +0x70 (a character's type; an extra's / a hint's index)
  std::uint8_t kind = 0;   // +0x72: 0 character, 1 hint, 2 code, 3 extra
  std::uint8_t bought = 0; // +0x73
  int price = 0;           // +0x74
  NuSpecial sp;            // +0x78
  NuSpecial sp2;           // +0x84 (a character's "<icon>1")
};

// A shelf's seven slots (the item in each, its place): characters 80406FB0 / 80406FCC, hints 80407020 / 8040703C,
// extras 80407090 / 804070AC. Slot 3 is the current item.
struct Shelf {
  int order[7] = {};
  float pos[7][3] = {};
};

enum class State { None, Top, Shelf, Code };  // DAT_8040A7A0: 0, 80148CC4, 801486FC, 80149420
enum class Draw { None, TopText, ShelfText, CodeText, ShelfModels, CodeModels };
// DAT_8040A7A8: 8014B884 / 8014B978 / 80149F30; DAT_8040A7AC: 8014BE90 (-> 8014ABAC) / 8014A590.

Item g_sections[4];        // 80402404
Item g_chars[64];          // 8040275C
Item g_extras[10];         // 804018DC
Item g_hints[13];          // 80404BB0
int g_nchars = 0;          // DAT_8040B288
int g_nextras = 0;         // DAT_8040B280
int g_nhints = 0;          // DAT_8040B28C
NuSpecial g_extra_grey[10];  // 804021DC: "<extra's icon>b"
NuSpecial g_letters[36];     // 80402254: shop_a .. shop_z, shop_0 .. shop_9
NuSpecial g_back;            // 80404B5C icon_back_neutral (things)
NuSpecial g_info_blank;      // 80404B74
NuSpecial g_tool_blank;      // 80404B80
NuSpecial g_code_blank;      // 80404B8C
NuSpecial g_question;        // 80404B98 question_icon (things; not drawn by the shop)
NuSpecial g_arrows[4];       // 80404B68 / 80402644 / 80402650 / 80404BA4: shop_arrow1..4
const char* g_codes[64] = {};  // 8040265C: the characters' codes, then the extras'
int g_ncode_chars = 0;         // DAT_8040B284
int g_ncodes = 0;              // DAT_8040B285
float g_top[4][3] = {};      // 80401864: shelf_top's points (the sections' signs)
float g_bottom[7][3] = {};   // 80401810: shelf_bottom's (the carousel's slots)
float g_six[6][3] = {};      // 80401894: shelf_6's (the code letters)
const NuSpline* g_top_sp = nullptr;  // DAT_8040A7E8
bool g_cam = false;                  // DAT_8040B0A0 / A4 set
float g_cam0[3] = {}, g_cam1[3] = {};  // shop_cam's points 0 and 1
Shelf g_shelves[3];  // by section: 0 hints, 1 characters, 2 extras

// The animation values (802E9B68.. / DAT_8040A7BC..).
float g_s0[4], g_s1[4], g_s[4];        // 802E9B68 / 78 / 88: the signs' scales (rest, raised, now)
float g_ls[6], g_lb[6], g_l[6];        // 802E9B98 / B0 / C8: the letters' scales (rest, current, now)
float g_h1[4], g_h0[4], g_h[4];        // 802E9BE0 / F0 / C00: the signs' heights (raised, rest, now)
float g_slot_h[3] = {};                // 802E9C1C / 20 / 24: slots 2 / 3 / 4's heights (the letters: c20 current, c24 last)
float g_slot_s[3] = {};                // DAT_8040A7C4 / C8 / CC: slots 2 / 3 / 4's scales
float g_rest = 1.0f, g_big = 1.4f;     // DAT_8040A7BC / C0
float g_hi = 0.05f, g_lo = 0.02f;      // DAT_8040A7DC / E0 (set again each frame from 80409BE8 / E4)

State g_state = State::None;           // DAT_8040A7A0
State g_state_stack[4] = {};           // 802E9B50 (index DAT_8040A7A4)
int g_state_sp = 0;
Draw g_draw = Draw::None;              // DAT_8040A7A8
Draw g_draw_stack[4] = {};             // 802E9B5C (index DAT_8040A7B0)
int g_draw_sp = 0;
Draw g_draw2 = Draw::None;             // DAT_8040A7AC

int g_section = 0;       // DAT_8040B298 (0 hints, 1 characters, 2 extras, 3 code; -1 while leaving the top)
int g_prev = -1;         // DAT_80409BEC
int g_leaving = 0;       // DAT_80409BF0
int g_select = 0;        // DAT_80409C10
float g_timer = 0.125f;  // DAT_8040A7FC (counts down from DAT_80409BFC, 0.125)
float g_hold = 0.0f;     // DAT_8040A7B4 (the shelf's text held back 0.2 s)
float g_scale = 0.0f;    // DAT_8040A7D0 (the shelf / letters grow in / out)
int g_dir = 0;           // DAT_8040A7F4 (1 growing in, -1 out)
float g_buy = 0.0f;      // DAT_8040A7D8 (0.35 after a purchase or a code: the item's spin / pop)
int g_rot = 0;           // DAT_8040A7E4 (1 / 2 the carousel turning)
int g_rot_sound = 0;     // DAT_80409C08
int g_cursor = 0;        // DAT_8040B2A0 (signed char)
int g_letter = 0;        // DAT_8040B2A8 (0..0x23)
float g_repeat = 0.0f;   // DAT_8040A798
int g_moved = 0;         // DAT_8040A79C
int g_code_ok = 0;       // DAT_80409C1C
char g_code[8] = {'A', 'A', 'A', 'A', 'A', 'A', 0, 0};  // 80409C00
const Item* g_found = nullptr;  // DAT_8040A7F8
float g_found_t = 0.0f;  // DAT_80409BF4 (3.5 s of flashing name)
float g_flash_t = 0.0f;  // DAT_80409C34
int g_flash = 0;         // DAT_80409C38

float g_fade = 0.0f;     // DAT_8040B0D4
int g_open = 0;          // DAT_80409B98
int g_saving = 0;        // DAT_80409124
float g_reopen = 0.0f;   // DAT_8040B0C8
int g_wait_off = 0;      // DAT_8040B0CC (wait for the players to step off the floor)
int g_ptype[2] = {-1, -1};  // DAT_8040B0D8 / DA
bool g_pshown[2] = {};      // DAT_8040B0DC / DD
std::uint8_t g_copy[0x210];  // 803E8430: the progress block when the shop opened

const char kAlphabet[] = "PABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";  // 801E18FB (index + 1)

constexpr float kDur = 0.125f;  // DAT_80409BFC

// DAT_80401834 / DAT_804018AC: points some shop sounds are played at; nothing writes them (zero).
const float kShopPoint[3] = {};
void sound(const char* name, const float* at = nullptr) {  // 8006DCD4(name, at)
  if (trace()) std::fprintf(stderr, "[shop] sound %s\n", name);
  SfxPlayName(name, at);
}

float clamp01(float v) { return v < 0.0f ? 0.0f : (1.0f < v ? 1.0f : v); }
// 1 - (cos((1 - timer / 0.125) x 32768) + 1) x 0.5: 0 at the timer's start, 1 at its end.
float ease_in() {
  const float c = NuCos(std::uint32_t(int((1.0f - g_timer / kDur) * 32768.0f)));
  return 1.0f - (c + 1.0f) * 0.5f;
}
float fmod_(float a, float b) {  // 8000B2C4
  return float(double(float(a - double(float(double(float(int(a / b))) * b)))));
}

// The progress block's bits (big-endian words; a 64-bit pair is {hi word, lo word}).
bool bit64(int off, int n) {
  const int w = off + (n >> 6) * 8;
  const int b = n & 63;
  const std::uint8_t* p = g_progress + w + (b < 32 ? 4 : 0);
  return (p[3 - ((b & 31) >> 3)] >> (b & 7)) & 1;
}
void set64(int off, int n) {
  const int w = off + (n >> 6) * 8;
  const int b = n & 63;
  std::uint8_t* p = g_progress + w + (b < 32 ? 4 : 0);
  p[3 - ((b & 31) >> 3)] |= std::uint8_t(1u << (b & 7));
}
std::uint32_t word(int off) {
  return std::uint32_t(g_progress[off]) << 24 | std::uint32_t(g_progress[off + 1]) << 16 |
         std::uint32_t(g_progress[off + 2]) << 8 | g_progress[off + 3];
}
void set_word(int off, std::uint32_t v) {
  g_progress[off] = std::uint8_t(v >> 24), g_progress[off + 1] = std::uint8_t(v >> 16);
  g_progress[off + 2] = std::uint8_t(v >> 8), g_progress[off + 3] = std::uint8_t(v);
}
constexpr int kHintBits = 0x1C0;   // 803E0458 (64-bit)
constexpr int kCharBits = 0x1C8;   // 803E0460 (64-bit, by shop index)
constexpr int kExtraBought = 0x1D0;  // 803E0468 (short)
constexpr int kCheatBits = 0x1EC;  // 803E0484 (words, bit type: a character offered by its code)
constexpr int kExtraOwned = 0x200; // 803E0498 (word)
int studs() { return int(ProgressStuds()); }  // DAT_803E049C (signed)

std::string_view dol_str(std::uint32_t a, char* buf, int n) {
  int k = 0;
  for (; a && k < n - 1; ++k) {
    buf[k] = char(gc::load<std::uint8_t>(a + std::uint32_t(k)));
    if (!buf[k]) break;
  }
  buf[k] = 0;
  return buf;
}
void copy_str(char* out, int n, const char* s) {
  std::snprintf(out, std::size_t(n), "%s", s ? s : "");
}

// 800AAD10(type): the hub character is on offer: its record (801D53C8, 800AC340) with the code's bit (803E0484),
// or by its rule (+1): 0 always, 1 never, 2 its area (+2) done (803E03A9 + area x 8), 3 the three episodes done
// (800CC764: their areas' 801DC9C8 lists).
bool char_on_offer(int type) {
  int i = 0;
  for (;; ++i) {
    const std::uint8_t t = gc::load<std::uint8_t>(0x801D53C8u + std::uint32_t(i) * 12);
    if (t == 0xFF) return false;
    if (t == type) break;
  }
  if ((word(kCheatBits + (type >> 5) * 4) >> (type & 31)) & 1) return true;
  const std::uint32_t r = 0x801D53C8u + std::uint32_t(i) * 12;
  const int rule = gc::load<std::uint8_t>(r + 1);
  if (rule == 0) return true;
  if (rule == 2) {
    const int area = gc::load<std::int16_t>(r + 2);
    return area != -1 && g_progress[0x111 + area * 8] != 0;
  }
  if (rule == 3) {
    for (int e = 0; e < 3; ++e) {
      const int n = EpisodeAreaCount(e) - 1;  // (+0xC, the boot's count: the DOL's byte is 0)
      for (int k = 0; k < n; ++k)
        if (g_progress[0x111 + EpisodeArea(e, k) * 8] == 0)
          return false;
    }
    return true;
  }
  return false;
}

// A shelf matrix: identity, turned about y, scaled (8000DFB8: every row's x / y / z), placed.
void place(float m[4][4], std::uint32_t yaw, float s, float x, float y, float z) {
  for (int r = 0; r < 4; ++r)
    for (int k = 0; k < 4; ++k) m[r][k] = r == k ? 1.0f : 0.0f;
  NuMtxRotateX(m, 0);
  NuMtxRotateY(m, yaw & 0xFFFF);
  NuMtxRotateZ(m, 0);
  for (int r = 0; r < 4; ++r) m[r][0] *= s, m[r][1] *= s, m[r][2] *= s;
  m[3][0] = x, m[3][1] = y, m[3][2] = z;
}
void draw_at(const NuSpecial& sp, std::uint32_t yaw, float s, const float p[3], float h) {  // 80013070
  if (!NuSpecialExists(&sp)) return;
  float m[4][4];
  place(m, yaw, s, p[0], p[1] + h, p[2]);
  NuSpecialDraw(sp, m);
}
void draw_alpha(float a, const NuSpecial& sp, std::uint32_t yaw, float s, const float p[3], float h) {  // 800272A0
  if (!NuSpecialExists(&sp)) return;
  float m[4][4];
  place(m, yaw, s, p[0], p[1] + h, p[2]);
  NuSpecialDrawAlpha(a, sp, m);
}

// The section's items, shelf and count (by DAT_8040B298); null for none.
Item* items_of(int section, Shelf** shelf, int* count) {
  Item* r = nullptr;
  Shelf* s = nullptr;
  int n = 0;
  if (section == 0) r = g_hints, s = &g_shelves[0], n = g_nhints;
  else if (section == 1) r = g_chars, s = &g_shelves[1], n = g_nchars;
  else if (section == 2) r = g_extras, s = &g_shelves[2], n = g_nextras;
  if (shelf) *shelf = s;
  if (count) *count = n;
  return r;
}

// 800D875C(text, 1) / 800D9A60: the hint panel shown with a text (forced) / ended.
void hint_show(int text) { HintShow(text, true); }
void hint_hide() { HintHide(); }

// 80147E3C(table, i, pay): the item bought: its bit (hints 803E0458, characters 803E0460 by index; extras the short
// 803E0468 for i up to DAT_8040B280), the price off the studs when paying, +0x73 = 1, the spin (DAT_8040A7D8 = 0.35),
// "Shop_BuyCheat".
void pay(Item* t, int i, bool paying) {
  Item& it = t[i];
  if (it.kind == 1) set64(kHintBits, i);
  else if (it.kind == 0) set64(kCharBits, i);
  else if (it.kind == 3 && 0 <= i && i <= g_nextras) {
    const std::uint16_t v = std::uint16_t((g_progress[kExtraBought] << 8 | g_progress[kExtraBought + 1]) | (1u << (i & 0x3F)));
    g_progress[kExtraBought] = std::uint8_t(v >> 8), g_progress[kExtraBought + 1] = std::uint8_t(v);
  }
  if (paying) ProgressStudsAdd(-it.price);
  it.bought = 1;
  g_buy = 0.35f;  // DAT_80409BA4
  if (paying) sound("Shop_BuyCheat", kShopPoint);
  if (trace()) std::fprintf(stderr, "[shop] bought kind %d #%d \"%s\" for %d (studs now %d)\n", it.kind, i, it.name,
                            paying ? it.price : 0, studs());
}

// 80147F90(table, i): 1 bought (or free / nothing to do), 0 already had, -1 can't (studs, not on offer).
int buy(Item* t, int i) {
  Item& it = t[i];
  bool paying = false;
  if (it.kind == 1) {
    if (it.bought == 1 || it.price == 0) return 1;
    if (studs() < it.price) return -1;
    paying = true;
  } else if (it.kind == 0) {
    if (it.bought == 1) return 0;
    if (studs() < it.price) return -1;
    if (it.id < 0x85) {
      if (!char_on_offer(it.id)) return -1;
      paying = CharUnlock(it.id) != 0;  // 800AAE44
    }
  } else if (it.kind == 3) {
    if (studs() < it.price) return -1;
    if ((word(kExtraOwned) >> (it.id & 0x3F)) & 1) return 0;
    paying = true;
    set_word(kExtraOwned, word(kExtraOwned) | (1u << (it.id & 0x3F)));
  } else {
    return -1;
  }
  if (paying) pay(t, i, true);
  return 1;
}

// The current item bought (select, or the carousel stopping on a bought hint: 80147F90 on slot 3's item).
void try_buy() {
  Shelf* sh = nullptr;
  Item* t = items_of(g_section, &sh, nullptr);
  int r = 0;
  if (t && sh) r = buy(t, sh->order[3]);
  if (r == -1) sound("Shop_NotEnufMuny", kShopPoint);
  if (r == 1) g_fade = 0.0f;
}

// ---- The carousel's turns ----
// 801483F0 (DAT_8040A7E4 1, rep left): the items move one slot up (toward slot 6); at the end the order shifts and
// slot 0 takes the item before.
bool rot_up(Shelf& s, int count) {
  if (0.0f < g_timer) {
    const float t = clamp01(ease_in());
    for (int i = 5; 0 <= i; --i)
      for (int k = 0; k < 3; ++k) s.pos[i][k] = (g_bottom[i + 1][k] - g_bottom[i][k]) * t + g_bottom[i][k];
    g_slot_s[0] = (g_big - g_rest) * t + g_rest;
    g_slot_s[1] = (g_rest - g_big) * t + g_big;
    g_slot_h[0] = (g_hi - g_lo) * t + g_lo;
    g_slot_h[1] = (g_lo - g_hi) * t + g_hi;
    return false;
  }
  for (int i = 6; 0 < i; --i) s.order[i] = s.order[i - 1];
  if (--s.order[0] < 0) s.order[0] = count - 1;
  std::memcpy(s.pos, g_bottom, sizeof s.pos);
  g_slot_h[2] = g_lo, g_timer = 0.0f, g_slot_s[1] = g_big, g_slot_s[2] = g_rest, g_slot_h[0] = g_lo;
  g_slot_h[1] = g_hi, g_rot = 0, g_slot_s[0] = g_rest;
  return true;
}
// 801480E4 (DAT_8040A7E4 2, rep right): one slot down (toward slot 0); slot 6 takes the item after.
bool rot_down(Shelf& s, int count) {
  if (0.0f < g_timer) {
    const float t = clamp01(ease_in());
    for (int i = 0; i < 6; ++i)
      for (int k = 0; k < 3; ++k) s.pos[i + 1][k] = (g_bottom[i][k] - g_bottom[i + 1][k]) * t + g_bottom[i + 1][k];
    g_slot_s[1] = (g_rest - g_big) * t + g_big;
    g_slot_s[2] = (g_big - g_rest) * t + g_rest;
    g_slot_h[1] = (g_lo - g_hi) * t + g_hi;
    g_slot_h[2] = (g_hi - g_lo) * t + g_lo;
    return false;
  }
  for (int i = 0; i < 6; ++i) s.order[i] = s.order[i + 1];
  if (count <= ++s.order[6]) s.order[6] = 0;
  std::memcpy(s.pos, g_bottom, sizeof s.pos);
  g_slot_h[2] = g_lo, g_timer = 0.0f, g_slot_s[1] = g_big, g_slot_s[2] = g_rest, g_slot_h[0] = g_lo;
  g_slot_h[1] = g_hi, g_rot = 0, g_slot_s[0] = g_rest;
  return true;
}

void push(State st, Draw d, Draw d2) {
  g_state_stack[++g_state_sp] = g_state;
  g_draw_stack[++g_draw_sp] = g_draw;
  g_state = st, g_draw = d, g_draw2 = d2;
}

// ---- The states (the menu record's pressed buttons: +0x58 up, +0x5C down, +0x60 left, +0x64 right, +0x68 select,
// +0x6C back, +0x70..+0x7C the held directions after their repeat) ----

// 80148CC4, the top menu: left / right choose the section (0..3), select opens it (the shelf, or the code entry for
// the code section), back leaves the shop.
int top(MenuRecord* m) {
  const int old = g_section;
  if (0.0f <= g_timer) {
    g_fade = 0.0f;
    g_timer -= g_frame_dt;
  }
  if (g_leaving) g_fade = 0.0f;
  hint_hide();  // 800D9A60
  g_hold = 0.2f;  // DAT_801AF8F4
  if (g_timer < 0.0f) {
    if (m->left) {
      g_select = 0;
      g_prev = g_section;
      if (g_section - 1 < 0) g_section = 0;
      else --g_section;
      g_timer = kDur;
      sound("MenuMove", kShopPoint);
    } else if (m->right) {
      g_prev = g_section;
      g_section = g_section + 1 < 3 ? g_section + 1 : 3;
      g_timer = kDur;
      g_select = 0;
      sound("MenuMove", kShopPoint);
    }
    if (m->select) {
      g_prev = g_section;
      g_timer = kDur;
      g_section = -1;
      g_select = 1;
      sound("MenuSelect");
    } else if (m->back) {
      g_prev = g_section;
      g_timer = kDur;
      g_section = -1;
      g_leaving = 1;
      sound("MenuBack");
    }
  }
  if (g_section != old) {
    g_fade = 0.0f;
    GameCameraBlend(0.3f, 0.0f);  // 800B00B8(0.3, 0, 803E0118)
  }
  if (0.0f <= g_timer && g_prev != g_section) {
    // The section left shrinks and sinks, the new one grows and rises (t eases in, f out).
    const float t = clamp01(ease_in());
    const float f = clamp01(1.0f - (NuCos(std::uint32_t(int(g_timer / kDur * 32768.0f))) + 1.0f) * 0.5f);
    if (g_prev != -1) {
      g_s[g_prev] = (g_s0[g_prev] - g_s1[g_prev]) * t + g_s1[g_prev];
      g_h[g_prev] = (g_h1[g_prev] - g_h0[g_prev]) * f + g_h0[g_prev];
    }
    if (g_section != -1) {
      g_s[g_section] = (g_s1[g_section] - g_s0[g_section]) * t + g_s0[g_section];
      g_h[g_section] = (g_h0[g_section] - g_h1[g_section]) * f + g_h1[g_section];
    }
  }
  if (g_select && g_timer <= 0.0f) {
    g_select = 0;
    g_section = g_prev;
    if (g_sections[g_prev].kind == 2) {
      g_cursor = 0;  // (DAT_8040B2A4 = 11: not read)
      g_prev = -1;
      std::memset(g_code, 'A', 6);
      // Test hook (not in the original): LSW_SHOP_CODE=<six letters> starts the entry with them.
      if (const char* e = std::getenv("LSW_SHOP_CODE")) {
        std::memcpy(g_code, e, std::strlen(e) < 6 ? std::strlen(e) : 6);
        for (int k = 0; k < 0x24; ++k)
          if (kAlphabet[k + 1] == g_code[0]) g_letter = k;
      }
      g_timer = kDur;
      g_scale = 0.0f;
      g_dir = 1;
      push(State::Code, Draw::CodeText, Draw::CodeModels);
    } else {
      g_dir = 1;
      g_scale = 0.0f;
      g_timer = kDur;
      push(State::Shelf, Draw::ShelfText, Draw::ShelfModels);
    }
    if (trace()) std::fprintf(stderr, "[shop] section %d opened\n", g_section);
  }
  if (!g_leaving || 0.0f <= g_timer) return 7;
  g_state = State::None;
  return 5;
}

// 801486FC, the shelf: rep left / right turn the carousel, select buys slot 3's item, back returns to the top.
int shelf(MenuRecord* m) {
  int started = 0;
  if (0.0f < g_hold) {
    g_fade = 0.0f;
    g_hold -= g_frame_dt;
  }
  if (g_leaving) g_fade = 0.0f;
  Shelf* sh = nullptr;
  int count = 0;
  Item* t = items_of(g_section, &sh, &count);
  if (g_section == 0) {
    const Item& cur = g_hints[g_shelves[0].order[3]];
    if (0.0f < g_hold || (cur.bought != 1 && cur.price != 0)) hint_hide();
    else hint_show(int(gc::load<std::uint32_t>(0x801E1894u + std::uint32_t(cur.id) * 4)));  // 800D875C(.., 1)
  }
  if (0.0f <= g_timer) {
    g_timer -= g_frame_dt;
    if (g_timer < 0.0f) g_fade = 0.0f;
  }
  if (g_dir != 0) {
    const float e = ease_in();
    if (g_dir == 1) g_scale = clamp01(e) + 0.0f;
    else if (g_dir == -1) g_scale = -clamp01(e) + 1.0f;
  }
  if (g_rot == 0) {
    g_rot_sound = 0;
  } else {
    if (g_rot_sound == 0) {
      g_rot_sound = 1;
      sound("MenuMove", sh ? sh->pos[0] : nullptr);  // (puVar7: the shelf +0x1C)
    }
    bool done = false;
    if (g_rot == 1 && sh) done = rot_up(*sh, count);
    else if (g_rot == 2 && sh) done = rot_down(*sh, count);
    if (done && t && t[sh->order[3]].kind == 1 && t[sh->order[3]].bought == 1) try_buy();
  }
  if (g_timer < 0.0f) {
    g_dir = 0;
    if (m->rep_left) {
      g_rot = 1, started = 1;
    } else if (m->rep_right) {
      g_rot = 2, started = 1;
    } else if (m->select) {
      try_buy();
    } else if (m->back) {
      g_dir = -1;
      g_timer = kDur;
      g_leaving = 1;
      sound("MenuBack");
    }
    if (started) g_timer = kDur, g_hold = 0.2f;  // DAT_801AF8E0
  }
  if (!g_leaving || 0.0f <= g_timer) return 0;  // (DAT_8040A7B8 = started: not read)
  g_leaving = 0;
  g_prev = -1;
  g_timer = kDur;
  g_dir = -1;
  GameCameraBlend(0.5f, 0.0f);
  g_fade = 0.0f;
  return 6;
}

// The letter index of the cursor's character (0 for none; the last one when it isn't in the alphabet).
void letter_of_cursor() {
  const char c = g_code[g_cursor];
  if (c == 0) {
    g_letter = 0;
    return;
  }
  for (int k = 0; k < 0x24; ++k)
    if (kAlphabet[k + 1] == c) {
      g_letter = k;
      return;
    }
}

// 80149420, the code entry: rep left / right move the cursor (0..5), rep up / down change its letter (with the
// 0.125 s repeat unless pressed again), select checks the six letters against the codes, back returns.
int code(MenuRecord* m) {
  if (0.0f <= g_timer) g_timer -= g_frame_dt;
  if (0.0f <= g_repeat) g_repeat -= g_frame_dt;
  if (g_dir != 0) {
    const float e = ease_in();
    if (g_dir == 1) g_scale = clamp01(e) + 0.0f;
    else if (g_dir == -1) g_scale = -clamp01(e) + 1.0f;
  }
  const auto moved = [] {
    g_code_ok = 0;
    if (g_moved == 0) {
      g_moved = 1;
      sound("MenuMove", kShopPoint);
    }
  };
  if (0.0f < g_timer) {
    g_moved = 0;
  } else {
    g_code_ok = 0;
    g_dir = 0;
    if (m->rep_left) {
      g_prev = g_cursor;
      if (--g_cursor < 0) g_cursor = 0;
      g_code_ok = 0;
      letter_of_cursor();
      if (g_prev != g_cursor) g_timer = kDur, moved();
    } else if (m->rep_right) {
      g_prev = g_cursor;
      if (5 < ++g_cursor) g_cursor = 5;
      letter_of_cursor();
      if (g_prev != g_cursor) g_timer = kDur, moved();
    } else if (m->rep_down) {
      if (g_repeat <= 0.0f || m->down) {
        if (--g_letter < 0) g_letter = 0x23;
        g_repeat = 0.125f;  // DAT_80409C2C
        g_moved = 0;
        g_code[g_cursor] = kAlphabet[g_letter + 1];
      }
      moved();
    } else if (m->rep_up) {
      if (g_repeat <= 0.0f || m->up) {
        if (0x23 < ++g_letter) g_letter = 0;
        g_repeat = 0.125f;
        g_moved = 0;
        g_code[g_cursor] = kAlphabet[g_letter + 1];
      }
      moved();
    }
    if (m->select) {
      g_code[g_cursor] = kAlphabet[g_letter + 1];
      char s[8];
      std::memcpy(s, g_code, 6);
      s[6] = 0;
      bool hit = false;
      for (int i = 0; i < 0x40; ++i) {
        if (!g_codes[i] || std::strcmp(s, g_codes[i]) != 0) continue;  // 80007D48 (a null code never matches)
        g_code_ok = 1;
        sound("Shop_BuyCheat", kShopPoint);
        if (i < g_ncode_chars) {
          g_found = &g_chars[i];
          const int ty = gc::load<std::uint8_t>(0x801D53C8u + std::uint32_t(i + CharHubCount()) * 12);
          set_word(kCheatBits + (ty >> 5) * 4, word(kCheatBits + (ty >> 5) * 4) | (1u << (ty & 31)));
        } else if (i < g_ncodes) {
          const int k = i + 10 - g_ncodes;
          set_word(kExtraOwned, word(kExtraOwned) | (1u << (k & 0x3F)));
          g_found = &g_extras[k];
          g_extras[k].bought = 1;
        }
        g_buy = 0.35f;
        g_found_t = 3.5f;  // DAT_80409BF8
        if (trace()) std::fprintf(stderr, "[shop] code %s: \"%s\"\n", s, g_found ? g_found->name : "");
        hit = true;
        break;
      }
      if (!hit) {
        sound("Shop_NotEnufMuny", kShopPoint);
        g_found = nullptr;
        if (trace()) std::fprintf(stderr, "[shop] code %s: none\n", s);
      }
    } else if (m->back) {
      g_dir = -1;
      g_timer = kDur;
      g_leaving = 1;
      g_code_ok = 0;
      g_letter = 0;
    }
  }
  if (g_timer < 0.0f) {
    g_prev = -1;
  } else {
    const float t = clamp01(ease_in());
    if (g_prev != -1) {
      if (g_dir == 1) {
        g_l[g_prev] = (g_lb[g_prev] - g_ls[g_prev]) * t + g_ls[g_prev];
        g_slot_h[2] = (g_hi - g_lo) * t + g_lo;
      } else {
        g_l[g_prev] = (g_ls[g_prev] - g_lb[g_prev]) * t + g_lb[g_prev];
        g_slot_h[2] = (g_lo - g_hi) * t + g_hi;
      }
    }
    if (g_dir == -1) {
      g_l[g_cursor] = (g_ls[g_cursor] - g_lb[g_cursor]) * t + g_lb[g_cursor];
      g_slot_h[1] = (g_lo - g_hi) * t + g_hi;
    } else {
      g_l[g_cursor] = (g_lb[g_cursor] - g_ls[g_cursor]) * t + g_ls[g_cursor];
      g_slot_h[1] = (g_hi - g_lo) * t + g_lo;
    }
  }
  if (!g_leaving || 0.0f <= g_timer) return 7;
  g_slot_h[1] = 0.05f;  // DAT_80409BE8
  g_leaving = 0;
  g_prev = -1;
  g_timer = kDur;
  g_dir = -1;
  g_fade = 0.0f;
  GameCameraBlend(0.5f, 0.0f);
  return 6;
}

// 801492C4: the fade in (DAT_8040B0D4 up at 2 a second), the state's step; true when the shop is left.
bool machine(MenuRecord* m) {
  if (g_fade < 1.0f && 1.0f < (g_fade += g_frame_dt + g_frame_dt)) g_fade = 1.0f;
  g_lo = 0.02f, g_hi = 0.05f;  // DAT_80409BE4 / E8
  if (g_state == State::None) {
    g_draw_stack[0] = Draw::None;
    g_state = State::Top;
    g_prev = -1;
    g_timer = kDur;
    g_draw = Draw::TopText;
    g_state_stack[0] = State::None;
    g_leaving = 0, g_section = 0, g_state_sp = 0, g_draw_sp = 0;
  }
  int r = 0;
  if (g_state == State::Top) r = top(m);
  else if (g_state == State::Shelf) r = shelf(m);
  else if (g_state == State::Code) r = code(m);
  if (r == 5) return true;
  if (r == 6) {
    g_state = g_state_stack[g_state_sp];
    g_state_stack[g_state_sp] = State::None;
    if (--g_state_sp < 0) g_state_sp = 0;
    g_draw2 = Draw::None;
    g_draw = g_draw_stack[g_draw_sp];
    g_draw_stack[g_draw_sp] = Draw::None;
    if (--g_draw_sp < 0) g_draw_sp = 0;
  }
  return false;
}

// ---- Draws ----

// 8014A040: the sections' signs on shelf_top (each at its scale and height): the "info" hint sign, the character
// sign (icon_back_neutral + padme_geo_icon), the tool box, the code sign (code_blank + shop_question).
void signs() {
  draw_at(g_sections[0].sp, 0, g_s[0], g_top[0], g_h[0] + 0.00075f);  // DAT_80409C3C
  draw_alpha(1.0f, g_back, 0, g_s[1], g_top[1], g_h[1] + 0.0075f);    // DAT_80409C40, DAT_801AF930
  draw_alpha(1.0f, g_sections[1].sp, 0, g_s[1], g_top[1], g_h[1] + 0.0075f);
  draw_at(g_sections[2].sp, 0, g_s[2], g_top[2], g_h[2] + 0.01f);     // DAT_80409C44
  draw_at(g_code_blank, 0, g_s[3], g_top[3], g_h[3] + 0.0f);          // DAT_80409C48
  draw_alpha(1.0f, g_sections[3].sp, 0, g_s[3], g_top[3], g_h[3] + 0.0f);
}

// 8014ABAC: the carousel's seven slots (one hidden at the end being turned away from). Slots 2 / 3 / 4 at their
// scales and heights, slot 3 popping after a purchase (DAT_8040A7D8, cos over 0.35 s) and, for hints and extras,
// spinning once. Characters wobble (cos over 1.75 s x 4369): not on offer at alpha 0.5 as "<icon>1", on offer as
// "<icon>1", bought as the icon, each on icon_back_neutral. Hints: bought the "info" sign turning (4 s a turn), else
// info_blank + shop_question. Extras: tool_blank + the icon turning when bought, else its "b" icon.
void shelf_models() {
  float spin = 0.0f;
  if (g_buy <= 0.0f) {
    g_buy = 0.0f;
  } else {
    spin = g_buy / 0.35f;
    g_buy -= g_frame_dt;
  }
  const float pop = (NuCos(std::uint32_t(int(g_buy * 32768.0f))) + 1.0f) * 0.5f;
  Shelf* sh = nullptr;
  Item* t = items_of(g_section, &sh, nullptr);
  if (!t || !sh) return;
  float base = 0.0f;
  if (g_section == 1) base = 0.325f;      // DAT_80409BB4
  else if (g_section == 0) base = 1.0f;   // DAT_80409BAC
  else if (g_section == 2) base = 1.0f;   // DAT_80409BB0
  const float t_mode = g_mode_time;       // DAT_803E04A8
  for (int slot = 0; slot < 7; ++slot) {
    if ((g_rot == 1 && slot == 6) || (g_rot == 2 && slot == 0)) continue;
    std::uint32_t yaw = 0;
    float s = 0.0f, h = 0.0f;
    if (slot == 2) s = g_slot_s[0] * base * g_scale, h = g_slot_h[0];
    else if (slot == 3) {
      if (0.0f < g_buy) yaw = std::uint32_t(int(-spin * 65536.0f)) & 0xFFFF;
      s = g_slot_s[1] * base * g_scale + 0.5f * (1.0f - pop);  // DAT_80409BA8
      h = g_slot_h[1];
    } else if (slot == 4) s = g_slot_s[2] * base * g_scale, h = g_slot_h[2];
    else s = base * g_scale, h = g_lo;
    const Item& it = t[sh->order[slot]];
    const float* p = sh->pos[slot];
    if (g_section == 1) {
      const float w = NuCos(std::uint32_t(int(fmod_(t_mode, 1.75f) / 1.75f * 65536.0f)));  // DAT_80409C54
      yaw = std::uint32_t(int(w * 4369.0f)) & 0xFFFF;  // DAT_801AF96C
      if (!char_on_offer(it.id)) {
        draw_alpha(0.5f, g_back, 0, s, p, h);
        draw_alpha(0.5f, it.kind == 0 ? it.sp2 : it.sp, 0, s, p, h);
      } else if (it.bought == 1) {
        draw_alpha(1.0f, g_back, yaw, s, p, h);
        draw_alpha(1.0f, it.sp, yaw, s, p, h);
      } else {
        draw_alpha(1.0f, g_back, 0, s, p, h);
        draw_alpha(1.0f, it.kind == 0 ? it.sp2 : it.sp, 0, s, p, h);
      }
    } else if (g_section == 0) {
      if (it.bought == 1) {
        float a = float(double(fmod_(t_mode, 4.0f)) * 0.25) * 65536.0f;  // DAT_801AF958, DAT_801AF968
        if (0.0f < g_buy && slot == 3) a += float(int(yaw));
        draw_at(g_sections[0].sp, std::uint32_t(int(a)), s, p, h);
      } else {
        draw_at(g_info_blank, yaw, s, p, h);
        draw_at(g_sections[3].sp, yaw, s, p, h);
      }
    } else if (g_section == 2) {
      if (it.bought == 1) {
        float a = float(double(fmod_(t_mode, 4.0f)) * 0.25) * 65536.0f;
        if (0.0f < g_buy && slot == 3) a += float(int(yaw));
        draw_at(g_tool_blank, std::uint32_t(int(a)), s, p, h);
        draw_at(it.sp, std::uint32_t(int(a)), s, p, h);
      } else {
        draw_at(g_tool_blank, yaw, s, p, h);
        draw_at(g_extra_grey[sh->order[slot]], yaw, s, p, h);
      }
    }
  }
}

// 8014A590: the code's six letters on shelf_6 (code_blank + shop_<c>), the cursor's and the last cursor's at their
// scales and heights, all popping after a found code; the four shop_arrow specials at their own matrices scaled by
// the grow-in (+ 0.5 sin(scale x 32768)).
void code_models() {
  int idx[6] = {};
  for (int i = 0; i < 6; ++i) {
    const unsigned char c = static_cast<unsigned char>(g_code[i]);
    if (unsigned(c - 'A') < 26) idx[i] = c - 'A';
    else if (unsigned(c - '0') < 10) idx[i] = c - 0x16;
  }
  float pulse = 0.0f, next = 0.0f;
  if (0.0f < g_buy) {
    next = g_buy - g_frame_dt;
    pulse = (1.0f - g_buy / 0.35f) * 0.5f;  // DAT_801AF938, DAT_801AF93C
  }
  g_buy = next;
  for (int i = 0; i < 6; ++i) {
    float s, h;
    if (i == g_cursor) s = g_l[i] * 1.0f * g_scale + 0.5f * pulse, h = g_slot_h[1];
    else if (i == g_prev) s = g_l[i] * 1.0f * g_scale + 0.5f * pulse, h = g_slot_h[2];
    else {
      h = g_lo;
      s = g_code_ok ? g_l[i] * 1.0f * g_scale + 0.5f * pulse : g_l[i] * 1.0f * g_scale;
    }
    draw_at(g_code_blank, 0, s, g_six[i], h);
    draw_at(g_letters[idx[i]], 0, s, g_six[i], h);
  }
  const float s = g_scale + NuSin(std::uint32_t(int(g_scale * 32768.0f))) * 0.5f;  // DAT_801AF940, DAT_80409C50
  for (const NuSpecial& a : g_arrows) {
    if (!NuSpecialExists(&a)) continue;
    float m[4][4];
    NuSpecialMatrix(a, m);  // 800133FC
    for (int r = 0; r < 3; ++r) m[r][0] *= s, m[r][1] *= s, m[r][2] *= s;  // 8000E1BC
    NuSpecialDraw(a, m);
  }
}

void text(float y, float sc, const char* s, float a) {  // 8007B298(0, y, 1, sc, sc, sc, 1.7, s, 0, white, 1, ..)
  if (s) GameTextDrawLines(0.0f, y, 1.0f, sc, sc, 1.7f, s, 0, 0xFF, 0xFF, 0xFF, 1, unsigned(int(a * 128.0f)));
}

// 8014B884: the section's title (0x289 hints, 0x296 characters, 0x297 extras, 0x292 code) under the shelf.
void top_text() {
  if (!(0.0f < g_fade)) return;
  const int id = g_section == 0 ? 0x289 : g_section == 1 ? 0x296 : g_section == 2 ? 0x297 : 0x292;
  text((-0.595f + -0.745f) * 0.5f, 0.8f, GameText(id), g_fade);  // DAT_80409380 / 88, DAT_801AF974 / 80
}

// 8014B978: slot 3's name (characters / extras: bought or on offer; hints have the panel) and its price when it can
// be bought (800D6F58 at -0.745, scale 1.2).
void shelf_text(int phase) {
  Shelf* sh = nullptr;
  Item* t = items_of(g_section, &sh, nullptr);
  if (!t || !sh) return;
  const Item& it = t[sh->order[3]];
  bool price = false, name = false;
  if (it.kind == 0) {
    if (it.bought == 1) name = true;
    else if (char_on_offer(it.id)) name = true, price = true;
  } else if (it.kind == 1) {
    price = it.bought != 1 && 1 <= it.price;
  } else if (it.kind == 3) {
    name = true;
    price = it.bought != 1;
  }
  if (!(0.0f < g_fade)) return;
  if (name && phase == 1) {
    const float y = price ? -0.595f : (-0.595f + -0.745f) * 0.5f;  // DAT_80409380, DAT_801AF990
    text(y, price ? 0.6f : 0.8f, it.name, g_fade);                 // DAT_801AF98C / 94
  }
  if (price) {
    if (const LevelWorld* w = CurrentWorld())
      HudStudsTotal(*w, -0.745f, 1.2f, g_fade, it.price, false, phase);  // DAT_80409388, DAT_801AF9A4
  }
}

// 80149F30: a found code's record name, flashing (0.175 s on / off) for 3.5 s at y -0.5.
void code_text() {
  if (!(0.0f < g_found_t) || !g_found) return;
  if (g_found_t == 3.5f) g_flash = 0, g_flash_t = 0.175f;  // DAT_80409C30
  if (g_flash_t <= 0.0f) g_flash = !g_flash, g_flash_t = 0.175f;
  if (g_flash)
    GameTextDrawLines(0.0f, -0.5f, 1.0f, 0.75f, 0.75f, 1.0f, g_found->name, 0, 0xFF, 0xFF, 0xFF, 1, 0x80);
  g_found_t -= g_frame_dt;
  g_flash_t -= g_frame_dt;
}

// 8014BBE0: slot 3's item can be bought (the shelf's prompt; dimmed when not). Studs below 0: no. Characters: on
// offer and not bought; hints: not bought; extras: owned (803E0498) and not bought.
bool can_buy() {
  if (studs() < 0) return false;
  if (g_section == 1) {
    const Item& it = g_chars[g_shelves[1].order[3]];
    return char_on_offer(it.id) && it.bought != 1;
  }
  if (g_section == 0) return g_hints[g_shelves[0].order[3]].bought != 1;
  if (g_section == 2) {
    const Item& it = g_extras[g_shelves[2].order[3]];
    return ((word(kExtraOwned) >> (it.id & 0x3F)) & 1) && it.bought != 1;
  }
  return false;
}

// 800E2770: the players' types (+0x1074, -1 for none) and their pad bits (+0x20C 0x1000000) for the menu's icons.
void player_icons() {
  for (int i = 0; i < 2; ++i) {
    const Creature* c = g_players[i];
    g_ptype[i] = c ? c->type : -1;
    g_pshown[i] = c && (c->f20c & 0x1000000u);
  }
}

// The close (800B299C): the reopen wait 0.6 s (DAT_801A03B0), wait for the players to step off, the HUD's studs
// total timer 2 (DAT_801A03B4), the menu's cursor saved (80078E90: menu 22 keeps none), the stack emptied,
// DAT_8040AFA0 = 0.
void close_menu() {
  g_reopen = 0.6f;
  g_wait_off = 1;
  HudStudsTimerSet(2.0f);  // DAT_8040B0D0
  MenuReset();  // 80078E40
  HudBlinkReset();  // DAT_8040AFA0 = 0
  if (trace()) std::fprintf(stderr, "[shop] closed (studs %d)\n", studs());
}

}  // namespace

bool ShopOpen() { return g_open != 0; }

void ShopSetup(const LevelWorld& w) {  // 801474EC
  NuGScn* scene = w.scene.get();      // PTR_DAT_80409410 + 0x1C0
  NuGScn* things = ThingsScene();     // DAT_80408F60
  if (!gc::InitMemory()) return;
  const auto find = [](NuGScn* s, NuSpecial* sp, const char* n) {
    *sp = NuSpecial{};
    if (s) NuSpecialFind(s, sp, n, 1);  // 80012D00(.., 1)
  };
  for (Item& it : g_sections) it = Item{};
  const char* const names[4] = {"Hint", "Char", "Extra", "Code"};
  const char* const icons[4] = {"info", "padme_geo_icon", "tool_box", "shop_question"};
  const std::uint8_t kinds[4] = {1, 0, 3, 2};
  for (int i = 0; i < 4; ++i) {
    g_sections[i].kind = kinds[i];
    copy_str(g_sections[i].name, 0x40, names[i]);
    copy_str(g_sections[i].icon, 0x30, icons[i]);
    find(i < 2 ? things : scene, &g_sections[i].sp, icons[i]);
  }
  // The characters on sale: the hub table 801D53C8 from DAT_8040B054 (the record after type 0x5F) to its end
  // (DAT_8040B050): name = text 801D2DD0[type], icon = the special table's name (801D5AA4) of the type's icon id
  // (character +0x3E); the "<icon>1" special too (things); bought = 803E0460's bit; price +4; code +8.
  std::memset(g_codes, 0, sizeof g_codes);
  g_ncode_chars = g_ncodes = 0;
  const int first = CharHubCount();
  int end = 0;
  while (end < 0x3F && gc::load<std::uint8_t>(0x801D53C8u + std::uint32_t(end) * 12) != 0xFF) ++end;  // DAT_8040B050
  g_nchars = 0;
  int i = first;
  for (; i < end && g_nchars < 64; ++i) {
    const std::uint32_t r = 0x801D53C8u + std::uint32_t(i) * 12;
    const int type = gc::load<std::uint8_t>(r);
    Item& it = g_chars[g_nchars];
    it = Item{};
    it.id = std::uint16_t(type);
    it.kind = 0;
    it.bought = bit64(kCharBits, i - first) ? 1 : 0;
    const std::uint8_t* raw = Char(type).raw;
    const int text_id = int(std::uint32_t(raw[0]) << 24 | std::uint32_t(raw[1]) << 16 | std::uint32_t(raw[2]) << 8 | raw[3]);
    const int icon_id = std::int16_t(std::uint16_t(raw[0x3E] << 8 | raw[0x3F]));
    copy_str(it.name, 0x40, GameText(text_id));
    char ibuf[0x30];
    dol_str(icon_id >= 0 ? gc::load<std::uint32_t>(0x801D5AA4u + std::uint32_t(icon_id) * 8) : 0, ibuf, 0x30);
    copy_str(it.icon, 0x30, ibuf);
    char ibuf1[0x40];
    std::snprintf(ibuf1, sizeof ibuf1, "%s1", ibuf);
    find(things, &it.sp, ibuf);
    find(things, &it.sp2, ibuf1);
    it.price = int(gc::load<std::uint32_t>(r + 4));
    static char codes[64][8];
    dol_str(gc::load<std::uint32_t>(r + 8), codes[i - first], 8);
    g_codes[i - first] = codes[i - first];
    ++g_nchars;
  }
  g_ncode_chars = i - first;
  static char xcodes[10][8];
  for (int k = 0; k < 10; ++k) {
    dol_str(gc::load<std::uint32_t>(0x801D5998u + std::uint32_t(k) * 16), xcodes[k], 8);
    g_codes[g_ncode_chars + k] = xcodes[k];
  }
  g_ncodes = g_ncode_chars + 10;
  find(things, &g_back, "icon_back_neutral");
  find(scene, &g_info_blank, "info_blank");
  find(scene, &g_tool_blank, "tool_blank");
  find(scene, &g_code_blank, "code_blank");
  find(things, &g_question, "question_icon");
  const char* const arrows[4] = {"shop_arrow1", "shop_arrow2", "shop_arrow3", "shop_arrow4"};
  for (int k = 0; k < 4; ++k) {
    find(scene, &g_arrows[k], arrows[k]);
    if (NuSpecialExists(&g_arrows[k])) NuSpecialSetVisible(g_arrows[k], 0);  // drawn by the code entry only
  }
  // 8014728C: the ten extras (801D5994, 16 bytes: text id, code, price, icon): bought by 803E0468's bit (which sets
  // 803E0498's too); their "<icon>b" specials.
  const std::uint16_t xb = std::uint16_t(g_progress[kExtraBought] << 8 | g_progress[kExtraBought + 1]);
  for (int k = 0; k < 10; ++k) {
    const std::uint32_t e = 0x801D5994u + std::uint32_t(k) * 16;
    Item& it = g_extras[k];
    it = Item{};
    copy_str(it.name, 0x40, GameText(gc::load<std::uint16_t>(e)));
    dol_str(gc::load<std::uint32_t>(e + 12), it.icon, 0x30);
    find(scene, &it.sp, it.icon);
    it.id = std::uint16_t(k);
    it.kind = 3;
    if ((xb >> k) & 1) {
      it.bought = 1;
      set_word(kExtraOwned, word(kExtraOwned) | (1u << k));
    }
    it.price = int(gc::load<std::uint32_t>(e + 8));
  }
  g_nextras = 10;
  for (int k = 0; k < g_nextras; ++k) {
    char b[0x40];
    std::snprintf(b, sizeof b, "%sb", g_extras[k].icon);  // 801AF778
    find(scene, &g_extra_grey[k], b);
  }
  // 801473E8: the letters shop_a .. shop_z, shop_0 .. shop_9.
  int n = 0;
  for (int c = 'a'; c < 0x7B; ++c, ++n) {
    char b[16];
    std::snprintf(b, sizeof b, "shop_%c", c);
    find(scene, &g_letters[n], b);
  }
  for (int c = '0'; c < 0x3A; ++c, ++n) {
    char b[16];
    std::snprintf(b, sizeof b, "shop_%c", c);
    find(scene, &g_letters[n], b);
  }
  // The 13 hints: price 801E18C8 (free ones count as bought), bought = 803E0458's bit, their special the letter's.
  for (int k = 0; k < 13; ++k) {
    Item& it = g_hints[k];
    it = Item{};
    it.kind = 1;
    it.price = int(gc::load<std::uint32_t>(0x801E18C8u + std::uint32_t(k) * 4));
    it.id = std::uint16_t(k);
    it.bought = bit64(kHintBits, k) ? 1 : 0;
    if (it.price == 0) it.bought = 1;
    it.sp = g_letters[k];
  }
  g_nhints = 13;
  // shop_cam: the camera's points (DAT_8040B0A0 / A4).
  const NuSpline* cam = scene ? NuSplineFind(scene, "shop_cam") : nullptr;
  g_cam = cam && 2 <= cam->count;
  if (g_cam) cam->point(0, g_cam0), cam->point(1, g_cam1);
  // 801470B8: shelf_top (4), shelf_bottom (7), shelf_6 (6), copied when all three are there.
  const NuSpline* top_sp = scene ? NuSplineFind(scene, "shelf_top") : nullptr;
  const NuSpline* bot_sp = scene ? NuSplineFind(scene, "shelf_bottom") : nullptr;
  const NuSpline* six_sp = scene ? NuSplineFind(scene, "shelf_6") : nullptr;
  g_top_sp = top_sp;
  if (top_sp && bot_sp && six_sp) {
    std::memset(g_top, 0, sizeof g_top), std::memset(g_bottom, 0, sizeof g_bottom), std::memset(g_six, 0, sizeof g_six);
    // (The original copies each spline's count of points; the port stops at the arrays' sizes, 4 / 7 / 6.)
    for (int k = 0; k < top_sp->count && k < 4; ++k) top_sp->point(k, g_top[k]);
    for (int k = 0; k < bot_sp->count && k < 7; ++k) bot_sp->point(k, g_bottom[k]);
    for (int k = 0; k < six_sp->count && k < 6; ++k) six_sp->point(k, g_six[k]);
  }
  for (Shelf& s : g_shelves)
    for (int k = 0; k < 7; ++k) s.order[k] = k, std::memcpy(s.pos[k], g_bottom[k], sizeof s.pos[k]);
  // The animation values (DAT_80409BAC.. / 801AF85C..).
  const float rest[4] = {1.0f, 0.325f, 1.0f, 1.0f};  // DAT_80409BAC / B4 / B0 / B8
  const float mul[4] = {1.6f, 1.6f, 1.6f, 1.65f};    // DAT_80409BBC .. C8
  for (int k = 0; k < 4; ++k) g_s0[k] = rest[k], g_s1[k] = rest[k] * mul[k], g_s[k] = rest[k];
  const float raised[4] = {0.045f, 0.045f, 0.045f, 0.05f};  // DAT_80409BCC .. D8
  for (int k = 0; k < 4; ++k) g_h1[k] = raised[k], g_h0[k] = 0.0f, g_h[k] = 0.0f;
  g_big = 1.4f, g_rest = 1.0f;  // DAT_801AF860 + 801AF85C, DAT_801AF860
  g_slot_s[0] = g_rest, g_slot_s[1] = g_big, g_slot_s[2] = g_rest;
  g_slot_h[0] = 0.02f, g_slot_h[1] = 0.05f, g_slot_h[2] = 0.02f;  // DAT_801AF86C / 68
  g_hi = 0.05f, g_lo = 0.02f;
  g_section = 0;
  for (int k = 0; k < 6; ++k) g_ls[k] = 1.0f * 0.8f, g_lb[k] = 1.65f * 0.8f, g_l[k] = 1.0f * 0.8f;  // DAT_801AF870
  // (DAT_8040B29C: the shop characters' types kept in the world arena (+0x184) for other code: not read by the port.)
  // Test hook (not in the original): LSW_SHOP_STUDS=<n> adds studs.
  if (const char* e = std::getenv("LSW_SHOP_STUDS")) ProgressStudsAdd(std::atoi(e));
  if (trace())
    std::fprintf(stderr, "[shop] setup: %d characters (from %d), %d extras, %d hints, %d codes, shop_cam %d, shelves %d\n",
                 g_nchars, first, g_nextras, g_nhints, g_ncodes, int(g_cam), int(top_sp && bot_sp && six_sp));
}

void ShopHubUpdate(const LevelWorld&) {  // 800C8014's shop part
  Creature* dexter = nullptr;
  if (g_open == 0) dexter = CreatureFindType(0x6A, 0, false);  // 800D515C(0x6A, 0, 0)
  if (static bool once = false; dexter && !once && std::getenv("LSW_TRACE_HUB_STUDS")) {  // (not in the original)
    once = true;
    std::fprintf(stderr, "[shop] keeper (type 0x6A) at %.2f %.2f %.2f\n", dexter->mid[0], dexter->mid[1], dexter->mid[2]);
  }
  else HudStudsTimerSet(1.0f);
  bool on = false;
  for (int i = 0; i < 2; ++i) {
    const Creature* c = g_players[i];
    if (!c || !(c->f20c & 0x1000000u)) continue;
    if (dexter) {
      const float dx = c->mid[0] - dexter->mid[0], dy = c->mid[1] - dexter->mid[1], dz = c->mid[2] - dexter->mid[2];
      if (dx * dx + dy * dy + dz * dz < 6.25f) HudStudsTimerSet(1.0f);  // 8000CD08 (squared), DAT_80409370
    }
    if (c->grounded != 0 && c->ai.state == -1 && c->surface == 0x1B) on = true;
  }
  // Test hook (not in the original): LSW_SHOP_OPEN=<n> stands a player on the counter from the n-th hub update.
  static const char* test = std::getenv("LSW_SHOP_OPEN");
  static long updates = 0;
  if (test && std::atol(test) <= ++updates && g_open == 0 && g_wait_off == 0) on = true;
  if (g_wait_off == 0) {
    if (g_reopen <= 0.0f) {
      if (MenuCurrent() == -1 && on) {
        std::memcpy(g_copy, g_progress, sizeof g_copy);  // 803E8430
        g_open = 1;
        player_icons();  // 800E2770
        MenuSet(0x16, -1);
        g_fade = 0.0f;
        g_saving = 0;
        if (trace()) std::fprintf(stderr, "[shop] opened (studs %d)\n", studs());
      }
    } else {
      g_reopen -= g_frame_dt;
    }
  } else if (!on) {
    g_wait_off = 0;
  }
}

void ShopMenuUpdate(MenuRecord* m) {  // 800B299C
  if (g_saving == 0) {
    if (machine(m)) {
      sound("menuBack");
      g_open = 0;
      g_fade = 0.0f;
      if (std::memcmp(g_copy, g_progress, sizeof g_copy) == 0 || ApiSaveAuto() != 0) {
        close_menu();
      } else {
        // The progress changed: the save menu (1000) with DAT_80409124 = 1; its return closes the shop.
        g_saving = 1;
        MenuSet(1000, -1);
      }
    }
  } else {
    close_menu();
    g_saving = 0;
  }
}

void ShopMenuDraw(MenuRecord*) {  // 800B359C's text part: 8014BD40, the prompts
  if (g_text_counting) return;
  int ta = -1, tc = -1;
  float a = 1.0f;
  if (g_state == State::Top) ta = 0x2D6, tc = 0x2C5;
  else if (g_state == State::Shelf) {
    ta = 0x342;
    if (!can_buy()) a = 0.5f;  // DAT_801AF9AC
    tc = 0x2D7;
  } else if (g_state == State::Code) {
    ta = 0x2D6, tc = 0x2D7;
  }
  if (ta != -1 || tc != -1) HudPrompts(a, a, g_pshown[0], ta, -1, tc, g_pshown[1], ta, -1, tc);  // 800D6C50
}

void ShopMenuDraw3D(const LevelWorld& w) {  // 800B359C's icons: 800D6968 for each player (alpha 1 shown, else 0.25)
  const float a0 = g_pshown[0] ? 1.0f : 0.25f, a1 = g_pshown[1] ? 1.0f : 0.25f;  // DAT_801A044C, DAT_804094A8
  HudIcon(w, -0.775f, 0.745f, 0.0f, 0.16f, a0, a0, g_ptype[0], 0xC9, true);  // DAT_804094DC / D0 / D8
  HudIcon(w, 0.775f, 0.745f, 0.0f, 0.16f, a1, a1, g_ptype[1], 200, true);
}

void ShopDraw3D() {  // 8014BCCC
  if (g_draw2 == Draw::ShelfModels) shelf_models();  // 8014BE90 -> 8014ABAC
  else if (g_draw2 == Draw::CodeModels) code_models();  // 8014A590
  signs();  // 8014A040
}

void ShopDraw2D(int phase) {  // 8014BD04 (DAT_8040A7A8)
  if (g_draw == Draw::ShelfText) shelf_text(phase);
  else if (phase != 1) return;
  else if (g_draw == Draw::TopText) top_text();
  else if (g_draw == Draw::CodeText) code_text();
}

bool ShopCameraActive() { return g_open != 0 && g_cam; }

void ShopCameraPoints(float eye[3], float at[3]) {  // shop_cam point 0; 8014BE18
  for (int k = 0; k < 3; ++k) eye[k] = g_cam0[k];
  if (g_state == State::Top && g_top_sp && g_section != -1 && g_section < g_top_sp->count) {
    g_top_sp->point(g_section, at);
    return;
  }
  for (int k = 0; k < 3; ++k) at[k] = g_cam1[k];
}

void ShopReopenClear() { g_reopen = 0.0f; }  // (800B9E4C: DAT_8040B0C8 = 0.0)

bool ExtraOwned(int k) {
  // Test hook (not in the original): LSW_EXTRAS_OWNED=<mask> counts those extras as owned.
  static const unsigned forced = std::getenv("LSW_EXTRAS_OWNED") ? unsigned(std::strtoul(std::getenv("LSW_EXTRAS_OWNED"), nullptr, 0)) : 0u;
  return k >= 0 && k < 10 && (((word(kExtraOwned) | forced) >> (k & 0x3F)) & 1);
}
bool ExtraOn(int k) {
  return k >= 0 && k < 10 && gc::InitMemory() && gc::load<std::uint8_t>(0x801D5996u + std::uint32_t(k) * 16u) != 0;
}
void ExtraSet(int k, bool on) {
  if (k >= 0 && k < 10 && gc::InitMemory()) gc::store<std::uint8_t>(0x801D5996u + std::uint32_t(k) * 16u, on ? 1 : 0);
}
int ExtraText(int k) { return gc::InitMemory() ? int(gc::load<std::uint16_t>(0x801D5994u + std::uint32_t(k) * 16u)) : -1; }

}  // namespace lsw
