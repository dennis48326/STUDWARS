// Logging for unported functions: each logs once, with its original address and recovered name.
#include "lsw/port.hpp"

#include <algorithm>
#include <cstdio>
#include <iterator>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace lsw {

struct OriginalName {
  std::uint32_t addr;
  const char* name;
};
// gen/original_names.inc: { address, "name" }, sorted by address (tools/gen_port.py).
static const OriginalName kNames[] = {
#include "original_names.inc"
};

const char* original_name(std::uint32_t addr) {
  auto it = std::lower_bound(std::begin(kNames), std::end(kNames), addr,
                             [](const OriginalName& n, std::uint32_t a) { return n.addr < a; });
  return it != std::end(kNames) && it->addr == addr ? it->name : nullptr;
}

// Function-local state: stubs can run from static constructors, before this file's globals exist.
struct StubState {
  std::mutex mutex;
  struct Hit {
    unsigned order = 0, times = 0;
    std::string why;
  };
  std::unordered_map<std::uint32_t, Hit> seen;  // (every hit counted, for the play log's summary)
  unsigned count = 0;
};
static StubState& state() {
  static StubState s;
  return s;
}

int stub_hit(std::uint32_t addr, const char* why) {
  StubState& s = state();
  std::lock_guard lock(s.mutex);
  StubState::Hit& h = s.seen[addr];
  if (h.times++) return 0;
  h.order = ++s.count;
  if (why) h.why = why;
  const char* n = original_name(addr);
  std::fprintf(stderr, "[stub #%u] %08X %s%s%s\n", s.count, addr, n ? n : "(unnamed)", why ? ": " : "", why ? why : "");
  return 0;
}

// Every unported function reached, in the order first reached, with how often it ran (the play log's summary).
void stub_report() {
  StubState& s = state();
  std::vector<std::pair<std::uint32_t, StubState::Hit>> v;
  {
    std::lock_guard lock(s.mutex);
    v.assign(s.seen.begin(), s.seen.end());
  }
  std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.second.order < b.second.order; });
  std::fprintf(stderr, "[play] unported functions reached: %zu\n", v.size());
  for (const auto& [addr, h] : v) {
    const char* n = original_name(addr);
    std::fprintf(stderr, "[play]   #%u %08X %s%s%s: %u time%s\n", h.order, addr, n ? n : "(unnamed)", h.why.empty() ? "" : ": ",
                 h.why.c_str(), h.times, h.times == 1 ? "" : "s");
  }
}

unsigned stub_unique_count() {
  StubState& s = state();
  std::lock_guard lock(s.mutex);
  return s.count;
}

}  // namespace lsw
