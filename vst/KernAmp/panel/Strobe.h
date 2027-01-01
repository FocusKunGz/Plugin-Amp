// KernAmp. GPLv3 or later (see LICENSE).
// A strobe tuner's measurement: the input's phase against a reference oscillator at the note's frequency. The phase is what a
// strobe disc shows; its rate of change is the error. Relative to the audio interface's sample clock, which is the limit of
// the absolute accuracy (a clock 10 ppm off reads 0.017 cent off).
#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <complex>

namespace kernamp {

class Strobe {
 public:
  void SetTarget(double hz) { m_target.store((float)hz, std::memory_order_relaxed); }   // UI; 0 = off
  bool Valid() const { return m_valid.load(std::memory_order_relaxed); }
  float Cents() const { return m_cents.load(std::memory_order_relaxed); }
  float Phase() const { return m_phase.load(std::memory_order_relaxed); }   // 0..1, turns once per Hz of error, up when sharp

  template <class T>
  void Feed(const T* x, int n, double sr) {   // audio thread
    const double f = m_target.load(std::memory_order_relaxed);
    if (f != m_f || sr != m_sr) {
      m_f = f; m_sr = sr;
      // a Hann window of 8 periods rejects the harmonics; 4 of them overlap, so the phase cannot wrap between two
      m_hop = f > 0 ? std::max(64, (int)std::lround(2 * sr / f)) : 0;
      m_n = m_count = m_windows = 0;
      for (auto& s : m_sum) s = 0;
      m_osc = 1;
      m_rot = std::polar(1.0, -kTau * f / sr);
      m_valid = false;
    }
    if (!m_hop) return;
    const int len = 4 * m_hop;
    for (int i = 0; i < n; ++i) {
      const std::complex<double> v = (double)x[i] * m_osc;
      m_osc *= m_rot;
      for (int k = 0; k < 4; ++k) {
        const int at = (m_n + k * m_hop) % len;
        m_sum[k] += (0.5 - 0.5 * std::cos(kTau * at / len)) * v;
      }
      m_n = (m_n + 1) % len;
      if (++m_count < m_hop) continue;
      m_count = 0;
      m_osc /= std::abs(m_osc);
      const int done = (4 - m_n / m_hop) % 4;   // the window that just reached its end
      const std::complex<double> s = m_sum[done];
      m_sum[done] = 0;
      if (std::abs(s) * 4 / len < 1e-3) { m_windows = 0; m_valid = false; continue; }   // under -60 dBFS: no note
      const double ph = std::arg(s) / kTau;
      if (++m_windows > 4) {   // the first windows were not filled from their start
        double d = ph - m_last;
        d -= std::floor(d + 0.5);
        const double hz = d * sr / m_hop;
        // the mean of what there is, then a 1 s average
        const double a = std::max(m_hop / sr, 1.0 / (m_windows - 4));
        m_hz = m_windows == 5 ? hz : m_hz + a * (hz - m_hz);
        m_cents = (float)(1200 * std::log2(1 + m_hz / f));
        m_phase = (float)(ph - std::floor(ph));
        m_valid = true;
      }
      m_last = ph;
    }
  }

 private:
  static constexpr double kTau = 6.283185307179586;
  std::atomic<float> m_target{0}, m_cents{0}, m_phase{0};
  std::atomic<bool> m_valid{false};
  double m_f = 0, m_sr = 0, m_last = 0, m_hz = 0;
  int m_hop = 0, m_n = 0, m_count = 0, m_windows = 0;
  std::complex<double> m_sum[4], m_osc, m_rot;
};

}  // namespace kernamp
