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

void PanelModel::SetRig(const KiprRig* rig, const std::vector<uint8_t>* bootStream, const std::map<int, int>& edits, bool modified, bool keepSteps) {
  m_rig = rig;
  m_modified = modified;
  m_values.clear();
  m_morphShown.clear();
  m_pending.clear();
  m_edited.clear();
  if (!keepSteps) { m_undo.clear(); m_redo.clear(); }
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
  for (const auto& kv : edits)
    if (LoadedValue(kv.first, kv.first >= kMorphId ? -1 : -2) != kv.second) m_values[kv.first] = m_edited[kv.first] = kv.second;
  if (m_open != Module::System && m_open != Module::Performance) {   // these stay: rigs / slots are given their program changes one after the other
    m_open = Module::Count;
    m_page = 0;
  }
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
  // the morph's Rise / Fall Time, an index 0..115 whose list hangs on its _AsTime / _AsNote names; ModulationRate, 0..127 (its shift)
  const std::string p = m_fw->pathFor(nrpn);
  if ((!f->list.empty() && f->max - f->min < 128) || p.find("Notation") != std::string::npos || p.find("AsNote") != std::string::npos ||
      p.find("MorphRamp") != std::string::npos || f->shift) return f;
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
  const int before = Value(nrpn, -1);
  if (before == v) return;
  if (record) {
    // one knob turn is one undo step: changes of the same parameter in quick succession merge
    const double t = nowSec();
    if (!m_group && !m_undo.empty() && m_undo.back().nrpn == nrpn && t - m_undo.back().at < 1.5) {
      m_undo.back().after = v;
      m_undo.back().at = t;
    } else {
      const ParamFormat* semi = SemitoneFormat(nrpn);
      m_undo.push_back({nrpn, before < 0 ? (semi ? (semi->def >= 0 ? semi->def : semi->center) : none) : before, v, m_group ? 0 : t, m_group});
      if (m_undo.size() > 1000) m_undo.erase(m_undo.begin());   // two effects that trade places are up to 440 of them
    }
    m_redo.clear();
  }
  m_values[nrpn] = v;
  if (edit && (nrpn < 16000 || nrpn >= 16384)) m_edited[nrpn] = v;
  if (edit) ++m_changes;
  m_pending.emplace_back(nrpn, v);
  Rebuild();
}

void PanelModel::SetLocked(const std::array<bool, (size_t)Module::Count>& locked) {
  m_locked = locked;
  m_lockedNrpns.clear();
  for (size_t m = 0; m < locked.size(); ++m)
    if (locked[m]) for (int n : ModuleUnit((Module)m)) m_lockedNrpns.insert(n);
  Rebuild();
}

bool PanelModel::Edited() const {
  if (m_modified) return true;
  for (const auto& kv : m_edited) {
    const int n = kv.first & (kMorphId - 1);
    if (!m_lockedNrpns.count(n) && kv.second != LoadedValue(kv.first)) return true;   // not one that was undone
  }
  return false;
}

// What a rig brings stays as it is (ApplyValues, UNDO): a voice its effect does not have can be below the range.
int PanelModel::inRange(int nrpn, int v) const {
  const ParamFormat* f = SemitoneFormat(nrpn);
  return f ? std::max(f->min, std::min(f->max, v)) : v;
}

void PanelModel::SetValue(int nrpn, int v) {
  const bool morphed = m_morphShown.erase(nrpn) > 0;
  const size_t pending = m_pending.size();
  apply(nrpn, inRange(nrpn, v), true);
  if (morphed && m_pending.size() == pending) m_pending.emplace_back(nrpn, Value(nrpn));   // the value it already had, but Morph plays another one
}

void PanelModel::EndMorph(int nrpn) {
  Change turn = m_undo.back();
  turn.group = m_groupNext++;
  m_undo.back() = {kMorphId + nrpn, Value(kMorphId + nrpn, -1), -1, 0, turn.group};
  m_undo.push_back(turn);   // the last of the two: turning on goes on with this step
  apply(kMorphId + nrpn, -1, false);
}

void PanelModel::SetGlobal(int nrpn, int v) { apply(nrpn, inRange(nrpn, v), false, false); }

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

void PanelModel::SetTuner(bool valid, int midiNote, float cents, float strobePhase) {
  m_tuner.valid = valid;
  m_tuner.note = midiNote;
  m_tuner.cents = cents;
  // the bricks of the bubble tuner drift with the error: 10 cents = one cycle a second (this is called every 50 ms)
  m_tunerStrobe = strobePhase >= 0;
  if (m_tunerStrobe) m_tunerPhase = strobePhase;
  else if (valid) m_tunerPhase = std::fmod(m_tunerPhase + cents / 10.f * 0.05f + 1.f, 1.f);
  Rebuild();
}

bool PanelModel::StepIsGroup(bool undo) const {
  const auto& v = undo ? m_undo : m_redo;
  for (auto c = v.rbegin(); c != v.rend() && c->group && c->group == v.back().group; ++c)
    if ((c->nrpn ^ v.back().nrpn) & (kMorphId - 1)) return true;   // not a knob and its Morph value (EndMorph)
  return false;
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

void PanelModel::AddRigStep(std::shared_ptr<void> other) {
  m_undo.push_back({kRigStep, 0, 0, 0, 0, std::move(other)});
  m_redo.clear();
  ++m_changes;
}

bool PanelModel::BackToRigStep() {
  while (!m_undo.empty() && m_undo.back().nrpn != kRigStep) m_undo.pop_back();
  m_redo.clear();
  return !m_undo.empty();
}

std::shared_ptr<void> PanelModel::MoveRigStep(bool undo) {
  auto &from = undo ? m_undo : m_redo, &to = undo ? m_redo : m_undo;
  to.push_back(from.back());
  from.pop_back();
  return to.back().rig;
}

std::vector<std::shared_ptr<void>> PanelModel::RigSteps() const {
  std::vector<std::shared_ptr<void>> r;
  for (const auto* v : {&m_undo, &m_redo})
    for (const Change& c : *v) if (c.rig) r.push_back(c.rig);
  return r;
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
  ++m_changes;
  Rebuild();
}

void PanelModel::ForgetEdit(int nrpn) {
  m_edited.erase(nrpn);
  auto drop = [nrpn](std::vector<Change>& v) {   // as one value of several (an output preset) it goes back with them
    v.erase(std::remove_if(v.begin(), v.end(), [nrpn](const Change& c) { return c.nrpn == nrpn && !c.group; }), v.end());
  };
  drop(m_undo);
  drop(m_redo);
  Rebuild();
}

void PanelModel::Receive(int nrpn, int v, bool edit) {
  const auto was = m_edited.find(nrpn);
  if (nrpn < 0 || (Value(nrpn, -1) == v && (!edit || (was != m_edited.end() && was->second == v)))) return;
  m_values[nrpn] = v;
  if (edit) { m_edited[nrpn] = v; ++m_changes; }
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
    case Module::Performance: return "Perform";
    case Module::Stack: return "Stack";
    case Module::Scales: return "User Scales";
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
  if (const size_t amp = e.find('&'); amp != std::string::npos) {
    ViewItem one = it;
    one.visible = e.substr(0, amp);
    if (!ItemVisible(one, slot)) return false;
    one.visible = e.substr(amp + 1);
    return ItemVisible(one, slot);
  }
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
  if (slot > 0) {
    const std::string name = e.substr(e.rfind('/') + 1);
    if (name == "Stomp Is Stereo") return (slot > 4) != neg;   // A to D are mono
    const auto* rule = name.size() > 8 && name.compare(name.size() - 8, 8, " Enabled") == 0 ? m_fw->enabledRule(name.substr(0, name.size() - 8)) : nullptr;
    if (const int n = rule ? m_fw->nrpnFor(stompPath(slot, rule->first.c_str())) : -1; n >= 0)
      return (rule->second < 0 ? Value(n, 0) != 0 : Value(n, 0) == rule->second) != neg;
  }
  if (e.compare(0, 10, "Stack/Amp/") == 0) {   // the amp model: any but "Kemper Generic" (a Liquid Profile), or one of a set of the firmware's
    const int type = std::max(1, Value(kAmpType));
    if (e == "Stack/Amp/AmpTypeIsSet") return (type > 1) != neg;
    if (e.compare(e.size() - 3, 3, "Set") == 0) return m_fw->typeInSet(type, e.substr(10)) != neg;
  }
  if (e == "Stack/Cabinet/Is Native Profile") {   // made with Profiling 2.0, for the MK 2: a blob of version 4
    auto v4 = [this](int bank) { const auto b = m_rig->blobs.find(bank); return b != m_rig->blobs.end() && !b->second.empty() && b->second[0] == 4; };
    return (m_rig && HasFixedFx() && (v4(0x31) || v4(0x41))) != neg;
  }
  if (e.compare(0, 11, "User Scale ") == 0) {   // one of the effect's two voices follows the rig's user scale 1 / 2
    bool any = false;
    for (const char* voice : {"Voice1Interval", "Voice2Interval"})
      any |= m_fw->typeInSet(Value(m_fw->nrpnFor(stompPath(slot, voice))), "UserScale" + e.substr(11) + "Set");
    return any != neg;
  }
  if (e == "Global/InputReampVolumeActive") return (Value(m_fw->nrpnFor("Global/InputSource")) >= 2) != neg;   // Return, S/PDIF
  if (e == "Panel/LCD/MainMode is PerformMode") return (m_mode == 3) != neg;
  if (e == "Performance/PerformanceTempoEnabled") return (m_mode == 3 && m_perform.tempo) != neg;
  if (e == "Profiler/Software/Feature/FeatureFixEffectsEnabled") return HasFixedFx() != neg;
  if (e == "Patch/Tempo Enabled") e = "Patch/TempoEnable";   // the rig's tempo switch: note values with it, times without
  if (const int n = m_fw->nrpnFor(e); n >= 0) return (Value(n, 0) != 0) != neg;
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
  if (const View* lcd = m_ampWithEq ? nullptr : m_fw->view("LCD " + v->id)) v = lcd;   // the Rig Manager shows the whole module at once
  if (!v->pages.empty()) {   // laid out page by page: every item has its place, some stay free (null)
    pages = (int)v->pages.size();
    knobs.assign((size_t)pages * 4, nullptr);
    buttons = knobs;
    for (const auto& it : v->items)
      if (ItemVisible(it, slot)) (it.place % 8 < 4 ? buttons : knobs)[(size_t)(it.place / 8 * 4 + it.place % 4)] = &it;
    // pages without a knob for this effect; of the others only the last ones, as their titles go by the number (the MK 1 has no fixed effects)
    for (int p = pages - 1; p >= 0 && pages > 1; --p) {
      auto none = [p](const std::vector<const ViewItem*>& i) { return std::all_of(i.begin() + p * 4, i.begin() + p * 4 + 4, [](const ViewItem* x) { return !x; }); };
      if (none(knobs) && (slot || none(buttons))) {
        for (auto* i : {&knobs, &buttons}) i->erase(i->begin() + p * 4, i->begin() + p * 4 + 4);
        --pages;
      } else if (!slot) {
        break;
      }
    }
    return;
  }
  const ViewItem* sync = slot > 0 ? SyncToggle(v) : nullptr;   // shown as a switch again (2026-12-22): pressing it swaps Time <-> Note Value
  for (const auto& it : v->items) {
    if (!ItemVisible(it, slot)) continue;
    // A note-value list on a twin page turns like a knob (it takes the time knob's place when Tempo Sync is on).
    const bool noteKnob = sync && it.kind == "modeselection" && TwinRole(it.param, it.visible) == 2;
    (it.kind == "knob" || noteKnob ? knobs : buttons).push_back(&it);
  }
  pages = std::max<int>(1, (int)std::max((knobs.size() + 3) / 4, (buttons.size() + 3) / 4));
}

Module PanelModel::fixedFxPage(int page) const {
  const View* v = m_open == Module::Rig && HasFixedFx() ? m_fw->view("Rig") : nullptr;
  const int k = v ? page - ((int)v->pages.size() - 8) : -1;   // the last eight, in the order of kFixedFx
  return k >= 0 && k < 8 ? (Module)((int)Module::FixedFx + k) : Module::Count;
}

int PanelModel::FirstPage(int part) const {
  int p = 0;
  while (p < 99 && rigPart(p) != part) ++p;
  return p < 99 ? p : 0;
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
  std::set<int> have;   // OUTPUT has some switches on two pages, and two EQs
  const View* v = slot ? nullptr : m_fw->view(ViewIdFor(m_open));
  for (size_t i = 0; i < k.size(); ++i) {
    const ViewItem* it = k[i];
    if (!it || rigPart((int)i / 4) != RigPart()) continue;
    const std::string path = SlotPath(it->param, slot);
    const int n = m_fw->nrpnFor(path);
    if (n < 0 || !have.insert(n).second) continue;
    bool exact = true;
    ModuleControl c;
    c.index = (int)i;
    c.label = it->text.empty() ? path.substr(path.rfind('/') + 1) : it->text;
    if (v && i / 4 < v->pages.size() && v->pages[i / 4].find(" EQ") != std::string::npos) c.label = v->pages[i / 4].substr(0, v->pages[i / 4].find(' ') + 1) + c.label;

    c.value = Format(path, ShownValue(n), &exact);
    if (!exact) c.value = "~" + c.value;
    c.v01 = Knob01(n);
    c.nrpn = n;
    knobs.push_back(c);
  }
  for (size_t i = 0; i < b.size(); ++i) {
    const ViewItem* it = b[i];
    if (!it || it->kind == "action" || rigPart((int)i / 4) != RigPart()) continue;
    const std::string path = SlotPath(it->param, slot);
    const int n = m_fw->nrpnFor(path);
    if (n < 0 || !have.insert(n).second) continue;
    ModuleControl c;
    c.index = (int)i;
    c.nrpn = n;
    c.label = fixedFxPage((int)i / 4) != Module::Count ? v->pages[i / 4] : it->text.empty() ? path.substr(path.rfind('/') + 1) : it->text;
    c.on = ShownValue(n) != 0;
    const bool choice = it->kind == "modeselection";   // not a switch
    const ParamFormat* f = m_fw->paramFormat(path);
    if (choice || (f && !f->list.empty())) {   // value = the entry chosen (Pre / Post, Slow / Fast)
      bool exact = true;
      const std::string v = Format(path, ShownValue(n), &exact);
      if (exact) { c.value = v; c.on &= !choice; }
    }
    switches.push_back(c);
  }
}

double PanelModel::Norm01(int n, int v) const {
  if (n < 0) return 0.0;
  if (n == kAmpType)
    if (const int at = modelAt(v); at >= 0) return at / std::max(1.0, m_fw->listEntries(m_fw->paramFormat(m_fw->pathFor(n))->list)->size() - 1.0);
  if (const ParamFormat* semi = SemitoneFormat(n))
    return std::max(0.0, std::min(1.0, double(v - semi->min) / (semi->max - semi->min)));
  const ParamFormat* f = m_fw ? m_fw->paramFormat(m_fw->pathFor(n)) : nullptr;
  return f && f->max > f->min ? std::max(0.0, std::min(1.0, double(v - f->min) / (f->max - f->min))) : v / 16383.0;   // a cabinet's resonance has a part of the range
}

// The place of an amp model in the firmware's list, which is not in the order of their numbers. -1: no list
int PanelModel::modelAt(int type) const {
  const ParamFormat* f = m_fw ? m_fw->paramFormat(m_fw->pathFor(kAmpType)) : nullptr;
  const auto* l = f ? m_fw->listEntries(f->list) : nullptr;
  if (!l || l->empty()) return -1;
  const auto it = std::find_if(l->begin(), l->end(), [&](const auto& e) { return e.first == type; });
  return it == l->end() ? 0 : (int)(it - l->begin());
}

double PanelModel::Knob01(int n) const {
  if (n < 0) return 0.0;
  const ParamFormat* semi = SemitoneFormat(n);
  return Norm01(n, semi ? ShownValue(n, semi->center) : ShownValue(n));
}

void PanelModel::PressModule(Module m) {
  m_open = (m_open == m) ? Module::Count : m;
  m_page = m_open == Module::Eq ? 2 : 0;   // "a shortcut to the EQ settings in the amplifier module" (manual 14.2 p. 184): its third page
  Rebuild();
}

void PanelModel::OpenScales(int page) {
  if (m_open != Module::Scales) { m_scalesFrom = m_open; m_scalesPage = m_page; }
  m_open = Module::Scales;
  SetPage(page);
}

int PanelModel::OnOffNrpn(Module m) const {
  if (!m_fw || m == Module::Count) return -1;
  const int slot = StompSlot(m);
  if (slot) return TypeOf(m) ? m_fw->nrpnFor(stompPath(slot, "[EnableParam]")) : -1;
  if (m == Module::Amp || m == Module::Eq) return m_fw->nrpnFor("Stack/Amp/[EnableParam]");
  if (m == Module::Cab) return m_fw->nrpnFor("Stack/Cabinet/[EnableParam]");
  if (m == Module::Input) return m_fw->nrpnFor("Input/[EnableParam]");
  if (m == Module::Stack) return m_fw->nrpnFor("Stack/Mute");   // 1 while it plays (Rebuild)
  return -1;
}

std::vector<int> PanelModel::ModuleUnit(Module m) const {
  std::vector<int> out;
  auto unit = [&](const std::string& path) {
    const int n = m_fw->nrpnFor(path), base = n >= 0 ? m_fw->unitBase(n) : -1;
    for (int k = 0; base >= 0 && k < m_fw->unitSize(base); ++k) out.push_back(base + k);
  };
  if (!m_fw) return out;
  if (const int slot = StompSlot(m)) unit(stompPath(slot, "Type"));
  else if (m == Module::Amp) unit("Stack/Amp/[EnableParam]");
  else if (m == Module::Cab) unit("Stack/Cabinet/[EnableParam]");
  else if (m == Module::Input) unit("Input/[EnableParam]");
  else if (m == Module::Tempo) out = {m_fw->nrpnFor("Patch/Tempo"), m_fw->nrpnFor("Patch/TempoEnable")};
  else if (m == Module::VolumePedal) out = {m_fw->nrpnFor("Patch/VolumePedalLocation"), m_fw->nrpnFor("Patch/VolumePedalRange")};
  else if (m == Module::Stack) {
    out = ModuleUnit(Module::Amp);
    for (int n : ModuleUnit(Module::Cab)) out.push_back(n);
  } else if (m == Module::Scales) {
    for (const char* scale : {"1", "2"}) unit(std::string("Effects/StompEffects/UserScale ") + scale + "/Step00");
  } else if (m == Module::Output) {   // what an output preset holds: no volumes (manual 14.2 p. 130)
    for (const char* first : {"Global/MonitorCabinetOff", "Global/MasterOutputEqBass", "Global/AuxToMainVolume", "Global/Space", "System/TwinConeEnable", "Global/PureCabinetEnable"}) unit(first);
    unit("Global/Master Volume");
    if (!out.empty()) out.erase(std::remove(out.begin(), out.end(), m_fw->nrpnFor("Global/Master Volume")), out.end());
  } else if (m >= Module::EffectButton && m < Module::Stack) unit("ModMatrix/Slot" + std::to_string((int)m - (int)Module::EffectButton + 1) + "/Source");
  else if (m >= Module::FixedFx && m < Module::EffectButton) {
    const int base = kFixedFx[(int)m - (int)Module::FixedFx];
    for (int k = 0; k < m_fw->unitSize(base); ++k) out.push_back(base + k);
    if (m == Module::FixedFx) out.push_back(kTranspose);
  }
  if (m == Module::Amp || m == Module::Eq) unit("Stack/Tonestack/[EnableParam]");   // the tone stack belongs to the amplifier
  return out;
}

bool PanelModel::ApplyValues(const std::vector<std::pair<int, int>>& values, bool undoable) {
  const size_t before = m_pending.size();
  if (undoable) m_group = m_groupNext++;
  for (const auto& nv : values) apply(nv.first, nv.second, undoable);
  m_group = 0;
  return m_pending.size() > before;
}

int PanelModel::StompTypeNrpn() const {
  const int slot = StompSlot(m_open);
  return m_fw && slot ? m_fw->nrpnFor(stompPath(slot, "Type")) : -1;
}

bool PanelModel::SetType(int t, bool keep) {
  const int slot = StompSlot(m_open), nType = StompTypeNrpn();
  if (nType < 0) return false;
  const int nOn = m_fw->nrpnFor(stompPath(slot, "[EnableParam]"));
  const bool empty = Value(nType, 0) == 0;
  std::vector<std::pair<int, int>> w = {{nType, t}};
  const auto* names = m_fw->unitParams(nType);
  if (names && (!keep || empty))   // the firmware's declared defaults
    for (size_t k = 1; k < names->size(); ++k) {
      const int n = nType + (int)k;
      w.emplace_back(kMorphId + n, -1);
      if (n == nOn) continue;
      const ParamFormat* f = m_fw->paramFormat(stompPath(slot, (*names)[k].c_str()));
      if (f && f->def >= 0) w.emplace_back(n, f->def);
    }
  if (empty && t != 0 && nOn >= 0) w.emplace_back(nOn, 1);
  m_page = 0;
  const bool changed = ApplyValues(w, true);
  Rebuild();
  return changed;
}

bool PanelModel::ToggleModule(Module m) {
  const int n = OnOffNrpn(m);
  if (n >= 0) SetValue(n, Value(n) ? 0 : 1);
  return n >= 0;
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
    // one step per semitone (72 over a full sweep); small movements add up until they make one. Short lists: 12 to a sweep
    double& acc = m_semitoneAcc[(size_t)i];
    acc += delta * std::max((semi->max - semi->min) >> semi->shift, 12);
    const int steps = (int)acc;
    acc -= steps;
    if (steps == 0) return;
    if (const int at = n == kAmpType ? modelAt(Value(n)) : -1; at >= 0) {
      const auto& l = *m_fw->listEntries(semi->list);
      SetValue(n, l[(size_t)std::max(0, std::min((int)l.size() - 1, at + steps))].first);
    } else {
      SetValue(n, Value(n, semi->center) + steps * (1 << semi->shift));
    }
    return;
  }
  // A value the rig does not carry (device globals such as Reference Pitch) is shown at the firmware default, so the turn
  // starts there too, not at 0 (the first turn used to jump to the bottom of the range).
  const ParamFormat* pf = m_fw ? m_fw->paramFormat(m_fw->pathFor(n)) : nullptr;
  const int base = Value(n, pf ? (pf->def >= 0 ? pf->def : pf->center) : 0);
  const int lo = pf ? pf->min : 0, hi = pf ? pf->max : 16383;   // Tempo: not below the firmware's 20 bpm
  SetValue(n, std::max(lo, std::min(hi, base + (int)std::lround(delta * 16383.0))));
}

void PanelModel::Rebuild() {
  PanelState s;
  s.rigLoaded = m_rig != nullptr;
  LcdState& L = s.lcd;
  m_knobNrpn = {{-1, -1, -1, -1}};
  m_buttonNrpn = {{-1, -1, -1, -1}};
  for (auto& l : m_buttonList) l.clear();
  m_action = {};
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
    const uint32_t rgb = m_fw->typeScreenColor(type);
    const bool on = type != 0 && rgb > 1 && Value(m_fw->nrpnFor(stompPath(slot, "[EnableParam]")), 0) != 0;
    s.moduleLed[(size_t)mi] = {rgb, on && !muted, on && muted};
  }
  s.moduleLed[(size_t)Module::Input] = m_inputLed;
  s.moduleLed[(size_t)Module::Output] = m_outputLed;
  if (m_lockView)   // OUTPUT is the same for every rig anyway
    for (size_t m = 0; m < s.moduleLed.size(); ++m) s.moduleLed[m] = {0xFFFFFF, m_locked[m] || m == (size_t)Module::Output};
  if (m_mode == 0) for (auto& l : s.moduleLed) l.on = l.dim = false;   // the device is off
  s.tunerLed = m_state.tunerLed;

  auto str = [&](const char* path) -> std::string {
    if (!m_rig) return {};
    for (const auto& kv : m_rig->strings)
      if (m_fw->stringParam(kv.first) == path) return stringEdits && stringEdits->count(kv.first) ? stringEdits->at(kv.first) : kv.second;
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
  L.fixedFx = HasFixedFx();
  if (const View* v = m_fw->view("Rig"); v && L.fixedFx)
    for (size_t k = 0; k < 8; ++k) if (Value(kFixedFx[k] + 1) != 0) L.fixedOn[k > 5].push_back(v->pages[v->pages.size() - 8 + k]);
  L.cabName = str("Stack/Cabinet/NameTag");
  L.cabOn = Value(m_fw->nrpnFor("Stack/Cabinet/[EnableParam]"), 1) != 0;
  if (m_open == Module::Count) {
    // ---- home page: rig name, author/date, the effect chain, tone-stack knobs ----
    L.home = true;
    if (m_mode != 3) {   // the rig browser's; in PERFORM they worked without showing (2026-12-23)
      L.softButton = m_browseTab;
      L.softIcon = {{1, 2, 0, 0}};
    }
    L.title = str("Patch/Name");
    L.info1 = str("Patch/Tag/Author");
    L.info2 = str("Patch/Tag/Date");
    if (keyLook) L.symbols = keyLook("Home").text;
    // the home page's soft knobs are the tone stack (the amplifier's EQ page)
    if (const View* v = m_fw->view("LCD Amplifier"))
      for (const auto& it : v->items) {
        const int k = it.place - (2 * 8 + 4);
        if (k < 0 || k > 3 || !ItemVisible(it, 0)) continue;
        L.knobLabel[(size_t)k] = it.text;
        m_knobNrpn[(size_t)k] = m_fw->nrpnFor(it.param);
        // the home page draws only the labels; the value is for the popup while the knob turns
        L.knobValue[(size_t)k] = Format(it.param, ShownValue(m_knobNrpn[(size_t)k]));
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
      case Module::Amp: case Module::Eq: case Module::Cab: case Module::Stack: L.chainSel = 4; break;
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
    } else if (m_open == Module::Stack) {
      const std::string mic = str("Stack/Cabinet/MicTypeTag");
      L.title = L.slotName = ViewIdFor(m_open);
      L.note = stackMuted ? "Off" : mic.empty() ? "" : "Mic: " + mic;
      if (m_page == 0) {
        L.knobLabel = {{"Amplifier", "by", "Cabinet", "by"}};
        L.knobValue = {{str("Stack/Amp/NameTag"), str("Stack/Amp/AuthorTag"), str("Stack/Cabinet/NameTag"), str("Stack/Cabinet/AuthorTag")}};
      }
    } else if (L.chainSel == 4) {
      const std::string part = m_open == Module::Cab ? "Cabinet" : "Amp", author = str(("Stack/" + part + "/AuthorTag").c_str());
      L.slotName = ViewIdFor(m_open);
      L.title = str(("Stack/" + part + "/NameTag").c_str());
      if (L.title.empty()) L.title = L.slotName;
      L.note = !ModuleOn(m_open) ? "Off" : author.empty() ? "" : "Author: " + author;
    } else {
      L.title = ViewIdFor(m_open);
    }
    std::vector<const ViewItem*> knobs, buttons;
    int pages = 1;
    CollectPage(knobs, buttons, pages);
    m_page = std::min(m_page, pages - 1);
    L.subtitle = std::to_string(m_page + 1) + "/" + std::to_string(pages);
    if (m_open == Module::Input || m_open == Module::Output || m_open == Module::Rig || m_open == Module::System || m_open == Module::Performance || m_open == Module::Scales) {
      // as on the device: no signal chain (but on the Morph page), "OUTPUT Section" small over the page's name in the dark box
      std::string sec = ViewIdFor(m_open);
      for (auto& ch : sec) ch = (char)std::toupper((unsigned char)ch);
      L.slotName = FixedFxPage() == Module::Count ? sec + " Section" : "Fixed FX";
      const View* v = m_fw->view(ViewIdFor(m_open));
      if (v && m_page < (int)v->pages.size()) L.title = v->pages[(size_t)m_page];
      L.morphPage = L.title == "Morph";
      L.plain = !L.morphPage;
      for (int k = 0; k < 9; ++k)
        for (int n : ModuleUnit(order[k])) L.chainMorph[(size_t)k] |= Value(kMorphId + n, -1) >= 0;
      if (keyLook) L.note = keyLook(FixedFxPage() == Module::Count ? L.title : L.slotName).text;
    }
    L.page = m_page;
    L.pages = pages;
    for (int k = 0; k < 4; ++k) {
      const size_t ki = (size_t)(m_page * 4 + k);
      if (ki < knobs.size() && knobs[ki]) {
        const std::string path = SlotPath(knobs[ki]->param, slot);
        const int n = m_fw->nrpnFor(path);
        L.knobLabel[(size_t)k] = knobs[ki]->text.empty() ? path.substr(path.rfind('/') + 1) : knobs[ki]->text;
        bool exact = true;
        L.knobValue[(size_t)k] = n >= 0 ? Format(path, ShownValue(n), &exact) : "?";
        // values whose display rule needs the ARM's value tables are an approximation: mark them
        if (n >= 0 && !exact) L.knobValue[(size_t)k] = "~" + L.knobValue[(size_t)k];
        m_knobNrpn[(size_t)k] = n;
      }
      if (ki < buttons.size() && buttons[ki] && buttons[ki]->kind == "action") {
        m_action[(size_t)k] = buttons[ki]->param;
        const KeyLook key = keyLook ? keyLook(buttons[ki]->param) : KeyLook();
        L.softButton[(size_t)k] = key.label.empty() ? buttons[ki]->text : key.label;
        L.softButtonOn[(size_t)k] = key.on;
        L.softIcon[(size_t)k] = key.icon;
        if (!key.text.empty()) L.knobLabel[(size_t)k] = key.text;
      } else if (ki < buttons.size() && buttons[ki]) {
        const int n = m_fw->nrpnFor(SlotPath(buttons[ki]->param, slot));
        L.softButton[(size_t)k] = buttons[ki]->text;
        L.softButtonOn[(size_t)k] = n >= 0 && ShownValue(n) != 0;
        if (buttons[ki]->kind == "modeselection" && n >= 0) {   // shows the selected entry, not a toggle
          bool exact = true;
          const std::string v = m_fw->formatValue(SlotPath(buttons[ki]->param, slot), ShownValue(n), &exact);
          if (exact) { L.softButton[(size_t)k] = (buttons[ki]->text.find(':') + 1 ? buttons[ki]->text + " " : "") + v; L.softButtonOn[(size_t)k] = false; }
          if (const ParamFormat* pf = m_fw->paramFormat(SlotPath(buttons[ki]->param, slot))) { m_buttonList[(size_t)k] = pf->list; m_buttonPath[(size_t)k] = SlotPath(buttons[ki]->param, slot); }
        }
        m_buttonNrpn[(size_t)k] = n;
      }
    }
  }
  for (size_t k = 0; k < 4; ++k) L.knobMorph[k] = m_knobNrpn[k] >= 0 && Value(kMorphId + m_knobNrpn[k], -1) >= 0;
  L.edited = Edited();
  L.mode = m_mode;
  L.tunerValid = m_tuner.valid;
  if (m_tuner.valid) {
    static const char* const kSharp[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    static const char* const kFlat[12] = {"C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B"};
    L.tunerNote = (m_tunerSharps ? kSharp : kFlat)[((m_tuner.note % 12) + 12) % 12];
    L.tunerOctave = m_tuner.note / 12 - 1;
  }
  L.tunerCents = m_tuner.cents;
  L.tunerPhase = m_tunerPhase;
  L.tunerStrobe = m_tunerStrobe;
  if (m_mode == 1) {   // the tuner screen's keys and knob act on the DSP's global tuner settings
    const int nMute = m_fw->nrpnFor("Global/Tuner/TunerMute"), nVol0 = m_fw->nrpnFor("Global/Volume0TunerEnable"),
              nRef = m_fw->nrpnFor("Global/Tuner/MasterTune");
    m_knobNrpn = {{nRef, -1, -1, -1}};
    m_buttonNrpn = {{nMute, -1, -1, nVol0}};
    if (nMute >= 0) L.tunerMute = Value(nMute, 1) != 0;
    if (nVol0 >= 0) L.tunerAtVolume0 = Value(nVol0, 0) != 0;
    L.tunerBubble = m_tunerBubble;
    // the tuner's own soft keys. Without this the keys kept the labels of the page behind (the rig browser's), so they were
    // lit and did those things.
    L.softButton = {{"Mute Signal", "Bubble Tuner", "Show # Sharp", "Tuner@Volume 0"}};
    L.softButtonOn = {{L.tunerMute, L.tunerBubble, m_tunerSharps, L.tunerAtVolume0}};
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
    L.perfSlotOn = m_perform.on;
    if (!m_perform.valid) L.message = m_modeMessage;
    if (m_open == Module::Count) {   // the keys of that page
      const bool on = m_perform.active >= 0 && m_perform.on[(size_t)m_perform.active];
      L.softButton = {};
      L.softButtonOn = {};
      L.softIcon = {{0, 0, 0, (uint8_t)(on ? 4 : 3)}};
      if (m_perform.valid) L.softButton = {{"Edit", "Arrange", {}, "Slot Enabled"}};
    }
  }
  L.locked = m_open != Module::Count && m_locked[(size_t)(FixedFxPage() == Module::Count ? m_open : FixedFxPage())];
  if (m_custom.open && (m_mode == 2 || m_mode == 3)) {   // the engine's own page (effect-button assignment)
    L.home = false;
    L.locked = false;
    L.title = m_custom.title;
    L.subtitle = m_custom.subtitle;
    L.note = m_custom.note;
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
  L.list = m_list;
  if (m_list.kind == ListView::Names || m_list.kind == ListView::Columns) {
    L.softButton = m_list.soft;
    L.softButtonOn = m_list.softOn;
    L.softIcon = m_list.icon;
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
