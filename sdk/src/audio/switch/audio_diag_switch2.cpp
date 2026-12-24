// See rex/audio/switch/audio_diag.h. Writes only in the log folder, on the SD card.
#include <rex/audio/switch/audio_diag.h>

#if defined(REX_AUDIO_DIAG)
#include <rex/audio/switch/audio_spike.h>

#include <switch.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>

extern "C" const char* RexSwitchLogDir(void);

namespace rex::audio::nx {
namespace {
constexpr long kMaxLog = 4 << 20;

std::atomic<bool> g_run{false};
Thread g_thread;
bool g_thread_ok = false;
u64 g_start = 0;

// Since the last report.
std::atomic<uint32_t> g_buffers{0}, g_over{0}, g_limited{0}, g_missing{0}, g_dry{0}, g_steps{0};
std::atomic<uint32_t> g_peak{0}, g_gain{10000}, g_queue_min{999}, g_queue_max{0};
std::atomic<uint32_t> g_channel[6];

void Max(std::atomic<uint32_t>& a, uint32_t v) {
  if (v > a.load(std::memory_order_relaxed)) a.store(v, std::memory_order_relaxed);
}
void Min(std::atomic<uint32_t>& a, uint32_t v) {
  if (v < a.load(std::memory_order_relaxed)) a.store(v, std::memory_order_relaxed);
}
uint32_t E4(float v) { return uint32_t(std::min(std::isfinite(v) ? v : 99.0f, 99.0f) * 10000.0f); }

__attribute__((format(printf, 1, 2))) void Line(const char* format, ...) {
  char path[FS_MAX_PATH];
  std::snprintf(path, sizeof(path), "%saudio.txt", RexSwitchLogDir());
  FILE* f = std::fopen(path, "a");
  if (!f) return;
  if (std::fseek(f, 0, SEEK_END) == 0 && std::ftell(f) < kMaxLog) {
    const uint32_t s = uint32_t(armTicksToNs(armGetSystemTick() - g_start) / 1000000000);
    std::fprintf(f, "%02u:%02u:%02u ", s / 3600, s / 60 % 60, s % 60);
    va_list args;
    va_start(args, format);
    std::vfprintf(f, format, args);
    va_end(args);
    std::fputc('\n', f);
  }
  std::fclose(f);
}

// The spikes found: written by the audio threads, printed by the report's own (the SD card is slow).
enum Stage { kDecoder, kRing, kGame, kOutput, kVoiceIn, kVoiceOut, kStages, kVoiceInfo = kStages, kVoiceBefore };
struct Event {
  std::atomic<uint32_t> ready{0};
  uint32_t stage, id, channel, block, ms;
  uint32_t words[8];
};
constexpr uint32_t kEvents = 80;  // printed at most, a report
Event g_events[kEvents];
std::atomic<uint32_t> g_event_next{0};
std::atomic<uint32_t> g_found[kStages], g_looked[kStages];
std::atomic<uint32_t> g_loops{0}, g_loops_mended{0};

void Found(Stage stage, uint32_t id, uint32_t channel, uint32_t block, const void* words) {
  if (stage < kStages) g_found[stage].fetch_add(1, std::memory_order_relaxed);
  const uint32_t n = g_event_next.fetch_add(1, std::memory_order_relaxed);
  if (n >= kEvents) return;
  Event& e = g_events[n];
  e.stage = stage;
  e.id = id;
  e.channel = channel;
  e.block = block;
  e.ms = uint32_t(armTicksToNs(armGetSystemTick() - g_start) / 1000000);
  std::memcpy(e.words, words, sizeof(e.words));
  e.ready.store(1, std::memory_order_release);
}

void ReportSpikes() {
  uint32_t f[kStages], l[kStages], total = 0;
  for (int i = 0; i < kStages; ++i) {
    f[i] = g_found[i].exchange(0);
    l[i] = g_looked[i].exchange(0);
    total += f[i];
  }
  Line("  %sspikes: decoder %u of %u, changed in memory %u of %u, game %u of %u, output %u of %u, voices in %u out %u of %u", total ? "* " : "",
       f[0], l[0], f[1], l[1], f[2], l[2], f[3], l[3], f[4], f[5], l[5]);
  const uint32_t loops = g_loops.exchange(0), mended = g_loops_mended.exchange(0);
  Line("  loops: %u turned, %u of them would have clicked", loops, mended);
  for (Event& e : g_events) {
    if (!e.ready.load(std::memory_order_acquire)) continue;
    Line("    %c at %u.%03u id %u ch %u block %u: %08X %08X %08X %08X %08X %08X %08X %08X", "DRGOivIB"[e.stage],
         e.ms / 1000, e.ms % 1000, e.id, e.channel, e.block, e.words[0], e.words[1], e.words[2], e.words[3],
         e.words[4], e.words[5], e.words[6], e.words[7]);
    e.ready.store(0, std::memory_order_relaxed);
  }
  g_event_next.store(0, std::memory_order_release);
}

void Report() {
  const uint32_t buffers = g_buffers.exchange(0);
  if (!buffers) return;
  uint32_t c[6];
  for (int i = 0; i < 6; ++i) c[i] = g_channel[i].exchange(0);
  const uint32_t over = g_over.exchange(0), limited = g_limited.exchange(0), missing = g_missing.exchange(0),
                 dry = g_dry.exchange(0), steps = g_steps.exchange(0), peak = g_peak.exchange(0),
                 gain = g_gain.exchange(10000), qmin = g_queue_min.exchange(999), qmax = g_queue_max.exchange(0);
  Line("%s%s| %u buffers, raw peak %.2f, samples over 1.0: %u, limited buffers %u (lowest gain %.2f) | missing "
       "frames %u, device dry %u, steps at frame edges %u, queue %u-%u | FL %.2f FR %.2f C %.2f LFE %.2f SL %.2f SR %.2f",
       appletGetOperationMode() == AppletOperationMode_Console ? "docked " : "handheld ",
       over || missing || dry || steps ? "* " : "", buffers, peak / 1e4, over, limited, gain / 1e4, missing, dry, steps,
       qmin == 999 ? 0 : qmin, qmax, c[0] / 1e4, c[1] / 1e4, c[2] / 1e4, c[3] / 1e4, c[4] / 1e4, c[5] / 1e4);
  ReportSpikes();
}

// A WAV file written by the report's thread from what the audio threads leave in memory. Closed now and then: what is
// on the card is whole even when the game is closed from the HOME menu.
class Recording {
 public:
  void Open(const char* name, uint32_t channels, uint32_t rate) {
    std::snprintf(path_, sizeof(path_), "%s%s", RexSwitchLogDir(), name);
    channels_ = channels;
    rate_ = rate;
    limit_ = uint64_t(rate) * 360 * channels;
    ring_ = std::make_unique<int16_t[]>(kSize);
    if (FILE* f = std::fopen(path_, "wb")) {
      Header(f);
      std::fclose(f);
      on_.store(true, std::memory_order_release);
    }
  }
  bool On() const { return on_.load(std::memory_order_acquire); }
  uint32_t Ms() const { return uint32_t(in_.load(std::memory_order_relaxed) / channels_ * 1000 / rate_); }
  void Push(const int16_t* x, uint32_t n) {
    const uint64_t in = in_.load(std::memory_order_relaxed);
    if (in + n > limit_) return;
    if (in + n - out_.load(std::memory_order_acquire) > kSize) {
      lost_.fetch_add(1, std::memory_order_relaxed);
      return;
    }
    for (uint32_t i = 0; i < n; ++i) ring_[(in + i) % kSize] = x[i];
    in_.store(in + n, std::memory_order_release);
  }
  void Write() {
    if (!On()) return;
    const uint64_t in = in_.load(std::memory_order_acquire);
    uint64_t out = out_.load(std::memory_order_relaxed);
    if (in == out) return;
    FILE* f = std::fopen(path_, "r+b");
    bool ok = f && std::fseek(f, long(44 + out * 2), SEEK_SET) == 0;
    while (ok && out < in) {
      const size_t n = size_t(std::min<uint64_t>(in - out, kSize - out % kSize));
      ok = std::fwrite(ring_.get() + out % kSize, 2, n, f) == n;
      out += n;
    }
    out_.store(out, std::memory_order_release);
    if (ok) Header(f);
    if (f) ok = std::fclose(f) == 0 && ok;
    if (!ok) {
      on_.store(false);
      Line("  recording stopped: %s could not be written", path_);
    }
  }
  uint32_t Lost() { return lost_.exchange(0); }

 private:
  static constexpr uint64_t kSize = 4 << 20;  // samples
  void Header(FILE* f) {
    const uint32_t bytes = uint32_t(out_.load(std::memory_order_relaxed) * 2);
    const uint32_t w[11] = {0x46464952, 36 + bytes, 0x45564157, 0x20746D66, 16, 1 | channels_ << 16, rate_,
                            rate_ * channels_ * 2, channels_ * 2 | 16 << 16, 0x61746164, bytes};
    std::fseek(f, 0, SEEK_SET);
    std::fwrite(w, 4, 11, f);
  }
  char path_[FS_MAX_PATH] = {};
  std::unique_ptr<int16_t[]> ring_;
  uint32_t channels_ = 1, rate_ = 48000;
  uint64_t limit_ = 0;
  std::atomic<uint64_t> in_{0}, out_{0};
  std::atomic<uint32_t> lost_{0};
  std::atomic<bool> on_{false};
};
Recording g_rec_game, g_rec_voices;
int16_t Half(float x) { return int16_t(std::clamp(std::isfinite(x) ? x * 16384.0f : 0.0f, -32767.0f, 32767.0f)); }

std::mutex g_sounds_mutex;
char g_sounds[32768];
size_t g_sounds_size = 0;
bool g_sound_new[320];

void WriteRecordings() {
  g_rec_game.Write();
  g_rec_voices.Write();
  static char text[sizeof(g_sounds)];
  size_t n;
  {
    std::lock_guard<std::mutex> lock(g_sounds_mutex);
    n = g_sounds_size;
    std::memcpy(text, g_sounds, n);
    g_sounds_size = 0;
  }
  char path[FS_MAX_PATH];
  std::snprintf(path, sizeof(path), "%ssounds.txt", RexSwitchLogDir());
  static bool begun = false;
  if (!n && begun) return;
  if (FILE* f = std::fopen(path, begun ? "ab" : "wb")) {
    std::fwrite(text, 1, n, f);
    std::fclose(f);
    begun = true;
  }
}

void Main(void*) {
  for (int ticks = 0; g_run.load();) {
    svcSleepThread(100'000'000);
    if (ticks % 10 == 9) WriteRecordings();
    if (++ticks < 100) continue;
    ticks = 0;
    Report();
    if (const uint32_t a = g_rec_game.Lost(), b = g_rec_voices.Lost(); a || b)
      Line("  recording: %u and %u pieces lost", a, b);
  }
  WriteRecordings();
  Report();
}
}  // namespace

void AudioDiagStart(bool protect) {
  if (g_thread_ok) return;
  g_start = armGetSystemTick();
  Line("==== Gungnir audio test build, protection %s, a line every 10 s, * where something was wrong",
       protect ? "on" : "off");
  g_rec_game.Open("sound_game.wav", 6, 48000);
  g_rec_voices.Open("sound_voices.wav", 1, 44100);
  g_run = true;
  g_thread_ok = R_SUCCEEDED(threadCreate(&g_thread, Main, nullptr, nullptr, 0x8000, 0x3B, -2));
  if (g_thread_ok && R_FAILED(threadStart(&g_thread))) {
    threadClose(&g_thread);
    g_thread_ok = false;
  }
}

void AudioDiagStop() {
  if (!g_thread_ok) return;
  g_run = false;
  threadWaitForExit(&g_thread);
  threadClose(&g_thread);
  g_thread_ok = false;
}

void AudioDiagRaw(const float* x, size_t n) {
  float peak = 0.0f;
  uint32_t over = 0, steps = 0;
  for (size_t i = 0; i < n * 2; ++i) {
    const float m = std::isfinite(x[i]) ? std::fabs(x[i]) : 99.0f;
    peak = std::max(peak, m);
    over += m > 1.0f;
  }
  // A step between two game frames (256 pairs) far above the sound's own movement around it.
  for (size_t e = 256; e + 16 <= n; e += 256)
    for (size_t c = 0; c < 2; ++c) {
      float around = 0.0f;
      for (size_t i = e - 15; i < e + 16; ++i)
        if (i != e) around = std::max(around, std::fabs(x[i * 2 + c] - x[i * 2 - 2 + c]));
      const float step = std::fabs(x[e * 2 + c] - x[e * 2 - 2 + c]);
      steps += step > 0.03f && step > 4.0f * around;
    }
  Max(g_peak, E4(peak));
  g_over.fetch_add(over, std::memory_order_relaxed);
  g_steps.fetch_add(steps, std::memory_order_relaxed);
  g_buffers.fetch_add(1, std::memory_order_relaxed);
}

void AudioDiagGain(float lowest_gain) {
  if (lowest_gain < 1.0f) g_limited.fetch_add(1, std::memory_order_relaxed);
  Min(g_gain, E4(lowest_gain));
}

void AudioDiagChannelPeaks(const float peaks[6]) {
  for (int c = 0; c < 6; ++c) Max(g_channel[c], E4(peaks[c]));
}
void AudioDiagQueue(size_t frames) {
  Min(g_queue_min, uint32_t(frames));
  Max(g_queue_max, uint32_t(frames));
}
void AudioDiagMissing() { g_missing.fetch_add(1, std::memory_order_relaxed); }
namespace {
constexpr uint32_t kContexts = 320, kBlock = 256, kBlocks = 32;
float g_decoded_tail[kContexts][2][16];
struct RingCopy {
  const uint8_t* ring;
  uint32_t capacity;
  uint32_t written;  // a bit per 256-byte block copied below
  uint8_t copy[kBlocks * kBlock];
};
RingCopy g_rings[kContexts];
float g_game_tail[6][16], g_output_tail[2][16];
}  // namespace

// The three below run under the context's lock.
void AudioDiagDecoded(uint32_t context, const float* const* planes, uint32_t channels) {
  if (context >= kContexts) return;
  g_looked[kDecoder].fetch_add(1, std::memory_order_relaxed);
  for (uint32_t c = 0; c < std::min(channels, 2u); ++c) {
    if (SpikeAtStart(g_decoded_tail[context][c], planes[c])) Found(kDecoder, context, c, 0, planes[c]);
    std::memcpy(g_decoded_tail[context][c], planes[c] + 512 - 16, sizeof(g_decoded_tail[context][c]));
  }
}

void AudioDiagLoop(float largest_change) {
  g_loops.fetch_add(1, std::memory_order_relaxed);
  if (largest_change > 0.05f) g_loops_mended.fetch_add(1, std::memory_order_relaxed);
}

void AudioDiagRingWritten(uint32_t context, const uint8_t* ring, uint32_t capacity, uint32_t offset, uint32_t bytes) {
  if (context >= kContexts || !capacity || capacity > kBlocks * kBlock) return;
  RingCopy& r = g_rings[context];
  if (r.ring != ring || r.capacity != capacity) {
    r.ring = ring;
    r.capacity = capacity;
    r.written = 0;
  }
  for (uint32_t i = 0; i < bytes / kBlock; ++i) {
    const uint32_t at = (offset + i * kBlock) % capacity;
    std::memcpy(r.copy + at, ring + at, kBlock);
    r.written |= 1u << (at / kBlock);
  }
}

// Only what the game has not read yet: its own again after that.
void AudioDiagRingCheck(uint32_t context, const uint8_t* ring, uint32_t capacity, uint32_t read, uint32_t write) {
  if (context >= kContexts || !capacity || capacity > kBlocks * kBlock) return;
  RingCopy& r = g_rings[context];
  if (r.ring != ring || r.capacity != capacity) return;
  for (uint32_t at = read; at != write; at = (at + kBlock) % capacity) {
    if (!(r.written & (1u << (at / kBlock)))) continue;
    g_looked[kRing].fetch_add(1, std::memory_order_relaxed);
    if (std::memcmp(r.copy + at, ring + at, kBlock) == 0) continue;
    uint32_t first = 0;
    while (r.copy[at + first] == ring[at + first]) ++first;
    first = std::min(first & ~3u, kBlock - 32);
    Found(kRing, context, first, at / kBlock, ring + at + first);
    std::memcpy(r.copy + at, ring + at, kBlock);
  }
}

void AudioDiagRingForget(uint32_t context) {
  if (context >= kContexts) return;
  g_rings[context].written = 0;
  g_sound_new[context] = true;
  std::memset(g_decoded_tail[context], 0, sizeof(g_decoded_tail[context]));
}

void AudioDiagSoundStarts(const AudioDiagSound& s) {
  if (s.context >= kContexts || !g_sound_new[s.context]) return;
  g_sound_new[s.context] = false;
  if (!g_rec_game.On()) return;
  char line[256];
  int n = std::snprintf(line, sizeof(line), "%u %u ctx %u at %08X+%u bytes %u ch %u rate %u loop %u %u-%u ", g_rec_game.Ms(),
                        g_rec_voices.Ms(), s.context, s.address, s.offset, s.bytes, s.stereo + 1, s.rate, s.loops,
                        s.loop_start, s.loop_end);
  for (int i = 0; i < 48; ++i) n += std::snprintf(line + n, sizeof(line) - n, "%02X", s.packet[i]);
  line[n++] = '\n';
  std::lock_guard<std::mutex> lock(g_sounds_mutex);
  if (g_sounds_size + n > sizeof(g_sounds)) return;
  std::memcpy(g_sounds + g_sounds_size, line, n);
  g_sounds_size += n;
}

void AudioDiagGameFrame(const float* frame) {
  if (g_rec_game.On()) {
    int16_t mix[256 * 6];
    for (uint32_t c = 0; c < 6; ++c)
      for (uint32_t i = 0; i < 256; ++i) {
        uint32_t bits;
        std::memcpy(&bits, frame + c * 256 + i, 4);
        bits = __builtin_bswap32(bits);
        float x;
        std::memcpy(&x, &bits, 4);
        mix[i * 6 + c] = Half(x);
      }
    g_rec_game.Push(mix, 256 * 6);
  }
  g_looked[kGame].fetch_add(1, std::memory_order_relaxed);
  for (uint32_t c = 0; c < 6; ++c) {
    float x[16 + 256];
    std::memcpy(x, g_game_tail[c], sizeof(g_game_tail[c]));
    for (uint32_t i = 0; i < 256; ++i) {
      uint32_t bits;
      std::memcpy(&bits, frame + c * 256 + i, 4);
      bits = __builtin_bswap32(bits);
      std::memcpy(x + 16 + i, &bits, 4);
    }
    for (uint32_t b = 0; b < 256; b += 64)
      if (SpikeAtStart(x + b, x + 16 + b)) Found(kGame, 0, c, b, x + 16 + b);
    std::memcpy(g_game_tail[c], x + 256, sizeof(g_game_tail[c]));
  }
}

namespace {
struct VoiceTail {
  uint32_t voice, source, frames, calls;
  float in[2][16], out[2][16];
  uint8_t last[32];
};
VoiceTail g_voices[512];  // the mixer's thread only
}  // namespace

void AudioDiagResampled(const AudioDiagVoice& v) {
  if (v.channels < 1 || v.channels > 2 || v.frames_in < 24 || v.frames_out < 24) return;
  g_looked[kVoiceOut].fetch_add(1, std::memory_order_relaxed);
  VoiceTail& t = g_voices[(v.voice >> 4) * 2654435761u >> 23];
  if (t.voice != v.voice) {
    t = {};
    t.voice = v.voice;
  }
  const auto in = [&](uint32_t frame, uint32_t c) {
    const uint8_t* p = v.in + (frame * v.channels + c) * 2;
    return float(int16_t(p[0] << 8 | p[1])) / 32768.0f;
  };
  const auto out = [&](uint32_t frame, uint32_t c) {
    uint32_t bits;
    std::memcpy(&bits, v.out + (frame * v.channels + c) * 4, 4);
    bits = __builtin_bswap32(bits);
    float x;
    std::memcpy(&x, &bits, 4);
    return x;
  };
  if (g_rec_voices.On()) {
    // Every voice of one mixer pass summed: a voice seen again begins the next pass.
    static std::mutex mutex;
    static float sum[512];
    static uint32_t seen[512], count = 0, longest = 0;
    std::lock_guard<std::mutex> lock(mutex);
    if (std::find(seen, seen + count, v.voice) != seen + count || count == 512) {
      int16_t x[512];
      for (uint32_t i = 0; i < longest; ++i) x[i] = Half(sum[i] * 0.5f);
      g_rec_voices.Push(x, longest);
      std::memset(sum, 0, sizeof(sum));
      count = longest = 0;
    }
    seen[count++] = v.voice;
    const uint32_t n = std::min(v.frames_out, 512u);
    longest = std::max(longest, n);
    for (uint32_t i = 0; i < n; ++i)
      for (uint32_t c = 0; c < v.channels; ++c) sum[i] += out(i, c) / v.channels;
  }
  bool told = false;
  for (uint32_t c = 0; c < v.channels; ++c) {
    float xi[24], xo[24];
    for (uint32_t i = 0; i < 24; ++i) {
      xi[i] = in(i, c);
      xo[i] = out(i, c);
    }
    const bool bad_in = SpikeAtStart(t.in[c], xi), bad_out = SpikeAtStart(t.out[c], xo);
    if (bad_in) Found(kVoiceIn, v.voice, c, t.calls, xi);
    if (bad_out) Found(kVoiceOut, v.voice, c, t.calls, xo);
    if ((bad_in || bad_out) && !told) {
      told = true;
      const uint32_t info[8] = {v.source, v.frames_in << 16 | v.frames_out, v.ratio, v.phase,
                                uint32_t(v.index), t.source, t.frames, v.channels};
      Found(kVoiceInfo, v.voice, c, t.calls, info);
      Found(kVoiceBefore, v.voice, c, t.calls, t.last);
    }
    for (uint32_t i = 0; i < 16; ++i) {
      t.in[c][i] = in(v.frames_in - 16 + i, c);
      t.out[c][i] = out(v.frames_out - 16 + i, c);
    }
  }
  std::memcpy(t.last, v.in + v.frames_in * v.channels * 2 - sizeof(t.last), sizeof(t.last));
  t.source = v.source;
  t.frames = v.frames_in;
  ++t.calls;
}

void AudioDiagOutput(const float* stereo, size_t n) {
  g_looked[kOutput].fetch_add(1, std::memory_order_relaxed);
  for (uint32_t c = 0; c < 2; ++c) {
    float before[16], x[24];
    std::memcpy(before, g_output_tail[c], sizeof(before));
    for (size_t b = 0; b + 24 <= n; b += 64) {
      for (size_t i = 0; i < 24; ++i) x[i] = stereo[(b + i) * 2 + c];
      if (SpikeAtStart(before, x)) Found(kOutput, 0, c, uint32_t(b), x);
      for (size_t i = 0; i < 16; ++i) before[i] = stereo[(b + 48 + i) * 2 + c];
    }
    for (size_t i = 0; i < 16; ++i) g_output_tail[c][i] = stereo[(n - 16 + i) * 2 + c];
  }
}

void AudioDiagDry() { g_dry.fetch_add(1, std::memory_order_relaxed); }

}  // namespace rex::audio::nx
#endif
