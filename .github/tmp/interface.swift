// interface <name> <sub-device> <sub-device>...: an aggregate device of these, until the input ends
import CoreAudio
import Foundation
func address(_ what: AudioObjectPropertySelector) -> AudioObjectPropertyAddress { return AudioObjectPropertyAddress(mSelector: what, mScope: kAudioObjectPropertyScopeGlobal, mElement: 0) }
func text(_ id: AudioObjectID, _ what: AudioObjectPropertySelector) -> String {
  var a = address(what), size = UInt32(MemoryLayout<CFString?>.size), value: Unmanaged<CFString>? = nil
  return AudioObjectGetPropertyData(id, &a, 0, nil, &size, &value) == 0 ? value!.takeRetainedValue() as String : ""
}
func devices() -> [AudioObjectID] {
  var a = address(kAudioHardwarePropertyDevices), size = UInt32(0)
  AudioObjectGetPropertyDataSize(AudioObjectID(kAudioObjectSystemObject), &a, 0, nil, &size)
  var ids = [AudioObjectID](repeating: 0, count: Int(size) / MemoryLayout<AudioObjectID>.size)
  AudioObjectGetPropertyData(AudioObjectID(kAudioObjectSystemObject), &a, 0, nil, &size, &ids)
  return ids
}
let args = CommandLine.arguments
var subs: [[String: Any]] = []
for name in args[2...] { for d in devices() where text(d, kAudioObjectPropertyName) == name { subs.append([kAudioSubDeviceUIDKey: text(d, kAudioDevicePropertyDeviceUID)]) } }
let what: [String: Any] = [kAudioAggregateDeviceUIDKey: "kernamp-test-" + String(subs.count) + args[1], kAudioAggregateDeviceNameKey: args[1], kAudioAggregateDeviceSubDeviceListKey: subs]
var device = AudioObjectID(0)
print("aggregate", args[1], "of", subs.count, "devices:", AudioHardwareCreateAggregateDevice(what as CFDictionary, &device))
fflush(stdout)
while readLine() != nil {}
print("destroyed", AudioHardwareDestroyAggregateDevice(device))
