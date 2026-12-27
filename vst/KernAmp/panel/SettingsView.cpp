// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Zamphenom and KernAmp contributors. GPLv3 or later (see LICENSE).
#include "SettingsView.h"

#include "IGraphics.h"

#include <algorithm>
#include <chrono>

using namespace iplug;
using namespace iplug::igraphics;

namespace kernamp {

namespace {
const IColor kBack(255, 24, 25, 27), kSide(255, 18, 19, 21), kHead(255, 30, 32, 36), kLine(255, 48, 50, 55), kText(255, 222, 225, 230),
    kDim(255, 132, 138, 148), kTrack(255, 38, 40, 44), kOn(255, 88, 91, 98), kAccent(255, 255, 165, 0);
constexpr float kPad = 12, kHeadH = 44, kSideW = 220, kBtnH = 26;

double nowSec() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
}  // namespace

SettingsView::SettingsView(const IRECT& bounds, std::vector<std::string> sections, std::function<std::vector<SettingRow>(int)> rows,
                           std::function<void()> onClose)
    : IControl(bounds), m_sections(std::move(sections)), m_build(std::move(rows)), m_onClose(std::move(onClose)) {
  mDblAsSingleClick = true;   // two quick clicks are two choices
}

bool SettingsView::IsDirty() {
  if (!IsHidden() && nowSec() - m_lastDraw > 0.25) SetDirty(false);
  return IControl::IsDirty();
}

void SettingsView::Draw(IGraphics& g) {
  m_lastDraw = nowSec();
  m_rows = m_build(m_section);
  m_hits.clear();
  auto text = [&](float size, const IColor& c, const std::string& s, const IRECT& r, EAlign a = EAlign::Near) {
    g.DrawText(IText(size, c, "Roboto-Regular", a, EVAlign::Middle), s.c_str(), r);
  };

  g.FillRect(kBack, mRECT);
  g.FillRect(kSide, IRECT(mRECT.L, mRECT.T, mRECT.L + kSideW, mRECT.B));
  g.FillRect(kHead, mRECT.GetFromTop(kHeadH));
  text(17.f, kText, "Settings", IRECT(mRECT.L + kPad + 8, mRECT.T, mRECT.L + kSideW, mRECT.T + kHeadH));
  const IRECT cr(mRECT.R - kPad - 26, mRECT.T + 9, mRECT.R - kPad, mRECT.T + 35);
  g.FillRoundRect(IColor(255, 44, 47, 53), cr, 4.f);
  g.DrawLine(kText, cr.L + 8, cr.T + 8, cr.R - 8, cr.B - 8, nullptr, 1.5f);
  g.DrawLine(kText, cr.R - 8, cr.T + 8, cr.L + 8, cr.B - 8, nullptr, 1.5f);
  m_hits.push_back({cr, -2, 0});

  float y = mRECT.T + kHeadH + 12;
  for (int i = 0; i < (int)m_sections.size(); ++i, y += 38) {
    const IRECT r(mRECT.L + kPad, y, mRECT.L + kSideW - kPad, y + 34);
    if (i == m_section) {
      g.FillRoundRect(IColor(255, 52, 55, 61), r, 6.f);
      g.FillRoundRect(kAccent, IRECT(r.L, r.T + 8, r.L + 3, r.B - 8), 1.5f);
    }
    text(15.f, i == m_section ? kText : kDim, m_sections[(size_t)i], r.GetReducedFromLeft(16.f));
    m_hits.push_back({r, -1, i});
  }

  const float L = mRECT.L + kSideW + 28, R = mRECT.R - 28;
  y = mRECT.T + kHeadH + 6;
  text(16.f, kText, m_sections[(size_t)m_section], IRECT(L, y, R, y + 30));
  y += 32;
  for (int i = 0; i < (int)m_rows.size(); ++i) {
    const SettingRow& row = m_rows[(size_t)i];
    const float h = row.hint.empty() ? 37.f : 56.f, mid = y + h / 2;
    g.DrawLine(kLine, L, y, R, y);
    text(14.f, kText, row.label, row.hint.empty() ? IRECT(L, y, R, y + h) : IRECT(L, mid - 20, R, mid));
    if (!row.hint.empty()) text(12.f, kDim, row.hint, IRECT(L, mid, R, mid + 18));
    // the choices, right-aligned: one track, the one that is on lighter
    std::vector<float> w;
    float all = 0;
    for (const auto& c : row.choices) {
      IRECT m;
      g.MeasureText(IText(13.f, kText, "Roboto-Regular", EAlign::Center, EVAlign::Middle), c.c_str(), m);
      w.push_back(std::max(38.f, m.W() + 24.f));
      all += w.back();
    }
    float x = R - all;
    g.FillRoundRect(row.now < 0 ? kOn : kTrack, IRECT(x, mid - kBtnH / 2, R, mid + kBtnH / 2), 6.f);
    for (int k = 0; k < (int)w.size(); x += w[(size_t)k], ++k) {
      const IRECT c(x, mid - kBtnH / 2, x + w[(size_t)k], mid + kBtnH / 2);
      if (k == row.now) g.FillRoundRect(kOn, c, 6.f);
      text(13.f, k == row.now || row.now < 0 ? kText : kDim, row.choices[(size_t)k], c, EAlign::Center);
      m_hits.push_back({c, i, k});
    }
    y += h;
  }
  g.DrawRect(kLine, mRECT);
}

void SettingsView::OnMouseUp(float x, float y, const IMouseMod& mod) {
  for (const Hit& h : m_hits) {
    if (!h.r.Contains(x, y)) continue;
    const int choice = h.choice;
    if (h.row == -2) { close(); return; }
    if (h.row == -1) m_section = choice;
    else {
      const auto pick = m_rows[(size_t)h.row].pick;   // a copy: a new window size can draw, which makes the rows again
      pick(choice);
    }
    SetDirty(false);
    return;
  }
}

bool SettingsView::OnKeyDown(float x, float y, const IKeyPress& key) {
  if (IsHidden() || key.VK != kVK_ESCAPE) return false;
  close();
  return true;
}

void SettingsView::close() {
  Hide(true);
  if (m_onClose) m_onClose();
}

}  // namespace kernamp
