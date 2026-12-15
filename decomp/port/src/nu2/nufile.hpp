// nu2api nucore/nufile.c: the file layer (port).
//
// Handles, as in the original:
//   1 .. 0x3FF     disc files (open-file record index + 1; the original's 0x28-byte records at 80200080)
//   0x400 .. 0x7FF memory files (NuMemFileOpen: 20 slots of {start, last, current, mode, used} at 803120C0)
//   0x800 .. 0xFFF sub-files of the .dat pack (not ported: no .dat on this disc)
//   0x1000 ..      another device (8003A2xx; not ported)
// Reads copy the bytes as they are on the disc (big-endian). NuFileReadInt returns the value as the
// GameCube saw it (big-endian decoded), so callers keep the original's arithmetic.
#pragma once
#include <cstdint>

namespace lsw {

enum NuFileMode { NUFILE_READ = 0 };  // other modes (write 1, append 2, 3 = read + size check) are for the card / host

int NuFileOpen(const char* name, int mode);                    // 800035F0
int NuFileRead(int h, void* dst, int size);                    // 800040E0: bytes read
int NuFileReadInt(int h);                                      // 800058DC
int NuFileSeek(int h, int offset, int whence);                 // 80005D98 / 80003AEC: 0 set, 1 cur, 2 end
int NuFilePos(int h);                                          // 800039BC
void NuFileClose(int h);                                       // 80005D34 (+ disc close)
int NuFileSize(const char* name);                              // 80003C34: size, -1 when missing
int NuFileLoadBuffer(const char* name, void* dst, int max);    // 80003DBC: bytes loaded, 0 when missing / too big

int NuMemFileOpen(const void* buffer, int size, int mode);    // 80005CC4: 0x400 + slot, 0 when full
std::uint8_t* NuMemFileAddr(int h);                            // 80005D7C: current pointer

// Blocks: {tag, size} big-endian, size counts the 8-byte header (negative = its absolute value).
int NuFileBeginBlkRead(int h, std::uint32_t tag);              // 80004390: the block's tag, 0 at the parent's end
void NuFileendBlockRead(int h);                                // 80005B1C: seek to the block's end

}  // namespace lsw
