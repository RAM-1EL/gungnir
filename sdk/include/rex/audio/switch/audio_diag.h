// Switch 2 port: a diagnostic build's audio report (-DFF13_AUDIO_DIAG=ON): log/audio.txt gets a line every 10 s. Nothing
// to do while playing, no sound is recorded. Nothing is built in without the option.
#pragma once

#if defined(REX_AUDIO_DIAG)
#include <cstddef>

namespace rex::audio::nx {
void AudioDiagStart(bool protect);
void AudioDiagStop();
// Output thread. One mixed buffer: n pairs of the raw mix, then the lowest gain the limiter used on it.
void AudioDiagRaw(const float* stereo, size_t n);
void AudioDiagGain(float lowest_gain);
void AudioDiagChannelPeaks(const float peaks[6]);
void AudioDiagQueue(size_t frames);  // frames waiting, at each buffer
void AudioDiagMissing();             // a client that was playing had no frame
void AudioDiagDry();                 // the device had played every buffer
}  // namespace rex::audio::nx
#endif
