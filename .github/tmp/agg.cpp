// RtAudio (as the app uses it) on real CoreAudio devices: what is played on some outputs of a device is recorded from the loopback device behind them.
// agg list | agg pair <device> <first> <n> <recorder> [<its first> <its n>] | agg two <in device> <out device> <seconds>
#include "RtAudio.h"
#include <chrono>
#include <memory>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
#include <algorithm>
#include <complex>
static const unsigned kRate = 48000;
static unsigned find(RtAudio& a, const std::string& name, RtAudio::DeviceInfo& info) {
  for (unsigned id : a.getDeviceIds()) { info = a.getDeviceInfo(id); if (info.name.size() >= name.size() && info.name.compare(info.name.size() - name.size(), name.size(), name) == 0) return id; }
  printf("no device %s\n", name.c_str()); exit(3);
}
static void err(RtAudioErrorType, const std::string& t) { printf("   RtAudio: %s\n", t.c_str()); }
static void sleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
struct Tones { unsigned n = 0; double t = 0; };   // channel c: 300 + 100 c Hz
static int play(void* o, void*, unsigned frames, double, RtAudioStreamStatus, void* u) { Tones& T = *(Tones*)u; double* d = (double*)o; for (unsigned c = 0; c < T.n; ++c) for (unsigned s = 0; s < frames; ++s) d[c * frames + s] = 0.25 * std::sin(2 * M_PI * (300 + 100 * c) * ((T.t + s) / kRate)); T.t += frames; return 0; }
struct Rec { unsigned n = 0; std::vector<std::vector<float>> v; size_t max = 0; };
static int record(void*, void* i, unsigned frames, double, RtAudioStreamStatus, void* u) { Rec& R = *(Rec*)u; const double* d = (const double*)i; for (unsigned c = 0; c < R.n; ++c) for (unsigned s = 0; s < frames && R.v[c].size() < R.max; ++s) R.v[c].push_back((float)d[c * frames + s]); return 0; }
static int gCalls = 0, gLate[2] = {}, gSame = 0; static double gMax = 0;   // through: calls, gaps between them in blocks, the same input block again
static int through(void* o, void* i, unsigned frames, double, RtAudioStreamStatus, void*) { memcpy(o, i, sizeof(double) * 2 * frames);
  static auto at = std::chrono::steady_clock::now(); const auto now = std::chrono::steady_clock::now(); const double gap = std::chrono::duration<double>(now - at).count() * kRate / frames; at = now;
  static double prev = 0; if (gCalls++ > 50) { gMax = std::max(gMax, gap); gLate[0] += gap > 1.5; gLate[1] += gap > 2.5; gSame += prev == ((double*)i)[7] && prev != 0; } prev = ((double*)i)[7]; return 0; }
struct Stream {
  RtAudio a{RtAudio::MACOSX_CORE, err};
  Stream(const char* out, unsigned ofirst, unsigned on, const char* in, unsigned ifirst, unsigned iN, RtAudioCallback cb, void* u) {
    RtAudio::DeviceInfo i; RtAudio::StreamParameters op, ip; if (out) { op.deviceId = find(a, out, i); op.firstChannel = ofirst; op.nChannels = on; } if (in) { ip.deviceId = find(a, in, i); ip.firstChannel = ifirst; ip.nChannels = iN; }
    RtAudio::StreamOptions opt; opt.flags = RTAUDIO_NONINTERLEAVED; unsigned frames = getenv("FRAMES") ? atoi(getenv("FRAMES")) : 128;
    if (a.openStream(out ? &op : nullptr, in ? &ip : nullptr, RTAUDIO_FLOAT64, kRate, &frames, cb, u, &opt) != RTAUDIO_NO_ERROR || a.startStream() != RTAUDIO_NO_ERROR) { printf("cannot open: %s\n", a.getErrorText().c_str()); exit(4); }
  }
  ~Stream() { if (a.isStreamRunning()) a.stopStream(); if (a.isStreamOpen()) a.closeStream(); }
};
static double db(double p) { return 10 * std::log10(p + 1e-30); }
// the strongest of the tones in v, its level and what is left when it is taken out (median over windows of 0.1 s)
static void judge(const std::vector<float>& v, int& tone, double& level, double& rest) {
  const int W = kRate / 10; std::vector<double> left; tone = -1; level = rest = -300; double best = 0;
  if ((int)v.size() < 3 * W) return;
  for (int t = 0; t < 40; ++t) { std::complex<double> z = 0; for (int s = 0; s < W; ++s) z += (double)v[W + s] * std::polar(1.0, -2 * M_PI * (300 + 100 * t) * s / kRate); const double p = std::norm(z * 2.0 / (double)W) / 2; if (p > best) { best = p; tone = t; } }
  if (best < 1e-12) { tone = -1; return; } level = db(best);
  for (size_t at = W; at + W <= v.size(); at += W) { std::complex<double> z = 0; for (int s = 0; s < W; ++s) z += (double)v[at + s] * std::polar(1.0, -2 * M_PI * (300 + 100 * tone) * s / kRate); z *= 2.0 / (double)W; double e = 0; for (int s = 0; s < W; ++s) { const double d = v[at + s] - std::real(z * std::polar(1.0, 2 * M_PI * (300 + 100 * tone) * s / kRate)); e += d * d; } left.push_back(db(e / W)); }
  std::sort(left.begin(), left.end()); rest = left[left.size() / 2];
}
#ifdef SELFTEST
int main() {   // what the two tests say about a clean signal, one torn as "2 channels written as if there were 16", and one with jumps
  Tones T; T.n = 2; std::vector<double> o(2 * 128); std::vector<float> clean, torn; for (int b = 0; b < 600; ++b) { play(o.data(), nullptr, 128, 0, 0, &T); std::vector<float> dev(16 * 128, 0); for (int s = 0; s < 128; ++s) for (int c = 0; c < 2; ++c) dev[s * 2 + c] = (float)o[c * 128 + s]; for (int s = 0; s < 128; ++s) { clean.push_back((float)o[s]); torn.push_back(dev[s * 16]); } }
  int t; double l, r; judge(clean, t, l, r); printf("clean: tone %d %.1f rest %.0f\n", t, l, r); judge(torn, t, l, r); printf("torn: tone %d %.1f rest %.0f\n", t, l, r); judge(std::vector<float>(48000), t, l, r); printf("silent: tone %d\n", t);
}
#define main other
#endif
int main(int argc, char** argv) {
  setvbuf(stdout, nullptr, _IOLBF, 0); const std::string what = argc > 1 ? argv[1] : "list";
  if (what == "list") { RtAudio a(RtAudio::MACOSX_CORE, err); for (unsigned id : a.getDeviceIds()) { auto i = a.getDeviceInfo(id); printf("   %u '%s' in %u out %u%s%s rates", id, i.name.c_str(), i.inputChannels, i.outputChannels, i.isDefaultInput ? " default in" : "", i.isDefaultOutput ? " default out" : ""); for (unsigned r : i.sampleRates) printf(" %u", r); printf("\n"); } return 0; }
  if (what == "pair") {   // <device> <first> <n> <recorder> : the tones 0..n-1 on its outputs first..; which come out clean?
    const char* dev = argv[2]; const unsigned first = atoi(argv[3]), n = atoi(argv[4]); const char* loop = argv[5]; const unsigned rf = argc > 6 ? atoi(argv[6]) : 0; Tones T; T.n = n; Rec R; RtAudio::DeviceInfo i; { RtAudio a(RtAudio::MACOSX_CORE, err); find(a, loop, i); } R.n = argc > 7 ? atoi(argv[7]) : std::min(16u, i.inputChannels); R.v.resize(R.n); R.max = kRate * 3 / 2;
    { Stream out(dev, first, n, nullptr, 0, 0, play, &T); sleepMs(500); Stream in(nullptr, 0, 0, loop, rf, R.n, record, &R); sleepMs(2000); }
    printf("   %s, outputs %u-%u, heard on %s from %u:", dev, first + 1, first + n, loop, rf + 1); for (unsigned c = 0; c < R.n; ++c) { int t; double l, r; judge(R.v[c], t, l, r); if (t < 0) printf(" [%u -]", c + 1); else printf(" [%u tone %d %.1f dB, rest %.0f]", c + 1, t, l, r); } printf("  (%zu frames)\n", R.v.empty() ? 0 : R.v[0].size()); return 0; }
  if (what == "two" || what == "base") {   // base: the tone goes to the out device directly   // <in device> <out device> <seconds>: the first two inputs to the first two outputs; a tone goes in, the jumps of what comes out are counted
    const char* in = argv[2]; const char* out = argv[3]; const int sec = atoi(argv[4]); Tones T; T.n = 2; Rec R; R.n = 2; R.v.resize(2); R.max = (size_t)kRate * sec;
    { Stream src(what == "base" ? out : in, 0, 2, nullptr, 0, 0, play, &T); sleepMs(300); std::unique_ptr<Stream> app; if (what == "two") app.reset(new Stream(out, 0, 2, in, 0, 2, through, nullptr)); sleepMs(500); Stream rec(nullptr, 0, 0, out, 0, 2, record, &R); sleepMs(sec * 1000 + 500); }
    const double k = 2 * std::cos(2 * M_PI * 300 / kRate); size_t jumps = 0, last = 0; double peak = 0; const auto& v = R.v[0]; for (size_t s = 2; s < v.size(); ++s) { peak = std::max(peak, (double)std::fabs(v[s])); if (std::fabs(v[s] - k * v[s - 1] + v[s - 2]) > 1e-3) { if (!last || s - last > 64) ++jumps; last = s; } }
    printf("   %s in %s, out %s, %s frames: %zu jumps in %.1f s, peak %.3f; calls %d, the same block again %d, late > 1.5 blocks %d, > 2.5 blocks %d, worst %.1f blocks\n", what.c_str(), in, out, getenv("FRAMES") ? getenv("FRAMES") : "128", jumps, v.size() / (double)kRate, peak, gCalls, gSame, gLate[0], gLate[1], gMax); return 0; }
  return 1;
}
