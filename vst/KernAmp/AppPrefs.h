// The audio and MIDI devices of the standalone app (iPlug2's app host), as the Settings page and the status line need them. UI thread only.
#pragma once

#include <string>
#include <vector>

enum { kAppAudioIn, kAppAudioOut, kAppSampleRate, kAppBufferSize, kAppMidiIn, kAppMidiOut };

// AppPrefs.cpp, macOS: what there is to choose from now, and the choice (a device that is not connected is not among the names)
void KernAmpDevices(int what, std::vector<std::string>& names, std::string& chosen);
void KernAmpChooseDevice(int what, const std::string& name);   // takes effect at once
// The first input and output channel, from 0, that iPlug2's Preferences dialog had set (settings.ini). Asked once: now all are opened, from 0 on.
void KernAmpFirstChannels(int& in, int& out);
// Windows: iPlug2's own dialog for all that
void KernAmpOpenAppPreferences();

// vst/patches/iplug2-app-keep-midi, -audio-hotplug and -app-wide-output.patch
void KernAmpReconnectMIDI();
void KernAmpReconnectAudio(bool pageOpen);          // pageOpen: the lists of devices are being shown
bool KernAmpNoAudio(std::string& missing);
void KernAmpAppInputs(int& first, int& count);      // the channels that are open
void KernAmpAppOutputs(int& first, int& count);
