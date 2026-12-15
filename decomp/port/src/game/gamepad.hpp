// lego: the game's pad records (803D9A58 / 803D9AB4, 0x5C bytes each, port): 8009ED84 fills one a frame
// from its Nu pad (record +0x00, from NuInitHardware 80038A98) for the menus and the player:
//   +0x04 held buttons (Nu pad +0x5C), +0x08 pressed (+0x64), +0x0C main stick directions (1 up, 2 down,
//   4 left, 8 right: byte - 127.5 past 85), +0x10 newly pushed directions, +0x14 last frame's, +0x18 / +0x1C
//   / +0x20 the same for the C stick, +0x24 byte "read" (1 when the pad was read).
#pragma once
#include <cstdint>

namespace lsw {

struct NuPad;

struct GamePad {
  NuPad* pad = nullptr;            // +0x00
  std::uint32_t held = 0;          // +0x04
  std::uint32_t pressed = 0;       // +0x08
  std::uint32_t dirs = 0;          // +0x0C
  std::uint32_t dirs_new = 0;      // +0x10
  std::uint32_t dirs_prev = 0;     // +0x14
  std::uint32_t cdirs = 0;         // +0x18
  std::uint32_t cdirs_new = 0;     // +0x1C
  std::uint32_t cdirs_prev = 0;    // +0x20
  std::uint8_t read = 0;           // +0x24
  // The player's controls (800A696C, on play levels):
  std::uint8_t mode = 0;           // +0x25 (1 d-pad, 2 main stick: the last one moved)
  std::int16_t angle = 0;          // +0x26 (the stick's direction, NuAtan2D(x, z); 0 = up)
  float speed = 0.0f;              // +0x28 (info +0x10 / +0x14 / +0x18 by how far the stick is pushed; 0)
  float x = 0.0f, z = 0.0f;        // +0x2C / +0x30 (-1..1; z up)
  float last_speed = 0.0f;         // +0x34 (the last speed > 0: the anims' speed)
  float prev_speed = 0.0f;         // +0x38
  // +0x40: the pad's rumble record (0x14 bytes, the layout of 801DCFC8's): cleared by 800A30A8 (+0x40..+0x4C =
  // DAT_8019FB18, 0) and 800ABF60, aged by 800ABD50 (= 800ABF7C inlined). Nothing else writes it: always 0.
  float rumble_strength = 0.0f;    // +0x40
  float rumble_time = 0.0f;        // +0x44 (counts down)
  float rumble_dur = 0.0f;         // +0x48
  float rumble_buzz = 0.0f;        // +0x4C (counts down)
  std::uint8_t rumble_pulses = 0;  // +0x50 (counts down a frame each)
  void* target = nullptr;          // +0x54 (a point to turn to)
  std::int16_t prev_angle = 0;     // +0x58
  std::uint16_t flags = 0;         // +0x5A (0x4000 no move, 0x1000, 0x2000)
};

// 800ABF60(pad + 0x40): the rumble record cleared (+0x10 = 0, +0x04 / +0x0C = DAT_8019FEDC, 0).
void GamePadRumbleClear(GamePad& g);
// 800ABD50(c) on c's pad record (800ABF7C's body): +0x4C and +0x44 count down by the frame time (DAT_80408E9C) while
// above 0 (DAT_8019FEA8), +0x50 by one while nonzero. Called for a pad-controlled player (+0x20C 0x1000000, a Nu pad)
// each frame: from 800D197C before the free-play switch, and from 8009FB78 instead of 800D197C during a minicut.
void GamePadRumbleAge(GamePad& g, float dt);

// The 0x40 records at 803D9A58 (0x5C apart): AddCreature gives each creature the first one not in use (+0x58 bit
// 0x8000, the port's flags 0x8000); 800D05E0 frees it. Records 0 and 1 are the two pads' (NuInitHardware 80038A98
// hands them their Nu pads), so the first two creatures added, the players, get the pads.
constexpr int kGamePadRecords = 0x40;
// Record i (0 / 1: the pads).
GamePad& GamePadRecord(int i);
// AddCreature's loop (800A55D4): the first record not in use, marked in use; null when all are.
GamePad* GamePadAlloc();
// 8009ED84 (titles / status screens / front end: the whole pad is read; on play levels the player's
// character decides, not ported: read as well). 0 = not read, 1 = read.
int GamePadUpdate(int i);
// DAT_80408FA0: set around 800A1BD4 by the loading screen's crawl loop (800CA4AC): every pad read in full (mode 1),
// whatever the level's players.
void GamePadReadAllSet(bool on);
// 800A1B50(i, need_read): the "controller removed" test: true when (need_read is 0 or record i was read, +0x24),
// its Nu pad's +0x6C has no bit 0x20000000, no attract demo (DAT_80408FE0) and the menu (800B2ED4) is not 1
// or 0x1A. The bit is always set (nupad.hpp), so it is false in this build.
bool GamePadRemoved(int i, int need_read);

}  // namespace lsw
