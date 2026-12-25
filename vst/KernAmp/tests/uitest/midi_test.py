#!/usr/bin/env python3
"""The MIDI device of the standalone app (macOS): chosen in the settings, but plugged in after the start, or again.

  midi_test.py <KernAmp.app>

No firmware or hardware needed: the pedal is a CoreMIDI source of a small Swift program, whose CC 31 opens and closes the tuner.
MIDI goes through the audio callback, so the machine needs an audio device (else: skipped).
"""
import os, re, shutil, subprocess, sys, tempfile, time

PEDAL = """
import CoreMIDI
import Foundation
var client = MIDIClientRef(), source = MIDIEndpointRef()
print("client", MIDIClientCreate("pedal" as CFString, nil, nil, &client),
      "source", MIDISourceCreate(client, "Test Pedal" as CFString, &source))
fflush(stdout)
while let line = readLine(), let value = UInt8(line) {
  let list = UnsafeMutablePointer<MIDIPacketList>.allocate(capacity: 1)
  _ = MIDIPacketListAdd(list, MemoryLayout<MIDIPacketList>.size, MIDIPacketListInit(list), 0, 3, [0xB0, 31, value])
  MIDIReceived(source, list)
  list.deallocate()
}
"""
tmp = tempfile.mkdtemp(prefix="midi_test_")
config = tmp + "/home/Library/Application Support/KernAmp"
os.makedirs(config)
for path, text in ((config + "/settings.ini", "[midi]\nindev=Test Pedal\n"), (tmp + "/script.txt", "dump state\nwait 200\n" * 900),
                   (tmp + "/pedal.swift", PEDAL)):
    with open(path, "w") as f:
        f.write(text)
subprocess.run(["swiftc", tmp + "/pedal.swift", "-o", tmp + "/pedal"], check=True)
app = pedal = None
failed = 0


def start():
    return subprocess.Popen([sys.argv[1] + "/Contents/MacOS/KernAmp"],
                            env=dict(os.environ, HOME=tmp + "/home", KERNAMP_UITEST=tmp + "/script.txt"))


def plug():
    return subprocess.Popen([tmp + "/pedal"], stdin=subprocess.PIPE, text=True)


def state(key):
    try:
        found = re.search(rf"^{key} (-?\d+)", open(tmp + "/state.txt").read(), re.M)
    except OSError:
        found = None
    return int(found[1]) if found else None


def check(ok, what):
    global failed
    failed += not ok
    print("PASS" if ok else "FAIL", what, flush=True)


def until(condition, seconds):
    end = time.time() + seconds
    while not condition() and time.time() < end and app.poll() is None:
        time.sleep(0.1)
    return condition()


def heard():   # the pedal is pressed until the tuner opens, then once to close it
    def press():
        pedal.stdin.write("127\n")
        pedal.stdin.flush()
        return until(lambda: state("mode") == 1, 1)
    began = time.time()
    if not until(press, 8):
        return False
    print(f"   after {time.time() - began:.1f} s")
    pedal.stdin.write("0\n")
    pedal.stdin.flush()
    return until(lambda: state("mode") == 2, 3)


def unplug():
    pedal.kill()
    pedal.wait()


try:
    app = start()
    if not until(lambda: state("audio.frames"), 30):
        print("SKIP: no audio here, frames:", state("audio.frames"), "exit code:", app.poll())
        sys.exit(0)
    time.sleep(2)
    pedal = plug()
    check(heard(), "a pedal plugged in after the start")
    unplug()
    time.sleep(2)
    pedal = plug()
    check(heard(), "unplugged and plugged in again")
    app.kill()
    app.wait()
    os.remove(tmp + "/state.txt")
    app = start()
    until(lambda: state("audio.frames"), 30)
    check(heard(), "there at the start")
    ini = open(config + "/settings.ini").read()
    check("indev=Test Pedal\n" in ini, "still the chosen one in settings.ini")
    if failed:
        print(ini)
finally:
    for p in (app, pedal):
        if p:
            p.kill()
    shutil.rmtree(tmp)
sys.exit(failed != 0)
