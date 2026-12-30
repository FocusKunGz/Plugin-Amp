// what the plug-in needs from the parts that are not in this build: iPlug2's timer and the standalone app's host
#include "IPlugTimer.h"
#include <string>
#include <vector>

iplug::Timer* iplug::Timer::Create(iplug::Timer::ITimerFunction f, uint32_t ms) { return new iplug::Timer_impl(f, ms); }

#if defined(APP_API)
#include "AppPrefs.h"
void KernAmpDevices(int, std::vector<std::string>& names, std::string& chosen) { names = {"Test device"}; chosen = names[0]; }
void KernAmpChooseDevice(int, const std::string&) {}
void KernAmpReconnectMIDI() {}
void KernAmpReconnectAudio(bool) {}
bool KernAmpNoAudio(std::string&) { return false; }
void KernAmpAppOutputs(int& first, int& count) { first = 0; count = 2; }
void KernAmpAppInputs(int& first, int& count) { first = 0; count = 2; }
void KernAmpFirstChannels(int& in, int& out) { in = out = 0; }
#endif
