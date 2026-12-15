// The level's sound users (gamelib: 800E3928, 800E64DC, 800E3DC4, 800E3A74, 800E6504, 8011A678): the world's list
// of the samples its objects use, gathered into the sound request table at the world start.
//
// The configure passes add each sound they read (800E3928: obstacles, turrets, the default Force sounds in
// ConfigureLevel 8010CD84; blowups 801177C0; Force record sounds 80119B00; the AI scripts' PlaySfx 8013560C) to world
// +0x1998 (64 records of 0x10 bytes: position, id +0xC, count +0xE; count +0x1D98). The world start (800CB8F0 ->
// 800E3DC4) turns the list, with fixed per-area / per-level / per-character sample lists, into the request bits
// (8006DC1C with 8006DA58, a group leader's members too), keeps them masked by "sfxremove" (world +0x1D9C, 8011A678)
// in DAT_802E1C74, and 8009FB78 copies that back into the request table every frame (800E6504). On the GameCube the
// request table is only handed to NuSoundSetRequestTable, which prints it: nothing plays differently.
#pragma once

namespace lsw {

struct LevelWorld;

// 800E64DC: the list emptied (ids -1, count 0).
void LevelSoundUsersReset(LevelWorld& w);
// 800E3928(world, pos, name, id): add a sound user. id -1 with a name: 8006B244(name); still -1: nothing. An id
// already listed only counts up (the 8-bit count stops at 0xFF); else a new record (64 at most) at pos (null: 0, 0, 0).
void LevelSoundUserAdd(LevelWorld& w, const float* pos, const char* name, int id);
// 8011A678(world, text): world +0x1D9C = all ones, then every "sfxremove_start" .. "sfxremove_end" block's names
// (letters, digits, '_', '-', separated by blanks) have their request bit cleared.
void LevelSfxRemoveConfigure(LevelWorld& w, const char* text);
// 800E3DC4: the level's sound request bits (world start; Map_E again after a model load).
void LevelSoundRequests(const LevelWorld& w);
// 800E6504 (8009FB78 each frame): the request table = those bits.
void LevelSoundRequestsApply();

}  // namespace lsw
