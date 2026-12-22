#!/bin/bash
# make_controls.sh <out>: three one-function kexts that the import check must judge correctly before its "pass" on a
# real driver means anything.
#   ctl-absent    imports a symbol nothing exports                                     must FAIL
#   ctl-undeclared imports IOLog but declares only com.apple.kpi.libkern (IOLog is in the IOKit set)   must FAIL
#   ctl-good      imports IOLog and declares com.apple.kpi.iokit                       must pass
set -euo pipefail
OUT=$1; mkdir -p "$OUT"; cd "$OUT"
cat > c.c <<'EOF'
extern void IOLog(const char *fmt, ...);
#ifdef ABSENT
extern void nmx_control_absent_symbol(void);
#endif
int ctl_entry(void) {
    IOLog("control\n");
#ifdef ABSENT
    nmx_control_absent_symbol();
#endif
    return 0;
}
EOF
mk() {   # name, extra cflags, library
  local n=$1 f=$2 lib=$3
  mkdir -p "$n.kext/Contents/MacOS"
  xcrun clang -arch x86_64 -mkernel -fno-builtin -nostdlib $f -c c.c -o "$n.o"
  xcrun clang -arch x86_64 -nostdlib -Xlinker -kext -Xlinker -undefined -Xlinker dynamic_lookup "$n.o" -o "$n.kext/Contents/MacOS/$n"
  cat > "$n.kext/Contents/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleExecutable</key><string>$n</string>
<key>CFBundleIdentifier</key><string>com.nullmoth.control.$n</string>
<key>CFBundlePackageType</key><string>KEXT</string>
<key>CFBundleVersion</key><string>1.0</string>
<key>OSBundleLibraries</key><dict><key>$lib</key><string>8.0</string></dict>
</dict></plist>
EOF
}
mk ctl-absent "-DABSENT" com.apple.kpi.iokit
mk ctl-undeclared "" com.apple.kpi.libkern
mk ctl-good "" com.apple.kpi.iokit
ls -d "$OUT"/*.kext
