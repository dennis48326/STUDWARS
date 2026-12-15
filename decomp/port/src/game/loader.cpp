// lego main.c 8009D23C .. 8009D57C (port): the loader thread's job queue (see loader.hpp).
#include "game/loader.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "lsw/port.hpp"

namespace lsw {

namespace {

bool g_init = false;             // DAT_80408E78
int g_next = 0;                  // DAT_80408E7C
int g_queued = 0;                // DAT_80408E80
int g_busy = 0;                  // DAT_80408E84
unsigned g_free[16];             // 802D5D54 (the message buffer, seeded with the indices 15 .. 0)
LoaderJob g_jobs[16];            // 802D5D94
LoaderJob* g_current = nullptr;  // DAT_8040A624

// 8009D41C's loop body for one message (the worker; here called by the post).
void run(unsigned index) {
  static const bool trace = std::getenv("LSW_TRACE_LOADER") != nullptr;  // (not in the original)
  LoaderJob& job = g_jobs[index];
  job.flags |= 0x80;
  g_current = &job;
  if (trace) std::fprintf(stderr, "[loader] job %u (queued %d, busy %d)\n", index, g_queued, g_busy);
  if (job.fn) job.fn(job);
  if (job.done) job.done(job);
  g_current = nullptr;
  // OSSignalSemaphore(802D5D48)
  --g_queued;
}

}  // namespace

void LoaderInit() {
  if (g_init) return;
  g_init = true;
  // OSCreateThread x 2, OSInitMessageQueue(802D5D28, 802D5D54, 16), OSInitSemaphore(802D5D48, 16),
  // OSResumeThread(802D5A10): no threads in the port.
  for (int i = 0; i < 16; ++i) g_free[15 - i] = unsigned(15 - i);  // 802D5D90 = 15 down to 802D5D54 = 0
}

void LoaderPost(LoaderFn fn, LoaderFn done, const void* data, std::size_t size) {
  if (!g_init) stub_hit(0x8009D23C, "loader post before its init");
  // OSWaitSemaphore(802D5D48): never waits here (each job ends before the next post).
  const unsigned index = g_free[g_next];
  if (++g_next > 15) g_next = 0;
  ++g_queued;
  LoaderJob& job = g_jobs[index];
  job.fn = fn;
  job.done = done;
  job.flags &= 0x3FFFFFFFu;
  if (data && size) std::memcpy(job.data, data, size < sizeof(job.data) ? size : sizeof(job.data));  // 80155CB0
  run(index);  // OSSendMessage(802D5D28, index, 0) -> the worker
}

int LoaderBusy() { return g_busy; }
void LoaderBusyAdd(int n) { g_busy += n; }
void LoaderDoneBusy(LoaderJob&) { --g_busy; }
LoaderJob* LoaderCurrent() { return g_current; }

}  // namespace lsw
