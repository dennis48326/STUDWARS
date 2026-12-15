#include "game/tables.hpp"

namespace tot {

namespace {

#define L(i, d, n, ...) LevelEntry{i, d, n, __VA_ARGS__},
LevelEntry g_levels[kLevelCount] = {
#include "level_table.inc"
};
#undef L

#define A(i, lst, d, n, c, ctl, mc, lk, ...) AreaEntry{i, std::vector<std::int16_t> lst, d, n, c, ctl, mc, lk, __VA_ARGS__, {}},
AreaEntry g_areas[kAreaCount] = {
#include "area_table.inc"
};
#undef A

#define E(i, ...) EpisodeEntry{i, __VA_ARGS__},
EpisodeEntry g_episodes[kEpisodeCount] = {
#include "episode_table.inc"
};
#undef E

#define C(i, d, n, ...) CharEntry{i, d, n, __VA_ARGS__},
CharEntry g_chars[kCharCount] = {
#include "char_table.inc"
};
#undef C

}  // namespace

CharEntry& Character(int index) { return g_chars[index]; }
LevelEntry& Level(int index) { return g_levels[index]; }
AreaEntry& Area(int index) { return g_areas[index]; }
EpisodeEntry& Episode(int index) { return g_episodes[index]; }

}  // namespace tot
