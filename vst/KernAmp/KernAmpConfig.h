// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Andre Zaiats (Zamphenom)
// Copyright (C) 2026 KernAmp contributors (modifications)
//
// This program is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 3 of the License, or (at your option) any later
// version.
//
// This program is distributed in the hope that it will be useful, but WITHOUT
// ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
// FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along with
// this program. If not, see <https://www.gnu.org/licenses/>.

// Minimal, dependency-free persistence for the two paths this plugin needs from the user
// (BYOF/BYOR): where to find the DSP segments, the unpacked firmware resources and which rig to
// load. NOT a general JSON library -- reads/writes exactly the known string keys this file uses. If you need
// more fields later, extend this parser deliberately rather than reaching for a JSON dependency
// for what is still a two-field config.
#pragma once
#include <string>

namespace kernamp {

struct Config {
    std::string segDir;      // directory of seg##_<space>_<addr>_<count>w.p24 files
    std::string rigStream;   // rig: a .kipr/.krig file (converted on load, needs fwDir) or a .stream
    std::string model = "MK2";   // Profiler generation the ARM side behaves like: "MK1" / "MK2"
    std::string fwDir;       // the folder kaos_unpack.py wrote from YOUR update file (holds X/):
                             // panel pages, parameter numbering, effect types and LED colours
    std::string uiScale = "auto";   // window size: "auto" (1.3x, shrunk to fit the screen) or a factor ("0.8")
    // SYSTEM > pedal links (a device setting, all instances): 4 digits, WahPedal>Volume, WahPedal>Pitch, MorphPedal>Wah,
    // MorphPedal>Pitch (1 = on); empty = the firmware's defaults (0011). RackEngine::SetPedalLinks
    std::string pedalLinks;
    // Settings page (2026-12-13), all instances. midiChannel: "0" = omni (all channels, the device's default), "1".."16" = only
    // that channel. inputChannel: which input is the guitar, "1" / "2"; returnInput, sendOutput: the Return and, in PROFILER mode, the
    // Send. Up to "16", of the audio interface: the standalone app (in a plug-in the other input is the Return, output 2 the Send).
    std::string midiChannel = "0";
    std::string inputChannel = "1", returnInput = "2", sendOutput = "2";
    // "1" = the MIDI pedal's switches latch (127 on one press, 0 on the next): the value is on / off for morph and the
    // effect buttons I-IIII, each message is a press for the slots (RackEngine::SetLatchPedal)
    std::string latchPedal = "0";
    std::string tapTuner = "0";      // MIDI TAP (CC 30) held for so many seconds opens the tuner; "0" = off (KernAmp::HandleTap)
    std::string owner, deviceName;   // SYSTEM > Edit Owner, all instances (RackEngine::SetNames)
};

// Where the config file lives, per platform:
//   Windows: %APPDATA%\KernAmp\config.json
//   macOS:   ~/Library/Application Support/KernAmp/config.json
//   Linux:   $XDG_CONFIG_HOME/kernamp/config.json (or ~/.config/kernamp/config.json)
std::string GetConfigPath();

// The same file under the project's former name (Zamphenom), read by LoadConfig when GetConfigPath() has none yet.
std::string GetLegacyConfigPath();

// Reads whatever keys are present into cfg (leaving fields not found in the file untouched), from GetConfigPath()
// or, if that does not exist, GetLegacyConfigPath().
// Returns false if neither file exists or can be opened -- not an error for a first run.
bool LoadConfig(Config& cfg);

// Writes cfg as a small JSON object, creating parent directories as needed.
// Returns false on any I/O failure.
bool SaveConfig(const Config& cfg);

} // namespace kernamp
