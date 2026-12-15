// nu2api nucore/nufile.c (port). See nufile.hpp for the handle ranges.
//
// The disc side stands in for nufile_ngc.c (DVD reads through the SDK): files are read straight from
// the disc image. Device prefixes ("name:") and the .dat pack (NuDatFileOpen) are not used by this
// game's disc and are not ported.
#include "nu2/nufile.hpp"

#include "lsw/port.hpp"
#include "platform/gcm_disc.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace lsw {

namespace {

struct DiscFile {  // stands in for the 0x28-byte record at 80200080 (+0x0C size, +0x20 mode)
  bool used = false;
  std::uint32_t offset = 0, size = 0, pos = 0;
};
DiscFile g_disc[16];  // NuFileOpen refuses records above 0x10 for size checks (iVar9 < 0x11)

struct MemFile {  // 803120C0: {start, last, current, mode, used}
  std::uint8_t* start = nullptr;
  std::uint8_t* last = nullptr;
  std::uint8_t* cur = nullptr;
  int mode = 0;
  bool used = false;
};
MemFile g_mem[20];

struct Block {  // 801FD080: {tag, size, start}
  std::uint32_t tag = 0;
  std::int32_t size = 0;
  std::int32_t start = 0;
};
Block g_blocks[32];
int g_blockDepth = 0;  // 80407A40

bool is_mem(int h) { return h >= 0x400 && h < 0x800; }
bool is_disc(int h) { return h >= 1 && h < 0x400; }

}  // namespace

int NuFileOpen(const char* name, int mode) {
  if (mode != NUFILE_READ) return stub_hit(0x800035F0, "write modes (card / host)");
  const GcmDisc::File* f = Disc().find(name);
  if (!f) {
    std::fprintf(stderr, "[nufile] !!! opening file %s failed\n", name);  // the original's message (line 0x5C3)
    return 0;
  }
  for (int i = 0; i < int(std::size(g_disc)); ++i)
    if (!g_disc[i].used) {
      g_disc[i] = {true, f->offset, f->size, 0};
      return i + 1;
    }
  return stub_hit(0x800035F0, "out of file records");
}

int NuFileRead(int h, void* dst, int size) {
  if (is_mem(h)) {
    MemFile& m = g_mem[h - 0x400];
    const int left = int(m.last + 1 - m.cur);
    const int n = std::max(0, std::min(size, left));
    std::memcpy(dst, m.cur, std::size_t(n));
    m.cur += n;
    return n;
  }
  if (!is_disc(h) || !g_disc[h - 1].used) return stub_hit(0x800040E0, "handle range");
  DiscFile& d = g_disc[h - 1];
  const int n = int(std::min<std::uint32_t>(std::uint32_t(std::max(size, 0)), d.size - std::min(d.pos, d.size)));
  const std::size_t got = Disc().image().read_at(std::uint64_t(d.offset) + d.pos, dst, std::size_t(n));
  d.pos += std::uint32_t(got);
  return int(got);
}

int NuFileReadInt(int h) {
  std::uint8_t b[4] = {};
  NuFileRead(h, b, 4);
  return int(be32(b));
}

int NuFileSeek(int h, int offset, int whence) {
  if (is_mem(h)) {  // 80005D98
    MemFile& m = g_mem[h - 0x400];
    if (whence == 1) m.cur += offset;
    else if (whence == 2) m.cur = m.last - offset;  // the original: last - offset (last = start + size - 1)
    else m.cur = m.start + offset;
    return int(m.cur - m.start);
  }
  if (!is_disc(h)) return stub_hit(0x80005F5C, "pack sub-file seek");
  DiscFile& d = g_disc[h - 1];  // 80003AEC
  const std::int64_t base = whence == 1 ? d.pos : whence == 2 ? d.size : 0;
  d.pos = std::uint32_t(std::clamp<std::int64_t>(base + offset, 0, d.size));
  return int(d.pos);
}

int NuFilePos(int h) {
  if (is_mem(h)) return int(g_mem[h - 0x400].cur - g_mem[h - 0x400].start);
  if (!is_disc(h)) return stub_hit(0x800039BC, "handle range");
  return int(g_disc[h - 1].pos);
}

void NuFileClose(int h) {
  if (is_mem(h)) g_mem[h - 0x400].used = false;
  else if (is_disc(h)) g_disc[h - 1] = {};
  else stub_hit(0x80006010, "pack sub-file close");
}

int NuFileSize(const char* name) {
  if (!name || !*name) return -1;
  const GcmDisc::File* f = Disc().find(name);
  return f ? int(f->size) : -1;
}

int NuFileLoadBuffer(const char* name, void* dst, int max) {
  const int h = NuFileOpen(name, NUFILE_READ);
  if (!h) return 0;
  // RNC-packed loads (80407A60 set -> rnc_800082A4) are not used here yet.
  const int size = int(g_disc[h - 1].size);
  int n = 0;
  if (size != 0 && size <= max) n = NuFileRead(h, dst, size);
  NuFileClose(h);
  return n;
}

int NuMemFileOpen(const void* buffer, int size, int mode) {
  if (size <= 0 || unsigned(mode) >= 2) return 0;
  for (int i = 0; i < int(std::size(g_mem)); ++i)
    if (!g_mem[i].used) {
      auto* p = static_cast<std::uint8_t*>(const_cast<void*>(buffer));
      g_mem[i] = {p, p + size - 1, p, mode, true};
      return i + 0x400;
    }
  return 0;
}

std::uint8_t* NuMemFileAddr(int h) { return is_mem(h) ? g_mem[h - 0x400].cur : nullptr; }

int NuFileBeginBlkRead(int h, std::uint32_t tag) {
  const int depth = g_blockDepth++;
  const int pos = NuFilePos(h);
  // the parent block's end ends the list (depth 0 / 1 have no parent check in the original)
  if (depth >= 2 && pos >= g_blocks[depth - 1].start + g_blocks[depth - 1].size) {
    --g_blockDepth;
    return 0;
  }
  if (depth >= int(std::size(g_blocks))) return stub_hit(0x80004390, "block stack overflow");
  Block& b = g_blocks[depth];
  b.start = pos;
  // At depth 0 / 1 there is no parent check: at the end of the data the header reads as zeroes (tag 0),
  // the block stays open, and the caller closes it with NuFileendBlockRead (NuGScnRead calls it twice).
  std::uint8_t hdr[8] = {};
  NuFileRead(h, hdr, 8);
  b.tag = be32(hdr);
  b.size = std::int32_t(be32(hdr + 4));
  if (b.size < 0) b.size = -b.size;
  if (tag != 0 && tag != b.tag)
    std::fprintf(stderr, "[nufile] NuFileBeginBlkRead : Block header mismatch!\n");  // line 0xA3C
  return int(b.tag);
}

void NuFileendBlockRead(int h) {
  const int depth = --g_blockDepth;
  const Block& b = g_blocks[depth];
  const int pos = NuFilePos(h), end = b.start + b.size;
  if (pos != end) {
    if (pos > end) std::fprintf(stderr, "[nufile] NuFileendBlockRead : read past end of block\n");  // line 0xA59
    NuFileSeek(h, end, 0);
  }
}

}  // namespace lsw
