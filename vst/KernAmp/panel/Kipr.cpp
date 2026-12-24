// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Zamphenom and KernAmp contributors. GPLv3 or later (see LICENSE).
//
// Port of tools/kipr.py + tools/kipr2stream.py. Keep the two in sync: the message order, padding
// rules and constant globals below are the same ones the Python documents (with the reasons), and
// the C++ output must stay byte-identical to the Python's for the same rig + ProfMIDI.xml
// (checked with vst/KernAmp/tests/panel_probe.cpp --stream).
#include "Kipr.h"

#include "FirmwareUi.h"

#include <algorithm>

namespace kernamp {

namespace {

size_t varlen(const std::vector<uint8_t>& b, size_t i, uint32_t& v) {
  v = 0;
  while (i < b.size()) {
    v = (v << 7) | (b[i] & 0x7F);
    if (!(b[i++] & 0x80)) break;
  }
  return i;
}

// func 6 events: ids and values are 5 x 7 bit, high bits first
uint32_t get35(const uint8_t* p) {
  uint32_t v = 0;
  for (int k = 0; k < 5; ++k) v = (v << 7) | (p[k] & 0x7F);
  return v;
}

void put35(uint8_t* p, uint32_t v) {
  for (int k = 4; k >= 0; --k, v >>= 7) p[k] = (uint8_t)(v & 0x7F);
}

using Msg = std::vector<uint8_t>;

Msg encBlob(int bank, const std::vector<uint8_t>& payload, int func = 7) {
  const size_t n = payload.size();
  Msg m = {0xF4, (uint8_t)func, 0x00, (uint8_t)bank, (uint8_t)((n >> 7) & 0x7F), (uint8_t)(n & 0x7F)};
  m.insert(m.end(), payload.begin(), payload.end());
  m.push_back(0xF7);
  return m;
}

Msg encMulti(int id, const std::vector<int>& values, int slot = 0, int func = 6) {
  const size_t n = values.size();
  Msg m = {0xF4, (uint8_t)func, (uint8_t)slot, (uint8_t)((id >> 7) & 0x7F), (uint8_t)(id & 0x7F),
           (uint8_t)((n >> 7) & 0x7F), (uint8_t)(n & 0x7F)};
  for (int v : values) { m.push_back((uint8_t)((v >> 7) & 0x7F)); m.push_back((uint8_t)(v & 0x7F)); }
  m.push_back(0xF7);
  return m;
}

Msg encSingle(int id, int value, int slot = 0, int func = 0x0B) {
  return {0xF4, (uint8_t)func, (uint8_t)slot, (uint8_t)((id >> 7) & 0x7F), (uint8_t)(id & 0x7F),
          (uint8_t)((value >> 7) & 0x7F), (uint8_t)(value & 0x7F), 0xF7};
}

// kipr2stream.py: _apply_amp_copy_rules. Only what the file does not have: rigs store 17, 22 or 24 of these values. Until 2026-12-24
// the rules also replaced the ones it has, so a Liquid Profile played without its Gain Pot Reference and BrightCap Intensity.
std::vector<int> ampCopyRules(const std::vector<int>& vals, int target) {
  std::vector<int> out(vals);
  out.resize((size_t)target, 0);
  auto missing = [&](size_t i, int v) { if (i >= vals.size() && i < out.size()) out[i] = v; };
  missing(17, vals.size() > 0 ? vals[0] : 1);      // AmpModelOriginal = Type
  missing(20, vals.size() > 4 ? vals[4] : 8192);   // AmpModelGain = Gain
  missing(21, 16383);                              // BrightCabIntensity
  return out;
}

// kipr2stream.py: _PARAM_DEFAULTS (fill values for missing tail params, keyed by ProfMIDI name)
int paramDefault(const std::string& name) {
  static const std::map<std::string, int> d = {
      {"BassOriginal", 8192}, {"MiddleOriginal", 8192}, {"TrebleOriginal", 8192}, {"PresenceOriginal", 8192},
      {"TonestackPositionOriginal", 0}, {"ImprintSelectRig", 127}, {"CabLowCut", 0}, {"CabHighCut", 16383},
      {"CabinetResonanceFrequency", 0}, {"CabinetResonanceQFactor", 8192},
      {"CabinetResonanceFrequencyOriginal", 0}, {"CabinetResonanceQFactorOriginal", 0}};
  auto it = d.find(name);
  return it == d.end() ? 0 : it->second;
}

std::vector<int> padValues(int nrpnbase, const std::vector<int>& vals, const FirmwareUi& fw) {
  const int size = fw.unitSize(nrpnbase);
  const int target = size > 0 ? size : (int)vals.size();
  if (nrpnbase == 1280) return ampCopyRules(vals, target);
  if ((int)vals.size() >= target) return std::vector<int>(vals.begin(), vals.begin() + target);
  std::vector<int> out(vals);
  const auto* names = fw.unitParams(nrpnbase);
  for (int i = (int)vals.size(); i < target; ++i)
    out.push_back(names && i < (int)names->size() ? paramDefault((*names)[(size_t)i]) : 0);
  return out;
}

// Wah Manual (unit offset 8) of the wah types: see IsSqueezedWahType in Kipr.h. The DSP maps it through a pitch table whose top
// interval (Y:$400AC) puts the resonance above Nyquist (the whole sound disappears from about 15800 up), and the owner finds the
// useful sweep ends at 3 on the 0..10 knob. Same rule in tools/kipr2stream.py and RackEngine::queueDsp.
std::vector<int> limitWahManual(std::vector<int> v) {
  if (v.size() > 8 && IsSqueezedWahType(v[0])) v[8] = WahManualToDsp(v[8]);
  if (v.size() > 10 && IsSqueezedWahType(v[0])) v[10] = WahRangeToDsp(v[10]);
  return v;
}


int rigTempo(const KiprRig& r) {
  int v = 7680;   // 120 bpm
  r.value(512, v);
  return v;
}

std::vector<Msg> rigPayload(const KiprRig& r, const FirmwareUi& fw, bool fixedFx) {
  auto get = [&](int n) -> const std::vector<int>* { auto it = r.params.find(n); return it == r.params.end() ? nullptr : &it->second; };
  auto getOr = [&](int n, std::vector<int> def) { const auto* v = get(n); return v ? *v : def; };
  std::vector<Msg> m;
  const int tempo = rigTempo(r);
  m.push_back(encMulti(583, padValues(583, getOr(583, {0, 8192, 0, 0}), fw)));
  m.push_back(encSingle(512, tempo));
  m.push_back(encSingle(514, get(514) && !get(514)->empty() ? (*get(514))[0] : 0));
  m.push_back(encMulti(513, getOr(513, {8192})));
  m.push_back(encMulti(515, getOr(515, {8192, 64})));
  for (int n : {15104, 15116}) m.push_back(encMulti(n, padValues(n, getOr(n, {}), fw)));
  // Rigs from older OS versions carry their profile as "old blobs" in banks 0x10 / 0x20 (e.g. 1065 bytes, first
  // byte 01). The ARM forwards those to the DSP as well, which converts them when the patch frame closes (P:$324D)
  // and reports v3 blobs back (2026-11-20; until then they were dropped and such rigs played without their own
  // amp and cabinet). Same order as kipr2stream.py.
  for (int bank : {0x31, 0x11, 0x21, 0x10, 0x20}) {
    auto it = r.blobs.find(bank);
    if (it != r.blobs.end()) m.push_back(encBlob(bank, it->second));
  }
  for (int n : {576, 577, 578, 580}) {
    const auto* v = get(n);
    if (v && !v->empty()) m.push_back(encMulti(n, padValues(n, *v, fw)));
  }
  if (const auto* v = get(1152)) if (!v->empty()) m.push_back(encMulti(1152, padValues(1152, *v, fw)));
  for (int n : {1280, 1408, 1536}) m.push_back(encMulti(n, padValues(n, getOr(n, {}), fw)));
  for (int n : {6400, 6528, 6656, 6784, 7168, 7424, 7680, 7808}) m.push_back(encMulti(n, limitWahManual(padValues(n, getOr(n, {}), fw))));
  if (fixedFx)
    for (int n : kFixedFx) {
      std::vector<int> v = getOr(n, FixedFxUnit(n, r));
      if (v.size() > 1 && v[1]) v[0] = 1;   // the firmware's rule (Patch.xml): what sounds is armed
      m.push_back(encMulti(n, v));
    }
  m.push_back(encSingle(512, tempo));   // until 2026-12-23 always 7680, as in the captured streams (rigs at 120 bpm): every rig played at 120
  return m;
}

std::vector<Msg> postRigSettings(bool slim, int tempo) {
  std::vector<Msg> m;
  m.push_back(encSingle(16000, 2));
  m.push_back(encSingle(512, tempo));
  m.push_back(encSingle(16000, 0));
  if (slim) {
    const int mainVol = (int)(16383 * 0.9);
    m.push_back(encMulti(16256, {mainVol, 8192, 8192, 8192, 16383, 8192, 0, 8192}));
    m.push_back(encMulti(16264, {0}));
    m.push_back(encMulti(16268, {8192, 8192, 8192, 8192, 0, 8192, 8192, 8192, 8192, 16383, 9, 12, 9, 7, 2, 0, 0}));
    m.push_back(encMulti(16287, {8192}));
    m.push_back(encMulti(16288, {0, 0, 0}));
    m.push_back(encMulti(16291, {0}));
    m.push_back(encMulti(16292, {4915, 1}));
    m.push_back(encMulti(16300, {0, 8192}));
    m.push_back(encMulti(16306, {0, 4915}));
    m.push_back(encMulti(16314, {8192, 0, 1, 0, 0, 0}));
    m.push_back(encMulti(16133, {4096, 12}));
    m.push_back(encMulti(16077, {4096}));
  } else {
    m.push_back(encMulti(16320, {0, 0, 0, 0, 3, 0, 0, 1}));
    m.push_back(encMulti(16256, {8192, 8192, 8192, 8192, 16383, 8192, 0, 8192}));
    m.push_back(encMulti(16264, {0}));
    m.push_back(encMulti(16268, {8192, 8192, 8192, 8192, 0, 8192, 8192, 8192, 8192, 16383, 9, 12, 9, 7, 2, 0, 0}));
    m.push_back(encMulti(16287, {8192}));
    m.push_back(encMulti(16288, {0, 0, 0}));
    m.push_back(encMulti(16291, {0}));
    m.push_back(encMulti(16292, {4915, 1}));
    m.push_back(encMulti(16294, {0, 0, 0, 8192, 0}));
    m.push_back(encMulti(16300, {0, 8192}));
    m.push_back(encMulti(16306, {0, 4915}));
    m.push_back(encMulti(16308, {16383}));
    m.push_back(encMulti(16309, {1, 1}));
    m.push_back(encMulti(16312, {4915, 0}));
    m.push_back(encMulti(16314, {8192, 0, 1, 0, 0, 0}));
    m.push_back(encMulti(16133, {4096, 12}));
    m.push_back(encMulti(16350, {0, 13926, 16383, 128, 1, 1, 0, 6, 1, 1, 1, 0}));
    m.push_back(encMulti(16077, {4096}));
    m.push_back(encMulti(15873, {75}));
    m.push_back(encMulti(15874, {16383, 16383, 16383, 16383, 16383, 16383, 16383}));
    m.push_back(encMulti(15883, {16383, 16383}));
    m.push_back(encMulti(15888, {13926, 8192, 16383, 16383, 16383, 16383, 16383, 16383}));
    m.push_back(encMulti(15902, {13926, 90}));
    m.push_back(encMulti(16081, {1, 0, 1}));
  }
  return m;
}

}  // namespace

std::vector<int> FixedFxUnit(int base, const KiprRig& r) {   // tools/kipr2stream.py: FIXED_FX
  switch (base) {
    case 640: {
      int pitch = 64;
      r.value(kTranspose, pitch);
      return {pitch != 64, pitch != 64, 64};
    }
    case 645: return {0, 0, 0, 8192};
    case 655: return {0, 0, 8192};
    case 660: return {0, 0, 3};
    case 665: return {0, 0, 8192, 8192, 16383};
    case 675: return {0, 0, 8192, 0, 16383};
    case 680: return {0, 0, 8192, 0, 12288};
    default: return {0, 0, 0};
  }
}

bool LooksLikeKipr(const std::vector<uint8_t>& b) {
  return b.size() >= 8 && b[0] == 'K' && b[1] == 'T' && b[2] == 'h' && b[3] == 'd';
}

bool KiprRig::value(int nrpn, int& out) const {
  auto it = params.upper_bound(nrpn);
  if (it == params.begin()) return false;
  --it;
  const size_t k = (size_t)(nrpn - it->first);
  if (k >= it->second.size()) return false;
  out = it->second[k];
  return true;
}

bool ParseKipr(const std::vector<uint8_t>& b, KiprRig& rig, std::string& err) {
  rig = KiprRig();
  if (!LooksLikeKipr(b)) { err = "not a .kipr/.krig file (no KThd header)"; return false; }
  size_t i = 0;
  for (; i + 4 <= b.size(); ++i) if (b[i] == 'K' && b[i + 1] == 'T' && b[i + 2] == 'r' && b[i + 3] == 'k') break;
  if (i + 8 > b.size()) { err = "no KTrk track"; return false; }
  i += 8;   // 'KTrk' + track length
  while (i < b.size()) {
    uint32_t delta;
    i = varlen(b, i, delta);
    if (i >= b.size()) break;
    if (b[i] != 0xF0) { ++i; continue; }
    ++i;
    uint32_t n;
    i = varlen(b, i, n);
    if (n > b.size() - i) break;
    const uint8_t* p = b.data() + i;
    i += n;
    if (n < 6 || p[0] != 0x00 || p[1] != 0x20 || p[2] != 0x33) continue;
    const int func = p[5];
    std::vector<uint8_t> rest(p + 6, p + n);
    if (!rest.empty() && rest.back() == 0xF7) rest.pop_back();
    if ((func == 2 || func == 8) && rest.size() >= 3) {
      // func 8 (2026-11-19): the same parameter block with the morph targets appended -- a unit's values, then
      // as many morph values; seen for DLY / REV (7680 / 7808) in rigs with morphing. The first half are the
      // parameters. Before, these blocks were skipped and such rigs loaded without their delay and reverb.
      // (tools/kipr2stream.py does the same; the two must stay byte-identical.)
      // rest[0]: the bits above 14, always 0 in the device's files; STORE wrote the effect-button slots (ModMatrix
      // 0x5200..) this way from 2026-11-21 until 2026-12-22, when the device's own form was found (func 6 below)
      const int nrpn = rest[0] * 16384 + rest[1] * 128 + rest[2];
      std::vector<int> vals;
      for (size_t k = 3; k + 1 < rest.size(); k += 2) vals.push_back(rest[k] * 128 + rest[k + 1]);
      if (func == 8 && vals.size() % 2 == 0) {
        rig.morph[nrpn].assign(vals.begin() + (long)(vals.size() / 2), vals.end());
        vals.resize(vals.size() / 2);
      }
      rig.params[nrpn] = vals;
    } else if (func == 6 && rest.size() >= 6 && get35(&rest[1]) >= 16384) {
      // The ARM's own parameters (2026-12-22): the effect buttons' assignments (ModMatrix 0x5200 + 32 k), morph rise /
      // fall / switch mode (0x4110..), ... rigPayload picks the DSP's units by id, so they never reach the DSP.
      std::vector<int> vals;
      for (size_t k = 6; k + 5 <= rest.size(); k += 5) vals.push_back((int)get35(&rest[k]));
      rig.params[(int)get35(&rest[1])] = vals;
    } else if (func == 4 && rest.size() >= 7) {
      rig.blobs[rest[2]] = std::vector<uint8_t>(rest.begin() + 7, rest.end());
    } else if (func == 3 && rest.size() >= 3) {
      const int sid = rest[1] * 128 + rest[2];
      std::string s;
      for (size_t k = 3; k < rest.size() && rest[k]; ++k) s += (char)rest[k];
      rig.strings[sid] = s;
    }
  }
  if (rig.params.empty() || rig.params.begin()->first >= 16384) { err = "no parameter blocks in the rig file"; return false; }
  return true;
}

bool WriteKipr(const std::vector<uint8_t>& b, const std::map<int, int>& values,
               const std::map<int, std::string>& strings, std::vector<uint8_t>& out, std::string& err,
               const std::map<int, std::vector<uint8_t>>& blobs) {
  if (!LooksLikeKipr(b)) { err = "not a .kipr/.krig file (no KThd header)"; return false; }
  size_t t = 0;
  for (; t + 4 <= b.size(); ++t) if (b[t] == 'K' && b[t + 1] == 'T' && b[t + 2] == 'r' && b[t + 3] == 'k') break;
  if (t + 8 > b.size()) { err = "no KTrk track"; return false; }
  const size_t trackLen = ((size_t)b[t + 4] << 24) | ((size_t)b[t + 5] << 16) | ((size_t)b[t + 6] << 8) | b[t + 7];
  const size_t start = t + 8, end = std::min(b.size(), start + trackLen);
  auto putVarlen = [](std::vector<uint8_t>& o, uint32_t v) {
    uint8_t tmp[5];
    int n = 0;
    tmp[n++] = (uint8_t)(v & 0x7F);
    while (v >>= 7) tmp[n++] = (uint8_t)(0x80 | (v & 0x7F));
    while (n) o.push_back(tmp[--n]);
  };
  // An edited value as a func 6 event stores it. An effect button's Source is the Remote key 0x5100 + k, more than the
  // model's 14 bits: there anything but 0 means "assigned".
  auto armValue = [&](int id) {
    const int v = values.at(id), k = id - 0x5200;
    return (uint32_t)(v && k >= 0 && k < 128 && k % 32 == 0 ? 0x5100 + k / 32 : v);
  };
  std::vector<std::pair<uint32_t, std::vector<uint8_t>>> events;   // delta, payload
  std::vector<uint8_t> track, tail;
  size_t i = start;
  while (i < end) {
    const size_t evStart = i;
    uint32_t delta;
    i = varlen(b, i, delta);
    if (i >= end || b[i] != 0xF0) {   // not a SysEx event: copy the rest verbatim (after any appended blocks)
      tail.assign(b.begin() + (long)evStart, b.begin() + (long)end);
      break;
    }
    ++i;
    uint32_t n;
    const size_t lenAt = i;
    i = varlen(b, i, n);
    if (n > end - i) { err = "truncated event"; return false; }
    events.emplace_back(delta, std::vector<uint8_t>(b.begin() + (long)i, b.begin() + (long)(i + n)));
    i += n;
    (void)lenAt;
  }
  // Units an older file does not have, as the device's files have them; the edits go in below.
  KiprRig has;
  std::string none;
  ParseKipr(b, has, none);
  auto touched = [&](int base, int n) {
    for (int id : {base, kMorphId + base}) {
      const auto it = values.lower_bound(id);
      if (it != values.end() && it->first < id + n) return true;
    }
    return false;
  };
  // The effect-button slots (ModMatrix "Remote I..IIII", 0x5200 + 32 k, 13 values: Source, 4 x Type / Modifier / NRPN): product
  // 2, func 6, the firmware's defaults (Source 0, Type 1, Modifier 1, NRPN 0).
  for (int base = 0x5200; base < 0x5280; base += 32) {
    if (has.params.count(base) || !touched(base, 13)) continue;
    std::vector<uint8_t> p = {0x00, 0x20, 0x33, 0x02, 0x00, 0x06, 0x00};
    p.resize(12 + 5 * 13);
    put35(&p[7], (uint32_t)base);
    for (int j = 0; j < 13; ++j) put35(&p[12 + 5 * (size_t)j], j % 3 ? 1 : 0);
    p.push_back(0xF7);
    events.emplace_back(0, p);
  }
  for (int base : kFixedFx) {
    const std::vector<int> unit = FixedFxUnit(base, has);
    // the pitch too: without the unit a new pitch would switch the Transpose on when the rig is loaded again
    if (has.params.count(base) || (!touched(base, (int)unit.size()) && !(base == kFixedFx[0] && touched(kTranspose, 1)))) continue;
    std::vector<uint8_t> p = {0x00, 0x20, 0x33, 0x00, 0x00, 0x02, 0x00, (uint8_t)(base >> 7), (uint8_t)(base & 0x7F)};
    for (int v : unit) { p.push_back((uint8_t)(v >> 7)); p.push_back((uint8_t)(v & 0x7F)); }
    p.push_back(0xF7);
    events.emplace_back(0, p);
  }
  for (auto& ev : events) {
    std::vector<uint8_t>& p = ev.second;
    if (p.size() >= 9 && p[0] == 0x00 && p[1] == 0x20 && p[2] == 0x33) {
      const int func = p[5];
      const bool f7 = p.back() == 0xF7;
      const size_t restEnd = p.size() - (f7 ? 1 : 0);
      if ((func == 2 || func == 8) && restEnd >= 9) {   // <slot> <id_hi> <id_lo> <val_hi val_lo>* (func 8: + as many morph values)
        const int base = p[6] * 16384 + p[7] * 128 + p[8];
        const size_t nVals = (restEnd - 9) / 2;
        const size_t half = func == 8 && nVals % 2 == 0 ? nVals / 2 : 0;   // where the morph values start, 0 = none
        auto old = [&](size_t k) { return p[9 + 2 * k] * 128 + p[10 + 2 * k]; };
        auto edited = [&](int id, int v) { auto it = values.find(id); return it == values.end() ? v : std::min(16383, it->second); };
        std::vector<int> own, morph;
        bool changed = false;
        for (size_t k = 0; k < (half ? half : nVals); ++k) {
          const int id = base + (int)k, a = old(k), b = old(half + k);
          own.push_back(std::max(0, edited(id, a)));
          const int m = edited(kMorphId + id, a == b ? -1 : b);
          morph.push_back(m < 0 ? own[k] : m);
          changed |= own[k] != a || morph[k] != b;
        }
        if (changed) {
          if (own.size() > 1 && own[1] && std::find(std::begin(kFixedFx), std::end(kFixedFx), base) != std::end(kFixedFx)) own[0] = morph[0] = 1;   // see rigPayload
          p[5] = own == morph ? 2 : 8;
          if (own != morph) own.insert(own.end(), morph.begin(), morph.end());
          std::vector<uint8_t> v;
          for (int x : own) { v.push_back((uint8_t)(x >> 7)); v.push_back((uint8_t)(x & 0x7F)); }
          p.erase(p.begin() + 9, p.begin() + 9 + (long)(2 * nVals));
          p.insert(p.begin() + 9, v.begin(), v.end());
        }
      } else if (func == 6 && restEnd >= 12 && get35(&p[7]) >= 16384) {   // <slot> <id: 5 x 7 bit> (<value: 5 x 7 bit>)*
        int id = (int)get35(&p[7]);
        for (size_t k = 12; k + 5 <= restEnd; k += 5, ++id)
          if (values.count(id)) put35(&p[k], armValue(id));
      } else if (func == 4 && p.size() >= 13) {   // <slot> 00 <bank> 00 00 <len_hi> <len_lo> <data>
        auto it = blobs.find(p[8]);
        if (it != blobs.end()) {
          std::vector<uint8_t> q(p.begin(), p.begin() + 13);
          const size_t n = it->second.size();
          q[11] = (uint8_t)((n >> 7) & 0x7F);
          q[12] = (uint8_t)(n & 0x7F);
          for (uint8_t c : it->second) q.push_back(c & 0x7F);   // SysEx data: 7-bit
          if (f7) q.push_back(0xF7);
          p.swap(q);
        }
      } else if (func == 3) {   // <slot> <id_hi> <id_lo> <chars> [0]
        const int sid = p[7] * 128 + p[8];
        auto it = strings.find(sid);
        if (it != strings.end()) {
          bool nul = false;
          for (size_t k = 9; k < restEnd; ++k) if (!p[k]) { nul = true; break; }
          std::vector<uint8_t> q(p.begin(), p.begin() + 9);
          for (unsigned char c : it->second) q.push_back(c >= 0x20 && c < 0x7F ? c : '?');   // 7-bit text only
          if (nul) q.push_back(0);
          if (f7) q.push_back(0xF7);
          p.swap(q);
        }
      }
    }
    putVarlen(track, ev.first);
    track.push_back(0xF0);
    putVarlen(track, (uint32_t)p.size());
    track.insert(track.end(), p.begin(), p.end());
  }
  track.insert(track.end(), tail.begin(), tail.end());
  out.assign(b.begin(), b.begin() + (long)t + 4);
  const uint32_t L = (uint32_t)track.size();
  out.push_back((uint8_t)(L >> 24)); out.push_back((uint8_t)(L >> 16)); out.push_back((uint8_t)(L >> 8)); out.push_back((uint8_t)L);
  out.insert(out.end(), track.begin(), track.end());
  out.insert(out.end(), b.begin() + (long)end, b.end());   // anything after the track
  return true;
}

std::vector<uint8_t> BuildRigStream(const KiprRig& rig, const FirmwareUi& fw, bool slim, int hwModel) {
  const auto payload = rigPayload(rig, fw, hwModel == 4);
  std::vector<Msg> m;
  m.push_back(encSingle(16135, hwModel));   // Global/DSPHardwareModel
  m.push_back(encSingle(16003, 1));
  m.push_back(encSingle(16097, 129));
  m.push_back(encSingle(16000, 1));
  m.insert(m.end(), payload.begin(), payload.end());
  m.push_back(encSingle(16000, 0));
  m.push_back(encSingle(16299, 1));
  m.push_back(encSingle(16097, 130));
  m.push_back(encSingle(16000, 1));
  m.insert(m.end(), payload.begin(), payload.end());
  m.push_back(encSingle(16000, 0));
  const auto post = postRigSettings(slim, rigTempo(rig));
  m.insert(m.end(), post.begin(), post.end());
  m.push_back(encSingle(16097, 131));
  m.push_back(encSingle(16000, 1));
  m.insert(m.end(), payload.begin(), payload.end());
  m.push_back(encSingle(16000, 0));
  m.push_back(encMulti(16004, {1, 1}));
  m.push_back(encMulti(16133, {4096, 12}));
  m.push_back(encSingle(16080, 0));
  m.push_back(encSingle(16282, 2));
  m.push_back(encSingle(16003, 0));
  m.push_back(encSingle(1500, 1));
  m.push_back(encSingle(7, 16383));
  m.push_back(encSingle(1, 16383));
  m.push_back(encSingle(4, 16383));
  auto b41 = rig.blobs.find(0x41);
  if (b41 != rig.blobs.end()) m.push_back(encBlob(0x41, b41->second));
  std::vector<uint8_t> out;
  for (const auto& x : m) out.insert(out.end(), x.begin(), x.end());
  return out;
}

std::vector<uint8_t> RigChangeStream(const std::vector<uint8_t>& boot, int lamport) {
  // the stream is a sequence of F4 ... F7 messages (7-bit data inside)
  std::vector<std::pair<size_t, size_t>> msgs;   // [begin, end)
  for (size_t i = 0; i < boot.size();) {
    size_t j = i + 1;
    while (j < boot.size() && boot[j] != 0xF7) ++j;
    msgs.emplace_back(i, std::min(j + 1, boot.size()));
    i = j + 1;
  }
  auto id = [&](size_t k) {   // the NRPN of a single (func 0B) or multi (func 06) message, else -1
    const uint8_t* p = boot.data() + msgs[k].first;
    const size_t n = msgs[k].second - msgs[k].first;
    return n >= 5 && (p[1] == 0x0B || p[1] == 0x06) ? p[3] * 128 + p[4] : -1;
  };
  auto value = [&](size_t k) { const uint8_t* p = boot.data() + msgs[k].first; return p[5] * 128 + p[6]; };
  size_t last = msgs.size();
  for (size_t k = 0; k < msgs.size(); ++k)
    if (id(k) == 16097) last = k;
  if (last == msgs.size()) return {};
  std::vector<uint8_t> out = encSingle(16097, std::max(0, std::min(16383, lamport)));
  bool closed = false;
  for (size_t k = last + 1; k < msgs.size(); ++k) {
    if (closed && id(k) >= 16000) continue;   // a boot-time global, not part of the rig
    out.insert(out.end(), boot.begin() + (long)msgs[k].first, boot.begin() + (long)msgs[k].second);
    if (id(k) == 16000 && msgs[k].second - msgs[k].first == 8 && value(k) == 0) closed = true;
  }
  return out;
}

}  // namespace kernamp
