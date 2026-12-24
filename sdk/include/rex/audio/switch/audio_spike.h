// Finds the crackle of the 2026-12-24 recording: one or a few values near full scale in the first 8 samples of a
// block, the sound around them quiet. No Switch header: switch2/tools/test_audio_spike.cpp runs it on a PC.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace rex::audio::nx {

// x: a block's first 24 samples; before: the 16 samples that came just before it.
inline bool SpikeAtStart(const float* before, const float* x) {
  const auto size = [](float v) { return std::isfinite(v) ? std::fabs(v) : 99.0f; };
  float peak = 0.0f, around = 0.0f;
  for (size_t i = 0; i < 8; ++i) peak = std::max(peak, size(x[i]));
  if (peak < 0.15f) return false;
  for (size_t i = 8; i < 24; ++i) around = std::max(around, size(x[i]));
  for (size_t i = 0; i < 16; ++i) around = std::max(around, size(before[i]));
  return peak > 3.0f * around;
}

}  // namespace rex::audio::nx
