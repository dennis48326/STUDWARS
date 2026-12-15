// lego part.c's emitter half (80072D10..80075CD8): emitters that throw parts. A template (803D5680, 0x40 records
// of 0xB0) says what a part looks like (an instance of the level's or the things scene, or none: "NULL instance"),
// how it flies, how often it comes (on / off times) and which particle effects ride on it; an emitter (803D8280,
// 0x20 records of 0x6C) places a template in the world. Both come from .par files (80075760: the level's
// "<base>.par" from 8010BCF0, "stuff\general.par" at boot, empty); game code also starts templates by name
// (80074B88 + 80074D14: blowups, CreatureKill 0x5E, AddPartDebris; part 81 lists the rest) and a part's hit can start its sub-template (+0x1E0).
// The emitters run from PartsUpdate (8007373C) on their own clock DAT_804088A4.
#pragma once
#include <cstdint>

namespace lsw {

struct NuGScn;
struct LevelWorld;
struct EffectTable;  // game/debris.hpp

// A template (DAT_803D5680 + i x 0xB0). Fields by their offset; defaults = InitParts' (zero, instances -1).
struct EmitterTemplate {
  char name[16] = {};          // +0x00 (empty: free)
  std::int16_t inst[8] = {-1, -1, -1, -1, -1, -1, -1, -1};  // +0x10: scene instances, 9999 "NULL instance", -1
  std::int8_t src[8] = {-1, -1, -1, -1, -1, -1, -1, -1};    // +0x20: 0 the file's scene, 1 the things scene
  std::int8_t count = 0;       // +0x28: instances other than -1 / 9999
  std::int8_t pick = 0;        // +0x29: 0 random, 1 in turn (when count != 0)
  std::int8_t file = 0;        // +0x2A
  std::int8_t kind = 0;        // +0x2B: 80075760's second argument
  float life = 0;              // +0x2C: the part's life (descriptor [0x26])
  float vy = 0;                // +0x30: the velocity's y
  float gravity = 0;           // +0x34
  float rate = 0;              // +0x38: parts a second
  float bounce = 0;            // +0x3C (0.75 before version 8, DAT_8019A958)
  float pos_rand[3] = {};      // +0x40: +- around the emitter
  float vel_rand[3] = {};      // +0x4C: +- added to (0, vy, 0)
  float on_base = 0, on_rand = 0;    // +0x58 / +0x5C: how long it throws
  float off_base = 0, off_rand = 0;  // +0x60 / +0x64: how long it rests
  std::int16_t ang[3] = {};    // +0x68: the part's start angles about x, y, z
  std::int16_t ang_rand[3] = {};  // +0x6E: their +- ranges, also the spin bases (descriptor +0x9C..+0xA0)
  std::uint32_t flags = 0;     // +0x74: the part's flags (0x10 added for a NULL instance; 0x400000 distance gate)
  std::int32_t trail_a = 0;    // +0x78: effect (80064A28), trailed while flying (descriptor [0x19])
  std::int32_t trail_b = 0;    // +0x7C: a second one ([0x1A], version 9 on)
  float rate_a = 0, rate_b = 0;    // +0x80 / +0x84: their rates ([0x1B] / [0x1C])
  std::int32_t fx = 0;         // +0x88: an effect instance carried by the part ([0x17])
  std::int32_t hit_fx = 0;     // +0x8C: burst at a hit ([0x1D])
  std::int32_t sub = 0;        // +0x90: a template started at a hit ([0x1E], version 12 on)
  std::int32_t end_fx = 0;     // +0x94: burst when the part goes ([0x1F])
  std::int32_t sfx[4] = {};                // +0x98: sounds (8006DDC4 by name)
  std::uint8_t sfx_kind[4] = {};           // +0xA8: 1 on, 2 off, 3 each part, 4 every frame
  float range = 0;             // +0xAC: no parts at this distance from the eye or farther (0 = any; 25 before v10)
};

// An emitter (DAT_803D8280 + i x 0x6C).
struct Emitter {
  float pos[3] = {};           // +0x00
  std::int32_t tmpl = -1;      // +0x0C (-1: free)
  char name[16] = {};          // +0x10: the template's
  float next = 0;              // +0x20: the last part's time
  float t_on = 0;              // +0x24: when the current (or next) throwing starts
  float t_off = 0;             // +0x28: when it stops
  std::int16_t rot[3] = {};    // +0x2C / +0x2E / +0x30: about z, y, x (the file stores x, y, z)
  std::int8_t file = 0;        // +0x32
  std::int8_t cycle = 0;       // +0x33: pick mode 1's instance
  std::int32_t count = 0;      // +0x34: throwings left (80074D14; 0 = no limit)
  float time = 0;              // +0x38
  std::uint8_t has_sfx = 0;    // +0x3C
  std::uint8_t state = 0;      // +0x3D: 0 off, 1 on, 2 triggered off
  float dist = 0;              // +0x40: the eye distance last frame
  std::int16_t mode = 0;       // +0x44: 1 = driven by the command byte +0x46 (DAT_8038E7A0)
  std::int16_t trig = 0;       // +0x46
};

// InitParts' part (80071E9C from 800CA018): every template and emitter free, no file used.
void EmittersInit();
// 80075760(path, kind, scene): a .par file into file slot 0 (kind 0) or the first free of 1..7: its templates
// (instances named in `scene` or the things scene) and emitters. The slot, or -1.
int ParLoad(const char* path, int kind, NuGScn* scene);
// 80075B44: the file's templates and emitters freed. 80075CD8: the file off. 80075C78: its emitters' distances
// reset (9999.9), the file on and current (emitters added later belong to it).
void ParFree(int file);
void ParOff(int file);
void ParStart(int file);
// 80074B88: a template by name (-1). 80074C00: in the file (1..7) first, then in file 0.
int EmitterTemplateFind(const char* name);
int EmitterTemplateFindIn(const char* name, int file);
const EmitterTemplate* EmitterTemplateAt(int i);
// 800746F8(template, pos): a free emitter for the template in the current file; -1.
int EmitterAdd(int tmpl, const float pos[3]);
// 80074D14(template, pos, count): an emitter that throws `count` times (then frees itself), from now; -1.
int EmitterStartAt(int tmpl, const float pos[3], int count);
// 8010B6FC(table, name): the TEMPLATE (not the index) of the first entry from +0 (named) on whose name matches,
// ignoring case; -1 (also with no table).
int PartEffectFind(const EffectTable* t, const char* name);
// 8010B780(table, index, pos): with a table and 0 <= index < 6, the entry's template (when not -1) started at pos
// for one throwing (80074D14(.., pos, 1)). The six: TRAINING_P, ENG_POP, DOOKU_PART, MAUL_P_1..3.
void PartEffectAt(const EffectTable* t, int index, const float pos[3]);
// The world's +0x1BC table (nullptr before 8010BCF0).
const EffectTable* LevelPartEffects(const LevelWorld& w);
// 80074CD8.
void EmitterFree(int i);
const Emitter* EmitterAt(int i);
// 8007373C's first part: the clock DAT_804088A4 += dt; past 900 it and every emitter's times go back 800.
void EmittersClockAdvance(float dt);
// 80072D10(dt): each emitter of a file that is on throws its parts for this frame (80072410).
void EmittersUpdate(float dt);
// 8000C07C(&DAT_804088A0): the emitters' random float in [0, 1) (PartAdd's flag 0x100000 uses it too).
float EmitterRand();
// 8010BCF0 (8011A1D8's level load): world +0x5E4 = "<base>.par" (kind 1, the level scene) when it exists, +0x1BC
// = the template table (80109550): TRAINING_P, ENG_POP, DOOKU_PART, MAUL_P_1..3 (801DEB0C), then every template
// with instances. Not with level flags 0x5000.
void LevelParLoad(LevelWorld& w);
// 800CA018's: "stuff\general.par" (kind 0, the things scene).
void EmittersBootLoad();
// 800CBF60's part: +0x5E4 off and freed (80075CD8 + 80075B44); then, in one-world play (DAT_80408FD8 0, always
// here), every file 1..7 still on.
void ParLevelFree(LevelWorld& w);
// Test hooks (not in the original): LSW_NO_EMITTERS=1 skips 80072D10; LSW_TRACE_EMITTERS=1 logs loads and parts.
bool EmittersTrace();

}  // namespace lsw
