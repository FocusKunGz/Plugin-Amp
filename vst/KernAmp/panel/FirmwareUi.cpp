// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Zamphenom and KernAmp contributors. GPLv3 or later (see LICENSE).
#include "FirmwareUi.h"

#include "Cbor.h"
#include "MiniXml.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <sstream>

namespace kernamp {

namespace {

bool readFile(const std::string& path, std::string& out) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return false;
  std::ostringstream ss;
  ss << f.rdbuf();
  out = ss.str();
  return true;
}

bool fileExists(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  return (bool)f;
}

int parseInt(const std::string& s, int def = -1) {
  if (s.empty()) return def;
  char* end = nullptr;
  const long v = (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) ? strtol(s.c_str() + 2, &end, 16)
                                                                               : strtol(s.c_str(), &end, 10);
  return end && *end == 0 ? (int)v : def;
}

std::string noSpaces(const std::string& s) {
  std::string o;
  for (char c : s) if (c != ' ') o += c;
  return o;
}

// ---- CBOR tree helpers ---------------------------------------------------------------------------
// A CBOR resource file is a sequence of top-level items: a self-describe tag around the format
// version, then a string table (array of text), optionally further tables, and finally the element
// tree. Each element is an array: [kind, attribute..., children-array?] where attributes are integers
// that index the string table (or literal integers, depending on the element kind).
struct CborDoc {
  std::vector<std::string> strings;
  std::vector<const cbor::Value*> elements;   // every element node, depth-first
  std::vector<cbor::Value> items;

  const std::string* str(const cbor::Value& v) const {
    return v.isInt() && v.i >= 0 && (size_t)v.i < strings.size() ? &strings[(size_t)v.i] : nullptr;
  }
};

bool isElement(const cbor::Value& v) { return v.isArray() && !v.a.empty() && v.a[0].isInt(); }

void collect(const cbor::Value& v, std::vector<const cbor::Value*>& out) {
  if (isElement(v)) {
    out.push_back(&v);
    for (size_t k = 1; k < v.a.size(); ++k)
      if (v.a[k].isArray()) for (const auto& c : v.a[k].a) collect(c, out);
  } else if (v.isArray()) {
    for (const auto& c : v.a) collect(c, out);
  }
}

// OS 14.2.4 numbers the element kinds differently (14.2.2 and 14.2.4 have the same trees otherwise): back to the numbers below.
// The tokens in an expression kept theirs.
void renumber(cbor::Value& v) {
  static const std::map<int64_t, int64_t> kinds = {{23, 1}, {12, 2}, {7, 5}, {2, 6}, {17, 7}, {3, 8}, {4, 9}, {20, 13}, {18, 14}, {10, 21}};
  bool expression = false;
  if (isElement(v)) {
    const auto k = kinds.find(v.a[0].i);
    v.a[0].i = k != kinds.end() ? k->second : v.a[0].i == 11 ? 11 : -1;   // 11: a parameter in both; -1: one that is not read here
    expression = v.a[0].i == 9;
  }
  if (v.isArray() && !expression) for (auto& c : v.a) renumber(c);
}

bool loadCbor(const std::string& path, CborDoc& doc, std::string& err) {
  std::string raw;
  if (!readFile(path, raw)) { err = "cannot read " + path; return false; }
  cbor::Reader r((const uint8_t*)raw.data(), raw.size());
  while (!r.atEnd() && r.ok()) doc.items.push_back(r.read());
  if (!r.ok() || doc.items.size() < 3) { err = "not a CBOR resource: " + path; return false; }
  if (doc.items[1].isArray() && (doc.items[1].a.empty() || !doc.items[1].a[0].isText())) {   // 14.2.4: the ranges are before the strings
    std::swap(doc.items[1], doc.items[2]);
    for (size_t i = 3; i < doc.items.size(); ++i) renumber(doc.items[i]);
  }
  for (const auto& it : doc.items) {
    if (it.isArray() && !it.a.empty() && it.a[0].isText()) {
      for (const auto& s : it.a) doc.strings.push_back(s.isText() ? s.s : std::string());
      break;
    }
  }
  if (doc.strings.empty()) { err = "no string table in " + path; return false; }
  for (size_t i = std::min<size_t>(3, doc.items.size() - 1); i < doc.items.size(); ++i) collect(doc.items[i], doc.elements);   // Stack.xml has several trees
  return true;
}

// Element kinds observed in Stomps.xml (format knowledge, not data): 7 = list, 8 = list entry,
// 9 = expression, 13 = set, 14 = integer table, 4 = parameter token, 27 = "in set" token,
// 44 = integer constant token.
enum : int { kDomain = 1, kGroup = 5, kCompactList = 6, kList = 7, kEntry = 8, kExpression = 9, kParam = 11, kSet = 13,
             kIntTable = 14, kAlias = 21, kTokParam = 4, kTokInSet = 27, kTokConst = 44 };

bool isDisplayRule(const std::string& s) {
  static const char* kinds[] = {"Ten:", "Percent:", "Valuetable:", "Scale:", "Decibel:", "Tempo:", "TimeMs:",
                                "Hertz:", "Degree:", "Distance:", "FxMix:"};
  for (const char* k : kinds) if (s.compare(0, strlen(k), k) == 0) return true;
  return false;
}

std::vector<std::string> splitPath(const std::string& p) {
  std::vector<std::string> out;
  size_t a = 0;
  while (a <= p.size()) {
    const size_t b = p.find('/', a);
    out.push_back(p.substr(a, b == std::string::npos ? std::string::npos : b - a));
    if (b == std::string::npos) break;
    a = b + 1;
  }
  return out;
}

}  // namespace

bool FirmwareUi::load(const std::string& dirIn, std::string& err) {
  *this = FirmwareUi();
  std::string dir = dirIn;
  while (!dir.empty() && (dir.back() == '/' || dir.back() == '\\')) dir.pop_back();
  std::string x = dir + "/X";
  if (!fileExists(x + "/ProfilerViews.xml") && fileExists(dir + "/ProfilerViews.xml")) x = dir;
  if (!fileExists(x + "/ProfilerViews.xml")) {
    err = "no X/ProfilerViews.xml under " + dirIn + " (point this at the folder kaos_unpack.py wrote)";
    return false;
  }
  if (!loadViews(x + "/ProfilerViews.xml", err)) return false;
  if (!loadProfMidi(x + "/ProfMIDI.xml", err)) return false;
  if (!loadDeviceTexts(x + "/ProfilerDeviceTexts.xml", err)) return false;
  if (!loadStomps(x + "/Stomps.xml", err)) return false;
  if (fileExists(x + "/Stack.xml")) {   // amp/cab aliases; optional
    std::string e2;
    loadStomps(x + "/Stack.xml", e2);
  }
  loadMatrix(x + "/Matrix.xml");   // effect-button targets; optional
  // value display: parameter definitions (ranges, display rules, value lists); all optional
  loadTemplates(x + "/ProfilerDeviceDefinitions.xml");
  // SystemMIDI.xml (2026-11-21): the pedal links (System/MIDI/VolumePedal_to_Wah ...) with their defaults
  for (const char* f : {"Stomps.xml", "Stack.xml", "Input.xml", "Patch.xml", "GlobalParameters.xml", "System.xml", "Repository.xml",
                        "Profiling.xml", "SystemMIDI.xml", "Kone.xml", "Performance.xml"})
    loadFormatsCbor(x + "/" + f);
  for (const char* f : {"GlobalInputOutput.xml", "Shared.xml", "Models.xml", "Legacymodules.xml"})
    loadFormatsXml(x + "/" + f);
  resolveFormats();
  addPanelViews();
  addStompViews();
  addLcdViews();
  {   // Versions.xml: constant nodes [2, name, value]
    CborDoc vd;
    std::string e2;
    if (fileExists(x + "/Versions.xml") && loadCbor(x + "/Versions.xml", vd, e2))
      for (const cbor::Value* el : vd.elements)
        if (el->a.size() >= 3 && el->a[0].i == 2)
          if (const std::string* n = vd.str(el->a[1]))
            if (const std::string* v = vd.str(el->a[2])) {
              std::string clean;
              for (char c : *v) if (c != '\\') clean += c;
              m_versions[*n] = clean;
            }
  }
  // the ARM program's value tables (optional): <unpack root>/CPUV2/profiler.bin
  {
    const std::string root = x.size() > 2 && x.compare(x.size() - 2, 2, "/X") == 0 ? x.substr(0, x.size() - 2) : dir;
    std::string e2;
    if (!m_arm.loadTables(root + "/CPUV2/profiler.bin", e2)) m_armNote = e2;
  }
  m_dir = x;
  m_loaded = true;
  return true;
}

// The RIG, INPUT, OUTPUT and SYSTEM sections as on the device's screen. X/ProfilerViews.xml has the first three without their
// division into pages and for every model at once (some output settings twice), and no SYSTEM, so these take their place. Which
// setting is on which page, at which key or knob, was read from the page builders of the ARM program (CPUV2/profiler.bin, OS
// 14.2.2, 2026-12-23: each loads the item's rectangle, its label and the parameter's name). The labels are ours; ranges, display
// rules and value lists are the firmware's, and only parameters its ProfMIDI knows are listed. Left out is what a plug-in has no
// part for (power amp, USB, network, screen, pedal sockets).
// The last SYSTEM page is our own: settings the DSP has that the device shows nowhere.
// RIG ends with a page for each fixed effect of the MK 2 (in the order of kFixedFx, Kipr.h); the MK 1 has a Transpose knob instead.
// "Perform" (2026-12-24) is behind PERFORM's key Edit: the page "Edit Performance", and for each slot the page of its Slot
// Settings with what goes to two MIDI devices when it is loaded.
void FirmwareUi::addPanelViews() {
  for (int cc : {1, 4, 7, 11}) {
    char path[32];
    std::snprintf(path, sizeof path, "System/MIDI/Controller%03d", cc);
    m_nrpnByPath[path] = kPedalKnob + cc;
    m_pathByNrpn[kPedalKnob + cc] = path;
  }
  m_nrpnByPath["MIDI/CurrentProgram"] = kPrgKnob;
  m_pathByNrpn[kPrgKnob] = "MIDI/CurrentProgram";
  for (auto& e : m_fmt["CurrentProgram"]) e.f.list.clear();   // its first two values would read Off and On
  for (const char* p : {"MidiOutPortA", "MidiOutPortB"}) for (auto& e : m_fmt[p]) e.f.list.clear();   // here a switch: there is no MIDI THRU
  // place: 0..3 the soft keys, 4..7 the soft knobs. "@name": a key that is no parameter (RackEngine::softAction). "=label": a key
  // that shows the entry of the parameter's list that is chosen. visible: a switch that has to be on ("!": off).
  struct Item { int place; const char* param; const char* label; const char* visible = ""; };
  struct Page { const char* title; std::vector<Item> items; };
  auto add = [&](const char* id, const std::vector<Page>& pages) {
    View v;
    v.id = id;
    for (const Page& p : pages) {
      for (const Item& d : p.items) {
        const bool action = d.param[0] == '@', choice = d.label[0] == '=';
        ViewItem it;
        it.param = d.param + action;
        if (!action && nrpnFor(it.param) < 0) continue;
        it.kind = action ? "action" : d.place > 3 ? "knob" : choice ? "modeselection" : "togglebutton";
        it.text = d.label + choice;
        it.visible = d.visible;
        it.place = (int)v.pages.size() * 8 + d.place;
        v.items.push_back(it);
      }
      v.pages.push_back(p.title);
    }
    const auto at = m_viewIndex.emplace(v.id, m_views.size());
    if (at.second) m_views.push_back(v);
    else m_views[at.first->second] = v;
  };
  static const char* const mk2 = "Profiler/Software/Feature/FeatureFixEffectsEnabled";
  static const char* const mk1 = "!Profiler/Software/Feature/FeatureFixEffectsEnabled";
  add("Rig", {
    {"Details", {{0, "@RigTags", "Rig Tags"}, {1, "@Favorite", "Favorite"}, {2, "Patch/SpilloverMute", "Spillover Off"},
                 {3, "@Snapshots", "Snapshots"}, {4, "Patch/Panorama", "Panorama"}, {5, "Patch/Transpose", "Transpose", mk1},
                 {6, "Patch/DelRev Balance", "DLY+REV R."}, {7, "Patch/Volume", "Rig Volume"}}},
    {"Tempo", {{0, "Patch/TempoEnable", "Tempo Enable"},
               {1, "Performance/PerformanceTempoEnable", "Use Perf.Tempo", "Panel/LCD/MainMode is PerformMode"},
               {3, "UI/LockStateTempo", "Lock Tempo"}, {4, "Patch/Tempo", "Rig Tempo", "!Performance/PerformanceTempoEnabled"},
               {4, "Performance/Tempo", "Perf.Tempo", "Performance/PerformanceTempoEnabled"}}},
    {"Volume Pedal", {{0, "UI/LockStateVolumePedal", "Lock Vol.Pedal"}, {3, "System/MIDI/VolumePedal_to_Wah", "WahPedal >Vol."},
                      {4, "Patch/VolumePedalLocation", "Location"}, {5, "Patch/VolumePedalRange", "Range"}}},
    {"Parallel Path", {{0, "Patch/ParallelPathEnable", "Parallel Path"}, {4, "Patch/ParallelPathMix", "Path Mix"}}},
    {"Morph", {{0, "@ClearModule", "Clear Module"}, {1, "@ClearAll", "Clear All"}, {2, "Patch/MorphSwitchMode", "Momentary"},
               {3, "@MorphButton", "Morph Button"},
               {4, "Patch/MorphRampRise_AsTime", "Rise Time", "!Patch/TempoEnable"}, {4, "Patch/MorphRampRise_AsNote", "Rise Time", "Patch/TempoEnable"},
               {5, "Patch/MorphRampFall_AsTime", "Fall Time", "!Patch/TempoEnable"}, {5, "Patch/MorphRampFall_AsNote", "Fall Time", "Patch/TempoEnable"},
               {7, "System/MIDI/Controller011", "Morph Pedal"}}},
    {"Effect Buttons", {{0, "@Fx1", "I"}, {1, "@Fx2", "II"}, {2, "@Fx3", "III"}, {3, "@Fx4", "IIII"}}},
    {"Transpose", {{1, "Patch/FixedTransposeMute", "On/Off", mk2}, {5, "Patch/Transpose", "Pitch", mk2}}},
    {"Noise Gate", {{1, "Patch/FixedNoiseGateMute", "On/Off", mk2}, {5, "Patch/FixedNoiseGateThreshold", "Threshold", mk2},
                    {6, "Patch/FixedNoiseGateRatio", "Decay", mk2}}},
    {"Compressor", {{1, "Patch/FixedCompressorMute", "On/Off", mk2}, {5, "Patch/FixedCompressorThreshold", "Threshold", mk2}}},
    {"Pure Booster", {{1, "Patch/FixedPureBoosterMute", "On/Off", mk2}, {5, "Patch/FixedPureBoosterVolume", "Volume", mk2}}},
    {"Wah Wah", {{1, "Patch/FixedWahMute", "On/Off", mk2}, {5, "Patch/FixedWahMode", "Pedal Mode", mk2}}},
    {"Vintage Chorus", {{1, "Patch/FixedVintageChorusMute", "On/Off", mk2}, {5, "Patch/FixedVintageChorusRate", "Rate", mk2},
                        {6, "Patch/FixedVintageChorusDepth", "Depth", mk2}, {7, "Patch/FixedVintageChorusMix", "Mix", mk2}}},
    {"Air Chorus", {{1, "Patch/FixedAirChorusMute", "On/Off", mk2}, {5, "Patch/FixedAirChorusDepth", "Depth", mk2},
                    {6, "Patch/FixedAirChorusMix", "Mix", mk2}}},
    {"Double Tracker", {{1, "Patch/FixedDoubleTrackerMute", "On/Off", mk2}, {5, "Patch/FixedDoubleTrackerLooseness", "Looseness", mk2},
                        {6, "Patch/FixedDoubleTrackerStereo", "Stereo", mk2}}},
  });
  // The amplifier and the cabinet on the display (the update file's pages are the Rig Manager's: ampKnobs below). EQ opens the third
  // page. Some amp models have no Middle, Presence or bright cap, a fixed place for the EQ, or call the Presence "Cut".
  static const char* const liquid = "Stack/Amp/AmpTypeIsSet";
  static const char* const native = "Stack/Cabinet/Is Native Profile";
  add("LCD Amplifier", {
    {"", {{0, "@RigTags", "Amp Tags"}, {4, "Stack/Amp/Definition", "Definition"}, {5, "Stack/Amp/PowerSagging", "Power Sagging"},
          {6, "Stack/Amp/Pick", "Pick"}, {7, "Stack/Amp/Compressor", "Compressor"}}},
    {"", {{0, "@RigTags", "Amp Tags"}, {4, "Stack/Amp/Clarity", "Clarity"}, {5, "Stack/Amp/TubeShape", "Tube Shape"},
          {6, "Stack/Amp/TubeBias", "Tube Bias"}, {7, "Stack/Amp/DirectMix", "Direct Mix"}}},
    {"", {{0, "Stack/Tonestack/TonestackPosition", "=EQ:", "!Stack/Amp/NoEQposSet"}, {2, "@Restore EQ", "Restore EQ", liquid},
          {4, "Stack/Tonestack/Bass", "Bass"}, {5, "Stack/Tonestack/Middle", "Middle", "!Stack/Amp/NoMiddleSet"}, {6, "Stack/Tonestack/Treble", "Treble"},
          {7, "Stack/Tonestack/Presence", "Presence", "!Stack/Amp/NoPresenceSet&!Stack/Amp/VoxTypeSet"}, {7, "Stack/Tonestack/Presence", "Cut", "Stack/Amp/VoxTypeSet"}}},
    {"", {{0, "@Restore Gain", "Restore Gain"}, {1, "@Restore Model", "Restore Model"}, {2, "@Restore EQ", "Restore EQ"}, {3, "@Burn", "Burn (hold)"},
          {4, "Stack/Amp/Gain", "Generic Gain"}, {5, "Stack/Amp/Type", "Amp Model"},
          {6, "Stack/Amp/BrightCabIntensity", "BrightCap Int.", "!Stack/Amp/NoBrightCabSet"}, {7, "Stack/Amp/AmpModelGainReference", "Gain Pot Ref."}}},
    {"", {{0, "@RigTags", "Amp Tags"}, {4, "Stack/Amp/CleanGain", "Clean Comp."}, {7, "Stack/Amp/Volume", "Volume"}}},
  });
  add("LCD Cabinet", {
    {"", {{0, "@RigTags", "Cabinet Tags"}, {4, "Stack/Cabinet/HighShift", "High Shift"}, {5, "Stack/Cabinet/LowShift", "Low Shift"},
          {6, "Stack/Cabinet/Charakter", "Character"}, {7, "Stack/Cabinet/PureCabinetRig", "Pure Cabinet"}}},
    {"", {{2, "@Restore Reso.", "Restore Reso.", native}, {4, "Stack/Cabinet/CabLowCut", "Low Cut"}, {5, "Stack/Cabinet/CabHighCut", "High Cut"},
          {6, "Stack/Cabinet/CabinetResonanceFrequency", "Reso. Freq.", native}, {7, "Stack/Cabinet/CabinetResonanceQFactor", "Reso. Intensity", native}}},
  });
  // What the file's own pages lack
  auto more = [&](const char* id, bool front, const std::vector<Item>& items) {
    const auto at = m_viewIndex.find(id);
    if (at == m_viewIndex.end()) return;
    std::vector<ViewItem> n;
    for (const Item& d : items) {
      ViewItem it;
      it.kind = d.label[0] == '=' ? "modeselection" : "knob";
      it.param = d.param;
      it.text = d.label + (d.label[0] == '=');
      it.visible = d.visible;
      if (nrpnFor(it.param) >= 0) n.push_back(it);
    }
    auto& all = m_views[at->second].items;
    all.insert(front ? all.begin() : all.end(), n.begin(), n.end());
  };
  more("Amplifier", true, {{0, "Stack/Amp/Gain", "Gain", "!Stack/Amp/AmpTypeIsSet"}, {0, "Stack/Amp/AmpModelGain", "Gain", liquid}});
  more("Amplifier", false, {{0, "Stack/Amp/CleanGain", "Clean Comp."}, {0, "Stack/Amp/Gain", "Generic Gain", liquid}, {0, "Stack/Amp/AmpModelGainReference", "Gain Pot Ref."},
                            {0, "Stack/Amp/BrightCabIntensity", "BrightCap Int.", "!Stack/Amp/NoBrightCabSet"}, {0, "Stack/Amp/Type", "=Amp Model"}});
  more("Cabinet", false, {{0, "Stack/Cabinet/CabLowCut", "Low Cut"}, {0, "Stack/Cabinet/CabHighCut", "High Cut"},
                          {0, "Stack/Cabinet/CabinetResonanceFrequency", "Reso. Freq.", native}, {0, "Stack/Cabinet/CabinetResonanceQFactor", "Reso. Intensity", native}});
  add("Input", {
    {"Input", {{4, "Input/NoiseGate Intensity", "Noise Gate"}, {5, "Input/InputCleanSense", "Clean Sens"},
               {6, "Input/InputDistortedSense", "Dist. Sens"}, {7, "Global/InputSource", "Input Source"}}},
    {"Input", {{4, "Global/InputReampVolume", "Reamp Sens", "Global/InputReampVolumeActive"}}},
  });
  add("Stack", {   // the first page: the names (PanelModel::Rebuild)
    {"Stack", {}},
    {"Stack", {{1, "Stack/Amp/[EnableParam]", "Amplifier"}, {2, "Stack/Cabinet/[EnableParam]", "Cabinet"}}},
  });
  std::vector<Page> scales;
  std::string step[24], title[6];
  for (int p = 0; p < 6; ++p) {
    title[p] = "Scale " + std::to_string(p / 3 + 1) + ": Step " + std::to_string(p % 3 * 4) + "-" + std::to_string(p % 3 * 4 + 3);
    scales.push_back({title[p].c_str(), {{0, "@User Scale 1", "Edit Scale 1"}, {1, "@User Scale 2", "Edit Scale 2"}}});
    for (int k = 0; k < 4; ++k) {
      const int n = p % 3 * 4 + k;
      step[p * 4 + k] = "Effects/StompEffects/UserScale " + std::to_string(p / 3 + 1) + "/Step" + (n < 10 ? "0" : "") + std::to_string(n);
      static const char* const kStep[12] = {"Step 0", "Step 1", "Step 2", "Step 3", "Step 4", "Step 5", "Step 6", "Step 7", "Step 8", "Step 9", "Step 10", "Step 11"};
      scales.back().items.push_back({4 + k, step[p * 4 + k].c_str(), kStep[n]});
    }
  }
  add("User Scales", scales);
  add("Output", {
    {"Output Source", {{0, "Global/MainOutputPadSwitch", "Main Out -12 dB"}, {1, "Global/MonitorCabinetOff", "Monitor Cab Off"},
                       {2, "Global/MonitorStereoEnable", "Monitor Stereo"}, {3, "Global/PureCabinetEnable", "Pure Cabinet"},
                       {4, "Global/MainOutputSource", "Main Out"},
                       {5, "Global/MonitorOutputSource", "Monitor Out", "!Global/MonitorStereoEnable"},
                       {5, "Global/MonitorStereoOutputSource", "Monitor Out", "Global/MonitorStereoEnable"},
                       {6, "Global/DirectOutputSource", "Direct Out"}, {7, "Global/SpdifOutputSource", "SPDIF Out"}}},
    {"Output Volumes", {{0, "Master/Link MainOutput", "Main Out Link"}, {1, "Master/Link MonitorOutput", "Monitor Link"},
                        {2, "Master/Link DirectOutput", "Direct Link"}, {3, "Master/Link Headphone", "Headph. Link"},
                        {4, "Global/Main Volume", "Main Vol."}, {5, "Global/Monitor Volume", "Monitor Vol."},
                        {6, "Global/Direct Volume", "Direct Vol."}, {7, "Global/Headphone Volume", "Headph. Vol."}}},
    {"Monitor Output EQ", {{0, "Global/MonitorCabinetOff", "Monitor Cab Off"}, {4, "Global/MonitorOutputEqBass", "Bass"},
                           {5, "Global/MonitorOutputEqMiddle", "Middle"}, {6, "Global/MonitorOutputEqTreble", "Treble"},
                           {7, "Global/MonitorOutputEqPresence", "Presence"}}},
    {"Main Output EQ", {{4, "Global/MasterOutputEqBass", "Bass"}, {5, "Global/MasterOutputEqMiddle", "Middle"},
                        {6, "Global/MasterOutputEqTreble", "Treble"}, {7, "Global/MasterOutputEqPresence", "Presence"}}},
    {"Output Filter", {{4, "Global/OutputLowCut", "Low Cut"}, {5, "Global/OutputHighCut", "High Cut"}}},
    {"Output AddOns", {{0, "Master/Link SpdifOutput", "SPDIF Link"}, {1, "Global/SpdifClockSource", "=SPDIF Clock Src"}, {2, "Global/PureCabinetEnable", "Pure Cabinet"},
                       {3, "Global/SpaceRouting", "Space >Headph."}, {4, "Global/Spdif Volume", "SPDIF Vol."},
                       {5, "Global/SpdifClockFrequency", "SPDIF Clock"}, {6, "Global/PureCabinet", "Pure Cabinet"}, {7, "Global/Space", "Space"}}},
    {"Aux In", {{0, "Global/AuxMonoSwitch", "Aux >Mono"},   // no Constant Latency: RackEngine::queueDsp
                {4, "Global/AuxToMainVolume", "Aux >Main"}, {5, "Global/AuxToMonitorVolume", "Aux >Monitor"},
                {6, "Global/AuxToHeadphoneVolume", "Aux >Headph."}}},
    {"Kemper Kone", {{0, "System/TwinConeEnable", "Kemper Kone"}, {1, "Global/MonitorStereoEnable", "Monitor Stereo"},
                     {2, "Global/MonitorFakeCabinetOff", "=Monitor Cabinet"}, {3, "System/BassBoost", "Bass Boost"},
                     {4, "Global/Monitor Volume", "Monitor Vol."}, {6, "System/SpeakerSelect", "Imprint Select"},
                     {7, "System/Sweetening", "Sweetening", "!Global/MonitorCabinetOff"}, {7, "System/Directivity", "Directivity", "Global/MonitorCabinetOff"}}},
  });
  add("System", {
    {"LCD / HW Setup", {{0, "@EditOwner", "Edit Owner"}, {1, "@InitGlobals", "Init Globals"}, {7, "Global/Tuner/HumFrequency", "Line Freq."}}},
    {"User Interface", {{0, "System/RigBrowseAutoload", "Rig Autoload"}, {1, "System/RigKeyMorphBehaviour", "Rig Btn Morph"},
                        {2, "Global/InOutLedsBlue", "Signal LEDs Blue"}, {3, "Global/Store/StoreSetsFavouritFlag", "Auto Favorite"},
                        {4, "System/QuickKeyFunction", "Quick Funct."}, {7, "Performance/Direct Select Enable", "Perf.Load"}}},
    // the DSP's looper (2026-11-21; MIDI CC 81 / 82, NRPN 125/88..94): its level and where it sits (Input = before the
    // rig, played through it; Output = after it, the default)
    {"Audio Setup", {{2, "Global/LooperLocation", "=Looper Location"},
                     {4, "Global/RigChangeCrossfadeTime", "Rig X-Fade"}, {5, "Global/LoopLevelAdjustment", "FX Loop Level"},
                     {6, "Global/LooperVolume", "Looper Volume"}}},
    {"Cabinet Tweaks", {{3, "Global/PureCabinetEnable", "Pure Cabinet"}, {4, "Global/PureCabinet", "Pure Cabinet"}}},
    // what else a pedal moves (2026-11-21; PanelLogic WahToVolume / WahToPitch / MorphToWah / MorphToPitch). RackEngine keeps
    // the links (the model forgets globals at a rig change)
    {"Pedal Links", {{0, "System/MIDI/VolumePedal_to_Wah", "WahPedal >Vol."}, {1, "System/MIDI/Morph_to_Wah", "MorphPedal >Wah"},
                     {2, "System/MIDI/PitchPedal_to_Wah", "WahPedal >Pitch"}, {3, "System/MIDI/Morph_to_Pitch", "MorphPed. >Pitch"},
                     {4, "System/MIDI/Controller011", "Morph Pedal"}, {5, "System/MIDI/Controller001", "Wah Pedal"},
                     {6, "System/MIDI/Controller007", "Volume Pedal"}, {7, "System/MIDI/Controller004", "Pitch Pedal"}}},
    {"Browser PrgChg", {{0, "@Assign", "Assign"}, {1, "@Unassign", "Unassign"}, {4, "MIDI/CurrentProgram", "PrgChg#"}}},
    {"Perform Mode: MIDI", {{0, "Global/MidiOutPortA", "Send to A"}, {1, "Global/MidiOutPortB", "Send to B"},
                            {4, "Global/MidiOutChannelA", "MIDI Channel A"}, {5, "Global/MidiOutChannelB", "MIDI Channel B"}}},
    {"More", {{4, "Global/Cabinet Blend", "Cabinet Blend"}, {5, "Global/DelayMixCtrl", "Delay Mix"}, {6, "Global/ReverbMixCtrl", "Reverb Mix"}}},
  });
  std::vector<Page> perf = {
    {"Edit Performance", {{0, "@PerfTags", "Perform. Tags"}, {1, "Performance/PerformanceTempoEnable", "Perform. Tempo"},
                          {2, "@PerfMidi", "MIDI Settings"}, {3, "@PerfSlots", "Slot Settings"}, {4, "Performance/Tempo", "Tempo"},
                          {5, "Performance/Key", "Key"}, {6, "Performance/Mode", "Tonality"}}}};
  std::string text[5][5];
  for (int k = 0; k < 5; ++k) {
    const std::string slot = "Slot " + std::to_string(k + 1);
    text[k][0] = slot + " MIDI";
    for (int i = 0; i < 4; ++i) text[k][1 + i] = "Performance/" + slot + (i < 2 ? "/MIDI Message 1/" : "/MIDI Message 2/") + (i % 2 ? "Number" : "Mode");
    const std::string* t = text[k];
    perf.push_back({t[0].c_str(), {{4, t[1].c_str(), "Device A"}, {5, t[2].c_str(), "MIDI Message", t[1].c_str()},
                                   {6, t[3].c_str(), "Device B"}, {7, t[4].c_str(), "MIDI Message", t[3].c_str()}}});
  }
  add("Perform", perf);
}

// Stomp pages that the update file's X/ProfilerViews.xml does not have: Kemper Fuzz, Double Tracker, Pulse / Saw Slicer
// and Pulse / Saw Autopanner. The device's own pages for these are compiled into the ARM program
// (CPUV2/profiler.bin, generated from ProfilerGUI*.xml) and were read from there on 2026-12-12 (OS 14.2.x): the order
// of the label / parameter string pairs the page builders load, the same order they use for the other pages. Labels
// and parameters below are those pairs; four knobs make a page, as on the device. Every parameter name is one the
// firmware's own Stomps.xml / ProfMIDI.xml defines (several as aliases of a generic slot parameter, which is how
// ModulationEdge reaches ModulationAmount's NRPN). Which page a type gets is the firmware's own rule
// ("KemperFuzz Selected", "DoubleTracker Selected", "TrSlicer Selected", "TrPanner Selected" in Stomps.xml).
// A firmware that brings its own page for one of these wins (the id is checked first).
// Not read from the device: the Rate knob's tempo / time twins and the Stereo knob use the visibility rules the
// existing Tremolo / Widener pages use ("Patch/Tempo Enabled", "Stomp Is Stereo"); the Slicer / Autopanner pages
// themselves use "Clock Enabled" / "Time Enabled" (see the comments at those pages).
void FirmwareUi::addStompViews() {
  const std::string ns = "Effects/StompEffects/Stomp 1/";
  struct Def { const char* kind; const char* param; const char* label; const char* visible; };
  auto put = [&](View& v, size_t at, const Def& d) {
    ViewItem it;
    it.kind = d.kind;
    it.param = ns + d.param;
    it.text = d.label;
    std::string vis = d.visible;
    bool neg = !vis.empty() && vis[0] == '!';
    if (neg) vis.erase(0, 1);
    if (!vis.empty() && vis.find('/') == std::string::npos) vis = ns + vis;   // a name in the stomp's own group
    it.visible = (neg ? "!" : "") + vis;
    if (nrpnFor(it.param) < 0) return;   // this firmware does not know the parameter
    v.items.insert(v.items.begin() + (long)std::min(at, v.items.size()), std::move(it));
  };
  auto add = [&](const char* id, std::initializer_list<Def> defs) {
    if (view(id)) return;
    View v;
    v.id = id;
    for (const Def& d : defs) put(v, v.items.size(), d);
    if (v.items.empty()) return;
    m_viewIndex[v.id] = m_views.size();
    m_views.push_back(std::move(v));
  };
  // What the device's pages have on top of the file's: read from profiler.bin like the pages below (2026-12-23). The switch makes
  // the Rate knob a note value or a time (PanelModel::SyncToggle).
  auto more = [&](const char* id, size_t at, const Def& d) {
    const auto v = m_viewIndex.find(id);
    if (v != m_viewIndex.end()) put(m_views[v->second], at, d);
  };
  for (const char* id : {"stomp_Tremolo", "stomp_ModulationFlangerSet", "stomp_ModulationPhaserSet"})
    more(id, 99, {"togglebutton", "ToTempo", "To Tempo", ""});
  more("stomp_EqStudio", 99, {"togglebutton", "ToTempo", "Steep Low", ""});
  more("stomp_EqStudio", 99, {"togglebutton", "DelayFilterIntensitySwitch", "Steep High", ""});
  more("stomp_AcousticSimulator", 99, {"knob", "Mix", "Mix", ""});
  more("stomp_AcousticSimulator", 99, {"knob", "Volume", "Volume", ""});
  more("stomp_DistortionSet1", 1, {"knob", "CompressorDrive", "Soft", "DistortionRecti Selected"});
  if (m_viewIndex.count("stomp_DistortionSet2"))
    for (ViewItem& it : m_views[m_viewIndex["stomp_DistortionSet2"]].items)   // the file's switch has no name: a choice of two
      if (it.param == ns + "FullOCSwitchLPHP") { it.kind = "modeselection"; it.text = "HP / LP"; }
  // Slips of the file (2026-12-24): Compressor56 is no rule, the device's page asks for the Compressor Sidechain (51); the second
  // time of the Loop Pitch Delay is a ratio like the Two Tap Delay's (measured: DelayTime2 does nothing there); the Echo
  // Reverb's Predelay goes up to 2000 ms (manual, and measured), not 320; the Graphic Equalizer's bands are an octave apart
  // from 63 Hz to 8 kHz (manual, and measured), not 80 Hz to 10 kHz as in the parameters' names.
  static const char* const kBands[8][2] = {{"EqHz80", "63 Hz"}, {"EqHz160", "125 Hz"}, {"EqHz320", "250 Hz"}, {"EqHz640", "500 Hz"},
                                           {"EqHz1250", "1 kHz"}, {"EqHz2500", "2 kHz"}, {"EqHz5000", "4 kHz"}, {"EqHz10000", "8 kHz"}};
  for (View& v : m_views)
    for (ViewItem& it : v.items) {
      for (const auto& b : kBands) if (it.param == ns + b[0]) it.text = b[1];
      if (v.id == "stomp_CompressorSet" && it.visible.find("Compressor56") != std::string::npos) it.visible.replace(it.visible.find("Compressor56"), 12, "Compressor51");
      if (v.id == "stomp_LoopPitchDelay" && it.param == ns + "DelayTime2") { it.param = ns + "DelayRatio2"; it.text = "Delay 2 Ratio"; }
      if (v.id == "stomp_EchoReverb" && it.param == ns + "Predelay") it.param = ns + "DelayTime2";
    }
  // The one-way Flanger and Phaser have a Rate of their own, up or down (the file shows ModulationRateBipolar, which does
  // nothing, or the Rate of the others), and no tempo. viewForType takes these before the page of the whole family.
  add("stomp_FlangerOneway", {
      {"knob", "DelayRatio2_Rate", "Rate", ""},
      {"knob", "ModulationDepth", "Depth", ""},
      {"knob", "ModulationManualBipolar", "Manual", ""},
      {"knob", "ModulationFeedback", "Feedback", ""},
      {"knob", "StereoSpread", "Stereo", "Stomp Is Stereo"},
      {"knob", "Mix", "Mix", ""},
      {"knob", "Ducking", "Ducking", ""},
      {"knob", "Volume", "Volume", ""},
  });
  add("stomp_PhaserOneway", {
      {"knob", "DelayRatio2_Rate", "Rate", ""},
      {"knob", "ModulationDepth", "Depth", ""},
      {"knob", "ModulationManualBipolar", "Manual", ""},
      {"knob", "ModulationFeedback", "Feedback", ""},
      {"knob", "ModulationSpread", "Peak Spread", ""},
      {"knob", "ModulationStages", "Stages", ""},
      {"knob", "StereoSpread", "Stereo", "Stomp Is Stereo"},
      {"knob", "Mix", "Mix", ""},
      {"knob", "Ducking", "Ducking", ""},
      {"knob", "Volume", "Volume", ""},
  });
  // Kemper Fuzz: Drive, Volume, Trans. Shape, Trans. Tone | Impedance LP, Definition, Octa, Mix, and the
  // "True Impedance" switch (DelayFilterIntensitySwitch, a Disabled / Enabled list)
  add("stomp_KemperFuzz", {
      {"knob", "DistortionDrive", "Drive", ""},
      {"knob", "Volume", "Volume", ""},
      {"knob", "TransistorShape", "Trans. Shape", ""},
      {"knob", "ModulationDepth", "Trans. Tone", ""},
      {"knob", "CompressorAttack", "Impedance LP", ""},
      {"knob", "ModulationLowCut", "Definition", ""},
      {"knob", "CompressorDrive", "Octa", ""},
      {"knob", "Mix", "Mix", ""},
      {"togglebutton", "DelayFilterIntensitySwitch", "True Impedance", ""},
  });
  // Double Tracker: Looseness, Stereo (stereo slots only), Detune, Volume
  add("stomp_DoubleTracker", {
      {"knob", "ModulationDepth", "Looseness", ""},
      {"knob", "DelayStereoSpread", "Stereo", "Stomp Is Stereo"},
      {"knob", "FlutterIntensity_cent", "Detune", ""},
      {"knob", "Volume", "Volume", ""},
  });
  // Pulse Slicer / Saw Slicer: Rate, Skew, Edge, Intensity | Ducking, Volume, and the "To Tempo" switch (ToTempo).
  // Re-read from profiler.bin on 2026-12-13 (both copies of the builder agree): the page loads the "To Tempo" switch
  // first, then Rate twice (ModulationRateTremoloAsNotation under the stomp's "Clock Enabled", ModulationRateTremoloAsTime
  // under "Time Enabled"), Skew = ModulationManual, Edge = ModulationEdge, Intensity = Mix, then Ducking and Volume.
  // The Rate pair follows the page's own switch, whatever condition it has here (PanelModel::ItemVisible, 2026-12-19).
  add("stomp_TrSlicer", {
      {"knob", "ModulationRateTremoloAsNotation", "Rate", "Patch/Tempo Enabled"},
      {"knob", "ModulationRateTremoloAsTime", "Rate", "!Patch/Tempo Enabled"},
      {"knob", "ModulationManual", "Skew", ""},
      {"knob", "ModulationEdge", "Edge", ""},
      {"knob", "Mix", "Intensity", ""},
      {"knob", "Ducking", "Ducking", ""},
      {"knob", "Volume", "Volume", ""},
      {"togglebutton", "ToTempo", "To Tempo", ""},
  });
  // Pulse Autopanner / Saw Autopanner: Rate, Skew, Edge, Stereo | Mix, Ducking, Volume, and the "To Tempo" switch.
  // profiler.bin has two copies of this page builder: one ends the first page after Edge (no Stereo), the other has
  // Stereo (StereoSpread) as the fourth knob. Which one the device shows is not known; this is the one with Stereo.
  add("stomp_TrPanner", {
      {"knob", "ModulationRateTremoloAsNotation", "Rate", "Patch/Tempo Enabled"},
      {"knob", "ModulationRateTremoloAsTime", "Rate", "!Patch/Tempo Enabled"},
      {"knob", "ModulationManual", "Skew", ""},
      {"knob", "ModulationEdge", "Edge", ""},
      {"knob", "StereoSpread", "Stereo", ""},
      {"knob", "Mix", "Mix", ""},
      {"knob", "Ducking", "Ducking", ""},
      {"knob", "Volume", "Volume", ""},
      {"togglebutton", "ToTempo", "To Tempo", ""},
  });
}

// Where the device's screen has the effects' knobs and keys. The pages of the update file are the Rig Manager's: one list per
// effect, in another order, and that is how the Rig Manager here shows them. These, "LCD <page id>", are for the display
// (PanelModel::CollectPage). Read from the page builders of the ARM program (CPUV2/profiler.bin, OS 14.2.2, 2026-12-24) like
// addPanelViews: only parameter names and places, the labels come from the file's pages.
// '|' = next page; "<digit><parameter>": soft key 0..3 or soft knob 4..7. In front of the digit: m = only in the mono slots A-D,
// s = only in the stereo slots. "{X}", "{!X}": only for the effects of the firmware's rule "X Selected" (or "X Enabled").
// "=label": where the file has none or one that says too little. "*" ends keys that are on every page.
void FirmwareUi::addLcdViews() {
  const std::string pos = "0DelayMixPrePost=Mix:,", duck = "|0DuckingPrePost=Ducking:,4Ducking",
      twoTap = pos + "1ToTempo=To Tempo,2Freeze,3Infinity,4DelayMix,5DelayTime1,5DelayNoteValue1,6DelayRatio2,6DelayNoteValue2,7Feedback,7InfinityFeedback",
      cuts = "|1DelayFilterIntensitySwitch=Cut More,4DelayLowCut,5DelayHighCut,6ReverseMix,s7DelayStereoSpread",
      tape = "|4DelayModulation,5FlutterIntensity,6FlutterShape,7Grit", swell = "|4Swell,5Smear,6DelayChorus",
      tapEnd = cuts + tape + swell + duck,
      quad = pos + "1Freeze,4DelayMix,5Feedback,6DelayLowCut,7DelayHighCut|0ToTempo=To Tempo,4DelayRatio4,4DelayNoteValue4,5DelayRatio3,5DelayNoteValue3,"
                   "6DelayRatio2,6DelayNoteValue2,7DelayTime1,7DelayNoteValue1",
      volPan = "|4DelayVolume4,5DelayVolume3,6DelayVolume2,7DelayVolume1|4DelayPanorama4,5DelayPanorama3,6DelayPanorama2,7DelayPanorama1",
      voices = "|0SmoothChords=Smooth Chords,1PureTuning,3FreezeFormants=Formant Shift,4Voice4Pitch,5Voice3Pitch,6Voice2Pitch,7Voice1Pitch",
      intervals = "|0SmoothChords=Smooth Chords,1PureTuning,3FreezeFormants=Formant Shift,4Voice4Interval,5Voice3Interval,6Voice2Interval,7Voice1Interval",
      formant = "|3FreezeFormants=Formant Shift,s4DelayStereoSpread,5DelayModulation,6Detune_cent,7FormantOffset",
      formantKey = "|3FreezeFormants=Formant Shift,s4DelayStereoSpread,5DelayModulation,6Key,7FormantOffset",
      quadEnd = "|2DuckingPrePost=Ducking:,4FlutterIntensity,5FlutterShape,6Ducking",
      dual = pos + "1ToTempo=To Tempo,4DelayMix,5DelayTime1,5DelayNoteValue1,6DelayTime2,6DelayNoteValue2,7VoiceMix",
      dual2 = dual + "|1FeedbackSyncSwitch=Feedback Sync,2Freeze,3DelayFilterIntensitySwitch=Cut More,4Feedback,5Feedback2,6DelayLowCut,7DelayHighCut",
      dual3 = "|4ReverseMix,s5DelayStereoSpread,6DelayChorus,7PedalTouchBoost",
      dual4 = "|2DuckingPrePost=Ducking:,4Swell,5Smear,6Ducking",
      dualEnd = dual3 + "|4DelayModulation,5FlutterIntensity,6FlutterShape" + dual4,
      epic = pos + "2Freeze,4DelayMix,5ReverbAttack,6DecayTimeSlow,7DelayModulation",
      epicEnd = "|3DuckingPrePost=Ducking:,4Swell,s5DelayStereoSpread,7Ducking",
      peaks = "|4DistortionDrive,5ModulationFeedback,6ModulationManualBipolar,7ModulationSpread",
      decays = "|4ReverbLowDecay,5ReverbHighDecay,6ReverbHighCut",
      eqEnd = "|4LowCut,5HighCut,7Volume|4Mix,5Ducking",
      rate = "0ToTempo=To Tempo,4ModulationRateTremoloAsNotation,4ModulationRateTremoloAsTime,",
      rate2 = "0ToTempo=To Tempo,4ModulationRateFlangerPhaserAsNotation,4ModulationRateFlangerPhaserAsTime,",
      flange = "|m4Mix,m5Ducking,s4StereoSpread,s5Mix,s6Ducking,7Volume",
      phase = "|4ModulationFeedback,5ModulationSpread,6ModulationStages,s7StereoSpread|4Mix,5Ducking,7Volume",
      mixes = "|4VoiceMix,5Mix2,m6Ducking,m7Volume,s6DelayStereoSpread|s4Ducking,s7Volume",
      pedal = "3System/MIDI/PitchPedal_to_Wah=WahPedal >Pitch",
      userScales = "0@User Scale 1=Edit Scale 1,1@User Scale 2=Edit Scale 2";
  const std::pair<const char*, std::string> table[] = {
      {"DistortionSet1", "4DistortionDrive,5CompressorDrive{DistortionRecti},6Ducking{DistortionRecti},6Mix{DistortionSetWithMix},7Volume"},
      {"DistortionSet2", "0FullOCSwitchLPHP{Full OC},4DistortionDrive,5DistortionTone,m6Volume,m7Mix{DistortionSetWithMix},s6Mix{DistortionSetWithMix},s7Volume"},
      {"MetalDS", "4DistortionDrive,6Mix,7Volume|4ParametricEqLowGain,5ParametricEqPeakGain,6ParametricEqPeakFreq,7ParametricEqHighGain"},
      {"KemperFuzz", "4DistortionDrive,5Volume,6TransistorShape,7ModulationDepth|4CompressorAttack,5ModulationLowCut,6CompressorDrive,7Mix"},
      {"KemperDrive", "4DistortionDrive,5DistortionTone,6Volume|4ModulationFb10,5ModulationLowCut,7Mix"},
      {"BoosterWithToneVolumeSet", "4DistortionTone,5Mix,6Ducking,7Volume"},
      {"BoosterWithVolumeSet", "7Volume"},
      {"BoosterWithRangeVolumeSet", "4PedalRange,7Volume"},
      {"EqParametric", "4EqHz80,5EqHz160,6EqHz320,7EqHz640|4EqHz1250,5EqHz2500,6EqHz5000,7EqHz10000" + eqEnd},
      {"EqStudio", "1ToTempo,3DelayFilterIntensitySwitch,4ParametricEqLowGain,5ParametricEqLowFreq,6ParametricEqHighGain,7ParametricEqHighFreq"
                   "|4ParametricEqPeakGain,5ParametricEqPeakFreq,6ParametricEqPeakQFactor|4ParametricEqPeakGain2,5ParametricEqPeakFreq2,"
                   "6ParametricEqPeakQFactor2" + eqEnd},
      {"EqMetal", "4ParametricEqLowGain,5ParametricEqPeakGain,6ParametricEqPeakFreq,7ParametricEqHighGain" + eqEnd},
      {"AcousticSimulator", "4Brilliance,5AccSimBass,6AccSimMid,7AccSimTreb|4Mix,5Volume"},
      {"Widener", "4ModulationDepth{!DelayWidener},4ModulationDepth_Intensity{DelayWidener},5ModulationRate{EqWidener},6Ducking{EqWidener}"},
      {"DoubleTracker", "4ModulationDepth,s5DelayStereoSpread,6FlutterIntensity_cent,7Volume"},
      {"CompressorSet", "4CompressorDrive,5CompressorAttack{!Compressor51}=Attack,5CompressorAttack{Compressor51}=Release,6CompressorSquash{!Compressor51}|4Mix,5Volume"},
      {"AutoSwell", "4ModulationRate,5CompressorDrive"},
      {"WahSet", "4Pitch{!WahSet2Set},4PitchBipolar{WahSet2Set},5Peak{!WahSet2Set},6PedalRange,7PeakRange{!WahSet2Set},7Voice2Pitch{WahFormatShifter}"
                 "|4PedalMode,s5StereoSpread{!WahPlusSet},6Mix{!WahPlusSet},7Ducking{!WahPlusSet},m6ModulationSpread{WahPlusSet},"
                 "m7ModulationStages{WahPlusSet},s5ModulationSpread{WahPlusSet},s6ModulationStages{WahPlusSet},s7StereoSpread{WahPlusSet}"
                 "|4PedalMode{WahPlusSet},6Mix{WahPlusSet},7Ducking{WahPlusSet}"
                 "|4PedalTouchAttack{PedalMode Touch},5PedalTouchRelease{PedalMode Touch},7PedalTouchBoost{PedalMode Touch}|4Volume"},
      {"VintageChorus", "4ModulationRate,5ModulationDepth,6ModulationCrossover,7Mix|4Ducking,s6StereoSpread,7Volume"},
      {"HyperChorus", "4ModulationDepth,5ModulationAmount,6ModulationCrossover,7Mix|5Ducking,s6StereoSpread,7Volume"},
      {"AirChorus", "4ModulationDepth,5ModulationCrossover|m4Volume,s4StereoSpread,s7Volume"},
      {"Vibrato", "4ModulationRate,5ModulationDepth_DetuneUni,6ModulationCrossover|4Ducking,7Volume"},
      {"RotarySpeaker", "0ModulationSpeedSwitch,4ModulationDistance,m7ModulationLowHighBalance,s6ModulationLowHighBalance,s7StereoSpread|4Mix,5Ducking,7Volume"},
      {"MicroPitch", "4ModulationDepth_DetuneUni,5ModulationCrossover,6Mix,7Ducking|m4Volume,s4StereoSpread,s7Volume"},
      {"Tremolo", rate + "5ModulationDepth,6Ducking,7Volume"},
      {"TrSlicer", rate + "5ModulationManual,6ModulationEdge,7Mix|5Ducking,7Volume"},
      {"TrPanner", rate + "5ModulationManual,6ModulationEdge,s7StereoSpread|4Mix,5Ducking,7Volume"},
      {"ModulationFlangerSet", rate2 + "5ModulationDepth,6ModulationManual,7ModulationFeedback" + flange},
      {"FlangerOneway", "4DelayRatio2_Rate,5ModulationDepth,6ModulationManualBipolar,7ModulationFeedback" + flange},
      {"ModulationPhaserSet", rate2 + "5ModulationDepth,6ModulationManual" + phase},
      {"PhaserOneway", "4DelayRatio2_Rate,5ModulationDepth,6ModulationManualBipolar" + phase},
      {"LoopSet", "0DelayMixPrePost{!Loop Distortion}=Mix:,4Mix{!Loop Distortion},5Ducking{!Loop Distortion},7Volume"},
      {"Transpose", "0SmoothChords=Smooth Chords,4Voice1Pitch"},
      {"PedalPitch", "0FreezeFormants=Freeze Formants,1SmoothChords=Smooth Chords,2PureTuning," + pedal + "*4Voice2Pitch,5Voice1Pitch,7Mix|4Ducking,7Volume"},
      {"PedalVinylStop", "0FreezeFormants=Freeze Formants," + pedal + ",4Mix,7Volume"},
      {"ChromaticPitch", "0SmoothChords=Smooth Chords,1PureTuning,3FreezeFormants=Formant Shift*4Voice1Pitch,5Voice2Pitch,6Detune_cent,7FormantOffset" + mixes},
      {"HarmonicPitch", userScales + ",2PureTuning,3FreezeFormants=Formant Shift*4Voice1Interval,5Voice2Interval,6Key,7FormantOffset" + mixes},
      {"Octaver", "4VoiceMix,5Mix2,6ModulationLowCut,s7StereoSpread|4Ducking,7Volume"},
      {"LegacyDelay", "0ToTempo=To Tempo,4DelayMix,5DelayTime1,5DelayNoteValue1,6DelayRatio2,6DelayNoteValue2,7Feedback|4CompressorAttack,5CompressorSquash,"
                      "6DelayModulation,7Ducking"},
      {"SingleDelay", pos + "1ToTempo=To Tempo,2Infinity,3Freeze,4DelayMix,5DelayTime1,5DelayNoteValue1,6Feedback,6InfinityFeedback,7ReverseMix"
                      "|1DelayFilterIntensitySwitch=Cut More,4DelayLowCut,5DelayHighCut,s6DelayStereoSpread,7DelayChorus" + tape + duck},
      {"DualDelay", dual + "|0Infinity,1FeedbackSyncSwitch=Feedback Sync,2Freeze,3DelayFilterIntensitySwitch=Cut More,4Feedback,4InfinityFeedback,5Feedback2,6DelayLowCut,"
                    "7DelayHighCut" + dual3 + tape + dual4},
      {"TwoTapDelay", twoTap + tapEnd},
      {"SerialTwoTapDelay", twoTap + "|2FeedbackSyncSwitch=Feedback Sync,4Mix2_Percent,5DelayRatio3,5DelayNoteValue3,6Feedback2" + tapEnd},
      {"KristallDelay", twoTap + "|1PureTuning,4Mix2_Percent,5Voice3Pitch,6Detune_cent" + tapEnd},
      {"LoopPitchDelay", twoTap + "|1PureTuning,4Mix2_Percent,5Voice3Pitch,6Detune_cent" + tapEnd},
      {"FrequencyShifterDelay", twoTap + "|4Mix,5PitchBipolar" + tapEnd},
      {"RhythmDelay", quad + volPan + "|s4DelayStereoSpread,5DelayModulation,6FlutterIntensity,7FlutterShape" + duck},
      {"QuadDelay", quad + volPan + "|s4DelayStereoSpread,5DelayModulation,6PedalTouchBoost" + quadEnd},
      {"DelayMelodyChromatic", quad + voices + volPan + formant + quadEnd},
      {"DelayMelodyHarmonic", quad + intervals + volPan + formantKey + quadEnd},
      {"DelayQuadChromatic", quad + voices + volPan + formant + "|4PedalTouchBoost,5FlutterIntensity,6FlutterShape" + duck},
      {"DelayQuadHarmonic", quad + intervals + volPan + formantKey + "|4PedalTouchBoost,5FlutterIntensity,6FlutterShape" + duck},
      {"DualChromatic", dual2 + "|0SmoothChords=Smooth Chords,1PureTuning,3FreezeFormants=Formant Shift,4Voice1Pitch,5Voice2Pitch,6Detune_cent,7FormantOffset" + dualEnd},
      {"DualHarmonic", dual2 + "|" + userScales + ",2PureTuning,3FreezeFormants=Formant Shift,4Voice1Interval,5Voice2Interval,6Key,7FormantOffset" + dualEnd},
      {"DualCrystal", dual2 + "|2PureTuning,4Mix2_Percent,5Voice1Pitch,6Voice2Pitch,7Detune_cent" + dualEnd},
      {"DualLoopPitch", dual2 + "|2PureTuning,4Mix2_Percent,5Voice1Pitch,6Voice2Pitch,7Detune_cent" + dualEnd},
      {"LegacyReverb", "4DelayMix,5DecayTime,6LegacyReverbType,7Predelay|4ReverbHighDecay,5CompressorAttack,6CompressorSquash,7Ducking"},
      {"EasyReverb", pos + "1Freeze,4DelayMix,5DecayTime,6FlutterIntensity" + decays},
      {"EchoReverb", pos + "1Freeze,2ToTempo=To Tempo,4DelayMix,5DecayEcho,6DelayTime2,6DelayNoteValue2,7Feedback2" + decays +
                     "|3DuckingPrePost=Ducking:,s4DelayStereoSpread,7Ducking"},
      {"NaturalReverb", pos + "1Freeze,3ToTempo=To Tempo,4DelayMix,5DecayTime,6DelaySize,7Predelay,7DelayNoteValue2"
                        "|0DelayFilterIntensitySwitch,4ReverbLowDecay,4ReverbLowMultiplier,5ReverbHighDecay,6ReverbHighCut,7DistortionToneLegacy"
                        "|4FlutterIntensity,5FlutterShape,s6DelayStereoSpread,7Swell|3DuckingPrePost=Ducking:,7Ducking"},
      {"EpicReverb", epic + decays + ",7DistortionToneLegacy" + epicEnd},
      {"FormantReverb", epic + peaks + decays + epicEnd},
      {"IonosphereReverb", epic + "|4Mix2_Percent,5Voice1Pitch,6Voice2Pitch,7Feedback2" + peaks + decays + ",7Grit" + epicEnd},
      {"SpringReverb", pos + "1Freeze,4DelayMix,5DecayTime,6Dripstone,7Grit" + decays + ",7ModulationManual"
                       "|3DuckingPrePost=Ducking:,4DelaySize,s5DelayStereoSpread,7Ducking"},
  };
  const std::string ns = "Effects/StompEffects/Stomp 1/";
  for (const auto& row : table) {
    const std::string id = std::string("stomp_") + row.first;
    if (!view(id)) continue;
    auto named = [&](const std::string& page, const std::string& path, bool number) -> const ViewItem* {
      for (const View& v : m_views)
        if (page.empty() ? v.id.compare(0, 6, "stomp_") == 0 : v.id == page)
          for (const ViewItem& it : v.items) if (number ? nrpnFor(it.param) == nrpnFor(path) : it.param == path) return &it;
      return nullptr;
    };
    View v;
    v.id = "LCD " + id;
    v.pages.resize((size_t)std::count(row.second.begin(), row.second.end(), '|') + 1);
    int page = 0;
    for (size_t at = 0, end; at < row.second.size(); at = end + 1) {
      end = std::min(row.second.find_first_of(",|*", at), row.second.size());
      std::string t = row.second.substr(at, end - at);
      ViewItem it;
      if (t[0] == 'm' || t[0] == 's') { it.visible = (t[0] == 'm' ? "!" : "") + ns + "Stomp Is Stereo"; t.erase(0, 1); }
      const size_t eq = t.find('='), brace = t.find('{');
      const std::string param = t.substr(1, std::min(eq, brace) - 1);
      it.param = param.find('/') == std::string::npos ? ns + param : param;
      it.place = page * 8 + (t[0] - '0');
      if (param[0] == '@') {   // a key that opens what it is the condition for
        it.kind = "action";
        it.param = it.visible = param.substr(1);
        it.text = t.substr(eq + 1);
        v.items.push_back(it);
        continue;
      }
      const ViewItem* file = named(id, it.param, false);
      if (!file) file = named(id, it.param, true);
      if (!file) file = named("", it.param, false);
      it.kind = t[0] > '3' ? "knob" : file && t.find(':') == std::string::npos ? file->kind : "modeselection";
      it.text = eq != std::string::npos ? t.substr(eq + 1) : file ? file->text : "";
      std::string rule;
      if (brace != std::string::npos) {
        std::string name = t.substr(brace + 1, t.find('}') - brace - 1);
        const bool no = name[0] == '!';
        name.erase(0, no);
        rule = (no ? "!" : "") + ns + name + (selectedMatches(name, 0) >= 0 ? " Selected" : " Enabled");
      } else if (file && param != "ToTempo" && file->visible.find(" Enabled") != std::string::npos) {
        rule = file->visible;
      }
      it.visible += (it.visible.empty() || rule.empty() ? "" : "&") + rule;
      v.items.push_back(it);
      if (end < row.second.size() && row.second[end] == '|') ++page;
      if (end < row.second.size() && row.second[end] == '*')
        for (size_t k = 0, n = v.items.size(); k < n; ++k)
          for (int p = 1; p < (int)v.pages.size(); ++p) { v.items.push_back(v.items[k]); v.items.back().place += p * 8; }
    }
    m_viewIndex[v.id] = m_views.size();
    m_views.push_back(std::move(v));
  }
}

bool FirmwareUi::loadViews(const std::string& path, std::string& err) {
  std::string text;
  if (!readFile(path, text)) { err = "cannot read " + path; return false; }
  auto doc = xml::parse(text);
  int blockCounter = 0;
  xml::forEach(*doc, [&](const xml::Node& n) {
    if (n.name != "view") return;
    View v;
    v.id = n.get("id");
    // walk this view's subtree, tracking the nearest enclosing <block>
    struct Walker {
      View& v; int& blocks;
      // a block's condition holds for its items ("&": theirs too). Not the FLOOR model's: its pages are replaced (addPanelViews)
      void go(const xml::Node& p, int block, const std::string& bvis = std::string()) {
        for (const auto& c : p.children) {
          if (c->name == "block") { const std::string e = c->get("visible"); go(*c, blocks++, e.find("StompEffects/") < e.size() ? e : bvis); continue; }
          if (c->name == "ref") {
            ViewItem it;
            it.param = c->get("is");
            it.kind = c->get("as");
            it.text = c->get("text");
            it.visible = c->get("visible");
            if (!bvis.empty()) it.visible = it.visible.empty() ? bvis : bvis + "&" + it.visible;
            it.block = block;
            v.items.push_back(std::move(it));
          }
          if (c->name != "view") go(*c, block, bvis);
        }
      }
    } w{v, blockCounter};
    w.go(n, -1);
    if (!v.id.empty()) { m_viewIndex[v.id] = m_views.size(); m_views.push_back(std::move(v)); }
  });
  if (m_views.empty()) { err = "no <view> elements in " + path; return false; }
  return true;
}

bool FirmwareUi::loadProfMidi(const std::string& path, std::string& err) {
  std::string text;
  if (!readFile(path, text)) { err = "cannot read " + path; return false; }
  m_profMidiPath = path;
  auto doc = xml::parse(text);
  xml::forEach(*doc, [&](const xml::Node& n) {
    if (n.name != "unit") return;
    ProfUnit u;
    u.id = n.get("id");
    u.ns = n.get("namespace");
    u.nrpnbase = parseInt(n.get("nrpnbase"), -1);
    int index = 0;
    for (const auto& c : n.children) {
      const std::string param = c->get("param");
      // some units repeat their namespace in the param ("Patch/MorphRampRise" in namespace "Patch")
      const bool qualified = !u.ns.empty() && param.compare(0, u.ns.size() + 1, u.ns + "/") == 0;
      const std::string full = u.ns.empty() || qualified ? param : u.ns + "/" + param;
      if (c->name == "nrpn") {
        const int explicitId = parseInt(c->get("id"), -1);
        const int nrpn = explicitId >= 0 ? explicitId : (u.nrpnbase >= 0 ? u.nrpnbase + index : -1);
        if (u.nrpnbase >= 0) u.params.push_back(param);
        if (const int shift = parseInt(c->get("shift"), 0)) m_shift[param] = shift;
        ++index;
        if (nrpn >= 0 && !param.empty()) {
          m_nrpnByPath.emplace(full, nrpn);
          m_pathByNrpn.emplace(nrpn, full);
        }
      } else if (c->name == "string") {
        const int sid = parseInt(c->get("id"), -1);
        if (sid >= 0 && !param.empty()) m_stringParam.emplace(sid, full);
      }
    }
    if (u.nrpnbase >= 0 && !u.params.empty()) {   // last definition wins, as in kipr2stream.py
      m_unitByBase[u.nrpnbase] = m_units.size();
      m_units.push_back(std::move(u));
    }
  });
  if (m_nrpnByPath.empty()) { err = "no <nrpn> definitions in " + path; return false; }
  return true;
}

bool FirmwareUi::loadDeviceTexts(const std::string& path, std::string& err) {
  std::string text;
  if (!readFile(path, text)) { err = "cannot read " + path; return false; }
  // <globalconst> carries its value as element text, which MiniXml drops -- scan the raw text.
  // First definition wins: the file redefines some constants in later, device-specific sections.
  size_t i = 0;
  while ((i = text.find("<globalconst id=\"", i)) != std::string::npos) {
    const size_t a = i + 17, b = text.find('"', a);
    const size_t gt = text.find('>', b), lt = text.find('<', gt);
    if (b == std::string::npos || gt == std::string::npos || lt == std::string::npos) break;
    const std::string id = text.substr(a, b - a);
    std::string val = text.substr(gt + 1, lt - gt - 1);
    while (!val.empty() && (val.back() == ' ' || val.back() == '\n' || val.back() == '\r')) val.pop_back();
    const int v = parseInt(val, -1);
    if (v >= 0) m_consts.emplace(id, (uint32_t)v);
    i = lt;
  }
  if (m_consts.empty()) { err = "no colour constants in " + path; return false; }
  return true;
}

void FirmwareUi::loadMatrix(const std::string& path) {
  m_matrixTargets.clear();
  m_matrixModifiers.clear();
  CborDoc doc;
  std::string err;
  if (!fileExists(path) || !loadCbor(path, doc, err)) return;
  std::vector<std::string> names;   // list order
  std::vector<int> nrpns;           // by list position
  for (const cbor::Value* e : doc.elements) {
    const auto& a = e->a;
    const int kind = (int)a[0].i;
    const std::string* name = a.size() > 1 ? doc.str(a[1]) : nullptr;
    if (!name) continue;
    if (kind == kList && *name == "ModMatrixTargetList 8Stomps" && a.back().isArray()) {
      for (const auto& entry : a.back().a)
        if (isElement(entry) && entry.a[0].i == kEntry && entry.a.size() >= 2)
          if (const std::string* t = doc.str(entry.a[1])) names.push_back(*t);
    } else if (kind == kIntTable && *name == "ModMatrixTargetNRPNs 8Stomps") {
      for (size_t k = 2; k < a.size(); ++k) nrpns.push_back(a[k].isInt() ? (int)a[k].i : -1);
    } else if (kind == kCompactList && *name == "ModifierList" && a.size() > 3 && a[2].isInt() && a[3].isInt()) {
      for (int64_t k = 0; k < a[2].i && a[3].i + k < (int64_t)doc.strings.size(); ++k)
        m_matrixModifiers.push_back(doc.strings[(size_t)(a[3].i + k)]);
    }
  }
  if (names.size() != nrpns.size()) return;   // not the layout this was written against
  for (size_t k = 0; k < names.size(); ++k) m_matrixTargets.emplace_back(nrpns[k], names[k]);
}

bool FirmwareUi::loadStomps(const std::string& path, std::string& err) {
  CborDoc doc;
  if (!loadCbor(path, doc, err)) return false;
  for (const cbor::Value* e : doc.elements) {
    const auto& a = e->a;
    const int kind = (int)a[0].i;
    const std::string* name = a.size() > 1 ? doc.str(a[1]) : nullptr;
    if (!name) continue;
    if (kind == kList && (*name == "ClassicTypes" || *name == "ClassicType4DisplayList") && a.back().isArray()) {
      auto& dst = *name == "ClassicTypes" ? m_typeNames : m_typeAbbrev;
      for (const auto& entry : a.back().a) {
        if (isElement(entry) && entry.a[0].i == kEntry && entry.a.size() >= 3 && entry.a[2].isInt()) {
          const std::string* t = doc.str(entry.a[1]);
          if (t) dst.emplace((int)entry.a[2].i, *t);
        }
      }
    } else if (kind == kAlias && a.size() > 2) {
      // [alias name, target parameter, ...]: an effect-specific name for one of the slot's generic
      // parameters (a reverb's "DecayTime" is the slot's "Feedback"); only the target has an NRPN.
      const std::string* target = doc.str(a[2]);
      if (target) m_alias.emplace(*name, *target);
    } else if (kind == kSet) {
      auto& s = m_typeSets[*name];
      for (size_t k = 2; k < a.size(); ++k) if (a[k].isInt()) s.insert((int)a[k].i);
    } else if (kind == kIntTable && (*name == "ColorSetLedType" || *name == "ColorSetDisplayType" ||
                                     *name == "ColorSetSTKLedType")) {
      auto& dst = *name == "ColorSetLedType" ? m_ledColors : *name == "ColorSetDisplayType" ? m_displayColors : m_nominalColors;
      dst.clear();
      for (size_t k = 2; k < a.size(); ++k) dst.push_back(a[k].isInt() ? (uint32_t)a[k].i : 0u);
    } else if (kind == kExpression && name->size() > 8 && name->compare(name->size() - 8, 8, " Enabled") == 0 && a.back().isArray()) {
      // "<Name> Enabled": [param P], or [param P] [const N]
      const auto& toks = a.back().a;
      const bool eq = toks.size() == 2 && isElement(toks[1]) && toks[1].a[0].i == kTokConst && toks[1].a.size() > 1 && toks[1].a[1].isInt();
      if ((toks.size() == 1 || eq) && isElement(toks[0]) && toks[0].a[0].i == kTokParam && toks[0].a.size() > 1)
        if (const std::string* p = doc.str(toks[0].a[1])) m_enabledExpr.emplace(name->substr(0, name->size() - 8), std::make_pair(*p, eq ? (int)toks[1].a[1].i : -1));
    } else if (kind == kExpression && name->size() > 9 &&
               name->compare(name->size() - 9, 9, " Selected") == 0 && a.back().isArray()) {
      // "<Name> Selected": [param Type] followed by [in-set S] or [const N] (then "and enabled")
      const auto& toks = a.back().a;
      if (toks.size() >= 2 && isElement(toks[0]) && toks[0].a[0].i == kTokParam && toks[0].a.size() > 1) {
        const std::string* p = doc.str(toks[0].a[1]);
        if (p && *p == "Type" && isElement(toks[1]) && toks[1].a.size() > 1) {
          SelectExpr se;
          if (toks[1].a[0].i == kTokInSet) {
            const std::string* sn = doc.str(toks[1].a[1]);
            if (sn) { se.isSet = true; se.set = *sn; }
          } else if (toks[1].a[0].i == kTokConst && toks[1].a[1].isInt()) {
            se.value = (int)toks[1].a[1].i;
          }
          if (!se.isSet && se.value < 0) {
            // a longer rule (the Widener's "Type is 101 or 102 or 103"): collect its constants when nothing but Type is read
            bool onlyType = true;
            std::vector<int> vals;
            for (size_t k = 1; k < toks.size(); ++k) {
              if (!isElement(toks[k])) continue;
              if (toks[k].a[0].i == kTokConst && toks[k].a.size() > 1 && toks[k].a[1].isInt() && toks[k].a[1].i > 1) vals.push_back((int)toks[k].a[1].i);
              else if (toks[k].a[0].i == kTokParam || toks[k].a[0].i == kTokInSet) onlyType = false;
            }
            if (onlyType && !vals.empty()) se.any = vals;
          }
          if (se.isSet || se.value >= 0 || !se.any.empty())
            m_selectExpr.emplace(noSpaces(name->substr(0, name->size() - 9)), se);
        }
      }
    }
  }
  if (m_typeNames.empty()) { err = "no effect type list in " + path; return false; }
  return true;
}

// ---- value display --------------------------------------------------------------------------------

void FirmwareUi::loadTemplates(const std::string& path) {
  std::string text;
  if (!readFile(path, text)) return;
  auto doc = xml::parse(text);
  xml::forEach(*doc, [&](const xml::Node& n) {
    if (n.name != "globaltemplate") return;
    auto& t = m_templates[n.get("id")];
    for (const auto& a : n.attrs) t[a.first] = a.second;
  });
}

const std::vector<std::pair<int, std::string>>* FirmwareUi::listEntries(const std::string& id) const {
  auto it = m_listOrder.find(id);
  return it == m_listOrder.end() ? nullptr : &it->second;
}

std::string FirmwareUi::listText(const std::string& id, int value) const {
  auto l = m_lists.find(id);
  if (l != m_lists.end()) {
    auto e = l->second.find(value);
    if (e != l->second.end()) return e->second;
  }
  if (const auto* o = listEntries(id))
    for (const auto& e : *o) if (e.first == value) return e.second;
  return std::string();
}

void FirmwareUi::loadFormatsCbor(const std::string& path) {
  CborDoc doc;
  std::string err;
  if (!fileExists(path) || !loadCbor(path, doc, err)) return;
  // items: [0] self-describe tag, [1] strings, [2] range table ([min,max,center,default] rows), [3..] trees
  const cbor::Value* ranges = nullptr;
  if (doc.items.size() > 2 && doc.items[2].isArray() && !doc.items[2].a.empty() && doc.items[2].a[0].isArray())
    ranges = &doc.items[2];
  auto rangeAt = [&](const cbor::Value& v, ParamFormat& f) {
    if (!ranges || !v.isInt() || v.i < 0 || (size_t)v.i >= ranges->a.size()) return false;
    const auto& r = ranges->a[(size_t)v.i].a;
    if (r.size() < 3 || !r[0].isInt() || !r[1].isInt() || !r[2].isInt()) return false;
    f.min = (int)r[0].i; f.max = (int)r[1].i; f.center = (int)r[2].i;
    if (r.size() > 3 && r[3].isInt()) f.def = (int)r[3].i;
    return true;
  };
  std::function<void(const cbor::Value&, std::vector<std::string>&)> walk =
      [&](const cbor::Value& n, std::vector<std::string>& chain) {
    if (!isElement(n)) {
      if (n.isArray()) for (const auto& c : n.a) walk(c, chain);
      return;
    }
    const auto& a = n.a;
    const int kind = (int)a[0].i;
    const std::string* name = a.size() > 1 ? doc.str(a[1]) : nullptr;
    if (!name && kind == kParam && a.size() > 1 && a[1].type == cbor::Value::Type::Tag) name = doc.str(a[1].a[0]);   // "DelayVolume{0}": findFmt
    bool pushed = false;
    if (kind == kGroup && a.size() > 1) {
      chain.push_back(name ? *name : std::string("*"));   // tagged (templated) group ids: wildcard
      pushed = true;
    } else if (kind == kList && name && a.back().isArray()) {
      std::map<int, std::string> entries;
      std::vector<std::pair<int, std::string>> ordered;
      for (const auto& e : a.back().a) {
        // [entry, text, value] or, with attributes, [entry, text, attrs, value] (e.g. System.xml's LooperStateList;
        // before 2026-11-21 those lists came out empty), or without a value: 0, 1, ... (the Tremolo's rates)
        if (!isElement(e) || e.a[0].i != kEntry || e.a.size() < 2) continue;
        const cbor::Value& val = e.a.size() > 2 && e.a[2].isInt() ? e.a[2] : e.a.back();
        if (!val.isInt()) continue;
        const int v = e.a.size() > 2 ? (int)val.i : (int)ordered.size();
        if (const std::string* t = doc.str(e.a[1])) {
          const std::string s = t->substr(0, t->find_last_not_of(' ') + 1);   // "User Scale1        "
          entries[v] = s;
          ordered.emplace_back(v, s);
        }
      }
      if (!entries.empty()) {
        std::string q;
        for (const auto& c : chain) q += c + "/";
        m_lists.emplace(*name, entries);
        m_lists.emplace(q + *name, entries);
        m_listOrder.emplace(*name, ordered);
        m_listOrder.emplace(q + *name, ordered);
      }
    } else if (kind == kCompactList && name && a.size() > 3 && a[2].isInt() && a[3].isInt()) {
      // [name, count, first string]: labels are `count` consecutive string-table entries, values 0..
      std::map<int, std::string> entries;
      for (int64_t k = 0; k < a[2].i && a[3].i + k < (int64_t)doc.strings.size(); ++k)
        entries[(int)k] = doc.strings[(size_t)(a[3].i + k)];
      if (!entries.empty()) {
        std::string q;
        for (const auto& c : chain) q += c + "/";
        m_lists.emplace(*name, entries);
        m_lists.emplace(q + *name, entries);
      }
    } else if ((kind == kParam || kind == kAlias) && name && a.size() > 3) {
      FmtEntry e;
      e.chain = chain;
      size_t k = 3;
      if (kind == kParam) {
        e.hasRange = rangeAt(a[2], e.f);
      } else {
        if (const std::string* t = doc.str(a[2])) { e.aliasOf = *t; m_alias.emplace(*name, *t); }
        const int flags = a[3].isInt() ? (int)a[3].i : 0;
        k = 4;
        if ((flags & 16) && a.size() > 4 && a[4].isInt()) { e.centerOverride = (int)a[4].i; k = 5; }
      }
      for (; k < a.size(); ++k)
        if (a[k].isInt())
          if (const std::string* t = doc.str(a[k])) if (!t->empty()) e.strings.push_back(*t);
      m_fmt[*name].push_back(std::move(e));
    }
    for (size_t k = 1; k < a.size(); ++k) {
      if (!a[k].isArray()) continue;
      const std::string* alias = nullptr;   // one with flag 16 has its display rule after it, not in it (the scales of the amp models, Stack.xml)
      for (const auto& c : a[k].a) {
        if (const std::string* rule = alias && c.isInt() ? doc.str(c) : nullptr) m_fmt[*alias].back().strings.push_back(*rule);
        walk(c, chain);
        alias = isElement(c) && c.a[0].i == kAlias && c.a.size() > 3 ? doc.str(c.a[1]) : nullptr;
      }
    }
    if (pushed) chain.pop_back();
  };
  for (size_t i = 3; i < doc.items.size(); ++i) {
    std::vector<std::string> chain;
    walk(doc.items[i], chain);
  }
}

void FirmwareUi::loadFormatsXml(const std::string& path) {
  std::string text;
  if (!readFile(path, text)) return;
  auto doc = xml::parse(text);
  std::function<void(const xml::Node&, std::vector<std::string>&)> walk = [&](const xml::Node& n, std::vector<std::string>& chain) {
    for (const auto& cp : n.children) {
      const xml::Node& c = *cp;
      if (c.name == "group") {
        // "Model <x>" groups hold per-model variants of the same global parameters, not a namespace.
        // The rack and the head are the "Classic" model; the other models' definitions are skipped.
        const std::string id = c.get("id", "*");
        if (id.compare(0, 6, "Model ") == 0) {
          if (id == "Model Classic") walk(c, chain);
          continue;
        }
        chain.push_back(id);
        walk(c, chain);
        chain.pop_back();
        continue;
      }
      if (c.name == "list") {
        std::map<int, std::string> entries;
        for (const auto& e : c.children)
          if (e->name == "entry") entries[parseInt(e->get("value", e->get("index")), 0)] = e->trimmedText();
        if (!entries.empty()) {
          std::string q;
          for (const auto& g : chain) q += g + "/";
          m_lists.emplace(c.get("id"), entries);
          m_lists.emplace(q + c.get("id"), entries);
        }
        continue;
      }
      if (c.name == "param" && !c.get("id").empty()) {
        // attributes, falling back through the globaltemplate chain (ref=)
        auto attr = [&](const char* key) -> std::string {
          if (const std::string* v = c.attr(key)) return *v;
          std::string ref = c.get("ref");
          for (int depth = 0; depth < 8 && !ref.empty(); ++depth) {
            auto it = m_templates.find(ref);
            if (it == m_templates.end()) break;
            auto v = it->second.find(key);
            if (v != it->second.end()) return v->second;
            auto r = it->second.find("ref");
            ref = r == it->second.end() ? std::string() : r->second;
          }
          return {};
        };
        FmtEntry e;
        e.chain = chain;
        const int mn = parseInt(attr("min"), INT32_MIN), mx = parseInt(attr("max"), INT32_MIN);
        if (mn != INT32_MIN && mx != INT32_MIN) {
          e.hasRange = true;
          e.f.min = mn; e.f.max = mx;
          const int ce = parseInt(attr("center"), INT32_MIN);
          e.f.center = ce == INT32_MIN ? mn : ce;
          const int de = parseInt(attr("default"), INT32_MIN);
          if (de != INT32_MIN) e.f.def = de;
        }
        if (!attr("display").empty()) e.strings.push_back(attr("display"));
        if (!attr("list").empty()) e.strings.push_back(attr("list"));
        m_fmt[c.get("id")].push_back(std::move(e));
        continue;
      }
      walk(c, chain);
    }
  };
  std::vector<std::string> chain;
  walk(*doc, chain);
}

void FirmwareUi::resolveFormats() {
  // classify the collected strings now that every list is known
  for (auto& kv : m_fmt)
    for (auto& e : kv.second)
      for (const auto& t : e.strings) {
        if (isDisplayRule(t)) e.f.display = t;
        else if (t == "Profiler/Global/Morph") e.f.morph = true;
        else if (m_lists.count(t)) e.f.list = t;
      }
  // The amp models (Stack.xml): Stack/Amp/Type and AmpModelOriginal are templates, "Amp [AmpTypeFeature]/...". Of its two lists the
  // device has "Release" (manual 14.2 p. 100). Rigs from before Liquid Profiles can have 0, the same as the first, "Kemper Generic".
  static const char* const kModels = "Amp Release/amptypelist";
  if (auto l = m_lists.find(kModels); l != m_lists.end()) {
    l->second.emplace(0, l->second.begin()->second);
    for (const char* p : {"Type", "AmpModelOriginal"}) {
      auto& all = m_fmt[p];
      auto in = [&all](const std::vector<std::string>& chain) { return std::find_if(all.begin(), all.end(), [&](const FmtEntry& e) { return e.chain == chain; }); };
      const auto def = in({"Amp Release"}), amp = in({"Stack", "Amp"});
      if (def == all.end() || amp == all.end()) continue;
      amp->f = def->f;
      amp->f.list = kModels;
      amp->hasRange = true;
    }
  }
  for (const auto& s : m_shift)
    for (auto& e : m_fmt[s.first]) {
      e.f.shift = s.second;
      for (int* v : {&e.f.min, &e.f.max, &e.f.center, &e.f.def}) *v *= *v > 0 ? 1 << s.second : 1;
    }
  // aliases take the generic parameter's range (and rule/list unless they declare their own)
  for (auto& kv : m_fmt)
    for (auto& e : kv.second) {
      if (e.aliasOf.empty()) continue;
      auto it = m_fmt.find(e.aliasOf);
      if (it == m_fmt.end()) continue;
      const FmtEntry* best = nullptr;
      for (const auto& t : it->second)
        if (t.aliasOf.empty() && t.hasRange && (!best || t.chain == e.chain)) best = &t;
      if (!best) continue;
      const std::string disp = e.f.display, list = e.f.list;
      e.f = best->f;
      e.hasRange = true;
      if (!disp.empty()) e.f.display = disp;
      if (!list.empty()) e.f.list = list;
      if (e.centerOverride >= 0) e.f.center = e.centerOverride;
    }
  // Some value lists: the declared range and default count the entries, while a rig stores the entry's own value (2026-12-23).
  // Voice1Interval: 0..53, default 22, its values are 42..95 and entry 22 is 64 = Unison (Paste, UNDO and a newly chosen harmony
  // effect used to set values that are not in the list); Rotary Speaker's speed: 0..1, its values are 0 and 16383. From here on
  // min / max / default are values.
  for (auto& kv : m_fmt)
    for (auto& e : kv.second) {
      const auto* l = e.hasRange ? listEntries(e.f.list) : nullptr;
      if (!l || (int)l->size() != e.f.max - e.f.min + 1) continue;
      const auto ends = std::minmax_element(l->begin(), l->end());
      if (ends.first->first == e.f.min && ends.second->first == e.f.max) continue;
      for (int* at : {&e.f.def, &e.f.center})
        if (*at >= e.f.min && *at <= e.f.max) *at = (*l)[(size_t)(*at - e.f.min)].first;
      e.f.min = ends.first->first;
      e.f.max = ends.second->first;
    }
}

const FirmwareUi::FmtEntry* FirmwareUi::findFmt(const std::string& path) const {
  const auto seg = splitPath(path);
  if (seg.empty()) return nullptr;
  auto it = m_fmt.find(seg.back());
  if (it == m_fmt.end()) it = m_fmt.find(seg.back().substr(0, seg.back().size() - 1) + "{0}");   // DelayVolume1..4
  if (it == m_fmt.end()) {
    // not defined under this name: an alias of a generic parameter may be (DecayTime -> Feedback)
    auto al = m_alias.find(seg.back());
    if (al == m_alias.end()) return nullptr;
    it = m_fmt.find(al->second);
    if (it == m_fmt.end()) return nullptr;
  }
  // the definition whose group chain matches the most trailing path segments (all of its chain)
  const FmtEntry* best = nullptr;
  int bestScore = -1;
  for (const auto& e : it->second) {
    if (!e.hasRange && e.f.list.empty() && e.f.display.empty()) continue;
    const size_t n = e.chain.size();
    if (n > seg.size() - 1) continue;
    bool ok = true;
    int score = 0;
    for (size_t k = 0; k < n && ok; ++k) {
      const std::string& want = e.chain[n - 1 - k];
      const std::string& have = seg[seg.size() - 2 - k];
      if (want == "*" || want == have) ++score;
      else ok = false;
    }
    if (ok && score > bestScore) { best = &e; bestScore = score; }
  }
  if (best || seg.size() < 3) return best;
  const size_t leaf = path.rfind('/');   // in the group around it: Stomps.xml has Feedback2 beside the slots, not in them
  return findFmt(path.substr(0, path.rfind('/', leaf - 1)) + path.substr(leaf));
}

// The gain and the tone stack of a Liquid Profile read like the reference amp's own knobs (1..10, 0..11, ...): the firmware's name
// of `path` with the scale of that amp model.
std::string FirmwareUi::ampScale(const std::string& path, int ampType) const {
  static const char* const kScales[][4] = {{"ScaleFanSet", "UniFan", "AmpModelFenGain", "AmpGainRefFen"},
                                           {"ScaleBMSet", "UniBM", "AmpModelBMGain", "AmpGainRefBM"},
                                           {"ScaleSoldSet", "UniSold", "AmpModelSoldGain", "AmpGainRefSold"}};
  const std::string eq = "Stack/Tonestack/", name = path.substr(path.rfind('/') + 1);
  const bool gain = path == "Stack/Amp/AmpModelGain", ref = path == "Stack/Amp/AmpModelGainReference";
  if (ampType < 2 || !(gain || ref || (path == eq + name && (name == "Bass" || name == "Middle" || name == "Treble" || name == "Presence")))) return path;
  for (const auto& s : kScales)
    if (typeInSet(ampType, s[0])) return gain || ref ? std::string("Stack/Amp/") + s[gain ? 2 : 3] : path + s[1];
  return gain || ref ? path : path + "Uni";
}

const ParamFormat* FirmwareUi::paramFormat(const std::string& path) const {
  const FmtEntry* e = findFmt(path);
  return e ? &e->f : nullptr;
}

std::string FirmwareUi::formatValue(const std::string& path, int v, bool* exact) const {
  if (exact) *exact = true;
  char buf[64];
  const ParamFormat* pf = paramFormat(path);
  ParamFormat f = pf ? *pf : ParamFormat();
  if (!f.list.empty()) {
    v >>= f.shift;
    auto l = m_lists.find(f.list);
    if (l != m_lists.end()) {
      auto e = l->second.find(v);
      if (e != l->second.end()) return e->second;
    }
    v <<= f.shift;
  } else if (f.display.empty() && (f.max == 1 || path == "Effects/Mute" || path.find("[EnableParam]") != std::string::npos)) return v ? "On" : "Off";
  std::string out;
  if (pf && m_arm.format(f, v, out)) return out;
  // no rule we can reproduce (or its tables are not loaded): a 0..10 / -5..+5 approximation
  if (exact) *exact = false;
  ParamFormat g = f;
  g.display = "Ten:1";
  if (m_arm.format(g, v, out)) return out;
  snprintf(buf, sizeof buf, "%.1f", v * 10.0 / 16383.0);
  return buf;
}

const View* FirmwareUi::view(const std::string& id) const {
  auto it = m_viewIndex.find(id);
  return it == m_viewIndex.end() ? nullptr : &m_views[it->second];
}

bool FirmwareUi::selects(const SelectExpr& se, int typeId) const {
  if (se.isSet) return typeInSet(typeId, se.set);
  if (!se.any.empty()) return std::find(se.any.begin(), se.any.end(), typeId) != se.any.end();
  return se.value == typeId;
}

std::string FirmwareUi::viewForType(int typeId) const {
  if (typeId <= 0) return {};
  // Pages that several effect types share are chosen by a rule under another name than the page's:
  // Metal DS is "DistortionMetal", the Tremolo page also serves the Photocell and Harmonic Tremolo ("TremoloFXSet").
  // (Kemper Fuzz, Double Tracker, the Slicers and the Autopanners have no page in the update file; addStompViews() adds them.)
  static const std::map<std::string, std::vector<std::string>> also = {
      {"MetalDS", {"DistortionMetal"}}, {"Tremolo", {"TremoloFXSet"}}};
  for (const char* own : {"FlangerOneway", "PhaserOneway"})   // also in the set of a shared page, which comes first below
    if (selectedMatches(own, typeId) == 1 && view(std::string("stomp_") + own)) return std::string("stomp_") + own;
  for (const auto& v : m_views) {
    if (v.id.compare(0, 6, "stomp_") != 0) continue;
    const std::string key = noSpaces(v.id.substr(6));
    auto it = m_selectExpr.find(key);
    if (it != m_selectExpr.end()) {
      if (selects(it->second, typeId)) return v.id;
    } else if (typeInSet(typeId, v.id.substr(6))) {
      return v.id;
    }
    const auto al = also.find(key);
    if (al == also.end()) continue;
    for (const auto& name : al->second) {
      const auto ex = m_selectExpr.find(name);
      if (ex != m_selectExpr.end() && selects(ex->second, typeId)) return v.id;
    }
  }
  return {};
}

int FirmwareUi::selectedMatches(const std::string& name, int typeId) const {
  auto it = m_selectExpr.find(noSpaces(name));
  if (it == m_selectExpr.end()) return -1;
  return selects(it->second, typeId) ? 1 : 0;
}

int FirmwareUi::nrpnFor(const std::string& path) const {
  auto it = m_nrpnByPath.find(path);
  if (it != m_nrpnByPath.end()) return it->second;
  const size_t slash = path.rfind('/');
  if (slash == std::string::npos) return -1;
  auto al = m_alias.find(path.substr(slash + 1));
  if (al == m_alias.end()) return -1;
  it = m_nrpnByPath.find(path.substr(0, slash + 1) + al->second);
  return it == m_nrpnByPath.end() ? -1 : it->second;
}
std::string FirmwareUi::pathFor(int nrpn) const {
  auto it = m_pathByNrpn.find(nrpn);
  return it == m_pathByNrpn.end() ? std::string() : it->second;
}
int FirmwareUi::unitBase(int nrpn) const {
  auto it = m_unitByBase.upper_bound(nrpn);
  if (it == m_unitByBase.begin()) return -1;
  --it;
  return nrpn < it->first + (int)m_units[it->second].params.size() ? it->first : -1;
}

int FirmwareUi::unitSize(int nrpnbase) const {
  auto it = m_unitByBase.find(nrpnbase);
  return it == m_unitByBase.end() ? 0 : (int)m_units[it->second].params.size();
}
const std::vector<std::string>* FirmwareUi::unitParams(int nrpnbase) const {
  auto it = m_unitByBase.find(nrpnbase);
  return it == m_unitByBase.end() ? nullptr : &m_units[it->second].params;
}
std::string FirmwareUi::stringParam(int stringId) const {
  auto it = m_stringParam.find(stringId);
  return it == m_stringParam.end() ? std::string() : it->second;
}
std::string FirmwareUi::typeName(int typeId) const {
  auto it = m_typeNames.find(typeId);
  return it == m_typeNames.end() ? std::string() : it->second;
}
std::string FirmwareUi::typeAbbrev(int typeId) const {
  auto it = m_typeAbbrev.find(typeId);
  return it == m_typeAbbrev.end() ? std::string() : it->second;
}
bool FirmwareUi::typeInSet(int typeId, const std::string& set) const {
  auto it = m_typeSets.find(set);
  return it != m_typeSets.end() && it->second.count(typeId);
}
// The category the device's own effect select screen puts the type in (Stomps.xml's ClassicCategoryList: type -> category)
std::string FirmwareUi::typeFamily(int typeId) const { return typeId ? listText("ClassicCategoryList", typeId) : std::string(); }
// The colour tables (ColorSetLedType / ColorSetDisplayType / ColorSetSTKLedType, indexed by type id) have
// 183 entries in 14.2.x: types 0..182. Effects added later have larger ids -- Ionosphere Reverb 183, Spring
// Reverb 193 -- and got no colour, so their LED never lit and the rig page's effect chain showed them as off
// even while they were on (2026-11-19: a DLY slot holding Spring Reverb, as in the Profiling 2.0 pack's Soft
// Egg rig, had a dark LED while ON/OFF on its page said "On"; PanelModel::Rebuild lights only colours > 1).
// How the ARM resolves an id past the end of its table is not known (not disassembled). The firmware data does
// say which colour family such a type belongs to: Stomps.xml's "*ColorSet" sets (ReverbColorSet lists 64,
// 177-184 and 193; DelayColorSet, GateColorSet...). So an id outside a table takes the colour of a member of
// the same colour set that is inside it -- the colour most of those members have (all reverbs in the table
// are the same green; DelayColorSet mixes two greens). This is an inference from the data, not a value read
// from the ARM; ids that are in no colour set stay 0.
uint32_t FirmwareUi::colorOf(const std::vector<uint32_t>& table, int typeId) const {
  if (typeId < 0) return 0u;
  if ((size_t)typeId < table.size()) return table[(size_t)typeId];
  for (const auto& kv : m_typeSets) {
    const std::string& n = kv.first;
    if (n.size() < 8 || n.compare(n.size() - 8, 8, "ColorSet") != 0 || !kv.second.count(typeId)) continue;
    std::map<uint32_t, int> votes;
    for (int t : kv.second)
      if (t > 0 && (size_t)t < table.size() && table[(size_t)t] > 1) ++votes[table[(size_t)t]];
    uint32_t best = 0u;
    int most = 0;
    for (const auto& v : votes) if (v.second > most) { most = v.second; best = v.first; }
    if (most) return best;
  }
  return 0u;
}
uint32_t FirmwareUi::typeLedColor(int typeId) const { return colorOf(m_ledColors, typeId); }
uint32_t FirmwareUi::typeDisplayColor(int typeId) const { return colorOf(m_displayColors, typeId); }
uint32_t FirmwareUi::typeScreenColor(int typeId) const {
  const uint32_t c = colorOf(m_nominalColors, typeId);
  return c > 1 ? c : typeLedColor(typeId);
}
uint32_t FirmwareUi::ledConst(const std::string& name, uint32_t def) const {
  auto it = m_consts.find(name);
  return it == m_consts.end() ? def : it->second;
}

}  // namespace kernamp
