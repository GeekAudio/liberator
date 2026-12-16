/*
 * lkpi_device.c
 * RTW89 for macOS
 *
 * struct device runtime state, module parameters, firmware loading and devcoredump.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <lkpi/lkpi.h>
#include <lkpi/host.h>

#include "lkpi_rt.h"

#define DEV_SLOTS 8
static struct lkpi_device_rt dev_slots[DEV_SLOTS];
static unsigned dev_used;

void lkpi_dev_attach(struct device *dev, const char *name, const char *driver)
{
	struct lkpi_device_rt *rt;

	if (!dev)
		return;
	rt = dev->lkpi;
	if (!rt) {
		if (dev_used >= DEV_SLOTS) {

			printk(KERN_ERR "device: all %u lkpi_device_rt slots are in use, cannot attach \"%s\" (%s)\n",
			       (unsigned)DEV_SLOTS, name ? name : "unnamed", driver ? driver : "rtw89");
			lkpi_bug(__FILE__, __LINE__, "more devices than lkpi_device_rt slots");
		}
		rt = &dev_slots[dev_used++];
		dev->lkpi = rt;
	}
	lkpi_snprintf(rt->name, sizeof(rt->name), "%s", name ? name : "unnamed");
	lkpi_snprintf(rt->driver, sizeof(rt->driver), "%s", driver ? driver : "rtw89");
}

const char *lkpi_dev_name(const struct device *dev)
{

	if (!dev || !dev->lkpi)
		return "nodev";
	return dev->lkpi->name;
}

#define MAX_PARAMS 24
struct param_ent {
	const char *name;
	void *var;
	enum lkpi_param_type type;
};
static struct param_ent params[MAX_PARAMS];
static unsigned param_count;
static unsigned param_overflow;

void lkpi_param_register(const char *name, void *var, enum lkpi_param_type type)
{
	if (!name || !var)
		return;
	if (param_count >= MAX_PARAMS) {

		param_overflow++;
		return;
	}
	params[param_count].name = name;
	params[param_count].var = var;
	params[param_count].type = type;
	param_count++;
}

static const char *type_name(enum lkpi_param_type t)
{
	switch (t) {
	case LKPI_PARAM_bool:   return "bool";
	case LKPI_PARAM_uint:   return "uint";
	case LKPI_PARAM_int:    return "int";
	case LKPI_PARAM_ushort: return "ushort";
	case LKPI_PARAM_charp:  return "charp";
	case LKPI_PARAM_ulong:  return "ulong";
	}
	return "?";
}

static int apply_one(const struct param_ent *p, const char *val)
{
	switch (p->type) {
	case LKPI_PARAM_bool: {
		bool b;
		int rc = kstrtobool(val, &b);

		if (rc)
			return rc;
		*(bool *)p->var = b;
		return 0;
	}
	case LKPI_PARAM_uint: {
		unsigned int v;
		int rc = kstrtouint(val, 0, &v);

		if (rc)
			return rc;
		*(unsigned int *)p->var = v;
		return 0;
	}
	case LKPI_PARAM_int: {
		int v;
		int rc = kstrtoint(val, 0, &v);

		if (rc)
			return rc;
		*(int *)p->var = v;
		return 0;
	}
	case LKPI_PARAM_ushort: {
		u16 v;
		int rc = kstrtou16(val, 0, &v);

		if (rc)
			return rc;
		*(unsigned short *)p->var = v;
		return 0;
	}
	case LKPI_PARAM_ulong: {
		unsigned long v;
		int rc = kstrtoul(val, 0, &v);

		if (rc)
			return rc;
		*(unsigned long *)p->var = v;
		return 0;
	}
	case LKPI_PARAM_charp: {
		char *dup = kstrdup(val, GFP_KERNEL);

		if (!dup)
			return -ENOMEM;

		*(char **)p->var = dup;
		return 0;
	}
	}
	return -EINVAL;
}

void lkpi_params_apply(void)
{
	char env[64];

	if (param_overflow)
		printk(KERN_WARNING "param: %u parameters beyond the %u-entry table were not registered\n",
		       param_overflow, MAX_PARAMS);
	for (unsigned i = 0; i < param_count; i++) {
		const char *val;
		int rc;

		lkpi_snprintf(env, sizeof(env), "LKPI_PARAM_%s", params[i].name);
		val = lkpi_host_getenv(env);
		if (!val)
			continue;
		rc = apply_one(&params[i], val);
		if (rc)

			printk(KERN_ERR "param: %s=\"%s\" rejected as %s: %pe\n", params[i].name, val,
			       type_name(params[i].type), (void *)(intptr_t)rc);
		else
			printk(KERN_INFO "param: %s = %s (from $%s)\n", params[i].name, val, env);
	}
}

unsigned lkpi_param_count(void)
{
	return param_count;
}

static int fw_load(const struct firmware **out, const char *name, struct device *dev, bool warn)
{
	struct firmware *fw;
	void *data = NULL;
	size_t len = 0;
	char tried[512];
	int rc;

	*out = NULL;
	if (!name)
		return -EINVAL;
	tried[0] = '\0';
	rc = lkpi_host_read_file(NULL, name, &data, &len, tried, sizeof(tried));
	if (rc) {

		if (warn)
			dev_err(dev, "firmware %s not loaded: %pe (tried %s)\n", name, (void *)(intptr_t)(-rc),
				tried[0] ? tried : "no path");
		else
			dev_dbg(dev, "optional firmware %s absent: %pe (tried %s)\n", name,
				(void *)(intptr_t)(-rc), tried[0] ? tried : "no path");
		return -rc;
	}
	fw = (struct firmware *)kzalloc(sizeof(*fw), GFP_KERNEL);
	if (!fw) {
		lkpi_host_release_file(data, len);
		return -ENOMEM;
	}
	fw->data = (const u8 *)data;
	fw->size = len;
	fw->priv = data;
	*out = fw;
	dev_info(dev, "firmware %s: %zu bytes (%s)\n", name, len, tried[0] ? tried : "?");
	return 0;
}

int request_firmware(const struct firmware **fw, const char *name, struct device *dev)
{
	return fw_load(fw, name, dev, true);
}

int firmware_request_nowarn(const struct firmware **fw, const char *name, struct device *dev)
{
	return fw_load(fw, name, dev, false);
}

int request_firmware_direct(const struct firmware **fw, const char *name, struct device *dev)
{

	return fw_load(fw, name, dev, false);
}

void release_firmware(const struct firmware *fw)
{
	struct firmware *f = (struct firmware *)fw;

	if (!f)
		return;
	if (f->priv)
		lkpi_host_release_file(f->priv, f->size);
	kfree(f);
}

void dev_coredumpv(struct device *dev, void *data, size_t datalen, gfp_t gfp)
{
	char path[1024];
	char name[64];
	static unsigned seq;
	int rc;

	(void)gfp;
	if (!data || datalen == 0) {
		dev_warn(dev, "devcoredump with no data\n");
		kfree(data);
		return;
	}
	lkpi_snprintf(name, sizeof(name), "%s-%u.bin", lkpi_dev_name(dev), seq++);
	rc = lkpi_host_write_dump(name, data, datalen, path, sizeof(path));
	if (rc)
		dev_err(dev, "devcoredump %s (%zu bytes) not written: %pe\n", name, datalen,
			(void *)(intptr_t)(-rc));
	else
		dev_info(dev, "devcoredump %zu bytes -> %s\n", datalen, path);
	kfree(data);
}

void dev_coredumpm(struct device *dev, struct module *owner, void *data, size_t datalen, gfp_t gfp,
		   ssize_t (*read)(char *buffer, loff_t offset, size_t count, void *data, size_t datalen),
		   void (*free)(void *data))
{
	char *linear;
	ssize_t got;

	(void)owner;
	if (!read) {

		dev_coredumpv(dev, data, datalen, gfp);
		return;
	}
	linear = (char *)kmalloc(datalen, gfp);
	if (!linear) {
		dev_err(dev, "devcoredump: no memory to linearise %zu bytes\n", datalen);
		if (free)
			free(data);
		return;
	}
	got = read(linear, 0, datalen, data, datalen);
	if (got < 0) {
		dev_err(dev, "devcoredump: the reader refused: %pe\n", (void *)(intptr_t)got);
		kfree(linear);
		if (free)
			free(data);
		return;
	}

	dev_coredumpv(dev, linear, (size_t)got, gfp);
	if (free)
		free(data);
}
