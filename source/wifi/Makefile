#
# Makefile
# RTW89 for macOS
#
# Builds the two kernel extensions, the rtw89d radio daemon, the rtwbctl diagnostic tool
# and the installer package. All products are x86_64 and target macOS 15.
#
# Copyright (c) 2026 NullMoth Systems. All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
#

# A macOS 15 SDK is preferred: the kernel extensions link the SDK's libkmod and target macOS 15.
SDK15      := $(firstword $(wildcard /Library/Developer/CommandLineTools/SDKs/MacOSX15*.sdk))
SDK        ?= $(if $(SDK15),$(SDK15),$(shell xcrun --sdk macosx --show-sdk-path))
# The Command Line Tools compiler (Apple clang 17) is the one the shipped kexts are built and tested with. A beta Xcode
# selected by xcode-select produced a bridge that, with identical source, made the display flicker on the test machine.
CLT        := /Library/Developer/CommandLineTools/usr/bin
CC         := $(if $(wildcard $(CLT)/clang),$(CLT)/clang,$(shell xcrun --sdk macosx -f clang))
CXX        := $(if $(wildcard $(CLT)/clang++),$(CLT)/clang++,$(shell xcrun --sdk macosx -f clang++))
RESOURCE   := $(shell $(CC) -print-resource-dir)
CC_KEXT    := $(RESOURCE)/lib/darwin/libclang_rt.cc_kext.a
KERNEL_H   := $(SDK)/System/Library/Frameworks/Kernel.framework/Headers

VERSION    := 1.0.0
BUILD      := build
OBJ        := $(BUILD)/obj
DAEMON_OPT ?= -O0
PREFIX_MAP := -ffile-prefix-map=$(CURDIR)/=

# ---------------------------------------------------------------------------------------------------------------
# Kernel extensions
# ---------------------------------------------------------------------------------------------------------------

KFLAGS   := -arch x86_64 -mmacosx-version-min=15.5 -isysroot $(SDK) -nostdinc -I$(KERNEL_H) -mkernel -DKERNEL $(PREFIX_MAP) \
            -fno-builtin -fno-common -O2 -Wall -Wextra -Werror -Wno-unused-parameter
KLFLAGS  := -arch x86_64 -mmacosx-version-min=15.5 -isysroot $(SDK) -nostdlib -fapple-kext -Xlinker -kext

# Newer compilers warn about final classes in Apple's own libkern headers; those headers are not ours to change.
KHDR_WARN := -Wno-unknown-warning-option -Wno-unnecessary-virtual-specifier

BRIDGE_CXXFLAGS := -std=gnu++17 -fapple-kext -fno-rtti -fno-exceptions $(KHDR_WARN) \
                   -Wno-deprecated-declarations -Wno-inconsistent-missing-override
LEGACY_KFLAGS   := -IKexts/RTW89Legacy -DKERNEL_PRIVATE -DDRIVER_PRIVATE -DAPPLE -DNeXT
LEGACY_CXXFLAGS := -std=c++17 -fno-exceptions -fno-rtti -fcheck-new -fapple-kext $(KHDR_WARN) \
                   -Wno-deprecated-declarations -Wno-inconsistent-missing-override

BRIDGE_KEXT := $(BUILD)/RTW89Bridge.kext
LEGACY_KEXT := $(BUILD)/RTW89Legacy.kext
ETHER_KEXT  := $(BUILD)/RTW89Ether.kext
WIFI_KEXT   := $(BUILD)/RTW89Wifi.kext
SDK27       ?= $(firstword $(wildcard /Library/Developer/CommandLineTools/SDKs/MacOSX27*.sdk) $(shell xcrun --sdk macosx --show-sdk-path))
NETTOOL     := $(BUILD)/rtwnet

# ---------------------------------------------------------------------------------------------------------------
# rtw89d
# ---------------------------------------------------------------------------------------------------------------

RTW89_FILES := core mac80211 mac mac_be phy phy_be fw cam efuse efuse_be regd sar coex ps chan ser acpi util debug \
               rtw8922a rtw8922a_rfk rtw8922ae pci pci_be

LINUX_BASE := -arch x86_64 -isysroot $(SDK) -mmacosx-version-min=15.0 -std=gnu11 $(DAEMON_OPT) $(PREFIX_MAP) -nostdinc \
              -IDaemon/compat/include -IDaemon/compat/vendor -ILinux/rtw89 \
              -isystem $(RESOURCE)/include -isystem $(SDK)/usr/include \
              -include Daemon/compat/include/generated/lkpi_config.h
RTW89_CFLAGS   := $(LINUX_BASE) -w
RUNTIME_CFLAGS := $(LINUX_BASE) -Wall -Wextra \
                  --system-header-prefix=linux/ --system-header-prefix=net/ --system-header-prefix=net80211/
HOST_CFLAGS    := -arch x86_64 -isysroot $(SDK) -mmacosx-version-min=15.0 -std=gnu11 $(DAEMON_OPT) $(PREFIX_MAP) -Wall -Wextra \
                  -IDaemon/compat/include -IKexts/RTW89Bridge
EXE_LDFLAGS    := -arch x86_64 -isysroot $(SDK) -mmacosx-version-min=15.0 \
                  -framework IOKit -framework CoreFoundation

RUNTIME_LINUX_SRC := $(sort $(wildcard Daemon/rt/lkpi_*.c Daemon/rt/mac80211/*.c Daemon/rt/up/*.c))
RUNTIME_HOST_SRC  := $(sort $(wildcard Daemon/rt/host_*.c)) Kexts/RTW89Bridge/rtwb.c
# The AWDL engine is plain C with no driver and no kernel in it, so it builds as host code.
AWDL_SRC          := $(sort $(wildcard Daemon/awdl/*.c))

RTW89_OBJ   := $(patsubst %,$(OBJ)/rtw89/%.o,$(RTW89_FILES))
RTLINUX_OBJ := $(patsubst %.c,$(OBJ)/%.o,$(RUNTIME_LINUX_SRC))
RTHOST_OBJ  := $(patsubst %.c,$(OBJ)/%.o,$(RUNTIME_HOST_SRC))
AWDL_OBJ    := $(patsubst %.c,$(OBJ)/%.o,$(AWDL_SRC))
MAIN_OBJ    := $(OBJ)/Daemon/rtw89d_main.o

DAEMON := $(BUILD)/rtw89d
TOOL   := $(BUILD)/rtwbctl
PKG    := $(BUILD)/RTW89-macOS-$(VERSION).pkg

.PHONY: all kexts wifi27 daemon tools package clean test-abi3

all: kexts daemon tools

kexts: $(BRIDGE_KEXT) $(LEGACY_KEXT) $(ETHER_KEXT)
# RTW89Wifi is for macOS 27 only and needs the macOS 27 SDK's kernel headers, so it is not part of "all".
wifi27: $(WIFI_KEXT)
daemon: $(DAEMON)
tools: $(TOOL) $(NETTOOL)
package: $(PKG)

# --- RTW89Bridge.kext -------------------------------------------------------------------------------------------
$(OBJ)/kext/RTW89Bridge.o: Kexts/RTW89Bridge/RTW89Bridge.cpp $(wildcard Kexts/RTW89Bridge/*.h)
	@mkdir -p $(@D)
	$(CXX) $(KFLAGS) $(BRIDGE_CXXFLAGS) -c $< -o $@

$(OBJ)/kext/RTW89Bridge_info.o: Kexts/RTW89Bridge/kmod_info.c
	@mkdir -p $(@D)
	$(CC) $(KFLAGS) -c $< -o $@

$(BRIDGE_KEXT): $(OBJ)/kext/RTW89Bridge.o $(OBJ)/kext/RTW89Bridge_info.o Kexts/RTW89Bridge/Info.plist
	@mkdir -p $@/Contents/MacOS
	$(CXX) $(KLFLAGS) -L$(SDK)/usr/lib -lkmodc++ $(OBJ)/kext/RTW89Bridge.o $(OBJ)/kext/RTW89Bridge_info.o \
	    -lkmod $(CC_KEXT) -o $@/Contents/MacOS/RTW89Bridge
	plutil -lint Kexts/RTW89Bridge/Info.plist
	cp Kexts/RTW89Bridge/Info.plist $@/Contents/Info.plist

# --- RTW89Ether.kext --------------------------------------------------------------------------------------------
$(OBJ)/kext/RTW89Ether.o: Kexts/RTW89Ether/RTW89Ether.cpp $(wildcard Kexts/RTW89Ether/*.h)
	@mkdir -p $(@D)
	$(CXX) $(KFLAGS) -IKexts/RTW89Ether $(BRIDGE_CXXFLAGS) -c $< -o $@

$(OBJ)/kext/RTW89Ether_info.o: Kexts/RTW89Ether/kmod_info.c
	@mkdir -p $(@D)
	$(CC) $(KFLAGS) -c $< -o $@

$(ETHER_KEXT): $(OBJ)/kext/RTW89Ether.o $(OBJ)/kext/RTW89Ether_info.o Kexts/RTW89Ether/Info.plist
	@mkdir -p $@/Contents/MacOS
	$(CXX) $(KLFLAGS) -L$(SDK)/usr/lib -lkmodc++ $(OBJ)/kext/RTW89Ether.o $(OBJ)/kext/RTW89Ether_info.o \
	    -lkmod $(CC_KEXT) -o $@/Contents/MacOS/RTW89Ether
	plutil -lint Kexts/RTW89Ether/Info.plist
	cp Kexts/RTW89Ether/Info.plist $@/Contents/Info.plist

$(NETTOOL): Tools/rtwnet.c Kexts/RTW89Ether/rtw89ether_abi.h
	@mkdir -p $(@D)
	$(CC) -arch x86_64 -isysroot $(SDK) -mmacosx-version-min=15.0 -std=c11 $(PREFIX_MAP) -Wall -Wextra -IKexts/RTW89Ether \
	    Tools/rtwnet.c -framework IOKit -framework CoreFoundation -o $@

# --- RTW89Wifi.kext ---------------------------------------------------------------------------------------------
$(WIFI_KEXT): $(wildcard Kexts/RTW89Wifi/*.cpp Kexts/RTW89Wifi/*.h Kexts/RTW89Wifi/*.inc Kexts/RTW89Wifi/*.c Kexts/RTW89Wifi/Info.plist)
	SDK=$(SDK27) CC=$(CC) CXX=$(CXX) bash Kexts/RTW89Wifi/build.sh $(BUILD)

# --- RTW89Legacy.kext -------------------------------------------------------------------------------------------
$(OBJ)/kext/RTW89Legacy.o: Kexts/RTW89Legacy/RTW89Legacy.cpp $(wildcard Kexts/RTW89Legacy/*.h Kexts/RTW89Legacy/*.inc)
	@mkdir -p $(@D)
	$(CXX) $(KFLAGS) $(LEGACY_KFLAGS) $(LEGACY_CXXFLAGS) -c $< -o $@

$(OBJ)/kext/RTW89Legacy_info.o: Kexts/RTW89Legacy/kmod_info.c
	@mkdir -p $(@D)
	$(CC) $(KFLAGS) $(LEGACY_KFLAGS) -c $< -o $@

$(LEGACY_KEXT): $(OBJ)/kext/RTW89Legacy.o $(OBJ)/kext/RTW89Legacy_info.o Kexts/RTW89Legacy/Info.plist
	@mkdir -p $@/Contents/MacOS
	$(CXX) $(KLFLAGS) -Xlinker -export_dynamic $(OBJ)/kext/RTW89Legacy.o $(OBJ)/kext/RTW89Legacy_info.o \
	    $(CC_KEXT) $(SDK)/usr/lib/libkmodc++.a $(SDK)/usr/lib/libkmod.a -o $@/Contents/MacOS/RTW89Legacy
	plutil -lint Kexts/RTW89Legacy/Info.plist
	cp Kexts/RTW89Legacy/Info.plist $@/Contents/Info.plist

# --- rtw89d -----------------------------------------------------------------------------------------------------
$(OBJ)/rtw89/%.o: Linux/rtw89/%.c
	@mkdir -p $(@D)
	$(CC) $(RTW89_CFLAGS) -c $< -o $@

$(RTLINUX_OBJ): $(OBJ)/%.o: %.c
	@mkdir -p $(@D)
	$(CC) $(RUNTIME_CFLAGS) -c $< -o $@

$(RTHOST_OBJ): $(OBJ)/%.o: %.c
	@mkdir -p $(@D)
	$(CC) $(HOST_CFLAGS) -c $< -o $@

$(AWDL_OBJ): $(OBJ)/%.o: %.c
	@mkdir -p $(@D)
	$(CC) $(HOST_CFLAGS) -c $< -o $@

$(MAIN_OBJ): Daemon/rtw89d_main.c
	@mkdir -p $(@D)
	$(CC) $(HOST_CFLAGS) -IDaemon/rt/up -c $< -o $@

$(DAEMON): $(RTW89_OBJ) $(RTLINUX_OBJ) $(RTHOST_OBJ) $(AWDL_OBJ) $(MAIN_OBJ)
	$(CC) $(EXE_LDFLAGS) $^ -o $@
	codesign -s - -f $@

# --- rtwbctl ----------------------------------------------------------------------------------------------------
$(TOOL): Tools/rtwbctl.c Kexts/RTW89Bridge/rtwb.c
	@mkdir -p $(@D)
	$(CC) -arch x86_64 -isysroot $(SDK) -mmacosx-version-min=15.0 -std=c11 $(PREFIX_MAP) -Wall -Wextra -IKexts/RTW89Bridge \
	    $^ -framework IOKit -framework CoreFoundation -o $@

# --- bridge ABI 3 handshake gate: host layer + host library against a fake IOKit, no kext, no hardware ---------------
test-abi3: $(BUILD)/bridge_abi3_selftest
	$(BUILD)/bridge_abi3_selftest

$(BUILD)/bridge_abi3_selftest: Tests/bridge_abi3_selftest.c Daemon/rt/host_pci.c Daemon/rt/host_sync.c Kexts/RTW89Bridge/rtwb.c \
                               Kexts/RTW89Bridge/rtwb.h Kexts/RTW89Bridge/rtw89bridge_abi.h Daemon/compat/include/lkpi/host.h
	@mkdir -p $(@D)
	$(CC) $(HOST_CFLAGS) -std=gnu11 Tests/bridge_abi3_selftest.c Daemon/rt/host_pci.c Daemon/rt/host_sync.c \
	    Kexts/RTW89Bridge/rtwb.c -IKexts/RTW89Bridge -o $@

# --- installer --------------------------------------------------------------------------------------------------
$(PKG): kexts daemon
	./Installer/build_pkg.sh $(VERSION) $(BUILD)

clean:
	rm -rf $(BUILD)
