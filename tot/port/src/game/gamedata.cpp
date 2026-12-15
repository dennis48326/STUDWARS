// GameDataInit 8001C890 (from GameInit 8010A434 at boot): the parts that set up the level / area tables. The
// rest of it (save ids BASLUS / BESLES, the area save records, sounds, the totals' other tables) is logged.
#include "game/gamedata.hpp"

#include "game/tables.hpp"

namespace tot {

GameTotals g_totals;

void GameDataInit() {  // 8001C890
  stub_hit(0x8001C890, "save ids, card set-up, sounds, the 80234BC2 table (only the level / area passes ported)");
  // Episodes 8022F1A0: the area count (+0x11), story chapters (+0x12, counted onto the DOL's value), the two
  // bonus areas (+0x13 flags 4, +0x14 flags 4 | 1).
  for (int e = 0; e < kEpisodeCount; ++e) {
    std::uint8_t* r = Episode(e).raw;
    r[0x13] = r[0x14] = 0xFF;
    r[0x11] = 0;
    std::int8_t c = std::int8_t(r[4]);
    while (c != -1) {
      c = std::int8_t(r[4 + r[0x11]]);
      const std::uint8_t f = Area(c).raw[0x2A];
      if (!(f & 6)) ++r[0x12];
      if (f & 4) (f & 1 ? r[0x14] : r[0x13]) = std::uint8_t(c);
      if (++r[0x11] > 0xB) break;
      c = std::int8_t(r[4 + r[0x11]]);
    }
    g_totals.bf0 += 3, g_totals.bf4 += 1;
  }
  // Areas: the level count (+0x37), the status level (+0x3A: the last level flagged 0x40), the
  // episode (+0x38 / +0x39 / +0x36 from the episode table 8022F1A0), coin targets and time trial defaults.
  int maxLevels = 0;  // DAT_80404410
  for (int a = 0; a < kAreaCount; ++a) {
    AreaEntry& ar = Area(a);
    std::uint8_t* r = ar.raw;
    r[0x37] = 0;
    // (+0x3C = the area's save record 8031C6D4 + a x 0x30: not ported yet)
    put_be16(r + 0x3A, 0xFFFF);
    if (!ar.list.empty())
      for (std::int16_t lv = ar.list[0]; lv != -1; lv = ar.list[r[0x37]]) {
        ++r[0x37];
        if (Level(lv).flags() & 0x40) put_be16(r + 0x3A, std::uint16_t(lv));
      }
    if (maxLevels < r[0x37]) maxLevels = r[0x37];
    r[0x38] = r[0x39] = r[0x36] = 0xFF;
    for (int e = 0; std::int8_t(r[0x38]) == -1 && e < kEpisodeCount; ++e) {
      const EpisodeEntry& ep = Episode(e);
      for (int k = 0; std::int8_t(r[0x38]) == -1 && k < ep.count(); ++k)
        if (ep.area(k) == a) {
          r[0x38] = std::uint8_t(e), r[0x39] = std::uint8_t(k);
          if (e < 3 && k < 6) r[0x36] = std::uint8_t(k + e * 6 + 7);
        }
    }
    if (std::int16_t(be16(r + 0x18)) == -1) put_be16(r + 0x18, 1);
    put_be32(r + 0x2C, 0), put_be32(r + 0x30, 0), put_be16(r + 0x34, 0);
    if (a == kAreaBonus) g_totals.bf0 += 3;
    else {
      const std::uint8_t f = r[0x2A];
      if (!(f & 4)) {
        if (a != kAreaMap && !(f & 2)) {
          if (!(f & 0x40)) g_totals.bf4 += 1;
          int t = g_totals.bf0 + 6;
          if ((f & 0x50) == 0x10) g_totals.bf4 += 3, t = g_totals.bf0 + 0xD;
          g_totals.bf0 = t;
          put_be32(r + 0x2C, 10000), put_be32(r + 0x30, 20000);
        }
      } else {
        put_be16(r + 0x34, 300);
        g_totals.bf0 += 1, g_totals.bf4 += 1;
      }
    }
    ar.characters.clear();  // (+0x64 = 0)
    put_be16(r + 0x68, 0xFFFF);
  }
  g_totals.maxLevels = maxLevels;
  g_totals.bf0 += 0x14, g_totals.bf4 += 10;
  // (then the table at 80234BC2, 10 entries: part of the first log line)
  // Levels: the area (+0x30) and its slot (+0x31) from the areas' lists; chapter levels get 0x200;
  // levels of areas flagged 1 get +0x46 / +0x47 = 50 / 20.
  for (int i = 0; i < kLevelCount; ++i) {
    std::uint8_t* r = Level(i).raw;
    if (be32(r) > 0x60D) put_be32(r, 1);
    r[0x30] = r[0x31] = 0xFF;
    for (int a = 0; a < kAreaCount; ++a) {
      const AreaEntry& ar = Area(a);
      for (int k = 0; std::int8_t(r[0x30]) == -1 && k < ar.level_count(); ++k)
        if (ar.list[k] == i) r[0x30] = std::uint8_t(a), r[0x31] = std::uint8_t(k);
      const int la = std::int8_t(r[0x30]);
      if (la != -1) {
        const AreaEntry& owner = Area(la);
        if (owner.episode() != -1 && la != kAreaBonus && !(owner.flags() & 6) && !(be32(r + 4) & 0x60))
          put_be32(r + 4, be32(r + 4) | 0x200);
        if (owner.flags() & 1) r[0x47] = 0x14, r[0x46] = 0x32;
        break;
      }
    }
  }
  stub_hit(0x8006486C, "GameDataInit tail");
  stub_hit(0x80153910, "GameDataInit tail (0x4030)");
  stub_hit(0x800F3D94, "GameDataInit tail");
}

}  // namespace tot
