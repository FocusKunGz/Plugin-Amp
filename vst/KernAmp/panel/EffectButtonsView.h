// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Zamphenom and KernAmp contributors. GPLv3 or later (see LICENSE).
//
// EffectButtonsView (2026-11-21): the four effect buttons I-IIII of the PROFILER Remote / Stage, which the rack front
// panel does not have, as keys in the plug-in's bottom bar. A click is a press and a release: a quick one latches, held
// for a second or more it is momentary (RackEngine::effectButton). Right-click (or Ctrl / Cmd-click) opens a menu of what
// the button can switch in this rig (2026-12-22, RackEngine::EffectButtonChoices), the plug-in's counterpart of "hold the
// effect button and press the module keys"; Alt-click opens the same assignment on the LCD in browser mode
// (RackEngine::OpenEffectButtonPage: Thru / Toggle per target). Each key has an LED like the Remote's and names what it
// switches (RackEngine::EffectButtonLed).
//
// Threading: UI thread only.
#pragma once

#include "RackEngine.h"

#include "IControl.h"

#include <array>
#include <functional>

namespace kernamp {

class EffectButtonsView : public iplug::igraphics::IControl {
 public:
  // `changed` runs after a press / release or opening the page (the plug-in flushes the panel's writes, redraws)
  EffectButtonsView(const iplug::igraphics::IRECT& bounds, RackEngine& engine, std::function<void()> changed);

  void Draw(iplug::igraphics::IGraphics& g) override;
  void OnMouseDown(float x, float y, const iplug::igraphics::IMouseMod& mod) override;
  void OnMouseUp(float x, float y, const iplug::igraphics::IMouseMod& mod) override;
  bool IsDirty() override;   // also when an LED or the open page changed

 private:
  void openMenu(int i, float x, float y);
  int keyAt(float x, float y) const;
  iplug::igraphics::IRECT keyRect(int i) const;

  RackEngine& m_engine;
  std::function<void()> m_changed;
  int m_down = -1;   // the key held by the mouse
  std::array<RackEngine::FxLed, 4> m_drawn{};
  int m_drawnPage = -2;
  iplug::igraphics::IPopupMenu m_menu;   // a member: on macOS the menu outlives the call that opens it
};

}  // namespace kernamp
