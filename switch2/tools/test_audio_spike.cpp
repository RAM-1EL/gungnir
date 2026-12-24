// PC test of audio_spike.h: g++ -std=c++20 -O2 -I sdk/include switch2/tools/test_audio_spike.cpp -o /tmp/t && /tmp/t
// With raw 48 kHz stereo floats on stdin, also lists the spikes of a recording at each 512-pair step ("phase" argument).
#include <rex/audio/switch/audio_spike.h>

#include <cstdio>
#include <cstdlib>
#include <vector>

using rex::audio::nx::SpikeAtStart;

int main(int argc, char** argv) {
  float quiet[40];
  for (int i = 0; i < 40; ++i) quiet[i] = 0.04f * std::sin(i * 0.3f);
  bool ok = !SpikeAtStart(quiet, quiet + 16);
  for (int at : {0, 4, 7}) {
    float x[40];
    std::copy(quiet, quiet + 40, x);
    x[16 + at] = 1.0f;
    ok &= SpikeAtStart(x, x + 16);
  }
  float loud[40];
  for (int i = 0; i < 40; ++i) loud[i] = 0.9f * std::sin(i * 0.9f);
  ok &= !SpikeAtStart(loud, loud + 16);
  std::printf("%s\n", ok ? "OK" : "FAILED");
  if (argc > 1) {
    std::vector<float> s;
    float v[4096];
    for (size_t n; (n = std::fread(v, 4, 4096, stdin)) > 0;) s.insert(s.end(), v, v + n);
    const size_t phase = std::strtoul(argv[1], nullptr, 10);
    int found = 0, blocks = 0;
    for (size_t b = 512 + phase; b + 24 < s.size() / 2; b += 512, ++blocks) {
      float x[40];
      for (int i = 0; i < 40; ++i) x[i] = s[(b - 16 + i) * 2];
      found += SpikeAtStart(x, x + 16);
    }
    std::printf("phase %zu: %d of %d\n", phase, found, blocks);
  }
  return !ok;
}
