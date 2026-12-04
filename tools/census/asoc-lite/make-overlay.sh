#!/bin/bash
# make-overlay.sh <freebsd-src dir> <out dir>: builds the ASoC-lite overlay the SOF census puts first on the include path.
# Static part: include/ beside this script. Generated part: a copy of the FreeBSD LinuxKPI linux/device.h with the members Linux
# device users expect (platform_data, of_node) and devm_kstrdup added. The FreeBSD tree is only read. Each patch is anchored on an exact
# string that must occur exactly once; if the tree differs the script stops instead of guessing.
set -eu
FB=${1:?freebsd-src dir}; OUT=${2:?out dir}; HERE=$(cd "$(dirname "$0")" && pwd)
DEV=$FB/sys/compat/linuxkpi/common/include/linux/device.h
[ -f "$DEV" ] || { echo "no $DEV"; exit 2; }
rm -rf "$OUT"; mkdir -p "$OUT"; cp -R "$HERE/include" "$OUT/include"
python3 - "$DEV" "$OUT/include/linux/device.h" <<'PY'
import sys
src, dst = sys.argv[1:3]
s = open(src).read()
def once(a, b):
    global s
    n = s.count(a)
    if n != 1:
        sys.exit("overlay: anchor found %d times (want 1), tree differs: %r" % (n, a[:50]))
    s = s.replace(a, b)
once("struct device_type {\n\tconst char\t*name;\n};", "struct dev_pm_ops;\nstruct device_type {\n\tconst char\t*name;\n\tconst struct dev_pm_ops *pm;\t/* Linux: device_type.pm */\n};")
once("struct device {\n", "struct device_node;\nstruct device {\n\tvoid\t\t*platform_data;\n\tstruct device_node *of_node;\n\tunsigned long long coherent_dma_mask;\n")
once("\n#define\tdevm_kzalloc(_dev, _size, _gfp)",
     "\nstatic inline char *\ndevm_kstrdup(struct device *dev, const char *s, gfp_t gfp)\n{\n\tsize_t n;\n\tchar *p;\n\n\tif (s == NULL)\n\t\treturn (NULL);\n\tn = strlen(s) + 1;\n\tp = devm_kmalloc(dev, n, gfp);\n\tif (p != NULL)\n\t\tmemcpy(p, s, n);\n\treturn (p);\n}\n\n#define\tdevm_kzalloc(_dev, _size, _gfp)")
open(dst, "w").write(s)
PY
# linux/fs.h: Linux code reads file->f_path.dentry; LinuxKPI's struct linux_file has f_dentry only. Same method: a patched copy of the tree's
# own header, one exact anchor.
FSH=$FB/sys/compat/linuxkpi/common/include/linux/fs.h
[ -f "$FSH" ] || { echo "no $FSH"; exit 2; }
python3 - "$FSH" "$OUT/include/linux/fs.h" <<'PY'
import sys
s = open(sys.argv[1]).read()
a = "\tstruct dentry\t*f_dentry;\n"
if s.count(a) != 1:
    sys.exit("overlay: fs.h anchor found %d times (want 1), tree differs: %r" % (s.count(a), a))
s = s.replace(a, a + "\tstruct { struct dentry *dentry; } f_path;\t/* Linux: file->f_path.dentry */\n")
for a, b in (("struct file_operations {\n", "struct kiocb { struct file *ki_filp; long long ki_pos; unsigned int ki_flags; };\nstruct iov_iter;\nstruct file_operations {\n"),
             ("\tint (*fasync)(int, struct linux_file *, int);\n", "\tint (*fasync)(int, struct linux_file *, int);\n\tssize_t (*read_iter)(struct kiocb *, struct iov_iter *);\n\tssize_t (*write_iter)(struct kiocb *, struct iov_iter *);\n\tunsigned long (*get_unmapped_area)(struct linux_file *, unsigned long, unsigned long, unsigned long, unsigned long);\n")):
    if s.count(a) != 1:
        sys.exit("overlay: fs.h anchor found %d times (want 1): %r" % (s.count(a), a[:50]))
    s = s.replace(a, b)
if "simple_write_to_buffer" not in s:
    i = s.rindex("#endif")
    s = s[:i] + "static inline ssize_t\nsimple_write_to_buffer(void *to, size_t available, loff_t *ppos, const void *from, size_t count)\n{\n\tsize_t pos = (size_t)*ppos, n;\n\n\tif (*ppos < 0 || pos >= available || count == 0)\n\t\treturn (count == 0 ? 0 : -EFBIG);\n\tn = available - pos < count ? available - pos : count;\n\tmemcpy((char *)to + pos, from, n);\n\t*ppos = pos + n;\n\treturn (ssize_t)n;\n}\n\n" + s[i:]
open(sys.argv[2], "w").write(s)
PY
# linux/platform_device.h: LinuxKPI's has no resources, no probe, no id_table and no register_data. A patched copy of the tree's own header
# (exact anchors), plus the calls the SOF platform glue makes. Registration does nothing: a syntax census.
PDH=$FB/sys/compat/linuxkpi/common/include/linux/platform_device.h
[ -f "$PDH" ] || { echo "no $PDH"; exit 2; }
python3 - "$PDH" "$OUT/include/linux/platform_device.h" <<'PY'
import sys
s = open(sys.argv[1]).read()
def once(a, b):
    global s
    if s.count(a) != 1:
        sys.exit("overlay: platform_device.h anchor found %d times (want 1), tree differs: %r" % (s.count(a), a[:50]))
    s = s.replace(a, b)
once("#include <linux/device.h>\n", "#include <linux/device.h>\n#include <linux/ioport.h>\n")
once("\tbool\t\t\t\tid_auto;\n\tstruct device\t\t\tdev;\n};",
     "\tbool\t\t\t\tid_auto;\n\tstruct device\t\t\tdev;\n\tconst struct platform_device_id *id_entry;\n\tunsigned int\t\t\tnum_resources;\n\tstruct resource\t\t\t*resource;\n};")
once("struct platform_driver {\n", "struct platform_device_id {\n\tchar name[20];\n\tunsigned long driver_data;\n};\n\nstruct platform_driver {\n\tint\t\t\t\t(*probe)(struct platform_device *);\n\tconst struct platform_device_id *id_table;\n")
i = s.rindex("#endif")
s = s[:i] + """#ifndef IORESOURCE_MEM
#define IORESOURCE_MEM 0x00000200
#define IORESOURCE_IRQ 0x00000400
#endif
static __inline struct platform_device *
platform_device_register_data(struct device *parent, const char *name, int id, const void *data, size_t size)
{
	(void)parent; (void)name; (void)id; (void)data; (void)size;
	return (NULL);
}
static __inline void *platform_get_drvdata(const struct platform_device *pdev) { (void)pdev; return (NULL); }
static __inline void platform_set_drvdata(struct platform_device *pdev, void *data) { (void)pdev; (void)data; }
static __inline struct resource *
platform_get_resource(struct platform_device *pdev, unsigned int type, unsigned int num)
{
	(void)pdev; (void)type; (void)num;
	return (NULL);
}
static __inline int platform_get_irq(struct platform_device *pdev, unsigned int num) { (void)pdev; (void)num; return (-ENXIO); }
""" + s[i:]
open(sys.argv[2], "w").write(s)
PY
# device_driver: the ACPI and OF match tables Linux drivers set
python3 - "$OUT/include/linux/device.h" <<'PY'
import sys
p = sys.argv[1]; s = open(p).read()
a = "\tvoid (*coredump) (struct device *);\n};"
if s.count(a) != 1:
    sys.exit("overlay: device_driver anchor found %d times (want 1)" % s.count(a))
s = s.replace(a, "\tvoid (*coredump) (struct device *);\n\tstruct module *owner;\n\tconst struct acpi_device_id *acpi_match_table;\n\tconst struct of_device_id *of_match_table;\n};")
open(p, "w").write(s)
PY
echo "asoc-lite overlay: $OUT ($(find "$OUT" -type f | wc -l | tr -d ' ') files)"
