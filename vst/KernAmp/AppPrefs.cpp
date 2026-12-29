// Standalone app only (empty in VST3 / AU): the devices behind Settings > Audio and > MIDI. In its own file because iPlug2's app host needs
// the platform's window types (Win32, SWELL), which KernAmp.cpp does not see.
#if defined(APP_API)
#include "AppPrefs.h"

#include <algorithm>

#if defined(_WIN32)
  #include <windows.h>

extern HWND gHWND;   // the app's main window, defined in iPlug2's IPlugAPP_main.cpp

void KernAmpOpenAppPreferences()
{
  static constexpr int kPreferencesCmd = 40006;   // ID_PREFERENCES in resources/resource.h
  // Posted, not sent: the dialog is modal and this is called from inside a mouse click.
  if (gHWND) PostMessage(gHWND, WM_COMMAND, kPreferencesCmd, 0);
}
#else
  #include "IPlugAPP_host.h"

using namespace iplug;

void KernAmpDevices(int what, std::vector<std::string>& names, std::string& chosen)
{
  names.clear();
  if (!IPlugAPPHost::sInstance) return;
  const IPlugAPPHost& host = *IPlugAPPHost::sInstance;
  const auto& s = host.mState;
  switch (what)
  {
    case kAppAudioIn:
    case kAppAudioOut:
      chosen = (what == kAppAudioIn ? s.mAudioInDev : s.mAudioOutDev).Get();
      for (uint32_t id : what == kAppAudioIn ? host.mAudioInputDevIDs : host.mAudioOutputDevIDs) names.push_back(host.GetAudioDeviceName(id));
      break;
    case kAppSampleRate:   // those that both devices have
    {
      chosen = std::to_string(s.mAudioSR);
      const auto in = host.GetAudioDeviceID(ERoute::kInput, s.mAudioInDev.Get()), out = host.GetAudioDeviceID(ERoute::kOutput, s.mAudioOutDev.Get());
      if (in || out)
        for (uint32_t rate : host.CommonSampleRates(in ? *in : *out, out ? *out : *in)) names.push_back(std::to_string(rate));
      break;
    }
    case kAppBufferSize:
      chosen = std::to_string(s.mBufferSize);
      names.assign(kBufferSizeOptions, kBufferSizeOptions + kNumBufferSizeOptions);
      break;
    default:
      chosen = (what == kAppMidiIn ? s.mMidiInDev : s.mMidiOutDev).Get();
      names = what == kAppMidiIn ? host.mMidiInputDevNames : host.mMidiOutputDevNames;
      break;
  }
}

void KernAmpChooseDevice(int what, const std::string& name)
{
  if (!IPlugAPPHost::sInstance) return;
  IPlugAPPHost& host = *IPlugAPPHost::sInstance;
  auto& s = host.mState;
  if (what == kAppMidiIn || what == kAppMidiOut)
  {
    const ERoute route = what == kAppMidiIn ? ERoute::kInput : ERoute::kOutput;
    (what == kAppMidiIn ? s.mMidiInDev : s.mMidiOutDev).Set(name.c_str());
    try { host.SelectMIDIDevice(route, name.c_str()); }
    catch (RtMidiError& error) { error.printMessage(); host.mMidiThere[route] = false; }   // gone this moment
  }
  else
  {
    if (what == kAppAudioIn) s.mAudioInDev.Set(name.c_str());
    else if (what == kAppAudioOut) s.mAudioOutDev.Set(name.c_str());
    else (what == kAppSampleRate ? s.mAudioSR : s.mBufferSize) = (uint32_t)std::stoi(name);
    host.mSavedDevices = true;   // a choice: never replaced by the system's default device
    if (!host.TryToChangeAudio()) host.CloseAudio();   // gone this moment: silence, not the device that played before
  }
  host.UpdateINI();
}

void KernAmpFirstChannels(int& in, int& out)
{
  in = out = 0;
  if (!IPlugAPPHost::sInstance) return;
  auto& s = IPlugAPPHost::sInstance->mState;
  if ((s.mAudioInChanL <= 1 && s.mAudioOutChanL <= 1) || s.mAudioInChanL > 16 || s.mAudioOutChanL > 16) return;
  in = std::max((int)s.mAudioInChanL, 1) - 1;
  out = std::max((int)s.mAudioOutChanL, 1) - 1;
  s.mAudioInChanL = s.mAudioOutChanL = 1;
  s.mAudioInChanR = s.mAudioOutChanR = 2;
  IPlugAPPHost::sInstance->UpdateINI();
}
#endif
#endif
