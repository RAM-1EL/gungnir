// Switch 2 port: a diagnostic build's audio report (-DFF13_AUDIO_DIAG=ON): log/audio.txt gets a line every 10 s. Nothing
// to do while playing, no sound is recorded. Nothing is built in without the option.
#pragma once

#if defined(REX_AUDIO_DIAG)
#include <cstddef>
#include <cstdint>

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

// Where the crackle comes in (audio_spike.h). Each stage of a sound's way out is looked at, first to last:
// D the XMA decoder's own output; R its blocks in the game's memory, found changed after they were written there;
// G the 256-sample frames the game's mixer hands over; O the mix as it goes to the device.
void AudioDiagDecoded(uint32_t context, const float* const* planes, uint32_t channels);  // 512 samples a channel
void AudioDiagLoop(float largest_change);  // a loop turned: what splicing it properly changed, at most
void AudioDiagRestart(float largest);  // a voice restarted with that much of its last sound left: cleared
void AudioDiagRingWritten(uint32_t context, const uint8_t* ring, uint32_t capacity, uint32_t offset, uint32_t bytes);
void AudioDiagRingCheck(uint32_t context, const uint8_t* ring, uint32_t capacity, uint32_t read, uint32_t write);
void AudioDiagRingForget(uint32_t context);
void AudioDiagGameFrame(const float* big_endian_5_1);
// One voice of the game's mixer through its resampler: the 16-bit chunk it was given and what came out of it.
struct AudioDiagVoice {
  uint32_t voice, source, frames_in, frames_out, channels;
  uint32_t ratio, phase;  // floats, as bits, before the call
  int32_t index;
  bool rested;            // left out of some frames just before
  const uint8_t* in;      // big-endian 16-bit, interleaved
  const uint8_t* out;     // big-endian floats, interleaved
};
void AudioDiagResampled(const AudioDiagVoice& voice);
void AudioDiagOutput(const float* stereo, size_t n);
}  // namespace rex::audio::nx
#endif
