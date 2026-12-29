// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Zamphenom and KernAmp contributors. GPLv3 or later (see LICENSE).
//
// RackControls: the rack panel's physical controls and the interface the drawing control talks to.
// No iPlug2 dependency, so the plugin, RackEngine and the headless tests share it.
#pragma once

#include "PanelModel.h"

#include <algorithm>
#include <chrono>

namespace kernamp {

enum class RackKnob : int {
  NoiseGate, MasterVolume, Type, Browse, Gain, Volume, DelayFeedback, DelayMix, ReverbTime, ReverbMix,
  Soft1, Soft2, Soft3, Soft4, Count
};

enum class RackButton : int {
  Input, StompA, StompB, StompC, StompD, Stomps, Amp, Eq, Cab, Stack, X, Mod, Delay, Reverb, Effects, Output,
  Soft1, Soft2, Soft3, Soft4, System, Rig, Quick, Store, Undo, Redo, Exit, OnOff, Lock, Copy, Paste,
  PageLeft, PageRight, Tap, RigUp, RigDown, RigLeft, RigRight, Count
};

// The module a key belongs to, Count for the keys without one.
inline Module ModuleOfButton(RackButton b) {
  switch (b) {
    case RackButton::Input: return Module::Input;
    case RackButton::StompA: return Module::StompA;
    case RackButton::StompB: return Module::StompB;
    case RackButton::StompC: return Module::StompC;
    case RackButton::StompD: return Module::StompD;
    case RackButton::Amp: return Module::Amp;
    case RackButton::Eq: return Module::Eq;
    case RackButton::Cab: return Module::Cab;
    case RackButton::X: return Module::X;
    case RackButton::Mod: return Module::Mod;
    case RackButton::Delay: return Module::Delay;
    case RackButton::Reverb: return Module::Reverb;
    case RackButton::Output: return Module::Output;
    case RackButton::Rig: return Module::Rig;
    case RackButton::System: return Module::System;
    default: return Module::Count;
  }
}

// Whole steps out of wheel events, the first at once: a trackpad sends fractions of a line, many a second, and 0 when it is
// touched or the fingers move sideways.
struct WheelSteps {
  int take(float d) {
    if (d == 0) return 0;
    const auto now = std::chrono::steady_clock::now();
    const bool first = now - at > std::chrono::milliseconds(200) || left * d < 0;
    at = now;
    left = first ? (d > 0 ? std::max(1.f, d) : std::min(-1.f, d)) : left + d;
    const int n = (int)left;
    left -= (float)n;
    return n;
  }
  float left = 0;
  std::chrono::steady_clock::time_point at{};
};

// What the panel needs from the plugin. UI thread only.
class RackHost {
 public:
  virtual ~RackHost() = default;
  virtual const PanelState& Panel() const = 0;
  virtual double KnobValue(RackKnob k) const = 0;          // 0..1 (endless knobs: ignored)
  virtual void KnobMoved(RackKnob k, double delta) = 0;    // delta in full-scale units
  virtual void KnobReset(RackKnob k) = 0;                   // double-click: back to the rig's value (RackEngine::ResetKnob)
  virtual void ButtonPressed(RackButton b) = 0;
  virtual void ButtonReleased(RackButton) {}                // held for a moment, a key does something else
  // Asked after each of the two: the key wants a name typed (STORE ...). The panel opens a text field with `text` over the
  // display and hands back what was entered.
  virtual bool TextWanted(std::string& /*text*/) { return false; }
  virtual void TextEntered(const std::string&) {}
  // Key backlight, 0 (dark) .. 1 (lit). On the device a key is lit when its function is available in
  // the current state; TAP flashes on the beat.
  virtual float ButtonLight(RackButton b) const = 0;
  virtual int Mode() const = 0;                            // 0 off,1 tuner,2 browser,3 perform,4 profiler
  virtual void SetMode(int mode) = 0;
  virtual std::string RigName() const { return std::string(); }          // the loaded rig's name (double-click on the LCD renames it)
  virtual bool RenameRig(const std::string&) { return false; }
  virtual std::string PerformanceName() const { return std::string(); }   // PERFORM mode: the selected performance
  virtual bool RenamePerformance(const std::string&) { return false; }
};

}  // namespace kernamp
