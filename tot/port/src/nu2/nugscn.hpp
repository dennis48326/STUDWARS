// nu2api nu3d/ngc/nugscn.c (port, the reading of a scene file so far): the scene loader 8013FF10 and NuGScnRead
// 80140B20 (TOT's; LSW1's is 80029EC8). The blocks' data stays in the loaded file; the scene record keeps offsets
// into it where the original keeps addresses.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace tot {

struct NuGScn {  // the 0x16C-byte scene record (DAT_80403A20)
  std::string path;                 // (PC: the file read)
  std::vector<std::uint8_t> data;   // the file (DAT_802AB7C8, DAT_802AB7C4 bytes)
  int version = 0;                  // DAT_804047EC (2 expected: DAT_80401E28)
  int names = -1;                   // +0x38: LBTN, the name table
  int animLib = -1, animCount = 0;  // +0x54: 3ALA, the offset table of the animation library (count from its header)
  int binhCount = 0, binhTable = -1, binhList = -1;  // +0x114 / +0x118 / +0x11C: HNIB
  int bdnsCount0 = 0, bdnsCount1 = 0, bdnsA = -1, bdnsB = -1;  // +0xF0 / +0xF4 / +0xF8 / +0xFC: SDNB
  bool bdnsPacked = false;          // (SDNB with a negative first count: the display scene's flag 0x20000)
  int display = -1;                 // +0x110: PSID, the display scene
  std::vector<std::pair<std::uint32_t, int>> blocks;  // (PC: every top-level block read, {tag, size})
};

// 8013FF10(heap, &end, path, copies): the scene file <path with its extension changed to "csc"> into memory and
// through NuGScnRead; null when missing. (Copies > 1 duplicate the record: not ported, logged.)
NuGScn* NuGScnLoad(const char* path, int copies = 1);
// 80140B20.
NuGScn* NuGScnRead(NuGScn* s);
// 80116CA8: name with its extension replaced by ext (3 characters), or "." + ext when it has none.
std::string NuStrChangeExt(const char* name, const char* ext);

}  // namespace tot
