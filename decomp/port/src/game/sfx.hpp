#pragma once
#include <cstdint>
// gameapi.legogc/gamelib/audio.c: the sound effects' table. Audio\Audio.cfg (8006C748) lists the samples
// ("Sample name .. fname .. pitch .. [volume] [near] [far] [loop] [GLOBAL] [pan] ...", 803B6E04 + i x 0x40,
// found by name through a CRC hash, 8006B244) and the groups ("Group <leader> <name>..": playing the leader plays
// a member at random). Each sample's file becomes a sound-table entry ("<fname>.wav", ids >= 0x1000 after the
// music's), loaded by nusound (nu2/nusfx). 8006B328 plays one: the group pick, near / far, the distance cull, the
// volume (x the options' effects volume, random), the 2D pan, looped or one-shot.
namespace lsw {

// 8006C748(.., "Audio\Audio.cfg") (main 800A0844): the config, the sound table's effect entries, the samples loaded.
void SfxLoadConfig();
// 8006B244: a sample's index by name (case-insensitive), -1 when missing.
int SfxFind(const char* name);
// 8006DDC4(name, n): the first sample (in table order) whose name matches over n characters, -1 when none
// (the original also prints "Sfx '%s' not found").
int SfxFindN(const char* name, int n);
// 8006B328(vol, pitch, id, pos): play sample id (pos null = 2D). vol / pitch scale the sample's (vol capped at 1).
void SfxPlay(float vol, float pitch, int id, const float* pos);
// 8006DCD4(name, pos): by name at full volume / pitch.
void SfxPlayName(const char* name, const float* pos);
// 8006DD1C(vol, name, pos) / 8006DD70(pitch, name, pos).
void SfxPlayNameVol(float vol, const char* name, const float* pos);
void SfxPlayNamePitch(float pitch, const char* name, const float* pos);
// 8006DE5C(id, pos) / 8006DE88(vol, id, pos).
void SfxPlayId(int id, const float* pos);
void SfxPlayIdVol(float vol, int id, const float* pos);
// 8006DEB8: the sample loops (-1 for id -1).
int SfxLoops(int id);
// 8006DA58(id): the sample's bit in the request table 803D45B8. 8006DBE8: the table reset to the GLOBAL
// samples' bits (803D461C). Nothing reads the table on the GameCube (NuSoundSetRequestTable only prints).
void SfxRequest(int id);
void SfxRequestReset();
// 8006DC1C(ids, 8006DA58): each id of the list (ended by -1; other negatives skipped) requested, a group leader's
// members too (8006E37C / 8006E394). (A missing name's -1 ends the list early, as in the original.)
void SfxRequestList(const int* ids);
// 8006DB8C / 8006DBB8: the request table (50 words) copied out / in.
void SfxRequestGet(std::uint16_t* out);
void SfxRequestSet(const std::uint16_t* in);
// 8006DAC8(mask, id): the sample's bit cleared in a 50-word mask.
void SfxMaskClear(std::uint16_t* mask, int id);
// 80044D4C (8009FB78 each frame; after the music commands): looped voices not played again since stop.
void SfxFrame();

// DAT_80408284 / DAT_80408288: the 3D sounds' near / far distances (800B4C28 sets them per area).
void SfxSetRange(float near_d, float far_d);

}  // namespace lsw
