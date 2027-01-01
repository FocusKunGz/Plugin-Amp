// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Zamphenom and KernAmp contributors. GPLv3 or later (see LICENSE).
#include "RackEngine.h"

#include "KemperCore.h"
#include "MidiAssign.h"
#include "MiniSqlite.h"
#include "PerfBank.h"

#include <algorithm>
#include <cstdlib>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>
#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

namespace kernamp {

namespace {

bool readFile(const std::string& path, std::vector<uint8_t>& out) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return false;
  out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
  return !out.empty();
}

std::vector<uint8_t> kiprTrack(const std::vector<uint8_t>& b);

constexpr int kSlots[] = {6400, 6528, 6656, 6784, 7168, 7424, 7680, 7808};   // A-D, X, MOD, DLY, REV: the slot's first parameter, its type

void encSingle(uint8_t out[8], int id, int value) {   // kwire.py enc_single: func 0x0B WriteSingle
  out[0] = 0xF4; out[1] = 0x0B; out[2] = 0x00;
  out[3] = (uint8_t)((id >> 7) & 0x7F); out[4] = (uint8_t)(id & 0x7F);
  out[5] = (uint8_t)((value >> 7) & 0x7F); out[6] = (uint8_t)(value & 0x7F);
  out[7] = 0xF7;
}

// Values that belong together -- another effect in a slot with its settings, a preset, PASTE, UNDO -- have to reach the DSP as one
// change, between 16000 = 1 and 0 like a rig. One by one the sound is gone for a moment, and some effects keep part of what was
// there before (2026-12-23: the Compressor preset "Hard" 14 dB too quiet, the Studio EQ without its cuts, until the rig was loaded
// again). A slot's type, or three values of one module other than its switch, count as that. Morph does not: many values, all the time.
// Three different ones: a knob dragged in the Rig Manager moves several times between two looks at it, and the DSP mutes for a frame.
template <class List> bool isOneChange(const List& values) {
  std::map<int, std::set<int>> module;
  for (const auto& nv : values) {
    if (nv.first >= 16000) continue;
    for (int type : kSlots) if (nv.first == type) return true;
    if (nv.first % 128 != 3 && module[nv.first / 128].insert(nv.first).second && module[nv.first / 128].size() == 3) return true;
  }
  return false;
}

bool hasRigExtension(const std::string& name) {
  const size_t dot = name.find_last_of('.');
  if (dot == std::string::npos) return false;
  std::string ext = name.substr(dot + 1);
  for (auto& ch : ext) ch = (char)tolower((unsigned char)ch);
  return ext == "kipr" || ext == "krig";
}

std::vector<std::string> listRigFiles(const std::string& dir) {
  std::vector<std::string> out;
#ifdef _WIN32
  WIN32_FIND_DATAA fd;
  HANDLE h = FindFirstFileA((dir + "\\*").c_str(), &fd);
  if (h != INVALID_HANDLE_VALUE) {
    do { if (hasRigExtension(fd.cFileName)) out.push_back(dir + "\\" + fd.cFileName); } while (FindNextFileA(h, &fd));
    FindClose(h);
  }
#else
  if (DIR* d = opendir(dir.c_str())) {
    while (dirent* e = readdir(d))
      if (hasRigExtension(e->d_name)) out.push_back(dir + "/" + e->d_name);
    closedir(d);
  }
#endif
  std::sort(out.begin(), out.end());
  return out;
}

// Rig files in `dir` and all folders below it (not hidden ones, not a rig folder's own Trash / Snapshots / Presets),
// sorted. `depth` stops symlink loops.
void listRigFilesDeep(const std::string& dir, std::vector<std::string>& out, int depth = 0) {
  if (depth > 16) return;
  std::vector<std::string> sub;
  auto skipDir = [](const std::string& n) { return n.empty() || n[0] == '.' || n == "Trash" || n == "Snapshots" || n == "Presets"; };
#ifdef _WIN32
  WIN32_FIND_DATAA fd;
  HANDLE h = FindFirstFileA((dir + "\\*").c_str(), &fd);
  if (h != INVALID_HANDLE_VALUE) {
    do {
      const std::string n = fd.cFileName;
      if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { if (!skipDir(n)) sub.push_back(dir + "\\" + n); }
      else if (hasRigExtension(n)) out.push_back(dir + "\\" + n);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
  }
#else
  if (DIR* d = opendir(dir.c_str())) {
    while (dirent* e = readdir(d)) {
      const std::string n = e->d_name, p = dir + "/" + n;
      struct stat st;
      if (stat(p.c_str(), &st) != 0) continue;
      if (S_ISDIR(st.st_mode)) { if (!skipDir(n)) sub.push_back(p); }
      else if (hasRigExtension(n)) out.push_back(p);
    }
    closedir(d);
  }
#endif
  std::sort(sub.begin(), sub.end());
  for (const auto& s : sub) listRigFilesDeep(s, out, depth + 1);
}

bool writeFile(const std::string& path, const std::vector<uint8_t>& b) {
  const std::string tmp = path + ".tmp";
  {
    std::ofstream o(tmp, std::ios::binary | std::ios::trunc);
    if (!o) return false;
    o.write((const char*)b.data(), (std::streamsize)b.size());
    o.close();   // a full disk shows here
    if (!o) { std::remove(tmp.c_str()); return false; }
  }
#ifdef _WIN32
  std::remove(path.c_str());   // its rename does not replace
#endif
  return std::rename(tmp.c_str(), path.c_str()) == 0;
}

bool fileExists(const std::string& p) { std::ifstream f(p, std::ios::binary); return (bool)f; }

void makeDir(const std::string& p) {
#ifdef _WIN32
  CreateDirectoryA(p.c_str(), nullptr);
#else
  mkdir(p.c_str(), 0755);
#endif
}

std::string timestamp() {   // local "YYYY-MM-DD HH-MM-SS" (file-name safe)
  const std::time_t t = std::time(nullptr);
  std::tm tm{};
#ifdef _WIN32
  localtime_s(&tm, &t);
#else
  localtime_r(&t, &tm);
#endif
  char b[32];
  std::strftime(b, sizeof b, "%Y-%m-%d %H-%M-%S", &tm);
  return b;
}

std::string takenAt(const std::string& path) {   // a snapshot's timestamp: its name ends in it (StoreSnapshot)
  const size_t dot = path.find_last_of('.');
  return dot == std::string::npos || dot < 19 ? std::string() : path.substr(dot - 19, 19);
}

std::string safeName(const std::string& s) {
  std::string o;
  for (char c : s) o += (strchr("/\\:*?\"<>|", c) || (unsigned char)c < 0x20) ? '_' : c;
  while (!o.empty() && (o.back() == ' ' || o.back() == '.')) o.pop_back();
  return o.empty() ? std::string("Rig") : o;
}

std::string lower(std::string s) {
  for (auto& c : s) c = (char)tolower((unsigned char)c);
  return s;
}

// <dir>/<stem><ext>, or <stem> 2, <stem> 3 ... if taken
std::string uniquePath(const std::string& dir, const std::string& stem, const std::string& ext) {
  std::string p = dir + "/" + stem + ext;
  for (int k = 2; fileExists(p) && k < 10000; ++k) p = dir + "/" + stem + " " + std::to_string(k) + ext;
  return p;
}

// The device's own settings among the DSP's parameters: the tuner's mute; volumes, outputs, options (ProfMIDI.xml).
// Not Constant Latency, which queueDsp holds on (projects saved before that have it as 0)
bool isSetting(int n) { return n == 16081 || n == 16083 || (n >= 16256 && n < 16384 && n != 16291); }

std::string toHex(const std::vector<uint8_t>& b) {
  std::string s;
  char t[3];
  for (uint8_t c : b) { snprintf(t, sizeof t, "%02x", c); s += t; }
  return s;
}

std::vector<uint8_t> fromHex(const std::string& s) {
  std::vector<uint8_t> b;
  for (size_t i = 0; i + 1 < s.size(); i += 2) b.push_back((uint8_t)std::strtol(s.substr(i, 2).c_str(), nullptr, 16));
  return b;
}

}  // namespace

RackEngine::RackEngine() {
  m_panel.keyLook = [this](const std::string& what) { return keyLook(what); };
  m_panel.stringEdits = &m_stringEdits;
}

RackEngine::~RackEngine() { storePerfSet(); releaseEngine(); }

// ---- lifecycle ---------------------------------------------------------------------------------

void RackEngine::releaseEngine() {
  m_looperState = -1;   // the loop lives in the DSP's memory: a new engine starts with an empty looper
  m_dspBehind = {};
  m_prof.late = {};
  // Take the engine away from the audio thread BEFORE destroying it: clear the ready flag, ask a running
  // warm-up to stop, and wait for a block that already passed the check to leave (m_inBlock).
  m_ready.store(false, std::memory_order_seq_cst);
  m_abortWarm.store(true, std::memory_order_seq_cst);
  for (int i = 0; i < 2000 && m_inBlock.load(std::memory_order_seq_cst) > 0; ++i)
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  if (m_warmThread.joinable()) m_warmThread.join();
  m_abortWarm.store(false, std::memory_order_seq_cst);
  m_core.reset();
  m_engineGen.fetch_add(1, std::memory_order_release);   // the next engine gets the host tempo again
  for (auto& b : m_rigSlotBusy) b.store(false, std::memory_order_relaxed);   // no block runs: markers are dropped with the ring
  m_lamport = 131;   // a new engine boots through 129..131
  m_snapFrames = m_snapInstr = 0;   // the next engine counts from boot again
  m_renderSec = 0;
  m_isOwner = false;
}

void RackEngine::Release() {
  m_claimAttempted.store(true);
  releaseEngine();
  if (m_prof.before) noProfile(ProfPhase::Failed, -1);
  else if (m_prof.phase == ProfPhase::Refining) m_prof.phase = ProfPhase::Done;
  if (m_prof.made) {   // only that engine had the new profile; stored or not, m_stream is the rig before it
    KiprRig plays;
    std::vector<uint8_t> out;
    std::string err;
    auto sent = m_panel.Edits();
    if (const int t = perfTempo(); t >= 0) sent[512] = t;
    if (WriteKipr(m_rigBytes, sent, {}, out, err, m_prof.blobs) && ParseKipr(out, plays, err))
      m_stream = BuildRigStream(plays, m_fw, false, m_settings.model == "MK1" ? 2 : 4);
  }
  // The model -- and so the panel -- keeps every change made since the rig was loaded, but the next engine
  // boots from the rig stream, i.e. the rig FILE. Until 2026-11-19 nothing told it about those changes: a
  // delay switched off on the panel, then an offline export (VST3 hosts deactivate the plug-in to switch it
  // to offline processing and back, OnActivate(false) -> here), and the export -- and the playback after it
  // -- had the delay on again while the panel still showed it off. warm() now sends the new engine what the
  // old one had been sent through the ring (m_replay, handed over like m_stream: no warm-up runs now).
  // Configure (another rig, or the same one reloaded) starts from the file on purpose and clears this.
  m_replay.clear();
  const bool frame = isOneChange(m_dspWrites) || std::any_of(std::begin(m_twice), std::end(m_twice), [&](const Twice& w) { return m_dspWrites.count(w.id); });
  if (frame) m_replay.push_back({16000, 1});
  for (const auto& kv : m_dspWrites) m_replay.push_back({(uint16_t)kv.first, (uint16_t)kv.second});
  if (frame) m_replay.push_back({16000, 0});
  // What still waits in the ring / m_unsent is in m_replay with its latest value. Left there it would reach the
  // new engine after the replay -- and with the ring full (more than 64 writes no block drained), its newest
  // entry for an NRPN is older than the replay's, the correction waiting in m_unsent for an Idle that need not
  // come during an export. No block can drain the ring now (claims are held), so it is ours to empty.
  m_tail.store(m_head.load(std::memory_order_acquire), std::memory_order_release);
  m_unsent.clear();
  m_frame = 0;
  m_claimAttempted.store(false);
}

void RackEngine::Configure(const RackSettings& s, const std::string* session) {
  storePerfSet();
  stopProfiling();
  m_claimAttempted.store(true);   // hold claims: no block may start a warm-up while we rebuild
  releaseEngine();                // ...and any block already past that point has left
  if (session) takeSession(*session);
  m_settings = s;
  prepareRig();                   // warm thread is joined: safe to rebuild m_stream
  m_tail.store(m_head.load(std::memory_order_acquire), std::memory_order_release);   // old rig's writes
  m_unsent.clear();
  m_frame = 0;
  // the new engine starts from the rig file (the writes below are recorded again); the device's own settings stay (warm)
  m_replay.clear();
  for (auto it = m_dspWrites.begin(); it != m_dspWrites.end();) {
    const bool keep = isSetting(it->first);
    if (keep) m_replay.push_back({(uint16_t)it->first, (uint16_t)it->second});
    it = keep ? std::next(it) : m_dspWrites.erase(it);
  }
  m_status.store(m_settings.segDir.empty() || m_stream.empty() ? kNotConfigured : kWarming);
  m_liveOk = m_haveRig && profileSent(m_rig);
  m_claimAttempted.store(false);
  rigChanged();
  resendPedals();   // the new engine boots with its own pedal state; the pedal has not moved
  if (m_perfAt.first < 0) return;
  const auto at = m_perfAt;   // the browser's rig is loaded (its folder has the performances): on to the slot
  m_perfAt.first = -1;
  if (at.first >= (int)Performances().size()) return;
  m_mode.store(3, std::memory_order_relaxed);
  m_panel.SetMode(3);
  RackSettings perf = m_settings;
  perf.rigPath = slotPath(at.first, at.second);
  Configure(perf);
}

void RackEngine::DropPendingRig() {
  closeList();
  m_pendingRig.clear();
  m_forceReload = false;
}

void RackEngine::Rebuild(RackSettings s) {
  if (m_haveRig) {
    s.rigPath = m_settings.rigPath;
    stopProfiling();
    m_unsaved.emplace(s.rigPath, rigState());   // stopProfiling has put the rig before the measurement there
    m_keepSteps = true;
  }
  Configure(s);
}

// The DSP's gain doubles every 4096; the lowest 1 / ln 2 of those are a straight line from 0 (measured on 14.2.2).
int RackEngine::VolumeNow(int v) {
  auto gain = [](int n) { const double x = n / 4096.0, k = 1 / std::log(2.0); return std::exp2(std::max(x, k)) * std::min(1.0, x / k); };
  const double want = gain(v) / std::pow(10.0, kMakeupDb / 20);
  while (v > 0 && gain(v) > want) --v;
  return v;
}

std::string RackEngine::Session(bool project) const {
  if (m_newDevice) return {};
  std::ostringstream s;
  s << "keys " << m_byCategory << ' ' << m_autoType << ' ' << m_autoPreset << ' ' << m_panel.TunerBubble() << ' ' << m_panel.TunerSharps() << ' '
    << m_filter << ' ' << m_sort << '\n';
  if (Performing() && IsPerfPath(m_settings.rigPath)) s << "perform " << m_perfIndex << ' ' << m_perfSlot << '\n';
  for (const auto& kv : m_dspWrites) if (isSetting(kv.first)) s << (IsVolume(kv.first) ? "vol " : "set ") << kv.first << ' ' << kv.second << '\n';
  for (const auto& kv : m_own) s << "set " << kv.first << ' ' << kv.second << '\n';
  const auto& before = m_prof.before;   // while a measurement runs, the panel shows what the DSP sets for it: the rig is the one at Start
  for (int set = 0; set < 2; ++set)
    for (const auto& kv : before && lockSet(m_loadedPath) == (set != 0) ? before->locks : locksNow(set != 0)) {
      s << "lock " << set << ' ' << (int)kv.first;
      for (int v : kv.second.values) s << ' ' << v;
      s << '\n';
      for (const auto& b : kv.second.blobs) s << "blob " << b.first << ' ' << toHex(b.second) << '\n';
      for (const auto& t : kv.second.tags) s << "tag " << t.first << ' ' << toHex({t.second.begin(), t.second.end()}) << '\n';
    }
  if (!project) return s.str();
  // What is not stored yet: every changed slot of the performance, and a rig with another amplifier / cabinet than its file
  // (changed values of a rig file are in the project already)
  auto rigs = m_unsaved;
  if (before) rigs[m_loadedPath] = before->rig;
  else if (m_haveRig && (m_panel.Modified() || !m_stringEdits.empty() || !m_prof.blobs.empty() || (IsPerfPath(m_loadedPath) && m_panel.Edited())))
    rigs[m_loadedPath] = rigState();
  for (const auto& kv : rigs) {
    std::vector<uint8_t> out;
    std::string err;
    if (!WriteKipr(kv.second.bytes, {}, kv.second.strings, out, err)) continue;
    s << "rig " << toHex(out) << ' ' << kv.first << '\n';
    if (kv.second.profile) s << "new\n";
    for (const auto& nv : kv.second.edits) s << "edit " << nv.first << ' ' << nv.second << '\n';
  }
  return s.str();
}

void RackEngine::takeSession(const std::string& text) {
  m_newDevice = text.empty();
  m_dspWrites.clear();
  for (auto& kv : m_own) kv.second = kv.first < kPerfLoad;
  for (auto& locks : m_lock) locks.clear();
  m_unsaved.clear();
  m_haveRig = m_dropChanges = false;   // nothing goes on from the rig that is loaded now (leaveRig)
  Part* part = nullptr;
  RigState* rig = nullptr;
  std::istringstream lines(text);
  for (std::string line; std::getline(lines, line);) {
    std::istringstream in(line);
    std::string key, hex;
    int a = 0, b = 0;
    in >> key;
    if (key == "keys") {
      bool bubble = true, sharps = false;
      in >> m_byCategory >> m_autoType >> m_autoPreset >> bubble >> sharps >> m_filter >> m_sort;
      if (bubble != m_panel.TunerBubble()) m_panel.ToggleTunerStyle();
      if (sharps != m_panel.TunerSharps()) m_panel.ToggleTunerSharps();
    } else if (key == "perform" && in >> a >> b) {
      m_perfAt = {a, b};
    } else if ((key == "set" || key == "vol") && in >> a >> b && (isSetting(a) || m_own.count(a))) {
      (m_own.count(a) ? m_own : m_dspWrites)[a] = key == "set" && IsVolume(a) ? VolumeNow(b & 0x3fff) : b & 0x3fff;
    } else if (key == "lock" && in >> a >> b && b >= 0 && b < (int)Module::Count) {
      part = &m_lock[a != 0][(Module)b];
      for (int v; in >> v;) part->values.push_back(v);
    } else if (part && key == "blob" && in >> a >> hex) {
      part->blobs[a] = fromHex(hex);
    } else if (part && key == "tag" && in >> a) {
      in >> hex;
      const auto t = fromHex(hex);
      part->tags[a] = std::string(t.begin(), t.end());
    } else if (key == "rig" && in >> hex) {
      std::string path;
      std::getline(in >> std::ws, path);
      rig = &m_unsaved[path];
      *rig = {fromHex(hex), {}, {}, true};
    } else if (rig && key == "new") {
      rig->profile = true;
    } else if (rig && key == "edit" && in >> a >> b && (a < 16000 || a >= 16384)) {   // the first ones had settings here, too
      rig->edits[a] = b;
    }
  }
}

bool RackEngine::ChangeRig(const RackSettings& s) {
  // Only into a running engine of the same kind: same segments, firmware data and model (the model is a
  // boot-time global), and only rigs whose profile the stream carries (v3 banks, or old-format 0x10/0x20 that the
  // DSP converts). The patch frame replaces parameters and profile data; a rig without any would keep the previous
  // rig's amp and cabinet: rigswitch_probe, ENGL Morse Lead before its old-format blobs were sent -- the DSP's
  // profile tables (X/Y:$4FA40.., the cabinet FIR at Y:$3E98) stayed the old rig's.
  auto rebuild = [&] { Configure(s); return false; };
  if (!m_liveOk || !m_ready.load(std::memory_order_acquire) || !m_isOwner.load(std::memory_order_acquire)) return rebuild();
  if (s.segDir != m_settings.segDir || s.fwDir != m_settings.fwDir || s.model != m_settings.model) return rebuild();
  int slot = -1;
  for (int i = 0; i < kRigSlots && slot < 0; ++i)
    if (!m_rigSlotBusy[i].load(std::memory_order_acquire)) slot = i;   // freed by the audio thread
  if (slot < 0 || m_head.load(std::memory_order_relaxed) - m_tail.load(std::memory_order_acquire) >= kRingSize) return rebuild();
  stopProfiling();
  // From here the old rig is gone on the UI side; any failure below re-warms (Configure reloads it all).
  // The engine is ready, so no warm-up runs: m_stream is ours to rebuild.
  m_settings = s;
  prepareRig(true);   // the firmware data stays loaded (same folder): ~40 ms less per change
  if (!m_haveRig || m_stream.empty() || !profileSent(m_rig)) return rebuild();
  m_lamport = m_lamport >= 16383 ? 132 : m_lamport + 1;
  std::vector<uint8_t> change = RigChangeStream(m_stream, m_lamport);
  if (change.empty()) return rebuild();
  m_rigSlot[slot].swap(change);
  m_rigSlotBusy[slot].store(true, std::memory_order_release);
  // writes still waiting for ring space belonged to the old rig; queued ones go first and are overwritten
  m_unsent.clear();
  m_frame = 0;
  if (!pushRing(kRigMarker, (uint16_t)slot)) { m_rigSlotBusy[slot].store(false); return rebuild(); }
  m_dspBehind = std::chrono::steady_clock::now() + std::chrono::seconds(2);
  // What a later re-warm (Release) replays on top of the new rig's stream: the globals sent so far stay set in
  // the running DSP (the change stream leaves them alone), the old rig's parameters do not.
  for (auto it = m_dspWrites.begin(); it != m_dspWrites.end();)
    it = it->first < 16000 ? m_dspWrites.erase(it) : std::next(it);
  m_replay.clear();
  ++m_liveChanges;
  rigChanged();
  resendPedals();   // after the rig in the ring; kept for a later re-warm too
  return true;
}

bool RackEngine::profileSent(const KiprRig& r) {
  return (r.blobs.count(0x11) && r.blobs.count(0x21) && r.blobs.count(0x31)) || r.blobs.count(0x10) || r.blobs.count(0x20);
}

void RackEngine::rigChanged() {
  // The DSP keeps the globals sent so far (Reference Pitch ...) across a rig change, but SetRig cleared the model's copy:
  // the knob went back to the default and the next turn started from there (2026-12-17). Show what the DSP holds.
  for (const auto& kv : m_dspWrites)
    if (kv.first >= 16000) m_panel.Receive(kv.first, kv.second, false);
  if (m_fxPage >= 0) updateFxPage();   // the new rig's effect-button assignments
  m_tapSwitchedOn = false;
  for (auto& w : m_fxBtnWas) w.clear();   // a button held across the change has nothing to put back in the new rig
  m_ccAllOn.clear();
  // morph: the rig's own sound (its stream carries the parameters, not morphed)
  m_panel.SetMorphShown({});
  m_morphPos = 0;
  m_morphRamp.on = false;
  m_gainShown = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
  m_gainLate = -1;
  syncLinksToModel();   // SetRig cleared the model's values, the SYSTEM page shows these
  syncJacks();
  {   // Patch/Tempo for the audio thread's host tempo (it never reads m_fw)
    const int n = nrpn("Patch/Tempo");
    const ParamFormat* pf = n >= 0 ? m_fw.paramFormat("Patch/Tempo") : nullptr;
    m_tempoMin.store(pf ? pf->min : 0);
    m_tempoMax.store(pf && pf->max > 0 ? pf->max : 16383);
    m_tempoNrpn.store(n);
  }
  // a new engine with the rig's own profile: an unstored new profile is gone, a measurement with it; in
  // PROFILER mode the new engine is armed again (the write waits in the ring until it is ready)
  m_prof.blobs.clear();
  m_prof.burst = m_prof.made = false;
  const auto state = m_unsaved.find(m_settings.rigPath);
  m_prof.unstored = state != m_unsaved.end() && state->second.profile;   // until 2026-12-29 REDO forgot it, and STORE replaced the rig it was made from
  m_prof.late = {};
  m_dspMsg.clear();
  if (m_prof.phase != ProfPhase::Off) {
    if (!m_prof.keepPage) { m_prof.phase = ProfPhase::Armed; m_prof.status = -1; }   // else it goes on saying why there is no profile
    sendNrpn(16064, 1);
    updateProfilingView();
  }
  m_prof.keepPage = false;
  if (m_newDevice && m_haveRig && !lockSet(m_settings.rigPath)) {
    m_newDevice = false;
    ToggleLock(Module::Input);
  }
  showLocks();
  if (!m_late.empty()) m_frame = 1;
  for (const auto& nv : m_late) queueDsp(nv.first, nv.second);
  m_unsaved.erase(m_settings.rigPath);   // it is the loaded rig now
  m_dropChanges = m_locksKept = m_keepSteps = false;
  for (Module m : m_relock) ToggleLock(m);
  m_relock.clear();
  if (!m_noteAfter.empty()) notice(m_noteAfter, m_panel.OpenModule() == Module::Count ? RigName() : m_panel.State().lcd.title);
  m_noteAfter.clear();
  if (Mode() == 3) updatePerformView();
  if (Mode() == 1) {   // the boot stream deselects the DSP's tuner; still tuning
    const int nSel = nrpn("Global/Tuner/TunerSelected");
    if (nSel >= 0) m_panel.SetGlobal(nSel, 1);
  }
}

// The profile's half (STACK: both) a blob, or a string of the rig, belongs to
static bool isProfilePart(Module m, bool cab) { return m == Module::Stack || m == (cab ? Module::Cab : Module::Amp); }
static bool hasProfile(Module m) { return isProfilePart(m, false) || isProfilePart(m, true); }

bool RackEngine::isProfilePart(Module m, const std::string& stringPath) const {
  const bool cab = stringPath.compare(0, 14, "Stack/Cabinet/") == 0;
  return (cab || stringPath.compare(0, 10, "Stack/Amp/") == 0) && kernamp::isProfilePart(m, cab);
}

bool RackEngine::takePart(Module m, const PanelModel& from, const KiprRig& rig, Part& p) const {
  p = Part();
  for (int n : from.ModuleUnit(m)) { p.values.push_back(from.Value(n)); p.values.push_back(from.Value(kMorphId + n, -1)); }
  if (!hasProfile(m)) return !p.values.empty();
  // which blobs follow which half (rigs sharing a cabinet share 0x31 + 0x41, rigs sharing an amp share 0x11 + 0x21; 363 factory-style rigs)
  const bool loaded = &from == &m_panel;   // with a new profile / names that are not stored yet
  for (int bank : {0x11, 0x21, 0x31, 0x41}) {
    if (!kernamp::isProfilePart(m, bank > 0x30)) continue;
    const auto b = rig.blobs.find(bank), fresh = m_prof.blobs.find(bank);
    if (b != rig.blobs.end()) p.blobs[bank] = loaded && fresh != m_prof.blobs.end() ? fresh->second : b->second;
  }
  for (const auto& kv : rig.strings)
    if (isProfilePart(m, m_fw.stringParam(kv.first))) p.tags[kv.first] = loaded && m_stringEdits.count(kv.first) ? m_stringEdits.at(kv.first) : kv.second;
  return !p.blobs.empty();
}

std::vector<std::pair<int, int>> RackEngine::partValues(Module m, const Part& p) const {
  std::vector<std::pair<int, int>> w;
  const auto unit = m_panel.ModuleUnit(m);
  for (size_t k = 0; k < unit.size() && 2 * k + 1 < p.values.size(); ++k) {
    w.emplace_back(unit[k], p.values[2 * k]);
    w.emplace_back(kMorphId + unit[k], p.values[2 * k + 1]);
  }
  return w;
}

// A rig file with these profiles and names in it. False: it has no place for one of them (a profile in the old format).
bool RackEngine::putParts(const std::vector<uint8_t>& bytes, const std::map<int, std::vector<uint8_t>>& blobs,
                          const std::map<int, std::string>& tags, std::vector<uint8_t>& out) {
  KiprRig r;
  std::string err;
  if (!ParseKipr(bytes, r, err)) return false;
  for (const auto& b : blobs) if (!r.blobs.count(b.first)) return false;
  return WriteKipr(bytes, {}, tags, out, err, blobs);
}

// The locks follow the rig that plays: whatever was turned in a locked module goes on in the next rig.
std::map<Module, RackEngine::Part> RackEngine::locksNow(bool set) const {
  auto locks = m_lock[set];
  if (m_haveRig && set == lockSet(m_loadedPath))
    for (auto& kv : locks) {
      Part p;
      if (takePart(kv.first, p) && p.blobs.size() == kv.second.blobs.size()) kv.second = p;   // else this rig had no place for it (applyLocks)
    }
  if (m_haveRig && set == lockSet(m_loadedPath)) lockButtons(locks);
  return locks;
}

// prepareRig: the locked modules in the rig being loaded -- their profiles and names into the file as it plays (and as STORE
// writes it), their settings among the changes on top of it.
void RackEngine::applyLocks(std::vector<uint8_t>& bytes, std::map<int, int>& edits) {
  for (const auto& kv : m_lock[lockSet(m_settings.rigPath)]) {
    std::vector<uint8_t> out;
    if (!kv.second.blobs.empty()) {
      if (!putParts(bytes, kv.second.blobs, kv.second.tags, out)) continue;
      bytes.swap(out);
    }
    for (const auto& nv : partValues(kv.first, kv.second)) edits[nv.first] = nv.second;
  }
}

RackEngine::RigState RackEngine::rigState() const {
  RigState s{m_ownBytes, m_panel.Edits(), m_stringEdits, m_panel.Modified(), m_prof.unstored};
  std::string err;
  if (!m_prof.blobs.empty()) s.modified = WriteKipr(m_ownBytes, {}, {}, s.bytes, err, m_prof.blobs);   // a new profile
  for (const auto& kv : m_lock[lockSet(m_loadedPath)])   // not the locked modules: they are the same in every rig anyway
    for (int n : m_panel.ModuleUnit(kv.first)) { s.edits.erase(n); s.edits.erase(kMorphId + n); }
  return s;
}

void RackEngine::loadChanged(RigState s) {
  m_unsaved[m_settings.rigPath] = std::move(s);
  m_keepSteps = true;
  reloadSlot();
}

void RackEngine::replaceRig(RigState s, Module changed, const Part* part) {
  if (!m_locksKept) keepLocks();
  auto& locks = m_lock[lockSet(m_loadedPath)];
  if (!m_listUndo || !m_panel.BackToRigStep()) {   // else: browsing, back to where that began
    m_rigStep = std::make_shared<RigStep>(RigStep{rigState(), locks});
    m_panel.AddRigStep(m_rigStep);
  }
  if (part && locks.count(changed)) locks[changed] = *part;   // put into a locked module: that is what is locked now
  if (part && changed == Module::Stack)
    for (Module half : {Module::Amp, Module::Cab})
      if (locks.count(half)) {
        const auto cut = part->values.begin() + (long)m_panel.ModuleUnit(Module::Amp).size() * 2;
        Part p;
        p.values.assign(half == Module::Amp ? part->values.begin() : cut, half == Module::Amp ? cut : part->values.end());
        for (const auto& b : part->blobs) if (kernamp::isProfilePart(half, b.first > 0x30)) p.blobs.insert(b);
        for (const auto& t : part->tags) if (isProfilePart(half, m_fw.stringParam(t.first))) p.tags.insert(t);
        locks[half] = p;
      }
  loadChanged(std::move(s));
}

void RackEngine::stepRig(bool undo) {
  if (!m_locksKept) keepLocks();
  auto& locks = m_lock[lockSet(m_loadedPath)];
  RigStep to{rigState(), locks};
  std::swap(to, *std::static_pointer_cast<RigStep>(m_panel.MoveRigStep(undo)));
  // the locks stay, but hold what they held then; a module that was not locked then is the rig's own
  for (const auto& kv : to.locks) if (!locks.count(kv.first)) putInto(to.rig, kv.first, kv.second);
  for (const auto& kv : locks) if (!to.locks.count(kv.first)) m_relock.push_back(kv.first);
  for (Module m : m_relock) locks.erase(m);
  for (auto& kv : locks) kv.second = to.locks.at(kv.first);
  loadChanged(std::move(to.rig));
}

void RackEngine::leaveRig() {
  const bool other = m_loadedPath != m_settings.rigPath;
  if (m_haveRig && !m_locksKept) keepLocks();
  if (other) m_preset.clear();
  auto perf = [](const std::string& p) { return IsPerfPath(p) ? p.substr(0, p.find('/')) : std::string(); };
  if (m_haveRig && other && IsPerfPath(m_loadedPath) && !m_unsaved.count(m_loadedPath) && !m_dropChanges && (m_panel.Edited() || !m_stringEdits.empty() || !m_prof.blobs.empty()))
    m_unsaved[m_loadedPath] = rigState();
  for (auto it = m_unsaved.begin(); it != m_unsaved.end();) {
    const bool keep = !m_dropChanges && (it->first == m_settings.rigPath || (IsPerfPath(it->first) &&
                      (!IsPerfPath(m_settings.rigPath) || perf(it->first) == perf(m_settings.rigPath))));
    it = keep ? std::next(it) : m_unsaved.erase(it);
  }
}

RackEngine::ClipKind RackEngine::kindOf(Module m) {
  switch (m) {
    case Module::StompA: case Module::StompB: case Module::StompC: case Module::StompD:
    case Module::X: case Module::Mod: case Module::Delay: case Module::Reverb: return ClipKind::Stomp;
    case Module::Amp: return ClipKind::Amp;
    case Module::Eq: return ClipKind::Eq;
    case Module::Cab: return ClipKind::Cab;
    case Module::Stack: return ClipKind::Stack;
    case Module::Input: return ClipKind::Input;
    default: return ClipKind::None;
  }
}

bool RackEngine::Copy() {
  using T = ArmDisplay::UiText;
  const Module open = m_panel.OpenModule();
  Clip c;
  std::string err;
  if (!m_haveRig) return false;
  c.kind = open == Module::Count ? ClipKind::Rig : kindOf(open);
  if (c.kind == ClipKind::None) return false;
  const T label = c.kind == ClipKind::Rig ? T::CopyRig : c.kind == ClipKind::Stomp ? T::CopyEffect : c.kind == ClipKind::Amp ? T::CopyAmp
                  : c.kind == ClipKind::Eq ? T::CopyEq : c.kind == ClipKind::Cab ? T::CopyCabinet : T::Copy;
  if (c.kind == ClipKind::Rig ? !WriteKipr(m_rigBytes, m_panel.Edits(), m_stringEdits, c.rig, err, m_prof.blobs) : !takePart(open, c.part)) {
    notice(m_fw.uiText(label), err.empty() ? "not possible: a profile in the old format" : err);
    return false;
  }
  c.fresh = true;
  m_clip = c;
  notice(m_fw.uiText(label), open == Module::Count ? RigName() : m_panel.State().lcd.title);
  return true;
}

bool RackEngine::CanPaste() const {
  if (m_clip.kind == ClipKind::None || !m_haveRig) return false;
  const Module open = m_panel.OpenModule();
  return open == Module::Count ? m_clip.kind == ClipKind::Rig : kindOf(open) == m_clip.kind;
}

bool RackEngine::MoveEffect(Module from, Module to, bool copy) {
  if (!m_haveRig || from == to || kindOf(from) != ClipKind::Stomp || kindOf(to) != ClipKind::Stomp) return false;
  const auto a = m_panel.ModuleUnit(from), b = m_panel.ModuleUnit(to);   // the same parameters in the same order
  std::vector<std::pair<int, int>> w;
  for (size_t k = 0; k < std::min(a.size(), b.size()); ++k) {
    const int va = m_panel.Value(a[k]), ma = m_panel.Value(kMorphId + a[k], -1), vb = m_panel.Value(b[k]), mb = m_panel.Value(kMorphId + b[k], -1);
    w.emplace_back(b[k], va);
    w.emplace_back(kMorphId + b[k], ma);
    if (!copy) { w.emplace_back(a[k], vb); w.emplace_back(kMorphId + a[k], mb); }
  }
  m_panel.ApplyValues(w, true);   // one undo step
  return true;
}

bool RackEngine::Paste() {
  using T = ArmDisplay::UiText;
  if (!CanPaste()) return false;
  const Module open = m_panel.OpenModule();
  const T label = m_clip.kind == ClipKind::Rig ? T::PasteRig : m_clip.kind == ClipKind::Stomp ? T::PasteStompEffect
                  : m_clip.kind == ClipKind::Amp ? T::PasteAmp : m_clip.kind == ClipKind::Cab ? T::PasteCabinet
                  : m_clip.kind == ClipKind::Input ? T::PasteInput : T::Paste;
  if (m_clip.kind == ClipKind::Rig) {   // the whole rig, its name too
    replaceRig({m_clip.rig, {}, {}, true});
    m_noteAfter = m_fw.uiText(label);
  } else if (!putPart(open, m_clip.part)) {
    notice(m_fw.uiText(label), "not possible: a profile in the old format");
    return false;
  } else if (m_clip.part.blobs.empty()) {
    notice(m_fw.uiText(label), m_panel.State().lcd.title);
  } else {
    m_noteAfter = m_fw.uiText(label);
  }
  m_clip.fresh = false;
  return true;
}

// Module m of the loaded rig becomes this, one step of UNDO. AMP and CABINET bring a profile: the rig loads again with it.
bool RackEngine::putPart(Module m, const Part& p) {
  if (p.blobs.empty()) {
    m_panel.ApplyValues(partValues(m, p), true);
    return true;
  }
  RigState s = m_listUndo && m_panel.UndoNrpn() == PanelModel::kRigStep ? m_rigStep->rig : rigState();
  if (!putInto(s, m, p)) return false;
  replaceRig(std::move(s), m, &p);
  return true;
}

bool RackEngine::putInto(RigState& s, Module m, const Part& p) {
  std::vector<uint8_t> out;
  if (!putParts(s.bytes, p.blobs, p.tags, out)) return false;
  s.bytes.swap(out);
  for (const auto& nv : partValues(m, p)) s.edits[nv.first] = nv.second;
  for (const auto& t : p.tags) s.strings.erase(t.first);
  return true;
}

void RackEngine::ToggleLock() {
  std::vector<Module> modules;
  const int part = m_panel.RigPart();
  for (int k = part == 1 ? 0 : 6; part && k < (part == 1 ? 6 : 8); ++k) modules.push_back((Module)((int)Module::FixedFx + k));
  if (!part && m_panel.OpenModule() == Module::Stack) modules = lockModules(RackButton::Stack);
  else if (!part) modules.push_back(m_panel.OpenModule());
  const bool lock = !allLocked(modules);
  for (Module m : modules) if (IsLocked(m) != lock) ToggleLock(m);
}

void RackEngine::ToggleLock(Module m) {
  if (m == Module::Eq) m = Module::Amp;   // one lock for both (the firmware's ProfMIDI: the EQ's own is gone since 7.3)
  if (m == Module::Output || m_panel.ModuleUnit(m).empty() || !m_haveRig) return;
  auto& locks = m_lock[lockSet(m_settings.rigPath)];
  Part p;
  if (const int t = perfTempo(); m == Module::Tempo && t >= 0) m_panel.SetGlobal(512, t);   // what plays is locked
  if (locks.count(m)) {   // what plays goes on, and is this rig's own now
    std::vector<uint8_t> out;
    if (takePart(m, p) && putParts(m_ownBytes, p.blobs, p.tags, out)) m_ownBytes.swap(out);
    locks.erase(m);
  }
  else if (takePart(m, p)) locks[m] = p;
  else { notice("Lock", "not possible: a profile in the old format"); return; }
  lockButtons(locks);
  showLocks();
  if (m != Module::Tempo) return;
  queueDsp(512, m_panel.Value(512, 120 * 64));   // unlocked: a performance's own tempo counts again
  if (Mode() == 3) updatePerformView();
}

void RackEngine::showLocks() {
  std::array<bool, (size_t)Module::Count> flags{};
  for (size_t m = 0; m < flags.size(); ++m) flags[m] = IsLocked((Module)m);
  flags[(size_t)Module::Stack] = IsLocked(Module::Amp) && IsLocked(Module::Cab);
  m_panel.SetLocked(flags);
  m_panel.Receive(nrpn("UI/LockStateTempo"), flags[(size_t)Module::Tempo], false);
  m_panel.Receive(nrpn("UI/LockStateVolumePedal"), flags[(size_t)Module::VolumePedal], false);
}

bool RackEngine::lockWrite(int n, int v) {
  const Module m = n == nrpn("UI/LockStateTempo") ? Module::Tempo : n == nrpn("UI/LockStateVolumePedal") ? Module::VolumePedal : Module::Count;
  if (m == Module::Count) return false;
  m_panel.ForgetEdit(n);
  if (IsLocked(m) != (v != 0)) ToggleLock(m);
  return true;
}

void RackEngine::prepareRig(bool keepFirmware) {
  if (m_loadedPath != m_settings.rigPath && (m_list == List::Effects || m_list == List::Parts || m_list == List::RigTags)) closeList();   // about the rig that goes
  leaveRig();
  const bool same = m_loadedPath == m_settings.rigPath;
  const Module open = same ? m_panel.OpenModule() : Module::Count;   // the same rig, changed: its page stays
  const int page = m_panel.Page();
  m_loadedPath = m_settings.rigPath;
  m_ownBytes.clear();
  m_late.clear();
  m_error.clear();
  std::string err;
  if (!keepFirmware || !m_fw.loaded()) {
    m_fw = FirmwareUi();
    if (!m_settings.fwDir.empty() && !m_fw.load(m_settings.fwDir, err)) m_error = "firmware data: " + err;
  }
  m_haveRig = false;
  m_stream.clear();
  std::vector<uint8_t> bytes;
  m_rigBytes.clear();
  m_stringEdits.clear();   // they belonged to the rig loaded before
  m_dlg = Dlg::None;
  m_loadedBankId = 0;
  m_loadedPerfFile.clear();
  bool got = false;
  if (IsPerfPath(m_settings.rigPath)) {   // a performance slot: "perf:<index>/<slot>"
    m_perfLib.load(m_settings.fwDir, browseFolder());
    int pi = -1, si = -1;
    if (sscanf(m_settings.rigPath.c_str() + 5, "%d/%d", &pi, &si) == 2 && pi >= 0 && (size_t)pi < m_perfLib.size() && si >= 0 && si < 5) {
      bytes = m_perfLib.at((size_t)pi).slots[(size_t)si].rig;
      // an empty slot opens as the firmware's initialized rig (the device shows one too): STORE puts it into the slot
      if (bytes.empty() && !m_settings.fwDir.empty()) readFile(m_settings.fwDir + "/F/init.kipr", bytes);
      got = !bytes.empty();
      m_perfIndex = pi;
      m_perfSlot = si;
      m_loadedBankId = m_perfId = m_perfLib.at((size_t)pi).bankId;
      if (m_loadedBankId <= 0) m_loadedPerfFile = m_perfLib.at((size_t)pi).source;
      if (!same) sendSlotMidi();
    }
  } else if (IsPreviewPath(m_settings.rigPath)) {   // a rig Rig Manager sent to play (PreviewRig)
    bytes = m_previewBytes;
    got = !bytes.empty();
  } else if (!m_settings.rigPath.empty()) {
    got = readFile(m_settings.rigPath, bytes);
    if (got) m_browseRig = m_settings.rigPath;
    else if (m_error.empty()) m_error = "cannot read " + m_settings.rigPath;
  }
  m_panel.SetFirmware(&m_fw);
  std::map<int, int> edits;   // changes of the rig that are not in its file: what was changed before (m_unsaved), and locked modules
  bool modified = false;
  if (got) {
    if (LooksLikeKipr(bytes)) {
      UpdateKipr(bytes, m_fw);
      const auto was = m_unsaved.find(m_settings.rigPath);
      if (was != m_unsaved.end()) {
        UpdateKipr(was->second.bytes, m_fw);   // from a project of before 2026-12-25
        modified = kiprTrack(was->second.bytes) != kiprTrack(bytes);
        bytes = was->second.bytes;
        edits = was->second.edits;
        m_stringEdits = was->second.strings;
      }
      if (!m_fw.loaded()) { if (m_error.empty()) m_error = "a .kipr rig needs the firmware data folder"; }
      else if (ParseKipr(bytes, m_rig, err)) {
        m_ownBytes = bytes;
        applyLocks(bytes, edits);
        ParseKipr(bytes, m_rig, err);
        for (int base : kFixedFx) if (!m_rig.params.count(base)) m_rig.params[base] = FixedFxUnit(base, m_rig);
        // the changes go with the rig, in its stream: sent one by one after it, the GAIN, tone stack and cabinet switch of a
        // locked module never arrived (they are host parameters, which are set to the new rig's values at the same time)
        KiprRig plays = m_rig;
        std::vector<uint8_t> out;
        auto sent = edits;
        if (const int t = perfTempo(); t >= 0) sent[512] = t;   // not a change of the rig: it keeps its own tempo
        if (!sent.empty() && WriteKipr(bytes, sent, {}, out, err)) ParseKipr(out, plays, err);
        int v;
        for (const auto& e : sent) if (e.first < 16384 && !m_rig.value(e.first, v)) m_late.push_back(e);
        // the DSP is told which generation it runs on (Global/DSPHardwareModel): MK1 2, MK2 4
        m_stream = BuildRigStream(plays, m_fw, false, m_settings.model == "MK1" ? 2 : 4);
        m_haveRig = true;
        m_rigBytes = bytes;
      }
      else m_error = "rig: " + err;
    } else {
      m_stream = bytes;   // a pre-converted .stream: plays, but carries no panel info
    }
  }
  // For the panel without the changes: a value the file leaves out (older rigs have no Low Cut) would count as the rig's own
  std::vector<uint8_t> own;
  if (m_haveRig && !edits.empty()) own = BuildRigStream(m_rig, m_fw, false, m_settings.model == "MK1" ? 2 : 4);
  m_panel.SetRig(m_haveRig ? &m_rig : nullptr, !own.empty() ? &own : m_stream.empty() ? nullptr : &m_stream, edits, modified, same && m_keepSteps);
  if (open != Module::Count && m_panel.OpenModule() != open) { m_panel.PressModule(open); m_panel.SetPage(page); }
  m_rigInfo.clear();   // the firmware data (string ids, NRPNs) may have changed
  updateBrowseTabs();
}

void RackEngine::warm() {
  if (m_stream.empty()) { m_status.store(kFailed); return; }
  KemperCoreConfig cfg;
  cfg.segDir = m_settings.segDir;
  const DspConfigInfo dc = GetDspConfig();
  cfg.entry = dc.entry;               // the standard fast-boot shortcut
  cfg.spinSkip = {dc.spinSkip};       // firmware 14.2.x idle loop (806 used 0x89f -- do not mix)
  // JIT from frame 8000, not 2 (2026-11-18): around frame 2800-4600 the firmware's boot-time linker
  // patches code in the shared RAM through X writes, which the JIT does not track, so code it compiled
  // before the patch ran stale and every rig came out ~1.1 dB off the interpreter. From frame 8000 the
  // linker is done and the JIT compiles the patched code. Do not go back to <= 1: that switches modes
  // right as post-load NRPNs are processed.
  cfg.jitAfterFrame = dc.jitAfterFrame;
  cfg.aguBitreverse = true;
  cfg.instrPerFrame = dc.instrPerFrame;   // over-clocking below this creates audible artifacts
  cfg.msgGap = dc.msgGap;
  cfg.msgGapSmall = dc.msgGapSmall;
  // Live mode is switched on per block once the engine plays (KemperCore::setOutputLookahead), not during the
  // warm-up: right after boot the first rig load writes the transmit ring late (research/AGENTS.md, a few dozen
  // early samples at -126 dBFS would not be final), and the warm-up's output is thrown away anyway.
  cfg.outputLookahead = 0;
  m_core = std::make_unique<KemperCore>(cfg);
  if (!m_core->boot()) { m_core.reset(); m_status.store(kFailed); return; }

  const size_t CHUNK = 2048;
  std::vector<int32_t> zin(CHUNK, 0), ol(CHUNK), orr(CHUNK);
  auto run = [&](size_t frames) {
    for (size_t done = 0; done < frames && !m_abortWarm.load(std::memory_order_relaxed);) {
      const size_t c = std::min(CHUNK, frames - done);
      m_core->renderBlock(zin.data(), ol.data(), orr.data(), c);
      done += c;
    }
  };
  run(12000);                         // boot-settle before injection
  auto waitLoaded = [&] {             // the SHI feed is paced (msgGap / msgGapSmall frames per message)
    for (size_t guard = 0; m_core->isRigLoading() && guard < 600000 && !m_abortWarm.load(std::memory_order_relaxed); guard += CHUNK)
      m_core->renderBlock(zin.data(), ol.data(), orr.data(), CHUNK);
  };
  m_core->loadRig(m_stream.data(), m_stream.size());
  waitLoaded();
  // Let the load transient die out before going "ready" (otherwise the first seconds are a drone).
  run(17000);                         // the JIT activates during this window
  // The DSP fades to the volumes in the boot stream in steps of 64 frames, and the output settings right behind them stop that half
  // way. Until 2026-12-24 that was it: Main Out played at 14100 (8.6 on the knob) instead of the 8192 (5.0) sent. kMakeupDb is the
  // difference, so 5.0 is as loud as that was.
  for (int n : {16256, 16257, 16258}) {
    uint8_t msg[8];
    encSingle(msg, n, 8192);
    m_core->sendSysEx(msg, 8);
  }
  run(1000);
  // A re-warm of the same rig (Release): what the previous engine had been sent on top of the rig stream --
  // panel edits, device settings (tuner, PROFILER armed), locks -- in the same single-value messages the ring
  // carries, before the engine is handed out. Not through the ring: it has 64 slots and its overflow waits for
  // the UI's Idle, which need not run during an offline export (this runs inside that export's first block);
  // and this way the first block the engine renders already has them. Writes made after Release still come
  // through the ring, later, and win. Host-parameter mirrored NRPNs never pass the ring:
  // KernAmp::SyncChangedParams sends those to every new engine itself.
  // After the settle, not straight after the rig stream (2026-11-19, rack_e2e, Soft Egg rig, its DLY slot's
  // Spring Reverb switched off): sent right after the stream, the switch left a lasting difference against an
  // engine switched off through the ring (residual -34 dB, not decaying, with a trace of the reverb in it);
  // sent here, where ring writes land too, -45 dB 3 s after ready and falling, and -70 dB -- as close as two
  // ring switches 1 s apart -- once the reference is given the same extra frames this wait costs. The firmware
  // is apparently still setting the rig up for a while after the last message.
  if (onSent) onSent(-1, 0);
  if (!m_replay.empty() && !m_abortWarm.load(std::memory_order_relaxed)) {
    for (const Cmd& c : m_replay) {
      uint8_t msg[8];
      encSingle(msg, c.id, c.value);
      m_core->sendSysEx(msg, 8);
      if (onSent) onSent(c.id, c.value);
    }
    waitLoaded();
  }
  if (m_abortWarm.load(std::memory_order_relaxed)) return;   // releaseEngine resets m_core
  for (Twice& w : m_twice) w.due = false;
  m_inFrame = false;
  m_ready.store(true, std::memory_order_release);
  m_status.store(kReady);
}

KemperCore* RackEngine::BeginBlock(bool offline, double budgetSec) {
  // Count the block in before looking at any engine state -- including the claim, which may start the
  // warm thread. releaseEngine waits for this count to drop before tearing anything down.
  m_inBlock.fetch_add(1, std::memory_order_seq_cst);
  if (offline && budgetSec > 0) {   // now() goes at the pace of the audio
    const auto t = std::chrono::steady_clock::now();
    if (m_offlineAt.time_since_epoch().count())
      m_offlineAhead.fetch_add(std::llround(budgetSec * 1e9) - std::chrono::nanoseconds(t - m_offlineAt).count(), std::memory_order_relaxed);
    m_offlineAt = t;
  } else m_offlineAt = {};
  // The engine is created at the first audio block, never in a constructor: hosts construct many plugin
  // instances while scanning. Every instance has its own engine. Until 2026-11-19 only one engine could
  // run per process (a process-wide claim, other instances showed "engine in use"), because dsp56kEmu kept
  // the "first rig loaded, JIT may skip frame-sync spins" flag in a global (g_esaiFrameSyncJitLoaded); it is
  // a per-DSP member now, and the globals left are research switches the plugin never sets (KemperCore.cpp
  // configureJit). Each instance costs one more emulated DSP of CPU.
  if (!m_claimAttempted.load()) {
    // Asked only here: a running engine plays on while ChangeRig rebuilds m_stream. Until 2026-12-24 a block that
    // began in those ~2 ms was silent (8 of 60 rig changes with 256-frame blocks).
    if (m_settings.segDir.empty() || m_stream.empty()) return nullptr;   // not configured: stay silent
    m_claimAttempted.store(true);
    m_isOwner = true;
    m_status.store(kWarming);
    if (offline) warm();
    else m_warmThread = std::thread(&RackEngine::warm, this);
  }
  if (!m_isOwner || !m_ready.load(std::memory_order_seq_cst)) return nullptr;
  m_blockActive = true;
  m_blockBudget = offline ? 0 : budgetSec;   // an offline block (its warm() included) has no deadline: not measured
  m_blockStart = std::chrono::steady_clock::now();
  return m_core.get();
}

void RackEngine::EndBlock() {
  if (m_blockActive) {   // audio thread, engine still valid (teardown waits for this block)
    m_blockActive = false;
    const auto now = std::chrono::steady_clock::now();
    const double blockSec = std::chrono::duration<double>(now - m_blockStart).count();
    m_renderSec += blockSec;
    if (m_blockBudget > 0) {   // dropout check: time vs the host block's own length (what the host waits for)
      const double ratio = blockSec / m_blockBudget;
      if (ratio > m_worstBlock) m_worstBlock = ratio;
      if (ratio > 1.0) ++m_overruns;
    }
    if (now - m_lastSnap >= std::chrono::milliseconds(100)) {
      m_lastSnap = now;
      snapshot();
    }
  }
  m_inBlock.fetch_sub(1, std::memory_order_seq_cst);
}

DspConfigInfo RackEngine::GetDspConfig() {
  // jitAfterFrame / instrPerFrame / message gaps: the values verified against the interpreter and by ear
  // (AGENTS.md); spinSkip is the 14.2.x idle loop (the P program is the same in 14.2.1 and 14.2.2)
  return DspConfigInfo{0x802, 0x893, 44000, 200, 40, 8000, 44100.0};
}

void RackEngine::snapshot() {
  DspInfo d;
  d.running = true;
  d.frames = m_core->frameCount();
  d.instructions = m_core->instructionCounter();
  const double sec = (double)(d.frames - m_snapFrames) / 44100.0;
  if (sec > 0 && d.frames > m_snapFrames) {
    d.load = m_renderSec / sec;
    d.mips = (double)(d.instructions - m_snapInstr) / sec / 1e6;
  } else {
    d.load = m_info.load;
    d.mips = m_info.mips;
  }
  m_renderSec = 0;
  m_snapFrames = d.frames;
  m_snapInstr = d.instructions;
  d.rigLoadedFrame = m_core->rigLoadedFrame();
  d.spinSkips = m_core->spinSkipCount();
  d.lookahead = m_core->outputLookahead();
  d.lookaheadMismatches = m_core->lookaheadMismatches();
  d.overruns = m_overruns;
  d.worstBlock = m_worstBlock;
  d.regs = m_core->getRegisters();
  m_infoSeq.fetch_add(1, std::memory_order_acq_rel);   // odd: writing
  m_info = d;
  m_infoSeq.fetch_add(1, std::memory_order_release);
}

DspInfo RackEngine::GetDspInfo() const {
  for (int tries = 0; tries < 1000; ++tries) {
    const uint32_t a = m_infoSeq.load(std::memory_order_acquire);
    if (a & 1) continue;
    DspInfo d = m_info;
    std::atomic_thread_fence(std::memory_order_acquire);
    if (m_infoSeq.load(std::memory_order_relaxed) == a) {
      if (GetStatus() != kReady) d.running = false;
      return d;
    }
  }
  return DspInfo{};
}

// ---- panel writes --------------------------------------------------------------------------------

bool RackEngine::pushRing(uint16_t id, uint16_t value) {
  const uint32_t h = m_head.load(std::memory_order_relaxed);
  const uint32_t t = m_tail.load(std::memory_order_acquire);
  if (h - t >= kRingSize) return false;
  m_ring[h & (kRingSize - 1)] = {id, value};
  m_head.store(h + 1, std::memory_order_release);
  return true;
}

void RackEngine::pushUnsent() {
  if (m_frame == 1) {
    if (!pushRing(16000, 1)) return;
    m_frame = 2;
  }
  for (auto it = m_unsent.begin(); it != m_unsent.end();) {
    if (!pushRing((uint16_t)it->first, (uint16_t)it->second)) return;
    it = m_unsent.erase(it);
  }
  if (m_frame == 2 && pushRing(16000, 0)) m_frame = 0;
}

void RackEngine::Flush(const Mirror& mirror) {
  // NRPNs >= 16384 are ARM-side settings the DSP never sees: they stay in the model only.
  bool morph = false, buttons = false;
  std::vector<int> noMorph;
  const auto writes = m_panel.TakePendingWrites();
  if (!m_frame && isOneChange(writes)) m_frame = 1;
  for (const auto& w : writes) {
    buttons |= w.first >= 0x5200 && w.first < 0x5280;   // ModMatrix
    if (w.first >= kMorphId) {   // a Morph value: sendMorph; one taken away: the parameter's own value again
      if (w.second < 0 && m_morphPos) noMorph.push_back(w.first - kMorphId);
      morph = true;
      continue;
    }
    morph |= m_panel.ShownValue(w.first) != m_panel.Value(w.first);   // UNDO of its own value while Morph plays another one
    if (linkWrite(w.first, w.second) || lockWrite(w.first, w.second) || perfWrite(w.first, w.second)) continue;
    if (mirror && mirror(w.first, w.second)) continue;
    if (w.first >= 0 && w.first < 16384) queueDsp(w.first, w.second);
  }
  for (int n : noMorph) queueDsp(n, m_panel.Value(n));   // after the rest: another effect type sends what was shown so far
  if (morph) sendMorph();
  if (buttons && m_haveRig) {   // an effect button switches something else now: locked with that module or not (until 2026-12-27 only looked at when
    lockButtons(m_lock[lockSet(m_loadedPath)]);   // a module was locked, and a project lost the assignment)
    showLocks();
  }
  pushUnsent();
}

void RackEngine::queueDsp(int n, int v) {
  for (int base : kSlots) {   // see IsCappedWahType (Kipr.h)
    if (IsCappedWahType(m_panel.Value(base, 0))) {
      if (n == base + 8) {
        v = WahManualToDsp(v);
        if (m_panel.Value(base + 10, -1) >= 0) queueDsp(base + 10, m_panel.ShownValue(base + 10));   // its limit moved
      } else if (n == base + 10) v = WahRangeToDsp(m_panel.ShownValue(base + 8), v);
    }
    if (n == base)   // to or from such a type: what the DSP has for these two is another number, even if they stay the same here
      for (int k : {8, 10})
        if (m_panel.Value(base + k, -1) >= 0) queueDsp(base + k, m_panel.ShownValue(base + k));   // with Morph on: the Morph value
  }
  // The fixed effects are the MK 2's (its rig streams carry them). An MK 1 has RIG > Transpose, always on: switched off once by a
  // rig's effect button, the DSP kept it off over every rig change until 2026-12-27, and the knob did nothing.
  if (n >= kFixedFx[0] && n < 685 && !m_panel.HasFixedFx()) return;
  if (n == 512 && tempoParam() != 512) v = perfTempo();
  if (v && std::find(std::begin(kFixedFx), std::end(kFixedFx), n - 1) != std::end(kFixedFx)) queueDsp(n - 1, 1);   // a fixed effect: switched on, it has to be armed
  // Constant Latency stays on (2026-12-26). Off, the firmware tries every 2758 blocks (4 s) to play its blocks earlier, going by how
  // busy the DSP measures itself. On the emulated DSP the first step of that already reads as an overload, so it goes back and lays
  // its blocks out again: the output jumped, on every rig, mostly in the quiet end of a note. The latency never got lower.
  if (n == 16291) v = 1;
  m_unsent[n] = v;
  // Profiling/StopStart and Profiling/PostProfiling are commands (start / abort a measurement, refine), not
  // settings: a new engine must not be told to start measuring again. Everything else is a state.
  // The looper keys (16088..16094) are key presses, not states either: a new engine starts with an empty looper.
  // Global/Tap (16002) is a key as well.
  if (n != 16067 && n != 16068 && n != 16002 && (n < kLooperKey0 || n >= kLooperKey0 + kLooperKeys)) m_dspWrites[n] = v;
}

void RackEngine::DrainWrites(KemperCore& core) {
  auto send = [&](int id, int value) {
    uint8_t msg[8];
    encSingle(msg, id, value);
    core.sendSysEx(msg, 8);
    if (onSent) onSent(id, value);
  };
  for (Twice& w : m_twice) {
    if (!w.due) continue;
    const size_t now = core.frameCount();
    if (core.isRigLoading()) w.at = 0;   // it still waits to go in, maybe behind a rig
    else if (!w.at) w.at = now;
    else if (now - w.at >= 128) { send(w.id, w.value); w.due = false; }
  }
  uint32_t t = m_tail.load(std::memory_order_relaxed);
  const uint32_t h = m_head.load(std::memory_order_acquire);
  for (; t != h; ++t) {
    const Cmd c = m_ring[t & (kRingSize - 1)];
    if (c.id == kRigMarker) {   // a live rig change (ChangeRig): after the writes before it, before those after it
      const int slot = c.value % kRigSlots;
      const auto& st = m_rigSlot[slot];
      core.sendSysEx(st.data(), st.size());
      m_rigSlotBusy[slot].store(false, std::memory_order_release);
      for (Twice& w : m_twice) w.due = false;
      // the engine now plays a rig it has no host tempo / host parameters for: SendHostTempo (this block, after
      // this) and KernAmp::SyncChangedParams (next block) treat it like a new engine -- sent after the stream
      m_engineGen.fetch_add(1, std::memory_order_release);
      if (onSent) onSent(-1, slot);
      continue;
    }
    if (c.id == 16067) {   // PROFILER: an Abort right behind its Start (a double click) can crash the firmware's program, 256 frames later it never did
      if (c.value || core.isRigLoading()) m_startAt = core.frameCount();
      if (!c.value && core.frameCount() - m_startAt < 512) break;   // this and what follows it: in one of the next blocks
    }
    send(c.id, c.value);
    if (c.id == 16000) m_inFrame = c.value != 0;
    for (Twice& w : m_twice)
      if (w.id == c.id) { w.due = !m_inFrame; w.value = c.value; w.at = 0; }
    if (c.id == 512 || c.id == 514) m_tempoSent = -1;   // the rig's own tempo, or its switch: the host's goes over it (SendHostTempo)
  }
  m_tail.store(t, std::memory_order_release);
}

void RackEngine::ShowKnobValue(const std::string& label, const std::string& value, const std::string& orig, float bar) {
  m_panel.ShowPopup(label, value, orig, bar);
  m_popupUntil = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
}

void RackEngine::RestoreProfile(const std::string& what) {
  // The DSP can do these too; written as values they are edits like any other, with UNDO (and sound the same, measured 2026-12-24)
  std::vector<std::pair<int, int>> w;
  auto copy = [&](int to, int from, int count = 1) { for (int i = 0; i < count; ++i) w.emplace_back(to + i, m_panel.Value(from + i)); };
  if (what == "Restore Gain") { copy(kGenericGain, 1293); copy(1286, 1294); }   // the Definition as well
  else if (what == "Restore Model") w = {{kAmpType, std::max(1, m_panel.Value(1297))}, {1299, m_panel.Value(1298)}};   // with its Gain Pot Reference
  else if (what == "Restore EQ") copy(1412, 1417, 5);
  else if (what == "Restore Reso.") copy(1547, 1549, 2);
  else {
    copy(1297, kAmpType);
    if (!m_panel.Value(1296)) { copy(1298, 1299); copy(1417, 1412, 5); }   // a protected profile keeps its gain and EQ
  }
  const bool changed = m_panel.ApplyValues(w, true);
  ShowKnobValue(what, changed ? "done" : "nothing to change");
}

std::string RackEngine::FormatValue(const char* path, int value) const {
  if (!m_fw.loaded()) return std::to_string(value);
  std::string s = m_panel.Format(path, value);
  return s.empty() ? std::to_string(value) : s;
}

void RackEngine::syncJacks() {
  static const int slots[] = {2 * 8 + 3, 1 * 8 + 1, 0, 6 * 8 + 7};
  for (int p = 0; p < kOutPairs; ++p) {
    const int out = p == 0 && Mode() == 4 ? std::min(PlugOutput(), 0) : PlugOutput(p);
    m_outSlots[p].store(out < 0 ? -1 : out == 1 && m_panel.Value(16284) ? 1 * 8 + 0 : slots[out & 3], std::memory_order_relaxed);   // Global/MonitorStereoEnable
  }
  m_altInput.store(m_panel.Value(16300) == 1, std::memory_order_relaxed);                                      // Global/InputSource
}

bool RackEngine::Idle(int settleMs) {
  syncJacks();
  if (m_perfScroll.on) {   // CC 48 / 49 held in performance mode
    const auto now = std::chrono::steady_clock::now();
    if (!Performing()) m_perfScroll.on = false;
    else if (now >= m_perfScroll.next) {
      perfPreselectStep(m_perfScroll.dir);
      m_perfScroll.next = now + std::chrono::milliseconds(200);
    }
  }
  {   // ResetVolumePedalTrigger: the wah pedal stops being the volume pedal (a wah came on, a link went off)
    const bool now = wahToVolumeRouting();
    if (m_wahToVolume && !now) {
      // VolPedRangeIsNotPositive And Volume lt 25p (Patch/VolumePedalRange < 8192, the volume below 4096) -> 4096
      const int range = m_panel.Value(nrpn("Patch/VolumePedalRange"), 0);
      if (range < 8192 && m_pedal[2] >= 0 && m_pedal[2] < 4096) sendPedal(7, 4096);
    }
    m_wahToVolume = now;
  }
  if (m_morphRamp.on) {   // CC 80 (morph button): ramp to the morph / base sound over the rig's Rise / Fall time
    const double t = std::chrono::duration<double>(now() - m_morphRamp.start).count();
    const double k = m_morphRamp.seconds > 0 ? std::max(0.0, std::min(1.0, t / m_morphRamp.seconds)) : 1.0;
    const int pos = m_morphRamp.from + (int)std::lround((m_morphRamp.to - m_morphRamp.from) * k);
    if (pos != m_morphPos) setMorph(pos);
    if (k >= 1.0) m_morphRamp.on = false;
  }
  if (m_tapRelease) { m_tapRelease = false; dspTap(false); }
  if (m_panel.State().lcd.home && m_panel.State().lcd.symbols != keyLook("Home").text) { m_panel.Refresh(); m_redraw = true; }
  pushUnsent();
  pollDsp();
  if (m_gainLate >= 0 && std::chrono::steady_clock::now() >= m_gainShown) onDspValue(kModelGain, std::exchange(m_gainLate, -1));
  if (m_prof.phase != ProfPhase::Off) {   // Send / Return meters, about 6 times a second
    const auto now = std::chrono::steady_clock::now();
    const double dt = std::chrono::duration<double>(now - m_meterAt).count();
    if (dt >= 0.15) {
      m_meterAt = now;
      auto db = [](float lin) { return lin > 1e-6f ? 20.f * std::log10(lin) : -120.f; };
      const float s = db(m_sendPk.exchange(0.f)), r = db(m_retPk.exchange(0.f));
      const float fall = (float)std::min(1.0, dt) * 30.f;   // dB per second
      const float ns = std::max(s, m_sendDb - fall), nr = std::max(r, m_retDb - fall);
      if ((int)ns != (int)m_sendDb || (int)nr != (int)m_retDb) { m_sendDb = ns; m_retDb = nr; updateProfilingView(); m_redraw = true; }
    }
  }
  if (m_prof.phase == ProfPhase::Measuring || m_prof.phase == ProfPhase::Refining || m_prof.phase == ProfPhase::Collecting) {
    const double sec = std::floor(std::chrono::duration<double>(std::chrono::steady_clock::now() - m_prof.t0).count());
    if (sec != m_prof.lastSec) { m_prof.lastSec = sec; updateProfilingView(); m_redraw = true; }
    // a result code without the profile data after it (the DSP did not send blobs): stop waiting
    if (m_prof.phase == ProfPhase::Collecting && sec > 90) noProfile(ProfPhase::Failed, -1);
  }
  if (!m_perfSet.empty() && std::chrono::steady_clock::now() - m_perfSetAt >= std::chrono::seconds(1)) storePerfSet();
  updateLights();
  keyHeld();
  if (const Module m = m_panel.OpenModule(); m != Module::Count && m != Module::Performance) { m_lastModule = m; m_lastPage = m_panel.Page(); }
  if (m_panel.PopupOpen() && std::chrono::steady_clock::now() >= m_popupUntil) {
    if (m_lockMode) ShowKnobValue("Lock", "press a module's key");
    else m_panel.HidePopup();
    m_redraw = true;
  }
  if (m_dlg == Dlg::Notice && std::chrono::steady_clock::now() >= m_noticeUntil) {
    m_dlg = Dlg::None;
    m_panel.CloseDialog();
    m_redraw = true;
  }
  if (m_pathChanged) {   // stored as a new file: the plugin saves the new path
    m_pathChanged = false;
    return true;
  }
  if (m_list != List::None && m_dlg == Dlg::None) {
    const auto rest = std::chrono::steady_clock::now() - m_listAt;
    if (m_listTurned && listAutoload() && rest >= std::chrono::milliseconds(settleMs)) { loadEntry(); m_redraw = true; }
    const bool closes = m_list == List::Views || m_list == List::Sorting || ((m_list == List::Rigs || m_list == List::Perfs) && listAutoload());
    if (closes && rest >= std::chrono::milliseconds(2500)) { closeList(); m_redraw = true; }
  }
  if (m_pendingRig.empty() || std::chrono::steady_clock::now() - m_pendingAt < std::chrono::milliseconds(settleMs))
    return false;
  const std::string target = m_pendingRig;
  m_pendingRig.clear();
  const bool force = m_forceReload;
  m_forceReload = false;
  if (target == m_settings.rigPath && !force) { m_dropChanges = false; return false; }
  if (IsFilePath(target) && !std::ifstream(target).good()) {   // deleted since it was listed: what plays goes on
    m_dropChanges = false;
    notice("Load", "cannot read " + target.substr(target.find_last_of("\\/") + 1));
    m_redraw = true;
    return false;
  }
  RackSettings s = m_settings;
  s.rigPath = target;
  ChangeRig(s);   // live into the running engine, or a re-warm
  return true;
}

void RackEngine::StepRig(int dir) {
  const std::string& from = IsFilePath(m_pendingRig) ? m_pendingRig
                            : !IsFilePath(m_settings.rigPath) ? m_browseRig : m_settings.rigPath;
  const size_t sep = from.find_last_of("\\/");
  if (sep == std::string::npos) return;
  const auto files = BrowseList();
  if (files.empty()) return;
  auto it = std::find(files.begin(), files.end(), from);
  // a rig outside the current filter: start from the first (or last) one in the list
  long idx = it == files.end() ? (dir > 0 ? 0 : (long)files.size() - 1) : (long)(it - files.begin()) + dir;
  idx = ((idx % (long)files.size()) + (long)files.size()) % (long)files.size();
  m_pendingRig = files[(size_t)idx];
  m_pendingAt = std::chrono::steady_clock::now();
  m_browsePos += dir;
}

std::string RackEngine::groupOf(const std::string& rig) const {
  const RigInfo& r = rigInfo(rig);
  switch (m_sort / 2) {
    case 1: return lower(r.author);
    case 2: return r.date.substr(0, 10);
    case 3: return lower(r.ampTag);
    case 4: return std::to_string(r.gain * 10 / 16384);
    default: return lower(r.name.substr(0, 1));
  }
}

int RackEngine::groupStart(const std::vector<std::string>& rigs, int at, int dir) const {
  const int n = (int)rigs.size();
  auto start = [&](int i) { while (i > 0 && groupOf(rigs[(size_t)i - 1]) == groupOf(rigs[(size_t)i])) --i; return i; };
  if (dir < 0) return start(at) != at ? start(at) : start((at + n - 1) % n);
  int i = at + 1;
  while (i < n && groupOf(rigs[(size_t)i]) == groupOf(rigs[(size_t)at])) ++i;
  return i % n;
}

void RackEngine::StepRigGroup(int dir) {
  const auto rigs = BrowseList();
  if (rigs.empty()) return;
  const auto it = std::find(rigs.begin(), rigs.end(), IsFilePath(m_pendingRig) ? m_pendingRig : m_settings.rigPath);
  SelectRig(rigs[it == rigs.end() ? 0 : (size_t)groupStart(rigs, (int)(it - rigs.begin()), dir)], true);
}

// ---- rig browser: filter and sort ------------------------------------------------------------------

namespace {
// filter codes this browser can evaluate: all, favourites, non-favourites, current author, bass, acoustic.
// "My Rigs" (3) needs the device owner's name and "Last Imported" (5) an import history -- skipped.
}  // namespace

// The view Last Imported: the names of the files the last import brought (or found there already), one per line; without the
// file, as after a restore on the device, all rigs.
const char* const kLastImported = "/Last Imported.txt";

void RackEngine::SetNames(const std::string& owner, const std::string& device) {
  m_owner = owner.empty() ? kOwner : owner;
  m_device = device.empty() ? kOwner : device;
  m_rigInfo.clear();   // the favourites are the owner's
}

void RackEngine::SetRigFilter(int code) {
  m_filter = code;
  updateBrowseTabs();
}

void RackEngine::SetRigSort(int code) {
  if (code < 0 || code > 9) return;
  m_sort = code;
  updateBrowseTabs();
}

const RackEngine::RigInfo& RackEngine::rigInfo(const std::string& path) const {
  auto it = m_rigInfo.find(path);
  if (it != m_rigInfo.end()) return it->second;
  RigInfo info;
  const size_t sep = path.find_last_of("\\/"), dot = path.find_last_of('.');
  info.name = IsPreviewPath(path) ? std::string("Rig Manager") : path.substr(sep + 1, dot == std::string::npos || dot < sep + 1 ? std::string::npos : dot - sep - 1);
  std::vector<uint8_t> bytes;
  const bool got = IsPreviewPath(path) ? (bytes = m_previewBytes, !bytes.empty()) : readFile(path, bytes);
  if (got) {
    const std::string fallback = info.name;
    info = InfoOf(bytes);
    if (info.name.empty()) info.name = fallback;
  }
  return m_rigInfo.emplace(path, std::move(info)).first->second;
}

RackEngine::RigInfo RackEngine::InfoOf(const std::vector<uint8_t>& bytes) const {
  RigInfo info;
  KiprRig rig;
  std::string err;
  if (m_fw.loaded() && LooksLikeKipr(bytes) && ParseKipr(bytes, rig, err)) {
    std::string cab;
    for (const auto& kv : rig.strings) {
      const std::string p = m_fw.stringParam(kv.first);
      if (p == "Patch/Name" && !kv.second.empty()) info.name = kv.second;
      else if (p == "Patch/Tag/Author") info.author = kv.second;
      else if (p == "Patch/Tag/Date") info.date = kv.second;
      else if (p == "Patch/Tag/Comment") info.comment = kv.second;
      else if (p == "Patch/Tag/Favourite") info.favourite = ownersTag(kv.second);   // rig packs come with their author's name in it
      else if (p == "Stack/Amp/NameTag") info.amp = kv.second;
      else if (p == "Stack/Cabinet/NameTag") cab = kv.second;
    }
    info.ampTag = info.amp;
    info.cabTag = cab;
    info.amp += "/" + cab;   // the device sorts by amp, then cabinet ("Amp/C...")
    int v;
    if (nrpn("Stack/Amp/Gain") >= 0 && rig.value(nrpn("Stack/Amp/Gain"), v)) info.gain = v;
    if (nrpn("Patch/Category1") >= 0 && rig.value(nrpn("Patch/Category1"), v)) info.category = v;
  }
  return info;
}

std::vector<std::string> RackEngine::BrowseList() const {
  const std::string from = !IsFilePath(m_settings.rigPath) ? m_browseRig : m_settings.rigPath;
  const std::string folder = browseFolder();
  if (folder.empty()) return {};
  std::vector<std::string> files = listRigFiles(folder);
  const std::string author = lower(rigInfo(from).author);
  std::set<std::string> imported;
  std::ifstream last(folder + kLastImported, std::ios::binary);
  for (std::string line; m_filter == 5 && std::getline(last, line);) imported.insert(folder + "/" + line);
  files.erase(std::remove_if(files.begin(), files.end(), [&](const std::string& f) {
    const RigInfo& r = rigInfo(f);
    switch (m_filter) {
      case 1: return !r.favourite;
      case 2: return r.favourite;
      case 3: return r.author != m_owner;
      case 4: return lower(r.author) != author;
      case 5: return !imported.empty() && !imported.count(f);
      case 6: return r.category != 2;
      case 7: return r.category != 3;
      default: return false;
    }
  }), files.end());
  // sorter codes come in pairs: key = code / 2 (name, author, date, amp/cab, gain); even = descending
  const int key = m_sort / 2;
  const bool desc = m_sort % 2 == 0;
  std::stable_sort(files.begin(), files.end(), [&](const std::string& a, const std::string& b) {
    const RigInfo &ra = rigInfo(a), &rb = rigInfo(b);
    int c = 0;
    switch (key) {
      case 1: c = lower(ra.author).compare(lower(rb.author)); break;
      case 2: c = ra.date.compare(rb.date); break;   // "YYYY-MM-DD hh:mm"
      case 3: c = lower(ra.amp).compare(lower(rb.amp)); break;
      case 4: c = ra.gain < rb.gain ? -1 : ra.gain > rb.gain ? 1 : 0; break;
      default: break;
    }
    if (desc) c = -c;
    if (c == 0) c = lower(ra.name).compare(lower(rb.name)) * (key == 0 && desc ? -1 : 1);
    if (c == 0) c = a.compare(b);
    return c < 0;
  });
  return files;
}

void RackEngine::CycleRigFilter() {
  const auto* l = m_fw.listEntries("FilterList");
  if (!l || l->empty()) return;
  size_t i = 0;
  while (i < l->size() && (*l)[i].first != m_filter) ++i;
  m_filter = (*l)[(i + 1) % l->size()].first;
  updateBrowseTabs();
}

void RackEngine::CycleRigSort() {
  const auto* l = m_fw.listEntries("SortList");
  if (!l || l->empty()) return;
  size_t i = 0;
  while (i < l->size() && (*l)[i].first != m_sort) ++i;
  m_sort = (*l)[(i + 1) % l->size()].first;
  updateBrowseTabs();
}

void RackEngine::updateBrowseTabs() {
  auto label = [&](const char* list, int v) -> std::string {
    if (const auto* l = m_fw.listEntries(list))
      for (const auto& e : *l) if (e.first == v) return e.second;
    return {};
  };
  m_panel.SetBrowseTabs({label("FilterList", m_filter), label("SortList", m_sort), {},
                         CanStore() ? m_fw.uiText(ArmDisplay::UiText::StoreSnapshot) : std::string()});
}

// ---- the windows of BROWSE and TYPE ------------------------------------------------------------------

std::vector<std::pair<int, std::string>> RackEngine::choices(List l) const {
  std::vector<std::pair<int, std::string>> out;
  if (const auto* e = m_fw.listEntries(l == List::Views ? "FilterList" : "SortList")) out = *e;
  return out;
}

int RackEngine::listSize() const {
  switch (m_list) {
    case List::Rigs: case List::Snapshots: return (int)m_rigs.size();
    case List::Perfs: case List::Arrange: return (int)m_perfLib.size();
    case List::PerfTags: case List::RigTags: case List::Names: return (int)m_tags.size();
    case List::Views: case List::Sorting: return (int)choices(m_list).size();
    case List::Parts: return (int)(fromRigs() ? m_rigs.size() : m_presets.size());
    default: return (int)m_presets.size();
  }
}

// What a module's presets are called and where they are: the table of the user's F/factory.db with the firmware's, the string with
// a preset's name in it (for an effect also the number of its type), the folder of the user's own. table = nullptr: it has none.
namespace {
bool isStomp(Module m) { return (m >= Module::StompA && m <= Module::StompD) || (m >= Module::X && m <= Module::Reverb); }
struct PresetKind { const char* title; const char* table = nullptr; int name = 0; const char* folder = nullptr; };
PresetKind presetKind(Module m) {
  switch (m) {
    case Module::Amp: return {"Amplifier", "amps", 1280, "Amplifiers"};
    case Module::Cab: return {"Cabinet", "cabs", 1536, "Cabinets"};
    case Module::Stack: return {"Stack", "stacks", 577, "Stacks"};
    case Module::Input: return {"Input", "inputs", 1152, "Inputs"};
    case Module::Output: return {"Output", "outputs", 16268, "Outputs"};
    case Module::Scales: return {"User Scales", "scales", 579, "User Scales"};
    default: return {"", isStomp(m) ? "stomps" : nullptr, 6400, "Effects"};
  }
}
}  // namespace

Module RackEngine::presetModule() const { return m_panel.OpenModule() == Module::Eq ? Module::Amp : m_panel.OpenModule(); }
bool RackEngine::fromRigs() const { return m_fromRigs && hasProfile(presetModule()); }

std::string RackEngine::presetFolder(Module m) const {
  const std::string dir = browseFolder();
  return dir.empty() ? dir : dir + "/Presets/" + presetKind(m).folder;
}

const std::vector<RackEngine::Preset>& RackEngine::factoryPresets(Module m) {
  const PresetKind kind = presetKind(m);
  if (m_factoryDir != m_settings.fwDir) { m_factoryDir = m_settings.fwDir; m_factory.clear(); }
  std::vector<Preset>& factory = m_factory[kind.name];
  std::string err;
  MiniSqlite db;
  if (factory.empty() && db.open(m_settings.fwDir + "/F/factory.db", err))
    db.scan(kind.table, [&](int64_t, const std::vector<SqlValue>& c) {
      Preset p;
      KiprRig r;
      if (c.size() < 4) return;   // id, two dates, the events
      p.rig = PerformanceLibrary::WrapRigTrack(c[3].b.data(), c[3].b.size());
      if (!ParseKipr(p.rig, r, err)) return;
      p.name = r.strings[kind.name];
      if (isStomp(m)) r.value(kind.name, p.type);
      factory.push_back(std::move(p));
    });
  return factory;
}

std::vector<RackEngine::Preset> RackEngine::Presets(Module m) {
  if (m == Module::Count) m = presetModule();
  const bool fx = kindOf(m) == ClipKind::Stomp;
  std::vector<Preset> out;
  if (!presetKind(m).table) return out;
  const int name = presetKind(m).name;
  std::string err;
  const std::vector<Preset>& factory = factoryPresets(m);
  std::vector<Preset> found;
  for (const std::string& f : listRigFiles(presetFolder(m))) {
    Preset p;
    KiprRig r;
    std::vector<uint8_t> b;
    if (!readFile(f, b) || !ParseKipr(b, r, err)) continue;
    p.file = f;
    p.name = f.substr(f.find_last_of("\\/") + 1);
    p.name.erase(p.name.find_last_of('.'));
    if (fx) r.value(name, p.type);
    found.push_back(std::move(p));
  }
  found.insert(found.end(), factory.begin(), factory.end());
  std::stable_sort(found.begin(), found.end(), [](const Preset& a, const Preset& b) {
    return a.file.empty() != b.file.empty() ? b.file.empty() : lower(a.name) < lower(b.name);
  });
  m_presets.clear();
  const auto* types = m_fw.listEntries(m >= Module::X ? "ClassicTypesStereo" : "ClassicTypes");
  if (!fx) out.swap(found);
  else if (types)
    for (const auto& t : *types) {
      out.push_back({t.first, t.second, {}, {}});
      for (const Preset& p : found) if (p.type == t.first) out.push_back(p);
    }
  const auto last = m_preset.find(m);
  const int type = fx ? m_panel.Value(m_panel.StompTypeNrpn(), 0) : 0;
  if (last != m_preset.end())
    for (Preset& p : out) p.loaded = !p.isDefault() && p.type == type && p.name == last->second.name && p.file == last->second.file && p.rig == last->second.rig;   // two cabinets have the same name
  return out;
}

void RackEngine::openList(List l) {
  // the strings of a performance / a rig with the names they have on the device's tag pages
  static const std::vector<std::pair<int, std::string>> kPerfTags = {
      {16384, "Name"}, {16408, "Author"}, {16407, "Comment"}, {16385, "Slot 1"}, {16386, "Slot 2"}, {16387, "Slot 3"}, {16388, "Slot 4"}, {16389, "Slot 5"}};
  static const std::vector<std::pair<int, std::string>> kRigTags = {
      {1, "Rig Name"}, {2, "Rig Author"}, {4, "Rig Comment"}, {16, "Amp Name"}, {17, "Amp Author"}, {20, "Amp Location"}, {21, "Amp Manufacturer"},
      {24, "Amp Model"}, {27, "Amp Year"}, {25, "Amp Channel"}, {26, "Pickup Type"}, {22, "Amp Comment"}, {32, "Cabinet Name"}, {33, "Cab Author"},
      {36, "Cab Location"}, {37, "Cab Manufacturer"}, {42, "Cabinet Model"}, {44, "Speaker Manuf."}, {45, "Speaker Model"}, {41, "Speaker Config."},
      {38, "Mic Model"}, {40, "Mic Position"}, {39, "Cab Comment"}};
  m_list = l;
  m_listUndo = m_listTurned = m_byType = m_moving = false;
  m_listAt = std::chrono::steady_clock::now();
  m_rigs.clear();
  m_presets = l == List::Effects || (l == List::Parts && !fromRigs()) ? Presets() : std::vector<Preset>();
  m_cursor = 0;
  auto find = [this](const auto& list, const auto& is) {
    for (size_t i = 0; i < list.size(); ++i) if (is(list[i])) { m_cursor = (int)i; return true; }
    return false;
  };
  if (l == List::Rigs || (l == List::Parts && fromRigs())) {
    m_rigs = BrowseList();
    const std::string at = IsFilePath(m_pendingRig) ? m_pendingRig : m_settings.rigPath, name = RigName();
    if (!find(m_rigs, [&](const std::string& f) { return f == at; }) && !find(m_rigs, [&](const std::string& f) { return rigInfo(f).name == name; }))
      find(m_rigs, [&](const std::string& f) { return f == m_browseRig; });
  } else if (l == List::Perfs || l == List::Arrange) {
    Performances();
    m_cursor = m_perfIndex;
  } else if (tagList()) {
    m_tags = l == List::PerfTags ? kPerfTags : l == List::RigTags ? kRigTags : std::vector<std::pair<int, std::string>>{{200001, "Owner Name"}, {200000, "Device Name"}};
    if (l == List::RigTags) {   // from RIG all of them, from AMP and CABINET their own
      const Module m = m_panel.OpenModule();
      const int from = m == Module::Cab ? 32 : m == Module::Amp || m == Module::Eq ? 16 : 0, to = from ? from + 16 : 48;
      m_tags.erase(std::remove_if(m_tags.begin(), m_tags.end(), [&](const auto& t) { return t.first < from || t.first >= to || !m_rig.strings.count(t.first); }), m_tags.end());
    }
    else if (l == List::PerfTags) m_cursor = 3 + m_perfSlot;
  } else if (l == List::Views || l == List::Sorting) {
    find(choices(l), [&](const auto& e) { return e.first == (l == List::Views ? m_filter : m_sort); });
  } else if (l == List::Snapshots) {
    m_rigs = listRigFiles(browseFolder() + "/Snapshots");
    std::sort(m_rigs.begin(), m_rigs.end(), [](const std::string& a, const std::string& b) { return takenAt(a) > takenAt(b); });
  } else if (l != List::None) {
    const int type = l == List::Effects ? m_panel.Value(m_panel.StompTypeNrpn(), 0) : 0;
    if (!find(m_presets, [](const Preset& p) { return p.loaded; })) find(m_presets, [&](const Preset& p) { return p.type == type; });
  }
  showList();
}

void RackEngine::closeList() {
  if (m_list == List::None) return;
  m_list = List::None;
  m_listUndo = false;
  m_panel.SetList({});
}

bool RackEngine::listAutoload() const {
  if (m_list == List::Rigs || m_list == List::Perfs || m_list == List::Snapshots) return m_panel.Value(nrpn("System/RigBrowseAutoload"), 1) != 0;
  return m_byType ? m_autoType : m_autoPreset;
}

void RackEngine::moveCursor(int to, bool byType) {
  const int n = listSize();
  if (n == 0) return;
  if (m_moving) {
    to = std::max(m_list == List::PerfTags ? 3 : 0, std::min(n - 1, to));
    if (m_list == List::PerfTags ? !MoveSlot(m_perfIndex, m_cursor - 3, to - 3, false) : !MovePerformance(m_cursor, to)) return;
  }
  m_cursor = (to % n + n) % n;
  m_byType = byType;
  m_listTurned = true;
  m_listAt = std::chrono::steady_clock::now();
  if (m_list == List::Views || m_list == List::Sorting) {   // these take effect at once
    m_listTurned = false;
    const int code = choices(m_list)[(size_t)m_cursor].first;
    if (m_list == List::Views) SetRigFilter(code);
    else SetRigSort(code);
  }
  showList();
}

// Effects: to the heading of the next / previous type, or of the first type of the next / previous category
void RackEngine::moveType(int dir, bool category) {
  const int n = (int)m_presets.size();
  if (n == 0) return;
  auto key = [&](int i) { const int t = m_presets[(size_t)i].type; return category ? m_fw.listText("ClassicCategoryList", t) : std::to_string(t); };
  auto start = [&](int i) { while (i > 0 && key(i - 1) == key(i)) --i; return i; };
  int i = start(m_cursor);
  if (dir > 0) { while (i < n && key(i) == key(m_cursor)) ++i; }
  else i = start((i + n - 1) % n);
  moveCursor(i, true);
}

// BROWSE and TYPE: the first turn opens the window that goes with the page, the next ones move in it
void RackEngine::turnList(bool type, int dir) {
  const Module open = m_panel.OpenModule();
  if (m_dlg == Dlg::Notice) handleDialog(RackButton::Exit);
  if ((Mode() != 2 && Mode() != 3) || m_dlg != Dlg::None || m_fxPage >= 0) return;
  List l = List::None;
  if (m_list == List::Views || m_list == List::Sorting || m_list >= List::Arrange) l = m_list;   // opened by a key: either knob
  else if (open == Module::Count) l = !type ? List::Rigs : Mode() == 3 ? List::Perfs : List::Views;
  else if (kindOf(open) == ClipKind::Stomp) l = List::Effects;
  else if (!type && presetKind(presetModule()).table) l = List::Parts;
  if (l == List::None) return;
  if (l != m_list) openList(l);
  else if (type && l == List::Effects) moveType(dir, m_byCategory);
  else moveCursor(m_cursor + dir);
}

void RackEngine::showList() {
  using T = ArmDisplay::UiText;
  using Row = ListView::Row;
  ListView v;
  const int n = listSize(), page = m_cursor / 8 * 8;
  auto box = [](bool on) { return (uint8_t)(on ? 4 : 3); };
  auto name = [this](int i) -> Row {
    if (m_list == List::Rigs || m_list == List::Snapshots || (m_list == List::Parts && fromRigs())) return {rigInfo(m_rigs[(size_t)i]).name};
    if (m_list == List::Perfs || m_list == List::Arrange) return {std::to_string(i + 1) + "  " + m_perfLib.at((size_t)i).name};
    if (tagList()) return {m_tags[(size_t)i].second + ": " + tagText(m_tags[(size_t)i].first)};
    const Preset& p = m_presets[(size_t)i];
    return {p.name, p.isDefault(), !p.rig.empty()};
  };
  if (m_list == List::Views || m_list == List::Sorting) {
    v.kind = ListView::Box;
    v.title = m_list == List::Views ? "Views" : "Sorting";
    v.key = m_list == List::Views ? 0 : 1;
    const auto all = choices(m_list);
    const int first = std::max(0, std::min(m_cursor - 3, n - 6));
    for (int i = first; i < std::min(n, first + 6); ++i) v.rows[0].push_back({all[(size_t)i].second});
    v.sel = m_cursor - first;
    m_panel.SetList(v);
    return;
  }
  const bool parts = m_list == List::Parts, waits = m_listTurned && !listAutoload();
  const Module pm = presetModule();
  const Preset* p = m_list == List::Effects || (parts && !fromRigs()) ? (m_cursor < (int)m_presets.size() ? &m_presets[(size_t)m_cursor] : nullptr) : nullptr;
  if (m_list == List::Effects) {
    v.kind = ListView::Columns;
    v.sel = 1;   // the marked entry stays there, the columns move
    if (p) {
      std::vector<std::string> cats;
      std::vector<int> types;
      for (const Preset& q : m_presets) {
        const std::string c = m_fw.listText("ClassicCategoryList", q.type);
        if (cats.empty() || cats.back() != c) cats.push_back(c);
        if (types.empty() || types.back() != q.type) types.push_back(q.type);
      }
      const int c = (int)(std::find(cats.begin(), cats.end(), m_fw.listText("ClassicCategoryList", p->type)) - cats.begin());
      const int t = (int)(std::find(types.begin(), types.end(), p->type) - types.begin());
      auto wrap = [](int i, size_t size) { return (size_t)((i + (int)size) % (int)size); };
      const char* names = m_panel.OpenModule() >= Module::X ? "ClassicTypesStereo" : "ClassicTypes";
      for (int k = -1; k < 3; ++k) {
        v.rows[0].push_back({cats[wrap(c + k, cats.size())]});
        v.rows[1].push_back({m_fw.listText(names, types[wrap(t + k, types.size())])});
        v.rows[2].push_back(name((int)wrap(m_cursor + k, m_presets.size())));
      }
    }
    const bool typeWaits = waits && m_byType;
    v.soft = {{m_byCategory ? "-> Type" : "<- Category", typeWaits ? "Load Type" : "Auto Type", {},
               waits && !m_byType ? (p && p->isDefault() ? "Load Defaults" : "Load Preset") : "Autoload"}};
    v.icon = {{0, typeWaits ? (uint8_t)0 : box(m_autoType), 0, waits && !m_byType ? (uint8_t)0 : box(m_autoPreset)}};
  } else {
    v.kind = ListView::Names;
    v.count = n ? std::to_string(m_cursor + 1) + " of " + std::to_string(n) : std::string();
    v.sel = n ? m_cursor - page : -1;
    for (int i = page; i < std::min(n, page + 8); ++i) v.rows[0].push_back(name(i));
    if (tagList()) {
      const int slot = m_list == List::PerfTags ? m_cursor - 3 : -1;
      const Module m = m_panel.OpenModule();
      v.title = m_list == List::RigTags ? (m == Module::Cab ? "Cabinet Tags" : m == Module::Amp || m == Module::Eq ? "Amp Tags" : "Rig Tags")
                : m_list == List::Names ? "Edit Owner" : "Edit Performance";
      v.soft = {{slot < 0 ? "Edit" : "Rename Slot", {}, {}, {}}};
      if (slot >= 0) v.soft = {{v.soft[0], "Use Rig Name", "Move Slot", slot ? "Slot Enabled" : ""}};
      v.softOn[2] = m_moving;
      v.icon[3] = slot >= 0 ? box(m_perfLib.at((size_t)m_perfIndex).slotOn[(size_t)slot]) : (uint8_t)0;
      m_panel.SetList(v);
      return;
    }
    if (m_list == List::Perfs || m_list == List::Arrange) {
      v.title = m_list == List::Arrange ? "Arrange Performances" : "Browse Performances";
      v.info.push_back({"Slots", true});
      if (n) for (const auto& s : m_perfLib.at((size_t)m_cursor).slots) v.info.push_back({s.rig.empty() ? "-" : s.name});
      if (m_list == List::Arrange) {
        v.soft[0] = "Move";
        v.softOn[0] = m_moving;
        m_panel.SetList(v);
        return;
      }
    } else {
      v.title = parts ? presetKind(pm).title + std::string(fromRigs() ? " From Rigs" : pm == Module::Scales ? "" : " Presets")
                      : m_list == List::Snapshots ? "Browse Snapshots" : "Browse Rigs";
      if (parts && !fromRigs() && !n) v.info = {{"none yet", true}, {"STORE makes one"}};
      if (p && hasProfile(pm)) {   // what the preset says about its amplifier / cabinet
        std::vector<uint8_t> file;
        KiprRig k;
        std::string err;
        const bool amp = pm != Module::Cab;
        const int tag = amp ? 16 : 32;   // its first string: the name; then author, date; manufacturer and model
        if (!p->file.empty()) readFile(p->file, file);
        ParseKipr(p->file.empty() ? p->rig : file, k, err);
        v.info = {{"Author", true}, {k.strings[tag + 1]}, {"Date", true}, {k.strings[tag + 2]},
                  {amp ? "Amplifier" : "Cabinet", true}, {k.strings[tag + 5]}, {k.strings[tag + (amp ? 8 : 10)]}};
        if (pm == Module::Stack) v.info = {{"Author", true}, {k.strings[17]}, {"Amp/Cab", true}, {k.strings[16]}, {k.strings[32]}};
      } else if (n && !p) {
        const std::string& f = m_rigs[(size_t)m_cursor];
        const RigInfo& r = rigInfo(f);
        const bool snap = m_list == List::Snapshots;
        std::string date = snap ? takenAt(f).substr(0, 16) : r.date;   // the hour and the minute: 19-05 in a file's name
        if (snap && date.size() > 13) date[13] = ':';
        v.info = {{"Author", true}, {r.author}, {snap ? "Taken" : "Date", true}, {date}, {"Amp/Cab", true}, {r.ampTag}, {r.cabTag}};
      }
    }
    const bool rigs = m_list == List::Rigs;
    if (rigs) {
      v.soft = {{m_fw.listText("FilterList", m_filter), m_fw.listText("SortList", m_sort), n ? m_fw.uiText(T::Delete) : std::string(), {}}};
      v.icon = {{1, 2, 0, 0}};
    } else if (parts && hasProfile(pm)) {
      v.soft = {{"Presets", "From Rigs", {}, {}}};
      v.softOn = {{!m_fromRigs, m_fromRigs, false, false}};
    } else if (m_list == List::Snapshots && n) {
      v.soft = {{"Delete All", {}, m_fw.uiText(T::Delete), {}}};
    }
    v.soft[3] = !waits ? "Autoload" : p ? "Load Preset" : "Load";
    v.icon[3] = waits ? (uint8_t)0 : box(listAutoload());
  }
  if (p && !p->file.empty()) v.soft[2] = "Delete Preset";
  m_panel.SetList(v);
}

// The entry under the cursor is loaded. What this window loaded before goes: all that is tried here is one step of UNDO.
void RackEngine::loadEntry() {
  m_listTurned = false;
  const Module m = m_panel.OpenModule();
  const size_t at = (size_t)m_cursor;
  std::vector<uint8_t> b;
  KiprRig r;
  std::string err;
  if (listSize() == 0) return;
  if (m_list != List::Rigs && m_panel.Changes() != m_listChanges) m_listUndo = false;
  if (m_list == List::Perfs) selectPerf(m_cursor, firstRig(m_cursor), false);
  else if (m_list == List::Rigs && Mode() != 3) SelectRig(m_rigs[at]);
  else if (m_list == List::Rigs || m_list == List::Snapshots) {
    if (!readFile(m_rigs[at], b) || !ParseKipr(b, r, err)) notice("Load", "cannot read " + m_rigs[at]);
    else if (Mode() == 3) {   // PERFORM: into the slot, as a change of the performance that is not stored yet
      replaceRig({b, {}, {}, true});
      m_listUndo = true;
    } else PreviewRig(b);     // a snapshot is no rig of the browser: played, STORE makes it one
  } else if (m_list == List::Parts) {
    const bool values = !hasProfile(presetModule());
    if (values && m_listUndo) m_panel.Undo();
    m_error.clear();
    const bool ok = fromRigs() ? SwapProfile(m_rigs[at], presetModule()) : LoadPreset(m_presets[at]);
    m_listUndo = ok || (m_listUndo && !values);
    if (!m_error.empty()) notice("Load", m_error);
  } else if (m_list == List::Effects) {
    if (m_listUndo) m_panel.Undo();
    m_listUndo = m_byType ? m_panel.SetType(m_presets[at].type, true) : LoadPreset(m_presets[at]);
    if (m_byType) m_preset.erase(m);
  }
  m_listChanges = m_panel.Changes();
  showList();
}

bool RackEngine::LoadPreset(const Preset& p, Module m) {
  if (m == Module::Count) m = presetModule();
  if (p.isDefault()) {
    m_preset.erase(m);
    return m_panel.SetType(p.type);
  }
  std::vector<uint8_t> file;
  Part part;
  KiprRig own;
  std::string err;
  int version = 0;
  if (!p.file.empty() && readFile(p.file, file) && ParseKipr(file, own, err) && own.value(kRigVersion, version))
    if (std::vector<uint8_t> now; WriteKipr(file, {{kRigVersion, kRigVersionNow}}, {}, now, err)) file.swap(now);   // ours are never older (UpdateKipr put a chorus' Stereo back)
  if (!takePart(isStomp(m) ? Module::StompA : m, p.file.empty() ? p.rig : file, part)) { m_error = "cannot read the preset"; return false; }
  if (!part.blobs.empty() && !putPart(m, part)) { m_error = "not possible: the rig's profile is in the old format"; return false; }
  if (m == Module::Stack) { m_preset.erase(Module::Amp); m_preset.erase(Module::Cab); }
  else if (hasProfile(m)) m_preset.erase(Module::Stack);
  m_preset[m] = p;
  return !part.blobs.empty() || m_panel.ApplyValues(partValues(m, part), true);
}

bool RackEngine::LoadStompFile(int slot, std::vector<uint8_t> file) {
  constexpr Module kSlot[] = {Module::StompA, Module::StompB, Module::StompC, Module::StompD, Module::X, Module::Mod, Module::Delay, Module::Reverb};
  const auto a = m_panel.ModuleUnit(Module::StompA);
  if (slot < 1 || slot > 8 || a.empty() || file.size() < 18) return false;
  file[0] = file[14] = 'K';   // "MThd", "MTrk": our files say "KThd", "KTrk"
  KiprRig r;
  std::string err;
  int v = 0;
  if (!ParseKipr(file, r, err) || !r.value(a[0], v)) return false;   // no Stomp A unit in it: it would empty the slot
  if (!r.value(kRigVersion, v) && !r.value(0x4C00, v))   // no version: what the app has in a slot now, not an old file (UpdateKipr)
    if (std::vector<uint8_t> now; WriteKipr(file, {{kRigVersion, kRigVersionNow}}, {}, now, err)) file.swap(now);
  Part part;
  if (!takePart(Module::StompA, file, part)) return false;
  const Module m = kSlot[slot - 1];
  m_preset.erase(m);
  m_panel.ApplyValues(partValues(m, part), true);
  return true;
}

std::string RackEngine::tagText(int id) const {
  if (m_list == List::PerfTags) {
    if (id >= 16385 && id <= 16389) return m_panel.State().lcd.perfSlot[(size_t)id - 16385];
    return PerfBank::MetaString(m_perfLib.at((size_t)m_perfIndex).meta, id);
  }
  if (m_list == List::Names) return id == 200001 ? m_owner : m_device;
  return rigTag(id);
}

std::string RackEngine::rigTag(int id) const {
  const auto e = m_stringEdits.find(id), s = m_rig.strings.find(id);
  return e != m_stringEdits.end() ? e->second : s != m_rig.strings.end() ? s->second : std::string();
}

bool RackEngine::TextWanted(std::string& text) {
  if (!m_typing) return false;
  m_typing = false;
  text = m_typed;
  return true;
}

void RackEngine::TextEntered(const std::string& text) {
  if (!IsRigText(text)) { notice("not stored", kRigTextOnly); return; }
  if (text.empty()) {   // a comment or an author can be taken away, a name cannot
    const int id = m_dlg == Dlg::Name || !tagList() ? 1 : m_tags[(size_t)m_cursor].first;
    if (id == 1 || (id >= 16384 && id <= 16389)) return;
  }
  if (m_dlg == Dlg::Name) {
    m_typed = text;
    showName();
  } else if (tagList()) {   // written at once, a slot rig's kept for STORE (like RenameRig)
    const int id = m_tags[(size_t)m_cursor].first;
    if (text == tagText(id)) return;
    if (m_list == List::Names) {
      SetNames(id == 200001 ? text : m_owner, id == 200001 ? m_device : text);
      m_namesChanged = true;
      showList();
      return;
    }
    const bool ok = m_list == List::PerfTags ? SetPerformanceString(m_perfIndex, id, text)
                    : ownFile() ? SetRigFileTag(m_settings.rigPath, id, text, m_error) : SetRigString(id, text);
    if (!ok) notice("not stored", m_error);
    showList();
  }
}

// A key while a window is open. False: it does what it always does (the window has closed, unless it is ON/OFF).
bool RackEngine::listButton(RackButton b) {
  using B = RackButton;
  if (m_list == List::None) return false;
  const bool box = m_list == List::Views || m_list == List::Sorting, fx = m_list == List::Effects, rigs = m_list == List::Rigs;
  const bool snaps = m_list == List::Snapshots;
  const bool tags = tagList(), arrange = m_list == List::Arrange;
  if (arrange && b == B::Copy) {
    m_perfClip.reset(new Performance(m_perfLib.at((size_t)m_cursor)));
    notice("Copy Performance", m_perfClip->name);
    return true;
  }
  if (arrange && b == B::Paste && m_perfClip) {
    const bool ok = putPerformance(m_cursor, *m_perfClip);
    showList();
    notice(ok ? "Paste Performance" : "not stored", ok ? m_perfClip->name : m_error);
    return true;
  }
  const int rigCode = nrpn("System/RigBrowseAutoload");
  switch (b) {
    case B::Exit: closeList(); return true;
    case B::RigUp: moveCursor(m_cursor - 1); return true;
    case B::RigDown: moveCursor(m_cursor + 1); return true;
    case B::RigLeft: case B::RigRight: {
      const int dir = b == B::RigLeft ? -1 : 1;
      if (fx) moveType(dir, true);
      else moveCursor(m_cursor + dir * (box ? 1 : 4));   // the other column
      return true;
    }
    case B::PageLeft: case B::PageRight: {
      const int dir = b == B::PageLeft ? -1 : 1;
      if (fx) moveType(dir, false);
      else if (rigs && !m_rigs.empty()) moveCursor(groupStart(m_rigs, m_cursor, dir));
      else moveCursor(m_cursor + dir * (box ? 1 : 8));
      return true;
    }
    case B::OnOff: return false;
    case B::Soft1: case B::Soft2: case B::Soft3: case B::Soft4: break;
    default: closeList(); return false;
  }
  const int k = (int)b - (int)B::Soft1;
  if (box) {
    if (k > 1) { closeList(); return false; }   // the page's own key
    const List l = k ? List::Sorting : List::Views;
    if (l == m_list) moveCursor(m_cursor + 1);
    else openList(l);
    return true;
  }
  if (m_panel.State().lcd.softButton[(size_t)k].empty()) return true;
  m_listAt = std::chrono::steady_clock::now();
  if (tags || arrange) {
    const int slot = m_cursor - 3;
    if (arrange || k == 2) m_moving = !m_moving;
    else if (k == 3) { if (slot > 0 && !ToggleSlot(m_perfIndex, slot)) notice("Slot Enabled", m_error); }
    else if (k == 0) { m_typed = tagText(m_tags[(size_t)m_cursor].first); m_typing = true; }
    else {   // the name of the rig in it
      const std::vector<uint8_t>* changed = changedRig(slot);
      std::vector<uint8_t> rig = changed ? *changed : m_perfLib.at((size_t)m_perfIndex).slots[(size_t)slot].rig;
      if (rig.empty()) readFile(m_settings.fwDir + "/F/init.kipr", rig);
      SetPerformanceString(m_perfIndex, 16385 + slot, InfoOf(rig).name);
    }
  } else if (k == 3) {
    if (m_listTurned && !listAutoload()) loadEntry();
    else if (rigs || snaps || m_list == List::Perfs) m_panel.SetGlobal(rigCode, listAutoload() ? 0 : 1);
    else m_autoPreset = !m_autoPreset;
  } else if (k == 2 || snaps) {
    m_deletePath = k == 0 ? std::string() : rigs || snaps ? m_rigs[(size_t)m_cursor] : m_presets[(size_t)m_cursor].file;
    m_dlg = Dlg::ConfirmDelete;
    m_panel.ShowDialog(m_fw.uiText(ArmDisplay::UiText::DeleteItemQ),
                       k == 0 ? "all " + std::to_string(m_rigs.size()) + " snapshots" : rigs || snaps ? rigInfo(m_deletePath).name : m_presets[(size_t)m_cursor].name,
                       {m_fw.uiText(ArmDisplay::UiText::Yes), {}, {}, m_fw.uiText(ArmDisplay::UiText::No)});   // not where Delete was
    return true;
  } else if (rigs) {
    const std::string at = m_rigs.empty() ? std::string() : m_rigs[(size_t)m_cursor];
    if (k == 0) CycleRigFilter(); else CycleRigSort();
    m_rigs = BrowseList();
    const auto it = std::find(m_rigs.begin(), m_rigs.end(), at);
    m_cursor = it == m_rigs.end() ? 0 : (int)(it - m_rigs.begin());
  } else if (fx && k == 0) {
    m_byCategory = !m_byCategory;
  } else if (fx) {
    if (m_listTurned && m_byType && !m_autoType) loadEntry();
    else m_autoType = !m_autoType;
  } else {
    m_fromRigs = k == 1;
    openList(List::Parts);
  }
  showList();
  return true;
}

// ---- mode knob, tuner -------------------------------------------------------------------------------

void RackEngine::SetMode(int mode) {
  closeList();
  setLockMode(false);
  if (m_fxPage >= 0) OpenEffectButtonPage(-1);
  const int before = Mode();
  m_mode.store(mode, std::memory_order_relaxed);
  const int nSel = nrpn("Global/Tuner/TunerSelected");
  if (nSel >= 0 && (before == 1) != (mode == 1)) m_panel.SetGlobal(nSel, mode == 1 ? 1 : 0);
  // PROFILER: entering arms the DSP's profiling (Profiling/ProfilerArmed, as the device's ModeSwitch_Profiling
  // macro does); leaving stops a measurement / refinement and disarms (ModeSwitch_Browse: StopStart = 0,
  // PostProfiling = 0, ProfilerArmed = 0). A new profile stays in the engine (and STORE can still write it)
  // until the rig changes.
  if (mode != 4 && before == 4) {
    if (m_prof.before) {
      sendNrpn(16067, 0);
      noProfile(ProfPhase::Off, 16);
    }
    muteReference(false);
    if (m_prof.phase == ProfPhase::Refining) sendNrpn(16068, 0);   // only then: right after a Direct Amp profile it silenced the DSP for good (until 2026-12-28)
    if (m_prof.phase == ProfPhase::Refining || m_prof.phase == ProfPhase::Collecting) m_prof.late = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    sendNrpn(16064, 0);
    m_prof.phase = ProfPhase::Off;
  }
  std::string msg;
  if (mode == 3) {
    const auto& lib = Performances();
    if (lib.size() == 0) msg = "No performances: needs F/factory.db in the firmware folder, or .kipf / .kperformance files";
    else if (!IsPerfPath(m_pendingRig.empty() ? m_settings.rigPath : m_pendingRig)) {   // back to the slot played last
      const int perf = std::min(m_perfIndex, (int)lib.size() - 1);
      selectPerf(perf, lib.at((size_t)perf).slots[(size_t)m_perfSlot].rig.empty() ? firstRig(perf) : m_perfSlot, false);
    }
    updatePerformView();
  } else if (mode > 1 && (IsPerfPath(m_settings.rigPath) || IsPerfPath(m_pendingRig)) && !m_browseRig.empty()) {
    SelectRig(m_browseRig);   // back to the rig browser: the last rig file. Not for the tuner and OFF: Performing()
  } else if (mode < 2 && IsPerfPath(m_settings.rigPath) && m_pendingRig == m_browseRig) {
    m_pendingRig.clear();     // the knob only passed another mode on its way here
  }
  if (mode == 4 && before != 4) {
    m_prof.phase = ProfPhase::Armed;
    m_prof.status = -1;
    sendNrpn(16064, 1);
  }
  if (mode == 4 && !m_fw.loaded()) msg = "PROFILER needs the firmware data";
  m_panel.SetMode(mode, msg);
  updateProfilingView();
  if (mode == 1) m_panel.SetTuner(false, 0, 0);
  m_redraw = true;
}

// The panel's lights are the firmware's own: its DSP reports them about 20 times a second (UI/LED/..., onDspValue) -- the
// tuner's three lights and how far off the string is, a green and a red light each for INPUT and OUTPUT -- and in TUNER mode
// the note. What our INPUT cannot do is clip like the device's converter, 24 dB above full scale here: red when the host's
// signal clips.
void RackEngine::updateLights() {
  const auto now = std::chrono::steady_clock::now();
  if (now - m_lightsAt < std::chrono::milliseconds(50)) return;
  m_lightsAt = now;
  if (m_inClip.exchange(false)) m_clipUntil = now + std::chrono::milliseconds(200);
  const bool dark = Mode() == 0 || now - m_dspHeardAt > std::chrono::seconds(1);   // no audio, no reports
  auto level = [&](Module led, size_t green, bool clip) {
    auto part = [&](size_t i) { return dark ? 0u : (uint32_t)std::lround(255 * std::pow(m_dspLed[i] / 16383.0, 1 / 2.2)); };   // light -> sRGB
    const uint32_t g = clip ? 0 : part(green), r = clip ? 255 : part(green + 1);
    if (m_panel.SetLevelLed(led, r << 16 | (m_own[kLedsBlue] ? g : g << 8), std::max(r, g) > 64)) m_redraw = true;
  };
  level(Module::Input, 4, !dark && now < m_clipUntil);
  level(Module::Output, 6, false);
  std::array<float, 3> tuner{};
  for (size_t i = 0; i < 3 && !dark; ++i) tuner[i] = m_dspLed[i] / 16383.f;
  if (m_panel.SetTunerLeds(tuner)) m_redraw = true;
  const int note = m_panel.Value(nrpn("Global/Tuner/Note"), 0);
  const bool tuning = Mode() == 1 && !dark && note > 0;
  // the strobe style measures the input itself, against the note the DSP names
  m_strobe.SetTarget(tuning && !m_panel.TunerBubble() ? std::atof(m_panel.State().lcd.tunerRef.c_str()) * std::pow(2.0, (note - 69) / 12.0) : 0.0);
  if (Mode() != 1) return;
  if (tuning && !m_panel.TunerBubble() && m_strobe.Valid()) m_panel.SetTuner(true, note, m_strobe.Cents(), m_strobe.Phase());
  else m_panel.SetTuner(tuning, note, (m_dspLed[3] - 8192) / 163.84f);   // the ends are 50 cents
  m_redraw = true;
}

// ---- rig files: store, snapshot, delete ---------------------------------------------------------------

std::string RackEngine::PreviewRig(const std::vector<uint8_t>& kipr) {
  KiprRig r;
  std::string err;
  if (!LooksLikeKipr(kipr) || !ParseKipr(kipr, r, err)) return {};
  // A new path every time, so Idle sees a change even when the same rig is previewed again. The bytes are
  // swapped in only now: prepareRig reads them when Idle applies the change (UI thread, like this).
  m_previewBytes = kipr;
  const std::string path = "preview:" + std::to_string(++m_previewSeq);
  m_rigInfo.erase(m_settings.rigPath);
  SelectRig(path, false);
  return path;
}

std::vector<std::pair<std::string, std::string>> RackEngine::ProfileChoices(bool cab) const {
  std::vector<std::pair<std::string, std::string>> out;
  const std::string folder = browseFolder();
  if (folder.empty()) return out;
  std::set<std::string> seen;
  for (const std::string& f : listRigFiles(folder)) {
    const RigInfo& r = rigInfo(f);
    const std::string& tag = cab ? r.cabTag : r.ampTag;
    if (!tag.empty() && seen.insert(tag).second) out.emplace_back(tag, f);
  }
  std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return lower(a.first) < lower(b.first); });
  return out;
}

bool RackEngine::SwapProfile(const std::string& srcPath, Module m) {
  std::vector<uint8_t> bytes;
  Part p;
  if (m_haveRig && readFile(srcPath, bytes) && takePart(m, bytes, p) && putPart(m, p)) {
    for (Module half : {Module::Amp, Module::Cab, Module::Stack}) if (half == m || half == Module::Stack || m == Module::Stack) m_preset.erase(half);
    return true;
  }
  m_error = "not possible: a profile in the old format";
  return false;
}

bool RackEngine::takePart(Module m, std::vector<uint8_t> rigFile, Part& p) const {
  UpdateKipr(rigFile, m_fw);
  KiprRig rig;
  std::string err;
  if (!m_fw.loaded() || !ParseKipr(rigFile, rig, err)) return false;
  const std::vector<uint8_t> stream = BuildRigStream(rig, m_fw);   // the firmware's defaults for what an older file does not have
  PanelModel model;
  model.SetFirmware(&m_fw);
  model.SetRig(&rig, &stream);
  return takePart(m, model, rig, p);
}

void RackEngine::SelectRig(const std::string& path, bool debounce) {
  if (path.empty()) return;
  m_pendingRig = path;
  m_pendingAt = std::chrono::steady_clock::now() - (debounce ? std::chrono::hours(0) : std::chrono::hours(1));
}

std::string RackEngine::browseFolder() const {
  const std::string& p = !IsFilePath(m_settings.rigPath) ? m_browseRig : m_settings.rigPath;
  const size_t sep = p.find_last_of("\\/");
  return sep == std::string::npos ? std::string() : p.substr(0, sep);
}

const PerformanceLibrary& RackEngine::Performances() {
  m_perfLib.load(m_settings.fwDir, browseFolder());
  return m_perfLib;
}

void RackEngine::selectPerf(int perf, int slot, bool debounce) {
  storePerfSet();
  const auto& lib = Performances();
  if (lib.size() == 0) return;
  m_perfIndex = ((perf % (int)lib.size()) + (int)lib.size()) % (int)lib.size();
  m_perfId = lib.at((size_t)m_perfIndex).bankId;
  m_perfSlot = std::max(0, std::min(4, slot));
  updatePerformView();
  const auto& p = lib.at((size_t)m_perfIndex);
  std::vector<uint8_t> initRig;
  if (!p.slots[(size_t)m_perfSlot].rig.empty() || (!m_settings.fwDir.empty() && readFile(m_settings.fwDir + "/F/init.kipr", initRig)))
    SelectRig("perf:" + std::to_string(m_perfIndex) + "/" + std::to_string(m_perfSlot), debounce);
}

void RackEngine::StepPerformance(int dir) {
  const auto& lib = Performances();
  if (lib.size() == 0) return;
  const int n = (int)lib.size(), next = ((m_perfIndex + dir) % n + n) % n;
  selectPerf(next, firstRig(next), true);
}

int RackEngine::firstRig(int perf) const {
  for (int k = 0; k < 5; ++k)
    if (!m_perfLib.at((size_t)perf).slots[(size_t)k].rig.empty()) return k;
  return 0;
}

void RackEngine::StepSlot(int dir) {
  const auto& lib = Performances();
  if (lib.size() == 0) return;
  const auto& p = lib.at((size_t)m_perfIndex);
  const int s = ((m_perfSlot + dir) % 5 + 5) % 5;   // every slot, an empty one too
  (void)p;
  selectPerf(m_perfIndex, s, false);
}

void RackEngine::updatePerformView() {
  PerformView v;
  const auto& lib = m_perfLib;
  if (lib.size() && (size_t)m_perfIndex < lib.size()) {
    const auto& p = lib.at((size_t)m_perfIndex);
    v.valid = true;
    v.name = p.name;
    v.source = p.source;
    v.number = m_perfIndex + 1;
    v.count = (int)lib.size();
    v.active = IsPerfPath(m_settings.rigPath) || IsPerfPath(m_pendingRig) ? m_perfSlot : -1;
    v.on = p.slotOn;
    v.tempo = tempoParam() != 512;
    // its settings, for the pages behind Edit
    std::map<int, int> set;
    for (int id : {16416, 16417, 16432, 16433}) set[id] = PerfBank::MetaValue(p.meta, id);
    for (int id = 16448; id < 16448 + 5 * 32; id += 32) for (int k : {1, 2, 5, 6}) set[id + k] = PerfBank::MetaValue(p.meta, id + k);
    if (m_perfSetIndex == m_perfIndex) for (const auto& kv : m_perfSet) set[kv.first] = kv.second;
    for (const auto& kv : set) m_panel.Receive(kv.first, kv.second, false);
    for (size_t k = 0; k < 5; ++k) {
      v.empty[k] = p.slots[k].rig.empty();
      v.slots[k] = p.slots[k].name;
      const std::vector<uint8_t>* rig = changedRig((int)k);
      if (rig && followsRig(p.slots[k].name, p.slots[k].rig)) {   // its name, as STORE will write it (putRigs)
        v.slots[k] = InfoOf(*rig).name;
        v.empty[k] = false;
      }
    }
  }
  m_panel.SetPerform(v);
  if (m_list == List::PerfTags) showList();
}

const std::vector<uint8_t>* RackEngine::changedRig(int slot) const {
  const std::string path = slotPath(m_perfIndex, slot);
  if (path == m_loadedPath && m_haveRig) return m_panel.Modified() ? &m_ownBytes : nullptr;
  const auto it = m_unsaved.find(path);
  return it != m_unsaved.end() && it->second.modified ? &it->second.bytes : nullptr;
}

// The tempo of the loaded slot's performance if it has one for all its slots (manual 14.2 p. 84); -1: the rig's own counts
int RackEngine::perfTempo() const {
  const int at = LoadedPerformance();
  if (at < 0 || IsLocked(Module::Tempo)) return -1;
  auto value = [&](int id) {
    const auto it = m_perfSet.find(id);
    return it != m_perfSet.end() && m_perfSetIndex == at ? it->second : PerfBank::MetaValue(m_perfLib.at((size_t)at).meta, id);
  };
  return value(16416) ? value(16417) : -1;
}

void RackEngine::perfEdit(int id, int v) {
  if (m_perfSet.empty()) m_perfSetIndex = m_perfIndex;
  m_perfSet[id] = v;
  m_perfSetAt = std::chrono::steady_clock::now();
  m_panel.Receive(id, v, false);
}

bool RackEngine::perfWrite(int n, int v) {
  if (n < 16384 || n >= 16448 + 5 * 32) return false;
  m_panel.ForgetEdit(n);   // not the rig's
  perfEdit(n, v);
  if (n == 16416 && v) perfEdit(16417, m_panel.Value(512, 120 * 64));   // the tempo of the moment
  if (n >= 16448 && n % 4 == 1) perfEdit(n - 1, n % 32 / 4 + 1);        // the first message is for device A, the second for B (as the device sets them)
  if (n == 16416 || n == 16417) { queueDsp(512, m_panel.Value(512, 120 * 64)); updatePerformView(); }
  return true;
}

void RackEngine::storePerfSet() {
  std::map<int, int> set;
  set.swap(m_perfSet);
  if (!set.empty() && !SetPerformanceValues(m_perfSetIndex, set)) notice("not stored", m_error);
}

bool RackEngine::SetPerformanceValues(int index, const std::map<int, int>& values) {
  if (!editPerf(index, [&](PerfBank::Perf& p) { for (const auto& kv : values) PerfBank::SetMetaValue(p.meta, kv.first, kv.second); })) return false;
  if (index == LoadedPerformance()) queueDsp(512, m_panel.Value(512, 120 * 64));
  return true;
}

// The loaded slot's program changes for the two devices (manual 14.2 p. 408), as Profiler::ExternalMidi::EmitSlot sends them
void RackEngine::sendSlotMidi() {
  const auto& meta = m_perfLib.at((size_t)m_perfIndex).meta;
  for (int id = 16448 + 32 * m_perfSlot, end = id + 16; id < end; id += 4) {
    const int device = PerfBank::MetaValue(meta, id) - 1;
    if (device < 0 || device > 1 || PerfBank::MetaValue(meta, id + 1) != 1 || !m_own[kMidiOut + device]) continue;
    m_midiOut[device].store((0xC0 | m_own[kMidiOut + 4 + device]) * 256 + (PerfBank::MetaValue(meta, id + 2) & 0x7F));
  }
}

bool RackEngine::TakeMidiOut(int& status, int& number) {
  for (auto& m : m_midiOut) {
    const int v = m.exchange(-1);
    if (v < 0) continue;
    status = v / 256;
    number = v % 256;
    return true;
  }
  return false;
}

bool RackEngine::ToggleSlot(int index, int slot) {
  if (slot < 1 || slot > 4 || index < 0 || (size_t)index >= m_perfLib.size()) return false;
  const Performance& p = m_perfLib.at((size_t)index);
  auto on = p.slotOn;
  on[(size_t)slot] = !on[(size_t)slot];
  bool any = false, rigs = false;
  for (size_t k = 1; k < 5; ++k) { any |= on[k]; rigs |= !p.slots[k].rig.empty(); }
  if (!any && rigs) { m_error = "one of the slots 2-5 stays on"; return false; }   // all off reads as a file from before the switches (PerfBank::SlotsOn)
  return editPerf(index, [&](PerfBank::Perf& q) { PerfBank::SetSlotsOn(q, on); });
}

namespace {
void splitPath(const std::string& p, std::string& dir, std::string& stem, std::string& ext) {
  const size_t sep = p.find_last_of("\\/");
  dir = sep == std::string::npos ? "." : p.substr(0, sep);
  const std::string file = sep == std::string::npos ? p : p.substr(sep + 1);
  const size_t dot = file.find_last_of('.');
  stem = dot == std::string::npos ? file : file.substr(0, dot);
  ext = dot == std::string::npos ? "" : file.substr(dot);
}
}  // namespace

RackEngine::ImportResult RackEngine::ImportRigFolder(const std::string& srcDir) {
  // Every rig file under srcDir that parses as a rig is copied into the rig folder (the one the browser
  // shows). A file with the same name and the same bytes is already there: skipped. Same name, other bytes:
  // stored as "<name> 2" etc. The source folder is only read.
  ImportResult r;
  std::string names;
  const std::string dst = browseFolder();
  if (dst.empty()) { r.error = "no rig folder yet: load a rig first (Rig... or Import kaos.bin...)"; return r; }
  std::vector<std::string> files;
  listRigFilesDeep(srcDir, files);
  if (files.empty() && hasRigExtension(srcDir)) files.push_back(srcDir);   // one rig file, not a folder
  if (files.empty()) { r.error = "no .kipr / .krig files in " + srcDir; return r; }
  for (const auto& f : files) {
    std::vector<uint8_t> bytes;
    KiprRig rig;
    std::string err;
    if (!readFile(f, bytes) || !LooksLikeKipr(bytes) || !ParseKipr(bytes, rig, err)) { ++r.failed; continue; }
    std::string dir, stem, ext;
    splitPath(f, dir, stem, ext);
    const std::string same = dst + "/" + stem + ext;
    std::vector<uint8_t> there;
    if (readFile(same, there) && there == bytes) { ++r.skipped; r.last = same; names += stem + ext + "\n"; continue; }
    const std::string path = uniquePath(dst, stem, ext);
    if (!writeFile(path, bytes)) { ++r.failed; continue; }
    ++r.imported;
    r.last = path;
    names += path.substr(dst.size() + 1) + "\n";
  }
  if (!names.empty()) writeFile(dst + kLastImported, {names.begin(), names.end()});
  return r;
}

int RackEngine::ImportPerformanceFile(const std::string& path, std::string& err) {
  const std::string folder = browseFolder();
  if (folder.empty()) { err = "no rig folder yet: load a rig first"; return 0; }
  PerfBank bank;
  bank.Load(m_settings.fwDir, folder);
  int id = 0;
  if (!bank.ImportFile(path, id, err)) return 0;
  m_perfLib.invalidate();
  m_perfLib.load(m_settings.fwDir, folder);
  for (size_t i = 0; i < m_perfLib.size(); ++i)
    if (m_perfLib.at(i).bankId == id) replaced((int)i);
  if (Mode() == 3) updatePerformView();
  return id;
}

std::string RackEngine::RigName() const {
  const auto e = m_stringEdits.find(1);
  if (e != m_stringEdits.end()) return e->second;
  const auto s = m_rig.strings.find(1);
  if (m_haveRig && s != m_rig.strings.end()) return s->second;
  return m_haveRig ? rigInfo(m_settings.rigPath).name : std::string();
}

// Only that tag changes (the file's parameters stay as they are on disk, the panel's unsaved edits are not stored by this).
// The loaded rig is updated too.
bool RackEngine::SetRigFileTag(const std::string& path, int id, const std::string& text, std::string& err) {
  if (id == 1 && text.empty()) { err = "empty name"; return false; }
  std::vector<uint8_t> bytes, out;
  KiprRig r;
  if (!readFile(path, bytes) || !ParseKipr(bytes, r, err)) { if (err.empty()) err = "cannot read " + path; return false; }
  const auto old = r.strings.find(id);
  if (old == r.strings.end()) { err = "this rig file has no such tag"; return false; }
  if (old->second == text) return true;
  if (!WriteKipr(bytes, {}, {{id, text}}, out, err)) return false;
  std::string dir, stem, ext;
  splitPath(path, dir, stem, ext);
  makeDir(dir + "/Trash");
  if (!writeFile(uniquePath(dir + "/Trash", stem + " " + timestamp(), ext), bytes) || !writeFile(path, out)) { err = "cannot write " + path; return false; }
  m_rigInfo.erase(path);
  if (m_haveRig && path == m_settings.rigPath) {
    KiprRig nr;
    std::string e2;
    std::vector<std::vector<uint8_t>*> all = {&m_ownBytes, &m_rigBytes};
    for (const auto& s : m_panel.RigSteps()) all.push_back(&std::static_pointer_cast<RigStep>(s)->rig.bytes);   // UNDO keeps it too
    for (auto* b : all) if (WriteKipr(*b, {}, {{id, text}}, out, e2)) *b = out;
    if (ParseKipr(m_rigBytes, nr, e2)) m_rig = nr;   // the model keeps pointing at m_rig
    if (!m_prof.unstored) m_stringEdits.erase(id);
    m_panel.Refresh();
    m_redraw = true;
  }
  return true;
}

bool RackEngine::RenameRig(const std::string& name) {
  if (!IsRigText(name)) { notice("Rename", kRigTextOnly); return false; }
  if (!name.empty() && m_haveRig && ownFile()) {   // a rig file: the name goes into it now
    std::string err;
    if (SetRigFileTag(m_settings.rigPath, 1, name, err)) { notice("Rename", name); return true; }
    notice("Rename", err);
    return false;
  }
  if (name.empty() || !SetRigString(1, name)) { notice("Rename", "cannot rename this rig"); return false; }
  notice("Rename", name + "  (STORE to keep)");
  return true;
}

std::string RackEngine::PerformanceName() const {
  const auto& lib = m_perfLib;
  return m_perfIndex >= 0 && (size_t)m_perfIndex < lib.size() ? lib.at((size_t)m_perfIndex).name : std::string();
}

// The performance's own name (extended string 16384 of its meta track)
bool RackEngine::RenamePerformance(const std::string& name) {
  if (!IsRigText(name)) { notice("Rename", kRigTextOnly); return false; }
  const bool ok = !name.empty() && SetPerformanceString(m_perfIndex, 16384, name);
  notice("Rename", ok ? name : name.empty() ? "empty name" : m_error);
  return ok;
}

bool RackEngine::SetPerformanceString(int index, int id, const std::string& text) {
  return editPerf(index, [&](PerfBank::Perf& p) { p.meta = PerfBank::SetMetaString(p.meta, id, text); });
}

// The performance at position `index` -- name, settings, slots -- changed by `change` and written: a bank performance into the
// overlay <rig folder>/Performances (factory.db itself is never written), one that came from a .kipf / .kperformance file into
// that file. The file as it was goes to Trash. False: m_error says why.
bool RackEngine::editPerf(int index, const std::function<void(PerfBank::Perf&)>& change) {
  storePerfSet();
  const auto& lib = Performances();
  const std::string folder = browseFolder();
  if (index < 0 || (size_t)index >= lib.size()) { m_error = "no such performance"; return false; }
  if (folder.empty()) { m_error = "no rig folder yet: load a rig first"; return false; }
  const int id = lib.at((size_t)index).bankId;
  auto edit = [&](PerfBank::Perf& p) {
    PerfBank::SetSlotsOn(p, PerfBank::SlotsOn(p));   // from now on the file says it too
    change(p);
  };
  std::string file = lib.at((size_t)index).source, dir = folder, stem = "Performance " + std::to_string(id), ext = ".kipf";
  if (id > 0) {
    char n[32];
    snprintf(n, sizeof n, "/Performances/%03d.kipf", id);
    file = folder + n;
  } else splitPath(file, dir, stem, ext);
  std::vector<uint8_t> old;   // a factory performance has no file yet
  if (readFile(file, old)) {
    makeDir(dir + "/Trash");
    if (!writeFile(uniquePath(dir + "/Trash", stem + " " + timestamp(), ext), old)) { m_error = "cannot back up " + file; return false; }
  }
  if (id > 0) {
    PerfBank bank;
    bank.Load(m_settings.fwDir, folder);
    const bool ok = bank.Edit(id, [&](PerfBank::Perf& p) {
      if (PerfBank::Unused(p)) {   // a new performance: the author and date of the placeholder are not its own
        std::string now = timestamp();
        now[13] = now[16] = ':';
        p.meta = PerfBank::SetMetaString(PerfBank::SetMetaString(p.meta, 16406, now), 16408, m_owner);
      }
      edit(p);
    }, m_error);
    if (!ok) return false;
  } else {
    PerfBank::Perf p;
    if (!PerfBank::ParseKipf(old, p)) { m_error = "cannot read " + file; return false; }
    edit(p);
    std::vector<uint8_t> out = PerfBank::KipfFile(p);
    std::copy_n(old.begin() + 8, 2, out.begin() + 8);     // the file's own format and division
    std::copy_n(old.begin() + 12, 2, out.begin() + 12);
    if (!writeFile(file, out)) { m_error = "cannot write " + file; return false; }
  }
  m_error.clear();
  m_perfLib.invalidate();
  Performances();
  if (Mode() == 3) updatePerformView();
  return true;
}

bool RackEngine::SetRigString(int id, const std::string& text) {
  // Only the rig's own string tags (the ones its file carries: WriteKipr replaces existing string events and
  // adds none) -- Rig Manager also writes strings that are its own display texts (16378..16383).
  // A slot of a bank performance takes them too (StoreSlot writes them, 2026-11-19); a .kipf slot has nowhere
  // to store them.
  if (!m_haveRig || (IsPerfPath(m_settings.rigPath) && m_loadedBankId <= 0 && m_loadedPerfFile.empty()) || !m_rig.strings.count(id)) return false;
  auto it = m_rig.strings.find(id);
  if (it->second == text) m_stringEdits.erase(id);   // back to what the file says
  else m_stringEdits[id] = text;
  m_panel.Refresh();
  return true;
}

bool RackEngine::StoreRig(bool asNew, std::string* written, const std::string& name) {
  if (!CanStore()) return false;
  std::vector<uint8_t> out;
  std::string err;
  auto strings = m_stringEdits;
  if (!name.empty()) strings[1] = name;
  if (m_own[kAutoFavorite]) strings[5] = m_owner;
  if (!WriteKipr(m_rigBytes, m_panel.Edits(), strings, out, err, m_prof.blobs)) { m_error = "store: " + err; return false; }
  std::string dir, stem, ext;
  splitPath(m_settings.rigPath, dir, stem, ext);
  if (IsPreviewPath(m_settings.rigPath)) {   // not a file: a new rig in the rig browser's folder
    asNew = true;
    dir = browseFolder();
    ext = ".kipr";
    if (dir.empty()) { m_error = "store: no rig folder"; return false; }
  }
  if (m_prof.unstored) asNew = true;   // a new profile does not replace the rig it was made from
  std::string path = m_settings.rigPath, backup;
  if (asNew) {
    path = uniquePath(dir, safeName(name.empty() ? RigName() : name), ext);
  } else {
    // keep the previous version: <folder>/Trash/<file> <date time>
    makeDir(dir + "/Trash");
    backup = uniquePath(dir + "/Trash", stem + " " + timestamp(), ext);
    if (std::rename(m_settings.rigPath.c_str(), backup.c_str()) != 0) { m_error = "store: cannot back up " + m_settings.rigPath; return false; }
  }
  if (!writeFile(path, out)) {
    m_error = "store: cannot write " + path;
    if (!backup.empty()) std::rename(backup.c_str(), path.c_str());   // the rig as it was
    return false;
  }
  KiprRig r;
  if (ParseKipr(out, r, err)) m_rig = r;   // the model keeps pointing at m_rig
  m_rigBytes = m_ownBytes = out;
  m_stringEdits.clear();  // in the file now
  m_prof.blobs.clear();   // in the file now (the engine already plays them)
  m_prof.unstored = false;
  m_rigInfo.erase(m_settings.rigPath);
  m_rigInfo.erase(path);
  m_panel.ClearEdits();
  if (path != m_settings.rigPath) setRigPath(path);
  if (written) *written = path;
  m_error.clear();   // of a try before this one
  return true;
}

namespace {
// the first KTrk chunk's body of a .kipr / .krig file (the "track" PerfBank and Rig Manager keep)
std::vector<uint8_t> kiprTrack(const std::vector<uint8_t>& b) {
  if (b.size() < 8 || memcmp(b.data(), "KThd", 4) != 0) return {};
  size_t i = 8 + ((size_t)b[4] << 24 | (size_t)b[5] << 16 | (size_t)b[6] << 8 | b[7]);
  while (i + 8 <= b.size()) {
    const size_t len = (size_t)b[i + 4] << 24 | (size_t)b[i + 5] << 16 | (size_t)b[i + 6] << 8 | b[i + 7];
    if (memcmp(b.data() + i, "KTrk", 4) == 0)
      return len <= b.size() - i - 8 ? std::vector<uint8_t>(b.begin() + (long)i + 8, b.begin() + (long)(i + 8 + len)) : std::vector<uint8_t>();
    i += 8 + len;
  }
  return {};
}
}  // namespace

int RackEngine::LoadedPerformance() const {   // found by its id / file: positions change (a new order)
  for (size_t i = 0; IsPerfPath(m_settings.rigPath) && i < m_perfLib.size(); ++i) {
    const Performance& p = m_perfLib.at(i);
    if (p.bankId == m_loadedBankId && (m_loadedBankId > 0 || p.source == m_loadedPerfFile)) return (int)i;
  }
  return -1;
}

bool RackEngine::StoreSlot(std::string* what) {
  Performances();   // Rig Manager may have changed the order
  const int index = LoadedPerformance();
  if (!CanStoreSlot() || index < 0) return false;
  // the other slots changed since the performance was selected are stored with it (the device stores the performance)
  std::vector<SlotRig> rigs;
  std::string err;
  for (int k = 0; k < 5; ++k) {
    const auto it = m_unsaved.find(slotPath(index, k));
    SlotRig r{k, {}, {}};
    if (it == m_unsaved.end() || !WriteKipr(it->second.bytes, it->second.edits, it->second.strings, r.rig, err)) continue;
    r.name = InfoOf(r.rig).name;
    rigs.push_back(std::move(r));
  }
  if (!rigs.empty() && !putRigs(index, rigs)) return false;
  for (const SlotRig& r : rigs) m_unsaved.erase(slotPath(index, r.slot));
  return StoreRigToSlot(index, LoadedSlot(), what);
}

bool RackEngine::putRigs(int index, const std::vector<SlotRig>& rigs) {
  for (const SlotRig& r : rigs) if (kiprTrack(r.rig).empty()) { m_error = "store: no rig track"; return false; }
  return editPerf(index, [&](PerfBank::Perf& p) {
    for (const SlotRig& r : rigs) {
      std::vector<uint8_t>& s = p.slots[(size_t)r.slot];
      if (!r.name.empty() && PerfBank::Unused(p)) p.meta = PerfBank::SetMetaString(p.meta, 16384, r.name);   // until it is given a name
      const std::string label = PerfBank::MetaString(p.meta, 16385 + r.slot);
      if (!r.name.empty() && followsRig(label, s.empty() ? s : PerformanceLibrary::WrapRigTrack(s.data(), s.size())))
        p.meta = PerfBank::SetMetaString(p.meta, 16385 + r.slot, r.name);
      if (uint8_t* on = PerfBank::MetaValues(p.meta, 16384, 5)) on[5 * r.slot + 4] = 1;
      s = kiprTrack(r.rig);
    }
  });
}

// A slot's name follows its rig as long as it is the rig's name (manual 14.2 p. 328). An empty slot stands for the
// firmware's initialized rig.
bool RackEngine::followsRig(const std::string& label, std::vector<uint8_t> rig) const {
  if (rig.empty()) readFile(m_settings.fwDir + "/F/init.kipr", rig);
  return label.empty() || label == InfoOf(rig).name;
}

bool RackEngine::StoreRigToSlot(int index, int slot, std::string* what, const std::string& path) {
  if (slot < 0 || slot > 4) return false;
  const bool loaded = path.empty() || path == m_settings.rigPath;
  std::vector<uint8_t> out;
  std::string err, name;
  if (loaded) {
    if (!m_haveRig || m_rigBytes.empty()) return false;
    if (!WriteKipr(m_rigBytes, m_panel.Edits(), m_stringEdits, out, err, m_prof.blobs)) { m_error = "store: " + err; return false; }
    name = RigName();
  } else if (readFile(path, out)) name = rigInfo(path).name;
  if (!putRigs(index, {{slot, out, name}})) return false;
  m_unsaved.erase(slotPath(index, slot));
  if (index == LoadedPerformance() && slot == LoadedSlot()) {
    if (loaded) {   // the edits are in the slot now
      KiprRig r;
      if (ParseKipr(out, r, err)) m_rig = r;   // the model keeps pointing at m_rig
      m_rigBytes = m_ownBytes = out;
      m_stringEdits.clear();
      m_prof.blobs.clear();
      m_prof.unstored = false;
      m_panel.ClearEdits();
    } else reloadSlot();
  }
  if (what) *what = m_perfLib.at((size_t)index).name + " / " + std::to_string(slot + 1);
  return true;
}

bool RackEngine::MoveSlot(int index, int from, int to, bool copy) {
  if (from == to || from < 0 || from > 4 || to < 0 || to > 4) return false;
  const bool ok = editPerf(index, [&](PerfBank::Perf& p) {
    auto put = [copy](uint8_t* a, uint8_t* b, size_t n) {
      if (!a || !b) return;
      if (copy) std::copy(a, a + n, b);
      else std::swap_ranges(a, a + n, b);
    };
    const std::string a = PerfBank::MetaString(p.meta, 16385 + from), b = PerfBank::MetaString(p.meta, 16385 + to);
    p.meta = PerfBank::SetMetaString(p.meta, 16385 + to, a);
    if (!copy) p.meta = PerfBank::SetMetaString(p.meta, 16385 + from, b);
    put(PerfBank::MetaValues(p.meta, 16448 + 32 * from, 16), PerfBank::MetaValues(p.meta, 16448 + 32 * to, 16), 5 * 16);
    if (uint8_t* on = PerfBank::MetaValues(p.meta, 16384, 5)) {
      put(on + 5 * from, on + 5 * to, 5);
      on[4] = 1;   // slot 1 is always on
    }
    if (copy) p.slots[(size_t)to] = p.slots[(size_t)from];
    else std::swap(p.slots[(size_t)from], p.slots[(size_t)to]);
  });
  if (!ok) return false;
  const int playing = index == LoadedPerformance() ? LoadedSlot() : -1;
  if (copy) m_unsaved.erase(slotPath(index, to));
  else {   // changes that are not stored yet move along
    std::map<std::string, RigState> moved;
    for (auto& kv : m_unsaved)
      moved[kv.first == slotPath(index, from) ? slotPath(index, to) : kv.first == slotPath(index, to) ? slotPath(index, from) : kv.first] = std::move(kv.second);
    m_unsaved.swap(moved);
  }
  if (copy && playing == to) reloadSlot();
  else if (!copy && (playing == from || playing == to)) {   // the slot that plays goes on playing, from its new place
    m_perfSlot = playing == from ? to : from;
    setRigPath(slotPath(index, m_perfSlot));
  }
  if (Mode() == 3) updatePerformView();
  return true;
}

// a performance as the device creates it (the update's F/init.kipf), without the rigs in it
PerfBank::Perf RackEngine::initPerf() const {
  std::vector<uint8_t> b;
  PerfBank::Perf p;
  if (readFile(m_settings.fwDir + "/F/init.kipf", b)) PerfBank::ParseKipf(b, p);
  for (auto& s : p.slots) s.clear();
  return p;
}

bool RackEngine::ClearSlot(int index, int slot) {
  if (slot < 0 || slot > 4) return false;
  const PerfBank::Perf init = initPerf();
  const bool ok = editPerf(index, [&](PerfBank::Perf& p) {
    p.slots[(size_t)slot].clear();
    p.meta = PerfBank::SetMetaString(p.meta, 16385 + slot, PerfBank::MetaString(init.meta, 16385 + slot));
    if (uint8_t* on = PerfBank::MetaValues(p.meta, 16384, 5)) on[5 * slot + 4] = slot == 0;
  });
  if (ok) m_unsaved.erase(slotPath(index, slot));
  if (ok && index == LoadedPerformance() && slot == LoadedSlot()) reloadSlot();
  return ok;
}

bool RackEngine::InitPerformance(int index) {
  const PerfBank::Perf init = initPerf();
  const bool ok = editPerf(index, [&](PerfBank::Perf& p) { p.meta = init.meta; p.slots = init.slots; });
  if (ok) replaced(index);
  return ok;
}

// All of that performance is another one now
void RackEngine::replaced(int index) {
  for (int k = 0; k < 5; ++k) m_unsaved.erase(slotPath(index, k));
  if (index == LoadedPerformance()) reloadSlot();
}

std::string RackEngine::ExportSlot(int index, int slot) {
  const auto& lib = Performances();
  if (index < 0 || (size_t)index >= lib.size() || slot < 0 || slot > 4) return {};
  const std::vector<uint8_t>& rig = lib.at((size_t)index).slots[(size_t)slot].rig;
  if (rig.empty()) return {};
  const std::string path = uniquePath(browseFolder(), safeName(InfoOf(rig).name), ".kipr");
  if (!writeFile(path, rig)) { m_error = "cannot write " + path; return {}; }
  return path;
}

int RackEngine::UnusedPerformance() {
  const auto& lib = Performances();
  for (size_t i = 0; i < lib.size(); ++i)
    if (lib.at(i).unused) return (int)i;
  m_error = "all 125 performance positions are used";
  return -1;
}

int RackEngine::DuplicatePerformance(int index) {
  const int to = UnusedPerformance();
  if (to < 0 || index < 0 || (size_t)index >= m_perfLib.size()) return -1;
  return putPerformance(to, Performance(m_perfLib.at((size_t)index))) ? to : -1;   // a copy: the edit reloads the library
}

bool RackEngine::putPerformance(int index, const Performance& from) {
  const bool ok = editPerf(index, [&](PerfBank::Perf& p) {
    p.meta = from.meta;
    for (size_t k = 0; k < 5; ++k) p.slots[k] = kiprTrack(from.slots[k].rig);
    PerfBank::SetSlotsOn(p, from.slotOn);
  });
  if (ok) replaced(index);
  return ok;
}

bool RackEngine::ExportRig(const std::string& rig, const std::string& to) {
  std::vector<uint8_t> b;
  const bool ok = readFile(rig, b) && writeFile(to, b);
  m_error = ok ? "" : "cannot write " + to;   // the status line shows it
  return ok;
}

bool RackEngine::ExportPerformance(int index, const std::string& to) {
  storePerfSet();
  const auto& lib = Performances();
  if (index < 0 || (size_t)index >= lib.size()) return false;
  const Performance& from = lib.at((size_t)index);
  PerfBank::Perf p;
  p.meta = from.meta;
  for (size_t k = 0; k < 5; ++k) p.slots[k] = kiprTrack(from.slots[k].rig);
  const bool ok = writeFile(to, PerfBank::KipfFile(p));
  m_error = ok ? "" : "cannot write " + to;
  return ok;
}

bool RackEngine::MovePerformance(int from, int to) {
  storePerfSet();
  const auto& lib = Performances();
  if (from == to || from < 0 || to < 0 || from >= PerfBank::kCount || to >= PerfBank::kCount || lib.size() == 0 || lib.at(0).bankId <= 0) return false;
  PerfBank bank;
  bank.Load(m_settings.fwDir, browseFolder());
  std::vector<int> ids = bank.Order();
  const int id = ids[(size_t)from];
  ids.erase(ids.begin() + from);
  ids.insert(ids.begin() + to, id);
  if (!bank.SetOrder(ids, m_error)) return false;
  m_perfLib.invalidate();
  PerformancesChanged();   // a loaded slot follows its performance
  m_ccPerfPreselect = -1;   // a position
  return true;
}

bool RackEngine::SelectPerformanceProgram(int program, bool nearest) {
  if (!Performing()) return false;
  const auto& lib = Performances();
  const int at = (m_midiBank - 1) * 128 + std::max(0, std::min(127, program));
  int perf = at / 5, slot = at % 5;
  if (nearest && lib.size() > 0) {
    if (perf >= (int)lib.size()) perf = (int)lib.size() - 1;   // past the last performance: the last one
  }
  if (perf >= (int)lib.size()) return false;
  const Performance& p = lib.at((size_t)perf);
  auto usable = [&](int k) { return k >= 0 && k < 5 && !p.slots[(size_t)k].rig.empty() && p.slotOn[(size_t)k]; };
  if (!usable(slot)) {   // an empty slot, or one that is switched off: the closest one that can be loaded
    // nearest: a performance with no rig at all is still entered (its slot shows empty, init rig loads); the device does not
    if (!nearest) return false;
    for (int d = 1; d < 5; ++d) {
      if (usable(slot - d)) { slot -= d; break; }
      if (usable(slot + d)) { slot += d; break; }
    }
  }
  m_dropChanges = true;   // a slot loaded from a foot controller is the stored one
  selectPerf(perf, slot, false);
  return true;
}

void RackEngine::SelectPerformance(int index, int slot) {
  if (Mode() != 3) SetMode(3);
  selectPerf(index, slot, false);
}

void RackEngine::PerformancesChanged() {
  storePerfSet();
  const bool playing = IsPerfPath(m_settings.rigPath);
  // the performance that plays, or the one PERFORM mode opens with, by its id: Rig Manager may move it (a new order)
  const int id = playing ? m_loadedBankId : m_perfId;
  m_perfLib.load(m_settings.fwDir, browseFolder());
  if (id > 0) {
    size_t at = 0;
    while (at < m_perfLib.size() && m_perfLib.at(at).bankId != id) ++at;
    if (at < m_perfLib.size()) {
      const std::string path = slotPath((int)at, m_perfSlot);
      if ((int)at != m_perfIndex) {   // same rig, new position: follow it without reloading; so do the changes in its slots
        std::map<std::string, RigState> moved;
        for (auto& kv : m_unsaved) moved[IsPerfPath(kv.first) ? slotPath((int)at, kv.first.back() - '0') : kv.first] = std::move(kv.second);
        m_unsaved.swap(moved);
        m_perfIndex = (int)at;
        if (playing) setRigPath(path);
      }
      auto slotRig = m_perfLib.at(at).slots[(size_t)m_perfSlot].rig;
      UpdateKipr(slotRig, m_fw);
      const bool unsaved = m_panel.Edited() || !m_stringEdits.empty() || !m_prof.blobs.empty();
      if (playing && !slotRig.empty() && kiprTrack(slotRig) != kiprTrack(m_ownBytes) && !unsaved) {
        SelectRig(path, false);
        m_forceReload = true;
      }
    }
  }
  if (Mode() == 3) updatePerformView();
  m_redraw = true;
}

bool RackEngine::StoreSnapshot(std::string* written) {
  if (!CanStore()) return false;
  std::vector<uint8_t> out;
  std::string err;
  if (!WriteKipr(m_rigBytes, m_panel.Edits(), m_stringEdits, out, err, m_prof.blobs)) { m_error = "snapshot: " + err; return false; }
  std::string dir, stem, ext;
  splitPath(m_settings.rigPath, dir, stem, ext);
  if (IsPreviewPath(m_settings.rigPath)) { dir = browseFolder(); ext = ".kipr"; }
  if (dir.empty()) { m_error = "snapshot: no rig folder"; return false; }
  makeDir(dir + "/Snapshots");
  auto edited = m_stringEdits.find(1);
  const std::string name = edited != m_stringEdits.end() ? edited->second : rigInfo(m_settings.rigPath).name;
  const std::string path = uniquePath(dir + "/Snapshots", safeName(name) + " " + timestamp(), ext);
  if (!writeFile(path, out)) { m_error = "snapshot: cannot write " + path; return false; }
  if (written) *written = path;
  return true;
}

bool RackEngine::DeleteRig(std::string* movedTo, std::string path) {
  if (path.empty()) path = m_settings.rigPath;
  if (path.empty() || !fileExists(path)) return false;
  const auto list = BrowseList();
  std::string next;
  auto it = std::find(list.begin(), list.end(), path);
  if (it != list.end()) {
    if (it + 1 != list.end()) next = *(it + 1);
    else if (it != list.begin()) next = *(it - 1);
  }
  std::string dir, stem, ext;
  splitPath(path, dir, stem, ext);
  makeDir(dir + "/Trash");
  const std::string to = uniquePath(dir + "/Trash", stem, ext);
  if (std::rename(path.c_str(), to.c_str()) != 0) { m_error = "delete: cannot move " + path; return false; }
  m_rigInfo.erase(path);
  if (movedTo) *movedTo = to;
  if (next.empty()) return true;
  if (path == m_settings.rigPath) SelectRig(next);
  else if (path == m_browseRig) m_browseRig = next;   // the rig BROWSER mode goes back to
  return true;
}

void RackEngine::notice(const std::string& title, const std::string& text) {
  m_dlg = Dlg::Notice;
  m_noticeUntil = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
  m_panel.ShowDialog(title, text, {});
}

// STORE (manual 14.2 p. 39), with the device's questions. EXIT cancels.
void RackEngine::showStore(Dlg d) {
  using T = ArmDisplay::UiText;
  const Module m = presetModule();
  const std::string ask = "Please select an option:", title = m_panel.State().lcd.title, module = m_panel.State().lcd.slotName;
  m_dlg = d;
  if (d == Dlg::StoreWhat) {
    m_panel.ShowDialog(title, "Please select what to store:", {(isStomp(m) ? module : presetKind(m).title) + " Preset",
                                                               CanStoreSlot() ? "Entire Perf." : "Entire Rig", {}, {}});
  } else if (d == Dlg::StorePreset) {
    const auto p = m_preset.find(m);
    const bool own = p != m_preset.end() && !p->second.file.empty() && fileExists(p->second.file);   // the firmware's cannot be replaced
    m_panel.ShowDialog(own ? p->second.name : title, ask, {own ? m_fw.uiText(T::Replace) : std::string(), m_fw.uiText(T::StoreAs), own ? m_fw.uiText(T::Rename) : std::string(), {}});
  } else if (d == Dlg::StoreRig) {   // a rig Rig Manager sent to play is no file: nothing to replace. "Perf Slot": the plug-in's own way into a performance
    const bool file = !IsPreviewPath(m_settings.rigPath);
    m_panel.ShowDialog(RigName(), file ? ask : "\"Store As\" to create a new Rig",
                       {file ? m_fw.uiText(T::Replace) : std::string(), m_fw.uiText(T::StoreAs), file ? m_fw.uiText(T::Rename) : std::string(),
                        Performances().size() ? "Perf Slot" : ""});
  } else {
    m_panel.ShowDialog(PerformanceName() + " / " + std::to_string(m_perfSlot + 1), "Store Performance", {m_fw.uiText(T::Replace), "Other Slot", {}, "Export Rig"});
  }
}

void RackEngine::askName(Naming what, const std::string& name) {
  m_naming = what;
  m_typed = name;
  m_typing = true;
  showName();
}

void RackEngine::showName() {
  using T = ArmDisplay::UiText;
  const bool rename = m_naming == Naming::Rig || m_naming == Naming::Preset, more = m_naming == Naming::NewRig || (m_naming == Naming::NewAmp && hasCabinet());
  m_dlg = Dlg::Name;
  m_panel.ShowDialog(m_typed, m_naming == Naming::NewRig ? "Rig Name" : m_naming == Naming::NewAmp ? "Amplifier Name" : m_naming == Naming::NewCab ? "Cabinet Name"
                              : m_fw.uiText(rename ? T::Rename : T::StoreAs), {more ? "Next" : "Store", "Edit Name", {}, {}});
}

void RackEngine::finishName() {
  using T = ArmDisplay::UiText;
  const Module m = presetModule();
  std::string path, dir, name, ext;
  bool ok = false;
  if (m_naming == Naming::Rig) { RenameRig(m_typed); return; }   // says itself how it went
  if (m_naming >= Naming::NewRig) {   // a new profile: its three names, each one proposed for the next
    std::string& tag = m_stringEdits[m_naming == Naming::NewRig ? 1 : m_naming == Naming::NewAmp ? 16 : 32];
    if (m_typed.find_first_not_of(' ') != std::string::npos) tag = m_typed;   // else New ... stays
    if (m_naming == Naming::NewRig) { askName(Naming::NewAmp, tag); return; }
    if (m_naming == Naming::NewAmp && hasCabinet()) { askName(Naming::NewCab, tag); return; }
    m_typed = RigName();
    m_naming = Naming::RigAs;
  }
  if (m_naming == Naming::RigAs) ok = StoreRig(true, &path, m_typed);
  else if (m_naming == Naming::PresetAs) ok = StorePreset(m_typed);
  else {
    splitPath(m_preset[m].file, dir, name, ext);
    path = dir + "/" + safeName(m_typed) + ext;
    const auto files = listRigFiles(dir);
    if (lower(path) != lower(m_preset[m].file) || (path != m_preset[m].file && std::count(files.begin(), files.end(), path))) path = newPreset(m_typed);   // its own name is not taken
    splitPath(path, dir, name, ext);
    if ((ok = std::rename(m_preset[m].file.c_str(), path.c_str()) == 0)) { m_preset[m].file = path; m_preset[m].name = name; }
  }
  notice(ok ? m_fw.uiText(m_naming == Naming::Preset ? T::Rename : T::StoreAs) : "Store failed", ok ? m_typed : m_error);
}

bool RackEngine::CanStorePreset() const {
  const Module m = presetModule();
  if (!m_haveRig || browseFolder().empty()) return false;
  return presetKind(m).table && (!isStomp(m) || m_panel.Value(m_panel.StompTypeNrpn(), 0) != 0);
}

std::string RackEngine::newPreset(const std::string& name) {
  const std::string dir = presetFolder(presetModule());
  makeDir(browseFolder() + "/Presets");
  makeDir(dir);
  return uniquePath(dir, safeName(name), ".kipr");
}

bool RackEngine::StorePreset(const std::string& name) { return CanStorePreset() && storePreset(newPreset(name)); }

// The open module as a preset of the user's: a rig file whose AMP / CABINET it is, or with the effect in slot A, the input or the
// scales of the firmware's initialized rig. No rig has the output's settings: the firmware's first output preset is the form
bool RackEngine::storePreset(const std::string& path) {
  const Module m = presetModule();
  std::vector<uint8_t> init, out;
  std::string dir, name, ext, err;
  splitPath(path, dir, name, ext);
  Part p;
  bool ok;
  if (!hasProfile(m)) {
    std::map<int, int> values;
    takePart(m, p);
    for (const auto& nv : partValues(isStomp(m) ? Module::StompA : m, p)) values[nv.first] = nv.second;
    if (m != Module::Output) readFile(m_settings.fwDir + "/F/init.kipr", init);
    else if (!factoryPresets(m).empty()) init = factoryPresets(m)[0].rig;
    UpdateKipr(init, m_fw);   // to today's version, as the values are; until 2026-12-29 it stayed an old one, see LoadPreset
    ok = WriteKipr(init, values, {{m == Module::Output ? presetKind(m).name : 1, name}}, out, err);
  } else {
    auto strings = m_stringEdits;
    strings[1] = name;
    ok = WriteKipr(m_rigBytes, m_panel.Edits(), strings, out, err, m_prof.blobs);
  }
  if (!ok || !writeFile(path, out)) { m_error = "cannot write " + path; return false; }
  m_preset[m] = {isStomp(m) ? m_panel.Value(m_panel.StompTypeNrpn(), 0) : 0, name, path, {}};
  return true;
}

bool RackEngine::exportRig(std::string& path) {
  std::vector<uint8_t> out;
  std::string err;
  path = uniquePath(browseFolder(), safeName(RigName()), ".kipr");
  if (WriteKipr(m_rigBytes, m_panel.Edits(), m_stringEdits, out, err, m_prof.blobs) && writeFile(path, out)) return true;
  m_error = "cannot write " + path;
  return false;
}

// The performance / slot the STORE dialog's "Perf Slot" writes to: Slot - / Slot + pick the slot, RIG up / down the
// performance, Store writes (the slot takes the rig's name).
void RackEngine::showPickSlot() {
  const auto& lib = Performances();
  if (lib.size() == 0) return;
  m_pickPerf = std::max(0, std::min(m_pickPerf, (int)lib.size() - 1));
  const Performance& p = lib.at((size_t)m_pickPerf);
  const std::string& sn = p.slots[(size_t)m_pickSlot].name;
  m_dlg = Dlg::PickSlot;
  m_panel.ShowDialog("Perf Slot", p.name + " / " + std::to_string(m_pickSlot + 1) + (sn.empty() ? std::string() : ": " + sn),
                     {"Slot -", "Slot +", "Store", "Cancel"});
}

void RackEngine::handleDialog(RackButton b) {
  using B = RackButton;
  using T = ArmDisplay::UiText;
  if (m_dlg == Dlg::PickSlot && (b == B::Soft1 || b == B::Soft2)) {   // stay in the picker
    m_pickSlot = (m_pickSlot + (b == B::Soft2 ? 1 : 4)) % 5;
    showPickSlot();
    return;
  }
  const Dlg d = m_dlg;
  // a soft button without a label does nothing (2026-11-20: the STORE dialog of a Rig Manager preview has no
  // Replace; pressing that empty button closed the dialog). A notice has no buttons and closes on any key.
  if (d != Dlg::Notice && b >= B::Soft1 && b <= B::Soft4 && m_panel.State().lcd.softButton[(size_t)((int)b - (int)B::Soft1)].empty()) return;
  m_dlg = Dlg::None;
  m_panel.CloseDialog();
  std::string path;
  auto fileName = [](const std::string& p) { const size_t s = p.find_last_of("\\/"); return s == std::string::npos ? p : p.substr(s + 1); };
  const Module open = presetModule();
  if (d == Dlg::StoreWhat && b == B::Soft1) { showStore(Dlg::StorePreset); return; }
  if (d == Dlg::StoreWhat && b == B::Soft2) { showStore(CanStore() ? Dlg::StoreRig : Dlg::StoreSlot); return; }
  if (d == Dlg::Name && b == B::Soft1) finishName();
  else if (d == Dlg::Name && b == B::Soft2) { askName(m_naming, m_typed); return; }
  else if ((d == Dlg::StorePreset || d == Dlg::StoreRig) && (b == B::Soft2 || b == B::Soft3)) {
    const bool rig = d == Dlg::StoreRig, as = b == B::Soft2;
    const auto p = m_preset.find(open);
    askName(rig ? (as ? Naming::RigAs : Naming::Rig) : as ? Naming::PresetAs : Naming::Preset,
            rig ? RigName() : p != m_preset.end() ? p->second.name : isStomp(open) ? m_panel.State().lcd.title
                : hasProfile(open) ? rigTag(open == Module::Cab ? 32 : 16) : presetKind(open).title);
    return;
  } else if (d == Dlg::StorePreset && b == B::Soft1) {
    const Preset p = m_preset[open];
    const bool moved = DeleteRig(&path, p.file);   // the one before goes to Trash
    if (moved && storePreset(p.file)) notice(m_fw.uiText(T::Replace), p.name);
    else {
      if (moved) std::rename(path.c_str(), p.file.c_str());   // and comes back
      notice("Store failed", m_error);
    }
  } else if (d == Dlg::StoreSlot && b == B::Soft4) {
    if (exportRig(path)) notice("Export Rig", fileName(path));
    else notice("Store failed", m_error);
  } else if (d == Dlg::ConfirmDelete) {
    m_listAt = std::chrono::steady_clock::now();
    if (b == B::Soft1) {
      const int at = m_cursor;
      bool ok = true;
      for (const std::string& f : m_deletePath.empty() ? m_rigs : std::vector<std::string>{m_deletePath}) ok &= DeleteRig(&path, f);
      if (ok) notice(m_fw.uiText(T::Deleted), m_deletePath.empty() ? "Snapshots" : fileName(m_deletePath));
      else notice("Delete", m_error);
      openList(m_list);
      m_cursor = std::max(0, std::min(at, listSize() - 1));
      showList();
    }
  } else if (d == Dlg::ConfirmInit && b == B::Soft1) {
    initGlobals();
  } else if (d == Dlg::StoreRig && b == B::Soft1) {
    if (StoreRig(false, &path)) notice(m_fw.uiText(T::Replace), fileName(path));
    else notice("Store failed", m_error.empty() ? std::string("the rig was not written") : m_error);   // was silent: the rig just did not save
  } else if (d == Dlg::PickSlot && b == B::Soft3) {
    if (StoreRigToSlot(m_pickPerf, m_pickSlot, &path)) notice("Perf Slot", path);
    else notice("Store failed", m_error.empty() ? std::string("the slot was not written") : m_error);
  } else if ((d == Dlg::StoreSlot && b == B::Soft2) || (d == Dlg::StoreRig && b == B::Soft4)) {
    const int n = (int)Performances().size();
    m_pickPerf = std::max(0, std::min(m_perfIndex, n - 1));
    m_pickSlot = std::max(0, std::min(m_perfSlot, 4));
    showPickSlot();
    return;
  } else if (d == Dlg::StoreSlot && b == B::Soft1) {
    if (StoreSlot(&path)) notice(m_fw.uiText(T::Replace), path);
    else notice("Store failed", m_error.empty() ? std::string("the slot was not written") : m_error);
  }
  updateBrowseTabs();
}

// ---- rack controls -> model ---------------------------------------------------------------------

namespace {
const char* knobLabel(RackKnob k) {   // as engraved on the front panel
  switch (k) {
    case RackKnob::Gain: return "Gain";
    case RackKnob::Volume: return "Rig Volume";
    case RackKnob::NoiseGate: return "Noise Gate";
    case RackKnob::MasterVolume: return "Master Volume";
    case RackKnob::DelayFeedback: return "Delay Feedback";
    case RackKnob::DelayMix: return "Delay Mix";
    case RackKnob::ReverbTime: return "Reverb Time";
    case RackKnob::ReverbMix: return "Reverb Mix";
    default: return "";
  }
}

}  // namespace

// What a knob shows. The GAIN of a Liquid Profile is the one of its amp model (manual 14.2 p. 41); turnKnob has what it turns.
const char* RackEngine::knobPath(RackKnob k) const {
  switch (k) {
    case RackKnob::Gain: return m_panel.Liquid() ? "Stack/Amp/AmpModelGain" : "Stack/Amp/Gain";
    case RackKnob::Volume: return "Patch/Volume";
    case RackKnob::NoiseGate: return "Input/NoiseGate Intensity";
    case RackKnob::MasterVolume: return "Global/Main Volume";
    case RackKnob::DelayFeedback: return "Effects/StompEffects/Stomp 7/Feedback";
    case RackKnob::DelayMix: return "Effects/StompEffects/Stomp 7/DelayMix";
    case RackKnob::ReverbTime: return "Effects/StompEffects/Stomp 8/DecayTime";
    case RackKnob::ReverbMix: return "Effects/StompEffects/Stomp 8/DelayMix";
    default: return nullptr;
  }
}

double RackEngine::KnobValue(RackKnob k) const {
  if (const char* p = knobPath(k)) {
    const int n = nrpn(p);
    return m_panel.Knob01(n);
  }
  switch (k) {
    case RackKnob::Soft1: case RackKnob::Soft2: case RackKnob::Soft3: case RackKnob::Soft4:
      // PROFILER page: soft knob 1 is the Return Level, the others have nothing
      if (m_prof.phase != ProfPhase::Off) return k == RackKnob::Soft1 ? m_panel.Value(16077, 0) / 16383.0 : 0.0;
      return m_panel.SoftKnobValue01((int)k - (int)RackKnob::Soft1);
    case RackKnob::Browse: return (m_browsePos % 24 + 24) % 24 / 24.0;
    default: return 0.0;   // TYPE
  }
}

// ---- MIDI CC / NRPN from a floorboard (2026-11-20, owner's request; the map is the device's, see HandleMidiCC) ------

namespace {
const char* const kCcModuleName[9] = {"", "Stomp A", "Stomp B", "Stomp C", "Stomp D", "Stomp X", "Stomp MOD", "Delay", "Reverb"};
const char* const kRoman[4] = {"I", "II", "III", "IIII"};   // the effect buttons
std::string ccStomp(int slot, const char* param) { return "Effects/StompEffects/Stomp " + std::to_string(slot) + "/" + param; }
bool ccIsDelay(int type) { return type >= 145 && type <= 166; }    // Appendix B: Legacy Delay .. Quad Harmonic
bool ccIsReverb(int type) { return type >= 177 && type <= 193; }   // Legacy Reverb .. Spring Reverb
constexpr int kCcRotaryType = 69;                                  // Rotary Speaker
constexpr int kCcRotarySpeed = 30, kCcInfinity = 95;               // module parameters (address numbers)
}  // namespace

int RackEngine::ccSlotBase(int slot) const { return nrpn(ccStomp(slot, "Type").c_str()); }

// A module switch from MIDI: the module's On/Off as the panel's ON/OFF key sets it (an edit of the rig, as on the
// device). CC 26 / 28 switch DLY / REV off "without spillover": the slot's StompMuteTail action (ActionController1 in
// ProfMIDI.xml) = 0 cuts the tail, 1 lets it ring out as CC 27 / 29 do (measured 2026-12-30; until then 1 was sent, and nothing was cut).
void RackEngine::ccSetModule(int slot, bool on, bool cutTail) {
  const int base = ccSlotBase(slot);
  const int en = nrpn(ccStomp(slot, "[EnableParam]").c_str());
  if (base < 0 || en < 0) return;
  if (m_panel.Value(base, 0) == 0) { ShowKnobValue(kCcModuleName[slot], "empty"); return; }   // nothing to switch; the device says so too
  if (slot >= 7) {
    const int mute = nrpn(ccStomp(slot, "StompMuteTail").c_str());
    if (mute >= 0) sendNrpn(mute, on || !cutTail);
  }
  m_panel.SetValue(en, on ? 1 : 0);
}

int RackEngine::linkNrpn(int i) const {
  static const char* const path[4] = {"System/MIDI/VolumePedal_to_Wah", "System/MIDI/PitchPedal_to_Wah", "System/MIDI/Morph_to_Wah",
                                      "System/MIDI/Morph_to_Pitch"};
  return i >= 0 && i < 4 ? nrpn(path[i]) : -1;
}

void RackEngine::syncLinksToModel() {
  for (int i = 0; i < 4; ++i) {
    const int n = linkNrpn(i);
    if (n >= 0) m_panel.Receive(n, m_link[i], false);   // shown, not an edit of the rig
  }
  for (const auto& kv : m_own) m_panel.Receive(kv.first, kv.second, false);
  for (int cc : {1, 4, 7}) m_panel.Receive(kPedalKnob + cc, Pedal(cc) >= 0 ? Pedal(cc) : cc == 7 ? 16383 : 0, false);   // not moved yet: the volume is up
  m_panel.Receive(kPedalKnob + 11, m_morphPos, false);
  m_panel.Receive(kPrgKnob, m_program, false);
}

// What the boot stream sets, which is what the engine gets when nothing was changed; the firmware's default for the rest
void RackEngine::initGlobals() {
  PanelModel boot;
  boot.SetFirmware(&m_fw);
  boot.SetRig(&m_rig, &m_stream);
  const auto writes = m_dspWrites;
  for (const auto& kv : writes) {
    if (!isSetting(kv.first)) continue;
    const ParamFormat* f = m_fw.paramFormat(m_fw.pathFor(kv.first));
    m_panel.SetGlobal(kv.first, boot.Value(kv.first, f ? f->def : 0));
  }
  for (auto& kv : m_own) kv.second = kv.first < kPerfLoad;
  SetPedalLinks({});
  m_linksChanged = true;
}

void RackEngine::SetPedalLinks(const std::string& links) {
  for (int i = 0; i < 4; ++i) m_link[i] = i < (int)links.size() ? (links[(size_t)i] == '1' ? 1 : 0) : (i >= 2 ? 1 : 0);
  if (m_link[kLinkWahToVol] && m_link[kLinkMorphToWah]) m_link[kLinkMorphToWah] = 0;       // the pairs exclude each other
  if (m_link[kLinkWahToPitch] && m_link[kLinkMorphToPitch]) m_link[kLinkMorphToPitch] = 0;
  syncLinksToModel();
}

std::string RackEngine::PedalLinks() const {
  std::string s;
  for (int i = 0; i < 4; ++i) s += m_link[i] ? '1' : '0';
  return s;
}

bool RackEngine::linkWrite(int n, int v) {
  if (n > kPedalKnob) {
    m_panel.ForgetEdit(n);
    if (n == kPrgKnob) m_program = v;
    else movePedal(n - kPedalKnob, v);
    return true;
  }
  const auto own = m_own.find(n);
  if (own != m_own.end()) {
    own->second = v;
    m_panel.ForgetEdit(n);
    return true;
  }
  int i = 0;
  while (i < 4 && linkNrpn(i) != n) ++i;
  if (i == 4 || n < 0) return false;
  m_link[i] = v ? 1 : 0;
  m_panel.ForgetEdit(n);   // a device setting: not stored with the rig, not undone with it
  // SystemMIDI: switching one of a pair on switches the other off (..._is_activated -> DeActivate...)
  static const int partner[4] = {kLinkMorphToWah, kLinkMorphToPitch, kLinkWahToVol, kLinkWahToPitch};
  if (m_link[i]) {
    m_link[partner[i]] = 0;
    const int pn = linkNrpn(partner[i]);
    if (pn >= 0) m_panel.Receive(pn, 0, false);
  }
  m_linksChanged = true;
  return true;
}

// Stomps.xml: PedalWahType Used = (Type 1..10, or 12 with PedalMode > 1, or 116 Wah Pedal Booster) AND the module is on;
// PedalPitchType Used = (Type 11 Pedal Pitch or 13 Pedal Vinyl Stop) AND on. PedalMode 2 = On, 3..5 = Bypass @ ...
int RackEngine::activeStompsOfKind(bool wah) const {
  int count = 0;
  for (int slot = 1; slot <= 8; ++slot) {
    const int base = ccSlotBase(slot), en = nrpn(ccStomp(slot, "[EnableParam]").c_str());
    if (base < 0 || en < 0 || m_panel.Value(en, 0) == 0) continue;
    const int type = m_panel.Value(base, 0);
    const int mode = m_panel.Value(nrpn(ccStomp(slot, "PedalMode").c_str()), 2);
    const bool used = wah ? ((type >= 1 && type <= 10) || (type == 12 && mode > 1) || type == 116) : (type == 11 || type == 13);
    count += used;
  }
  return count + (wah && m_panel.HasFixedFx() && m_panel.Value(661) != 0 && m_panel.Value(662) > 1);   // and the fixed Wah Wah (Patch.xml)
}

bool RackEngine::wahToVolumeRouting() const {
  return activeStompsOfKind(true) == 0 && m_link[kLinkWahToVol] && !(m_link[kLinkWahToPitch] && activeStompsOfKind(false) > 0);
}

void RackEngine::looperKey(int index, bool press) {
  if (index < 0 || index >= kLooperKeys) return;
  // pushed one by one: press and release in the same idle tick must both reach the DSP, in order (m_unsent keeps the
  // last value of a parameter only)
  queueDsp(kLooperKey0 + index, press ? 1 : 0);
  pushUnsent();
}

void RackEngine::movePedal(int cc, int v) {
  if (cc == 11) { SetMorphPosition(v); return; }
  sendPedal(cc, v);
  if (cc == 1 && m_link[kLinkWahToPitch]) sendPedal(4, v);
  if (cc == 1 && wahToVolumeRouting()) sendPedal(7, v);
}

void RackEngine::sendPedal(int id, int v) {
  const int i = id == 1 ? 0 : id == 4 ? 1 : 2;
  m_pedal[i] = std::max(0, std::min(16383, v));
  m_panel.Receive(kPedalKnob + id, m_pedal[i], false);
  queueDsp(id, m_pedal[i]);
  pushUnsent();
}

void RackEngine::resendPedals() {
  const int ids[3] = {1, 4, 7};
  for (int i = 0; i < 3; ++i)
    if (m_pedal[i] >= 0) queueDsp(ids[i], m_pedal[i]);
  pushUnsent();
}

// The rig's parameters with Morph values, at the current morph position (0..16383), as the ARM computes them
// (GetMorphedValueRaw, the rounding included; all its Parameter classes share it, so a delay's note value steps through
// the ones in between). The model keeps the rig's values (what the panel shows and STORE writes); a panel edit of a
// morphed parameter goes to the DSP as is until the position moves again.
void RackEngine::sendMorph() {
  std::map<int, int> shown;   // what the panel shows at this position (the model keeps the rig's values)
  for (const auto& kv : m_panel.MorphTargets()) {
    const int n = kv.first, b = kv.second, a = m_panel.Value(n, b);
    const int v = a + (int)((((int64_t)(b - a) * m_morphPos) + 0x2000) >> 14);
    queueDsp(n, v);
    if (v != a) shown[n] = v;
  }
  m_panel.SetMorphShown(shown);
  if (onMorphShown) onMorphShown();   // before the audio thread can get them
  for (int base : kSlots) if (IsCappedWahType(m_panel.Value(base, 0))) queueDsp(base + 10, m_panel.ShownValue(base + 10));   // its limit is the Manual's as it is now
  m_redraw = true;
}

void RackEngine::setMorph(int pos) {
  if (m_prof.before) return;   // a measurement runs, and sets the same parameters
  m_morphPos = std::max(0, std::min(16383, pos));
  m_panel.Receive(kPedalKnob + 11, m_morphPos, false);
  sendMorph();
  if (m_link[kLinkMorphToWah]) sendPedal(1, m_morphPos);     // MorphToWah
  if (m_link[kLinkMorphToPitch]) sendPedal(4, m_morphPos);   // MorphToPitch
  pushUnsent();
}

// Option + soft knob: move the Morph value of a parameter, from its own value if it has none, in the knob's own range and
// steps (PanelModel::TurnSoftKnob). An edit of the rig like a knob turn. False: the device cannot morph this parameter.
bool RackEngine::EditMorphTarget(int n, double d01) {
  if (!m_panel.CanMorph(n)) return false;
  const ParamFormat* steps = m_panel.SemitoneFormat(n);
  const int lo = m_fw.paramFormat(m_fw.pathFor(n))->min, hi = steps ? steps->max : 16383, step = steps ? 1 << steps->shift : 1;
  m_morphAcc += d01 * (double)(steps ? hi - lo : 16383) / step;
  const int d = (int)m_morphAcc * step;
  m_morphAcc -= (int)m_morphAcc;
  if (!d) return true;
  const int own = m_panel.Value(n), was = m_panel.Value(kMorphId + n, -1), v = std::max(lo, std::min(hi, (was < 0 ? own : was) + d));
  m_panel.SetValue(kMorphId + n, v == own ? -1 : v);
  return true;
}

// Patch/MorphRampRise / Fall: an index 0..115 into the firmware's RiseFallListTime ("0 s" .. "32.0 s"). With the rig's
// tempo on they are note values and follow it (manual 14.2, "Morphing"): RiseFallListNote is that list at 120 bpm.
double RackEngine::morphRampSeconds(bool rise) const {
  const char* path = rise ? "Patch/MorphRampRise_AsTime" : "Patch/MorphRampFall_AsTime";
  const int n = nrpn(rise ? "Patch/MorphRampRise" : "Patch/MorphRampFall");
  const ParamFormat* f = m_fw.paramFormat(path);
  const int idx = n >= 0 ? m_panel.Value(n, f && f->def >= 0 ? f->def : 67) : 67;
  const std::string s = m_fw.formatValue(path, idx);
  const double at120 = s.empty() ? 2.0 : std::max(0.0, std::atof(s.c_str()));
  return m_panel.Value(nrpn("Patch/TempoEnable"), 0) ? at120 * 120.0 / TempoBpm() : at120;
}

void RackEngine::HandleRemoteController(int cc, int v) {
  if (cc == 1 || cc == 4 || cc == 7 || cc == 11) movePedal(cc, v);
  else if (cc == 80) morphButton(v != 0, false);
  else if (cc >= 75 && cc <= 78) effectButton(cc - 75, v != 0);
  else HandleMidiCC(cc, v > 0 ? std::max(1, v >> 7) : 0);
}

bool RackEngine::HandleMidiCC(int cc, int v) {
  v = std::max(0, std::min(127, v));
  // A floorboard that never sends the release: the second press without a 0 in between tells. From then on a press is a whole one, as
  // from a latching pedal; held, TAP started the beat scanner after the last tap, and CC 48 / 49 in PERFORM scrolled on for ever.
  if (cc == 30 || cc == 81 || cc == 82 || (Performing() && (cc == 48 || cc == 49))) {
    if (!v) { m_ccDown.erase(cc); m_ccZeros = true; }
    m_ccNoRelease = v && (!m_ccDown.insert(cc).second || m_ccNoRelease);
  }
  const bool single = m_latchPedal || m_ccNoRelease;
  switch (cc) {
    case 32: m_midiBank = std::max(1, std::min(5, v)); return false;   // Bank Select LSB (the MSB, CC 0, stays 1: ignored)
    case 1: case 4: case 7: case 11: movePedal(cc, Midi7To14(v)); return true;   // the wah, pitch, volume and morph pedals
    // Looper Start / Stop (the doc: 1 when the button is hit, 0 at release): the Remote's first two looper keys,
    // Record / Play / Overdub and Stop (NRPN 125/88, 125/89). A latching pedal sends one message per press, here and below.
    case 81: case 82:
      looperKey(cc - 81, v != 0 || m_latchPedal);
      if (single) looperKey(cc - 81, false);
      return true;
    case 80:   // the morph button (1 press / 0 release; Momentary per rig); from a latching pedal the value is the state
      if (m_latchPedal) startMorphRamp(v != 0 ? 16383 : 0);
      else morphButton(v != 0);
      return true;
    case 17: case 18: case 19: case 20: ccSetModule(cc - 16, v != 0, false); return true;   // A..D
    case 22: ccSetModule(5, v != 0, false); return true;                                    // X
    case 24: ccSetModule(6, v != 0, false); return true;                                    // MOD
    case 26: case 27: ccSetModule(7, v != 0, cc == 26); return true;                        // DLY
    case 28: case 29: ccSetModule(8, v != 0, cc == 28); return true;                        // REV
    case 16: {   // "toggles all modules A-REV between on and off": off if any is on (remembered), else those back on
      std::vector<int> on;
      for (int slot = 1; slot <= 8; ++slot) {
        const int base = ccSlotBase(slot), en = nrpn(ccStomp(slot, "[EnableParam]").c_str());
        if (base >= 0 && en >= 0 && m_panel.Value(base, 0) != 0 && m_panel.Value(en, 0) != 0) on.push_back(slot);
      }
      if (!on.empty()) {
        for (int slot : on) ccSetModule(slot, false, false);
        m_ccAllOn = on;
      } else {
        std::vector<int> back = m_ccAllOn;
        if (back.empty()) for (int slot = 1; slot <= 8; ++slot) if (m_panel.Value(ccSlotBase(slot), 0) != 0) back.push_back(slot);
        for (int slot : back) ccSetModule(slot, true, false);
        m_ccAllOn.clear();
      }
      return true;
    }
    case 30: {   // TAP: 1 on press, 0 on release (one tap per press), or a lone 0 from a floorboard that sends one event
      // Into the DSP's own TAP (dspTap): it measures the taps, and held (no 0 for a while) it runs its beat scanner.
      // Following the host's tempo, TAP only moves the beat (tap()).
      if (single) { m_ccTapHeld = false; tapOnce(); return true; }
      const bool dsp = !HostTempoActive() && !m_softTap.load(std::memory_order_relaxed);
      if (v != 0) { if (dsp) dspTap(true); else tap(); m_ccTapHeld = true; }
      else if (m_ccTapHeld) { m_ccTapHeld = false; dspTap(false); }
      else if (dsp) { dspTap(true); dspTap(false); }
      else tap();
      return true;
    }
    case 75: case 76: case 77: case 78: effectButton(cc - 75, v != 0, m_latchPedal); return true;   // effect buttons I-IIII
    case 33: case 34: case 35: {   // rotary speed / delay infinity / delay + reverb freeze, across the modules
      for (int slot = 1; slot <= 8; ++slot) {
        const int base = ccSlotBase(slot);
        if (base < 0) continue;
        const int type = m_panel.Value(base, 0);
        int n = -1;
        if (cc == 33 && type == kCcRotaryType) n = base + kCcRotarySpeed;
        if (cc == 34 && ccIsDelay(type)) n = base + kCcInfinity;
        if (cc == 35 && (ccIsDelay(type) || ccIsReverb(type))) n = nrpn(ccStomp(slot, "Freeze").c_str());
        // playing controls, not edits of the rig (as the device's footswitch macros)
        if (n >= 0) m_panel.SetGlobal(n, v != 0 ? m_panel.OnValue(n) : 0);
      }
      return true;
    }
    case 47:   // performance mode: the performance a following slot selection (50-54) loads
      if (Performing() && Performances().size() > 0) {
        m_ccPerfPreselect = std::min(v, (int)Performances().size() - 1);
        ShowKnobValue("Performance " + std::to_string(m_ccPerfPreselect + 1), Performances().at((size_t)m_ccPerfPreselect).name);
      }
      return true;
    case 48: case 49: {
      const int dir = cc == 48 ? 1 : -1;
      if (m_latchPedal || (single && Performing())) { v = 0; m_ccPerfHeld = false; }   // one step
      if (Performing()) {   // the preselected performance: 0 = one step; 1 = one step, then (held) scrolling until the 0
        if (v == 0 && m_ccPerfHeld) { m_ccPerfHeld = false; m_perfScroll.on = false; return true; }
        m_ccPerfHeld = v != 0;
        perfPreselectStep(dir);
        if (v != 0 && m_ccZeros) {   // "after a timeout the PROFILER starts to scroll": 600 ms, then a step every 200 ms (inferred); not before a 0 has shown that one can stop it
          m_perfScroll.on = true;
          m_perfScroll.dir = dir;
          m_perfScroll.next = std::chrono::steady_clock::now() + std::chrono::milliseconds(600);
        }
        return true;
      }
      // browser: 0 = the next / previous rig, 1 = five rigs on, 2 = the first rig of the next bank of five (up) / the
      // last rig of the next lower bank (down); view and sorting apply (BrowseList)
      const auto list = BrowseList();
      if (list.empty()) return true;
      const int n = (int)list.size();
      int cur = (int)(std::find(list.begin(), list.end(), m_settings.rigPath) - list.begin());
      if (cur >= n) cur = 0;
      int to = v == 1 ? cur + 5 * dir : v >= 2 ? (dir > 0 ? (cur / 5 + 1) * 5 : (cur / 5) * 5 - 1) : cur + dir;
      to = ((to % n) + n) % n;
      SelectRig(list[(size_t)to]);
      ShowKnobValue("Rig", rigInfo(list[(size_t)to]).name);
      return true;
    }
    case 50: case 51: case 52: case 53: case 54: {
      // "value 0 closes transaction"; the slot / rig that is already loaded: its 1 and 0 are the morph button
      // ("subsequent #50 with alternating value 1 and 0 trigger Morphing", Rise / Fall / Momentary apply)
      if (v == 0 && !m_latchPedal) {
        if (m_ccSlotMorphHeld) { m_ccSlotMorphHeld = false; morphButton(false); }
        return true;
      }
      const int k = cc - 50;
      const bool morphs = m_panel.Value(nrpn("System/RigKeyMorphBehaviour"), 1) != 0;   // "Rig Button Morph"; off: loaded again, as stored
      if (Performing()) {
        if ((m_ccPerfPreselect < 0 || m_ccPerfPreselect == m_perfIndex) && k == m_perfSlot && morphs) {
          m_ccPerfPreselect = -1;
          m_ccSlotMorphHeld = true;
          morphButton(true, m_latchPedal);
          return true;
        }
        const int perf = m_ccPerfPreselect >= 0 ? m_ccPerfPreselect : m_perfIndex;
        m_ccPerfPreselect = -1;
        if ((size_t)perf < Performances().size() && !m_perfLib.at((size_t)perf).slotOn[(size_t)k]) return true;   // switched off
        m_dropChanges = true;   // a slot loaded from a foot controller is the stored one (manual 14.2 p. 329)
        m_forceReload |= perf == m_perfIndex && k == m_perfSlot;
        selectPerf(perf, k, false);
        return true;
      }
      // browser: the k-th of the five rigs around the current one (its bank of five)
      const auto list = BrowseList();
      if (list.empty()) return true;
      int cur = (int)(std::find(list.begin(), list.end(), m_settings.rigPath) - list.begin());
      if (cur >= (int)list.size()) cur = 0;
      const int to = (cur / 5) * 5 + k;
      if (to == cur && list[(size_t)cur] == m_settings.rigPath) {
        if (morphs) {
          m_ccSlotMorphHeld = true;
          morphButton(true, m_latchPedal);
          return true;
        }
        m_forceReload = true;
      }
      if (to < (int)list.size()) {
        SelectRig(list[(size_t)to]);
        ShowKnobValue("Rig", rigInfo(list[(size_t)to]).name);
      }
      return true;
    }
    case 10: case 68: case 69: case 70: case 71: case 72: case 73: {   // 72: of a Liquid Profile the Generic Gain as well (the device: the amp model's)
      const char* path = cc == 10 ? "Patch/Panorama" : cc == 68 ? knobPath(RackKnob::DelayMix) : cc == 69 ? knobPath(RackKnob::DelayFeedback)
                       : cc == 70 ? knobPath(RackKnob::ReverbMix) : cc == 71 ? knobPath(RackKnob::ReverbTime) : cc == 72 ? "Stack/Amp/Gain" : "Global/MonitorOutputVolume";
      const int n = nrpn(path);
      if (n < 0) return true;
      const int value = Midi7To14(v);
      if (cc == 73) m_panel.SetGlobal(n, value);   // a device setting (MIDI-only monitor volume, NRPN 16285)
      else m_panel.SetValue(n, value);
      const char* label = cc == 10 ? "Panorama" : cc == 68 ? "Delay Mix" : cc == 69 ? "Delay Feedback" : cc == 70 ? "Reverb Mix"
                        : cc == 71 ? "Reverb Time" : cc == 72 ? (m_panel.Liquid() ? "Generic Gain" : "Gain") : "Monitor Volume";
      ShowKnobValue(label, FormatValue(path, value));
      return true;
    }
    default:
      return false;
  }
}

void RackEngine::HandleMidiNrpn(int n, int v) {
  constexpr int kFirstGlobal = 16256;   // as Rig Manager's writes (RmLink): rig units below, device globals from here
  if (n >= kLooperKey0 && n < kLooperKey0 + kLooperKeys) {   // page 125, 88..94: the looper keys (not in ProfMIDI.xml)
    looperKey(n - kLooperKey0, v != 0);
    return;
  }
  if (n < 0 || n > 16383 || m_fw.pathFor(n).empty()) return;   // not a parameter of this firmware
  v = std::max(0, std::min(16383, v));
  if (n < kFirstGlobal) m_panel.SetValue(n, v);
  else m_panel.SetGlobal(n, v);
}

// What a knob turned by hand edits: the rig's own value, or with the Morph sound on that one's (kMorphId + n). On the way there the
// device allows no edits, as they could be for either (manual 14.2 p. 175): -1, and the display says so.
int RackEngine::editId(int n) {
  if ((!m_morphPos && !m_morphRamp.on) || !m_panel.CanMorph(n)) return n;
  if (m_morphPos == 16383 && !m_morphRamp.on) return kMorphId + n;
  ShowKnobValue("Morph", "no edits half way");
  return -1;
}

// GAIN, VOLUME ... and a knob of the open page. The gain of an amp model (kModelGain) follows the Generic Gain, which is what a rig
// keeps, so that is the one to turn; the model's only goes as far as that amp's own. False: not possible now (editId).
bool RackEngine::turnKnob(int n, double delta) {
  if (n == kModelGain) {
    m_gainShown = {};
    if (delta > 0 && m_panel.Value(n) >= 16383) return true;
    if (!m_ready.load(std::memory_order_relaxed)) m_panel.Receive(n, std::max(0, std::min(16383, m_panel.Value(n) + (int)std::lround(delta * 16383.0))), false);   // no DSP to say it
    n = kGenericGain;
  }
  const int id = editId(n), was = m_panel.Value(n), morph = m_panel.Value(kMorphId + n, -1);
  if (id < 0) return false;
  if (id != n) {
    EditMorphTarget(n, delta);
    sendMorph();
    return true;
  }
  int soft = 0;
  while (soft < 4 && m_panel.SoftKnobNrpn(soft) != n) ++soft;
  if (soft < 4) m_panel.TurnSoftKnob(soft, delta);
  else m_panel.SetValue(n, was + (int)std::lround(delta * 16383.0));
  const int now = m_panel.Value(n);
  if (morph >= 0 && now != was && (was - morph) * (now - morph) <= 0) m_panel.EndMorph(n);   // past its Morph value: not morphed any more (p. 176)
  return true;
}

// MASTER VOLUME counts 0..10 on the device, without dB (manual 14.2 p. 35)
std::string RackEngine::knobText(RackKnob k, int value) const {
  if (k != RackKnob::MasterVolume) return FormatValue(knobPath(k), value);
  if (!m_own.at(kOutLink)) return "Main Out is not linked";
  char t[16];
  std::snprintf(t, sizeof t, "%.1f", value / 1638.3);
  return t;
}

void RackEngine::ResetKnob(RackKnob k) {
  if (Mode() == 0 || (m_prof.before && k != RackKnob::MasterVolume)) return;   // the device is off, or measures
  int n = -1;
  std::string path, label;
  if (const char* p = knobPath(k)) {
    path = p;
    label = knobLabel(k);
    n = nrpn(p);
  } else if (k >= RackKnob::Soft1 && k <= RackKnob::Soft4) {
    if (m_prof.phase != ProfPhase::Off) return;   // PROFILER page: Return Level, a measurement setting
    const int i = (int)k - (int)RackKnob::Soft1;
    n = m_panel.SoftKnobNrpn(i);
    path = n >= 0 ? m_fw.pathFor(n) : std::string();
    label = m_panel.State().lcd.knobLabel[(size_t)i];
  } else {
    return;
  }
  if (n == kModelGain) {   // turnKnob
    m_panel.Receive(n, m_panel.LoadedValue(n, 0), false);
    n = kGenericGain;
  }
  const int id = n < 0 ? -1 : editId(n);
  if (id < 0) return;
  int target = m_panel.LoadedValue(id, -1);
  if (id != n) {   // the Morph sound: as morphed in the rig, or not at all
    m_panel.SetValue(id, target);
    sendMorph();
    target = m_panel.ShownValue(n);
  } else {
    if (target < 0) {
      const ParamFormat* f = path.empty() ? nullptr : m_fw.paramFormat(path);
      if (!f || f->def < 0) return;
      target = f->def;
    }
    constexpr int kFirstGlobal = 16256;   // rig units below (an edit), device settings from here
    if (n < kFirstGlobal) m_panel.SetValue(n, target);
    else if (k != RackKnob::MasterVolume) m_panel.SetGlobal(n, target);
    else
      for (int i = 0; i < 5; ++i)   // every linked output, like HandleKnob
        if (m_own[kOutLink + i]) m_panel.SetGlobal(n + i, target);
  }
  if (nrpn(path.c_str()) == kModelGain) target = m_panel.Value(kModelGain);
  ShowKnobValue(label.empty() ? path : label, knobPath(k) ? knobText(k, target) : FormatValue(path.c_str(), target));
}

void RackEngine::HandleKnob(RackKnob k, double delta) {
  if (Mode() == 0 || (m_prof.before && k != RackKnob::MasterVolume && k != RackKnob::Soft1)) return;
  if (const char* p = knobPath(k)) {
    const int n = nrpn(p), d = (int)std::lround(delta * 16383.0);
    if (n < 0) return;
    if (k != RackKnob::MasterVolume) {
      if (!turnKnob(n, delta)) return;
    } else {
      for (int i = 0; i < 5; ++i)   // every linked output (manual 14.2 p. 131)
        if (m_own[kOutLink + i]) m_panel.SetGlobal(n + i, m_panel.Value(n + i, 8192) + d);
    }
    ShowKnobValue(knobLabel(k), knobText(k, m_panel.ShownValue(n)));
    return;
  }
  switch (k) {
    case RackKnob::Soft1: case RackKnob::Soft2: case RackKnob::Soft3: case RackKnob::Soft4: {
      const int i = (int)k - (int)RackKnob::Soft1;
      closeList();   // it covers what they turn
      if (m_fxPage >= 0) {   // effect-button assignment: soft knob n steps target n through the list
        const auto& list = m_fw.matrixTargets();
        constexpr double kStep = 0.025;   // ~a full knob sweep over the 41 targets
        m_fxKnobAcc[i] += delta;
        const int steps = (int)(m_fxKnobAcc[i] / kStep);
        if (steps != 0 && !list.empty()) {
          m_fxKnobAcc[i] -= steps * kStep;
          const int cur = m_panel.Value(fxParam(m_fxPage, "NRPN", i + 1), 0);
          int idx = 0;
          for (size_t k2 = 0; k2 < list.size(); ++k2) if (list[k2].first == cur) idx = (int)k2;
          idx = std::max(0, std::min((int)list.size() - 1, idx + steps));
          fxSetTargets(m_fxPage, {{i + 1, list[(size_t)idx].first}});
        }
        return;
      }
      if (m_prof.phase != ProfPhase::Off) {   // PROFILER: soft knob 1 is the Return Level (the DSP sets it too)
        if (i == 0) {
          const int n = 16077;
          sendNrpn(n, std::max(0, std::min(16383, m_panel.Value(n, 0) + (int)std::lround(delta * 16383.0))));
          ShowKnobValue("Return Level", FormatValue("Profiling/Return Level", m_panel.Value(n, 0)));
          updateProfilingView();
        }
        return;
      }
      {   // [value] in the popup = the value before this turn began (kept while the popup stays up)
        const LcdState& L0 = m_panel.State().lcd;
        if (!(m_panel.PopupOpen() && L0.popupLabel == L0.knobLabel[(size_t)i])) m_touchOrig = L0.knobValue[(size_t)i];
      }
      if (m_panel.SoftKnobNrpn(i) == nrpn("Patch/Tempo") && !HostTempoActive()) enableRigTempo();   // like TAP (manual 14.2 p. 82)
      if (m_panel.SoftKnobNrpn(i) < 0 || !turnKnob(m_panel.SoftKnobNrpn(i), delta)) return;
      // An edit page shows each soft knob's value under its name; the rig page shows only the names
      // (Bass / Middle / Treble / Presence), so there the value pops up like the front knobs'.
      const LcdState& L = m_panel.State().lcd;
      if (L.home && m_panel.SoftKnobNrpn(i) >= 0 && !L.knobValue[(size_t)i].empty())
        ShowKnobValue(L.knobLabel[(size_t)i], L.knobValue[(size_t)i]);
      else if (!L.home && m_panel.SoftKnobNrpn(i) >= 0 && !L.knobValue[(size_t)i].empty()) {   // edit page: value, stored value, bar
        ShowKnobValue(L.knobLabel[(size_t)i], L.knobValue[(size_t)i], m_touchOrig, (float)m_panel.SoftKnobValue01(i));
      }
      return;
    }
    case RackKnob::Browse: case RackKnob::Type:   // one detent per call
      turnList(k == RackKnob::Type, delta > 0 ? 1 : -1);
      break;
    default: break;
  }
}

void RackEngine::HandleButton(RackButton b) {
  using B = RackButton;
  using M = Module;
  using T = ArmDisplay::UiText;
  if (m_dlg == Dlg::PickSlot && (b == B::RigUp || b == B::RigDown)) {   // the picker: another performance
    m_pickPerf += b == B::RigUp ? 1 : -1;
    const int n = (int)Performances().size();
    m_pickPerf = (m_pickPerf + n) % std::max(1, n);
    showPickSlot();
    return;
  }
  if (m_dlg != Dlg::None) {   // a dialog takes the soft buttons and EXIT; any other key just closes it
    const bool answer = b == B::Soft1 || b == B::Soft2 || b == B::Soft3 || b == B::Soft4 || b == B::Exit;
    handleDialog(b);
    if (answer) return;
  }
  if (fxPageButton(b)) return;   // the effect-button assignment page takes its keys
  if (listButton(b)) return;
  const bool home = m_panel.State().lcd.home;
  if (m_prof.phase != ProfPhase::Off) {
    if (m_prof.before && deadKey(b)) return;
    // ON/OFF while listening to the profile: the reference amp is muted; any other key brings it back (manual 14.2 p. 381)
    muteReference(b == B::OnOff && !m_prof.muted && m_panel.Value(16065, 0) == 0);
    if (b == B::Soft1 || b == B::Soft2 || b == B::Soft3 || b == B::Soft4) {
      profilingButton((int)b - (int)B::Soft1);
      return;
    }
  }
  switch (b) {
    case B::Quick: quickKey(); break;
    case B::Soft1: case B::Soft2: case B::Soft3: case B::Soft4:
      // tuner screen: 1 Mute Signal, 2 display style, 3 sharps or flats, 4 Tuner@Volume 0
      if (Mode() == 1) {
        const int i = (int)b - (int)B::Soft1;
        if (i == 1) m_panel.ToggleTunerStyle();
        else if (i == 2) m_panel.ToggleTunerSharps();
        else m_panel.PressSoftButton(i);
      } else if (home && Mode() == 3) {
        if (m_panel.State().lcd.softButton[(size_t)((int)b - (int)B::Soft1)].empty()) break;
        if (b == B::Soft4) { if (m_perfSlot > 0 && !ToggleSlot(m_perfIndex, m_perfSlot)) notice("Slot Enabled", m_error); }
        else if (b == B::Soft1) m_panel.PressModule(M::Performance);
        else openList(List::Arrange);
      }
      // rig page: soft buttons 1 / 2 are the browser's filter and sort order
      else if (home && b == B::Soft1) openList(List::Views);
      else if (home && b == B::Soft2) openList(List::Sorting);
      else if (home && b == B::Soft4 && CanStore()) {
        std::string path;
        if (StoreSnapshot(&path)) notice(m_fw.uiText(T::SnapshotTaken), path.substr(path.find_last_of("\\/") + 1));
      } else if (const std::string a = m_panel.SoftAction((int)b - (int)B::Soft1); !a.empty()) softAction(a);
      else m_panel.PressSoftButton((int)b - (int)B::Soft1);
      break;
    case B::Store: {
      if (m_panel.SoftAction(0) == "Fx1" && fxUnused()) { autoAssign(); break; }   // the Effect Buttons page (manual 14.2 p. 336)
      if (!CanStore() && !CanStoreSlot()) break;
      if (m_prof.unstored && CanStore()) { askName(Naming::NewRig, RigName()); break; }   // a new rig, named with its amplifier and cabinet (manual 14.2 p. 390)
      showStore(CanStorePreset() ? Dlg::StoreWhat : CanStore() ? Dlg::StoreRig : Dlg::StoreSlot);
      break;
    }
    case B::Copy: Copy(); break;
    case B::Paste: Paste(); break;
    // section keys: the whole section in / out of the signal path
    // section keys: the "Mute" parameters are 1 while the section plays (see PanelModel::Rebuild)
    case B::Stomps: case B::Stack: case B::Effects: {
      const char* path = b == B::Stomps ? "Effects/StompEffects/Mute" : b == B::Stack ? "Stack/Mute" : "Effects/Mute";
      const int n = nrpn(path);
      if (n < 0) break;
      m_panel.SetValue(n, m_panel.Value(n) ? 0 : 1);
      break;
    }
    case B::Undo: case B::Redo: {   // what was undone / redone, with its value now
      if (m_keepSteps) break;   // the rig of the last step is not loaded yet
      const int n = b == B::Undo ? m_panel.UndoNrpn() : m_panel.RedoNrpn();
      if (n == PanelModel::kRigStep) {   // a pasted rig / amp / cabinet: back to the rig as it was, and forth
        stepRig(b == B::Undo);
        m_noteAfter = b == B::Undo ? "Undo" : "Redo";
        break;
      }
      if (n < 0) break;
      const bool group = m_panel.StepIsGroup(b == B::Undo);
      if (b == B::Undo) m_panel.Undo(); else m_panel.Redo();
      if (const std::string what = group ? groupName(n) : std::string(); !what.empty()) { ShowKnobValue(b == B::Undo ? "Undo" : "Redo", what); break; }
      const bool morph = n >= kMorphId;
      const int v = m_panel.Value(n, morph ? -1 : 0);
      const std::string path = m_fw.pathFor(morph ? n - kMorphId : n);
      std::string name = fxTargetName(morph ? n - kMorphId : n) + (morph ? " Morph" : "");
      if (const size_t at = name.find(": on/off"); at != std::string::npos) name.resize(at);   // "A: Off", not "A: on/off: Off"
      const int fx = nrpn("ModMatrix/Slot1/Source"), slot = fx < 0 || n < fx || n >= fx + 128 ? -1 : (n - fx) / 32;
      ShowKnobValue(b == B::Undo ? "Undo" : "Redo", slot >= 0 ? std::string("Effect Button ") + kRoman[slot] : name + ": " + (v < 0 ? "Off" : FormatValue(path.c_str(), v)));
      break;
    }
    case B::Exit: m_panel.PressExit(); break;
    case B::OnOff: m_panel.PressOnOff(); break;
    case B::PageLeft: case B::PageRight: {   // on PERFORM's home page the slots (manual 14.2 p. 327)
      const int dir = b == B::PageLeft ? -1 : 1;
      if (home && Mode() == 3) StepSlot(dir); else m_panel.PressPage(dir);
      break;
    }
    // performance mode: up / down = performance, left / right = slot; browser: rigs, up / down = the next group of them
    case B::RigLeft: if (Performing()) StepSlot(-1); else StepRig(-1); break;
    case B::RigRight: if (Performing()) StepSlot(+1); else StepRig(+1); break;
    case B::RigUp: if (Performing()) StepPerformance(+1); else StepRigGroup(-1); break;
    case B::RigDown: if (Performing()) StepPerformance(-1); else StepRigGroup(+1); break;
    case B::Tap:   // the tempo shows while tapping (the DSP's answer replaces it when it comes, onDspValue)
      tapOnce();
      ShowKnobValue(HostTempoActive() ? "Tempo (host)" : "Tempo", FormatValue("Patch/Tempo", m_panel.Value(tempoParam(), 120 * 64)));
      break;
    default:
      if (const M m = ModuleOfButton(b); m != M::Count) {
        m_panel.PressModule(m);
        // the page of a module that cannot be heard because its section is off: the device says so
        const auto in = [&](B section) { const auto ms = lockModules(section); return m_panel.OpenModule() == m && std::find(ms.begin(), ms.end(), m == M::Eq ? M::Amp : m) != ms.end(); };
        const auto& off = m_panel.State().sectionMuted;
        if (in(B::Stomps) && off[0]) ShowKnobValue("STOMPS", "section is off");
        if (in(B::Stack) && off[1]) ShowKnobValue("STACK", "section is off");
        if (in(B::Effects) && off[2]) ShowKnobValue("EFFECTS", "section is off");
      }
  }
}

// ---- the keys as they go down and up ----------------------------------------------------------------

namespace {
const char* moduleName(Module m) {   // of the modules that have a key to switch or lock them
  if (m == Module::Input) return "Input";
  if (m == Module::Amp) return "Amplifier";
  if (m == Module::Cab) return "Cabinet";
  if (m == Module::Output) return "Output";
  if (m == Module::Scales) return "User Scales";
  return kCcModuleName[m <= Module::StompD ? (int)m - (int)Module::StompA + 1 : (int)m - (int)Module::X + 5];
}
}  // namespace

// What a step of several values (a preset, a pasted or new effect) was about; `n` is one of them.
std::string RackEngine::groupName(int n) const {
  using M = Module;
  if (n >= kMorphId) return "Morphing";
  for (M m : {M::StompA, M::StompB, M::StompC, M::StompD, M::X, M::Mod, M::Delay, M::Reverb, M::Input, M::Amp, M::Cab, M::Output, M::Scales}) {
    const auto unit = m_panel.ModuleUnit(m);
    if (std::find(unit.begin(), unit.end(), n) == unit.end()) continue;
    if (!isStomp(m)) return moduleName(m);
    const int type = m_panel.Value(unit[0], 0);
    return std::string(moduleName(m)) + ": " + (type ? m_fw.typeName(type) : "empty");
  }
  return {};
}

// TUNER and PROFILER have a screen of their own: the keys that only open a page, or work on the open one, do nothing there
bool RackEngine::deadKey(RackButton b) const {
  using B = RackButton;
  if (m_prof.before) return b < B::Soft1 || b > B::Soft4;   // a measurement runs
  if (Mode() == 2 || Mode() == 3) return false;
  switch (b) {
    case B::Input: case B::Eq: case B::Output: case B::Rig: case B::System: case B::Quick: case B::Lock: case B::Copy: case B::Paste:
    case B::PageLeft: case B::PageRight: return true;
    default: return Mode() == 0;   // switched off
  }
}

bool RackEngine::burnKey(RackButton b) const {
  return b >= RackButton::Soft1 && b <= RackButton::Soft4 && m_dlg == Dlg::None && m_list == List::None && m_panel.SoftAction((int)b - (int)RackButton::Soft1) == "Burn";
}

void RackEngine::KeyDown(RackButton b) {
  using B = RackButton;
  KeyUp();
  if (m_clearMorph && b != B::Soft1) {   // "Clear Module" on RIG's Morph page: of this one
    m_clearMorph = false;
    m_panel.Refresh();
    if (!lockModules(b).empty()) { clearMorph(lockModules(b)); return; }
  }
  if (b != B::Tap && m_panel.PopupOpen()) m_panel.HidePopup();   // what the last knob or key showed
  if (deadKey(b) || lockKey(b)) return;
  m_key = b;
  m_keyAt = std::chrono::steady_clock::now();
  const ClipKind kind = kindOf(ModuleOfButton(b));
  m_keyWaits = m_fxPage < 0 && (kind == ClipKind::Stomp || kind == ClipKind::Amp || kind == ClipKind::Cab || (b == B::Stack && !deadKey(B::Input)) ||
                                (b == B::Rig && Mode() == 2 && m_panel.State().lcd.home) || burnKey(b));
  if (!m_keyWaits) HandleButton(b);
  else if (m_dlg != Dlg::None) handleDialog(b);   // a dialog closes with any key
  if (b == B::Tap) {
    m_tapRelease = false;   // it is still down: the DSP's beat scanner
    m_keyWaits = m_softTap.load(std::memory_order_relaxed) && !HostTempoActive();
  }
}

// Down long enough for what the key does when it is held
void RackEngine::keyHeld() {
  using B = RackButton;
  if (!m_keyWaits || std::chrono::steady_clock::now() - m_keyAt < std::chrono::milliseconds(m_key == B::Rig ? 2000 : m_key == B::Tap ? 1000 : 500)) return;
  m_keyWaits = false;
  if (m_key == B::Tap) dspTap(true);
  else if (m_key == B::Rig) toggleFavorite();
  else if (burnKey(m_key)) RestoreProfile("Burn");
  else if (m_key == B::Stack) {
    closeList();
    if (m_panel.OpenModule() != Module::Stack) m_panel.PressModule(Module::Stack);
  } else if (!deadKey(B::Input) && m_panel.OpenModule() != ModuleOfButton(m_key)) HandleButton(m_key);
  m_redraw = true;
}

void RackEngine::KeyUp() {
  using B = RackButton;
  keyHeld();
  const B b = m_key;
  const bool waits = m_keyWaits;
  m_key = B::Count;
  m_keyWaits = false;
  if (b == B::Tap) m_tapRelease = true;
  if (m_morphHeld) { m_morphHeld = false; morphButton(false); }
  if (!waits || b == B::Tap) return;
  if (burnKey(b)) { ShowKnobValue("Burn", "hold the key"); return; }
  // a click switches the module: its light and its box on the display show it, no message (as on the device). RIG and an empty
  // slot have nothing to switch: the page, there to choose an effect
  if ((b == B::Rig || !m_panel.ToggleModule(ModuleOfButton(b))) && !deadKey(B::Input)) HandleButton(b);
}

std::vector<Module> RackEngine::lockModules(RackButton b) {
  using M = Module;
  const M m = b == RackButton::Eq ? M::Amp : ModuleOfButton(b);
  if (b == RackButton::Stomps) return {M::StompA, M::StompB, M::StompC, M::StompD};
  if (b == RackButton::Stack) return {M::Amp, M::Cab};
  if (b == RackButton::Effects) return {M::X, M::Mod, M::Delay, M::Reverb};
  return kindOf(m) == ClipKind::None ? std::vector<M>() : std::vector<M>{m};
}

void RackEngine::setLockMode(bool on) {
  if (on == m_lockMode) return;
  m_lockMode = on;
  m_panel.SetLockView(on);
  if (on) ShowKnobValue("Lock", "press a module's key");
  else m_panel.HidePopup();
}

// LOCK (manual 14.2 p. 38). There it is held down with the keys of the modules, and shows what is locked; a mouse has one
// finger, so here it stays on until LOCK or EXIT is pressed, or a key that locks nothing. True: the key is done.
bool RackEngine::lockKey(RackButton b) {
  using B = RackButton;
  if (!m_lockMode && (b != B::Lock || !m_haveRig)) return false;
  if (m_dlg != Dlg::None) handleDialog(B::Exit);
  closeList();
  if (const Module m = m_panel.FixedFxPage(); !m_lockMode && m != Module::Count) {   // it has no key of its own: LOCK is for the one on the screen
    ToggleLock(m);
    ShowKnobValue(m_panel.State().lcd.title, IsLocked(m) ? "Locked" : "Unlocked");
    return true;
  }
  const auto modules = lockModules(b);
  if (!m_lockMode || b == B::Lock || b == B::Exit) setLockMode(!m_lockMode);
  else if (b == B::Output) ShowKnobValue("Output", "the same for every rig");
  else if (modules.empty()) { setLockMode(false); return false; }
  else {
    const bool lock = !allLocked(modules);
    for (Module m : modules) if (IsLocked(m) != lock) ToggleLock(m);
    if (m_dlg == Dlg::None)
      ShowKnobValue(b == B::Stomps ? "Stomps" : b == B::Stack ? "Stack" : b == B::Effects ? "Effects" : moduleName(modules[0]), lock ? "Locked" : "Unlocked");
  }
  return true;
}

void RackEngine::toggleFavorite() {
  const bool on = !isFavorite();
  const std::string& path = m_settings.rigPath;
  m_error = "not possible for this rig";
  const std::string tag = on ? m_owner : "";
  if (!(ownFile() ? SetRigFileTag(path, 5, tag, m_error) : SetRigString(5, tag))) notice("Favorite", m_error);
  else { m_error.clear(); ShowKnobValue("Favorite", on ? "Yes" : "No"); }
}

PanelModel::KeyLook RackEngine::keyLook(const std::string& what) const {
  PanelModel::KeyLook k;
  if (what == "Home") {   // the device's symbols (manual 14.2 p. 370); a small knob is its sign for a control change
    const auto now = [this](int i) { return std::chrono::steady_clock::now() - m_midiAt[i] < std::chrono::milliseconds(400); };
    k.text = std::string(HostTempoActive() ? "c" : "") + (now(1) ? "#" : "") + (now(0) ? "o" : "") + (isFavorite() ? "*" : "");
  } else if (what == "Browser PrgChg") {
    MidiAssignments a;
    LoadMidiAssignments(browseFolder(), a);
    const std::string& rig = a.rig[(size_t)m_panel.Value(kPrgKnob, 0)];
    k.text = Mode() == 3 ? "not in PERFORM mode" : !a.present ? "none assigned: the n-th rig" : rig.empty() ? "not assigned" : rig.substr(0, rig.find_last_of('.'));
  }
  else if (what == "Favorite") k.icon = isFavorite() ? 4 : 3;
  else if (what.compare(0, 11, "User Scale ") == 0) k.on = m_panel.OpenModule() == Module::Scales && (m_panel.Page() < 3) == (what.back() == '1');
  else if (what == "ClearModule") k.on = m_clearMorph;
  else if (what == "MorphButton") k.on = (m_morphRamp.on ? m_morphRamp.to : m_morphPos) >= 8192;
  else if (what == "Morph") {
    const size_t n = m_panel.MorphTargets().size();
    k.text = std::to_string(n) + (n == 1 ? " morphed parameter" : " morphed parameters");
  } else if (what == "Volume Pedal") {
    k.text = "Wah " + FormatValue("System/MIDI/Controller001", Pedal(1) < 0 ? 0 : Pedal(1)) + "   Volume " + FormatValue("System/MIDI/Controller007", Pedal(7) < 0 ? 16383 : Pedal(7));
  } else if (what == "Effect Buttons") k.text = fxUnused() ? "press STORE to assign four effects" : "";
  else if (what == "Fixed FX") {   // the page of one of them: which effect buttons switch it
    const Module m = m_panel.FixedFxPage();
    const int on = m == Module::Count ? -1 : kFixedFx[(int)m - (int)Module::FixedFx] + 1;
    for (int i = 0; i < 4; ++i)
      if (const auto t = fxTargets(i); std::find(t.begin(), t.end(), on) != t.end()) k.text += (k.text.empty() ? "Effect Button: " : ", ") + std::string(kRoman[i]);
  }
  else if (what == "Edit Performance") {
    if ((size_t)m_perfIndex < m_perfLib.size()) k.text = m_perfLib.at((size_t)m_perfIndex).author + "   " + m_perfLib.at((size_t)m_perfIndex).date;
  } else if (what.size() == 11 && what.compare(6, 5, " MIDI") == 0) {   // "Slot 1 MIDI"
    if ((size_t)m_perfIndex < m_perfLib.size()) k.text = m_perfLib.at((size_t)m_perfIndex).slots[(size_t)(what[5] - '1')].name;
  }
  else if (what.compare(0, 2, "Fx") == 0) {
    const int i = what[2] - '1';
    const bool used = !fxTargets(i).empty();
    k.label = std::string(used ? "Clear " : "Assign ") + kRoman[i];
    k.text = used ? EffectButtonLed(i).what : "-";
  }
  return k;
}

void RackEngine::softAction(const std::string& a) {
  if (a == "PerfMidi") { m_panel.SetPage(1 + m_perfSlot); return; }
  if (a == "PerfTags" || a == "PerfSlots") {
    openList(List::PerfTags);
    if (a == "PerfTags") { m_cursor = 0; showList(); }
  }
  else if (a == "RigTags") openList(List::RigTags);
  else if (a == "Burn" || a.compare(0, 7, "Restore") == 0) { RestoreProfile(a); return; }
  else if (a.compare(0, 11, "User Scale ") == 0) { m_panel.OpenScales(a.back() == '1' ? 0 : 3); return; }
  else if (a == "EditOwner") openList(List::Names);
  else if (a == "InitGlobals") {
    m_dlg = Dlg::ConfirmInit;
    m_panel.ShowDialog("Init Globals", "all system and output settings", {m_fw.uiText(ArmDisplay::UiText::Yes), {}, {}, m_fw.uiText(ArmDisplay::UiText::No)});
    return;
  }
  else if (a == "Snapshots") openList(List::Snapshots);
  else if (a == "Favorite") toggleFavorite();
  else if (a == "ClearAll") clearMorph({});
  else if (a == "Assign" || a == "Unassign") {
    const bool on = a == "Assign";
    if (Mode() == 3) return;
    if (on && !IsFilePath(m_settings.rigPath)) { notice("Assign", "store this rig first"); return; }
    MidiAssignments m;
    std::string err;
    LoadMidiAssignments(browseFolder(), m);
    m.rig[(size_t)m_panel.Value(kPrgKnob, 0)] = on ? m_settings.rigPath.substr(m_settings.rigPath.find_last_of("\\/") + 1) : std::string();
    if (std::all_of(m.rig.begin(), m.rig.end(), [](const std::string& r) { return r.empty(); })) std::remove((browseFolder() + "/" + kMidiAssignmentsFile).c_str());
    else if (!SaveMidiAssignments(browseFolder(), m, err)) notice(a, err);
  }
  else if (a == "ClearModule") {   // on the device it is held down with the module's key; a mouse presses one after the other
    m_clearMorph = !m_clearMorph;
    if (m_clearMorph) ShowKnobValue("Clear Module", "press a module's key");
  } else if (a == "MorphButton") {
    morphButton(true);
    m_morphHeld = true;
  } else if (const int i = a[2] - '1'; fxTargets(i).empty()) OpenEffectButtonPage(i);   // Fx1..4
  else AssignEffectButton(i, 0, false);
  m_panel.Refresh();
}

void RackEngine::clearMorph(const std::vector<Module>& modules) {
  std::vector<std::pair<int, int>> w;
  if (modules.empty()) for (const auto& kv : m_panel.MorphTargets()) w.emplace_back(kMorphId + kv.first, -1);
  for (Module m : modules)
    for (int n : m_panel.ModuleUnit(m)) if (m_panel.Value(kMorphId + n, -1) >= 0) w.emplace_back(kMorphId + n, -1);
  m_panel.ApplyValues(w, true);
  ShowKnobValue(modules.empty() ? "Rig" : moduleName(modules[0]), w.empty() ? "nothing morphed" : "Morphing cleared");
}

// QUICK does what System > User Interface says (System/QuickKeyFunction, the firmware's quickkeylist)
void RackEngine::quickKey() {
  switch (m_panel.Value(nrpn("System/QuickKeyFunction"), 6)) {
    case 0:   // Midi Settings: "Pedal Links" is the nearest here
      if (m_panel.OpenModule() != Module::System) m_panel.PressModule(Module::System);
      m_panel.SetPage(4);
      break;
    case 1: {
      const auto& v = m_fw.versions();
      auto get = [&](const char* k) { const auto it = v.find(k); return it == v.end() ? std::string("?") : it->second; };
      notice("OS " + get("Version.Number"), "DSP " + get("Version.DSP"));
      break;
    }
    case 2: openList(List::Snapshots); break;
    case 3:   // the page edited last
      if (m_panel.State().lcd.home && m_lastModule != Module::Count) {
        const int page = m_lastPage;
        m_panel.PressModule(m_lastModule);
        m_panel.SetPage(page);
      }
      break;
    case 4: softAction("MorphButton"); break;   // KeyUp lets it go
    case 5: autoAssign(); break;
    default: {
      const int n = nrpn("Global/PureCabinetEnable");
      if (n < 0) break;
      m_panel.SetGlobal(n, m_panel.Value(n) ? 0 : 1);
      ShowKnobValue("Pure Cabinet", m_panel.Value(n) ? "On" : "Off");
    }
  }
}

// The first four effects of the signal chain go to the effect buttons I-IIII (manual 14.2, "Autoassign")
void RackEngine::autoAssign() {
  std::array<int, 4> n{};
  int i = 0;
  std::string what;
  for (int st = 1; st <= 8 && i < 4; ++st)
    if (ccSlotBase(st) >= 0 && m_panel.Value(ccSlotBase(st), 0) != 0) {
      n[(size_t)i++] = nrpn(ccStomp(st, "[EnableParam]").c_str());
      what += (what.empty() ? "" : ", ") + std::string(kCcModuleName[st]);
    }
  std::vector<std::pair<int, int>> w;
  for (int k = 0; k < 4; ++k)
    for (const auto& kv : fxWrites(k, {{1, n[(size_t)k]}, {2, 0}, {3, 0}, {4, 0}})) w.push_back(kv);
  m_panel.ApplyValues(w, true);
  notice("Effect Buttons I-IIII", what.empty() ? "no effects in this rig" : what);
}

double RackEngine::TempoBpm() const {
  const int v = m_panel.Value(tempoParam(), 120 * 64);   // 1/64 bpm steps (the ARM's Tempo display class)
  return v > 0 ? v / 64.0 : 120.0;
}

// TAP: the interval between taps sets the rig tempo (average of the last few taps; a pause of more
// than 2 s starts over), and every tap puts the beat -- the flashing TAP key -- on the tap. While the
// tempo follows the host, the host's tempo wins (as on the device with MIDI clock): TAP only moves the beat.
// A rig that has its tempo switched off (Patch/TempoEnable = Disabled; the Rig page greys the Tempo knob) ignores TAP: tapping
// switches it on, as it does on the device (2026-12-15; the owner's rig MB - 5153 Ch1 has it off and TAP did nothing).
void RackEngine::enableRigTempo() {
  const int n = nrpn("Patch/TempoEnable");
  if (n >= 0 && m_panel.Value(n, 1) == 0) m_panel.SetValue(n, 1);
}

void RackEngine::tapOnce() {
  if (HostTempoActive() || m_softTap.load(std::memory_order_relaxed)) { tap(); return; }
  if (m_tapRelease) dspTap(false);   // the previous tap's release first
  dspTap(true);
  m_tapRelease = true;   // released by Idle: press and release in one block can be missed by the DSP
}

void RackEngine::MidiTap() {
  const int n = nrpn("Patch/TempoEnable");
  const bool was = m_panel.Value(n, 1) != 0;
  tapOnce();
  m_tapSwitchedOn = !was && m_panel.Value(n, 1) != 0;
}

void RackEngine::DropTap() {
  if (!std::exchange(m_tapSwitchedOn, false)) return;
  const int n = nrpn("Patch/TempoEnable");
  if (m_panel.LoadedValue(n) != 0) { m_panel.SetValue(n, 0); return; }   // the user's own edit
  m_panel.SetGlobal(n, 0);
  m_panel.ForgetEdit(n);
}

void RackEngine::dspTap(bool press) {
  if (press) enableRigTempo();
  if (!press && !m_dspTapHeld) return;
  m_dspTapHeld = press;
  const auto now = std::chrono::steady_clock::now();
  if (press) m_beatOrigin = now;
  m_tapEditUntil = now + std::chrono::seconds(3);   // the DSP answers from the second tap on
  queueDsp(16002, press ? 1 : 0);
  pushUnsent();
}

void RackEngine::startMorphRamp(int to) {
  m_morphRamp.on = true;
  m_morphRamp.from = m_morphPos;
  m_morphRamp.to = to;
  m_morphRamp.seconds = morphRampSeconds(to > m_morphPos) * std::abs(to - m_morphPos) / 16383.0;
  m_morphRamp.start = now();
}

void RackEngine::morphButton(bool press, bool latch) {
  const char* path = "Patch/MorphSwitchMode";   // Off / On (momentary); rigs that do not store it: the default
  int mode = m_panel.Value(nrpn(path), -1);
  if (mode < 0) {
    const ParamFormat* f = m_fw.paramFormat(path);
    mode = f && f->def >= 0 ? f->def : 0;
  }
  if (mode != 0 && !latch) startMorphRamp(press ? 16383 : 0);
  else if (press || latch) startMorphRamp((m_morphRamp.on ? m_morphRamp.to : m_morphPos) >= 8192 ? 0 : 16383);
}

void RackEngine::perfPreselectStep(int dir) {
  const int n = (int)Performances().size();
  if (n == 0) return;
  const int from = m_ccPerfPreselect >= 0 ? m_ccPerfPreselect : m_perfIndex;
  m_ccPerfPreselect = ((from + dir) % n + n) % n;
  ShowKnobValue("Performance " + std::to_string(m_ccPerfPreselect + 1), Performances().at((size_t)m_ccPerfPreselect).name);
  if (const int load = m_own[kPerfLoad]) {   // Keep Slot / Slot 1: at once; Pending waits for CC 50-54
    const int perf = m_ccPerfPreselect;
    m_ccPerfPreselect = -1;
    selectPerf(perf, load == 1 ? m_perfSlot : 0, false);
  }
}

void RackEngine::effectButton(int i, bool press, bool latch) {
  if (i < 0 || i >= 4) return;
  if (!press && !m_fxBtnHeld[i] && !latch) {   // a lone 0 (a floorboard that sends one event per press): press and release
    effectButton(i, true);
  }
  m_fxBtnHeld[i] = press;
  // A quick press latches; held for a second or more the button is momentary: the release puts back what the press
  // switched (manual 14.2, "Latched / Momentary")
  auto& was = m_fxBtnWas[i];
  if (press) { m_fxBtnAt[i] = now(); was.clear(); }
  if (!press && now() - m_fxBtnAt[i] < std::chrono::seconds(1)) was.clear();
  // freeze / infinity / rotary speed are playing controls (not rig edits), as with CC 33-35; the rest (module and
  // fixed-effect switches) are edits, as the module keys

  if (!fxTargets(i).empty()) {   // assigned in the rig
    int flip = -1;   // invert the Toggle targets? The first one decides
    for (int t = 1; t <= 4; ++t) {
      const int type = m_panel.Value(fxParam(i, "Type", t), 1), mod = m_panel.Value(fxParam(i, "Modifier", t), 1);
      const int n = m_panel.Value(fxParam(i, "NRPN", t), 0);
      if (type == 0 || n <= 0 || n >= 16384) continue;
      int val;
      if (mod == 0) val = press ? 1 : 0;                  // Thru: follows the key
      else if (press || latch) {                          // Toggle: each press inverts (latch: unless the first is there already)
        const int cur = m_panel.Value(n, 0) ? 1 : 0;
        if (flip < 0) flip = latch ? cur != press : 1;
        val = cur ^ flip;
        if (!latch) was[n] = cur;
      } else if (was.count(n)) val = was[n];
      else continue;
      if (fxAction(n)) m_panel.SetGlobal(n, val ? m_panel.OnValue(n) : 0);
      else m_panel.SetValue(n, val);
    }
  } else if (const int st = i + 1, base = ccSlotBase(st), en = nrpn(ccStomp(st, "[EnableParam]").c_str());
             press || latch || was.count(en)) {   // nothing assigned: module A..D on / off
    if (base < 0 || en < 0 || m_panel.Value(base, 0) == 0) ShowKnobValue(kCcModuleName[st], "empty");
    else {
      const int cur = m_panel.Value(en, 0) ? 1 : 0;
      const bool on = latch ? press : press ? !cur : was[en] != 0;
      if (press && !latch) was[en] = cur;
      m_panel.SetValue(en, on ? 1 : 0);
    }
  }
  if (m_fxPage >= 0) updateFxPage();
}

int RackEngine::fxParam(int index, const char* what, int target) const {
  std::string p = "ModMatrix/Slot" + std::to_string(index + 1) + "/";
  if (target) p += "Target" + std::to_string(target) + "/";
  return nrpn((p + what).c_str());
}

std::string RackEngine::fxTargetName(int n) const {
  for (const auto& t : m_fw.matrixTargets()) if (t.first == n) return t.second;   // the firmware's name ("DLY: Freeze")
  std::string p = m_fw.pathFor(n);
  for (const char* sw : {"/[EnableParam]", "/Mute"}) if (const size_t at = p.rfind(sw); at != std::string::npos) p.resize(at);   // "Stack/Cabinet"
  return p.empty() ? std::to_string(n) : p.substr(p.rfind('/') + 1);
}

void RackEngine::OpenEffectButtonPage(int index) {
  m_fxPage = (index < 0 || index > 3 || index == m_fxPage || (Mode() != 2 && Mode() != 3)) ? -1 : index;
  for (double& a : m_fxKnobAcc) a = 0;
  updateFxPage();
  m_redraw = true;
}

void RackEngine::updateFxPage() {
  PanelModel::CustomPage cp;
  if (m_fxPage >= 0) {
    const auto& list = m_fw.matrixTargets();
    cp.open = true;
    cp.title = std::string("Effect Button ") + kRoman[m_fxPage];
    cp.note = "press a module's key, or turn a knob";
    for (int t = 1; t <= 4; ++t) {
      const size_t k = (size_t)(t - 1);
      const int n = m_panel.Value(fxParam(m_fxPage, "NRPN", t), 0), type = m_panel.Value(fxParam(m_fxPage, "Type", t), 1);
      const int mod = m_panel.Value(fxParam(m_fxPage, "Modifier", t), 1);
      int idx = 0;
      for (size_t j = 0; j < list.size(); ++j) if (list[j].first == n) idx = (int)j;
      const bool used = n > 0 && type != 0;
      cp.knobLabel[k] = "Target " + std::to_string(t);
      cp.knobValue[k] = used ? fxTargetName(n) : (list.empty() ? "-" : list[0].second);   // list[0]: "Clear"
      cp.knob01[k] = list.size() > 1 ? (double)idx / (double)(list.size() - 1) : 0.0;
      if (used) {
        cp.soft[k] = m_fw.matrixModifierText(mod);   // Thru / Toggle
        cp.softOn[k] = mod != 0;
      }
    }
  }
  m_panel.SetCustomPage(cp);
}

// The effect slot (1..8) this is an action of -- Rotary Speed, Infinity, Freeze -- or 0
int RackEngine::fxAction(int n) const {
  for (int st = 1; st <= 8; ++st) {
    const int base = ccSlotBase(st);
    if (base >= 0 && (n == base + kCcRotarySpeed || n == base + kCcInfinity || n == nrpn(ccStomp(st, "Freeze").c_str()))) return st;
  }
  return 0;
}

// An effect button that switches one module only is locked with that module (manual 14.2 p. 337).
void RackEngine::lockButtons(std::map<Module, Part>& locks) const {
  auto moduleOf = [this](int n) {
    for (int k = 0; k < 8; ++k) {
      if (n == nrpn(ccStomp(k + 1, "[EnableParam]").c_str()) || fxAction(n) == k + 1) return (Module)(k + (int)(k < 4 ? Module::StompA : Module::X) - (k < 4 ? 0 : 4));
      if (n == kFixedFx[k] + 1) return (Module)((int)Module::FixedFx + k);
    }
    return Module::Count;
  };
  for (int i = 0; i < 4; ++i) {
    const Module button = (Module)((int)Module::EffectButton + i);
    std::set<Module> to;
    for (int n : fxTargets(i)) to.insert(moduleOf(n));
    Part p;
    locks.erase(button);
    if (to.size() == 1 && locks.count(*to.begin()) && takePart(button, p)) locks[button] = p;
  }
}

// What the rig has on an effect button: the NRPNs its targets switch, in order; empty = nothing assigned
std::vector<int> RackEngine::fxTargets(int index) const {
  std::vector<int> r;
  if (m_panel.Value(fxParam(index, "Source"), 0) == 0) return r;
  for (int t = 1; t <= 4; ++t) {
    const int n = m_panel.Value(fxParam(index, "NRPN", t), 0);
    if (n > 0 && n < 16384 && m_panel.Value(fxParam(index, "Type", t), 1) != 0) r.push_back(n);
  }
  return r;
}

// {target 1..4, NRPN (0 = nothing)}, one after the other, as one undo step; rig edits (STORE writes them)
void RackEngine::fxSetTargets(int index, const std::vector<std::pair<int, int>>& set) {
  m_panel.ApplyValues(fxWrites(index, set), true);
  updateFxPage();
}

std::vector<std::pair<int, int>> RackEngine::fxWrites(int index, const std::vector<std::pair<int, int>>& set) const {
  // as the device's assign macro (PedalLogic MatrixSetSlot<n> -> Modmatrix::Assign): Source = the Remote key
  // (UI/KeystateFLB_STOMP_<n>, ProfMIDI2.xml 0x5100 + n-1) while anything is assigned, else 0. The model carries 14
  // bits: the key's low ones, 0x1100 + n-1; WriteKipr stores the key.
  constexpr int kKeystateFlbStomp1 = 0x5100 & 0x3FFF;
  std::array<bool, 5> used{};
  for (int t = 1; t <= 4; ++t)
    used[(size_t)t] = m_panel.Value(fxParam(index, "NRPN", t), 0) > 0 && m_panel.Value(fxParam(index, "Type", t), 1) != 0;
  std::vector<std::pair<int, int>> w;
  for (const auto& s : set) {
    w.emplace_back(fxParam(index, "NRPN", s.first), s.second);
    w.emplace_back(fxParam(index, "Type", s.first), s.second ? 1 : 0);
    if (s.second && !used[(size_t)s.first]) w.emplace_back(fxParam(index, "Modifier", s.first), 1);   // Toggle; rigs have 0 on unused targets
    used[(size_t)s.first] = s.second != 0;
  }
  w.emplace_back(fxParam(index, "Source"), used[1] || used[2] || used[3] || used[4] ? kKeystateFlbStomp1 + index : 0);
  for (const auto& kv : w) if (kv.first < 0) return {};   // a firmware without the ModMatrix units
  return w;
}

// One more target on the button, or that target off it again (the device: hold the effect button, press the module keys)
void RackEngine::fxToggleTarget(int index, int n) {
  int spot = 0;
  for (int t = 4; t >= 1; --t) {
    const int v = m_panel.Value(fxParam(index, "NRPN", t), 0);
    const bool used = v > 0 && m_panel.Value(fxParam(index, "Type", t), 1) != 0;
    if (used && v == n) { fxSetTargets(index, {{t, 0}}); return; }
    if (!used) spot = t;
  }
  if (spot) fxSetTargets(index, {{spot, n}});
  else ShowKnobValue("Effect Button", "4 targets in use");
}

std::vector<RackEngine::FxChoice> RackEngine::EffectButtonChoices(int i) const {
  std::vector<FxChoice> r;
  const auto have = fxTargets(i);
  for (const auto& t : m_fw.matrixTargets()) {
    const int n = t.first;
    FxChoice c{n, t.second, std::find(have.begin(), have.end(), n) != have.end()};
    bool fits = c.on || (m_panel.HasFixedFx() && std::find(std::begin(kFixedFx), std::end(kFixedFx), n - 1) != std::end(kFixedFx));
    for (int st = 1; st <= 8 && n > 0; ++st) {
      const int base = ccSlotBase(st), type = m_panel.Value(base, 0);
      if (base < 0) continue;
      if (n == nrpn(ccStomp(st, "[EnableParam]").c_str())) {
        fits = true;
        c.name += "  (" + (type ? m_fw.typeName(type) : std::string("empty")) + ")";
      } else if (n == base + kCcRotarySpeed) fits |= type == kCcRotaryType;
      else if (n == base + kCcInfinity) fits |= ccIsDelay(type);
      else if (n == nrpn(ccStomp(st, "Freeze").c_str())) fits |= ccIsDelay(type) || ccIsReverb(type);
    }
    if (fits) r.push_back(c);
  }
  return r;
}

void RackEngine::AssignEffectButton(int i, int n, bool also) {
  if (i < 0 || i > 3) return;
  const int own = nrpn(ccStomp(i + 1, "[EnableParam]").c_str());   // what it switches with nothing assigned
  if (!also) fxSetTargets(i, {{1, 0}, {2, 0}, {3, 0}, {4, 0}, {1, n}});
  else if (n != own && fxTargets(i).empty() && m_panel.Value(ccSlotBase(i + 1), 0) != 0) fxSetTargets(i, {{1, own}, {2, n}});
  else fxToggleTarget(i, n);
}

bool RackEngine::fxPageButton(RackButton b) {
  using B = RackButton;
  if (m_fxPage < 0) return false;
  switch (b) {
    case B::Exit: OpenEffectButtonPage(-1); return true;
    case B::Soft1: case B::Soft2: case B::Soft3: case B::Soft4: {   // Thru <-> Toggle of that target
      const int t = (int)b - (int)B::Soft1 + 1;
      if (m_panel.Value(fxParam(m_fxPage, "NRPN", t), 0) > 0) {
        const int m = fxParam(m_fxPage, "Modifier", t);
        m_panel.ApplyValues({{m, m_panel.Value(m, 1) ? 0 : 1}}, true);
        updateFxPage();
      }
      return true;
    }
    case B::StompA: case B::StompB: case B::StompC: case B::StompD: case B::X: case B::Mod: case B::Delay: case B::Reverb: {
      // a module key: that module's on / off in or out of this button (the device's "hold the effect button, press
      // the module keys")
      const int st = b == B::X ? 5 : b == B::Mod ? 6 : b == B::Delay ? 7 : b == B::Reverb ? 8 : (int)b - (int)B::StompA + 1;
      const int en = nrpn(ccStomp(st, "[EnableParam]").c_str());
      if (en >= 0) fxToggleTarget(m_fxPage, en);
      return true;
    }
    default:   // any other key leaves the page and does its own thing
      m_fxPage = -1;
      updateFxPage();
      return false;
  }
}

RackEngine::FxLed RackEngine::EffectButtonLed(int i) const {
  FxLed r;
  if (i < 0 || i > 3) return r;
  const auto have = fxTargets(i);
  if (!have.empty()) {   // assigned: the firmware's FlbSlotOnOff, target 1's state
    const int n = have[0];
    r.what = fxTargetName(n);   // "DLY: on/off" -> "DLY", "DLY: Freeze" -> "Freeze", "Fixed Transpose" -> "Transpose"
    const size_t colon = r.what.find(": ");
    if (colon != std::string::npos) r.what = r.what.substr(colon + 2) == "on/off" ? r.what.substr(0, colon) : r.what.substr(colon + 2);
    else if (r.what.compare(0, 6, "Fixed ") == 0) r.what.erase(0, 6);
    if (have.size() > 1) r.what += "+";
    r.on = m_panel.Value(n, 0) != 0;
    r.rgb = 0xFFFFFF;
    for (int st = 1; st <= 8; ++st) {
      const int base = ccSlotBase(st);
      if (base < 0) continue;
      const bool en = n == nrpn(ccStomp(st, "[EnableParam]").c_str());
      if (en || fxAction(n) == st) {
        const int typeId = m_panel.Value(base, 0);
        if (en && typeId == 0) r.on = false;   // an empty slot
        if (const uint32_t c = m_fw.typeScreenColor(typeId)) if (c > 1) r.rgb = c;
        break;
      }
    }
    return r;
  }
  const auto& led = m_panel.State().moduleLed[(size_t)Module::StompA + (size_t)i];   // nothing assigned: A..D
  r.on = led.on;
  r.rgb = led.rgb;
  r.what = std::string(1, (char)('A' + i));
  return r;
}

void RackEngine::tap() {
  if (!HostTempoActive()) enableRigTempo();
  const auto now = std::chrono::steady_clock::now();
  if (!m_taps.empty() && now - m_taps.back() > std::chrono::seconds(2)) m_taps.clear();
  m_taps.push_back(now);
  if (m_taps.size() > 5) m_taps.erase(m_taps.begin());
  m_beatOrigin = now;
  if (m_taps.size() < 2 || HostTempoActive()) return;
  const double sec = std::chrono::duration<double>(m_taps.back() - m_taps.front()).count() / (double)(m_taps.size() - 1);
  // the firmware's range for Patch/Tempo: 1280..16383 in 1/64 bpm = 20..256 bpm (one 14-bit value)
  const double bpm = std::min(16383.0 / 64.0, std::max(20.0, 60.0 / sec));
  m_panel.SetValue(tempoParam(), std::min(16383, (int)std::lround(bpm * 64)));
}

// ---- PROFILER mode ---------------------------------------------------------------------------------
// The DSP side and the message sequence: research notes (private), summarised in RackEngine.h. NRPNs (ProfMIDI
// unit "profiling"): 16064 ProfilerArmed, 16065 MonitorAB, 16066 CleanMode, 16067 StopStart (ARM: 1 start /
// 0 abort; DSP: the status code), 16068 PostProfiling (refine), 16077 Return Level, 16097 lamport time (the
// DSP echoes the ARM's before a profile burst and sends 0 after it).

void RackEngine::AfterRender(KemperCore& core) {
  uint8_t buf[1024];
  for (;;) {
    const size_t n = core.readDspToArm(buf, sizeof buf);
    if (!n) break;
    const uint32_t h = m_dspHead.load(std::memory_order_relaxed), t = m_dspTail.load(std::memory_order_acquire);
    const size_t room = kDspRing - (h - t);
    const size_t put = std::min(n, room);
    for (size_t i = 0; i < put; ++i) m_dspBytes[(h + (uint32_t)i) & (kDspRing - 1)] = buf[i];
    m_dspHead.store(h + (uint32_t)put, std::memory_order_release);
    if (put < n) m_dspDropped.fetch_add((uint32_t)(n - put), std::memory_order_relaxed);
    if (n < sizeof buf) break;
  }
}

void RackEngine::MeterProfilingIo(const int32_t* send, const int32_t* ret, size_t n) {
  int32_t ps = 0, pr = 0;
  for (size_t i = 0; i < n; ++i) {
    if (send) ps = std::max(ps, std::abs(send[i]));
    if (ret) pr = std::max(pr, std::abs(ret[i]));
  }
  const float s = ps / 8388608.f, r = pr / 8388608.f;
  if (s > m_sendPk.load(std::memory_order_relaxed)) m_sendPk.store(s, std::memory_order_relaxed);
  if (r > m_retPk.load(std::memory_order_relaxed)) m_retPk.store(r, std::memory_order_relaxed);
}

void RackEngine::pollDsp() {
  uint32_t t = m_dspTail.load(std::memory_order_relaxed);
  const uint32_t h = m_dspHead.load(std::memory_order_acquire);
  if (t != h) m_dspHeardAt = std::chrono::steady_clock::now();
  for (; t != h; ++t) {
    const uint8_t b = m_dspBytes[t & (kDspRing - 1)];
    if (b == 0xF4 || b == 0xF0) m_dspMsg.clear();
    if (m_dspMsg.empty() && b != 0xF4 && b != 0xF0) continue;   // between frames (idle $FF etc.)
    m_dspMsg.push_back(b);
    if (m_dspMsg.size() > 4096) { m_dspMsg.clear(); continue; }
    if (b != 0xF7) continue;
    // F4 <func> <payload> F7, or F0 00 20 33 00 00 <func> <payload> F7; payload starts with the slot byte
    const std::vector<uint8_t>& m = m_dspMsg;
    size_t o;
    int func;
    if (m[0] == 0xF4 && m.size() >= 3) { func = m[1]; o = 2; }
    else if (m[0] == 0xF0 && m.size() > 7 && m[1] == 0 && m[2] == 0x20 && m[3] == 0x33) { func = m[6]; o = 7; }
    else { m_dspMsg.clear(); continue; }
    const uint8_t* p = m.data() + o;
    const size_t n = m.size() - o - 1;
    switch (func & 0xF) {
      case 7: case 1:   // blob: <slot> <bank> <len 14 bit> <data>
        if (n >= 4) onDspBlob(p[1], std::vector<uint8_t>(p + 4, p + n));
        break;
      case 6: case 0: {   // several values: <slot> <id 14 bit> <count 14 bit> <values 14 bit>...
        if (n < 5) break;
        const int id = p[1] * 128 + p[2], cnt = p[3] * 128 + p[4];
        for (int k = 0; k < cnt && 5 + 2 * (size_t)k + 1 < n; ++k) onDspValue(id + k, p[5 + 2 * k] * 128 + p[6 + 2 * k]);
        break;
      }
      default:   // one value (func 0x0B): <slot> <id 14 bit> <value 14 bit>
        if (n >= 5) onDspValue(p[1] * 128 + p[2], p[3] * 128 + p[4]);
        break;
    }
    m_dspMsg.clear();
  }
  m_dspTail.store(t, std::memory_order_release);
}

void RackEngine::onDspValue(int id, int v) {
  if (std::chrono::steady_clock::now() < m_dspBehind && !m_prof.before && id < 15872 && id != kModelGain) return;
  if (id == 512 && !HostTempoActive()) {   // Patch/Tempo: the DSP's answer to TAP / its beat scanner
    const auto now = std::chrono::steady_clock::now();
    if (m_dspTapHeld || m_beatScan || now < m_tapEditUntil) {
      if (m_dspTapHeld || m_beatScan) m_tapEditUntil = now + std::chrono::seconds(3);
      if (tempoParam() != id) perfEdit(tempoParam(), v);
      else m_panel.Receive(id, v, true);   // a tapped tempo is an edit of the rig, as on the device
      ShowKnobValue(m_beatScan ? "Tempo (Beat Scanner)" : "Tempo", FormatValue("Patch/Tempo", v));
      m_redraw = true;
      return;
    }
  }
  if (id == 16086) {   // Global/BeatDetectionActive: the DSP's beat scanner (TAP held) on / off
    const bool on = v != 0;
    if (on != m_beatScan) ShowKnobValue("Beat Scanner", on ? "On" : "Off");
    m_beatScan = on;
    m_panel.Receive(id, v, false);
    m_redraw = true;
    return;
  }
  if (id == 15914) {   // System/LooperState, reported when it changes (and with the looper keys' LEDs, 15904..15913)
    if (v != m_looperState && (m_looperState >= 0 || v != 0)) {   // not the first "Empty" of a new engine
      std::string text = m_fw.listText("LooperStateList", v);
      ShowKnobValue("Looper", text.empty() ? std::to_string(v) : text);
      m_redraw = true;
    }
    m_looperState = v;
    return;
  }
  if (id >= 15872 && id < 15961) {   // UI/LED/...: the lights updateLights shows, and others this panel does not have
    if (id >= 15950) m_dspLed[(size_t)(id - 15950)] = v;
    return;
  }
  if (id == 16097) {   // lamport time: non-zero opens a profile burst, 0 closes it
    m_dspBehind = {};
    if (v != 0) {
      // Only while a measurement / refine is waiting for its result. The DSP also answers every load of a rig whose
      // profile is in the old format (banks 0x10/0x20) with such a burst: the profile converted to v3 (2026-11-20,
      // research/oldblob_probe). That is the loaded rig, not a new profile -- taken for one, it was stored as
      // "new profile", marked the rig changed and went to Rig Manager as a profiling result.
      const ProfPhase ph = m_prof.phase;
      // Its own comes after the status code (Collecting): one while Measuring is a refinement's that a rig change cut off.
      m_prof.burst = ph == ProfPhase::Collecting || ph == ProfPhase::Refining || std::chrono::steady_clock::now() < m_prof.late;
      m_prof.burstBlobs.clear();
    } else if (m_prof.burst) {
      m_prof.burst = false;
      m_prof.late = {};
      if (m_prof.burstBlobs.count(0x11) && m_prof.burstBlobs.count(0x21) && m_prof.burstBlobs.count(0x31)) {
        m_prof.blobs = m_prof.burstBlobs;
        m_prof.changed = m_prof.made = true;
        ++m_prof.generation;
        for (const auto& kv : m_prof.values) {
          m_panel.Receive(kv.first, kv.second, true);
          m_dspWrites.erase(kv.first);   // what was sent before the DSP set it itself: not again to the next engine
        }
        // the DSP says what the profile's CleanGain is, but plays on with another one: the stored rig came back 3.3 dB louder
        if (const auto g = m_prof.values.find(nrpn("Stack/Amp/CleanGain")); g != m_prof.values.end()) queueDsp(g->first, g->second);
        m_prof.values.clear();
        if (m_prof.before) newProfile();
        if (m_prof.phase == ProfPhase::Collecting) m_prof.phase = ProfPhase::Done;
        updateProfilingView();
        m_redraw = true;
      }
    }
    return;
  }
  if (id == 16067) {   // StopStart: the measurement's status code
    if (m_prof.phase != ProfPhase::Armed) m_prof.status = v;   // its answer to an Abort: 0
    m_panel.Receive(id, v, false);
    if (m_prof.phase == ProfPhase::Measuring && v != 1) {
      switch (v) {
        case 2: case 3: case 4: case 5: case 9: noProfile(ProfPhase::Failed, v); break;   // ProfilingErrorSet
        case 16: noProfile(ProfPhase::Armed, v); break;                                   // aborted
        default: m_prof.phase = ProfPhase::Collecting; break;   // 0 / 7 / 8 created (6 / 10 with a warning)
      }
      updateProfilingView();
      m_redraw = true;
    }
    return;
  }
  // While a rig loads the DSP first reports the amp model's gain worked out from half of the old rig, about 80 ms later the real
  // one: the GAIN knob jumped and came back (2026-12-25). The rig's own value stays until then.
  if (id == kModelGain && std::chrono::steady_clock::now() < m_gainShown) { m_gainLate = v; return; }
  // Anything else is a value: the new profile's (edits once it is complete: the rig changed, STORE writes them), or what the DSP
  // reports in passing (Return Level, LEDs, AmpModelGain...): the model only. At Start the DSP puts the amplifier, the tone stack and
  // the cabinet into an initial position, and switches the cabinet on or off by what it measured; only the values after the result
  // were taken until 2026-12-28, so the stored rig had the old rig's EQ, Definition, cabinet settings and cabinet switch: up to 15 dB
  // off what was heard, and no cabinet at all from a rig that had it off.
  const ProfPhase ph = m_prof.phase;
  if (id < 16000 && (ph == ProfPhase::Measuring || ph == ProfPhase::Collecting || ph == ProfPhase::Refining || std::chrono::steady_clock::now() < m_prof.late)) m_prof.values[id] = v;
  m_panel.Receive(id, v, false);
  if (id == kModelGain) {   // GAIN is being turned: that is how far it is
    m_redraw = true;
    if (m_panel.PopupOpen() && m_panel.State().lcd.popupLabel == knobLabel(RackKnob::Gain)) m_panel.ShowPopup(knobLabel(RackKnob::Gain), FormatValue(knobPath(RackKnob::Gain), m_panel.Value(m_panel.Liquid() ? id : kGenericGain)));
  }
  if (id == 16077 && m_prof.phase != ProfPhase::Off) updateProfilingView();
}

void RackEngine::onDspBlob(int bank, const std::vector<uint8_t>& data) {
  if (m_prof.burst) m_prof.burstBlobs[bank] = data;
}

void RackEngine::sendNrpn(int n, int v) {
  m_panel.Receive(n, v, false);
  queueDsp(n, v);
  pushUnsent();
}

// Profiling/ProfilingOutputDisable: 0 = nothing goes out to the reference amp (measured 2026-12-23: the Send -39 -> -300 dBFS), 1 = it plays
void RackEngine::muteReference(bool on) {
  if (on == m_prof.muted) return;
  m_prof.muted = on;
  sendNrpn(16069, on ? 0 : 1);
  ShowKnobValue("Reference Amp", on ? "Muted" : "Playing");
}

void RackEngine::profilingButton(int i) {
  using P = ProfPhase;
  const P ph = m_prof.phase;
  const bool busy = ph == P::Measuring || ph == P::Collecting || ph == P::Refining;
  muteReference(false);   // Rig Manager's assistant comes here too
  switch (i) {
    case 0:   // Distorted / Clean (Clean lowers the test signal)
      if (!busy) sendNrpn(16066, m_panel.Value(16066, 0) ? 0 : 1);
      break;
    case 1:   // listen to the Kemper / the reference amp
      sendNrpn(16065, m_panel.Value(16065, 0) ? 0 : 1);
      break;
    case 2:   // Start / Abort
      if (ph == P::Measuring) {
        sendNrpn(16067, 0);
        noProfile(P::Armed, 16);
      } else if (!busy && m_pendingRig.empty() && std::chrono::steady_clock::now() >= m_prof.late) {
        if (m_morphPos || m_morphRamp.on) SetMorphPosition(0);
        m_prof.before = std::make_shared<RigStep>(RigStep{rigState(), locksNow(lockSet(m_loadedPath))});
        m_prof.status = 1;
        m_prof.blobs.clear();
        m_prof.values.clear();
        m_prof.phase = P::Measuring;
        m_prof.t0 = std::chrono::steady_clock::now();
        m_prof.lastSec = -1;
        sendNrpn(16067, 1);
      }
      break;
    case 3:   // Refine (play chords through it) / Finish (the DSP sends the refined profile)
      if (ph == P::Done) {
        m_prof.phase = P::Refining;
        m_prof.t0 = std::chrono::steady_clock::now();
        m_prof.lastSec = -1;
        sendNrpn(16068, 1);
      } else if (ph == P::Refining) {
        m_prof.phase = P::Collecting;
        sendNrpn(16068, 0);
      }
      break;
    default: break;
  }
  updateProfilingView();
  m_redraw = true;
}

// There will be no new profile: stopped, failed, or the engine is gone. The DSP leaves the amplifier and the cabinet in the initial
// position of a measurement (up to 22 dB off the rig, and the panel showed that as the rig's until 2026-12-28): the rig as it was.
void RackEngine::noProfile(ProfPhase then, int status) {
  m_prof.phase = then;
  m_prof.status = status;
  if (const auto before = std::move(m_prof.before)) {   // else: a refinement
    m_lock[lockSet(m_loadedPath)] = before->locks;
    m_prof.keepPage = m_locksKept = true;
    const std::string next = m_pendingRig;
    loadChanged(before->rig);
    if (!next.empty()) m_pendingRig = next;   // another one is about to be loaded
  }
  updateProfilingView();
}

// A rig is about to be loaded: the DSP would go on measuring or refining, into that one
void RackEngine::stopProfiling() {
  if (m_prof.phase == ProfPhase::Refining) sendNrpn(16068, 0);
  if (!m_prof.before) return;
  sendNrpn(16067, 0);
  noProfile(ProfPhase::Armed, 16);
  m_pendingRig.clear();
  m_forceReload = false;
}

// The profile is complete: a step of UNDO, and names of its own -- the owner and the date as the device sets them (its macros
// TagNewProfile, CopyDatesForProfiling). What else the rig said about its amplifier and cabinet is not true of these.
void RackEngine::newProfile() {
  m_prof.unstored = true;
  m_panel.AddRigStep(m_rigStep = std::move(m_prof.before));
  std::string now = timestamp();
  now[13] = now[16] = ':';
  m_stringEdits[1] = "New Profile";
  m_stringEdits[2] = m_owner;
  m_stringEdits[3] = now;
  for (const auto& s : m_rig.strings) {
    if (s.first < 16 || s.first >= 46) continue;   // 16.. the amplifier's, 32.. the cabinet's: name, author, date, time, ...
    const int tag = s.first % 16;
    m_stringEdits[s.first] = tag == 1 || s.first == 23 || s.first == 43 ? m_owner : tag == 2 ? now.substr(0, 10) : tag == 3 ? now.substr(11) : "";
  }
  for (const auto& t : m_panel.MorphTargets()) if (t.first >= 1280 && t.first < 1664) m_panel.Receive(kMorphId + t.first, -1, true);   // the old amplifier's, tone stack's and cabinet's
  m_stringEdits[16] = "New Amp";
  if (hasCabinet()) m_stringEdits[32] = "New Cabinet";
}

bool RackEngine::ProfilingFromRemote(int nrpn, int value, bool& refused) {
  using P = ProfPhase;
  refused = false;
  if (nrpn < 16064 || nrpn > 16127) return false;
  const P ph = m_prof.phase;
  const bool busy = ph == P::Measuring || ph == P::Collecting || ph == P::Refining;
  switch (nrpn) {
    case 16067:   // Start (1) / Abort (0): only in PROFILER mode, as on the page
      if (Mode() != 4) { refused = true; return true; }
      if (value && !busy) profilingButton(2);
      else if (!value && ph == P::Measuring) profilingButton(2);
      return true;
    case 16068:   // Refine (1) / Finish (0)
      if ((value && ph == P::Done) || (!value && ph == P::Refining)) profilingButton(3);
      return true;
    case 16079:   // Profiling 2.0 (native mode): the emulated DSP does not run it (research/profiling_mode.md)
      if (value) refused = true;
      return true;
    case 16066:   // Clean / Distorted: not while measuring
      if (busy) { refused = true; return true; }
      sendNrpn(nrpn, value ? 1 : 0);
      break;
    case 16065: case 16077: case 16078:
    case 16070: case 16071: case 16072: case 16073: case 16121: case 16122: case 16123:
      sendNrpn(nrpn, value);   // monitor A/B, Return Level, No Cabinet, the EQ / amp model presets
      break;
    default:
      return false;
  }
  if (ph != P::Off) updateProfilingView();
  m_redraw = true;
  return true;
}

void RackEngine::SetJackNames(const std::string& send, const std::string& ret) {
  if (send == m_sendJack && ret == m_returnJack) return;
  m_sendJack = send;
  m_returnJack = ret;
  updateProfilingView();
  m_redraw = true;
}

void RackEngine::updateProfilingView() {
  ProfilingView v;
  using P = ProfPhase;
  const P ph = m_prof.phase;
  if (ph == P::Off || !m_fw.loaded()) { m_panel.SetProfiling(v); return; }
  v.valid = true;
  const int sec = (int)std::max(0.0, std::floor(std::chrono::duration<double>(std::chrono::steady_clock::now() - m_prof.t0).count()));
  const std::string ret = "Return " + FormatValue("Profiling/Return Level", m_panel.Value(16077, 0));
  // the firmware's own texts for the status codes (Profiling.xml's profilinglist)
  const std::string statusText = m_prof.status >= 2 ? FormatValue("Profiling/StopStart", m_prof.status) : std::string();
  switch (ph) {
    case P::Armed:
      v.title = "PROFILER";
      v.info = ret;
      v.text = m_prof.status == 16 ? std::string("Aborted.\r") : std::string();
      v.text += m_sendJack + " -> reference amp; its mic / DI -> " + m_returnJack + ". No guitar needed. Then Start.";
      break;
    case P::Measuring:
      v.title = "Profiling...";
      v.info = std::to_string(sec) + " s";
      v.text = "Measuring the reference amp (about 45 s). Do not play.";
      break;
    case P::Collecting:
      v.title = "Profiling...";
      v.info = std::to_string(sec) + " s";
      v.text = statusText.empty() ? std::string("Receiving the profile...") : statusText;
      break;
    case P::Done:
      v.title = "Profile created";
      v.info = ret;
      v.text = (!hasCabinet() && m_prof.status != 6 && m_prof.status != 10 ? "No cabinet in this signal: a profile of the amplifier only.\r"   // 6, 10: warnings
                : m_prof.status >= 6 && !statusText.empty() ? statusText + "\r" : std::string()) +
               "Refine: press Refine and play chords. STORE keeps this profile.";
      break;
    case P::Failed:
      v.title = "Profiling stopped";
      v.info = ret;
      v.text = statusText.empty() ? std::string("No profile data from the DSP.") : statusText;
      if (m_prof.status == 2 || m_prof.status == 5)   // nothing / too little came back
        v.text = "Nothing came back on " + m_returnJack + ". " + m_sendJack + " -> amp; its mic / DI -> " + m_returnJack + ".";
      break;
    case P::Refining:
      v.title = "Refining...";
      v.info = std::to_string(sec) + " s";
      v.text = "Play chords and single notes through it, then press Finish.";
      break;
    default: break;
  }
  // the meters: what goes out on the Send and what comes back on the Return (peak, dBFS)
  auto meter = [](float d) { if (d <= -90.f) return std::string("--"); char b[16]; snprintf(b, sizeof b, "%.0f", d); return std::string(b); };
  v.text += "\rSend " + meter(m_sendDb) + " dBFS    Return " + meter(m_retDb) + " dBFS";
  if (ph == P::Armed && m_retDb <= -90.f) v.text += "  (nothing on " + m_returnJack + ")";
  const bool busy = ph == P::Measuring || ph == P::Collecting || ph == P::Refining;
  v.soft[0] = busy ? std::string() : FormatValue("Profiling/CleanMode", m_panel.Value(16066, 0));
  v.soft[1] = FormatValue("Profiling/MonitorAB", m_panel.Value(16065, 0));
  v.softOn[1] = m_panel.Value(16065, 0) != 0;
  v.soft[2] = ph == P::Measuring ? "Abort" : busy ? std::string() : "Start";
  v.soft[3] = ph == P::Done ? "Refine" : ph == P::Refining ? "Finish" : std::string();
  m_panel.SetProfiling(v);
}

// ---- host tempo ----------------------------------------------------------------------------------

void RackEngine::SetHostTime(double bpm, double ppq, bool playing) {
  m_hostBpm.store(bpm, std::memory_order_relaxed);
  m_hostPpq.store(ppq, std::memory_order_relaxed);
  m_hostPlaying.store(playing, std::memory_order_relaxed);
  m_hostStampNs.store(std::chrono::duration_cast<std::chrono::nanoseconds>(
                          std::chrono::steady_clock::now().time_since_epoch()).count(),
                      std::memory_order_relaxed);
}

int RackEngine::hostTempoValue() const {
  if (!m_followHost.load(std::memory_order_relaxed) || m_tempoNrpn.load(std::memory_order_relaxed) < 0) return -1;
  const double bpm = m_hostBpm.load(std::memory_order_relaxed);
  if (!(bpm > 0.0) || bpm > 1000.0) return -1;   // no tempo (or nonsense) from the host
  const int v = (int)std::lround(bpm * 64.0);   // Patch/Tempo: 1/64 bpm
  return std::max(m_tempoMin.load(std::memory_order_relaxed), std::min(m_tempoMax.load(std::memory_order_relaxed), v));
}

bool RackEngine::HostTempoActive() const { return hostTempoValue() >= 0; }

void RackEngine::SendHostTempo(KemperCore& core) {
  // Sent on every change, and once to every new engine: the engine is only handed out once its rig has
  // loaded, so this lands after the rig stream's own tempo.
  const int v = hostTempoValue();
  if (v < 0) { m_tempoSent = -1; return; }
  const uint32_t gen = m_engineGen.load(std::memory_order_acquire);
  if (v == m_tempoSent && gen == m_tempoGen) return;
  auto send = [&](int n, int value) {
    uint8_t msg[8];
    encSingle(msg, n, value);
    core.sendSysEx(msg, 8);
    if (onSent) onSent(n, value);
  };
  // Patch/TempoEnable: in a rig with its Tempo switched off (most are) the DSP plays synced effects at 120 bpm whatever the
  // tempo says. The device follows a MIDI clock there too, so this does; the panel keeps showing the rig's own switch.
  if (m_tempoSent < 0 || gen != m_tempoGen) send(514, 1);
  send(m_tempoNrpn.load(std::memory_order_relaxed), v);
  m_hostTempoIn.store(true, std::memory_order_relaxed);
  m_tempoSent = v;
  m_tempoGen = gen;
}

bool RackEngine::FollowHostTempo() {
  // The model shows the host's tempo; a tempo changed by hand (rig page) is put back. SetGlobal: not an
  // edit, not undoable; its write reaches the DSP through the ring once the caller flushes.
  const int v = hostTempoValue();
  const int n = m_tempoNrpn.load(std::memory_order_relaxed);
  if (v < 0 && (m_hostTempoIn.exchange(false, std::memory_order_relaxed) || m_tempoFollowed)) {   // the rig's own switch counts again, and the performance's tempo
    queueDsp(514, m_panel.Value(514));
    queueDsp(512, m_panel.Value(512));
  }
  const bool changed = m_tempoFollowed != (v >= 0);
  m_tempoFollowed = v >= 0;
  if (changed && Mode() == 3) updatePerformView();
  if (v < 0 || m_panel.Value(n, -1) == v) return false;
  m_panel.SetGlobal(n, v);
  m_redraw = true;
  return true;
}

float RackEngine::ButtonLight(RackButton b) const {
  using B = RackButton;
  const LcdState& L = m_panel.State().lcd;
  const bool fw = !L.noFirmware;
  if (deadKey(b)) return 0.f;
  if (m_lockMode) {
    const auto modules = lockModules(b);
    if (!modules.empty()) return allLocked(modules) ? 1.f : 0.f;
    if (b == B::Lock || b == B::Exit) return 1.f;
  }
  // the key of the open module: its light pulses while the module is on and blinks while it is off, as the device's
  // (PanelLogic.xml: 75 / 100 % and 0 / 75 %; how fast is a guess)
  const Module m = b == B::Stack ? Module::Stack : ModuleOfButton(b) == Module::Eq ? Module::Amp : ModuleOfButton(b);
  if (fw && m != Module::Count && m == presetModule()) {
    const bool beat = std::chrono::steady_clock::now().time_since_epoch() / std::chrono::milliseconds(250) % 2;
    return m_panel.ModuleOn(m) ? (beat ? 1.f : 0.75f) : beat ? 0.75f : 0.f;
  }
  switch (b) {
    case B::Input: case B::StompA: case B::StompB: case B::StompC: case B::StompD: case B::Eq: case B::X: case B::Mod:
    case B::Delay: case B::Reverb: case B::Output: case B::Rig: case B::System:
      return fw ? 1.f : 0.f;
    case B::Quick:   // PURE CABINET, unless it was given something else to do
      return fw && (m_panel.Value(nrpn("System/QuickKeyFunction"), 6) != 6 || m_panel.Value(nrpn("Global/PureCabinetEnable"))) ? 1.f : 0.f;
    // no LED at these on this panel: the key's own light tells whether they are in the signal path
    case B::Amp: return m_panel.ModuleOn(Module::Amp) ? 1.f : 0.f;
    case B::Cab: return m_panel.ModuleOn(Module::Cab) ? 1.f : 0.f;
    case B::Stomps: return fw && !m_panel.State().sectionMuted[0] ? 1.f : 0.f;
    case B::Stack: return fw && !m_panel.State().sectionMuted[1] ? 1.f : 0.f;
    case B::Effects: return fw && !m_panel.State().sectionMuted[2] ? 1.f : 0.f;
    case B::Soft1: case B::Soft2: case B::Soft3: case B::Soft4:
      return fw && !L.softButton[(size_t)((int)b - (int)B::Soft1)].empty() ? 1.f : 0.f;
    case B::Exit: return fw && (!L.home || L.dialog || m_list != List::None) ? 1.f : 0.f;
    case B::Store: return CanStore() || CanStoreSlot() ? 1.f : 0.f;
    case B::Undo: return m_panel.CanUndo() ? 1.f : 0.f;
    case B::Copy: return m_haveRig && (L.home || kindOf(m_panel.OpenModule()) != ClipKind::None) && !L.dialog ? 1.f : 0.f;
    case B::Paste:   // goes off after pasting, the clipboard stays
      return !L.dialog && (m_list == List::Arrange ? m_perfClip != nullptr : CanPaste() && m_clip.fresh) ? 1.f : 0.f;
    case B::Lock: return m_haveRig ? 1.f : 0.f;
    case B::Redo: return m_panel.CanRedo() ? 1.f : 0.f;
    case B::OnOff: return m_panel.CanToggleOnOff() || (m_prof.phase != ProfPhase::Off && m_panel.Value(16065, 0) == 0 && !m_prof.muted) ? 1.f : 0.f;
    case B::PageLeft: return fw && (m_list != List::None || (L.home ? Mode() == 3 : L.page > 0)) ? 1.f : 0.f;
    case B::PageRight: return fw && (m_list != List::None || (L.home ? Mode() == 3 : L.page + 1 < L.pages)) ? 1.f : 0.f;
    case B::RigLeft: case B::RigRight: case B::RigUp: case B::RigDown:
      return m_settings.rigPath.empty() ? 0.f : 1.f;
    case B::Tap: {
      // flashes on every beat: lit for the first fifth of the beat. Only with the rig's Tempo on (manual 14.2 p. 82) or the
      // host's (MIDI clock on the device)
      if (!fw || (!HostTempoActive() && !m_panel.Value(nrpn("Patch/TempoEnable"), 1))) return 0.f;
      double beats;
      if (HostTempoActive() && m_hostPlaying.load(std::memory_order_relaxed)) {
        // the host's beats: song position of the last block, moved on by the time since
        const double since = (double)(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                          std::chrono::steady_clock::now().time_since_epoch()).count() -
                                      m_hostStampNs.load(std::memory_order_relaxed)) * 1e-9;
        beats = m_hostPpq.load(std::memory_order_relaxed) + std::max(0.0, since) * m_hostBpm.load(std::memory_order_relaxed) / 60.0;
      } else {
        beats = std::chrono::duration<double>(std::chrono::steady_clock::now() - m_beatOrigin).count() * TempoBpm() / 60.0;
      }
      return beats - std::floor(beats) < 0.2 ? 1.f : 0.f;
    }
    default: return 0.f;   // functions not wired yet stay dark
  }
}

}  // namespace kernamp
