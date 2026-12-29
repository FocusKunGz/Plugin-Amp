import json, os, subprocess, sys, tempfile, threading, time
V = "/Volumes/KernAmp Rigs"
WATCH = '''
import DiskArbitration
import Foundation
setvbuf(stdout, nil, _IOLBF, 0)
func now(_ what: String, _ d: DADisk) {
  let i = (DADiskCopyDescription(d) as? [String: Any]) ?? [:]
  let name = DADiskGetBSDName(d).map { String(cString: $0) } ?? "-"
  print(String(format: "%.2f", Date().timeIntervalSince1970), what, name, "name:", i["DAVolumeName"] ?? "-", "path:", i["DAVolumePath"] ?? "-", "mountable:", i["DAVolumeMountable"] ?? "-", "protocol:", i["DADeviceProtocol"] ?? "-", "removable:", i["DAMediaRemovable"] ?? "-", "there:", FileManager.default.fileExists(atPath: "/Volumes/KernAmp Rigs/Shared"))
}
let s = DASessionCreate(nil)!
DARegisterDiskAppearedCallback(s, nil, { d, _ in now("appeared", d) }, nil)
DARegisterDiskDisappearedCallback(s, nil, { d, _ in now("disappeared", d) }, nil)
DARegisterDiskDescriptionChangedCallback(s, nil, nil, { d, _, _ in now("changed", d) }, nil)
DASessionScheduleWithRunLoop(s, CFRunLoopGetCurrent(), CFRunLoopMode.defaultMode.rawValue)
CFRunLoopRun()
'''
tmp = tempfile.mkdtemp(prefix="stick diag ")
t0 = time.time()
def say(*a): print(f"{time.time():.2f}", *a, flush=True)
def write(p, d):
    with open(p, "wb") as f: f.write(d)
write(tmp + "/w.swift", WATCH.encode())
subprocess.run(["swiftc", tmp + "/w.swift", "-o", tmp + "/w"], check=True)
events = open(tmp + "/events.txt", "w")
watch = subprocess.Popen([tmp + "/w"], stdout=events)
stream = subprocess.Popen(["log", "stream", "--level", "debug", "--style", "compact", "--predicate", 'process == "diskarbitrationd" OR process CONTAINS "diskimages" OR process == "hdiutil"'], stdout=open(tmp + "/log.txt", "w"), stderr=subprocess.STDOUT)
stop = False
def poll():
    was, procs = None, set()
    while not stop:
        there = os.path.isdir(V + "/Shared")
        if there != was: say("== volume", "THERE" if there else "gone"); was = there
        now = set(l.strip() for l in subprocess.run("ps -axo pid=,ppid=,command= | grep -E 'hdiutil|diskimage' | grep -v grep", shell=True, capture_output=True, text=True).stdout.splitlines())
        for p in sorted(now - procs): say("   + ", p[:230])
        for p in sorted(procs - now): say("   - ", p[:60])
        procs = now
        time.sleep(0.1)
threading.Thread(target=poll, daemon=True).start()
def run(c):
    s = time.time(); r = subprocess.run(c, shell=True, capture_output=True, text=True)
    say(f"[{time.time() - s:.1f} s, exit {r.returncode}]", c[:150], "->", (r.stdout + r.stderr).strip().replace("\n", " / ")[:300])
time.sleep(3)
say("##### by hand")
img = tmp + "/Image"
for d in ("Shared", "OS Update", "Backups"): os.makedirs(f"{img}/{d}")
run(f'hdiutil create -ov -fs HFS+ -volname "KernAmp Rigs" -srcfolder "{img}" "{tmp}/a.dmg"')
run(f'hdiutil attach "{tmp}/a.dmg"')
time.sleep(8)
say("nudge with a ram disk"); run("hdiutil attach -nomount ram://2048"); time.sleep(1)
run("hdiutil info | grep -E 'image-path|/dev/disk'")
ram = subprocess.run("hdiutil info | grep -A30 'ram://' | grep -oE '/dev/disk[0-9]+' | head -1", shell=True, capture_output=True, text=True).stdout.strip()
run(f"hdiutil detach {ram or '/dev/none'}"); time.sleep(4)
run("hdiutil detach $(hdiutil attach -nomount ram://2048)"); time.sleep(3)
run(f'hdiutil detach "{V}" -force'); time.sleep(2)
say("##### the app")
rigs, config = tmp + "/rigs", tmp + "/home/Library/Application Support/KernAmp"
os.makedirs(rigs); os.makedirs(config)
event = bytes([0, 0xF0, 12, 0x00, 0x20, 0x33, 2, 0x7F, 2, 0, 4, 0, 0, 5, 0xF7])
write(rigs + "/Rig 0.kipr", b"KThd\0\0\0\6\0\0\0\1\0\1KTrk" + len(event).to_bytes(4, "big") + event)
write(config + "/config.json", json.dumps({"rigStream": rigs + "/Rig 0.kipr"}).encode())
write(tmp + "/script.txt", b"wait 1000\nrmlink\nwait 60000\n")
app = subprocess.Popen([sys.argv[1] + "/Contents/MacOS/KernAmp", "--no-io"], env=dict(os.environ, HOME=tmp + "/home", KERNAMP_UITEST=tmp + "/script.txt"))
time.sleep(22)
say("app", app.poll())
run("hdiutil detach $(hdiutil attach -nomount ram://2048)"); time.sleep(4)
app.terminate(); time.sleep(1); app.kill()
run(f'hdiutil detach "{V}" -force'); time.sleep(1)
stop = True; time.sleep(0.3); watch.kill(); stream.kill()
print("########## disk events")
print(open(tmp + "/events.txt").read()[-14000:])
print("########## system log")
keep = [l for l in open(tmp + "/log.txt", errors="replace") if any(w in l for w in ("unmount", "eject", "detach", "KernAmp", "probed", "mounted", "terminat"))]
print("".join(l[:260].rstrip() + "\n" for l in keep[-260:]))
