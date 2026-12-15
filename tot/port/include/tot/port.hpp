// TOT port: shared helpers for ported code (LEGO Star Wars II: The Original Trilogy, GameCube GL7E64).
//
// Ported functions keep the original's behaviour and name; each says which original function it is (address in
// main.dol, GL7E64). Functions not ported yet are called through TOT_STUB, which logs the original address and
// recovered name once (tot/analysis/names.tsv), so the log shows where the port has to go next.
// Separate from Stud Wars (decomp/port, LSW1) by design: the two games share an engine but not code here.
#pragma once
#include <cstdint>
#include <cstring>

namespace tot {

class GcmDisc;

// The disc image the game reads from (set by pc_main before boot).
GcmDisc& Disc();
void SetDisc(GcmDisc* disc);

// Unported-function log (platform/stub.cpp). Returns 0 so stubs can stand in for int results.
int stub_hit(std::uint32_t addr, const char* why = nullptr);
unsigned stub_unique_count();
void stub_report();
// The recovered name of an original function (generated table), or null.
const char* original_name(std::uint32_t addr);

// GameCube data is big-endian; the PC is little-endian.
inline std::uint32_t be32(const void* p) {
  const auto* b = static_cast<const std::uint8_t*>(p);
  return (std::uint32_t(b[0]) << 24) | (std::uint32_t(b[1]) << 16) | (std::uint32_t(b[2]) << 8) | b[3];
}
inline std::uint16_t be16(const void* p) {
  const auto* b = static_cast<const std::uint8_t*>(p);
  return std::uint16_t((b[0] << 8) | b[1]);
}
inline float bef32(const void* p) {
  const std::uint32_t u = be32(p);
  float f;
  std::memcpy(&f, &u, 4);
  return f;
}
inline void put_be32(void* p, std::uint32_t v) {
  auto* b = static_cast<std::uint8_t*>(p);
  b[0] = std::uint8_t(v >> 24), b[1] = std::uint8_t(v >> 16), b[2] = std::uint8_t(v >> 8), b[3] = std::uint8_t(v);
}
inline void put_be16(void* p, std::uint16_t v) {
  auto* b = static_cast<std::uint8_t*>(p);
  b[0] = std::uint8_t(v >> 8), b[1] = std::uint8_t(v);
}

// PC frame boundary (platform/pc_main.cpp): ends the frame, reads window events, begins the next. False = quit.
bool PcFrameBoundary();
bool PcHeadless();
long PcFrameCount();

}  // namespace tot

#define TOT_STUB(addr) ::tot::stub_hit(addr)
