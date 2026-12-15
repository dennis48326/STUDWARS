// See gamepad.hpp.
#include "game/camera.hpp"
#include "game/gamepad.hpp"
#include "game/level.hpp"
#include "game/creature.hpp"
#include "game/gamemenu.hpp"

#include "lsw/port.hpp"
#include "nu2/nupad.hpp"

namespace lsw {

namespace {

GamePad g_pads[kGamePadRecords];  // 803D9A58

// The direction bits of a stick byte pair (x: 4 / 8, y: 1 / 2), dead zone 85 around 127.5 (DAT_8019EAD8 / AE8).
std::uint32_t dirs(std::uint8_t x, std::uint8_t y) {
  std::uint32_t d = 0;
  const float fx = float(x) - 127.5f, fy = float(y) - 127.5f;
  if (fx < -85.0f) d = 4;
  else if (fx > 85.0f) d = 8;
  if (fy < -85.0f) d |= 1;
  else if (fy > 85.0f) d |= 2;
  return d;
}

}  // namespace

GamePad& GamePadRecord(int i) {
  if (i < 2 && !g_pads[i].pad) g_pads[i].pad = NuPadGet(i);  // (NuInitHardware 80038A98 hands the records out)
  return g_pads[i];
}

GamePad* GamePadAlloc() {
  for (int i = 0; i < kGamePadRecords; ++i) {
    GamePad& g = GamePadRecord(i);
    if (g.flags & 0x8000) continue;
    g.flags |= 0x8000;
    return &g;
  }
  return nullptr;
}

namespace {
bool g_read_all = false;  // DAT_80408FA0
}  // namespace
void GamePadReadAllSet(bool on) { g_read_all = on; }

int GamePadUpdate(int i) {  // 8009ED84
  GamePad& g = GamePadRecord(i);
  // Read mode: 0 while the screen fades to a level (DAT_80409118) or in area 0x15's intro; 1 on titles,
  // status screens and the front end; on play levels 1 / 2 by the player's character (801D5338: 2 = only
  // Start, for a player not in the game). The fade and characters are not ported: 1.
  // Ported now (not the fade): on a play level (not 0x7C / 0x7D / 0x7E, not entry flag 0x4000) slot i's character
  // decides: none 0, a player 1, else 2 (the slot count DAT_80409128 taken as 2). With DAT_80408FA0 (the crawl): 1.
  int mode = 1;
  if (MapIntroActive()) {
    mode = 0;  // DAT_80409118 (the New Game intro)
  } else if (const LevelWorld* w = CurrentWorld();
      !g_read_all && w && w->level != 0x7C && w->level != 0x7D && w->level != 0x7E && !(w->flags & 0x4000) && w->entry &&
      !(w->entry->flags() & 0x4000)) {
    const Creature* c = i < 2 ? g_players[i] : nullptr;
    mode = !c ? 0 : (c->f20c & 0x1000000u) ? 1 : 2;
  }
  g.dirs = g.dirs_new = g.cdirs = g.cdirs_new = 0;
  g.held = g.pressed = 0;
  if (!g.pad) return 0;
  if (!NuPadUpdate(g.pad)) return 0;  // 800395E8
  if (mode == 0) return 0;
  if (mode == 2) {  // only Start (Nu pad +0x64 0x4000)
    g.pressed |= g.pad->pressed & 0x4000u;
    return 2;
  }
  const std::uint32_t d = dirs(g.pad->lx, g.pad->ly);
  g.dirs_new = d & ~g.dirs_prev;
  g.dirs = d, g.dirs_prev = d;
  const std::uint32_t c = dirs(g.pad->rx, g.pad->ry);
  g.read = 1;
  g.cdirs_new = c & ~g.cdirs_prev;
  g.cdirs = c, g.cdirs_prev = c;
  g.held = g.pad->held;        // Nu pad +0x5C
  g.pressed = g.pad->pressed;  // Nu pad +0x64
  return 1;
}

bool GamePadRemoved(int i, int need_read) {  // 800A1B50
  const GamePad& g = GamePadRecord(i);
  if (need_read != 0 && g.read == 0) return false;
  if (g.pad && (g.pad->flags & 0x20000000u)) return false;  // (lwz +0x6C through the record's pad pointer)
  constexpr bool attract_demo = false;  // DAT_80408FE0: set only by a boot path not taken (800A0B94 / 800DA5A8)
  if (attract_demo) return false;
  const int menu = MenuCurrent();  // 800B2ED4
  return menu != 1 && menu != 0x1A;
}

void GamePadRumbleClear(GamePad& g) {  // 800ABF60
  g.rumble_pulses = 0;
  g.rumble_time = 0.0f;  // DAT_8019FEDC
  g.rumble_buzz = 0.0f;
}

void GamePadRumbleAge(GamePad& g, float dt) {  // 800ABD50 / 800ABF7C
  if (0.0f < g.rumble_buzz) g.rumble_buzz -= dt;  // DAT_8019FEA8
  if (0.0f < g.rumble_time) g.rumble_time -= dt;
  if (g.rumble_pulses) --g.rumble_pulses;
}

}  // namespace lsw
