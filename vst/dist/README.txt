KernAmp @VERSION@
=================

KernAmp runs a Kemper Profiler's own DSP firmware on your computer, as a VST3 plug-in (and, on macOS, also
as an Audio Unit for Logic Pro and as a standalone app). It emulates the Profiler's DSP56720 chip instruction by instruction, so the sound comes
from the firmware's own code, not from a model.

Source code, documentation and issues: https://github.com/HYP0x08/KernAmp
This build: commit @COMMIT@

KernAmp is an independent project. It is not affiliated with or endorsed by Kemper.


You need your own firmware
--------------------------

This package contains no Kemper firmware, DSP program, rigs or audio, and KernAmp downloads none by itself. You
need the update file (kaos.bin) of Profiler OS 14.2.1, 14.2.2 or 14.2.4, from an official Profiler OS update package.
Other OS versions are not expected to work.

The first time you open KernAmp, click "Import kaos.bin..." and choose that file. KernAmp unpacks it into its
settings folder, takes the DSP program and the panel resources from it and exports the factory rigs. After a
few seconds the status line reads "ready". You can also load your own .kipr / .krig rigs.

Settings and imported data are kept here, and every instance shares them:
  macOS:   ~/Library/Application Support/KernAmp/
  Windows: %APPDATA%\KernAmp\


Installing on macOS (macOS 10.15 or newer; Apple silicon and Intel)
-------------------------------------------------------------------

1. For Logic Pro (and other Audio Unit hosts, such as GarageBand or MainStage): copy KernAmp.component to
   ~/Library/Audio/Plug-Ins/Components/ (or to /Library/Audio/Plug-Ins/Components/ for all users).
   For VST3 hosts: copy KernAmp.vst3 to ~/Library/Audio/Plug-Ins/VST3/
   (or to /Library/Audio/Plug-Ins/VST3/ for all users).
2. Copy KernAmp.app to your Applications folder if you want the standalone app.
3. The builds are not signed with an Apple Developer ID and not notarized. macOS blocks files like these when
   they come from a download. To allow them, run this in Terminal (adjust the paths to where you put them):

     xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/Components/KernAmp.component
     xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/KernAmp.vst3
     xattr -dr com.apple.quarantine /Applications/KernAmp.app

4. Restart your DAW, or let it rescan its plug-ins. In Logic Pro, open Settings > Plug-in Manager and press
   "Reset & Rescan Selection" if KernAmp is not listed. It is a MIDI-controlled effect (listed under "AU MIDI-controlled Effects").
   If Logic shows it as "failed validation", run this in Terminal and send the output with your issue:

     auval -v aumf KAmp Kern

   The Audio Unit is a MIDI-controlled effect (type aumf), so Logic Pro can send it MIDI: Program Change and the MIDI
   CC / NRPN control. Logic needs a MIDI source routed to it (a MIDI or software instrument track). Projects that
   used an older KernAmp Audio Unit (type aufx) have to insert it again: Logic treats the MIDI-controlled version as
   a different plug-in.

The standalone app's audio devices, sample rate and buffer size are under Settings > Audio, its MIDI devices under
Settings > MIDI. An interface that is plugged in later appears there, and the chosen one plays again when it is
plugged in again; no restart is needed.


Installing on Windows (64-bit)
------------------------------

1. Copy the KernAmp.vst3 folder to C:\Program Files\Common Files\VST3\
2. Restart your DAW, or let it rescan its plug-ins.

The DLL is not code-signed.


Good to know
------------

- Each instance runs a full emulation of the DSP. One instance uses about 15% of one core of an Apple M4. The
  DSP Info page shows the live load.
- The firmware adds 4.4 ms of latency (2.9 ms with Live mode on). At sample rates other than 44.1 kHz the
  resampler adds about 2.3 ms. This latency is not reported to the host.
- Rig Manager > Rig Exchange shows Kemper's Rig Exchange page inside KernAmp (macOS 11.3 or newer; on Windows
  it opens your browser). Sign in there with your own Kemper account; a rig you download goes into your rig
  folder and plays. The standalone app and each DAW keep a sign-in of their own.
- Rig Manager: to put a rig into a performance, drag it from the list onto one of the five slots at the right,
  or right-click it and choose Store in Performance. The button of that name at the bottom stores the rig that
  is playing, with the changes you made to it.
- RM Link (bottom bar, off when KernAmp starts) is for Kemper's own Rig Manager. On the same Mac it shows your rig
  folder as a USB stick: Removable Media, KernAmp Rigs. Drag rigs and performances from and to it; what you put
  there is added to your rig folder, and your own files are never changed. Rigs you store later show up when you
  turn RM Link off and on. Rig Manager on an iPad or phone finds KernAmp over the Wi-Fi network instead.
- The front panel works like the device's: click a module's key to switch it on or off, hold it for half a
  second to open its page. BROWSE and TYPE open lists: rigs, or the effects with the presets that came with the
  firmware. LOCK, then a module's key, keeps that module the same in every rig; INPUT is locked from the start
  in BROWSER mode. With KernAmp in a project, the locks, the settings and changes you have not stored are saved
  with it. UNDO goes back over every change made to the rig since it was loaded.
- Rig Manager: right-click a block of the signal chain for other effects and their presets (amplifiers, cabinets
  and the output have presets too).
- The guitar goes into input 1. Input 2 is the device's Return and Alternative Input; it is only heard where the
  rig or the INPUT and OUTPUT pages use it. Settings > Outputs chooses which of the device's outputs
  you hear (Main Out unless you change it).
- Standalone app with an audio interface that has more than two outputs: Settings > Outputs lists its pairs, and
  each can play Main Out, Monitor Out, Direct Out / Send, Headphones or nothing (Off) - for example Main on 1-2
  for the PA and Monitor on 3-4. Each of them has its own volume and EQ on the OUTPUT pages.
- Profiling (mode knob on PROFILER): output 2 goes to your amplifier, its microphone comes back on input 2. The
  standalone app can use other channels of the interface for them: Settings > Audio, Send output and Return input.
  STORE makes a new rig and asks for its name and those of the amplifier and the cabinet.
- The keys I-IIII in the bottom bar (MIDI CC 75-78) switch what the rig has assigned to them, or modules A-D if
  it has nothing. Right-click a key to choose something else, then STORE the rig to keep it.
- KernAmp is a working prototype. It has not been compared systematically with a real Profiler. Classic
  Profiling and the Rig Manager link are experimental. Creating profiles with Profiling 2.0 is not supported,
  but rigs made with it play.


License
-------

KernAmp is free software under the GNU General Public License, version 3 or later (LICENSE.txt). The source
code of this build is the commit named above. KernAmp is a fork of Zamphenom by Andre Zaiats and uses the
dsp56300 emulator, iPlug2 and the Steinberg VST3 SDK. VST is a trademark of Steinberg Media Technologies GmbH.
