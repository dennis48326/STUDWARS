// gameapi ai/aisys/aisys.c (port, the level's AI data and its spawns). Original: 80086A04 (the .ai2 reader;
// world +0x2E8 = the record, 0x138C bytes), 80085A50 (its paths; Ghidra calls it AISysBufferAlloc),
// 8012A138 (the reader's tail, DAT_80408D34), 8012CE74 (a character name -> type, DAT_80408D14), 8012C884 (at
// mode start: level scripts, 800A4C78 the inactive creatures, 800A53DC their first activation), 80129CCC (the
// AI update: 80129F6C one area a frame), 800D0964's first part (the waiting spawns), 8008F180 / 800868B4 (the
// spawn groups).
//
// File: levels\<dir>\ai\<name>.ai2 (or ai_freeplay\ in free play), little-endian (8006F8A8(1) swaps), the
// version first (6..14 on the disc).
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "game/aiscript.hpp"
#include "nu2/nuspecial.hpp"

namespace lsw {

struct LevelWorld;
struct PathCnxPool;
struct ObjCtrlPool;
struct Creature;

// A path's link (0x28 bytes at path +0x7C).
struct AiLink {
  std::uint8_t a = 0, b = 0;      // +0x00 / +0x01: its two nodes
  std::int32_t f4 = 0, f8 = 0;    // +0x04 / +0x08 (copied to +0x0C / +0x10): flags (8012A138 converts v < 12)
  std::int16_t x14 = 0, x16 = 0;  // +0x14 / +0x16
  float x18 = 0.0f, x1c = 0.0f;   // +0x18 / +0x1C
  float x24 = 0.0f;              // +0x24: PathConnectionMaxLength's length (80083190; not in the file)
  std::uint8_t x21 = 0;           // +0x21 (flag 0x20000000 links, 8012AD98: set by a script action 800856F8 (not
                                  //   ported) and the path-connection controllers 8012BF24 (pathcnx.cpp))
};

// A path's node (0x58 bytes at path +0x78).
struct AiNode {
  std::string name;               // +0x00 (allocated; empty when the length is 0)
  float pos[3] = {};              // +0x04..+0x0C
  float r = 0.0f, r2 = 0.0f;      // +0x10 / +0x14 (r squared)
  float ylo = 0.0f, yhi = 0.0f;   // +0x18 / +0x20 (v < 8: y -+ 0.2)
  float x1c = 0.0f, x24 = 0.0f;   // +0x1C / +0x24: ylo - y, yhi - y (kept when the node moves with its special)
  std::uint8_t nlinks = 0;        // +0x28
  std::uint8_t x29 = 0, x2b = 0;  // +0x29 / +0x2B (8008A914: 4 the special is off (links blocked), 2 it moves)
  std::uint8_t has_special = 0;   // +0x2A (the special named was found)
  std::int16_t x2c = 0;           // +0x2C
  std::string special;            // its name in the file
  NuSpecial sp;                   // +0x3C: the level scene's special by that name (80012D00 at load)
  float special_v[3] = {};        // +0x48..+0x50
  std::vector<int> links;         // +0x30: indices into the path's links
  std::int16_t x54 = 0, x56 = 0;  // +0x54 / +0x56 (v > 4)
  // 8008A370's cache (two entries: the last nodes asked for and their distances; 0xFF none at load):
  std::uint8_t x2e = 0xFF, x2f = 0xFF;  // +0x2E / +0x2F
  float x34 = 0.0f, x38 = 0.0f;         // +0x34 / +0x38
};

// A path's 0x28-byte record (path +0x84, count +0x14; v > 4).
struct AiPathSet {
  std::string name;
  std::uint8_t n10 = 0, n11 = 0;
  std::vector<std::uint8_t> b4, b8, bc;   // +0x04 (nodes bytes), +0x08 (+0x10 bytes), +0x0C (+0x11 bytes)
  std::vector<std::vector<std::uint8_t>> rows;  // +0x14 (+0x10 rows of +0x10 bytes)
  std::uint32_t mask[4] = {};             // +0x18..+0x24 (bits from DAT_80408D08's names)
};

struct AiPath {  // 0x88 bytes
  std::string name;                     // +0x00
  std::uint8_t x11 = 0;                 // +0x11
  std::vector<AiNode> nodes;            // +0x78 (count +0x10)
  std::vector<AiLink> links;            // +0x7C (count +0x12)
  std::vector<std::vector<std::uint8_t>> table;  // +0x80: nodes x nodes bytes
  std::vector<AiPathSet> sets;          // +0x84 (count +0x14)
  std::uint8_t x18[32] = {};            // +0x18: a bit per node whose special was looked up (8008A914)
  std::uint8_t x38[32] = {};            // +0x38: +0x58 of the frame before (80129CCC)
  std::uint8_t x58[32] = {};            // +0x58: a bit per node a creature reached (80089440, 8008794C)
};

// A trigger area (0x38 bytes, aisys +0x2C, count +0x28).
struct AiArea {
  std::string name;              // +0x00
  float centre[3] = {};          // +0x10
  float half[3] = {};            // +0x1C / +0x20 / +0x24 (x half width, y height, z half depth)
  std::int16_t angle = 0;        // +0x28
  std::uint8_t x2a = 0;          // +0x2A (80129F6C: 1 a pad player inside, 2 a creature with neither +0x208 bit 1 nor 4, 4 a baddie (+0x208 bit 1))
  std::uint32_t mask[2] = {};    // +0x30 / +0x34 (the creatures inside, bit = +0x291 in a 64-bit mask)
};

// A locator (0x3C bytes, aisys +0x24, count +0x20).
struct AiLocator {
  std::string name;              // +0x00
  float pos[3] = {};             // +0x10
  std::int32_t angle = 0;        // +0x1C (the int16 read, sign-extended)
  int path = -1;                 // +0x20 (its path, by index)
  std::uint8_t x28 = 0;          // +0x28
  int link = -1;                 // +0x24 (the path's link)
  float x30 = 0.0f, x34 = 0.0f;  // +0x30 / +0x34
  std::int32_t x38 = 0;          // +0x38 (v > 14)
};

// A spawn record (0xA8 bytes, aisys +0x14, count +0x10).
struct AiSpawn {
  std::string name;               // +0x00
  std::string script;             // +0x20 ("default" when empty)
  std::string char_name;          // (read 16 / 32 bytes)
  std::uint8_t type = 0xFF;       // +0x5D (8012CE74: the character type, 0xFF none)
  float pos[3] = {};              // +0x30
  std::int32_t angle = 0;         // +0x3C (the int16 read, sign-extended)
  std::uint8_t count = 0;         // +0x5E (members)
  std::uint8_t cols = 0;          // +0x5F (formation columns)
  std::uint32_t member_mask = 0;  // +0x60 (members made)
  float dx = 0.0f, dz = 0.0f;     // +0x64 / +0x68 (formation spacing)
  std::int32_t flags = 0;         // +0x58 (bit 0 -> creature +0x440 bit 0x1000000)
  int path = -1;                  // +0x40
  std::int8_t x48 = 0;            // +0x48
  int link = -1;                  // +0x44
  float x6c[4] = {};              // +0x6C..+0x78 (v > 2)
  int area = -1;                  // +0x80 (v > 3: by name)
  int locator = -1;               // +0x84 (v > 5: by name)
  std::uint8_t level = 0;         // +0x88 (the lowest difficulty that has it; 1 when v < 8)
  std::int8_t x89 = 0, x8a = 0;   // +0x89 / +0x8A
  std::uint8_t mode = 0;          // +0x8B (0 at once, 1 when a player enters +0x7C, 2 by script)
  float x8c = 0.0f, x90 = 0.0f;   // +0x8C / +0x90
  float delay = 0.0f;             // +0x94 (per member: member n waits n x this)
  int mode_area = -1;             // +0x7C (mode 1: by name)
  float x98[4] = {1, 1, 1, 1};    // +0x98..+0xA4 (-> creature +0x234..+0x240)
};

// The 0x4C-byte records (aisys +0x1374, count +0x1370; v > 12).
struct AiRec4C {
  float f[0x13] = {};             // +0x00..+0x48 as floats (+0x0C = +0x40 = +0x44 at first)
  std::int32_t x38 = 0, x3c = 0;
  std::uint8_t x48 = 1, x49 = 0, x4a = 0, x4b = 0;
  std::string special;            // (its name; +0x4B = found)
  NuSpecial sp;                   // +0x20 (80086A04: 80012D00 in the level scene, with the warning)
};

// A spawn group (aisys +0x30 + k x 0x134, 16 slots: 8008F180 / 800868B4).
struct AiGroup {
  std::uint32_t flags = 0;        // +0x50 (bit 31 in use; 0x10000000 moving as a formation (FormationMove /
                                  // BreakFormation); 0x20000000 reversed (rows walked last to first); 0x08000000 a
                                  // row is turning a corner (8008CDE8))
  Creature* leader = nullptr;     // +0x00 (member 0)
  std::int16_t turn = 0;          // +0x04 (speed / (width x 60) as an angle rate)
  std::uint8_t rows = 0;          // +0x06
  std::uint8_t count = 0;         // +0x07
  std::uint8_t cols = 0;          // +0x08
  Creature* members[16] = {};     // +0x0C
  std::uint32_t placed = 0;       // +0x4C (a bit per member placed)
  struct Row {                    // +0x54 + row x 0x34
    // +0x00..+0x14: the row's place on the path (its first member's +0x3AC..+0x3C0 when placed): path, link (by
    // index, -1 none), direction (0 toward the link's second node), flags, place along / across.
    int path = -1, link = -1;     // +0x00 / +0x04
    std::uint8_t dir = 0;         // +0x08
    std::uint32_t x0c = 0;        // +0x0C
    float t = 0.0f, across = 0.0f;  // +0x10 / +0x14
    float pos[3] = {};            // +0x18
    std::uint32_t angle = 0;      // +0x24
    int next = -1;                // +0x28 (the link it turns onto, by index; -1 none)
    std::uint8_t next_dir = 0;    // +0x2C
    std::uint8_t placed = 0;      // +0x2D (a bit per column)
    std::uint32_t x30 = 0;        // +0x30 (bit 31 turning right (negative), 0x40000000 turning)
  } row[4];
  float width = 0.0f;             // +0x124
  float dx = 0.0f, dz = 0.0f;     // +0x128 / +0x12C
  float speed = 0.0f;             // +0x130
};

// 8008F180(dx, dz, speed, aisys, cols): the first free group slot (null with cols 0 or none free).
struct AiSys;
AiGroup* AIGroupNew(AiSys& s, float dx, float dz, float speed, int cols);
// 800868B4(group, c): c joins the group (its column +0x395 / row +0x396; at most 16, 4 rows).
void AIGroupAdd(AiGroup* g, Creature& c);
// 8008F1F0(group): the slot zeroed (freed).
void AIGroupFree(AiGroup* g);

// The level's AI record (world +0x2E8).
struct AiSys {
  bool loaded = false;            // (the file was found)
  int version = 0;
  std::vector<AiPath> paths;      // +0x0C
  int cur_path = 0;               // +0x0C's +8: the current path (8008F294 sets it; the first at mode start)
  std::vector<AiSpawn> spawns;    // +0x10 / +0x14
  std::vector<AiLocator> locators;  // +0x20 / +0x24
  std::vector<AiArea> areas;      // +0x28 / +0x2C
  std::vector<AiRec4C> recs;      // +0x1370 / +0x1374
  AiGroup groups[16];             // +0x30
  std::uint32_t x1378 = 0;        // +0x1378 (byte 0: the area checked next; bit 0x8000 activated)
  std::int32_t x137c = 0;         // +0x137C (8012A138 when the tail's name is "LEGO": no file reaches it)
  std::vector<std::unique_ptr<Script>> scripts;  // +0x18: the level's scripts (8007E3CC, part 36)
  Creature* p1 = nullptr;         // +0x1380: DAT_80409004 (set each frame by 80128D58 -> 800875F8)
  Creature* p2 = nullptr;         // +0x1384: DAT_80409008
  // The level scripts' contexts (world +0x2F0 + i x 0x50, count +0x2EC; 8012C884): "Level", "Level1".."Level7".
  ScriptCtx level_ctx[8];
  int level_ctx_count = 0;
  // World +0x570: the path-connection controllers (8012CA84 right after the .ai2 load; game/pathcnx.hpp).
  std::shared_ptr<PathCnxPool> cnx;
  // World +0x574: the object controllers (80108AAC after the AI load; game/pathcnx.hpp).
  std::shared_ptr<ObjCtrlPool> objctrl;
};

// 80086A04: the level's .ai2 (world +0x2E8); called from 800CAEC0 when the level has no flags 0x5000.
void AISysLoad(LevelWorld& w);
// The current world's record (null when none).
AiSys* AISys();
// 8012CA84(ai, world +0x188, count) -> world +0x570: the path-connection controller pool of the world just loaded.
void AISysCnxCreate(const LevelWorld& w, int count);
// 80108AAC(ai, world +0x188, world +0x1C0, count) -> world +0x574: the object controller pool.
void AISysObjCtrlCreate(const LevelWorld& w, int count);
// DAT_803E0298 byte 1: the difficulty.
std::uint8_t AIDifficulty();
// 8012C884 (from 800B4DF0 at mode start after a world start): level scripts (not ported), 800A4C78, 800A53DC.
void AISysModeStart();
// 800AB8C8 (800CCAFC, the level's end): the level state record's +0x08 / +0x0C = the creatures (by index) alive
// (+0x20C bit 31) from a record (+0x208 0x400) whose spawn state (+0x40C) is 3 (gone): 800A53DC keeps them gone.
void AISysStoreState(const LevelWorld& w);
// 80129CCC: the AI update (from 8009FB78 before the Force update): path nodes, one area (80129F6C), level
// scripts (not ported).
void AISysUpdate(float dt);
// 800B4DF0's players' part: each of the 8 players (801D5338) gets a script: its character's, else Jedi /
// NonJedi / Droid by the character's flags, else "party" (free play: "Freeplay": not ported); "InActive"
// keeps it inactive.
void AISysPlayerScripts(AiSys& s);
// 800D0964's first part: the creatures from spawn records not yet placed (wait, area, difficulty).
void AISysSpawnUpdate(float dt);

// The world slots (not in the original's shape): the original keeps this module's per-level data in the world
// record (two of them, PTR_DAT_80409410 / 80409414); the port keeps it in globals and moves it to and from a
// stash per world slot when the current world changes (load_level). Reset = the state before a load.
void AISysWorldSwitch(int from, int to);
// 8008A914: node n's special, once a frame (path +0x18): off (not drawn, no equivalent, 8012A3F4) -> its links
// blocked (0x10000000); back on -> unblocked; on: the node follows it (+0x48 through its matrix), links' lengths /
// angles / 0x8000000 redone, +0x2B 2 while it moves.
void AINodeSpecial(AiPath& p, int n);
void AISysWorldReset();

// The level-code antinodes (DAT_801BC3F8: 16 records of 0x4C, after the AI file's own +0x1374 ones in the crowd
// passes' list). Their reader is 80088AAC (AIAntinodePass: each antinode's callback +0x4A on creatures within reach,
// from the crowd passes 80088CD8 / 8008911C, aiaware.cpp).
struct AiAntinode {
  float pos[3] = {};       // +0x00
  float r = 0.0f;          // +0x0C
  float ylo = 0.0f;        // +0x10: pos.y - DAT_80408CDC (0.2)
  float x14 = 0.0f;        // +0x14
  float yhi = 0.0f;        // +0x18: pos.y + 0.2
  std::uint8_t x1c[0x2C] = {};  // +0x1C..+0x47 (+0x20 a special, +0x2C its offset: the tracked kind, unused here)
  std::uint8_t used = 0;   // +0x48
  std::uint8_t flags = 0;  // +0x49: 1 made by 8008EFD0, 4 freed after the next 80088AAC
  std::uint8_t cb = 0;     // +0x4A: the callback (PTR_FUN_801BC8B8)
  std::uint8_t x4b = 0;    // +0x4B: follows its special
};
// 8008EFD0(r, pos): the first free record made (cleared, used, flag 1) at pos with radius r; null when all 16 are used.
AiAntinode* AIAntinodeAdd(float r, const float pos[3]);
// 8008F090: a record with flag 1 cleared (freed).
void AIAntinodeRemove(AiAntinode* a);
// 800CB8F0's 80155D54(&DAT_801BC3F8, 0, 0x40): only record 0's first 0x40 bytes (its used byte stays).
void AIAntinodesWorldStart();
// 800875F8's first loop: the level's antinodes that follow a special (+0x4B) placed through its matrix.
void AIAntinodesFollow(AiSys& s);
// 80088AAC: every listed creature's walk point steered round the antinodes it is about to enter.
void AIAntinodePass(AiSys* s, const std::vector<Creature*>& list);
}  // namespace lsw
