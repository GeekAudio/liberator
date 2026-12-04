/*
 * Force-included before every ath10k / ath common source in the compile census (wifi-census.sh, driver ath10k).
 *
 * 1. Tracepoints. The port layer's linux/tracepoint.h defines TP_PROTO(args...) as "(args)" and its own TRACE_EVENT /
 *    DEFINE_EVENT around that. ath10k/trace.h and ath/trace.h (built without CONFIG_ATH10K_TRACING / CONFIG_ATH_TRACEPOINTS)
 *    define their own empty trace_<name>(proto) functions, and Linux's TP_PROTO(args...) is plain "args", so the extra
 *    parentheses made "trace_x((struct ath10k *ar, ...))". Here TP_PROTO is Linux's form and the port macros are
 *    redefined to match, plus the trace_<name>_enabled() helper that ath10k/debug.h calls.
 * 2. ether_addr_equal_64bits(): in Linux's etherdevice.h, missing from the port layer's copy (ath/main.c needs it).
 *
 * Census-side only; the port-layer fix for both belongs in Daemon/compat/include (linux/tracepoint.h, linux/etherdevice.h).
 */
#ifndef NMX_ATH_PRE_H
#define NMX_ATH_PRE_H
#include <linux/tracepoint.h>
#include <linux/etherdevice.h>
#include <lkpi/wifi_kapi.h>   /* kernel sockets, irq, MSI, resources, device-tree and skb helpers the Qualcomm drivers use */
#include <lkpi/iwl_kapi.h>   /* Intel Wi-Fi: scatter-gather, DMA pools, PCI rescan, MSI-X, PTP, per-CPU, hw-address lists */
#include <lkpi/brcm_kapi.h>   /* brcmfmac census only (guarded by NMX_CENSUS_BRCMFMAC): net_device surface, bcma/ssb constants */
#include <linux/notifier.h>   /* struct notifier_block: ath12k/ahb.h embeds one and reaches it only through headers the port lacks */

#undef TP_PROTO
#define TP_PROTO(args...) args
#undef TRACE_EVENT
#define TRACE_EVENT(name, proto, args, ...) \
	static inline void trace_##name(proto) { } \
	static inline bool trace_##name##_enabled(void) { return false; }
#undef DEFINE_EVENT
#define DEFINE_EVENT(template, name, proto, args) \
	static inline void trace_##name(proto) { } \
	static inline bool trace_##name##_enabled(void) { return false; }

#ifndef ether_addr_equal_64bits
static inline bool ether_addr_equal_64bits(const u8 *a, const u8 *b)
{
	return !memcmp(a, b, 6);
}
#define ether_addr_equal_64bits ether_addr_equal_64bits
#endif

/*
 * 3. Names Linux has and the port layer lacks (each #ifndef-guarded, so a port-layer addition wins). The matching port-layer patch is
 *    docs/rtw89-compat-ath-wifi.patch.
 *    - __cpu_to_le64 / __le64_to_cpu and the __be forms: the double-underscore aliases of the macros lkpi/bits.h already has.
 *    - ECOMM, ELNRNG: Linux errno values; the port's errno numbers follow FreeBSD, so these sit above its range.
 *    - UUID_STRING_LEN, PCI_VENDOR_ID_ATHEROS / UBIQUITI: constants.
 *    - module_param type names: `bool` is macro-expanded to _Bool before it is pasted onto LKPI_PARAM_, and `ulong` has no entry.
 *      ulong is mapped to uint here only so the file compiles; the port-layer patch adds a real ulong enumerator.
 *    - isprint / isascii: macros (lkpi/ctype.h has the other classes as functions; the SDK <ctype.h> would redefine them).
 *    - simple_open, simple_read_from_buffer, default_llseek: declared, not defined, so the link census reports them.
 */
#ifndef isprint
#define isprint(c) ((unsigned)(c) - 0x20u < 0x5fu)
#define isascii(c) ((unsigned)(c) < 0x80u)
#endif
#ifndef __cpu_to_le64
#define __cpu_to_le64 cpu_to_le64
#define __le64_to_cpu le64_to_cpu
#define __cpu_to_be16 cpu_to_be16
#define __cpu_to_be32 cpu_to_be32
#define __cpu_to_be64 cpu_to_be64
#define __be16_to_cpu be16_to_cpu
#define __be32_to_cpu be32_to_cpu
#define __be64_to_cpu be64_to_cpu
#endif
#ifndef ECOMM
#define ECOMM 1070
#endif
#ifndef ELNRNG
#define ELNRNG 1048
#endif
#ifndef UUID_STRING_LEN
#define UUID_STRING_LEN 36
#endif
#ifndef PCI_VENDOR_ID_ATHEROS
#define PCI_VENDOR_ID_ATHEROS 0x168c
#endif
#ifndef PCI_VENDOR_ID_UBIQUITI
#define PCI_VENDOR_ID_UBIQUITI 0x0777
#endif
#ifndef LKPI_PARAM_ULONG_ENUM   /* defined by the port-layer patch, which adds the real enumerator */
#define LKPI_PARAM__Bool LKPI_PARAM_bool
#define LKPI_PARAM_ulong LKPI_PARAM_uint
#endif
#ifndef ENOMEDIUM
#define ENOMEDIUM 1123
#endif
/* functions the port layer does not define yet: declared so the compile sees them, left undefined so the link census lists them */
u32 crc32_le(u32 crc, const void *p, size_t len);
struct sk_buff *skb_realloc_headroom(struct sk_buff *skb, unsigned int headroom);
struct pci_dev;
int pci_request_region(struct pci_dev *pdev, int bar, const char *name);
void pci_release_region(struct pci_dev *pdev, int bar);
int pci_enable_msi(struct pci_dev *pdev);
void pci_disable_msi(struct pci_dev *pdev);
/* module_init / module_exit: the Linux entry points. Here they only type-check the function; the port's own start-up runs the probe. */
#ifndef module_init
#define module_init(f) static int (*nmx_mod_init_##f)(void) __attribute__((unused)) = f;
#define module_exit(f) static void (*nmx_mod_exit_##f)(void) __attribute__((unused)) = f;
#endif
int request_irq(unsigned int irq, irqreturn_t (*handler)(int, void *), unsigned long flags, const char *name, void *dev);
/* device tree, NVMEM, SMBIOS, PM QoS: the platform-firmware paths ath10k tries on SoC and embedded boards; a PCIe card on a Mac has none of them. */
struct device_node; struct nvmem_cell;
int of_property_read_u8(const struct device_node *np, const char *propname, u8 *out_value);
int of_property_read_u8_array(const struct device_node *np, const char *propname, u8 *out_values, size_t sz);
int of_property_read_string(const struct device_node *np, const char *propname, const char **out_string);
int of_property_read_string_index(const struct device_node *np, const char *propname, int index, const char **output);
struct nvmem_cell *devm_nvmem_cell_get(struct device *dev, const char *id);
int device_get_mac_address(struct device *dev, char *addr);
struct pm_qos_request { int nmx_unused; };
void cpu_latency_qos_add_request(struct pm_qos_request *req, s32 value);
void cpu_latency_qos_remove_request(struct pm_qos_request *req);
/* uapi/linux/qrtr.h (reached as linux/qrtr.h) takes this type from linux/socket.h, which the port does not have */
#ifndef __KERNEL_SA_FAMILY_T_DEFINED
#define __KERNEL_SA_FAMILY_T_DEFINED
typedef unsigned short __kernel_sa_family_t;
#endif
#ifndef PCI_VENDOR_ID_QCOM
#define PCI_VENDOR_ID_QCOM 0x17cb
#endif
/* ath11k / ath12k / MHI: constants, no-op annotations and declared-only calls (left undefined so the link census lists them) */
#ifndef TRACE_DEFINE_ENUM
#define TRACE_DEFINE_ENUM(x)
#define TRACE_DEFINE_SIZEOF(x)
#endif
#ifndef noinline_for_stack
#define noinline_for_stack noinline
#endif
#ifndef prefetch
#define prefetch(x) __builtin_prefetch(x)
#endif
#ifndef IRQF_NOBALANCING
#define IRQF_NOBALANCING 0x00000800
#endif
#ifndef ETOOSMALL
#define ETOOSMALL 1525
#endif
#ifndef ELFMAG
#define ELFMAG "\177ELF"
#define SELFMAG 4
#endif
#ifndef PCI_MSI_FLAGS
#define PCI_MSI_FLAGS 2
#define PCI_MSI_FLAGS_ENABLE 0x0001
#define PCI_MSI_ADDRESS_LO 4
#define PCI_MSI_ADDRESS_HI 8
#endif
#ifndef RCU_LOCKDEP_WARN
#define RCU_LOCKDEP_WARN(c, s) do { } while (0)
#define lockdep_assert_in_rcu_read_lock() do { } while (0)
#endif
#ifndef KHZ_TO_MHZ
#define KHZ_PER_MHZ 1000UL
#define MHZ_PER_GHZ 1000UL
#define KHZ_TO_MHZ(freq) ((freq) / KHZ_PER_MHZ)
#define MHZ_TO_KHZ(freq) ((freq) * KHZ_PER_MHZ)
#endif
void pm_wakeup_event(struct device *dev, unsigned int msec);
int atomic_dec_if_positive(atomic_t *v);
void *memset32(u32 *s, u32 v, size_t count);
int smp_processor_id(void);
extern int fips_enabled;
struct file; struct inode;
int simple_open(struct inode *inode, struct file *file);
long simple_read_from_buffer(void *to, unsigned long count, long long *ppos, const void *from, unsigned long available);
long long default_llseek(struct file *file, long long offset, int whence);
#endif
