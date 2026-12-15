// gameapi characters/apicharacter + apiobject (port, the model side). Original: 80091FC0
// APICharacterSysInit (the system record 80408DF0, 0x38 bytes), 80092230 (load a model list), 800952D8
// (a type's model loaded), 800A2100 (the per-type info records), config.c 80116FEC / 80114AE8 / 80114874
// (each type's chars\<dir>\<file>.txt: the layer masks).
//
// The character table 801D2DD0 (0x85 x 0x48 bytes, static DOL data: char_tables.inc): +0x00 text id, +0x04
// flags (1 = no key table in the .txt, 2 = model kept), +0x08 dir, +0x0C file, +0x10 anim list (0x40-byte
// records {-> name, s16 index, flags: 1 permanent, 4 .can/.ca3, 8 .cbs, 0x8000 skipped}), +0x14 / +0x18
// callbacks, +0x20 -> info record (0xEC bytes; 803E05F0 + type x 0xEC from 800A2100), +0x38 scale.
// System record: [0] types (0x85), [1] model slots (0x20, 0x54 bytes each: +0 s16 type, +4 the model, +8 /
// +0xC / +0x10 per-anim arrays (0x60), +0x14 16 locators), [2] anims per model (0x60), [3] kept slots, [4]
// slots in use, [5] anim cache entries (0x380 x 0x34), [6] slots, [7] s16 type -> slot (-1), [8] the
// character table, [9] the anim cache, [0xD] a callback (8013F548).
#pragma once
#include <cstdint>
#include <memory>

namespace lsw {

struct NuHGobj;
struct NuAnim;

constexpr int kCharTypes = 0x85;
constexpr int kCharSlots = 0x20;
constexpr int kAreaCount = 0x16;
constexpr int kAreaMap = 0x15;  // Map_E's area (the hub)

// An anim list record (0x40 bytes): flags 1 permanent, 2 loops, 4 .ca3 / .can, 8 .cbs, 0x20 another
// evaluator (8001AF8C path), 0x80 reverse start, 0x8000 skipped; f[0] +0x0C blend in, f[1] +0x10 blend out,
// f[2] +0x14 speed (time units a second, fpsec=), f[3] +0x18 speed reference (speedmul_speed=), f[4] +0x1C
// (speedmul_maxfps=), f[5] +0x20 (speed=), f[6..9] +0x24..+0x30 the events (frame= ...). The .txt anim blocks set
// them (80114AE8); flags there: 2 cycle, 8 bsa, 0x10 idle, 0x20 translate, 0x40 no head turn, 0x80 can play
// backwards, 0x100 footsteps.
struct CharAnim {
  const char* name;
  int index;
  std::uint32_t flags;
  float f[13];
  std::uint8_t priority = 0;  // +0x07 (priority=)
  std::uint8_t minreps = 0;   // +0x0A (minreps=)
  std::uint8_t maxreps = 0;   // +0x0B (maxreps=)
};

// An info record (803E05F0 + type x 0xEC): the default 801D2CE4's bytes (big-endian), with the fields the
// port reads kept natively.
struct CharInfo {
  std::uint8_t raw[0xEC];
  std::uint32_t layers_special = 0;  // +0x9C
  std::uint32_t layers_high = 0;     // +0xA0 (a creature's draw mask, +0x1060)
  std::uint32_t layers_medium = 0;   // +0xA4
  std::uint32_t layers_low = 0;      // +0xA8
  std::uint32_t layers_dead = 0;     // +0xAC
  std::uint16_t saber_text = 0xFFFF; // +0xC0 (800A2100's per-type value)
  std::uint8_t saber = 0xFF;         // +0xE4 (800A2100: 0 blue, 1 green, 2 red, 3 purple; -1 none)
};

struct CharEntry {
  int type;
  const char* dir;     // +0x08
  const char* file;    // +0x0C
  const CharAnim* anims;  // +0x10
  std::uint8_t raw[0x48];
  std::uint32_t flags() const;  // +0x04 (the original sets bit 2 when the model is kept)
  float scale() const;          // +0x38
  CharInfo* info() const;       // +0x20
};

constexpr int kCharAnims = 0x60;

// A model slot (0x54 bytes).
struct CharSlot {
  int type = -1;                  // +0x00
  std::unique_ptr<NuHGobj> model; // +0x04
  const CharAnim* anims[kCharAnims] = {};  // +0x08 (the list record of each loaded index)
  const NuAnim* data[kCharAnims] = {};     // +0x0C (.ca3 / .can)
  const NuAnim* blends[kCharAnims] = {};   // +0x10 (.cbs)
  const std::uint8_t* locators[16] = {};  // +0x14 (8002B518)
  ~CharSlot();
};

const CharEntry& Char(int type);

// 800B3D88's area pass: every level in an area's level list (801DC074 +0x00) gets that area and its index.
void AreaAssignLevels();
// An area's model list (801DC074 +0x04: {type, flag} pairs ending 0xFF).
const std::uint8_t* AreaModels(int area);
// An area record's flags byte (801DC074 + area x 0x68 +0x32): 1 no pick-ups (world +0x710), 4 / 8 read elsewhere.
std::uint8_t AreaFlags(int area);
// An area's level list (801DC074 +0x00: -1 ends; its length is the record's +0x3A, counted by 800B3D88).
const std::int16_t* AreaLevels(int area);
// The episode records 801DC9C4 (0x10 each, 3): +0 / +2 two text ids, +4 the areas (0xFF ends), +0xC their count
// (written at boot by 800B3D88: the DOL's byte is 0).
int EpisodeArea(int e, int i);
int EpisodeAreaCount(int e);
int EpisodeOpenAreas(int e);  // 800CC6FC
// 800BA87C(a, b, area, level): free play's team: 803E82B4 {type, 1} pairs = the two players (a / b, -1 = player i's
// creature; fewer than two: the level's pair or 3 / 4), the area's list (record +0x08), then for each ability
// (801D63A4[0..7] but 2) the team lacks a random unlocked character with it (800BA74C), and 0x49 with 0xF. The
// first two also go to 8040B024 (g_area15_players). Counts: DAT_80409200 all, DAT_8040B148 area, DAT_8040B144 extras.
void CharFreePlayList(int a, int b, int area, int level);
extern std::uint8_t g_free_list[0x42];
extern int g_free_count, g_free_extra, g_free_area;
// 800AB9F4 (from main at start-up and level changes in area 0x15): the hub's player list 8040B024
// {pick 0, pick 1, 0xFF} and model list 8040B048 {pick 0, 1, pick 1, 1, 0x49 (saucer), 1, 0xFF}; picks
// DAT_80409074 / 78 = 3 (Qui-Gon) / 4 (Obi-Wan).
void CharArea15Lists();
extern std::uint8_t g_area15_players[8];  // (8040B024..2B: also 800A45BC's carried types)
extern std::uint8_t g_area15_models[7];
extern std::uint8_t g_area15_pick[2];

// The character unlocks. 801D53C8 (0xC-byte records, the type first, 0xFF ends; here the types only): the 56
// characters the hub (and the shop) can show. 801D56C8 (0xFF ends, count DAT_8040B044, at most 0x3F): the unlocked
// list; its save copy = bits 803E0470 (the progress block +0x1D8, 5 words, bit t = type t).
extern const std::uint8_t kHubChars[57];
extern std::uint8_t g_unlocked[0x40];
extern int g_unlocked_count;
bool CharUnlocked(int type);          // 800AC304
int CharHubIndex(int type);           // 800AC340 (the hub record's index, -1)
int CharUnlock(int type);             // 800AAE44: appended + bit set if a hub character not listed (and room)
void CharUnlocksRebuild();            // 800AC384: the list from the bits (after a reset or a load)
void CharUnlockRange(int start, int n);  // 800AC444: the hub table's records start.. (n of them) unlocked
// DAT_8040B054 (800B3D88): the hub table index of type 0x5F, + 1 (the free-play cheat unlocks that many - 2).
int CharHubCount();
// 800AB428(force, a, b): the hub players DAT_80409074 / 78 (g_area15_pick) = a / b where unlocked and not the
// other's (types -1 kept), with force or level flags & 0x5002 == 2.
void CharPickPlayers(bool force, int a, int b, std::uint32_t level_flags);
void CharPickTestHook();              // LSW_PICK1=<type> (test hook, not in the original)
void CharUnlockTestHook();            // LSW_UNLOCK_CHARS=N (test hook, not in the original)

// 80091FC0 APICharacterSysInit(..., 0x85, 0x20, 0x60, 0x380, 801D2DD0, 8013F548).
void APICharacterSysInit();
// 800A2100: the info records (from 800B3D88 at boot).
void CharInfoInit();
// 800CC970 -> 80116FEC(1): every type's .txt (chars\charstxt.fpk when it loads; the port reads each file by
// its path, the original's branch without the pack: the pack holds the same files).
// LSW_CHAR_SURVEY=1: every character anim file's format and the anim records with flag 0x20 (test hook).
int CharSurvey();
void CharConfigLoad();
// 80092230: load the models of a list of {type, flag} byte pairs ending 0xFF; keep = the models stay (and
// are kept by later loads). anims = load their animations (pairs with a flag).
void CharLoadModels(const std::uint8_t* list, int keep, int anims);
// DAT_80408DF4 = 1: the next 80092230 adds to the loaded models instead of replacing the unkept ones.
void CharKeepNextLoad();
// 800AB7A0 GameLoadCharacterModels(list, permanent).
void GameLoadCharacterModels(const std::uint8_t* list, int permanent);
// PC: every model freed (shutdown: before the static geometry tables go).
void CharModelsFree();
// 800D4C00(0) + 800A1EE8(1) (800CB8F0, a world whose level record has flag 0x4000: the status screens): the models
// loaded after the kept ones are freed (8002B3A0 on each slot's model, from DAT_80408DF0 +0xC to +0x10) and dropped
// (+0x10 = +0xC), the level load buffer emptied (DAT_80408F7C = its base, cleared) with the anim buffer (+0x2C / +0x30
// = +0x28): the kept slots lose their non-permanent anims.
void CharDropLevelModels();
// 800952D8 (type -> slot != -1) / the slot.
bool CharModelLoaded(int type);
CharSlot* CharModelSlot(int type);
// Model slot i (DAT_80408DF0 +0x18 + i x 0x54).
CharSlot* CharSlotAt(int i);
// DAT_804093E8: the level's model list (800CA388: the list last loaded for an area), null before one.
const std::uint8_t* CharLevelModelList();
void CharSetLevelModelList(const std::uint8_t* list);
// DAT_804093EC: the area's character list (800CA388; the free-play swap does not apply to it), for the scripts.
const std::uint8_t* CharScriptList();
void CharSetScriptList(const std::uint8_t* list);
// 8012CD50 / 8012CE4C (the AI system's DAT_80408D08 / D10): a name's index in that list (0x40 "Everyone", 0xFF none)
// and an index's type.
int CharScriptIndex(const char* name);
int CharScriptType(int index);
// 800A2370 (once per level, after the music): every loaded anim of slots 0..30 gets its root joint's translation at
// time 0 (80019248 with callback 800AC7AC) in its list record's +0x34..+0x3C (f[10], f[11] = 0, f[12]).
void CharAnimRootOffsets();

}  // namespace lsw
