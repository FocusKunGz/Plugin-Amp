// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Zamphenom and KernAmp contributors. GPLv3 or later (see LICENSE).
//
// Kipr: read a user-supplied .kipr/.krig rig file and (a) turn it into the ARM->DSP boot stream the
// engine loads -- a C++ port of tools/kipr.py + tools/kipr2stream.py, byte-identical output -- and
// (b) expose what the ARM would show on the panel: rig/amp/cab names and the initial parameter values.
//
// File layout (see tools/kipr.py): 'KThd' header, 'KTrk' track, events `<varlen delta> f0 <varlen len>
// <payload> f7`; payload `00 20 33 <product> <device> <func> ...`:
//   func 2  parameter block  <slot> <id_hi> <id_lo> (<val_hi> <val_lo>)*
//   func 3  string           <slot> <id_hi> <id_lo> <text> 00
//   func 4  blob             00 00 <bank> 00 00 <len_hi> <len_lo> <data>
//   func 6  ARM parameters   <slot> <id: 5 x 7 bit> (<value: 5 x 7 bit>)*, ids from 16384 up; not sent to the DSP
//   func 8  as func 2, then the Morph values of the same parameters (a block in which at least one is morphed)
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace kernamp {

class FirmwareUi;

// Among a rig's values (PanelModel, WriteKipr), this + a parameter's number is that parameter's Morph value. -1 = not morphed.
constexpr int kMorphId = 1 << 20;

// Stack/Amp/Type, the amp model of a Liquid Profile (1, "Kemper Generic": it is none); Stack/Amp/Gain, its Generic Gain; AmpModelGain,
// the same as the knob of that amp has it: the DSP works out each of the two from the other when that is written.
constexpr int kAmpType = 1280, kGenericGain = 1284, kModelGain = 1300;

// The fixed effects of the MK 2, a RIG page each, and where their units begin: Arm (it is in the DSP's graph), Mute (1 = it sounds,
// despite the name), then its settings; the pitch of the Transpose is Patch/Transpose. The DSP starts with the Transpose on, the
// others off, and keeps them over a rig change, so BuildRigStream sends them with every rig (MK 2): what the file has, or off --
// but the Transpose on when an older file has a pitch. Until 2026-12-24 they were not sent, and rigs whose Transpose is switched
// off played a semitone flat (ten of the owner's).
constexpr int kFixedFx[] = {640, 645, 650, 655, 660, 665, 675, 680};   // Transpose, Noise Gate, Compressor, Pure Booster, Wah Wah, Vintage Chorus, Air Chorus, Double Tracker
constexpr int kTranspose = 516;
struct KiprRig;
std::vector<int> FixedFxUnit(int base, const KiprRig& rig);   // the unit of a rig whose file has none, as the device writes it

struct KiprRig {
  std::map<int, std::vector<int>> params;      // nrpn (block start) -> values
  // func 8 blocks: the morph targets of the block's parameters (same start, same length as its `params` entry). The
  // ARM interpolates between the two by the morph position and sends the result (RackEngine::applyMorph); the boot
  // stream carries the parameters only.
  std::map<int, std::vector<int>> morph;
  std::map<int, std::vector<uint8_t>> blobs;   // bank -> payload
  std::map<int, std::string> strings;          // string id -> text (ids per ProfMIDI <string id=>)

  // Value of a single parameter `nrpn` if some parameter block in the file covers it.
  bool value(int nrpn, int& out) const;
};

// Parses `bytes`. Returns false (with err) if it is not a .kipr container.
bool ParseKipr(const std::vector<uint8_t>& bytes, KiprRig& rig, std::string& err);

// What the device does with a rig, a preset or a performance slot of an older OS before it plays it (its ARM program's RigUpdate, read from
// profiler.bin): `bytes` as a rig of today's version, so that it plays, shows and is stored like there. A current one stays as it is.
void UpdateKipr(std::vector<uint8_t>& bytes, const FirmwareUi& fw);

// Builds the full boot stream exactly like `kipr2stream.py --profmidi <fw>/X/ProfMIDI.xml` (slim=false)
// or with --slim (slim=true). Needs the firmware's ProfMIDI unit table, hence FirmwareUi.
// `hwModel`: Global/DSPHardwareModel, the stream's first message -- 2 = Profiler MK1 Head/Rack, 4 = MK2
// Wah types 1..8 (Wah Wah ... Wah Flanger, Wah Rate Reducer; not the bipolar 9 / 10 / 12 = Ring Mod / Freq Shifter / Formant Shift,
// whose Manual is centred) get their Manual knob (unit offset 8) squeezed: the knob's full 0..10 sweep is the firmware's 0..3 (3 / 10
// of the range), because the DSP's pitch table runs past the useful wah range and the top of it sounds out of range, and from about
// 15800 up the whole sound disappears (2026-12-17, see AGENTS.md). Only the value sent to the DSP changes; the model / rig file
// keep the real 0..16383. Same rule in tools/kipr2stream.py and RackEngine::queueDsp.
inline bool IsSqueezedWahType(int type) { return type >= 1 && type <= 8; }
inline int WahManualToDsp(int v) { return (v * 3 + 5) / 10; }
// Pedal Range (unit offset 10): in Pedal mode with the pedal at the toe, Manual + Range past about 15500 (DSP units) kills the sound
// (white noise through Wah Wah, Manual 0: range 15000 -21 dB, 15800 -30, 16383 -53; Manual 4915: range 14000 -53). With Manual already
// capped at 4915 a range top of 10000 keeps the sum under 15000 for every combination (2026-12-17).
inline int WahRangeToDsp(int v) { return (int)(((long long)v * 10000 + 8191) / 16383); }

std::vector<uint8_t> BuildRigStream(const KiprRig& rig, const FirmwareUi& fw, bool slim = false, int hwModel = 2);

// A rig change on a RUNNING engine (2026-11-20), cut from a boot stream above: 16097 (lamport time) = `lamport`,
// then the boot stream's last patch frame (16000=1, payload, 16000=0) and the per-rig messages after it (singles
// below 16000, blob 0x41) -- not the boot-time globals (16004, 16133, 16080 TunerSelected, 16282 DirectOutputSource,
// 16003). The firmware crossfades to the new rig itself, as the real device does (research/rigswitch_probe.cpp).
// `lamport` must grow from load to load (the boot stream uses 129..131). Empty if `bootStream` has no patch frame.
std::vector<uint8_t> RigChangeStream(const std::vector<uint8_t>& bootStream, int lamport);

// True if `bytes` starts like a .kipr container (as opposed to a pre-converted .stream).
bool LooksLikeKipr(const std::vector<uint8_t>& bytes);

// Writes a rig file: `original` (a .kipr/.krig) with the given parameter values (nrpn -> 14-bit value,
// only parameters the file already carries are changed; units an older file lacks are added whole for the
// effect buttons and the fixed effects) and string tags (ProfMIDI string id -> text,
// e.g. the rig name) replaced. Every other byte -- header, event order, blobs, unknown events -- is
// kept as it was, so the result is the original rig with exactly those edits. `blobs` (bank -> payload, as
// the DSP sends them after profiling) replace the payload of blob events the file already carries.
// Morph values (kMorphId): a block becomes func 8 when something in it is morphed and func 2 when nothing is, as the
// device writes them. A parameter that is not morphed has its own value in both halves, so there an edit goes into both
// (before 2026-12-23 the Morph half kept the old one: a knob turned in such a block and stored came back morphed).
bool WriteKipr(const std::vector<uint8_t>& original, const std::map<int, int>& values,
               const std::map<int, std::string>& strings, std::vector<uint8_t>& out, std::string& err,
               const std::map<int, std::vector<uint8_t>>& blobs = {});

// Names and comments are 7-bit text in the Profiler's files. Anything else typed would be stored as "????" (it was until
// 2026-12-26): say so instead.
inline bool IsRigText(const std::string& s) {
  for (unsigned char c : s) if (c < 0x20 || c >= 0x7F) return false;
  return true;
}
inline constexpr const char* kRigTextOnly = "English letters, digits and signs only: Profiler files hold no others";

}  // namespace kernamp
