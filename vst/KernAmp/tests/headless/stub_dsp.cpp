// stands in for the DSP: it only remembers what it was sent (shadow of every parameter and profile), and costs no time
#include "KemperCore.h"
#include "stub_dsp.h"
#include <random>
std::map<const KemperCore*, Shadow> g_shadow;
std::mutex g_shadowMx;
// the DSP's side of PROFILER mode: what it reports, and what it changes by itself
static std::mt19937 g_rnd(7);
static int R(int n) { return (int)(g_rnd() % (unsigned)n); }
void stubSeed(unsigned n) { g_rnd.seed(n); }
struct Prof {
  int on = 0;
  size_t at = 0, answer = 0;
  int status = 0;
};
static std::map<const Shadow*, Prof> g_prof;
static void tell(Shadow& s, int id, int v) {
  for (int b : {0xF4, 0x0B, 0, id >> 7, id & 127, v >> 7, v & 127, 0xF7}) s.toArm.push_back((uint8_t)b);
}
static void own(Shadow& s, int id, int v) {
  s.v[id] = v;
  s.hist[id].push_back("own " + std::to_string(v) + " @" + std::to_string(s.frames));
  tell(s, id, v);
}
static void start(Shadow& s) {
  for (int id = 1281; id <= 1303; ++id)
    if (id != 1300 && id != 1287) own(s, id, R(4) ? 8192 : R(16384));
  own(s, 1287, 0);
  for (int id = 1410; id <= 1416; ++id) own(s, id, id == 1410 ? 1 : 8192);
  own(s, 1536, 1);
  own(s, 1538, 1);
  for (int id = 1539; id <= 1550; ++id) own(s, id, 8192);
  tell(s, 16067, 1);
}
static void burst(Shadow& s) {
  tell(s, 16097, 5);
  for (int b : {0x11, 0x21, 0x31, 0x41}) {
    std::vector<uint8_t> d(524);
    d[0] = 3;
    for (size_t i = 1; i < d.size(); ++i) d[i] = (uint8_t)R(128);
    s.blob[b] = d;
    for (int x : {0xF4, 7, 0, b, 524 >> 7, 524 & 127}) s.toArm.push_back((uint8_t)x);
    s.toArm.insert(s.toArm.end(), d.begin(), d.end());
    s.toArm.push_back(0xF7);
  }
  tell(s, 16097, 0);
}
static void result(Shadow& s) {
  for (int id : {1284, 1286, 1293, 1294, 1297}) own(s, id, R(16384));
  const int clean = R(16384);
  own(s, 1285, clean);
  s.v[1285] = clean / 2;
  if (R(4) == 0) {
    own(s, 1536, 0);
    own(s, 1538, 0);
  }
}
static void single(Shadow& s, int id, int v) {
  Prof& p = g_prof[&s];
  if (id == 16067 && v == 1) {
    p.on = 1;
    p.at = s.frames + 1000 + (size_t)R(30000);
    start(s);
  } else if (id == 16067) {
    if (p.on == 1) {
      own(s, 1284, 4915);
      own(s, 1285, 8192);
    }
    p.on = 0;
    tell(s, 16067, 0);
  } else if (id == 16068 && v == 1)
    p.on = 2;
  else if (id == 16068) {
    if (p.on != 2) {
      ++s.other[16068];
    } else {
      result(s);
      burst(s);
    }
    p.on = 0;
  } else if (id == 16000 && v == 0) {
    if (p.on == 1) ++s.other[9001];  // a frame while measuring; while refining it is harmless (tried with the real DSP)
    p.answer = s.frames + 600;
  }
}
static void tick(Shadow& s) {
  Prof& p = g_prof[&s];
  if (p.answer && s.frames >= p.answer) {
    p.answer = 0;
    tell(s, 16097, 0);
  }
  if (p.on == 1 && s.frames >= p.at) {
    p.on = 0;
    static const int st[] = {0, 0, 0, 7, 8, 6, 2, 3};
    const int code = st[R(8)];
    if (code != 2 && code != 3) result(s);
    tell(s, 16067, code);
    if (code != 2 && code != 3) burst(s);
  }
}
static void take(Shadow& s, const uint8_t* b, size_t n) {
  for (size_t i = 0; i < n;) {
    if (b[i] != 0xF4 && b[i] != 0xF0) {
      ++i;
      continue;
    }
    size_t e = i + 1;
    while (e < n && b[e] != 0xF7) ++e;
    if (e >= n) {
      s.bad++;
      break;
    }
    int func;
    size_t o;
    if (b[i] == 0xF4) {
      func = b[i + 1];
      o = i + 2;
    } else {
      func = b[i + 6];
      o = i + 7;
    }
    const uint8_t* p = b + o;
    const size_t m = e - o;
    if (func == 0x0B && m == 5) {
      const int id = p[1] * 128 + p[2], v = p[3] * 128 + p[4];
      s.v[id] = v;
      s.hist[id].push_back("single " + std::to_string(v) + " @" + std::to_string(s.frames));
      s.n++;
      if (id == 16000) s.frame = v;
      single(s, id, v);
    } else if (func == 6 && m >= 5) {
      const int id = p[1] * 128 + p[2], c = p[3] * 128 + p[4];
      for (int k = 0; k < c && 5 + 2 * (size_t)k + 1 < m; ++k) {
        s.v[id + k] = p[5 + 2 * k] * 128 + p[6 + 2 * k];
        s.hist[id + k].push_back("rig " + std::to_string(s.v[id + k]) + " @" + std::to_string(s.frames));
      }
    } else if ((func & 0xF) == 7 || func == 1)
      s.blob[p[1]] = std::vector<uint8_t>(p + 4, p + m);
    else {
      s.other[func]++;
    }
    i = e + 1;
  }
}
struct KemperCore::Impl {};
KemperCore::KemperCore(const KemperCoreConfig&) {
  std::lock_guard<std::mutex> l(g_shadowMx);
  g_shadow[this] = {};
}
KemperCore::~KemperCore() {
  std::lock_guard<std::mutex> l(g_shadowMx);
  g_prof.erase(&g_shadow.at(this));
  g_shadow.erase(this);
}
Shadow shadowOf(const KemperCore* c) {
  std::lock_guard<std::mutex> l(g_shadowMx);
  return g_shadow.at(c);
}
static Shadow& S(const KemperCore* c) {
  std::lock_guard<std::mutex> l(g_shadowMx);
  return g_shadow.at(c);
}
bool KemperCore::boot() { return true; }
void KemperCore::loadRig(const uint8_t* d, size_t n) { take(S(this), d, n); }
void KemperCore::sendSysEx(const uint8_t* d, size_t n) { take(S(this), d, n); }
bool KemperCore::isRigLoading() const { return false; }
size_t KemperCore::rigLoadedFrame() const { return 0; }
size_t KemperCore::frameCount() const { return S(this).frames; }
uint64_t KemperCore::spinSkipCount() const { return 0; }
void KemperCore::renderBlock(const int32_t*, int32_t* l, int32_t* r, size_t n) {
  for (size_t i = 0; i < n; ++i) l[i] = r[i] = 0;
  Shadow& s = S(this);
  s.frames += n;
  tick(s);
}
uint64_t KemperCore::lookaheadMismatches() const { return 0; }
void KemperCore::setOutputLookahead(size_t) {}
size_t KemperCore::outputLookahead() const { return 0; }
uint64_t KemperCore::instructionCounter() const { return 0; }
KemperCore::Registers KemperCore::getRegisters() const { return {}; }
void KemperCore::setProfilingIo(const int32_t*, int32_t*) {}
void KemperCore::setOutputSlots(uint32_t, uint32_t) {}
size_t KemperCore::readDspToArm(uint8_t* out, size_t max) {
  Shadow& s = S(this);
  const size_t n = std::min(max, s.toArm.size());
  std::copy_n(s.toArm.begin(), n, out);
  s.toArm.erase(s.toArm.begin(), s.toArm.begin() + (long)n);
  return n;
}
void KemperCore::setJackCapture(int32_t*) {}
