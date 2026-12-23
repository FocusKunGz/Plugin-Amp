// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Zamphenom and KernAmp contributors. GPLv3 or later (see LICENSE).
#include "PanelModel.h"

#include <cstring>
#include <cctype>
#include <chrono>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace kernamp {

namespace {

const char* const kStompNs = "Effects/StompEffects/Stomp ";

std::string stompPath(int slot, const char* param) {
  return std::string(kStompNs) + std::to_string(slot) + "/" + param;
}

// The number inside a displayed value. MasterTune is "Valuetable:1,9,Hz,A= ", so the device text is "A= 440.0 Hz": a
// plain atof() reads the leading 'A' as 0 (2026-12-17: the Reference Pitch never changed the display or the tuner).
bool firstNumber(const std::string& s, std::string& token, double& value) {
  size_t a = 0;
  while (a < s.size() && !std::isdigit((unsigned char)s[a])) ++a;
  if (a == s.size()) return false;
  size_t b = a;
  while (b < s.size() && (std::isdigit((unsigned char)s[b]) || s[b] == '.')) ++b;
  token = s.substr(a, b - a);
  value = std::atof(token.c_str());
  return true;
}

}  // namespace

void PanelModel::SetRig(const KiprRig* rig, const std::vector<uint8_t>* bootStream) {
  m_rig = rig;
  m_values.clear();
  m_morphShown.clear();
  m_pending.clear();
  m_edited.clear();
  m_undo.clear();
  m_redo.clear();
  m_dialog.open = false;
  if (bootStream) {
    // F4 <func> <slot> <id_hi> <id_lo> ...: func 6 = multi (count + values), 0x0B = single value
    const auto& b = *bootStream;
    for (size_t i = 0; i + 7 < b.size();) {
      if (b[i] != 0xF4) { ++i; continue; }
      size_t e = i + 1;
      while (e < b.size() && b[e] != 0xF7) ++e;
      if (e >= b.size()) break;
      const int func = b[i + 1], id = b[i + 3] * 128 + b[i + 4];
      if (func == 0x0B && e - i == 7) {
        m_values[id] = b[i + 5] * 128 + b[i + 6];
      } else if (func == 6 && e - i >= 7) {
        const int cnt = b[i + 5] * 128 + b[i + 6];
        for (int k = 0; k < cnt && i + 8 + 2 * (size_t)k < e; ++k)
          m_values[id + k] = b[i + 7 + 2 * (size_t)k] * 128 + b[i + 8 + 2 * (size_t)k];
      }
      i = e + 1;
    }
  }
  if (rig)
    for (const auto& kv : rig->params)
      for (size_t k = 0; k < kv.second.size(); ++k) m_values[kv.first + (int)k] = kv.second[k];
  // Its Morph values, where they differ from the parameter. The device ignores a difference in anything its firmware does
  // not link to the morph (a switch, the cabinet's shape), and so does this.
  if (rig)
    for (const auto& kv : rig->morph)
      for (size_t k = 0; k < kv.second.size(); ++k) {
        const int n = kv.first + (int)k;
        if (kv.second[k] != Value(n) && CanMorph(n)) m_values[kMorphId + n] = kv.second[k];
      }
  m_loaded = m_values;
  m_open = Module::Count;
  m_page = 0;
  Rebuild();
}

int PanelModel::Value(int nrpn, int def) const {
  auto it = m_values.find(nrpn);
  return it == m_values.end() ? def : it->second;
}

namespace {
double nowSec() {
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
}  // namespace

// Pitch-type parameters (Patch/Transpose and every stomp Pitch / Voice n Pitch / Step n ...) are whole semitones in a
// narrow range: the firmware declares 28..100 around 64, displayed "Scale:1,0" = -36..+36. Returns that format, or null.
const ParamFormat* PanelModel::SemitoneFormat(int nrpn) const {
  if (!m_fw || nrpn < 0) return nullptr;
  const ParamFormat* f = m_fw->paramFormat(m_fw->pathFor(nrpn));
  if (!f || f->max <= f->min || f->max - f->min >= 16383) return nullptr;
  if (f->display.compare(0, 6, "Scale:") == 0) return f;
  // also stepped: value-list parameters and the note-value twins of a time knob (Tempo Sync on): the knob turns one note value at a time;
  // the morph's Rise / Fall Time, an index 0..115 whose list hangs on its _AsTime / _AsNote names (2026-12-23). Not every range below 128:
  // ModulationRate declares 0..127 but is stored as 128 times that
  const std::string p = m_fw->pathFor(nrpn);
  if ((!f->list.empty() && f->max - f->min < 128) || p.find("Notation") != std::string::npos || p.find("AsNote") != std::string::npos ||
      p.find("MorphRamp") != std::string::npos) return f;
  return nullptr;
}

bool PanelModel::CanMorph(int nrpn) const {
  const ParamFormat* f = m_fw ? m_fw->paramFormat(m_fw->pathFor(nrpn)) : nullptr;
  return f && f->morph;
}

std::map<int, int> PanelModel::MorphTargets() const {
  std::map<int, int> m;
  for (auto it = m_values.lower_bound(kMorphId); it != m_values.end(); ++it)
    if (it->second >= 0) m[it->first - kMorphId] = it->second;
  return m;
}

void PanelModel::apply(int nrpn, int v, bool record, bool edit) {
  if (nrpn < 0) return;
  const int none = nrpn >= kMorphId ? -1 : 0;   // a Morph value can be missing
  v = std::max(none, std::min(16383, v));
  const ParamFormat* semi = SemitoneFormat(nrpn);
  if (semi) v = std::max(semi->min, std::min(semi->max, v));
  const int before = Value(nrpn, -1);
  if (before == v) return;
  if (record) {
    // one knob turn is one undo step: changes of the same parameter in quick succession merge
    const double t = nowSec();
    if (!m_group && !m_undo.empty() && m_undo.back().nrpn == nrpn && !m_undo.back().group && t - m_undo.back().at < 1.5) {
      m_undo.back().after = v;
      m_undo.back().at = t;
    } else {
      m_undo.push_back({nrpn, before < 0 ? (semi ? (semi->def >= 0 ? semi->def : semi->center) : none) : before, v, t, m_group});
      if (m_undo.size() > 200) m_undo.erase(m_undo.begin());
    }
    m_redo.clear();
  }
  m_values[nrpn] = v;
  if (edit) m_edited[nrpn] = v;
  m_pending.emplace_back(nrpn, v);
  Rebuild();
}

void PanelModel::SetValue(int nrpn, int v) { m_morphShown.erase(nrpn); apply(nrpn, v, true); }

void PanelModel::SetGlobal(int nrpn, int v) { apply(nrpn, v, false, false); }

void PanelModel::SetMode(int mode, const std::string& message) {
  // The mode knob shows that mode's own screen: an edit page left open (EQ, a stomp ...) is closed, otherwise PERFORM
  // (drawn only on the home page) and BROWSER kept showing it -- the screen "did not change" (2026-12-17). Also when the
  // mode that is already on is clicked again. Not when the tuner hands back: the page that was open comes back.
  if ((mode == 2 || mode == 3) && m_mode != 1) {
    m_open = Module::Count;
    m_page = 0;
  }
  m_mode = mode;
  m_modeMessage = message;
  Rebuild();
}

void PanelModel::SetTuner(bool valid, const std::string& note, int octave, float cents, float hz) {
  m_tuner.valid = valid;
  m_tuner.note = note;
  m_tuner.octave = octave;
  m_tuner.cents = cents;
  m_tuner.hz = hz;
  // the bricks of the bubble tuner drift with the error: 10 cents = one cycle a second (this is called every 50 ms)
  if (valid) m_tunerPhase = std::fmod(m_tunerPhase + cents / 10.f * 0.05f + 1.f, 1.f);
  Rebuild();
}

float PanelModel::TunerReferenceHz() const {
  if (!m_fw) return 440.f;
  const int n = m_fw->nrpnFor("Global/Tuner/MasterTune");
  if (n < 0) return 440.f;
  std::string tok;
  double hz = 0;
  if (!firstNumber(m_fw->formatValue("Global/Tuner/MasterTune", ShownValue(n, 8192)), tok, hz)) return 440.f;
  return hz >= 400.0 && hz <= 480.0 ? (float)hz : 440.f;
}

void PanelModel::Undo() {
  if (m_undo.empty()) return;
  const int g = m_undo.back().group;
  do {   // a group (e.g. a type change with its default settings) is one step
    const Change c = m_undo.back();
    m_undo.pop_back();
    apply(c.nrpn, c.before, false);
    m_redo.push_back(c);
  } while (g && !m_undo.empty() && m_undo.back().group == g);
}

void PanelModel::Redo() {
  if (m_redo.empty()) return;
  const int g = m_redo.back().group;
  do {
    Change c = m_redo.back();
    m_redo.pop_back();
    apply(c.nrpn, c.after, false);
    c.at = 0;   // never merge with the next change
    m_undo.push_back(c);
  } while (g && !m_redo.empty() && m_redo.back().group == g);
}

void PanelModel::ShowDialog(const std::string& title, const std::string& text, const std::array<std::string, 4>& buttons) {
  m_dialog.open = true;
  m_dialog.title = title;
  m_dialog.text = text;
  m_dialog.buttons = buttons;
  Rebuild();
}

void PanelModel::SyncValue(int nrpn, int v) {
  if (nrpn < 0 || Value(nrpn, -1) == v) return;
  m_values[nrpn] = v;
  m_edited[nrpn] = v;
  Rebuild();
}

void PanelModel::ForgetEdit(int nrpn) {
  m_edited.erase(nrpn);
  auto drop = [nrpn](std::vector<Change>& v) {
    v.erase(std::remove_if(v.begin(), v.end(), [nrpn](const Change& c) { return c.nrpn == nrpn; }), v.end());
  };
  drop(m_undo);
  drop(m_redo);
  Rebuild();
}

void PanelModel::Receive(int nrpn, int v, bool edit) {
  if (nrpn < 0 || (Value(nrpn, -1) == v && (!edit || m_edited.count(nrpn)))) return;
  m_values[nrpn] = v;
  if (edit) m_edited[nrpn] = v;
  Rebuild();
}

std::vector<std::pair<int, int>> PanelModel::TakePendingWrites() {
  std::vector<std::pair<int, int>> out;
  out.swap(m_pending);
  return out;
}

int PanelModel::StompSlot(Module m) const {
  switch (m) {
    case Module::StompA: return 1;
    case Module::StompB: return 2;
    case Module::StompC: return 3;
    case Module::StompD: return 4;
    case Module::X: return 5;
    case Module::Mod: return 6;
    case Module::Delay: return 7;
    case Module::Reverb: return 8;
    default: return 0;
  }
}

int PanelModel::TypeOf(Module m) const {
  const int slot = StompSlot(m);
  if (!slot || !m_fw) return 0;
  return Value(m_fw->nrpnFor(stompPath(slot, "Type")), 0);
}

std::string PanelModel::ViewIdFor(Module m) const {
  if (!m_fw) return {};
  // Module -> page id. The ids are the firmware's own <view id>s; which module opens which page is
  // the panel's wiring (EQ shows the tone-stack block at the top of the amplifier page).
  switch (m) {
    case Module::Input: return "Input";
    case Module::Amp: case Module::Eq: return "Amplifier";
    case Module::Cab: return "Cabinet";
    case Module::Output: return "Output";
    case Module::Rig: return "Rig";
    case Module::System: return "System";
    case Module::Quick: return "Quick";
    default: return m_fw->viewForType(TypeOf(m));
  }
}

std::string PanelModel::SlotPath(const std::string& p, int slot) const {
  if (slot <= 1) return p;
  const std::string from = std::string(kStompNs) + "1/";
  if (p.compare(0, from.size(), from) != 0) return p;
  return stompPath(slot, p.c_str() + from.size());
}

// Twin-knob role of a page item: 1 = time knob, 2 = note value, 0 = neither. The firmware pages mark them with the stomp's own
// "Time Enabled" / "Clock Enabled" visibility (delay Time vs Note Value, 2026-12-18 from the owner's ProfilerViews.xml); the older
// name-based test (…AsTime / …AsNotation) covers the tremolo / slicer rate pair.
static int TwinRole(const std::string& param, const std::string& visible) {
  auto ends = [](const std::string& s, const char* x) { const size_t n = std::strlen(x); return s.size() >= n && s.compare(s.size() - n, n, x) == 0; };
  if (ends(visible, "Time Enabled")) return 1;
  if (ends(visible, "Clock Enabled")) return 2;
  if (param.find("Notation") != std::string::npos || param.find("AsNote") != std::string::npos) return 2;
  if (param.find("AsTime") != std::string::npos) return 1;
  return 0;
}

// The tempo-sync switch of a page that has time / note-value twin knobs, else null.
const ViewItem* PanelModel::SyncToggle(const View* v) const {
  if (!v) return nullptr;
  bool twin = false;
  for (const auto& o : v->items)
    if ((o.kind == "knob" || o.kind == "modeselection") && TwinRole(o.param, o.visible) == 2) twin = true;
  if (!twin) return nullptr;
  for (const auto& o : v->items) {
    if (o.kind != "togglebutton") continue;
    std::string l;
    for (char c : o.param + " " + o.text) l += (char)std::tolower((unsigned char)c);
    if (l.find("tempo") != std::string::npos || l.find("sync") != std::string::npos) return &o;
  }
  return nullptr;
}

bool PanelModel::ItemVisible(const ViewItem& it, int slot) const {
  std::string e = it.visible;
  if (e.empty()) return true;
  bool neg = false;
  if (e[0] == '!') { neg = true; e.erase(0, 1); }
  // "<stomp ns>/<Name> Selected": evaluate with the slot's effect type, exactly like the firmware.
  const std::string sfx = " Selected";
  if (slot > 0 && e.size() > sfx.size() && e.compare(e.size() - sfx.size(), sfx.size(), sfx) == 0) {
    const size_t slash = e.rfind('/');
    const std::string name = e.substr(slash == std::string::npos ? 0 : slash + 1, e.size() - sfx.size() - (slash == std::string::npos ? 0 : slash + 1));
    const int r = m_fw->selectedMatches(name, TypeOf(m_open));
    if (r >= 0) return neg ? r == 0 : r == 1;
  }
  // A time / note-value twin pair (delay Time vs Note Value, slicer Rate): which one shows follows the page's own tempo-sync switch
  // (Tempo Sync on = note values; the switch is a normal page switch, 2026-12-22).
  {
    const int role = TwinRole(it.param, it.visible);
    const bool notation = role == 2, timeTwin = role == 1;
    if (slot > 0 && role) {
      if (const ViewItem* o = SyncToggle(m_fw->view(ViewIdFor(m_open)))) {
        const int n = m_fw->nrpnFor(SlotPath(o->param, slot));
        if (n >= 0) return notation ? Value(n, 0) != 0 : Value(n, 0) == 0;
      }
    }
  }
  if (e == "Patch/Tempo Enabled")   // the rig's tempo switch: note values with it, times without (RIG page: morph Rise / Fall Time)
    return (Value(m_fw->nrpnFor("Patch/TempoEnable"), 0) != 0) != neg;
  // Other conditions are not evaluated yet. Of a "X" / "!X" pair show the "X" branch, so mutually
  // exclusive alternatives (e.g. a time knob vs. its note-value twin) do not both appear.
  return !neg;
}

void PanelModel::CollectPage(std::vector<const ViewItem*>& knobs, std::vector<const ViewItem*>& buttons, int& pages) const {
  knobs.clear();
  buttons.clear();
  pages = 1;
  const View* v = m_fw ? m_fw->view(ViewIdFor(m_open)) : nullptr;
  if (!v) return;
  const int slot = StompSlot(m_open);
  const int eqBlock = v->items.empty() ? -1 : v->items.front().block;   // tone-stack block of the amp page
  const ViewItem* sync = slot > 0 ? SyncToggle(v) : nullptr;   // shown as a switch again (2026-12-22): pressing it swaps Time <-> Note Value
  // GAIN is a knob of its own on the front panel, so the firmware's Amplifier page has none. The Rig Manager covers the front
  // panel: there it is the first knob of the page (owner, 2026-12-23).
  static const ViewItem kGain{"knob", "Stack/Amp/Gain", "Gain"};
  if (m_open == Module::Amp && m_ampWithEq) knobs.push_back(&kGain);
  for (const auto& it : v->items) {
    if (m_open == Module::Eq && (eqBlock < 0 || it.block != eqBlock)) continue;
    if (m_open == Module::Amp && !m_ampWithEq && eqBlock >= 0 && it.block == eqBlock) continue;
    if (!ItemVisible(it, slot)) continue;
    // A note-value list on a twin page turns like a knob (it takes the time knob's place when Tempo Sync is on).
    const bool noteKnob = sync && it.kind == "modeselection" && TwinRole(it.param, it.visible) == 2;
    (it.kind == "knob" || noteKnob ? knobs : buttons).push_back(&it);
  }
  pages = std::max<int>(1, (int)std::max((knobs.size() + 3) / 4, (buttons.size() + 3) / 4));
}

double PanelModel::SoftKnobValue01(int i) const {
  if (m_custom.open) return i >= 0 && i < 4 ? m_custom.knob01[(size_t)i] : 0.0;
  return Knob01(SoftKnobNrpn(i));
}

void PanelModel::ModuleControls(std::vector<ModuleControl>& knobs, std::vector<ModuleControl>& switches) const {
  knobs.clear();
  switches.clear();
  if (!m_fw || m_open == Module::Count) return;
  std::vector<const ViewItem*> k, b;
  int pages = 1;
  CollectPage(k, b, pages);
  const int slot = StompSlot(m_open);
  for (const ViewItem* it : k) {
    const std::string path = SlotPath(it->param, slot);
    const int n = m_fw->nrpnFor(path);
    if (n < 0) continue;
    bool exact = true;
    ModuleControl c;
    c.label = it->text.empty() ? path.substr(path.rfind('/') + 1) : it->text;
    c.value = m_fw->formatValue(path, ShownValue(n), &exact);
    if (!exact) c.value = "~" + c.value;
    c.v01 = Knob01(n);
    c.nrpn = n;
    knobs.push_back(c);
  }
  for (const ViewItem* it : b) {
    const std::string path = SlotPath(it->param, slot);
    const int n = m_fw->nrpnFor(path);
    if (n < 0) continue;
    ModuleControl c;
    c.label = it->text;
    c.on = ShownValue(n) != 0;
    if (it->kind == "modeselection") {   // a choice, not a switch: value = the entry chosen
      bool exact = true;
      const std::string v = m_fw->formatValue(path, ShownValue(n), &exact);
      if (exact) { c.value = v; c.on = false; }
    }
    switches.push_back(c);
  }
}

double PanelModel::Norm01(int n, int v) const {
  if (n < 0) return 0.0;
  if (const ParamFormat* semi = SemitoneFormat(n))
    return std::max(0.0, std::min(1.0, double(v - semi->min) / (semi->max - semi->min)));
  return v / 16383.0;
}

double PanelModel::Knob01(int n) const {
  if (n < 0) return 0.0;
  const ParamFormat* semi = SemitoneFormat(n);
  return Norm01(n, semi ? ShownValue(n, semi->center) : ShownValue(n));
}

void PanelModel::PressModule(Module m) {
  m_open = (m_open == m) ? Module::Count : m;
  m_page = 0;
  Rebuild();
}

int PanelModel::OnOffNrpn() const {
  if (!m_fw || m_open == Module::Count) return -1;
  const int slot = StompSlot(m_open);
  if (slot) return TypeOf(m_open) ? m_fw->nrpnFor(stompPath(slot, "[EnableParam]")) : -1;
  if (m_open == Module::Amp) return m_fw->nrpnFor("Stack/Amp/[EnableParam]");
  if (m_open == Module::Eq) return m_fw->nrpnFor("Stack/Tonestack/[EnableParam]");
  if (m_open == Module::Cab) return m_fw->nrpnFor("Stack/Cabinet/[EnableParam]");
  if (m_open == Module::Input) return m_fw->nrpnFor("Input/[EnableParam]");
  return -1;
}

std::vector<int> PanelModel::ModuleUnit(Module m) const {
  if (!m_fw) return {};
  int anchor = -1;
  const int slot = StompSlot(m);
  if (slot) anchor = m_fw->nrpnFor(stompPath(slot, "Type"));
  else if (m == Module::Amp) anchor = m_fw->nrpnFor("Stack/Amp/[EnableParam]");
  else if (m == Module::Eq) anchor = m_fw->nrpnFor("Stack/Tonestack/[EnableParam]");
  else if (m == Module::Cab) anchor = m_fw->nrpnFor("Stack/Cabinet/[EnableParam]");
  else if (m == Module::Input) anchor = m_fw->nrpnFor("Input/[EnableParam]");
  const int base = anchor >= 0 ? m_fw->unitBase(anchor) : -1;
  std::vector<int> out;
  for (int k = 0; base >= 0 && k < m_fw->unitSize(base); ++k) out.push_back(base + k);
  return out;
}

void PanelModel::ApplyValues(const std::vector<std::pair<int, int>>& values, bool undoable) {
  if (undoable) m_group = m_groupNext++;
  for (const auto& nv : values) apply(nv.first, nv.second, undoable);
  m_group = 0;
}

bool PanelModel::StepType(int dir, const std::vector<std::pair<int, std::string>>& types) {
  const int slot = StompSlot(m_open);
  if (!m_fw || !slot || types.empty()) return false;
  const int nType = m_fw->nrpnFor(stompPath(slot, "Type"));
  if (nType < 0) return false;
  const int cur = Value(nType, 0);
  size_t i = 0;
  while (i < types.size() && types[i].first != cur) ++i;
  const long n = (long)types.size();
  const long next = i == types.size() ? (dir > 0 ? 0 : n - 1) : (((long)i + dir) % n + n) % n;
  return SetType(types[(size_t)next].first);
}

int PanelModel::StompTypeNrpn() const {
  const int slot = StompSlot(m_open);
  return m_fw && slot ? m_fw->nrpnFor(stompPath(slot, "Type")) : -1;
}

bool PanelModel::SetType(int t) {
  const int slot = StompSlot(m_open);
  if (!m_fw || !slot) return false;
  const int nType = m_fw->nrpnFor(stompPath(slot, "Type"));
  if (nType < 0) return false;
  const int cur = Value(nType, 0);
  m_group = m_groupNext++;
  SetValue(nType, t);
  // the new effect starts from its default settings (the firmware's declared defaults)
  const int nOn = m_fw->nrpnFor(stompPath(slot, "[EnableParam]"));
  if (const auto* names = m_fw->unitParams(nType))
    for (size_t k = 1; k < names->size(); ++k) {
      const int n = nType + (int)k;
      SetValue(kMorphId + n, -1);
      if (n == nOn) continue;
      const ParamFormat* f = m_fw->paramFormat(stompPath(slot, (*names)[k].c_str()));
      if (f && f->def >= 0) SetValue(n, f->def);
    }
  if (cur == 0 && t != 0 && nOn >= 0) SetValue(nOn, 1);   // a new effect in an empty slot starts switched on
  m_group = 0;
  m_page = 0;
  Rebuild();
  return true;
}

void PanelModel::PressOnOff() {
  const int n = OnOffNrpn();
  if (n >= 0) SetValue(n, Value(n) ? 0 : 1);
}

void PanelModel::PressPage(int dir) {
  std::vector<const ViewItem*> k, b;
  int pages = 1;
  CollectPage(k, b, pages);
  m_page = std::max(0, std::min(pages - 1, m_page + dir));
  Rebuild();
}

void PanelModel::PressSoftButton(int i) {
  if (i < 0 || i > 3) return;
  const int n = m_buttonNrpn[(size_t)i];
  if (n < 0) return;
  // A "modeselection" key (Main Output: Off, DI Low, ... Master Stereo) steps through its list and wraps. It used to
  // toggle 0 / 1 like a switch, so after DI Low (1) the next press gave Off (0) and Master Stereo (9) was out of reach
  // until the plug-in was restarted (2026-12-13).
  if (!m_buttonList[(size_t)i].empty() && m_fw) {
    const std::string& list = m_buttonList[(size_t)i];
    const ParamFormat* pf = m_fw->paramFormat(m_buttonPath[(size_t)i]);
    const int lo = pf ? pf->min : 0, hi = pf ? pf->max : 0;
    const int cur = Value(n);
    for (int step = 1; step <= hi - lo + 1; ++step) {
      const int v = lo + ((cur - lo + step) % (hi - lo + 1) + (hi - lo + 1)) % (hi - lo + 1);
      if (!m_fw->listText(list, v).empty()) { SetValue(n, v); return; }
    }
  }
  SetValue(n, Value(n) ? 0 : OnValue(n));
}

int PanelModel::OnValue(int nrpn) const {
  const ParamFormat* f = m_fw ? m_fw->paramFormat(m_fw->pathFor(nrpn)) : nullptr;
  return f && !f->list.empty() ? f->max : 1;
}

void PanelModel::TurnSoftKnob(int i, double delta) {
  const int n = SoftKnobNrpn(i);
  if (n < 0) return;
  if (const ParamFormat* semi = SemitoneFormat(n)) {
    // one step per semitone (72 over a full sweep); small movements add up until they make one
    double& acc = m_semitoneAcc[(size_t)i];
    acc += delta * (semi->max - semi->min);
    const int steps = (int)acc;
    acc -= steps;
    if (steps != 0) SetValue(n, Value(n, semi->center) + steps);
    return;
  }
  // A value the rig does not carry (device globals such as Reference Pitch) is shown at the firmware default, so the turn
  // starts there too, not at 0 (the first turn used to jump to the bottom of the range).
  const ParamFormat* pf = m_fw ? m_fw->paramFormat(m_fw->pathFor(n)) : nullptr;
  const int base = Value(n, pf ? (pf->def >= 0 ? pf->def : pf->center) : 0);
  SetValue(n, std::max(pf ? pf->min : 0, base + (int)std::lround(delta * 16383.0)));   // Tempo: not below the firmware's 20 bpm
}

void PanelModel::SetGain(double v01) {
  if (m_fw) SetValue(m_fw->nrpnFor("Stack/Amp/Gain"), (int)std::lround(std::max(0.0, std::min(1.0, v01)) * 16383.0));
}

void PanelModel::Rebuild() {
  PanelState s;
  s.rigLoaded = m_rig != nullptr;
  LcdState& L = s.lcd;
  m_knobNrpn = {{-1, -1, -1, -1}};
  m_buttonNrpn = {{-1, -1, -1, -1}};
  for (auto& l : m_buttonList) l.clear();
  if (!m_fw || !m_fw->loaded()) {
    L.noFirmware = true;
    L.message = "no firmware data";
    m_state = s;
    return;
  }
  L.noFirmware = false;
  if (!m_rig) L.message = "no rig loaded";

  // section bypass (STOMPS / STACK / EFFECTS keys): the whole section is out of the signal path.
  // Despite the names, these "Mute" parameters are 1 while the section is active (every rig file
  // carries 1) and 0 when it is bypassed (measured: Stack/Mute = 0 drops the output by ~25 dB).
  const bool stompsMuted = Value(m_fw->nrpnFor("Effects/StompEffects/Mute"), 1) == 0;
  const bool stackMuted = Value(m_fw->nrpnFor("Stack/Mute"), 1) == 0;
  const bool effectsMuted = Value(m_fw->nrpnFor("Effects/Mute"), 1) == 0;
  s.sectionMuted = {stompsMuted, stackMuted, effectsMuted};

  // ---- module LEDs: stomp slots light in their effect type's colour while the slot is on ----
  for (int mi = 0; mi < (int)Module::Count; ++mi) {
    const Module m = (Module)mi;
    const int slot = StompSlot(m);
    if (!slot) continue;
    const int type = TypeOf(m);
    const bool muted = slot <= 4 ? stompsMuted : effectsMuted;
    const bool on = !muted && type != 0 && Value(m_fw->nrpnFor(stompPath(slot, "[EnableParam]")), 0) != 0;
    const uint32_t rgb = m_fw->typeScreenColor(type);
    s.moduleLed[(size_t)mi] = {rgb, on && rgb > 1};
  }
  s.moduleLed[(size_t)Module::Input] = m_inputLed;
  s.gain = ShownValue(m_fw->nrpnFor("Stack/Amp/Gain")) / 16383.0;

  auto str = [&](const char* path) -> std::string {
    if (!m_rig) return {};
    for (const auto& kv : m_rig->strings) if (m_fw->stringParam(kv.first) == path) return kv.second;
    return {};
  };

  // the effect chain (the home page, and the strip over an effect's edit page)
  const Module order[9] = {Module::StompA, Module::StompB, Module::StompC, Module::StompD, Module::Amp,
                           Module::X, Module::Mod, Module::Delay, Module::Reverb};
  for (int k = 0; k < 9; ++k) {
    L.chainLocked[(size_t)k] = m_locked[(size_t)order[k]];
    if (order[k] == Module::Amp) { L.chainTag[(size_t)k] = L.chainName[(size_t)k] = str("Stack/Amp/NameTag"); L.chainOn[(size_t)k] = !stackMuted; continue; }
    const int type = TypeOf(order[k]);
    L.chainName[(size_t)k] = type ? m_fw->typeName(type) : std::string();
    L.chainTag[(size_t)k] = type ? m_fw->typeAbbrev(type) : m_fw->typeAbbrev(0);
    L.chainOn[(size_t)k] = s.moduleLed[(size_t)order[k]].on;
    L.chainEmpty[(size_t)k] = type == 0;
  }
  L.cabName = str("Stack/Cabinet/NameTag");
  L.cabOn = Value(m_fw->nrpnFor("Stack/Cabinet/[EnableParam]"), 1) != 0;
  if (m_open == Module::Count) {
    // ---- home page: rig name, author/date, the effect chain, tone-stack knobs ----
    L.home = true;
    for (size_t k = 0; k < 4; ++k) L.softButton[k] = m_browseTab[k];
    L.softIcon[0] = 1;
    L.softIcon[1] = 2;
    L.title = str("Patch/Name");
    L.info1 = str("Patch/Tag/Author");
    L.info2 = str("Patch/Tag/Date");
    // the home page's soft knobs are the tone stack (first block of the amplifier page)
    if (const View* v = m_fw->view("Amplifier")) {
      int k = 0;
      const int blk = v->items.empty() ? -1 : v->items.front().block;
      for (const auto& it : v->items) {
        if (k >= 4 || it.block != blk || it.kind != "knob") continue;
        L.knobLabel[(size_t)k] = it.text;
        m_knobNrpn[(size_t)k] = m_fw->nrpnFor(it.param);
        // the home page draws only the labels; the value is for the popup while the knob turns
        if (m_knobNrpn[(size_t)k] >= 0) L.knobValue[(size_t)k] = m_fw->formatValue(it.param, ShownValue(m_knobNrpn[(size_t)k]));
        ++k;
      }
    }
  } else {
    // ---- edit page of the open module ----
    L.home = false;
    const int slot = StompSlot(m_open);
    switch (m_open) {
      case Module::StompA: L.chainSel = 0; break;
      case Module::StompB: L.chainSel = 1; break;
      case Module::StompC: L.chainSel = 2; break;
      case Module::StompD: L.chainSel = 3; break;
      case Module::Amp: case Module::Eq: case Module::Cab: L.chainSel = 4; break;
      case Module::X: L.chainSel = 5; break;
      case Module::Mod: L.chainSel = 6; break;
      case Module::Delay: L.chainSel = 7; break;
      case Module::Reverb: L.chainSel = 8; break;
      default: break;
    }
    if (slot) {
      const int type = TypeOf(m_open);
      L.title = m_fw->typeName(type);
      static const char* const kSlotName[] = {"", "Stomp A", "Stomp B", "Stomp C", "Stomp D", "Stomp X", "Mod", "Delay", "Reverb"};
      if (slot >= 1 && slot <= 8) L.slotName = kSlotName[slot];
      const uint32_t rgb = type ? m_fw->typeScreenColor(type) : 0;
      L.tint = rgb > 1 ? rgb : 0;
    } else {
      L.title = m_open == Module::Eq ? std::string("EQ") : ViewIdFor(m_open);
    }
    std::vector<const ViewItem*> knobs, buttons;
    int pages = 1;
    CollectPage(knobs, buttons, pages);
    m_page = std::min(m_page, pages - 1);
    L.subtitle = std::to_string(m_page + 1) + "/" + std::to_string(pages);
    if (m_open == Module::Input || m_open == Module::Output || m_open == Module::Rig || m_open == Module::System || m_open == Module::Quick) {
      // as on the device: no signal chain, "OUTPUT Section" small over the page's name in the dark box. The name is the
      // firmware's <block id> of the page's first item ("main eq" -> "Main EQ"); a page without a block keeps the view's name.
      L.plain = true;
      std::string sec = ViewIdFor(m_open);
      for (auto& ch : sec) ch = (char)std::toupper((unsigned char)ch);
      L.slotName = sec + " Section";
      const size_t k0 = (size_t)(m_page * 4);
      const ViewItem* first = k0 < knobs.size() ? knobs[k0] : k0 < buttons.size() ? buttons[k0] : nullptr;
      if (first && !first->blockName.empty()) {
        std::string t;
        bool up = true;
        for (char c : first->blockName) {
          t += up ? (char)std::toupper((unsigned char)c) : c;
          up = c == ' ' || c == '/';
        }
        const size_t eq = t.find(" Eq");
        if (eq != std::string::npos) t.replace(eq, 3, m_open == Module::Output ? " Output EQ" : " EQ");   // "Main Output EQ" as on the device
        L.title = t;
      }
    }
    L.page = m_page;
    L.pages = pages;
    for (int k = 0; k < 4; ++k) {
      const size_t ki = (size_t)(m_page * 4 + k);
      if (ki < knobs.size()) {
        const std::string path = SlotPath(knobs[ki]->param, slot);
        const int n = m_fw->nrpnFor(path);
        L.knobLabel[(size_t)k] = knobs[ki]->text.empty() ? path.substr(path.rfind('/') + 1) : knobs[ki]->text;
        bool exact = true;
        L.knobValue[(size_t)k] = n >= 0 ? m_fw->formatValue(path, ShownValue(n), &exact) : "?";
        // values whose display rule needs the ARM's value tables are an approximation: mark them
        if (n >= 0 && !exact) L.knobValue[(size_t)k] = "~" + L.knobValue[(size_t)k];
        m_knobNrpn[(size_t)k] = n;
      }
      if (ki < buttons.size()) {
        const int n = m_fw->nrpnFor(SlotPath(buttons[ki]->param, slot));
        L.softButton[(size_t)k] = buttons[ki]->text;
        L.softButtonOn[(size_t)k] = n >= 0 && ShownValue(n) != 0;
        if (buttons[ki]->kind == "modeselection" && n >= 0) {   // shows the selected entry, not a toggle
          bool exact = true;
          const std::string v = m_fw->formatValue(SlotPath(buttons[ki]->param, slot), ShownValue(n), &exact);
          if (exact) { L.softButton[(size_t)k] = v; L.softButtonOn[(size_t)k] = false; }
          if (const ParamFormat* pf = m_fw->paramFormat(SlotPath(buttons[ki]->param, slot))) { m_buttonList[(size_t)k] = pf->list; m_buttonPath[(size_t)k] = SlotPath(buttons[ki]->param, slot); }
        }
        m_buttonNrpn[(size_t)k] = n;
      }
    }
  }
  L.edited = !m_edited.empty();
  L.mode = m_mode;
  L.tunerValid = m_tuner.valid;
  L.tunerNote = m_tuner.note;
  L.tunerOctave = m_tuner.octave;
  L.tunerCents = m_tuner.cents;
  L.tunerHz = m_tuner.hz;
  L.tunerPhase = m_tunerPhase;
  if (m_mode == 1) {   // the tuner screen's keys and knob act on the DSP's global tuner settings
    const int nMute = m_fw->nrpnFor("Global/Tuner/TunerMute"), nVol0 = m_fw->nrpnFor("Global/Volume0TunerEnable"),
              nRef = m_fw->nrpnFor("Global/Tuner/MasterTune");
    m_knobNrpn = {{nRef, -1, -1, -1}};
    m_buttonNrpn = {{nMute, -1, -1, nVol0}};
    if (nMute >= 0) L.tunerMute = Value(nMute, 1) != 0;
    if (nVol0 >= 0) L.tunerAtVolume0 = Value(nVol0, 0) != 0;
    L.tunerBubble = m_tunerBubble;
    // the tuner's own soft keys (1, 2, 4; 3 has no function and stays dark). Without this the keys kept the labels of
    // the page behind (the rig browser's Filter / Sort / Delete / Snapshot), so they were lit and did those things.
    L.softButton = {{"Mute Signal", "Bubble Tuner", "", "Tuner@Volume 0"}};
    L.softButtonOn = {{L.tunerMute, L.tunerBubble, false, L.tunerAtVolume0}};
    L.softIcon = {{0, 0, 0, 0}};
    if (nRef >= 0) {
      std::string r;
      double hz = 0;
      if (firstNumber(m_fw->formatValue("Global/Tuner/MasterTune", ShownValue(nRef, 8192)), r, hz) && hz >= 400.0 && hz <= 480.0) L.tunerRef = r;
    }
  }
  if (m_mode == 4) {
    L.message = m_modeMessage;
    if (m_profiling.valid) {
      L.profiling = true;
      L.home = false;
      L.profTitle = m_profiling.title;
      L.profInfo = m_profiling.info;
      L.profText = m_profiling.text;
      for (size_t k = 0; k < 4; ++k) {
        L.softButton[k] = m_profiling.soft[k];
        L.softButtonOn[k] = m_profiling.softOn[k];
        L.softIcon[k] = 0;
        L.knobLabel[k].clear();
        L.knobValue[k].clear();
      }
      m_buttonNrpn = {{-1, -1, -1, -1}};
      m_knobNrpn = {{-1, -1, -1, -1}};
    }
  }
  if (m_mode == 3) {
    L.perfValid = m_perform.valid;
    L.perfName = m_perform.name;
    L.perfSource = m_perform.source;
    L.perfNumber = m_perform.number;
    L.perfCount = m_perform.count;
    L.perfActive = m_perform.active;
    L.perfSlot = m_perform.slots;
    L.perfSlotEmpty = m_perform.empty;
    if (!m_perform.valid) L.message = m_modeMessage;
  }
  L.locked = m_open != Module::Count && m_locked[(size_t)m_open];
  if (m_custom.open && m_mode == 2) {   // the engine's own page (effect-button assignment)
    L.home = false;
    L.locked = false;
    L.title = m_custom.title;
    L.subtitle = m_custom.subtitle;
    L.page = 0;
    L.pages = 1;
    for (size_t k = 0; k < 4; ++k) {
      L.knobLabel[k] = m_custom.knobLabel[k];
      L.knobValue[k] = m_custom.knobValue[k];
      L.softButton[k] = m_custom.soft[k];
      L.softButtonOn[k] = m_custom.softOn[k];
      L.softIcon[k] = 0;
    }
    m_knobNrpn = {{-1, -1, -1, -1}};
    m_buttonNrpn = {{-1, -1, -1, -1}};
  }
  L.popup = m_popup.open;
  L.popupLabel = m_popup.label;
  L.popupValue = m_popup.value;
  L.popupOrig = m_popup.orig;
  L.popupBar = m_popup.bar;
  if (m_dialog.open) {
    L.dialog = true;
    L.dialogTitle = m_dialog.title;
    L.dialogText = m_dialog.text;
    for (size_t k = 0; k < 4; ++k) { L.softButton[k] = m_dialog.buttons[k]; L.softButtonOn[k] = false; L.softIcon[k] = 0; }
    m_buttonNrpn = {{-1, -1, -1, -1}};
  }
  m_state = s;
}

}  // namespace kernamp
