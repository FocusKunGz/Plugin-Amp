// events bounds | key <code> [cmd] | click <x> <y> (in the 1400 x 440 design)
import AppKit
if !CGPreflightPostEventAccess() { print("no permission to send events"); exit(2) }
func send(_ e: CGEvent?) { e!.post(tap: .cghidEventTap); usleep(50000) }
let args = CommandLine.arguments
if args[1] == "activate" {
  let app = NSWorkspace.shared.runningApplications.first { $0.localizedName == "KernAmp" }
  app?.activate(options: [.activateAllWindows])
  usleep(800000)
  print("front:", NSWorkspace.shared.frontmostApplication?.localizedName ?? "-")
  exit(0)
}
if args[1] == "key" {
  for down in [true, false] {
    let e = CGEvent(keyboardEventSource: nil, virtualKey: CGKeyCode(args[2])!, keyDown: down)
    if args.count > 3 { e!.flags = .maskCommand }
    send(e)
  }
  exit(0)
}
let windows = CGWindowListCopyWindowInfo([.optionOnScreenOnly], kCGNullWindowID) as! [[String: Any]]
let window = windows.first { $0["kCGWindowOwnerName"] as? String == "KernAmp" && $0["kCGWindowLayer"] as? Int == 0 }
let b = window!["kCGWindowBounds"] as! [String: CGFloat]
let x = b["X"]!, y = b["Y"]!, w = b["Width"]!, h = b["Height"]!
if args[1] == "bounds" { print(Int(x), Int(y), Int(w), Int(h)); exit(0) }
let scale = w / 1400
let at = CGPoint(x: x + CGFloat(Double(args[2])!) * scale, y: y + h - 440 * scale + CGFloat(Double(args[3])!) * scale)
for type in [CGEventType.leftMouseDown, .leftMouseUp] {
  send(CGEvent(mouseEventSource: nil, mouseType: type, mouseCursorPosition: at, mouseButton: .left))
}
