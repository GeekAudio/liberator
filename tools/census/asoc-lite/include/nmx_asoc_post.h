/* ASoC-lite overlay, included LAST (after the xkpi prelude and post headers) by the SOF census. Census-only: declarations and macros
 * that Linux sound/soc/sof assumes and the FreeBSD LinuxKPI + bsdcompat layer does not give it. Nothing here is linked. */
#ifndef NMX_ASOC_POST_H
#define NMX_ASOC_POST_H

/* 1. include/uapi/sound/asound.h chooses __pad_before_uframe / __pad_after_uframe with
 *    "#if defined(__BYTE_ORDER) ? __BYTE_ORDER == __BIG_ENDIAN : ..." and "#if __BITS_PER_LONG == 64". The kernel's own headers leave
 *    these empty or defined to a name, which is "invalid token at start of a preprocessor expression". This target is 64-bit
 *    little-endian (x86_64 and arm64 macOS), so give them integer values (nmx_endian.h, re-applied by the overlay asm/byteorder.h because LinuxKPI redefines them empty). */
#include <nmx_endian.h>

/* 2. uapi/linux/stddef.h's definition (C branch). A bare "TYPE NAME[]" makes the second flexible array in a union a duplicate member. */
#undef __DECLARE_FLEX_ARRAY
#define __DECLARE_FLEX_ARRAY(TYPE, NAME) \
	struct { \
		struct { } __empty_ ## NAME; \
		TYPE NAME[]; \
	}
/*    DECLARE_FLEX_ARRAY itself: LinuxKPI's is a zero-length array and sound/sof/control.h (which includes only linux/types.h) needs it before any
 *    wrapper header runs, so it is defined here, where every file gets it. */
#undef DECLARE_FLEX_ARRAY
#define DECLARE_FLEX_ARRAY(TYPE, NAME) __DECLARE_FLEX_ARRAY(TYPE, NAME)

/* 3. bsdcompat's <sys/kernel.h> has "#define ticks nmx_ticks()", which turns every Linux "int ticks;" / "->ticks" into a function
 *    declaration. Linux code uses jiffies, never FreeBSD's ticks; include the header first so its own include guard keeps the
 *    macro from coming back, then drop the macro. */
#include <sys/kernel.h>
#undef ticks

/* 3b. module macros: string-namespace EXPORT_SYMBOL_NS, MODULE_DEVICE_TABLE, module_*_driver. Re-applied by the overlay linux/module.h
 *     and linux/export.h, because LinuxKPI defines some of these (MODULE_IMPORT_NS) after this header. */
#include <nmx_module.h>
#include <nmx_cleanup.h>   /* DEFINE_CLASS etc. again: sys/kobj.h has another DEFINE_CLASS (see nmx_cleanup.h) */

/* 4. Linux-only names the SOF sources use that LinuxKPI has no counterpart for. */
#include <linux/posix_types.h>      /* the overlay one: __kernel_pid_t, __kernel_off_t, ... */
typedef void *acpi_handle;           /* an ACPI object handle is opaque to the audio code */
#ifndef PCI_VENDOR_ID_INTEL
#define PCI_VENDOR_ID_INTEL 0x8086
#endif
#ifndef PCI_VENDOR_ID_AMD
#define PCI_VENDOR_ID_AMD 0x1022
#endif
/* a pci_device_id initializer: vendor and device by name, any subsystem, plus the driver data */
#ifndef PCI_DEVICE_DATA
#define PCI_DEVICE_DATA(vend, dev, data) \
	.vendor = PCI_VENDOR_ID_##vend, .device = PCI_DEVICE_ID_##vend##_##dev, \
	.subvendor = (~0U), .subdevice = (~0U), .driver_data = (unsigned long)(data)
#endif

/* 5. sparse annotations. uapi/sound/asound.h line 172 is "typedef int __bitwise snd_pcm_access_t;"; without these defined, the typedef
 *    fails and every snd_pcm_*_t and snd_ctl_elem_*_t after it is unknown. They are empty in a normal (non-sparse) build. */
#ifndef __bitwise
#define __bitwise
#endif
#ifndef __force
#define __force
#endif
#ifndef __must_check
#define __must_check
#endif

/* 6. struct irq_chip. include/linux/soundwire/sdw.h embeds one ("struct irq_chip irq_chip;") in struct sdw_bus. The census only needs a
 *    complete type with the members drivers name; the real one has more, none of which a syntax check can use. */
#ifndef NMX_IRQ_CHIP_DEFINED
#define NMX_IRQ_CHIP_DEFINED
struct irq_data {
	unsigned int irq;
	unsigned long hwirq;
	void *chip_data;
};
struct irq_chip {
	const char *name;
	void (*irq_ack)(struct irq_data *data);
	void (*irq_mask)(struct irq_data *data);
	void (*irq_unmask)(struct irq_data *data);
	int (*irq_set_type)(struct irq_data *data, unsigned int flow_type);
	int (*irq_set_wake)(struct irq_data *data, unsigned int on);
	unsigned long flags;
};
#endif


/* 7. KBUILD_MODNAME is the module's name string; Linux's build passes it on the command line per module. One default for the census. */
#ifndef KBUILD_MODNAME
#define KBUILD_MODNAME "snd_sof"
#endif

/* 8. include/sound/soc.h gives struct soc_mixer_control, soc_enum, soc_bytes_ext and others a "struct snd_soc_dobj dobj" member only
 *    under CONFIG_SND_SOC_TOPOLOGY, and the SOF topology code reads it. The topology code is part of what is being checked. */
#ifndef CONFIG_SND_SOC_TOPOLOGY
#define CONFIG_SND_SOC_TOPOLOGY 1
#endif

/* 9. calls LinuxKPI's pm_runtime.h and debugfs.h do not have. Runtime PM and debugfs do nothing in the census. */
struct device;
struct dentry;
static inline int pm_runtime_idle(struct device *dev) { (void)dev; return 0; }
static inline bool pm_runtime_active(struct device *dev) { (void)dev; return true; }
#include <nmx_pm.h>

/* 9b. struct acpi_device_id as in include/linux/mod_devicetable.h (id string, driver data, class and class mask). */
#ifndef ACPI_ID_LEN
#define ACPI_ID_LEN 16
#endif
struct acpi_device_id {
	unsigned char id[ACPI_ID_LEN];
	unsigned long driver_data;
	unsigned int cls;
	unsigned int cls_msk;
};
static inline int dma_coerce_mask_and_coherent(struct device *dev, unsigned long long mask) { (void)dev; (void)mask; return 0; }

/* 9c. acpi_match_device() returns the matching table entry (or NULL), not an int */
static inline const struct acpi_device_id *acpi_match_device(const struct acpi_device_id *ids, const struct device *dev)
{
	(void)ids; (void)dev;
	return 0;
}

/* 9d. CONFIG options. sound/soc/sof headers declare the real API only under IS_ENABLED(CONFIG_X) and give inline stubs otherwise, while the
 *     .c file that defines the API is compiled only with CONFIG_X (its Makefile). Compiling the .c with the option off makes the stub and the
 *     definition collide. kconfig-from-makefiles.py reads the Makefiles of the tree under test, turns on every option that gates a file the
 *     census compiles, and prints the file -> option table. */
#if defined(__has_include)
#if __has_include(<nmx_kconfig.h>)
#include <nmx_kconfig.h>
#endif
#endif

/* 9e. Linux's own sources and headers are built with __KERNEL__. uapi/sound/asound.h tests "__KERNEL__ || __linux__" and otherwise takes the
 *     userspace branch (<endian.h>, <sys/ioctl.h>), which does not exist here. */
#ifndef __KERNEL__
#define __KERNEL__ 1
#endif
/*     With __KERNEL__ the header uses Linux's 64-bit timespec (uapi/linux/time_types.h), which LinuxKPI does not have. Same layout. */
#ifndef _UAPI_LINUX_TIME_TYPES_H
#define _UAPI_LINUX_TIME_TYPES_H
struct __kernel_timespec { long long tv_sec; long long tv_nsec; };
#endif

/* 10. constants Linux headers and sound code name. ESTRPIPE is 86 on Linux, which is a different errno on FreeBSD, so it takes 200:
 *     above FreeBSD's ELAST (97) and clear of the Linux-compat values LinuxKPI defines (126, 133 and 512 up). Census only. */
#ifndef PLATFORM_DEVID_NONE
#define PLATFORM_DEVID_NONE (-1)
#define PLATFORM_DEVID_AUTO (-2)
#endif
#ifndef ESTRPIPE
#define ESTRPIPE 200
#endif
static inline int debugfs_file_get(struct dentry *d) { (void)d; return 0; }
static inline void debugfs_file_put(struct dentry *d) { (void)d; }

/* 12. Linux 7.x names and helpers LinuxKPI predates (sound/soc/sof, hda, 7.3).
 *     system_dfl_wq: the default unbound queue, renamed from system_unbound_wq's older alias; one queue is enough for the census. */
#ifndef system_dfl_wq
#define system_dfl_wq system_wq
#endif
/* ACPI device properties and runtime-PM requests the AMD ACP code calls. acpi_dev_get_property is only declared (the link census keeps reporting it: a
 * real ACPI _DSD property read, see docs/asoc-lite-runtime-todo.md); pm_request_resume is a no-op like the other runtime-PM calls above. */
struct acpi_device; union acpi_object;
typedef unsigned int acpi_object_type;
int acpi_dev_get_property(const struct acpi_device *adev, const char *name, acpi_object_type type, const union acpi_object **obj);
static inline int pm_request_resume(struct device *dev) { (void)dev; return 0; }
/* 13. What sound/core, sound/soc core files need from the VFS, errno and lockdep (census only: no runtime behind these).
 *     Linux errno values LinuxKPI/FreeBSD lack get numbers above FreeBSD's range, like ESTRPIPE. */
#ifndef EBADFD
#define EBADFD 201
#endif
#ifndef ENOTSUPP
#define ENOTSUPP 202
#endif
#ifndef EREMOTEIO
#define EREMOTEIO 203
#endif
struct inode; struct file;
static inline unsigned int imajor(const struct inode *inode) { (void)inode; return 0; }
static inline unsigned int iminor(const struct inode *inode) { (void)inode; return 0; }
static inline int stream_open(struct inode *inode, struct file *filp) { (void)inode; (void)filp; return 0; }
#ifndef lockdep_assert_held_write
#define lockdep_assert_held_write(l) do { (void)(l); } while (0)
#define lockdep_assert_held_read(l) do { (void)(l); } while (0)
#endif
#include <nmx_kapi.h>
#ifndef GFP_DMA
#define GFP_DMA 0x01u      /* only the name matters in a syntax census */
#endif
#ifndef dev_vdbg
#define dev_vdbg(dev, fmt, ...) do { (void)(dev); } while (0)
#endif
static inline int isalnum(int c) { return (c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z'); }
/* include/linux/seq_file.h: a seq_file-backed debugfs/proc file from <name>_show; the census only needs the names to exist */
#ifndef DEFINE_SHOW_ATTRIBUTE
#define DEFINE_SHOW_ATTRIBUTE(__name) \
	static int __name ## _open(struct inode *inode, struct file *file) { (void)inode; (void)file; return 0; } \
	static const struct file_operations __name ## _fops = { .open = __name ## _open }
#endif
#define atomic_inc_unless_negative(v) ({ int __nmx_o = atomic_read(v); if (__nmx_o >= 0) atomic_inc(v); __nmx_o >= 0; })   /* census only: not atomic as written */
/* 14. sound/core and ASoC core: sysfs attributes, file-ops helpers, CONFIG ints, errno identity.
 *     DEVICE_ATTR_RO/RW/WO: Linux builds <name>_show / <name>_store into dev_attr_<name>; LinuxKPI has DEVICE_ATTR only. */
#ifndef DEVICE_ATTR_RW
#define DEVICE_ATTR_RW(_name) DEVICE_ATTR(_name, 0644, _name##_show, _name##_store)
#define DEVICE_ATTR_RO(_name) DEVICE_ATTR(_name, 0444, _name##_show, NULL)
#define DEVICE_ATTR_WO(_name) DEVICE_ATTR(_name, 0200, NULL, _name##_store)
#endif
#ifndef CONFIG_SND_MAJOR
#define CONFIG_SND_MAJOR 116   /* sound/Kconfig default */
#endif
#define fops_get(fops) (fops)
#define fops_put(fops) do { (void)(fops); } while (0)
/* LinuxKPI "inode" is a vnode: the file mode lives in a different field; the census only needs the member to exist */
#define i_mode v_type
struct sigio;
void pgsigio(struct sigio **, int, int);
#define atomic_dec_unless_positive(v) ({ int __nmx_o = atomic_read(v); if (__nmx_o <= 0) atomic_dec(v); __nmx_o <= 0; })   /* census only: not atomic as written */
static inline unsigned long lcm(unsigned long a, unsigned long b)
{ unsigned long x = a, y = b, t; while (y) { t = x % y; x = y; y = t; } return (a && b) ? (a / x) * b : 0; }

/* 11. Linux functions the SOF sources call that LinuxKPI does not declare (an undeclared call is an implicit int, which then fails as an
 *     int-to-pointer conversion). Declarations with Linux's signatures, doing nothing: this is a syntax census. */
struct pci_dev; struct file; struct file_operations; struct xarray;
static inline void *pci_ioremap_bar(struct pci_dev *pdev, int bar) { (void)pdev; (void)bar; return 0; }
static inline void *devm_kmalloc_array(struct device *dev, unsigned long n, unsigned long size, unsigned int gfp) { (void)dev; (void)n; (void)size; (void)gfp; return 0; }
static inline const void *device_get_match_data(const struct device *dev) { (void)dev; return 0; }
static inline struct dentry *debugfs_create_file_aux_num(const char *name, unsigned short mode, struct dentry *parent, void *data, int aux_num, const struct file_operations *fops)
{ (void)name; (void)mode; (void)parent; (void)data; (void)aux_num; (void)fops; return 0; }
static inline int debugfs_get_aux_num(const struct file *f) { (void)f; return 0; }
static inline int enable_irq_wake(unsigned int irq) { (void)irq; return 0; }
static inline int disable_irq_wake(unsigned int irq) { (void)irq; return 0; }
static inline int of_machine_is_compatible(const char *compat) { (void)compat; return 0; }
static inline int parse_int_array_user(const char *from, unsigned long count, int **array) { (void)from; (void)count; (void)array; return 0; }
static inline bool soc_intel_is_apl(void) { return false; }
static inline unsigned long virt_to_phys(volatile void *addr) { (void)addr; return 0; }
/* xa_for_each_start(xa, index, entry, start): the census never runs it, so the loop body is only parsed. */
#define xa_for_each_start(xa, index, entry, start) \
	for ((void)(xa), (index) = (start), (entry) = 0; (entry) != 0; )

#endif
