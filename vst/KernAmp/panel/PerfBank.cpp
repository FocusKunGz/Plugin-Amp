// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Zamphenom and KernAmp contributors. GPLv3 or later (see LICENSE).
#include "PerfBank.h"

#include "MiniSqlite.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <sstream>
#include <system_error>

namespace fs = std::filesystem;

namespace kernamp {

namespace {

const char* kOverlayDir = "Performances";

// Every overlay write in the process goes through this lock (2026-11-19). Each user owns its own PerfBank
// (the UI thread's PerformanceLibrary / panel, the network thread's RmFolderBackend), and a write saves a
// whole performance: done from a stale copy it would erase what the other side stored meanwhile. So a write
// re-reads that performance's overlay file under the lock, changes only its own part and writes.
std::mutex g_writeMx;
const char* kOrderFile = "order.txt";

bool readFile(const fs::path& p, std::vector<uint8_t>& out) {
  std::ifstream f(p, std::ios::binary);
  if (!f) return false;
  out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
  return true;
}

// write via <name>.part + rename, so a reader never sees half a file
bool writeFile(const fs::path& p, const std::vector<uint8_t>& d, std::string& err) {
  std::error_code ec;
  fs::create_directories(p.parent_path(), ec);
  fs::path tmp = p;
  tmp += ".part";
  {
    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
    if (!f) { err = "cannot write " + tmp.u8string(); return false; }
    f.write((const char*)d.data(), (std::streamsize)d.size());
    f.close();   // a full disk shows here
    if (!f) { err = "cannot write " + tmp.u8string(); fs::remove(tmp, ec); return false; }
  }
  fs::rename(tmp, p, ec);
  if (ec) { err = "cannot rename " + tmp.u8string() + ": " + ec.message(); fs::remove(tmp, ec); return false; }
  return true;
}

size_t varlen(const std::vector<uint8_t>& b, size_t i, uint32_t& v) {
  v = 0;
  while (i < b.size()) {
    v = (v << 7) | (b[i] & 0x7F);
    if (!(b[i++] & 0x80)) break;
  }
  return i;
}

uint32_t be32(const std::vector<uint8_t>& b, size_t i) {
  return (uint32_t)b[i] << 24 | (uint32_t)b[i + 1] << 16 | (uint32_t)b[i + 2] << 8 | b[i + 3];
}
void putBe32(std::vector<uint8_t>& b, uint32_t v) {
  for (int s = 24; s >= 0; s -= 8) b.push_back((uint8_t)(v >> s));
}

fs::path overlayFile(const std::string& folder, int id) {
  char n[16];
  snprintf(n, sizeof n, "%03d.kipf", id);
  return fs::u8path(folder) / kOverlayDir / n;
}

}  // namespace

bool PerfBank::FromTrackId(int trackId, int& perf, int& slot) {
  if (trackId < 1 || trackId > kCount * kSlots) return false;
  perf = (trackId - 1) / kSlots + 1;
  slot = (trackId - 1) % kSlots;
  return true;
}

const PerfBank::Perf& PerfBank::Get(int id) const {
  static const Perf empty;
  return id >= 1 && id <= kCount ? m_perfs[(size_t)id - 1] : empty;
}

std::vector<uint8_t> PerfBank::KipfFile(const Perf& p) {
  // header as in the update's F/init.kipf: format 1, 6 tracks, division 0x01e0
  std::vector<uint8_t> f = {'K', 'T', 'h', 'd', 0, 0, 0, 6, 0, 1, 0, 6, 0x01, 0xe0};
  auto track = [&](const std::vector<uint8_t>& t) {
    f.insert(f.end(), {'K', 'T', 'r', 'k'});
    putBe32(f, (uint32_t)t.size());
    f.insert(f.end(), t.begin(), t.end());
  };
  track(p.meta);
  for (const auto& s : p.slots) track(s);
  return f;
}

bool PerfBank::ParseKipf(const std::vector<uint8_t>& b, Perf& p) {
  if (b.size() < 14 || b[0] != 'K' || b[1] != 'T' || b[2] != 'h' || b[3] != 'd') return false;
  p = Perf();
  size_t i = 8 + be32(b, 4);
  int track = 0;
  while (i + 8 <= b.size() && track < 1 + kSlots) {
    if (b[i] != 'K' || b[i + 1] != 'T' || b[i + 2] != 'r' || b[i + 3] != 'k') break;
    const size_t len = be32(b, i + 4), start = i + 8, n = std::min<size_t>(len, b.size() - start);
    std::vector<uint8_t> t(b.begin() + (long)start, b.begin() + (long)(start + n));
    if (track == 0) p.meta.swap(t);
    else p.slots[(size_t)track - 1].swap(t);
    i = start + len;
    ++track;
  }
  return track > 0;
}

std::string PerfBank::MetaString(const std::vector<uint8_t>& b, int want) {
  // events: <varlen delta> F0 <varlen len> 00 20 33 <prod> <dev> 07 <inst> <id: 5 x 7 bit> <text> 00 F7
  size_t i = 0;
  while (i < b.size()) {
    uint32_t delta, len;
    i = varlen(b, i, delta);
    if (i >= b.size() || b[i] != 0xF0) break;
    i = varlen(b, i + 1, len);
    if (len > b.size() - i) break;
    const size_t q = i;
    i += len;
    if (len < 13 || b[q] != 0x00 || b[q + 1] != 0x20 || b[q + 2] != 0x33 || b[q + 5] != 7) continue;
    uint32_t id = 0;
    for (size_t k = 7; k < 12; ++k) id = (id << 7) | (b[q + k] & 0x7F);
    if ((int)id != want) continue;
    std::string s;
    for (size_t k = q + 12; k < q + len && b[k] && b[k] != 0xF7; ++k) s += (char)b[k];
    return s;
  }
  return std::string();
}

std::vector<uint8_t> PerfBank::SetMetaString(const std::vector<uint8_t>& b, int want, const std::string& text) {
  auto putVar = [](std::vector<uint8_t>& o, uint32_t v) {
    uint8_t t[5];
    int n = 0;
    t[n++] = v & 0x7F;
    while (v >>= 7) t[n++] = (uint8_t)(0x80 | (v & 0x7F));
    while (n) o.push_back(t[--n]);
  };
  auto event = [&](std::vector<uint8_t>& o, uint32_t delta, uint8_t prod, uint8_t dev, uint8_t inst) {
    std::vector<uint8_t> p = {0x00, 0x20, 0x33, prod, dev, 0x07, inst};
    for (int sh = 28; sh >= 0; sh -= 7) p.push_back((uint8_t)((want >> sh) & 0x7F));
    for (unsigned char c : text) p.push_back(c >= 0x20 && c < 0x7F ? c : '?');   // 7-bit text only
    p.push_back(0x00);
    p.push_back(0xF7);
    putVar(o, delta);
    o.push_back(0xF0);
    putVar(o, (uint32_t)p.size());
    o.insert(o.end(), p.begin(), p.end());
  };
  std::vector<uint8_t> out;
  uint8_t prod = 0, dev = 0, inst = 0;
  bool replaced = false;
  size_t i = 0;
  while (i < b.size()) {
    const size_t start = i;
    uint32_t delta, len;
    i = varlen(b, i, delta);
    if (i >= b.size() || b[i] != 0xF0) { i = start; break; }
    i = varlen(b, i + 1, len);
    if (len > b.size() - i) { i = start; break; }
    const size_t q = i;
    i += len;
    bool mine = false;
    if (len >= 13 && b[q] == 0x00 && b[q + 1] == 0x20 && b[q + 2] == 0x33 && b[q + 5] == 7) {
      prod = b[q + 3]; dev = b[q + 4]; inst = b[q + 6];
      uint32_t id = 0;
      for (size_t k = 7; k < 12; ++k) id = (id << 7) | (b[q + k] & 0x7F);
      mine = (int)id == want;
    }
    if (mine && !replaced) { event(out, delta, b[q + 3], b[q + 4], b[q + 6]); replaced = true; }
    else out.insert(out.end(), b.begin() + (long)start, b.begin() + (long)i);
  }
  out.insert(out.end(), b.begin() + (long)i, b.end());   // anything the scan did not understand stays as it was
  if (!replaced) event(out, 0, prod, dev, inst);
  return out;
}

std::array<bool, PerfBank::kSlots> PerfBank::SlotsOn(const Perf& p) {
  std::array<bool, kSlots> on;
  on.fill(true);
  std::vector<uint8_t> meta = p.meta;
  const uint8_t* v = MetaValues(meta, 16384, kSlots);
  bool any = !v;
  for (size_t k = 1; v && k < kSlots; ++k) any |= on[k] = v[5 * k + 4] != 0;
  for (size_t k = 1; !any && k < kSlots; ++k) on[k] = !p.slots[k].empty();
  return on;
}

void PerfBank::SetSlotsOn(Perf& p, const std::array<bool, kSlots>& on) {
  for (size_t k = 0; k < kSlots; ++k) SetMetaValue(p.meta, 16384 + (int)k, on[k]);
}

uint8_t* PerfBank::MetaValues(std::vector<uint8_t>& b, int want, size_t n) {
  // events: <varlen delta> F0 <varlen len> 00 20 33 <prod> <dev> 06 <inst> <id: 5 x 7 bit> (<value: 5 x 7 bit>)* F7
  size_t i = 0;
  while (i < b.size()) {
    uint32_t delta, len;
    i = varlen(b, i, delta);
    if (i >= b.size() || b[i] != 0xF0) break;
    i = varlen(b, i + 1, len);
    if (len > b.size() - i) break;
    uint8_t* q = b.data() + i;
    i += len;
    if (len < 13 + 5 * n || q[0] != 0x00 || q[1] != 0x20 || q[2] != 0x33 || q[5] != 6) continue;
    uint32_t id = 0;
    for (size_t k = 7; k < 12; ++k) id = (id << 7) | (q[k] & 0x7F);
    if ((int)id == want) return q + 12;
  }
  return nullptr;
}

namespace {
int valueEvent(int id, size_t& n) {   // the event that value is in, and how many it has
  const int event = id < 16416 ? 16384 : id < 16448 ? id & ~15 : id & ~31;
  n = event == 16384 ? 5 : event < 16448 ? 2 : 16;
  return event;
}
}  // namespace

int PerfBank::MetaValue(const std::vector<uint8_t>& meta, int id) {
  size_t n;
  const int event = valueEvent(id, n);
  const uint8_t* p = MetaValues(const_cast<std::vector<uint8_t>&>(meta), event, n);   // only read
  int v = 0;
  for (int k = 0; p && k < 5; ++k) v = (int)((uint32_t)v << 7 | p[5 * (id - event) + k]);
  return v;
}

void PerfBank::SetMetaValue(std::vector<uint8_t>& meta, int id, int value) {
  size_t n;
  const int event = valueEvent(id, n);
  if (!MetaValues(meta, event, n)) {   // a performance from before the firmware had these
    const uint8_t head[] = {0x00, 0xF0, (uint8_t)(13 + 5 * n), 0x00, 0x20, 0x33, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00,
                            (uint8_t)(event >> 14), (uint8_t)(event >> 7 & 0x7F), (uint8_t)(event & 0x7F)};
    meta.insert(meta.end(), std::begin(head), std::end(head));
    meta.resize(meta.size() + 5 * n, 0);
    meta.push_back(0xF7);
  }
  uint8_t* p = MetaValues(meta, event, n);
  if (!p) return;   // a damaged file: what is behind the damage is not found
  p += 5 * (id - event);
  for (int k = 4; k >= 0; --k, value >>= 7) p[k] = (uint8_t)(value & 0x7F);
}

std::string PerfBank::OverlayStamp(const std::string& folder) {
  if (folder.empty()) return std::string();
  std::error_code ec;
  const fs::path dir = fs::u8path(folder) / kOverlayDir;
  if (!fs::is_directory(dir, ec)) return std::string();
  size_t n = 0;
  long long newest = 0;
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    ++n;
    const auto t = fs::last_write_time(it->path(), ec);
    if (!ec) newest = std::max<long long>(newest, (long long)t.time_since_epoch().count());
  }
  return std::to_string(n) + ":" + std::to_string(newest);
}

bool PerfBank::Load(const std::string& fwDir, const std::string& rigFolder) {
  m_folder = rigFolder;
  m_available = false;
  for (auto& p : m_perfs) p = Perf();
  m_order.clear();
  std::vector<int> factoryOrder;

  // ---- factory performances (the update's F/factory.db: the device's own backup format) ----
  if (!fwDir.empty()) {
    MiniSqlite db;
    std::string err;
    if (db.open((fs::u8path(fwDir) / "F" / "factory.db").u8string(), err)) {
      std::map<int64_t, std::vector<uint8_t>> tracks;
      std::map<int64_t, std::array<int64_t, kSlots>> slotTrack;
      bool ok = db.scan("perftracks", [&](int64_t id, const std::vector<SqlValue>& c) {
        if (c.size() >= 2 && c[1].type == SqlValue::Blob) tracks[id] = c[1].b;
      });
      ok = ok && db.scan("perfslots", [&](int64_t, const std::vector<SqlValue>& c) {
        if (c.size() >= 4 && c[1].type == SqlValue::Int && c[2].type == SqlValue::Int && c[3].type == SqlValue::Int &&
            c[2].i >= 0 && c[2].i < kSlots) {
          auto it = slotTrack.emplace(c[1].i, std::array<int64_t, kSlots>{{0, 0, 0, 0, 0}}).first;
          it->second[(size_t)c[2].i] = c[3].i;
        }
      });
      ok = ok && db.scan("perfs", [&](int64_t id, const std::vector<SqlValue>& c) {
        if (id < 1 || id > kCount) return;
        Perf& p = m_perfs[(size_t)id - 1];
        if (c.size() >= 2 && c[1].type == SqlValue::Blob) p.meta = c[1].b;
        auto st = slotTrack.find(id);
        for (size_t k = 0; st != slotTrack.end() && k < kSlots; ++k) {
          auto t = tracks.find(st->second[k]);
          if (t != tracks.end()) p.slots[k] = t->second;
        }
      });
      db.scan("perflist", [&](int64_t, const std::vector<SqlValue>& c) {
        if (c.size() >= 2 && c[1].type == SqlValue::Int) factoryOrder.push_back((int)c[1].i);
      });
      m_available = ok;
    }
  }

  // ---- loose performance files dropped into <rigFolder>/Performances: take the first empty positions ----
  importLoose(rigFolder);

  // ---- overlay (what Rig Manager stored) ----
  std::vector<int> overlayOrder;
  if (!rigFolder.empty()) {
    std::error_code ec;
    const fs::path dir = fs::u8path(rigFolder) / kOverlayDir;
    if (fs::is_directory(dir, ec)) {
      m_available = true;
      for (int id = 1; id <= kCount; ++id) {
        std::vector<uint8_t> b;
        Perf p;
        if (readFile(overlayFile(rigFolder, id), b) && ParseKipf(b, p)) {
          p.overlay = true;
          m_perfs[(size_t)id - 1] = std::move(p);
        }
      }
      std::ifstream f(dir / kOrderFile);
      std::string line;
      while (std::getline(f, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ss(line);
        int v;
        while (ss >> v) overlayOrder.push_back(v);
      }
    }
  }

  // the map: the overlay's if it is a permutation of 1..125, else factory.db's perflist, else 1..125.
  // Whatever comes out is completed to a permutation -- Rig Manager drops a performance whose id is not in
  // the map (Performances::setPerformanceMapFromProfiler, connectivity 0x344c8).
  auto isPerm = [](const std::vector<int>& v) {
    if (v.size() != (size_t)kCount) return false;
    std::vector<bool> seen(kCount + 1, false);
    for (int x : v) {
      if (x < 1 || x > kCount || seen[(size_t)x]) return false;
      seen[(size_t)x] = true;
    }
    return true;
  };
  const std::vector<int>& src = isPerm(overlayOrder) ? overlayOrder : factoryOrder;
  std::vector<bool> seen(kCount + 1, false);
  for (int x : src)
    if (x >= 1 && x <= kCount && !seen[(size_t)x]) { seen[(size_t)x] = true; m_order.push_back(x); }
  for (int x = 1; x <= kCount; ++x)
    if (!seen[(size_t)x]) m_order.push_back(x);
  return m_available;
}

void PerfBank::refreshPerf(int id) {
  std::vector<uint8_t> b;
  Perf p;
  if (!m_folder.empty() && readFile(overlayFile(m_folder, id), b) && ParseKipf(b, p)) {
    p.overlay = true;
    m_perfs[(size_t)id - 1] = std::move(p);
  }
}

bool PerfBank::writePerf(int id, std::string& err) {
  if (m_folder.empty()) { err = "no rig folder"; return false; }
  Perf& p = m_perfs[(size_t)id - 1];
  if (!writeFile(overlayFile(m_folder, id), KipfFile(p), err)) return false;
  p.overlay = true;
  m_available = true;
  return true;
}

namespace {
bool isPerfFileName(const std::string& n, std::string* stem = nullptr) {
  auto ends = [&](const char* e) {
    const size_t l = strlen(e);
    if (n.size() < l) return false;
    for (size_t i = 0; i < l; ++i)
      if (tolower((unsigned char)n[n.size() - l + i]) != e[i]) return false;
    return true;
  };
  const bool a = ends(".kipf"), b = ends(".kperformance");
  if (stem) *stem = n.substr(0, n.size() - (a ? 5 : 13));
  return a || b;
}
// "007" / "7": a position number, the name the overlay itself uses
bool isPositionStem(const std::string& s) {
  if (s.empty() || s.size() > 3) return false;
  for (char c : s) if (c < '0' || c > '9') return false;
  const int v = atoi(s.c_str());
  return v >= 1 && v <= PerfBank::kCount;
}
}  // namespace

// The update's factory.db fills every position it does not use with this name and slot names (2026-12-13), so an unused one
// has a meta track too.
bool PerfBank::Unused(const Perf& p) {
  if (!std::all_of(p.slots.begin(), p.slots.end(), [](const std::vector<uint8_t>& s) { return s.empty(); })) return false;
  const std::string name = MetaString(p.meta, 16384);
  return name.empty() || name == "New Performance";
}

bool PerfBank::ImportFile(const std::string& path, int& id, std::string& err) {
  if (m_folder.empty()) { err = "no rig folder"; return false; }
  std::vector<uint8_t> b;
  Perf p;
  if (!readFile(fs::u8path(path), b) || !ParseKipf(b, p) || (p.meta.empty() && std::all_of(p.slots.begin(), p.slots.end(), [](const std::vector<uint8_t>& s) { return s.empty(); }))) {
    err = "not a performance file";
    return false;
  }
  std::lock_guard<std::mutex> g(g_writeMx);
  int free = 0;
  for (int k = 1; k <= kCount && !free; ++k) {   // the first one as listed
    const int at = m_order.empty() ? k : m_order[(size_t)k - 1];
    refreshPerf(at);   // importLoose runs before Load has read the overlay (and the order)
    if (Unused(m_perfs[(size_t)at - 1])) free = at;
  }
  if (!free) { err = "no empty performance position (all 125 are used)"; return false; }
  p.overlay = true;
  m_perfs[(size_t)free - 1] = p;
  if (!writePerf(free, err)) return false;
  id = free;
  return true;
}

void PerfBank::importLoose(const std::string& rigFolder) {
  if (rigFolder.empty()) return;
  std::error_code ec;
  const fs::path dir = fs::u8path(rigFolder) / kOverlayDir;
  if (!fs::is_directory(dir, ec)) return;
  std::vector<fs::path> files;
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    std::string stem;
    const std::string n = it->path().filename().u8string();
    if (!it->is_regular_file(ec) || !isPerfFileName(n, &stem)) continue;
    if (isPositionStem(stem) && n.size() == stem.size() + 5 && stem.size() == 3) continue;   // "007.kipf": already an overlay file
    files.push_back(it->path());
  }
  std::sort(files.begin(), files.end());
  for (const auto& f : files) {
    int id = 0;
    std::string err;
    if (!ImportFile(f.u8string(), id, err)) continue;   // unreadable / bank full: leave the file where it is
    // done: keep the original under Performances/Imported so nothing is lost and it is not imported twice
    const fs::path done = dir / "Imported";
    fs::create_directories(done, ec);
    fs::path to = done / f.filename();
    for (int k = 2; fs::exists(to, ec); ++k) to = done / (f.stem().u8string() + " " + std::to_string(k) + f.extension().u8string());
    fs::rename(f, to, ec);
  }
}

bool PerfBank::Edit(int id, const std::function<void(Perf&)>& change, std::string& err) {
  if (id < 1 || id > kCount) { err = "performance id out of range"; return false; }
  std::lock_guard<std::mutex> g(g_writeMx);
  refreshPerf(id);
  change(m_perfs[(size_t)id - 1]);
  return writePerf(id, err);
}

bool PerfBank::SetMeta(int id, const std::vector<uint8_t>& meta, std::string& err) {
  return Edit(id, [&](Perf& p) { p.meta = meta; }, err);
}

bool PerfBank::SetPerf(int id, const Perf& p, std::string& err) {
  if (id < 1 || id > kCount) { err = "performance id out of range"; return false; }
  std::lock_guard<std::mutex> g(g_writeMx);
  m_perfs[(size_t)id - 1] = p;
  return writePerf(id, err);
}

bool PerfBank::SetSlot(int trackId, const std::vector<uint8_t>& track, std::string& err) {
  int id, slot;
  if (!FromTrackId(trackId, id, slot)) { err = "slot track id out of range"; return false; }
  return Edit(id, [&](Perf& p) { p.slots[(size_t)slot] = track; }, err);
}

bool PerfBank::SetOrder(const std::vector<int>& ids, std::string& err) {
  std::vector<bool> seen(kCount + 1, false);
  if (ids.size() != (size_t)kCount) { err = "the map must list 125 performances"; return false; }
  for (int x : ids) {
    if (x < 1 || x > kCount || seen[(size_t)x]) { err = "the map is not a permutation of 1..125"; return false; }
    seen[(size_t)x] = true;
  }
  if (m_folder.empty()) { err = "no rig folder"; return false; }
  std::lock_guard<std::mutex> g(g_writeMx);
  std::string text = "# KernAmp performance order (Rig Manager's map): 125 performance ids, position 1 first\n";
  for (size_t k = 0; k < ids.size(); ++k) text += std::to_string(ids[k]) + (k % 25 == 24 ? "\n" : " ");
  if (!writeFile(fs::u8path(m_folder) / kOverlayDir / kOrderFile, std::vector<uint8_t>(text.begin(), text.end()), err))
    return false;
  m_order = ids;
  m_available = true;
  return true;
}

}  // namespace kernamp
