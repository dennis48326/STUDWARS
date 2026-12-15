// nu2api nufmv/ngc (nufmvmtl.c + HVQM4PlayerEx.c, port): the full-motion video player. The game plays one movie,
// the attract demo (8010CA18: "movies\pal\demointro.h4m"); the intro / outro / midtro lists in 8004901C name NTSC
// files that are not on the disc.
//
// 8004901C(tags...): the tagged call (1 the start, 2 the name, 7 the per-frame callback, 8 the memory region, 0 the
// end). Its run: the pads' rumble stopped (80035050 x 2), the memory region copied to ARAM (ARQ; port: nothing to
// keep, the decoder's memory is its own), DAT_80408E68 / DAT_80407F90 kept and zeroed (restored afterwards; not
// ported), NuPadRead, the picture's vertical scale DAT_80408360 = 1.0 (DAT_80194B04; 0.6 (DAT_80194B08) for the NTSC
// intro / outro / midtro list), 80048E48 (the set-up), the loop 80048B04, a retrace, then the stop: from state 1 back
// to 0; from 2 the stop request (8004AF70) and 80048998 ten times a retrace until state 0. Returns 1.
//
// 80048E48(name, region): the name with '\' -> '/' (opened; a missing file falls back to "movies/ntsc/test.h4m",
// absent too: nothing plays), its first 0x80 bytes (+0x34 / +0x36 the size: DAT_8040A54C / DAT_8040A550), the RGBA8
// picture at the region's start (DAT_8040A544, 64-aligned), the pool after it; the material once (numtl 80024C40(1,
// 10): clamp S / T (+0xBB / +0xBC 1), vertex colour (+0xC0 1), alpha 1.0 (DAT_801947D4)) with texture id -100 (the
// compile's flag 0x4000: the bind calls 80049B04); state DAT_8040834C = 1.
//
// 80048B04(material), until the state is 0: the callback (1 -> the stop request 8004AF70), the frame's start
// (80037188), 80036D50 (-> 80048998, the player's step), 800356FC, the clear 800365E8(0x100, 0); once a picture is in
// (DAT_8040A548): an ortho projection over the EFB (0, h, 0, w, 0, -1), identity, 80031524, the material's bind and
// one quad (POS s16 / CLR0 RGBA8 / TEX0 u16): x from w(1 - DAT_8040835C) / 2 (DAT_8040835C = 1.1: 32 px past each
// side) and y from h(1 - DAT_80408360) / 2, colour 0x7F7F7F7F, UV 0..1; then the frame's end (80036858) and NuPadRead.
//
// 80048998 (state machine, DAT_80408374 guards it): 1 -> open (8004876C) -> 2; 2: the decoder finished (+0x3A0 0) ->
// 3, else a due frame (8004ABE0) taken (8004ACF0) is converted (8004BE2C) into the picture, released, DAT_8040A548 =
// 1; 3: the audio's DMA back to its silent buffer, the player closed (8004AB38 / 8004A578), -> 0 (-> 1 to loop while
// DAT_8040A558 is 0: the stop sets it).
//
// 8004876C opens the player (8004A6A4: 4 video buffers, 8 audio buffers of (rate x us / 1e6 + 0x40) x 4 bytes & ~0x7F,
// header checked "HVQM4 1.5", the decoder's state, the three reference structs 80049C5C), allocates the silent DMA
// buffer ((rate x us / 250000 & 0xFFFC) aligned), sets the audio start callback (80049A14: AI sample rate, the AI
// callback 800485EC) and starts the decoding thread (8004A2AC). The thread walks the GOPs (0x14-byte headers; video +
// audio records {s16 type, s16 subtype, u32 size}); 80049F24 per record: video takes a free buffer (8004B4D4; none: it
// waits, clearing the preroll flag +0x3A4, and the first time also starts the clock (+0x3C8.. = 1), playing (+0x39C)
// and the audio callback), decodes (80049DC0) and queues the first finished reference struct (+0x3EC, +0x3E8,
// +0x3F0); audio takes a free buffer (none: waits a retrace) and decodes it (801897DC). At its end it waits for both
// queues to empty, then clears +0x3A0.
//
// The display clock 8004ABE0: while playing and not prerolling, each call adds the retrace (DAT_80408380: 0x412B us
// NTSC, 20000 PAL; field mode +0x3C0: the frame period once a frame on the chosen field); a frame is due when the
// clock reaches the next time (then + the frame period, +0x3D8 = the header's us / frame).
//
// PORT: the decoding thread runs inside the main thread's 80048998 step (until it would block); the AI is a virtual
// clock advanced a retrace a frame, its buffers sent to the PC's audio stream as their DMA starts.
#pragma once

namespace lsw {

// 8004901C(1, 2 name, 7 skip, 8 region, 0): plays a movie. `skip` (the tag-7 callback, null for none) returns 1 to
// stop it; `frame` is the game's frame end (80036858 + the swap: false = the run ends). Returns false when the run
// ended during the movie.
bool NuFmvPlay(const char* name, int (*skip)(), bool (*frame)());
// The bind of a texture-id -100 material (80049B04): the movie's picture (a black 16 x 16 before the first one).
void NuFmvBindTexture();

}  // namespace lsw
