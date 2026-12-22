/*
 * hwmon.h
 * RTW89 for macOS
 *
 * The sysfs attribute types and the hwmon registration call a wifi driver uses for its temperature sensor. Nothing is exposed:
 * registration reports "no hwmon here" and the driver's own IS_REACHABLE(CONFIG_HWMON) test normally skips it before that.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef LKPI_HWMON_H
#define LKPI_HWMON_H

#include <lkpi/types.h>
#include <lkpi/errno.h>

struct device;

struct attribute { const char *name; unsigned short mode; };
struct attribute_group { const char *name; struct attribute **attrs; };
struct device_attribute {
	struct attribute attr;
	ssize_t (*show)(struct device *dev, struct device_attribute *attr, char *buf);
	ssize_t (*store)(struct device *dev, struct device_attribute *attr, const char *buf, size_t count);
};
struct sensor_device_attribute { struct device_attribute dev_attr; int index; };

#define to_sensor_dev_attr(a) container_of((a), struct sensor_device_attribute, dev_attr)
#define SENSOR_DEVICE_ATTR_RO(_name, _func, _index) \
	struct sensor_device_attribute sensor_dev_attr_##_name = { \
		.dev_attr = { .attr = { .name = #_name, .mode = 0444 }, .show = _func##_show }, .index = (_index) }
#define ATTRIBUTE_GROUPS(_name) \
	static const struct attribute_group _name##_group = { .attrs = (struct attribute **)_name##_attrs }; \
	static const struct attribute_group *_name##_groups[] = { &_name##_group, NULL }

static inline struct device *devm_hwmon_device_register_with_groups(struct device *dev, const char *name, void *drvdata,
								    const struct attribute_group **groups)
{ (void)dev; (void)name; (void)drvdata; (void)groups; return ERR_PTR(-ENODEV); }

#endif
