// See nustream.hpp.
#include "nu2/nustream.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace lsw {

namespace {

std::vector<std::uint8_t> g_half[2];  // DAT_8040A368 / DAT_8040A36C
std::size_t g_size = 0;               // DAT_80407ED4
int g_cur = 0;                        // DAT_80407ED0
std::size_t g_ptr = 0;                // DAT_8040AD00 (as an offset into the current half)
std::size_t g_used = 0;               // DAT_8040A370 (= DAT_80407ED8)
std::size_t g_peak = 0;               // DAT_8040A374

void start_half() {  // the pointer = the current half, the end (DAT_8040AD88) = + size, rounded up to 16
  g_ptr = 0;  // (the halves are 32-aligned: the rounding leaves it)
}

}  // namespace

void NuStreamInit(std::size_t size) {
  for (auto& h : g_half) h.assign(size, 0);  // (arena, 32-aligned; 80155D54 zeroes both)
  g_cur = 0;
  g_size = size;
  start_half();
}

void NuStreamSwap() {
  if (!g_size) return;  // (the port: not set up; the original's is from NuInitHardware on)
  g_used = g_ptr;
  if (g_peak < g_used) g_peak = g_used;
  if (g_used <= g_size) {
    g_cur = (g_cur + 1) % 2;
    start_half();
    static const bool trace = std::getenv("LSW_TRACE_NUSTREAM") != nullptr;  // (not in the original)
    if (trace) std::fprintf(stderr, "[nustream] swap to %d (used %zu, peak %zu)\n", g_cur, g_used, g_peak);
    return;
  }
  // 80009948(nustream.c, 0x74)("Render stream buffer overflow"), then the original loops forever.
  std::fprintf(stderr, "NuError - Render stream buffer overflow\n");
  std::abort();
}

std::size_t NuStreamUsed() { return g_used; }
std::size_t NuStreamPeak() { return g_peak; }

}  // namespace lsw
