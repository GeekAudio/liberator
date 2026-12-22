/* Kernel APIs the ASoC core files (sound/core, sound/soc/soc-*.c, hda ext) call that LinuxKPI does not have: devicetree (of_*), clock, regulator,
 * pinctrl, device links, iov_iter, async domains, page allocation, dma-engine types. Everything here is only DECLARED with the Linux 7.3 signature and
 * never given a body, so the link census keeps reporting each one as missing until a runtime provides it (docs/asoc-lite-runtime-todo.md). Types are
 * the minimum the callers need. Included from the post header. */
#ifndef NMX_KAPI_H
#define NMX_KAPI_H
struct device; struct device_node; struct clk; struct regulator; struct pinctrl; struct pinctrl_state; struct regmap;
struct attribute_group; struct dma_chan; struct vm_area_struct; struct device_link;
struct kvec; struct iov_iter; struct resource; struct iovec;

/* devicetree */
struct of_phandle_args { struct device_node *np; int args_count; unsigned int args[16]; };
int of_property_read_u32(const struct device_node *np, const char *propname, unsigned int *out_value);
int of_property_read_string(const struct device_node *np, const char *propname, const char **out_string);
int of_property_read_string_index(const struct device_node *np, const char *propname, int index, const char **output);
int of_property_read_string_array(const struct device_node *np, const char *propname, const char **out_strs, unsigned long sz);
_Bool of_property_read_bool(const struct device_node *np, const char *propname);
_Bool of_property_present(const struct device_node *np, const char *propname);
int of_property_count_strings(const struct device_node *np, const char *propname);
struct device_node *of_parse_phandle(const struct device_node *np, const char *phandle_name, int index);
int of_parse_phandle_with_args(const struct device_node *np, const char *list_name, const char *cells_name, int index, struct of_phandle_args *out_args);
int of_count_phandle_with_args(const struct device_node *np, const char *list_name, const char *cells_name);
void of_node_put(struct device_node *node);
struct device_node *of_graph_get_port_parent(struct device_node *node);
const void *of_get_property(const struct device_node *node, const char *name, int *lenp);

/* clock, regulator, pinctrl, regmap lookup */
struct clk *devm_clk_get(struct device *dev, const char *id);
int clk_prepare_enable(struct clk *clk);
void clk_disable_unprepare(struct clk *clk);
unsigned long clk_get_rate(struct clk *clk);
_Bool clk_is_match(const struct clk *p, const struct clk *q);
struct regulator *devm_regulator_get(struct device *dev, const char *id);
int regulator_enable(struct regulator *regulator);
int regulator_disable_deferred(struct regulator *regulator, int ms);
int regulator_allow_bypass(struct regulator *regulator, _Bool allow);
struct pinctrl *devm_pinctrl_get(struct device *dev);
struct pinctrl_state *pinctrl_lookup_state(struct pinctrl *p, const char *name);
int pinctrl_select_state(struct pinctrl *p, struct pinctrl_state *s);
int pinctrl_pm_select_default_state(struct device *dev);
int pinctrl_pm_select_sleep_state(struct device *dev);
struct regmap *dev_get_regmap(struct device *dev, const char *name);

/* device model */
#ifndef DL_FLAG_STATELESS
#define DL_FLAG_STATELESS (1u << 0)
#endif
struct device_link *device_link_add(struct device *consumer, struct device *supplier, unsigned int flags);
void device_link_del(struct device_link *link);
int device_add_groups(struct device *dev, const struct attribute_group **groups);

/* iov_iter (struct iov_iter and struct kvec are in the overlay linux/uio.h) */
void iov_iter_kvec(struct iov_iter *i, unsigned int direction, const struct kvec *kvec, unsigned long nr_segs, unsigned long count);
int import_ubuf(int rw, void *buf, unsigned long len, struct iov_iter *i);
unsigned long copy_to_iter(const void *addr, unsigned long bytes, struct iov_iter *i);
unsigned long copy_from_iter(void *addr, unsigned long bytes, struct iov_iter *i);

/* memory */
void *alloc_pages_exact(unsigned long size, unsigned int gfp_mask);
void free_pages_exact(void *virt, unsigned long size);
int remap_vmalloc_range(struct vm_area_struct *vma, void *addr, unsigned long pgoff);

/* dma-engine types soc-devres / soc-generic-dmaengine use */
enum dma_transfer_direction { DMA_MEM_TO_MEM, DMA_MEM_TO_DEV, DMA_DEV_TO_MEM, DMA_DEV_TO_DEV, DMA_TRANS_NONE };
enum dma_slave_buswidth {
	DMA_SLAVE_BUSWIDTH_UNDEFINED = 0, DMA_SLAVE_BUSWIDTH_1_BYTE = 1, DMA_SLAVE_BUSWIDTH_2_BYTES = 2, DMA_SLAVE_BUSWIDTH_3_BYTES = 3,
	DMA_SLAVE_BUSWIDTH_4_BYTES = 4, DMA_SLAVE_BUSWIDTH_8_BYTES = 8, DMA_SLAVE_BUSWIDTH_16_BYTES = 16, DMA_SLAVE_BUSWIDTH_32_BYTES = 32,
	DMA_SLAVE_BUSWIDTH_64_BYTES = 64, DMA_SLAVE_BUSWIDTH_128_BYTES = 128,
};
typedef _Bool (*dma_filter_fn)(struct dma_chan *chan, void *filter_param);

/* more kernel calls from sound/core and the hda core */
_Bool dma_can_mmap(struct device *dev);
int release_resource(struct resource *old);
void clocks_calc_mult_shift(unsigned int *mult, unsigned int *shift, unsigned int from, unsigned int to, unsigned int maxsec);
const struct iovec *iter_iov(const struct iov_iter *iter);
_Bool user_backed_iter(const struct iov_iter *i);
_Bool user_read_access_begin(const void *ptr, unsigned long len);
void user_read_access_end(void);

/* regmap (include/linux/regmap.h): only declared */
int regmap_async_complete(struct regmap *map);
int regmap_get_val_bytes(struct regmap *map);
int regmap_parse_val(struct regmap *map, const void *buf, unsigned int *val);
int regmap_raw_read(struct regmap *map, unsigned int reg, void *val, unsigned long val_len);
int regmap_raw_write(struct regmap *map, unsigned int reg, const void *val, unsigned long val_len);
int regmap_update_bits_check(struct regmap *map, unsigned int reg, unsigned int mask, unsigned int val, _Bool *change);
int regmap_update_bits_check_async(struct regmap *map, unsigned int reg, unsigned int mask, unsigned int val, _Bool *change);

/* async domains (kernel/async.c) */
typedef unsigned long long async_cookie_t;
typedef void (*async_func_t)(void *data, async_cookie_t cookie);
struct async_domain { _Bool registered; };
#define ASYNC_DOMAIN_EXCLUSIVE(_name) struct async_domain _name = { .registered = 0 }
async_cookie_t async_schedule_domain(async_func_t func, void *data, struct async_domain *domain);
void async_synchronize_full_domain(struct async_domain *domain);
#endif
