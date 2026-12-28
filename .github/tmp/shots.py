import base64, os, re, shutil, subprocess, sys, tempfile, time
W, bundle = sys.argv[1], sys.argv[2]
THAI = "ลำโพง MacBook Pro"
tmp = tempfile.mkdtemp(prefix="shots_")
config = tmp + "/home/Library/Application Support/KernAmp"
os.makedirs(config)
open(config + "/settings.ini", "w").write(f"[audio]\nsr=48000\nbuffer=128\nindev=BlackHole 16ch\noutdev={THAI}\n")
open(tmp + "/script.txt", "w").write("wait 2000\nsettings\n" + "dump state\nwait 200\n" * 600)
subprocess.run(["swiftc", os.path.dirname(os.path.abspath(__file__)) + "/events.swift", "-o", W + "/events"], check=True)
agg = subprocess.Popen([W + "/interface", THAI, "BlackHole 2ch", "BlackHole 16ch"], stdin=subprocess.PIPE, text=True)
time.sleep(3)
app = subprocess.Popen([bundle + "/Contents/MacOS/KernAmp"], env=dict(os.environ, HOME=tmp + "/home", KERNAMP_UITEST=tmp + "/script.txt"))
def ev(*a):
    r = subprocess.run([W + "/events", *a], capture_output=True, text=True)
    if r.returncode: print("events:", r.stdout, r.stderr)
    return r.stdout.split()
def state():
    try: return dict(re.findall(r"^set \d ([^=]*) = (.*)$", open(tmp + "/state.txt").read(), re.M))
    except OSError: return {}
def frames():
    try: return re.search(r"^audio.frames (.*)$", open(tmp + "/state.txt").read(), re.M)[1]
    except (OSError, TypeError): return None
def shot(name, whole=False):
    b = ev("bounds")
    area = ["-R", ",".join(b)] if len(b) == 4 and not whole else []
    subprocess.run(["screencapture", "-x", *area, tmp + "/s.png"])
    subprocess.run(["sips", "-s", "format", "jpeg", "-s", "formatOptions", "75", tmp + "/s.png", "--out", tmp + "/s.jpg"], capture_output=True)
    data = base64.b64encode(open(tmp + "/s.jpg", "rb").read()).decode()
    print(f"SHOT {name} {b} {len(data)}")
    for i in range(0, len(data), 4000): print("B64 " + data[i:i + 4000])
    print("END", flush=True)
try:
    end = time.time() + 40
    while time.time() < end and state().get("Output device") is None: time.sleep(0.5)
    time.sleep(3)
    print("state", state(), flush=True)
    print("PASS" if state().get("Output device") == THAI else "FAIL", "the device with a Thai name is chosen", flush=True)
    front = ev("activate")
    if "KernAmp" not in front:
        subprocess.run(["open", bundle]); time.sleep(2)
        front += ev("activate")
    print("activated", front, "alive", app.poll() is None, flush=True)
    shot("audio")
    before = state().get("Output device")
    ev("click", "1332", "139")   # Output device (its row has a hint: 111 .. 167)
    time.sleep(1.5)
    shot("menu")
    ev("key", "125"); time.sleep(0.3); ev("key", "36")   # down, Return
    end = time.time() + 10
    while time.time() < end and state().get("Output device") == before: time.sleep(0.3)
    time.sleep(1.5)
    after = state().get("Output device")
    print("PASS" if after != before and f"outdev={after}\n" in open(config + "/settings.ini").read() else "FAIL", "chosen from the menu with the mouse and the keyboard:", before, "->", after, flush=True)
    shot("chosen")
    ev("click", "100", "187"); time.sleep(1); shot("display")   # section Display
    print("front", ev("activate"))
    ev("key", "53"); time.sleep(1)                               # Esc closes the page
    shot("rack")
    ev("key", "43", "cmd"); time.sleep(1.5); shot("cmdcomma")    # Cmd+, opens Audio
    print("alive", app.poll() is None)
finally:
    app.kill()
    agg.stdin.close()
    agg.wait()
    shutil.rmtree(tmp, ignore_errors=True)
