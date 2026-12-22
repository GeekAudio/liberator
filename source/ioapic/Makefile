# Build on an Apple-silicon build Mac.  make selftest | kext | symcheck
SDK    ?= $(shell xcrun --sdk macosx --show-sdk-path)
KINC    = $(SDK)/System/Library/Frameworks/Kernel.framework/Headers
# Apple clang from Xcode: the 27 kernel types need it (LLVM 22 registers
# static destructors through __cxa_atexit, which a kext cannot resolve).
XBIN   ?= /Applications/Xcode.app/Contents/Developer/Toolchains/XcodeDefault.xctoolchain/usr/bin
CC      = $(XBIN)/clang
CXX     = $(XBIN)/clang++
NAME    = NetArm2x86IOAPIC
KEXT    = $(NAME).kext
TARGET  = -target x86_64-apple-macos27.0
COMMON  = $(TARGET) -isysroot $(SDK) -I$(KINC) -I. -DKERNEL -DKERNEL_PRIVATE -DAPPLE \
          -D__KERNEL__ -mkernel -fno-builtin -fno-common -mno-red-zone -fno-stack-protector \
          -O2 -Wall -Wextra -Wno-unused-parameter
CFLAGS  = $(COMMON) -std=gnu11
CXXFLAGS= $(COMMON) -std=gnu++20 -fapple-kext -fno-rtti -fno-exceptions -fcheck-new -fno-use-cxa-atexit -fno-register-global-dtors-with-atexit -Wno-deprecated-declarations

selftest: irq27_core.c irq27_selftest.c irq27_core.h
	clang -O2 -Wall -Wextra -o irq27_selftest irq27_core.c irq27_selftest.c
	./irq27_selftest

kext: irq27_core.c irq27_ioapic.cpp irq27_kmod.c Info.plist
	$(CC)  $(CFLAGS)   -c irq27_core.c   -o irq27_core.o
	$(CC)  $(CFLAGS)   -c irq27_kmod.c   -o irq27_kmod.o
	$(CXX) $(CXXFLAGS) -c irq27_ioapic.cpp -o irq27_ioapic.o
	rm -rf $(KEXT); mkdir -p $(KEXT)/Contents/MacOS
	cp Info.plist $(KEXT)/Contents/Info.plist
	$(CXX) $(TARGET) -isysroot $(SDK) -Xlinker -kext -nostdlib -Xlinker -no_data_const \
	    irq27_core.o irq27_ioapic.o irq27_kmod.o -lkmodc++ -lkmod \
	    $(shell $(CC) $(TARGET) -print-file-name=libclang_rt.cc_kext.a) \
	    -o $(KEXT)/Contents/MacOS/$(NAME)
	@md5 -q $(KEXT)/Contents/MacOS/$(NAME)

clean:
	rm -rf *.o irq27_selftest $(KEXT)
.PHONY: selftest kext clean
