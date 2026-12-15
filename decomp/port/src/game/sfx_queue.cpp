// Port of the delayed / repeated sound queue (802E18F4; 800E6338 / 800E6394 / 800E346C). See sfx_queue.hpp.
#include "game/sfx_queue.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include "game/sfx.hpp"

namespace lsw {

namespace {

struct SfxQueued {             // 0x1C bytes
  std::int8_t state = 0;       // +0x00: 0 free, 1 waiting, 2 play, 3 waiting to repeat
  int id = 0;                  // +0x04: the sound id (8006B244)
  float delay = 0.0f;          // +0x08
  std::int8_t count = 0;       // +0x0C: plays left
  float interval = 0.0f;       // +0x10
  const float* pos = nullptr;  // +0x18
  float own[3] = {};           // (not in the original: see SfxQueueAdd)
};
SfxQueued g_q[32];  // 802E18F4
int g_next = 0;     // DAT_8040A718

bool trace() {
  static const bool on = std::getenv("LSW_TRACE_SFXQ") != nullptr;  // test hook (not in the original)
  return on;
}

}  // namespace

void SfxQueueClear() {  // 800E6338
  for (SfxQueued& r : g_q) r = SfxQueued{};
  g_next = 0;
  g_q[0].id = -1;  // (the loop's 32 stores, all at record 0's +4)
}

void SfxQueueAdd(float delay, float interval, const char* name, int count, const float* pos, bool copy) {  // 800E6394
  if (count == 1 && delay == 0.0f) {  // (DAT_801A8DA0 = 0.0)
    SfxPlayId(SfxFind(name), pos);  // 8006B244, 8006DE5C
    if (trace()) std::fprintf(stderr, "[sfxq] %s now\n", name);
    return;
  }
  SfxQueued& r = g_q[g_next];
  r.state = delay <= 0.0f ? 2 : 1;
  r.id = SfxFind(name);
  r.delay = delay;
  g_next = (g_next + 1) & 0x1F;
  r.count = std::int8_t(count);
  r.pos = pos;
  if (copy && pos) {  // STAND-IN: the original keeps the caller's stack pointer (x= / y= / z=), stale by the play
    r.own[0] = pos[0], r.own[1] = pos[1], r.own[2] = pos[2];
    r.pos = r.own;
  }
  r.interval = interval;
  if (trace())
    std::fprintf(stderr, "[sfxq] %s queued: id %d, delay %.2f, count %d, interval %.2f\n", name, r.id, delay, count,
                 interval);
}

void SfxQueueUpdate(float dt) {  // 800E346C
  for (int i = 0; i < 32; ++i) {
    SfxQueued& r = g_q[i];
    if (r.state == 1 || r.state == 3) {
      if (0.0f < r.delay) r.delay -= dt;  // (DAT_801A5DDC = 0.0)
      else r.state = 2;
    } else if (r.state == 2) {
      SfxPlayId(r.id, r.pos);  // 8006DE5C
      if (trace()) std::fprintf(stderr, "[sfxq] slot %d plays id %d (%d left)\n", i, r.id, r.count - 1);
      r.count = std::int8_t(r.count - 1);
      if (r.count < 1) {
        r = SfxQueued{};  // 80155D54(rec, 0, 0x1C)
      } else {
        r.state = 3;
        r.delay = r.interval;
      }
    }
  }
}

}  // namespace lsw
