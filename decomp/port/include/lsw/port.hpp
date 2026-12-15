// LSW port: shared helpers for ported code.
//
// Ported functions keep the original's behaviour and name; each says which original function it is
// (address in main.dol, GL5E4F). Functions not ported yet are called through LSW_STUB, which logs the
// original address and recovered name once (decomp/analysis/names.tsv + manual_names.tsv), so the log
// shows where the port has to go next.
#pragma once
#include <cstdint>
#include <cstring>

namespace lsw {

class GcmDisc;

// The disc image the game reads from (set by pc_main before boot).
GcmDisc& Disc();
void SetDisc(GcmDisc* disc);

// Unported-function log (platform/stub.cpp). Returns 0 so stubs can stand in for int results.
int stub_hit(std::uint32_t addr, const char* why = nullptr);
unsigned stub_unique_count();
void stub_report();  // (the play log's summary: every unported function reached, with counts)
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

}  // namespace lsw

#define LSW_STUB(addr) ::lsw::stub_hit(addr)
