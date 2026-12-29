#!/usr/bin/env bash
# Bootstrap the VST prototype's external dependencies.
#
# iPlug2 and the Steinberg VST3 SDK are NOT vendored in this repo (they are gitignored).
# This script fetches them at PINNED versions so a clean checkout builds reproducibly.
#
# Recorded toolchain (the environment this was validated on, 2026-08-14):
#   - Windows x64, Visual Studio 2026 Community
#   - MSVC toolset 14.51.36231 (cl 19.51)
#   - CMake 4.3.1 (bundled with VS: Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin)
#   - CMake generator: "Visual Studio 18 2026", -A x64
#
# Pinned dependency versions:
readonly IPLUG2_COMMIT="5c2df9dce3f5258acfeff3846a6a9563f382212c"   # 2026-08-01
readonly IPLUG2_REPO="https://github.com/iPlug2/iPlug2.git"
readonly VST3_SDK_REPO="https://github.com/steinbergmedia/vst3sdk.git"
readonly VST3_SDK_TAG="v3.8.1_build_84"                             # commit 3cdf9ca5

set -euo pipefail

# Paths derived from this script's location (project is relocatable).
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
IPLUG2_DIR="$HERE/iPlug2"
SDK_DIR="$IPLUG2_DIR/Dependencies/IPlug/VST3_SDK"

echo "== iPlug2 =="
if [ ! -d "$IPLUG2_DIR/.git" ]; then
  echo "Cloning iPlug2 -> $IPLUG2_DIR"
  git clone "$IPLUG2_REPO" "$IPLUG2_DIR"
  git -C "$IPLUG2_DIR" checkout "$IPLUG2_COMMIT"
else
  have="$(git -C "$IPLUG2_DIR" rev-parse HEAD)"
  echo "iPlug2 present at $have (pinned: $IPLUG2_COMMIT)"
fi

echo "== iPlug2 patches (vst/patches/iplug2-*.patch) =="
# Local fixes to the pinned iPlug2, applied once (a patch that already applies in reverse is in place).
#   iplug2-app-input-channels.patch (2026-11-20): the standalone app opened every input device with 2 channels; on a
#   mono input (a MacBook's built-in microphone, one-input interfaces) RtAudio refused the stream, silently -- no audio,
#   and the plug-in sat at "loading engine..." forever.
#   iplug2-app-vector-chunks.patch (2026-12-13): the standalone app processed fixed 64-frame vectors with a counter that ran on across
#   audio callbacks, so a device buffer that is not a multiple of 64 (32, 96, 192, ...) made a vector read and write past the end of
#   the (non-interleaved) device buffer: torn output, heard as jitter. Now each callback is cut into chunks of at most 64 frames
#   that end exactly at the callback's end. The patch also makes IPlugAPP::AppProcess honour its nFrames (it processed
#   GetBlockSize() = 64 frames whatever it was given, so a shorter chunk still overran the buffer; first version of this patch missed that).
#   iplug2-app-keep-device.patch (2026-12-13): the standalone app replaced a saved audio device that was not found at start (interface
#   not connected yet) by the system default and overwrote settings.ini with it -- sound out of the built-in speakers, and the
#   choice lost. Now a saved device that is missing keeps the setting and leaves audio off (with a message).
#   iplug2-app-keep-midi.patch (2026-12-25): the same for the MIDI devices: one that was not connected at start was replaced by "off" in
#   settings.ini. Now the choice stays and the device is opened when it is (back) there, and Preferences lists what is connected now.
#   iplug2-app-twin-devices.patch (2026-12-25): a saved audio device is looked up by name; of two devices with one name (a headset: one
#   with the inputs, one with the outputs) the first one was taken for both, and the app had no sound from the second start on.
#   iplug2-app-unsupported-rate.patch (2026-12-27): the standalone app starts at 44.1 kHz; a device that only has 48 kHz could not be opened
#   and there was no sound (and no message) until another rate was chosen in Preferences. Now such a device is opened at its own rate, one
#   that the input device has too.
#   iplug2-app-device-name.patch (2026-12-17): the real reason the standalone app never remembered the audio interface on macOS: CoreAudio
#   names are "Manufacturer: Device" and GetAudioDeviceName returned " Device" (leading blank); settings.ini is written with the blank but SWELL's
#   GetPrivateProfileString trims it on read, so the saved name never matched a device again. The name is now returned without the blank.
#   iplug2-app-select-channels.patch (2026-12-17): Preferences stored the chosen input / output channel pair (in1 / out1) but InitAudio always
#   opened the stream at firstChannel 0, so an interface with more than 2 inputs / outputs could only use 1-2. Now the stream starts at the chosen
#   channel. Also saves settings.ini as soon as the stream is running, not only when Preferences is closed with OK.
#   iplug2-app-wide-output.patch (2026-12-27, inputs 2026-12-28): the standalone app opened two inputs and two outputs of an audio interface.
#   Now all it has from the chosen pair on (at most the plug-in's 16; a device that refuses that gets the pair alone), and
#   KernAmpAppInputs / KernAmpAppOutputs tell the plug-in how many.
#   iplug2-audio-hotplug.patch (2026-12-28): the standalone app looked for audio devices once, at the start: an interface plugged in later was
#   not in Preferences, and the chosen one, unplugged and plugged in again, stayed silent until a restart. Now Preferences lists what is
#   connected, and the chosen devices are opened as soon as they are (back) there. Another device is never taken by itself. Also: a device
#   that goes away while its stream is closed no longer hangs the app.
#   iplug2-audio-settings-page.patch (2026-12-28, after the one above): on the Mac the devices are on the plug-in's own Settings page
#   (KernAmp/AppPrefs.cpp reads and changes them in the app's host); Preferences... (Cmd+,) opens that page, and a missing device is
#   named in the window instead of in a message box.
#   iplug2-rtaudio-two-devices.patch (2026-12-28), RtAudio on the Mac: a channel pair in the second or a later stream of a device (outputs
#   3-4 of an aggregate device made of the Mac's speakers and an interface) was written with the channel count of the first stream: the
#   sound was torn, like a bitcrusher. With the input and the output on two devices, each calls in a thread of its own and the one input
#   block was overwritten while it was read; now a few of them wait in line. Device names are UTF-8 (the Mac's in Thai; "X's AirPods"),
#   and an aggregate device that was changed is looked at again.
#   iplug2-au-bypass.patch (2026-12-26): the Audio Unit's bypass switch deactivated the plug-in: the emulated DSP was torn down and bypass off meant
#   1.5 s of silence. Also a preset name of more than 63 bytes in the state a host hands back was written past its buffer.
#   iplug2-midi-out.patch (2026-12-24): the standalone app and the Audio Unit sent every MIDI message with three bytes; a Program
#   Change has two, and the third was read as another Program Change (running status), to program 1. And in a VST3 host that takes
#   no MIDI from the plug-in, the messages were kept forever.
#   iplug2-nanovg-mtl-mipmap-nowait.patch (2026-11-20): NanoVG's Metal backend waited for the GPU after generating the
#   mipmaps of every new texture (~2.3 ms on the UI thread); the panel re-creates its LCD texture on most frames while a
#   long rig name scrolls. One command queue runs its buffers in order, so later draws see the mipmaps anyway.
#   iplug2-ttc-fonts.patch (2026-12-28): a system font in a .ttc file (Thonburi, for Thai names on the Mac) could not be loaded: the tables
#   of a face were looked up from the face, not from the start of the file.
#   iplug2-vst3-program-change.patch (2026-12-13): iPlug2's VST3 wrapper has no Program Change in its IMidiMapping, so
#   REAPER (which delivers PCs to a VST3 only that way) never reached ProcessMidiMsg. Adds a "Program Change" parameter
#   (controller 130, program / 127), maps every MIDI channel to it, and reads kLegacyMIDICCOutEvent as MIDI too.
#   2026-12-26: every point of a controller, in the order played (it took the last one per block), and value / 127 rounded (from a host that
#   computes it in single precision half of the values arrived one too low, 1 as 0).
#   iplug2-webview-site.patch (2026-12-22): iPlug2's macOS web view is made for a plug-in's own HTML UI; for a web site (Rig Exchange)
#   it cancelled every key outside <input type=text> (no typing into a password field), gave Cmd+C / V / X / A to the host's menu
#   (the standalone app has no Edit menu), took a download only by its MIME type, and lost the path of one of two downloads at a
#   time. Now keys stay in the page, those four edit it, a file is, as in a browser, what the view cannot show or the site sends
#   as an attachment, and every download keeps its own path.
for p in "$HERE"/patches/iplug2-*.patch; do
  [ -e "$p" ] || continue
  if git -C "$IPLUG2_DIR" apply --reverse --check "$p" 2>/dev/null; then
    echo "already applied: $(basename "$p")"
  else
    git -C "$IPLUG2_DIR" apply "$p"
    echo "applied: $(basename "$p")"
  fi
done

echo "== VST3 SDK =="
# iPlug2's Scripts/cmake/VST3.cmake expects the SDK unpacked at:
#   Dependencies/IPlug/VST3_SDK/{base,pluginterfaces,public.sdk}/...
# A fresh iPlug2 checkout ships only a README stub there. NOTE: VST3.cmake only checks that
# the DIRECTORY exists (not its contents), so an empty stub silently disables VST3 — we must
# ensure the sources are actually present (validated below).
if [ ! -f "$SDK_DIR/base/source/fstring.cpp" ]; then
  echo "Fetching Steinberg VST3 SDK ($VST3_SDK_TAG) -> $SDK_DIR"
  tmp="$SDK_DIR.clone"
  rm -rf "$tmp"
  git clone --recursive --depth 1 --branch "$VST3_SDK_TAG" "$VST3_SDK_REPO" "$tmp"
  rm -rf "$SDK_DIR"
  mv "$tmp" "$SDK_DIR"
else
  echo "VST3 SDK already present at $SDK_DIR"
fi

echo "== Validating the source files VST3.cmake references =="
missing=0
for f in \
  base/source/baseiids.cpp base/source/fdebug.cpp base/source/fobject.cpp \
  base/source/fstring.cpp base/source/updatehandler.cpp base/thread/source/flock.cpp \
  pluginterfaces/base/funknown.cpp pluginterfaces/base/ustring.cpp pluginterfaces/base/coreiids.cpp \
  public.sdk/source/common/pluginview.cpp public.sdk/source/common/commoniids.cpp \
  public.sdk/source/vst/vstbus.cpp public.sdk/source/vst/vstcomponent.cpp \
  public.sdk/source/vst/vstcomponentbase.cpp public.sdk/source/vst/vstinitiids.cpp \
  public.sdk/source/vst/vstparameters.cpp public.sdk/source/vst/vstsinglecomponenteffect.cpp \
  public.sdk/source/main/pluginfactory.cpp public.sdk/source/main/dllmain.cpp ; do
  if [ ! -f "$SDK_DIR/$f" ]; then echo "  MISSING: $f"; missing=$((missing+1)); fi
done
if [ "$missing" -ne 0 ]; then
  echo "ERROR: $missing SDK source file(s) missing — SDK/iPlug2 version mismatch." >&2
  exit 1
fi

echo "OK — dependencies ready. Build the plugin with CMake + the 'Visual Studio 18 2026' generator."
