// gameapi obstacle.c (8010403C .. 801093A4): the level's obstacles, doors and gadgets made of scene specials.
// The list is built by ConfigureLevel (config.c 8010CD84) from the config text's "obstacle_start ...
// obstacle_end" blocks into world +0x238 (count +0x23C, at most 0x100). The original packs the records
// end to end in the level arena (+0x1C = record size 0xA8 + parts x 0x34); the port keeps a vector.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "nu2/nuspecial.hpp"

namespace lsw {

struct Creature;
struct LevelWorld;
struct NuSpline;

struct ObstaclePart {          // 0x34 bytes at record +0xA8 + i x 0x34
  NuSpecial sp;                // +0x00 (0xC bytes)
  int force = -1;              // +0x04 for trigger parts (flag 8): the force object holding the same special
                               //        (80105A04; none: the special's words cleared, so it doesn't exist)
  NuInstAnim* anim = nullptr;  // +0x0C: 8001384C (the instance's animation record; +0x50 bit 31 = playing)
  float pos[3] = {};           // +0x10 (set at level start, 80105884)
  float c[3] = {};             // +0x1C: the model box's centre + the special's translation (80013380)
  float ex = 0.0f;             // +0x28: half extent in x (also z)
  float ey = 0.0f;             // +0x2C: half extent in y
  std::uint8_t flags = 0;      // +0x30: 1 no_collision, 2 ter_collision, 4 stop, 8 trigger, 0x10 anim_trigger,
                               //        0x20 cam_follow, 0x40 shove
  std::uint8_t state = 0;      // +0x31
  std::int16_t platform = -1;  // +0x32: the terrain platform on the special (80105DEC)
  bool traced = false;         // (the port: LSW_TRACE_OBSTACLES printed its first push)
};

struct Obstacle {
  char name[16] = {};          // +0x00 (name=", at most 15 characters)
  std::uint32_t w10 = 0, w14 = 0;  // +0x10 / +0x14 (80108700)
  std::uint32_t flags = 0;     // +0x18: see kObstacleKeys in obstacles.cpp; 0x20000 waiting in its chain
                               //        (8010500C), 0x10000000 a lock interface (801056B0)
  std::uint8_t b1F = 0, b20 = 0;  // +0x1F / +0x20 (progress counters)
  std::uint8_t ter_type = 0xFF;   // +0x21 (ter_type=)
  std::uint8_t type = 0;          // +0x22: 1 door, 2 gadget
  std::uint8_t b23 = 0;           // +0x23
  std::int16_t sfx[6] = {-1, -1, -1, -1, -1, -1};  // +0x24 open (sfx= / sfx_open=), +0x26 open1, +0x28 close,
                                                   // +0x2A locked, +0x2C animating, +0x2E animating_reverse
  std::string sfx_name[6];        // (the port: the names, until the sound table is ported)
  std::uint8_t portal = 0;        // +0x30 (level start, gadgets: the magnet spline's portal)
  std::uint8_t sock = 0xFF;       // +0x31 (trigger_sock=)
  const NuSpline* magnet = nullptr;  // +0x34 (magnet_spline=, 2 points or more)
  float c[3] = {};                // +0x38: the centre of the collidable parts' box
  float r = 0.0f;                 // +0x44: its radius (sqrt(3 h^2), h = the largest half extent)
  float range = 1.0f;             // +0x48 (range=, at least 0)
  float range2 = 1.0f;            // +0x4C (range squared)
  const NuSpline* lock = nullptr;    // +0x68 (lock_spline=, exactly 2 points)
  const NuSpline* camera = nullptr;  // +0x6C (camera_spline=, exactly 2 points)
  std::uint8_t cut = 0xFF;        // +0x70 (cut_scene=: index in the cut-scene table 801DF4E0)
  std::uint8_t chain[3] = {0xFF, 1, 0xFF};  // +0x71..+0x73 (chain=a,b[,c]: each minus 1)
  std::uint8_t chain_if[2] = {0xFF, 1};     // +0x74 / +0x75 (chain_interface=a,b: each minus 1)
  float cam_start = 0.0f, cam_end = 0.0f;   // +0x78 / +0x7C
  float blend_in = 1.0f, blend_out = 1.0f;  // +0x80 / +0x84
  float f88 = 3.0f;               // +0x88
  float f8C = 0.0f;               // +0x8C
  float f90 = 0.0f;               // +0x90
  float close_delay = 0.0f;       // +0x94 (door_close_delay=, absolute value)
  float sock_time = 0.0f;         // +0x98 (trigger_sock='s second number)
  float start_wait = 0.0f;        // +0x9C (start_wait=, absolute value)
  const Creature* opener = nullptr;  // +0xA0: who opened the door this frame (801070BC)
  float fA4 = 0.0f;               // +0xA4: counted down to 0 on door triggers by 80107828; 0.25 while an AI walks to it (8012D8F8)
  std::vector<ObstaclePart> parts;  // +0x1E = the count (at most 0xFE)
};

// World +0x250 / +0x290: per chain (chain=a,..: a below 0x40), its progress and its number of links.
struct ObstacleChains {
  std::uint8_t step[0x40] = {};  // +0x250
  std::uint8_t len[0x40] = {};   // +0x290: the largest link + 1
};

// ConfigureLevel's obstacle section (8010CD84, from LAB_8010E7F8): world +0x238 / +0x23C.
void ObstaclesConfigure(LevelWorld& w);
void ObstaclesFree();
std::vector<Obstacle>& Obstacles();
ObstacleChains& ObstacleChainState();
// 801056B0 (level load, after ConfigureLevel): lock-interface doors mark their interface (+0x18 |= 0x10000000).
void ObstaclesLockTargets(const LevelWorld& w);
// 80105884 (level load, after 801056B0): part start positions, part animations stopped (doors also lose
// 0x18000000), +0x88 = 3.0, gadgets' portal (+0x30); then 8010500C.
void ObstaclesLevelStart(const LevelWorld& w);
// 8010500C: chains reset (+0x250 / +0x290 cleared; links after the first hidden and flagged 0x20000).
void ObstaclesChainsReset();

// Doors (gameapi obstacle.c). 801070BC, per frame after the creatures: every door (type 1, not waiting in a
// chain) opens for the nearest creature that may use it (+0x105C bit 0) within range (10% hysteresis), or the
// camera in a mode; all_players doors (80106EE8) for all players; ter_type doors for creatures on that terrain.
void ObstaclesUpdateDoors(const LevelWorld& w, float dt);
// 80106A30: open (delay > 0: later, through +0x8C); camera: 80106128; keep: stays open (0x20).
void ObstacleOpen(const LevelWorld& w, float delay, Obstacle* o, int camera, int keep);
// 80106CD8: close (an open door first waits door_close_delay, +0x90).
void ObstacleClose(Obstacle* o, float dt);
// 80106EE8: an all_players door.
void ObstacleAllPlayers(const LevelWorld& w, Obstacle& o, float dt);
// 80108E6C: the obstacle with this name (case folded), -1 when none.
int ObstacleIndex(const char* name);
// 80108930(o, a, b): the obstacle's (none: the first with chain= a, b) non-trigger parts' animations play once to
// their end (playing; waiting / looping / 0x08000000 cleared).
void ObstacleEndLooping(Obstacle* o, int a, int b);
// 80105A04 (from the force reset 8011FCCC): trigger parts linked to their force objects; gadgets inactive.
void ObstaclesLinkForce(const LevelWorld& w);
// 80105C74 (800CCAFC, the level's end): the level state record's +0x78 = the obstacles done (doors: open (0x20) or a
// lock target unlocked (0x4000000 without 8); gadgets: +0x23; others +0x1F), +0x98 = the chains' steps (world +0x250).
// 80105A04 puts them back.
void ObstaclesStoreState(const LevelWorld& w);
// 80105DEC: the record reset (parts' animations back to their start, platforms from 800135B0).
Obstacle* ObstacleReset(Obstacle* o);
// Door triggers (config.c 80118478, the level config's doortrigger_start .. doortrigger_end blocks: door="",
// trigger="" (any number), force_name="" (two), no_finish, freeplay_count=), world +0x248 / +0x24C.
void ObstaclesDoorTriggersConfigure(const LevelWorld& w);
// 80109128(world, name): the first door-trigger record whose door (+0, the obstacle; its name at +0) has the name
// (80007DA4, case ignored); -1 none.
int DoorTriggerFind(const char* door_name);
// 801091AC(world, name) (ResetDoorTrigger's): that record's door: +0x18 &= ~0x20 (no longer kept open), |= 8 (locked),
// 80106CD8(dt, door) (closed); its trigger obstacles +0x18 &= ~0x20. None found: nothing.
void DoorTriggerReset(const char* door_name, float dt);
// Door-trigger record t's door (+0x00, an obstacle index; -1 none) and trigger obstacles (+0x14.., +0x06 of them).
int DoorTriggerDoor(int t);
const std::vector<int>* DoorTriggerPads(int t);
// Any of record t's trigger obstacles (+0x14.., +6 of them) opened this frame (+0xA0) by a, or by b when b is set.
// (a is compared as it is: a null a matches a trigger nobody opened.)
bool DoorTriggerOpenedBy(int t, const Creature* a, const Creature* b);
// 80107828, per frame after the doors: a door opens (unlocked) once every trigger obstacle is opening (0x80);
// without no_finish the door and its triggers then stay open (0x20).
void ObstaclesUpdateDoorTriggers(const LevelWorld& w, float dt);
// 8010682C, per frame after the door triggers: the parts' progress count (+0x1F / +0x20, sound +0x28), and every
// shove part (flag 0x40) with a platform whose animation plays on the pusher list (8010439C); the obstacle's
// animating sound (+0x2C) once (+0x18 0x8000000) while any part plays.
void ObstaclesPushers(const LevelWorld& w);
// 80107740: the debug menu's unlock (800B14B8 entry 4): locked doors open at once (door_become_normal: unlocked).
void ObstaclesUnlockAll();
// Gadgets (type 2). 80107A6C: start (start_wait= first delays it through +0x8C); automatic = auto_start
// (parts with ,stop then stay still).
void GadgetStart(const LevelWorld& w, Obstacle& o, int automatic);
// 80107DA4, per frame: gadgets start after a delay, by auto_start, when their anim_trigger parts reach their
// end (and stop when they are back), or for a player in their trigger sock; the magnet pull (not ported).
void ObstaclesUpdateGadgets(const LevelWorld& w, float dt);
// 80105194: a chain link has finished (every animated part stopped past its start; not all looping).
bool ObstacleChainLinkDone(const Obstacle& o);
// 801052F0, per frame after the gadgets: a finished link hides, resets and hands over to the next one.
void ObstaclesUpdateChains(const LevelWorld& w);
// 800FA8A8(c, mask): the panel a droid stands at: a door (locked, not staying open) or gadget (+0x23 0), or one
// waiting on its chain interface (+0x74 / +0x75), whose trigger parts' Force objects are done, with +0x18 &
// 0x410 == mask (R2 0x10) and a lock spline: point 1's height within the creature's box, point 0 within 0.5
// (x / z), point 1 ahead of the facing (+0x1068) and not more than the radius (+0x1EC) behind the panel's line
// (point 0 -> 1, flat). The nearest by point 0; none: null.
Obstacle* ObstaclePanelFind(const Creature& c, std::uint32_t mask);
// 80106128: the obstacle's camera spline: 800B0120 (camera.cpp GameCameraSpline), or with a cam_follow part (flag
// 0x20) 800B01C4 watching that part (GameCameraScriptedSpecial).
void ObstacleCameraTrigger(const LevelWorld& w, Obstacle& o);
// 8010624C: the obstacle started (+0x1F = 1): each part that is not a trigger (flags 0x18) back at its start position
// (+0x10 into 80013380), its animation playing (state 1) when it has one, the start sounds (+0x24 / +0x26) at the
// centre; the camera spline (80106128); with a creature, a rumble (door 0.5, else 1.0 + the sustain call).
void ObstacleStart(Obstacle& o, Creature* c);

// Tubes (config.c 8011A0EC, "tube_start .. tube_end" -> world +0x230, count +0x234; 0x30 bytes each): a
// 3-point spline (point count exactly 3) makes a vertical cylinder round point 1 (x, z), radius = point 0's
// distance from it in x / z, from point 1's height to point 2's. A creature inside an enabled one rises at
// its speed (state 0x15, 800EC0A0 / 800E8B1C).
struct Tube {
  char name[16] = {};       // +0x00 (the spline's name when at most 14 characters)
  float x = 0.0f;           // +0x10: point 1 x
  float z = 0.0f;           // +0x14: point 1 z
  float y0 = 0.0f;          // +0x18: point 1 y (bottom)
  float y1 = 0.0f;          // +0x1C: point 2 y (top)
  float r2 = 0.0f;          // +0x20: (point 1 - point 0) squared in x / z (8000CDFC)
  float speed = 1.0f;       // +0x24 (speed=, 1.0 without)
  int force = -1;           // +0x28 (trigger_force=", 8012724C; -1 none)
  std::uint8_t on = 0;      // +0x2C (80109314 each frame)
  std::int8_t chain = -1;   // +0x2D / +0x2E (trigger_chain=a,b: a 1..64, b 1..127, kept minus 1)
  std::int8_t link = 0;
};
// Zip-ups (config.c 80118A44, "zipup_start .. zipup_end" -> world +0x228, count +0x22C; 0xC bytes each; needs
// the level scene): a 3-point spline, a Force record, enabled, chain / link.
struct Zipup {
  const NuSpline* spline = nullptr;  // +0x00
  int force = -1;                    // +0x04 (force=", 8012724C; -1 none)
  std::uint8_t on = 0;               // +0x08 (8010443C each frame)
  std::int8_t chain = -1;            // +0x09 / +0x0A (trigger_chain=, as the tubes')
  std::int8_t link = 0;
};
// Teleports (ConfigureLevel 8010CD84's section, "teleport_start .. teleport_end" -> world +0x220, count +0x224; 0x1C
// bytes each; the vents the boys crawl through, 800EB3B8): a 4-point spline (count exactly 4), duration= (kept when
// > 0; 5 without), range= (flag 2, squared), 1_way (flag 1: only from point 0), obj=" (a special: while it has an
// animation not playing and not at time 1.0 the vent can't be used).
struct Teleport {
  const NuSpline* spline = nullptr;  // +0x00
  float duration = 5.0f;             // +0x04 (DAT_801AAE94; 800EB3B8 doesn't read it)
  float range2 = 0.0f;               // +0x08 (flag 2)
  std::uint8_t flags = 0;            // +0x0C: 1 one way, 2 range
  NuSpecial special;                 // +0x10 (0xC bytes, 80012D00)
};
void TeleportsConfigure(const LevelWorld& w);
const std::vector<Teleport>& Teleports();
void TubesConfigure(const LevelWorld& w);   // 8011A0EC
void ZipupsConfigure(const LevelWorld& w);  // 80118A44
// 80109314 / 8010443C, per frame after 8010682C: enabled when the Force record is none or done / released
// (+0x20 & 0x101) and the chain is none or at the link (80108DA8: world +0x250[chain]).
void TubesUpdate();
void ZipupsUpdate();
const std::vector<Tube>& Tubes();
const std::vector<Zipup>& Zipups();

// 8010CD84's local_12c: the stack word every number key of its sections reads into (kept when a key has no
// digits): the teleport section leaves it to the turrets'.
float& ConfigNumberWord();

// The world slots (not in the original's shape): the original keeps this module's per-level data in the world
// record (two of them, PTR_DAT_80409410 / 80409414); the port keeps it in globals and moves it to and from a
// stash per world slot when the current world changes (load_level). Reset = the state before a load.
void ObstaclesWorldSwitch(int from, int to);
void ObstaclesWorldReset();
// 80105500(world, chain, link, 1): every obstacle of chain= a is reset (80105DEC) and its parts' force records made
// usable again (801093A4); those not at link b wait hidden (+0x18 |= 0x20000); the last one at link b is shown
// (0x20000 cleared), and an auto_start gadget at the chain's last link (b + 1 == world +0x290[a]) starts (80107BFC).
// (The chain's step, world +0x250, is not changed.)
void ObstacleChainSet(const LevelWorld& w, int chain, int link);
// 80107BFC(world, o, name): o (or the obstacle of that name) set going (+0x23 = 1): its plain parts' animations
// play from 1.0 (a gadget's looping ones) or straight from their end (FLT_MAX); force_complete trigger parts'
// records complete (801268CC); its cut (+0x70) is marked played (803EACC4) and its instance put at its end
// (8003B118) unless it is 0x33.
void ObstacleAnimStart(const LevelWorld& w, Obstacle* o, const char* name);
// 80108EEC(world, o, name): the reverse: +0x23 = 0, the plain parts' animations stopped at 1.0, the cut not played
// and its instance back at its start (8003AD00).
void ObstacleAnimStop(const LevelWorld& w, Obstacle* o, const char* name);
// 801088F4(0, name): the obstacle of that name reset (80105DEC) and held: +0x18 = (+0x18 & ~0x10A0) | 0x2008.
void ObstacleHold(const char* name);
// 801088F4(o, 0): the same for a known record.
void ObstacleHoldRecord(Obstacle* o);
// 80109458(world): every obstacle reset (80105DEC) and its parts' force records made usable again (801093A4).
void ObstaclesResetAll(const LevelWorld& w);
// DAT_8040B10C: the gadget the gadget update skips (PodRace_C's avalanche, from 800B4DF0), by index; -1 none.
void ObstacleSetSkippedGadget(int index);

}  // namespace lsw
