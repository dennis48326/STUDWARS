// nu2api nucore/nufile.c's memory files (NuMemFileOpen 80114A4C) and block reading (NuFileBeginBlkRead 801113F0,
// NuFileendBlockRead 801148D4) as the scene reader uses them. Data is big-endian.
#pragma once
#include <cstdint>

namespace tot {

struct NuMemFile {
  const std::uint8_t* base = nullptr;
  int size = 0;
  int pos = 0;
  // NuMemFileAddr 80114B04: the current address.
  const std::uint8_t* addr() const { return base + pos; }
  // NuFileRead: up to n bytes; past the end the destination is left as it was.
  int read(void* dst, int n);
  // NuFileReadInt 80114694 / NuFileReadShort 801146C0 (big-endian; 0 past the end).
  std::int32_t readInt();
  std::int16_t readShort();
  // NuFileSeek 80114B20 (whence 0 = from the start, 1 = from here).
  void seek(int off, int whence);
};

// 801113F0: opens a block (its 8-byte header {tag, size}; a negative size is its absolute value) and returns its
// tag; 0 when a block at depth 2 or more would start at or past its parent's end. tag != 0 checks the header.
std::uint32_t NuFileBeginBlkRead(NuMemFile& f, std::uint32_t tag);
// 801148D4: closes the innermost block, seeking to its end.
void NuFileendBlockRead(NuMemFile& f);

}  // namespace tot
