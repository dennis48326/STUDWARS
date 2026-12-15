// nu2api nu3d/ngc/nugscn.c (port): reading a scene file (.csc, "02UN" blocks). TOT's loader 8013FF10 and
// NuGScnRead 80140B20 (LSW1: 8002A4B0 / 80029EC8; the block readers are LSW1's with the scene record's fields
// moved, materials 8 bytes longer, and the new blocks 3ALA / DINI / PSBA / ONYD / TDKN).
//
// As in Stud Wars, the file stays as on the disc (big-endian, self-relative offsets unresolved: Rel resolves one
// when it is read) and the 0x16C-byte scene record is a native struct holding the same items.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace tot {

// A self-relative offset field: 0 = null, else the field's own address + the value.
inline const std::uint8_t* Rel(const std::uint8_t* field) {
  const std::int32_t v = std::int32_t((std::uint32_t(field[0]) << 24) | (std::uint32_t(field[1]) << 16) |
                                      (std::uint32_t(field[2]) << 8) | field[3]);
  return v ? field + v : nullptr;
}

// A material (00SM, 8013EF60): the file's 0x124-byte record (LSW1: 0x11C). +0xFC texture index (LSW1 +0xF4),
// +0xB4 next material index. Compiling for GX is not ported yet.
struct NuMtl {
  const std::uint8_t* src = nullptr;
  int index = 0;
  int tid = 0;             // +0xFC as a texture id (0: none)
  NuMtl* next = nullptr;   // +0xB4
};

// A spline (0TSS, 8013F9AC): the 0xC record {s16 point count, s16 stride, -> name, -> points}.
struct NuSpline {
  int count = 0;
  const char* name = nullptr;
  const std::uint8_t* points = nullptr;  // count x 12 bytes (big-endian floats)
};

// A texture animation (0SAT, 8013F0A4): the 0x20-byte record; its frames remapped to texture ids, its name / script
// from the name table, its material. (The animation program, 80126D7C / 80126DD0 / 80126EF8, is not ported.)
struct NuTexAnim {
  std::vector<std::int16_t> frames;
  const char* name = nullptr;    // +0x18
  const char* script = nullptr;  // +0x1C
  NuMtl* mtl = nullptr;          // +0x10
};

struct NuPortalSet {  // TROP (8013F7A0): scene +0x6C .. +0x98 (+0x138 points at it); the same layout as LSW1's
  int portal_count = 0, room_count = 0, list_a_count = 0, plane_count = 0, vert_count = 0, list_b_count = 0;
  const std::uint8_t* list_a = nullptr;  // shorts
  const std::uint8_t* planes = nullptr;  // 16 bytes
  const std::uint8_t* list_b = nullptr;  // shorts
  const std::uint8_t* verts = nullptr;   // 12 bytes
  const std::uint8_t* rooms = nullptr;   // 0x18 bytes: +0 list_a index, +4 plane index, +8 list_b index
  const std::uint8_t* portals = nullptr; // 0x20 bytes: +0x10 vertex index
};

// A relocatable blob (PSBA / ONYD / TDKN, 80119804): {offset to the fix-up table, data...}; the table = {count,
// count x offset of a self-relative field from that entry}. The port keeps the fields self-relative (Rel).
struct NuRelocBlob {
  const std::uint8_t* data = nullptr;  // (the returned pointer: the word after the table offset)
  int fixups = 0;
};

struct NuGScn {  // the 0x16C-byte record (DAT_80403A20)
  std::vector<int> tids;                        // +0x00 / +0x04: texture ids (0TST)
  const std::uint8_t* texHeaders = nullptr;     // +0x08: 0x3C-byte texture headers
  std::vector<NuMtl*> mtls;                     // +0x0C / +0x10 (00SM)
  std::vector<NuSpline> splines;                // +0x30 / +0x34 (0TSS)
  const std::uint8_t* names = nullptr;          // +0x38 (LBTN)
  int instAnimCount = 0;                        // +0x48 (LBAI; a short in TOT)
  const std::uint8_t* instAnims = nullptr;      // +0x4C: 0x60-byte records
  std::vector<int> instAnimOf;                  // per display instance: its +0xC4 as a record index (-1: none)
  std::vector<const std::uint8_t*> anims;       // +0x54: BILA or 3ALA animations ("ANI4" / "ANI3"), null = none
  bool animsAni4 = false;                       // (3ALA: relocated by NuAnimAni4Relocate 80135248)
  int diniCount = 0;                            // +0x58 (DINI)
  const std::uint8_t* dini = nullptr;           // +0x5C
  std::vector<NuTexAnim> texAnims;              // +0x60 / +0x64 (0SAT), linked in order
  NuPortalSet portals;                          // +0x6C .. (TROP)
  bool hasPortals = false;                      // +0x138 != 0
  int boundsCount0 = 0, boundsCount = 0;        // +0xF0 / +0xF4 (SDNB)
  const std::uint8_t* boundsA = nullptr;        // +0xF8: 16-byte records (null in the packed form)
  const std::uint8_t* boundsB = nullptr;        // +0xFC: 32-byte records
  bool boundsPacked = false;                    // (a negative first count: the display scene's +0x74 bit 0x20000)
  NuRelocBlob psba;                             // +0x108 (PSBA)
  const std::uint8_t* disp = nullptr;           // +0x110 (PSID)
  int binhCount = 0;                            // +0x114 (HNIB / 0NIB)
  const std::uint8_t* binhTable = nullptr;      // +0x118
  std::vector<const std::uint8_t*> binh;        // +0x11C: each 0NIB block's data
  NuRelocBlob tdkn;                             // +0x14C (TDKN)
  NuRelocBlob onyd;                             // +0x150 (ONYD)

  std::string path;                             // (PC: the file read)
  std::vector<std::uint8_t> data;               // the file (as loaded at the level heap)
  int version = 0;                              // DAT_804047EC (2 expected: DAT_80401E28)
  std::vector<std::pair<std::uint32_t, int>> blocks;  // (PC: every top-level block read, {tag, size})
  std::vector<std::unique_ptr<NuMtl>> mtlStorage;
  ~NuGScn();
};

// 8013FF10(heap, &end, path, copies): <path with its extension changed to "csc"> loaded and read; null when missing.
// (Copies > 1 duplicate the record through 80121480: not ported, logged.)
NuGScn* NuGScnLoad(const char* path, int copies = 1);
// 80140B20.
NuGScn* NuGScnRead(NuGScn* s);
// 80116CA8: name with its extension replaced by ext (3 characters), or "." + ext when it has none.
std::string NuStrChangeExt(const char* name, const char* ext);

// The display scene's instances (PSID +0x6C count, +0x70 -> 0xD0-byte records).
inline int DispInstanceCount(const NuGScn& s) {
  return s.disp ? std::int32_t((std::uint32_t(s.disp[0x6C]) << 24) | (s.disp[0x6D] << 16) | (s.disp[0x6E] << 8) |
                               s.disp[0x6F])
                : 0;
}
inline const std::uint8_t* DispInstances(const NuGScn& s) { return s.disp ? Rel(s.disp + 0x70) : nullptr; }

// The GX texture table (NuTexCreate 8013C1A8 -> 8014B83C): 0x602 slots in TOT (GameInit's NuInitHardware tag 0x18;
// LSW1 0x400); the id is slot + 1, 0 when full ("No textures left").
constexpr int kTexSlots = 0x602;
int NuTexCreate(const std::uint8_t* header);
const std::uint8_t* NuTexHeader(int id);
void NuTexDestroy(int id);

}  // namespace tot
