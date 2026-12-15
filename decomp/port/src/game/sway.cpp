// The two library object tables of 800434C8 / 80043128 (see sway.hpp): never filled in this build.
#include "game/sway.hpp"

#include <cstdint>

namespace lsw {

namespace {

// Only the header words the scans test: +0 (used) of each group. Nothing sets them (see sway.hpp).
std::int16_t g_bend_used[0x100] = {};   // 80348080 + i x 0x40
std::int16_t g_terr_used[0x40] = {};    // 80347074 + i x 0x40
std::int32_t g_bend_t[3] = {};          // DAT_8040AE30 / 34 / 38
std::int32_t g_bend_x2c = 0;            // DAT_8040AE2C
std::int32_t g_terr_t[5] = {};          // DAT_8040AE10 / 14 / 18 / 1C / 20

}  // namespace

void SwayReset() {
  // 80043F1C: the counters, every group of 80348080 unused.
  g_bend_x2c = 0, g_bend_t[0] = g_bend_t[1] = g_bend_t[2] = 0;
  for (std::int16_t& u : g_bend_used) u = 0;
  // 80043050: the counters, then each used group of 80347074 gives back its items' terrain objects (8005A160) and is
  // marked unused (with 8005A434 / 8005A42C's current value kept around it).
  for (std::int32_t& t : g_terr_t) t = 0;
  for (std::int16_t& u : g_terr_used) u = 0;  // (none used: their items would go first)
}

void SwayUpdate(const float* const centres[8]) {
  (void)centres;
  // 800434C8: the three noise counters, then the used groups near the eye (none).
  g_bend_t[0] += 0x1F5, g_bend_t[1] += 0x85, g_bend_t[2] += 0x179;
  for (std::int16_t u : g_bend_used)
    if (u != 0) break;  // (never: the bend and push work is not ported for want of data)
  // 80043128: its counters, then (DAT_8040AE24 0: never written) the used groups near the eye (none).
  g_terr_t[3] += 0x1F5, g_terr_t[1] += 0x85, g_terr_t[2] += 0x179;
  for (std::int16_t u : g_terr_used)
    if (u != 0) break;
}

void SwayDraw() {
  // 80043D8C / 80043328: each used group near the eye draws its items (NuSpecialDrawAt 80013070). None.
  for (std::int16_t u : g_bend_used)
    if (u != 0) break;
  for (std::int16_t u : g_terr_used)
    if (u != 0) break;
}

}  // namespace lsw
