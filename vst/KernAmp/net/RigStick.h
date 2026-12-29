// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Zamphenom and KernAmp contributors. GPLv3 or later (see LICENSE).
//
// RigStick: the rig folder as a Profiler USB stick, for Rig Manager on the same Mac (2026-12-29). Rig Manager on a computer talks to a
// device over USB only: it finds the network device (net/RmServer) and ignores it, and macOS lets a program make a virtual USB device only
// with an entitlement that Apple grants per developer (com.apple.developer.usb.host-controller-interface). What it does take is a volume with
// the folders "Shared", "OS Update" and "Backups": it lists the rigs and performances in Shared under "Removable Media", once, when the
// volume appears, and writes there what is dragged onto it.
// So: a small read-only disk image with those folders. Its Shared is a link to <dir>/Shared, a real folder with COPIES of the library:
// Rig Manager overwrites a file of the same name and deletes without asking, and that must never reach the user's own files. What it
// writes there is handed out by TakeNew. Our copies carry a fixed file time, so a new file is known as one after a restart too.
#pragma once

#include <chrono>
#include <string>

namespace kernamp {

class RigStick {
 public:
  explicit RigStick(std::string dir) : m_dir(std::move(dir)) {}   // a folder of ours, for the image and the copies
  void Plug(const std::string& library);   // fills Shared from the rig folder and mounts the image (in the background; the first time makes it, which takes longer)
  void Unplug();                           // ejects it, if this one plugged it in
  bool Mounted() const;                    // and Rig Manager has been told
  bool Mounting() const { return !done() && std::chrono::steady_clock::now() - m_plugged < std::chrono::seconds(60); }
  // The files put into Shared since the last call and not written to for 2 s, copied to a folder of their own ("" = none). The caller
  // imports them and deletes that folder.
  std::string TakeNew();
  static const char* const kName;   // the volume's name

 private:
  bool done() const;      // the last script is through
  std::string m_dir, m_script;
  bool m_in = false;
  std::chrono::steady_clock::time_point m_plugged{};
};

}  // namespace kernamp
