#!/usr/bin/env python3
"""Rig Manager > Rig Exchange in the standalone app (macOS), with a page of its own in place of Kemper's site.

  exchange_test.py <KernAmp.app> [screenshot.png]

No firmware or rigs needed. The UI test driver (README.md) opens the page, which downloads made-up rigs in three ways, two of
them at the same time; they have to arrive in the rig folder. Real mouse and key events then type and paste into its password field and, after the driver
has hidden, shown, closed and reopened the page, press Cmd+Q (without the permission to send events: skipped). Runs a copy of
the app that may load the page over plain http, with its own config.json.
"""
import http.server, io, json, os, plistlib, shutil, subprocess, sys, tempfile, threading, time, zipfile

EVENTS = """
import AppKit
if !CGPreflightPostEventAccess() { print("no permission to send events"); exit(2) }
func send(_ e: CGEvent?) { e!.post(tap: .cghidEventTap); usleep(50000) }
func key(_ code: CGKeyCode, _ flags: CGEventFlags = []) {
  for down in [true, false] { let e = CGEvent(keyboardEventSource: nil, virtualKey: code, keyDown: down); e!.flags = flags; send(e) }
}
if CommandLine.arguments[1] == "quit" { key(12, .maskCommand); exit(0) }
let windows = CGWindowListCopyWindowInfo([.optionOnScreenOnly], kCGNullWindowID) as! [[String: Any]]
let window = windows.first { $0["kCGWindowOwnerName"] as? String == "KernAmp" && $0["kCGWindowLayer"] as? Int == 0 }
let b = window!["kCGWindowBounds"] as! [String: CGFloat]
let screen = AppKit.NSScreen.main!.visibleFrame
print("window", b["Width"]!, b["Height"]!, "screen", screen.width, screen.height)
if CommandLine.arguments[1] == "size" { exit(0) }
let page = CGPoint(x: b["X"]! + b["Width"]! * 0.6, y: b["Y"]! + b["Height"]! * 0.3)
for _ in 0..<2 {   // the first click may only bring the app to the front
  for type in [CGEventType.leftMouseDown, .leftMouseUp] {
    send(CGEvent(mouseEventSource: nil, mouseType: type, mouseCursorPosition: page, mouseButton: .left))
  }
  usleep(700000)
}
key(0); key(11); key(8)   // a b c
key(9, .maskCommand)      // Cmd+V
"""
SCRIPT = """rigmgr
wait 1000
click 100 103
wait 25000
click 100 77
click 100 103
rigmgr
rigmgr
wait 1000
"""
PAGE = b"""<!doctype html><title>test</title>
<input id=p type=password placeholder="test page" style="position:fixed;inset:0;width:100%;height:100%;font-size:60px">
<script>
p.oninput = () => fetch('/typed?' + p.value);
[['/a', 1000], ['/Rigs.zip', 4000], ['/c', 7000]].forEach(([file, ms]) => setTimeout(() => location = file, ms));
</script>"""


def rig(tempo):   # a rig file with one parameter block (Patch/Tempo)
    event = bytes([0, 0xF0, 12, 0x00, 0x20, 0x33, 2, 0x7F, 2, 0, 4, 0, 0, tempo, 0xF7])
    return b"KThd\0\0\0\6\0\0\0\1\0\1KTrk" + len(event).to_bytes(4, "big") + event


zipped = io.BytesIO()
with zipfile.ZipFile(zipped, "w", zipfile.ZIP_DEFLATED) as z:
    z.writestr("Folder/In Zip.kipr", rig(2))
RIGS = {"Attachment.kipr": rig(1) + bytes(9999), "In Zip.kipr": rig(2), "Text.kipr": rig(3)}
FILES = {"/a": ("application/x-kipr", "Attachment.kipr", RIGS["Attachment.kipr"]),   # slow: the next one starts and ends before it
         "/Rigs.zip": ("application/zip", None, zipped.getvalue()),        # no Content-Disposition: a type the view cannot show
         "/c": ("text/plain", "Text.kipr", rig(3))}                        # a type it could show, sent as an attachment
typed = []


class Site(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        kind, name, body = FILES.get(self.path, ("text/html", None, PAGE))
        if self.path.startswith("/typed?"):
            typed.append(self.path[7:])
        self.send_response(200)
        self.send_header("Content-Type", kind)
        if name:
            self.send_header("Content-Disposition", f'attachment; filename="{name}"')
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body[:-9])   # of /a 10 KB: with only a few bytes there it is no download yet, and the next one replaces it
        time.sleep(6 if self.path == "/a" else 0)   # (so it did on a slow runner with the next one after 1 s instead of 3)
        self.wfile.write(body[-9:])

    def log_message(self, *args):
        pass


failed = 0


def check(ok, what):
    global failed
    failed += not ok
    print("PASS" if ok else "FAIL", what, flush=True)


def until(condition, seconds):
    end = time.time() + seconds
    while not condition() and time.time() < end and app.poll() is None:
        time.sleep(0.2)
    return condition()


def content(path):
    return open(path, "rb").read() if os.path.exists(path) else b""


tmp = tempfile.mkdtemp(prefix="exchange_test_")
bundle, rigs, config = tmp + "/KernAmp.app", tmp + "/rigs", tmp + "/home/Library/Application Support/KernAmp"
shutil.copytree(sys.argv[1], bundle, symlinks=True)
with open(bundle + "/Contents/Info.plist", "rb") as f:
    info = plistlib.load(f)
info["NSAppTransportSecurity"] = {"NSAllowsLocalNetworking": True}
os.makedirs(rigs)
os.makedirs(config)
for path, data in ((bundle + "/Contents/Info.plist", plistlib.dumps(info)), (rigs + "/Start.kipr", rig(0)),
                   (config + "/config.json", json.dumps({"rigStream": rigs + "/Start.kipr"}).encode()),
                   (tmp + "/script.txt", SCRIPT.encode()), (tmp + "/events.swift", EVENTS.encode())):
    with open(path, "wb") as f:
        f.write(data)
subprocess.run(["codesign", "--force", "--deep", "--sign", "-", bundle], check=True)
subprocess.run(["swiftc", tmp + "/events.swift", "-o", tmp + "/events"], check=True)
site = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Site)
threading.Thread(target=site.serve_forever, daemon=True).start()
app = subprocess.Popen([bundle + "/Contents/MacOS/KernAmp", "--no-io"],
                       env=dict(os.environ, HOME=tmp + "/home", KERNAMP_UITEST=tmp + "/script.txt",
                                KERNAMP_EXCHANGE_URL=f"http://127.0.0.1:{site.server_port}/"))
try:
    for name, data in RIGS.items():
        check(until(lambda: content(rigs + "/" + name) == data, 20), name + " is in the rig folder")
    size = subprocess.run([tmp + "/events", "size"], capture_output=True, text=True).stdout.split()
    if len(size) == 6:   # the Rig Manager is 1400 x 964, under a title bar of about 30
        w, h, sw, sh = map(float, (size[1], size[2], size[4], size[5]))
        check(abs((h - 30) * 1400 / 964 - w) < 12 and w <= sw and h <= sh, "the Rig Manager's window fits the screen and has no empty strip: " + " ".join(size))
    if len(sys.argv) > 2:
        subprocess.run(["screencapture", "-x", sys.argv[2]])
    subprocess.run(["pbcopy"], input=b"XYZ")
    events = subprocess.run([tmp + "/events", "type"], capture_output=True, text=True)
    if events.returncode == 0:
        check(until(lambda: "abcXYZ" in typed, 5), f"typing and Cmd+V in a password field: {typed[-1:]}")
    else:
        print("SKIP typing:", events.stdout + events.stderr)
    steps = len(SCRIPT.splitlines())
    check(until(lambda: content(tmp + "/progress") == b"%d / %d\n" % (steps, steps), 60), "hidden, shown, closed and reopened")
    time.sleep(2)
    if events.returncode == 0:
        subprocess.run([tmp + "/events", "quit"])
        until(lambda: False, 10)
        check(app.poll() == 0, f"Cmd+Q ends the app: exit code {app.poll()}")
    else:
        check(app.poll() is None, "the app is still running")
    print("rig folder:", sorted(os.listdir(rigs)))
finally:
    app.kill()
    shutil.rmtree(tmp)
sys.exit(failed != 0)
