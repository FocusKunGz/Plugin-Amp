// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Zamphenom and KernAmp contributors. GPLv3 or later (see LICENSE).
//
// SettingsView: the plug-in's own settings over the rack panel: sections on the left, one setting per row on the right.
// What the rows are and what a choice does comes from KernAmp::SettingRows. UI thread only.
#pragma once

#include "IControl.h"

#include <functional>
#include <string>
#include <vector>

namespace kernamp {

struct SettingRow {
  std::string label, hint;            // hint: a second, dim line (may be empty)
  std::vector<std::string> choices;   // all shown side by side
  int now;                            // the one that is on; -1: buttons, none is
  std::function<void(int)> pick;
  bool menu = false;                  // only the one that is on is shown, a click lists them
};

const char* UiFont(const std::string& text);   // the font that has these characters

class SettingsView : public iplug::igraphics::IControl {
 public:
  SettingsView(const iplug::igraphics::IRECT& bounds, std::vector<std::string> sections,
               std::function<std::vector<SettingRow>(int section)> rows, std::function<void()> onClose);

  void Draw(iplug::igraphics::IGraphics& g) override;
  void OnMouseUp(float x, float y, const iplug::igraphics::IMouseMod& mod) override;   // not down: a menu or a dialog can open
  bool OnKeyDown(float x, float y, const iplug::IKeyPress& key) override;
  bool IsDirty() override;   // a few times a second while open: the audio device can change behind it
  void ShowSection(int section) { m_section = section; SetDirty(false); }

 private:
  struct Hit { iplug::igraphics::IRECT r; int row, choice; };   // row -1: section `choice`, -2: close
  void close();

  std::vector<std::string> m_sections;
  std::function<std::vector<SettingRow>(int)> m_build;
  std::function<void()> m_onClose;
  std::vector<SettingRow> m_rows;   // as drawn last, with their hits
  std::vector<Hit> m_hits;
  iplug::igraphics::IPopupMenu m_menu;
  int m_section = 0;
  double m_lastDraw = 0;
};

}  // namespace kernamp
