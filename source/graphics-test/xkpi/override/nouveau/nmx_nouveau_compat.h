/* Linux interfaces nouveau needs that the xkpi LinuxKPI headers do not provide: struct i2c_board_info,
 * the maple tree, refcount_dec_and_mutex_lock and unrcu_pointer. Included through nmx_nouveau_config.h.
 *
 * Only the first, third and fourth are complete. The maple tree here is the type and prototypes the compiler needs; it has
 * no implementation yet (nouveau_uvmm.c keeps its VA regions in one), so linking nouveau needs either a maple tree or
 * a replacement in nouveau_uvmm.c. Layouts follow Linux 6.14 (include/linux/i2c.h, include/linux/maple_tree.h). */
#ifndef NMX_NOUVEAU_COMPAT_H
#define NMX_NOUVEAU_COMPAT_H

#include <linux/types.h>
#include <linux/spinlock.h>
#include <linux/mutex.h>
#include <linux/refcount.h>

/* ---- struct i2c_board_info (nvkm i2c bus.c, therm/ic.c, dispnv04) ---- */
#ifndef I2C_NAME_SIZE
#define I2C_NAME_SIZE 20
#endif
struct device_node;
struct fwnode_handle;
struct software_node;
struct resource;
#ifndef I2C_BOARD_INFO
struct i2c_board_info {
	char type[I2C_NAME_SIZE];
	unsigned short flags;
	unsigned short addr;
	const char *dev_name;
	void *platform_data;
	struct device_node *of_node;
	struct fwnode_handle *fwnode;
	const struct software_node *swnode;
	const struct resource *resources;
	unsigned int num_resources;
	int irq;
};
#define I2C_BOARD_INFO(dev_type, dev_addr) .type = dev_type, .addr = (dev_addr)
#endif

/* ---- refcount_dec_and_mutex_lock ----
 * Linux first tries to drop a reference that is not the last without the lock; this takes the lock first, which has the
 * same result (true with the mutex held only when the count reached zero) and costs one lock round trip. */
static inline bool
refcount_dec_and_mutex_lock(refcount_t *r, struct mutex *lock)
{
	mutex_lock(lock);
	if (refcount_dec_and_test(r))
		return true;
	mutex_unlock(lock);
	return false;
}

/* ---- unrcu_pointer: the pointer without its __rcu annotation (a no-op without sparse) ---- */
#ifndef unrcu_pointer
#define unrcu_pointer(p) ((__typeof__(p))(p))
#endif

/* ---- maple tree (types and prototypes only; see the header comment) ---- */
#ifndef _LINUX_MAPLE_TREE_H
#define _LINUX_MAPLE_TREE_H
#define MT_FLAGS_LOCK_EXTERN 0x300
struct maple_tree {
	union {
		spinlock_t ma_lock;
		void *ma_external_lock;
	};
	unsigned int ma_flags;
	void *ma_root;
};
struct ma_state {
	struct maple_tree *tree;
	unsigned long index;
	unsigned long last;
	void *node;
	unsigned long min;
	unsigned long max;
	void *alloc;
	unsigned char status;
	unsigned char depth;
	unsigned char offset;
	unsigned char mas_flags;
};
#define MA_STATE(name, mt, first, end) \
	struct ma_state name = { .tree = (mt), .index = (first), .last = (end), .min = 0, .max = ~0UL }
void mt_init_flags(struct maple_tree *mt, unsigned int flags);
void mt_set_external_lock(struct maple_tree *mt, struct mutex *lock);
bool mtree_empty(const struct maple_tree *mt);
void *mas_walk(struct ma_state *mas);
void *mas_find(struct ma_state *mas, unsigned long max);
void *mas_erase(struct ma_state *mas);
int mas_store_gfp(struct ma_state *mas, void *entry, gfp_t gfp);
#define mas_for_each(__mas, __entry, __max) \
	while (((__entry) = mas_find((__mas), (__max))) != NULL)
#endif /* _LINUX_MAPLE_TREE_H */

/* ---- second group ---- */
#include <linux/device.h>

/* ---- PCI ids, IOMMU prot flags, workqueue limit, user address limit, i2c bit algorithm, component framework ---- */
#ifndef PCI_VENDOR_ID_NVIDIA
#define PCI_VENDOR_ID_NVIDIA 0x10de
#endif
#ifndef PCI_VENDOR_ID_NVIDIA_SGS
#define PCI_VENDOR_ID_NVIDIA_SGS 0x104a
#endif
#ifndef IOMMU_READ
#define IOMMU_READ (1 << 0)   /* include/linux/iommu.h */
#define IOMMU_WRITE (1 << 1)
#endif
#ifndef WQ_MAX_ACTIVE
#define WQ_MAX_ACTIVE 2048    /* include/linux/workqueue.h, Linux 6.14 */
#endif
#ifndef TASK_SIZE
/* gsp/r535.c reports it as the GPU-visible user VA limit: the x86-64 value. A port decision for the macOS process model. */
#define TASK_SIZE 0x00007ffffffff000UL
#endif
struct i2c_algorithm;   /* LinuxKPI's own definition (linux/i2c.h); only the symbol below is added */
extern const struct i2c_algorithm i2c_bit_algo;   /* nvkm i2c bus.c compares against its address */
#ifndef _LINUX_COMPONENT_H
#define _LINUX_COMPONENT_H
struct component_ops {   /* include/linux/component.h */
	int (*bind)(struct device *comp, struct device *master, void *master_data);
	void (*unbind)(struct device *comp, struct device *master, void *master_data);
};
int component_add(struct device *dev, const struct component_ops *ops);
void component_del(struct device *dev, const struct component_ops *ops);
#endif

/* ---- third round (the single-file errors). Prototypes only: they make the sources parse; the bodies are
 * port work. The Tegra-only ones (regulator, clk_get_rate, tegra_dev_iommu_get_stream_id, iommu_map) belong to the gk20a
 * and gp10b SoC code that a PCIe port can leave out. ---- */
#include <linux/list.h>
#include <linux/workqueue.h>

/* module_param(var, charp, perm): drm-kmod's moduleparam.h has no charp case, so the line parsed as a function declaration */
#ifndef LINUXKPI_PARAM_charp
#define LINUXKPI_PARAM_charp(name, var, perm)					\
	extern const char LINUXKPI_PARAM_DESC(name)[];				\
	LINUXKPI_PARAM_PASS(SYSCTL_STRING(LINUXKPI_PARAM_PARENT, OID_AUTO,	\
	LINUXKPI_PARAM_NAME(name), LINUXKPI_PARAM_PERM(perm), &(var), 0,	\
	LINUXKPI_PARAM_DESC(name)))
#endif

/* Linux alloc_workqueue takes a printf format and arguments; the LinuxKPI one takes the name only */
#undef alloc_workqueue
#define alloc_workqueue(fmt, flags, max_active, ...) linux_create_workqueue_common(fmt, max_active)

#ifndef DL_FLAG_STATELESS
#define DL_FLAG_STATELESS (1 << 0)
#endif
struct device_link;
struct device_link *device_link_add(struct device *consumer, struct device *supplier, u32 flags);
int pm_runtime_get(struct device *dev);
void mmu_notifier_synchronize(void);
int schedule_hrtimeout(void *expires, int mode);
void __mt_destroy(struct maple_tree *mt);
static inline void list_rotate_left(struct list_head *head)
{
	if (!list_empty(head))
		list_move_tail(head->next, head);
}
struct pci_dev;
int pci_enable_rom(struct pci_dev *pdev);
void pci_disable_rom(struct pci_dev *pdev);

/* i2c client (nvkm therm ic.c): the members it reads, plus the lookups it calls */
struct i2c_adapter;
struct i2c_client;
struct i2c_driver { int (*detect)(struct i2c_client *client, struct i2c_board_info *info); };
struct i2c_client {
	unsigned short flags;
	unsigned short addr;
	char name[I2C_NAME_SIZE];
	struct i2c_adapter *adapter;
	struct device dev;
	int irq;
};
struct i2c_client *i2c_new_client_device(struct i2c_adapter *adap, struct i2c_board_info const *info);
void i2c_unregister_device(struct i2c_client *client);
#define to_i2c_driver(d) ((struct i2c_driver *)(d))
struct thread;
int kern_kldload(struct thread *td, const char *file, int *fileid);   /* request_module() in kmod.h calls it */

/* gsp r535.c: ELF section lookup of the firmware image, and the ACPI calls of its optional-features code */
struct elf64_hdr {
	unsigned char e_ident[16];
	u16 e_type, e_machine;
	u32 e_version;
	u64 e_entry, e_phoff, e_shoff;
	u32 e_flags;
	u16 e_ehsize, e_phentsize, e_phnum, e_shentsize, e_shnum, e_shstrndx;
};
struct elf64_shdr {
	u32 sh_name, sh_type;
	u64 sh_flags, sh_addr, sh_offset, sh_size;
	u32 sh_link, sh_info;
	u64 sh_addralign, sh_entsize;
};
u32 acpi_evaluate_integer(void *handle, char *pathname, void *args, unsigned long long *data);
u32 acpi_get_next_object(u32 type, void *parent, void *child, void **next);
bool acpi_has_method(void *handle, const char *name);          /* nmx_nouveau_acpi.c, on AcpiGetHandle */
void nmx_acpi_handle_info(void *handle, const char *fmt, ...);
#define acpi_handle_info(handle, fmt, ...) nmx_acpi_handle_info((handle), fmt, ##__VA_ARGS__)

/* SoC (Tegra gk20a / gp10b) calls: prototypes so the files parse */
struct regulator;
struct clk;
struct iommu_domain;
int regulator_get_voltage(struct regulator *r);
int regulator_set_voltage(struct regulator *r, int min_uV, int max_uV);
unsigned long clk_get_rate(struct clk *clk);
bool tegra_dev_iommu_get_stream_id(struct device *dev, u32 *stream_id);
int iommu_map(struct iommu_domain *domain, unsigned long iova, u64 paddr, size_t size, int prot, gfp_t gfp);
size_t iommu_unmap(struct iommu_domain *domain, unsigned long iova, size_t size);

/* sprintf is not a kernel export (nvkm mxms.c uses it); nmx_nouveau_port.c answers with vsnprintf */
int nmx_sprintf(char *buf, const char *fmt, ...);
#define sprintf nmx_sprintf

#endif /* NMX_NOUVEAU_COMPAT_H */
