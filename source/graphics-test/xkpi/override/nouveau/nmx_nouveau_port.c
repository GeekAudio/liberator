/* Port glue for the nouveau objects: the Linux calls they make that xkpi does not provide. Written clean-room against the
 * Linux interfaces; first-cut behaviour is stated per group. UNVERIFIED until the link census compiles and links it.
 *   1  maple tree (nouveau_uvmm.c VA regions): a sorted array of non-overlapping ranges; the lock mode is ignored (nouveau's mutex
 *      already serialises every use).
 *   2  ffsll, sprintf, and the small kernel calls.
 *   4  stubs for pieces a desktop-first build leaves out: runtime PM, device links, the audio component, ROM BAR mapping, the
 *      I2C client bus, Tegra SoC services, the ACPI optimus / DSM handlers, module loading. Each answers "not present". */
#include <linux/types.h>
#include <linux/slab.h>
#include <linux/err.h>
#include <linux/kernel.h>
#include <linux/delay.h>
#include <linux/ktime.h>
#include <linux/string.h>
#include <linux/i2c.h>   /* the complete struct i2c_algorithm, for i2c_bit_algo below */
#include <drm/drm_connector.h>
#include <drm/drm_gem.h>
#include <drm/drm_file.h>
#include <drm/drm_vma_manager.h>

/* ---- 1 maple tree ---- */
struct nmx_mt_ent { unsigned long start, last; void *entry; };
struct nmx_mt { size_t n, cap; struct nmx_mt_ent *a; };

static struct nmx_mt *mt_of(struct maple_tree *mt) { return (struct nmx_mt *)mt->ma_root; }

void mt_init_flags(struct maple_tree *mt, unsigned int flags)
{
	mt->ma_flags = flags;
	mt->ma_root = NULL;
}
void mt_set_external_lock(struct maple_tree *mt, struct mutex *lock) { mt->ma_external_lock = lock; }
bool mtree_empty(const struct maple_tree *mt)
{
	const struct nmx_mt *t = (const struct nmx_mt *)mt->ma_root;
	return !t || t->n == 0;
}
void __mt_destroy(struct maple_tree *mt)
{
	struct nmx_mt *t = mt_of(mt);
	if (t) { kfree(t->a); kfree(t); }
	mt->ma_root = NULL;
}
/* index of the first entry whose range ends at or after `from` (n when none) */
static size_t mt_lower(const struct nmx_mt *t, unsigned long from)
{
	size_t lo = 0, hi = t ? t->n : 0;
	while (lo < hi) {
		size_t mid = (lo + hi) / 2;
		if (t->a[mid].last < from) lo = mid + 1; else hi = mid;
	}
	return lo;
}
void *mas_walk(struct ma_state *mas)
{
	struct nmx_mt *t = mt_of(mas->tree);
	size_t i = mt_lower(t, mas->index);
	mas->status = 1;
	if (t && i < t->n && t->a[i].start <= mas->index) {       /* inside an entry */
		mas->index = t->a[i].start; mas->last = t->a[i].last;
		return t->a[i].entry;
	}
	/* a gap: Linux leaves index/last at the gap's bounds, which __nouveau_uvma_region_insert reads */
	mas->last = (t && i < t->n) ? t->a[i].start - 1 : ~0UL;
	mas->index = (t && i > 0) ? t->a[i - 1].last + 1 : 0;
	return NULL;
}
void *mas_find(struct ma_state *mas, unsigned long max)
{
	struct nmx_mt *t = mt_of(mas->tree);
	unsigned long from = mas->index;
	size_t i;
	if (mas->status == 1) {                                     /* continue after the previous hit */
		if (mas->last == ~0UL) return NULL;
		from = mas->last + 1;
	}
	i = mt_lower(t, from);
	if (!t || i >= t->n || t->a[i].start > max) { mas->status = 2; return NULL; }
	mas->status = 1;
	mas->index = t->a[i].start; mas->last = t->a[i].last;
	return t->a[i].entry;
}
void *mas_erase(struct ma_state *mas)
{
	struct nmx_mt *t = mt_of(mas->tree);
	size_t i = mt_lower(t, mas->index);
	void *old;
	if (!t || i >= t->n || t->a[i].start > mas->index) return NULL;
	old = t->a[i].entry;
	mas->index = t->a[i].start; mas->last = t->a[i].last; mas->status = 1;
	memmove(&t->a[i], &t->a[i + 1], (t->n - i - 1) * sizeof(*t->a));
	t->n--;
	return old;
}
int mas_store_gfp(struct ma_state *mas, void *entry, gfp_t gfp)
{
	struct nmx_mt *t = mt_of(mas->tree);
	size_t i;
	if (!t) {
		t = kzalloc(sizeof(*t), gfp);
		if (!t) return -ENOMEM;
		mas->tree->ma_root = t;
	}
	i = mt_lower(t, mas->index);
	if (i < t->n && t->a[i].start <= mas->last) return -EEXIST;   /* overlaps: the callers walk a gap first */
	if (t->n == t->cap) {
		size_t ncap = t->cap ? t->cap * 2 : 16;
		struct nmx_mt_ent *na = kmalloc(ncap * sizeof(*na), gfp);
		if (!na) return -ENOMEM;
		if (t->n) memcpy(na, t->a, t->n * sizeof(*na));
		kfree(t->a); t->a = na; t->cap = ncap;
	}
	memmove(&t->a[i + 1], &t->a[i], (t->n - i) * sizeof(*t->a));
	t->a[i].start = mas->index; t->a[i].last = mas->last; t->a[i].entry = entry;
	t->n++;
	return 0;
}

/* ---- 2 small calls ---- (RCU is not here: LinuxKPI's own linux_rcu.c supplies linux_rcu_* and srcu_*; the link list adds it) */
/* the SDK's libkern.h declares ffsll(unsigned long long); the census found no kernel export of it */
int ffsll(unsigned long long v) { return v ? __builtin_ctzll(v) + 1 : 0; }
int nmx_sprintf(char *buf, const char *fmt, ...)
{
	va_list ap;
	int n;
	va_start(ap, fmt);
	n = vsnprintf(buf, 0x7fffffff, fmt, ap);
	va_end(ap);
	return n;
}
int schedule_hrtimeout(void *expires, int mode)
{
	/* expires points at a ktime_t (nanoseconds, relative for HRTIMER_MODE_REL, the only mode nouveau_fence.c uses) */
	int64_t ns = *(int64_t *)expires;
	unsigned long us = ns > 0 ? (unsigned long)(ns / 1000) + 1 : 1;
	usleep_range(us, us + us / 4 + 1);
	return 0;
}
int kern_kldload(struct thread *td, const char *file, int *fileid) { return ENOENT; }   /* request_module(): nothing to load */
int drm_gem_ttm_dumb_map_offset(struct drm_file *file, struct drm_device *dev, u32 handle, u64 *offset)
{
	struct drm_gem_object *gem = drm_gem_object_lookup(file, handle);
	if (!gem)
		return -ENOENT;
	*offset = drm_vma_node_offset_addr(&gem->vma_node);
	drm_gem_object_put(gem);
	return 0;
}

/* ---- 4 not present ---- */
int pm_runtime_get(struct device *dev) { return 0; }
struct device_link *device_link_add(struct device *consumer, struct device *supplier, u32 flags) { return NULL; }
int component_add(struct device *dev, const struct component_ops *ops) { return -ENODEV; }   /* HDA audio component: init returns early */
void component_del(struct device *dev, const struct component_ops *ops) { }
int pci_enable_rom(struct pci_dev *pdev) { return -ENODEV; }    /* shadowpci fails, nvkm falls back to the other BIOS shadow methods */
void pci_disable_rom(struct pci_dev *pdev) { }
const struct i2c_algorithm i2c_bit_algo;
struct i2c_client *i2c_new_client_device(struct i2c_adapter *adap, struct i2c_board_info const *info) { return ERR_PTR(-ENODEV); }
void i2c_unregister_device(struct i2c_client *client) { }
unsigned long clk_get_rate(struct clk *clk) { return 0; }
int regulator_get_voltage(struct regulator *r) { return -ENODEV; }
int regulator_set_voltage(struct regulator *r, int min_uV, int max_uV) { return -ENODEV; }
bool tegra_dev_iommu_get_stream_id(struct device *dev, u32 *stream_id) { return false; }
int iommu_map(struct iommu_domain *domain, unsigned long iova, u64 paddr, size_t size, int prot, gfp_t gfp) { return -ENODEV; }
size_t iommu_unmap(struct iommu_domain *domain, unsigned long iova, size_t size) { return 0; }

/* nouveau_acpi.c (optimus, DSM, the ACPI EDID): the file is not built; a desktop has none of these */
bool nouveau_is_optimus(void) { return false; }
bool nouveau_is_v1_dsm(void) { return false; }
void nouveau_register_dsm_handler(void) { }
void nouveau_unregister_dsm_handler(void) { }
void nouveau_switcheroo_optimus_dsm(void) { }
void *nouveau_acpi_edid(struct drm_device *dev, struct drm_connector *connector) { return NULL; }
