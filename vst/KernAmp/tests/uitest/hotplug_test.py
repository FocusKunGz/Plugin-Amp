#!/usr/bin/env python3
"""The audio interface of the standalone app (macOS): unplugged, plugged in again, plugged in only after the start, and another one
chosen on the Settings page.

  hotplug_test.py <KernAmp.app>

No firmware or hardware needed: the interface is an aggregate device that a small Swift program makes of BlackHole 16ch
(brew install --cask blackhole-16ch) and takes away again. BlackHole itself stays connected: the app must not switch to it.
What plays is asked of macOS: without firmware the app has no engine, and its own count of frames stays 0.
"""
import os, re, shutil, subprocess, sys, tempfile, time

INTERFACE = """
import CoreAudio
import Foundation
func address(_ what: AudioObjectPropertySelector) -> AudioObjectPropertyAddress {
  return AudioObjectPropertyAddress(mSelector: what, mScope: kAudioObjectPropertyScopeGlobal, mElement: 0)
}
func text(_ id: AudioObjectID, _ what: AudioObjectPropertySelector) -> String {
  var a = address(what), size = UInt32(MemoryLayout<CFString?>.size), value: Unmanaged<CFString>? = nil
  return AudioObjectGetPropertyData(id, &a, 0, nil, &size, &value) == 0 ? value!.takeRetainedValue() as String : ""
}
func devices() -> [AudioObjectID] {
  var a = address(kAudioHardwarePropertyDevices), size = UInt32(0)
  AudioObjectGetPropertyDataSize(AudioObjectID(kAudioObjectSystemObject), &a, 0, nil, &size)
  var ids = [AudioObjectID](repeating: 0, count: Int(size) / MemoryLayout<AudioObjectID>.size)
  AudioObjectGetPropertyData(AudioObjectID(kAudioObjectSystemObject), &a, 0, nil, &size, &ids)
  return ids
}
func runs(_ id: AudioObjectID) -> Bool {
  var a = address(kAudioDevicePropertyDeviceIsRunningSomewhere), size = UInt32(4), on = UInt32(0)
  return AudioObjectGetPropertyData(id, &a, 0, nil, &size, &on) == 0 && on != 0
}
var device = AudioObjectID(0)
while let line = readLine() {
  if line == "running" {
    print(devices().filter(runs).map { text($0, kAudioObjectPropertyName) }.joined(separator: ", "))
  } else if line == "plug" {
    let of = devices().first { text($0, kAudioObjectPropertyName).hasPrefix("BlackHole") } ?? 0
    let what: [String: Any] = [kAudioAggregateDeviceUIDKey: "kernamp-test-interface", kAudioAggregateDeviceNameKey: "Test Interface",
                               kAudioAggregateDeviceSubDeviceListKey: [[kAudioSubDeviceUIDKey: text(of, kAudioDevicePropertyDeviceUID)]]]
    print(line, AudioHardwareCreateAggregateDevice(what as CFDictionary, &device), devices().map { text($0, kAudioObjectPropertyName) })
  } else {
    print(line, AudioHardwareDestroyAggregateDevice(device), devices().map { text($0, kAudioObjectPropertyName) })
  }
  fflush(stdout)
}
"""
tmp = tempfile.mkdtemp(prefix="hotplug_test_")
config = tmp + "/home/Library/Application Support/KernAmp"
os.makedirs(config)
for path, content in ((config + "/settings.ini", "[audio]\nsr=48000\nindev=Test Interface\noutdev=Test Interface\n"),
                      (tmp + "/script.txt", "dump state\nwait 200\n" * 900), (tmp + "/interface.swift", INTERFACE)):
    with open(path, "w") as f:
        f.write(content)
subprocess.run(["swiftc", tmp + "/interface.swift", "-o", tmp + "/interface"], check=True)
interface = subprocess.Popen([tmp + "/interface"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
app = None
failed = 0


def tell(line):
    interface.stdin.write(f"{line}\n")
    interface.stdin.flush()
    reply = interface.stdout.readline().strip()
    if line != "running":
        print("  ", reply, flush=True)
    return reply


def start():
    return subprocess.Popen([sys.argv[1] + "/Contents/MacOS/KernAmp"],
                            env=dict(os.environ, HOME=tmp + "/home", KERNAMP_UITEST=tmp + "/script.txt"))


def state(key):
    try:
        found = re.search(rf"^{key} (.*)\n", open(tmp + "/state.txt").read(), re.M)
    except OSError:
        found = None
    return found and found[1]


def chosen(row):   # on the Settings page
    return state(f"set 0 {row} =")


def plays(device="Test Interface"):
    return device in tell("running")


def silent():   # no device at all runs
    return tell("running") == ""


def check(condition, seconds, what):
    global failed
    began = time.time()
    while not condition() and time.time() < began + seconds and app.poll() is None:
        time.sleep(0.1)
    ok = condition() and app.poll() is None
    failed += not ok
    print("PASS" if ok else "FAIL", what, f"({time.time() - began:.1f} s)", "" if ok else f"exit code {app.poll()}, running: {tell('running')}", flush=True)


try:
    tell("plug")
    time.sleep(2)
    app = start()
    check(plays, 40, "the app plays on the interface")
    check(lambda: state("inputs") == state("outputs") == "16 from 0", 5, "all its channels are open")
    for n in (1, 2):
        tell("unplug")
        check(silent, 10, "unplugged: no audio, and not from another device")
        time.sleep(3)
        check(silent, 1, "...nor later")
        tell("plug")
        check(plays, 15, "plugged in again: it plays")
    app.kill()
    app.wait()
    os.remove(tmp + "/state.txt")
    tell("unplug")
    time.sleep(2)
    app = start()
    check(lambda: chosen("Output device") == "Test Interface  (not connected)", 40, "started without the interface: the Settings page says so")
    check(silent, 1, "...and no audio")
    tell("plug")
    check(plays, 15, "plugged in after the start: it plays")
    app.kill()
    app.wait()
    os.remove(tmp + "/state.txt")
    with open(tmp + "/script.txt", "w") as f:
        f.write("dump state\nwait 200\n" * 20 + "settings\nset 0 Output device = BlackHole 16ch\nset 0 Input device = BlackHole 16ch\n"
                "set 0 Sample rate = 44.1 kHz\nset 0 Buffer size = 256\n" + "dump state\nwait 200\n" * 300)
    app = start()
    check(lambda: plays() and chosen("Output device") == "Test Interface", 40, "started again on the interface")
    choice = [("Input device", "BlackHole 16ch"), ("Output device", "BlackHole 16ch"), ("Sample rate", "44.1 kHz"), ("Buffer size", "256")]
    check(lambda: all(chosen(row) == value for row, value in choice), 30, "another device, rate and buffer chosen on the Settings page")
    check(lambda: plays("BlackHole 16ch") and not plays(), 10, "it plays there")
    ini = open(config + "/settings.ini").read()
    if not all(line in ini for line in ("indev=BlackHole 16ch\n", "outdev=BlackHole 16ch\n", "sr=44100\n", "buffer=256\n")):
        failed += 1
        print("FAIL settings.ini has something else\n" + ini)
finally:
    if app:
        app.kill()
    tell("unplug")
    interface.stdin.close()
    interface.wait()
    shutil.rmtree(tmp, ignore_errors=True)
sys.exit(failed != 0)
