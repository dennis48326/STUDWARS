// lego main.c 8009D23C .. 8009D57C (port): the loader thread, a 16-slot job queue.
//
// 8009D23C (once: DAT_80408E78): OSCreateThread 802D56F8 (8009D41C, the worker: stack 0x10000, priority 0x14) and
// 802D5A10 (8009D4CC: stack 0x800, priority 0x14; it resumes the worker and suspends itself), the message queue
// 802D5D28 of 16 messages at 802D5D54, the semaphore 802D5D48 (16), resumes 802D5A10, then writes the free job
// indices 15 .. 0 into 802D5D54 .. 802D5D90 (the queue's own buffer: the messages ARE the indices).
// A post (8009D000 / 8009D0AC / 8009D160 / 8009D320) waits the semaphore, takes the index at DAT_80408E7C (+1, wraps
// at 16), DAT_80408E80++, fills the record 802D5D94 + index x 0x418 {+0 fn, +4 done, +8 flags (&0x3FFFFFFF), +0xC
// data (8009D160: 80155CB0 copy, at most 0x40C bytes)} and sends the index. The worker (8009D41C) receives it, sets
// the record running (+8 | 0x80), DAT_8040A624 = the record (8009D158 returns it), calls fn(record) then
// done(record), DAT_8040A624 = 0, signals the semaphore, DAT_80408E80--.
//
// Port: no thread. The jobs are GX / material / file work the main thread then waits for (8009D414 polled), so a post
// runs the job at once, in the posting frame: the queue's counters and the record stay as the original keeps them.
#pragma once

#include <cstddef>

namespace lsw {

struct LoaderJob;
using LoaderFn = void (*)(LoaderJob& job);

struct LoaderJob {  // 802D5D94 + i x 0x418
  LoaderFn fn = nullptr;      // +0
  LoaderFn done = nullptr;    // +4
  unsigned flags = 0;         // +8 (0x80: running)
  unsigned char data[0x40C];  // +0xC
};

void LoaderInit();  // 8009D23C

// 8009D160(fn, done, data, size): the generic post.
void LoaderPost(LoaderFn fn, LoaderFn done, const void* data, std::size_t size);

// 8009D414: DAT_80408E84, the jobs' own busy count (8009D550 / 8009D57C / 8009D504 ++, 8009D540 --).
int LoaderBusy();
void LoaderBusyAdd(int n);

// 8009D540: the common done function (DAT_80408E84--).
void LoaderDoneBusy(LoaderJob& job);

// 8009D158: the running job (DAT_8040A624), nullptr outside one.
LoaderJob* LoaderCurrent();

}  // namespace lsw
