/*
 * lkpi_rt.h
 * RTW89 for macOS
 *
 * Declarations shared between the runtime implementation files.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef LKPI_RT_H
#define LKPI_RT_H

#include <lkpi/lkpi.h>
#include <lkpi/host.h>

void *lkpi_arena_alloc(size_t n, u64 *handle, dma_addr_t *iova);
void lkpi_arena_free(u64 handle);

bool lkpi_arena_lookup(const void *va, size_t n, dma_addr_t *iova);

void lkpi_arena_stats(unsigned *blocks, u64 *bytes, unsigned *bounces);

void lkpi_arena_teardown(void);

void lkpi_mmio_set_base(const volatile void *base, size_t len);

int lkpi_rt_probe(void);
void lkpi_rt_remove(void);

struct lkpi_device_rt {
	char name[32];
	char driver[32];
};
void lkpi_dev_attach(struct device *dev, const char *name, const char *driver);
void lkpi_params_apply(void);

void lkpi_wq_boot(void);
void lkpi_wq_shutdown(void);

void lkpi_irq_stop_all(void);

void lkpi_rcu_boot(void);
void lkpi_rcu_stop(void);

unsigned lkpi_rcu_pending(void);
unsigned lkpi_rcu_sync_in_read(void);
unsigned lkpi_rcu_leaked(void);
unsigned lkpi_wq_ran(void);
unsigned lkpi_timer_fired(void);
unsigned lkpi_napi_polls(void);
unsigned lkpi_napi_missed(void);
unsigned lkpi_param_count(void);
unsigned lkpi_todo_count(void);
unsigned lkpi_dmi_asked(void);
void lkpi_mem_stats(unsigned long *live, unsigned long *total, u64 *bytes);
void lkpi_skb_stats(unsigned long *live, unsigned long *total, unsigned long *dropped, unsigned long *heap);

unsigned long lkpi_irq_counts(unsigned long *spurious);

int lkpi_rt_selftest(void);

#endif
