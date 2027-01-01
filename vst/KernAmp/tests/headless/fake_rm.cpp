// A pretend Rig Manager (iPad) on TCP port 5727 against the whole plug-in with RM Link on: effects on / off, the Morph and Morph
// values, both ways.
#include "host.h"
#include "net/RmLink.h"
#include "net/RmCbor.h"
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
using namespace kernamp::rmnet;
static int nOk = 0, nBad = 0;
static void ck(bool ok, const std::string& w) {
  printf("%s %s\n", ok ? "  ok  " : "**FAIL", w.c_str());
  ok ? ++nOk : ++nBad;
}
static int fd = -1;
static std::vector<uint8_t> in;
static std::vector<std::string> got;
static bool gate = false;
static void rx() {
  uint8_t b[65536];
  for (;;) {
    ssize_t n = recv(fd, b, sizeof b, MSG_DONTWAIT);
    if (n <= 0) break;
    in.insert(in.end(), b, b + n);
  }
  if (!gate) {
    std::string s(in.begin(), in.end());
    size_t p = s.find("+{774");
    if (p == std::string::npos) return;
    p = s.find("\r\n", p);
    if (p == std::string::npos) return;
    in.erase(in.begin(), in.begin() + p + 2);
    gate = true;
  }
  while (!in.empty()) {
    CborValue v;
    long r = CborDecode(in.data(), in.size(), v);
    if (r <= 0) break;
    got.push_back(v.Dump());
    in.erase(in.begin(), in.begin() + r);
  }
}
static void tx(std::initializer_list<int> v, int tag = 1) {
  CborWriter w;
  w.Tag(tag);
  w.Array(v.size());
  for (int x : v) w.Int(x);
  auto b = w.Take();
  send(fd, b.data(), b.size(), 0);
}
static void run(Host& h, double sec) {
  for (int i = 0; i < sec * 20; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    later(50);
    h.block();
    h.p.OnIdle();
    rx();
  }
  h.settle();
  rx();
}
static std::string since(size_t n, const char* f = "") {
  std::string s;
  int k = 0;
  for (; n < got.size(); ++n)
    if (got[n].find(f) != std::string::npos && ++k < 25) s += got[n].substr(0, 60) + " ";
  return s;
}
int main(int, char** a) {
  const std::string dir = useArgs(a);
  Host h;
  h.start();
  h.settle();
  h.e.SetMode(3);   // linked while in PERFORM: the app still gets the rig folder's lists
  run(h, 1);
  h.p.ToggleRmLink();
  run(h, 1.5);
  fd = socket(AF_INET, SOCK_STREAM, 0);
  sockaddr_in d{};
  d.sin_family = AF_INET;
  d.sin_port = htons(5727);
  d.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  ck(!connect(fd, (sockaddr*)&d, sizeof d), "connected");
  std::string s = "{774CDB9E-74ED-4740-AF09-AC96B3A69A11}\r\n";
  s += std::string(8, '\0');
  send(fd, s.data(), s.size(), 0);
  tx({1, 1}, 3);
  tx({1, 24}, 3);
  run(h, 3);
  tx({-1, 1, 102528, 1});
  run(h, 2);
  printf("%zu messages after the sync\n", got.size());
  {
    const size_t g = got.size();
    tx({1, 1}, 3);
    run(h, .5);
    ck(since(g, "[65, 1, [[") != "", "linked in PERFORM: the rig list is not empty");
    for (int sec : {3, 4, 6}) {   // stomp, amp and cabinet presets
      const size_t at = got.size();
      tx({1, sec}, 3);
      run(h, .5);
      const std::string head = "[65, " + std::to_string(sec) + ", [[";
      std::string id;
      for (size_t n = at; n < got.size() && id.empty(); ++n)
        if (const size_t p = got[n].find(head); p != std::string::npos) id = got[n].substr(p + head.size());
      ck(!id.empty(), "preset list " + std::to_string(sec) + " is not empty");
      const size_t el = got.size();
      tx({3, sec, std::atoi(id.c_str())}, 3);
      run(h, .5);
      ck(since(el, ("[67, " + std::to_string(sec) + ", ").c_str()) != "", "preset of list " + std::to_string(sec) + " is sent");
    }
    h.e.SetMode(2);
    run(h, 1);
  }
  auto& e = h.e;
  auto& m = e.Model();
  const auto& fw = e.Firmware();
  // a rig with something in every slot
  std::string rig;
  int full = 0;
  for (auto& f : fs::directory_iterator(dir))
    if (f.path().extension() == ".kipr") {
      kernamp::KiprRig r;
      std::string er;
      auto b = std::ifstream(f.path(), std::ios::binary);
      std::vector<uint8_t> by((std::istreambuf_iterator<char>(b)), {});
      if (!kernamp::ParseKipr(by, r, er)) continue;
      int n = 0;
      for (int u : {6400, 6528, 6656, 6784, 7168, 7424, 7680, 7808})
        n += r.params.count(u) && !r.params[u].empty() && r.params[u][0];
      if (n > full) {
        full = n;
        rig = f.path().string();
      }
    }
  e.SelectRig(rig, false);
  run(h, 2);
  printf("%s: %d effects\n", rig.c_str(), full);
  for (int n : {6403, 6531, 6659, 6787, 7171, 7427, 7683, 7811, 1283, 1411, 1538}) {
    const auto* f = fw.paramFormat(fw.pathFor(n));
    const int was = m.Value(n, 0);
    size_t g = got.size();
    tx({-1, 1, n, !was});
    run(h, .3);
    const int v = m.Value(n, -1);
    tx({-1, 1, n, !!was});
    run(h, .3);
    ck(v == !was && m.Value(n, -1) == !!was, "from RM " + fw.pathFor(n) + " " + std::to_string(was) + " -> " + std::to_string(v) +
                                                 " -> " + std::to_string(m.Value(n, -1)) +
                                                 (f ? " [" + std::to_string(f->min) + ".." + std::to_string(f->max) + "]" : "") +
                                                 " echo: " + since(g));
    g = got.size();
    m.SetValue(n, !was);
    run(h, .3);
    m.SetValue(n, was);
    run(h, .3);
    ck(since(g).size(), "to RM: " + since(g));
  }
  size_t g = got.size();
  for (int cc : {17, 17, 75, 75}) {
    iplug::IMidiMsg x;
    static int k = 0;
    x.MakeControlChangeMsg((iplug::IMidiMsg::EControlChangeMsg)cc, (++k & 1) ? 1. : 0., 0);
    h.p.ProcessMidiMsg(x);
    run(h, .3);
  }
  printf("CC 17, 75: %s\n", since(g).c_str());
  // the Morph
  m.SetValue(1284, 4000);
  m.SetValue(kernamp::kMorphId + 1284, 12000);
  run(h, .3);
  g = got.size();
  tx({-1, 1, 11, 16383});
  run(h, .3);
  ck(e.MorphPosition() == 16383 && since(g, "119, 16383").size(), "Morph slider in RM: " + std::to_string(e.MorphPosition()) + " echo " + since(g));
  tx({-1, 1, 11, 0});
  run(h, .3);
  ck(e.MorphPosition() == 0, "and back");
  tx({-1, 1, 80, 1});
  run(h, .2);
  tx({-1, 1, 80, 0});
  run(h, 4);
  ck(e.MorphPosition() == 16383, "Morph button in RM: " + std::to_string(e.MorphPosition()));
  tx({-1, 1, 80, 1});
  run(h, .2);
  tx({-1, 1, 80, 0});
  run(h, 4);
  ck(e.MorphPosition() == 0, "again: " + std::to_string(e.MorphPosition()));
  g = got.size();
  e.SetMorphPosition(9000);
  run(h, .3);
  e.SetMorphPosition(0);
  run(h, .3);
  ck(since(g, "119").size(), "Morph here -> RM: " + since(g));
  tx({-1, 1, 1284, 5000, 9000});
  run(h, .3);
  ck(m.Value(1284) == 5000 && m.Value(kernamp::kMorphId + 1284, -1) == 9000,
     "a Morph value set in RM: " + std::to_string(m.Value(1284)) + " / " + std::to_string(m.Value(kernamp::kMorphId + 1284, -1)));
  tx({-1, 1, 1284, 6000});
  run(h, .3);
  ck(m.Value(1284) == 6000 && m.Value(kernamp::kMorphId + 1284, -1) == -1,
     "and taken away: " + std::to_string(m.Value(kernamp::kMorphId + 1284, -1)));
  g = got.size();
  m.SetValue(kernamp::kMorphId + 1284, 12000);
  run(h, .3);
  ck(since(g, "1284, 6000, 12000").size(), "a Morph value set here -> RM: " + since(g));
  g = got.size();
  tx({-1, 1, 102528, 1});
  run(h, .5);
  ck(since(g, "[3, 1280").size(), "edit buffer with Morph values: " + since(g, "[3,"));
  ck(got.back().find("119, 0") != std::string::npos, "the Morph position after it: " + got.back());
  g = got.size();
  tx({-1, 3, 1284, 3000, 4000, 3500, 4000});
  run(h, .3);
  ck(m.Value(1284) == 3000 && m.Value(kernamp::kMorphId + 1284, -1) == 3500 && m.Value(1285) == 4000,
     "dump with Morph values from RM");
  {   // the app drags an effect: a preset in Stomp A's layout as a MIDI file, for another slot, with its lone 0xC0 before it
    std::ifstream f(rig, std::ios::binary);
    std::vector<uint8_t> file((std::istreambuf_iterator<char>(f)), {});
    file[0] = file[14] = 'M';
    const int type = m.Value(6400, 0);   // A's, as in the file
    m.SetValue(6656, 0);   // Stomp C empty, the preset is A's content
    run(h, .3);
    const uint8_t c0 = 0xC0;
    send(fd, &c0, 1, 0);
    CborWriter w;
    w.Tag(2).Array(4).Int(1).Text("").Bytes(file).Text("stomp1to3");
    send(fd, w.Data().data(), w.Data().size(), 0);
    run(h, .5);
    kernamp::KiprRig r;   // the file's values: Stomp A here has been switched about above
    std::string er;
    file[0] = file[14] = 'K';
    int same = 0, v = 0;
    for (int k = 0; k < 8 && kernamp::ParseKipr(file, r, er); ++k) same += r.value(6400 + k, v) && m.Value(6656 + k, -1) == v;
    ck(type && m.Value(6656, -1) == type && same == 8, "an effect dragged in the app: type " + std::to_string(type) + " -> Stomp C " +
                                                         std::to_string(m.Value(6656, -1)) + ", " + std::to_string(same) + "/8 values");
  }
  printf("%d ok, %d failed\n", nOk, nBad);
  return nBad != 0;
}
