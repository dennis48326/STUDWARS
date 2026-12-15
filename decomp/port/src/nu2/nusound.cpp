#include "nu2/nusound.hpp"

#include "lsw/port.hpp"
#include "nu2/nufile.hpp"
#include "nu2/ngc_reset.hpp"
#include "platform/pc_audio.hpp"
#include "platform/pc_frame.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>

namespace lsw {

namespace {

std::vector<std::string> g_names;  // 803D0724 entries' names (the streams)
std::vector<bool> g_loops;         // (entry +8 == 0)

bool trace() {
  static const bool t = std::getenv("LSW_TRACE_MUSIC") != nullptr;
  return t;
}

// The ARAM ring a channel plays: two halves of 0x8000 bytes (DAT_8040A4E0 / +0x10000 for the two channels).
constexpr int kHalf = 0x8000;
constexpr int kRing = 2 * kHalf;
constexpr int kRingSamples = kRing / 8 * 14;  // 114688
constexpr int kHalfSamples = kRingSamples / 2;

// Master factors: DAT_804082AC (1 - the reset fade: NuResetVolume, ngc_reset.cpp) and DAT_804082B0 (0 while the
// video is in a reset mode, else 1: 1 here, no video modes on the PC). DAT_804082C0 (stereo) is never written: 0,
// so both channels go to both speakers (mono).
constexpr float kVideo = 1.0f;
constexpr bool kStereo = false;

struct DspChannel {
  std::int16_t coef[16] = {};
  std::int16_t h1 = 0, h2 = 0;
};

class StreamVoice {
 public:
  explicit StreamVoice(int index) : index_(index) {}
  ~StreamVoice() { PcAudioStreamDestroy(out_); }

  void Init() { state_ = 0; }
  void Shutdown() {
    PcAudioStreamDestroy(out_);
    out_ = nullptr;
    close_file();
    if (wav_) std::fclose(wav_), wav_ = nullptr;
    state_ = 0;
  }
  void Send(int m) { msgs_.push_back(m); }  // OSSendMessage(queue, m, 1) (blocking when 8 are queued)
  void Play(int id, unsigned vol, bool held, bool loops) {  // 80047198 / 800483D0
    if (id < 0) return;
    e_ = int(float(int(vol)) * 8.0f);  // (DAT_804082F8)
    req_ = id;                         // DAT_804082C8
    Send(loops ? (held ? 4 : 2) : (held ? 3 : 1));
  }
  void SetVolume(int v) { e_ = v << 1; }  // 800472F0 / 80048528
  int Query() const {                     // 80044C78
    if (state_ == 3) return 1;
    if (state_ == 1 || state_ == 2) return 2;
    return 0;
  }
  void Tick();  // 800466E4 / 80047978

 private:
  int recv() {  // OSReceiveMessage(.., 0): one message a tick, 0 when none
    if (msgs_.empty()) return 0;
    const int m = msgs_.front();
    msgs_.pop_front();
    return m;
  }
  void close_file() {
    if (file_) NuFileClose(file_);
    file_ = 0;
  }
  bool open();      // the open in states 1 / 2
  void stage();     // 80046168 / 800475E0: the next chunk into a free staging buffer
  void refill(bool initial);  // 80046264: the staged chunk into ARAM half e8 once the voice left it
  void set_mix(int m) { mix_ = std::uint16_t(m); }  // AXSetVoiceMix (vL = vR on both voices: mono)
  void pump();      // (the AX voice playing: PC output)
  void decode(float* out, int n);
  void stop_voice() {  // AXSetVoiceState(0): the voice stops where it is
    running_ = false;
    if (out_) {
      // The frames queued but not played go back in front of the pending ones.
      const int q = std::min<int>(PcAudioStreamQueued(out_), int(recent_.size() / 2));
      PcAudioStreamClear(out_);
      pending_.insert(pending_.begin(), recent_.end() - q * 2, recent_.end());
      fed_ -= q;
      recent_.clear();
    }
  }

  int index_;
  int state_ = 0;                  // DAT_804082D4 / DAT_80408310
  std::deque<int> msgs_;           // 802B0C20 / 802B10C0
  int req_ = -1;                   // DAT_804082C8 / DAT_80408304
  int cur_ = -1;                   // DAT_804082F4 / DAT_80408320
  int e_ = 0;                      // DAT_804082E0 / DAT_80408314
  bool loop_ = false;              // DAT_804082CC / DAT_80408308
  int zeros_ = 0;                  // DAT_804082D0 / DAT_8040830C
  int file_ = 0;                   // DAT_804082F0 / DAT_8040AE44
  int size_ = 0;                   // DAT_804082C4 / DAT_80408300
  int rate_ = 32000;
  // Staging buffers (DAT_8040A4BC / C0: 0x10000 each; +C4 / +C8 their sizes, +CC / +D0 their sequence).
  std::vector<std::uint8_t> slot_[2];
  int slot_size_[2] = {}, slot_seq_[2] = {};
  int seq_read_ = 0;  // DAT_8040A4D4
  int seq_next_ = 0;  // DAT_8040A4D8
  int half_ = 0;      // DAT_8040A4E8
  std::uint8_t ring_[2][kRing] = {};
  DspChannel ch_[2];
  std::uint8_t loop_ps_[2] = {};       // 802B0D90 / D96 (the voices' ADPCM loop context)
  std::int16_t loop_h_[2][2] = {};
  int dpos_ = 0;                       // the decode position in the ring (samples)
  std::uint8_t ps_[2] = {};
  std::uint16_t mix_ = 0;
  bool running_ = false;
  double played_ = 0;  // samples played since the open
  long long fed_ = 0;  // samples decoded (and given to the output)
  std::vector<float> pending_, recent_;
  PcAudioStream* out_ = nullptr;
  FILE* wav_ = nullptr;
  long wav_frames_ = 0;
  long trace_ticks_ = 0;
};

StreamVoice g_voice[2] = {StreamVoice(0), StreamVoice(1)};

bool StreamVoice::open() {
  close_file();  // (nufile_80005764)
  const std::string& name = 0 <= req_ && req_ < int(g_names.size()) ? g_names[req_] : std::string();
  file_ = name.empty() ? 0 : NuFileOpen(name.c_str(), NUFILE_READ);
  if (!file_) return false;
  size_ = NuFileSize(name.c_str());
  std::uint8_t h[0xC0];
  NuFileRead(file_, h, 0xC0);  // 802B0C60: the two channels' DSP headers (0x60 each)
  for (int c = 0; c < 2; ++c) {
    const std::uint8_t* p = h + c * 0x60;
    for (int k = 0; k < 16; ++k) ch_[c].coef[k] = std::int16_t(be16(p + 0x1C + k * 2));
    ch_[c].h1 = std::int16_t(be16(p + 0x40));
    ch_[c].h2 = std::int16_t(be16(p + 0x42));
    loop_ps_[c] = std::uint8_t(be16(p + 0x44));
    loop_h_[c][0] = std::int16_t(be16(p + 0x46));
    loop_h_[c][1] = std::int16_t(be16(p + 0x48));
  }
  rate_ = int(be32(h + 8));  // (AXSetVoiceSrc: rate / 32000 x 65536 from the first header)
  slot_size_[0] = slot_size_[1] = 0;
  slot_seq_[0] = slot_seq_[1] = 0;
  seq_read_ = seq_next_ = half_ = 0;
  zeros_ = 0;
  stage(), stage();
  refill(true), refill(true);
  dpos_ = 0;
  played_ = 0;
  fed_ = 0;
  pending_.clear(), recent_.clear();
  if (!out_ && PcAudioActive()) out_ = PcAudioStreamCreate(rate_);
  if (out_) PcAudioStreamClear(out_);
  if (const char* w = std::getenv("LSW_AUDIO_WAV")) {  // Test hook (not in the original): the voice's output.
    if (wav_) std::fclose(wav_);
    const std::string path = std::string(w) + ".v" + std::to_string(index_) + "." + std::to_string(req_) + ".wav";
    wav_ = std::fopen(path.c_str(), "wb");
    wav_frames_ = 0;
    if (wav_) {
      std::uint8_t hdr[44] = {};
      std::fwrite(hdr, 1, 44, wav_);
    }
  }
  return true;
}

void StreamVoice::stage() {  // 80046168
  for (int s = 0; s < 2; ++s) {
    if (slot_size_[s] != 0) continue;
    if (slot_[s].empty()) slot_[s].assign(0x10000, 0);
    if (NuFilePos(file_) >= size_) {
      if (!loop_) {  // past the end: a silent chunk, counted
        std::memset(slot_[s].data(), 0, 0x10000);
        slot_seq_[s] = seq_read_;
        slot_size_[s] = 0x10000;
        ++zeros_;
        ++seq_read_;
        return;
      }
      NuFileSeek(file_, 0xC0, 0);  // (NuFileSeekDevice: back past the headers)
    }
    slot_size_[s] = NuFileRead(file_, slot_[s].data(), 0x10000);  // (a short read keeps the old tail)
    slot_seq_[s] = seq_read_++;
    return;
  }
}

void StreamVoice::refill(bool initial) {  // 80046264
  int s = 0;
  while (slot_size_[s] == 0 || slot_seq_[s] != seq_next_)
    if (++s > 1) return;
  // DAT_8040A4F4: the voice's position in the ring (bytes of a channel); the half being written must be behind it.
  const int pos = int(std::int64_t(played_) % kRingSamples) / 14 * 8;
  if (!initial && half_ * kHalf <= pos && pos < half_ * kHalf + kHalf) return;
  std::memcpy(ring_[0] + half_ * kHalf, slot_[s].data(), kHalf);          // (ARQ: the left channel's half)
  std::memcpy(ring_[1] + half_ * kHalf, slot_[s].data() + kHalf, kHalf);  // (the right channel's)
  if (half_ == 0 && !initial) {
    // DAT_8040A4DC: the voices' loop context becomes the new data's first frame with no history (802B0D90..9A).
    for (int c = 0; c < 2; ++c) loop_ps_[c] = ring_[c][0], loop_h_[c][0] = loop_h_[c][1] = 0;
  }
  slot_size_[s] = 0;
  ++seq_next_;
  half_ = 1 - half_;
}

void StreamVoice::decode(float* out, int n) {
  // AX's ADPCM: frames of 8 bytes (ps, 7 bytes of nibbles); the ring loops from its last nibble to nibble 2 with
  // the loop context (ps, history).
  const float g = float(mix_) / 32768.0f;
  for (int i = 0; i < n; ++i) {
    if (dpos_ >= kRingSamples) {
      dpos_ = 0;
      for (int c = 0; c < 2; ++c) ch_[c].h1 = loop_h_[c][0], ch_[c].h2 = loop_h_[c][1];
    }
    const int frame = dpos_ / 14, k = dpos_ % 14;
    float v[2];
    for (int c = 0; c < 2; ++c) {
      const std::uint8_t* f = ring_[c] + frame * 8;
      const int ps = f[0];  // (at the loop the context's ps is this byte too: 8040A4DC)
      const int scale = 1 << (ps & 0xF), idx = (ps >> 4) & 7;
      const int b = f[1 + k / 2];
      int nib = (k & 1) ? (b & 0xF) : (b >> 4);
      if (nib >= 8) nib -= 16;
      DspChannel& d = ch_[c];
      int s = ((nib * scale) << 11) + d.coef[idx * 2] * d.h1 + d.coef[idx * 2 + 1] * d.h2;
      s = (s + 1024) >> 11;
      s = std::clamp(s, -32768, 32767);
      d.h2 = d.h1;
      d.h1 = std::int16_t(s);
      v[c] = float(s) / 32768.0f;
    }
    if (kStereo) {
      out[i * 2] = v[0] * g, out[i * 2 + 1] = v[1] * g;
    } else {
      out[i * 2] = out[i * 2 + 1] = (v[0] + v[1]) * g;  // (each voice at vL = vR)
    }
    ++dpos_;
  }
}

void StreamVoice::pump() {
  if (!running_ || !file_) return;
  // How far the voice has played: the output's consumption, or (no device) the time of one retrace.
  if (out_) {
    played_ = double(fed_ - PcAudioStreamQueued(out_));
  } else {
    played_ += double(rate_) / 60.0;
  }
  if (std::getenv("LSW_TRACE_MUSIC") && std::atoi(std::getenv("LSW_TRACE_MUSIC")) >= 2 && ++trace_ticks_ % 60 == 0)
    std::fprintf(stderr, "[music] voice %d: played %.0f fed %lld queued %d zeros %d\n", index_, played_, fed_,
                 PcAudioStreamQueued(out_), zeros_);
  const long long want = out_ ? std::int64_t(played_) + rate_ / 10 : std::int64_t(played_);  // (0.1 s ahead)
  long long n = want - fed_;
  if (n <= 0) return;
  std::vector<float> buf;
  // Frames put back by a pause first.
  const long long back = std::min<long long>(n, (long long)(pending_.size() / 2));
  buf.assign(pending_.begin(), pending_.begin() + back * 2);
  pending_.erase(pending_.begin(), pending_.begin() + back * 2);
  const std::size_t at = buf.size();
  buf.resize(std::size_t(n) * 2);
  decode(buf.data() + at, int(n - back));
  fed_ += n;
  if (out_) {
    PcAudioStreamPut(out_, buf.data(), int(n));
    recent_.insert(recent_.end(), buf.begin(), buf.end());
    const std::size_t keep = std::size_t(rate_) * 2;  // (enough to put back what is queued)
    if (recent_.size() > keep * 2) recent_.erase(recent_.begin(), recent_.end() - keep * 2);
  }
  if (wav_) {
    std::vector<std::int16_t> pcm(buf.size());
    for (std::size_t i = 0; i < buf.size(); ++i) pcm[i] = std::int16_t(std::clamp(buf[i], -1.0f, 1.0f) * 32767.0f);
    std::fwrite(pcm.data(), 2, pcm.size(), wav_);
    wav_frames_ += long(n);
    const auto u32 = [&](long off, std::uint32_t v) {
      std::fseek(wav_, off, SEEK_SET);
      std::fwrite(&v, 4, 1, wav_);
    };
    std::uint8_t hdr[44] = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 2, 0};
    std::fseek(wav_, 0, SEEK_SET);
    std::fwrite(hdr, 1, 44, wav_);
    u32(4, std::uint32_t(36 + wav_frames_ * 4));
    u32(24, std::uint32_t(rate_));
    u32(28, std::uint32_t(rate_ * 4));
    std::fseek(wav_, 32, SEEK_SET);
    const std::uint16_t ba = 4, bits = 16;
    std::fwrite(&ba, 2, 1, wav_);
    std::fwrite(&bits, 2, 1, wav_);
    std::fwrite("data", 1, 4, wav_);
    u32(40, std::uint32_t(wav_frames_ * 4));
    std::fseek(wav_, 0, SEEK_END);
  }
}

void StreamVoice::Tick() {  // 800466E4 / 80047978
  const char* who = index_ ? "voice 1" : "voice 0";
  int m = 0;
  if (state_ < 3) {
    if (state_ != 0) {
      if (!open()) {
        state_ = 0, zeros_ = 0, cur_ = -1;
        if (trace()) std::fprintf(stderr, "[music] %s: stream %d did not open\n", who, req_);
        return;
      }
      // AXAcquireVoice x 2 (left / right), the mix: voice 0 at vL = vR = +0xE0, voice 1 at (+0xE0 >> 1) x the
      // master factors (803E... the two do differ for this one tick).
      set_mix(index_ == 0 ? e_ : int(float(e_ >> 1) * NuResetVolume() * kVideo));
      const bool start = state_ != 2;
      running_ = start;  // (8034C088 = 1: started by 80046500)
      state_ = start ? 3 : 4;
      zeros_ = 0;
      cur_ = req_;
      if (trace())
        std::fprintf(stderr, "[music] %s: stream %d (%s) open, %s, %d Hz, %s\n", who, cur_, g_names[cur_].c_str(),
                     start ? "playing" : "held", rate_, loop_ ? "looping" : "once");
      return;
    }
    m = recv();
    if (m < 1 || m > 4) return;
    state_ = m == 3 ? 2 : 1;
    loop_ = m == 4 || m == 2;
    return;
  }
  if (state_ == 3) {
    stage();
    refill(false);
    set_mix(int(float(e_ >> 1) * NuResetVolume() * kVideo));
    pump();
    m = recv();
    if (zeros_ > 3) m = 7;  // (the end: four silent chunks read)
    if (m == 6) {
      state_ = 4;
      stop_voice();
      if (trace()) std::fprintf(stderr, "[music] %s: paused\n", who);
      return;
    }
    if (m < 7) {
      if (m == 0 || m > 2 || req_ == cur_) return;
      stop_voice();  // (8034C088 = 5: dropped)
      close_file();
      loop_ = m == 2;
      state_ = 1;
      return;
    }
  } else if (state_ == 4) {
    m = recv();
    if (m == 5) {
      state_ = 3;
      running_ = true;
      if (trace()) std::fprintf(stderr, "[music] %s: resumed\n", who);
      return;
    }
  } else {
    stub_hit(0x800466E4, "stream voice: unknown state");
    return;
  }
  if (m == 7) {
    stop_voice();
    close_file();
    cur_ = -1;
    state_ = 0;
    if (wav_) std::fclose(wav_), wav_ = nullptr;
    if (trace()) std::fprintf(stderr, "[music] %s: stopped\n", who);
  }
}

}  // namespace

void NuSoundSetStreams(std::vector<std::string> names, std::vector<bool> loops) {
  g_names = std::move(names);
  g_loops = std::move(loops);
}

void NuSoundStreamInit() {  // 80047078 / 80048348
  PcAudioOpen();
  g_voice[0].Init();
  g_voice[1].Init();
}

void NuSoundStreamShutdown() {
  g_voice[0].Shutdown();
  g_voice[1].Shutdown();
  PcAudioClose();
}

void NuSoundStreamTick() {  // 80047404
  g_voice[0].Tick();
  g_voice[1].Tick();
}

void NuSoundStreamPlay(int voice, int id, unsigned vol, bool held) {  // 80044668 (tag 1)
  if (voice != 0 && voice != 1) return;
  const bool loops = 0 <= id && id < int(g_loops.size()) && g_loops[id];
  g_voice[voice].Play(id, vol, held, loops);
}
void NuSoundStreamStop(int voice) {
  if (voice == 0 || voice == 1) g_voice[voice].Send(7);
}
void NuSoundStreamResume(int voice) {
  if (voice == 0 || voice == 1) g_voice[voice].Send(5);
}
void NuSoundStreamPause(int voice) {
  if (voice == 0 || voice == 1) g_voice[voice].Send(6);
}
void NuSoundStreamVolume(int voice, int vol) {
  if (voice == 0 || voice == 1) g_voice[voice].SetVolume(vol);
}
int NuSoundStreamState(int voice) { return g_voice[voice == 0 ? 0 : 1].Query(); }

int NuSoundSetReverb(int) {
  // 80009748: "NuDebugMsg - %s(%d) :" (8018E1B8) with the file and line, then the message, a newline (8018E198), then
  // OSReport("%s") (800099F8). Its filter DAT_801B0660 is empty: always reported.
  static const bool report = std::getenv("LSW_OSREPORT") != nullptr;  // (the console's debug output: not shown)
  if (report)
    std::fprintf(stderr, "NuDebugMsg - %s(%d) :\n**NuSoundSetReverb\n\n", "../nu2api.legogc/nusound3/ngc/ngc_obj/../nusound.c",
                 0x3F7);
  return 1;
}

}  // namespace lsw
