#pragma once
// The level music manager (800E4DF4..800E6320, part 113): which music the player (game/music.cpp) plays in a level.
// A level's music id (entry +0x3C) is looked up in two tables:
//   801DD10C (0x1C bytes: Quiet, Action, a count, `count` start times): levels with a Quiet track and an Action track;
//     the Action plays while a player is fighting (an opponent, or a live baddie known within 3), for at least 6 s;
//   801DD294 ({music, ambience}): the track used when the music option is off (its ambience).
// The music option (DAT_803E02A0 +1 = options +5, "Music: On / Off") chooses: on, Quiet / Action;
// off, the ambience. Some levels have their own rules (800E4DF4's switch on the level), and some cut-scene
// soundtracks (801DD2F8) bring the level music back in a set way when they end (800E5454).
namespace lsw {

// 800E595C(entry +0x3C) (main 800A0844, after the level load: when sound is on and not the credits with the
// option off): the level's music.
void LevelMusicStart(int id);
// 800E5714 (8009FB78, after 8006D69C, when sound is on): each frame.
void LevelMusicUpdate(float dt);
// 800E5C14 (800B05CC, the options page's Accept, after the options are kept): the music option changed.
void LevelMusicOptionChanged();
// 800E6320 (800C9238's end, each area change): the one-time flags cleared.
void LevelMusicReset();
// DAT_803E02A0 +1: the music option.
int LevelMusicOption();

}  // namespace lsw
