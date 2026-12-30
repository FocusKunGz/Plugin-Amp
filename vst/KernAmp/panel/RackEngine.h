// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Zamphenom and KernAmp contributors. GPLv3 or later (see LICENSE).
//
// RackEngine: everything between the front panel and the DSP engine, without iPlug2 -- so the plugin
// and the headless end-to-end tests (tests/rack_e2e.cpp) run the very same code:
//   - engine lifecycle: per-instance engine created at the first audio block, background (or offline, synchronous) warm-up, the ready
//     flag, abortable warm-up, and a teardown that waits for in-flight audio blocks;
//   - the rig: firmware resources (FirmwareUi), .kipr parsing / stream building, the panel model;
//   - panel writes: model -> host-parameter mirror (callback) or the lock-free SPSC ring -> audio thread;
//   - the rack controls' mapping onto the model, and debounced rig browsing.
//
// Threads: "UI" methods run on one UI/main thread; BeginBlock/EndBlock/DrainWrites on the audio thread.
#pragma once

#include "FirmwareUi.h"
#include "KemperCore.h"
#include "Kipr.h"
#include "PanelModel.h"
#include "PerfBank.h"
#include "Performances.h"
#include "RackControls.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

class KemperCore;

namespace kernamp {

struct RackSettings {
  std::string segDir;   // DSP segments (BYOF)
  std::string fwDir;    // unpacked update (X/, CPUV2/)
  std::string rigPath;  // .kipr/.krig, or a pre-converted .stream
  std::string model = "MK2";   // "MK1" / "MK2": which Profiler generation the ARM side behaves like
};

// What the DSP is doing: a snapshot the audio thread takes every ~100 ms (seqlock; any thread reads it).
struct DspInfo {
  bool running = false;           // an engine is warmed up and rendering
  uint64_t frames = 0;            // DSP audio frames (44.1 kHz) since boot
  uint64_t instructions = 0;      // instructions executed since boot
  double mips = 0;                // instructions per second of audio, millions
  double load = 0;                // time spent rendering / real time of the audio rendered (1.0 = 100 %)
  uint64_t rigLoadedFrame = 0, spinSkips = 0;
  size_t lookahead = 0;                 // Live mode: frames the main output is handed out early (0 = off)
  uint64_t lookaheadMismatches = 0;     // ...frames whose early sample was not what was played (should stay 0)
  uint64_t overruns = 0;                // blocks that took longer to render than the audio they produced (a dropout in the host)
  double worstBlock = 0;                // the slowest block so far, render time / its real time (1.0 = 100 %)
  KemperCore::Registers regs{};
};

// The engine settings the plugin runs the DSP with (fixed; see warm()).
struct DspConfigInfo {
  uint32_t entry, spinSkip, instrPerFrame, msgGap, msgGapSmall;
  int jitAfterFrame;
  double sampleRate;
};

class RackEngine {
 public:
  enum Status { kNotConfigured = 0, kWarming = 1, kReady = 2, kInUse = 3 /* unused since 2026-11-19 (one engine per instance) */, kFailed = 4 };
  // UI thread: offered every model write first; return true if a host parameter took it (that parameter
  // then reaches the DSP through its own path), false to send it through the ring.
  using Mirror = std::function<bool(int nrpn, int value)>;

  RackEngine();
  ~RackEngine();

  // ---- UI thread ----
  // Tear down the engine (if any), load firmware resources + rig, and let the next audio block claim
  // and warm a fresh engine.
  // session: what Session() gave, taken back before the rig loads; empty = a new device.
  void Configure(const RackSettings& s, const std::string* session = nullptr);
  void Rebuild(RackSettings s);   // for another model, segment folder or firmware: what plays goes on, with its changes; s.rigPath if nothing does
  void DropPendingRig();          // a project is opened: not the rig (or list entry) chosen just before
  // What the device keeps when it is switched off, as text: its own settings, the locks (with what is locked), the soft keys
  // of the tuner and of the list windows, and the performance slot in PERFORM mode. `project`: also the rigs that are not stored
  // yet as they are now (what a project has beside its list of changed values).
  std::string Session(bool project = false) const;
  // Another rig (Idle: the panel, PERFORM slots, Rig Manager, MIDI program changes) -- 2026-11-20: into the
  // RUNNING engine, the way the real device changes rigs: the firmware crossfades from the old rig to the new
  // one ("Rig Change Crossfade Time", Browse and Performance mode) and lets DLY / REV tails spill over. No gap;
  // the new rig plays ~75 ms after the next audio block (the paced SHI feed), and from ~100 ms it matches a
  // freshly warmed engine (residual -45..-50 dB, < -60 dB after 1 s; research/rigswitch_probe.cpp). Until
  // 2026-11-20 every rig change re-warmed a new engine: ~1.5 s of silence. Falls back to Configure when the
  // engine is not ready, the segments / firmware data / model change, or the rig cannot be changed this way.
  // Returns true if the rig was changed live.
  bool ChangeRig(const RackSettings& s);
  uint32_t LiveRigChanges() const { return m_liveChanges; }   // UI: how many rig changes went live (tests, DSP Info)
  // Live mode (2026-11-19): the engine hands the main output out kLiveLookahead frames early, read from the
  // firmware's transmit ring (KemperCoreConfig::outputLookahead) -- the DSP's own latency drops from 193 to 129
  // frames (4.4 -> 2.9 ms), bit-exact (research/latency_probe). Audio thread, every block before rendering:
  // SetLiveMode, then the engine follows at once (KemperCore::setOutputLookahead, no re-warm; the output steps
  // by 64 frames once when it changes).
  static constexpr size_t kLiveLookahead = 64;
  void SetLiveMode(bool on) { m_live.store(on, std::memory_order_relaxed); }
  bool LiveMode() const { return m_live.load(std::memory_order_relaxed); }
  // The plug-in's gain after the DSP, on every output: 5.0 on MASTER VOLUME plays as loud as the DSP's 8.6 did, where it started
  // until 2026-12-24 (warm). VolumeNow: a volume (IsVolume) set back then -> the position that is as loud with this gain.
  static constexpr double kMakeupDb = 8.69;
  static bool IsVolume(int nrpn) { return nrpn >= 16256 && nrpn < 16260; }   // Main, Headphone, Monitor, Direct
  static int VolumeNow(int v);
  // Tear down; the next block may claim again. The next engine plays the same rig AND every panel change
  // the old one had been sent (host deactivation, e.g. around an offline export) -- see warm().
  void Release();
  const RackSettings& Settings() const { return m_settings; }
  PanelModel& Model() { return m_panel; }
  const PanelModel& Model() const { return m_panel; }
  const FirmwareUi& Firmware() const { return m_fw; }
  bool HaveRig() const { return m_haveRig; }
  const KiprRig& Rig() const { return m_rig; }   // the loaded rig (valid while HaveRig())
  const std::string& Error() const { return m_error; }
  int GetStatus() const { return m_status.load(std::memory_order_relaxed); }
  // An audio block has claimed the engine since the last (re)configure: the warm-up runs. kWarming without it means
  // no audio arrives at all (the standalone app's device did not start, a host that does not process yet).
  bool AudioStarted() const { return m_isOwner.load(std::memory_order_relaxed); }

  void Flush(const Mirror& mirror);                 // model writes -> mirror or ring
  // Call regularly (plugin OnIdle). Pushes writes the ring had no room for; applies a debounced rig
  // step once input has been still for `settleMs`. Returns true if it re-configured.
  bool Idle(int settleMs = 250);
  void StepRig(int dir);                            // RIG left / right: choose the target only
  void StepRigGroup(int dir);                       // RIG up / down: the first rig of the next / this or the previous group
  const std::string& PendingRig() const { return m_pendingRig; }
  // Rig browser: the rig folder filtered and sorted the way the rig page's first two soft buttons
  // show. Values are the firmware's "Repository/Rigs Filter" / "Repository/Rigs Sorter" codes.
  std::vector<std::string> BrowseList() const;
  std::string BrowseFolder() const { return browseFolder(); }   // the rig folder the browser shows
  int RigFilter() const { return m_filter; }
  int RigSort() const { return m_sort; }
  void CycleRigFilter();
  void CycleRigSort();
  void SetRigFilter(int code);
  void SetRigSort(int code);
  void SelectRig(const std::string& path, bool debounce = false);   // load this rig (rig manager); applied by Idle

  // The names of the PROFILER's owner and of the device (SYSTEM > Edit Owner; Rig Manager sees them too, net/RmDevice.h). A rig is
  // a favourite when its tag names the owner -- or kOwner, what both are until they are typed -- and in the view My Rigs when he
  // is its author.
  static constexpr const char* kOwner = "KernAmp";
  void SetNames(const std::string& owner, const std::string& device);   // "": kOwner
  const std::string& Owner() const { return m_owner; }
  const std::string& DeviceName() const { return m_device; }
  bool TakeNamesChanged() { const bool c = m_namesChanged; m_namesChanged = false; return c; }
  struct RigInfo {   // what the browser sorts and filters by, read from each rig file once
    std::string name, author, date, comment, amp, ampTag, cabTag;   // amp = "ampTag/cabTag" (the sort key)
    int gain = -1, category = 0;   // Stack/Amp/Gain, Patch/Category1 (1 guitar, 2 bass, 3 acoustic)
    bool favourite = false;
  };
  const RigInfo& Info(const std::string& path) const { return rigInfo(path); }
  RigInfo InfoOf(const std::vector<uint8_t>& kipr) const;   // the same for a rig held in memory (a performance slot)

  // Rig files (the plugin's equivalent of the device's rig pool, a folder of .kipr / .krig):
  // StoreRig writes the loaded rig with every panel edit since it was loaded -- over the file (the
  // previous version is moved to <folder>/Trash) or as a new file. StoreSnapshot writes the same into
  // <folder>/Snapshots/<name> <date time>. DeleteRig moves the file to <folder>/Trash and selects the
  // next rig (`path`: another rig file than the loaded one, which goes on playing). All return false (and leave files
  // alone) without a loaded .kipr/.krig rig. `name`: the new rig's.
  bool StoreRig(bool asNew, std::string* written = nullptr, const std::string& name = std::string());
  bool StoreSnapshot(std::string* written = nullptr);
  bool DeleteRig(std::string* movedTo = nullptr, std::string path = std::string());
  // Copies every rig (.kipr / .krig, also in folders below) from `srcDir` into the rig folder; see the .cpp. `srcDir` may be one rig file.
  struct ImportResult { int imported = 0, skipped = 0, failed = 0; std::string error, last; };   // last: the last rig copied or already there
  ImportResult ImportRigFolder(const std::string& srcDir);
  // Copies a performance file (.kipf / .kperformance, any name) into the first empty performance position.
  // Returns the position (1..125), 0 on failure (`err` says why).
  int ImportPerformanceFile(const std::string& path, std::string& err);
  bool CanStore() const { return m_haveRig && !m_rigBytes.empty() && !m_prof.before && !IsPerfPath(m_settings.rigPath); }
  // A loaded performance slot is stored back into that slot: STORE in performance mode (2026-11-19). WriteKipr with the
  // panel edits and string edits, then the performance is written (editPerf): one of the device's 125 (PerfBank, the
  // positions Rig Manager syncs) into <rig folder>/Performances, one read from a .kipf / .kperformance file into that file.
  bool CanStoreSlot() const { return m_haveRig && !m_rigBytes.empty() && !m_prof.before && IsPerfPath(m_settings.rigPath) && (m_loadedBankId > 0 || !m_loadedPerfFile.empty()); }
  bool StoreSlot(std::string* what = nullptr);
  // Rig Manager's "store into a performance slot" (MIDI3 Performance/Target Bank + Target Slot for Store As,
  // then Actions/Execute 11): the loaded rig with its edits into slot `slot` of the performance at library
  // position `index`. If that is the loaded slot it is StoreSlot; otherwise the loaded rig and its edits stay as they are.
  // `path` (2026-12-23): that rig file instead, as it is on disk; a slot that is playing changes to it. The slot is switched
  // on, and is named after the rig unless it has a name of its own (the device's rule); so is a performance nobody used yet.
  bool StoreRigToSlot(int index, int slot, std::string* what = nullptr, const std::string& path = std::string());
  // The Rig Manager's performance pages (2026-12-23). `index` = the position in Performances(). All are written at once, the
  // performance as it was goes to Trash; false / -1 / "" = not done.
  int LoadedPerformance() const;                              // the loaded rig is a slot of this performance, -1 = of none
  int LoadedSlot() const { return IsPerfPath(m_settings.rigPath) ? m_settings.rigPath.back() - '0' : -1; }
  bool MoveSlot(int index, int from, int to, bool copy);      // the two slots trade places, or `to` becomes a copy of `from`
  bool ClearSlot(int index, int slot);
  std::string ExportSlot(int index, int slot);                // the slot's rig as a new file in the rig folder: its path
  int UnusedPerformance();                                    // the first position nobody uses, -1 = all 125 are used
  int DuplicatePerformance(int index);                        // into that one: its position
  // A copy for someone else, where the user says: a rig's file, a performance as Rig Manager exports one (.kperformance)
  bool ExportRig(const std::string& rig, const std::string& to);
  bool ExportPerformance(int index, const std::string& to);
  bool InitPerformance(int index);                            // no rigs, name and settings as the device creates one
  bool MovePerformance(int from, int to);                     // the others move up (bank performances: the order is the bank's)
  bool SetPerformanceString(int index, int id, const std::string& text);   // 16384 name, 16385.. slot names, 16407 comment, 16408 author
  bool SetPerformanceValues(int index, const std::map<int, int>& values);  // its settings, by the numbers of PerfBank::MetaValue
  bool ToggleSlot(int index, int slot);                       // a slot that is off is not loaded by a pedal; slot 0 is always on
  bool MidiOutOn(int device) const { return m_own.at(kMidiOut + device) != 0; }   // SYSTEM's "Send to A" / "B"
  // Rig Manager selects a performance / slot (Performance/Index, Performance/SlotIndex): performance mode,
  // that position, that slot (an empty slot is only selected, nothing loads).
  void SelectPerformance(int index, int slot);
  // The performance bank changed on disk (Rig Manager stored a performance, a slot or the order): the
  // performance view is refreshed; a loaded slot keeps pointing at its performance when the order changed,
  // and reloads when its rig changed and the panel has nothing unsaved (edits would be lost otherwise).
  void PerformancesChanged();
  // A string tag of the loaded rig changed in Rig Manager's editor (tag 1 [4, id, text]: name 1, author 2,
  // comment 4, amp / cab tags 0x10.. / 0x20..; 2026-11-19). Kept like a panel edit of the device's edit
  // buffer and written by the next StoreRig / StoreSnapshot (WriteKipr); dropped when another rig loads.
  // False if the loaded rig file has no such string (WriteKipr would not add it).
  bool SetRigString(int id, const std::string& text);
  std::string RigName() const;                  // the loaded rig's name, with an unsaved rename
  bool RenameRig(const std::string& name);      // the loaded rig: written into its file at once (a slot rig: kept for STORE)
  // A string tag of a rig file (1 name, 2 author, 4 comment, 5 favourite: the name of whose favourite it is), written at
  // once; the old file goes to <folder>/Trash.
  bool SetRigFileTag(const std::string& path, int id, const std::string& text, std::string& err);
  std::string PerformanceName() const;          // the selected performance (PERFORM mode)
  bool RenamePerformance(const std::string& name);   // written at once (the old file goes to Trash)
  const std::map<int, std::string>& RigStringEdits() const { return m_stringEdits; }

  // ---- performance mode ----
  // A slot rig is addressed as "perf:<performance index>/<slot 0..4>" (a RackSettings::rigPath like a
  // file). The library: the factory performances in <fwDir>/F/factory.db plus .kipf files in the rig folder.
  static bool IsPerfPath(const std::string& p) { return p.compare(0, 5, "perf:") == 0; }
  // A rig Rig Manager sent to play without storing ("preview:<n>", 2026-11-20): from RM's local library or Rig
  // Exchange, i.e. not in the device's rig list. Like a performance slot it is not a file: the rig browser keeps
  // its folder, the config and the project keep the last rig file. STORE stores it as a new rig in that folder.
  static bool IsPreviewPath(const std::string& p) { return p.compare(0, 8, "preview:") == 0; }
  static bool IsFilePath(const std::string& p) { return !p.empty() && !IsPerfPath(p) && !IsPreviewPath(p); }
  // UI: play `kipr` (a rig file's bytes) without storing it; the rig changes on the next Idle (live, like any rig
  // change). Returns the rig path it will have ("preview:<n>"), empty if `kipr` is not a rig.
  std::string PreviewRig(const std::vector<uint8_t>& kipr);
  // An effect dragged in the iPad's app: a stomp preset as a MIDI file, into slot 1..8 (A B C D X MOD DLY REV). One UNDO step.
  bool LoadStompFile(int slot, std::vector<uint8_t> file);
  // Amp / cabinet profiles of the rigs in the browse folder, one per distinct name (path of the first rig that has it), by name.
  // SwapProfile(path, m): the loaded rig takes over that rig's AMP, CABINET or STACK -- profile, names and settings, as COPY there and
  // PASTE here would do. An unsaved change of the rig (STORE, UNDO). 2026-12-19, with the settings since 2026-12-23.
  std::vector<std::pair<std::string, std::string>> ProfileChoices(bool cab) const;   // (name, rig path)
  bool SwapProfile(const std::string& srcPath, Module m);
  // Presets of the open module (or m) -- an effect slot, AMP, CABINET, STACK (both), INPUT, OUTPUT or the user scales: the user's
  // own (<rig folder>/Presets), then those of the firmware (the tables of its F/factory.db), by name. An effect slot has them for
  // one effect type after the other, each under a heading, the type's default settings. Loading one is one step of UNDO. False:
  // not possible (Error()).
  struct Preset {
    int type = 0;                        // effects
    std::string name, file;              // file: one of the user's own, a rig file
    std::vector<uint8_t> rig;            // the firmware's: a rig file with that module only
    bool loaded = false;                 // the one loaded last, if the slot still has that effect
    bool isDefault() const { return file.empty() && rig.empty(); }
  };
  std::vector<Preset> Presets(Module m = Module::Count);
  bool LoadPreset(const Preset& p, Module m = Module::Count);
  bool CanStorePreset() const;           // there is something in the open module that can be a preset
  bool StorePreset(const std::string& name);   // it becomes a new one of the user's
  const PerformanceLibrary& Performances();
  // PERFORM mode: a MIDI Program Change picks a slot. Every slot has a fixed address: bank 1..5 (Bank Select LSB, CC 32)
  // and program 0..127, counting the slots in order (performance 1 slot 1 = bank 1 / program 0 ... performance 125
  // slot 5 = bank 5 / program 112). Like the device, a slot without a rig is not loaded. false = nothing happened.
  // nearest (KernAmp passes true everywhere; the default false is the device's behaviour): a program that lands on an empty slot loads the closest filled slot of that performance
  // (ties: the lower one), and one past the last performance lands on the last performance, instead of doing nothing.
  bool SelectPerformanceProgram(int program, bool nearest = false);
  void StepPerformance(int dir);   // RIG up / down, BROWSE: the next performance (debounced), its first slot
  void StepSlot(int dir);          // RIG left / right: the slot (loads at once)
  int PerformanceIndex() const { return m_perfIndex; }
  int SlotIndex() const { return m_perfSlot; }
  // COPY / PASTE (module on an edit page, whole rig on the rig page) and LOCK (the module is the same in every rig from now on:
  // "global", manual 14.2 p. 38; the Browser and PERFORM have their own locks). Public for the tests.
  bool Copy();
  bool Paste();
  bool CanPaste() const;
  bool MoveEffect(Module from, Module to, bool copy);   // two effect slots trade their effects, or `to` gets a copy (one undo step)
  void ToggleLock();   // the open module (in the Rig Manager the fixed effects before A are one, and those after MOD)
  void ToggleLock(Module m);
  bool IsLocked(Module m) const { return m_lock[lockSet(m_settings.rigPath)].count(m == Module::Eq ? Module::Amp : m) != 0; }
  // Mode knob: 0 off, 1 tuner, 2 browser, 3 performance, 4 profiling. Tuner selects the DSP's tuner
  // (Global/Tuner/TunerSelected -- the DSP then applies its TunerMute setting itself) and shows what it
  // reports on the LCD.
  void SetMode(int mode);
  int Mode() const { return m_mode.load(std::memory_order_relaxed); }
  // PERFORM mode, or the tuner opened over it, or the device switched off in it: a slot stays loaded, and MIDI goes on choosing slots
  bool Performing() const { return Mode() == 3 || (Mode() < 2 && IsPerfPath(m_pendingRig.empty() ? m_settings.rigPath : m_pendingRig)); }
  void InputClipped() { m_inClip.store(true, std::memory_order_relaxed); }   // audio thread: the input is over full scale

  // DSP status for an info page (any thread)
  DspInfo GetDspInfo() const;
  static DspConfigInfo GetDspConfig();
  bool TakeRedraw() { const bool r = m_redraw; m_redraw = false; return r; }   // panel state changed in Idle
  int BrowsePos() const { return m_browsePos; }

  // Rack controls -> model.
  void HandleKnob(RackKnob k, double delta);
  // Double-click on a knob (2026-11-20, owner's request): its parameter back to the value of the loaded rig (as loaded or
  // last stored; an undoable edit), or for a device setting without one, the firmware's default.
  void ResetKnob(RackKnob k);
  double KnobValue(RackKnob k) const;   // 0..1
  void HandleButton(RackButton b);                   // what a key does at once; a module's key opens and closes its page
  // The keys of the panel as they go down and up (manual 14.2 p. 22-38): a module's key switches the module, held it opens the
  // page; RIG held makes the rig a favourite, TAP held is the beat scanner; LOCK waits for the keys of the modules to lock.
  void KeyDown(RackButton b);
  void KeyUp();
  void PanelClosed() { KeyUp(); setLockMode(false); closeList(); if (m_panel.OpenModule() == Module::Performance) m_panel.PressExit(); }
  bool TextWanted(std::string& text);                // see RackHost
  void TextEntered(const std::string& text);
  float ButtonLight(RackButton b) const;            // see RackHost::ButtonLight
  // The LCD shows a turned knob's value for a moment (LcdState::popup); HandleKnob does it for the knobs
  // it owns, the plugin for GAIN / VOLUME. FormatValue: the parameter's value the way the device shows it.
  void ShowKnobValue(const std::string& label, const std::string& value, const std::string& orig = std::string(), float bar = -1);
  // MIDI from a floorboard, UI thread (the plug-in hands the audio thread's messages over). The device's CC map
  // (KEMPER PROFILER MIDI Parameter Documentation 14.2, "MIDI Commands"): module switches 16-29, TAP 30, rotary speed /
  // delay infinity / freeze 33-35, performance and rig selection 47-54, Panorama 10, Delay / Reverb Mix and Feedback /
  // Time 68-71, Monitor Volume 73, the pedals 1 / 4 / 7 (wah / pitch / volume, sendPedal) and 11 (morph), the morph
  // button 80. Through the same model writes as the panel keys and knobs. True if `cc` is handled here; 31 (Tuner: the
  // mode knob) and 72 (Gain: a host parameter) are the plug-in's. Not done: Beat Scanner, performance scrolling, morph
  // by repeated slot presses (50-54), effect buttons 75-78, looper (81, 82).
  bool HandleMidiCC(int cc, int value);
  void HandleRemoteController(int cc, int value);   // from Rig Manager: 14 bits, and a key always has its release (no pedal setting applies)
  void MidiSeen(bool program) { m_midiAt[program] = std::chrono::steady_clock::now(); }   // a program / control change came in: shown on the home screens
  // An NRPN write (CC 99/98 address, 6/38 or 119 value; the documented addresses are the model's numbers): like a
  // parameter write from Rig Manager -- a rig edit below the device globals, a device setting from there on
  void HandleMidiNrpn(int nrpn, int value);
  // The DSP's looper: its state as the DSP reports it (System/LooperState 15914: 0 Empty, 1 Stopped, 2 Trigger,
  // 3 Overdub, 4 Playback, 5 First Recording -- System.xml LooperStateList), -1 before the first report
  int LooperState() const { return m_looperState; }
  // Effect buttons I-IIII (2026-11-21; the Remote / Stage keys, here in the plug-in's bottom bar and on CC 75-78):
  // press / release; the assignment page (the LCD: soft knob n = target n from the firmware's target list, soft
  // button n = its Thru / Toggle, a module key adds / removes that module's on / off, EXIT closes); the key's LED
  // (the firmware's FlbSlotOnOff: target 1's state, in the module's colour; nothing assigned: module A..D's LED).
  void EffectButton(int index, bool press) { effectButton(index, press); }
  void OpenEffectButtonPage(int index);   // the same index again closes it
  int EffectButtonPage() const { return m_fxPage; }
  struct FxLed { bool on = false; uint32_t rgb = 0; std::string what; };   // what: short name of what it switches ("DLY")
  FxLed EffectButtonLed(int index) const;
  // The key's menu (2026-12-22): what it can switch in this rig -- every module, the functions the loaded effects have
  // (freeze, infinity, rotary speed), and whatever else it has already -- and the pick. AssignEffectButton: only
  // `nrpn` from now on (0: nothing, module A..D again); also: next to what it does now, or no longer. A rig edit.
  struct FxChoice { int nrpn = 0; std::string name; bool on = false; };
  std::vector<FxChoice> EffectButtonChoices(int index) const;
  void AssignEffectButton(int index, int nrpn, bool also);
  bool TunerAtVolume0() const { return m_panel.Value(nrpn("Global/Volume0TunerEnable"), 1) != 0; }
  int MorphPosition() const { return m_morphPos; }
  bool EditMorphTarget(int nrpn, double delta01);   // UI: Option + soft knob in the Rig Manager: moves the parameter's Morph value
  // The amp's "Restore Gain", "Restore Model", "Restore EQ" and "Burn", a cabinet's "Restore Reso." (manual 14.2 p. 103)
  void RestoreProfile(const std::string& what);
  void SetMorphPosition(int p) { m_morphRamp.on = false; setMorph(p); }   // UI: the Rig Manager's morph bar   // 0 = the rig's sound, 16383 = its morph sound
  // Pedal links (SYSTEM page; the firmware's System/MIDI/VolumePedal_to_Wah, PitchPedal_to_Wah, Morph_to_Wah,
  // Morph_to_Pitch). As a 4-digit string for the config ("0011" = the firmware's defaults); "" = defaults.
  void SetPedalLinks(const std::string& links);
  std::string PedalLinks() const;
  bool TakePedalLinksChanged() { const bool c = m_linksChanged; m_linksChanged = false; return c; }
  int Pedal(int id) const { return id == 1 ? m_pedal[0] : id == 4 ? m_pedal[1] : id == 7 ? m_pedal[2] : -1; }
  static int Midi7To14(int v) { return v <= 64 ? v * 128 : 8192 + ((v - 64) * 8191 + 31) / 63; }   // 64 -> 8192, 127 -> 16383
  std::string FormatValue(const char* path, int value) const;
  std::string knobText(RackKnob k, int value) const;
  double TempoBpm() const;                          // the tempo that plays: the performance's or the rig's

  // ---- host tempo (DAW sync) ----
  // While following is on and the host reports a tempo, the rig tempo (Patch/Tempo, which the DSP's tempo
  // synced effects use) follows the host, the way the device follows MIDI clock: the audio thread sends it
  // to the engine at once (SendHostTempo -- also covers offline renders and a freshly warmed engine, whose
  // rig stream just set the rig's own tempo), and FollowHostTempo (UI) shows it in the model and undoes a
  // tempo edited by hand. TAP then only moves the beat; with the transport running the TAP key flashes on
  // the host's beats. Not a rig edit, not undoable.
  void SetFollowHostTempo(bool on) { m_followHost.store(on, std::memory_order_relaxed); }
  // A pedal whose switch latches (one message per press, 127 and 0 in turn): CC 80 (morph) and CC 75-78 (effect buttons)
  // switch on / off with the value; CC 50-54, a slot or rig each, count every message as a press
  void SetLatchPedal(bool on) { m_latchPedal = on; }   // UI thread
  // MIDI TAP where a long press opens the tuner (KernAmp::HandleTap): MidiTap = one whole tap, no beat scanner while it is held;
  // DropTap: it was the beginning of a long press -- a tap switches the tempo of the rig on, that is taken back
  void MidiTap();
  void DropTap();
  void SetSoftTap(bool on) { m_softTap.store(on, std::memory_order_relaxed); }   // TAP measured by tap() instead of the DSP
  bool FollowsHostTempo() const { return m_followHost.load(std::memory_order_relaxed); }
  bool HostTempoActive() const;                     // following, and the host gives a tempo
  bool FollowHostTempo();                           // UI, every idle: true if it changed the model (Flush next)
  // audio thread, every block before BeginBlock: the host's tempo (<= 0: none), song position in quarter
  // notes, and whether the transport runs
  void SetHostTime(double bpm, double ppq, bool playing);
  void SendHostTempo(KemperCore& core);             // audio thread, after DrainWrites

  // ---- PROFILER mode: Classic Profiling ----
  // The firmware's DSP does the whole measurement and computation: it plays its test signal on the Send (TX slot
  // 0), reads the reference amp back from the Return (RX slot 2), reports a status code (Profiling/StopStart) and
  // then sends the new profile -- amp parameters plus four 524-byte blobs (banks 0x11 / 0x21 / 0x31 / 0x41, the
  // rig file's own format) -- back over SHI. This is the ARM's part: arm the mode, Start / Abort / Refine,
  // collect what the DSP sends, show it, and STORE writes the blobs into the rig file. Profiling 2.0 (MK2 native
  // mode) does not run in the emulator and is not offered.
  enum class ProfPhase { Off, Armed, Measuring, Collecting, Done, Failed, Refining };
  ProfPhase ProfilingPhase() const { return m_prof.phase; }
  int ProfilingStatus() const { return m_prof.status; }       // last Profiling/StopStart from the DSP
  bool HasNewProfile() const { return !m_prof.blobs.empty(); }
  const std::map<int, std::vector<uint8_t>>& NewProfileBlobs() const { return m_prof.blobs; }
  int NewProfileGeneration() const { return m_prof.generation; }   // changes with every new blob set (profile, refine)
  bool TakeProfileChanged() { const bool c = m_prof.changed; m_prof.changed = false; return c; }   // UI: re-seed host params
  // Rig Manager's Profiling Assistant writes the Profiling parameters (2026-11-19): they go through the same
  // steps as the PROFILER page's keys -- Start / Abort (16067), Refine / Finish (16068) run this state machine,
  // the settings (monitor A/B, Clean, Return Level, No Cabinet, the EQ presets...) are set as the page sets them.
  // Returns false for numbers it does not handle. `refused` is set when RM asked for something this device cannot
  // do (Profiling 2.0, 16079 = 1: the emulator does not run it) -- the caller tells RM the value stays.
  bool ProfilingFromRemote(int nrpn, int value, bool& refused);
  // Audio thread: whether this block routes the Return input and the Send output (PROFILER mode).
  bool ProfilingIo() const { return Mode() == 4; }
  void SetJackNames(const std::string& send, const std::string& ret);   // what the PROFILER page calls them
  // What the plug-in's outputs carry (Settings...; kept with the device's settings): 0 Main Out, 1 Monitor Out, 2 Direct Out,
  // 3 the headphones. Audio thread: the DSP's output slots for that (KemperCore::setOutputSlots), left * 8 + right; and
  // whether INPUT's Source is the Alternative Input -- the plug-in's other input.
  // Standalone app, an audio interface with more than two outputs: `pair` 1.. = its outputs 3-4, 5-6...; -1 = nothing (as at first;
  // the pair 0 too can be set to that).
  static constexpr int kOutPairs = 8;
  int PlugOutput(int pair = 0) const { const int v = m_own.at(kPlugOutput + pair); return pair ? v - 1 : v < 4 ? v : -1; }
  void SetPlugOutput(int out, int pair = 0) { m_own[kPlugOutput + pair] = pair ? out + 1 : out < 0 ? 4 : out; syncJacks(); }
  int OutputSlots(int pair = 0) const { return m_outSlots[pair].load(std::memory_order_relaxed); }
  bool AlternativeInput() const { return m_altInput.load(std::memory_order_relaxed); }
  // Audio thread, after every renderBlock: the bytes the DSP queued for the ARM, handed to the UI thread
  // (Idle decodes them).
  void AfterRender(KemperCore& core);
  // Audio thread, PROFILER blocks: the Send and Return as the DSP sees them (24-bit) -- level meters on the page,
  // so a missing cable / routing shows before the DSP gives up with "No reference amp connected".
  void MeterProfilingIo(const int32_t* send, const int32_t* ret, size_t n);

  // ---- audio thread ----
  // Every block: BeginBlock (claims and starts the warm-up on the first block after Configure; offline
  // warms synchronously), then -- only if it returned an engine -- DrainWrites + render, then EndBlock.
  // budgetSec: the host block's length (nFrames / sample rate), for the Dropouts count; 0 = not measured.
  KemperCore* BeginBlock(bool offline, double budgetSec = 0);
  // The clock of what is timed in the music (Morph's Rise / Fall, a held effect button or TAP): in an offline bounce it goes at the pace
  // of the audio. By the wall clock a Morph took as many times longer as the bounce was faster than real time (2026-12-26).
  std::chrono::steady_clock::time_point now() const {
    return std::chrono::steady_clock::now() + std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::nanoseconds(m_offlineAhead.load(std::memory_order_relaxed)));
  }
  bool Morphing() const { return m_morphRamp.on; }   // any thread: a Morph ramp is on its way (Idle moves it)
  void EndBlock();
  void DrainWrites(KemperCore& core);
  // A program change for an external MIDI device, sent when a performance slot is loaded; false: none is waiting. Every block.
  bool TakeMidiOut(int& status, int& number);
  // changes whenever the engine is torn down: a new engine (possibly at the old one's address) follows
  uint32_t EngineGeneration() const { return m_engineGen.load(std::memory_order_acquire); }
  // test hook: every NRPN delivered -- audio thread (ring, host tempo), or the warm-up (re-sends after Release)
  std::function<void(int nrpn, int value)> onSent;
  std::function<void()> onMorphShown;   // UI thread: which parameters show a Morph value has changed

 private:
  void releaseEngine();
  void prepareRig(bool keepFirmware = false);
  void rigChanged();          // Configure / ChangeRig: what follows any rig change (locks, views, tempo range)
  // the rig's profile is in banks the stream sends: v3 (0x11/0x21/0x31) or the old format (0x10/0x20)
  static bool profileSent(const KiprRig& r);
  void warm();
  bool pushRing(uint16_t id, uint16_t value);
  void pushUnsent();
  int nrpn(const char* path) const { return m_fw.nrpnFor(path); }

  RackSettings m_settings;
  FirmwareUi m_fw;
  KiprRig m_rig;
  bool m_haveRig = false;
  std::vector<uint8_t> m_stream;    // what warm() feeds the engine; written only while no warm thread runs
  PanelModel m_panel;
  std::string m_error;

  std::unique_ptr<KemperCore> m_core;
  std::thread m_warmThread;
  std::atomic<bool> m_ready{false}, m_claimAttempted{false}, m_isOwner{false}, m_abortWarm{false};
  std::atomic<int> m_inBlock{0};
  std::atomic<int> m_status{kNotConfigured};

  // host tempo: written by the audio thread (SetHostTime), read by the UI; Patch/Tempo's NRPN and range
  // are cached by Configure so the audio thread never touches m_fw
  std::atomic<bool> m_followHost{true}, m_hostPlaying{false};
  std::atomic<double> m_hostBpm{0.0}, m_hostPpq{0.0};
  std::atomic<int64_t> m_hostStampNs{0};            // steady_clock time of the block m_hostPpq belongs to
  std::atomic<int> m_tempoNrpn{-1}, m_tempoMin{0}, m_tempoMax{16383};
  // audio thread: last host tempo sent, and to which engine (a generation, not the pointer: a new engine
  // can be allocated where the old one was)
  std::atomic<uint32_t> m_engineGen{0};             // bumped by releaseEngine
  int m_tempoSent = -1;
  std::atomic<bool> m_hostTempoIn{false};           // the DSP has the host's tempo: to be taken back once the host has none
  uint32_t m_tempoGen = 0;
  bool m_tempoFollowed = false;                     // UI: as of the last FollowHostTempo
  int hostTempoValue() const;                       // the host tempo in Patch/Tempo units, -1 if none

  struct Cmd { uint16_t id, value; };
  static constexpr uint32_t kRingSize = 64;   // power of two
  // A live rig change travels through the ring as a marker, in order with the writes around it: those queued
  // before it are the old rig's, those after it (locks, a re-armed PROFILER) the new one's. The stream itself
  // sits in one of a few slots (written by the UI while free, freed by the audio thread once sent).
  static constexpr uint16_t kRigMarker = 0xFFFF;
  static constexpr int kRigSlots = 4;
  std::vector<uint8_t> m_rigSlot[kRigSlots];
  std::atomic<bool> m_rigSlotBusy[kRigSlots] = {};
  int m_lamport = 131;                        // UI: the last lamport time sent (the boot stream ends at 131)
  // UI: the running engine has only ever played rigs whose profile the stream carries. Warmed with a rig without
  // one, the DSP keeps state later patch frames do not reset: rigswitch_probe, ENGL Morse Lead loaded before its
  // old-format blobs were sent -> 6505 #2 stayed -17 dB off a fresh 6505 engine, and so did every live change after
  // it (with the blobs sent: -42 dB and below). So the change after such a rig re-warms too.
  bool m_liveOk = false;
  std::vector<uint8_t> m_previewBytes;        // UI: the rig PreviewRig was given (what "preview:<n>" loads)
  int m_previewSeq = 0;
  uint32_t m_liveChanges = 0;
  // The loaded rig as it stands: its file, or what a paste made of it, and the panel's changes on top.
  struct RigState {
    std::vector<uint8_t> bytes;
    std::map<int, int> edits;
    std::map<int, std::string> strings;
    bool modified = false, profile = false;   // profile: a new one (m_prof.unstored)
  };
  RigState rigState() const;
  // Rigs that are not loaded from their file / slot but in this state, by rig path: the one replaceRig is changing, and in
  // PERFORM the other slots of the performance that were changed on the panel -- the device keeps them until another performance
  // is selected (manual 14.2 p. 328), or a slot is loaded by MIDI (m_dropChanges).
  std::map<std::string, RigState> m_unsaved;
  bool m_dropChanges = false;
  static std::string slotPath(int perf, int slot) { return "perf:" + std::to_string(perf) + "/" + std::to_string(slot); }
  struct Part;
  struct RigStep;
  void replaceRig(RigState s, Module changed = Module::Count, const Part* part = nullptr);   // the loaded rig becomes this, one step of UNDO
  void stepRig(bool undo);                    // UNDO / REDO of such a step
  void loadChanged(RigState s);               // both: the loaded rig loads again, as this
  bool m_keepSteps = false;                   // ...with its steps of UNDO
  bool putInto(RigState& s, Module m, const Part& p);
  bool putParts(const std::vector<uint8_t>& bytes, const std::map<int, std::vector<uint8_t>>& blobs, const std::map<int, std::string>& tags, std::vector<uint8_t>& out);
  void leaveRig();                            // prepareRig: the rig in the model is about to go
  std::string m_loadedPath;                   // that rig (m_settings.rigPath is the next one by then)
  void setRigPath(const std::string& p) { m_settings.rigPath = m_loadedPath = p; m_pathChanged = true; }   // the same rig, somewhere else
  std::vector<uint8_t> m_ownBytes;            // m_rigBytes without what locked modules put in
  std::string m_noteAfter;                    // title of the notice the changed rig opens with ("Paste Amplifier")
  std::vector<std::pair<int, int>> m_late;    // changes the rig's stream has no place for (rigChanged sends them)
  Cmd m_ring[kRingSize];
  std::atomic<uint32_t> m_head{0}, m_tail{0};
  std::map<int, int> m_unsent;                // UI side: last value per NRPN waiting for ring space
  int m_frame = 0;                            // ...as one change (isOneChange): 1 = 16000 = 1 goes first, 2 = it has gone, 16000 = 0 goes last
  // Clarity and the cabinet's Low Cut / High Cut: the first value sent on its own after a rig was loaded that is not the one they
  // have (0: Clarity off) only puts them into the DSP's signal path, with the old value; it counts when it comes again, 128 frames
  // later at the earliest (measured 2026-12-24). So DrainWrites repeats the last value of these. In a frame the first one counts, but
  // a knob that turns on right behind a frame leaves a hole of 0.1 s in the sound.
  struct Twice { int id; bool due = false; uint16_t value = 0; size_t at = 0; };   // at: the frame it had gone in by; 0 = not yet
  Twice m_twice[3] = {{1287}, {1545}, {1546}};   // audio thread, but for the ids
  bool m_inFrame = false;                        // audio thread
  size_t m_startAt = 0;                          // audio thread: the frame PROFILER's Start went out
  // What the engine has been told on top of its rig stream, so a new engine for the same rig can be told
  // again (Release; see warm()). m_dspWrites: UI side, the last value per NRPN queued for the DSP since the
  // rig was loaded (Configure clears it). m_replay: the copy Release hands to the next warm-up; like
  // m_stream, written only while no warm-up runs.
  std::map<int, int> m_dspWrites;
  std::vector<Cmd> m_replay;
  void queueDsp(int n, int v);                // UI: m_unsent + m_dspWrites

  std::string m_pendingRig;
  std::chrono::steady_clock::time_point m_pendingAt;
  int m_browsePos = 0;

  RackButton m_key = RackButton::Count;       // the key that is down
  std::chrono::steady_clock::time_point m_keyAt;
  bool m_keyWaits = false;                    // what it does depends on how long it is held
  void keyHeld();
  bool deadKey(RackButton b) const;
  bool m_lockMode = false;                    // LOCK was pressed: the modules' keys lock
  void setLockMode(bool on);
  bool lockKey(RackButton b);
  static std::vector<Module> lockModules(RackButton b);   // what LOCK and that key lock
  bool allLocked(const std::vector<Module>& ms) const { return std::all_of(ms.begin(), ms.end(), [this](Module m) { return IsLocked(m); }); }
  void showLocks();
  bool lockWrite(int nrpn, int v);            // Flush: a RIG page's "Lock ..." key; true if it was one
  void quickKey();
  Module m_lastModule = Module::Count;        // the page that was open last
  int m_lastPage = 0;
  void autoAssign();
  bool isFavorite() const { return m_haveRig && ownersTag(rigTag(5)); }
  const char* knobPath(RackKnob k) const;
  int editId(int nrpn);
  bool turnKnob(int nrpn, double delta);
  bool burnKey(RackButton b) const;           // the soft key "Burn": it wants to be held
  void toggleFavorite();
  // The keys of the RIG pages that are no parameters: what they do, and how they look (PanelModel::keyLook)
  void softAction(const std::string& a);
  PanelModel::KeyLook keyLook(const std::string& what) const;
  void clearMorph(const std::vector<Module>& modules);   // none: the whole rig
  bool m_clearMorph = false;                  // "Clear Module" was pressed: the next key says which
  bool m_morphHeld = false;                   // a panel key that is down is the morph button

  void tap();
  // TAP into the DSP (2026-11-21): Global/Tap (16002) press = 1 / release = 0. The DSP measures the taps itself and
  // reports Patch/Tempo (512); held, it runs its beat scanner (Global/BeatDetectionActive 16086 reported 16383 / 0)
  // and reports the tempo it hears. research/AGENTS.md "TAP / Beat Scanner".
  void dspTap(bool press);
  void enableRigTempo();
  std::chrono::steady_clock::time_point m_tapEditUntil{};   // DSP tempo reports until then are the tap's (rig edits)
  bool m_dspTapHeld = false, m_beatScan = false;
  // Effect buttons I-IIII (CC 75-78; the Remote / Stage UI/KeystateFLB_STOMP_n): the rig's ModMatrix slot n
  // (Remote I..IIII, NRPN 0x5200 + 32 (n-1): Source, then 4 x {Type, Modifier, NRPN}), read from the rig file since
  // 2026-12-22. Source != 0 = assigned (0x5100 + n-1, the key). Type 0 Off / 1 Simple; Modifier 0 Thru (the target
  // follows the key: press 1, release 0) / 1 Toggle (each press inverts the target). Nothing assigned: the key
  // switches module A..D (the plug-in's own choice: the device leaves it dark). latch = from a latching pedal
  // (m_latchPedal): `press` is the button's state, on / off, not a press / release.
  void effectButton(int index, bool press, bool latch = false);
  bool m_fxBtnHeld[4] = {false, false, false, false};
  std::chrono::steady_clock::time_point m_fxBtnAt[4];   // the press
  std::map<int, int> m_fxBtnWas[4];                     // what it switched: NRPN -> the value before
  int m_fxPage = -1;                 // the effect button whose assignment page is open
  double m_fxKnobAcc[4] = {0, 0, 0, 0};
  int fxParam(int index, const char* what, int target = 0) const;   // ModMatrix/Slot<n>/[Target<t>/]<what> NRPN
  void updateFxPage();
  std::vector<int> fxTargets(int index) const;
  int fxAction(int nrpn) const;
  bool fxUnused() const { return fxTargets(0).empty() && fxTargets(1).empty() && fxTargets(2).empty() && fxTargets(3).empty(); }
  std::vector<std::pair<int, int>> fxWrites(int index, const std::vector<std::pair<int, int>>& set) const;
  void fxSetTargets(int index, const std::vector<std::pair<int, int>>& set);
  void fxToggleTarget(int index, int nrpn);
  bool fxPageButton(RackButton b);   // a key while the assignment page is open; true if it was used
  std::string fxTargetName(int nrpn) const;
  std::string groupName(int nrpn) const;
  // The morph button (CC 80; CC 50-54 on the slot / rig already loaded): the rig's Patch/MorphSwitchMode (16658)
  // On = momentary (held = morph sound), Off = each press toggles.
  void morphButton(bool press, bool latch = false);   // latch: a pedal that sends one message per press
  void startMorphRamp(int to);
  bool m_latchPedal = false;
  std::set<int> m_ccDown;           // CC 30, 48, 49, 81, 82: pressed, no 0 yet
  bool m_ccNoRelease = false;       // that pedal sends no 0 at all (HandleMidiCC)
  bool m_ccZeros = false;           // a 0 has come from one of them
  bool m_ccSlotMorphHeld = false;   // a CC 50-54 press that was the morph button: its 0 is the release
  // CC 48 / 49 value 1 in performance mode: one step, then (held) scrolling until the 0 (inferred timing)
  struct PerfScroll { bool on = false; int dir = 0; std::chrono::steady_clock::time_point next; } m_perfScroll;
  void perfPreselectStep(int dir);
  void tapOnce();   // the TAP key, pressed and released
  // MIDI CC state (HandleMidiCC)
  std::string m_touchOrig;          // the soft knob being turned: its value text when the turn began (the popup's [..])
  std::atomic<bool> m_softTap{false};
  bool m_tapRelease = false;        // panel TAP: pressed, its release goes out on the next Idle (a press the DSP can see)
  bool m_tapSwitchedOn = false;     // the last MidiTap switched the rig's tempo on
  bool m_ccTapHeld = false;         // CC 30 value 1 came, its 0 (release) not yet
  bool m_ccPerfHeld = false;        // CC 48/49 value 1 came in performance mode, its 0 stops (no second step)
  int m_midiBank = 1;               // Bank Select LSB (CC 32), 1..5: the 128-slot page the next Program Change addresses
  int m_ccPerfPreselect = -1;       // CC 47/48/49: performance a following CC 50-54 loads, -1 = the current one
  std::vector<int> m_ccAllOn;       // CC 16: the slots that were on when it switched them all off
  int ccSlotBase(int slot) const;   // NRPN of a module's parameter 0 (Type), -1 if unknown
  void ccSetModule(int slot, bool on, bool cutTail);
  // Pedals (CC 1 wah, 4 pitch, 7 volume): the DSP's own parameters 1, 4, 7. The ARM's DSPOutFilter sends its
  // System/MIDI/Controller00x_ToDSP (ids 400001 / 400004 / 400007) as id - 400000 (2026-11-21, 14.2.1 profiler.bin
  // 0xA07B149C..0xA07B18B0). Kept here (-1 = never moved) and sent again after a rig change or a new engine, so the
  // DSP follows the pedal as it stands; not part of the model, not an edit.
  int m_pedal[3] = {-1, -1, -1};
  // Looper (2026-11-21): the DSP program has it all (NRPN 16088..16094 = UI/KeystateFLB_1..5_Looper,
  // KeystateFLB_BANK_UP_Looper, Global/LooperStopAndErase, handlers P:$5D8B0..$5DB80; ProfMIDI2.xml "looperkeys"). The
  // ARM only passes the Remote's looper keys on, press = 1, release = 0, and shows the state the DSP reports back.
  static constexpr int kLooperKey0 = 16088, kLooperKeys = 7;
  int m_looperState = -1;
  void looperKey(int index, bool press);
  // Pedal links (PanelLogic, decoded 2026-11-21): the logic engine's connections [17, kind, name, source, target, condition]
  //   WahToPitch   Controller001 -> Controller004_ToDSP  if PitchPedal_to_Wah   ("WahPedal > Pitch")
  //   WahToVolume  Controller001 -> Controller007_ToDSP  if WahToVolumeRouting  ("WahPedal > Volume")
  //   MorphToWah   Global/Morph  -> Controller001_ToDSP  if Morph_to_Wah        (default on)
  //   MorphToPitch Global/Morph  -> Controller004_ToDSP  if Morph_to_Pitch      (default on)
  // WahToVolumeRouting = no active wah effect AND VolumePedal_to_Wah AND NOT (PitchPedal_to_Wah AND an active pedal pitch
  // effect). On and off pairs are exclusive (SystemMIDI ..._is_activated -> DeActivate...): Volume<->MorphToWah,
  // Pitch<->MorphToPitch. When WahToVolumeRouting turns off with the volume below 25 % and the rig's volume pedal range
  // not positive, ResetVolumePedal sets the volume to 4096.
  enum { kLinkWahToVol, kLinkWahToPitch, kLinkMorphToWah, kLinkMorphToPitch };
  int m_link[4] = {0, 0, 1, 1};
  bool m_linksChanged = false;
  bool m_wahToVolume = false;   // WahToVolumeRouting as last evaluated (Idle), for ResetVolumePedal
  int linkNrpn(int i) const;
  // Device settings the DSP has no part in: Master/Link MainOutput, Headphone, MonitorOutput, DirectOutput, SpdifOutput (which of
  // the volumes 16256.. MASTER VOLUME moves; all, as the device comes), Performance/Direct Select Enable ("Perf.Load": what
  // CC 48 / 49 do in PERFORM; 0 Pending, 1 Keep Slot, 2 Slot 1), Global/MidiOutPortA, B (+ 4: their MIDI channels): whether the
  // two external devices get the program changes of the performance slots, Store/StoreSetsFavouritFlag ("Auto Favorite") and
  // Global/InOutLedsBlue. PlugOutput() is not of the device (4 = nothing; its pairs after the first: 0 = nothing, 1 + what it returns).
  static constexpr int kOutLink = 100501, kPerfLoad = 100900, kMidiOut = 102000, kAutoFavorite = 200009, kLedsBlue = 200120, kPlugOutput = 300000;
  std::map<int, int> m_own = {{kOutLink, 1}, {kOutLink + 1, 1}, {kOutLink + 2, 1}, {kOutLink + 3, 1}, {kOutLink + 4, 1}, {kPerfLoad, 0},
                              {kMidiOut, 0}, {kMidiOut + 1, 0}, {kMidiOut + 4, 0}, {kMidiOut + 5, 0}, {kAutoFavorite, 0}, {kLedsBlue, 0}, {kPlugOutput, 0},
                              {kPlugOutput + 1, 0}, {kPlugOutput + 2, 0}, {kPlugOutput + 3, 0}, {kPlugOutput + 4, 0}, {kPlugOutput + 5, 0}, {kPlugOutput + 6, 0}, {kPlugOutput + 7, 0}};
  std::atomic<int> m_outSlots[kOutPairs] = {2 * 8 + 3, -1, -1, -1, -1, -1, -1, -1};
  std::atomic<bool> m_altInput{false};
  void syncJacks();                  // these two, from the settings
  void initGlobals();                // SYSTEM's "Init Globals": all device settings as the device comes
  void syncLinksToModel();           // these, the links and the pedals: the model forgets them with every rig
  bool linkWrite(int nrpn, int v);   // Flush: one of these changed on a page, or a pedal's knob turned; true if it was one
  int activeStompsOfKind(bool wah) const;   // Stomps.xml "PedalWahType Used" / "PedalPitchType Used", counted
  bool wahToVolumeRouting() const;
  int m_program = 0;                 // the knob of SYSTEM's Browser PrgChg page
  std::chrono::steady_clock::time_point m_midiAt[2];
  void movePedal(int cc, int v);     // 1 wah, 4 pitch, 7 volume, 11 morph: with what the links make it move too
  void sendPedal(int id, int v);
  void resendPedals();
  // Morph (CC 11 pedal, CC 80 button): done by the ARM, not the DSP -- Access::LogicEngine::Parameter::GetMorphedValueRaw
  // (0xA00CA1F8): value = base + (((morph - base) * position + 0x2000) >> 14), position 0..16383; the result goes to the
  // DSP like any write. The rig's Morph values are in the model (PanelModel::MorphTargets).
  double m_morphAcc = 0;               // fractional steps of EditMorphTarget
  int m_morphPos = 0;
  std::atomic<int64_t> m_offlineAhead{0};                  // ns, for now()
  std::chrono::steady_clock::time_point m_offlineAt{};     // audio thread: the last offline block
  struct MorphRamp { std::atomic<bool> on{false}; int from = 0, to = 0; double seconds = 0; std::chrono::steady_clock::time_point start; } m_morphRamp;
  void setMorph(int position);
  void sendMorph();
  double morphRampSeconds(bool rise) const;
  std::chrono::steady_clock::time_point m_popupUntil;

  // DSP -> ARM: bytes from the audio thread (SPSC), decoded on the UI thread
  static constexpr uint32_t kDspRing = 1u << 15;   // power of two; a profile burst is ~2.3 kB
  std::array<uint8_t, kDspRing> m_dspBytes{};
  std::atomic<uint32_t> m_dspHead{0}, m_dspTail{0};
  std::atomic<uint32_t> m_dspDropped{0};
  std::vector<uint8_t> m_dspMsg;                    // UI: the frame being assembled
  void pollDsp();
  void onDspValue(int id, int v);
  std::chrono::steady_clock::time_point m_dspBehind;   // UI: a rig is on its way to the DSP; what it reports until it answers (16097), or until then, is about the one before
  std::chrono::steady_clock::time_point m_gainShown;   // UI: after a rig change, when the DSP's reports of the amp model's gain count
  int m_gainLate = -1;                                 // the last report before that
  void onDspBlob(int bank, const std::vector<uint8_t>& data);

  struct Profiling {
    ProfPhase phase = ProfPhase::Off;
    int status = -1;                                // Profiling/StopStart as reported
    std::chrono::steady_clock::time_point t0;       // Start / Refine pressed
    double lastSec = -1;                            // elapsed seconds shown (redraw once a second)
    bool burst = false;                             // between the DSP's lamport echo and its 16097 = 0
    std::map<int, std::vector<uint8_t>> burstBlobs, blobs;
    bool changed = false;
    bool muted = false;                             // ON/OFF: the reference amp is silent (muteReference)
    std::shared_ptr<RigStep> before;                // the rig at Start, while the measurement runs
    std::map<int, int> values;                      // what the DSP has set since
    bool unstored = false;                          // a new profile that is in no file yet
    bool keepPage = false;                          // noProfile loads the rig again
    bool made = false;                              // the engine plays a profile that m_stream does not have
    std::chrono::steady_clock::time_point late;     // PROFILER was left while it refined: until then the refined profile can still come
    int generation = 0;                             // +1 for every complete blob set from the DSP
  } m_prof;
  std::atomic<bool> m_inClip{false};
  std::array<int, 11> m_dspLed{};                   // UI: 15950..15960 as the DSP last reported them
  std::chrono::steady_clock::time_point m_dspHeardAt, m_lightsAt, m_clipUntil;
  void updateLights();
  std::atomic<float> m_sendPk{0.f}, m_retPk{0.f};   // peaks since the UI last looked (linear, audio -> UI)
  std::string m_sendJack = "Right output", m_returnJack = "the right input";
  float m_sendDb = -120.f, m_retDb = -120.f;        // UI: shown levels (peak hold with a fall-off)
  std::chrono::steady_clock::time_point m_meterAt;
  void sendNrpn(int n, int v);                      // straight to the DSP, model updated, not an edit
  void profilingButton(int i);
  void noProfile(ProfPhase then, int status);
  void newProfile();
  void stopProfiling();
  bool ownFile() const { return IsFilePath(m_settings.rigPath) && !m_prof.unstored; }   // the loaded rig is that file's: its names go into it at once
  bool hasCabinet() const { return m_panel.Value(nrpn("Stack/Cabinet/Type"), 1) != 0; }   // the DSP sets 0 for a Direct Amp profile
  void muteReference(bool on);
  void updateProfilingView();
  std::string browseFolder() const;   // the rig folder (also while a performance slot is loaded)
  void updatePerformView();
  void selectPerf(int perf, int slot, bool debounce);
  int firstRig(int perf) const;       // the first slot of that performance that holds a rig, slot 1 when none does
  bool editPerf(int index, const std::function<void(PerfBank::Perf&)>& change);
  // Settings of a performance being turned on the pages behind Edit (the selected one): written once the knob rests
  std::map<int, int> m_perfSet;
  int m_perfSetIndex = 0;
  std::chrono::steady_clock::time_point m_perfSetAt;
  void perfEdit(int id, int v);
  bool perfWrite(int nrpn, int v);    // Flush: one of these; true if it was one
  void storePerfSet();
  int perfTempo() const;
  int tempoParam() const { return perfTempo() >= 0 && !HostTempoActive() ? 16417 : 512; }   // the tempo that plays: Performance/Tempo, or Patch/Tempo
  void sendSlotMidi();
  std::atomic<int> m_midiOut[2] = {{-1}, {-1}};   // UI -> audio thread, per device: status * 256 + number, -1 = nothing to send
  bool followsRig(const std::string& label, std::vector<uint8_t> rig) const;
  struct SlotRig { int slot; std::vector<uint8_t> rig; std::string name; };
  bool putRigs(int index, const std::vector<SlotRig>& rigs);   // into slots of one performance, in one go
  PerfBank::Perf initPerf() const;
  void reloadSlot() { SelectRig(m_settings.rigPath); m_forceReload = true; }   // the loaded slot holds another rig now
  PerformanceLibrary m_perfLib;
  int m_perfIndex = 0, m_perfSlot = 0;
  int m_perfId = 0;              // PerfBank id of the performance at m_perfIndex, 0 = a file's / none chosen yet
  std::string m_browseRig;            // the last rig file loaded (to return to from performance mode)

  const RigInfo& rigInfo(const std::string& path) const;
  void updateBrowseTabs();
  mutable std::map<std::string, RigInfo> m_rigInfo;
  int m_filter = 0, m_sort = 1;   // all rigs, sorted by name
  std::string m_owner = kOwner, m_device = kOwner;
  bool m_namesChanged = false;
  bool ownersTag(const std::string& favourite) const { return favourite == m_owner || favourite == kOwner; }

  std::string groupOf(const std::string& rig) const;   // in the browser's order: rigs with the same first letter, author, day, amp or gain
  int groupStart(const std::vector<std::string>& rigs, int at, int dir) const;

  // The windows of the BROWSE and TYPE knobs and the rig page's first two keys (manual 14.2 p. 23-28, 37). Rigs: the browser's
  // list; in PERFORM the rig goes into the slot. Perfs: the performances. Views / Sorting: the browser's filter and order.
  // Effects: category, type and preset for the open effect slot. Parts: presets for whatever else is open, or (AMP, CABINET, STACK)
  // the rigs to take it from.
  // And the lists behind PERFORM's keys Edit (PerfTags: the names in the performance, and its slots) and Arrange, behind RIG's
  // Rig Tags and Snapshots, and behind SYSTEM's Edit Owner (Names).
  enum class List { None, Rigs, Perfs, Views, Sorting, Effects, Parts, Arrange, PerfTags, RigTags, Names, Snapshots };
  List m_list = List::None;
  bool tagList() const { return m_list == List::PerfTags || m_list == List::RigTags || m_list == List::Names; }
  int m_cursor = 0;
  bool m_moving = false;                 // Arrange, and PerfTags on a slot: the performance / slot under the cursor moves with it
  std::vector<std::pair<int, std::string>> m_tags;   // PerfTags, RigTags, Names: the string's number there, what it is
  std::string tagText(int id) const;
  std::string rigTag(int id) const;                  // a string of the loaded rig as it stands
  std::unique_ptr<Performance> m_perfClip;           // Arrange: COPY
  bool putPerformance(int index, const Performance& from);
  void replaced(int index);
  const std::vector<uint8_t>* changedRig(int slot) const;   // another rig in that slot of the selected performance, not stored yet
  std::vector<std::string> m_rigs;       // Rigs, Parts from rigs, Snapshots: the files
  std::vector<Preset> m_presets;         // Effects, Parts
  std::map<int, std::vector<Preset>> m_factory;   // the firmware's, by the number of their name
  std::string m_factoryDir;
  const std::vector<Preset>& factoryPresets(Module m);
  Module presetModule() const;           // the open module; EQ is the amplifier's
  bool fromRigs() const;
  std::chrono::steady_clock::time_point m_listAt;   // the last turn: soon after it the entry is loaded, later a rig list closes
  bool m_listTurned = false;             // the entry under the cursor is not loaded yet
  bool m_listUndo = false;               // this window has changed the module / slot: what is tried next takes the place of that (one step of UNDO)
  int m_listChanges = 0;                 // PanelModel::Changes() then: more by now = something else was changed since, and that stays
  bool m_byType = false;                 // the last turn was TYPE's: only the type changes, the settings stay
  bool m_byCategory = false, m_autoType = false, m_autoPreset = true, m_fromRigs = false;   // the windows' soft keys
  void turnList(bool type, int dir);
  void openList(List l);
  void closeList();
  int listSize() const;
  std::vector<std::pair<int, std::string>> choices(List l) const;   // Views, Sorting
  void moveCursor(int to, bool byType = false);
  void moveType(int dir, bool category);
  void showList();
  bool listAutoload() const;
  bool listButton(RackButton b);
  void loadEntry();
  std::map<Module, Preset> m_preset;     // the preset loaded into it last (as long as the rig is)
  std::string presetFolder(Module m) const;
  std::string newPreset(const std::string& name);   // the file of a new one for the open module
  bool storePreset(const std::string& path);        // the open module into that file

  // STORE: what (StoreWhat, with a module open), then Replace / Store As / Rename for the preset, the rig or the performance slot
  enum class Dlg { None, ConfirmDelete, ConfirmInit, StoreWhat, StorePreset, StoreRig, StoreSlot, PickSlot, Name, Notice };
  std::string m_deletePath;             // ConfirmDelete: a rig, or a preset of the user's; "": all snapshots
  void showStore(Dlg d);
  bool exportRig(std::string& path);    // PERFORM: the loaded rig as it stands, as a new file in the rig folder
  // Dlg::Name: the name is typed into a field over the display (RackHost::TextWanted), a key then does it
  enum class Naming { RigAs, Rig, PresetAs, Preset, NewRig, NewAmp, NewCab } m_naming = Naming::Rig;   // New...: of a new profile
  std::string m_typed;
  bool m_typing = false;                // the panel is to open that field
  void askName(Naming what, const std::string& name);
  void showName();
  void finishName();
  void showPickSlot();
  int m_pickPerf = 0, m_pickSlot = 0;   // the STORE dialog's "Perf Slot" target
  void handleDialog(RackButton b);
  void notice(const std::string& title, const std::string& text);
  Dlg m_dlg = Dlg::None;
  std::chrono::steady_clock::time_point m_noticeUntil;
  std::vector<uint8_t> m_rigBytes;   // the loaded rig file as read (StoreRig rewrites it)
  std::map<int, std::string> m_stringEdits;   // SetRigString: string tags changed since the rig was loaded
  bool m_pathChanged = false, m_redraw = false;
  std::atomic<bool> m_live{false};
  std::string m_loadedPerfFile;   // the loaded slot's performance file (.kipf / .kperformance), "" = not from a file
  int m_loadedBankId = 0;        // the loaded slot's performance (PerfBank id 1..125), 0 = not a bank slot
  bool m_forceReload = false;    // Idle reloads m_pendingRig even if it is the loaded path

  std::atomic<int> m_mode{2};

  // DspInfo snapshot (audio thread writes, seqlock)
  void snapshot();
  mutable std::atomic<uint32_t> m_infoSeq{0};
  DspInfo m_info;
  std::chrono::steady_clock::time_point m_blockStart, m_lastSnap;
  double m_renderSec = 0;
  uint64_t m_overruns = 0;   // audio thread only: blocks over their real time
  double m_blockBudget = 0;
  double m_worstBlock = 0;
  uint64_t m_snapFrames = 0, m_snapInstr = 0;
  bool m_blockActive = false;

  enum class ClipKind { None, Stomp, Amp, Eq, Cab, Stack, Input, Rig };
  static ClipKind kindOf(Module m);
  // A module, for the clipboard and the locks: its parameters in unit order, each followed by its Morph value (-1 = none), and
  // for AMP and CABINET the profile (blobs) and the names that belong to it.
  struct Part {
    std::vector<int> values;
    std::map<int, std::vector<uint8_t>> blobs;
    std::map<int, std::string> tags;
  };
  bool isProfilePart(Module m, const std::string& stringPath) const;
  bool takePart(Module m, Part& p) const { return takePart(m, m_panel, m_rig, p); }   // false: a profile in the old format, both halves in one
  bool takePart(Module m, const PanelModel& from, const KiprRig& rig, Part& p) const;
  bool takePart(Module m, std::vector<uint8_t> rigFile, Part& p) const;
  bool putPart(Module m, const Part& p);
  std::vector<std::pair<int, int>> partValues(Module m, const Part& p) const;
  struct Clip { ClipKind kind = ClipKind::None; Part part; std::vector<uint8_t> rig; bool fresh = false; } m_clip;   // fresh: not pasted yet
  std::map<Module, Part> m_lock[2];   // the locked modules: Browser, PERFORM
  struct RigStep { RigState rig; std::map<Module, Part> locks; };   // the other side of a step of UNDO (PanelModel::AddRigStep)
  std::shared_ptr<RigStep> m_rigStep;   // the last one made
  std::vector<Module> m_relock;         // stepRig: to be locked when that rig is loaded
  static size_t lockSet(const std::string& rigPath) { return IsPerfPath(rigPath) ? 1 : 0; }
  std::map<Module, Part> locksNow(bool set) const;
  void lockButtons(std::map<Module, Part>& locks) const;
  void keepLocks() { const bool set = lockSet(m_loadedPath); m_lock[set] = locksNow(set); m_locksKept = true; }
  void takeSession(const std::string& text);
  bool m_newDevice = false;                   // a new session: the INPUT lock (manual 14.2 p. 38) takes the first rig's settings
  std::pair<int, int> m_perfAt{-1, 0};        // the session's performance slot
  bool m_locksKept = false;
  void applyLocks(std::vector<uint8_t>& bytes, std::map<int, int>& edits);
  std::chrono::steady_clock::time_point m_beatOrigin = std::chrono::steady_clock::now();
  std::vector<std::chrono::steady_clock::time_point> m_taps;
};

}  // namespace kernamp
