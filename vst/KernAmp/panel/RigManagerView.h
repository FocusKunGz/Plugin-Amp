// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Zamphenom and KernAmp contributors. GPLv3 or later (see LICENSE).
//
// RigManagerView: a list of the rigs in the current rig folder for picking and switching rigs
// quickly -- the plugin's counterpart of a rig librarian. It shows the same list the panel's rig
// browser walks (RackEngine::BrowseList: the device's filter and sort order), plus a search box.
// One click loads a rig (the engine re-warms on the next idle); the list stays open so rigs can be
// auditioned one after another. Column headers sort, the chips along the top filter (labels from the
// firmware's lists). Keys: up/down move and load, Esc closes. Shown over the rack panel.
// "Import Folder..." copies every rig in a chosen folder (and the folders below it) into the rig folder, "Import Rig..." one
// rig file, and plays it.
//
// Look (2026-12-17, owner: "like the real Rig Manager"): the window is taller while it is open (KernAmp::SetRigMgrLayout),
// laid out like Kemper's Rig Manager: a source tree on the left (All Rigs > Local Library > the filters, All Performances >
// Local Library, Import buttons), the table in the middle (Name, Date, Author, Gain bars, Favorite, Amp Name; sorted by a click on
// a header), the details of the selected rig on the right, the loaded rig's effect chain along the bottom and a status line with
// Duplicate (Store New Rig) and Save (Replace, a performance slot too). Only what the plug-in knows is shown: no rig packs.
// Rig Exchange (2026-12-22): Kemper's own page in a web view over the table and the details (macOS; elsewhere the entry opens the
// browser). A rig downloaded on it is copied into the rig folder and played.
// Performances (2026-12-22, owner: "like this, slots on the right"): the table is #, Name, Date, Author, Comment; the right
// column is Performance Settings (name, author, tempo, comment) and one card per slot (slot name, on / off, Rig Name, Amp,
// Cabinet). A click on a card plays that slot, a double-click renames it. Settings and on / off are shown, not edited.
// The chain cells carry the effect's name (Green Scream ...); a click opens that module on the rack panel too and its four
// soft knobs show under the chain as chicken-head knobs (drag up / down, wheel, double-click = the rig's value), with the
// page arrows, the on/off switch and the soft-button switches of the page. With Option a knob sets its Morph value (Save keeps
// it), and an Option + double-click takes that value away.
//
// Threading: UI thread only (it calls RackEngine's UI-side functions).
#pragma once

#include "RackEngine.h"

#include "IControl.h"

#include <chrono>
#include <functional>
#include <string>
#include <vector>

namespace kernamp {

class ExchangeWeb;   // the web view of the Rig Exchange source (RigManagerView.cpp, macOS)

class RigManagerView : public iplug::igraphics::IControl {
 public:
  RigManagerView(const iplug::igraphics::IRECT& bounds, RackEngine& engine, std::function<void()> onClose);

  void Open();    // refreshes the list and shows the view
  void Hide(bool hide) override;
  void Draw(iplug::igraphics::IGraphics& g) override;
  void OnMouseDown(float x, float y, const iplug::igraphics::IMouseMod& mod) override;
  void OnMouseDrag(float x, float y, float dX, float dY, const iplug::igraphics::IMouseMod& mod) override;
  void OnMouseUp(float x, float y, const iplug::igraphics::IMouseMod& mod) override;
  void OnMouseWheel(float x, float y, const iplug::igraphics::IMouseMod& mod, float d) override;
  bool OnKeyDown(float x, float y, const iplug::IKeyPress& key) override;
  void OnTextEntryCompletion(const char* str, int valIdx) override;
  bool IsDirty() override;   // also when the loaded rig changed

 private:
  bool morphEdit(int idx, double d01, bool remove = false);
  void setMorphFrom(float x);
  void chooseMore();
  void onPage(int idx, const std::function<void(int)>& f);   // act on knob / switch idx of the open module (all of it is one page here)
  void chooseEffect(RackButton slot);   // right-click menu: the effect in that slot
  iplug::igraphics::IPopupMenu m_typeMenu;
  iplug::igraphics::IPopupMenu m_profMenu;
  std::vector<std::string> m_profPaths;
  void chooseProfile(bool cab);
  void refresh();                 // rebuild m_rows from the engine (filter, sort, search)
  void load(int row);
  void ensureVisible(int row);
  int visibleRows() const;
  iplug::igraphics::IRECT listRect() const;
  iplug::igraphics::IRECT searchRect() const;
  iplug::igraphics::IRECT closeRect() const;
  iplug::igraphics::IRECT sideRect() const;
  iplug::igraphics::IRECT detailRect() const;
  iplug::igraphics::IRECT chainRect() const;
  iplug::igraphics::IRECT statusRect() const;
  void refreshRigs();
  void refreshPerfs();
  int shownPerf();   // the performance of the right column: the one playing in PERFORM mode, else the selected row; -1 = none
  void drawSidebar(iplug::igraphics::IGraphics& g);
  void drawDetails(iplug::igraphics::IGraphics& g);
  void drawChain(iplug::igraphics::IGraphics& g);
  void save(bool asNew);
  void importPerformance();
  void importFolder();
  void importRig();
  void playImported(const RackEngine::ImportResult& r, const std::string& file, const char* done);
  void showExchange();                              // Rig Exchange source: show / hide the site's page over the table
  void exchangeFile(const std::string& path);       // a file downloaded there ("" = failed): into the rig folder, and play it
  bool renameAt(float x, float y);   // double-click on a name: Rigs = the rig, Performances = the performance or one of its slots
  int rowCount() const { return m_tab == 1 ? (int)m_perfRows.size() : m_tab == 2 ? 0 : (int)m_rows.size(); }
  void loadPerformance(int row, int slot = 0);
  std::string m_note;                         // result of the last import / save / rename
  int m_nRigs = 0, m_nPerfs = 0;              // sidebar counts (set by refresh)

  RackEngine& m_engine;
  std::function<void()> m_onClose;
  int m_tab = 0;                              // 0 = Rigs, 1 = Performances (the same list the PERFORM mode walks), 2 = Rig Exchange (web page)
  ExchangeWeb* m_web = nullptr;               // made when Rig Exchange is first opened; owned by IGraphics like this view
  std::vector<int> m_perfRows;                // Performances tab: indices into RackEngine::Performances(), empty ones left out
  std::vector<std::string> m_rows;            // rig paths, in display order
  std::string m_search;
  int m_scroll = 0, m_sel = -1;
  std::string m_drawnRig, m_drawnPending;
  int m_drawnStatus = -1;
  // kind 0 filter, 1 column header, 2 source (value = tab), 3 import folder, 4 import performance, 5 duplicate, 6 save,
  // 7 chain cell (value = RackButton), 8 page left, 9 page right, 10 on/off, 11 soft button (value = 0..3), 12 soft knob (value = 0..3),
  // 19 slot card (value = 0..4), 20 import rig
  struct Hit { iplug::igraphics::IRECT r; int kind, value; };
  std::vector<Hit> m_hits;
  int m_modScroll = 0;                        // first visible row of the open module's knobs
  Module m_modScrollMod = Module::Count;
  iplug::igraphics::IRECT m_morphBar;
  bool m_dragMorph = false;
  iplug::igraphics::IPopupMenu m_moreMenu;
  int m_dragKnob = -1;                        // the soft knob being dragged (0..3)
  std::chrono::steady_clock::time_point m_knobClickAt;   // a second press within 400 ms on a knob = back to the rig's value
  int m_knobClick = -1;
  // rename: the last click on a list cell (a second one within 400 ms opens a text entry) and what the open entry edits
  std::chrono::steady_clock::time_point m_lastClickAt;
  int m_lastRow = -1, m_lastCol = -1;
  struct { int kind = 0; std::string path; int perf = -1, slot = -1; } m_edit;   // kind 0 search, 1 rig file, 2 performance, 3 slot
};

}  // namespace kernamp
