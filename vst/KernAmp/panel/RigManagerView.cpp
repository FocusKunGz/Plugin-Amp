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
#include <cstdlib>
#include <map>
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
const Col kCols[] = {{"Name", 0.31f, 0}, {"Date", 0.17f, 2}, {"Author", 0.16f, 1}, {"Gain", 0.11f, 4}, {"Favorite", 0.07f, -1}, {"Amp Name", 0.18f, 3}};

const float kPerfW[5] = {0.07f, 0.31f, 0.21f, 0.17f, 0.24f};   // Performances tab: #, name, date, author, comment
constexpr float kCardH = 82, kCardHeadH = 24;                    // a slot card of the right column, and its title row

// the module a chain button opens (the cell is "already open" when the model shows it, so a click does not close it again)
Module ModuleOfButton(RackButton b) {
  switch (b) {
    case RackButton::Rig: return Module::Rig;
    case RackButton::Input: return Module::Input;
    case RackButton::StompA: return Module::StompA;
    case RackButton::StompB: return Module::StompB;
    case RackButton::StompC: return Module::StompC;
    case RackButton::StompD: return Module::StompD;
    case RackButton::Amp: return Module::Amp;
    case RackButton::Cab: return Module::Cab;
    case RackButton::X: return Module::X;
    case RackButton::Mod: return Module::Mod;
    case RackButton::Delay: return Module::Delay;
    case RackButton::Reverb: return Module::Reverb;
    case RackButton::Output: return Module::Output;
    default: return Module::Count;
  }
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

void RigManagerView::Open() {
  refreshRigs();    // both lists, so the sidebar counts are right whichever tab is showing
  refreshPerfs();
  refresh();
  const auto it = std::find(m_rows.begin(), m_rows.end(), m_engine.Settings().rigPath);
  m_sel = m_tab == 1 ? -1 : it == m_rows.end() ? -1 : (int)(it - m_rows.begin());
  if (m_sel >= 0) ensureVisible(m_sel);
  Hide(false);
  SetDirty(false);
}

void RigManagerView::refreshPerfs() {   // every performance that has a name or a rig in a slot (the bank has 125 positions, most empty)
  m_perfRows.clear();
  const auto& lib = m_engine.Performances();
  const std::string q = lower(m_search);
  m_nPerfs = 0;
  for (size_t i = 0; i < lib.size(); ++i) {
    const Performance& p = lib.at(i);
    std::string hay = lower(p.name + " " + p.author + " " + p.comment);
    bool any = false;
    for (const auto& sl : p.slots) { any = any || !sl.rig.empty(); hay += " " + lower(sl.name); }
    if (!any && p.name.empty()) continue;
    ++m_nPerfs;
    if (!q.empty() && hay.find(q) == std::string::npos) continue;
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
  if (m_tab == 1) refreshPerfs(); else refreshRigs();
  m_scroll = std::max(0, std::min(m_scroll, rowCount() - visibleRows()));
  if (m_sel >= rowCount()) m_sel = rowCount() - 1;
  showExchange();
}

void RigManagerView::Hide(bool hide) {
  IControl::Hide(hide);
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

void RigManagerView::loadPerformance(int row, int slot) {
  if (row < 0 || row >= (int)m_perfRows.size()) return;
  m_sel = row;
  ensureVisible(row);
  m_engine.SelectPerformance(m_perfRows[(size_t)row], slot);   // PERFORM mode, first slot unless told (the panel's left / right keys change slot)
  SetDirty(false);
}

void RigManagerView::load(int row) {
  if (m_tab == 1) { loadPerformance(row); return; }
  if (row < 0 || row >= (int)m_rows.size()) return;
  m_sel = row;
  ensureVisible(row);
  m_engine.SelectRig(m_rows[(size_t)row]);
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
  if (const auto* l = fw.listEntries("FilterList"))   // the firmware's filter list, those this browser can evaluate
    for (const auto& e : *l) {
      if (!RackEngine::FilterSupported(e.first)) continue;
      row(2, 30, e.second, -1, m_tab == 0 && m_engine.RigFilter() == e.first, false, 0, e.first);
    }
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

int RigManagerView::shownPerf() {
  const int n = (int)m_engine.Performances().size();
  const int pi = m_engine.Mode() == 3 ? m_engine.PerformanceIndex()
                 : m_sel >= 0 && m_sel < (int)m_perfRows.size() ? m_perfRows[(size_t)m_sel] : -1;
  return pi < n ? pi : -1;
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
  auto kv = [&](const char* k, const std::string& v) {
    g.DrawText(IText(12.f, kDim, "Roboto-Regular", EAlign::Near, EVAlign::Middle), k, IRECT(dr.L + 12, y, dr.L + 112, y + 22));
    g.DrawText(IText(12.f, kText, "Roboto-Regular", EAlign::Near, EVAlign::Middle), clip(v, dr.W() - 130, 12).c_str(),
               IRECT(dr.L + 118, y, dr.R - 12, y + 22));
    y += 22;
  };
  if (m_tab == 1) {   // a performance: its settings, then one card per slot (Rig Manager's Performance Settings)
    section("Performance Settings");
    const int pi = shownPerf();
    if (pi < 0) { kv("", "Select a performance"); return; }
    const Performance& p = m_engine.Performances().at((size_t)pi);
    kv("Name", p.name.empty() ? std::string("(unnamed)") : p.name);
    kv("Author", p.author);
    g.DrawText(IText(12.f, kDim, "Roboto-Regular", EAlign::Near, EVAlign::Middle), "Tempo", IRECT(dr.L + 12, y, dr.L + 112, y + 22));
    g.DrawRect(kDim, IRECT(dr.L + 118, y + 4, dr.L + 132, y + 18));
    if (p.tempoOn) g.FillRect(kText, IRECT(dr.L + 121, y + 7, dr.L + 129, y + 15));
    if (p.tempo > 0) {
      char bpm[24];
      snprintf(bpm, sizeof bpm, "%.1f bpm", p.tempo / 64.0);
      g.DrawText(IText(12.f, kText, "Roboto-Regular", EAlign::Near, EVAlign::Middle), bpm, IRECT(dr.L + 140, y, dr.R - 12, y + 22));
    }
    y += 22;
    kv("Comment", p.comment);
    y += 4;
    for (int k = 0; k < 5; ++k) {
      const PerfSlot& s = p.slots[(size_t)k];
      const bool playing = m_engine.Mode() == 3 && m_engine.PerformanceIndex() == pi && m_engine.SlotIndex() == k;
      const IRECT card(dr.L + 6, y, dr.R - 6, y + kCardH), head(card.L, card.T, card.R, card.T + kCardHeadH);
      g.FillRect(kRowA, card);
      g.FillRect(playing ? kCur : kTitle, head);
      g.DrawText(IText(13.f, kText, "Roboto-Regular", EAlign::Near, EVAlign::Middle), std::to_string(k + 1).c_str(), head.GetHPadded(-10.f));
      g.DrawText(IText(13.f, kText, "Roboto-Regular", EAlign::Center, EVAlign::Middle), clip(s.name, head.W() - 70, 13).c_str(), head);
      if (k > 0) {   // the slot's on / off switch (slot 1 has none, as in Rig Manager)
        const IColor pc = p.slotOn[(size_t)k] ? IColor(255, 235, 235, 238) : IColor(255, 110, 110, 116);
        const float px = head.R - 16, py = head.MH();
        g.DrawArc(pc, px, py, 6.f, 40.f, 320.f, nullptr, 1.6f);
        g.DrawLine(pc, px, py - 8, px, py - 1, nullptr, 1.6f);
      }
      const RackEngine::RigInfo r = s.rig.empty() ? RackEngine::RigInfo() : m_engine.InfoOf(s.rig);
      const std::pair<const char*, std::string> lines[] = {{"Rig Name", s.rig.empty() ? std::string("(empty)") : r.name},
                                                           {"Amp", r.ampTag}, {"Cabinet", r.cabTag}};
      float ly = head.B + 2;
      for (const auto& l : lines) {
        g.DrawText(IText(12.f, kDim, "Roboto-Regular", EAlign::Far, EVAlign::Middle), l.first, IRECT(card.L + 4, ly, card.L + 72, ly + 18));
        g.DrawText(IText(12.f, kText, "Roboto-Regular", EAlign::Near, EVAlign::Middle), clip(l.second, card.W() - 90, 12).c_str(),
                   IRECT(card.L + 84, ly, card.R - 4, ly + 18));
        ly += 18;
      }
      m_hits.push_back({card, 19, k});
      y = card.B + 6;
    }
    return;
  }
  const std::string path = m_sel >= 0 && m_sel < (int)m_rows.size() ? m_rows[(size_t)m_sel] : m_engine.Settings().rigPath;
  section("Rig");
  if (path.empty()) { kv("", "No rig"); return; }
  const auto& r = m_engine.Info(path);
  kv("Name", r.name);
  kv("Author", r.author);
  kv("Instrument", r.category == 2 ? "Bass" : r.category == 3 ? "Acoustic" : "Guitar");
  kv("Date", r.date);
  g.DrawText(IText(12.f, kDim, "Roboto-Regular", EAlign::Near, EVAlign::Middle), "Favorite", IRECT(dr.L + 12, y, dr.L + 112, y + 22));
  g.DrawRect(kDim, IRECT(dr.L + 118, y + 4, dr.L + 132, y + 18));
  if (r.favourite) g.FillRect(kText, IRECT(dr.L + 121, y + 7, dr.L + 129, y + 15));
  y += 22;
  kv("File", baseName(path));
  y += 6;
  section("Amp");
  kv("Name", r.amp == "/" ? std::string() : r.amp);
  kv("Gain", r.gain >= 0 ? fw.formatValue("Stack/Amp/Gain", r.gain) : std::string());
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
  struct Cell { std::string glyph, label; Module mod; int chain; RackButton btn; };   // chain: index into LcdState::chain*, -1 = fixed
  const Cell cells[] = {{"RIG", "Rig", Module::Rig, -1, RackButton::Rig},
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
  const float cw = cr.W() / 13.f;
  for (int i = 0; i < 13; ++i) {
    const Cell& c = cells[i];
    const float cx = cr.L + cw * (float)i + cw * 0.5f;
    const IRECT box(cx - 30, cr.T + 10, cx + 30, cr.T + 54);
    const bool open = c.chain >= 0;
    const bool empty = open && L.chainEmpty[(size_t)c.chain];
    const bool cab = c.mod == Module::Cab;
    const bool on = open ? L.chainOn[(size_t)c.chain] : cab ? L.cabOn : true;
    const bool amp = c.chain == 4;
    const uint32_t rgb = st.moduleLed[(size_t)c.mod].rgb;
    IColor col = kDim;
    if (open && !empty && on && rgb > 1) col = IColor(255, (rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
    else if ((amp || cab) && on) col = kText;
    g.FillRoundRect(amp ? IColor(255, 78, 78, 82) : IColor(255, 66, 66, 68), box, 5.f);
    if (c.mod == openMod) g.DrawRoundRect(kAccent, box.GetPadded(2.f), 6.f, nullptr, 1.5f);
    std::string glyph = c.glyph;
    if (open) glyph = empty ? std::string("-") : L.chainTag[(size_t)c.chain];
    else if (cab && !L.cabName.empty()) glyph = L.cabName;
    g.DrawText(IText(14.f, col, "Roboto-Regular", EAlign::Center, EVAlign::Middle), clip(glyph, 58, 14).c_str(), box);
    if (open && !empty && !on) g.DrawLine(kDim, box.L + 6, box.B - 6, box.R - 6, box.T + 6, nullptr, 1.2f);
    std::string label = c.label;
    if (open && !empty && !L.chainName[(size_t)c.chain].empty() && !amp) label = L.chainName[(size_t)c.chain];
    g.DrawText(IText(12.f, empty ? kDim : col, "Roboto-Regular", EAlign::Center, EVAlign::Middle), clip(label, cw - 6, 12).c_str(),
               IRECT(cx - cw / 2, cr.T + 56, cx + cw / 2, cr.T + 76));
    if (open && !empty && !amp) {   // power button in the corner: on / off without opening the page first (owner, 2026-12-18)
      const float px = box.R - 9, py = box.T + 9;
      g.FillCircle(on ? IColor(255, 84, 220, 150) : IColor(255, 40, 40, 42), px, py, 6.f);
      g.DrawCircle(IColor(255, 120, 120, 126), px, py, 6.f, nullptr, 1.f);
      m_hits.push_back({IRECT(px - 8, py - 8, px + 8, py + 8), 13, (int)c.btn});
    }
    m_hits.push_back({IRECT(cx - cw / 2, cr.T, cx + cw / 2, cr.T + kCellsH), 7, (int)c.btn});
  }

  // the open module as one page: header (title, on / off, switches), then every knob in up to two rows (owner, 2026-12-18)
  const IRECT kr(cr.L, cr.T + kCellsH, cr.R, cr.B);
  g.DrawLine(kLine, kr.L, kr.T, kr.R, kr.T, nullptr, 1.f);
  if (openMod == Module::Count || L.home) {
    g.DrawText(IText(12.f, kDim, "Roboto-Regular", EAlign::Center, EVAlign::Middle), "click an effect in the chain to edit its knobs, right-click to change the effect", kr);
    return;
  }
  // like the real Rig Manager's module editor: list icon + green effect name at the left, the morph bar in the middle, power /
  // lock / more at the right, a dark track behind each row of knobs, label above / value (green) below each knob, switches as lit
  // buttons in the same grid, a scroll bar at the far right, red / blue morph dots on the knobs the rig morphs.
  const IColor led(255, 84, 220, 150);
  const IColor red(255, 214, 72, 60), blue(255, 60, 140, 214);
  for (int k = 0; k < 3; ++k) g.FillRoundRect(led, IRECT(kr.L + 14, kr.T + 9 + 5.f * k, kr.L + 30, kr.T + 12 + 5.f * k), 1.f);
  if (m_engine.Model().OpenModule() == Module::Amp || m_engine.Model().OpenModule() == Module::Cab)   // the list: pick another rig's amp / cabinet
    m_hits.push_back({IRECT(kr.L + 8, kr.T + 2, kr.L + 36, kr.T + 28), 18, 0});
  g.DrawText(IText(14.f, led, "Roboto-Regular", EAlign::Near, EVAlign::Middle),
             clip(L.slotName.empty() ? L.title : L.slotName + ": " + L.title, 270, 14).c_str(), IRECT(kr.L + 40, kr.T + 4, kr.L + 320, kr.T + 26));
  {  // morph bar: rig sound (red) .. morph sound (blue); drag to move the position
    m_morphBar = IRECT(kr.MW() - 220, kr.T + 5, kr.MW() + 220, kr.T + 25);
    g.FillRoundRect(IColor(255, 30, 30, 32), m_morphBar.GetPadded(3.f), 4.f);
    const IRECT half = m_morphBar;
    g.FillRect(IColor(255, 150, 60, 52), IRECT(half.L, half.T, half.MW(), half.B));
    g.FillRect(IColor(255, 46, 92, 130), IRECT(half.MW(), half.T, half.R, half.B));
    const float tx = m_morphBar.L + m_morphBar.W() * (float)m_engine.MorphPosition() / 16383.f;
    g.FillRoundRect(IColor(255, 70, 70, 74), IRECT(tx - 6, m_morphBar.T - 4, tx + 6, m_morphBar.B + 4), 2.f);
    g.DrawRoundRect(IColor(255, 170, 170, 176), IRECT(tx - 6, m_morphBar.T - 4, tx + 6, m_morphBar.B + 4), 2.f, nullptr, 1.f);
    g.DrawText(IText(11.f, kDim, "Roboto-Regular", EAlign::Near, EVAlign::Middle), "Morph", IRECT(m_morphBar.L + 6, m_morphBar.T, m_morphBar.L + 60, m_morphBar.B));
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
  const size_t total = knobs.size() + switches.size();
  constexpr int perRow = 10;
  const int rows = ((int)total + perRow - 1) / perRow, vis = 2;
  if (m_modScrollMod != openMod) { m_modScrollMod = openMod; m_modScroll = 0; }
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
    const size_t n = std::min((size_t)perRow, total - (size_t)row * (size_t)perRow);
    if (n < 2) continue;
    const float cy = kr.T + 30.f + (float)(row - m_modScroll) * kKnobRowH + 38.f;
    g.FillRect(IColor(255, 44, 44, 46), IRECT(kr.L + kPad + kw * 0.5f, cy - 12, kr.L + kPad + kw * ((float)n - 0.5f), cy + 12));
  }
  const auto mt = m_engine.Model().MorphTargets();
  for (size_t j = (size_t)m_modScroll * perRow; j < std::min(total, (size_t)(m_modScroll + vis) * perRow); ++j) {
    const bool isKnob = j < knobs.size();
    const float cx = kr.L + kPad + kw * ((float)(j % (size_t)perRow) + 0.5f);
    const float top = kr.T + 30.f + (float)((int)(j / (size_t)perRow) - m_modScroll) * kKnobRowH, cy = top + 38.f;
    const std::string& label = isKnob ? knobs[j].label : switches[j - knobs.size()].label;
    g.DrawText(lab, clip(label, kw - 6, 12).c_str(), IRECT(cx - kw / 2, top, cx + kw / 2, top + 16));
    std::string val;
    if (isKnob) {
      drawKnob(g, cx, cy, 18.f, knobs[j].v01, led);
      auto it = mt.find(knobs[j].nrpn);
      if (it != mt.end()) {   // red dot = the rig's value, blue dot = its morph value, a blue arc between
        const double a = m_engine.Model().Norm01(knobs[j].nrpn, m_engine.Model().Value(knobs[j].nrpn, it->second)), b = m_engine.Model().Norm01(knobs[j].nrpn, it->second);
        if (std::fabs(a - b) > 0.004) {
          const float rr = 24.f, k = 3.14159265f / 180.f;
          const float aa = -135.f + 270.f * (float)a, ab = -135.f + 270.f * (float)b;
          g.DrawArc(blue, cx, cy, rr, std::min(aa, ab), std::max(aa, ab), nullptr, 2.f);
          g.FillCircle(red, cx + rr * std::sin(aa * k), cy - rr * std::cos(aa * k), 3.f);
          g.FillCircle(blue, cx + rr * std::sin(ab * k), cy - rr * std::cos(ab * k), 3.f);
        }
      }
      val = knobs[j].value;
      m_hits.push_back({IRECT(cx - 26, cy - 26, cx + 26, cy + 26), 12, (int)j});
    } else {
      const PanelModel::ModuleControl& s = switches[j - knobs.size()];
      const bool on = s.on;
      g.FillCircle(IColor(255, 20, 20, 22), cx, cy, 13.f);
      g.DrawCircle(IColor(255, 96, 96, 102), cx, cy, 13.f, nullptr, 1.2f);
      g.FillCircle(on ? IColor(255, 210, 255, 236) : IColor(255, 50, 50, 54), cx, cy, 7.f);
      if (on) g.DrawCircle(led, cx, cy, 10.f, nullptr, 1.5f);
      val = !s.value.empty() ? s.value : on ? "On" : "Off";
      m_hits.push_back({IRECT(cx - 20, cy - 20, cx + 20, cy + 20), 11, (int)(j - knobs.size())});
    }
    g.DrawText(IText(12.f, led, "Roboto-Regular", EAlign::Center, EVAlign::Middle), clip(val, kw - 6, 12).c_str(),
               IRECT(cx - kw / 2, top + 62, cx + kw / 2, top + 77));
  }
}

void RigManagerView::Draw(IGraphics& g) {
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
    std::string info = std::to_string(rowCount()) + (m_tab == 1 ? " performances" : " rigs");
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
        : m_tab == 1 ? std::string("Click a performance or a slot to play it. Double-click a name to rename it (saved at once).")
        : m_tab == 2 ? std::string("Download a rig on the page: it goes into your rig folder and plays.")
        : sep == std::string::npos ? std::string("(no rig folder -- choose a rig with Rig...)")
        : cur.substr(0, sep) + "   |   double-click a name to rename";
    g.DrawText(dim, clip(left, st.W() - 520, 12).c_str(), IRECT(st.L + kPad, st.T, st.R - 480, st.B));
    const IRECT save(st.R - kPad - 84, st.T + 5, st.R - kPad, st.B - 5), dup(save.L - 8 - 100, save.T, save.L - 8, save.B);
    g.DrawText(IText(12.f, kText, "Roboto-Regular", EAlign::Far, EVAlign::Middle), clip(m_engine.RigName(), 280, 12).c_str(),
               IRECT(st.R - 480, st.T, dup.L - 12, st.B));
    auto button = [&](const IRECT& r, const char* label, bool can) {
      g.FillRoundRect(can ? kBtn : kBtnOff, r, 4.f);
      g.DrawText(IText(12.f, can ? kText : kDim, "Roboto-Regular", EAlign::Center, EVAlign::Middle), label, r);
    };
    button(dup, "Duplicate", m_engine.CanStore());
    button(save, "Save", m_engine.CanStore() || m_engine.CanStoreSlot());
    m_hits.push_back({dup, 5, 0});
    m_hits.push_back({save, 6, 0});
  }

  const IRECT lr = listRect();
  const float hy = lr.T - kColH;
  g.FillRect(kHead, IRECT(lr.L, hy, lr.R, lr.T));
  g.FillRect(kLine, IRECT(lr.L, hy, lr.R, hy + 1));

  if (m_tab == 1) {   // ---- Performances: a list like the rig list; a click loads the performance (PERFORM mode, slot 1) ----
    static const char* const kPerfCols[] = {"#", "Name", "Date", "Author", "Comment"};
    float hx = lr.L;
    for (int k = 0; k < 5; ++k) {
      g.DrawText(dim, kPerfCols[k], IRECT(hx, hy, hx + lr.W() * kPerfW[k], lr.T).GetHPadded(-6.f));
      hx += lr.W() * kPerfW[k];
    }
    const auto& lib = m_engine.Performances();
    const int pn = visibleRows();
    for (int i = 0; i < pn && m_scroll + i < (int)m_perfRows.size(); ++i) {
      const int row = m_scroll + i, pi = m_perfRows[(size_t)row];
      if ((size_t)pi >= lib.size()) break;
      const Performance& p = lib.at((size_t)pi);
      const IRECT rr(lr.L, lr.T + i * kRowH, lr.R, lr.T + (i + 1) * kRowH);
      const bool isCur = m_engine.Mode() == 3 && m_engine.PerformanceIndex() == pi;
      g.FillRect(isCur ? kCur : row == m_sel ? kSel : (row % 2 ? kRowB : kRowA), rr);
      const std::string cells[5] = {std::to_string(pi + 1), p.name.empty() ? std::string("(unnamed)") : p.name, p.date, p.author, p.comment};
      float c0 = lr.L;
      for (int k = 0; k < 5; ++k) {
        const IRECT cell(c0, rr.T, c0 + lr.W() * kPerfW[k], rr.B);
        g.DrawText(txt, clip(cells[k], cell.W() - 12, 13).c_str(), cell.GetHPadded(-6.f));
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
    g.FillRect(isCur ? kCur : row == m_sel ? kSel : (row % 2 ? kRowB : kRowA), rr);
    std::string name = r.name;
    if (isPending || (isCur && m_engine.GetStatus() == RackEngine::kWarming)) name += "   (loading)";
    const std::string cells[] = {name, r.date, r.author, "", "", r.amp == "/" ? std::string() : r.amp};
    float c0 = lr.L;
    for (size_t k = 0; k < 6; ++k) {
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

// Knob / switch i of the open module is soft knob i % 4 of page i / 4: show that page, act, put the rack's page back.
void RigManagerView::onPage(int idx, const std::function<void(int)>& f) {
  PanelModel& pm = m_engine.Model();
  const int old = pm.Page();
  pm.SetPage(idx / 4);
  f(idx % 4);
  pm.SetPage(old);
}

void RigManagerView::OnMouseDown(float x, float y, const IMouseMod& mod) {
  if (mod.R) {   // right-click on an effect slot of the chain: pick the effect in it
    for (const auto& h : m_hits)
      if (h.kind == 7 && h.r.Contains(x, y)) { chooseEffect((RackButton)h.value); return; }
    return;
  }
  if (closeRect().Contains(x, y)) { Hide(true); if (m_onClose) m_onClose(); return; }
  for (const auto& h : m_hits)
    if (h.r.Contains(x, y)) {
      switch (h.kind) {
        case 0: m_engine.SetRigFilter(h.value); if (m_tab != 0) { m_tab = 0; m_scroll = 0; m_sel = -1; } break;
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
          if (m_tab != h.value) { m_tab = h.value; m_scroll = 0; m_sel = -1; }
          break;
        case 3: importFolder(); return;
        case 4: importPerformance(); return;
        case 20: importRig(); return;
        case 5: save(true); break;
        case 6: save(false); break;
        case 7: if (m_engine.Model().OpenModule() != ModuleOfButton((RackButton)h.value)) m_engine.HandleButton((RackButton)h.value); break;
                case 10: m_engine.HandleButton(RackButton::OnOff); break;
        case 14: m_dragMorph = true; setMorphFrom(x); break;
        case 15: m_engine.ToggleLock(); break;
        case 16: chooseMore(); return;
        case 18: chooseProfile(m_engine.Model().OpenModule() == Module::Cab); return;
        case 19: {   // a slot card: play that slot; a second press within 400 ms renames it
          const int pi = shownPerf();
          if (pi < 0) break;
          const auto now = std::chrono::steady_clock::now();
          const bool twice = m_lastRow == -2 && m_lastCol == h.value && now - m_lastClickAt < std::chrono::milliseconds(400);
          m_lastRow = -2; m_lastCol = h.value; m_lastClickAt = now;   // -2 = the slot cards (table rows are 0 and up)
          if (twice) {
            m_lastRow = -1;
            m_edit = {};
            m_edit.kind = 3; m_edit.perf = pi; m_edit.slot = h.value;
            GetUI()->CreateTextEntry(*this, IText(13.f, COLOR_BLACK, "Roboto-Regular", EAlign::Near),
                                     IRECT(h.r.L + 30, h.r.T, h.r.R - 30, h.r.T + kCardHeadH),
                                     m_engine.Performances().at((size_t)pi).slots[(size_t)h.value].name.c_str());
            return;
          }
          const auto it = std::find(m_perfRows.begin(), m_perfRows.end(), pi);
          if (it != m_perfRows.end()) m_sel = (int)(it - m_perfRows.begin());
          m_engine.SelectPerformance(pi, h.value);
          break;
        }
        case 17: { const IRECT& tr = h.r; m_modScroll += y < tr.MH() ? -1 : 1; break; }
        case 13:   // chain power button: open that module if needed, then toggle it
          if (m_engine.Model().OpenModule() != ModuleOfButton((RackButton)h.value)) m_engine.HandleButton((RackButton)h.value);
          m_engine.HandleButton(RackButton::OnOff);
          break;
        case 11: onPage(h.value, [&](int k) { m_engine.HandleButton((RackButton)((int)RackButton::Soft1 + k)); }); break;
        case 12: {
          const auto now = std::chrono::steady_clock::now();
          if (m_knobClick == h.value && now - m_knobClickAt < std::chrono::milliseconds(400)) {
            if (!mod.A || !morphEdit(h.value, 0, true))   // with Option: the knob's Morph value goes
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
  if (searchRect().Contains(x, y)) {
    m_edit = {};
    GetUI()->CreateTextEntry(*this, IText(13.f, COLOR_BLACK, "Roboto-Regular", EAlign::Near), searchRect(), m_search.c_str());
    return;
  }
  const IRECT lr = listRect();
  if (lr.Contains(x, y)) {
    if (renameAt(x, y)) return;
    load(m_scroll + (int)((y - lr.T) / kRowH));
  }
}

// Two clicks within 400 ms on the same cell: the Name cell of a rig or of a performance opens a
// text entry over the cell (a slot name is renamed on its card, case 19 above). The new name is written to the file / bank
// at once (RackEngine::RenameRigFile, RenamePerformanceAt, RenamePerformanceSlot); the old version goes to <folder>/Trash.
bool RigManagerView::renameAt(float x, float y) {
  const IRECT lr = listRect();
  const int row = m_scroll + (int)((y - lr.T) / kRowH);
  int col = 0;
  float c0 = lr.L, c1 = lr.L;
  if (m_tab == 1) { for (; col < 5; ++col) { c1 = c0 + lr.W() * kPerfW[col]; if (x < c1) break; c0 = c1; } }
  else { c1 = c0 + lr.W() * kCols[0].w; }   // only the Name column of the Rigs tab
  const auto now = std::chrono::steady_clock::now();
  const bool twice = row == m_lastRow && col == m_lastCol && now - m_lastClickAt < std::chrono::milliseconds(400);
  m_lastRow = row; m_lastCol = col; m_lastClickAt = now;
  if (!twice || row < 0 || row >= rowCount() || x >= c1) return false;
  m_lastRow = -1;
  std::string cur;
  m_edit = {};
  if (m_tab == 0) {
    m_edit.kind = 1;
    m_edit.path = m_rows[(size_t)row];
    cur = m_engine.Info(m_edit.path).name;
  } else {
    const auto& lib = m_engine.Performances();
    const int pi = m_perfRows[(size_t)row];
    if (col != 1 || (size_t)pi >= lib.size()) return false;
    m_edit.perf = pi;
    m_edit.kind = 2;
    cur = lib.at((size_t)pi).name;
  }
  const float top = lr.T + (row - m_scroll) * kRowH;
  GetUI()->CreateTextEntry(*this, IText(13.f, COLOR_BLACK, "Roboto-Regular", EAlign::Near),
                           IRECT(c0, top, std::max(c1, c0 + 190.f), top + kRowH), cur.c_str());
  return true;
}

void RigManagerView::importPerformance() {
  WDL_String file, dir;
  GetUI()->PromptForFile(file, dir, EFileAction::Open, "kipf kperformance");
  if (file.GetLength() == 0) return;   // cancelled
  std::string err;
  const int id = m_engine.ImportPerformanceFile(file.Get(), err);
  m_note = id ? "performance imported as position " + std::to_string(id) : err;
  m_tab = 1;
  m_search.clear();
  refresh();
  if (id) {   // show it and PLAY it: the row of that bank position (the list is in the bank's order, so find it by id)
    // Until 2026-12-13 this only highlighted the row, so the panel stayed on whatever performance it showed before
    // ("New Performance"); the imported one was never entered.
    const auto& lib = m_engine.Performances();
    for (size_t r = 0; r < m_perfRows.size(); ++r) {
      const Performance& p = lib.at((size_t)m_perfRows[r]);
      if (p.bankId != id) continue;
      int first = 0;   // the first slot that holds a rig (an empty slot 1 would open the initialized rig)
      while (first < 4 && p.slots[(size_t)first].rig.empty()) ++first;
      loadPerformance((int)r, first);
      break;
    }
  }
  SetDirty(false);
}

void RigManagerView::importRig() {
  WDL_String file, dir;
  GetUI()->PromptForFile(file, dir, EFileAction::Open, "kipr krig");
  if (file.GetLength() == 0) return;   // cancelled
  const auto r = m_engine.ImportRigFolder(file.Get());
  m_tab = 0;
  m_sel = -1;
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
  m_moreMenu.Clear();
  // tags, not AddItem(str, index): that is the insert position, the tag stayed -1 and every entry was Redo (2026-12-23)
  static const char* const kName[] = {"Copy", "Paste", "Undo", "Redo"};
  for (int i = 0; i < 4; ++i) m_moreMenu.AddItem(new IPopupMenu::Item(kName[i], IPopupMenu::Item::kNoFlags, i));
  m_moreMenu.SetFunction([this](IPopupMenu* menu) {
    const IPopupMenu::Item* it = menu->GetChosenItem();
    if (!it) return;
    static const RackButton kB[] = {RackButton::Copy, RackButton::Paste, RackButton::Undo, RackButton::Redo};
    m_engine.HandleButton(kB[it->GetTag() & 3]);
    SetDirty(false);
  });
  float mx, my;
  GetUI()->GetMouseDownPoint(mx, my);
  GetUI()->CreatePopupMenu(*this, m_moreMenu, mx, my);
}

// Option + a soft knob edits that parameter's Morph value instead of its own; `remove`: it is not morphed any more
bool RigManagerView::morphEdit(int idx, double d01, bool remove) {
  std::vector<PanelModel::ModuleControl> k, sw;
  m_engine.Model().ModuleControls(k, sw);
  if (idx < 0 || idx >= (int)k.size() || k[idx].nrpn < 0) return false;
  const int n = k[idx].nrpn;
  if (remove) m_engine.Model().SetValue(kMorphId + n, -1);
  else if (!m_engine.EditMorphTarget(n, d01)) m_note = k[idx].label + " cannot be morphed (as on the device)";
  return true;
}

void RigManagerView::OnMouseDrag(float x, float, float, float dY, const IMouseMod& mod) {
  if (m_dragMorph) { setMorphFrom(x); SetDirty(false); return; }
  if (m_dragKnob < 0 || dY == 0.f) return;
  m_knobClick = -1;   // turned: the next press is not the second of a double-click (as on the rack)
  if (mod.A && morphEdit(m_dragKnob, -dY / 150.0)) { SetDirty(false); return; }
  onPage(m_dragKnob, [&](int k) { m_engine.HandleKnob((RackKnob)((int)RackKnob::Soft1 + k), -dY / 150.0); });   // 150 px = the whole range
  SetDirty(false);
}

void RigManagerView::OnMouseUp(float, float, const IMouseMod&) { m_dragKnob = -1; m_dragMorph = false; }

void RigManagerView::OnMouseWheel(float x, float y, const IMouseMod& mod, float d) {
  for (const auto& h : m_hits)
    if (h.kind == 12 && h.r.Contains(x, y)) {
      if (mod.A && morphEdit(h.value, d * 0.02)) { SetDirty(false); return; }
      onPage(h.value, [&](int k) { m_engine.HandleKnob((RackKnob)((int)RackKnob::Soft1 + k), d * 0.02); });
      SetDirty(false);
      return;
    }
  if (chainRect().Contains(x, y)) { m_modScroll -= d > 0 ? 1 : -1; SetDirty(false); return; }   // clamped when drawn
  m_scroll = std::max(0, std::min(m_scroll - (int)std::lround(d * 3), std::max(0, rowCount() - visibleRows())));
  SetDirty(false);
}

bool RigManagerView::OnKeyDown(float x, float y, const IKeyPress& key) {
  if (IsHidden()) return false;
  if (key.VK == kVK_ESCAPE) { Hide(true); if (m_onClose) m_onClose(); return true; }
  if (key.VK == kVK_DOWN && rowCount() > 0) { load(std::min(rowCount() - 1, m_sel + 1)); return true; }
  if (key.VK == kVK_UP && rowCount() > 0) { load(std::max(0, m_sel - 1)); return true; }
  return false;
}

void RigManagerView::OnTextEntryCompletion(const char* str, int valIdx) {
  const std::string text = str ? str : "";
  if (m_edit.kind != 0) {   // a rename
    const int kind = m_edit.kind;
    std::string err;
    bool ok = false;
    if (!text.empty()) {
      if (kind == 1) ok = m_engine.RenameRigFile(m_edit.path, text, err);
      else if (kind == 2) ok = m_engine.RenamePerformanceAt(m_edit.perf, text);
      else ok = m_engine.RenamePerformanceSlot(m_edit.perf, m_edit.slot, text);
      m_note = ok ? "renamed: " + text : (err.empty() ? std::string("rename failed") : err);
    }
    m_edit = {};
    refresh();
    SetDirty(false);
    return;
  }
  m_search = text;
  m_scroll = 0;
  refresh();
  SetDirty(false);
}

// Right-click menu: every effect type of the firmware's list, one sub-menu per category (hover a category to see its effects), the current one ticked.
void RigManagerView::chooseEffect(RackButton slot) {
  const auto* types = m_engine.Firmware().listEntries("ClassicTypes");
  if (!types || types->empty()) return;
  PanelModel& pm = m_engine.Model();
  if (pm.OpenModule() != ModuleOfButton(slot)) m_engine.HandleButton(slot);   // open the slot (the type change acts on the open module)
  SetDirty(false);
  if (pm.OpenModule() != ModuleOfButton(slot) || pm.StompTypeNrpn() < 0) return;   // Rig, Input, Amp, Cabinet, Output: no effect to choose
  const int cur = pm.Value(pm.StompTypeNrpn(), 0);
  m_typeMenu.Clear();
  // Grouped by category (headings are non-selectable titles): categories in the order the list first reaches them.
  std::vector<std::string> cats;
  std::map<std::string, std::vector<const std::pair<int, std::string>*>> byCat;
  for (const auto& t : *types) {
    std::string c = m_engine.Firmware().typeFamily(t.first);
    if (c.empty()) c = "-empty-";
    if (!byCat.count(c)) cats.push_back(c);
    byCat[c].push_back(&t);
  }
  auto pick = [this](IPopupMenu* menu) {
    const IPopupMenu::Item* it = menu->GetChosenItem();
    if (!it) return;
    m_engine.Model().SetType(it->GetTag());
    SetDirty(false);
  };
  for (const auto& c : cats) {
    auto* sub = new IPopupMenu();   // owned by the parent item
    for (const auto* t : byCat[c])
      sub->AddItem(new IPopupMenu::Item(t->second.empty() ? "(empty)" : t->second.c_str(),
                                        t->first == cur ? IPopupMenu::Item::kChecked : IPopupMenu::Item::kNoFlags, t->first));
    sub->SetFunction(pick);
    m_typeMenu.AddItem(c.c_str(), sub);
  }
  m_typeMenu.SetFunction(pick);
  float mx, my;
  GetUI()->GetMouseDownPoint(mx, my);
  GetUI()->CreatePopupMenu(*this, m_typeMenu, mx, my);
}

// The list icon of the Amplifier / Cabinet page (iPad Rig Manager): the amp or cabinet profiles of the rigs in the folder; the pick
// replaces only that half of the loaded rig.
void RigManagerView::chooseProfile(bool cab) {
  const auto choices = m_engine.ProfileChoices(cab);
  if (choices.empty()) return;
  m_profMenu.Clear();
  m_profPaths.clear();
  for (const auto& c : choices) {
    m_profMenu.AddItem(new IPopupMenu::Item(c.first.c_str(), IPopupMenu::Item::kNoFlags, (int)m_profPaths.size()));   // tag, not AddItem(str, index)
    m_profPaths.push_back(c.second);
  }
  m_profMenu.SetFunction([this, cab](IPopupMenu* menu) {
    const IPopupMenu::Item* it = menu->GetChosenItem();
    if (!it || it->GetTag() < 0 || (size_t)it->GetTag() >= m_profPaths.size()) return;
    m_engine.SwapProfile(m_profPaths[(size_t)it->GetTag()], cab);
    SetDirty(false);
  });
  float mx, my;
  GetUI()->GetMouseDownPoint(mx, my);
  GetUI()->CreatePopupMenu(*this, m_profMenu, mx, my);
}

}  // namespace kernamp
