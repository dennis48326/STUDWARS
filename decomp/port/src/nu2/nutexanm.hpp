// nu2api nu3d/nutexanm.c (port, part): the texture animations.
//
// A scene's 0SAT block (80028444, nugscn.cpp) is a list of texture animations: each drives one material's texture
// through a list of frames (the scene's textures) by a small program, an assembled .ats script (ats\*.ats, assembled
// at boot by 80014EC0 from main 800A1FF0's list) found by its name (80015C34). Each animation gets a
// processor state (80015C88, 0xEC bytes); the scene's list is registered (80015DD0) for the frame step.
//
// 80015D40(bits): the game's switch word (DAT_80408EFC, set by the minicuts) in: DAT_8040A304 = bits, DAT_8040A300 =
// the bits that went off ((bits ^ old) & ~bits), DAT_8040A2FC = the bits that came on ((bits ^ old) & bits).
// The processor 800151CC reads them: a program whose switch mask (+0x12C) has a bit that went off jumps to that bit's
// off entry (+0xA8 + bit x 4); a bit that came on (mask +0x128) to its on entry (+0x28 + bit x 4).
// 80015EFC (each frame, and once at a new mode with the switches 0): DAT_8040A30C = 0x44 (the step, in the program's
// ticks), DAT_8040A310 = 0xFFFF (the scene mask), DAT_8040A308 = 1/60 (DAT_8018FF24), then 800151CC on every texture
// animation of every registered scene (DAT_80407BF4).
//
// The assembler 80014EC0(path, &buffer, &end): nufpar (80006C78 open, 80006398 lines, 800068F4 words, 80006E1C
// numbers) with the command table 801B14E8. Each line's first word is a command (800069F4, case-insensitive), else a
// word ending in ':' defines a label at the code's length. Commands -> code (shorts):
//   scriptmask n -> +0x1B8 = n         tex n -> 0,n               texr n -> 1,n
//   texadj a,b,c -> 2,a,b,c            texadjr a,b,c,d -> 3,a,b,c,d
//   wait n,r -> 4,T(n),T(r)            rate n,r -> 7,T(n),T(r)    (T(x) = short(x x 1/60 x 4096): frames -> ticks)
//   on b / off b -> the bit's entry (+0x28 / +0xA8 + b x 4) = the code's length, mask (+0x128 / +0x12C) |= 1 << b
//   label L / L: -> L at the code's length   goto L -> 9,L   gosub L -> 10,L   ret -> 0xC
//   btex c v L -> 0xB,c,v,L            untiltex c v -> 0xF,c,v    (c: = 0, < 1, > 2, <= 3, >= 4, ! or <> 5)
//   repeat n,r -> 0xD,n (0 -> 0xFFFF),r   repend -> 0xE   end -> 0x10
//   scriptname s -> +8 (32 chars)      xdef N -> a global name (8020AA98, 256), +0x130 / +0x170 [n] = its index / the
//   code's length              xref N -> 0x11,N's global index
// Labels are per file (8020A558: 64 names of 20 chars, reset per file); their pcs (80312D50) are not reset, so a label
// used but never defined takes an earlier file's value. 80014274 then replaces the label indices of 9 / 10 / 11 by
// their pcs and the program goes to the head of the list DAT_80407BF0.
//
// The processor 800151CC(state), per animation per frame step:
//   - a switch bit that went off (lowest first) whose off entry the program has: pc = that entry, the Repeat, Call
//     stacks and the wait cleared; then the same for a bit that came on (its on entry);
//   - the wait (+0xD8): when non-zero it loses the step (0x44); while still >= 1 nothing runs;
//   - otherwise instructions run until one ends the step: tex / texr / texadj / texadjr set the frame (+0xE4), put
//     frames[frame] in the material's texture (+0xF4, 80032AB0) and add the rate (+ rand % rate_rand) to the wait;
//     wait adds its ticks (+ rand % r); end stays put (ends every step). rate, goto, gosub / ret (16 deep), repeat /
//     repend / untiltex (16 deep; repeat n runs n + 1 times, repeat 0 = 0xFFFF = -1: for ever), btex and xref (every
//     other registered animation whose program xdefs that name jumps there) do not;
//   - a negative wait is cleared.
// The randoms are 8000C124(0) (AIRandomInt), as signed remainders.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace lsw {

struct NuMtl;

// An assembled .ats program (80014EC0: a 0x1BA-byte header, then the code).
struct NuTexAnimProg {
  NuTexAnimProg* next = nullptr;  // +0x000
  NuTexAnimProg* prev = nullptr;  // +0x004
  std::string name;               // +0x008 (scriptname, 32 chars)
  int on[32];                     // +0x028 (-1: none)
  int off[32];                    // +0x0A8 (-1: none)
  std::uint32_t on_mask = 0;      // +0x128
  std::uint32_t off_mask = 0;     // +0x12C
  std::int16_t xdef_name[32] = {};  // +0x130 (global name indices)
  std::int16_t xdef_pc[32] = {};    // +0x170
  int xdefs = 0;                  // +0x1B0
  std::uint16_t b1b6 = 0;         // +0x1B6 (bit 15 cleared)
  std::int16_t scene_mask = 1;    // +0x1B8
  std::vector<std::int16_t> code; // +0x1BA (+0x1B4 its length)
  NuTexAnimProg() {
    for (int i = 0; i < 32; ++i) on[i] = off[i] = -1;
  }
};

// 80015C88's state (0xEC bytes; numem when no buffer, else the scene's buffer).
struct NuTexAnimState {
  const NuTexAnimProg* prog = nullptr;  // +0x00 (80015C34's find)
  int pc = 0;                           // +0x04
  int loop_count[16] = {};              // +0x08 (Repeat counts)
  int loop_pc[16] = {};                 // +0x48
  int loops = 0;                        // +0x88
  int calls_ret[16] = {};               // +0x8C (Call returns)
  int calls = 0;                        // +0xCC
  int rate = 0;                         // +0xD0
  int rate_rand = 0;                    // +0xD4
  int wait = 0;                         // +0xD8
  NuMtl* mtl = nullptr;                 // +0xDC
  const std::int16_t* frames = nullptr; // +0xE0 (the record's texture ids)
  int frame = 0;                        // +0xE4
  std::uint32_t flags = 0;              // +0xE8 (bit 31: allocated by numem)
};

// A 0SAT record (0x20 bytes), resolved.
struct NuTexAnim {
  NuTexAnim* next = nullptr;  // +0x00
  NuTexAnim* prev = nullptr;  // +0x04
  std::vector<std::int16_t> frames;  // +0x08 -> the shorts pool, remapped to texture ids (+0x0C count)
  std::uint8_t b0e = 0;       // +0x0E (cleared)
  NuMtl* mtl = nullptr;       // +0x10 (material index -> the scene's material)
  NuTexAnimState state;       // +0x14 (80015C88 in the scene buffer)
  const char* name = nullptr;    // +0x18 (+ the scene's name table)
  const char* script = nullptr;  // +0x1C (+ the scene's name table): the program's name
};

// 80015BD0: the lists reset (programs, scene pool, global names, switches).
void NuTexAnimInit();
// 80014EC0: assemble one .ats file; the program (at the list's head) or null when the file can't be opened.
const NuTexAnimProg* NuTexAnimAssemble(const char* path);
// 800A1FF0: main's list (801BC904) assembled.
void NuTexAnimAssembleAll();
// 80015C34: the assembled program with this script name (stricmp against +8), null when none.
const NuTexAnimProg* NuTexAnimFindProg(const char* name);
// 80015C88(buffer, material, frames, program): a processor state reset.
void NuTexAnimStateInit(NuTexAnimState& st, NuMtl* mtl, const std::int16_t* frames, const NuTexAnimProg* prog);
// 80015DD0 / 80015E48: a scene's first animation into / out of the list (a pool of 64 nodes, 80015BD0).
void NuTexAnimRegister(NuTexAnim* first);
void NuTexAnimUnregister(NuTexAnim* first);

void NuTexAnimSignals(std::uint32_t bits);  // 80015D40
void NuTexAnimUpdate();                     // 80015EFC
std::uint32_t NuTexAnimSignalsOn();         // DAT_8040A2FC
std::uint32_t NuTexAnimSignalsOff();        // DAT_8040A300

}  // namespace lsw
