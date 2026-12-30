// Random use of the whole plug-in: knobs, keys, MIDI, host parameters, tempo, slots, profiling. After every step: what the DSP
// was sent = what the panel shows. From time to time: the project saved and opened again = the same; STORE and back = the same.
// Environment: FIRST (first seed), SEEDS (how many), LIMIT (seconds), LEN (steps per seed), STEPS=1 (print every step), ALL=1
// (print the whole history of an error), SKIP (words: morph mode tuner lock undo host switch rewarm project store).
#include "host.h"
int main(int, char** a) {
  const std::string dir = useArgs(a);
  const int first = getenv("FIRST") ? atoi(getenv("FIRST")) : 1, seeds = getenv("SEEDS") ? atoi(getenv("SEEDS")) : 1000;
  const double limit = getenv("LIMIT") ? atof(getenv("LIMIT")) : 50;
  struct timespec t0;
  syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t0);
  auto spent = [&] {
    struct timespec t;
    syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t);
    return double(t.tv_sec - t0.tv_sec) + (t.tv_nsec - t0.tv_nsec) * 1e-9;
  };
  long steps = 0, saves = 0, stores = 0;
  int rounds = 0;
  std::string skip = getenv("SKIP") ? getenv("SKIP") : "";
  auto off = [&](const char* k) { return skip.find(k) != std::string::npos; };
  for (g_seed = first; g_seed < first + seeds && spent() < limit; ++g_seed) {
    ++rounds;
    g_log.clear();
    static int lastBad = 0;
    {
      std::error_code ec;
      const fs::path w = fs::path(dir).parent_path().parent_path(), sn = w / "snap";
      if (g_bad > lastBad) {
        fs::create_directories(w / "keep");
        fs::rename(sn, w / "keep" / std::to_string(g_seed - 1), ec);
        lastBad = g_bad;
      }
      if (getenv("SNAP")) {
        fs::remove_all(sn, ec);
        fs::create_directories(sn);
        for (const char* d : {"rigs", "home"}) fs::copy(w / d, sn / d, fs::copy_options::recursive, ec);
      }
    }
    std::mt19937 rnd((unsigned)g_seed);
    stubSeed((unsigned)g_seed);
    auto R = [&](int n) { return (int)(rnd() % (unsigned)n); };
    Host h;
    h.start();
    h.settle();
    compare(h, "at the start");
    const auto rigs = h.e.BrowseList();
    static const B mods[] = {B::StompA, B::StompB, B::StompC, B::StompD, B::X,     B::Mod,    B::Delay, B::Reverb,
                             B::Amp,    B::Cab,    B::Eq,     B::Rig,    B::Input, B::Output, B::System};
    const int nMods = 15;
    const int len = getenv("LEN") ? atoi(getenv("LEN")) : 40;
    for (int k = 0; k < len && spent() < limit + 8; ++k) {
      ++steps;
      std::string did;
      const int badBefore = g_bad;
      auto open = [&](int m) {
        if (h.e.Mode() != 2 && h.e.Mode() != 3) return;
        if (h.pm.OpenModule() != ModuleOfButton(mods[m])) h.e.HandleButton(mods[m]);
        h.p.OnIdle();
      };
      if (!h.e.m_prof.before) g_touched = false;
      const int w = R(30);
      if (h.e.m_prof.before && (w == 1 || w == 25 || w == 19)) g_touched = true;
      static long nProf = 0, nNew = 0, nAbort = 0, nFail = 0, nRef = 0;
      if (getenv("PRINT") && k == 0)
        printf("  %ld measured: %ld new, %ld stopped, %ld failed, %ld refined\n", nProf, nNew, nAbort, nFail, nRef);
      if (w == 0) {
        const int c = std::vector<int>{1, 4, 7, 11}[R(4)], v = R(3) ? R(128) : R(2) * 127;
        if (c == 11 && off("morph")) continue;
        h.cc(c, v);
        did = "CC " + std::to_string(c) + "=" + std::to_string(v);
      } else if (w == 1) {
        static const int cs[] = {10, 16, 17, 18, 19, 20, 22, 24, 26, 27, 28, 29, 33,
                                 34, 35, 68, 69, 70, 71, 72, 73, 75, 76, 77, 78};
        const int c = cs[R(25)], v = R(2) ? 127 : R(2) ? 0 : R(128);
        h.cc(c, v);
        did = "CC " + std::to_string(c) + "=" + std::to_string(v);
        if (c >= 75 && c <= 78 && R(2)) {
          later(R(2) ? 50 : 1500);
          h.cc(c, 0);
          did += ",0";
        }
      } else if (w == 2) {
        static const int cs[] = {47, 48, 49, 50, 51, 52, 53, 54};
        const int c = cs[R(8)], v = c == 47 ? R(8) : R(2);
        h.cc(c, v);
        if (v && R(2)) h.cc(c, 0);
        did = "CC " + std::to_string(c) + "=" + std::to_string(v);
      } else if (w == 3) {
        const int n = R(4) ? R(40) : R(128);
        if (R(4) == 0) h.cc(32, R(6));
        h.pc(n);
        did = "PC " + std::to_string(n);
      } else if (w == 4 && !off("mode")) {
        const int m = R(5);
        if (R(2)) h.settle();
        h.p.SetMode(m);
        did = "mode " + std::to_string(m);
      } else if (w == 5 && !off("tuner")) {
        const int v = R(2) * 127;
        h.cc(31, v);
        did = "CC 31=" + std::to_string(v);
      } else if (w == 6) {
        h.p.SetMode(R(3) ? 3 : 2);
        did = "mode back";
      } else if (w == 7) {
        if (h.e.m_prof.before) continue;
        const int i = R(8);
        const double v = i == 7 ? R(2) : R(1001) / 1000.0;
        h.p.GetParam(i)->SetNormalized(v);
        did = "host param " + std::to_string(i) + "=" + std::to_string(v);
      } else if (w == 8) {
        static const K ks[] = {K::Gain,          K::Volume,   K::NoiseGate,  K::MasterVolume,
                               K::DelayFeedback, K::DelayMix, K::ReverbTime, K::ReverbMix};
        const int i = R(8);
        if (R(5) == 0)
          h.p.KnobReset(ks[i]);
        else
          for (int j = 0, t = 1 + R(3); j < t; ++j) h.p.KnobMoved(ks[i], (R(2) ? 1 : -1) * 0.1);
        did = "knob " + std::to_string((int)ks[i]);
      } else if (w == 9 || w == 10) {
        const int m = R(nMods), i = R(4), pg = R(4);
        open(m);
        for (int j = 0; j < pg; ++j) h.key(B::PageRight);
        if (R(6) == 0)
          h.p.KnobReset((K)((int)K::Soft1 + i));
        else
          for (int j = 0, t = 1 + R(4); j < t; ++j) h.p.KnobMoved((K)((int)K::Soft1 + i), (R(2) ? 1 : -1) * 0.13);
        did = "module " + std::to_string(m) + " page+" + std::to_string(pg) + " soft knob " + std::to_string(i + 1);
      } else if (w == 11) {
        const int m = R(nMods), i = R(4), pg = R(4);
        open(m);
        for (int j = 0; j < pg; ++j) h.key(B::PageRight);
        h.key((B)((int)B::Soft1 + i));
        did = "module " + std::to_string(m) + " page+" + std::to_string(pg) + " soft key " + std::to_string(i + 1);
        h.settle();
        if (h.e.m_dlg != RackEngine::Dlg::None) h.key(B::Exit);
      } else if (w == 12) {
        const int m = R(10);
        open(m);
        for (int j = 0, t = 2 + R(20); j < t; ++j) h.p.KnobMoved(K::Browse, R(8) ? 1 : -1);
        h.settle();
        did = "module " + std::to_string(m) + " preset";
        if (R(3)) h.key(B::Exit);
      } else if (w == 13) {
        const int m = R(8);
        open(m);
        for (int j = 0, t = 2 + R(9); j < t; ++j) h.p.KnobMoved(K::Type, 1);
        did = "module " + std::to_string(m) + " type";
        h.settle();
        if (R(2)) h.key(B::Soft2);
        if (R(3)) h.key(B::Exit);
      } else if (w == 14) {
        const int m = R(10), q = m < 8 ? R(8) : m;
        open(m);
        h.key(B::Copy);
        open(q);
        h.key(B::Paste);
        did = "copy " + std::to_string(m) + " to " + std::to_string(q);
      } else if (w == 15 && !off("lock")) {
        const int m = R(nMods - 1);
        h.key(B::Lock);
        h.key(mods[m]);
        h.key(B::Lock);
        did = "lock " + std::to_string(m);
      } else if (w == 16) {
        static const B bs[] = {B::Stomps, B::Stack,   B::Effects, B::Quick,    B::Tap,       B::RigLeft, B::RigRight,
                               B::RigUp,  B::RigDown, B::OnOff,   B::PageLeft, B::PageRight, B::Exit};
        const int i = R(13);
        h.key(bs[i], bs[i] == B::Stack && R(2) ? 700 : 30);
        did = "key " + std::to_string((int)bs[i]);
      } else if (w == 17 && !off("undo")) {
        const B b = R(3) ? B::Undo : B::Redo;
        for (int j = 0, t = 1 + R(4); j < t; ++j) {
          h.key(b);
          if (R(2)) h.settle();
        }
        did = b == B::Undo ? "UNDO" : "REDO";
      } else if (w == 18) {
        const int m = R(10);
        h.key(mods[m]);
        did = "click " + std::to_string(m);
      } else if (w == 19 && !off("host")) {
        h.bpm = R(2) ? 0 : 60 + R(120);
        did = "host tempo " + std::to_string((int)h.bpm);
        h.block();
        h.p.OnIdle();
      } else if (w == 20 && !off("switch") && R(2)) {
        const bool prof = h.e.m_prof.before != nullptr;
        if (!prof) h.e.SetMorphPosition(0);
        h.settle();
        auto was = sound(h);
        const std::string path = h.e.Settings().rigPath;
        const int mode = h.e.Mode();
        const bool E = h.pm.Edited(), u = h.e.m_prof.unstored;
        const auto names = h.e.m_stringEdits;
        h.p.RequestRewarm();
        h.settle();
        did = "engine made again";
        if (path != h.e.Settings().rigPath || mode != h.e.Mode())
          bad("made again: another place",
              path + " " + std::to_string(mode) + " -> " + h.e.Settings().rigPath + " " + std::to_string(h.e.Mode()),
              "again place");
        if (!prof) {
          std::string f1;
          const std::string d = diff(was, sound(h), h.e.Firmware(), f1);
          if (!d.empty()) bad("made again: another sound", d, "again sound " + f1);
          if ((!u && E != h.pm.Edited()) || u != h.e.m_prof.unstored || names != h.e.m_stringEdits)
            bad("made again: E / names",
                std::to_string(E) + std::to_string(h.pm.Edited()) + std::to_string(u) + std::to_string(h.e.m_prof.unstored),
                "again E");
        }
      } else if (w == 20 && !off("rewarm")) {
        h.settle();
        h.stop();
        if (R(2)) {
          h.p.KnobMoved(K::DelayMix, 0.1);
          h.p.OnIdle();
        }
        h.start();
        did = "stop / start";
      } else if (w == 21) {
        const int m = R(12);
        open(m);
        const int n = h.pm.SoftKnobNrpn(R(4));
        if (n >= 0) {
          h.e.EditMorphTarget(n, (R(2) ? 1 : -1) * 0.2);
          h.p.OnIdle();
        }
        did = "morph value " + std::to_string(n);
      } else if (w == 22) {
        const int f = R(10), t = R(10);
        if (f != t && !h.e.m_prof.before && (f < 8) == (t < 8))
          h.e.MoveEffect(ModuleOfButton(mods[f]), ModuleOfButton(mods[t]), R(2));
        did = "move effect " + std::to_string(f) + " " + std::to_string(t);
      } else if (w == 23 && h.e.Performances().size()) {
        const int p = R(8), s = R(5);
        h.e.SelectPerformance(p, s);
        did = "slot " + std::to_string(p) + "/" + std::to_string(s);
      } else if (w == 24) {
        const int i = R((int)rigs.size());
        if (h.e.Mode() == 3) h.p.SetMode(2);
        h.e.SelectRig(rigs[(size_t)i]);
        did = "rig " + std::to_string(i);
      } else if (w == 25) {
        const int x = R(4);
        if (x == 0) {
          h.cc(80, 127);
          did = "CC 80=127";
          if (R(2)) {
            later(R(3000));
            h.p.OnIdle();
            h.cc(80, 0);
            did += ",0";
          }
        } else if (x == 1 && R(2)) {
          h.p.mConfig.tapTuner = R(3) ? "1.5" : "0";
          h.cc(30, 127);
          later(2000);
          h.p.OnIdle();
          if (R(4)) h.cc(30, 0);
          if (R(2)) {
            later(500);
            h.cc(30, 127);
            h.cc(30, 0);
          }
          did = "TAP held";
        } else if (x == 1) {
          h.cc(30, 1);
          h.cc(30, 0);
          later(400);
          h.cc(30, 1);
          h.cc(30, 0);
          did = "TAP";
        } else if (x == 2) {
          h.p.KnobMoved(K::Browse, 1);
          h.p.KnobMoved(K::Browse, 1);
          h.settle();
          did = "BROWSE";
        } else {
          h.key(mods[R(8)], 700);
          did = "hold module";
        }
      } else if (w >= 26) {
        using P = RackEngine::ProfPhase;
        if (h.e.Mode() != 4) {
          h.p.SetMode(4);
          if (R(2)) h.settle();
        }
        const bool before = h.e.ProfilingPhase() == P::Measuring;
        if (!before) {
          h.settle();
          h.key(B::Soft3);
        }
        did = "profile";
        ++nProf;
        const int what = R(6);
        if (what == 0) {
          if (R(2)) h.settle();
          h.key(B::Soft3);
          did += " abort";
          ++nAbort;
        } else if (what > 2) {
          if (R(3) == 0) {
            h.block();
            h.cc(11, R(128));
            did += " pedal";
          }
          for (int j = 0; j < 60 && h.e.m_prof.before; ++j) h.settle();
          did += " " + std::to_string((int)h.e.ProfilingPhase());
          if (h.e.ProfilingPhase() == P::Failed) ++nFail;
          if (h.e.ProfilingPhase() == P::Done) {
            ++nNew;
            if (R(3) == 0) {
              h.key(B::Soft4);
              for (int j = 0; j < R(4); ++j) h.settle();
              if (R(4)) h.key(B::Soft4);
              did += " refined";
              ++nRef;
            }
          }
          if (R(3)) {
            h.p.SetMode(R(3) ? 2 : 3);
            did += " mode " + std::to_string(h.e.Mode());
            if (h.e.m_prof.unstored && h.e.CanStore() && R(2)) {
              h.settle();
              std::string wr;
              h.e.SetMorphPosition(0);
              h.settle();
              const std::string was = h.e.Settings().rigPath;
              if (h.e.m_prof.unstored && h.e.CanStore() && (!h.e.StoreRig(false, &wr) || wr == was))
                bad("a new profile is not stored as a rig of its own", wr, "own");
              h.settle();
              compare(h, "a new profile stored");
              h.stop();
              h.start();
              h.settle();
              compare(h, "a new profile stored, then stop / start");
              did += " stored";
            }
          }
        }
      }
      if (did.empty()) continue;
      g_log.push_back(did + (h.active && h.e.m_core && h.e.GetStatus() == RackEngine::kReady
                                 ? " @" + std::to_string(shadowOf(h.e.m_core.get()).frames)
                                 : ""));
      if (getenv("STEPS")) {
        printf("  %s\n", did.c_str());
      }
      const bool wait = R(3) != 0;
      if (!wait) {
        h.p.OnIdle();
        h.block();
        continue;
      }  // the next one comes before this one is through
      h.settle();
      compare(h, "after a step");
      if (getenv("STEPS"))
        printf("      %s mode %d perf %d/%d %s\n", h.e.Settings().rigPath.c_str(), h.e.Mode(), h.e.m_perfIndex, h.e.m_perfSlot,
               h.pm.Edited() ? "E" : "");
      if (g_bad > badBefore && !getenv("GOON")) break;
      if (R(8) == 0 && !off("project")) {  // the project
        ++saves;
        h.e.SetMorphPosition(0);
        h.settle();
        IByteChunk c;
        h.p.SerializeState(c);
        Host g;
        g.p.UnserializeState(c, 0);
        g.start();
        g.settle();
        compare(g, "project opened");
        std::string f1;
        const bool was = h.e.m_prof.before != nullptr;
        if (was) {
          if (h.e.ProfilingPhase() == RackEngine::ProfPhase::Measuring) h.key(B::Soft3);
          h.settle();
          if (g_touched || h.e.m_prof.unstored || h.e.m_prof.before) {
            h.settle();
            continue;
          }
        }
        auto sa = sound(h), sb = sound(g);
        play(h, sa);
        play(h, sb);
        const std::string d = diff(sa, sb, h.e.Firmware(), f1);
        if (!d.empty()) {
          bad("the project comes back different", d, "project " + f1);
          if (getenv("DBG")) {
            printf("   phase %d before %d unstored %d values %zu blobs %zu mode %d edited(1289)=%d 1536=%d\n",
                   (int)h.e.m_prof.phase, h.e.m_prof.before != nullptr, h.e.m_prof.unstored, h.e.m_prof.values.size(),
                   h.e.m_prof.blobs.size(), h.e.Mode(), h.pm.m_edited.count(1289) ? h.pm.m_edited[1289] : -9,
                   h.pm.m_edited.count(1536) ? h.pm.m_edited[1536] : -9);
          }
        }
        const bool pa = h.e.Mode() == 3;
        if (h.e.Mode() >= 2 && h.e.Mode() < 4) {
          if ((g.e.Mode() == 3) != pa || (pa && (g.e.m_perfIndex != h.e.m_perfIndex || g.e.m_perfSlot != h.e.m_perfSlot)))
            bad("the project comes back in another place",
                std::to_string(h.e.Mode()) + " " + std::to_string(h.e.m_perfIndex) + "/" + std::to_string(h.e.m_perfSlot) +
                    " -> " + std::to_string(g.e.Mode()) + " " + std::to_string(g.e.m_perfIndex) + "/" +
                    std::to_string(g.e.m_perfSlot),
                "place");
          if (!h.e.m_prof.before && g.e.RigName() != h.e.RigName())
            bad("another rig name", h.e.RigName() + " -> " + g.e.RigName(), "name");
          if (h.e.m_stringEdits.empty() && g.pm.Edited() != h.pm.Edited())
            bad(
                std::string("E ") + (h.pm.Edited() ? "lost" : "gained") + " in the project",
                [&] {
                  std::string o;
                  for (auto* x : {&h, &g}) {
                    o += " | mod " + std::to_string(x->pm.m_modified) + " " + x->e.Settings().rigPath;
                    o += " III " + std::to_string(x->pm.Value(21056, -9)) + "," + std::to_string(x->pm.Value(21059, -9)) +
                         " IIII " + std::to_string(x->pm.Value(21088, -9)) + "," + std::to_string(x->pm.Value(21091, -9));
                    for (int b = 0; b < 2; ++b)
                      for (auto& l : x->e.m_lock[b]) o += " L" + std::to_string(b) + "." + std::to_string((int)l.first);
                    o += " locked " + std::to_string(x->pm.m_lockedNrpns.size());
                    for (auto& kv : x->pm.m_edited)
                      if (!x->pm.m_lockedNrpns.count(kv.first & ((1 << 20) - 1)))
                        o += " " + std::to_string(kv.first) + "=" + std::to_string(kv.second) + "/" +
                             std::to_string(x->pm.LoadedValue(kv.first & ((1 << 20) - 1), -7));
                  }
                  return o;
                }(),
                h.pm.Edited() ? "E lost" : "E gained");
        }
        const Shadow x = shadowOf(h.e.m_core.get()), y = shadowOf(g.e.m_core.get());
        std::string f2;
        std::map<int, int> va, vb;
        for (auto& kv : x.v)
          if (kv.first < 16000 || setting(kv.first)) va[kv.first] = kv.second;
        for (auto& kv : y.v)
          if (kv.first < 16000 || setting(kv.first)) vb[kv.first] = kv.second;
        for (int n : {1, 4, 7, 512, 514, 1300}) {
          va.erase(n);
          vb.erase(n);
        }
        play(h, va);
        play(h, vb);
        for (int f : kFixedFx) {
          va.erase(f);
          vb.erase(f);
        }
        if (h.bpm == 0 && !h.e.m_prof.before) {
          const std::string dd = diff(va, vb, h.e.Firmware(), f2);
          if (!dd.empty()) bad("the DSP gets something else from the project", dd, "project dsp " + f2);
        }
      }
      if (R(9) == 0 && !off("store") && (h.e.CanStore() || h.e.CanStoreSlot()) &&
          (h.e.Mode() == 2 || h.e.Mode() == 3)) {  // STORE, away, and back
        ++stores;
        h.cc(48, 0);
        h.cc(49, 0);
        h.e.SetMorphPosition(0);
        h.settle();
        auto was = sound(h);
        std::string wr;
        const bool ok = h.e.CanStoreSlot() ? h.e.StoreSlot(&wr) : h.e.StoreRig(false, &wr);
        if (!ok) {
          bad("STORE failed", h.e.m_error, "store failed");
          continue;
        }
        h.settle();
        if (h.pm.Edited()) bad("still E after STORE", "", "E after store");
        {
          std::string f1;
          const std::string d = diff(was, sound(h), h.e.Firmware(), f1);
          if (!d.empty()) bad("STORE changes the rig", d, "store changes " + f1);
        }
        compare(h, "after STORE");
        if (R(2)) {
          h.stop();
          h.start();
          h.settle();
          compare(h, "STORE, then stop / start");
        }
        const std::string path = h.e.Settings().rigPath;
        const int pi = h.e.m_perfIndex, ps = h.e.m_perfSlot;
        if (h.e.Mode() == 3) {
          h.e.SelectPerformance((pi + 1) % 8, 0);
          h.settle();
          h.e.SelectPerformance(pi, ps);
        } else {
          h.e.SelectRig(rigs[0] == path ? rigs[1] : rigs[0]);
          h.settle();
          h.e.SelectRig(path);
        }
        h.settle();
        g_log.push_back("STORE and back");
        std::string f1;
        bool locks = !h.e.m_lock[0].empty() || !h.e.m_lock[1].empty();
        auto sn = sound(h);
        play(h, sn);
        play(h, was);
        const std::string d = diff(was, sn, h.e.Firmware(), f1);
        if (!d.empty()) bad("the stored rig comes back different", d, "stored " + f1);
        if (h.pm.Edited()) bad("E on a stored rig", "", "E on stored");
        (void)locks;
        compare(h, "stored rig loaded");
      }
      if (g_bad > badBefore && !getenv("GOON")) break;
    }
  }
  printf("%d rounds, %ld steps, %ld projects, %ld stores, %d bad, %.0f s\n", rounds, steps, saves, stores, g_bad, spent());
  for (auto& kv : g_seen) printf("   %5d  %s\n", kv.second, kv.first.c_str());
  fflush(stdout);
  _Exit(g_bad != 0);
}
