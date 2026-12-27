// Standalone app only: opens iPlug2's own Preferences dialog (audio driver / devices / buffer / sample rate / MIDI).
// Kept in its own file because it needs the platform window types (Win32 on Windows, SWELL on macOS), which KernAmp.cpp
// does not see (building it failed on macOS: unknown type name 'HWND', undeclared 'WM_COMMAND'). Empty in VST3 / AU.
#if defined(APP_API)
#if defined(_WIN32)
  #include <windows.h>
#else
  #include "IPlugSWELL.h"
#endif

extern HWND gHWND;   // the app's main window, defined in iPlug2's IPlugAPP_main.cpp

void KernAmpOpenAppPreferences()
{
  static constexpr int kPreferencesCmd = 40006;   // ID_PREFERENCES in resources/resource.h
  // Posted, not sent: the dialog is modal and this is called from inside a mouse click.
  if (gHWND) PostMessage(gHWND, WM_COMMAND, kPreferencesCmd, 0);
}
#endif
