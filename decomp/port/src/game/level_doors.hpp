// The level doors (config.c / lego level code): world +0x240 = 0x94-byte records, count +0x244, from ConfigureLevel's
// "door_start .. door_end" blocks. A door is a scene spline: its first 4 points are the doorway (a quad), points
// 4, 6, 8 .. are where the players arrive when they come in through the door of the same name in the next level,
// each with the following point giving the direction they face.
//
// Level load: ConfigureLevel (8010CD84) reads the blocks (after the turrets). World start (800CB8F0): 800C9490 gives
// each door its centre, radius and plane; 800C8E38 (the start positions) places the players at the door they came
// through (800C8CE4). Each frame a player (800D197C) crossing a doorway goes through it (800C9AF4 -> 800C9648: the
// next level, with the arrival door's name, sock and camera kept for that level).
#pragma once
#include <cstdint>
#include <vector>

namespace lsw {

struct LevelWorld;
struct NuSpline;
struct Creature;

struct LevelDoor {
  char name[0x80] = {};          // +0x00: spline=" (its name; up to 126 characters)
  char cam_name[0x20] = {};      // +0x40: cam_spline=" when the scene has no spline of that name (else empty)
  const NuSpline* spline = nullptr;  // +0x60 (at least 4 points; one door per spline)
  float centre[3] = {};          // +0x64 (800C9490: the mean of points 0-3)
  float radius = 0.0f;           // +0x70 (the farthest of points 0-3 from the centre, x 1.01)
  float normal[3] = {};          // +0x74 (8000CBF4 of points 0, 1, 3)
  std::int16_t level = -1;       // +0x80: level=" ("map" = 0x7B, else the level table's name)
  std::int8_t next_sock = -1;    // +0x82: next_sock= (0..31)
  std::uint8_t flags = 0;        // +0x83: 1 1_way, 4 cam_lookatplayers, 8 do_not_use
  std::int8_t cut = -1;          // +0x84: cut_scene=" (8011E9F8: the minicut's index)
  std::int8_t area = -1;         // +0x85: the level's area (entry +0x44)
  std::int8_t area_x = -1;       // +0x86: that area record's +0x3B (801DC0AF)
  const NuSpline* cam = nullptr; // +0x88: cam_spline=" (2 points)
  float cam_wait = 0.0f;         // +0x8C: cam_wait= (> 0)
  float cam_blend = 1.0f;        // +0x90: cam_blend_time= (> 0)
};

// What a door use leaves for the next level (globals in the original). The camera fields are read by the arrival
// camera (800AD4C4's mode 5, camera.cpp).
struct LevelDoorTravel {
  char door[0x80] = {};   // DAT_801DC964: the door's name (800C8CE4 places the players at the door of that name)
  char object[0x20] = {}; // DAT_801DC9A4: a cam_spline=" name the old level's scene lacked (looked up on arrival)
  int sock = -1;          // DAT_804093DC: next_sock=
  int cam_mode = 0;       // DAT_80409094: 1 a camera spline given (2: from the hub's arrival)
  float cam[2][3] = {};   // 803E83FC / 803E8408: the camera spline's two points
  float cam_wait = 0.0f;  // DAT_8040B080 (and DAT_8040B090)
  float cam_blend = 0.0f; // DAT_8040B084
  int look = 0;           // DAT_80409098: flag 4 (cam_lookatplayers)
  bool arrived = false;   // DAT_804093D8: 800C8CE4 found the door
  bool same_area = false; // DAT_8040AF90: the next level is in this area
};

// ConfigureLevel's door section (8010CD84, after the turrets; only with a scene, world +0x1C0).
void LevelDoorsConfigure(const LevelWorld& w);
std::vector<LevelDoor>& LevelDoors();
// 800C9490 (800CB8F0): centre, radius and plane of each door.
void LevelDoorsWorldStart();
// 800C8E38's door part (after the "start" spline): the hub's arrival door by the area left (800CCA04 / 800CCA80 /
// 800CC31C), 800C8CE4, then the cam_spline=" object named by the last door (801DC9A4).
void LevelDoorsArrival(const LevelWorld& w);
// The area record (801DC074 + area x 0x68, world +0x1AC), 0 none.
std::uint32_t LevelAreaRecord(int area);
// 800CC450: the level an area is left for: its status level (the first of its list with flag 0x4000), else the map
// (0x7B); with no area record (or the attract demo) status (0x7E).
int LevelAreaExitLevel(const LevelWorld& w);
// 800CCA04: by name (case folded), null none.
LevelDoor* LevelDoorFind(const char* name);
// 800CC3FC(door): a checkpoint (Gunship_A): a door other than the current one (DAT_8040B110) has its name kept
// (DAT_801DC964), the start positions taken from it (800C8CE4), and becomes DAT_8040B110 and DAT_8040B190.
void LevelCheckpoint(LevelDoor* d);
// DAT_8040B110 (cleared by 800CB8F0 at a world start).
const LevelDoor* LevelCheckpointDoor();
void LevelCheckpointClear();
// 800C9648(door, force): go through a door.
void LevelDoorGo(LevelDoor& d, bool force);
// 800C9AF4(c) (800D197C, after 80106398): a player crossing a doorway goes through it.
void LevelDoorsCheck(const Creature& c);
const LevelDoorTravel& LevelDoorTravelState();
LevelDoorTravel& LevelDoorTravelEdit();  // (the camera counts cam_wait down and ends cam_mode)
void LevelDoorsAreaChange(int area);       // 800C9238's part

// The hub's chapter menu (0x18), opened by a hub door into an area (DAT_8040B1B0 = the level): 800E27CC (enter),
// 800DF360 (update), 800DF8A8 (draw: its text here, its icons / bar in ChapterMenuDraw3D from the 3D pass).
struct MenuRecord;
void ChapterMenuEnter(MenuRecord*);
void ChapterMenuUpdate(MenuRecord*);
void ChapterMenuDraw(MenuRecord*);
void ChapterMenuDraw3D(const LevelWorld& w);
// 800E2398 (also drawn by menu 0x19's start): its text, and its 3D part (true-jedi bar, minikit model).
void ChapterAreaInfoText(float s);
void ChapterAreaInfo3D(const LevelWorld& w, float s);
void AreaInfoText(float s, int area);                     // 800E2398(s, area)'s text
void AreaInfo3D(const LevelWorld& w, float s, int area);  // its 3D part
void MenuPlayerIcons();                                   // 800E2770
// The hub's control-room menu (0x17), opened after 2 s at a control-room door (hub_doors.cpp): no enter, update
// 800B3648 -> 800E2894, draw 800B2ADC (its prompts here, its icons in ControlMenuDraw3D from the 3D pass). The
// camera looks along the area's minikit spline meanwhile (camera.cpp, mode for menu 0x17).
void ControlMenuUpdate(MenuRecord*);
void ControlMenuDraw(MenuRecord*);
void ControlMenuDraw3D(const LevelWorld& w);
// DAT_8040B1B0: the level the hub door leads to (-1 none).
int LevelDoorHubLevel();
// DAT_8040B0D8 / DA (the players' types, 800E2770) and DAT_8040B0DC / DD (their pad bits).
std::int16_t* MenuPlayerTypes();
bool* MenuPlayersJoined();
// Back to the door used (the menus' state 2 end): menu closed, players at the door, mode restarted.
void LevelDoorReturn();

// The world slots (not in the original's shape): the original keeps this module's per-level data in the world
// record (two of them, PTR_DAT_80409410 / 80409414); the port keeps it in globals and moves it to and from a
// stash per world slot when the current world changes (load_level). Reset = the state before a load.
void LevelDoorsWorldSwitch(int from, int to);
void LevelDoorsWorldReset();
// DAT_8040B108: PodRace_A's race count (PodRace_B -> PodRace_A uses).
int PodRaceCount();

}  // namespace lsw
