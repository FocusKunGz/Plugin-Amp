// The strobe tuner reads a string with harmonics and noise to 0.01 cent. No firmware needed:
//   g++ -std=c++17 -O2 -I. tests/strobe_test.cpp -o strobe_test && ./strobe_test
#include "panel/Strobe.h"
#include <cstdio>
#include <cstdlib>
#include <vector>
int main() {
  int bad = 0;
  for (double sr : {44100.0, 48000.0, 96000.0})
    for (double f : {41.2, 82.41, 329.63, 1318.5})
      for (double c : {-30.0, -0.05, 0.0, 0.01, 7.0, 45.0}) {
        kernamp::Strobe s;
        s.SetTarget(f);
        const double fi = f * std::pow(2.0, c / 1200);
        std::vector<float> b(64);
        std::srand(1);
        double t = 0;
        while (t < 6 * sr) {
          for (auto& v : b) {
            const double p = 6.283185307179586 * fi * t++ / sr;
            v = (float)(0.2 * std::sin(p) + 0.15 * std::sin(2 * p + 1) + 0.08 * std::sin(3 * p + 2) + 1e-4 * (std::rand() / (double)RAND_MAX - 0.5));
          }
          s.Feed(b.data(), (int)b.size(), sr);
        }
        if (!s.Valid() || std::fabs(s.Cents() - c) > 0.01) ++bad, std::printf("FAIL %g Hz, %g ct at %g: %g\n", f, c, sr, s.Cents());
      }
  kernamp::Strobe s;
  s.SetTarget(110);
  std::vector<float> z(48000, 0.f);
  s.Feed(z.data(), (int)z.size(), 48000);
  if (s.Valid()) ++bad, std::puts("FAIL silence reads as a note");
  std::printf("strobe_test: %d failed\n", bad);
  return bad != 0;
}
