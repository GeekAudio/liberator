/*
 * device.h
 * RTW89 for macOS
 *
 * struct device, drvdata, devm_*, firmware loading, PM ops, module macros and devcoredump.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef LKPI_DEVICE_H
#define LKPI_DEVICE_H
#include <lkpi/types.h>
#include <lkpi/errno.h>
#include <lkpi/mem.h>
#include <lkpi/printk.h>

struct device;
struct dev_pm_ops {
	int (*prepare)(struct device *dev);
	void (*complete)(struct device *dev);
	int (*suspend)(struct device *dev);
	int (*resume)(struct device *dev);
	int (*freeze)(struct device *dev);
	int (*thaw)(struct device *dev);
	int (*poweroff)(struct device *dev);
	int (*restore)(struct device *dev);
};

#define pm_sleep_ptr(p) ((void *)0)
#define pm_ptr(p) ((void *)0)
#define SIMPLE_DEV_PM_OPS(name, suspend_fn, resume_fn) const struct dev_pm_ops name = { 0 }
#define DEFINE_SIMPLE_DEV_PM_OPS(name, suspend_fn, resume_fn) const struct dev_pm_ops name = { 0 }

struct module;
struct bus_type;
struct device_type;
struct kobject { const char *name; };
struct device_driver {
	const char *name;
	const struct dev_pm_ops *pm;
	struct module *owner;
	const struct bus_type *bus;
};

struct lkpi_device_rt;
struct device_node;
struct device {
	struct device *parent;
	const char *init_name;
	struct device_driver *driver;
	void *driver_data;
	u64 *dma_mask;
	u64 coherent_dma_mask;
	struct lkpi_device_rt *lkpi;
	struct device_node *of_node;   /* always NULL: there is no device tree on this host */
	void *platform_data;
	struct kobject kobj;
	const struct bus_type *bus;
	const struct device_type *type;
	void (*release)(struct device *dev);
};

static inline void *dev_get_drvdata(const struct device *dev) { return dev->driver_data; }
static inline void dev_set_drvdata(struct device *dev, void *data) { dev->driver_data = data; }
static inline struct device *get_device(struct device *dev) { return dev; }
static inline void put_device(struct device *dev) { (void)dev; }
#define dev_name(dev) lkpi_dev_name(dev)

static inline int device_set_wakeup_enable(struct device *dev, bool enable) { (void)dev; (void)enable; return 0; }
static inline bool device_may_wakeup(struct device *dev) { (void)dev; return false; }
int device_init_wakeup(struct device *dev, bool enable);

#define devm_kcalloc(dev, n, s, f) kcalloc((n), (s), (f))
#define devm_kmalloc_array(dev, n, s, f) kmalloc_array((n), (s), (f))
#define devm_kmemdup(dev, src, len, f) kmemdup((src), (len), (f))
#define devm_kstrdup(dev, s, f) kstrdup((s), (f))

struct firmware {
	size_t size;
	const u8 *data;
	void *priv;
};
int request_firmware(const struct firmware **fw, const char *name, struct device *dev);
int firmware_request_nowarn(const struct firmware **fw, const char *name, struct device *dev);
int request_firmware_direct(const struct firmware **fw, const char *name, struct device *dev);
void release_firmware(const struct firmware *fw);

struct module;

void dev_coredumpv(struct device *dev, void *data, size_t datalen, gfp_t gfp);
void dev_coredumpm(struct device *dev, struct module *owner, void *data, size_t datalen, gfp_t gfp,
		   ssize_t (*read)(char *buffer, loff_t offset, size_t count, void *data, size_t datalen),
		   void (*free)(void *data));
#define dev_coredump dev_coredumpm

#define MODULE_LICENSE(x)
#define MODULE_AUTHOR(x)
#define MODULE_DESCRIPTION(x)
#define MODULE_FIRMWARE(x)
#define MODULE_VERSION(x)
#define MODULE_ALIAS(x)
#define MODULE_IMPORT_NS(x)
#define MODULE_DEVICE_TABLE(type, name)
#define MODULE_PARM_DESC(name, desc)
#define EXPORT_SYMBOL(sym) extern __typeof__(sym) sym
#define EXPORT_SYMBOL_GPL(sym) EXPORT_SYMBOL(sym)
#define EXPORT_SYMBOL_NS(sym, ns) EXPORT_SYMBOL(sym)
#define EXPORT_SYMBOL_NS_GPL(sym, ns) EXPORT_SYMBOL(sym)

enum lkpi_param_type { LKPI_PARAM_bool, LKPI_PARAM_uint, LKPI_PARAM_int, LKPI_PARAM_ushort, LKPI_PARAM_charp, LKPI_PARAM_ulong };
/* `bool` is macro-expanded to _Bool before it is pasted onto LKPI_PARAM_ */
#define LKPI_PARAM__Bool LKPI_PARAM_bool
#define LKPI_PARAM_ULONG_ENUM 1
void lkpi_param_register(const char *name, void *var, enum lkpi_param_type type);
#define module_param_named(name, var, type, perm) \
	static void __attribute__((constructor)) __lkpi_param_##name(void) \
	{ lkpi_param_register(#name, &(var), LKPI_PARAM_##type); }
#define module_param(var, type, perm) module_param_named(var, var, type, perm)

#endif
