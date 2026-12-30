# The whole plug-in without a window, for Linux (g++). Needs vst/iPlug2 (vst/bootstrap.sh). From the repository's root:
#   make -C vst/KernAmp/tests/headless -j4 [API=app]      -> build/headless/<vst3|app>/{random_use,fake_rm,kaos_probe}
# then run.sh. API=app is the standalone app, the default is the plug-in in a host.
API  ?= vst3
ROOT := $(abspath $(CURDIR)/../../../..)
K    := $(ROOT)/vst/KernAmp
OUT  := $(ROOT)/build/headless
O    := $(OUT)/$(API)
X    := $(OUT)/iPlug2
I    := $(X)/IGraphics
D    := $(X)/Dependencies/IGraphics

CXXFLAGS := -std=c++17 -O1 -w -no-pie -MMD -MP -U_FORTIFY_SOURCE -fno-access-control -include $(OUT)/pre.h \
  -DOS_LINUX -DHEADLESS_API -DNO_IGRAPHICS_SNAPSHOT -DIGRAPHICS_NANOVG -DIGRAPHICS_GL2 "-DFONT_DESCRIPTOR_TYPE=void*" \
  -DKERNAMP_RIGMANAGER_NET=1 -DIPLUG_EDITOR=1 -DIPLUG_DSP=1 $(if $(filter app,$(API)),-DAPP_API,-DHEADLESS_VST3) \
  -I$(CURDIR) -I$(K) -I$(K)/panel -I$(ROOT)/core -I$(OUT)/gl -I$(X)/IPlug -I$(X)/IPlug/Extras -I$(X)/IPlug/Extras/WebView \
  -I$(I) -I$(I)/Controls -I$(I)/Platforms -I$(I)/Drawing -I$(I)/Extras -I$(X)/WDL -I$(X)/WDL/lice -I$(X)/WDL/swell -I$(X)/WDL/zlib \
  -I$(D)/NanoVG/src -I$(D)/NanoSVG/src -I$(D)/STB -I$(D)/yoga -I$(D)/yoga/yoga

PANEL := FirmwareUi ArmDisplay MidiAssign MiniSqlite PerfBank Performances Kipr PanelModel RackEngine
NET   := RmCbor RmDevice RmSession RmServer RmSocket RmFolderBackend RmLink
UPD   := KaosPackage FirmwareImport DspSegments
IPLUG := IPlugAPIBase IPlugParameter IPlugPluginBase IPlugProcessor IPlugTimer
OBJ   := $(addprefix $(O)/,$(addsuffix .o,KernAmp KernAmpConfig HostRate $(PANEL) $(NET) $(UPD) $(IPLUG) IGraphicsEditorDelegate shim stub_dsp fft))

vpath %.cpp $(CURDIR) $(K) $(K)/panel $(K)/net $(K)/update $(K)/tests

TESTS := $(O)/random_use $(O)/fake_rm $(O)/kaos_probe
all: $(TESTS)

# a copy of iPlug2 that knows the window-less API
$(X)/.ready: iplug2-headless.patch
	rm -rf $(X) && mkdir -p $(X)/Dependencies $(OUT)/gl/OpenGL
	cp -r $(ROOT)/vst/iPlug2/IPlug $(ROOT)/vst/iPlug2/IGraphics $(ROOT)/vst/iPlug2/WDL $(X)/
	cp -r $(ROOT)/vst/iPlug2/Dependencies/IGraphics $(X)/Dependencies/
	patch -s -d $(X) -p1 < iplug2-headless.patch
	printf '#include <cmath>\nnamespace std { using ::fmodf; }\n' > $(OUT)/pre.h
	printf '#pragma once\ntypedef unsigned int GLuint; typedef int GLint; typedef unsigned int GLenum; typedef float GLfloat;\n' > $(OUT)/gl/OpenGL/gl.h
	touch $@

# KernAmp.cpp includes the VST3 SDK for VST3_API: the same code under another name
$(O)/KernAmp.o: $(K)/KernAmp.cpp $(X)/.ready
	@mkdir -p $(O)
	sed 's/VST3_API/HEADLESS_VST3/' $< > $(O)/KernAmp.cpp
	g++ $(CXXFLAGS) -c $(O)/KernAmp.cpp -o $@
$(IPLUG:%=$(O)/%.o) $(O)/IGraphicsEditorDelegate.o: $(X)/.ready
	@mkdir -p $(O)
	g++ $(CXXFLAGS) -c $(firstword $(wildcard $(X)/IPlug/$(@F:.o=.cpp)) $(X)/IGraphics/$(@F:.o=.cpp)) -o $@
$(O)/%.o: %.cpp $(X)/.ready
	@mkdir -p $(O)
	g++ $(CXXFLAGS) -c $< -o $@
$(O)/fft.o: $(X)/.ready
	@mkdir -p $(O)
	gcc -O2 -w -c $(X)/WDL/fft.c -o $@
# the drawing code is never called: its symbols stay open
$(TESTS): $(O)/%: $(O)/%.o $(OBJ)
	g++ -no-pie $^ -Wl,--unresolved-symbols=ignore-all -lpthread -ldl -lz -o $@

-include $(wildcard $(O)/*.d)
