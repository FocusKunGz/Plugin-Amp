#!/usr/bin/env python3
"""The standalone app on an audio interface with 16 outputs (macOS): it opens all of them, from the pair chosen in Preferences on.

  outputs_test.py <KernAmp.app>

No firmware or hardware needed: the interface is the virtual device BlackHole 16ch (brew install --cask blackhole-16ch).
"""
import os, re, shutil, subprocess, sys, tempfile, time

failed = 0
for first, want in ((1, "16 from 0"), (3, "14 from 2")):
    tmp = tempfile.mkdtemp(prefix="outputs_test_")
    config = tmp + "/home/Library/Application Support/KernAmp"
    os.makedirs(config)
    with open(config + "/settings.ini", "w") as f:
        f.write(f"[audio]\nsr=48000\nindev=BlackHole 16ch\noutdev=BlackHole 16ch\nout1={first}\nout2={first + 1}\n")
    with open(tmp + "/script.txt", "w") as f:
        f.write("dump state\nwait 200\n" * 300)
    app = subprocess.Popen([sys.argv[1] + "/Contents/MacOS/KernAmp"], env=dict(os.environ, HOME=tmp + "/home", KERNAMP_UITEST=tmp + "/script.txt"))
    found, end = None, time.time() + 40
    while time.time() < end and app.poll() is None and (not found or found[1] != want):
        time.sleep(0.5)
        if os.path.exists(tmp + "/state.txt"):
            found = re.search(r"^outputs (.*)$", open(tmp + "/state.txt").read(), re.M) or found
    ok = found and found[1] == want and app.poll() is None
    failed += not ok
    print("PASS" if ok else "FAIL", f"outputs {first}-{first + 1} chosen: open {found and found[1]}, expected {want}", flush=True)
    app.kill()
    app.wait()
    shutil.rmtree(tmp, ignore_errors=True)
sys.exit(failed != 0)
