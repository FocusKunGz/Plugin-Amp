#!/usr/bin/env python3
"""RM Link as a USB stick in Rig Manager (macOS): the volume KernAmp makes, looked at the way Rig Manager 4.3 looks for a stick.

  stick_test.py <KernAmp.app>

No firmware, rigs or Rig Manager needed (its download wants an account, so the real one is not part of this).
"""
import json, os, shutil, subprocess, sys, tempfile, time

DISK = """
import DiskArbitration
import Foundation
if CommandLine.arguments[1] == "watch" {   // the events Rig Manager looks for volumes at: is ours there by then?
  func now(_ what: String) { print(what, FileManager.default.fileExists(atPath: "/Volumes/KernAmp Rigs/Shared")); fflush(stdout) }
  let session = DASessionCreate(nil)!
  DARegisterDiskAppearedCallback(session, kDADiskDescriptionMatchVolumeMountable.takeUnretainedValue(), { _, _ in now("appeared") }, nil)
  DARegisterDiskDisappearedCallback(session, nil, { _, _ in now("disappeared") }, nil)
  DASessionScheduleWithRunLoop(session, CFRunLoopGetCurrent(), CFRunLoopMode.defaultMode.rawValue)
  CFRunLoopRun()
}
var s = statfs()
statfs(CommandLine.arguments[1], &s)
let from = withUnsafePointer(to: &s.f_mntfromname) { $0.withMemoryRebound(to: CChar.self, capacity: 1024) { String(cString: $0) } }
let d = DADiskCopyDescription(DADiskCreateFromBSDName(nil, DASessionCreate(nil)!, from)!) as! [String: Any]
let removable = d["DAMediaRemovable"] as! CFBoolean
// Rig Manager tests the low byte of the CFBoolean's address, not its value
print(d["DADeviceProtocol"] ?? "-", "|", removable, "|", UInt(bitPattern: Unmanaged.passUnretained(removable).toOpaque()) & 255, "|", d["DAVolumeName"] ?? "-", "|", from)
"""
VOLUME = "/Volumes/KernAmp Rigs"


def rig(tempo):   # a rig file with one parameter block (Patch/Tempo)
    event = bytes([0, 0xF0, 12, 0x00, 0x20, 0x33, 2, 0x7F, 2, 0, 4, 0, 0, tempo, 0xF7])
    return b"KThd\0\0\0\6\0\0\0\1\0\1KTrk" + len(event).to_bytes(4, "big") + event


failed = 0


def check(ok, what):
    global failed
    failed += not ok
    print("PASS" if ok else "FAIL", what, flush=True)


def until(condition, seconds):
    start = time.time()
    while not condition() and time.time() - start < seconds and app.poll() is None:
        time.sleep(0.1)
    return condition() and time.time() - start


def content(path):
    return open(path, "rb").read() if os.path.exists(path) else b""


def write(path, data):
    with open(path, "wb") as f:
        f.write(data)


tmp = tempfile.mkdtemp(prefix="stick test ")   # with a space, as in "Application Support"
rigs, config = tmp + "/rigs", tmp + "/home/Library/Application Support/KernAmp"


def plugged():   # not only there: `hdiutil create` mounts the new image for a while, before ours is
    last = content(config + "/Rig Manager/want")
    return last != b"" and content(config + "/Rig Manager/done").strip() == last and os.path.isdir(VOLUME + "/Shared")


os.makedirs(rigs)
os.makedirs(config)
for n in range(3):
    write(f"{rigs}/Rig {n}.kipr", rig(n))
write(config + "/config.json", json.dumps({"rigStream": rigs + "/Rig 0.kipr"}).encode())
write(tmp + "/script.txt", b"wait 1000\nrmlink\nwait 50000\nrmlink\nwait 5000\nrmlink\nwait 60000\n")
write(tmp + "/disk.swift", DISK.encode())
subprocess.run(["swiftc", tmp + "/disk.swift", "-o", tmp + "/disk"], check=True)
watch = subprocess.Popen([tmp + "/disk", "watch"], stdout=open(tmp + "/events.txt", "w"))
app = subprocess.Popen([sys.argv[1] + "/Contents/MacOS/KernAmp", "--no-io"], env=dict(os.environ, HOME=tmp + "/home", KERNAMP_UITEST=tmp + "/script.txt"))
try:
    took = until(plugged, 40)
    check(took, f"RM Link on: the volume is there after {took:.1f} s (the first time the image is made)")
    until(lambda: b"disappeared true" in content(tmp + "/events.txt"), 5)
    events = content(tmp + "/events.txt").decode().split("\n")
    check("appeared true" in events or "disappeared true" in events, "Rig Manager looks at a moment when it is there: " + ", ".join(events[-12:]))
    disk = subprocess.run([tmp + "/disk", VOLUME], capture_output=True, text=True)
    protocol, removable, byte, name, _ = (disk.stdout.strip() or "- | - | 0 | - | -").split(" | ")
    check(protocol == "USB" or byte != "0", "Rig Manager takes it for a removable one: " + disk.stdout.strip() + disk.stderr[-300:])
    check(all(os.path.isdir(f"{VOLUME}/{d}") for d in ("Shared", "OS Update", "Backups")), "the three folders: " + ", ".join(sorted(os.listdir(VOLUME))))
    check(sorted(os.listdir(VOLUME + "/Shared")) == sorted(os.listdir(rigs)), "Shared lists the rigs: " + ", ".join(sorted(os.listdir(VOLUME + "/Shared"))))
    write(VOLUME + "/Shared/Dragged.kipr", rig(9))
    write(VOLUME + "/Shared/Rig 1.kipr", rig(8))   # the name of one that is there
    os.remove(VOLUME + "/Shared/Rig 2.kipr")
    took = until(lambda: content(rigs + "/Rig 1 2.kipr") == rig(8) and content(rigs + "/Dragged.kipr") == rig(9), 10)
    check(took, f"what is dragged onto it is in the rig folder after {took:.1f} s: " + ", ".join(sorted(os.listdir(rigs))))
    check(all(content(f"{rigs}/Rig {n}.kipr") == rig(n) for n in range(3)), "the rigs that were there are as they were")
    check(until(lambda: not os.path.exists(VOLUME), 60), "RM Link off: ejected")
    was = content(config + "/Rig Manager/want")
    until(lambda: content(config + "/Rig Manager/want") != was, 30)
    took = until(plugged, 30)
    check(took, f"on again: back after {took:.1f} s")
    check(until(lambda: len(os.listdir(VOLUME + "/Shared")) == 5, 5), "with the new rigs: " + ", ".join(sorted(os.listdir(VOLUME + "/Shared"))))
    subprocess.run(["osascript", "-e", f'tell application "System Events" to set frontmost of (first process whose unix id is {app.pid}) to true',
                    "-e", 'tell application "System Events" to keystroke "q" using command down'], capture_output=True)
    if until(lambda: False, 8) or app.poll() is not None:
        time.sleep(3)
        check(not os.path.exists(VOLUME), "the app quits: ejected")
    else:
        print("SKIP quitting (no permission to send keys)")
finally:
    app.kill()
    watch.kill()
    subprocess.run(["hdiutil", "detach", VOLUME, "-force"], capture_output=True)
    shutil.rmtree(tmp)
sys.exit(failed != 0)
