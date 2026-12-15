#include "nu2/numemfile.hpp"

#include "tot/port.hpp"

#include <cstdio>
#include <cstring>
#include <iterator>

namespace tot {

int NuMemFile::read(void* dst, int n) {
  if (n > size - pos) n = size - pos;
  if (n <= 0) return 0;
  std::memcpy(dst, base + pos, std::size_t(n));
  pos += n;
  return n;
}

std::int32_t NuMemFile::readInt() {
  std::uint8_t b[4] = {};
  read(b, 4);
  return std::int32_t(be32(b));
}

std::int16_t NuMemFile::readShort() {
  std::uint8_t b[2] = {};
  read(b, 2);
  return std::int16_t(be16(b));
}

void NuMemFile::seek(int off, int whence) { pos = whence == 1 ? pos + off : off; }

namespace {
struct Block {  // DAT_8026D1B0 + depth x 0xC
  std::uint32_t tag = 0;
  std::int32_t size = 0;
  int start = 0;
};
Block g_blocks[16];
int g_depth = 0;  // DAT_80401968
}  // namespace

std::uint32_t NuFileBeginBlkRead(NuMemFile& f, std::uint32_t tag) {  // 801113F0
  const int depth = g_depth++;
  const int pos = f.pos;
  if (depth >= 2 && pos >= g_blocks[depth - 1].start + g_blocks[depth - 1].size) {
    --g_depth;
    return 0;
  }
  if (depth >= int(std::size(g_blocks))) return stub_hit(0x801113F0, "block stack overflow");
  Block& b = g_blocks[depth];
  b.start = pos;
  // At depth 0 / 1 there is no parent check. Past the end of the scene data the original reads the scene record
  // that NuGScnRead allocated right after the file and cleared: a zero header, which ends the list.
  std::uint8_t hdr[8] = {};
  f.read(hdr, 8);
  b.tag = be32(hdr);
  b.size = std::int32_t(be32(hdr + 4));
  if (b.size < 0) b.size = -b.size;
  if (tag != 0 && tag != b.tag) std::fprintf(stderr, "[nufile] NuFileBeginBlkRead : Block header mismatch!\n");
  return b.tag;
}

void NuFileendBlockRead(NuMemFile& f) {  // 801148D4
  const int depth = --g_depth;
  const Block& b = g_blocks[depth];
  const int end = b.start + b.size;
  if (f.pos != end) {
    if (f.pos > end) std::fprintf(stderr, "[nufile] NuFileendBlockRead : read past end of block\n");
    f.seek(end, 0);
  }
}

}  // namespace tot
