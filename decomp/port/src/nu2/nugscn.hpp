// nu2api nu3d/ngc/nugscn.c: GameCube scenes (.csc, "02UN" block files). Port.
//
// The original loads the file into the level's memory and fixes its self-relative offsets up into
// pointers in place (8002963C and the block readers). On a 64-bit PC a pointer no longer fits in the
// 32-bit fields, so the port keeps the file exactly as on the disc (big-endian, offsets unresolved) and
// resolves an offset when it is read (Rel / CmdTarget below). The scene record itself (the original's
// 0x1DC-byte block at DAT_8040a364) is a native struct holding the same items.
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "nu2/nuportal.hpp"
#include "nu2/nutexanm.hpp"

namespace lsw {

// A self-relative offset field: 0 = null, else the field's own address + the value (8002963C's fix-ups).
inline const std::uint8_t* Rel(const std::uint8_t* field) {
  const std::int32_t v = std::int32_t((std::uint32_t(field[0]) << 24) | (std::uint32_t(field[1]) << 16) |
                                      (std::uint32_t(field[2]) << 8) | field[3]);
  return v ? field + v : nullptr;
}

// Display-list commands (8 bytes {u8 op, u8 kind, u16, s32 offset}); names from nudlist.c's dump 80011EC4.
enum NuDlOp : std::uint8_t {
  NUDL_MTL = 0x80, NUDL_TXTRLOAD = 0x81, NUDL_GEOMCALL = 0x82, NUDL_MTXLOAD = 0x83, NUDL_TERMINATE = 0x84,
  NUDL_MTL_CLIP = 0x85, NUDL_CLUT = 0x86, NUDL_DUMMY = 0x87, NUDL_DLIST = 0x88, NUDL_DYNAMIC_GEOMETRY = 0x8B,
  NUDL_TRANSFORM_REF = 0x8C, NUDL_NEXT = 0x8D, NUDL_END_ITEM = 0x8E, NUDL_FACEON = 0x8F,
  NUDL_FACEON_TRANSFORM = 0x90, NUDL_GEOMCALL2D = 0x93, NUDL_LIGHTS = 0x94, NUDL_CAMERA = 0x9A,
};
// The command's payload: the offset is relative to the command itself (8002963C: pbVar12 + *(pbVar12 + 4)).
inline const std::uint8_t* CmdTarget(const std::uint8_t* cmd) {
  const std::int32_t v = std::int32_t((std::uint32_t(cmd[4]) << 24) | (std::uint32_t(cmd[5]) << 16) |
                                      (std::uint32_t(cmd[6]) << 8) | cmd[7]);
  return v ? cmd + v : nullptr;
}

struct NuMtl;  // ngc_mtl.hpp

// A spline (0TSS, 80028DAC): the 0xC record {s16 point count, s16 stride, -> name, -> points}. The points are
// big-endian float triples in the file (stride 12: the name -> stride table DAT_80407E94 is null).
struct NuSpline {
  int count = 0;
  int stride = 12;
  const char* name = nullptr;
  const std::uint8_t* points = nullptr;
  void point(int i, float out[3]) const;  // point i as native floats
};

// An instance animation (LBAI, 800286B4: the 0x60-byte records). The record's matrix is the one the
// instance is drawn with (instance +0xC4 -> the record, else its own +0x40).
struct NuInstAnim {
  float mtx[4][4] = {};   // +0x00: the instance's +0x00 at load; each update = the anim's matrix + the
                          //        instance's position (+0x70)
  float rate = 0.0f;      // +0x40: frames per frame (x 60 per second)
  float delay = 0.0f;     // +0x44: start time while waiting (flag 0x20000000)
  float extra = 0.0f;     // +0x48: frames held past the end
  float time = 0.0f;      // +0x4C
  std::uint32_t flags = 0;  // +0x50: 0x80000000 playing, 0x40000000 backwards, 0x20000000 waiting,
                            //        0x10000000 looping
  float rate0 = 0.0f;     // +0x54: the rate at level load (800CAEC0 copies +0x40); doors restart with it
  float last = 0.0f;      // +0x58: the time last evaluated
  int anim = 0;           // +0x5C (byte): index into the scene's animations (BILA)
  int inst = 0;           // +0x5E (u16): the instance (set at load)
  float out[4][4] = {};   // the scene's +0x4C matrices (one per record): the anim's last matrix
};

// The scene record (original: 0x1DC bytes from NuGScnBufferAllocAligned; field offsets noted).
struct NuGScn {
  std::vector<int> tids;                    // +0x00 / +0x04: global texture ids (0TST, 800294C8)
  std::vector<NuMtl*> mtls;                 // +0x08 / +0x0C: materials (00SM, 800282E8)
  std::vector<NuSpline> splines;            // +0x2C / +0x30: splines (0TSS, 80028DAC)
  std::vector<NuTexAnim> tex_anims;         // +0x7C / +0x80: texture animations (0SAT, 80028444), linked in order
  const std::uint8_t* names = nullptr;      // +0x34: name table (LBTN)
  int bounds_count = 0;                     // +0x180 / +0x184: bounds set (SDNB)
  const std::uint8_t* bounds_a = nullptr;   // +0x188: 16-byte records
  const std::uint8_t* bounds_b = nullptr;   // +0x18C: 32-byte records
  const std::uint8_t* disp = nullptr;       // +0x1A0: the display scene (PSID)
  std::vector<NuInstAnim> inst_anims;       // +0x44 / +0x48 (LBAI) and +0x4C (their matrices)
  std::vector<int> inst_anim_of;            // per instance: +0xC4 as an index (-1 = none)
  std::vector<const std::uint8_t*> anims;   // +0x50 (BILA): format-2 animations (nuanim.hpp), null = none
  bool has_anims = false;                   // +0x50 != 0
  NuPortalSet portals;                      // +0x88 .. +0xB4 (TROP, 80028B88)
  bool has_portals = false;                 // +0x1C8 != 0 (points at +0x88)
  const std::uint8_t* tex_headers = nullptr;  // +0x19C: 0x3C-byte texture headers
  int tex_count = 0;                        // +0x198
  int version = 0;                          // DAT_8040ad98: the file's version (02UN first word)

  // The loaded file (the original's level memory); kept for the scene's lifetime, aligned as on the
  // console (8002A4B0: 32-byte boundary + 0x10).
  std::unique_ptr<std::uint8_t[]> storage;
  const std::uint8_t* file = nullptr;
  std::size_t size = 0;
  std::vector<std::unique_ptr<NuMtl>> mtl_storage;

  // 8002A3A8 (the scene's destroy): its textures leave the GX table; the port also drops the
  // geometry measurements kept for its memory.
  ~NuGScn();
};

// 80029050(dt, s): the instance animations advanced by dt frames (the game: DAT_80408E9C x 60; 0 at level
// start) and evaluated (instances drawn, flag 2, only).
void NuGScnUpdate(NuGScn& s, float dt);
// The matrix instance i is drawn with: its animation record's (+0xC4), else null (its own +0x40).
const NuInstAnim* NuGScnInstAnim(const NuGScn& s, int i);

// 800138D4: the scene's spline with this name (case folded), null when none.
const NuSpline* NuSplineFind(const NuGScn* s, const char* name);

// 8002A4B0 NuGScnLoad: path with the extension swapped to .csc, loaded and read. Null when missing.
std::unique_ptr<NuGScn> NuGScnLoad(const char* name);
// 80029EC8 NuGScnRead: the block loop over a loaded file.
std::unique_ptr<NuGScn> NuGScnRead(std::unique_ptr<std::uint8_t[]> storage, const std::uint8_t* file, std::size_t size);

// 8002963C's part: a display scene (PSID) in s's memory: its MTL commands' materials (s.mtls, by their file
// bytes) compiled and the scene registered with the display-list manager (also the .chg reader's).
void NuGScnReadDisplay(const std::uint8_t* disp, NuGScn& s);

// Display scene header (PSID, 8002963C) fields used by the port.
inline const std::uint8_t* DispCommands(const NuGScn& s) { return Rel(s.disp + 0x08); }

}  // namespace lsw
