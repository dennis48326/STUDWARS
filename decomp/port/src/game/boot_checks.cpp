// Boot checks: what the port can already do with the real disc, verified at every start.
#include "game/boot_checks.hpp"

#include "lsw/port.hpp"
#include "nu2/nufile.hpp"
#include "platform/gcm_disc.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace lsw {

namespace {

int g_pass = 0, g_fail = 0;

void check(bool ok, const char* what, const std::string& detail) {
  (ok ? g_pass : g_fail)++;
  std::fprintf(stderr, "[check] %s %s: %s\n", ok ? "ok  " : "FAIL", what, detail.c_str());
}

std::string fourcc(std::uint32_t t) {
  std::string s;
  for (int i = 24; i >= 0; i -= 8) s += char((t >> i) & 0xFF);
  return s;
}

}  // namespace

bool RunBootChecks() {
  GcmDisc& d = Disc();
  check(d.game_id() == "GL5E4F", "disc", d.game_id() + " \"" + d.title() + "\", " + std::to_string(d.file_count()) + " files");

  // main.dol: the executable the port follows (sections and entry as in decomp/docs/stage1.md)
  {
    // the DOL is not in the FST: its offset is in the disc header (0x420)
    std::uint8_t hdr[0x440];
    d.image().read_at(0, hdr, sizeof hdr);
    const std::uint32_t dolOff = be32(hdr + 0x420);
    std::uint8_t dh[0x100];
    d.image().read_at(dolOff, dh, sizeof dh);
    const std::uint32_t entry = be32(dh + 0xE0), text1 = be32(dh + 0x48 + 4), bss = be32(dh + 0xD8);
    char buf[96];
    std::snprintf(buf, sizeof buf, "entry %08X, .text %08X, bss %08X", entry, text1, bss);
    check(entry == 0x80003100 && text1 == 0x800034A0 && bss == 0x801FD080, "main.dol", buf);
  }

  // NuFileLoadBuffer: Audio\Audio.cfg (text, loaded by main at start-up, 8006C748)
  {
    const int size = NuFileSize("Audio\\Audio.cfg");
    std::vector<char> buf(std::size_t(size > 0 ? size : 1) + 1);
    const int n = NuFileLoadBuffer("Audio\\Audio.cfg", buf.data(), size);
    buf[std::size_t(n > 0 ? n : 0)] = 0;
    std::string first(buf.data(), std::min<std::size_t>(40, std::strcspn(buf.data(), "\r\n")));
    check(size > 0 && n == size, "Audio\\Audio.cfg", std::to_string(n) + " bytes, \"" + first + "\"");
  }

  // Blocks through a memory file, as NuGScnLoad / NuGScnRead read a scene (8002A4B0 / 80029EC8)
  {
    const char* scene = "Levels\\Episode_I\\Chapter_01\\Negotiations_a\\negotiations_a.csc";
    const int size = NuFileSize(scene);
    std::vector<std::uint8_t> buf(std::size_t(size > 0 ? size : 1));
    const int n = NuFileLoadBuffer(scene, buf.data(), size);
    const int h = NuMemFileOpen(buf.data(), n, 0);
    std::string tags;
    int blocks = 0;
    bool ok = h != 0 && NuFileBeginBlkRead(h, 0x3032554E) == 0x3032554E;  // "02UN"
    const int version = ok ? NuFileReadInt(h) : 0;
    if (ok) NuFileReadInt(h);
    if (ok) {
      while (const int tag = NuFileBeginBlkRead(h, 0)) {
        tags += (blocks ? " " : "") + fourcc(std::uint32_t(tag));
        ++blocks;
        NuFileendBlockRead(h);
      }
      NuFileendBlockRead(h);
      NuFileendBlockRead(h);
    }
    const int end = h ? NuFilePos(h) : -1;
    if (h) NuFileClose(h);
    check(ok && version == 2 && blocks == 11 && end == n, "scene blocks",
          "negotiations_a.csc v" + std::to_string(version) + ", " + std::to_string(blocks) + " blocks (" + tags + "), end " +
              std::to_string(end) + " / " + std::to_string(n));
  }

  // A sound effect's DSP ADPCM header (NGCSound): sample count, nibbles, rate
  {
    const int h = NuFileOpen("Audio\\_SoundFX\\AMIDALA\\AmiBlast.dsp", NUFILE_READ);
    const int samples = h ? NuFileReadInt(h) : 0, nibbles = h ? NuFileReadInt(h) : 0, rate = h ? NuFileReadInt(h) : 0;
    if (h) NuFileClose(h);
    check(rate == 22050 && samples > 0 && nibbles > samples, "AmiBlast.dsp",
          std::to_string(samples) + " samples, " + std::to_string(rate) + " Hz");
  }

  std::fprintf(stderr, "[check] %d passed, %d failed\n", g_pass, g_fail);
  return g_fail == 0;
}

}  // namespace lsw
