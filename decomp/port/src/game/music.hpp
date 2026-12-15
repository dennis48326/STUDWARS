#pragma once
// The game's music player (8006C9E0..8006E288): two stream voices (nusound) cross-fading between entries of the
// music table (801DD388: the level music, the menu music, the cut-scene soundtracks). Its state (801BB44C, s16):
//   0 idle, 4 one voice playing, 5 / 6 fading to the other voice (6 twice as fast; the old one paused), 7 / 9 the
//   same with the old one stopped, 8 / 10 waiting for the new voice to open (then 7), 0xB / 0xC a cut's soundtrack
//   (the level music comes back 8 frames after the cut stops), 0xD a cut's soundtrack that keeps the level music
//   off.
namespace lsw {

struct NuGCutInstance;

// 8006DF1C(801DD388) (main 800A0844): the music table; and the stream names 8006C748 copies into the sound table.
void MusicSetTable();
// 8006D69C(dt) (8009FB78, each frame).
void MusicUpdate(float dt);
// 8006CC1C(fade, id): a level's music (held at its volume; the fade argument is not used).
void MusicLevel(float fade, int id);
// 8006C9E0(id): the next music in state 4 / during a cut's soundtrack (started held at volume 0).
void MusicNext(int id);
// 8006D1BC(id, mode): change to id (mode 1 at once; else a fade, 3 the fast one).
void MusicChange(int id, int mode);
// 8006D4F0(mode): back to the previous music (mode 1 at once, else a fade; 3 the fast one).
void MusicSwap(int mode);
// 8006CF50(id, kind (0xB / 0xD), instance): a cut's soundtrack: the music voice paused, the stream on the other.
void MusicCutStream(int id, int kind, const NuGCutInstance* inst);
// PC addition (the cutscene skip, minicut.hpp): the soundtrack of cut instance inst stopped (the stream voice it
// plays on), as if it had played to its end; the music then comes back as after any cut.
void MusicCutSkip(const NuGCutInstance* inst);
// 8006CECC: the cut's soundtrack has started (6 frames, then the voice not opening any more).
bool MusicCutStreamStarted();
// 8006E288(instance, kind): a cut without a soundtrack while one is the music's (state 0xB..0xD).
void MusicCutSilent(const NuGCutInstance* inst, int kind);
// 8006DEE4: the sound effects stopped (80044F04 -> 80046090).
void MusicStopEffects();
// DAT_804086E0: the music table's entries (the first ones of the sound table).
int MusicTableCount();
// 8006E1EC: every sound stopped and the music state cleared (the credits, the loading screen's end).
void MusicStopAll();
// 8006E2C0: the state (801BB44C).
int MusicState();
// 8006DF50: the level's music (801BB452).
int MusicCurrent();
// 8006DF5C: the music faded from / the soundtrack started last (801BB456).
int MusicPrevious();
// 8006E328: the waiting music dropped (in state 0xB: the level's music to come back to); the start argument 0.
void MusicClearNext();
// 8006E370(t): the next start's argument (801BB460: 80044668's tag 10, which the stream never reads).
void MusicSetStart(float t);
// 8006DF68(v): the music volume (DAT_804086FC: the options' music x audio volume); the playing voice in state 4.
void MusicSetVolume(float v);
// 8006E2CC: a music asked for is waiting, or a voice is opening.
bool MusicOpening();

// 8006E11C (the pause opened): with the state 0xB / 0xD (a cut's silent music) the other voice's stream paused.
void MusicPause();
// 8006E184 (the pause closed): the same voice's stream resumed.
void MusicResume();
// 8006E00C (the frame end, the first paused frame): unless the state is 0xB..0xD, the current voice's stream paused,
// and with the state 5..10 the other voice's too.
void MusicFreeze();
// 8006E094 (the frame end, the first frame after the pause): the current voice resumed (the other, with the state
// 5..10, paused).
void MusicUnfreeze();

}  // namespace lsw
