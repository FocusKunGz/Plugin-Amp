# UI test driver

The plugin has a built-in test driver, active only when environment variables are set:

- `KERNAMP_UITEST=<script>` -- `OnIdle` replays the script's steps into the front-panel control's own
  mouse handlers (`OnMouseDown/Drag/Up/Wheel`), so hit-testing, the panel model, the engine writes and
  the drawing all run as for a user. Output files are written next to the script.
- `KERNAMP_TESTINPUT=<wav>` -- the audio input is that mono 16/24-bit file, looped (a 1 s loop makes
  equal-length measurement windows comparable).

Script steps (coordinates in the 1400 x 392 panel design space; `#` starts a comment):

| step | effect |
|---|---|
| `click x y` | press + release (a module's key: on / off) |
| `down x y`, `up x y` | press / release alone: a module's key held down for 0.5 s opens its page |
| `drag x y dy [shift]` | press, move vertically by `dy` (knobs: up = more), release |
| `wheel x y d` | mouse wheel |
| `import <path>` | import an update file (kaos.bin), as the "Import kaos.bin..." button |
| `segments <dir>` | use `<dir>` as the DSP segment folder, as the "Segments..." button |
| `mode n` | turn the mode knob: 0 off, 1 tuner, 2 browser, 3 perform, 4 profiler |
| `pc n` | a MIDI Program Change with data byte n (0..127), handed over like one from the host |
| `settings` | open / close the Settings page |
| `set n label = choice` | a choice on section `n` of the Settings page (0 Audio, 1 Outputs, 2 MIDI), open or not; `dump` writes them all like this |
| `rmlink` | the "RM Link" button (Rig Manager network device on / off) |
| `live` | the "Live" button (Live mode on / off; `dump` writes `live <frames early> mismatches <n> load <x>`) |
| `dspinfo` | open / close the DSP info page (clicks go to it while it is open) |
| `rigmgr` | open / close the rig manager (clicks, wheel and keys go to it while it is open) |
| `key up\|down\|esc` | key press (rig manager: previous / next rig, close) |
| `wait ms` | pause |
| `waitready` | hold until the engine is ready (60 s max) |
| `dump name` | write `name.txt`: LCD text, LEDs, knob values, engine status, output RMS since the previous dump, NRPNs delivered |
| `snap name` | write `snap` (= name) and hold 1.5 s; `run.sh` takes a window screenshot `shots_name.png` |

`run.sh <app-binary> <script> <input.wav>` runs a script against the standalone app on macOS.
`panel_walkthrough.txt` walks EQ, reverb on/off, noise gate, master volume, amplifier paging and a
rig step. No firmware, rig or audio ships here: point the app's config at your own data first.

`exchange_test.py <KernAmp.app>` checks Rig Manager > Rig Exchange (the web view: downloads, typing, closing) on macOS with a
page and rigs of its own; the macOS build runs it.

`midi_test.py <KernAmp.app>` checks that the app hears a MIDI device that is plugged in after the start, or again (macOS, with a
virtual one); the macOS build runs it.

The engine-level counterpart without any UI is `rack_e2e` (tests/rack_e2e.cpp).

`outputs_test.py <KernAmp.app>` checks that the app opens every output of an audio interface and takes over the outputs that
Preferences had been set to before the Settings page had them (macOS, with the virtual device BlackHole 16ch); the macOS build runs it.

`hotplug_test.py <KernAmp.app>` checks the audio interface that is unplugged, plugged in again, or plugged in after the start, and
another one chosen on the Settings page (macOS, with a device made of BlackHole 16ch); the macOS build runs it.

`stick_test.py <KernAmp.app>` checks the volume that RM Link makes for Rig Manager on the same Mac (made-up rigs; without Rig Manager
itself); the macOS build runs it.
