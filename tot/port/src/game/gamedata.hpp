#pragma once

namespace tot {

// Counters GameDataInit adds up per area (DAT_80400BF0 / DAT_80400BF4: completion totals; only the area pass is
// ported, the other tables' shares are not) and the largest area (DAT_80404410).
struct GameTotals {
  int bf0 = 0, bf4 = 0, maxLevels = 0;
};
extern GameTotals g_totals;

// 8001C890: the level and area tables' boot set-up (level areas, episode slots, coin / time defaults).
void GameDataInit();

}  // namespace tot
