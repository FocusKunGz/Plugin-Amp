#pragma once
// a host-less API class: the plug-in without a window, driven by a test program
#include "IPlugPlatform.h"
#include "IPlugAPIBase.h"
#include "IPlugProcessor.h"
BEGIN_IPLUG_NAMESPACE
struct InstanceInfo {
  void* p = nullptr;
};
class IPlugHeadless : public IPlugAPIBase, public IPlugProcessor {
 public:
  IPlugHeadless(const InstanceInfo&, const Config& config) : IPlugAPIBase(config, kAPIAPP), IPlugProcessor(config, kAPIAPP) {
    SetChannelConnections(ERoute::kInput, 0, MaxNChannels(ERoute::kInput), true);
    SetChannelConnections(ERoute::kOutput, 0, MaxNChannels(ERoute::kOutput), true);
    SetBlockSize(1024);
  }
  std::vector<std::pair<int, double>> told;  // InformHostOfParamChange
  void BeginInformHostOfParamChange(int) override {}
  void InformHostOfParamChange(int idx, double v) override { told.push_back({idx, v}); }
  void EndInformHostOfParamChange(int) override {}
  void InformHostOfPresetChange() override {}
  bool EditorResize(int, int) override { return false; }
  bool SendMidiMsg(const IMidiMsg&) override { return false; }
  bool SendSysEx(const ISysEx&) override { return false; }
  void UpdateParams(IPlugAPIBase*, int) {}
  virtual bool OnHostRequestingPreferences() { return false; }
  // the host's side
  std::vector<std::vector<sample>> more;  // the outputs after the first two (standalone)
  void rate(double sr, int block) {
    SetSampleRate(sr);
    SetBlockSize(block);
    OnReset();
    OnActivate(true);
  }
  void time(double bpm, double ppq, bool running) {
    ITimeInfo t;
    t.mTempo = bpm;
    t.mPPQPos = ppq;
    t.mTransportIsRunning = running;
    SetTimeInfo(t);
  }
  std::vector<std::vector<sample>> moreIn;  // the inputs after the first two (standalone): what the test put there, else silence
  void block(sample** in, sample** out, int n) {
    AttachBuffers(ERoute::kInput, 0, 2, in, n);
    moreIn.resize(16);
    for (int c = 2; c < MaxNChannels(ERoute::kInput); ++c) {
      if ((int)moreIn[c].size() < n) moreIn[c].assign(n, (sample)0);
      sample* q = moreIn[c].data();
      AttachBuffers(ERoute::kInput, c, 1, &q, n);
    }
    AttachBuffers(ERoute::kOutput, 0, 2, out, n);
    const int all = MaxNChannels(ERoute::kOutput);
    more.resize(16);
    for (int c = 2; c < all; ++c) {
      more[c].assign(n, (sample)777);
      sample* q = more[c].data();
      AttachBuffers(ERoute::kOutput, c, 1, &q, n);
    }
    ENTER_PARAMS_MUTEX;
    ProcessBuffers((sample)0, n);
    LEAVE_PARAMS_MUTEX;
  }
};
END_IPLUG_NAMESPACE
