/*
 * of.h
 * RTW89 for macOS
 *
 * Device-tree calls for drivers that read optional board data from one (mt76 eeprom, LED and power-limit nodes). This host has no
 * device tree: every lookup says "not present", so those drivers take their ordinary path (EEPROM from the chip, default LEDs).
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */
#ifndef LKPI_OF_H
#define LKPI_OF_H

#include <lkpi/types.h>
#include <lkpi/errno.h>

struct device_node;
struct property { const char *name; int length; void *value; };
struct nvmem_cell;

static inline const void *of_get_property(const struct device_node *np, const char *name, int *lenp)
{ (void)np; (void)name; if (lenp) *lenp = 0; return NULL; }
static inline struct property *of_find_property(const struct device_node *np, const char *name, int *lenp)
{ (void)np; (void)name; if (lenp) *lenp = 0; return NULL; }
static inline struct device_node *of_get_child_by_name(const struct device_node *np, const char *name)
{ (void)np; (void)name; return NULL; }
static inline struct device_node *of_find_node_by_phandle(u32 phandle) { (void)phandle; return NULL; }
static inline void of_node_put(struct device_node *np) { (void)np; }
static inline bool of_device_is_available(const struct device_node *np) { (void)np; return false; }
static inline bool of_property_read_bool(const struct device_node *np, const char *name) { (void)np; (void)name; return false; }
static inline int of_property_read_u32(const struct device_node *np, const char *name, u32 *out)
{ (void)np; (void)name; (void)out; return -EINVAL; }
static inline const char *of_prop_next_string(const struct property *prop, const char *cur) { (void)prop; (void)cur; return NULL; }
static inline int of_get_mac_address(struct device_node *np, u8 *addr) { (void)np; (void)addr; return -ENODEV; }
#define for_each_child_of_node(parent, child) for ((child) = NULL; (child) != NULL && (parent) != NULL; )

/* nvmem cells: none exist here */
static inline struct nvmem_cell *of_nvmem_cell_get(struct device_node *np, const char *id)
{ (void)np; (void)id; return ERR_PTR(-ENOENT); }
static inline void *nvmem_cell_read(struct nvmem_cell *cell, size_t *len) { (void)cell; if (len) *len = 0; return ERR_PTR(-ENOENT); }
static inline void nvmem_cell_put(struct nvmem_cell *cell) { (void)cell; }

#endif
