#include "nu2/nusfx.hpp"

#include "lsw/port.hpp"
#include "nu2/nufile.hpp"
#include "nu2/ngc_logo.hpp"
#include "nu2/ngc_reset.hpp"
#include "platform/pc_audio.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace lsw {

namespace {

bool trace() {  // Test hook (not in the original): LSW_TRACE_SFX.
  static const bool t = std::getenv("LSW_TRACE_SFX") != nullptr;
  return t;
}

// 80299C20 + i x 0x58: a loaded effect (its ARAM copy, the AX address / ADPCM / loop / SRC records).
struct Sample {
  std::vector<std::uint8_t> data;  // the ADPCM bytes ((nibbles + 0x3F) >> 1 & ~0x1F of them)
  int rate = 32000;                // header +8 (AXSetVoiceSrc: rate / 32000 x 65536)
  bool loop = false;               // header +0xC
  std::uint32_t loop_start = 0, end = 0, cur = 0;  // nibble addresses (+0x10 / +0x14 / +0x18)
  std::int16_t coef[16] = {};      // +0x1C
  int ps = 0;                      // +0x3E
  std::int16_t h1 = 0, h2 = 0;     // +0x40 / +0x42
  int lps = 0;                     // +0x44 (the loop context)
  std::int16_t lh1 = 0, lh2 = 0;   // +0x46 / +0x48
  bool loaded = false;             // +0x54 == 1
};
std::vector<Sample> g_samples;  // by sound-table index

// 802AFC20 + i x 0x40.
struct Voice {
  bool ax = false;           // +0: the AX voice (acquired)
  int state = 0;             // +4: 0 free, 1 acquired, 2 start, 3 playing, 4 stop
  const float* key = nullptr;  // +8: the position (null = 2D); also the looped voices' key (80046124)
  int keep = 0;              // +0xC: refreshed since the last keep-alive pass
  int tracked = 0;           // +0x10: a looped play (the keep-alive applies)
  int vl = 0, vr = 0;        // +0x14 / +0x18: the mix as set at the start (vol x 2)
  float near_d = 0, far_d = 0;  // +0x38 / +0x3C
  int sound = -1;
  // STAND-IN (not in the original, which reads the point through +8 at every mix): the point copied at the start
  // and at each refresh, so a freed actor can't be read.
  float pos[3] = {};
  // The AX voice: its current mix and its decoder (ARAM address, ADPCM state, the SRC position).
  float ml = 0, mr = 0;
  std::uint32_t nib = 0;
  int ps = 0;
  std::int16_t h1 = 0, h2 = 0;
  bool running = false;  // (+0x146 of the AX voice: 0 once a one-shot passed its end)
  double frac = 0;
  float s0 = 0, s1 = 0;
};
Voice g_voices[64];

const float (*g_listener)[4] = nullptr;  // 80313268
constexpr int kOutRate = 32000;          // (AX)
// Master factors DAT_804082AC (NuResetVolume) / DAT_804082B0 (1 on the PC), as for the streams: nusound.cpp.
constexpr float kVideo = 1.0f;

PcAudioStream* g_out = nullptr;
long long g_fed = 0;
double g_played = 0;
std::FILE* g_wav = nullptr;
long g_wav_frames = 0;

std::int16_t next_sample(Voice& v, const Sample& s) {
  if (!v.running) return 0;
  const std::size_t size = s.data.size();
  if ((v.nib & 15u) == 0) {  // a frame header: its predictor / scale byte
    v.ps = (v.nib >> 1) < size ? s.data[v.nib >> 1] : 0;
    v.nib += 2;
  }
  const int b = (v.nib >> 1) < size ? s.data[v.nib >> 1] : 0;
  int n = (v.nib & 1u) ? (b & 0xF) : (b >> 4);
  if (n >= 8) n -= 16;
  const int scale = 1 << (v.ps & 0xF), idx = (v.ps >> 4) & 7;
  int x = ((n * scale) << 11) + s.coef[idx * 2] * v.h1 + s.coef[idx * 2 + 1] * v.h2;
  x = std::clamp((x + 1024) >> 11, -32768, 32767);
  v.h2 = v.h1;
  v.h1 = std::int16_t(x);
  if (v.nib >= s.end) {
    if (s.loop) {
      // The loop: back to the loop start with the loop context (a normal (non-stream) voice reloads the history).
      v.nib = s.loop_start;
      v.ps = s.lps, v.h1 = s.lh1, v.h2 = s.lh2;
    } else {
      v.running = false;  // (the voice stops at its end: +0x146 = 0)
    }
  } else {
    ++v.nib;
  }
  return std::int16_t(x);
}

void mix_2d(Voice& v) {  // 800451BC
  v.ml = float(v.vl) * NuResetVolume() * kVideo;
  v.mr = float(v.vr) * NuResetVolume() * kVideo;
}

void mix_3d(Voice& v, const float* eye, const float* axis) {  // 800452FC(i, 80313298, 80313288)
  float dx = v.pos[0] - eye[0], dy = v.pos[1] - eye[1], dz = v.pos[2] - eye[2];
  const float d2 = dz * dz + dx * dx + dy * dy;
  if (v.far_d * v.far_d < d2) return;  // (beyond far: the mix is left as it was)
  float d = 0.0f;
  if (0.0f < d2) d = std::sqrt(d2);  // (8000ECA4)
  float atten = 1.0f;
  if (v.near_d < d) atten = (v.far_d - d) / (v.far_d - v.near_d);
  float r = 1.0f, l = 1.0f;
  if (0.0f < d) {
    const float k = 1.0f / d;
    dz *= k, dx *= k;
    const float dot = dx * axis[2] + dz * axis[0];
    if (dot <= 0.0f) r = 1.0f - (-dot * 0.5f);
    else l = 1.0f - dot * 0.5f;
  }
  v.ml = float(v.vl) * (l * atten) * NuResetVolume() * kVideo;
  v.mr = float(v.vr) * (r * atten) * NuResetVolume() * kVideo;
}

void callback() {  // 800455A4
  for (Voice& v : g_voices) {
    if (v.state == 3) {
      if (!v.running) v = Voice{};  // AXSetVoiceState(0), AXFreeVoice
    } else if (v.state == 2) {
      v.state = 3;  // AXSetVoiceState(1)
    } else if (v.state == 4) {
      v = Voice{};
    }
  }
  static const float kIdentity[4][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};
  const float (*m)[4] = g_listener ? g_listener : kIdentity;
  for (Voice& v : g_voices) {
    if (v.state != 3) continue;
    if (!v.key) mix_2d(v);
    else mix_3d(v, m[3], m[2]);
  }
}

void write_wav(const float* buf, long n) {  // Test hook (not in the original): LSW_SFX_WAV=<path>.
  if (!g_wav) {
    const char* w = std::getenv("LSW_SFX_WAV");
    if (!w) return;
    g_wav = std::fopen(w, "wb");
    if (!g_wav) return;
    std::uint8_t hdr[44] = {};
    std::fwrite(hdr, 1, 44, g_wav);
  }
  std::vector<std::int16_t> pcm(std::size_t(n) * 2);
  for (std::size_t i = 0; i < pcm.size(); ++i) pcm[i] = std::int16_t(std::clamp(buf[i], -1.0f, 1.0f) * 32767.0f);
  std::fwrite(pcm.data(), 2, pcm.size(), g_wav);
  g_wav_frames += n;
  const auto u32 = [&](long off, std::uint32_t x) {
    std::fseek(g_wav, off, SEEK_SET);
    std::fwrite(&x, 4, 1, g_wav);
  };
  const std::uint8_t hdr[16] = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' '};
  std::fseek(g_wav, 0, SEEK_SET);
  std::fwrite(hdr, 1, 16, g_wav);
  u32(16, 16);
  const std::uint16_t fmt[2] = {1, 2};
  std::fwrite(fmt, 2, 2, g_wav);
  u32(24, kOutRate);
  u32(28, kOutRate * 4);
  const std::uint16_t ba[2] = {4, 16};
  std::fseek(g_wav, 32, SEEK_SET);
  std::fwrite(ba, 2, 2, g_wav);
  std::fwrite("data", 1, 4, g_wav);
  u32(40, std::uint32_t(g_wav_frames * 4));
  u32(4, std::uint32_t(36 + g_wav_frames * 4));
  std::fseek(g_wav, 0, SEEK_END);
}

void render(long n) {  // the DSP's mix of the playing voices (32 kHz stereo)
  std::vector<float> buf(std::size_t(n) * 2, 0.0f);
  for (Voice& v : g_voices) {
    if (v.state != 3 || v.sound < 0) continue;
    const Sample& s = g_samples[std::size_t(v.sound)];
    // STAND-IN: linear interpolation for AX's polyphase sample-rate converter (AXSetVoiceSrcType 1).
    const double step = double(s.rate) / double(kOutRate);
    const float gl = v.ml / 32768.0f, gr = v.mr / 32768.0f;
    for (long i = 0; i < n; ++i) {
      if (!v.running && v.s0 == 0.0f && v.s1 == 0.0f) break;
      const float x = v.s0 + (v.s1 - v.s0) * float(v.frac);
      buf[std::size_t(i) * 2] += x * gl;
      buf[std::size_t(i) * 2 + 1] += x * gr;
      v.frac += step;
      while (v.frac >= 1.0) {
        v.frac -= 1.0;
        v.s0 = v.s1;
        v.s1 = float(next_sample(v, s)) / 32768.0f;
      }
    }
  }
  for (float& x : buf) x = std::clamp(x, -1.0f, 1.0f);
  if (g_out) PcAudioStreamPut(g_out, buf.data(), int(n));
  write_wav(buf.data(), n);
}

// The pak (Audio\Audio.fpk, loaded whole: DAT_80408710).
std::vector<std::uint8_t> g_pak;

int pak_find(const char* name) {  // fn_80009324: the entry's index + 1, 0 when missing or deleted
  if (g_pak.size() < 0x18) return 0;
  const std::uint8_t* p = g_pak.data();
  const std::uint32_t magic = be32(p);
  const std::uint32_t first = magic == 0x12345678u ? 3 : magic == 0x1234567Au ? 6 : 5;
  const std::uint32_t count = be32(p + 4);
  for (std::uint32_t i = 0; i < count; ++i) {
    const std::size_t e = (first + i * 7) * 4;
    if (e + 28 > g_pak.size()) return 0;
    const std::uint32_t off = be32(p + e);
    if (off >= g_pak.size()) continue;
    const char* n = reinterpret_cast<const char*>(p + off);
#ifdef _WIN32
    if (_stricmp(n, name) == 0) return (be32(p + e + 16) & 0x40000000u) ? 0 : int(i + 1);
#else
    if (strcasecmp(n, name) == 0) return (be32(p + e + 16) & 0x40000000u) ? 0 : int(i + 1);
#endif
  }
  return 0;
}

const std::uint8_t* pak_data(int entry, std::uint32_t* size) {  // fn_80009408
  const std::uint8_t* p = g_pak.data();
  const std::uint32_t magic = be32(p);
  const std::uint32_t first = magic == 0x12345678u ? 3 : magic == 0x1234567Au ? 6 : 5;
  const std::size_t e = (first + std::uint32_t(entry - 1) * 7) * 4;
  const std::uint32_t off = be32(p + e + 4), sz = be32(p + e + 8);
  if (std::size_t(off) + sz > g_pak.size()) return nullptr;
  *size = sz;
  return p + off;
}

void load_sample(const std::string& wav, int index) {  // 800457D4
  std::string name = wav;
  if (name.size() >= 3) name.replace(name.size() - 3, 3, "dsp");  // (".wav" -> ".dsp")
  const int e = pak_find(name.c_str());
  if (e == 0) {
    std::fprintf(stderr, "[sfx] Missing PAK file entry <%s>\n", name.c_str());
    return;
  }
  std::uint32_t size = 0;
  const std::uint8_t* h = pak_data(e, &size);
  if (!h || size < 0x60) return;
  Sample& s = g_samples[std::size_t(index)];
  const std::uint32_t nibbles = be32(h + 4);
  const std::uint32_t bytes = (nibbles + 0x3Fu) >> 1 & 0x7FFFFFE0u;
  const std::uint32_t have = std::min<std::uint32_t>(bytes, size - 0x60);
  s.data.assign(h + 0x60, h + 0x60 + have);
  s.data.resize(bytes, 0);
  s.rate = int(be32(h + 8));
  s.loop = be16(h + 0xC) != 0;
  s.loop_start = be32(h + 0x10), s.end = be32(h + 0x14), s.cur = be32(h + 0x18);
  for (int k = 0; k < 16; ++k) s.coef[k] = std::int16_t(be16(h + 0x1C + k * 2));
  s.ps = be16(h + 0x3E), s.h1 = std::int16_t(be16(h + 0x40)), s.h2 = std::int16_t(be16(h + 0x42));
  s.lps = be16(h + 0x44), s.lh1 = std::int16_t(be16(h + 0x46)), s.lh2 = std::int16_t(be16(h + 0x48));
  s.loaded = true;
}

int find_key(const float* key) {  // 80046124
  for (int i = 0; i < 64; ++i)
    if (g_voices[i].ax && g_voices[i].key == key) return i;
  return -1;
}

int acquire(int sound, const float* key) {  // 80045E40
  if (sound < 0 || std::size_t(sound) >= g_samples.size() || !g_samples[std::size_t(sound)].loaded) {
    if (trace()) std::fprintf(stderr, "[sfx] NGCAUDIO -> sampleid <%i> is not loaded\n", sound);
    return -1;
  }
  for (int i = 0; i < 64; ++i) {
    Voice& v = g_voices[i];
    if (v.state != 0) continue;
    v = Voice{};
    v.ax = true;  // AXAcquireVoice(15, ..)
    v.tracked = 0;
    v.state = 1;
    v.key = key;
    v.keep = 0;
    return i;
  }
  if (trace()) std::fprintf(stderr, "[sfx] NGCAUDIO -> No more sound instances\n");
  return -1;
}

}  // namespace

void NuSfxLoad(const std::vector<std::string>& files) {  // 80044400 (ids >= 0x1000)
  g_samples.assign(files.size(), Sample{});
  const int size = NuFileSize("Audio\\Audio.fpk");
  if (size <= 0) {
    std::fprintf(stderr, "[sfx] Audio\\Audio.fpk missing: no sound effects\n");
    return;
  }
  g_pak.resize(std::size_t(size));
  if (NuFileLoadBuffer("Audio\\Audio.fpk", g_pak.data(), size) != size) {
    g_pak.clear();
    return;
  }
  // (A pack was loaded, DAT_80408710 set: no 80037E1C here; without one it runs, then each sample is read from its
  // own file. The port has no sounds without the pack.)
  // DAT_8040A4B4 = OSGetTick (801637DC), DAT_8040A4B8 = 0; after each sample (800450C0: a tree sorted by name walked
  // in order; the port loads by index) once more than 3 s (DAT_801940B0) passed: the logo's fade out 80038058.
  const auto start = std::chrono::steady_clock::now();
  bool faded = false;
  int n = 0;
  for (std::size_t i = 0; i < files.size(); ++i) {
    if (files[i].empty()) continue;
    load_sample(files[i], int(i));
    n += g_samples[i].loaded;
    if (!faded && 3.0 < std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count()) {
      NuLogoFadeOut();  // 80038058
      faded = true;
    }
  }
  g_pak.clear();
  g_pak.shrink_to_fit();
  if (trace()) std::fprintf(stderr, "[sfx] %d effects loaded\n", n);
  if (!g_out && PcAudioActive()) g_out = PcAudioStreamCreate(kOutRate);
}

bool NuSfxLoaded(int sound) {
  return sound >= 0 && std::size_t(sound) < g_samples.size() && g_samples[std::size_t(sound)].loaded;
}

void NuSfxPlay(int sound, bool loop, int vol, const float* pos, float near_d, float far_d) {  // 80045C48
  int i = loop ? find_key(pos) : -1;
  if (i != -1) {  // a looped play already sounding at this point: refreshed
    Voice& v = g_voices[i];
    v.far_d = far_d;
    v.keep = 1;
    v.near_d = near_d;
    if (pos) std::memcpy(v.pos, pos, sizeof v.pos);
    return;
  }
  i = acquire(sound, pos);
  if (i == -1) return;
  Voice& v = g_voices[i];
  v.near_d = near_d;
  v.far_d = far_d;
  if (loop) v.keep = 1, v.tracked = 1;
  const Sample& s = g_samples[std::size_t(sound)];
  v.sound = sound;
  v.nib = s.cur;  // AXSetVoiceAddr / Adpcm / AdpcmLoop
  v.ps = s.ps, v.h1 = s.h1, v.h2 = s.h2;
  v.running = true;
  v.frac = 0, v.s0 = 0, v.s1 = float(next_sample(v, s)) / 32768.0f;
  v.vl = v.vr = std::int16_t(vol * 2);  // AXSetVoiceMix: vL = vR = vol x 2 (AXSetVoiceVe 0x8000: 1.0)
  v.ml = float(v.vl), v.mr = float(v.vr);
  if (pos) std::memcpy(v.pos, pos, sizeof v.pos);
  v.state = 2;
  if (trace())
    std::fprintf(stderr, "[sfx] voice %d: sound %d vol %d%s%s near %.2f far %.2f\n", i, sound, vol,
                 loop ? " loop" : "", pos ? " 3D" : " 2D", near_d, far_d);
}

void NuSfxKeepAlive() {  // 800460C4
  for (Voice& v : g_voices) {
    if (!v.ax || v.tracked != 1) continue;
    if (v.keep == 0) v.state = 4;
    v.keep = 0;
  }
}

void NuSfxStopAll() {  // 80046090
  for (Voice& v : g_voices)
    if (v.state == 3) v.state = 4;
}

void NuSfxSetListener(const float (*mtx)[4]) { g_listener = mtx; }
const float (*NuSfxListener())[4] { return g_listener; }

void NuSfxTick() {
  callback();
  // The output: what the device consumed plus 50 ms ahead, or (no device) one retrace's worth.
  long n;
  if (g_out) {
    g_played = double(g_fed - PcAudioStreamQueued(g_out));
    n = long(std::int64_t(g_played) + kOutRate / 20 - g_fed);
  } else {
    g_played += double(kOutRate) / 60.0;
    n = long(std::int64_t(g_played) - g_fed);
  }
  if (n <= 0) return;
  render(n);
  g_fed += n;
}

}  // namespace lsw
