// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Zamphenom and KernAmp contributors. GPLv3 or later (see LICENSE).
//
// FirmwareUi: everything the front panel needs to know about pages, parameters, effect types and
// LED colours, read at runtime from the resource files the USER unpacked from THEIR OWN firmware
// update (tools/kaos_decode/unpack.py -> <dir>/X/*.xml). BYOF: nothing in this class -- no page
// layout, parameter name, colour or string -- is compiled into the plugin. With no directory
// configured, loaded() is false and the panel shows "no firmware data".
//
// Sources (all under X/):
//   ProfilerViews.xml        plain XML  edit pages: <view id> -> <ref is= as= text= visible=>, <block>
//   ProfMIDI.xml             plain XML  <unit namespace nrpnbase> + <nrpn param> / <string id param>
//   ProfilerDeviceTexts.xml  plain XML  <globalconst id="COLOR_LED_*"> LED colours
//   Stomps.xml               CBOR       effect type list, type sets, per-type colour arrays,
//                                       "<Name> Selected" expressions that pick a stomp's page
#pragma once

#include "ArmDisplay.h"

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace kernamp {

struct ViewItem {
  std::string kind;     // "knob" | "togglebutton" | "modeselection" | ...; "action": a key that is no parameter, named by `param`
  std::string param;    // parameter path, e.g. "Stack/Amp/Definition" (stomp pages use "Stomp 1")
  std::string text;     // label shown on the LCD
  std::string visible;  // when it is there (PanelModel::ItemVisible): a condition, "!" in front = not, "&" between = both
  int block = -1;       // index of the enclosing <block>, -1 if none
  int place = 0;        // in a view with `pages`: page * 8 + 0..3 the soft key, 4..7 the soft knob
};

struct View {
  std::string id;
  std::vector<ViewItem> items;
  std::vector<std::string> pages;   // the titles of its pages (addPanelViews, addLcdViews: none); empty: every four items make one
};

// The pedals as soft knobs: System/MIDI/Controller001, 004, 007 and 011 have no number in ProfMIDI.xml. Here it is this + 1, 4, 7,
// 11; it stays in the panel (RackEngine::movePedal). kPrgKnob the same for MIDI/CurrentProgram, the "MIDI PrgChg#" knob.
constexpr int kPedalKnob = 500000, kPrgKnob = kPedalKnob + 20;

// How the device shows a parameter's value: its range and display rule, as declared in the firmware's
// parameter definitions (CBOR <param> elements and plain-XML <param>/<globaltemplate>).
struct ParamFormat {
  int min = 0, max = 16383, center = 0;
  int def = -1;          // default value (-1: not declared)
  std::string display;   // "Ten:1", "Percent:0", "Scale:1,0", "Tempo:1", "Valuetable:1,21,s", ...
  std::string list;      // enumerated parameters: id of the list holding the value labels
  bool morph = false;    // linked to Global/Morph: the device can morph it (knobs, note values; no switches, cabinet shape, tempo)
  int shift = 0;         // ModulationRate, ProfMIDI's shift="7": a rig stores 128 times the value; min / max / center / def are as stored
};

struct ProfUnit {
  std::string id, ns;
  int nrpnbase = -1;
  std::vector<std::string> params;  // in NRPN order (nrpnbase + index)
};

class FirmwareUi {
 public:
  // `dir` may be the unpack root (containing X/) or the X directory itself.
  bool load(const std::string& dir, std::string& err);
  bool loaded() const { return m_loaded; }
  const std::string& sourceDir() const { return m_dir; }

  // ---- pages ----
  const View* view(const std::string& id) const;
  const std::vector<View>& views() const { return m_views; }
  // Page for a stomp slot holding effect type `typeId` (e.g. "stomp_SingleDelay"), "" if none.
  std::string viewForType(int typeId) const;
  // Evaluates the firmware's "<name> Selected" expression for a slot holding `typeId`:
  // 1 / 0, or -1 if there is no such (type-based) expression.
  int selectedMatches(const std::string& name, int typeId) const;
  // The same for "<name> Enabled" ("Infinity Enabled"): the slot's parameter it reads and the value it wants (-1: any but 0), or null.
  const std::pair<std::string, int>* enabledRule(const std::string& name) const {
    const auto it = m_enabledExpr.find(name);
    return it == m_enabledExpr.end() ? nullptr : &it->second;
  }

  // ---- parameters (ProfMIDI) ----
  int nrpnFor(const std::string& path) const;          // -1 if unknown
  std::string pathFor(int nrpn) const;                  // "" if unknown
  int unitSize(int nrpnbase) const;                     // 0 if unknown
  int unitBase(int nrpn) const;                         // nrpnbase of the unit holding `nrpn`, -1 if none
  const std::vector<std::string>* unitParams(int nrpnbase) const;
  std::string stringParam(int stringId) const;          // rig/amp/cab string tag path, "" if unknown
  const std::string& profMidiPath() const { return m_profMidiPath; }

  // ---- effect types and colours ----
  std::string typeName(int typeId) const;               // "" if unknown
  std::string typeAbbrev(int typeId) const;             // 4-letter LCD tag, "" if unknown
  bool typeInSet(int typeId, const std::string& set) const;   // also the sets of amp models (Stack.xml) with an amp's type
  std::string ampScale(const std::string& path, int ampType) const;
  std::string typeFamily(int typeId) const;             // its category, e.g. "Reverb"; "" for the empty slot
  uint32_t typeLedColor(int typeId) const;              // 0 if unknown (hardware LED drive value)
  uint32_t typeDisplayColor(int typeId) const;          // display backlight drive value
  // Colour to draw an effect's LED on screen: the nominal RGB table (the one the Stage's LEDs use),
  // falling back to the LED drive table. The other two tables hold calibrated drive values (the
  // firmware's "white" display drive is a yellow-green), which look wrong on a monitor.
  uint32_t typeScreenColor(int typeId) const;
  uint32_t ledConst(const std::string& name, uint32_t def = 0) const;   // e.g. "COLOR_LED_GREEN"

  // ---- value display ----
  const ParamFormat* paramFormat(const std::string& path) const;   // nullptr if no definition found
  // A value list in the firmware's own order, as (value, label); nullptr if unknown. E.g. the rig
  // browser's "SortList" / "FilterList" (Repository.xml).
  const std::vector<std::pair<int, std::string>>* listEntries(const std::string& id) const;
  // Matrix.xml (2026-11-21): what an effect button I-IIII (a ModMatrix slot target) can switch, in the device's list
  // order ("ModMatrixTargetList 8Stomps" names, "ModMatrixTargetNRPNs 8Stomps" NRPNs by position): (NRPN, name),
  // [0] = (0, "Clear"). Empty without Matrix.xml. And the ModifierList's text for 0 (Thru) / 1 (Toggle).
  const std::vector<std::pair<int, std::string>>& matrixTargets() const { return m_matrixTargets; }
  std::string matrixModifierText(int v) const {
    return v >= 0 && v < (int)m_matrixModifiers.size() ? m_matrixModifiers[(size_t)v] : std::to_string(v);
  }
  // The text of one entry of a value list (e.g. System.xml's LooperStateList), "" if there is no such list / entry
  std::string listText(const std::string& id, int value) const;
  // `value` of parameter `path` as the device shows it. Exact for list, Ten, Percent (unipolar),
  // Scale and Tempo formats. *exact is set false where the rule needs data that is not read yet --
  // the value tables behind "Valuetable"/"Decibel"/... are compiled into the ARM program -- and the
  // text is then a 0..10 (or -5..5) approximation without unit.
  std::string formatValue(const std::string& path, int value, bool* exact = nullptr) const;
  const ArmDisplay& arm() const { return m_arm; }
  bool armTablesLoaded() const { return m_arm.tablesLoaded(); }
  const std::string& armBuild() const { return m_arm.build(); }
  // X/Versions.xml constants, e.g. "Version.Number" -> "14.2.1", "Version.DSP" -> build date
  const std::map<std::string, std::string>& versions() const { return m_versions; }
  std::string uiText(ArmDisplay::UiText t) const { return m_arm.text(t); }   // "" without profiler.bin
  const std::string& armTablesNote() const { return m_armNote; }

 private:
  bool loadViews(const std::string& path, std::string& err);
  void addPanelViews();   // the RIG, INPUT, OUTPUT and SYSTEM pages
  void addStompViews();   // stomp pages the update file's ProfilerViews.xml lacks (see FirmwareUi.cpp)
  void addLcdViews();     // the effects' pages as they are on the device's screen
  bool loadProfMidi(const std::string& path, std::string& err);
  bool loadDeviceTexts(const std::string& path, std::string& err);
  bool loadStomps(const std::string& path, std::string& err);
  void loadMatrix(const std::string& path);
  void loadFormatsCbor(const std::string& path);
  void loadFormatsXml(const std::string& path);
  void loadTemplates(const std::string& path);
  void resolveFormats();

  struct FmtEntry {
    std::vector<std::string> chain;    // enclosing group ids ("*" = templated, e.g. "Stomp {0}")
    ParamFormat f;
    bool hasRange = false;
    std::string aliasOf;               // alias: generic parameter it renames
    int centerOverride = -1;
    std::vector<std::string> strings;  // display/list candidates, classified in resolveFormats()
  };
  const FmtEntry* findFmt(const std::string& path) const;
  std::map<std::string, std::vector<FmtEntry>> m_fmt;          // by parameter (leaf) name
  std::map<std::string, std::map<int, std::string>> m_lists;   // list id (bare and group-qualified)
  std::map<std::string, std::vector<std::pair<int, std::string>>> m_listOrder;   // same lists, file order
  std::map<std::string, std::string> m_versions;
  std::map<std::string, std::map<std::string, std::string>> m_templates;   // globaltemplate attrs

  struct SelectExpr { bool isSet = false; std::string set; int value = -1; std::vector<int> any; };   // any: "Type is a, or b, or c"
  bool selects(const SelectExpr& se, int typeId) const;

  bool m_loaded = false;
  std::string m_dir, m_profMidiPath;
  ArmDisplay m_arm;                  // value-table formatters (tables from CPUV2/profiler.bin)
  std::string m_armNote;             // why the ARM tables are not in use, if they are not
  std::vector<View> m_views;
  std::map<std::string, size_t> m_viewIndex;
  std::vector<ProfUnit> m_units;
  std::map<int, size_t> m_unitByBase;
  std::map<std::string, int> m_shift;   // <nrpn shift="...">, by the parameter's own name
  std::map<std::string, int> m_nrpnByPath;
  std::map<int, std::string> m_pathByNrpn;
  std::map<int, std::string> m_stringParam;
  std::map<int, std::string> m_typeNames, m_typeAbbrev;
  std::map<std::string, std::set<int>> m_typeSets;
  std::map<std::string, std::string> m_alias;      // parameter alias -> generic parameter name
  std::vector<uint32_t> m_ledColors, m_displayColors, m_nominalColors;
  std::vector<std::pair<int, std::string>> m_matrixTargets;   // Matrix.xml: (NRPN, name) in list order
  std::vector<std::string> m_matrixModifiers;                 // Matrix.xml ModifierList: Thru, Toggle
  uint32_t colorOf(const std::vector<uint32_t>& table, int typeId) const;   // also ids past the table (see the .cpp)
  std::map<std::string, uint32_t> m_consts;
  std::map<std::string, SelectExpr> m_selectExpr;   // key: name with spaces removed
  std::map<std::string, std::pair<std::string, int>> m_enabledExpr;
};

}  // namespace kernamp
