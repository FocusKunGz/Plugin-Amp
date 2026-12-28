#!/usr/bin/env python3
"""The standalone app on an audio interface with 16 outputs (macOS): it opens all of them. Outputs 3-4, which could be chosen in the
Preferences window that the Settings page replaced, play the main output as they did, and outputs 1-2 stay silent.

  outputs_test.py <KernAmp.app>

No firmware or hardware needed: the interface is the virtual device BlackHole 16ch (brew install --cask blackhole-16ch).
"""
import os, re, shutil, subprocess, sys, tempfile, time

failed = 0
for first, want in ((1, "16 from 0, Main Out, Off"), (3, "16 from 0, Off, Main Out")):
    tmp = tempfile.mkdtemp(prefix="outputs_test_")
    config = tmp + "/home/Library/Application Support/KernAmp"
    os.makedirs(config)
    with open(config + "/settings.ini", "w") as f:
        f.write(f"[audio]\nsr=48000\nindev=BlackHole 16ch\noutdev=BlackHole 16ch\nout1={first}\nout2={first + 1}\n")
    with open(tmp + "/script.txt", "w") as f:
        f.write("dump state\nwait 200\n" * 300)
    app = subprocess.Popen([sys.argv[1] + "/Contents/MacOS/KernAmp"], env=dict(os.environ, HOME=tmp + "/home", KERNAMP_UITEST=tmp + "/script.txt"))
    found, end = "", time.time() + 40
    while time.time() < end and app.poll() is None and found != want:
        time.sleep(0.5)
        if os.path.exists(tmp + "/state.txt"):
            text = open(tmp + "/state.txt").read()
            found = ", ".join(re.findall(r"^(?:outputs|set 1 Output 1-2 =|set 1 Output 3-4 =) (.*)$", text, re.M))
    ini = open(config + "/settings.ini").read()
    ok = found == want and app.poll() is None and "out1=1\n" in ini
    failed += not ok
    print("PASS" if ok else "FAIL", f"outputs {first}-{first + 1} chosen before: {found}; expected {want}", "" if ok else ini, flush=True)
    app.kill()
    app.wait()
    shutil.rmtree(tmp, ignore_errors=True)
sys.exit(failed != 0)
