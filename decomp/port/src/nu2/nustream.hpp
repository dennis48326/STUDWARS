// nu2api nu3d/ngc/nustream.c (port): the render stream buffer, two halves the frame's display-list data is written
// into (DAT_8040ACF0 = &DAT_8040AD00, the write pointer; DAT_8040ACFC = DAT_8040AD88, its end), one per frame.
//
// 8002CFF8(size, &arena) (from nurndr 8002746C, NuInitHardware 80038A98; size = 0x100000 unless a tag sets it: the
// game passes none): the halves DAT_8040A368 / DAT_8040A36C, each 32-aligned in the arena (or numem 80006F74 without
// one), size DAT_80407ED4, both zeroed; DAT_80407ED0 = 0 (the current half); the pointer = half 0, the end = half
// + size, the pointer rounded up to 16.
// 8002CEF4 (each frame from 80025A70, and the main loop 800A0844 before a level's two empty frames): used
// DAT_8040A370 = pointer - current half (also DAT_80407ED8), peak DAT_8040A374 = max; when used <= size the other half
// becomes current (pointer = it, end = it + size, rounded to 16); else "Render stream buffer overflow" (80009948,
// nustream.c line 0x74) and a hang.
//
// Port: the halves are kept and swapped as above, but nothing writes into them: the port's draws keep their own
// geometry (debris.cpp's ring, aurora's GX). Used stays 0. LSW_TRACE_NUSTREAM.
#pragma once
#include <cstddef>

namespace lsw {

void NuStreamInit(std::size_t size);  // 8002CFF8
void NuStreamSwap();                  // 8002CEF4
std::size_t NuStreamUsed();           // DAT_8040A370
std::size_t NuStreamPeak();           // DAT_8040A374

}  // namespace lsw
