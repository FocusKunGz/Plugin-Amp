#!/usr/bin/env python3
"""The audio interface of the standalone app (macOS): unplugged, plugged in again, and plugged in only after the start.

  hotplug_test.py <KernAmp.app>

No firmware or hardware needed: the interface is an aggregate device that a small Swift program makes of BlackHole 16ch
(brew install --cask blackhole-16ch) and takes away again. BlackHole itself stays connected: the app must not switch to it.
"""
import os, re, shutil, subprocess, sys, tempfile, time

INTERFACE = """
import AppKit
import CoreAudio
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
var device = AudioObjectID(0)
while let line = readLine() {
  if line == "plug" {
    let of = devices().first { text($0, kAudioObjectPropertyName).hasPrefix("BlackHole") } ?? 0
    let what: [String: Any] = [kAudioAggregateDeviceUIDKey: "kernamp-test-interface", kAudioAggregateDeviceNameKey: "Test Interface",
                               kAudioAggregateDeviceSubDeviceListKey: [[kAudioSubDeviceUIDKey: text(of, kAudioDevicePropertyDeviceUID)]]]
    print(line, AudioHardwareCreateAggregateDevice(what as CFDictionary, &device))
  } else if line == "unplug" {
    print(line, AudioHardwareDestroyAggregateDevice(device))
  } else {   // a process: the OK of its message
    NSRunningApplication(processIdentifier: pid_t(line)!)?.activate(options: .activateIgnoringOtherApps)
    usleep(300000)
    for down in [true, false] {
      CGEvent(keyboardEventSource: nil, virtualKey: 36, keyDown: down)!.post(tap: .cghidEventTap)
      usleep(50000)
    }
  }
  print("   devices:", devices().map { text($0, kAudioObjectPropertyName) })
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
interface = subprocess.Popen([tmp + "/interface"], stdin=subprocess.PIPE, text=True)
app = None
failed = 0


def tell(line):
    interface.stdin.write(f"{line}\n")
    interface.stdin.flush()


def start():
    return subprocess.Popen([sys.argv[1] + "/Contents/MacOS/KernAmp"],
                            env=dict(os.environ, HOME=tmp + "/home", KERNAMP_UITEST=tmp + "/script.txt"))


def state(key):
    try:
        found = re.search(rf"^{key} (.*)\n", open(tmp + "/state.txt").read(), re.M)
    except OSError:
        found = None
    return found and found[1]


def plays():   # None: the app says nothing (yet)
    frames = state("audio.frames")
    return frames and frames != "0"


def check(condition, seconds, what):
    global failed
    began = time.time()
    while not condition() and time.time() < began + seconds and app.poll() is None:
        time.sleep(0.1)
    ok = condition() and app.poll() is None
    failed += not ok
    print("PASS" if ok else "FAIL", what, f"({time.time() - began:.1f} s)", "" if ok else f"exit code {app.poll()}, frames {state('audio.frames')}", flush=True)


try:
    tell("plug")
    time.sleep(2)
    app = start()
    check(plays, 40, "the app plays on the interface")
    check(lambda: state("inputs") == state("outputs") == "16 from 0", 2, "all its channels are open")
    for n in (1, 2):
        tell("unplug")
        check(lambda: plays() is False, 10, "unplugged: no audio, and not from another device")
        time.sleep(3)
        check(lambda: plays() is False, 1, "...nor later")
        tell("plug")
        check(plays, 15, "plugged in again: it plays")
    app.kill()
    app.wait()
    os.remove(tmp + "/state.txt")
    tell("unplug")
    time.sleep(2)
    app = start()   # says that the interface is missing: OK
    for n in range(20):
        time.sleep(1)
        if state("mode") or app.poll() is not None:
            break
        tell(app.pid)
    check(lambda: plays() is False, 5, "started without the interface: no audio")
    tell("plug")
    check(plays, 15, "plugged in after the start: it plays")
    ini = open(config + "/settings.ini").read()
    if "outdev=Test Interface\n" not in ini:
        failed += 1
        print("FAIL settings.ini has another device\n" + ini)
finally:
    if app:
        app.kill()
    tell("unplug")
    interface.stdin.close()
    interface.wait()
    shutil.rmtree(tmp, ignore_errors=True)
sys.exit(failed != 0)
