// macOS: how much a window of w x h points has to shrink to fit the screen. iPlug2's GetScaleForScreen is a stub there that says 1,
// so until 2026-12-27 "Auto" was 1820 points wide on every Mac (a MacBook's screen has 1440 to 1728), and the Rig Manager's window,
// too tall, got an empty strip at the right (macOS had cut its height only).
#import <AppKit/AppKit.h>

#include <algorithm>

float KernAmpScaleForScreen(int w, int h)
{
  const NSSize s = NSScreen.mainScreen.visibleFrame.size;   // without the menu bar and the Dock
  const double top = 60;                                    // the window's title bar, and the strip a DAW puts on its plug-in windows
  return s.height > top ? (float)std::min({1.0, s.width / w, (s.height - top) / h}) : 1.f;
}
