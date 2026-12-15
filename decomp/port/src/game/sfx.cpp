#include "nu2/nupad.hpp"
#include "game/sfx.hpp"

#include "game/camera.hpp"
#include "game/aiscript.hpp"
#include "game/music.hpp"
#include "game/options.hpp"
#include "lsw/port.hpp"
#include "nu2/nufile.hpp"
#include "nu2/nusfx.hpp"
#include "nu2/ngc_logo.hpp"

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace lsw {

namespace {

bool trace() {  // Test hook (not in the original): LSW_TRACE_SFX.
  static const bool t = std::getenv("LSW_TRACE_SFX") != nullptr;
  return t;
}

int icmp(const char* a, const char* b, std::size_t n = std::size_t(-1)) {  // nustring_80007DA4 / fn_800076E4
  for (std::size_t i = 0; i < n; ++i) {
    const int x = std::toupper(static_cast<unsigned char>(a[i])), y = std::toupper(static_cast<unsigned char>(b[i]));
    if (x != y) return x < y ? -1 : 1;
    if (!x) return 0;
  }
  return 0;
}

// 803B6E04 + i x 0x40.
struct Record {
  std::string name;          // +0 (802BEAA8 + i x 0x20: 31 characters)
  std::uint32_t flags = 0;   // +4: 0x10000 loop, 0x4000 GLOBAL, 0x2000 disable, 0x1000 comment, 0x8000 sequential
                             //     group (never set), 0x400 parsed; >> 17 = the sound-table index (-1: none)
  int pitch = 0x5622;        // +8
  int pri = 0;               // +0xC (s8)
  int next = -1;             // +0x10: the hash chain
  int volume = 0x3FFF;       // +0x12
  int group = -1;            // +0x14
  int fcat = 0;              // +0x16
  float pan = 0, pitch_rnd = 0, volume_rnd = 0, near_d = 0, far_d = 0;  // +0x18 .. +0x28
  float rumble_a = 0;        // +0x2C (buzz time)
  int rumble_b = 0;          // +0x30 (strength)
  float rumble_c = 0, rumble_d = 0;  // +0x34 / +0x38 (sustain, release)
  std::string file;          // +0x3C: the sound-table entry's name
  int table() const { return std::int32_t(flags) >> 17; }
};
std::vector<Record> g_rec;  // DAT_804086D0 of them (800 at most)

std::uint32_t g_crc[256];         // 803C3B24
std::int16_t g_bucket[256];       // DAT_8040AEEC
struct Group {
  int first = 0, count = 0, seq = 0;
};
std::vector<Group> g_groups;      // 803C3604 + i x 8
std::vector<int> g_members;       // 803C3924
std::uint32_t g_group_seed = 0x20558057u;  // DAT_80408708

std::vector<std::string> g_table;  // 803D0724 entry names (the music's "" here: nusound streams them)
std::vector<int> g_refs;           // 802BDE24

float g_near = 2.0f, g_far = 15.0f;  // DAT_80408284 / DAT_80408288
float g_loop2d[3] = {};              // DAT_802B15D8: a 2D loop's point (and key)
std::uint16_t g_request[50] = {}, g_global[50] = {};  // 803D45B8 / 803D461C

std::uint32_t name_crc(const char* s) {
  std::uint32_t c = 0;
  for (; *s; ++s) {
    std::uint32_t ch = static_cast<unsigned char>(*s);
    if (ch - 0x61u < 0x1Au) ch -= 0x20;
    c = c << 8 ^ g_crc[(c >> 24 ^ ch) & 0xFF];
  }
  return c;
}

// The config parser's tokens (80006398 / 800068F4: a line's words; "..." is one; ';' to the line's end).
struct Tokens {
  std::vector<std::string> t;
  std::size_t at = 0;
  bool next(std::string& out) {  // 800068F4
    if (at >= t.size()) return false;
    out = t[at++];
    return true;
  }
  int next_int() {  // 80006E1C
    std::string s;
    return next(s) ? std::atoi(s.c_str()) : 0;
  }
  float next_float() {  // 80006ED0
    std::string s;
    return next(s) ? float(std::atof(s.c_str())) : 0.0f;
  }
};

std::vector<Tokens> lines(const std::string& text) {
  std::vector<Tokens> out;
  std::size_t i = 0;
  while (i < text.size()) {
    Tokens line;
    while (i < text.size() && text[i] != '\n') {
      const char c = text[i];
      if (c == ';') {
        while (i < text.size() && text[i] != '\n') ++i;
        break;
      }
      if (c == ' ' || c == '\t' || c == '\r' || c == ',') {
        ++i;
        continue;
      }
      std::string w;
      if (c == '"') {
        ++i;
        while (i < text.size() && text[i] != '"' && text[i] != '\n') w += text[i++];
        if (i < text.size() && text[i] == '"') ++i;
      } else {
        while (i < text.size() && !std::strchr(" \t\r\n;\",", text[i])) w += text[i++];
      }
      line.t.push_back(w);
    }
    ++i;
    if (!line.t.empty()) out.push_back(std::move(line));
  }
  return out;
}

int table_entry(const std::string& file) {  // the sound table's entry with this name, or a new one
  for (std::size_t i = 0; i < g_table.size(); ++i) {
    if (!g_table[i].empty() && icmp(g_table[i].c_str(), file.c_str()) == 0) {
      ++g_refs[i];
      return int(i);
    }
  }
  // (+4 = 0x75A, +8 = 0, +0xC id = 0x1000 + the effects so far)
  g_table.push_back(file.substr(0, 0x2F));
  g_refs.push_back(1);
  return int(g_table.size() - 1);
}

void parse_sample(Tokens& tk) {  // 8006BBA8 (8006BA54: the defaults)
  Record r;
  r.flags = 0xFFFE0000u;
  const int index = int(g_rec.size());
  std::string w;
  while (tk.next(w)) {
    const char* k = w.c_str();
    if (icmp(k, "disable") == 0) {
      r.flags |= 0x2000;
    } else if (icmp(k, "comment") == 0) {
      r.flags |= 0x1000;
    } else if (icmp(k, "name") == 0) {
      tk.next(w);
      r.name = w.substr(0, 0x1F);
      const std::uint32_t c = name_crc(r.name.c_str()) & 0xFF;
      r.next = g_bucket[c];  // (prepended: a later sample of the same name is found first)
      g_bucket[c] = std::int16_t(index);
    } else if (icmp(k, "fname") == 0) {
      tk.next(w);
      w += ".wav";  // 801985D8
      if ((r.flags & 0x2000) || (r.flags & 0x1000)) {
        // Not played: no sound-table index; the name is kept (an existing entry gains a reference).
        r.flags |= 0xFFFE0000u;
        for (std::size_t i = 0; i < g_table.size(); ++i)
          if (!g_table[i].empty() && icmp(g_table[i].c_str(), w.c_str()) == 0) {
            ++g_refs[i];
            break;
          }
        r.file = w;
      } else {
        const int e = table_entry(w);
        r.flags = std::uint32_t(e) << 17 | (r.flags & 0x1FFFF);
        r.file = g_table[std::size_t(e)];
      }
    } else if (icmp(k, "pitch") == 0) {
      r.pitch = tk.next_int();
    } else if (icmp(k, "pan") == 0) {
      float f = tk.next_float();
      r.pan = f < -1.0f ? -1.0f : (1.0f < f ? 1.0f : f);
    } else if (icmp(k, "pri") == 0) {
      int v = tk.next_int();
      r.pri = v < -0x80 ? -0x80 : (0x7F < v ? 0x7F : v);
    } else if (icmp(k, "loop") == 0) {
      r.flags |= 0x10000;
    } else if (icmp(k, "pitch_rnd") == 0) {
      float f = tk.next_float();
      r.pitch_rnd = f < 0.0f ? 0.0f : (1.0f < f ? 1.0f : f);
    } else if (icmp(k, "volume") == 0) {
      int v = tk.next_int();
      r.volume = v < 0 ? 0 : (0x3FFF < v ? 0x3FFF : v);
    } else if (icmp(k, "volume_rnd") == 0) {
      float f = tk.next_float();
      r.volume_rnd = f < -1.0f ? -1.0f : (0.0f < f ? 0.0f : f);
    } else if (icmp(k, "near") == 0) {
      float f = tk.next_float();
      r.near_d = f < 0.0f ? 0.0f : (250.0f < f ? 250.0f : f);
    } else if (icmp(k, "far") == 0) {
      float f = tk.next_float();
      r.far_d = f < 0.0f ? 0.0f : (250.0f < f ? 250.0f : f);
    } else if (icmp(k, "global") == 0) {
      r.flags |= 0x4000;
    } else if (icmp(k, "rumble") == 0) {
      const auto clamp5 = [](float f) { return f < 0.0f ? 0.0f : (5.0f < f ? 5.0f : f); };
      r.rumble_a = clamp5(tk.next_float());
      const int s = tk.next_int();
      r.rumble_b = s < 0 ? 0 : (0xFF < s ? 0xFF : s);
      r.rumble_c = clamp5(tk.next_float());
      r.rumble_d = clamp5(tk.next_float());
    } else if (icmp(k, "fcat") == 0) {
      int v = tk.next_int();
      r.fcat = v < 0 ? 0 : (0xFFFF < v ? 0xFFFF : v);
    }
    // (Other words, "group" and "seq" among them, are not read: no sample is ever sequential.)
  }
  r.flags = (r.flags & ~0x800u) | 0x400u;
  g_rec.push_back(r);
}

void parse_group(Tokens& tk) {  // 8006C54C
  std::string w;
  if (!tk.next(w)) return;
  const int leader = SfxFind(w.c_str());
  if (leader == -1) return;
  const int g = int(g_groups.size());
  g_rec[std::size_t(leader)].group = g;
  g_groups.push_back({int(g_members.size()), 1, 0});
  g_members.push_back(leader);
  while (tk.next(w)) {
    const int m = SfxFind(w.c_str());
    if (m == -1) continue;
    g_groups[std::size_t(g)].seq = 0;
    g_members.push_back(m);
    ++g_groups[std::size_t(g)].count;
  }
}

}  // namespace

void SfxLoadConfig() {  // 8006C748
  for (std::uint32_t i = 0; i < 256; ++i) {  // CRC-32 (0x04C11DB7), 803C3B24
    std::uint32_t c = i << 24;
    for (int b = 0; b < 8; ++b) c = (c & 0x80000000u) ? (c << 1) ^ 0x4C11DB7u : c << 1;
    g_crc[i] = c;
  }
  for (std::int16_t& b : g_bucket) b = -1;
  g_rec.clear(), g_groups.clear(), g_members.clear();
  // The music table's entries first (their names are nusound's streams: "" here).
  g_table.assign(std::size_t(MusicTableCount()), std::string());
  g_refs.assign(g_table.size(), 0);
  // The pack's name (80008AC0: the extension "fpk", 80198668); its size (80003C34) not 0 (a missing file's -1 counts
  // too): the Nintendo logo fades in (80037E1C). 8009D320 then queues the pack on the loader thread and the logo is
  // held (80037FEC) while it has work (8009D414). The port reads the pack in NuSfxLoad at once: no hold frames.
  if (NuFileSize("Audio\\Audio.fpk") != 0) NuLogoFadeIn();
  const int size = NuFileSize("Audio\\Audio.cfg");
  std::string text;
  if (0 < size) {
    text.resize(std::size_t(size));
    if (NuFileLoadBuffer("Audio\\Audio.cfg", text.data(), size) != size) text.clear();
  }
  if (text.empty()) std::fprintf(stderr, "[sfx] Audio\\Audio.cfg missing: no sound effects\n");
  for (Tokens& t : lines(text)) {  // 8006C65C: the parser with "Audio" / "Sample" / "Group" (801BB42C)
    std::string k;
    t.next(k);
    if (icmp(k.c_str(), "Sample") == 0) {
      if (g_rec.size() < 800) parse_sample(t);
    } else if (icmp(k.c_str(), "Group") == 0) {
      parse_group(t);
    }
    // ("Audio <version>": 8006E3BC keeps the version, DAT_804086E4.)
  }
  NuSfxLoad(g_table);  // 80044400
  std::memset(g_request, 0, sizeof g_request);
  std::memset(g_global, 0, sizeof g_global);
  for (const Record& r : g_rec)
    if ((r.flags & 0x4000) && 0 <= r.table() && (r.table() >> 4) < 50)
      g_global[r.table() >> 4] |= std::uint16_t(1u << (r.flags >> 17 & 0xF));
  std::memcpy(g_request, g_global, sizeof g_request);
  if (trace())
    std::fprintf(stderr, "[sfx] %zu samples, %zu groups, %zu sound-table entries\n", g_rec.size(), g_groups.size(),
                 g_table.size());
}

int SfxFind(const char* name) {  // 8006B244
  if (!name || g_rec.empty()) return -1;
  for (int i = g_bucket[name_crc(name) & 0xFF]; i != -1; i = g_rec[std::size_t(i)].next)
    if (icmp(name, g_rec[std::size_t(i)].name.c_str(), 0x20) == 0) return i;
  return -1;
}

int SfxFindN(const char* name, int n) {  // 8006DDC4 (800076E4 over the 800 records)
  for (std::size_t i = 0; i < g_rec.size(); ++i)
    if (icmp(name, g_rec[i].name.c_str(), std::size_t(n)) == 0) return int(i);
  if (trace()) std::fprintf(stderr, "[sfx] Sfx '%s' not found\n", name);
  return -1;
}

void SfxPlay(float vol, float pitch, int id, const float* pos) {  // 8006B328
  if (id < 0 || std::size_t(id) >= g_rec.size()) return;
  if ((g_rec[std::size_t(id)].flags & 0x2000) || (g_rec[std::size_t(id)].flags & 0x1000)) return;
  if (g_rec[std::size_t(id)].group != -1) {
    Group& g = g_groups[std::size_t(g_rec[std::size_t(id)].group)];
    int k;
    if (!(g_rec[std::size_t(id)].flags & 0x8000)) {
      g_group_seed = g_group_seed * 0x19660Du + 0x3C6EF35Fu;  // 8000C0E4(DAT_80408708)
      k = int((g_group_seed >> 16) % std::uint32_t(g.count));
    } else {
      k = g.seq;
      if (g.count <= ++g.seq) g.seq = 0;
    }
    id = g_members[std::size_t(g.first + k)];
  }
  const Record& r = g_rec[std::size_t(id)];
  const bool loop = (r.flags >> 16 & 1) != 0;
  const int table = r.table();
  const float near0 = g_near, far0 = g_far;
  const bool own = r.near_d != 0.0f || r.far_d != 0.0f;
  if (own) {
    g_near = r.near_d * g_near * 0.5f;
    g_far = r.far_d * g_far / 15.0f;
  }
  const float (*cam)[4] = GameCamera().mtx;  // 80313268
  const float* eye = cam[3];
  bool heard = true;
  if (pos) {
    const float dx = pos[0] - eye[0], dy = pos[1] - eye[1], dz = pos[2] - eye[2];
    heard = dz * dz + dx * dx + dy * dy <= g_far * g_far;
  }
  if (!heard && trace()) std::fprintf(stderr, "[sfx] out of hearing range (%d), not played\n", id);
  if (heard) {
    float pf = float(r.pitch);
    if (pitch != 1.0f) pf = float(r.pitch) * pitch;
    std::uint32_t p = std::uint32_t(pf * 3763.0f / 44100.0f);  // (computed; the GameCube's nusound drops it)
    int v;
    if (vol == 1.0f) {
      v = r.volume;
    } else {
      if (1.0f < vol) vol = 1.0f;
      v = int(double(float(r.volume)) * double(vol));
    }
    v = int(float(v) * g_sfx_volume);  // DAT_8040870C (8006DEB0)
    if (r.pitch_rnd != 0.0f) {  // (the game's random numbers: 8000C038, 8000C0C0)
      const float x = ScriptRand01();
      float f = r.pitch_rnd;
      if ((AIRandomStep() & 1) == 0) f = 1.0f - x * f * 0.5f;
      else f = x * f + 1.0f;
      p = std::uint32_t(float(p) * f);
      if (loop) p = 0u - p;
    }
    (void)p;
    if (r.volume_rnd != 0.0f) {
      const float x = ScriptRand01();
      v = int(float(v) * (x * r.volume_rnd + 1.0f));
    }
    const auto rumble = [&] {  // 80044D90 / E0C / E88: 80034FD4 for both pads (it checks DAT_80407F30)
      if (0.0f < r.rumble_c || 0.0f < r.rumble_d) {
        NuPadRumble(0, r.rumble_c, r.rumble_d);
        NuPadRumble(1, r.rumble_c, r.rumble_d);
      }
    };
    if (std::uint32_t(table) < 800u) {
      if (!pos) {
        int left = v;
        if (0.0f <= r.pan) left = int((1.0f - r.pan) * float(v));
        if (r.pan <= 0.0f) v = int((r.pan + 1.0f) * float(v));  // (the right side: not used by nusound)
        if (!loop) {
          NuSfxPlay(table, false, left, nullptr, g_near, g_far);  // 80044B24 / 80044B50
        } else {
          // 802B15D8 = the eye + row 2 (8000EDD4): every 2D loop has this one key.
          for (int i = 0; i < 3; ++i) g_loop2d[i] = eye[i] + cam[2][i];
          NuSfxPlay(table, true, left, g_loop2d, g_near, g_far);  // 80044D90
          rumble();
        }
      } else {
        NuSfxPlay(table, loop, v, pos, g_near, g_far);  // 80044D90 (loop) / 80044E0C / 80044E88
        rumble();
      }
      if (trace()) std::fprintf(stderr, "[sfx] play %s (%d) vol %d%s\n", r.name.c_str(), id, v, pos ? " at a point" : "");
    }
  }
  if (own) g_near = near0, g_far = far0;
}

void SfxPlayName(const char* name, const float* pos) {  // 8006DCD4
  const int id = SfxFind(name);
  if (id != -1) SfxPlay(1.0f, 1.0f, id, pos);
  else if (trace()) std::fprintf(stderr, "[sfx] no sample \"%s\"\n", name);
}

void SfxPlayNameVol(float vol, const char* name, const float* pos) {  // 8006DD1C
  const int id = SfxFind(name);
  if (id != -1) SfxPlay(vol, 1.0f, id, pos);
}

void SfxPlayNamePitch(float pitch, const char* name, const float* pos) {  // 8006DD70
  const int id = SfxFind(name);
  if (id != -1) SfxPlay(1.0f, pitch, id, pos);
}

void SfxPlayId(int id, const float* pos) { SfxPlay(1.0f, 1.0f, id, pos); }               // 8006DE5C
void SfxPlayIdVol(float vol, int id, const float* pos) { SfxPlay(vol, 1.0f, id, pos); }  // 8006DE88

int SfxLoops(int id) {  // 8006DEB8
  if (id == -1) return -1;
  if (id < 0 || std::size_t(id) >= g_rec.size()) return 0;
  return int(g_rec[std::size_t(id)].flags >> 16 & 1);
}

void SfxRequest(int id) {  // 8006DA58
  if (id < 0 || std::size_t(id) >= g_rec.size()) return;
  const std::uint32_t t = std::uint32_t(g_rec[std::size_t(id)].table());
  if (799 < t || 0x31 < int(t) >> 4) return;
  g_request[t >> 4] |= std::uint16_t(1u << (t & 0xF));
}

void SfxRequestReset() { std::memcpy(g_request, g_global, sizeof g_request); }  // 8006DBE8

void SfxRequestList(const int* ids) {  // 8006DC1C(ids, 8006DA58)
  for (; *ids != -1; ++ids) {
    const int id = *ids;
    if (id < 0) continue;
    SfxRequest(id);
    if (std::size_t(id) >= g_rec.size()) continue;
    const int g = g_rec[std::size_t(id)].group;  // (+0x14)
    if (g == -1) continue;
    const Group& gr = g_groups[std::size_t(g)];
    for (int k = 0; k < gr.count; ++k) SfxRequest(g_members[std::size_t(gr.first + k)]);  // 8006E37C / 8006E394
  }
}

void SfxRequestGet(std::uint16_t* out) { std::memcpy(out, g_request, sizeof g_request); }  // 8006DB8C
void SfxRequestSet(const std::uint16_t* in) { std::memcpy(g_request, in, sizeof g_request); }  // 8006DBB8

void SfxMaskClear(std::uint16_t* mask, int id) {  // 8006DAC8
  if (id < 0 || std::size_t(id) >= g_rec.size()) return;
  const std::uint32_t t = std::uint32_t(g_rec[std::size_t(id)].table());
  if (799 < t || 0x31 < int(t) >> 4) return;
  mask[t >> 4] &= std::uint16_t(~(1u << (t & 0xF)));
}

void SfxFrame() {  // 80044D4C
  NuSfxSetListener(GameCamera().mtx);
  NuSfxKeepAlive();  // 800460C4
}

void SfxSetRange(float near_d, float far_d) { g_near = near_d, g_far = far_d; }

}  // namespace lsw
