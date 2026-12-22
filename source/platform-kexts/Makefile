# Firmware drivers: EFI runtime, EFI NVRAM, SMBIOS. Build on a machine with the Xcode SDK.
#   make selftest      userspace arms for the shared logic (run first, every time)
#   make kexts         builds the three kext bundles under build/
#   make symcheck      every undefined symbol must resolve in the 27 kernel or a 27 KDK kext
SDK ?= $(shell xcrun --sdk macosx --show-sdk-path)
# KDK: the Library folder of a macOS 27 Kernel Debug Kit; set it, e.g. KDK=/Library/Developer/KDKs/KDK_27.x.kdk/System/Library
KDK ?= /Library/Developer/KDKs/KDK_27.kdk/System/Library
KINC = $(SDK)/System/Library/Frameworks/Kernel.framework/Headers
KCXXFLAGS = -arch x86_64 -isysroot $(SDK) -I$(KINC) -I$(KINC)/libkern/c++ -Icommon \
	-DKERNEL -DKERNEL_PRIVATE -DDRIVER_PRIVATE -DAPPLE -DNeXT \
	-mkernel -fapple-kext -fno-rtti -fno-exceptions -fno-builtin -fno-common \
	-mno-red-zone -fno-stack-protector -std=gnu++17 -O2 -Wall -Wextra \
	-Wno-unused-parameter -target x86_64-apple-macos12.0
KCFLAGS = $(filter-out -fapple-kext -fno-rtti -fno-exceptions -std=gnu++17,$(KCXXFLAGS)) -std=gnu11
BUILD = build
DRV = efiruntime efinvram smbios hpet cpupm

all: selftest kexts
selftest:
	$(CC) -O2 -Wall -Wextra -DSELFTEST -Icommon tools/selftest.c -o $(BUILD)-selftest && ./$(BUILD)-selftest

kexts: $(DRV)
$(DRV):
	mkdir -p $(BUILD)/$@.kext/Contents/MacOS
	cp $@/Info.plist $(BUILD)/$@.kext/Contents/Info.plist
	clang++ $(KCXXFLAGS) -c $@/a2x_$@.cpp -o $(BUILD)/$@.o
	clang $(KCFLAGS) -c $@/kmod_info.c -o $(BUILD)/$@_kmod.o
	clang++ -arch x86_64 -isysroot $(SDK) -Xlinker -kext -nostdlib \
	    -Xlinker -no_data_const -Xlinker -no_source_version \
	    $(BUILD)/$@.o $(BUILD)/$@_kmod.o -lkmodc++ -lkmod -lcc_kext \
	    -o $(BUILD)/$@.kext/Contents/MacOS/a2x_$@

symcheck:
	sh tools/symcheck.sh $(KDK) $(BUILD)

clean:
	rm -rf $(BUILD) $(BUILD)-selftest
.PHONY: all selftest kexts $(DRV) symcheck clean
