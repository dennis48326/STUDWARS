// The players' HUD (lego hud: 800D756C and its drawers 800D6968 / 800D7B64), its fades (800D64B0 / 800D97BC)
// and clocks. The HUD is drawn in the frame's 2D pass (800D8038; main.cpp pass_2d): the icons, hearts and the
// stud icon are specials of stuff\things.gsc placed in the frame camera's frame (m x 80023D8C), the "Press
// START" line and the studs count are game text.
#pragma once
#include <cstdint>

namespace lsw {

struct LevelWorld;
struct Creature;

// 800D97BC (from the mode start 800B44EC and the level load 800A0844): the HUD fades back to 0 (the slide-ins
// start hidden) and to 1 for the two hidden-at-0 ones.
void HudReset();
// 800B44EC's part: each player's stud icon (AI +0x148) is one of the three coins of table 801E15E8 (silver,
// gold, blue), picked with the HUD's random (DAT_804096F4).
void HudModeStart();
// 800B44EC: DAT_8040B104 (the minikits shown found) = the area's found count (803E03AC + area x 8) with an area
// record (world +0x1AC), else 0.
void HudKitsModeStart(const LevelWorld& w);
// 800C9238 (from the main loop when the area changes): DAT_8040B1A8 (the true-jedi target reached) = 0, and its
// 800C910C: DAT_8040B104 (the minikits found here) = 0.
void HudAreaStart();
// 800B3980's part: the clocks DAT_8040AFA0 and 803E8394 advance by dt; 800D64B0 the fades.
void HudTick(const LevelWorld& w, float dt);
// 800D756C(menu): the players' HUD. Phase 0 draws its specials (display lists), phase 1 its text.
void HudPlayersDraw(const LevelWorld& w, int menu, int phase);
// 800D95B8(c): a boss's icon (back 0xCA) and hearts at the top centre (the level 2D callbacks; specials: phase 0).
void HudBossDraw(const LevelWorld& w, const Creature& c);
// 800D963C(types, dim, n): with no screen wipe, n character icons in a row centred at the top (back 0xCA), each
// dimmed to 0.25 where dim[i] is set (Kashyyyk_A's Wookiees; specials: phase 0).
void HudIconRow(const LevelWorld& w, const std::int16_t* types, const std::uint8_t* dim, int n);

// The HUD's fly-to items (803FD4E0: 64 records of 0x9C, made by 800D5680): a special (or a text) that moves from a
// point (a world point projected at its first draw with flag 1) to a screen point, scaling, over a time. A stud
// picked up flies to the player's counter this way and is counted when it arrives (800D59F0).
struct HudFlyer {
  const char* text_ptr = nullptr;  // +0x00 (flag 0x2000: the caller's text)
  char text[32] = {};              // +0x04
  float from[3] = {};              // +0x24
  float to[3] = {};                // +0x30 (screen: x / y -1..1, z the camera frame's depth)
  float pos[3] = {};               // +0x3C (the world point; the eased point with flag 0x10)
  float screen[3] = {};            // +0x48 (the start on the screen: projected (flag 1) or +0x3C)
  float s0 = 0, s1 = 0;            // +0x54 / +0x58: the start and end scales
  float s = 0;                     // +0x5C (the eased scale with flag 0x40)
  float s_screen = 0;              // +0x60 (flag 4: the world size on the screen)
  float t = 0, dur = 0;            // +0x64 / +0x68
  float x6c = 0, x70 = 0;          // +0x6C / +0x70: added to x / z at the draw
  float x74 = 1.0f;                // +0x74
  float delay = 0;                 // +0x78: counts down before it starts
  std::uint16_t flags = 0;         // +0x7C
  std::uint16_t rx = 0, ry = 0, rz = 0;  // +0x7E / +0x80 / +0x82 (800D0374 order 2)
  std::uint16_t value = 0;         // +0x84 (studs)
  std::int16_t special = -1;       // +0x86 (world +0x76C index; -1 the text)
  std::uint8_t r = 0, g = 0, b = 0;  // +0x88..
  std::uint8_t active = 0;         // +0x8B
  std::uint8_t projected = 0;      // +0x8C
  std::uint8_t done = 0;           // +0x8D
  std::uint8_t behind = 0;         // +0x8E (behind the camera at the projection)
  std::uint8_t style = 0;          // +0x8F (the text's flags)
  std::uint8_t alpha = 0x80;       // +0x90
  std::int8_t x91 = -1;            // +0x91 (-2: 800CC450 at the end; else != -1: 8011E9C4; always -1 as shipped)
  std::int8_t player = -1;         // +0x92
  std::int8_t x93 = -1;            // +0x93 (5: the target x from DAT_80409518[player])
  void (*tick)(HudFlyer&) = nullptr;  // +0x94 (each update)
  void (*end)(HudFlyer&) = nullptr;   // +0x98 (at the end)
};
// The values 800D5680 takes from globals (reset after each call, but the tick callback DAT_8040B1C8 is kept).
struct HudFlyerNext {
  std::int8_t x91 = -1;            // DAT_80409484
  std::uint8_t style = 0;          // DAT_80409488
  int special = -1;                // DAT_8040948C
  int player = -1;                 // DAT_80409490
  int value = 0;                   // DAT_80409494
  float x6c = 0, x70 = 0;          // DAT_80409498 / DAT_8040949C
  void (*tick)(HudFlyer&) = nullptr;  // DAT_8040B1C8 (not reset)
  void (*end)(HudFlyer&) = nullptr;   // DAT_8040B1CC
  std::int8_t x93 = -1;            // DAT_8040B1D0
  float delay = 0;                 // DAT_8040B1D4
};
HudFlyerNext& HudFlyerArgs();
// 800D5680(s0, s1, dur, text, from, to (null: from), r, g, b, flags): a record (the next free one from the last
// used, else the active one furthest on, unless flag 0x1000), null when none or its special / text is missing.
HudFlyer* HudFlyerAdd(float s0, float s1, float dur, const char* text, const float from[3], const float* to,
                      int r, int g, int b, unsigned flags);
// 800D5EC8 (the 2D pass's start): the flag-1 records' world points projected once.
void HudFlyersProject();
// 800D6028: the records drawn (phase 0 the specials, 1 the texts).
void HudFlyersDraw(const LevelWorld& w, int phase);
// The bar's timer DAT_8040B1C4 (set by stud pick-ups: DAT_80409A0C + 1).
void HudBarTimerSet(float t);
// 800D407C, a player's studs lost: DAT_8040B1BC = 1, DAT_8040B1C0 = 1.5, DAT_8040B1C4 = 1.
void HudStudsLost();
// 800D97F8 (the main loop's mode start, after 800AFF58): every flyer stopped (+0x8B = 0; the rest of each record
// kept), DAT_80409484 (the next one's +0x91) = -1.
void HudFlyersClear();
// 800D9824(kind, clear): a flyer in use with +0x93 == kind (with clear: each such one stopped).
bool HudFlyersOfKind(int kind, bool clear);
// DAT_8040B1A8 (the true-jedi studs reached) / DAT_8040B1A4 (minikits picked up on the level).
int HudJediDone();
int HudKitsLevel();
// 80409518[player]: the x a flyer with +0x93 == 5 flies to.
float HudPlayerTargetX(int player);
// The drawers the status screen (800DD1C8) shares. 800D6968: a character's icon on its back (back 0xC8 / 0xC9 / 0xCA;
// type -1 the question icon). 800D7274: the true-jedi bar. 801417E0: the minikit count (phase 0 the special, 1 the
// text). 800E33CC: commas. 800D9264: a world special at a screen point (no turn).
void HudIcon(const LevelWorld& w, float x, float y, float z, float scale, float a_icon, float a_back, int type,
             int back, bool show);
// 800D6968 with DAT_804094EC set (the loading screen 8009D5D0): the specials found by name in things.gsc, no world.
void HudIconThings(float x, float y, float z, float scale, float a_icon, float a_back, int type, int back, bool show);
void HudJediBar(const LevelWorld& w, float x, float y, float scale, float scale2, int have, int target);
void HudKitsDraw(const LevelWorld& w, float show, float scale, int have, int total, int phase);
void HudCommas(const char* in, char* out);
// DAT_8040B1D8: the studs count's scale (1.5 at a pick-up, back to 1).
float HudStudsScale();
// DAT_8040B0D0: the hub's studs total timer (2 at a stud pick-up in the hub or the shop's close, 1 while the shop is
// open or a player is near its keeper); while it runs the total shows (fade DAT_8040A6C4, 800D64B0).
void HudStudsTimerSet(float t);
// 800D8038's hub part: in area 0x15 with level flags 0x4002 and no wipe, the studs total (800D6F58) sliding in from
// the top by the fade DAT_8040A6C4.
void HudHubStudsDraw(const LevelWorld& w, int phase);
// DAT_8040AFA0 = 0 (the shop's close, 800B299C).
void HudBlinkReset();
// DAT_8040A6C0: the minikit count's slide-in (0..1).
float HudKitsShow();
// 800D8B70's turned special at a screen point (scale s, yaw).
void HudSpecialTurned(const LevelWorld& w, int idx, float x, float y, float z, float s, std::uint32_t yaw);
void HudSpecialAt(const LevelWorld& w, int idx, float x, float y, float z, float sx, float sy, float sz, float alpha);
// 800D93AC: a special at a screen point, scaled and turned (order 2: y, z, then x).
void HudSpecialRotated(const LevelWorld& w, int idx, float x, float y, float z, float sx, float sy, float sz,
                       std::uint32_t rx, std::uint32_t ry, std::uint32_t rz);
// 800E2220(x, show, have, total): a minikit count's text and its turning model.
void HudKitsCountText(float x, float show, int have, int total);
void HudKitsCountModel(const LevelWorld& w, float x, float show);
// 800D6F58(y, scale, show, value, set_target): the studs total and its two studs (phase 0 the studs, 1 the text);
// with set_target the fly-to target x (DAT_80409518) follows the left stud.
void HudStudsTotal(const LevelWorld& w, float y, float scale, float show, int value, bool set_target, int phase);
// 800AAF44(y, scale, show, 0, 0): the character grid (icons; the slots' places kept, 803E808C / 90).
void HudCharGrid(const LevelWorld& w, float y, float scale, float show, const std::uint8_t* list = nullptr,
                 bool skip = false);
bool HudGridPlace(int i, float& x, float& y);
// 8014165C(pos): a minikit picked up at pos: a fly-to item to the count (special 0xEA, turning by 80141D64), the
// count's timer (DAT_8040B1E0 = 2), the area's found count (803E03AC + area x 8) up to its minikits, effect 0x11.
void HudMinikitPickup(const LevelWorld& w, const float pos[3]);

// 800D7ED8(value, pulse, reset): the level countdown's number. DAT_80409558 its scale (eased back to 1 at 2 a
// second; pulse: 2), DAT_8040955C its alpha (rising to 1 at 2 a second); reset: scale 1, alpha 0, nothing drawn.
// With no screen wipe (DAT_80408F00 -0.1): "%d" centred at (0, 0.6125), scale 0.75 x the scale, colour (255, 0, 255), alpha x 128.
void HudCountdown(int value, int pulse, int reset);
// The countdown's scale / alpha written by level code (DAT_80409558 / 5C).
void HudCountdownSet(float scale, float alpha);
void HudCountdownPulse(float scale);

// DAT_8040B104 = 0 (800C910C with its restore: the minikits found on this level).
void HudKitsFoundReset();

}  // namespace lsw
