// The delayed / repeated sound queue (802E18F4: 32 records of 0x1C bytes, next slot DAT_8040A718), fed by the
// scripts' PlaySfx action (80134C48 -> 800E6394), played by 800E346C each unpaused game update.
#pragma once

namespace lsw {

// 800E6338 (from the mode start 800B44EC): the records cleared (0x380 bytes), the next slot 0. (Its loop then stores
// -1 at record 0's sound id 32 times: the original's pointer never moves.)
void SfxQueueClear();
// 800E6394(delay, interval, name, count, pos): a single play with no delay (count 1, delay 0) plays now (8006B244 ->
// 8006DE5C); otherwise the next record (cyclic, & 31) gets state 1 (delay > 0) or 2 (play next update), the sound id
// (8006B244), the delay, count, interval and the position pointer.
// copy (not in the original): pos is a temporary (PlaySfx's x= / y= / z=, a pointer into 80134C48's stack frame in
// the original, so a queued play reads whatever is there later): the port keeps a copy in the record.
void SfxQueueAdd(float delay, float interval, const char* name, int count, const float* pos, bool copy);
// 800E346C (8009FB78, without a flag-1 minicut, after 800D88B8): per record, state 1 / 3: the delay above 0 counts
// down by dt (DAT_80408E9C), else state 2; state 2: played (8006DE5C(id, pos)), count - 1: below 1 the record is
// cleared, else state 3 with the delay = the interval.
void SfxQueueUpdate(float dt);

}  // namespace lsw
