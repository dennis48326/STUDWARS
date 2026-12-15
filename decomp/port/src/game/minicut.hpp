// lego: the in-level cut scenes ("minicuts"). Loading: 8011E8D4 (a level's minicuts), 8011C168 (one into a slot),
// config_801171A0 (its .txt), 8011E9F8 (by name), 8011E9C4 (asked for). Playback: 8011E308 (start), 8011D78C (each
// frame), 8011EA74 (the request), 8011E968 (the frame's end), 8011D4F8 (NewMode: the level's intro cut).
//
// The table 801DF4E0 (0x60 records of 0x40 bytes, static data the config rewrites):
//   +0x00 path ("cut\<name>")   +0x04 s16 / +0x06 u16 (read by the playback)   +0x08 u8 render_group=
//   +0x09 s8 next_cut_scene=" (8011E9F8, -1 none)   +0x0A u16 rotate= (degrees x 0x10000 / 360)   +0x0C fpsec=
//   +0x11 u8 blobshadow_alpha= (0..0xFE, -1 unset)   +0x12 s16 goto_level=" (0x7B "map", -1 none)
//   +0x14 / +0x18 blobshadow_fadenear= / fadefar= (>= 0, -1 unset; near <= far)   +0x1C reflect_range= (>= 0)
//   +0x20 / +0x24 / +0x28 burnout_threshold= / intensity= / flare= (|v|, flag 0x800)   +0x2C go_through_door="
//   (15 characters)   +0x3C flags: 1 not in free play (unless level flag 0x4000), 2, 4 draw_world, 8 translate,
//   0x10 no config, 0x20 lock_fog=on (off clears), 0x40 no_fog, 0x80 deb_page=level (the level's particle slot),
//   0x100 snap_out, 0x200 cam_only, 0x400 replace_players, 0x800 burnout, 0x1000 wipe_out, 0x2000 looping,
//   0x4000 new_mode.
#pragma once
#include <cstdint>
#include <memory>
#include <string>

namespace lsw {

struct LevelWorld;
struct NuGCut;
struct NuGCutInstance;

constexpr int kMinicuts = 0x60;

struct MinicutDef {
  std::string path;            // +0x00
  std::int16_t x04 = 0;        // +0x04
  std::uint16_t x06 = 0;       // +0x06
  std::uint8_t render_group = 0;  // +0x08
  std::int8_t next_cut = -1;   // +0x09
  std::uint16_t rotate = 0;    // +0x0A
  float fpsec = 30.0f;         // +0x0C
  std::uint8_t x10 = 0;        // +0x10
  std::uint8_t blob_alpha = 0; // +0x11
  std::int16_t goto_level = -1;  // +0x12
  float blob_near = 0.0f;      // +0x14
  float blob_far = 0.0f;       // +0x18
  float reflect_range = 0.0f;  // +0x1C
  float burnout[3] = {};       // +0x20 threshold, +0x24 intensity, +0x28 flare
  char door[16] = {};          // +0x2C go_through_door
  std::uint32_t flags = 0;     // +0x3C
};
// The table (copied from main.dol at first use).
MinicutDef& Minicut(int i);

// A world's slot (world +0x64C + n x 0x18, at most 8).
struct MinicutSlot {
  std::unique_ptr<NuGCut> cut;            // +0x00
  std::unique_ptr<NuGCutInstance> inst;   // +0x04
  int def = -1;                           // +0x08 (the table record)
  float speed = 0.0f;                     // +0x0C (its fpsec)
  std::uint8_t render_group = 0;          // +0x10
  std::int8_t index = -1;                 // +0x11
  float time = 0.0f;                      // +0x14 (the instance's time, 8011D78C)
};
struct MinicutSet {
  std::int8_t slot_of[kMinicuts];  // +0x5EC: the slot of each table record, -1 (0xFF) none
  MinicutSlot slots[8];            // +0x64C
  int count = 0;                   // +0x70C
  MinicutSet();
  ~MinicutSet();
};

// 8011E8D4: clear the slots and load each minicut of the level's list (level entry +0x30, ended by -1).
void MinicutsLoad(LevelWorld& w);
// DAT_80408EFC: the texture animations' switch bits the minicuts set (main passes them to 80015D40 each frame);
// cleared at a new mode (800A0FD4).
std::uint32_t MinicutTexAnimSwitches();
void MinicutTexAnimSwitchesClear();
// 8011C168: load table record idx into the next slot.
void MinicutLoad(LevelWorld& w, int idx);
// config_801171A0: apply "<path>.txt" to the record (keywords from 801DF348, next_cut_scene=", goto_level=").
void MinicutConfig(int idx, const char* path);
// 8011E9F8: the record whose path after "cut\" is name (case folded), -1 none.
int MinicutFind(const char* name);
// 8011E9C4: true when the world holds minicut i (DAT_80409940 = i: started by 8011EA74 next frame).
bool MinicutRequest(int i);
// DAT_80409940 (the request; -1 none).
int MinicutRequested();
// 8011EB18 (each frame, before the update): a streamed cut's next block waiting (DAT_804081A8) and none on the way
// (DAT_80409970) -> DAT_80409970 = 1 and the job (8011F124: 8003B5F8 loads it; 8011F118 clears DAT_80409970) goes to
// the loader thread (8009D160). Never taken on the disc (no streamed cut: 8003B5F8 is a guard in gcutscn).
void CutStreamService();
// 8011EB70(world): free the world's 8 minicut slots: the instances (+0x650, 8003AA94), then the cuts (+0x64C,
// 8003F1A8). Count and slot table untouched.
void MinicutsFree(LevelWorld& w);

// 8011E308: start minicut i (the world's slot): reset, placed (rotate= / translate / the pod-race and 0x3A
// tables), rate = fpsec x dt, played (looping with flag 0x2000); a flag-1 cut becomes the active one (8011D6A4)
// and the other playing cuts are paused (or stopped, when they are flag-1 cuts too). False when not held.
bool MinicutStart(int i);
// 8011EA74: the request (DAT_80409940) started (8011E308) and cleared.
void MinicutsRequests();
// 8011D78C(menu): each frame (from 8009FB78): the active cut chosen (the first playing slot with flag 1), the
// others paused, rates set, the cut-specific effects, the cut update (8003F02C); when the active cut finishes: its
// end effects, then next_cut_scene / go_through_door / wipe_out / new_mode, or goto_level.
void MinicutsUpdate(int menu);
// PC addition (not in the original, which has no cutscene skip): with it on (lsw.ini skipcuts=, the launcher's
// "Skip cutscenes with A"), A newly pressed on either pad while a cut holds the game (flag 1, not looping) moves it to
// its last frame: the cut then ends through its own end path (its end effects, next_cut_scene, go_through_door,
// wipe_out, new_mode, goto_level) and its soundtrack is stopped. A chained next cut plays and can be skipped too.
void MinicutSkipEnable(bool on);
// 8011E968 (after the frame's draw): a cut that ended this frame stops playing; the camera record reset (800AFF58).
void MinicutsFrameEnd();
// 8011D4F8 (NewMode): character rebinding (records holding 1: none); after a world start, the level's intro cut (entry +0x40).
void MinicutsNewMode(bool world_started);
// 800C9238's part (an area change): the played counts (803EACC4) cleared. 800CB8F0's part: 803ED44C cleared.
void MinicutsAreaChange();
void MinicutsWorldStart();
// 803EACC4[i] != 0: minicut i played in this area (a door with that cut then goes through at once).
bool MinicutPlayed(int i);
// 8011EBF4(world, i): the world slot holding minicut i (its +0x11), its instance; null none.
NuGCutInstance* MinicutInstance(int i);
// DAT_8040B18C, Factory_B's conveyor: 0 (800C9238, an area change), 1 running (the gadget with minicut 0x33,
// 80107A6C), 2 stopped (8011D78C: minicut 0x33 past frame 20, held there).
int ConveyorState();
void ConveyorReset();
// DAT_8040AFAC: a flag-1 minicut is active this frame (the game's update skips the creatures, obstacles, pick-ups,
// hints ... and the camera takes the cut's).
bool MinicutActive();
// DAT_8040B09C: a playing cam_only (0x200) cut, none active.
bool MinicutCamOnly();
// DAT_8040AFEC: the active cut has draw_world (flag 4).
bool MinicutDrawWorld();
// DAT_8040AF9C: the camera took the cut's matrix this frame (800AD4C4; 8009EB80 then skips its walk).
bool MinicutCameraHeld();
void MinicutSetCameraHeld();
// DAT_8040AFB0's record (the active slot's minicut definition), null with none active.
const MinicutDef* MinicutActiveDef();
// DAT_8040B0AC: set when the active cut ends (8011D78C), at the world start (8010BBD8) and by the camera (800AD4C4 /
// 800AFF58, not kept); 8010B464 reads and clears it.
bool MinicutEndedActive();
void MinicutSetEndedActive();
void MinicutClearEndedActive();
// DAT_8040B25C: the cut started last (-1 none).
int MinicutCurrent();
// DAT_8040AFE0: the active cut has flag 2 (the creatures and the world's draw block are skipped).
bool MinicutFlag2();
// DAT_8040AFB4: waiting for the current cut's stream.
bool MinicutWaiting();
// DAT_80409938: the playing minicuts' count.
int MinicutsPlaying();
// cut_chars.cpp: 8011E864 (the cut actors' callbacks given to gcutscn) and 8011E1EC(menu) (the minicuts' draw: the
// blob-shadow / reflection values, 8003F0E0).
void CutActorsRegister();
void MinicutsDraw(int menu);

// LSW_MINICUT_SURVEY (not in the original): load every record's file and config, print them, the levels that
// list them and the totals; returns 0.
int MinicutSurvey();

// 803EACC4[i] written (800B4DF0's latches, 80107BFC / 80108EEC).
void MinicutSetPlayed(int i, int v);

}  // namespace lsw
