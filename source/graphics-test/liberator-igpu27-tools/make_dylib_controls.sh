#!/bin/bash
# make_dylib_controls.sh <out> <sdk>: three tiny x86_64 libraries the dylib import check must judge correctly.
#   ctl-absentsym.dylib  imports a symbol libSystem does not export                 must FAIL
#   ctl-absentlib.dylib  links a library macOS 27.2 does not have                    must FAIL
#   ctl-good.dylib       imports printf and zlib's crc32                              must pass
set -euo pipefail
OUT=$1; SDK=$2; mkdir -p "$OUT"; cd "$OUT"
printf 'int printf(const char *, ...);\nunsigned long crc32(unsigned long, const unsigned char *, unsigned);\n' > h.h
printf '#include "h.h"\nint good(void){ printf("x"); return (int)crc32(0, 0, 0); }\n' > good.c
printf '#include "h.h"\nextern void nmx_control_absent_symbol(void);\nint f(void){ nmx_control_absent_symbol(); return printf("x"); }\n' > sym.c
printf 'int nmx_absent_lib_fn(void){ return 1; }\n' > lib.c
printf 'extern int nmx_absent_lib_fn(void);\nint g(void){ return nmx_absent_lib_fn(); }\n' > uselib.c
CC="xcrun clang -arch x86_64 -isysroot $SDK -mmacosx-version-min=15.0 -dynamiclib"
$CC good.c -lz -o ctl-good.dylib
$CC sym.c -Wl,-U,_nmx_control_absent_symbol -o ctl-absentsym.dylib
$CC lib.c -install_name /usr/lib/libnmxabsent.dylib -o libnmxabsent.dylib
$CC uselib.c -L. -lnmxabsent -o ctl-absentlib.dylib
rm -f libnmxabsent.dylib
ls "$OUT"/ctl-*.dylib
