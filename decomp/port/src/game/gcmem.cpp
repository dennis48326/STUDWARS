// Emulated console memory for code compiled from the decompile (gcmem.hpp).
#include "game/gcmem.hpp"

#include "lsw/port.hpp"
#include "platform/gcm_disc.hpp"

#include <cstdio>
#include <cstdlib>
#include <vector>

namespace lsw {
GcmDisc& Disc();
#ifdef _WIN32
void CrashReportStack(const char* why);
#endif
}

namespace lsw::gc {

std::uint8_t* g_ram = nullptr;
std::uint32_t g_stackTop = 0;

namespace {
bool g_ready = false;
std::uint32_t g_heap = 0;
constexpr std::uint32_t kBssEnd = 0x801FD080u + 0x20E264u;  // 8040B2E4 (the sdata sections lie inside it)
constexpr std::uint32_t kStackSize = 0x40000;             // the ported code's C stack
constexpr std::uint32_t kScratchSize = 0x20000;           // PTR_DAT_80408120's scratch stack
std::uint32_t rd32(const std::uint8_t* p) { return (std::uint32_t(p[0]) << 24) | (p[1] << 16) | (p[2] << 8) | p[3]; }
}  // namespace

void BadAddress(std::uint32_t a, unsigned size) {
  std::fprintf(stderr, "[gcmem] bad console address %08X (%u bytes)\n", a, size);
  std::fflush(stderr);
#ifdef _WIN32
  CrashReportStack("bad console address");  // (not in the original: where the port read it)
#endif
  std::abort();
}

bool MemoryReady() { return g_ready; }

bool InitMemory() {
  if (g_ready) return true;
  g_ram = static_cast<std::uint8_t*>(std::calloc(kSize, 1));
  if (!g_ram) return false;
  GcmDisc& d = Disc();
  std::uint8_t hdr[0x440];
  d.image().read_at(0, hdr, sizeof hdr);
  const std::uint32_t dol = rd32(hdr + 0x420);
  std::uint8_t dh[0x100];
  d.image().read_at(dol, dh, sizeof dh);
  // 7 text + 11 data sections: file offsets +0x00, addresses +0x48, sizes +0x90.
  for (int i = 0; i < 18; ++i) {
    const std::uint32_t off = rd32(dh + i * 4), addr = rd32(dh + 0x48 + i * 4), size = rd32(dh + 0x90 + i * 4);
    if (!size) continue;
    d.image().read_at(std::uint64_t(dol) + off, host(addr, size), size);
  }
  // The bss (801FD080, 0x20E264) holds the sdata sections: clear only the gaps between them.
  {
    const std::uint32_t bss = rd32(dh + 0xD8), bsz = rd32(dh + 0xDC);
    std::vector<std::uint8_t> keep(bsz, 0);
    for (int i = 7; i < 18; ++i) {
      const std::uint32_t addr = rd32(dh + 0x48 + i * 4), size = rd32(dh + 0x90 + i * 4);
      for (std::uint32_t a = addr; a < addr + size; ++a)
        if (a >= bss && a < bss + bsz) keep[a - bss] = 1;
    }
    for (std::uint32_t i = 0; i < bsz; ++i)
      if (!keep[i]) g_ram[bss - kBase + i] = 0;
  }
  g_heap = (kBssEnd + 0x1FFF) & ~0xFFFu;
  g_stackTop = Alloc(kStackSize, 64) + kStackSize;
  if (load<std::uint32_t>(0x80408120u) == 0) store<std::uint32_t>(0x80408120u, Alloc(kScratchSize, 64));
  g_ready = true;
  return true;
}

std::uint32_t Alloc(std::uint32_t size, std::uint32_t align) {
  if (!g_ram) InitMemory();
  const std::uint32_t a = (g_heap + align - 1) & ~(align - 1);
  if (a + size > kBase + kSize || a + size < a) {
    std::fprintf(stderr, "[gcmem] out of console memory (%u bytes)\n", size);
    std::abort();
  }
  g_heap = a + size;
  std::memset(g_ram + (a - kBase), 0, size);
  return a;
}

}  // namespace lsw::gc
