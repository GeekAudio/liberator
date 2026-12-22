/*
 * iwl_kapi.h
 * RTW89 for macOS
 *
 * Kernel interfaces the Intel Wi-Fi driver (iwlwifi, mvm and mld op modes) uses that neither the rest of the compat layer nor wifi_kapi.h has:
 * scatter-gather lists, DMA pools and page mapping, PCI hotplug and MSI-X, PTP clocks, per-CPU data, hardware-address lists, lock-map
 * annotations and a few skb and mac80211 helpers. Types carry the members the driver touches; constants carry the Linux numeric values;
 * every function is declared and not defined, so a link against the runtime lists exactly what still has to be provided. Macros that only
 * wrap an existing primitive, or only annotate, are defined here. What the mac80211 / cfg80211 layer lacks for the newest standards
 * (UHR, NPCA, NAN, rate control plug-ins) is deliberately NOT declared here: the compile census reports it as the real list.
 *
 * Written for this port from the public API (names, argument order, return values); no Linux source text is copied.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef LKPI_IWL_KAPI_H
#define LKPI_IWL_KAPI_H
#include <lkpi/lkpi.h>
#include <lkpi/wifi_kapi.h>

#ifndef ____cacheline_aligned_in_smp
#define ____cacheline_aligned_in_smp
#endif
#ifndef __cacheline_aligned_in_smp
#define __cacheline_aligned_in_smp
#endif
#ifndef TRUE
#define TRUE 1
#endif
#define __acquire(x) (void)0
#define __release(x) (void)0
#define HWEIGHT32(w) ((unsigned int)__builtin_popcount((unsigned int)(w)))
#define __le16_to_cpup(p) le16_to_cpu(*(p))
#define __le32_to_cpup(p) le32_to_cpu(*(p))

/* ---- pages, DMA mapping, DMA pools, per-CPU ---- */
void free_pages(unsigned long addr, unsigned int order);
#define SLAB_HWCACHE_ALIGN 0x00002000UL
#define DMA_ATTR_SKIP_CPU_SYNC (1UL << 5)
struct page;
struct dma_pool;
struct dma_pool *dmam_pool_create(const char *name, struct device *dev, size_t size, size_t align, size_t allocation);
void *dma_pool_alloc(struct dma_pool *pool, gfp_t mem_flags, dma_addr_t *handle);
void dma_pool_free(struct dma_pool *pool, void *vaddr, dma_addr_t addr);
dma_addr_t dma_map_page(struct device *dev, struct page *page, size_t offset, size_t size, enum dma_data_direction dir);
dma_addr_t dma_map_page_attrs(struct device *dev, struct page *page, size_t offset, size_t size, enum dma_data_direction dir, unsigned long attrs);
void dma_unmap_page(struct device *dev, dma_addr_t addr, size_t size, enum dma_data_direction dir);
#define alloc_percpu(type) ((type *)__alloc_percpu(sizeof(type), __alignof__(type)))
#define per_cpu_ptr(p, cpu) ((void)(cpu), (p))
unsigned int num_online_cpus(void);
#define for_each_possible_cpu(cpu) for ((cpu) = 0; (cpu) < num_online_cpus(); (cpu)++)
typedef struct cpumask cpumask_t;
int irq_set_affinity_hint(unsigned int irq, const struct cpumask *m);

/* ---- scatter-gather ---- */
struct scatterlist { unsigned long page_link; unsigned int offset; unsigned int length; dma_addr_t dma_address; unsigned int dma_length; };
struct scatterlist *sg_next(struct scatterlist *sg);
void sg_init_table(struct scatterlist *sgl, unsigned int nents);
void sg_set_page(struct scatterlist *sg, struct page *page, unsigned int len, unsigned int offset);
void sg_chain(struct scatterlist *prv, unsigned int prv_nents, struct scatterlist *sgl);
int sg_nents(struct scatterlist *sg);
size_t sg_pcopy_from_buffer(struct scatterlist *sgl, unsigned int nents, const void *buf, size_t buflen, off_t skip);
#define for_each_sg(sglist, sg, nr, __i) for ((__i) = 0, (sg) = (sglist); (__i) < (nr); (__i)++, (sg) = sg_next(sg))
struct sg_table { struct scatterlist *sgl; unsigned int nents; unsigned int orig_nents; };
void dma_unmap_sgtable(struct device *dev, struct sg_table *sgt, enum dma_data_direction dir, unsigned long attrs);
void _devcd_free_sgtable(void *data);
void dev_coredumpsg(struct device *dev, struct scatterlist *table, size_t datalen, gfp_t gfp);

/* ---- modules, firmware, locks ---- */
bool try_module_get(struct module *module);
void module_put(struct module *module);
int request_module_nowait(const char *fmt, ...);
int request_firmware_nowait(struct module *module, bool uevent, const char *name, struct device *device, gfp_t gfp, void *context,
			    void (*cont)(const struct firmware *fw, void *context));
struct lockdep_map { int unused; };
#define lock_map_acquire(l) ((void)0)        /* lock-order annotations only: no lockdep here */
#define lock_map_acquire_read(l) ((void)0)
#define lock_map_release(l) ((void)0)
#define KUNIT_STATIC_STUB_REDIRECT(fn, ...) ((void)0)
/* guard(name)(args): a scope guard built from a lock and an unlock expression over _T */
#ifndef DEFINE_GUARD
#define DEFINE_GUARD(_name, _type, _lock, _unlock) \
	typedef _type class_##_name##_t; \
	static inline void class_##_name##_destructor(_type *_p) { _type _T = *_p; (void)_T; _unlock; } \
	static inline _type class_##_name##_constructor(_type _T) { _lock; return _T; }
#endif
/* an on-stack structure with a trailing flexible array of "count" elements, zeroed */
#define DEFINE_RAW_FLEX(type, name, member, count) \
	union { u8 name##_bytes[sizeof(type) + (count) * sizeof(*((type *)0)->member)]; type name##_obj; } name##_storage = { { 0 } }; \
	type *name = &name##_storage.name##_obj
#define __struct_size(p) ((size_t)__builtin_dynamic_object_size((p), 0))
#define spin_lock_nested(l, sub) spin_lock(l)
int spin_trylock_bh(spinlock_t *lock);
int atomic_fetch_add_unless(atomic_t *v, int a, int u);
void list_replace_init(struct list_head *old, struct list_head *new);
void *bsearch(const void *key, const void *base, size_t num, size_t size, int (*cmp)(const void *key, const void *elt));
u64 mul_u64_u64_div_u64(u64 a, u64 mul, u64 div);
void rtnl_lock(void);
void rtnl_unlock(void);
int device_reprobe(struct device *dev);
void device_release_driver(struct device *dev);

/* ---- PCI: hotplug/rescan, slots, MSI-X, managed mapping ---- */
#define PCI_DEVFN(slot, func) ((((slot) & 0x1f) << 3) | ((func) & 0x07))
#define PCI_SLOT(devfn) (((devfn) >> 3) & 0x1f)
#define PCI_FUNC(devfn) ((devfn) & 0x07)
#define PCI_BASE_ADDRESS_0 0x10
#define PCI_BASE_ADDRESS_MEM_TYPE_64 0x04
#define PCI_EXP_LNKSTA 0x12
#define PCI_EXP_LNKSTA_CLS 0x000f
#define PCI_EXP_LNKSTA_CLS_8_0GB 0x0003
#define PCI_EXT_CAP_ID_ERR 0x01
#define PCI_ERR_ROOT_COMMAND 0x2c
#define PCI_ERR_ROOT_ERR_SRC 0x34
struct msix_entry { u32 vector; u16 entry; };
struct pci_device_id;
struct pci_dev *pci_dev_get(struct pci_dev *dev);
void pci_dev_put(struct pci_dev *dev);
struct pci_dev *pci_get_slot(struct pci_bus *bus, unsigned int devfn);
struct pci_dev *pcie_find_root_port(struct pci_dev *dev);
const struct pci_device_id *pci_match_id(const struct pci_device_id *ids, struct pci_dev *dev);
bool pci_pme_capable(struct pci_dev *dev, pci_power_t state);
int pci_reset_function(struct pci_dev *dev);
void pci_lock_rescan_remove(void);
void pci_unlock_rescan_remove(void);
unsigned int pci_rescan_bus(struct pci_bus *bus);
void pci_stop_and_remove_bus_device(struct pci_dev *dev);
int pci_enable_msix_range(struct pci_dev *dev, struct msix_entry *entries, int minvec, int maxvec);
int pcim_request_all_regions(struct pci_dev *pdev, const char *name);
void *const *pcim_iomap(struct pci_dev *pdev, int bar, unsigned long maxlen);
struct pci_dev *pci_get_device(unsigned int vendor, unsigned int device, struct pci_dev *from);
#define for_each_pci_dev(d) while (((d) = pci_get_device(PCI_ANY_ID, PCI_ANY_ID, (d))) != NULL)

/* ---- PTP clock ---- */
struct timespec64;
struct ptp_clock;
struct ptp_system_timestamp;
struct system_device_crosststamp { ktime_t device; ktime_t sys_systime; int clock_id; };
struct ptp_clock_info {
	struct module *owner;
	char name[32];
	s32 max_adj;
	int (*adjfine)(struct ptp_clock_info *ptp, long scaled_ppm);
	int (*adjtime)(struct ptp_clock_info *ptp, s64 delta);
	int (*gettime64)(struct ptp_clock_info *ptp, struct timespec64 *ts);
	int (*gettimex64)(struct ptp_clock_info *ptp, struct timespec64 *ts, struct ptp_system_timestamp *sts);
	int (*settime64)(struct ptp_clock_info *ptp, const struct timespec64 *ts);
	int (*getcrosststamp)(struct ptp_clock_info *ptp, struct system_device_crosststamp *cts);
};
struct ptp_clock *ptp_clock_register(struct ptp_clock_info *info, struct device *parent);
int ptp_clock_unregister(struct ptp_clock *ptp);
int ptp_clock_index(struct ptp_clock *ptp);
struct timespec64 ns_to_timespec64(const s64 nsec);
ktime_t ktime_sub_ns(const ktime_t kt, u64 nsval);
#ifndef CLOCK_REALTIME
#define CLOCK_REALTIME 0
#endif
#ifndef CLOCK_BOOTTIME
#define CLOCK_BOOTTIME 7
#endif

/* ---- network core: skb helpers, hardware-address lists, checksums, IPv6 ---- */
#define NETIF_F_TSO ((netdev_features_t)1 << 16)
#define NETIF_F_TSO6 ((netdev_features_t)1 << 20)
struct in6_addr { union { u8 u6_addr8[16]; __be16 u6_addr16[8]; __be32 u6_addr32[4]; } in6_u; };
#define s6_addr in6_u.u6_addr8
struct skb_shared_hwtstamps { ktime_t hwtstamp; };
struct skb_shared_hwtstamps *skb_hwtstamps(struct sk_buff *skb);
struct netdev_hw_addr { u8 addr[ETH_ALEN]; };
struct netdev_hw_addr_list { int count; };
#define netdev_hw_addr_list_count(l) ((l)->count)
#define netdev_hw_addr_list_for_each(ha, l) for ((ha) = NULL; (ha) != NULL; )
void netdev_rss_key_fill(void *buffer, size_t len);
bool skb_is_gso(const struct sk_buff *skb);
int __skb_linearize(struct sk_buff *skb);
void *skb_frag_address(const void *frag);
dma_addr_t skb_frag_dma_map(struct device *dev, const void *frag, size_t offset, size_t size, enum dma_data_direction dir);
void skb_postpush_rcsum(struct sk_buff *skb, const void *start, unsigned int len);
unsigned int tcp_hdrlen(const struct sk_buff *skb);
__sum16 csum_unfold(__sum16 n);
bool ether_addr_equal_unaligned(const u8 *addr1, const u8 *addr2);
#endif
