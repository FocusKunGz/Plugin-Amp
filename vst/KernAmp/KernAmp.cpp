// KernAmp -- a real-time DSP56720 emulator for the Kemper Profiler.
// Copyright (C) 2026 Andre Zaiats (Zamphenom)
// Copyright (C) 2026 KernAmp contributors (modifications)
//
// This program is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 3 of the License, or (at your option) any later
// version.
//
// This program is distributed in the hope that it will be useful, but WITHOUT
// ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
// FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along with
// this program. If not, see <https://www.gnu.org/licenses/>.

#include "KernAmp.h"
#include "AppPrefs.h"
#include "update/FirmwareImport.h"
#include "panel/MidiAssign.h"
#ifdef KERNAMP_RIGMANAGER_NET
#include "net/RmLink.h"   // Rig Manager over the network (not on Windows yet: BSD sockets)
#else
namespace kernamp { class RmLink {}; }
#endif

#include <fstream>

// generated from resources/fonts (CMakeLists.txt): the UI font, for when the resource lookup fails
extern const unsigned char* const kUiFontData;
extern const int kUiFontSize;
#include "IPlug_include_in_plug_src.h"
#include "IControls.h"
#include "IVNumberBoxControl.h"
#include "IVSpectrumAnalyzerControl.h"


#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#endif

// ---- constants -------------------------------------------------------------

static constexpr double kDspSampleRate = 44100.0;   // fixed internal DSP rate
static constexpr double k24BitScale = 8388608.0;    // 2^23
// Frontend Output gain (kOutputGain) after the DSP: a leveling stage, NOT part of the emulation.
// It used to default to +26 dB, set when the engine's main output sat near -40 dBFS. Since the engine
// fixes of 2026-11-18 the main output is at its real level (RMS about -20..-30 dBFS, peaks about
// -7..-14 dBFS with a -12 dB DI), and the UI test driver measured the old default driving the plugin
// output to an RMS of +4.5 dBFS -- clipping. 0 dB now; the range allows +-24 dB of trim.
static constexpr double kDefaultOutputDb = 0.0;

// ---- parameter -> NRPN map --------------------------------------------------
// Indexed by EParams. These 8 NRPNs are the ones measured to move the processed amp path.
// Values are 14-bit (0..16383); kCabinet is a 0/1 toggle.
static const int kParamNRPN[kNumNrpnParams] = {
  1284, // kGain
  1283, // kAmpVol
  1286, // kDefinition
  1291, // kTube
  1414, // kTreble -- was 1413, which is Stack/Tonestack/Middle: measured 2026-11-18 (6505 #2,
        //   Guitar DI): 1413 moves 200 Hz-2.5 kHz by ~2.4 dB, 1414 moves 2.5-16 kHz by up to 11 dB
  1295, // kDirectMix
  513,  // kRigVol
  1538, // kCabinet: Stack/Cabinet/[EnableParam] (CabEnabled). 1536 is the cabinet Type, 1537 "Enabled" -- neither
        // changes the sound; 1538 does (2026-11-19: cab off = +18..+35 dB above 5 kHz on Crunch). Until then this
        // parameter sent 1536 and did nothing.
};

// Encode a single NRPN parameter change as on-wire SysEx (matches kwire.py enc_single,
// func 0x0B "WriteSingle", slot 0). 8 bytes.
static inline void EncSingle(uint8_t out[8], int id, int value)
{
  out[0] = 0xF4;
  out[1] = 0x0B;
  out[2] = 0x00;
  out[3] = (uint8_t)((id >> 7) & 0x7F);
  out[4] = (uint8_t)(id & 0x7F);
  out[5] = (uint8_t)((value >> 7) & 0x7F);
  out[6] = (uint8_t)(value & 0x7F);
  out[7] = 0xF7;
}

// ---- helpers ---------------------------------------------------------------

// Test driver input (KERNAMP_TESTINPUT): a mono 16/24-bit PCM WAV as floats; empty on any problem.
static std::vector<float> LoadMonoWav(const char* path)
{
  std::vector<float> out;
  std::ifstream f(path, std::ios::binary);
  std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  if (b.size() < 44 || memcmp(b.data(), "RIFF", 4) != 0) return out;
  size_t i = 12;
  int ch = 1, bits = 16;
  while (i + 8 <= b.size())
  {
    const uint32_t n = b[i + 4] | (b[i + 5] << 8) | (b[i + 6] << 16) | ((uint32_t)b[i + 7] << 24);
    if (!memcmp(&b[i], "fmt ", 4) && i + 24 <= b.size()) { ch = b[i + 10]; bits = b[i + 22]; }
    if (!memcmp(&b[i], "data", 4))
    {
      const size_t step = (size_t)ch * (bits / 8), end = std::min(b.size(), i + 8 + (size_t)n);
      for (size_t k = i + 8; k + step <= end; k += step)
      {
        if (bits == 24) { int32_t v = (b[k] | (b[k + 1] << 8) | (b[k + 2] << 16)); if (v & 0x800000) v -= 0x1000000; out.push_back(v / 8388608.f); }
        else if (bits == 16) out.push_back((int16_t)(b[k] | (b[k + 1] << 8)) / 32768.f);
      }
      break;
    }
    i += 8 + n + (n & 1);
  }
  return out;
}


static inline int32_t ToDsp24(double x)
{
  double v = x * k24BitScale;
  if (v > 8388607.0) v = 8388607.0;
  if (v < -8388608.0) v = -8388608.0;
  return (int32_t)v;
}

static inline sample FromDsp24(int32_t v, double gain)
{
  return (sample)((double)v / k24BitScale * gain);
}


// ---- construction ----------------------------------------------------------

KernAmp::KernAmp(const InstanceInfo& info)
: Plugin(info, MakeConfig(kNumParams, kNumPresets))
{
  // Program list (2026-12-13): REAPER delivers MIDI Program Change to a VST3 as the plug-in's program parameter (the
  // kIsProgramChange one iPlug2 makes when there are presets), not as a MIDI event. The 128 "presets" only exist to give
  // it a list; a program change goes to mPendingProgram like a MIDI one (vst/patches/iplug2-vst3-program-change.patch).
  for (int i = 0; i < kNumPresets; ++i)
    if (IPreset* pPreset = GetPreset(i)) { snprintf(pPreset->mName, sizeof pPreset->mName, "Program %d", i + 1); pPreset->mInitialized = true; }
  // NOTE: nothing heavy here -- no DSP, no threads, never throws (scanner safety).
  kernamp::LoadConfig(mConfig);   // best-effort; leaves mConfig empty if no file yet
  mConfigLoadedOnce = true;
  mSavedConfig = mConfig;
  ApplySettingsFromConfig();

  // Parameters (host automation + MIDI map come for free). Continuous ones display as 0..100 %
  // and map to the NRPN 14-bit range; Cabinet is a bypass toggle. Defaults are neutral -- they are
  // NOT pushed to the engine until the user moves the control (see SyncChangedParams).
  GetParam(kGain)->InitDouble("Gain", 50., 0., 100., 0.1, "%");
  GetParam(kAmpVol)->InitDouble("Amp Volume", 50., 0., 100., 0.1, "%");
  GetParam(kDefinition)->InitDouble("Definition", 50., 0., 100., 0.1, "%");
  GetParam(kTube)->InitDouble("Tube Shape", 50., 0., 100., 0.1, "%");
  GetParam(kTreble)->InitDouble("Treble", 50., 0., 100., 0.1, "%");
  GetParam(kDirectMix)->InitDouble("Direct Mix", 50., 0., 100., 0.1, "%");
  GetParam(kRigVol)->InitDouble("Rig Volume", 100., 0., 100., 0.1, "%");
  GetParam(kCabinet)->InitBool("Cabinet", false);
  GetParam(kOutputGain)->InitGain("Output", kDefaultOutputDb, -24., 24., 0.1);  // frontend trim
  // On: the rig tempo follows the host's tempo (what tempo synced delays / modulation use), and TAP only
  // moves the beat. Off: the rig's own tempo and TAP, as before. Not a rig parameter.
  GetParam(kTempoSync)->InitBool("Tempo Sync", true);
  // Live mode (2026-11-19): saved with the project, not automatable (switching it re-warms the engine)
  GetParam(kLiveMode)->InitBool("Live Mode", false, "", IParam::kFlagCannotAutomate);

  for (int p = 0; p < kNumNrpnParams; ++p) { mLastSent[p] = -1; mRigValue[p].store(-1); }

  // Panel data + rig (cheap file parsing, never throws by design; no threads, no engine -- the engine
  // is claimed and warmed by the first audio block).
  {
    kernamp::RackSettings rs;
    rs.segDir = mConfig.segDir;
    rs.fwDir = mConfig.fwDir;
  rs.model = mConfig.model;
    rs.model = mConfig.model;
    rs.rigPath = mConfig.rigStream;
    mRack.SetPedalLinks(mConfig.pedalLinks);   // SYSTEM > pedal links, a device setting (config.json)
    mRack.SetNames(mConfig.owner, mConfig.deviceName);
    std::string session;   // a project brings its own (UnserializeState)
#if defined(APP_API)
    std::ifstream file(SessionPath(), std::ios::binary);
    session.assign(std::istreambuf_iterator<char>(file), {});
#endif
    mRack.Configure(rs, &session);
    SeedParamsFromModel(false);
  }
  mRack.onMorphShown = [this] { NoteMorphed(); };
  mRack.onSent = [this](int n, int v) {   // audio thread (or the warming one, before the engine plays); the dumps of the test driver too
    if (n < 0) mRingSent = 0;             // a rig: from here on its own values
    for (int p = 0; p < kNumNrpnParams; ++p)
      if (kParamNRPN[p] == n) { mLastSent[p] = v; mRingSent |= 1u << p; }   // written past the host parameter (Morph): see SyncChangedParams
    mNrpnSent.fetch_add(1, std::memory_order_relaxed);
    mLastNrpn.store(n, std::memory_order_relaxed);
    mLastNrpnValue.store(v, std::memory_order_relaxed);
  };
  if (const char* t = getenv("KERNAMP_UITEST"))
  {
    std::ifstream f(t);
    for (std::string line; std::getline(f, line);) if (!line.empty() && line[0] != '#') mUiTest.push_back(line);
    const std::string sp = t;
    mUiTestDir = sp.substr(0, sp.find_last_of('/') + 1);
    mUiTestNext = std::chrono::steady_clock::now() + std::chrono::seconds(2);
  }
  if (const char* w = getenv("KERNAMP_TESTINPUT"))
    mTestInput = LoadMonoWav(w);

#if IPLUG_EDITOR
  mMakeGraphicsFunc = [&]() {
    mDesignH = PLUG_HEIGHT;   // a new editor window always starts as the rack
    mRigMgrLayout = false;
    mRack.Model().SetAmpWithEq(false);   // closed with the Rig Manager open: the rack's pages again
    return MakeGraphics(*this, PLUG_WIDTH, PLUG_HEIGHT, PLUG_FPS, UiScale());
  };

  mLayoutFunc = [&](IGraphics* pGraphics) {
    pGraphics->AttachCornerResizer(EUIResizerMode::Scale, false);
    pGraphics->SetScaleConstraints(0.4f, 2.0f);
    pGraphics->AttachPanelBackground(IColor(255, 12, 12, 13));
    // the panel's UI font: from the plug-in's resources, else the copy compiled into the binary
    if (!pGraphics->LoadFont("Roboto-Regular", ROBOTO_FN))
      pGraphics->LoadFont("Roboto-Regular", const_cast<unsigned char*>(kUiFontData), kUiFontSize);
    // for Thai, which Roboto does not have (names of devices and folders): the system's own
#ifdef OS_WIN
    static const char* kThaiFont = "Leelawadee UI";
#else
    static const char* kThaiFont = "Thonburi";
#endif
    if (!pGraphics->LoadFont("Thai", kThaiFont, ETextStyle::Normal))
      pGraphics->LoadFont("Thai", const_cast<unsigned char*>(kUiFontData), kUiFontSize);
    const IRECT b = pGraphics->GetBounds();

    // The rack front panel: LEDs and LCD follow the panel model, which reads the user's own
    // firmware resources (fwDir) and rig -- see panel/PanelModel.h.
    pGraphics->AttachControl(new kernamp::RackPanel(b.GetFromTop(kernamp::RackPanel::kH), this), kCtrlPanel);

    // Bottom bar: BYOF/BYOR paths, status, and the NRPN debug sender.
    const IRECT bar = b.GetFromBottom(b.H() - kernamp::RackPanel::kH).GetPadded(-6.f);
    const IVStyle kStyle = DEFAULT_STYLE
      .WithColor(kBG, IColor(255, 34, 34, 36))
      .WithColor(kFG, IColor(255, 66, 66, 68))
      .WithColor(kPR, IColor(255, 255, 165, 0))
      .WithColor(kFR, IColor(255, 92, 92, 95))
      .WithColor(kHL, IColor(60, 255, 255, 255))
      .WithLabelText(IText(12.f, COLOR_WHITE))
      .WithValueText(IText(12.f, COLOR_WHITE))
      .WithDrawShadows(false)
      .WithShowLabel(false);
    auto cell = [&](float l, float w) { return IRECT(bar.L + l, bar.T, bar.L + l + w, bar.B); };
    // Every button returns to its idle look after the click: IVButtonControl shows "pressed" from mouse-down
    // until its click animation ends, and an action of our own starts no animation -- so (until
    // 2026-11-19) the buttons stayed orange. The splash animation ends the press.
    auto click = [](std::function<void()> f) { return [f](IControl* c) { SplashClickActionFunc(c); f(); }; };
    pGraphics->AttachControl(new IVButtonControl(cell(0, 130), click([this] { OnLoadUiDataClicked(); }),
      "Import kaos.bin...", kStyle.WithShowLabel(true), true), kCtrlLoadUi);
    // the DSP segment folder: set by the import; this picks another one (e.g. when the import could not take them)
    pGraphics->AttachControl(new IVButtonControl(cell(136, 100), click([this] { OnChooseSegmentsClicked(); }),
      "Segments...", kStyle.WithShowLabel(true), true), kCtrlSegmentsBtn);
    float x = 242.f;
    pGraphics->AttachControl(new IVButtonControl(cell(x, 90), click([this] { OnLoadRigClicked(); }),
      "Rig...", kStyle.WithShowLabel(true), true), kCtrlLoadRig);
    x += 96.f;
    pGraphics->AttachControl(new IVButtonControl(cell(x, 110), click([this] { ToggleRigManager(); }),
      "Rig Manager", kStyle.WithShowLabel(true), true), kCtrlRigMgrBtn);
    x += 116.f;
    pGraphics->AttachControl(new IVButtonControl(cell(x, 90), click([this] { ToggleDspInfo(); }),
      "DSP Info", kStyle.WithShowLabel(true), true), kCtrlDspInfoBtn);
    x += 96.f;
    // status: engine state, firmware version, DSP load (the NRPN debug sender was removed 2026-11-19)
    // Settings (a menu until 2026-12-27): audio, outputs, MIDI, window size
    pGraphics->AttachControl(new IVButtonControl(cell(x, 90), click([this] { ToggleSettings(); }),
      "Settings", kStyle.WithShowLabel(true), true), kCtrlSettingsBtn);
    x += 96.f;
    // Live mode (2026-11-19): the "Live Mode" parameter
    pGraphics->AttachControl(new IVButtonControl(cell(x, 90), click([this] { ToggleLiveMode(); }),
      "Live: Off", kStyle.WithShowLabel(true), true), kCtrlLiveBtn);
    x += 96.f;
    float statusL = x;
#ifdef KERNAMP_RIGMANAGER_NET
    // Rig Manager network device: off until turned on here (per instance, not saved; 2026-11-19)
    pGraphics->AttachControl(new IVButtonControl(cell(x, 120), click([this] { ToggleRmLink(); }),
      "RM Link: Off", kStyle.WithShowLabel(true), true), kCtrlRmLinkBtn);
    statusL = x + 128.f;
#endif
    // effect buttons I-IIII (2026-11-21): the Remote / Stage keys the rack panel lacks (panel/EffectButtonsView.h)
    pGraphics->AttachControl(new kernamp::EffectButtonsView(cell(statusL, 184), mRack, [this] { FlushPanelWrites(); RedrawPanel(); }),
                             kCtrlFxButtons);
    statusL += 192.f;
    pGraphics->AttachControl(new ITextControl(cell(statusL, bar.W() - statusL), "not configured",
      IText(13.f, IColor(255, 200, 204, 210), nullptr, EAlign::Near)), kCtrlStatus);

    // Rig manager: the rig folder as a list over the rack panel (Rig Manager button toggles it)
    auto* rigMgr = new kernamp::RigManagerView(b.GetFromTop(kernamp::RackPanel::kH), mRack, [this]() { SetRigMgrLayout(false); RedrawPanel(); });
    pGraphics->AttachControl(rigMgr, kCtrlRigMgr);
    rigMgr->Hide(true);
    // DSP info: firmware / program / engine / registers, over the panel (DSP Info button)
    auto* dspInfo = new kernamp::DspInfoView(b.GetFromTop(kernamp::RackPanel::kH), mRack,
      [this](const std::string& model) {   // switch MK1 / MK2: stored, engine re-warmed
        mConfig.model = model;
        StoreConfig();
        RequestRewarm();
      },
      [this]() { RedrawPanel(); });
    pGraphics->AttachControl(dspInfo, kCtrlDspInfo);
    dspInfo->Hide(true);
    auto* settings = new kernamp::SettingsView(b.GetFromTop(kernamp::RackPanel::kH), {"Audio", "Outputs", "MIDI", "Display"},
      [this](int section) { return SettingRows(section); }, [this]() { RedrawPanel(); });
    pGraphics->AttachControl(settings, kCtrlSettings);
    settings->Hide(true);

    UpdateStatusText();
    UpdateRmLinkButton();
    UpdateLiveButton();
  };
#endif
}

// "RM Link": this instance becomes the Rig Manager network device (net/RmLink.h), and on macOS a USB stick with its rigs in Rig Manager
// on the same computer (net/RigStick.h). Off by default
// (owner, 2026-11-19): several instances must not all announce themselves, and Rig Manager writes an
// autobackup of the device every time one connects. Turning it on here turns it off in the instance
// that had it (one device per process).
void KernAmp::ToggleRmLink()
{
#ifdef KERNAMP_RIGMANAGER_NET
  const std::string config = kernamp::GetConfigPath();
  if (!mRmLink) mRmLink = std::make_unique<kernamp::RmLink>(this, config.substr(0, config.find_last_of("\\/") + 1) + "Rig Manager");
  mRmLink->SetEnabled(!mRmLink->Enabled());
  UpdateRmLinkButton();
  UpdateStatusText();
#endif
}

void KernAmp::UpdateRmLinkButton()
{
#ifdef KERNAMP_RIGMANAGER_NET
  IGraphics* g = GetUI();
  auto* b = g ? dynamic_cast<IVButtonControl*>(g->GetControlWithTag(kCtrlRmLinkBtn)) : nullptr;
  if (!b) return;
  const bool on = mRmLink && mRmLink->Enabled();
  const char* want = on ? "RM Link: On" : "RM Link: Off";
  if (strcmp(b->GetLabelStr(), want) != 0)
  {
    b->SetLabelStr(want);
    b->SetColor(kFG, on ? IColor(255, 40, 110, 66) : IColor(255, 66, 66, 68));   // kFG = the face (kBG is hidden)
    b->SetDirty(false);
  }
#endif
}

void KernAmp::ToggleDspInfo()
{
  IGraphics* g = GetUI();
  if (!g) return;
  auto* v = dynamic_cast<kernamp::DspInfoView*>(g->GetControlWithTag(kCtrlDspInfo));
  if (!v) return;
  if (auto* rm = g->GetControlWithTag(kCtrlRigMgr)) { rm->Hide(true); SetRigMgrLayout(false); }
  if (auto* st = g->GetControlWithTag(kCtrlSettings)) st->Hide(true);
  if (v->IsHidden()) v->Open();
  else v->Hide(true);
  RedrawPanel();
}

void KernAmp::ToggleSettings()
{
  IGraphics* g = GetUI();
  IControl* v = g ? g->GetControlWithTag(kCtrlSettings) : nullptr;
  if (!v) return;
  if (auto* rm = g->GetControlWithTag(kCtrlRigMgr)) { rm->Hide(true); SetRigMgrLayout(false); }
  if (auto* di = g->GetControlWithTag(kCtrlDspInfo)) di->Hide(true);
  v->Hide(!v->IsHidden());
  RedrawPanel();
}

#if defined(APP_API) && !defined(OS_WIN)
bool KernAmp::OnHostRequestingPreferences()
{
  IGraphics* g = GetUI();
  auto* v = g ? dynamic_cast<kernamp::SettingsView*>(g->GetControlWithTag(kCtrlSettings)) : nullptr;
  if (!v) return false;
  if (v->IsHidden()) ToggleSettings();
  v->ShowSection(0);
  return true;
}
#endif

#ifdef OS_MAC
float KernAmpScaleForScreen(int w, int h);   // ScreenFit.mm
static float ScaleForScreen(int w, int h) { return KernAmpScaleForScreen(w, h); }
#else
static float ScaleForScreen(int w, int h) { return GetScaleForScreen(w, h); }
#endif

// Rig Manager is a full librarian view (sidebar, table, details, effect chain), so it does not fit the 1400 x 392 panel:
// opening it makes the window taller, closing it gives the rack size back (owner, 2026-12-17). Only the design height
// changes (width stays 1400, so the scale is kept; it is lowered if the taller window would not fit the screen). The
// bottom bar moves down with the new bottom edge, the rack panel is hidden under the view.
static constexpr int kRigMgrDesignH = 884 + 80;   // the knob area grew by 80 (all knobs of a module on one page, 2026-12-18)

void KernAmp::SetRigMgrLayout(bool open)
{
  IGraphics* g = GetUI();
  if (!g || open == mRigMgrLayout) return;
  mRigMgrLayout = open;
  mRack.Model().SetAmpWithEq(open);
  const int oldH = mDesignH, newH = open ? kRigMgrDesignH : PLUG_HEIGHT;
  float s = g->GetDrawScale();
  if (open)
  {
    mScaleBeforeRigMgr = s;
    s *= ScaleForScreen((int)(PLUG_WIDTH * s), (int)(newH * s));
  }
  else if (mScaleBeforeRigMgr > 0.f) s = mScaleBeforeRigMgr;
  else s = UiScale();
  mDesignH = newH;
  g->Resize(PLUG_WIDTH, newH, s);
  const float dy = (float)(newH - oldH);
  static const int kBarTags[] = {kCtrlLoadUi, kCtrlSegmentsBtn, kCtrlLoadRig, kCtrlRigMgrBtn, kCtrlDspInfoBtn, kCtrlSettingsBtn,
                                 kCtrlLiveBtn, kCtrlRmLinkBtn, kCtrlFxButtons, kCtrlStatus};
  for (int tag : kBarTags)
    if (IControl* c = g->GetControlWithTag(tag)) c->SetTargetAndDrawRECTs(c->GetRECT().GetTranslated(0.f, dy));
  const float barH = (float)PLUG_HEIGHT - kernamp::RackPanel::kH;
  if (IControl* p = g->GetControlWithTag(kCtrlPanel)) { p->Hide(open); p->SetDirty(false); }
  if (IControl* v = g->GetControlWithTag(kCtrlRigMgr))
    v->SetTargetAndDrawRECTs(IRECT(0.f, 0.f, (float)PLUG_WIDTH, open ? newH - barH : kernamp::RackPanel::kH));
  // The window background was attached at the rack size: without this the part below it is never painted (a magenta bar, 2026-12-18)
  if (IControl* bgc = g->GetBackgroundControl()) bgc->SetTargetAndDrawRECTs(g->GetBounds());
  g->SetAllControlsDirty();
}

void KernAmp::ToggleRigManager()
{
  IGraphics* g = GetUI();
  if (!g) return;
  auto* v = dynamic_cast<kernamp::RigManagerView*>(g->GetControlWithTag(kCtrlRigMgr));
  if (!v) return;
  for (int tag : {kCtrlDspInfo, kCtrlSettings})
    if (auto* c = g->GetControlWithTag(tag)) c->Hide(true);
  if (v->IsHidden()) { SetRigMgrLayout(true); v->Open(); }
  else { v->Hide(true); SetRigMgrLayout(false); }
  RedrawPanel();
}

KernAmp::~KernAmp()
{
  SaveSession();
  mRack.Release();
}

// The standalone app has no project to keep the device's settings and locks in: a file beside config.json
std::string KernAmp::SessionPath()
{
  const std::string config = kernamp::GetConfigPath();
  return config.substr(0, config.find_last_of("\\/") + 1) + "session.txt";
}

void KernAmp::SaveSession()
{
#if defined(APP_API)
  std::ofstream(SessionPath(), std::ios::binary | std::ios::trunc) << mRack.Session();
#endif
}

// The VST3 wrapper builds its own parameter objects (what the host reads with getParamNormalized, shows,
// automates and may send back to the processor) in initialize(), AFTER the constructor -- from each
// parameter's DEFAULT, not its value. The constructor seeds the mirrored params from the rig without telling
// a host (there is none yet), so until 2026-11-19 the first rig of a freshly inserted instance had the host
// believing Gain 50 %, Amp Volume 50 %, Rig Volume 100 %... while the plugin held the rig's values (6505 #2:
// Gain 70 %, Amp Volume 42 %, Rig Volume 50 %). Every later rig load seeds with SendParameterValueFromUI,
// and a project reopen ends in SetState -> UpdateParams, both of which update the host's copy: only the
// first rig was affected. Anything the host sends back from its copy is a real change that SyncChangedParams
// plays (measured with the rack_e2e harness by sending the defaults to the DSP: Rig Volume 100 % instead of the rig's 0 dB is
// +11.6 dB on 6505 #2 with a -12 dB DI, all the defaults together +8.3 dB). Suspected cause of "the level
// does not match the rig on the first load" (2026-11-19), not reproduced in a host: the stale copy follows
// from the code, whether and when a host sends it back is up to the host. initialize() calls this right
// after building those objects (VST3 single component: IPlugVST3::initialize, after
// IPlugVST3ControllerBase::Initialize -- nothing calls it earlier): copy the seeded values in.
void KernAmp::OnHostIdentified()
{
#if defined(VST3_API)
  UpdateParams(this, GetBypassed() ? 1 : 0);
#endif
}

// ---- engine (kernamp::RackEngine) ------------------------------------------

void KernAmp::ToggleLiveMode()
{
  const double v = GetParam(kLiveMode)->Bool() ? 0.0 : 1.0;
  GetParam(kLiveMode)->Set(v);
  SendParameterValueFromUI(kLiveMode, v);   // the host saves it with the project
  UpdateLiveButton();
}

void KernAmp::UpdateLiveButton()
{
  IGraphics* g = GetUI();
  if (!g) return;
  if (auto* c = dynamic_cast<IVButtonControl*>(g->GetControlWithTag(kCtrlLiveBtn)))
  {
    const bool on = GetParam(kLiveMode)->Bool();
    const char* want = on ? "Live: On" : "Live: Off";
    if (strcmp(c->GetLabelStr(), want) != 0)
    {
      c->SetLabelStr(want);
      c->SetColor(kFG, on ? IColor(255, 40, 110, 66) : IColor(255, 66, 66, 68));   // kFG = the face (kBG is hidden)
      c->SetDirty(false);   // redraw with the new colour now
    }
  }
}

void KernAmp::RequestRewarm(bool keepRig)
{
  kernamp::RackSettings rs;
  rs.segDir = mConfig.segDir;
  rs.fwDir = mConfig.fwDir;
  rs.model = mConfig.model;
  rs.rigPath = mConfig.rigStream;
  if (keepRig) mRack.Rebuild(rs);
  else mRack.Configure(rs);  // tears the old engine down; the next audio block warms a new one
  SeedParamsFromModel(true);
  RedrawPanel();
}

// ---- window size ----------------------------------------------------------------
// The whole UI scales (vector panel, LCD texture, controls). "auto": 1.3x where the screen has room -- at 1x
// the LCD's 416 dots are under one point each and the dot matrix is hard to see -- shrunk to fit smaller
// screens. A fixed factor from Settings > Display is kept in the config (all instances, next start too).
float KernAmp::UiScale()
{
  if (mConfig.uiScale != "auto")
  {
    const float f = (float)std::atof(mConfig.uiScale.c_str());
    if (f >= 0.4f && f <= 3.0f) return f;
  }
  const float kPreferred = 1.3f;
  return kPreferred * ScaleForScreen((int)(PLUG_WIDTH * kPreferred), (int)(PLUG_HEIGHT * kPreferred));
}

// The file is shared by all instances: only what this one changed goes in, not the state it was opened with
void KernAmp::StoreConfig()
{
  using C = kernamp::Config;
  C file = mConfig;
  kernamp::LoadConfig(file);
  for (auto f : {&C::segDir, &C::rigStream, &C::model, &C::fwDir, &C::uiScale, &C::pedalLinks, &C::midiChannel, &C::inputChannel, &C::returnInput, &C::sendOutput, &C::latchPedal, &C::tapTuner, &C::owner, &C::deviceName})
    if (mConfig.*f != mSavedConfig.*f) file.*f = mConfig.*f;
  kernamp::SaveConfig(file);
  mSavedConfig = mConfig;
}

void KernAmp::ApplySettingsFromConfig()
{
  const int ch = std::atoi(mConfig.midiChannel.c_str());
  mMidiChan.store(ch >= 0 && ch <= 16 ? ch : 0, std::memory_order_relaxed);
  auto channel = [](const std::string& s) { return std::clamp(std::atoi(s.c_str()), 1, 16) - 1; };
  mInputSel.store(channel(mConfig.inputChannel), std::memory_order_relaxed);
#if defined(APP_API)
  mReturnSel.store(channel(mConfig.returnInput), std::memory_order_relaxed);
  mSendSel.store(channel(mConfig.sendOutput), std::memory_order_relaxed);
#endif
  mRack.SetLatchPedal(mConfig.latchPedal == "1");
}

KernAmp::Jacks KernAmp::UsedJacks() const
{
  int ins = 2, outs = 2;
#if defined(APP_API)
  int first;
  KernAmpAppInputs(first, ins);
  KernAmpAppOutputs(first, outs);
#endif
  Jacks j{mInputSel.load(std::memory_order_relaxed), mReturnSel.load(std::memory_order_relaxed), mSendSel.load(std::memory_order_relaxed), outs};
  if (j.guitar >= ins) j.guitar = 0;
  if (j.ret >= ins || j.ret == j.guitar) j.ret = j.guitar ? 0 : 1;
  if (j.send >= outs) j.send = 1;
  return j;
}

// The Settings page, section by section (0 Audio, 1 Outputs, 2 MIDI, 3 Display, as given to SettingsView)
std::vector<kernamp::SettingRow> KernAmp::SettingRows(int section)
{
  std::vector<kernamp::SettingRow> rows;
  auto store = [this](std::string kernamp::Config::* field, const std::string& value) {
    mConfig.*field = value;
    ApplySettingsFromConfig();
    StoreConfig();
  };
#if defined(APP_API) && defined(OS_WIN)
  auto preferences = [&](const char* label, const char* hint) {   // iPlug2's standalone Preferences dialog
    rows.push_back({label, hint, {"Open Preferences..."}, -1, [](int) { KernAmpOpenAppPreferences(); }});
  };
#elif defined(APP_API)
  std::string chosen;   // what the last devices() found chosen
  auto devices = [&](const char* label, const char* hint, int what) {
    std::vector<std::string> names;
    KernAmpDevices(what, names, chosen);
    const size_t now = std::find(names.begin(), names.end(), chosen) - names.begin();
    const bool rate = what == kAppSampleRate, device = !rate && what != kAppBufferSize, gone = now == names.size();
    if (gone) names.push_back(chosen);
    auto shown = names;
    for (auto& n : shown)
    {
      char khz[24];
      snprintf(khz, sizeof khz, "%g kHz", std::atoi(n.c_str()) / 1000.0);
      if (rate) n = khz;
      else if (n == "off") n = "Off";   // iPlug2's names for these three
      else if (n == "virtual input") n = "To KernAmp (a port for other programs)";
      else if (n == "virtual output") n = "From KernAmp (a port for other programs)";
    }
    if (gone && device) shown.back() += "  (not connected)";
    rows.push_back({label, hint, shown, (int)now, [=](int n) { KernAmpChooseDevice(what, names[(size_t)n]); }, device || names.size() > 11});
  };
#endif
  if (section == 0)
  {
#if defined(APP_API) && defined(OS_WIN)
    preferences("Audio device", "Interface, sample rate and buffer size.");
#elif defined(APP_API)
    devices("Input device", "", kAppAudioIn);
    const std::string in = chosen;
    devices("Output device", "", kAppAudioOut);
    if (in != chosen) rows.back().hint = "Not the input device: two devices run on two clocks, which can click now and then.";
    devices("Sample rate", "", kAppSampleRate);
    devices("Buffer size", "", kAppBufferSize);
#endif
#if defined(APP_API)
    auto channels = [](void (*open)(int&, int&)) {   // with the numbers they have on the interface
      int first, count;
      open(first, count);
      std::vector<std::string> v;
      for (int n = 1; n <= std::max(count, 2); ++n) v.push_back(std::to_string(first + n));
      return v;
    };
    auto inputs = [this, store](int guitar, int ret) {
      mConfig.inputChannel = std::to_string(guitar + 1);
      store(&kernamp::Config::returnInput, std::to_string(ret + 1));
    };
    const Jacks io = UsedJacks();   // the two inputs are never the same one: they change places
    rows.push_back({"Guitar input", "", channels(KernAmpAppInputs), io.guitar, [=](int n) { inputs(n, n == io.ret ? io.guitar : io.ret); }});
    rows.push_back({"Return input", "Profiling: from your amplifier (microphone or line). Also effect loops, reamping, Alternative Input.",
                    channels(KernAmpAppInputs), io.ret, [=](int n) { inputs(n == io.guitar ? io.ret : io.guitar, n); }});
    rows.push_back({"Send output", "Profiling: to your amplifier, in PROFILER mode only.", channels(KernAmpAppOutputs), io.send,
                    [store](int n) { store(&kernamp::Config::sendOutput, std::to_string(n + 1)); }});
#else
    rows.push_back({"Guitar input", "The other input is Return / Alternative Input.", {"Input 1 (L)", "Input 2 (R)"}, UsedJacks().guitar,
                    [store](int n) { store(&kernamp::Config::inputChannel, n ? "2" : "1"); }});
#endif
  }
  else if (section == 1)   // of this instance, kept in the project
  {
    int first = 0, outs = 0;
#if defined(APP_API)
    KernAmpAppOutputs(first, outs);
#endif
    if (outs < 4)
      rows.push_back({"Plug-in output", "Volume, EQ and source of each one: the OUTPUT pages.", {"Main Out", "Monitor Out", "Direct Out / Send", "Headphones"},
                      std::max(mRack.PlugOutput(), 0), [this](int n) { mRack.SetPlugOutput(n); }});
    else   // an audio interface with more than two outputs: each pair plays one
      for (int p = 0; p < kernamp::RackEngine::kOutPairs && 2 * p + 1 < outs; ++p)
        rows.push_back({"Output " + std::to_string(first + 2 * p + 1) + "-" + std::to_string(first + 2 * p + 2), "",
                        {"Off", "Main Out", "Monitor Out", "Direct Out / Send", "Headphones"}, mRack.PlugOutput(p) + 1,
                        [this, p](int n) { mRack.SetPlugOutput(n - 1, p); }});
  }
  else if (section == 2)
  {
#if defined(APP_API) && defined(OS_WIN)
    preferences("MIDI device", "The foot controller's MIDI input.");
#elif defined(APP_API)
    devices("MIDI input", "The foot controller.", kAppMidiIn);
    devices("MIDI output", "Gets the Program Changes of the performance slots (SYSTEM pages).", kAppMidiOut);
#endif
    std::vector<std::string> channels = {"Omni"};
    for (int n = 1; n <= 16; ++n) channels.push_back(std::to_string(n));
    rows.push_back({"MIDI channel", "Omni: all channels.", channels, mMidiChan.load(),
                    [store](int n) { store(&kernamp::Config::midiChannel, std::to_string(n)); }});
    rows.push_back({"Pedal switches", "Momentary: 127 pressed, 0 released.   Latching: 127 and 0 on alternate presses.", {"Momentary", "Latching"},
                    mConfig.latchPedal == "1" ? 1 : 0, [store](int n) { store(&kernamp::Config::latchPedal, n ? "1" : "0"); }});
    static const std::vector<std::string> kHolds = {"0", "1.5", "2", "2.5", "3"};
    rows.push_back({"Hold TAP for the tuner", "MIDI CC 30. The next press goes back. The pedal has to send 0 when it is released.",
                    {"Off", "1.5 s", "2 s", "2.5 s", "3 s"}, (int)(std::find(kHolds.begin(), kHolds.end(), mConfig.tapTuner) - kHolds.begin()) % 5,
                    [store](int n) { store(&kernamp::Config::tapTuner, kHolds[(size_t)n]); }});
  }
  else
  {
    static const std::vector<std::string> kSizes = {"auto", "0.5", "0.6", "0.7", "0.8", "0.9", "1", "1.15", "1.3", "1.5", "1.75", "2"};
    rows.push_back({"Window size", "Auto fits the screen.",
                    {"Auto", "50 %", "60 %", "70 %", "80 %", "90 %", "100 %", "115 %", "130 %", "150 %", "175 %", "200 %"},
                    (int)(std::find(kSizes.begin(), kSizes.end(), mConfig.uiScale) - kSizes.begin()),
                    [this](int n) {
                      mConfig.uiScale = kSizes[(size_t)n];
                      StoreConfig();
                      if (IGraphics* g = GetUI()) g->Resize(PLUG_WIDTH, mDesignH, UiScale());
                    }});
  }
  return rows;
}

#if IPLUG_EDITOR
// The host resized the window (a drag in the DAW, or its answer to Settings > Display): the layout is fixed at
// PLUG_WIDTH x PLUG_HEIGHT design units, so a window size is a scale. iPlug2's default would make the window
// size the new design size at scale 1, which stretches the bottom bar and leaves the panel alone.
void KernAmp::OnParentWindowResize(int width, int height)
{
  IGraphics* g = GetUI();
  if (!g || width <= 0 || height <= 0) return;
  const float pws = g->GetPlatformWindowScale();
  const float s = std::min(width / (pws * PLUG_WIDTH), height / (pws * mDesignH));
  g->Resize(PLUG_WIDTH, mDesignH, std::clamp(s, 0.4f, 2.0f), false);
}

bool KernAmp::ConstrainEditorResize(int& w, int& h) const
{
  // the width decides; the height follows the layout's aspect (also for the design size IGraphics passes)
  const int w0 = w, h0 = h;
  const double s = std::clamp((double)w / PLUG_WIDTH, 0.4, 2.0);
  w = (int)std::lround(PLUG_WIDTH * s);
  h = (int)std::lround(mDesignH * s);
  return w == w0 && h == h0;
}
#endif

// ---- project state ---------------------------------------------------------------
// Until 2026-11-19 the state was iPlug2's default (the parameters only, 9 doubles), and the rig came from
// config.json -- one file for every instance, so with several instances all of them came back with the rig
// the last one had loaded, and every panel edit not stored into the rig file was lost with the project.
// Now: magic, version, this instance's rig path, its panel edits (nrpn -> value, what STORE would write),
// then the parameters. A state without the magic is the old layout (its first 4 bytes are the low half of
// the first parameter's double, which matching the magic by chance is a 1 in 2^32 event). The VST3 wrapper
// writes its bypass flag after whatever SerializeState wrote and reads it at the position
// UnserializeState returns.
namespace {
constexpr int32_t kStateMagic = 0x5A504832;   // "ZPH2"
constexpr int32_t kStateVersion = 5;          // 1: rig path; 2: + panel edits; 3: the Cabinet parameter means
                                              // something (1538); before, its saved value is not a choice;
                                              // 4: + the Live Mode parameter (kNumParams params; before: 10);
                                              // 5: + RackEngine::Session, after the edits
constexpr int kPreLiveStateParams = 10;       // kGain .. kTempoSync, the layout before kLiveMode
constexpr int kLegacyStateParams = 9;         // kGain .. kOutputGain, the layout before kTempoSync
}

bool KernAmp::SerializeState(IByteChunk& chunk) const
{
  const std::string& cur = mRack.Settings().rigPath;
  // a performance slot ("perf:...") or a Rig Manager preview ("preview:...") is not a file; the config field
  // keeps the last rig file (the edits belong to the slot / preview rig: a slot's are in Session, a preview's are not kept)
  const bool perf = !kernamp::RackEngine::IsFilePath(cur);
  const std::string rig = perf ? mConfig.rigStream : cur;
  chunk.Put(&kStateMagic);
  chunk.Put(&kStateVersion);
  chunk.PutStr(rig.c_str());
  const int32_t nEdits = perf ? 0 : (int32_t)mRack.Model().Edits().size();
  chunk.Put(&nEdits);
  if (!perf)
    for (const auto& e : mRack.Model().Edits())
    {
      const int32_t n = e.first, v = e.second;
      chunk.Put(&n);
      chunk.Put(&v);
    }
  chunk.PutStr(mRack.Session(true).c_str());
  return SerializeParams(chunk);
}

int KernAmp::UnserializeState(const IByteChunk& chunk, int startPos)
{
  int32_t magic = 0, version = 0;
  int pos = chunk.Get(&magic, startPos);
  if (pos < 0 || magic != kStateMagic)
  {
    // the old layout: the parameters there were, nothing else (the rig stays what config.json said)
    pos = startPos;
    ENTER_PARAMS_MUTEX
    for (int p = 0; p < kLegacyStateParams && pos >= 0; ++p)
    {
      double v = 0.0;
      pos = chunk.Get(&v, pos);
      if (pos >= 0) GetParam(p)->Set(v);
    }
    OnParamReset(kPresetRecall);
    LEAVE_PARAMS_MUTEX
    // Builds before 2026-11-18 did not seed the mirrored params from the rig, so their projects saved the
    // constructor defaults there (Gain 50 %, ..., Rig Volume 100 %, Cabinet off), not values anyone chose.
    // Since priming plays every param that differs from the rig (SyncChangedParams, 2026-11-19), such a project
    // came back off on its first rig (Rig Volume 100 %: +11.6 dB on 6505 #2, -12 dB DI) and right again after
    // any rig change, which re-seeds from the new rig. Exactly that signature -- every mirrored param at its
    // default -- is replaced by the loaded rig's values; anything else is kept and played, as a deliberate
    // setting (the 2026-11-19 priming fix). The Output trim is not a rig parameter and is kept either way.
    bool unseeded = true;
    for (int p = 0; p < kNumNrpnParams; ++p) unseeded &= GetParam(p)->Value() == GetParam(p)->GetDefault();
    if (unseeded) SeedParamsFromModel(false);
    // the Cabinet parameter did nothing in these builds (it sent 1536): the rig's own cabinet switch
    GetParam(kCabinet)->Set(mRack.Model().Value(kParamNRPN[kCabinet], 1) ? 1.0 : 0.0);
    return pos;
  }
  pos = chunk.Get(&version, pos);
  WDL_String rig;
  if (pos >= 0) pos = chunk.GetStr(rig, pos);
  std::map<int, int> edits;
  if (pos >= 0 && version >= 2)
  {
    int32_t count = 0;
    pos = chunk.Get(&count, pos);
    for (int32_t i = 0; i < count && pos >= 0; ++i)
    {
      int32_t n = 0, v = 0;
      pos = chunk.Get(&n, pos);
      if (pos >= 0) pos = chunk.Get(&v, pos);
      if (pos < 0 || (version >= 5 && n >= 16000 && n < 16384)) continue;   // the device's settings are in the session
      edits[n] = kernamp::RackEngine::IsVolume(n) ? kernamp::RackEngine::VolumeNow(v) : v;
    }
  }
  WDL_String session;   // before version 5: a new device
  if (pos >= 0 && version >= 5) pos = chunk.GetStr(session, pos);
  if (pos < 0) return pos;
  mRack.DropPendingRig();   // one chosen just before that would replace the project's

  // The rig first, then its edits, then the parameters: the mirrored ones (Gain, Treble...) end up with the
  // saved values, as when the constructor loaded the rig and the host restored the parameters. A rig file
  // that is gone keeps the current rig and drops the edits (they were made to the other rig). No
  // SaveConfig: config.json stays the default for new instances. Seed without notifying the host (this is
  // the host restoring, not the user editing). The engine is rebuilt only when it must be: another rig or session, or
  // the current one carrying edits other than the saved ones. Before the first audio block (opening a
  // project) there is no engine yet and Configure is just file parsing.
  const std::string path = rig.Get();
  const bool exists = !path.empty() && std::ifstream(path, std::ios::binary).good();
  const std::string cur = kernamp::RackEngine::IsFilePath(mRack.Settings().rigPath) ? mRack.Settings().rigPath : mConfig.rigStream;
  // compared by value: an edit turned back to the rig's own value is no longer in the model's edit list
  bool foreign = false;   // the current rig carries a change the saved state does not have
  for (const auto& kv : mRack.Model().Edits())
  {
    const auto it = edits.find(kv.first);
    if (it == edits.end() ? true : it->second != kv.second) { foreign = true; break; }
  }
  if ((exists && (path != cur || foreign)) || mRack.Session(true) != session.Get())
  {
    if (exists) mConfig.rigStream = path;
    kernamp::RackSettings rs = mRack.Settings();
    rs.segDir = mConfig.segDir;
    rs.fwDir = mConfig.fwDir;
    rs.model = mConfig.model;
    rs.rigPath = exists ? path : cur;
    const std::string text = session.Get();
    mRack.Configure(rs, &text);
    SeedParamsFromModel(false);
  }
  mImportNote = exists || path.empty() ? "" : "the project's rig is not there: " + path;   // until 2026-12-26 it played another one without a word
  if (exists)
  {
    bool missing = false;
    for (const auto& kv : edits) missing |= mRack.Model().Value(kv.first, -1) != kv.second;
    if (missing)
    {
      // written like a panel change (an edit: STORE writes it, the rig shows as changed), not undoable;
      // reaches the DSP through the ring once the engine has loaded the rig. NRPNs a host parameter
      // mirrors are left to that parameter (restored below), without telling the host.
      mRack.Model().ApplyValues(std::vector<std::pair<int, int>>(edits.begin(), edits.end()), false);
      mRack.Flush([](int nrpn, int) {
        for (int p = 0; p < kNumNrpnParams; ++p)
          if (kParamNRPN[p] == nrpn) return true;
        return false;
      });
    }
    RedrawPanel();
  }
  // The parameters this version saved -- not iPlug2's UnserializeParams, which reads as many as there are now:
  // a state from before kLiveMode has 10, and the VST3 wrapper's bypass flag follows right after them.
  {
    const int count = version >= 4 ? (int)kNumParams : kPreLiveStateParams;
    ENTER_PARAMS_MUTEX
    for (int p = 0; p < count && pos >= 0; ++p)
    {
      double v = 0.0;
      pos = chunk.Get(&v, pos);
      if (pos >= 0) GetParam(p)->Set(v);
    }
    OnParamReset(kPresetRecall);
    LEAVE_PARAMS_MUTEX
  }
  // Before state version 3 the Cabinet parameter sent the cabinet Type (1536), which changes nothing, so the
  // value saved for it was never a choice -- mostly the constructor's "off". Restored as is it would now switch
  // every old project's cabinet off; it takes the rig's own value instead.
  if (version < 3)
  {
    const int v = mRack.Model().Value(kParamNRPN[kCabinet], 1);
    GetParam(kCabinet)->Set(v ? 1.0 : 0.0);
  }
  // The saved rig is gone (2026-11-19): its mirrored values (Gain, Rig Volume...) were set for that rig, not
  // for the one that stays loaded, and priming would play them on it -- that rig's own values instead.
  if (!exists) SeedParamsFromModel(false);
  return pos;
}

void KernAmp::OnLoadRigClicked()
{
  IGraphics* g = GetUI();
  if (!g) return;
  WDL_String fileName, path;
  g->PromptForFile(fileName, path, EFileAction::Open, "kipr krig stream");
  if (fileName.GetLength() == 0) return;   // cancelled
  mConfig.rigStream = fileName.Get();
  StoreConfig();
  RequestRewarm(false);
}

void KernAmp::OnLoadUiDataClicked()
{
  // One step from the user's own update file (kaos.bin): unpacked next to the config, DSP segments and factory rigs
  // extracted, the folders set; the engine re-warms. If the update gave no segments and none are set yet, ask for
  // a folder right away.
  IGraphics* g = GetUI();
  if (!g) return;
  WDL_String fileName, path;
  g->PromptForFile(fileName, path, EFileAction::Open, "bin");
  if (fileName.GetLength() == 0) return;   // cancelled
  ImportKaos(fileName.Get());
  if (!mConfig.fwDir.empty() && kernamp::CountSegmentFiles(mConfig.segDir) == 0) OnChooseSegmentsClicked();
}

void KernAmp::OnChooseSegmentsClicked()
{
  IGraphics* g = GetUI();
  if (!g) return;
  WDL_String dir(mConfig.segDir.c_str());
  g->PromptForDirectory(dir);
  if (dir.GetLength() == 0) return;   // cancelled
  if (!SetSegmentFolder(dir.Get()))
  {
    mImportNote = std::string("No DSP segment files (seg*.p24) in ") + dir.Get();
    UpdateStatusText();
  }
}

bool KernAmp::SetSegmentFolder(const std::string& folder)
{
  std::string dir = folder;
  while (dir.size() > 1 && (dir.back() == '/' || dir.back() == '\\')) dir.pop_back();   // dialogs end it with a separator
  const int n = kernamp::CountSegmentFiles(dir);
  if (n == 0) return false;
  mConfig.segDir = dir;
  StoreConfig();
  mImportNote = std::to_string(n) + " DSP segment files in " + dir;
  RequestRewarm();
  UpdateStatusText();
  return true;
}

void KernAmp::ImportKaos(const std::string& kaosPath)
{
  std::string base = kernamp::GetConfigPath();
  base = base.substr(0, base.find_last_of("\\/"));
  kernamp::ImportResult r;
  std::string err;
  if (!kernamp::ImportUpdate(kaosPath, base, r, err))
  {
    mImportNote = "Import failed: " + err;
    UpdateStatusText();
    return;
  }
  // An OS whose files cannot be read yet (14.2.4's were stored in a new way): the one in use stays, without it no rig plays
  if (kernamp::FirmwareUi fw; !mConfig.fwDir.empty() && !fw.load(r.fwDir, err))
  {
    mImportNote = "OS " + r.version + " does not work with this KernAmp yet; the one before stays in use (" + err + ")";
    UpdateStatusText();
    return;
  }
  mConfig.fwDir = r.fwDir;
  if (!r.segDir.empty()) mConfig.segDir = r.segDir;
  std::ifstream rigFile(mConfig.rigStream, std::ios::binary);
  if ((mConfig.rigStream.empty() || !rigFile) && !r.firstRig.empty()) mConfig.rigStream = r.firstRig;
  StoreConfig();
  mImportNote = "Firmware " + r.version + " imported: " + std::to_string(r.segments) + " DSP segments, " + std::to_string(r.rigs) + " factory rigs" +
                (r.engineVersion ? "" : " -- the engine is only verified with 14.2.1 / 14.2.2 / 14.2.4") +
                (kernamp::CountSegmentFiles(mConfig.segDir) > 0 ? ""
                 : ". No DSP segments (" + r.segError + "): choose a segment folder (Segments...)");
  RequestRewarm();
  UpdateStatusText();
}

void KernAmp::RedrawPanel()
{
  if (IGraphics* g = GetUI())
    for (int tag : {kCtrlPanel, kCtrlRigMgr})   // the one that is open: MIDI, the host and the DSP change both
      if (IControl* c = g->GetControlWithTag(tag); c && !c->IsHidden()) c->SetDirty(false);
}

// ---- front panel <-> engine ---------------------------------------------------

// Start the mirrored host params at the rig's values, so the first (priming) pass of
// SyncChangedParams captures exactly what the engine was loaded with and sends nothing.
void KernAmp::SeedParamsFromModel(bool fromUi)
{
  for (int p = 0; p < kNumNrpnParams; ++p)
  {
    const int v = mRack.Model().Value(kParamNRPN[p], -1);
    mRigValue[p].store(v < 0 ? -1 : p == kCabinet ? (v ? 1 : 0) : v, std::memory_order_relaxed);
    if (v < 0) continue;
    const double norm = p == kCabinet ? (v ? 1.0 : 0.0) : v / 16383.0;
    GetParam(p)->SetNormalized(norm);
    if (fromUi) SendParameterValueFromUI(p, norm);
  }
}

// NRPNs a host parameter mirrors go through that parameter, so host automation stays the single
// source of truth (SyncChangedParams sends them); everything else goes through RackEngine's ring.
bool KernAmp::MirrorWrite(int nrpn, int value)
{
  for (int p = 0; p < kNumNrpnParams; ++p)
  {
    if (kParamNRPN[p] != nrpn) continue;
    const double norm = p == kCabinet ? (value ? 1.0 : 0.0) : value / 16383.0;
    GetParam(p)->SetNormalized(norm);
    SendParameterValueFromUI(p, norm);
    return true;
  }
  return false;
}

void KernAmp::FlushPanelWrites()
{
  mRack.Flush([this](int n, int v) { return MirrorWrite(n, v); });
  RedrawPanel();
}

void KernAmp::SyncPanelFromParams()
{
  bool changed = false;
  for (int p = 0; p < kNumNrpnParams; ++p)
  {
    const int v = p == kCabinet ? (GetParam(p)->Value() > 0.5 ? 1 : 0) : (int)std::lround(GetParam(p)->GetNormalized() * 16383.0);
    if (mRack.Model().Value(kParamNRPN[p], -1) != v) { mRack.Model().SyncValue(kParamNRPN[p], v); changed = true; }
  }
  if (changed) RedrawPanel();
}

double KernAmp::KnobValue(kernamp::RackKnob k) const
{
  return mRack.KnobValue(k);
}

// GAIN, VOLUME and others are host parameters too: they follow (MirrorWrite)
void KernAmp::KnobMoved(kernamp::RackKnob k, double delta)
{
  mRack.HandleKnob(k, delta);
  FlushPanelWrites();
}

// Double-click on a knob: back to the loaded rig's value
void KernAmp::KnobReset(kernamp::RackKnob k)
{
  mRack.ResetKnob(k);
  FlushPanelWrites();
}


void KernAmp::UpdateStatusText()
{
  IGraphics* g = GetUI();
  if (!g) return;
  IControl* c = g->GetControlWithTag(kCtrlStatus);
  if (!c) return;

  const char* msg = "not configured";
  switch (mRack.GetStatus())
  {
    case kernamp::RackEngine::kNotConfigured:
      msg = mConfig.fwDir.empty() ? "not configured -- Import kaos.bin... (your Profiler update file)"
          : mConfig.segDir.empty() ? "not configured -- Segments... (the folder with your DSP segment files)"
                                   : "not configured -- Rig... (choose a rig)";
      break;
    case kernamp::RackEngine::kWarming:
    {
      // The engine is built by the first audio block. No block for a while = no audio at all (2026-11-20, a MacBook:
      // the standalone app's stream had not opened on a mono input, and "loading engine..." stayed forever)
      using clk = std::chrono::steady_clock;
      if (mRack.AudioStarted()) mNoAudioSince = clk::time_point{};
      else if (mNoAudioSince == clk::time_point{}) mNoAudioSince = clk::now();
      const bool noAudio = !mRack.AudioStarted() && clk::now() - mNoAudioSince > std::chrono::seconds(3);
#if defined(APP_API)
      msg = noAudio ? "waiting for audio -- the audio device did not start: check Settings > Audio" : "loading engine...";
#else
      msg = noAudio ? "waiting for audio from the host" : "loading engine...";
#endif
      break;
    }
    case kernamp::RackEngine::kReady:
      msg = "ready";
      break;
    case kernamp::RackEngine::kFailed: msg = "failed to load -- check the firmware/rig paths"; break;
    default: break;
  }
  std::string full = msg;
  // The line has room for about 50 characters: what there is to say comes right after the state, what is only good to know last (until
  // 2026-12-29 the messages came last, and at 48 kHz nobody could read them).
  if (!mRack.Error().empty()) full += "   |   " + mRack.Error();
  if (!mImportNote.empty()) full += "   |   " + mImportNote;
  const std::string& pending = mRack.PendingRig();
  if (!pending.empty()) full += "   |   next rig: " + pending.substr(pending.find_last_of("\\/") + 1);
#ifdef KERNAMP_RIGMANAGER_NET
  if (mRmLink)
  {
    using S = kernamp::RmLink::State;
    const std::string stick = mRmLink->StickText();
    const S state = mRmLink->GetState();
    if (!stick.empty() && state != S::Connected) full += "   |   RM: " + stick;
    if (stick.empty() || state == S::Connected || state == S::Error) switch (state)
    {
      case S::Starting: full += "   |   RM: starting (needs a loaded engine)"; break;
      case S::Waiting: full += "   |   RM: waiting for Rig Manager"; break;
      case S::Connected: full += "   |   RM: connected"; break;
      case S::Error: full += "   |   RM: " + mRmLink->LastError(); break;
      default: break;
    }
  }
#endif
  // what is loaded: firmware version (the user's update, X/Versions.xml) and the Profiler generation
  const auto& ver = mRack.Firmware().versions();
  const auto vn = ver.find("Version.Number");
  if (vn != ver.end()) full += "   |   OS " + vn->second + " " + mRack.Settings().model;
  if (mRack.GetStatus() == kernamp::RackEngine::kReady)
  {
    // basic performance: share of real time the emulated DSP takes, its instruction rate
    const kernamp::DspInfo d = mRack.GetDspInfo();
    if (d.running)
    {
      char perf[64];
      snprintf(perf, sizeof perf, "   |   DSP %.0f%%  %.0f MIPS", d.load * 100.0, d.mips);
      full += perf;
      if (d.lookahead)   // Live mode: the DSP's own latency, and whether every early sample was final
        full += d.lookaheadMismatches ? "   |   LIVE (check DSP Info: mismatches)" : "   |   LIVE: DSP latency 2.9 ms";
    }
    if (mHostSampleRate != kDspSampleRate) full += mHostRateOn ? "   |   resampled to 44.1 kHz, +2.3 ms" : "   |   best at 44.1 kHz";
  }
  if (mRack.HostTempoActive())
  {
    char t[48];
    snprintf(t, sizeof t, "   |   tempo: host %.1f bpm", mRack.TempoBpm());
    full += t;
  }
#if defined(APP_API)
  std::string missing;   // the rest does not matter then
  if (mRack.GetStatus() != kernamp::RackEngine::kNotConfigured && KernAmpNoAudio(missing))
    full = missing.empty() ? "no audio -- the audio device did not start: check Settings > Audio"
                           : "no audio -- " + missing + " is not connected (another device: Settings > Audio)";
#endif
  IText text = c->GetText();
  snprintf(text.mFont, sizeof text.mFont, "%s", kernamp::UiFont(full));
  c->SetText(text);
  c->As<ITextControl>()->SetStr(full.c_str());
}

// Audio thread, engine ready. Prime once per engine (capture current values without sending, so the
// loaded profile is not overwritten), then push only CHANGED values as single-NRPN SysEx.
void KernAmp::SyncChangedParams(KemperCore& core)
{
  const uint32_t gen = mRack.EngineGeneration();
  if (mPrimedGen != gen) { mParamsPrimed = false; mPrimedGen = gen; }
  for (int p = 0; p < kNumNrpnParams; ++p)
  {
    const int val14 = (p == kCabinet)
      ? (GetParam(p)->Value() > 0.5 ? 1 : 0)
      : (int)std::lround(GetParam(p)->GetNormalized() * 16383.0);

    // A fresh engine has what its rig stream gave it: the rig's own values. A param that differs from those
    // (restored with the project, automated, moved while the engine warmed) is sent now. Before
    // 2026-11-19 priming took the params' current values as "sent", so a project reopened with GAIN at 70 %
    // on a rig stored at 50 % showed 70 % and played 50 %. A param the rig does not have keeps the old
    // rule: not sent until it moves (its default is not a value the rig asked for).
    // What came to it past the parameter (mRingSent) is what it has now: until 2026-12-27 that was not looked at, and a Morph going back
    // to 0 right before the host or a knob moved the same parameter left the DSP with the old value.
    if (!mParamsPrimed && !(mRingSent >> p & 1))
    {
      const int rigV = mRigValue[p].load(std::memory_order_relaxed);
      mLastSent[p] = rigV >= 0 ? rigV : val14;
    }
    if (mMorphed.load(std::memory_order_relaxed) >> p & 1) mLastSent[p] = -1;   // sent when Morph lets go of it
    else if (val14 != mLastSent[p])
    {
      uint8_t msg[8];
      EncSingle(msg, kParamNRPN[p], val14);
      core.sendSysEx(msg, 8);
      mLastSent[p] = val14;
    }
  }
  mParamsPrimed = true;
}

#if IPLUG_DSP

void KernAmp::OnActivate(bool active)
{
  if (active)
  {
#if defined(APP_API) && !defined(OS_WIN)
    int in, out;   // the channels that Preferences had been set to begin with: now all are open, so the choices move there
    KernAmpFirstChannels(in, out);
    if (in + out > 0)
    {
      using C = kernamp::Config;
      for (auto f : {&C::inputChannel, &C::returnInput, &C::sendOutput})
        mConfig.*f = std::to_string(std::clamp(std::atoi((mConfig.*f).c_str()) + (f == &C::sendOutput ? out : in), 1, 16));
      ApplySettingsFromConfig();
      StoreConfig();
      for (int p = kernamp::RackEngine::kOutPairs; out > 1 && p-- > 0;) mRack.SetPlugOutput(p < out / 2 ? -1 : mRack.PlugOutput(p - out / 2), p);
      SaveSession();
    }
#endif
    mHostSampleRate = GetSampleRate();
    const double ratio = kDspSampleRate / mHostSampleRate;
    const size_t cap = (size_t)(GetBlockSize() * std::max(1.0, ratio)) + 8;
    mDspIn.assign(cap, 0);
    mDspOutL.assign(cap, 0);
    mDspOutR.assign(cap, 0);
    mDspRet.assign(cap, 0);
    mDspSend.assign(cap, 0);
    mTestBuf.assign((size_t)GetBlockSize() + 8, 0);
    mDspFramesAccum = 0.0;
    // another host rate: the streaming resampler (starts empty: its FIFO holds the head start, see HostRate.h)
    mHostRateOn = mHostRate.Setup(mHostSampleRate, kDspSampleRate, GetBlockSize());
    for (auto* v : {&mHrIn0, &mHrIn1}) v->assign((size_t)GetBlockSize() + 8, 0.0);
    for (auto& v : mHrOut) v.assign((size_t)GetBlockSize() + 8, 0.0);
    mDspJacks.assign(cap * KemperCore::kJackSlots, 0);
  }
  else
  {
    mRack.Release();                  // the next activation claims and warms again
  }
}

void KernAmp::OnIdle()
{
  struct Count { std::atomic<uint32_t>& n; Count(std::atomic<uint32_t>& a) : n(a) { ++n; } ~Count() { ++n; } } count{mIdles};
  mSender.TransmitData(*this);   // push analyzer data + run the FFT (main thread)
#if IPLUG_EDITOR
  UpdateStatusText();
  // writes made straight on the engine (Rig Manager) reach the mirrored host params first, or SyncPanelFromParams below would put the old values back
  mRack.Flush([this](int n, int v) { return MirrorWrite(n, v); });
  SyncPanelFromParams();
  // host tempo -> the panel model (and back over a tempo edited by hand); the DSP already has it
  if (mRack.FollowHostTempo()) FlushPanelWrites();
#ifdef KERNAMP_RIGMANAGER_NET
  // Rig Manager: its parameter writes go into the model (flushed here), its rig loads are applied by
  // mRack.Idle() below; the plugin's own changes are reported back (net/RmLink.h)
  if (mRmLink && mRmLink->Idle(mRack)) FlushPanelWrites();
  if (mRmLink && mRmLink->TakeImported() && GetUI())
    if (auto* v = dynamic_cast<kernamp::RigManagerView*>(GetUI()->GetControlWithTag(kCtrlRigMgr))) v->FilesChanged();
  UpdateRmLinkButton();   // turned on in another instance: this one went off
#endif
  UpdateLiveButton();     // the host may have restored the parameter
  HandleMidi();
#if defined(APP_API)
  int inFirst, outFirst, n;   // the PROFILER page names the channels of the interface
  KernAmpAppInputs(inFirst, n);
  KernAmpAppOutputs(outFirst, n);
  const Jacks io = UsedJacks();
  mRack.SetJackNames("Output " + std::to_string(outFirst + io.send + 1), "input " + std::to_string(inFirst + io.ret + 1));
#endif
  IdleRack(250);   // pushes writes the ring had no room for; applies a debounced rig step (BROWSE / RIG keys)
  if (mRack.TakePedalLinksChanged())   // a pedal link toggled on the SYSTEM page: kept like the device keeps it
  {
    mConfig.pedalLinks = mRack.PedalLinks();
    StoreConfig();
    RedrawPanel();   // the partner of the toggled link may have gone off
  }
  if (mRack.TakeNamesChanged())
  {
    mConfig.owner = mRack.Owner();
    mConfig.deviceName = mRack.DeviceName();
    StoreConfig();
  }
  NoteMorphed();
  TapHeld();
  if (mRack.TakeRedraw()) RedrawPanel();   // e.g. a notice on the LCD timed out
  if (mRack.TakeProfileChanged()) { SeedParamsFromModel(true); RedrawPanel(); }   // a new profile's amp values
  if (!mUiTest.empty()) RunUiTestStep();
#endif
#if defined(APP_API)
  KernAmpReconnectMIDI();    // a MIDI device or an audio interface plugged in after the start
  IGraphics* g = GetUI();
  IControl* settings = g ? g->GetControlWithTag(kCtrlSettings) : nullptr;
  KernAmpReconnectAudio(settings && !settings->IsHidden());
#endif
}

void KernAmp::NoteMorphed()
{
  unsigned morphed = 0;
  for (int p = 0; p < kNumNrpnParams; ++p)
    if (mRack.Model().ShownValue(kParamNRPN[p]) != mRack.Model().Value(kParamNRPN[p])) morphed |= 1u << p;
  mMorphed.store(morphed);
}

void KernAmp::IdleRack(int settleMs)
{
  if (!mRack.Idle(settleMs)) return;
  mImportNote.clear();
  // a performance slot ("perf:...") is not a file: the config keeps the last rig file
  if (kernamp::RackEngine::IsFilePath(mRack.Settings().rigPath)) mConfig.rigStream = mRack.Settings().rigPath;
  StoreConfig();
  SaveSession();
  SeedParamsFromModel(true);
  RedrawPanel();
}

// Program Change: the rig its MIDI assignment names, or by default the n-th rig in browse order (panel/MidiAssign.h), loaded like
// a rig chosen in the browser. In PERFORM mode it picks a performance slot (Bank Select LSB + program,
// RackEngine::SelectPerformanceProgram). Then the Control Changes, in order.
// A rig picked here is loaded before the other messages that came with it: a sequencer sends "this rig, with Morph on" at one point
// of the song, and until 2026-12-26 the Morph went to the rig before and was gone with it.
void KernAmp::HandleMidi()
{
  const uint32_t head = mCcHead.load(std::memory_order_acquire);   // before mPendingProgram: a program sent ahead of these is seen
  uint32_t t = mCcTail.load(std::memory_order_relaxed);
  const std::string pending = mRack.PendingRig();
  if (const int program = mPendingProgram.exchange(-1); program >= 0)
  {
    for (uint32_t k = t; k != head; ++k)   // its bank
      if (const uint16_t m = mCcRing[k % kCcRing]; m >> 8 == 32) HandleMidiCC(32, m & 0x7f);
    mRack.MidiSeen(true);
    if (mRack.Performing())
      mRack.SelectPerformanceProgram(program, true);   // an empty / missing slot goes to the nearest one (2026-12-13, app and plug-in alike)
    else
    {
      const std::string rig = kernamp::RigForProgram(mRack.BrowseFolder(), mRack.BrowseList(), program);
      if (!rig.empty() && rig != mRack.Settings().rigPath) mRack.SelectRig(rig, false);
    }
  }
  for (; t != head; ++t)
  {
    const uint16_t m = mCcRing[t % kCcRing];
    const int cc = m >> 8;
    mCcTail.store(t + 1, std::memory_order_release);
    const bool selects = cc == 32 || (cc >= 47 && cc <= 54);
    if (!selects && mRack.PendingRig() != pending) IdleRack(0);
    HandleMidiCC(cc, m & 0x7f);
  }
}

// MIDI and Morph are the UI thread's work, every 20 ms. A bounce that runs ahead of real time waits for it, so that they land as in
// playback: until 2026-12-26 they came as many times later as it was faster.
void KernAmp::WaitForIdle(int nFrames)
{
  if (!GetRenderingOffline()) { mSinceIdle = 0; mNoIdle = false; return; }
  mSinceIdle += nFrames / GetSampleRate();
  if (mNoIdle || mSinceIdle < 0.02) return;
  if (!mRack.Morphing() && mPendingProgram.load() < 0 && mCcHead.load() == mCcTail.load()) return;
  mSinceIdle = 0;
  const uint32_t from = mIdles.load();
  for (int ms = 0; mIdles.load() - from < (from & 1 ? 3u : 2u); ++ms)   // one that began after this
  {
    if (ms == 300) { mNoIdle = true; return; }   // the host bounces on the UI thread
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
}

// TAP (CC 30) held opens the tuner, the next press goes back to PERFORM or the browser. On the device a held TAP starts the beat
// scanner: not while this is on. A latching pedal cannot hold (each of its messages is a press).
bool KernAmp::HandleTap(int v)
{
  if (std::atof(mConfig.tapTuner.c_str()) <= 0 || mConfig.latchPedal == "1") { mTap = kTapUp; return false; }
  if (v == 0)
  {
    if (mTap == kTapUp) return false;   // from a pedal that only sends that: a tap
    mTapReleases = true;
    TapHeld();                          // its first long press: known only now
    mTap = kTapUp;
    return true;
  }
  if (mTap != kTapUp) mTapReleases = false;   // no 0 came
  mTap = Mode() == 1 ? kTapUsed : kTapDown;
  mTapAt = mRack.now();
  if (Mode() == 1) CloseTuner();
  else mRack.MidiTap();
  return true;
}

void KernAmp::TapHeld()
{
  if (mTap != kTapDown || !mTapReleases || (Mode() != 2 && Mode() != 3)) return;
  if (mRack.now() - mTapAt < std::chrono::duration<double>(std::atof(mConfig.tapTuner.c_str()))) return;
  mTap = kTapUsed;
  mRack.DropTap();
  SetMode(1);
}

void KernAmp::ProcessMidiMsg(const IMidiMsg& msg)
{
#if !defined(APP_API)
  SendMidiMsg(msg);   // for the next plug-in: hosts that hand MIDI down a chain (REAPER) take it from the output of one that has one
#endif
  // Settings > MIDI channel: 0 = omni; otherwise only that channel's messages (the device's own MIDI channel setting)
  const int chan = mMidiChan.load(std::memory_order_relaxed);
  if (chan != 0 && msg.Channel() != chan - 1) return;
  // audio thread: nothing but the hand-off (the last program wins if several arrive between idle ticks)
  if (msg.StatusMsg() == IMidiMsg::kProgramChange) mPendingProgram.store(msg.Program(), std::memory_order_relaxed);
  else if (msg.StatusMsg() == IMidiMsg::kControlChange)
  {
    const uint32_t h = mCcHead.load(std::memory_order_relaxed);
    if (h - mCcTail.load(std::memory_order_acquire) < kCcRing)
    {
      mCcRing[h % kCcRing] = (uint16_t)(((msg.mData1 & 0x7f) << 8) | (msg.mData2 & 0x7f));
      mCcHead.store(h + 1, std::memory_order_release);
    }
  }
}

// A Control Change from a floorboard / the host (UI thread, in order). The device's CC map (RackEngine::HandleMidiCC),
// its NRPN (CC 99/98 address, then 6 + 38, or 119 with a 7-bit value), and the one that is the plug-in's: 31 opens /
// closes the tuner (the mode knob). All MIDI channels (the device's default, OMNI).
void KernAmp::HandleMidiCC(int cc, int v)
{
  mRack.MidiSeen(false);
  switch (cc)
  {
    case 99: mNrpnMsb = v; return;
    case 98: mNrpnLsb = v; return;
    case 6: mNrpnValMsb = v; return;
    case 38: case 119:
      if (mNrpnMsb >= 0 && mNrpnLsb >= 0)
        mRack.HandleMidiNrpn(mNrpnMsb * 128 + mNrpnLsb, cc == 38 ? mNrpnValMsb * 128 + v : kernamp::RackEngine::Midi7To14(v));
      break;
    case 31:   // 1 opens the tuner, 0 closes it (back to the mode it came from)
      if (v == 0) CloseTuner();
      else if (Mode() > 1) SetMode(1);   // not while the device is off
      return;
    case 7:   // "Tuner@Volume 0" (the tuner page's key): the volume pedal all the way down opens the tuner, up again closes it
      if (v == 0 && (Mode() == 2 || Mode() == 3) && mRack.TunerAtVolume0()) { SetMode(1); mTunerByVolume = true; }
      else if (v != 0 && mTunerByVolume) { mTunerByVolume = false; CloseTuner(); }
      mRack.HandleMidiCC(cc, v);
      break;

    default:
      if (!(cc == 30 && HandleTap(v)) && !mRack.HandleMidiCC(cc, v)) return;
      break;
  }
  FlushPanelWrites();
  RedrawPanel();
}

void KernAmp::ProcessBlock(sample** inputs, sample** outputs, int nFrames)
{
  WaitForIdle(nFrames);
  // nOut = the main pair; the others (standalone app, an audio interface with more outputs) are filled at the end
  const int nAll = NOutChansConnected(), nOut = std::min(nAll, 2);
  const int nIn = NInChansConnected();
  for (int c = nOut; c < nAll; ++c) std::fill_n(outputs[c], nFrames, (sample)0);

  // Settings > Audio: which input is the guitar and which the RETURN. INPUT's Source = Alternative Input swaps the two (the RETURN
  // is that input too). A local pointer pair: the host's own array is not ours to change.
  const Jacks io = UsedJacks();
  sample* selIn[2];
  if (nIn > 1 && inputs)
  {
    const bool alt = mRack.AlternativeInput();
    selIn[0] = inputs[alt ? io.ret : io.guitar];
    selIn[1] = inputs[alt ? io.guitar : io.ret];
    inputs = selIn;
  }

  // KERNAMP_TESTINPUT: a looped file replaces the input (test driver only; buffer from OnActivate)
  if (!mTestInput.empty() && (int)mTestBuf.size() >= nFrames)
  {
    for (int s = 0; s < nFrames; ++s)
    {
      mTestBuf[(size_t)s] = (sample)mTestInput[mTestInputPos];
      if (++mTestInputPos >= mTestInput.size()) mTestInputPos = 0;
    }
    mTestIn[0] = mTestBuf.data();
    mTestIn[1] = nIn > 1 ? inputs[1] : nullptr;   // the Return stays the host's
    inputs = mTestIn;
  }

  // RackEngine: claims + warms the engine on the first block after a (re)configure; while it warms, or
  // when another instance owns the engine, there is no core and we output silence. EndBlock must run
  // on every path (the guard), since teardown waits for in-flight blocks.
  struct BlockGuard { kernamp::RackEngine& r; ~BlockGuard() { r.EndBlock(); } } blockGuard{mRack};
  for (int s = 0; nIn > 0 && s < nFrames; ++s)
    if (std::fabs(inputs[0][s]) >= 1.0) mRack.InputClipped();
  if (nIn > 0) mRack.InputStrobe().Feed(inputs[0], nFrames, GetSampleRate());
  // mode knob at OFF: the device is off -- silence (runs before EndBlock: declared after blockGuard)
  struct OffGuard { kernamp::RackEngine& r; sample** o; int nc, nf; ~OffGuard() {
    if (r.Mode() == 0) for (int c = 0; c < nc; ++c) for (int s = 0; s < nf; ++s) o[c][s] = (sample)0; } }
    offGuard{mRack, outputs, nAll, nFrames};
  // Host tempo for the rig tempo and the TAP light. The standalone app has no host: its "tempo" is a fixed
  // default, so it keeps the rig's tempo.
#if defined(APP_API)
  mRack.SetFollowHostTempo(false);
  mRack.SetSoftTap(true);   // standalone: TAP measured by the engine itself (the DSP's own TAP did not work here)
#else
  mRack.SetFollowHostTempo(GetParam(kTempoSync)->Bool());
  mRack.SetHostTime(GetTempo(), GetPPQPos(), GetTransportIsRunning());
#endif
  mRack.SetLiveMode(GetParam(kLiveMode)->Bool());   // the setting the next engine warms with
  KemperCore* core = mRack.BeginBlock(GetRenderingOffline(), nFrames / GetSampleRate());
  if (!core)
  {
    for (int c = 0; c < nOut; ++c)
      for (int s = 0; s < nFrames; ++s)
        outputs[c][s] = (sample)0;
    FeedAnalyzer(inputs, outputs, nIn, nFrames);
    return;
  }

  // Live mode: the main output 64 frames early, switched at once (RackEngine::SetLiveMode)
  core->setOutputLookahead(GetParam(kLiveMode)->Bool() ? kernamp::RackEngine::kLiveLookahead : 0);
  const bool firstOff = mRack.OutputSlots() < 0 && io.outs > 3;   // Settings > Outputs; without other outputs there is no Off
  const int slots = mRack.OutputSlots() < 0 ? 2 * 8 + 3 : mRack.OutputSlots();
  core->setOutputSlots(slots / 8, slots % 8);

  // Push any changed knob/automation values + queued panel NRPNs into the engine (live).
  SyncChangedParams(*core);
  mRack.DrainWrites(*core);
  mRack.SendHostTempo(*core);   // after the panel's writes: the host tempo wins over a stale one in the ring
  for (int status, number; mRack.TakeMidiOut(status, number);) SendMidiMsg({0, (uint8_t)status, (uint8_t)number});

#if defined(APP_API)
  // Standalone app: +5 dB on top of the Output parameter (2026-12-13, owner: too quiet), automatic, so the Output / master
  // value itself stays at 0 dB. Not in a plug-in: the host has its own faders. The PROFILER-mode Send is not scaled.
  static constexpr double kAppMakeupDb = 5.0;
  const double outGain = DBToAmp(GetParam(kOutputGain)->Value() + kernamp::RackEngine::kMakeupDb + kAppMakeupDb);
#else
  const double outGain = DBToAmp(GetParam(kOutputGain)->Value() + kernamp::RackEngine::kMakeupDb);
#endif
  // inputs[1] is the RETURN: heard when INPUT's Source, a loop effect, the sidechain compressor or OUTPUT's Aux volumes use it
  // (the sound is bit-identical otherwise, 2026-12-24). PROFILER mode: it comes from the reference amp, and one output is the
  // Send to it: in a plug-in the right one (an extra bus would change the plug-in's layout in existing projects)
  const bool profIo = mRack.ProfilingIo();
  // KERNAMP_PROFLOOP (test driver): the Send of the previous block comes back as the Return -- a perfect
  // cable from the Send to the Return, through the host-rate path (resampling included)
  static const bool kProfLoop = getenv("KERNAMP_PROFLOOP") != nullptr;
  if ((int)mLoopBuf.size() < nFrames) mLoopBuf.assign((size_t)nFrames, (sample)0);
  const sample* retIn = profIo && kProfLoop ? mLoopBuf.data() : (nIn > 1 ? inputs[1] : nullptr);
  const bool native = std::fabs(mHostSampleRate - kDspSampleRate) < 1.0;

  // The outputs after the first two: slot[c] = the DSP's output slot channel c plays, -1 = nothing
  int slot[2 * kernamp::RackEngine::kOutPairs];
  unsigned jacks = 0;   // bits: the slots in use
  for (int c = 2; c < std::min(nAll, 2 * kernamp::RackEngine::kOutPairs); ++c)
  {
    const int both = mRack.OutputSlots(c / 2);
    slot[c] = both < 0 ? -1 : c % 2 ? both % 8 : both / 8;
    if (both >= 0) jacks |= 1u << slot[c];
  }
  auto jackBuf = [&](size_t frames) -> int32_t* {
    if (!jacks) return nullptr;
    if (mDspJacks.size() < frames * KemperCore::kJackSlots) mDspJacks.resize(frames * KemperCore::kJackSlots);
    return mDspJacks.data();
  };
  // in(slot, s): the sample at the DSP's scale. PROFILER: slot 0 is the Send, at the DSP's own level
  auto fillJacks = [&](auto&& in) {
    for (int c = 0; firstOff && c < nOut; ++c) std::fill_n(outputs[c], nFrames, (sample)0);
    if (jacks)
      for (int c = 2; c < std::min(nAll, 2 * kernamp::RackEngine::kOutPairs); ++c)
        for (int s = 0; slot[c] >= 0 && s < nFrames; ++s)
          outputs[c][s] = (sample)(in(slot[c], s) / k24BitScale * (profIo && slot[c] == 0 ? 1.0 : outGain));
  };
  // PROFILER: this output is the Send to the reference amp and nothing else, at the DSP's own level (no output trim)
  auto fillSend = [&] {
    if (profIo && io.send < nAll) std::copy_n(mLoopBuf.data(), nFrames, outputs[io.send]);
  };

  if (native)
  {
    // 1:1 fast path (the tested configuration).
    if (mDspIn.size() < (size_t)nFrames)   // a host block above GetBlockSize()
      for (auto* v : {&mDspIn, &mDspOutL, &mDspOutR, &mDspRet, &mDspSend}) v->resize((size_t)nFrames);
    for (int s = 0; s < nFrames; ++s)
      mDspIn[s] = ToDsp24(nIn > 0 ? inputs[0][s] : (sample)0);
    for (int s = 0; s < nFrames; ++s)
      mDspRet[s] = ToDsp24(retIn ? retIn[s] : (sample)0);

    core->setProfilingIo(mDspRet.data(), profIo ? mDspSend.data() : nullptr);
    core->setJackCapture(jackBuf((size_t)nFrames));
    core->renderBlock(mDspIn.data(), mDspOutL.data(), mDspOutR.data(), (size_t)nFrames);
    mRack.AfterRender(*core);
    if (profIo) mRack.MeterProfilingIo(mDspSend.data(), mDspRet.data(), (size_t)nFrames);

    for (int s = 0; s < nFrames; ++s)
    {
      const sample l = FromDsp24(mDspOutL[s], outGain);
      const sample r = FromDsp24(mDspOutR[s], outGain);
      if (nOut > 0) outputs[0][s] = l;
      for (int c = 1; c < nOut; ++c) outputs[c][s] = r;
      if (profIo) mLoopBuf[(size_t)s] = FromDsp24(mDspSend[s], 1.0);
    }
    fillJacks([&](int sl, int s) { return (double)mDspJacks[(size_t)s * KemperCore::kJackSlots + (size_t)sl]; });
    fillSend();
    AccumulateOutput(outputs, nOut, nFrames);
    FeedAnalyzer(inputs, outputs, nIn, nFrames);
    return;
  }

  // Another host rate: the streaming polyphase resampler, in (guitar, Return) and out (L, R, Send) -- HostRate.h
  if (mHostRateOn)
  {
    if ((int)mHrIn0.size() < nFrames)   // a host block above GetBlockSize(): allowed by nothing, but cheap to survive
    {
      for (auto* v : {&mHrIn0, &mHrIn1}) v->assign((size_t)nFrames, 0.0);
      for (auto& v : mHrOut) v.assign((size_t)nFrames, 0.0);
    }
    for (int s = 0; s < nFrames; ++s)
    {
      mHrIn0[(size_t)s] = nIn > 0 ? (double)inputs[0][s] : 0.0;
      mHrIn1[(size_t)s] = retIn ? (double)retIn[s] : 0.0;
    }
    auto render = [&](const double* i0, const double* i1, int k, double* const* o)
    {
      if ((size_t)k > mDspIn.size()) { mDspIn.resize((size_t)k); mDspOutL.resize((size_t)k); mDspOutR.resize((size_t)k); mDspRet.resize((size_t)k); mDspSend.resize((size_t)k); }
      for (int j = 0; j < k; ++j)
      {
        mDspIn[(size_t)j] = ToDsp24(i0[j]);
        mDspRet[(size_t)j] = ToDsp24(i1[j]);
      }
      core->setProfilingIo(mDspRet.data(), profIo ? mDspSend.data() : nullptr);
      core->setJackCapture(jackBuf((size_t)k));
      if (k > 0) core->renderBlock(mDspIn.data(), mDspOutL.data(), mDspOutR.data(), (size_t)k);   // k can be 0 for a tiny host block
      mRack.AfterRender(*core);
      if (profIo && k > 0) mRack.MeterProfilingIo(mDspSend.data(), mDspRet.data(), (size_t)k);
      for (int j = 0; j < k; ++j)
      {
        o[0][j] = (double)mDspOutL[(size_t)j];
        o[1][j] = (double)mDspOutR[(size_t)j];
        o[2][j] = profIo ? (double)mDspSend[(size_t)j] : 0.0;
      }
      for (int sl = 0; sl < 8; ++sl)
        for (int j = 0; o[3 + sl] && j < k; ++j) o[3 + sl][j] = (double)mDspJacks[(size_t)j * KemperCore::kJackSlots + (size_t)sl];
    };
    double* hrOut[kernamp::HostRateBridge::kOuts];
    for (int c = 0; c < kernamp::HostRateBridge::kOuts; ++c) hrOut[c] = c < 3 || jacks >> (c - 3) & 1 ? mHrOut[c].data() : nullptr;
    mHostRate.Process(mHrIn0.data(), mHrIn1.data(), nFrames, hrOut, render);
    for (int s = 0; s < nFrames; ++s)
    {
      const sample l = (sample)(mHrOut[0][(size_t)s] / k24BitScale * outGain);
      const sample r = (sample)(mHrOut[1][(size_t)s] / k24BitScale * outGain);
      if (nOut > 0) outputs[0][s] = l;
      for (int c = 1; c < nOut; ++c) outputs[c][s] = r;
      if (profIo) mLoopBuf[(size_t)s] = (sample)(mHrOut[2][(size_t)s] / k24BitScale);
    }
    fillJacks([&](int sl, int s) { return mHrOut[3 + sl][(size_t)s]; });
    fillSend();
    AccumulateOutput(outputs, nOut, nFrames);
    mSender.ProcessBlock(outputs, nFrames, kCtrlSpectrum, nOut);
    return;
  }

  // A host rate with no small integer ratio to 44.1 kHz: block-local linear resample (the old v0 path; aliases and
  // glitches at block boundaries, see HostRate.h -- kept only so such a host still gets sound; the main pair only).
  core->setJackCapture(nullptr);
  mDspFramesAccum += nFrames * (kDspSampleRate / mHostSampleRate);
  int k = (int)std::floor(mDspFramesAccum);
  mDspFramesAccum -= k;
  if (k < 1) k = 1;
  if ((size_t)k > mDspIn.size()) { mDspIn.resize(k); mDspOutL.resize(k); mDspOutR.resize(k); mDspRet.resize(k); mDspSend.resize(k); }

  // host input (nFrames) -> dsp input (k)
  for (int j = 0; j < k; ++j)
  {
    double sp = (j + 0.5) * (double)nFrames / (double)k - 0.5;
    int i0 = (int)std::floor(sp);
    double frac = sp - i0;
    int i1 = i0 + 1;
    i0 = std::clamp(i0, 0, nFrames - 1);
    i1 = std::clamp(i1, 0, nFrames - 1);
    const sample a = nIn > 0 ? inputs[0][i0] : (sample)0;
    const sample b = nIn > 0 ? inputs[0][i1] : (sample)0;
    mDspIn[j] = ToDsp24(a + (b - a) * frac);
    const sample ra = retIn ? retIn[i0] : (sample)0;
    const sample rb = retIn ? retIn[i1] : (sample)0;
    mDspRet[j] = ToDsp24(ra + (rb - ra) * frac);
  }

  core->setProfilingIo(mDspRet.data(), profIo ? mDspSend.data() : nullptr);
  core->renderBlock(mDspIn.data(), mDspOutL.data(), mDspOutR.data(), (size_t)k);
  mRack.AfterRender(*core);
  if (profIo) mRack.MeterProfilingIo(mDspSend.data(), mDspRet.data(), (size_t)k);

  // dsp output (k) -> host output (nFrames)
  for (int s = 0; s < nFrames; ++s)
  {
    double dp = (s + 0.5) * (double)k / (double)nFrames - 0.5;
    int i0 = (int)std::floor(dp);
    double frac = dp - i0;
    int i1 = i0 + 1;
    i0 = std::clamp(i0, 0, k - 1);
    i1 = std::clamp(i1, 0, k - 1);
    const sample l = FromDsp24((int32_t)(mDspOutL[i0] + (mDspOutL[i1] - mDspOutL[i0]) * frac), outGain);
    const sample r = FromDsp24((int32_t)(mDspOutR[i0] + (mDspOutR[i1] - mDspOutR[i0]) * frac), outGain);
    if (nOut > 0) outputs[0][s] = l;
    for (int c = 1; c < nOut; ++c) outputs[c][s] = r;
    if (profIo) mLoopBuf[(size_t)s] = FromDsp24((int32_t)(mDspSend[i0] + (mDspSend[i1] - mDspSend[i0]) * frac), 1.0);
  }
  fillSend();
  AccumulateOutput(outputs, nOut, nFrames);
  mSender.ProcessBlock(outputs, nFrames, kCtrlSpectrum, nOut);
}

// Feed the analyzer with dry input (ch0) overlaid against amp output (ch1) for comparison.
void KernAmp::FeedAnalyzer(sample** inputs, sample** outputs, int nIn, int nFrames)
{
  sample* viz[2] = { (nIn > 0 && inputs && inputs[0]) ? inputs[0] : outputs[0], outputs[0] };
  mSender.ProcessBlock(viz, nFrames, kCtrlSpectrum, 2);
}

// Spectrum analyzer plumbing (mirrors the iPlug2 IPlugVisualizer example).
void KernAmp::SyncSpectrumUI()
{
  auto sr = GetSampleRate();
  auto fftSize = mSender.GetFFTSize();
  auto overlap = mSender.GetOverlap();
  auto windowType = static_cast<int>(mSender.GetWindowType());
  SendControlMsgFromDelegate(kCtrlSpectrum, IVSpectrumAnalyzerControl<>::kMsgTagSampleRate, sizeof(double), &sr);
  SendControlMsgFromDelegate(kCtrlSpectrum, IVSpectrumAnalyzerControl<>::kMsgTagFFTSize, sizeof(int), &fftSize);
  SendControlMsgFromDelegate(kCtrlSpectrum, IVSpectrumAnalyzerControl<>::kMsgTagOverlap, sizeof(int), &overlap);
  SendControlMsgFromDelegate(kCtrlSpectrum, IVSpectrumAnalyzerControl<>::kMsgTagWindowType, sizeof(int), &windowType);
}

bool KernAmp::OnMessage(int msgTag, int ctrlTag, int dataSize, const void* pData)
{
  if (msgTag == IVSpectrumAnalyzerControl<>::kMsgTagFFTSize)
  {
    mSender.SetFFTSize(*reinterpret_cast<const int*>(pData));
    return true;
  }
  if (msgTag == IVSpectrumAnalyzerControl<>::kMsgTagOverlap)
  {
    mSender.SetFFTSizeAndOverlap(mSender.GetFFTSize(), *reinterpret_cast<const int*>(pData));
    return true;
  }
  if (msgTag == IVSpectrumAnalyzerControl<>::kMsgTagWindowType)
  {
    mSender.SetWindowType(static_cast<ISpectrumSender<2>::EWindowType>(*reinterpret_cast<const int*>(pData)));
    return true;
  }
  return false;
}

void KernAmp::OnUIOpen()
{
  SyncSpectrumUI();
}

// ---- test driver ---------------------------------------------------------------

void KernAmp::AccumulateOutput(sample** outputs, int nOut, int nFrames)
{
  if (mUiTest.empty() || nOut < 1) return;   // only the test driver reads these
  double e = 0.0;
  for (int s = 0; s < nFrames; ++s) e += (double)outputs[0][s] * outputs[0][s];
  mOutSumSq.store(mOutSumSq.load(std::memory_order_relaxed) + e, std::memory_order_relaxed);   // single writer
  mOutFrames.store(mOutFrames.load(std::memory_order_relaxed) + nFrames, std::memory_order_relaxed);
}

void KernAmp::DumpUiTestState(const std::string& name)
{
  static double lastE = 0.0;
  static long lastN = 0;
  const double e = mOutSumSq.load(), de = e - lastE;
  const long n = mOutFrames.load(), dn = n - lastN;
  lastE = e;
  lastN = n;
  std::ofstream o(mUiTestDir + name + ".txt");
  const kernamp::PanelState& st = mRack.Model().State();
  const kernamp::LcdState& L = st.lcd;
  o << "status " << mRack.GetStatus() << "\nerror " << mRack.Error() << "\nrig " << mRack.Settings().rigPath << "\n";
  {
    const kernamp::DspInfo di = mRack.GetDspInfo();
    o << "live " << di.lookahead << " mismatches " << di.lookaheadMismatches << " load " << di.load << "\n";
  }
  o << "lcd.home " << L.home << "\nlcd.message " << L.message << "\nlcd.title " << L.title << "\nlcd.subtitle " << L.subtitle
    << "\nlcd.info " << L.info1 << " | " << L.info2 << "\n";
  o << "lcd.popup " << (L.popup ? L.popupLabel + " = " + L.popupValue : std::string()) << "\n";
  o << "looper " << mRack.LooperState() << "\n";   // the DSP's looper state (RackEngine::LooperState)
  for (int i = 0; i < 4; ++i) {
    const auto led = mRack.EffectButtonLed(i);
    char c[16];
    snprintf(c, sizeof c, "%06X", (unsigned)led.rgb);
    o << "fx.led" << i << " " << led.on << " " << c << " " << led.what << "\n";
  }
  o << "fx.page " << mRack.EffectButtonPage() << "\n";
  for (int i = 0; i < 4; ++i) o << "lcd.soft" << i << " " << L.softButton[(size_t)i] << (L.softButtonOn[(size_t)i] ? " [on]" : "") << "\n";
  for (int i = 0; i < 9; ++i) o << "lcd.chain" << i << " " << L.chainTag[(size_t)i] << (L.chainOn[(size_t)i] ? " [on]" : "") << "\n";
  for (int i = 0; i < 4; ++i) o << "lcd.knob" << i << " " << L.knobLabel[(size_t)i] << " = " << L.knobValue[(size_t)i] << "\n";
  static const char* mods[] = {"input", "a", "b", "c", "d", "amp", "eq", "cab", "x", "mod", "delay", "reverb", "output", "rig", "system"};
  for (int m = 0; m < 15; ++m)
    if (st.moduleLed[(size_t)m].on) { char c[16]; snprintf(c, sizeof c, "%06X", st.moduleLed[(size_t)m].rgb); o << "led " << mods[m] << " " << c << "\n"; }
  for (int k = 0; k < (int)kernamp::RackKnob::Count; ++k) o << "knob" << k << " " << KnobValue((kernamp::RackKnob)k) << "\n";
  o << "mode " << Mode() << "\n";
  o << "gain.model " << mRack.Model().Value(kParamNRPN[kGain], -1) << "\ngain.param " << std::lround(GetParam(kGain)->GetNormalized() * 16383.0)
    << "\ngain.led " << KnobValue(kernamp::RackKnob::Gain) << "\n";
  o << "audio.frames " << dn << "\naudio.rms_db " << (dn > 0 ? 10.0 * std::log10(de / dn + 1e-30) : -999.0) << "\n";
#if defined(APP_API)
  int first = 0, count = 0;
  KernAmpAppOutputs(first, count);
  o << "outputs " << count << " from " << first << "\n";   // of the audio interface
  KernAmpAppInputs(first, count);
  o << "inputs " << count << " from " << first << "\n";
#endif
  for (int s = 0; s < 3; ++s)
    for (const kernamp::SettingRow& row : SettingRows(s))
      if (row.now >= 0) o << "set " << s << " " << row.label << " = " << row.choices[(size_t)row.now] << "\n";
  o << "nrpn.sent " << mNrpnSent.load() << "\nnrpn.last " << mLastNrpn.load() << " " << mLastNrpnValue.load() << "\n";
}

void KernAmp::RunUiTestStep()
{
  if (mUiTestPos >= mUiTest.size() || std::chrono::steady_clock::now() < mUiTestNext) return;
  IGraphics* g = GetUI();
  auto* panel = g ? dynamic_cast<kernamp::RackPanel*>(g->GetControlWithTag(kCtrlPanel)) : nullptr;
  if (!panel) return;
  std::istringstream in(mUiTest[mUiTestPos++]);
  std::string cmd;
  in >> cmd;
  float x = 0, y = 0, d = 0;
  int ms = 150;   // default pause between steps
  IMouseMod mod;
  // clicks go to the rig manager while it is open (it lies over the panel), else to the panel
  auto* rigMgr = dynamic_cast<kernamp::RigManagerView*>(g->GetControlWithTag(kCtrlRigMgr));
  IControl* dspInfo = g->GetControlWithTag(kCtrlDspInfo);
  IControl* settings = g->GetControlWithTag(kCtrlSettings);
  IControl* target = rigMgr && !rigMgr->IsHidden() ? static_cast<IControl*>(rigMgr)
                     : settings && !settings->IsHidden() ? settings
                     : dspInfo && !dspInfo->IsHidden() ? dspInfo : static_cast<IControl*>(panel);
  if (cmd == "click") { in >> x >> y; target->OnMouseDown(x, y, mod); target->OnMouseUp(x, y, mod); }
  else if (cmd == "down") { in >> x >> y; target->OnMouseDown(x, y, mod); }   // a key that is held: down, wait 600, up
  else if (cmd == "up") { in >> x >> y; target->OnMouseUp(x, y, mod); }
  else if (cmd == "rigmgr") { ToggleRigManager(); }   // the "Rig Manager" button
  else if (cmd == "dspinfo") { ToggleDspInfo(); }     // the "DSP Info" button
  else if (cmd == "settings") { ToggleSettings(); }   // the "Settings" button
  else if (cmd == "set")   // a choice on the Settings page, written as in the dump: set <section> <label> = <choice>
  {
    int s = 0;
    std::string what;
    std::getline(in >> s >> std::ws, what);
    for (const kernamp::SettingRow& row : SettingRows(s))
      for (size_t k = 0; k < row.choices.size(); ++k)
        if (row.label + " = " + row.choices[k] == what) row.pick((int)k);
  }
  else if (cmd == "rmlink") { ToggleRmLink(); }       // the "RM Link" button
  else if (cmd == "live") { ToggleLiveMode(); }       // the "Live" button
  else if (cmd == "fx") { int i = 0, v = 0; in >> i >> v; mRack.EffectButton(i, v != 0); FlushPanelWrites(); RedrawPanel(); }   // effect key press 1 / release 0
  else if (cmd == "fxpage") { int i = 0; in >> i; mRack.OpenEffectButtonPage(i); RedrawPanel(); }   // its assignment page (Alt-click)
  else if (cmd == "mode") { int m = 2; in >> m; SetMode(m); }   // the mode knob: 0 off .. 4 profiler
  else if (cmd == "cc")   // a MIDI Control Change: cc <number> <value>, through the audio thread's hand-off
  {
    int c = 0, v = 0;
    in >> c >> v;
    IMidiMsg m;   // raw bytes: MakeControlChangeMsg goes through value / 127 and back, and truncates
    m.mStatus = (uint8_t)(IMidiMsg::kControlChange << 4);
    m.mData1 = (uint8_t)(c & 0x7f);
    m.mData2 = (uint8_t)(v & 0x7f);
    ProcessMidiMsg(m);
  }
  else if (cmd == "pc")   // a MIDI Program Change (data byte 0..127), through the audio thread's hand-off
  {
    int p = 0;
    in >> p;
    IMidiMsg m;
    m.MakeProgramChange(p, 0);
    ProcessMidiMsg(m);
  }
  else if (cmd == "import") { std::string p; std::getline(in >> std::ws, p); ImportKaos(p); }   // "Import kaos.bin..."
  else if (cmd == "segments") { std::string p; std::getline(in >> std::ws, p); SetSegmentFolder(p); }   // "Segments..."
  else if (cmd == "key")
  {
    std::string k;
    in >> k;
    IKeyPress kp("", k == "up" ? kVK_UP : k == "down" ? kVK_DOWN : kVK_ESCAPE);
    target->OnKeyDown(0, 0, kp);
  }
  else if (cmd == "drag")
  {
    std::string fine;
    in >> x >> y >> d >> fine;
    mod.S = fine == "shift";
    panel->OnMouseDown(x, y, mod);
    const int steps = 10;
    for (int i = 1; i <= steps; ++i) panel->OnMouseDrag(x, y + d * i / steps, 0.f, d / steps, mod);
    panel->OnMouseUp(x, y + d, mod);
  }
  else if (cmd == "wheel") { in >> x >> y >> d; target->OnMouseWheel(x, y, mod, d); }
  else if (cmd == "wait") { in >> ms; }
  else if (cmd == "scale") { float f = 1.f; in >> f; g->Resize(PLUG_WIDTH, mDesignH, f); }   // window size (not saved)
  else if (cmd == "waitready")
  {
    // stay on this step until the engine is ready (or 60 s pass)
    static auto since = std::chrono::steady_clock::now();
    if (mRack.GetStatus() != kernamp::RackEngine::kReady && std::chrono::steady_clock::now() - since < std::chrono::seconds(60))
    { --mUiTestPos; ms = 100; }
    else since = std::chrono::steady_clock::now();
  }
  else if (cmd == "dump") { std::string name; in >> name; DumpUiTestState(name); }
  else if (cmd == "snap")
  {
    // ask the outside harness for a screenshot: write the name, hold still for a while
    std::string name; in >> name;
    std::ofstream(mUiTestDir + "snap") << name << "\n";
    ms = 1500;
  }
  std::ofstream(mUiTestDir + "progress") << mUiTestPos << " / " << mUiTest.size() << "\n";
  mUiTestNext = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
}

#endif // IPLUG_DSP
