// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Zamphenom and KernAmp contributors. GPLv3 or later (see LICENSE).
#include "RigManagerView.h"

#include "IGraphics.h"
#ifdef KERNAMP_RIG_EXCHANGE
#include "IWebViewControl.h"
#include "unzip.h"    // WDL/zlib

#include <filesystem>
#include <fstream>
#include <unistd.h>   // mkdtemp
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include <utility>

using namespace iplug;
using namespace iplug::igraphics;

namespace kernamp {

namespace {
// Colours follow the screenshot of Kemper's Rig Manager the owner asked for: mid-grey surfaces, the loaded row in green.
const IColor kBack(255, 58, 58, 60), kSide(255, 50, 50, 52), kTitle(255, 38, 38, 40), kHead(255, 46, 46, 48), kRowA(255, 66, 66, 68),
    kRowB(255, 61, 61, 63), kLine(255, 34, 34, 36), kText(255, 226, 228, 232), kDim(255, 158, 160, 166), kAccent(255, 255, 165, 0),
    kSel(255, 86, 86, 94), kCur(255, 84, 148, 92), kBtn(255, 78, 108, 84), kBtnOff(255, 64, 64, 66), kPill(255, 82, 82, 86);
constexpr float kTitleH = 30, kSideW = 250, kDetW = 300, kTopH = 40, kColH = 26, kRowH = 26, kPad = 10, kStatusH = 34, kChainH = 86 + 28 + 2 * 78 /* = 270 */, kCellsH = 86, kKnobRowH = 78;   // chain strip (kCellsH) + header + two rows of knobs

// columns: label, share of the width, sort key (RackEngine sort code / 2; -1 = not sortable)
struct Col { const char* label; float w; int key; };
const Col kCols[] = {{"Name", 0.26f, 0}, {"Date", 0.17f, 2}, {"Author", 0.14f, 1}, {"Gain", 0.1f, 4}, {"Favorite", 0.07f, -1}, {"Amp Name", 0.13f, 3},
                     {"Cabinet Name", 0.13f, -1}};
const Col kPerfCols[] = {{"#", 0.07f, -1}, {"Name", 0.31f, -1}, {"Date", 0.21f, -1}, {"Author", 0.17f, -1}, {"Comment", 0.24f, -1}};
constexpr float kCardH = 81, kCardLowH = 42, kCardHeadH = 24;   // a slot card of the right column (low on the Rigs page), and its title row


int effectSlot(RackButton b) {   // index into LcdState::chain*, -1 = not an effect slot
  switch (b) {
    case RackButton::StompA: return 0;
    case RackButton::StompB: return 1;
    case RackButton::StompC: return 2;
    case RackButton::StompD: return 3;
    case RackButton::X: return 5;
    case RackButton::Mod: return 6;
    case RackButton::Delay: return 7;
    case RackButton::Reverb: return 8;
    default: return -1;
  }
}

#ifdef OS_MAC   // iPlug2: Cmd is mod.R together with mod.L there; a Ctrl + click is a right-click
bool menuClick(const IMouseMod& m) { return m.C || (m.R && !m.L); }
bool altKey(const IMouseMod& m) { return m.A || m.R; }
#else
bool menuClick(const IMouseMod& m) { return m.R; }
bool altKey(const IMouseMod& m) { return m.A || m.C; }   // a knob's Morph value; a copy when something is dragged
#endif

std::string perfTitle(const PerformanceLibrary& lib, int i) {
  const Performance& p = lib.at((size_t)i);
  return std::to_string(i + 1) + "  " + (p.unused ? std::string("Empty") : p.name);
}

std::string lower(std::string s) {
  for (auto& c : s) c = (char)tolower((unsigned char)c);
  return s;
}
std::string baseName(const std::string& p) {
  const size_t s = p.find_last_of("\\/");
  return s == std::string::npos ? p : p.substr(s + 1);
}
// DrawText does not clip: cut a string to about `w` points at font size `px` (UTF-8 safe), ".." at the end
std::string clip(const std::string& s, float w, float px) {
  size_t n = (size_t)std::max(1.f, w / (px * 0.52f));
  if (s.size() <= n) return s;
  n = n > 2 ? n - 2 : n;
  while (n > 0 && (s[n] & 0xC0) == 0x80) --n;
  return s.substr(0, n) + "..";
}
// Rig Exchange, scrolled to its search field and table. KERNAMP_EXCHANGE_URL: another page (tests/uitest/exchange_test.py)
const char* exchangeUrl() {
  const char* test = getenv("KERNAMP_EXCHANGE_URL");
  return test ? test : "https://www.kemper-amps.com/rig/exchange#rigexchange-list";
}
#ifdef KERNAMP_RIG_EXCHANGE
// The files in a .zip, written to `dir` without the folders they are in; nothing when `path` is not a zip.
void unzip(const std::string& path, const std::string& dir) {
  unzFile z = unzOpen(path.c_str());
  for (int e = z ? unzGoToFirstFile(z) : UNZ_ERRNO; e == UNZ_OK; e = unzGoToNextFile(z)) {
    char name[512] = "", buf[4096];
    if (unzGetCurrentFileInfo(z, nullptr, name, sizeof name - 1, nullptr, 0, nullptr, 0) != UNZ_OK || unzOpenCurrentFile(z) != UNZ_OK) continue;
    std::ofstream f(dir + "/" + baseName(name), std::ios::binary);
    for (int n; (n = unzReadCurrentFile(z, buf, sizeof buf)) > 0;) f.write(buf, n);
    unzCloseCurrentFile(z);
  }
  if (z) unzClose(z);
}
#endif
}  // namespace

#ifdef KERNAMP_RIG_EXCHANGE
// Kemper's Rig Exchange site in the system's web view, used as in a browser (signing in included). A file the page offers for
// download goes to a new temporary folder and then to `onFile` ("" = it failed), not to the Downloads folder.
class ExchangeWeb : public IWebViewControl {
 public:
  ExchangeWeb(const IRECT& r, std::function<void(const std::string&)> onFile)
      : IWebViewControl(r, true, [](IWebViewControl* w) { w->LoadURL(exchangeUrl()); }), m_onFile(std::move(onFile)) {}
  void OnGetLocalDownloadPathForFile(const char* name, WDL_String& path) override {
    std::string dir = (std::filesystem::temp_directory_path() / "KernAmp-XXXXXX").string();
    if (mkdtemp(dir.data())) path.Set((dir + "/" + name).c_str());
  }
  void OnDownloadedFile(const char* path) override { m_onFile(path); }
  void OnFailedToDownloadFile(const char*) override { m_onFile(""); }

 private:
  std::function<void(const std::string&)> m_onFile;
};
#endif

RigManagerView::RigManagerView(const IRECT& bounds, RackEngine& engine, std::function<void()> onClose)
    : IControl(bounds), m_engine(engine), m_onClose(std::move(onClose)) {
  mIgnoreMouse = false;
  mDblAsSingleClick = true;   // rename and knob reset count two presses themselves; without this the second one never arrives
}

IRECT RigManagerView::closeRect() const { return IRECT(mRECT.R - kPad - 22, mRECT.T + 4, mRECT.R - kPad, mRECT.T + 26); }
IRECT RigManagerView::sideRect() const { return IRECT(mRECT.L, mRECT.T + kTitleH, mRECT.L + kSideW, mRECT.B - kChainH - kStatusH); }
IRECT RigManagerView::detailRect() const { return IRECT(mRECT.R - kDetW, mRECT.T + kTitleH, mRECT.R, mRECT.B - kChainH - kStatusH); }
IRECT RigManagerView::chainRect() const { return IRECT(mRECT.L, mRECT.B - kChainH - kStatusH, mRECT.R, mRECT.B - kStatusH); }
IRECT RigManagerView::statusRect() const { return IRECT(mRECT.L, mRECT.B - kStatusH, mRECT.R, mRECT.B); }
IRECT RigManagerView::searchRect() const {
  const float r = mRECT.R - kDetW - kPad;
  return IRECT(r - 260, mRECT.T + kTitleH + 6, r, mRECT.T + kTitleH + 6 + 28);
}
IRECT RigManagerView::listRect() const {
  return IRECT(mRECT.L + kSideW, mRECT.T + kTitleH + kTopH + kColH, mRECT.R - kDetW, mRECT.B - kChainH - kStatusH);
}
int RigManagerView::visibleRows() const { return std::max(1, (int)(listRect().H() / kRowH)); }

const RigManagerView::Hit* RigManagerView::hitAt(float x, float y, int kind) const {
  for (const auto& h : m_hits)
    if (h.kind == kind && h.r.Contains(x, y)) return &h;
  return nullptr;
}

void RigManagerView::Open() {
  m_engine.PanelClosed();   // covered now
  m_selRig.clear();
  refresh();
  if (selRow() >= 0) ensureVisible(selRow());
  Hide(false);
  SetDirty(false);
}

void RigManagerView::refreshPerfs() {   // all 125 positions of the bank; a search and the count leave the unused ones out
  m_perfRows.clear();
  const auto& lib = m_engine.Performances();
  const std::string q = lower(m_search);
  m_nPerfs = 0;
  for (size_t i = 0; i < lib.size(); ++i) {
    const Performance& p = lib.at(i);
    std::string hay = lower(p.name + " " + p.author + " " + p.comment);
    for (const auto& sl : p.slots) hay += " " + lower(sl.name);
    if (!p.unused) ++m_nPerfs;
    if (!q.empty() && (p.unused || hay.find(q) == std::string::npos)) continue;
    m_perfRows.push_back((int)i);
  }
}

void RigManagerView::refreshRigs() {
  m_rows = m_engine.BrowseList();
  m_nRigs = (int)m_rows.size();
  if (!m_search.empty()) {
    const std::string q = lower(m_search);
    m_rows.erase(std::remove_if(m_rows.begin(), m_rows.end(), [&](const std::string& p) {
      const auto& r = m_engine.Info(p);
      return lower(r.name + " " + r.author + " " + r.amp + " " + baseName(p)).find(q) == std::string::npos;
    }), m_rows.end());
  }
}

void RigManagerView::refresh() {
  refreshRigs();
  refreshPerfs();
  m_scroll = std::max(0, std::min(m_scroll, rowCount() - visibleRows()));
  showExchange();
}

int RigManagerView::shownPerf() {
  const int n = (int)m_engine.Performances().size(), playing = m_engine.LoadedPerformance();
  if (playing != m_perfPlaying && playing >= 0) m_perf = playing;   // a pedal or the rack chose another one
  m_perfPlaying = playing;
  return m_perf < n ? m_perf : -1;
}

int RigManagerView::selRow() {
  const auto row = [](const auto& v, const auto& x) { const auto it = std::find(v.begin(), v.end(), x); return it == v.end() ? -1 : (int)(it - v.begin()); };
  return m_tab == 1 ? row(m_perfRows, shownPerf()) : row(m_rows, detailRig());
}

void RigManagerView::Hide(bool hide) {
  IControl::Hide(hide);
  m_drag = Drag();   // Esc while something is dragged
  showExchange();
}

void RigManagerView::showExchange() {
#ifdef KERNAMP_RIG_EXCHANGE
  const bool show = m_tab == 2 && !IsHidden();
  if (show && !m_web) {
    const IRECT sr = sideRect();
    m_web = new ExchangeWeb(IRECT(sr.R, sr.T, mRECT.R, sr.B), [this](const std::string& f) { exchangeFile(f); });
    GetUI()->AttachControl(m_web);
    m_web->OnRescale();   // the page's zoom follows the window's scale
  }
  if (m_web && m_web->IsHidden() == show) m_web->Hide(!show);
#endif
}

void RigManagerView::exchangeFile(const std::string& path) {
#ifdef KERNAMP_RIG_EXCHANGE
  if (path.empty()) { m_note = "Rig Exchange: the download failed"; SetDirty(false); return; }
  const std::string dir = path.substr(0, path.size() - baseName(path).size() - 1);
  unzip(path, dir);   // the site's files could not be looked at without an account: a rig file or a .zip with one, both work
  const auto r = m_engine.ImportRigFolder(dir);
  std::filesystem::remove_all(dir);
  playImported(r, path, "added from Rig Exchange: ");
#endif
}

void RigManagerView::ensureVisible(int row) {
  const int n = visibleRows();
  if (row < m_scroll) m_scroll = row;
  if (row >= m_scroll + n) m_scroll = row - n + 1;
  m_scroll = std::max(0, std::min(m_scroll, std::max(0, rowCount() - n)));
}

void RigManagerView::playPerformance(int perf) {   // PERFORM mode, its first slot with a rig; one without rigs is only shown
  m_perf = perf;
  const Performance& p = m_engine.Performances().at((size_t)perf);
  int k = 0;
  while (k < 5 && p.slots[(size_t)k].rig.empty()) ++k;
  if (k < 5) m_engine.SelectPerformance(perf, k);
}

void RigManagerView::load(int row) {
  if (row < 0 || row >= rowCount()) return;
  ensureVisible(row);
  if (m_tab == 1) playPerformance(m_perfRows[(size_t)row]);
  else m_engine.SelectRig(m_selRig = m_rows[(size_t)row]);
  SetDirty(false);
}

bool RigManagerView::IsDirty() {
  if (!IsHidden() && (m_engine.Settings().rigPath != m_drawnRig || m_engine.PendingRig() != m_drawnPending ||
                      m_engine.GetStatus() != m_drawnStatus))
    SetDirty(false);
  return IControl::IsDirty();
}

// ---- drawing ------------------------------------------------------------------------------------------------

void RigManagerView::drawSidebar(IGraphics& g) {
  const IRECT sr = sideRect();
  g.FillRect(kSide, sr);
  const IText txt(13.f, kText, "Roboto-Regular", EAlign::Near, EVAlign::Middle);
  const IText bold(14.f, kText, "Roboto-Regular", EAlign::Near, EVAlign::Middle);
  const IText cnt(11.f, kText, "Roboto-Regular", EAlign::Center, EVAlign::Middle);
  float y = sr.T + 8;
  // kind: 0 globe, 1 folder, 2 filter (small dot); hit kind / value as in m_hits
  auto row = [&](int icon, float indent, const std::string& label, int count, bool sel, bool head, int hitKind, int hitValue) {
    const IRECT rr(sr.L, y, sr.R, y + 26);
    if (sel) g.FillRect(kSel, rr);
    const float ix = sr.L + 14 + indent, cy = y + 13;
    if (icon == 0) {
      g.DrawCircle(kDim, ix + 7, cy, 7.f, nullptr, 1.2f);
      g.DrawLine(kDim, ix, cy, ix + 14, cy, nullptr, 1.f);
      g.DrawEllipse(kDim, IRECT(ix + 3, cy - 7, ix + 11, cy + 7), nullptr, 1.f);
    } else if (icon == 1) {
      g.FillRoundRect(kDim, IRECT(ix, cy - 5, ix + 15, cy + 7), 2.f);
      g.FillRect(kDim, IRECT(ix, cy - 7, ix + 7, cy - 4));
    } else {
      g.FillCircle(sel ? kAccent : kDim, ix + 5, cy, 2.5f);
    }
    g.DrawText(head ? bold : txt, clip(label, sr.W() - indent - 90, 13).c_str(), IRECT(ix + 24, y, sr.R - 50, y + 26));
    if (count >= 0) {
      const std::string c = std::to_string(count);
      const float w = std::max(26.f, 9.f + 7.f * (float)c.size());
      const IRECT pill(sr.R - 12 - w, y + 5, sr.R - 12, y + 21);
      g.FillRoundRect(kPill, pill, 8.f);
      g.DrawText(cnt, c.c_str(), pill);
    }
    if (hitKind >= 0) m_hits.push_back({rr, hitKind, hitValue});
    y += 26;
  };
  const FirmwareUi& fw = m_engine.Firmware();
  row(0, 0, "All Rigs", m_nRigs, false, true, 2, 0);
  row(1, 14, "Local Library", m_nRigs, m_tab == 0, false, 2, 0);
  if (const auto* l = fw.listEntries("FilterList"))   // the firmware's filter list
    for (const auto& e : *l) row(2, 30, e.second, -1, m_tab == 0 && m_engine.RigFilter() == e.first, false, 0, e.first);
  row(0, 14, "Rig Exchange", -1, m_tab == 2, false, 2, 2);
  y += 8;
  row(0, 0, "All Performances", m_nPerfs, false, true, 2, 1);
  row(1, 14, "Local Library", m_nPerfs, m_tab == 1, false, 2, 1);

  // import buttons at the bottom of the sidebar
  auto button = [&](const IRECT& r, const char* label, int kind) {
    g.FillRoundRect(kBtnOff, r, 4.f);
    g.DrawRoundRect(kLine, r, 4.f);
    g.DrawText(IText(12.f, kText, "Roboto-Regular", EAlign::Center, EVAlign::Middle), label, r);
    m_hits.push_back({r, kind, 0});
  };
  button(IRECT(sr.L + 12, sr.B - 42, sr.R - 12, sr.B - 14), "Import Performance...", 4);
  button(IRECT(sr.L + 12, sr.B - 76, sr.R - 12, sr.B - 48), "Import Folder...", 3);
  button(IRECT(sr.L + 12, sr.B - 110, sr.R - 12, sr.B - 82), "Import Rig...", 20);
}

void RigManagerView::drawDetails(IGraphics& g) {
  const IRECT dr = detailRect();
  g.FillRect(kSide, dr);
  const FirmwareUi& fw = m_engine.Firmware();
  float y = dr.T + 8;
  auto section = [&](const char* name) {
    g.FillRect(kTitle, IRECT(dr.L + 6, y, dr.R - 6, y + 26));
    g.DrawText(IText(14.f, kText, "Roboto-Regular", EAlign::Near, EVAlign::Middle), name, IRECT(dr.L + 12, y, dr.R - 12, y + 26));
    y += 28;
  };
  auto kv = [&](const char* k, const std::string& v, int tag = -1) {   // tag: a double-click edits it
    g.DrawText(IText(12.f, kDim, "Roboto-Regular", EAlign::Near, EVAlign::Middle), k, IRECT(dr.L + 12, y, dr.L + 112, y + 22));
    g.DrawText(IText(12.f, kText, "Roboto-Regular", EAlign::Near, EVAlign::Middle), clip(v, dr.W() - 130, 12).c_str(),
               IRECT(dr.L + 118, y, dr.R - 12, y + 22));
    if (tag >= 0) m_hits.push_back({IRECT(dr.L + 114, y, dr.R - 8, y + 22), 22, tag});
    y += 22;
  };
  const int pi = shownPerf();
  auto cards = [&](float height) {   // the performance's five slots; the low cards leave the rig's amp and cabinet out
    const Performance& p = m_engine.Performances().at((size_t)pi);
    for (int k = 0; k < 5; ++k) {
      const PerfSlot& s = p.slots[(size_t)k];
      const bool empty = s.rig.empty(), playing = m_engine.LoadedPerformance() == pi && m_engine.LoadedSlot() == k;
      const IRECT card(dr.L + 6, y, dr.R - 6, y + height), head(card.L, card.T, card.R, card.T + kCardHeadH);
      g.FillRect(kRowA, card);
      g.FillRect(kTitle, head);
      g.DrawText(IText(13.f, kText, "Roboto-Regular", EAlign::Near, EVAlign::Middle), std::to_string(k + 1).c_str(), head.GetHPadded(-10.f));
      g.DrawText(IText(13.f, empty ? kDim : kText, "Roboto-Regular", EAlign::Center, EVAlign::Middle), empty ? "Empty" : clip(s.name, head.W() - 70, 13).c_str(), head);
      if (k > 0) {   // the slot's on / off switch (slot 1 has none, as in Rig Manager)
        const IColor pc = p.slotOn[(size_t)k] ? IColor(255, 235, 235, 238) : IColor(255, 110, 110, 116);
        const float px = head.R - 16, py = head.MH();
        g.DrawArc(pc, px, py, 6.f, 40.f, 320.f, nullptr, 1.6f);
        g.DrawLine(pc, px, py - 8, px, py - 1, nullptr, 1.6f);
        if (!p.unused) m_hits.push_back({IRECT(head.R - 28, head.T, head.R, head.B), 25, k});   // before the card: the first hit counts
      }
      const RackEngine::RigInfo r = empty ? RackEngine::RigInfo() : m_engine.InfoOf(s.rig);
      const std::pair<const char*, std::string> lines[] = {{height < kCardH ? "Rig" : "Rig Name", r.name}, {"Amp", r.ampTag}, {"Cabinet", r.cabTag}};
      float ly = head.B;
      for (const auto& l : lines) {
        if (ly + 18 > card.B) break;
        g.DrawText(IText(12.f, kDim, "Roboto-Regular", EAlign::Far, EVAlign::Middle), l.first, IRECT(card.L + 4, ly, card.L + 72, ly + 18));
        g.DrawText(IText(12.f, kText, "Roboto-Regular", EAlign::Near, EVAlign::Middle), clip(l.second, card.W() - 90, 12).c_str(),
                   IRECT(card.L + 84, ly, card.R - 4, ly + 18));
        ly += 19;
      }
      if (playing) g.DrawRoundRect(kAccent, card, 2.f, nullptr, 2.f);
      m_hits.push_back({card, 19, k});
      y = card.B + 5;
    }
  };
  if (m_tab == 1) {   // a performance: its settings, then one card per slot (Rig Manager's Performance Settings)
    section("Performance Settings");
    if (pi < 0) { kv("", "No performance"); return; }
    const Performance& p = m_engine.Performances().at((size_t)pi);
    m_perfName = IRECT(dr.L + 114, y, dr.R - 8, y + 22);
    kv("Name", p.unused ? "Empty" : p.name, 16384);
    kv("Author", p.unused ? "" : p.author, 16408);
    g.DrawText(IText(12.f, kDim, "Roboto-Regular", EAlign::Near, EVAlign::Middle), "Tempo", IRECT(dr.L + 12, y, dr.L + 112, y + 22));
    g.DrawRect(kDim, IRECT(dr.L + 118, y + 4, dr.L + 132, y + 18));
    if (p.tempoOn) g.FillRect(kText, IRECT(dr.L + 121, y + 7, dr.L + 129, y + 15));
    if (p.tempo > 0) g.DrawText(IText(12.f, kText, "Roboto-Regular", EAlign::Near, EVAlign::Middle), (perfNumber(pi, 16417) + " bpm").c_str(), IRECT(dr.L + 140, y, dr.R - 12, y + 22));
    if (!p.unused) m_hits.push_back({IRECT(dr.L + 112, y, dr.L + 138, y + 22), 26, 0});
    m_hits.push_back({IRECT(dr.L + 138, y, dr.R - 8, y + 22), 22, 16417});
    y += 22;
    const float half = dr.L + 185;   // the key, then the tonality
    for (int id : {16433, 16432}) {
      const float x = id == 16432 ? dr.L + 118 : half;
      const std::string s = fw.formatValue(id == 16432 ? "Performance/Key" : "Performance/Mode", PerfBank::MetaValue(p.meta, id));
      g.DrawText(IText(12.f, kText, "Roboto-Regular", EAlign::Near, EVAlign::Middle), s.empty() ? "-" : s.c_str(), IRECT(x, y, x + 60, y + 22));
      if (!p.unused) m_hits.push_back({IRECT(x - 4, y, id == 16432 ? half - 4 : dr.R - 8, y + 22), 27, id});
    }
    kv("Key", "");
    kv("Comment", p.comment, 16407);
    y += 4;
    cards(kCardH);
    return;
  }
  const std::string path = detailRig();
  section("Rig");
  if (path.empty()) kv("", "No rig");
  else {
    const bool file = RackEngine::IsFilePath(path);   // else a slot of a performance plays: its texts are edited there
    const int lp = file ? -1 : m_engine.LoadedPerformance();
    const RackEngine::RigInfo r = lp < 0 ? m_engine.Info(path) : m_engine.InfoOf(m_engine.Performances().at((size_t)lp).slots[(size_t)m_engine.LoadedSlot()].rig);
    kv("Name", r.name, file ? 1 : -1);
    kv("Author", r.author, file ? 2 : -1);
    kv("Instrument", r.category == 2 ? "Bass" : r.category == 3 ? "Acoustic" : "Guitar");
    kv("Date", r.date);
    g.DrawText(IText(12.f, kDim, "Roboto-Regular", EAlign::Near, EVAlign::Middle), "Favorite", IRECT(dr.L + 12, y, dr.L + 112, y + 22));
    g.DrawRect(kDim, IRECT(dr.L + 118, y + 4, dr.L + 132, y + 18));
    if (r.favourite) g.FillRect(kText, IRECT(dr.L + 121, y + 7, dr.L + 129, y + 15));
    if (file) m_hits.push_back({IRECT(dr.L + 112, y, dr.L + 138, y + 22), 23, 0});
    y += 22;
    kv("Comment", r.comment, file ? 4 : -1);
    kv("File", file ? baseName(path) : std::string());
    y += 6;
    section("Amp");
    kv("Name", r.ampTag, file ? 16 : -1);
    kv("Cabinet", r.cabTag, file ? 32 : -1);
    kv("Gain", r.gain >= 0 ? fw.formatValue("Stack/Amp/Gain", r.gain) : std::string());
  }
  if (pi < 0) return;
  // where rigs are dragged to: the slots of a performance
  y = dr.B - 5 * (kCardLowH + 5) - 24 - 30;
  m_perfName = IRECT(dr.L + 6, y, dr.R - 6, y + 26);
  g.FillRect(kTitle, m_perfName);
  g.DrawText(IText(14.f, kText, "Roboto-Regular", EAlign::Near, EVAlign::Middle), clip(perfTitle(m_engine.Performances(), pi), m_perfName.W() - 40, 14).c_str(),
             m_perfName.GetHPadded(-6.f));
  g.FillTriangle(kDim, m_perfName.R - 22, y + 10, m_perfName.R - 10, y + 10, m_perfName.R - 16, y + 17);
  m_hits.push_back({m_perfName, 21, 0});
  y += 30;
  cards(kCardLowH);
  g.DrawText(IText(11.f, kDim, "Roboto-Regular", EAlign::Center, EVAlign::Middle), "Drag a rig from the list onto a slot to store it there", IRECT(dr.L, y, dr.R, y + 16));
}

// A chicken-head knob: LED-style arc of the value, dark body, a pointer wide at the back and narrow at the tip (-135..+135 deg)
static void drawKnob(IGraphics& g, float cx, float cy, float r, double v, const IColor& led) {
  const float a0 = -135.f, a1 = 135.f;
  v = std::max(0.0, std::min(1.0, v));
  g.DrawArc(IColor(255, 40, 40, 42), cx, cy, r + 6, a0, a1, nullptr, 3.f);
  if (v > 0.005) g.DrawArc(led, cx, cy, r + 6, a0, a0 + (a1 - a0) * (float)v, nullptr, 3.f);
  g.FillCircle(IColor(255, 26, 26, 28), cx, cy, r);
  g.DrawCircle(IColor(255, 96, 96, 102), cx, cy, r, nullptr, 1.2f);
  const float a = (a0 + (a1 - a0) * (float)v) * 3.14159265f / 180.f;
  const float dx = std::sin(a), dy = -std::cos(a), px = std::cos(a), py = std::sin(a);
  const float bx = cx - dx * r * 0.35f, by = cy - dy * r * 0.35f, w = r * 0.26f;
  g.FillTriangle(IColor(255, 232, 232, 236), cx + dx * r * 0.96f, cy + dy * r * 0.96f, bx + px * w, by + py * w, bx - px * w, by - py * w);
}

// the loaded rig's signal chain, like the strip of icons in Rig Manager: Rig, Input, Stomp A-D, Amp, X, Mod, Delay, Reverb, Output.
// Under each effect the effect's name (Green Scream ...), not "Stomp B"; a click opens the module (the same page the rack panel
// shows) and its soft knobs appear in the row under the strip.
void RigManagerView::drawChain(IGraphics& g) {
  const IRECT cr = chainRect();
  g.FillRect(kTitle, cr);
  const PanelState& st = m_engine.Model().State();
  const LcdState& L = st.lcd;
  const Module openMod = m_engine.Model().OpenModule();
  struct Cell { std::string glyph, label; Module mod; int chain; RackButton btn; int part = 0; };   // chain: index into LcdState::chain*, -1 = fixed; part: PanelModel::RigPart
  std::vector<Cell> cells = {{"RIG", "Rig", Module::Rig, -1, RackButton::Rig},
                             {"IN", "Input", Module::Input, -1, RackButton::Input},
                             {"", "Stomp A", Module::StompA, 0, RackButton::StompA},
                             {"", "Stomp B", Module::StompB, 1, RackButton::StompB},
                             {"", "Stomp C", Module::StompC, 2, RackButton::StompC},
                             {"", "Stomp D", Module::StompD, 3, RackButton::StompD},
                             {"", "Amp", Module::Amp, 4, RackButton::Amp},
                             {"CAB", "Cabinet", Module::Cab, -1, RackButton::Cab},
                             {"", "X", Module::X, 5, RackButton::X},
                             {"", "Mod", Module::Mod, 6, RackButton::Mod},
                             {"", "Delay", Module::Delay, 7, RackButton::Delay},
                             {"", "Reverb", Module::Reverb, 8, RackButton::Reverb},
                             {"OUT", "Output", Module::Output, -1, RackButton::Output}};
  if (L.fixedFx) {   // the MK 2's, where the signal passes them
    cells.insert(cells.begin() + 10, {"FX", "Fixed FX", Module::Rig, -1, RackButton::Rig, 2});
    cells.insert(cells.begin() + 2, {"FX", "Fixed FX", Module::Rig, -1, RackButton::Rig, 1});
  }
  const int nCells = (int)cells.size();
  const float cw = cr.W() / (float)nCells;
  for (int i = 0; i < nCells; ++i) {
    const Cell& c = cells[(size_t)i];
    const float cx = cr.L + cw * (float)i + cw * 0.5f;
    const IRECT box(cx - 30, cr.T + 10, cx + 30, cr.T + 54);
    const bool open = c.chain >= 0;
    const bool empty = open && L.chainEmpty[(size_t)c.chain];
    const bool cab = c.mod == Module::Cab;
    const bool on = open ? L.chainOn[(size_t)c.chain] : cab ? L.cabOn : true;
    const bool amp = c.chain == 4;
    const uint32_t rgb = st.moduleLed[(size_t)c.mod].rgb;
    IColor col = kDim;
    if (open && !empty && on && rgb > 1) {
      col = IColor(255, (rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
      if (0.3f * col.R + 0.59f * col.G + 0.11f * col.B < 80.f) col = IColor(255, (2 * col.R + 255) / 3, (2 * col.G + 255) / 3, (2 * col.B + 255) / 3);   // the blue and red ones: hardly readable on the grey
    }
    else if ((amp || cab) && on) col = kText;
    const auto fixedOn = c.part ? L.fixedOn[(size_t)c.part - 1] : std::vector<std::string>();
    if (!fixedOn.empty()) col = kText;
    g.FillRoundRect(amp ? IColor(255, 78, 78, 82) : IColor(255, 66, 66, 68), box, 5.f);
    if (c.mod == openMod && c.part == m_engine.Model().RigPart()) g.DrawRoundRect(kAccent, box.GetPadded(2.f), 6.f, nullptr, 1.5f);
    std::string glyph = c.glyph;
    if (open) glyph = empty ? std::string("-") : L.chainTag[(size_t)c.chain];
    else if (cab && !L.cabName.empty()) glyph = L.cabName;
    g.DrawText(IText(14.f, col, "Roboto-Regular", EAlign::Center, EVAlign::Middle), clip(glyph, 58, 14).c_str(), box);
    if (open && !empty && !on) g.DrawLine(kDim, box.L + 6, box.B - 6, box.R - 6, box.T + 6, nullptr, 1.2f);
    std::string label = c.label;
    if (open && !empty && !L.chainName[(size_t)c.chain].empty() && !amp) label = L.chainName[(size_t)c.chain];
    if (!fixedOn.empty()) label = fixedOn.size() == 1 ? fixedOn[0] : std::to_string(fixedOn.size()) + " Fixed FX";
    g.DrawText(IText(12.f, empty ? kDim : col, "Roboto-Regular", EAlign::Center, EVAlign::Middle), clip(label, cw - 6, 12).c_str(),
               IRECT(cx - cw / 2, cr.T + 56, cx + cw / 2, cr.T + 76));
    if (open && !empty && !amp) {   // power button in the corner: on / off without opening the page first (owner, 2026-12-18)
      const float px = box.R - 9, py = box.T + 9;
      g.FillCircle(on ? IColor(255, 84, 220, 150) : IColor(255, 40, 40, 42), px, py, 6.f);
      g.DrawCircle(IColor(255, 120, 120, 126), px, py, 6.f, nullptr, 1.f);
      m_hits.push_back({IRECT(px - 8, py - 8, px + 8, py + 8), 13, (int)c.btn});
    }
    m_hits.push_back({IRECT(cx - cw / 2, cr.T, cx + cw / 2, cr.T + kCellsH), 7, (int)c.btn + 100 * c.part});
  }

  // the open module as one page: header (title, on / off, switches), then every knob in up to two rows (owner, 2026-12-18)
  const IRECT kr(cr.L, cr.T + kCellsH, cr.R, cr.B);
  g.DrawLine(kLine, kr.L, kr.T, kr.R, kr.T, nullptr, 1.f);
  if (openMod == Module::Count || L.home) {
    g.DrawText(IText(12.f, kDim, "Roboto-Regular", EAlign::Center, EVAlign::Middle), "click an effect in the chain to edit its knobs, double-click = on / off, right-click = another effect or a preset, drag it onto another slot to swap the two", kr);
    return;
  }
  // like the real Rig Manager's module editor: list icon + green effect name at the left, the morph bar in the middle, power /
  // lock / more at the right, a dark track behind each row of knobs, label above / value (green) below each knob, switches as lit
  // buttons in the same grid, a scroll bar at the far right, red / blue morph dots on the knobs the rig morphs.
  const IColor led(255, 84, 220, 150);
  const IColor red(255, 214, 72, 60), blue(255, 60, 140, 214);
  for (int k = 0; k < 3; ++k) g.FillRoundRect(led, IRECT(kr.L + 14, kr.T + 9 + 5.f * k, kr.L + 30, kr.T + 12 + 5.f * k), 1.f);
  m_hits.push_back({IRECT(kr.L + 8, kr.T + 2, kr.L + 36, kr.T + 28), 18, 0});
  m_modName = IRECT(kr.L + 40, kr.T + 4, kr.L + 320, kr.T + 26);
  g.DrawText(IText(14.f, led, "Roboto-Regular", EAlign::Near, EVAlign::Middle),
             clip(L.slotName.empty() ? L.title : L.plain || L.morphPage ? L.slotName : L.slotName + ": " + L.title, 270, 14).c_str(), m_modName);
  {  // morph bar: rig sound (red) .. morph sound (blue); drag to move the position
    m_morphBar = IRECT(kr.MW() - 220, kr.T + 5, kr.MW() + 220, kr.T + 25);
    g.FillRoundRect(IColor(255, 30, 30, 32), m_morphBar.GetPadded(3.f), 4.f);
    const IRECT half = m_morphBar;
    g.FillRect(IColor(255, 150, 60, 52), IRECT(half.L, half.T, half.MW(), half.B));
    g.FillRect(IColor(255, 46, 92, 130), IRECT(half.MW(), half.T, half.R, half.B));
    const float tx = m_morphBar.L + m_morphBar.W() * (float)m_engine.MorphPosition() / 16383.f;
    g.FillRoundRect(IColor(255, 70, 70, 74), IRECT(tx - 6, m_morphBar.T - 4, tx + 6, m_morphBar.B + 4), 2.f);
    g.DrawRoundRect(IColor(255, 170, 170, 176), IRECT(tx - 6, m_morphBar.T - 4, tx + 6, m_morphBar.B + 4), 2.f, nullptr, 1.f);
    g.DrawText(IText(11.f, kDim, "Roboto-Regular", EAlign::Near, EVAlign::Middle), "Morph", IRECT(m_morphBar.L + 10, m_morphBar.T, m_morphBar.L + 64, m_morphBar.B));
    m_hits.push_back({m_morphBar.GetPadded(8.f), 14, 0});
  }
  const float sbW = 8.f;
  if (m_engine.Model().CanToggleOnOff()) {   // power icon: ring with a bar, white when on
    const IRECT sw(kr.R - 190, kr.T + 2, kr.R - 150, kr.T + 30);
    const bool on = m_engine.Model().OpenModuleOn();
    const IColor pc = on ? IColor(255, 235, 235, 238) : IColor(255, 110, 110, 116);
    const float px = sw.MW(), py = sw.MH();
    g.DrawArc(pc, px, py, 9.f, 40.f, 320.f, nullptr, 2.2f);
    g.DrawLine(pc, px, py - 11, px, py - 2, nullptr, 2.2f);
    m_hits.push_back({sw, 10, 0});
  }
  {  // lock: a padlock, lit when the module keeps its settings across rig changes
    const IRECT lk(kr.R - 140, kr.T + 2, kr.R - 100, kr.T + 30);
    const bool lockedNow = L.locked;
    const IColor lc = lockedNow ? led : IColor(255, 110, 110, 116);
    const float px = lk.MW(), py = lk.MH();
    g.FillRoundRect(lc, IRECT(px - 8, py - 1, px + 8, py + 9), 2.f);
    g.DrawArc(lc, px, py - 1, 5.f, -90.f, 90.f, nullptr, 2.f);
    m_hits.push_back({lk, 15, 0});
  }
  {  // more: copy / paste / undo / redo
    const IRECT mr(kr.R - 90, kr.T + 2, kr.R - 50, kr.T + 30);
    g.FillCircle(IColor(255, 226, 228, 232), mr.MW(), mr.MH(), 12.f);
    for (int k = -1; k <= 1; ++k) g.FillCircle(IColor(255, 40, 40, 42), mr.MW() + 6.f * k, mr.MH(), 1.8f);
    m_hits.push_back({mr, 16, 0});
  }
  std::vector<PanelModel::ModuleControl> knobs, switches;
  m_engine.Model().ModuleControls(knobs, switches);
  constexpr size_t perRow = 10;
  std::vector<std::pair<const PanelModel::ModuleControl*, bool>> grid;   // a control (null = an empty place), is it a knob?
  for (const auto& c : knobs) grid.push_back({&c, true});
  for (const auto& c : switches) grid.push_back({&c, false});
  if (m_engine.Model().RigPart()) {   // the fixed effects: each one's switch and knobs side by side, in one row
    std::stable_sort(grid.begin(), grid.end(), [](const auto& a, const auto& b) { return std::make_pair(a.first->index / 4, a.second) < std::make_pair(b.first->index / 4, b.second); });
    for (size_t i = 0, n = 1; i < grid.size(); i += n, n = 1) {
      while (i + n < grid.size() && grid[i + n].first->index / 4 == grid[i].first->index / 4) ++n;
      if (const size_t at = i % perRow; at + n > perRow) { grid.insert(grid.begin() + (long)i, perRow - at, {nullptr, false}); i += perRow - at; }
    }
  }
  const size_t total = grid.size();
  const int rows = (int)((total + perRow - 1) / perRow), vis = 2;
  if (const int shown = (int)openMod + 100 * m_engine.Model().RigPart(); m_modScrollMod != shown) { m_modScrollMod = shown; m_modScroll = 0; }
  m_modScroll = std::max(0, std::min(m_modScroll, std::max(0, rows - vis)));
  const float kw = (kr.W() - 2 * kPad - sbW - 6) / (float)perRow;
  if (rows > vis) {   // scroll bar
    const IRECT tr(kr.R - sbW - 4, kr.T + 36, kr.R - 4, kr.B - 8);
    g.FillRoundRect(IColor(255, 44, 44, 46), tr, 3.f);
    const float th = tr.H() * (float)vis / (float)rows, ty = tr.T + (tr.H() - th) * (float)m_modScroll / (float)(rows - vis);
    g.FillRoundRect(IColor(255, 120, 120, 126), IRECT(tr.L, ty, tr.R, ty + th), 3.f);
    m_hits.push_back({tr, 17, 0});
  }
  const IText lab(12.f, kText, "Roboto-Regular", EAlign::Center, EVAlign::Middle);
  for (int row = m_modScroll; row < std::min(rows, m_modScroll + vis); ++row) {   // the dark track behind a row
    const size_t n = std::min(perRow, total - (size_t)row * perRow);
    if (n < 2) continue;
    const float cy = kr.T + 30.f + (float)(row - m_modScroll) * kKnobRowH + 38.f;
    g.FillRect(IColor(255, 44, 44, 46), IRECT(kr.L + kPad + kw * 0.5f, cy - 12, kr.L + kPad + kw * ((float)n - 0.5f), cy + 12));
  }
  const auto mt = m_engine.Model().MorphTargets();
  for (size_t j = (size_t)m_modScroll * perRow; j < std::min(total, (size_t)(m_modScroll + vis) * perRow); ++j) {
    if (!grid[j].first) continue;
    const PanelModel::ModuleControl& c = *grid[j].first;
    const float cx = kr.L + kPad + kw * ((float)(j % perRow) + 0.5f);
    const float top = kr.T + 30.f + (float)((int)(j / perRow) - m_modScroll) * kKnobRowH, cy = top + 38.f;
    g.DrawText(lab, clip(c.label, kw - 6, 12).c_str(), IRECT(cx - kw / 2, top, cx + kw / 2, top + 16));
    std::string val;
    if (grid[j].second) {
      drawKnob(g, cx, cy, 18.f, c.v01, led);
      auto it = mt.find(c.nrpn);
      if (it != mt.end()) {   // red dot = the rig's value, blue dot = its morph value, a blue arc between
        const double a = m_engine.Model().Norm01(c.nrpn, m_engine.Model().Value(c.nrpn, it->second)), b = m_engine.Model().Norm01(c.nrpn, it->second);
        if (std::fabs(a - b) > 0.004) {
          const float rr = 24.f, k = 3.14159265f / 180.f;
          const float aa = -135.f + 270.f * (float)a, ab = -135.f + 270.f * (float)b;
          g.DrawArc(blue, cx, cy, rr, std::min(aa, ab), std::max(aa, ab), nullptr, 2.f);
          g.FillCircle(red, cx + rr * std::sin(aa * k), cy - rr * std::cos(aa * k), 3.f);
          g.FillCircle(blue, cx + rr * std::sin(ab * k), cy - rr * std::cos(ab * k), 3.f);
        }
      }
      val = c.value;
      m_hits.push_back({IRECT(cx - 26, cy - 26, cx + 26, cy + 26), 12, c.index});
    } else {
      const bool on = c.on;
      g.FillCircle(IColor(255, 20, 20, 22), cx, cy, 13.f);
      g.DrawCircle(IColor(255, 96, 96, 102), cx, cy, 13.f, nullptr, 1.2f);
      g.FillCircle(on ? IColor(255, 210, 255, 236) : IColor(255, 50, 50, 54), cx, cy, 7.f);
      if (on) g.DrawCircle(led, cx, cy, 10.f, nullptr, 1.5f);
      val = !c.value.empty() ? c.value : on ? "On" : "Off";
      m_hits.push_back({IRECT(cx - 20, cy - 20, cx + 20, cy + 20), 11, c.index});
    }
    g.DrawText(IText(12.f, led, "Roboto-Regular", EAlign::Center, EVAlign::Middle), clip(val, kw - 6, 12).c_str(),
               IRECT(cx - kw / 2, top + 62, cx + kw / 2, top + 77));
  }
}

void RigManagerView::Draw(IGraphics& g) {
  if (m_drawnRig != m_engine.Settings().rigPath && m_engine.PendingRig().empty()) m_selRig.clear();   // another rig plays (a pedal, the rack): show that one
  m_drawnRig = m_engine.Settings().rigPath;
  m_drawnPending = m_engine.PendingRig();
  m_drawnStatus = m_engine.GetStatus();
  m_hits.clear();
  const FirmwareUi& fw = m_engine.Firmware();
  const IText txt(13.f, kText, "Roboto-Regular", EAlign::Near, EVAlign::Middle);
  const IText dim(12.f, kDim, "Roboto-Regular", EAlign::Near, EVAlign::Middle);

  g.FillRect(kBack, mRECT);
  // title bar: "Rigs (Local Library)" in the middle, close at the right
  g.FillRect(kTitle, IRECT(mRECT.L, mRECT.T, mRECT.R, mRECT.T + kTitleH));
  g.DrawText(IText(13.f, kText, "Roboto-Regular", EAlign::Center, EVAlign::Middle), m_tab == 1 ? "Performances (Local Library)" : m_tab == 2 ? "Rigs (Rig Exchange)" : "Rigs (Local Library)",
             IRECT(mRECT.L, mRECT.T, mRECT.R, mRECT.T + kTitleH));
  const IRECT cr = closeRect();
  g.FillRoundRect(IColor(255, 68, 68, 72), cr, 4.f);
  g.DrawLine(kText, cr.L + 7, cr.T + 7, cr.R - 7, cr.B - 7, nullptr, 1.5f);
  g.DrawLine(kText, cr.R - 7, cr.T + 7, cr.L + 7, cr.B - 7, nullptr, 1.5f);

  drawSidebar(g);
  drawDetails(g);
  drawChain(g);

  // search + count line above the table
  const IRECT sr = searchRect();
  g.FillRoundRect(IColor(255, 40, 40, 42), sr, 6.f);
  g.DrawText(m_search.empty() ? dim : txt, m_search.empty() ? "Search for..." : clip(m_search, sr.W() - 20, 13).c_str(), sr.GetPadded(-10.f));
  {
    std::string info = std::to_string(m_tab == 1 && m_search.empty() ? m_nPerfs : rowCount()) + (m_tab == 1 ? " performances" : " rigs");
    if (m_tab == 0)
      if (const auto* l = fw.listEntries("SortList"))
        for (const auto& e : *l)
          if (e.first == m_engine.RigSort()) info += "   |   sorted: " + e.second;
    g.DrawText(dim, info.c_str(), IRECT(mRECT.L + kSideW + kPad, sr.T, sr.L - 10, sr.B));
  }

  // status line: folder / last result on the left, the loaded rig and the store buttons on the right
  {
    const IRECT st = statusRect();
    g.FillRect(kTitle, st);
    const std::string& cur = m_engine.Settings().rigPath;
    const size_t sep = cur.find_last_of("\\/");
    std::string left = !m_note.empty() ? m_note
        : m_tab == 1 ? std::string("Click = play, drag = change the order, right-click = more; double-click a text at the right to change it")
        : m_tab == 2 ? std::string("Download a rig on the page: it goes into your rig folder and plays.")
        : sep == std::string::npos ? std::string("(no rig folder -- choose a rig with Rig...)")
        : "Click = play, right-click = more; double-click a text at the right to change it   |   " + m_engine.BrowseFolder();
    g.DrawText(dim, clip(left, st.W() - 680, 12).c_str(), IRECT(st.L + kPad, st.T, st.R - 640, st.B));
    const IRECT save(st.R - kPad - 84, st.T + 5, st.R - kPad, st.B - 5), dup(save.L - 8 - 100, save.T, save.L - 8, save.B),
        sto(dup.L - 8 - 150, save.T, dup.L - 8, save.B);
    g.DrawText(IText(12.f, kText, "Roboto-Regular", EAlign::Far, EVAlign::Middle), clip(m_engine.RigName(), 250, 12).c_str(),
               IRECT(st.R - 640, st.T, sto.L - 12, st.B));
    auto button = [&](const IRECT& r, const char* label, bool can) {
      g.FillRoundRect(can ? kBtn : kBtnOff, r, 4.f);
      g.DrawText(IText(12.f, can ? kText : kDim, "Roboto-Regular", EAlign::Center, EVAlign::Middle), label, r);
    };
    button(sto, "Store in Performance", m_engine.CanStore() || m_engine.CanStoreSlot());
    button(dup, "Duplicate", m_engine.CanStore());
    button(save, "Save", m_engine.CanStore() || m_engine.CanStoreSlot());
    m_hits.push_back({dup, 5, 0});
    m_hits.push_back({save, 6, 0});
    m_hits.push_back({sto, 24, 0});
  }

  drawTable(g);
  if (m_drag.on) drawDrag(g);
}

// What is dragged, at the mouse, and the place it would go to
void RigManagerView::drawDrag(IGraphics& g) {
  const float x = m_drag.x, y = m_drag.y;
  const IRECT lr = listRect();
  const Hit *card = hitAt(x, y, 19), *cell = hitAt(x, y, 7);
  if (card && (m_drag.kind == 1 || m_drag.kind == 3)) g.DrawRoundRect(kText, card->r, 2.f, nullptr, 3.f);
  else if (cell && m_drag.kind == 4 && effectSlot((RackButton)cell->value) >= 0) g.DrawRoundRect(kText, cell->r.GetPadded(-2.f), 4.f, nullptr, 2.f);
  else if (m_drag.kind == 3 && m_tab == 0 && lr.Contains(x, y)) g.DrawRoundRect(kText, lr.GetPadded(-1.f), 2.f, nullptr, 2.f);
  else if (m_drag.kind == 2 && lr.Contains(x, y)) {
    const float gy = lr.T + (float)(gapAt(y) - m_scroll) * kRowH;
    g.DrawLine(kAccent, lr.L, gy, lr.R, gy, nullptr, 3.f);
  }
  const std::string s = clip(m_drag.label, 220, 13);
  const float w = 16.f + 7.f * (float)s.size(), tx = x + 14 + w > mRECT.R ? x - 10 - w : x + 14;
  const IRECT tag(tx, y + 4, tx + w, y + 26);
  g.FillRoundRect(kAccent, tag, 4.f);
  g.DrawText(IText(13.f, COLOR_BLACK, "Roboto-Regular", EAlign::Center, EVAlign::Middle), s.c_str(), tag);
}

void RigManagerView::drawTable(IGraphics& g) {
  const IText txt(13.f, kText, "Roboto-Regular", EAlign::Near, EVAlign::Middle);
  const IText dim(12.f, kDim, "Roboto-Regular", EAlign::Near, EVAlign::Middle);
  const int sel = selRow();
  const IRECT lr = listRect();
  const float hy = lr.T - kColH;
  g.FillRect(kHead, IRECT(lr.L, hy, lr.R, lr.T));
  g.FillRect(kLine, IRECT(lr.L, hy, lr.R, hy + 1));

  if (m_tab == 1) {   // ---- Performances: a list like the rig list; a click plays the performance (PERFORM mode) ----
    float hx = lr.L;
    for (const auto& c : kPerfCols) {
      g.DrawText(dim, c.label, IRECT(hx, hy, hx + lr.W() * c.w, lr.T).GetHPadded(-6.f));
      hx += lr.W() * c.w;
    }
    const auto& lib = m_engine.Performances();
    const int pn = visibleRows();
    for (int i = 0; i < pn && m_scroll + i < (int)m_perfRows.size(); ++i) {
      const int row = m_scroll + i, pi = m_perfRows[(size_t)row];
      if ((size_t)pi >= lib.size()) break;
      const Performance& p = lib.at((size_t)pi);
      const IRECT rr(lr.L, lr.T + i * kRowH, lr.R, lr.T + (i + 1) * kRowH);
      g.FillRect(m_engine.LoadedPerformance() == pi ? kCur : row == sel ? kSel : (row % 2 ? kRowB : kRowA), rr);
      std::string cells[5] = {std::to_string(pi + 1), "Empty"};
      if (!p.unused) { cells[1] = p.name; cells[2] = p.date; cells[3] = p.author; cells[4] = p.comment; }
      float c0 = lr.L;
      for (int k = 0; k < 5; ++k) {
        const IRECT cell(c0, rr.T, c0 + lr.W() * kPerfCols[k].w, rr.B);
        g.DrawText(p.unused ? dim : txt, clip(cells[k], cell.W() - 12, 13).c_str(), cell.GetHPadded(-6.f));
        c0 = cell.R;
      }
    }
    if (m_perfRows.empty())
      g.DrawText(IText(14.f, kDim, "Roboto-Regular", EAlign::Center, EVAlign::Middle),
                 m_search.empty() ? "No performances (needs the firmware folder's F/factory.db, or Import Performance...)" : "No performance matches the search", lr);
    if ((int)m_perfRows.size() > pn) {
      const float frac = (float)pn / (float)m_perfRows.size(), pos = (float)m_scroll / (float)m_perfRows.size();
      g.FillRoundRect(IColor(255, 110, 110, 116), IRECT(lr.R - 5, lr.T + pos * lr.H(), lr.R - 1, lr.T + (pos + frac) * lr.H()), 2.f);
    }
    return;
  }

  // column headers (a click sorts; the arrow shows the direction)
  float cx = lr.L;
  for (const auto& c : kCols) {
    const IRECT hr(cx, hy, cx + lr.W() * c.w, lr.T);
    std::string label = c.label;
    const bool sorted = c.key >= 0 && m_engine.RigSort() / 2 == c.key;
    if (sorted) label += m_engine.RigSort() % 2 ? "  \xE2\x96\xB2" : "  \xE2\x96\xBC";   // up / down triangle
    g.DrawText(IText(12.f, sorted ? kAccent : kDim, "Roboto-Regular", EAlign::Near, EVAlign::Middle), label.c_str(), hr.GetHPadded(-6.f));
    if (c.key >= 0) m_hits.push_back({hr, 1, c.key});
    cx = hr.R;
  }

  // rows
  const std::string& cur = m_engine.Settings().rigPath;
  const int n = visibleRows();
  for (int i = 0; i < n && m_scroll + i < (int)m_rows.size(); ++i) {
    const int row = m_scroll + i;
    const std::string& path = m_rows[(size_t)row];
    const auto& r = m_engine.Info(path);
    const IRECT rr(lr.L, lr.T + i * kRowH, lr.R, lr.T + (i + 1) * kRowH);
    const bool isCur = path == cur, isPending = path == m_engine.PendingRig();
    g.FillRect(isCur ? kCur : row == sel ? kSel : (row % 2 ? kRowB : kRowA), rr);
    std::string name = r.name;
    if (isPending || (isCur && m_engine.GetStatus() == RackEngine::kWarming)) name += "   (loading)";
    const std::string cells[] = {name, r.date, r.author, "", "", r.ampTag, r.cabTag};
    float c0 = lr.L;
    for (size_t k = 0; k < 7; ++k) {
      const IRECT cell(c0, rr.T, c0 + lr.W() * kCols[k].w, rr.B);
      if (k == 3 && r.gain >= 0) {   // ten little bars, as many lit as the gain says
        const int lit = std::min(10, (int)std::lround(10.0 * r.gain / 16383.0));
        for (int b = 0; b < 10; ++b) {
          const float bx = cell.L + 8 + b * 7.f, bh = 3.f + (float)b * 1.1f;
          g.FillRect(b < lit ? (isCur ? kText : IColor(255, 214, 216, 220)) : IColor(255, 92, 92, 96), IRECT(bx, rr.B - 6 - bh, bx + 5, rr.B - 6));
        }
      } else if (k == 4 && r.favourite) {
        g.DrawText(IText(14.f, kAccent, "Roboto-Regular", EAlign::Near, EVAlign::Middle), "\xE2\x98\x85", cell.GetHPadded(-14.f));   // star
      } else if (k != 3 && k != 4) {
        g.DrawText(txt, clip(cells[k], cell.W() - 12, 13).c_str(), cell.GetHPadded(-6.f));
      }
      c0 = cell.R;
    }
  }
  if (m_rows.empty())
    g.DrawText(IText(14.f, kDim, "Roboto-Regular", EAlign::Center, EVAlign::Middle),
               m_search.empty() ? "No rigs in this view" : "No rigs match the search", lr);
  // scroll bar
  if ((int)m_rows.size() > n) {
    const float frac = (float)n / (float)m_rows.size(), pos = (float)m_scroll / (float)m_rows.size();
    g.FillRoundRect(IColor(255, 110, 110, 116), IRECT(lr.R - 5, lr.T + pos * lr.H(), lr.R - 1, lr.T + (pos + frac) * lr.H()), 2.f);
  }
}

void RigManagerView::save(bool asNew) {   // Save = replace the loaded rig's file or performance slot, Duplicate = store as a new rig (as STORE does)
  std::string written;
  if (!asNew && m_engine.CanStoreSlot()) m_note = m_engine.StoreSlot(&written) ? "saved: " + written : "store failed";
  else if (!m_engine.CanStore()) { m_note = "nothing to save: load a rig file first"; return; }
  else m_note = m_engine.StoreRig(asNew, &written) ? (asNew ? "stored new rig: " : "saved: ") + baseName(written) : "store failed";
  refresh();
}

// The open module's knob / switch with that index is soft knob index % 4 of page index / 4: show that page, act, put the rack's page back.
void RigManagerView::onPage(int idx, const std::function<void(int)>& f) {
  PanelModel& pm = m_engine.Model();
  const int old = pm.Page();
  pm.SetPage(idx / 4);
  f(idx % 4);
  pm.SetPage(old);
}

void RigManagerView::openCell(int value) {
  PanelModel& pm = m_engine.Model();
  const RackButton b = (RackButton)(value % 100);
  if (pm.OpenModule() != ModuleOfButton(b)) m_engine.HandleButton(b);
  if (b == RackButton::Rig && pm.RigPart() != value / 100) pm.SetPage(pm.FirstPage(value / 100));
}

void RigManagerView::OnMouseDown(float x, float y, const IMouseMod& mod) {
  m_note.clear();
  SetDirty(false);
  if (menuClick(mod)) { contextMenu(x, y); return; }
  if (closeRect().Contains(x, y)) { Hide(true); if (m_onClose) m_onClose(); return; }
  for (const auto& h : m_hits)
    if (h.r.Contains(x, y)) {
      switch (h.kind) {
        case 0: m_engine.SetRigFilter(h.value); if (m_tab != 0) { m_tab = 0; m_scroll = 0; m_selRig.clear(); } break;
        case 1: {   // same column: flip direction; another column: ascending (odd code)
          const int code = m_engine.RigSort() / 2 == h.value ? (m_engine.RigSort() ^ 1) : h.value * 2 + 1;
          m_engine.SetRigSort(code);
          break;
        }
        case 2:
#ifdef KERNAMP_RIG_EXCHANGE
          if (h.value == 2 && m_tab == 2) m_web->LoadURL(exchangeUrl());   // clicked again: back to the list
#else
          if (h.value == 2) { GetUI()->OpenURL(exchangeUrl()); return; }   // no web view here: the browser, then Import Folder...
#endif
          if (m_tab != h.value) { m_tab = h.value; m_scroll = 0; m_selRig.clear(); }
          break;
        case 3: importFolder(); return;
        case 4: importPerformance(); return;
        case 20: importRig(); return;
        case 5: save(true); break;
        case 6: save(false); break;
        case 7: {
          const int e = effectSlot((RackButton)h.value);
          const LcdState& L = m_engine.Model().State().lcd;
          if (twice(h.kind, h.value) && m_engine.Model().CanToggleOnOff()) m_engine.HandleButton(RackButton::OnOff);
          else m_drag = {4, h.value, e < 0 || L.chainEmpty[(size_t)e] ? std::string() : L.chainName[(size_t)e], "", x, y, x, y, false};
          break;
        }
                case 10: m_engine.HandleButton(RackButton::OnOff); break;
        case 14: m_dragMorph = true; setMorphFrom(x); break;
        case 15: m_engine.ToggleLock(); break;
        case 16: chooseMore(); return;
        case 18: chooseEffect(); return;
        case 19: {   // a slot card: a click plays it, a second press within 400 ms renames it
          const int perf = shownPerf();
          if (perf < 0) return;
          const PerfSlot& slot = m_engine.Performances().at((size_t)perf).slots[(size_t)h.value];
          if (twice(h.kind, h.value) && !slot.rig.empty()) edit(2, 16385 + h.value, IRECT(h.r.L + 30, h.r.T, h.r.R - 30, h.r.T + kCardHeadH), "", perf);
          else m_drag = {3, h.value, slot.rig.empty() ? std::string() : slot.name, "", x, y, x, y, false};
          return;
        }
        case 21: choosePerformance(); return;
        case 22: if (twice(h.kind, h.value)) edit(m_tab == 1 ? 2 : 1, h.value, h.r, detailRig(), shownPerf()); return;
        case 23: setTag(detailRig(), 5, m_engine.Info(detailRig()).favourite ? "" : m_engine.Owner()); break;
        case 24: storeMenu(); return;
        case 25: {
          const bool ok = m_engine.ToggleSlot(shownPerf(), h.value), on = m_engine.Performances().at((size_t)shownPerf()).slotOn[(size_t)h.value];
          said(ok, "slot " + std::to_string(h.value + 1) + (on ? " is on" : " is off: a pedal does not load it"));
          break;
        }
        case 26: {
          const int pi = shownPerf();
          std::map<int, int> v = {{16416, !m_engine.Performances().at((size_t)pi).tempoOn}};
          if (v[16416] && pi == m_engine.LoadedPerformance()) v[16417] = (int)std::lround(m_engine.TempoBpm() * 64);   // the tempo of the moment
          const bool ok = m_engine.SetPerformanceValues(pi, v);
          said(ok, v[16416] ? "all slots play at " + perfNumber(pi, 16417) + " bpm" : "each slot plays at its rig's tempo");
          break;
        }
        case 27: chooseKey(h.value); return;
        case 17: { const IRECT& tr = h.r; m_modScroll += y < tr.MH() ? -1 : 1; break; }
        case 13:   // chain power button: open that module if needed, then toggle it
          if (m_engine.Model().OpenModule() != ModuleOfButton((RackButton)h.value)) m_engine.HandleButton((RackButton)h.value);
          m_engine.HandleButton(RackButton::OnOff);
          break;
        case 11:
          if (chooseEntry(h.value)) return;
          onPage(h.value, [&](int k) { m_engine.HandleButton((RackButton)((int)RackButton::Soft1 + k)); });
          break;
        case 12: {
          const auto now = std::chrono::steady_clock::now();
          if (m_knobClick == h.value && now - m_knobClickAt < std::chrono::milliseconds(400)) {
            if (!altKey(mod) || !morphEdit(h.value, 0, true))   // with Option: the knob's Morph value goes
              onPage(h.value, [&](int k) { m_engine.ResetKnob((RackKnob)((int)RackKnob::Soft1 + k)); });
            m_knobClick = -1;
          } else {
            m_knobClick = h.value;
            m_knobClickAt = now;
            m_dragKnob = h.value;
          }
          break;
        }
      }
      refresh();
      SetDirty(false);
      return;
    }
  if (searchRect().Contains(x, y)) { edit(0, 0, searchRect()); return; }
  const IRECT lr = listRect();
  const int row = m_scroll + (int)((y - lr.T) / kRowH);
  if (!lr.Contains(x, y) || row >= rowCount()) return;
  if (m_tab == 1) {   // only the bank has an order, and in a search the rows between are missing
    const int pi = m_perfRows[(size_t)row];
    const Performance& p = m_engine.Performances().at((size_t)pi);
    m_drag = {2, pi, p.unused || p.bankId == 0 || !m_search.empty() ? std::string() : p.name, "", x, y, x, y, false};
  } else m_drag = {1, 0, m_engine.Info(m_rows[(size_t)row]).name, m_rows[(size_t)row], x, y, x, y, false};
}

bool RigManagerView::twice(int kind, int value) {
  const auto now = std::chrono::steady_clock::now();
  const bool second = kind == m_lastKind && value == m_lastValue && now - m_lastClickAt < std::chrono::milliseconds(400);
  m_lastKind = second ? -1 : kind; m_lastValue = value; m_lastClickAt = now;
  return second;
}

void RigManagerView::edit(int kind, int id, const IRECT& r, const std::string& path, int perf) {
  std::string was = m_search;
  if (kind == 1) {
    const auto& i = m_engine.Info(path);
    was = id == 1 ? i.name : id == 2 ? i.author : id == 16 ? i.ampTag : id == 32 ? i.cabTag : i.comment;
  } else if (kind == 2) {
    const Performance& p = m_engine.Performances().at((size_t)perf);
    if (p.unused && id != 16384) return;   // a name makes it a performance
    was = p.unused ? std::string() : id == 16384 ? p.name : id == 16407 ? p.comment : id == 16408 ? p.author
          : id > 16408 ? perfNumber(perf, id) : p.slots[(size_t)(id - 16385)].name;
  } else if (kind == 3) was.clear();
  m_edit = {kind, id, path, perf, was};
  GetUI()->CreateTextEntry(*this, IText(13.f, COLOR_BLACK, "Roboto-Regular", EAlign::Near), r, was.c_str());
}

std::string RigManagerView::perfNumber(int perf, int id) const {
  const std::vector<uint8_t>& meta = m_engine.Performances().at((size_t)perf).meta;
  const int v = PerfBank::MetaValue(meta, id);
  char s[24];
  snprintf(s, sizeof s, "%.1f", v / 64.0);
  return id == 16417 ? s : PerfBank::MetaValue(meta, id - 1) == 1 ? std::to_string(v + 1) : std::string();
}

int RigManagerView::gapAt(float y) const {
  return std::max(0, std::min({rowCount(), PerfBank::kCount, m_scroll + (int)std::lround((y - listRect().T) / kRowH)}));
}

// The button is let go: a press that stayed where it was is a click, anything else puts the dragged thing down here
void RigManagerView::OnMouseUp(float x, float y, const IMouseMod& mod) {
  m_dragKnob = -1;
  m_dragMorph = false;
  const Drag d = m_drag;
  m_drag = Drag();
  if (!d.kind) return;
  const bool copy = altKey(mod), inList = listRect().Contains(x, y);
  const Hit *card = hitAt(x, y, 19), *cell = hitAt(x, y, 7);
  const int perf = shownPerf();
  if (d.kind == 1) {   // a rig: onto a slot
    const int row = (int)(std::find(m_rows.begin(), m_rows.end(), d.path) - m_rows.begin());
    if (d.on && card) store(perf, card->value, d.path);
    else if (!d.on || (inList && m_scroll + (int)((y - listRect().T) / kRowH) == row)) load(row);
  } else if (d.kind == 2) {   // a performance: up or down the list
    int from = d.value, to = gapAt(y) - (gapAt(y) > from);
    if (!d.on || to == from) playPerformance(from);
    else if (inList) {
      if (copy) { from = m_engine.DuplicatePerformance(from); to = gapAt(y) - (gapAt(y) > from); }
      said(from >= 0 && (from == to || m_engine.MovePerformance(from, to)), std::string(copy ? "copied" : "moved") + " to position " + std::to_string(to + 1));
      m_perfPlaying = m_engine.LoadedPerformance();   // its index has changed, not what plays
      if (from >= 0) m_perf = to;
    }
  } else if (d.kind == 3 && perf >= 0) {   // a slot: onto another one, or into the list of rigs
    if (!d.on || (card && card->value == d.value)) {
      if (!m_engine.Performances().at((size_t)perf).slots[(size_t)d.value].rig.empty()) m_engine.SelectPerformance(perf, d.value);
      else m_note = "slot " + std::to_string(d.value + 1) + " is empty: right-click it to store the playing rig there, or drag a rig from the Rigs list onto it";
    } else if (card) said(m_engine.MoveSlot(perf, d.value, card->value, copy), "slot " + std::to_string(d.value + 1) + (copy ? " copied to slot " : " and slot ") + std::to_string(card->value + 1) + (copy ? "" : " changed places"));
    else if (m_tab == 0 && inList) exportSlot(perf, d.value);
  } else if (!d.on || (cell && (cell->value == d.value ||   // an effect: onto another slot of the chain
                                 m_engine.MoveEffect(ModuleOfButton((RackButton)d.value), ModuleOfButton((RackButton)cell->value), copy)))) {
    openCell(d.on ? cell->value : d.value);
  }
  refresh();
  SetDirty(false);
}

bool RigManagerView::store(int perf, int slot, const std::string& path) {
  std::string what;
  const bool ok = m_engine.StoreRigToSlot(perf, slot, &what, path);
  said(ok, "stored in " + what);
  if (ok) m_perf = perf;
  return ok;
}

void RigManagerView::exportSlot(int perf, int slot) {
  const std::string file = m_engine.ExportSlot(perf, slot);
  said(!file.empty(), "copied to your rigs: " + baseName(file));
  if (file.empty()) return;
  m_selRig = file;
  refresh();
  if (m_tab == 0 && selRow() >= 0) ensureVisible(selRow());
}

void RigManagerView::setTag(const std::string& path, int id, const std::string& text) {
  std::string err;
  m_note = m_engine.SetRigFileTag(path, id, text, err) ? "saved: " + baseName(path) : "not done: " + err;
}

// The first unused position (or `perf`, one of them) becomes a performance: its name is typed at the right. With a rig, that is
// stored in slot 1 at once and names it until then.
void RigManagerView::newPerformance(int perf, bool withRig, const std::string& path) {
  if (perf < 0) perf = m_engine.UnusedPerformance();
  if (perf < 0) { said(false, ""); return; }
  if (!withRig) m_note = "type the name of the new performance at the right";
  else if (!store(perf, 0, path)) return;
  m_perf = perf;
  refresh();
  if (m_tab == 1 && selRow() >= 0) ensureVisible(selRow());
  if (m_tab != 2) edit(2, 16384, m_perfName, "", perf);
}

// ---- context menus ------------------------------------------------------------------------------------------

void RigManagerView::clearMenu() {
  m_menu.Clear();
  m_menuActs.clear();
  m_menu.SetFunction([this](IPopupMenu* menu) {   // sub-menus take it over when they are added (so before they are filled)
    const IPopupMenu::Item* it = menu->GetChosenItem();
    if (!it || it->GetTag() < 0) return;
    const auto act = m_menuActs[(size_t)it->GetTag()];
    act();
    refresh();
    SetDirty(false);
  });
}

void RigManagerView::addItem(IPopupMenu& m, const std::string& text, int flags, std::function<void()> act) {
  m.AddItem(new IPopupMenu::Item(text.c_str(), flags, (int)m_menuActs.size()));
  m_menuActs.push_back(std::move(act));
}

void RigManagerView::showMenu() {
  float mx, my;
  GetUI()->GetMouseDownPoint(mx, my);
  GetUI()->CreatePopupMenu(*this, m_menu, mx, my);
}

static int enabled(bool can) { return can ? IPopupMenu::Item::kNoFlags : IPopupMenu::Item::kDisabled; }

void RigManagerView::contextMenu(float x, float y) {
  const IRECT lr = listRect();
  const int row = lr.Contains(x, y) ? m_scroll + (int)((y - lr.T) / kRowH) : rowCount();
  if (const Hit* h = hitAt(x, y, 7)) {
    openCell(h->value);   // what is chosen goes into the open module
    chooseEffect();
  } else if (const Hit* card = hitAt(x, y, 19)) slotMenu(card->value, card->r);
  else if (row < rowCount()) { if (m_tab == 1) perfMenu(row); else rigMenu(row); }
}

// Where to store a rig: the slots of the performance at the right, those of the others one level down, or a new performance
void RigManagerView::storeItems(IPopupMenu& m, const std::string& path) {
  const auto& lib = m_engine.Performances();
  auto slots = [&](IPopupMenu& to, int pi) {
    for (int k = 0; k < 5; ++k) {
      const PerfSlot& s = lib.at((size_t)pi).slots[(size_t)k];
      addItem(to, std::to_string(k + 1) + "  " + (s.rig.empty() ? "Empty" : s.name), 0, [=] { store(pi, k, path); });
    }
  };
  const int shown = shownPerf();
  if (shown >= 0) {
    addItem(m, perfTitle(lib, shown), enabled(false), nullptr);
    slots(m, shown);
    m.AddSeparator();
  }
  auto* others = new IPopupMenu();
  m.AddItem("Other Performance", others);
  for (int i = 0; i < (int)lib.size(); ++i) {
    if (lib.at((size_t)i).unused || i == shown) continue;
    auto* one = new IPopupMenu();
    others->AddItem(perfTitle(lib, i).c_str(), one);
    slots(*one, i);
  }
  addItem(m, "New Performance...", 0, [=] { newPerformance(-1, true, path); });
}

void RigManagerView::storeMenu() {
  if (!m_engine.CanStore() && !m_engine.CanStoreSlot()) return;
  clearMenu();
  storeItems(m_menu, "");
  showMenu();
}

void RigManagerView::rigMenu(int row) {
  const std::string path = m_selRig = m_rows[(size_t)row];   // shown at the right; what plays goes on playing
  const bool fav = m_engine.Info(path).favourite;
  const IRECT lr = listRect();
  const float top = lr.T + (float)(row - m_scroll) * kRowH;
  const IRECT cell(lr.L, top, lr.L + lr.W() * kCols[0].w, top + kRowH);
  clearMenu();
  auto* st = new IPopupMenu();
  m_menu.AddItem("Store in Performance", st);
  storeItems(*st, path);
  addItem(m_menu, "Rename...", 0, [=] { edit(1, 1, cell, path); });
  addItem(m_menu, "Favorite", fav ? IPopupMenu::Item::kChecked : 0, [=] { setTag(path, 5, fav ? "" : m_engine.Owner()); });
  addItem(m_menu, "Export...", 0, [=] { exportAs(m_engine.Info(path).name, "krig", [=](const std::string& to) { return m_engine.ExportRig(path, to); }); });
  addItem(m_menu, "Move to Trash", 0, [=] {
    said(m_engine.DeleteRig(nullptr, path), "moved to the Trash folder: " + baseName(path));
    m_selRig.clear();
  });
  showMenu();
}

void RigManagerView::perfMenu(int row) {
  const int pi = m_perf = m_perfRows[(size_t)row];
  const Performance& p = m_engine.Performances().at((size_t)pi);
  const bool used = !p.unused;
  clearMenu();
  addItem(m_menu, "New Performance...", 0, [=] { newPerformance(used ? -1 : pi); });
  addItem(m_menu, "Rename...", enabled(used), [=] { edit(2, 16384, m_perfName, "", pi); });
  addItem(m_menu, "Duplicate", enabled(used), [=] {
    const int to = m_engine.DuplicatePerformance(pi);
    said(to >= 0, "copied to position " + std::to_string(to + 1));
    if (to >= 0) { m_perf = to; refresh(); ensureVisible(selRow()); }
  });
  addItem(m_menu, "Export...", enabled(used), [=] { exportAs(m_engine.Performances().at((size_t)pi).name, "kperformance", [=](const std::string& to) { return m_engine.ExportPerformance(pi, to); }); });
  addItem(m_menu, "Initialize", enabled(used && p.bankId > 0), [=] { said(m_engine.InitPerformance(pi), "position " + std::to_string(pi + 1) + " is empty again"); });
  showMenu();
}

void RigManagerView::slotMenu(int k, const IRECT& card) {
  const int pi = shownPerf();
  if (pi < 0) return;
  const bool full = !m_engine.Performances().at((size_t)pi).slots[(size_t)k].rig.empty();
  clearMenu();
  addItem(m_menu, "Store the Playing Rig Here", enabled(m_engine.CanStore() || m_engine.CanStoreSlot()), [=] { store(pi, k, ""); });
  addItem(m_menu, "Rename...", enabled(full), [=] { edit(2, 16385 + k, IRECT(card.L + 30, card.T, card.R - 30, card.T + kCardHeadH), "", pi); });
  addItem(m_menu, "Copy to Your Rigs", enabled(full), [=] { exportSlot(pi, k); });
  addItem(m_menu, "Clear", enabled(full), [=] { said(m_engine.ClearSlot(pi, k), "slot " + std::to_string(k + 1) + " is empty"); });
  m_menu.AddSeparator();
  for (int d = 0; d < 2; ++d) {   // what loading the slot sends (the page MIDI Settings behind PERFORM's key Edit)
    const int id = 16450 + 32 * k + 4 * d;
    const std::string now = perfNumber(pi, id);
    addItem(m_menu, std::string("Program Change to MIDI Device ") + "AB"[d] + (now.empty() ? "..." : ": " + now + "..."), enabled(full), [=] {
      m_note = "type the program number (1-128) that loading the slot sends, or nothing";
      edit(2, id, IRECT(card.L + 30, card.T, card.R - 30, card.T + kCardHeadH), "", pi);
    });
  }
  showMenu();
}

void RigManagerView::chooseKey(int id) {
  const int pi = shownPerf(), now = PerfBank::MetaValue(m_engine.Performances().at((size_t)pi).meta, id);
  clearMenu();
  for (int i = 0; i <= (id == 16432 ? 12 : 2); ++i) {
    const std::string s = m_engine.Firmware().formatValue(id == 16432 ? "Performance/Key" : "Performance/Mode", i);
    addItem(m_menu, s.empty() ? "-" : s, i == now ? IPopupMenu::Item::kChecked : 0, [=] { said(m_engine.SetPerformanceValues(pi, {{id, i}}), "saved"); });
  }
  showMenu();
}

void RigManagerView::choosePerformance() {
  const auto& lib = m_engine.Performances();
  const int shown = shownPerf();
  clearMenu();
  addItem(m_menu, "New Performance...", 0, [=] { newPerformance(-1); });
  m_menu.AddSeparator();
  for (int i = 0; i < (int)lib.size(); ++i)
    if (!lib.at((size_t)i).unused) addItem(m_menu, perfTitle(lib, i), i == shown ? IPopupMenu::Item::kChecked : 0, [=] { m_perf = i; });
  showMenu();
}

void RigManagerView::importPerformance() {
  WDL_String file, dir;
  GetUI()->PromptForFile(file, dir, EFileAction::Open, "kipf kperformance");
  if (file.GetLength() == 0) return;   // cancelled
  std::string err;
  const int id = m_engine.ImportPerformanceFile(file.Get(), err);
  m_note = err;
  m_tab = 1;
  m_search.clear();
  refresh();
  if (id) {   // show it and PLAY it: the row of that bank position (the list is in the bank's order, so find it by id)
    // Until 2026-12-13 this only highlighted the row, so the panel stayed on whatever performance it showed before
    // ("New Performance"); the imported one was never entered.
    const auto& lib = m_engine.Performances();
    for (int r = 0; r < rowCount(); ++r)
      if (lib.at((size_t)m_perfRows[(size_t)r]).bankId == id) {
        m_note = "performance imported as position " + std::to_string(m_perfRows[(size_t)r] + 1);
        load(r);
        break;
      }
  }
  SetDirty(false);
}

void RigManagerView::exportAs(const std::string& name, const char* ext, const std::function<bool(const std::string&)>& write) {
  std::string file = name + "." + ext;
  for (char& c : file) if (std::strchr("\\/:*?\"<>|", c)) c = '-';
  WDL_String to(file.c_str()), dir;
  GetUI()->PromptForFile(to, dir, EFileAction::Save, ext);
  if (to.GetLength()) said(write(to.Get()), "exported: " + baseName(to.Get()));
}

void RigManagerView::importRig() {
  WDL_String file, dir;
  GetUI()->PromptForFile(file, dir, EFileAction::Open, "kipr krig");
  if (file.GetLength() == 0) return;   // cancelled
  const auto r = m_engine.ImportRigFolder(file.Get());
  m_tab = 0;
  m_selRig.clear();
  m_search.clear();
  playImported(r, file.Get(), "imported: ");
  const auto it = std::find(m_rows.begin(), m_rows.end(), r.last);   // its row, unless the filter hides it
  if (it != m_rows.end()) load((int)(it - m_rows.begin()));
}

// One rig that was brought in (Import Rig..., Rig Exchange): the status line says so, and it plays
void RigManagerView::playImported(const RackEngine::ImportResult& r, const std::string& file, const char* done) {
  if (r.last.empty()) m_note = m_engine.BrowseFolder().empty() ? r.error : "not a rig: " + baseName(file);
  else {
    m_note = (r.imported ? done : "already in your rig folder: ") + baseName(r.last);
    m_engine.SelectRig(r.last);
  }
  refresh();
  SetDirty(false);
}

void RigManagerView::importFolder() {
  WDL_String dir;
  GetUI()->PromptForDirectory(dir);
  if (dir.GetLength() == 0) return;   // cancelled
  const auto r = m_engine.ImportRigFolder(dir.Get());
  if (!r.error.empty()) m_note = r.error;
  else {
    m_note = std::to_string(r.imported) + " imported";
    if (r.skipped) m_note += ", " + std::to_string(r.skipped) + " already there";
    if (r.failed) m_note += ", " + std::to_string(r.failed) + " not readable";
  }
  refresh();
  SetDirty(false);
}

void RigManagerView::setMorphFrom(float x) {
  m_engine.SetMorphPosition((int)std::lround(16383.0 * std::max(0.f, std::min(1.f, (x - m_morphBar.L) / m_morphBar.W()))));
}

void RigManagerView::chooseMore() {
  clearMenu();
  static const std::pair<const char*, RackButton> kItems[] = {{"Copy", RackButton::Copy}, {"Paste", RackButton::Paste}, {"Undo", RackButton::Undo}, {"Redo", RackButton::Redo}};
  for (const auto& i : kItems) addItem(m_menu, i.first, 0, [=] { m_engine.HandleButton(i.second); });
  if (m_engine.CanStorePreset()) {
    m_menu.AddSeparator();
    addItem(m_menu, "Store as Preset...", 0, [=] {
      m_note = "type a name for the preset (none: nothing is stored)";
      edit(3, 0, m_modName);
    });
  }
  std::vector<PanelModel::ModuleControl> ks, sw;
  m_engine.Model().ModuleControls(ks, sw);
  const bool amp = m_engine.Model().OpenModule() == Module::Amp;
  if (amp || std::any_of(ks.begin(), ks.end(), [](const auto& c) { return c.nrpn == 1547; })) {   // a cabinet's Reso. Freq.
    m_menu.AddSeparator();
    for (const char* what : amp ? std::vector<const char*>{"Restore Gain", "Restore Model", "Restore EQ", "Burn"} : std::vector<const char*>{"Restore Reso."})
      addItem(m_menu, what, 0, [=] { m_engine.RestoreProfile(what); });
  }
  showMenu();
}

// A choice out of many (the amp model): its list as a menu. False: a switch, or a short list, which a click steps through
bool RigManagerView::chooseEntry(int idx) {
  std::vector<PanelModel::ModuleControl> ks, sw;
  m_engine.Model().ModuleControls(ks, sw);
  const auto c = std::find_if(sw.begin(), sw.end(), [&](const auto& s) { return s.index == idx; });
  if (c == sw.end() || c->value.empty()) return false;
  const FirmwareUi& fw = m_engine.Firmware();
  const ParamFormat* f = fw.paramFormat(fw.pathFor(c->nrpn));
  const auto* list = f ? fw.listEntries(f->list) : nullptr;
  if (!list || list->size() < 6) return false;
  clearMenu();
  for (const auto& e : *list) addItem(m_menu, e.second.c_str(), e.second == c->value ? IPopupMenu::Item::kChecked : 0, [this, n = c->nrpn, v = e.first] { m_engine.Model().SetValue(n, v); });
  showMenu();
  return true;
}

// With altKey() a soft knob edits that parameter's Morph value instead of its own; `remove`: it is not morphed any more
bool RigManagerView::morphEdit(int idx, double d01, bool remove) {
  std::vector<PanelModel::ModuleControl> ks, sw;
  m_engine.Model().ModuleControls(ks, sw);
  const auto k = std::find_if(ks.begin(), ks.end(), [&](const auto& c) { return c.index == idx; });
  if (k == ks.end()) return false;
  if (remove) m_engine.Model().SetValue(kMorphId + k->nrpn, -1);
  else if (!m_engine.EditMorphTarget(k->nrpn, d01)) m_note = k->label + " cannot be morphed (as on the device)";
  return true;
}

void RigManagerView::OnMouseDrag(float x, float y, float, float dY, const IMouseMod& mod) {
  if (m_drag.kind) {
    m_drag.on = m_drag.on || (!m_drag.label.empty() && std::hypot(x - m_drag.x0, y - m_drag.y0) > 5.f);
    m_drag.x = x;
    m_drag.y = y;
    if (m_drag.on && m_drag.kind == 2)   // past the first / last row shown: scroll on
      m_scroll = std::max(0, std::min(m_scroll + (y > listRect().B) - (y < listRect().T), rowCount() - visibleRows()));
    SetDirty(false);
    return;
  }
  if (m_dragMorph) { setMorphFrom(x); SetDirty(false); return; }
  if (m_dragKnob < 0 || dY == 0.f) return;
  m_knobClick = -1;   // turned: the next press is not the second of a double-click (as on the rack)
  const double d = -dY / (mod.S ? 1500.0 : 150.0);   // 150 px = the whole range; Shift = fine
  if (altKey(mod) && morphEdit(m_dragKnob, d)) { SetDirty(false); return; }
  onPage(m_dragKnob, [&](int k) { m_engine.HandleKnob((RackKnob)((int)RackKnob::Soft1 + k), d); });
  SetDirty(false);
}

void RigManagerView::OnMouseWheel(float x, float y, const IMouseMod& mod, float d) {
  for (const auto& h : m_hits)
    if (h.kind == 12 && h.r.Contains(x, y)) {
      const double turn = d * (mod.S ? 0.002 : 0.02);
      if (altKey(mod) && morphEdit(h.value, turn)) { SetDirty(false); return; }
      onPage(h.value, [&](int k) { m_engine.HandleKnob((RackKnob)((int)RackKnob::Soft1 + k), turn); });
      SetDirty(false);
      return;
    }
  if (chainRect().Contains(x, y)) { m_modScroll -= m_wheel.take(d); SetDirty(false); return; }   // clamped when drawn
  m_scroll = std::max(0, std::min(m_scroll - m_wheel.take(d * 3), std::max(0, rowCount() - visibleRows())));
  SetDirty(false);
}

bool RigManagerView::OnKeyDown(float x, float y, const IKeyPress& key) {
  if (IsHidden()) return false;
  if (key.VK == kVK_ESCAPE) { Hide(true); if (m_onClose) m_onClose(); return true; }
  if (key.VK == kVK_DOWN && rowCount() > 0) { load(std::min(rowCount() - 1, selRow() + 1)); return true; }
  if (key.VK == kVK_UP && rowCount() > 0) { load(std::max(0, selRow() - 1)); return true; }
  return false;
}

void RigManagerView::OnTextEntryCompletion(const char* str, int valIdx) {
  const std::string text = str ? str : "";
  const auto e = m_edit;
  m_edit = {};
  if (e.kind == 0) {
    m_search = text;
    m_scroll = 0;
  } else if (!IsRigText(text)) {
    m_note = std::string("not stored: ") + kRigTextOnly;
  } else if (text != e.was && !(text.empty() && (e.id == 1 || (e.id >= 16384 && e.id < 16390)))) {   // written at once; a name is never empty
    if (e.kind == 1) setTag(e.path, e.id, text);
    else if (e.kind == 3) said(m_engine.StorePreset(text), "preset stored: " + text);
    else if (e.id == 16417) said(m_engine.SetPerformanceValues(e.perf, {{e.id, std::max(20 * 64, std::min(16383, (int)std::lround(std::atof(text.c_str()) * 64)))}}), "saved");
    else if (e.id > 16417) {   // a slot's program change
      const int n = std::max(0, std::min(128, std::atoi(text.c_str()))), device = (e.id - 16450) % 32 / 4;
      const std::string ab(1, "AB"[device]);
      said(m_engine.SetPerformanceValues(e.perf, {{e.id - 2, device + 1}, {e.id - 1, n > 0}, {e.id, std::max(0, n - 1)}}),
           n == 0 ? "sends nothing to device " + ab : "sends program " + std::to_string(n) + " to device " + ab +
               (m_engine.MidiOutOn(device) ? "" : " -- when \"Send to " + ab + "\" is on (SYSTEM on the front panel, page Perform Mode: MIDI)"));
    }
    else said(m_engine.SetPerformanceString(e.perf, e.id, text), "saved: " + text);
  }
  refresh();
  SetDirty(false);
}

// What the open module can be instead: right-click on its block, or the list icon of its page. An effect: category > effect > its
// presets (owner, 2026-12-24), its default settings first; what leaves no choice has no level of its own ("-empty-", an effect
// without presets). AMP and CABINET: presets, or those of the rigs in the folder -- they replace only that half of the rig --, or
// both together (the device's stack presets; there is no STACK block here). INPUT and OUTPUT: their presets.
void RigManagerView::chooseEffect() {
  using Item = IPopupMenu::Item;
  const PanelModel& pm = m_engine.Model();
  const auto all = std::make_shared<const std::vector<RackEngine::Preset>>(m_engine.Presets());
  auto add = [&](IPopupMenu& m, size_t i, const std::string& name, bool tick) {
    addItem(m, name, tick ? Item::kChecked : 0, [=] { said(m_engine.LoadPreset((*all)[i]), ""); });
  };
  auto presets = [&](IPopupMenu& m, size_t i) {   // from there to the next effect: the user's own, a line, the firmware's
    for (const size_t first = i; i < all->size() && !(*all)[i].isDefault(); ++i) {
      if (i > first && (*all)[i].file.empty() && !(*all)[i - 1].file.empty()) m.AddSeparator();
      add(m, i, (*all)[i].name, (*all)[i].loaded);
    }
  };
  SetDirty(false);
  clearMenu();
  if (pm.RigPart()) {   // the fixed effects: they are all there, to be switched on and off
    std::vector<PanelModel::ModuleControl> knobs, switches;
    pm.ModuleControls(knobs, switches);
    for (const auto& s : switches)
      addItem(m_menu, s.label, s.on ? Item::kChecked : 0, [this, k = s.index] { onPage(k, [&](int i) { m_engine.HandleButton((RackButton)((int)RackButton::Soft1 + i)); }); });
  } else if (pm.StompTypeNrpn() < 0) {
    const Module open = pm.OpenModule();
    if (open == Module::Amp || open == Module::Cab) {
      const auto stacks = std::make_shared<const std::vector<RackEngine::Preset>>(m_engine.Presets(Module::Stack));
      auto *own = new IPopupMenu(), *others = new IPopupMenu(), *both = new IPopupMenu();
      m_menu.AddItem("Presets", own);
      m_menu.AddItem("From Rigs", others);
      m_menu.AddItem("Amp + Cabinet", both);
      presets(*own, 0);
      for (const auto& r : m_engine.ProfileChoices(open == Module::Cab)) addItem(*others, r.first, 0, [=] { said(m_engine.SwapProfile(r.second, open), ""); });
      for (size_t i = 0; i < stacks->size(); ++i)
        addItem(*both, (*stacks)[i].name, (*stacks)[i].loaded ? Item::kChecked : 0, [=] { said(m_engine.LoadPreset((*stacks)[i], Module::Stack), ""); });
    } else if (open != Module::Input && open != Module::Output) return;   // Rig
    else if (all->empty()) addItem(m_menu, "No presets yet", Item::kDisabled, [] {});
    else presets(m_menu, 0);
  } else {
    const int cur = pm.Value(pm.StompTypeNrpn(), 0);
    std::vector<std::string> cats;                       // in the order the firmware's list reaches them
    std::map<std::string, std::vector<size_t>> effects;  // their headings in `all`
    for (size_t i = 0; i < all->size(); ++i) {
      if (!(*all)[i].isDefault()) continue;
      std::string c = m_engine.Firmware().typeFamily((*all)[i].type);
      if (c.empty()) c = "-empty-";
      if (!effects.count(c)) cats.push_back(c);
      effects[c].push_back(i);
    }
    for (const auto& c : cats) {
      IPopupMenu* to = &m_menu;
      if (effects[c].size() > 1) m_menu.AddItem(c.c_str(), to = new IPopupMenu());   // owned by its item
      for (size_t i : effects[c]) {
        const RackEngine::Preset& fx = (*all)[i];
        const std::string name = fx.type == 0 ? c : fx.name;
        if (i + 1 == all->size() || (*all)[i + 1].isDefault()) { add(*to, i, name, fx.type == cur); continue; }
        auto* sub = new IPopupMenu();
        to->AddItem(name.c_str(), sub)->SetChecked(fx.type == cur);
        add(*sub, i, "Default", false);
        sub->AddSeparator();
        presets(*sub, i + 1);
      }
    }
  }
  showMenu();
}

}  // namespace kernamp
