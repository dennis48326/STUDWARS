// lego: Dexter's shop (port; the original's shop.c, 80147088..8014BE90, with its menu glue 800B299C / 800B359C
// and the hub's opening test in 800C8014). The shop is menu 22: a state machine (801492C4) over the top menu
// (80148CC4: four sections on shelf_top), a shelf carousel (801486FC: seven slots on shelf_bottom for hints,
// characters and extras) and the code entry (80149420: six letters on shelf_6). It draws in the hub's level
// callbacks: the models from Map_E's draw (+0x28, 800CF214 -> 8014BCCC), the texts from its 2D callback (+0x2C,
// 800C88E0 -> 8014BD04), the players' icons and prompts from the menu's draw. The camera is mode 11.
#pragma once
#include <cstdint>

namespace lsw {

struct LevelWorld;
struct MenuRecord;

// 801474EC (from the Map_E start 800C7DB4): the shop's records, specials, codes, splines and animation values.
void ShopSetup(const LevelWorld& w);
// 800C8014's shop part (Map_E's update): the shop opens (menu 22) when a player stands on the counter's floor
// (surface 0x1B) in the plain state, no menu is up and the reopen timer has run out.
void ShopHubUpdate(const LevelWorld& w);
// Menu 22: 800B299C (update) and 800B359C (draw; the port's phase 1: the prompts; ShopMenuDraw3D in phase 0:
// the players' icons).
void ShopMenuUpdate(MenuRecord* m);
void ShopMenuDraw(MenuRecord* m);
void ShopMenuDraw3D(const LevelWorld& w);
// 8014BCCC (from Map_E's draw 800CF214): the open state's models (shelf or code letters), then the sections' signs
// (drawn whether the shop is open or not).
void ShopDraw3D();
// 8014BD04 (from Map_E's 2D callback 800C88E0): the open state's texts (the port's phase 1) and the price's studs
// (phase 0).
void ShopDraw2D(int phase);
// Camera mode 11 (800AD4C4): DAT_80409B98 with the shop_cam points (DAT_8040B0A0 / A4).
bool ShopCameraActive();
// Mode 11's eye base (shop_cam point 0) and target (8014BE18: the shelf_top point of the section on the top menu,
// else shop_cam point 1).
void ShopCameraPoints(float eye[3], float at[3]);
// DAT_80409B98: the shop is open.
bool ShopOpen();

// The ten extras (801D5994 + k x 16: +0 text id, +2 the "on" byte, +4 code, +8 price, +0xC icon). ExtraOwned: bit k of
// 803E0498 (bought or found). ExtraOn: the on byte (0 in the data; toggled by the extras menu 800B0B64).
bool ExtraOwned(int k);
bool ExtraOn(int k);
void ExtraSet(int k, bool on);
int ExtraText(int k);

// 800B9E4C after a world start: DAT_8040B0C8 (this module's reopen timer; also the level end timer) = 0.0.
void ShopReopenClear();

}  // namespace lsw
