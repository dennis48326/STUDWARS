#pragma once
// PC audio output (not in the original: the GameCube's AX voices mixed by the DSP). One SDL3 playback device;
// each voice the game streams is an SDL audio stream bound to it (stereo float frames at the voice's own rate:
// SDL resamples, as AX's sample-rate converter does).
namespace lsw {

// Opens the default playback device (window runs only; LSW_NO_AUDIO=1 keeps it closed). False without a device.
bool PcAudioOpen();
void PcAudioClose();
bool PcAudioActive();

struct PcAudioStream;
// A stream of stereo float frames at `rate`, bound to the device; null without a device.
PcAudioStream* PcAudioStreamCreate(int rate);
void PcAudioStreamDestroy(PcAudioStream* s);
void PcAudioStreamPut(PcAudioStream* s, const float* frames, int count);
int PcAudioStreamQueued(PcAudioStream* s);  // frames not played yet
void PcAudioStreamClear(PcAudioStream* s);

}  // namespace lsw
