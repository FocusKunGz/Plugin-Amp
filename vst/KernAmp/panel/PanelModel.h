// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Zamphenom and KernAmp contributors. GPLv3 or later (see LICENSE).
//
// PanelModel: the front panel's logic ("what the ARM would do") behind a source-agnostic PanelState.
// Today it is driven by the firmware's own resource files (FirmwareUi) plus the loaded rig (KiprRig):
// page structure, labels, effect-type names/tags/colours and parameter numbering all come from there.
// The drawing code only ever sees PanelState, so an emulated ARM (framebuffer + LED registers) can
// later replace this class without touching the controls.
//
// Threading: UI thread only. Parameter changes are queued (TakePendingWrites) and the plugin forwards
// them to the audio thread, which is the only thread allowed to call KemperCore::sendSysEx.
#pragma once

#include "FirmwareUi.h"
#include "Kipr.h"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace kernamp {

enum class Module : int {
  Input, StompA, StompB, StompC, StompD, Amp, Eq, Cab, X, Mod, Delay, Reverb, Output, Rig,
  System,
  Tempo, VolumePedal,   // no pages of their own: what "Lock Tempo" and "Lock Vol.Pedal" on the RIG pages lock
  Performance,          // behind PERFORM's soft key Edit
  FixedFx,              // the first of the MK 2's eight fixed effects (kFixedFx): pages of RIG, each locked on its own
  EffectButton = FixedFx + 8,   // what I..IIII switch in this rig: locked along with it (RackEngine::lockButtons)
  Stack = EffectButton + 4,     // AMP and CABINET together: the page behind STACK held down
  Scales,                       // the rig's two user scales, behind the harmony effects' soft keys
  Count
};

struct LedState {
  uint32_t rgb = 0;     // display colour (0xRRGGBB); meaningful when on
  bool on = false;
  bool dim = false;     // on, but its section (STOMPS / EFFECTS) is off
};

// A list over the page: what BROWSE, TYPE and the rig page's first two soft keys go through (RackEngine fills it)
struct ListView {
  enum Kind { None, Names, Columns, Box } kind = None;
  struct Row { std::string text; bool heading = false, factory = false; };
  std::string title, count;                 // Names: the bar over the list; Box: the title
  std::array<std::vector<Row>, 3> rows;     // Names: [0], eight; Columns: category, type, preset, four each; Box: [0], six
  int sel = -1;                             // the row under the cursor (Columns: in all three)
  std::vector<Row> info;                    // Names: about that entry, in the box beside the list
  int key = 0;                              // Box: it opens under this soft key
  std::array<std::string, 4> soft;          // Names, Columns: the soft keys while it is open
  std::array<bool, 4> softOn{};
  std::array<uint8_t, 4> icon{};            // ...LcdState::softIcon
};

struct LcdState {
  bool noFirmware = true;          // nothing to show: FirmwareUi not loaded
  std::string message;             // shown instead of the pages when noFirmware or no rig
  bool home = true;                // rig/browse page vs. an edit page
  std::array<std::string, 4> softButton;
  std::array<bool, 4> softButtonOn{};
  std::array<uint8_t, 4> softIcon{};     // tab icon: 0 none, 1 filter (eye), 2 sort, 3 an empty box, 4 a ticked one
  ListView list;
  std::array<std::string, 9> chainTag;   // home: A B C D | stack | X MOD DLY REV
  std::array<std::string, 9> chainName;  // the effect type's full name ("" = empty slot; the amp: its tag) -- Rig Manager's chain strip
  std::array<bool, 9> chainOn{};
  std::array<bool, 9> chainEmpty{};      // no effect in that slot
  std::array<bool, 9> chainLocked{};     // module locked (kept across rig changes)
  bool fixedFx = false;                  // an MK 2: fixed effects before A and between MOD and DLY; the names of those that are on
  std::array<std::vector<std::string>, 2> fixedOn;
  std::string cabName;                   // Rig Manager's chain strip: the cabinet's tag (the chain arrays above only cover the amp)
  bool cabOn = true;
  int chainSel = -1;                     // edit page: the chain slot (0..8) of the open module, -1 = none (INPUT, OUTPUT ...)
  uint32_t tint = 0;                     // edit page of a stomp / effect slot: the effect type's colour (0xRRGGBB) the screen's
                                         // backlight takes on (as on the device); 0 = the usual white backlight
  std::string slotName;                  // edit page: "Stomp A" ... "Reverb", small, above the effect name
  bool locked = false;                   // edit page: the open module is locked
  std::string title;               // home: rig name; edit: module / effect type name
  std::string subtitle;            // edit: page "n/m"
  std::string info1, info2;        // home: rig author / date
  std::string symbols;             // home: "c" the tempo comes from the host, "*" a favourite
  std::array<std::string, 4> knobLabel, knobValue;
  int page = 0, pages = 1;         // edit page index / count
  bool dialog = false;             // a question / notice over the page (title + text, soft-button answers)
  std::string dialogTitle, dialogText;
  // a knob's value while it turns (front knobs that have no place on the page: GAIN, NOISE GATE, delay /
  // reverb, volumes, BROWSE): a box over the middle of the page; soft keys still work under it
  bool popup = false;
  std::string popupLabel, popupValue;
  // a soft knob of an edit page turning: the value shows in the box right of the name box, with the value the rig has
  // stored in brackets and a bar (popupBar 0..1, -1 = no bar: the full-width popup is used)
  std::string popupOrig;
  float popupBar = -1;
  bool plain = false;              // edit page of INPUT / OUTPUT / RIG / SYSTEM: no signal chain over the name box
  bool morphPage = false;          // ...but on RIG's Morph page: filled there are the modules with Morph values
  std::array<bool, 9> chainMorph{};
  std::string note;                // a line in the box beside the page's name
  std::array<bool, 4> knobMorph{}; // the parameter under that soft knob has a Morph value
  // PROFILER mode page (mode 4, RackEngine's Classic Profiling): state in the title box, a side note (Return
  // Level, time), the explanation / result text (may contain '\r' line breaks), soft-button tabs as usual
  bool profiling = false;
  std::string profTitle, profInfo, profText;
  bool edited = false;             // the rig has changes not stored yet
  // main mode (the mode knob): 0 off (screen dark), 1 tuner, 2 browser (the pages above), 3 performance,
  // 4 profiling (3 and 4 are not emulated: `message` says so)
  int mode = 2;
  bool tunerValid = false;         // tuner: a pitch was detected
  std::string tunerNote;           // "A", "C#" ...
  int tunerOctave = 0;
  float tunerCents = 0;
  // the device's tuner screen (2026-12-13): soft button 1 "Mute Signal" (Global/Tuner/TunerMute), 2 the display style
  // ("Bubble Tuner"), 4 "Tuner@Volume 0" (Global/Volume0TunerEnable), knob 1 "Reference Pitch" (Global/Tuner/MasterTune,
  // shown as "A= <440.0>"); tunerPhase (0..1) moves the bricks of the bubble tuner while the pitch is off
  bool tunerMute = true, tunerAtVolume0 = false;
  bool tunerBubble = true;         // soft key 2: true = the hatched tube with the bubble (photo 2), false = the bricks (photo 1)
  std::string tunerRef = "440.0";
  float tunerPhase = 0;
  // performance mode (mode 3) rig page: the performance and its five slots
  bool perfValid = false;
  std::string perfName, perfSource;
  int perfNumber = 0, perfCount = 0, perfActive = -1;
  std::array<std::string, 5> perfSlot;
  std::array<bool, 5> perfSlotEmpty{}, perfSlotOn{};
};

struct ProfilingView {
  bool valid = false;
  std::string title, info, text;
  std::array<std::string, 4> soft;
  std::array<bool, 4> softOn{};
};

struct PerformView {
  bool valid = false;
  std::string name, source;
  int number = 0, count = 0, active = -1;
  std::array<std::string, 5> slots;
  std::array<bool, 5> empty{}, on{};
  bool tempo = false;              // the performance's own tempo plays, not the rig's
};

struct PanelState {
  std::array<LedState, (size_t)Module::Count> moduleLed{};
  std::array<float, 3> tunerLed{};      // the three lights at the mode knob's TUNER position: flat, in tune, sharp (0..1)
  LcdState lcd;

  std::array<bool, 3> sectionMuted{};   // STOMPS, STACK, EFFECTS sections bypassed
  bool rigLoaded = false;
};

class PanelModel {
 public:
  void SetFirmware(const FirmwareUi* fw) { m_fw = fw; Rebuild(); }
  // nullptr: no rig (LCD says so). `bootStream` (the ARM->DSP stream the engine is given) seeds the
  // values of everything the rig file does not carry -- output volumes, EQs and other globals. `edits`: changes
  // of the rig that are not in its file; nothing is queued for the DSP (they are in the stream it gets). `modified`: so is
  // more than parameters (another profile, a pasted rig). `keepSteps`: it is the loaded rig after a step of UNDO / REDO.
  void SetRig(const KiprRig* rig, const std::vector<uint8_t>* bootStream = nullptr, const std::map<int, int>& edits = {}, bool modified = false,
              bool keepSteps = false);

  // ---- panel events ----
  void PressModule(Module m);               // open/close that module's page
  void PressExit() { m_open = m_open == Module::Scales ? m_scalesFrom : Module::Count; m_page = m_open == Module::Count ? 0 : m_scalesPage; Rebuild(); }
  void OpenScales(int page);                // from the page of the effect that uses them, and EXIT goes back there
  void PressOnOff() { ToggleModule(m_open); }   // the open module's on/off parameter
  bool ToggleModule(Module m);              // that module's, open or not; false: it has none (an empty slot)
  void PressPage(int dir);                  // -1 / +1
  void PressSoftButton(int i);              // toggle the parameter under soft button i (0..3)
  int OnValue(int nrpn) const;              // what a switch is set to: 1, but Rotary Speaker's Fast is 16383 (to the DSP 1 is still Slow)
  void TurnSoftKnob(int i, double delta);   // delta in full-scale units (1.0 = whole range)

  int StompTypeNrpn() const;                // NRPN of the open stomp slot's Type, -1 if none
  // The open stomp slot gets this effect type, with the firmware's default settings or (keep) the slot's own as they are -- an
  // empty slot has none, and gets switched on with its first effect. One step of UNDO; false: nothing changed.
  bool SetType(int type, bool keep = false);
  // The fixed effect whose RIG page is open, Module::Count if none; the parts RIG falls into in the Rig Manager: 0 its settings,
  // 1 the fixed effects before A, 2 those after MOD
  bool HasFixedFx() const { return Value(16135) == 4; }   // Global/DSPHardwareModel: an MK 2
  Module FixedFxPage() const { return fixedFxPage(m_page); }
  int RigPart() const { return rigPart(m_page); }
  int FirstPage(int rigPart) const;
  int Page() const { return m_page; }
  void SetPage(int p) { m_page = std::max(0, p); Rebuild(); }
  // Every knob and switch of the open module, whatever the LCD page (the Rig Manager shows them all at once). It is soft knob /
  // key index % 4 of page index / 4, so SetPage(index / 4) + the soft-knob calls act on it.
  struct ModuleControl { std::string label, value; double v01 = 0; bool on = false; int nrpn = -1, index = 0; };
  void ModuleControls(std::vector<ModuleControl>& knobs, std::vector<ModuleControl>& switches) const;
  Module OpenModule() const { return m_open; }

  // A module's parameters (its ProfMIDI unit: a stomp slot, amp, EQ, cabinet, input), as NRPNs in
  // unit order; empty for modules without one (output, rig).
  std::vector<int> ModuleUnit(Module m) const;
  // Writes several values as one undo step (undoable) or as plain changes (e.g. a locked module
  // re-applied after a rig change). False: they were that already.
  bool ApplyValues(const std::vector<std::pair<int, int>>& values, bool undoable);
  // A device setting (not part of the rig): written to the DSP, not an edit, not undoable.
  void SetGlobal(int nrpn, int v);
  // main mode and the tuner reading (see LcdState::mode)
  void SetMode(int mode, const std::string& message = std::string());
  void SetTuner(bool valid, int midiNote, float cents);
  // the INPUT / OUTPUT LED follows the level (RackEngine::updateLights); true when it changed. Rebuild keeps it.
  bool SetLevelLed(Module m, uint32_t rgb, bool on) {
    LedState& l = m == Module::Input ? m_inputLed : m_outputLed;
    const bool same = l.rgb == rgb && l.on == on;
    l = {rgb, on};
    if (!m_lockView) m_state.moduleLed[(size_t)m] = l;
    return !same;
  }
  bool SetTunerLeds(const std::array<float, 3>& v) { const bool same = v == m_state.tunerLed; m_state.tunerLed = v; return !same; }
  void Refresh() { Rebuild(); }   // the rig's strings changed under the model (a rename written to the file)
  void ToggleTunerStyle() { m_tunerBubble = !m_tunerBubble; Rebuild(); }   // soft key 2 of the tuner screen
  void ToggleTunerSharps() { m_tunerSharps = !m_tunerSharps; Rebuild(); }  // soft key 3: "C#" instead of "Db"
  bool TunerBubble() const { return m_tunerBubble; }
  bool TunerSharps() const { return m_tunerSharps; }
  void SetPerform(const PerformView& v) { m_perform = v; Rebuild(); }
  void SetProfiling(const ProfilingView& v) { m_profiling = v; Rebuild(); }
  // Modules shown as locked (kept across rig changes); drawn on the LCD.
  void SetLocked(const std::array<bool, (size_t)Module::Count>& locked);
  void SetLockView(bool on) { m_lockView = on; Rebuild(); }   // LOCK pressed: the modules' lights show which are locked
  // Rig Manager: the Amp page also carries Gain and the tone stack (Bass / Mid / Treble ...); the rack panel has them on the
  // GAIN knob and the EQ page
  void SetAmpWithEq(bool b) { if (m_ampWithEq != b) { m_ampWithEq = b; Rebuild(); } }
  // rig page soft-button tabs: the rig browser's filter, sort order and the two rig functions on the
  // device's browse page (delete, store snapshot); labels from the firmware
  void SetBrowseTabs(const std::array<std::string, 4>& tabs) { m_browseTab = tabs; Rebuild(); }
  // A page the engine fills itself (2026-11-21: the effect-button assignment page, RackEngine): shown instead of the
  // module page while open; its soft knobs / buttons are the engine's (SoftKnobNrpn / the button NRPNs are -1).
  struct CustomPage {
    bool open = false;
    std::string title, subtitle, note;
    std::array<std::string, 4> knobLabel, knobValue, soft;
    std::array<bool, 4> softOn{};
    std::array<double, 4> knob01{};   // the soft knobs' LED rings
  };
  void SetList(const ListView& v) { m_list = v; Rebuild(); }
  void SetCustomPage(const CustomPage& p) { m_custom = p; Rebuild(); }
  const CustomPage& Custom() const { return m_custom; }

  const PanelState& State() const { return m_state; }

  // ---- edits, undo / redo ----
  // Every parameter change made on the panel (SetValue) or by the host (SyncValue) since the rig was
  // loaded or stored, as nrpn -> value: what STORE writes into the rig file. Not the settings of the device (16000..16383: MASTER
  // VOLUME ...): kept with a rig or in a project's edits, an old volume came back with UNDO or the project (2026-12-24).
  const std::map<int, int>& Edits() const { return m_edited; }
  int Changes() const { return m_changes; }   // goes up with every such change
  // STORE wrote the edits into the rig file: they are what the file has now (LoadedValue)
  void ClearEdits() { for (const auto& kv : m_edited) m_loaded[kv.first] = kv.second; m_edited.clear(); m_modified = false; Rebuild(); }
  // The "E" of the home page: the rig differs from its file. Not by a locked module: it is the same in every rig.
  bool Edited() const;
  bool Modified() const { return m_modified; }
  // The value the loaded rig (with its boot stream) had when it was loaded or last stored, `def` if none: what a
  // double-click on a knob goes back to (2026-11-20)
  int LoadedValue(int nrpn, int def = -1) const { auto it = m_loaded.find(nrpn); return it == m_loaded.end() ? def : it->second; }
  bool CanUndo() const { return !m_undo.empty(); }
  int UndoNrpn() const { return m_undo.empty() ? -1 : m_undo.back().nrpn; }   // what UNDO / REDO would change
  int RedoNrpn() const { return m_redo.empty() ? -1 : m_redo.back().nrpn; }
  bool StepIsGroup(bool undo) const;   // it changes several parameters
  bool CanRedo() const { return !m_redo.empty(); }
  void Undo();
  void Redo();
  // A step that changes the whole rig (a pasted rig, another amplifier; UndoNrpn: kRigStep) stands in line with the others, but
  // is RackEngine's: what it keeps in it is the rig on the other side of the step.
  static constexpr int kRigStep = -2;
  void AddRigStep(std::shared_ptr<void> other);
  bool BackToRigStep();                           // forgets the steps after the last of them; false: there is none
  std::shared_ptr<void> MoveRigStep(bool undo);   // UNDO (REDO) of it: the step is one for REDO (UNDO) now
  std::vector<std::shared_ptr<void>> RigSteps() const;

  // ---- dialog: replaces the soft-button tabs and the page body until closed ----
  void ShowDialog(const std::string& title, const std::string& text, const std::array<std::string, 4>& buttons);
  void CloseDialog() { m_dialog.open = false; Rebuild(); }
  void ShowPopup(const std::string& label, const std::string& value, const std::string& orig = std::string(), float bar = -1) {
    m_popup = {true, label, value, orig, bar};
    Rebuild();
  }
  void HidePopup() { m_popup.open = false; Rebuild(); }
  bool PopupOpen() const { return m_popup.open; }
  bool DialogOpen() const { return m_dialog.open; }
  int SoftKnobNrpn(int i) const { return i >= 0 && i < 4 ? m_knobNrpn[(size_t)i] : -1; }
  int SoftButtonNrpn(int i) const { return i >= 0 && i < 4 ? m_buttonNrpn[(size_t)i] : -1; }
  // The keys of our own pages that are no parameters ("action" items): which one is under soft key i ("" = none), and how it looks,
  // which RackEngine answers -- also for a page's title (text: LcdState::note) and "Home" (text: LcdState::symbols)
  const std::string& SoftAction(int i) const { return m_action[(size_t)i]; }
  struct KeyLook { bool on = false; uint8_t icon = 0; std::string label, text; };   // label: instead of the page's; text: in the place of the knob under it
  std::function<KeyLook(const std::string&)> keyLook;
  const std::map<int, std::string>* stringEdits = nullptr;   // RackEngine's: the names that are not in the rig's file yet
  bool CanToggleOnOff() const { return OnOffNrpn(m_open) >= 0; }   // the open module has an on/off switch
  bool OpenModuleOn() const { return ModuleOn(m_open); }
  bool ModuleOn(Module m) const { const int n = OnOffNrpn(m); return n >= 0 && Value(n, 0) != 0; }
  double SoftKnobValue01(int i) const;
  double Norm01(int nrpn, int value) const;   // a value of that parameter as a knob position 0..1
  const ParamFormat* SemitoneFormat(int nrpn) const;   // the format of a parameter whose knob goes step by step, else null
  bool CanMorph(int nrpn) const;              // the firmware can morph it
  std::map<int, int> MorphTargets() const;    // parameter -> its Morph value (a value of the model under kMorphId), where it has one
  double Knob01(int nrpn) const;
  bool Liquid() const { return Value(kAmpType) > 1; }   // the rig is a Liquid Profile
  // As the device shows it, the amp's own knobs in the scale of a Liquid Profile's amp model
  std::string Format(const std::string& path, int value, bool* exact = nullptr) const { return m_fw->formatValue(m_fw->ampScale(path, Value(kAmpType)), value, exact); }

  // (nrpn, 14-bit value) writes the DSP should receive, in order; clears the queue.
  std::vector<std::pair<int, int>> TakePendingWrites();

  int Value(int nrpn, int def = 0) const;   // current 14-bit value
  // What the panel shows: the value morphed to the current Morph position where the rig has a Morph target for it (2026-12-13:
  // the LCD and knobs kept showing the rig's own value while the sound morphed), else Value(). Value() stays the rig's value:
  // it is what STORE writes and what the morph is computed from.
  int ShownValue(int nrpn, int def = 0) const { auto it = m_morphShown.find(nrpn); return it == m_morphShown.end() ? Value(nrpn, def) : it->second; }

  void SetMorphShown(const std::map<int, int>& shown) { if (shown == m_morphShown) return; m_morphShown = shown; Rebuild(); }
  const std::map<int, int>& Values() const { return m_values; }   // all of them (Rig Manager link)
  void SetValue(int nrpn, int v);           // updates the model and queues the write
  void EndMorph(int nrpn);                  // SetValue has just taken it past its Morph value: that goes, in the same undo step
  void SyncValue(int nrpn, int v);          // updates the model only (the value reached the DSP another way)
  // A value the DSP reported (DSP -> ARM): the model only, never written back. `edit`: it changes the rig
  // (a new profile's amp parameters), so STORE writes it.
  void Receive(int nrpn, int v, bool edit);
  // A panel write that turned out to be a device setting kept elsewhere (RackEngine's pedal links): not an edit of
  // the rig, not an undo step
  void ForgetEdit(int nrpn);

 private:
  void Rebuild();
  int StompSlot(Module m) const;            // 1..8 for stomp modules, 0 otherwise
  int modelAt(int type) const;
  int TypeOf(Module m) const;               // effect type id in a stomp slot, 0 if empty/not a stomp
  int OnOffNrpn(Module m) const;            // a module's on/off NRPN, -1 if none (or an empty slot)
  std::string ViewIdFor(Module m) const;
  std::string SlotPath(const std::string& viewParam, int slot) const;
  Module fixedFxPage(int page) const;
  int rigPart(int page) const { const Module m = fixedFxPage(page); return m == Module::Count ? 0 : (int)m - (int)Module::FixedFx < 6 ? 1 : 2; }
  bool ItemVisible(const ViewItem& it, int slot) const;
  const ViewItem* SyncToggle(const View* v) const;
  void CollectPage(std::vector<const ViewItem*>& knobs, std::vector<const ViewItem*>& buttons, int& pages) const;

  const FirmwareUi* m_fw = nullptr;
  const KiprRig* m_rig = nullptr;
  std::map<int, int> m_values;                 // nrpn -> 14-bit value
  std::map<int, int> m_morphShown;             // nrpn -> value at the Morph position (display only; empty at position 0)
  std::map<int, int> m_loaded;   // the rig's values as loaded / last stored (LoadedValue)
  std::vector<std::pair<int, int>> m_pending;
  Module m_open = Module::Count;               // Count = home page
  int m_page = 0;
  Module m_scalesFrom = Module::Count;   // OpenScales
  int m_scalesPage = 0;
  std::array<int, 4> m_knobNrpn{{-1, -1, -1, -1}}, m_buttonNrpn{{-1, -1, -1, -1}};
  std::array<std::string, 4> m_buttonPath;   // the parameter path of that key
  std::array<std::string, 4> m_buttonList;   // a "modeselection" soft key: the id of its value list (the key steps through it), else empty
  std::array<std::string, 4> m_action;
  PanelState m_state;
  std::array<std::string, 4> m_browseTab;
  std::array<bool, (size_t)Module::Count> m_locked{};
  std::set<int> m_lockedNrpns;                 // their parameters
  bool m_lockView = false;
  bool m_modified = false;
  bool m_ampWithEq = false;
  int m_mode = 2;
  PerformView m_perform;
  CustomPage m_custom;
  ListView m_list;
  std::array<double, 4> m_semitoneAcc{};   // soft-knob movement of a pitch parameter not yet a whole semitone
  ProfilingView m_profiling;
  struct { bool open = false; std::string label, value, orig; float bar = -1; } m_popup;
  std::string m_modeMessage;
  struct { bool valid = false; int note = 0; float cents = 0; } m_tuner;
  float m_tunerPhase = 0;
  bool m_tunerBubble = true, m_tunerSharps = false;
  LedState m_inputLed, m_outputLed;

  struct Change { int nrpn, before, after; double at; int group; std::shared_ptr<void> rig = {}; };   // group != 0: undone together
  int m_group = 0, m_groupNext = 1;   // current undo group (ApplyValues), 0 = none
  void apply(int nrpn, int v, bool record, bool edit = true);
  int inRange(int nrpn, int v) const;
  std::map<int, int> m_edited;
  int m_changes = 0;
  std::vector<Change> m_undo, m_redo;
  struct Dialog { bool open = false; std::string title, text; std::array<std::string, 4> buttons; } m_dialog;
};

}  // namespace kernamp
