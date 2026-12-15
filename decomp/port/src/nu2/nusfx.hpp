#pragma once
// NGCSound.c (nu2api.legogc/nusound3/ngc): the sound effects. Every effect of the sound table (ids >= 0x1000) is
// loaded at start-up from Audio\Audio.fpk into ARAM (800457D4: a DSP ADPCM file, the 0x60-byte header then the
// nibbles); playing one takes a free instance of 64 (802AFC20 + i x 0x40: an AX voice, its state, the position
// key, the loop keep-alive, the mix, near / far) and the AX frame callback 800455A4 starts, ends and mixes them.
// Pitch is not used on the GameCube: a voice plays at its file's rate (AXSetVoiceSrc = rate / 32000 x 65536).
#include <string>
#include <vector>

namespace lsw {

// 80044400 (the entries with ids >= 0x1000) -> 800457D4: each effect's file ("<fname>.wav" made ".dsp") from the
// pak. files[i] = sound-table entry i's name ("" = not an effect: the music streams).
void NuSfxLoad(const std::vector<std::string>& files);
bool NuSfxLoaded(int sound);  // (record +0x54 == 1)

// 80045C48(sound, loop, vol, pos): a voice for the sample at volume vol (0..0x3FFF; the mix is vol x 2 on both
// sides), at the point pos (null = 2D). A looped play whose position key already has a voice only refreshes it
// (near / far and the keep-alive). near / far = DAT_80408284 / DAT_80408288 at the call.
void NuSfxPlay(int sound, bool loop, int vol, const float* pos, float near_d, float far_d);
void NuSfxKeepAlive();  // 800460C4 (80044D4C): looped voices not refreshed since the last pass stop
void NuSfxStopAll();    // 80046090 (80044F04): every playing voice stops
// The listener: the frame camera matrix 80313268 (row 2 = 80313288 the pan axis, row 3 = 80313298 the eye).
void NuSfxSetListener(const float (*mtx)[4]);
const float (*NuSfxListener())[4];  // (the matrix set; null none)
// 800455A4, the AX frame callback (every 5 ms on the console; here once a frame): voice states, the mixes, and the
// output (PC: one SDL stream of the mixed voices at AX's 32 kHz).
void NuSfxTick();

}  // namespace lsw
