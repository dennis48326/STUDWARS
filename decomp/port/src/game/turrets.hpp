// turret.c (port): the level's turrets, world +0x578 = {int count; 32 records of 0x78 bytes} (+0xF04 the scene).
// A turret is a scene special that turns (yaw, then pitch, from its base pose) toward the nearest player in view
// range, or toward a point a level sets for the frame (80140918), and fires blaster bolts (800B6D94).
//
// Level load (800CAEC0): 8014068C allocates the list unless the level entry has flags 0x5000; ConfigureLevel
// (8010CD84) reads "turret_start .. turret_end" blocks (after its teleport section) and adds a record per block
// (8014072C). The world start (800CB8F0) gives each its terrain platform (801407F8). Each mode start (800B4DF0)
// resets them (801403BC: base pose, hit points, flags; the level's saved destroyed bits). The game update
// (8009FB78) turns and fires them (8013FCA0). A bolt on a turret's platform hits it (800B5F34 -> 801408D4 ->
// 80140504). The level end (800CCAFC) saves the destroyed ones (8014093C).
#pragma once
#include <cstdint>
#include <vector>

#include "nu2/nuspecial.hpp"

namespace lsw {

struct LevelWorld;

struct Turret {
  char name[16] = {};          // +0x08 (name=", up to 15 characters)
  NuSpecial sp;                // +0x18 (obj=": 80012D00)
  int rot_x = 0;               // +0x24: the pitch now (u16 angle)
  int max_x = 0, min_x = 0;    // +0x28 / +0x2C (0: no limit; degrees x 182.04445)
  int rot_y = 0;               // +0x30: the yaw now
  int max_y = 0, min_y = 0;    // +0x34 / +0x38
  int disabled_x = 0, disabled_y = 0;  // +0x3C / +0x40: the pose while disabled (flag 0x40)
  float offset[2][3] = {};     // +0x44 / +0x50: the muzzles in the turret's frame (turned half round)
  float timer = 0.0f;          // +0x5C: to the next shot
  float interval = 1.0f;       // +0x60 (fire_interval=; DAT_801AF010)
  float view_range = 70.0f;    // +0x64 (view_range=; DAT_801AF014)
  float fire_range = 50.0f;    // +0x68 (fire_range=; DAT_801AF018)
  std::int16_t platform = 0;   // +0x6C: its terrain platform (801407F8: 8005A5F8 of 800135B0's id)
  std::uint16_t flags = 0;     // +0x6E: 1 inactive, 2 no x rot (the pitch only for the bolts), 4 snap rot,
                               //        8 two muzzles, 0x10 can hit platforms, 0x20 disables (not destroyed),
                               //        0x40 disabled, 0x80 destroyed, 0x100 predictive
  std::uint16_t flags0 = 0;    // +0x70: the flags as configured (the reset's)
  std::uint8_t x72 = 0;        // +0x72 (8014072C's third argument: 0)
  std::uint8_t hp = 1;         // +0x73
  std::uint8_t hp0 = 1;        // +0x74: as configured
  std::uint8_t type = 0;       // +0x75: the bolt kind (TUSKENRAIDER 6, SPACESHIP 1, BADGUY 3, else 0)
  std::int16_t sfx = -1;       // +0x76: sfx_fire=" (8006B244)
};

// ConfigureLevel's turret section (8010CD84, after the teleports): world +0x578.
void TurretsConfigure(LevelWorld& w);
void TurretsClear();
std::vector<Turret>& Turrets();
bool TurretsAllocated();  // world +0x578 != 0
void TurretsAllocate();   // 8014068C (800CAEC0, when the level entry has no flags 0x5000)
// 801407F8 (the world start): each turret's terrain platform.
void TurretsWorldStart(const LevelWorld& w);
// 801403BC (800B4DF0, a mode start after a world start).
void TurretsModeStart(const LevelWorld& w);
// 8014093C (800CCAFC, the level end): the destroyed ones saved in the level's state record (+0xD8).
void TurretsStore(const LevelWorld& w);
// 8013FCA0(dt) (8009FB78, after 8012228C, when world +0x578).
void TurretsUpdate(const LevelWorld& w, float dt);
// 8014085C: by name (case folded), null none. 801408D4: by terrain platform.
Turret* TurretFind(const char* name);
Turret* TurretOnPlatform(int platform);
// 80140504(t, bolt position, player): a bolt hit (true: the turret took it).
void TurretHit(Turret& t, const float pos[3], int player);
// 80140918: the point the turrets aim at this frame (DAT_801E1774..7C; cleared after each update).
void TurretsTarget(const float p[3]);

// The world slots (not in the original's shape): the original keeps this module's per-level data in the world
// record (two of them, PTR_DAT_80409410 / 80409414); the port keeps it in globals and moves it to and from a
// stash per world slot when the current world changes (load_level). Reset = the state before a load.
void TurretsWorldSwitch(int from, int to);
void TurretsWorldReset();
}  // namespace lsw
