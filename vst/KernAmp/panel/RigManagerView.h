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
// Local Library, Import buttons), the table in the middle (Name, Date, Author, Gain bars, Favorite, Amp Name, Cabinet Name; sorted
// by a click on a header), the details of the selected rig on the right, the loaded rig's effect chain along the bottom and a
// status line with Store in Performance, Duplicate (Store New Rig) and Save (Replace, a performance slot too). Only what the
// plug-in knows is shown: no rig packs.
// Rig Exchange (2026-12-22): Kemper's own page in a web view over the table and the details (macOS; elsewhere the entry opens the
// browser). A rig downloaded on it is copied into the rig folder and played.
// Performances (2026-12-22, owner: "like this, slots on the right"): the table is #, Name, Date, Author, Comment; the right
// column is Performance Settings (name, author, tempo, key, comment) and one card per slot (slot name, on / off, Rig Name, Amp,
// Cabinet). A click on a card plays that slot. All of it can be changed there (2026-12-24); what a slot sends to two MIDI devices
// is in the card's menu.
// Rigs into performances (2026-12-23, owner: "like the manual, saving a rig into a performance is a bit too hard"): Kemper's manual
// drags rigs from a second window onto the slots; here the five slots are on the Rigs page itself, under the rig's details, with
// the performance's name above them (a click chooses another or a new one). A rig row is dragged onto a card; the same without
// dragging is in the menu of the row (right-click, Ctrl + click on a Mac) and, for the playing rig with its unsaved changes, in the
// status line's Store in Performance. Also from the manual: cards dragged onto each other trade places (Option / Cmd: a copy), as
// do the effects of the chain; performances are dragged up and down their list; all 125 positions are listed, the unused ones as
// "Empty"; the menu of a row makes a new performance; a double-click edits a text of the right column and switches an effect on / off.
// The chain cells carry the effect's name (Green Scream ...); a click opens that module on the rack panel too and its four
// soft knobs show under the chain as chicken-head knobs (drag up / down, Shift = fine, wheel, double-click = the rig's value), with
// the page arrows, the on/off switch and the soft-button switches of the page. With Option or Cmd (Windows: Alt or Ctrl) a knob
// sets its Morph value (Save keeps it), and a double-click with that key takes the value away.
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
  void FilesChanged() { refresh(); SetDirty(false); }   // rigs came in from outside this view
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
  // kind 0 filter, 1 column header, 2 source (value = tab), 3 import folder, 4 import performance, 5 duplicate, 6 save,
  // 7 chain cell (value = RackButton), 10 on/off, 11 switch, 12 knob, 13 power button of a chain cell, 14 morph bar, 15 lock,
  // 16 more, 17 scroll bar of the knobs, 18 list icon of the open module, 19 slot card (value = 0..4), 20 import rig,
  // 21 the performance's name above the cards, 22 a text of the right column (value = its tag), 23 favorite box, 24 store in performance,
  // 25 a slot's switch, 26 the performance's tempo box, 27 its key / tonality (value = PerfBank::MetaValue's number)
  struct Hit { iplug::igraphics::IRECT r; int kind, value; };
  const Hit* hitAt(float x, float y, int kind) const;
  bool morphEdit(int idx, double d01, bool remove = false);
  void setMorphFrom(float x);
  void chooseMore();
  bool chooseEntry(int index);
  void onPage(int idx, const std::function<void(int)>& f);   // act on knob / switch idx of the open module (all of it is one page here)
  void openCell(int value);                                  // the module of that block of the chain: its key + 100 x the part of RIG
  void chooseEffect();                                       // menu: what the open module can be instead
  void refresh();                 // rebuild both lists from the engine (filter, sort, search)
  void load(int row);             // play that row of the list
  void playPerformance(int perf);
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
  int shownPerf();   // the performance whose slots are at the right: the last one chosen here or played; -1 = none
  int selRow();      // the selected row of the list, -1 = none
  std::string detailRig() const { return m_selRig.empty() ? m_engine.Settings().rigPath : m_selRig; }   // the rig whose details are at the right
  void drawSidebar(iplug::igraphics::IGraphics& g);
  void drawDetails(iplug::igraphics::IGraphics& g);
  void drawChain(iplug::igraphics::IGraphics& g);
  void drawTable(iplug::igraphics::IGraphics& g);
  void drawDrag(iplug::igraphics::IGraphics& g);
  void save(bool asNew);
  bool store(int perf, int slot, const std::string& path);              // `path`: a rig file, "" = the playing rig as it sounds now
  void exportSlot(int perf, int slot);                                  // the slot's rig into the rig folder
  void newPerformance(int perf, bool withRig = false, const std::string& path = std::string());
  void setTag(const std::string& path, int id, const std::string& text);   // a text of a rig file
  void said(bool ok, const std::string& done) { m_note = ok ? done : "not done: " + m_engine.Error(); }
  void importPerformance();
  void importFolder();
  void importRig();
  void exportAs(const std::string& name, const char* ext, const std::function<bool(const std::string&)>& write);   // where the user says
  void playImported(const RackEngine::ImportResult& r, const std::string& file, const char* done);
  void showExchange();                              // Rig Exchange source: show / hide the site's page over the table
  void exchangeFile(const std::string& path);       // a file downloaded there ("" = failed): into the rig folder, and play it
  bool twice(int kind, int value);                  // the second press within 400 ms on the same Hit
  // a text entry over `r`: kind 0 the search, 1 the text tag `id` of the rig file `path`, 2 the text or number `id` of performance
  // `perf`, 3 the name of a new preset
  void edit(int kind, int id, const iplug::igraphics::IRECT& r, const std::string& path = std::string(), int perf = -1);
  int rowCount() const { return m_tab == 1 ? (int)m_perfRows.size() : m_tab == 2 ? 0 : (int)m_rows.size(); }

  // context menus: an entry is a text and what it does
  void contextMenu(float x, float y);
  void rigMenu(int row);
  void perfMenu(int row);
  void slotMenu(int slot, const iplug::igraphics::IRECT& card);
  void choosePerformance();
  void chooseKey(int id);
  void storeMenu();                                 // the playing rig
  void storeItems(iplug::igraphics::IPopupMenu& m, const std::string& path);
  void clearMenu();
  void addItem(iplug::igraphics::IPopupMenu& m, const std::string& text, int flags, std::function<void()> act);
  void showMenu();
  iplug::igraphics::IPopupMenu m_menu;
  std::vector<std::function<void()>> m_menuActs;    // by the entries' tags

  std::string m_note;                         // result of the last action
  int m_nRigs = 0, m_nPerfs = 0;              // sidebar counts (set by refresh)

  RackEngine& m_engine;
  std::function<void()> m_onClose;
  int m_tab = 0;                              // 0 = Rigs, 1 = Performances (the same list the PERFORM mode walks), 2 = Rig Exchange (web page)
  ExchangeWeb* m_web = nullptr;               // made when Rig Exchange is first opened; owned by IGraphics like this view
  std::vector<int> m_perfRows;                // Performances tab: indices into RackEngine::Performances()
  std::vector<std::string> m_rows;            // rig paths, in display order
  std::string m_search;
  int m_scroll = 0;
  WheelSteps m_wheel;
  std::string m_selRig;                       // the rig chosen in the list, "" = none: the loaded one
  int m_perf = 0, m_perfPlaying = -1;         // shownPerf()
  iplug::igraphics::IRECT m_perfName;         // where its name is drawn
  iplug::igraphics::IRECT m_modName;          // ...and the open module's
  std::string m_drawnRig, m_drawnPending;
  int m_drawnStatus = -1;
  std::vector<Hit> m_hits;
  // What the mouse button went down on: 1 a rig row (path), 2 a performance row (value = its index), 3 a slot card, 4 a chain cell.
  // Let go in place it is a click; moved away it is dragged, if it has a label.
  struct Drag { int kind = 0, value = 0; std::string label, path; float x0 = 0, y0 = 0, x = 0, y = 0; bool on = false; } m_drag;
  std::string perfNumber(int perf, int id) const;   // a number of a performance as it is typed: its tempo, a slot's program change
  int gapAt(float y) const;                   // performance rows: the place between two rows a dragged one goes to
  int m_modScroll = 0;                        // first visible row of the open module's knobs
  int m_modScrollMod = -1;
  iplug::igraphics::IRECT m_morphBar;
  bool m_dragMorph = false;
  int m_dragKnob = -1;                        // the soft knob being dragged (0..3)
  std::chrono::steady_clock::time_point m_knobClickAt;   // a second press within 400 ms on a knob = back to the rig's value
  int m_knobClick = -1;
  std::chrono::steady_clock::time_point m_lastClickAt;   // twice()
  int m_lastKind = -1, m_lastValue = -1;
  struct { int kind = 0, id = 0; std::string path; int perf = -1; std::string was; } m_edit;   // what the open text entry edits
};

}  // namespace kernamp
