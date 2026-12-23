// See rex/audio/switch/audio_diag.h. Writes only in the log folder, on the SD card.
#include <rex/audio/switch/audio_diag.h>

#if defined(REX_AUDIO_DIAG)
#include <switch.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>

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
}

void Main(void*) {
  for (int ticks = 0; g_run.load();) {
    svcSleepThread(100'000'000);
    if (++ticks < 100) continue;
    ticks = 0;
    Report();
  }
  Report();
}
}  // namespace

void AudioDiagStart(bool protect) {
  if (g_thread_ok) return;
  g_start = armGetSystemTick();
  Line("==== Gungnir audio test build, protection %s, a line every 10 s, * where something was wrong",
       protect ? "on" : "off");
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
void AudioDiagDry() { g_dry.fetch_add(1, std::memory_order_relaxed); }

}  // namespace rex::audio::nx
#endif
