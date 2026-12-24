// fnxf_xiii (2026-10-24): the game audio mixer's two state-variable filter loops (sub_829C7260, one channel, and
// sub_829C7178, interleaved channels) as native loops (fnxf_xiii_native_audio.h). The mixer's thread was 45-69% of a
// core in the 2026-10-24 profile (second battle); these two were a fifth of its samples, with the hottest single code
// line of the thread in the first.
//
// Proven on ARM under qemu-aarch64 against the originals compiled with the Switch compiler and flags (the generated
// code after tools/post_codegen_switch.py, store cards on; the same instructions as the console ELF's, scheduling
// aside): 300,000 trials each, the whole PPCContext, the guest memory window with its store cards and the FPCR the
// same after the call, over ordinary and special inputs (denormals, infinities, quiet and signalling NaNs with
// payloads), 0 to 199 samples (0 to 39 frames of 1 to 8 channels, totals not a whole number of frames), every mode
// and invalid ones, the output over the input, flush to zero on and off before the call. The harness is in
// tools/native_audio_test/.
//
// fnxf_xiii_native_audio off: the game's own functions, as before. AArch64 (the Switch) only.
#include "fnxf_xiii_native_audio.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>

#include <atomic>
REXCVAR_DECLARE(bool, log_diagnostics);  // fnxf_xiii (2026-10-25): sdk/src/system/xobject.cpp

REXCVAR_DEFINE_BOOL(fnxf_xiii_native_audio, true, "fnxf_xiii",
                    "The game audio mixer's two filter loops as native code instead of the recompiled ones (the same "
                    "results)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

#if defined(__aarch64__)

REX_EXTERN(__imp__sub_829C7260);
REX_EXTERN(__imp__sub_829C7178);

namespace {
std::atomic<bool> g_logged{false};
inline void LogOnce() {
  if (!g_logged.load(std::memory_order_relaxed) && !g_logged.exchange(true))
    if (REXCVAR_GET(log_diagnostics)) REXLOG_INFO("[audio] native: the mixer's filter loops (fnxf_xiii_native_audio)");
}
}  // namespace

extern "C" REX_FUNC(sub_829C7260) {
  if (!REXCVAR_GET(fnxf_xiii_native_audio)) {
    __imp__sub_829C7260(ctx, base);
    return;
  }
  LogOnce();
  fnxf_xiii::native_audio::FilterMono(ctx, base);
}

extern "C" REX_FUNC(sub_829C7178) {
  if (!REXCVAR_GET(fnxf_xiii_native_audio)) {
    __imp__sub_829C7178(ctx, base);
    return;
  }
  LogOnce();
  fnxf_xiii::native_audio::FilterInterleaved(ctx, base);
}

#if defined(__SWITCH2__) || defined(REX_AUDIO_DIAG)
#include <rex/audio/switch/audio_diag.h>
#include <rex/audio/switch/voice_restart.h>

#include <cstring>

// The mixer's resampler (r3 the object, r5 the chunk in, r7 the chunk out). The mixer clears what it kept of the last
// sound (sub_829B1658) when a voice is given silence, but not when the voice was simply left out of some frames: its
// next sound then starts with a click. Cleared here in that case, with the game's own function.
REX_EXTERN(__imp__sub_829B1850);
REX_EXTERN(sub_829B1658);
extern "C" REX_FUNC(sub_829B1850) {
  // The physical views fold onto one on the Switch 2 (REX_PHYS_HOST_OFFSET in the generated code).
  const auto at = [base](uint32_t address) {
    const uint32_t view = address >> 29;
    return base + address - (view == 6 ? 0x20000000ll : view == 7 ? 0x40000000ll - 0x1000 : 0ll);
  };
  const auto u32 = [&at](uint32_t address) {
    uint32_t v;
    std::memcpy(&v, at(address), 4);
    return __builtin_bswap32(v);
  };
  const uint32_t self = ctx.r3.u32, in = ctx.r5.u32;
  const uint32_t channels = u32(self + 72);
  const bool pcm16 = u32(self + 60) == 1 && u32(in + 4) == 1 && channels;

  static rex::audio::nx::VoiceClock clock;
  const bool rested = clock.Rested(self, rex::audio::nx::g_mixer_frames.load(std::memory_order_relaxed));
  if (rested && pcm16 && channels <= 2 && u32(self + 48) && u32(self + 64) >= 4 * channels) {
    float history[6], first[8];
    for (uint32_t i = 0; i < 3 * channels; ++i) {
      const uint32_t bits = u32(u32(self + 48) + i * 4);
      std::memcpy(&history[i], &bits, 4);
    }
    const uint8_t* samples = at(u32(in));
    for (uint32_t i = 0; i < 4 * channels; ++i)
      first[i] = float(int16_t(samples[i * 2] << 8 | samples[i * 2 + 1])) / 32768.0f;
    if (rex::audio::nx::StaleHistory(history, 3 * channels, first, 4 * channels)) {
#if defined(REX_AUDIO_DIAG)
      float largest = 0.0f;
      for (uint32_t i = 0; i < 3 * channels; ++i) largest = std::max(largest, std::fabs(history[i]));
      rex::audio::nx::AudioDiagRestart(largest);
#endif
      const PPCContext saved = ctx;
      sub_829B1658(ctx, base);
      ctx = saved;
    }
  }

#if defined(REX_AUDIO_DIAG)
  const uint32_t out = ctx.r7.u32;
  rex::audio::nx::AudioDiagVoice v{};
  v.voice = self;
  v.source = u32(in);
  v.ratio = u32(self + 56);
  v.phase = u32(self + 52);
  v.channels = channels;
  if (pcm16) {
    v.index = int32_t(u32(self + 76));
    v.frames_in = u32(self + 64) / channels;
    v.frames_out = u32(self + 68) / channels;
  }
  v.rested = rested;
#endif
  __imp__sub_829B1850(ctx, base);
#if defined(REX_AUDIO_DIAG)
  if (!pcm16) return;
  v.in = at(v.source);
  v.out = at(u32(out));
  rex::audio::nx::AudioDiagResampled(v);
#endif
}
#endif

#endif  // __aarch64__
