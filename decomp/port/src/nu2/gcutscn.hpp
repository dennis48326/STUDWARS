// nu2api gamelib/gcutscn.c (port): cut-scene files (.cct / .cc2) and their instances. The loading part.
//
// The file (all words big-endian; "->" = a pointer in the file's own address space, made file-relative here):
//   [0] version (2 for every .cct on the disc, 10 for the .CC2s; > 2 other than 10 = "Out of date version")
//   [1] base address of the file's pointers (ptr - [1] = file offset); [10] the animations' base (version >= 2;
//       [1] before). Both equal on the disc.
//   [3] -> the name strings (a name field v names strings + v - 1)
//   [4] -> the camera system (8003F5B8): +0x04 ->, +0x08 -> animation, +0x0C -> {?, +4 ->, +8 ->} (80040928)
//   [5] -> the rigid system (8003FB30): {-> entries, u16 count}; entry 0x5C: +0x40 name, +0x4C -> animation,
//       +0x50 -> {?, ->, ->}
//   [6] -> the character system (80040078): {-> entries, u16 count}; entry 0x64: +0x40 name, +0x44 / +0x48 /
//       +0x4C -> animations
//   [7] -> the locator system (8003F7F0): {-> entries, -> names, u8 count, u8 name count}; entry 0x64: +0x50 ->
//       animation; name record 0x0C: +0x00 name
//   [8] ->
//   [9] -> the trigger system (800404B4): {int count, -> entries}; entry 0x0C: +0x04 ->, +0x08 -> {?, ->, ->}
//   [11] the name (streaming only), [12] / [13] streaming buffers of [15] + 0x400 bytes, [14] flags (sign bit =
//   streamed, 0x10000000 = the animations not relocated, 0x90000000 = instance flag 4), [19] the streaming offset.
// Animations (8001678C): "ANI4" (8002163C) or the older format: +0x04 s16 x +0x06 s16 curves, +0x0C -> curve
// pointers, +0x10 -> one byte per curve (0 = none), +0x14 ->; a curve: +0x00 / +0x04 / +0x08 ->.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "nu2/nuspecial.hpp"

namespace lsw {

struct NuGScn;

struct NuGCut {
  std::unique_ptr<std::uint8_t[]> storage;
  std::uint8_t* data = nullptr;
  std::size_t size = 0;
  std::string path;
  // After loading every pointer field holds a file offset (0 = none), still big-endian.
  std::uint32_t word(int i) const;
  const std::uint8_t* at(std::uint32_t off) const { return off ? data + off : nullptr; }
  int version() const { return int(word(0)); }
  // The port's check: pointers that fell outside the file while relocating (0 on the disc).
  int bad_pointers = 0;
  int animations = 0;  // animations relocated (8001678C calls)
  NuGScn* scene = nullptr;  // [0x11] (8003F1D4, version >= 2)
  // The fix-ups' results the original writes into the entries (their flag bytes, +0x5A / +0x54 / +0x60, are
  // written into data here too): rigid entry +0x44 / +0x48 (the special found), character entry +0x50 (the
  // game's record for it: a character model slot here).
  std::vector<NuSpecial> rigid_sp;
  std::vector<const void*> char_ref;
};

// 8003A244(name, &buf, &end, 0): load and relocate a cut file; null when missing. (The level arena and its
// "buffer overrun" check are the port's allocation.)
std::unique_ptr<NuGCut> NuGCutLoad(const char* path);
// The systems' counts (0 when absent).
int NuGCutRigidCount(const NuGCut& c);
int NuGCutCharCount(const NuGCut& c);
int NuGCutLocatorCount(const NuGCut& c);
int NuGCutTriggerCount(const NuGCut& c);
// A name field's string (strings + v - 1), null for 0.
const char* NuGCutName(const NuGCut& c, std::uint32_t v);
// Entry i's name: rigid (+0x40), character (+0x40), locator name record (+0x00).
const char* NuGCutRigidName(const NuGCut& c, int i);
const char* NuGCutCharName(const NuGCut& c, int i);
const char* NuGCutLocatorName(const NuGCut& c, int i);

// 8003F1D4(cut, scene, triggers, particle slot): ties the cut to a scene: the rigid entries' specials in it
// (8003FC1C), the characters through the game's callback (80040184 -> DAT_804081C4), the locator types (8003D378:
// the ids in the name records' +6). Not ported: the trigger fix-up.
void NuGCutFixUp(NuGCut& c, NuGScn* scene, int triggers, int ptl_slot);
// 8003F27C(cut, things scene): the rigid entries not found yet looked up in it (8003FD38).
void NuGCutFixUpThings(NuGCut& c, NuGScn* things);

// A rigid entry (0x5C) / character entry (0x64) in the file.
const std::uint8_t* NuGCutRigidEntry(const NuGCut& c, int i);
std::uint8_t* NuGCutCharEntry(NuGCut& c, int i);
const std::uint8_t* NuGCutCharEntry(const NuGCut& c, int i);

// 8003A878's instance (0xEC bytes): the parts kept. On the global list (DAT_8040A42C) from creation to destruction
// (the port unlinks it in its destructor; the original's level arena is dropped with the list).
// +0x88 flags: 2 sound playing, 4 / 8 streaming, 0x10 stream loaded, bits 5..12 the update stamp (DAT_80408190),
// 0x2000 reversed, 0x7C000 repeat count, 0x80000 finished, 0x100000 skipped, 0x200000 in view, 0x400000 distance
// test (+0x84), 0x800000 view test ([8] box), 0x1000000 placed (+0x18 matrix), 0x2000000 play when asked,
// 0x4000000 hold at the start, 0x8000000 ping-pong, 0x10000000 looping, 0x20000000 paused, 0x40000000 playing,
// 0x80000000 started (the first update evaluates without advancing).
// +0x8C flags: 0x80000 camera switched this update, 0x200000 / 0x8000000 streaming / skip requests, 0x2000000
// hold at the end, 0x100000 / 0xF0000000 sound.
struct NuGCutCamInst {  // 8003F6E4 (0x10 bytes)
  // +0x00 blends (0x10 each, count +0x0C: none are ever added, so the blend part of 8003C924 never runs)
  std::uint8_t blend_count = 0;   // +0x0C
  std::vector<std::uint8_t> state;  // +0x04: 4 bytes per camera (byte 0 bit 2 blending, byte 1 its blend)
  std::uint8_t sw = 0;            // +0x08: the next switch
  std::int8_t cur = -1;           // +0x09: the current camera
  std::uint8_t blend = 0;         // +0x0A: the next blend
};
// 8003DA04's record (0x10 bytes per rigid entry): the special (+0 scene, +4 object, +8 instance), +0xC the
// visibility switch reached, +0xD visible (entries with flag 2, drawn by the cut).
struct NuGCutRigidRec {
  NuSpecial sp;
  std::uint8_t sw = 0;
  std::uint8_t vis = 0;
};
// 8003E5C4's record (0x18 bytes per character entry): +0 the game's record (a model slot), the rest the game's
// own (cut.c 8011C4B8): +4 blend, +0xC / +0x10 the two animations' times, +0x14 bit 1 blending, +0x15 the last
// asked-for animation, +0x16 / +0x17 the current / next (0 = the cut's own, n = the model's n - 1, 0xFF none).
struct NuGCutCharRec {
  const void* ref = nullptr;
  float blend = 0.0f;
  float time_a = 0.0f, time_b = 0.0f;
  std::uint8_t flags = 0, last = 0xFF, cur = 0xFF, next = 0;
};
// 8003D230's per-locator record (8 bytes, zeroed): +0 / +4 the locator's update state (the debris locator 8003D654:
// its emission clock / "emitted" flag); kind-4-only locators get a zeroed 0x10-byte block at +4 (ext).
struct NuGCutLocRec {
  float clock = 0.0f;           // +0x00
  std::uint32_t state = 0;      // +0x04
  bool ext = false;             // +0x04 -> the 0x10-byte block
  std::uint8_t ext_data[0x10] = {};
};
struct NuGCutInstance {
  NuGCutInstance* next = nullptr;  // +0x00
  NuGCutInstance* prev = nullptr;  // +0x04
  const NuGCut* cut = nullptr;  // +0x58 / +0x5C
  std::string name;             // +0x08 (at most the last 16 characters of the path)
  float mtx[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};  // +0x18 (flag 0x1000000)
  float centre[3] = {};         // +0x60 (8003F63C: the [8] box's centre, through +0x18)
  float range = 0.0f;           // +0x84
  std::uint32_t flags = 0;      // +0x88
  std::uint32_t flags2 = 0;     // +0x8C
  float time = 1.0f;            // +0x90 (frames from 1)
  float eval = 1.0f;            // +0x94 (the time the systems are evaluated at)
  float rate = 1.0f;            // +0x98 (DAT_80193148, then the caller's: frames per update unit)
  std::unique_ptr<NuGCutCamInst> cam;  // +0x9C
  std::vector<NuGCutRigidRec> rigid;   // +0xA0 (8003DA04; empty: none)
  std::vector<NuGCutCharRec> chars;    // +0xA4 (8003E5C4; empty: none)
  std::vector<NuGCutLocRec> locs;      // +0xA8 (8003D230; empty: none)
  NuGCutInstance* chain = nullptr;  // +0xB0: played on when this one ends
  void (*on_end)(NuGCutInstance&) = nullptr;  // +0xB4 (called once at the end)
  ~NuGCutInstance();
};
// 8003A878(cut, a, triggers, name, &buf, 0): an instance on the global list (DAT_8040A42C, at the head); null for a
// null cut. Ported: the camera system's instance (8003F6E4), the rigid records (8003DA04, a = 0: each entry's own
// special), the character records (8003E5C4) and the reset 8003F63C, the locator records (8003D230). Not: +0xAC
// triggers (8004063C, only with a trigger argument).
std::unique_ptr<NuGCutInstance> NuGCutInstanceCreate(const NuGCut* c, const char* name);
// 8003AD00: back to the start, not playing (time 1, rate made positive, the systems reset).
// 8003F4DC: locator i's update by its name kind (debris unless menu; blaster; DAT_804081E4) at the placement.
void NuGCutLocatorUpdate(NuGCutInstance& in, float t, int i, const float (*place)[4], int menu);
void NuGCutReset(NuGCutInstance& in);
// 8003AEA4: play from the start (playing, time 1, the systems' play resets: the camera 8003F794).
void NuGCutPlay(NuGCutInstance& in);
// 8003ABC4: stop (not playing / paused / looping / finished).
void NuGCutStop(NuGCutInstance& in);
// 8003F2C0: paused (bit 0x20000000) on / off.
void NuGCutPause(NuGCutInstance& in, bool on);
// The cut's length in frames ([2]; the instance's time runs 1 .. length - 1).
float NuGCutLength(const NuGCutInstance& in);
// 8003F2B0: finished (0x80000).
bool NuGCutFinished(const NuGCutInstance& in);
// 8003B118: to the end (not playing, finished, time = length; the systems evaluated there).
void NuGCutFinish(NuGCutInstance& in);
// 8003F31C: placed by a matrix (flag 0x1000000, 8003F63C).
void NuGCutSetMatrix(NuGCutInstance& in, const float m[4][4]);
// 8003F2D0: placed at a position (8000DC80: a translation matrix).
void NuGCutSetPosition(NuGCutInstance& in, const float pos[3]);
// 8003F02C(dt scale, menu, paused): one update of every instance on the list (a new stamp; 8003BA5C each).
void NuGCutUpdateAll(float dt_scale, int menu, int paused);
// 8003F12C: the instances made while updating (DAT_8040A428) moved onto the list. The port creates every instance
// on the list (8003A878's param_6 0), so there are none.
void NuGCutFlushPending();
// DAT_804081A8: the streamed cut instance whose next block is waiting to load (set by 8003B874 when a streamed cut
// passes its block's end, taken by the loader 8003B5F8). No cut on the disc is streamed (MinicutSurvey: 96 of 96 have
// [14] = 0), so it stays null here.
const NuGCutInstance* NuGCutStreamRequest();
// 8003B5F8: the loader job's block load for DAT_804081A8 (the instance's next block read into its free buffer,
// +0xE4, then DAT_804081A8 = 0). Only with a streamed cut, none on the disc: a guard.
void NuGCutStreamLoad();
// The instance is still on the global list (not destroyed). (Not in the original: there a freed instance's memory
// is read as it was.)
bool NuGCutInstanceLive(const NuGCutInstance* in);
// DAT_8034701C / DAT_80408198: the camera matrix the last camera evaluation wrote (Nu, camera to world) and whether
// one was written since the game camera last took it (800AD4C4 clears it). DAT_8040819C: a camera switch this update.
const float (&NuGCutCameraMatrix())[4][4];
bool NuGCutCameraNew();
void NuGCutCameraTaken();
bool NuGCutCameraSwitched();

// The game's callbacks (cut.c, set by 8011E864 through 8003F178..8003F1A0):
//   find_chars (DAT_804081C4 = CUT_FindCharacters 8011EE98): the character fix-up;
//   char_inst (DAT_804081D0 = 8011F0F4): a flag-2 character entry's record at instance creation;
//   char_reset (DAT_804081CC = 8011EF88): the records at 8003AD00;
//   char_draw (DAT_804081B8 = 8011C4B8): one character drawn (time, instance, entry index, record, menu);
//   rigid_refl (DAT_804081DC = 8011D30C): a drawn rigid entry with flags 0x18 (its reflection).
// DAT_804081C0 / BC / D4 / D8 / E4 (the non-flag-2 characters' evaluation, stops, rigid draws, locators) are
// never set.
struct NuGCutCallbacks {
  void (*find_chars)(NuGCut& c) = nullptr;
  void (*char_inst)(const NuGCut& c, int i, NuGCutCharRec& rec) = nullptr;
  void (*char_reset)(NuGCutInstance& in) = nullptr;
  void (*char_draw)(float t, NuGCutInstance& in, int i, NuGCutCharRec& rec, int menu) = nullptr;
  void (*rigid_refl)(const NuGCut& c, int i, const NuGCutRigidRec& rec, const float m[4][4]) = nullptr;
};
void NuGCutSetCallbacks(const NuGCutCallbacks& cb);
// 8003F018's table (DAT_804081EC): the game's locator types for locators of kind 2, by name; 0x14-byte records
// {name, ?, +0x08 fn, ?, +0x10 update}, ended by a null name. This game's (801E0CE0): "blaster" only (update 8011EDD8).
struct NuGCutLocatorType {
  const char* name;
  std::uint32_t update_fn;  // +0x10 (the original's address; the update is not ported)
};
void NuGCutSetLocatorTypes(const NuGCutLocatorType* table);  // 8003F018 (also clears the instance list)

// 8003E9B8(t, entry, m, &visible, &anim, &rate, &blend, &start, &layers): a character entry at time t through its
// animation (+0x44: node 0's curves 0..2 translation, 3..5 rotation (joint flag 1), 6 visible, 7 animation (< 0:
// 0xFF), 8 blend, 9 rate, 10 start, 11 layer mask; missing curves: +0x5C bit 1, +0x5D, +0x61, +0x58, +0x63, -1),
// the z flips, then the entry matrix's row lengths as scale. No animation: the entry's own values and matrix.
struct NuGCutCharState {
  float m[4][4];
  int visible = 0;
  int anim = 0;
  float rate = 0.0f, blend = 0.0f, start = 0.0f;
  int layers = -1;
};
void NuGCutCharEval(const NuGCut& c, int i, float t, NuGCutCharState& out);
// 8003F0E0(menu): every instance's draw (8003C754: playing and in view, not skipped): the rigid entries with
// flag 2 (8003E328), the characters (800403FC -> the game's callback); locators not ported.
void NuGCutDrawAll(int menu);

}  // namespace lsw
