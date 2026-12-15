#pragma once
// nusound3 (nu2api.legogc/nusound3/ngc): the music streams. NGCStreaming.c plays voice 0 and NGCStreaming2 voice 1;
// each streams a stereo .gcm (two DSP ADPCM channels) from the disc. On the console each voice is a thread state
// machine (800466E4 / 80047978, ticked once a retrace by the music thread 80047404) fed by a message queue,
// copying 0x10000-byte file chunks into an ARAM ring (0x8000 a channel per half) that two AX voices loop over.
// The sound effects (NGCSound.c, the memory samples) are not ported.
#include <string>
#include <vector>

namespace lsw {

// 80044400's stream table: entry id -> the stream's file name (the music table's entries, as 8006C748 copies them
// into the sound table 803D0724, each name + ".dsp" with its last 6 characters made ".gcm": "Titles_L.dsp" ->
// "Titles.gcm"), and whether it loops (entry +8 == 0).
void NuSoundSetStreams(std::vector<std::string> names, std::vector<bool> loops);

// 80047078 / 80048348: the two stream voices idle (state 0). Also opens the PC audio device (window runs).
void NuSoundStreamInit();
void NuSoundStreamShutdown();
// 80047404: one tick of the music thread (each retrace): 800466E4, then 80047978. Called once a frame.
void NuSoundStreamTick();

// nusound.c's music API, by voice (0 / 1):
//   80044668's play tag 1: 80047198 / 800483D0(id, vol, held (tag 0xC), loops (entry +8 == 0));
void NuSoundStreamPlay(int voice, int id, unsigned vol, bool held);
void NuSoundStreamStop(int voice);    // 80044B7C (message 7)
void NuSoundStreamResume(int voice);  // 80044BB8 (message 5)
void NuSoundStreamPause(int voice);   // 80044BF4 (message 6)
void NuSoundStreamVolume(int voice, int vol);  // 80044C30: +0xE0 = vol << 1
// 80044C78: 2 opening, 1 playing, 0 paused or idle.
int NuSoundStreamState(int voice);

// 80045004 (nusound.c line 0x3F7): a stub in this build. It reports NuDebugMsg's "**NuSoundSetReverb" through
// 80009970 / 80009748 (OSReport, the debug console only) and returns 1; the reverb argument is unused (the main loop
// passes 0 at each level start). The port prints the report with LSW_OSREPORT.
int NuSoundSetReverb(int reverb);

}  // namespace lsw
