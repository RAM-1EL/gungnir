// PC check of sdk/include/rex/audio/switch/output_protect.h:
//   g++ -O2 -std=c++20 -I sdk/include switch2/tools/test_audio_protect.cpp -o /tmp/t && /tmp/t
#include <rex/audio/switch/output_protect.h>

#include <cstdio>
#include <random>
#include <vector>
using namespace rex::audio::nx;

static int bad = 0;
static void Check(const char* what, bool ok, double v) {
  std::printf("%s %s (%g)\n", ok ? "ok  " : "FAIL", what, v);
  bad += !ok;
}
static float MaxStep(const std::vector<float>& x) {
  float m = 0;
  for (size_t i = 2; i < x.size(); ++i) m = std::max(m, std::fabs(x[i] - x[i - 2]));
  return m;
}
// Energy that is not the 50-1000 Hz sine itself: residual of a least-squares fit, relative.
static double Residual(const std::vector<float>& x, double f, size_t from, size_t n) {
  double ss = 0, cc = 0, sc = 0, xs = 0, xc = 0, e = 0;
  for (size_t i = from; i < from + n; ++i) {
    const double w = 2 * M_PI * f * i / 48000, s = sin(w), c = cos(w), v = x[i * 2];
    ss += s * s, cc += c * c, sc += s * c, xs += v * s, xc += v * c, e += v * v;
  }
  const double d = ss * cc - sc * sc, a = (xs * cc - xc * sc) / d, b = (xc * ss - xs * sc) / d;
  return std::sqrt(std::max(0.0, (e - a * xs - b * xc) / e));
}
int main() {
  const size_t N = 1024 * 40;
  {  // under the ceiling: the same samples, one block later
    std::mt19937 r(1);
    std::uniform_real_distribution<float> u(-0.98f, 0.98f);
    std::vector<float> in(N * 2), out;
    for (auto& v : in) v = u(r);
    out = in;
    PeakLimiter l;
    for (size_t i = 0; i < N; i += 1024) l.Process(&out[i * 2], 1024);
    size_t diff = 0;
    for (size_t i = 128; i < N * 2; ++i) diff += out[i] != in[i - 128];
    Check("quiet sound unchanged", diff == 0, double(diff));
  }
  {  // any signal: never above the ceiling
    std::mt19937 r(2);
    std::uniform_real_distribution<float> u(-1, 1);
    std::vector<float> x(N * 2);
    for (size_t i = 0; i < x.size(); ++i) x[i] = u(r) * ((i / 700) % 5 == 0 ? 6.0f : 0.5f);
    x[5000] = INFINITY, x[9001] = NAN;
    PeakLimiter l;
    for (size_t i = 0; i < N; i += 1024) l.Process(&x[i * 2], 1024);
    float m = 0;
    for (float v : x) m = std::isfinite(v) ? std::max(m, std::fabs(v)) : 99;
    Check("peaks under the ceiling", m <= 0.98001f, m);
  }
  for (double f : {50.0, 200.0, 1000.0}) {  // a sine 41 % over full scale (the fold's worst case)
    std::vector<float> x(N * 2), c;
    for (size_t i = 0; i < N; ++i) x[i * 2] = x[i * 2 + 1] = float(1.41 * sin(2 * M_PI * f * i / 48000));
    c = x;
    for (auto& v : c) v = std::clamp(v, -1.0f, 1.0f);
    PeakLimiter l;
    for (size_t i = 0; i < N; i += 1024) l.Process(&x[i * 2], 1024);
    const double a = Residual(c, f, 9600, 9600), b = Residual(x, f, 9600, 9600);
    char t[96];
    std::snprintf(t, sizeof(t), "%g Hz: distortion %.1f %% cut flat, limited", f, a * 100);
    Check(t, b < a / 2, b * 100);
  }
  {  // a missing frame in a loud low note
    std::vector<float> with(N * 2), without(N * 2);
    GapFader g;
    for (size_t k = 0; k < N / 256; ++k) {
      float fr[512];
      for (size_t i = 0; i < 256; ++i) fr[i * 2] = fr[i * 2 + 1] = float(0.8 * sin(2 * M_PI * 60 * (k * 256 + i) / 48000 + 1));
      if (k && k % 7 == 3) {
        g.Missing(&with[k * 512], 256);
      } else {
        std::memcpy(&without[k * 512], fr, sizeof(fr));
        g.Frame(fr, 256);
        std::memcpy(&with[k * 512], fr, sizeof(fr));
      }
    }
    const float a = MaxStep(without), b = MaxStep(with);
    Check("missing frame: largest step", b < a / 10, b);
    std::printf("     (without the fade: %g)\n", a);
  }
  return bad != 0;
}
