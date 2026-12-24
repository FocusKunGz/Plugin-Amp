// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Zamphenom and KernAmp contributors. GPLv3 or later (see LICENSE).
//
// PerfBank: the device's 125 performance positions, the way the Profiler keeps them and Rig Manager
// syncs them (research/rm_net/PROTOCOL.md 4.2, 2026-11-19):
//   - a performance has an id 1..125 (the id never changes when performances are moved), a "meta" track
//     (performance name = extended string 16384, slot names 16385..16389, date 16406, author 16408, plus
//     the performance's own settings) and five slot tracks (rig event streams, empty = empty slot);
//   - the "map" lists the 125 ids in display order (position 1 first);
//   - slot k (0..4) of performance p has the track id (p - 1) * 5 + k + 1 -- the numbering of the update's
//     F/factory.db (perfslots: perf 1 slot 0 = track 1, perf 2 slot 0 = track 6, checked 2026-11-19), which
//     is the device's own backup format.
// Sources, read on every Load() (cheap, a few hundred KB):
//   1. the factory performances: <fwDir>/F/factory.db (BYOF, read only -- MiniSqlite cannot write);
//   2. the overlay in the rig folder, written when Rig Manager stores performances (never into factory.db):
//        <rigFolder>/Performances/<id 001..125>.kipf  a whole performance, the .kipf layout the plugin
//                                                     already reads (KThd + 6 KTrk: meta, slots 1..5)
//        <rigFolder>/Performances/order.txt           the map: 125 ids in display order
//      An overlay file replaces that performance completely.
// Thread-safety: none; each user (the plugin's UI-thread PerformanceLibrary, the network thread's
// RmFolderBackend) owns its own PerfBank.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace kernamp {

class PerfBank {
 public:
  static constexpr int kCount = 125, kSlots = 5;
  struct Perf {
    std::vector<uint8_t> meta;                     // events (no file header); empty = no data
    std::array<std::vector<uint8_t>, kSlots> slots;
    bool overlay = false;                          // from <rigFolder>/Performances
  };

  // Reads factory.db (if any) and the overlay. False only if neither source exists (no bank).
  bool Load(const std::string& fwDir, const std::string& rigFolder);
  bool Available() const { return m_available; }
  const Perf& Get(int id) const;                   // 1..125 (others: an empty performance)
  const std::vector<int>& Order() const { return m_order; }   // 125 ids, display order
  // A cheap stamp of the overlay folder (file count + newest mtime): changes when RM wrote something.
  static std::string OverlayStamp(const std::string& rigFolder);

  static int TrackId(int perf, int slot) { return (perf - 1) * kSlots + slot + 1; }
  static bool FromTrackId(int trackId, int& perf, int& slot);

  // ---- writes into the overlay (never into factory.db). The bank must have been loaded for this folder.
  // Edit (SetMeta / SetSlot are edits too) re-reads that performance's overlay file first and changes only its part,
  // under a process-wide lock, so two PerfBanks over the same folder (UI thread, network thread) do not erase each
  // other's stores.
  bool Edit(int id, const std::function<void(Perf&)>& change, std::string& err);
  bool SetMeta(int id, const std::vector<uint8_t>& meta, std::string& err);
  bool SetSlot(int trackId, const std::vector<uint8_t>& track, std::string& err);
  bool SetOrder(const std::vector<int>& ids, std::string& err);   // must be a permutation of 1..125
  bool SetPerf(int id, const Perf& p, std::string& err);          // the whole performance at once
  static bool Unused(const Perf& p);                 // no rig in any slot, no name of its own: an "Empty" position
  // Easy import (2026-12-13): a .kipf / .kperformance under any name goes into the first unused position
  // (as <id>.kipf in the overlay). `id` = the position it took. The source file is not touched.
  bool ImportFile(const std::string& path, int& id, std::string& err);

  // .kipf container: KThd (format 1, 6 tracks, division 0x01e0) + meta + 5 slot tracks
  static std::vector<uint8_t> KipfFile(const Perf& p);
  static bool ParseKipf(const std::vector<uint8_t>& file, Perf& p);
  // extended string (function 07, id 16384 + n) of a meta track, e.g. 16384 = name
  static std::string MetaString(const std::vector<uint8_t>& meta, int id);
  // the same string set to text (replaced in place, or appended when the meta track has none): a slot's name is 16385 + slot
  static std::vector<uint8_t> SetMetaString(const std::vector<uint8_t>& meta, int id, const std::string& text);
  // an extended parameter (function 06) of a meta track, to read or change in place: its value bytes, 5 x 7 bit per value;
  // nullptr if the track has no such event with at least `n` values. 16384 = the five slots on / off, 16448 + 32 * slot = a
  // slot's 16 values for external MIDI devices
  static uint8_t* MetaValues(std::vector<uint8_t>& meta, int id, size_t n);
  // One value of those, by its own number (the firmware's Performance/...): 16384.. a slot is on, 16416 the performance has a tempo
  // for all its slots, 16417 that tempo (1/64 bpm), 16432 key, 16433 tonality, 16448 + 32 * slot + 4 * m the slot's MIDI message m:
  // target (1 = device A, 2 = B), mode (1 = program change), number, value. Reading one the track does not have gives 0, setting it adds it.
  static int MetaValue(const std::vector<uint8_t>& meta, int id);
  static void SetMetaValue(std::vector<uint8_t>& meta, int id, int value);
  // The slots' switches: one that is off is not loaded by a pedal, slot 1 is always on (manual 14.2 p. 327). Until 2026-12-23
  // a rig stored into a slot here did not switch it on, so with slots 2-5 all off those that hold a rig count as on.
  static std::array<bool, kSlots> SlotsOn(const Perf& p);
  static void SetSlotsOn(Perf& p, const std::array<bool, kSlots>& on);

 private:
  bool writePerf(int id, std::string& err);
  void importLoose(const std::string& rigFolder);   // files in <rigFolder>/Performances not named <id>.kipf
  void refreshPerf(int id);   // the overlay file's version of that performance, if there is one
  std::string m_folder;
  bool m_available = false;
  std::array<Perf, kCount> m_perfs;
  std::vector<int> m_order;
};

}  // namespace kernamp
