// Switch 2 port: a voice of the game's mixer that starts again with the end of its previous sound still in its
// resampler. Those values come out as a pulse of one to three samples at the start of a 256-sample frame.
// No Switch header: switch2/tools/test_voice_restart.cpp runs it on a PC.
#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace rex::audio::nx {

// Frames the game's mixer has handed over (SwitchAudioDriver::SubmitFrame).
inline std::atomic<uint32_t> g_mixer_frames{0};

// Voices by address, with the frame each was last mixed in. Several mixer threads may use it.
class VoiceClock {
 public:
  // True if the voice was left out of at least two frames. Not for a voice it does not know.
  bool Rested(uint32_t voice, uint32_t frame) {
    auto& entry = entries_[((voice >> 4) * 2654435761u) >> 23];
    const uint64_t before = entry.exchange(uint64_t(voice) << 32 | frame, std::memory_order_relaxed);
    return uint32_t(before >> 32) == voice && frame - uint32_t(before) >= 3;
  }

 private:
  std::atomic<uint64_t> entries_[512] = {};
};

// history: what the resampler kept; first: the first samples it is given now. A sound that goes on after a pause is
// left alone: its first samples are about as loud as the ones kept.
inline bool StaleHistory(const float* history, size_t n, const float* first, size_t m) {
  float kept = 0.0f, now = 0.0f;
  for (size_t i = 0; i < n; ++i) kept = std::max(kept, std::fabs(history[i]));
  for (size_t i = 0; i < m; ++i) now = std::max(now, std::fabs(first[i]));
  return kept > 0.002f && now < 0.25f * kept;
}

}  // namespace rex::audio::nx
