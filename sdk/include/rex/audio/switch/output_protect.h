// Switch 2 port: what stands between the game's mix and the 16-bit output, so that neither a mix above full scale nor
// a frame delivered late is heard as a crackle. No Switch header: switch2/tools/test_audio_protect.cpp runs it on a PC.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace rex::audio::nx {

// Joins what is heard on both sides of a frame that did not come. Without it the sound stops and starts again on a
// step, which is a click. One per client.
class GapFader {
 public:
  static constexpr size_t kFadeOut = 128, kFadeIn = 64;  // 2.7 ms, 1.3 ms

  // A frame came: stereo holds n pairs, faded in if the frame before was missing.
  void Frame(float* stereo, size_t n) {
    if (gap_) {
      for (size_t i = 0; i < std::min(kFadeIn, n); ++i) {
        const float g = float(i + 1) / float(kFadeIn + 1);
        stereo[i * 2] *= g;
        stereo[i * 2 + 1] *= g;
      }
      gap_ = false;
    }
    last_[0] = stereo[n * 2 - 2];
    last_[1] = stereo[n * 2 - 1];
  }

  // No frame: adds the last sample heard, faded to silence.
  void Missing(float* stereo_out, size_t n) {
    if (!gap_) {
      for (size_t i = 0; i < std::min(kFadeOut, n); ++i) {
        const float t = 1.0f - float(i + 1) / float(kFadeOut + 1);
        const float g = t * t * (3.0f - 2.0f * t);
        stereo_out[i * 2] += last_[0] * g;
        stereo_out[i * 2 + 1] += last_[1] * g;
      }
    }
    gap_ = true;
    last_[0] = last_[1] = 0.0f;
  }

 private:
  float last_[2] = {0.0f, 0.0f};
  bool gap_ = true;
};

// Turns the volume down for the time of a peak above kCeiling instead of cutting the wave flat. The output is one block
// late (64 pairs, 1.3 ms), which is how the gain is already down when the peak comes. Below the ceiling the samples
// go through unchanged.
class PeakLimiter {
 public:
  static constexpr size_t kBlock = 64;
  static constexpr float kCeiling = 0.98f;
  static constexpr float kRelease = 1.0f / 112.0f;  // from silence to full in 112 blocks (150 ms)

  // In place, n pairs, n a multiple of kBlock. Returns the lowest gain used.
  float Process(float* stereo, size_t n) {
    float lowest = 1.0f;
    for (size_t b = 0; b < n; b += kBlock) {
      float* block = stereo + b * 2;
      float peak = 0.0f;
      for (size_t i = 0; i < kBlock * 2; ++i) {
        if (!std::isfinite(block[i])) block[i] = 0.0f;
        peak = std::max(peak, std::fabs(block[i]));
      }
      const float target = peak > kCeiling ? kCeiling / peak : 1.0f;
      // The held block goes from gain_ to end: neither is above what it or the next block needs.
      const float end = std::min({held_target_, target, gain_ + kRelease, 1.0f});
      float next[kBlock * 2];
      std::memcpy(next, block, sizeof(next));
      if (gain_ == 1.0f && end == 1.0f) {
        std::memcpy(block, held_, sizeof(held_));
      } else {
        const float step = (end - gain_) / float(kBlock);
        for (size_t i = 0; i < kBlock; ++i) {
          const float g = gain_ + step * float(i + 1);
          block[i * 2] = held_[i * 2] * g;
          block[i * 2 + 1] = held_[i * 2 + 1] * g;
        }
      }
      std::memcpy(held_, next, sizeof(held_));
      held_target_ = target;
      gain_ = end;
      lowest = std::min(lowest, end);
    }
    return lowest;
  }

 private:
  float held_[kBlock * 2] = {};
  float held_target_ = 1.0f;
  float gain_ = 1.0f;
};

}  // namespace rex::audio::nx
