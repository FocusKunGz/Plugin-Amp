// The whole plug-in (KernAmp.cpp) without a window, as a host sees it, with a clock the test moves forward (later()). There is no
// DSP: stub_dsp.cpp remembers what it was sent, and compare() checks it against what the panel shows. Built with
// -fno-access-control.
#pragma once
#include "KernAmp.h"
#include "stub_dsp.h"
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <thread>
#include <time.h>
#include <sys/syscall.h>
#include <unistd.h>
static std::atomic<long long> g_jump{0};
extern "C" int clock_gettime(clockid_t c, struct timespec* t) {
  const long r = syscall(SYS_clock_gettime, c, t);
  if (c == CLOCK_MONOTONIC) {
    const long long ns = t->tv_nsec + g_jump.load();
    t->tv_sec += ns / 1000000000;
    t->tv_nsec = ns % 1000000000;
  }
  return (int)r;
}
static void later(int ms) { g_jump += ms * 1000000LL; }
static bool setting(int n) { return n == 16081 || n == 16083 || (n >= 16256 && n < 16384); }
namespace fs = std::filesystem;
using namespace kernamp;
using B = RackButton;
using K = RackKnob;
using M = Module;
void stubSeed(unsigned n);
static int g_bad = 0;
static std::vector<std::string> g_log;
static int g_seed = 0;
static std::map<std::string, int> g_seen;
static void bad(const std::string& what, const std::string& more, const std::string& kind) {
  ++g_bad;
  if (g_seen[kind]++ >= (getenv("MAXK") ? atoi(getenv("MAXK")) : 2)) return;
  printf("**BAD** seed %d step %zu: %s -- %s\n        ", g_seed, g_log.size(), what.c_str(), more.c_str());
  const size_t from = getenv("ALL") ? 0 : g_log.size() > 14 ? g_log.size() - 14 : 0;
  for (size_t i = from; i < g_log.size(); ++i) printf("%s > ", g_log[i].c_str());
  printf("\n");
  fflush(stdout);
}
struct Host {
  std::unique_ptr<KernAmp> up;
  KernAmp& p;
  RackEngine& e;
  PanelModel& pm;
  std::vector<double> in[2], out[2];
  double bpm = 0, ppq = 0;
  bool active = false;
  Host() : up(new KernAmp(InstanceInfo{})), p(*up), e(p.mRack), pm(p.mRack.Model()) {
    for (auto* x : {&in[0], &in[1], &out[0], &out[1]}) x->assign(4096, 0.0);
    p.OnHostIdentified();
  }
  void start() {
    p.rate(44100, 256);
    active = true;
  }
  void stop() {
    p.OnActivate(false);
    active = false;
  }
  void block() {
    double* a[2] = {in[0].data(), in[1].data()};
    double* b[2] = {out[0].data(), out[1].data()};
    p.time(bpm, ppq, false);
    p.block(a, b, 256);
  }
  void settle() {
    for (int i = 0; i < 400; ++i) {
      if (getenv("TR"))
        printf("   settle %d: panel %d param %.0f dsp %d gen %u st %d\n", i, pm.Value(1283),
               p.GetParam(1)->GetNormalized() * 16383, e.m_core ? shadowOf(e.m_core.get()).v[1283] : -9,
               (unsigned)e.EngineGeneration(), (int)e.GetStatus());
      if (active) block();
      later(400);
      p.OnIdle();
      if (active) block();
      if (active && e.GetStatus() == RackEngine::kWarming) {
        std::this_thread::sleep_for(std::chrono::microseconds(300));
        continue;
      }
      if (i > 3 && e.PendingRig().empty() && e.m_unsent.empty() && e.m_head == e.m_tail && !e.m_morphRamp.on) break;
    }
  }
  void cc(int n, int v) {
    IMidiMsg m;
    m.mStatus = 0xB0;
    m.mData1 = (uint8_t)n;
    m.mData2 = (uint8_t)v;
    p.ProcessMidiMsg(m);
    p.OnIdle();
  }
  void pc(int n) {
    IMidiMsg m;
    m.MakeProgramChange(n, 0);
    p.ProcessMidiMsg(m);
    p.OnIdle();
  }
  void key(B b, int hold = 30) {
    p.ButtonPressed(b);
    later(hold);
    p.OnIdle();
    p.ButtonReleased(b);
    p.OnIdle();
  }
};
static std::string nm(const FirmwareUi& fw, int n) {
  return std::to_string(n) + " " + (n >= kMorphId ? "Morph " : "") + fw.pathFor(n >= kMorphId ? n - kMorphId : n);
}
static bool wahSlot(const PanelModel& pm, int n, bool& man) {
  for (int base : {6400, 6528, 6656, 6784, 7168, 7424, 7680, 7808})
    if (IsCappedWahType(pm.Value(base, 0))) {
      if (n == base + 8) {
        man = true;
        return true;
      }
      if (n == base + 10) {
        man = false;
        return true;
      }
    }
  return false;
}
static void compare(Host& h, const char* when) {
  if (!h.active || h.e.GetStatus() != RackEngine::kReady || h.e.m_prof.before ||
      h.e.ProfilingPhase() == RackEngine::ProfPhase::Refining)
    return;
  const Shadow s = shadowOf(h.e.m_core.get());
  const FirmwareUi& fw = h.e.Firmware();
  std::string d;
  int n = 0;
  std::string first;
  auto miss = [&](int id, int want, int got) {
    if (first.empty()) first = nm(fw, id);
    if (++n < 5) d += nm(fw, id) + ": panel " + std::to_string(want) + ", DSP " + std::to_string(got) + "; ";
    const auto hi = s.hist.find(id);
    if (hi != s.hist.end()) {
      d += "[now @" + std::to_string(s.frames) + ":";
      for (size_t i = hi->second.size() > 6 ? hi->second.size() - 6 : 0; i < hi->second.size(); ++i)
        d += " " + hi->second[i] + ",";
      d += "] ";
    }
  };
  const int host = h.e.hostTempoValue(), perf = h.e.perfTempo();
  for (const auto& kv : h.pm.m_values) {
    const int id = kv.first;
    if (id < 8 || id >= 16384 || id == 1300) continue;
    if (id >= 16000 && !setting(id)) continue;
    int want = id >= 16000 ? kv.second : h.pm.ShownValue(id);
    bool man = false;
    if (wahSlot(h.pm, id, man)) want = man ? WahManualToDsp(want) : WahRangeToDsp(h.pm.ShownValue(id - 2), want);
    if (id == 512) want = host >= 0 ? host : perf >= 0 ? perf : want;
    if (id == 514 && host >= 0) want = 1;
    bool arm = false;
    for (int f : kFixedFx) arm |= id == f;
    if (arm) continue;
    const auto it = s.v.find(id);
    if (it == s.v.end()) {
      if (getenv("MISSING")) miss(id, want, -1);
      continue;
    }
    if (it->second != want) miss(id, want, it->second);
  }
  if (n) bad(std::string(when) + ": the DSP has something else (" + std::to_string(n) + ")", d, first);
  if (s.bad || !s.other.empty()) {
    std::string o;
    for (auto& x : s.other) o += " " + std::to_string(x.first) + "x" + std::to_string(x.second);
    if (getenv("HIST"))
      for (int id : {16067, 16068, 16000, 16097}) {
        const auto hi = s.hist.find(id);
        if (hi != s.hist.end()) {
          o += "\n   " + std::to_string(id) + ":";
          for (auto& x : hi->second) o += " " + x + ",";
        }
      }
    bad("message", std::to_string(s.bad) + o, "message");
  }
  if (s.frame) bad("the DSP is left in a frame", "", "frame");
  KiprRig k;
  std::string er;
  if (ParseKipr(h.e.m_rigBytes, k, er))
    for (int b : {0x11, 0x21, 0x31, 0x41})
      if (k.blobs.count(b)) {
        if (h.e.m_prof.blobs.count(b)) k.blobs[b] = h.e.m_prof.blobs[b];
        const auto it = s.blob.find(b);
        if (it == s.blob.end() || it->second != k.blobs[b])
          bad(std::string(when) + ": another profile plays", std::to_string(b), "blob");
      }
  for (int cc : {1, 4, 7})
    if (h.e.Pedal(cc) >= 0 && s.v.count(cc) && s.v.at(cc) != h.e.Pedal(cc))
      bad("pedal " + std::to_string(cc), std::to_string(h.e.Pedal(cc)) + " / " + std::to_string(s.v.at(cc)), "pedal");
  const std::string& path = h.e.Settings().rigPath;
  const int m = h.e.Mode();
  if (m == 3 && !RackEngine::IsPerfPath(path) && h.e.Performances().size()) bad("PERFORM plays " + path, "", "mode3");
  if (m == 2 && RackEngine::IsPerfPath(path)) bad("BROWSER plays " + path, "", "mode2");
  for (int i = 0; i < 8; ++i) {
    static const int nr[] = {1284, 1283, 1286, 1291, 1414, 1295, 513, 1538};
    const double a = h.p.GetParam(i)->GetNormalized() * (nr[i] == 1538 ? 1 : 16383),
                 b = nr[i] == 1538 ? h.pm.Value(nr[i]) != 0 : h.pm.Value(nr[i]);
    if (std::fabs(a - b) > 1.01)
      bad("host parameter " + std::to_string(i), std::to_string(a) + " / panel " + std::to_string(b),
          "param" + std::to_string(i));
  }
}
static std::map<int, int> sound(Host& h) {
  std::map<int, int> r;
  for (const auto& kv : h.pm.m_values)
    if (std::find(std::begin(kFixedFx), std::end(kFixedFx), kv.first) != std::end(kFixedFx))
      continue;
    else if ((kv.first >= 0 && kv.first < 16000 && kv.first != 1300 && kv.first != 512) ||
             (kv.first >= kMorphId && kv.second >= 0 && kv.second != h.pm.Value(kv.first - kMorphId, -1)))
      r[kv.first] = kv.second;
  return r;
}
static void play(Host& h, std::map<int, int>& m) {
  for (auto i = m.begin(); i != m.end();) {
    const std::string p = h.e.Firmware().pathFor(i->first);
    if (p.find("Infinity") != std::string::npos || p.find("Freeze") != std::string::npos ||
        p.find("SpeedSwitch") != std::string::npos)
      i = m.erase(i);
    else
      ++i;
  }
}  // playing controls
[[maybe_unused]] static bool g_touched = false;
static std::string diff(const std::map<int, int>& a, const std::map<int, int>& b, const FirmwareUi& fw, std::string& first) {
  std::string d;
  int n = 0;
  auto add = [&](int k, const std::string& x) {
    if (first.empty()) first = nm(fw, k);
    if (++n < 6) d += nm(fw, k) + x + "; ";
  };
  for (auto& kv : a) {
    auto i = b.find(kv.first);
    if (i == b.end() || i->second != kv.second)
      add(kv.first, " " + std::to_string(kv.second) + " -> " + (i == b.end() ? "-" : std::to_string(i->second)));
  }
  for (auto& kv : b)
    if (!a.count(kv.first)) add(kv.first, " - -> " + std::to_string(kv.second));
  return n ? "(" + std::to_string(n) + ") " + d : "";
}
// arguments of every test: <segDir> <fwDir> <rig>; the rig's folder is the rig folder (returned with a / at the end)
[[maybe_unused]] static std::string useArgs(char** a) {
  setvbuf(stdout, nullptr, _IOLBF, 0);
  kernamp::Config c;
  c.segDir = a[1];
  c.fwDir = a[2];
  c.rigStream = a[3];
  SaveConfig(c);
  const std::string rig = a[3];
  return rig.substr(0, rig.find_last_of('/') + 1);
}
