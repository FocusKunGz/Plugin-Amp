import os, subprocess, sys, time
W = sys.argv[1]
def run(*a, t=60):
    try:
        r = subprocess.run(a, capture_output=True, text=True, errors="replace", timeout=t)
        print(r.stdout + r.stderr + (f"   exit {r.returncode}\n" if r.returncode else ""), end="", flush=True)
    except subprocess.TimeoutExpired as e:
        print("   TIMEOUT", a[1:], (e.stdout or b"")[-500:], flush=True)
class Agg:
    def __init__(self, name, *subs):
        self.p = subprocess.Popen([W + "/interface", name, *subs], stdin=subprocess.PIPE, text=True)
        time.sleep(3)
    def close(self):
        self.p.stdin.close()
        self.p.wait()
        time.sleep(1)
devices = [Agg("Agg A", "BlackHole 2ch", "BlackHole 16ch"), Agg("Agg B", "BlackHole 16ch", "BlackHole 2ch"), Agg("ลำโพง ทดสอบ", "BlackHole 2ch"),
           Agg("Multi A", "BlackHole 2ch", "BlackHole 16ch"), Agg("Multi B", "BlackHole 16ch", "BlackHole 2ch")]
for v in ("old", "new"):
    print("=====", v, flush=True)
    x = W + "/agg_" + v
    run(x, "list")
    run(x, "pair", "BlackHole 16ch", "0", "2", "BlackHole 16ch", "0", "4")    # the test itself: must be clean
    run(x, "pair", "Agg A", "2", "2", "BlackHole 16ch", "0", "8")             # outputs 3-4 of "speakers + interface"
    run(x, "pair", "Agg A", "4", "2", "BlackHole 16ch", "0", "8")
    run(x, "pair", "Agg A", "0", "2", "BlackHole 2ch")
    run(x, "pair", "Agg A", "0", "16", "BlackHole 2ch")                       # all outputs, as the app opens them now
    run(x, "pair", "Agg A", "0", "16", "BlackHole 16ch")
    run(x, "pair", "BlackHole 16ch", "0", "2", "Agg A", "2", "2")             # inputs 3-4
    run(x, "pair", "BlackHole 16ch", "0", "4", "Agg A", "0", "8")
    if v == "new":
        run(x, "pair", "Agg B", "16", "2", "BlackHole 2ch")                   # the old one writes past the end of the buffer here
        run(x, "pair", "ลำโพง ทดสอบ", "0", "2", "BlackHole 2ch")
    for multi in ("Multi A", "Multi B") if v == "new" else ():                                      # a Multi-Output Device: who plays what?
        for first, n in (("0", "2"),):
            for loop, k in (("BlackHole 2ch", "2"), ("BlackHole 16ch", "6")):
                run(x, "pair", multi, first, n, loop, "0", k)
    for frames in ("128", "512"):
        os.environ["FRAMES"] = frames
        for how in ("base", "two"):
            run(x, how, "BlackHole 2ch", "BlackHole 16ch", "15")
            run(x, how, "BlackHole 16ch", "Agg A", "15")
    os.environ["FRAMES"] = "128"
for d in devices:
    d.close()
