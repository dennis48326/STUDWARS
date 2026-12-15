// nu2api nu3d/ngc/nuhgobj.c: hierarchical objects (characters, .chg files). Port.
//
// A .chg file (NuGHGReadEx 8002A948, version 2) is loaded whole; its header's offsets are file-relative
// (the original adds the file's address; the port resolves them when read, see At()). Header words:
//   [0] size  [1] version  [2]/[3] texture count / offset table (0x3C-byte headers, as .csc)
//   [4]/[5] material count / offset table (0x11C-byte records: +0xF4 texture index 1-based, 0 none;
//           +0xB4 next material: -1 none, else that index)
//   byte 0x1B joint count, [7] joints (0x60: +0x30 quaternion, +0x4C name, +0x50 parent, 0xFF root),
//   [8] local bind matrices (0x40, Nu row-vector 4x4), [9] inverse bind matrices,
//   byte 0x2B / [0xB] a joint byte map (80018F78's animated joints), [0xC] names,
//   byte 0x3B / [0xF] the locator map, byte 0x43 / [0x11] locators (0x50: matrix, +0x40 name, +0x44 joint),
//   byte 0x4B layer count / [0x13] layers (0x14: {-> ?, -> [joints] rigid specials, -> skinned special,
//           -> [joints] rigid specials, -> skinned special}),
//   [0x14] shadow records (0x10, until byte +0xF == 0xFF), [0x15..0x1F] floats (+0x48 / +0x54 = bounds),
//   [0x24] the display scene (PSID, read as a scene's: 8002963C).
// A special is {-> scene record (its +0x1A0 = the display scene), 0, -> the 0xD0 instance}.
#pragma once
#include "nu2/nugscn.hpp"

#include <cstdint>
#include <memory>
#include <vector>

namespace lsw {

struct NuHGobj {
  // The original's 0x98-byte record: +0x00 texture ids / +0x04 count, +0x08 materials / +0x0C count, +0x84
  // the display scene. The port keeps them in a scene record (its textures / materials / display list).
  NuGScn scn;
  int njoints = 0;                         // +0x7C
  const std::uint8_t* joints = nullptr;    // +0x14 (0x60 each)
  const std::uint8_t* local = nullptr;     // +0x18 (0x40 each)
  const std::uint8_t* inv_bind = nullptr;  // +0x1C (0x40 each)
  int nmap = 0;                            // +0x7D
  const std::uint8_t* joint_map = nullptr; // +0x20
  int nlocmap = 0;                         // +0x80 (file byte 0x3B)
  const std::uint8_t* locmap = nullptr;    // +0x2C (file word 0xF: a locator slot -> its record, 0xFF none)
  int nlocators = 0;                       // +0x7F
  const std::uint8_t* locators = nullptr;  // +0x28 (0x50 each)
  int nlayers = 0;                         // +0x7E
  const std::uint8_t* layers = nullptr;    // +0x24 (0x14 each)
  const std::uint8_t* shadows = nullptr;   // +0x3C
  int nshadows = 0;                        // +0x94
  std::uint8_t x81 = 1;                    // +0x81: the shadow records skipped (each caller sets it)
  float bmin[3] = {}, bmax[3] = {};        // +0x48 / +0x54

  // A file-relative offset (the original's fix-up: base + value; 0 = none).
  const std::uint8_t* At(std::uint32_t off) const { return off ? scn.file + off : nullptr; }
};

// 8002A948 NuGHGReadEx: the .chg for this name (extension swapped). Null when missing or not version 2.
std::unique_ptr<NuHGobj> NuGHGRead(const char* name);

// 80018F78 with no animated joints: the rest pose. joint[i] = local[i] x joint[parent] (local for a root).
struct NuJointTurn;  // (nuanim.hpp)
// With joint turns: each turned joint's local = Rotate(turn rot) + turn trans x local (whatever its flags).
void NuHGobjRestPose(const NuHGobj& hg, float (*joint)[4][4], const NuJointTurn* turns = nullptr,
                     int nturns = 0);

// 80024F68: draw the object's layers at the Nu matrix world with these joint matrices (model space).
// layers: the layer indices (null: layer 0 only). morph: per layer, its morph weights (null: none).
// Rigid specials (layer fields 1 / 3) at joint x world (80013070); skinned ones (2 / 4) through 80013124
// with palette[i] = inverse bind[i] x joint[i]. Returns 0 when the object is outside the view.
int NuHGobjDraw(NuHGobj& hg, const float world[4][4], int nlayers, const short* layers,
                const float (*joint)[4][4], const float* const* morph);

// 8002B518: the locator record (0x50) for slot i through the map, null when none.
const std::uint8_t* NuHGobjLocator(const NuHGobj& hg, int i);
// 8002B49C(hg, i, world, joints, out): slot i's locator matrix in the world: its matrix (record +0) x its joint's
// (record +0x44, 0xFF none) x world (8000EB44 = 8000EEDC). The slot must have a record.
void NuHGobjLocatorMatrix(const NuHGobj& hg, int i, const float world[4][4], const float (*joint)[4][4],
                          float out[4][4]);

// 8000EEDC: out = a x b (Nu row-vector 4x4 matrices; out may be a or b).
void NuMtxMul(float out[4][4], const float a[4][4], const float b[4][4]);

}  // namespace lsw
