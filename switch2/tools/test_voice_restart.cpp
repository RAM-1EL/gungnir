// g++ -std=c++20 -Isdk/include switch2/tools/test_voice_restart.cpp -o /tmp/t && /tmp/t
#include <rex/audio/switch/voice_restart.h>

#include <cstdio>

using namespace rex::audio::nx;
int main() {
  int bad = 0;
  const auto check = [&](bool ok, const char* what) {
    if (!ok) std::printf("FAILED: %s\n", what), ++bad;
  };
  static VoiceClock clock;
  check(!clock.Rested(0x1000, 50), "unknown voice");
  for (uint32_t f = 51; f < 500; ++f) check(!clock.Rested(0x1000, f), "every frame");
  check(!clock.Rested(0x1000, 499), "twice in a frame");
  check(!clock.Rested(0x1000, 501), "one frame late");
  check(clock.Rested(0x1000, 504), "two frames out");
  check(!clock.Rested(0x1000, 505), "then every frame");
  clock.Rested(0x2000, 0xFFFFFFFEu);
  check(!clock.Rested(0x2000, 0), "the counter wraps");
  const float loud[3] = {0.6f, 0.5f, 0.4f}, none[3] = {}, quiet[4] = {0, 0, 0.001f, 0.002f}, on[4] = {0.38f, 0.3f, 0.2f, 0.1f};
  check(StaleHistory(loud, 3, quiet, 4), "end of a sound, then a quiet start");
  check(!StaleHistory(loud, 3, on, 4), "a sound that goes on");
  check(!StaleHistory(none, 3, quiet, 4), "already clear");
  std::printf(bad ? "%d failed\n" : "all passed\n", bad);
  return bad != 0;
}
