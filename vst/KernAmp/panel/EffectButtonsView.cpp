// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Zamphenom and KernAmp contributors. GPLv3 or later (see LICENSE).
#include "EffectButtonsView.h"

#include "IGraphics.h"

#include <algorithm>

namespace kernamp {

using namespace iplug;
using namespace iplug::igraphics;

namespace {
const char* const kRoman[4] = {"I", "II", "III", "IIII"};
constexpr float kGap = 4.f;
constexpr int kAlso = 0x4000;   // menu tags: the NRPN, + kAlso in the "Also switch" sub-menu
}  // namespace

EffectButtonsView::EffectButtonsView(const IRECT& bounds, RackEngine& engine, std::function<void()> changed)
    : IControl(bounds), m_engine(engine), m_changed(std::move(changed)) {
  mDblAsSingleClick = true;   // two quick clicks are two presses
  SetTooltip("Effect buttons I-IIII (CC 75-78). Right-click: choose what the button switches in this rig");
}

IRECT EffectButtonsView::keyRect(int i) const {
  const float w = (mRECT.W() - 3 * kGap) / 4.f;
  const float l = mRECT.L + (float)i * (w + kGap);
  return IRECT(l, mRECT.T, l + w, mRECT.B);
}

int EffectButtonsView::keyAt(float x, float y) const {
  for (int i = 0; i < 4; ++i) if (keyRect(i).Contains(x, y)) return i;
  return -1;
}

void EffectButtonsView::Draw(IGraphics& g) {
  const int page = m_engine.EffectButtonPage();
  for (int i = 0; i < 4; ++i) {
    const IRECT r = keyRect(i);
    const bool editing = page == i, down = m_down == i;
    g.FillRoundRect(down ? IColor(255, 70, 74, 84) : IColor(255, 34, 36, 40), r, 4.f);
    g.DrawRoundRect(editing ? IColor(255, 255, 165, 0) : IColor(255, 80, 84, 94), r, 4.f, nullptr, editing ? 2.f : 1.f);
    const RackEngine::FxLed led = m_engine.EffectButtonLed(i);
    m_drawn[(size_t)i] = led;
    const IColor c(255, (int)((led.rgb >> 16) & 0xFF), (int)((led.rgb >> 8) & 0xFF), (int)(led.rgb & 0xFF));
    const float cx = r.L + 10.f, cy = r.T + 11.f, rad = 4.f;
    if (led.on) {
      g.FillCircle(IColor(70, c.R, c.G, c.B), cx, cy, rad + 3.f);   // glow
      g.FillCircle(c, cx, cy, rad);
    } else {
      g.FillCircle(IColor(255, 50, 52, 58), cx, cy, rad);
    }
    g.DrawText(IText(12.f, COLOR_WHITE, "Roboto-Regular", EAlign::Center, EVAlign::Middle), kRoman[i],
               IRECT(r.L + 16.f, r.T + 2.f, r.R, r.MH() + 2.f));
    g.DrawText(IText(10.f, IColor(255, 200, 204, 210), "Roboto-Regular", EAlign::Center, EVAlign::Middle),
               led.what.substr(0, 8).c_str(), IRECT(r.L, r.MH(), r.R, r.B - 2.f));
  }
  m_drawnPage = page;
}

bool EffectButtonsView::IsDirty() {
  if (IControl::IsDirty()) return true;
  if (m_engine.EffectButtonPage() != m_drawnPage) return true;
  for (int i = 0; i < 4; ++i) {
    const RackEngine::FxLed l = m_engine.EffectButtonLed(i);
    if (l.on != m_drawn[(size_t)i].on || l.rgb != m_drawn[(size_t)i].rgb || l.what != m_drawn[(size_t)i].what) return true;
  }
  return false;
}

// What the key switches: a pick replaces what it had, one under "Also switch" is added or taken off
void EffectButtonsView::openMenu(int i, float x, float y) {
  using Item = IPopupMenu::Item;
  const auto choices = m_engine.EffectButtonChoices(i);
  if (choices.empty()) return;   // no firmware data yet
  const auto have = std::count_if(choices.begin(), choices.end(), [](const RackEngine::FxChoice& c) { return c.on; });
  auto pick = [this, i](IPopupMenu* menu) {
    const Item* it = menu->GetChosenItem();
    if (!it || it->GetTag() < 0) return;
    m_engine.AssignEffectButton(i, it->GetTag() % kAlso, it->GetTag() >= kAlso);
    if (m_changed) m_changed();
    SetDirty(false);
  };
  m_menu.Clear();
  m_menu.SetFunction(pick);   // the sub-menu gets it from here (AddItem)
  m_menu.AddItem(new Item((std::string("Effect button ") + kRoman[i] + " in this rig").c_str(), Item::kTitle, -1));
  m_menu.AddItem(new Item((std::string("Not assigned (switches ") + (char)('A' + i) + ")").c_str(), have ? Item::kNoFlags : Item::kChecked, 0));
  auto* also = new IPopupMenu();   // owned by the parent item
  for (const auto& c : choices) {
    m_menu.AddItem(new Item(c.name.c_str(), c.on ? Item::kChecked : Item::kNoFlags, c.nrpn));
    also->AddItem(new Item(c.name.c_str(), c.on ? Item::kChecked : have < 4 ? Item::kNoFlags : Item::kDisabled, kAlso + c.nrpn));
  }
  m_menu.AddSeparator();
  m_menu.AddItem("Also switch", also);
  GetUI()->CreatePopupMenu(*this, m_menu, x, y);
}

void EffectButtonsView::OnMouseDown(float x, float y, const IMouseMod& mod) {
  const int i = keyAt(x, y);
  if (i < 0) return;
  if (mod.R || mod.C) { openMenu(i, x, y); return; }
  if (mod.A) {   // assignment page
    m_engine.OpenEffectButtonPage(i);
  } else {
    m_down = i;
    m_engine.EffectButton(i, true);
  }
  if (m_changed) m_changed();
  SetDirty(false);
}

void EffectButtonsView::OnMouseUp(float, float, const IMouseMod&) {
  if (m_down < 0) return;
  m_engine.EffectButton(m_down, false);
  m_down = -1;
  if (m_changed) m_changed();
  SetDirty(false);
}

}  // namespace kernamp
