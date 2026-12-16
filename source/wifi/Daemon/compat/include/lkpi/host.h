/*
 * host.h
 * RTW89 for macOS
 *
 * The interface between the Linux-side runtime and the macOS host services.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef LKPI_HOST_H
#define LKPI_HOST_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define LKPI_HOST_MUTEX_WORDS  8
#define LKPI_HOST_COND_WORDS   6
#define LKPI_HOST_RWLOCK_WORDS 25

void lkpi_host_mutex_init(void *storage);
void lkpi_host_mutex_destroy(void *storage);
void lkpi_host_mutex_lock(void *storage);
void lkpi_host_mutex_unlock(void *storage);
int lkpi_host_mutex_trylock(void *storage);

void lkpi_host_rwlock_init(void *storage);
void lkpi_host_rwlock_destroy(void *storage);
void lkpi_host_rwlock_rdlock(void *storage);
void lkpi_host_rwlock_rdunlock(void *storage);
void lkpi_host_rwlock_wrlock(void *storage);
void lkpi_host_rwlock_wrunlock(void *storage);

void lkpi_host_cond_init(void *storage);
void lkpi_host_cond_destroy(void *storage);
void lkpi_host_cond_broadcast(void *storage);

int lkpi_host_cond_wait(void *cond, void *mutex, uint64_t ns);

void lkpi_host_global_lock(void);
void lkpi_host_global_unlock(void);

uint64_t lkpi_host_self(void);

int lkpi_host_thread_start(void *(*fn)(void *), void *arg, const char *name, uint64_t *out_handle);
void lkpi_host_thread_join(uint64_t handle);

uint64_t lkpi_host_mono_ns(void);
int lkpi_host_service_arm(void);
int lkpi_host_service_stop(void);
/* SIGUSR1 ends only the current request (a join's link) and keeps the radio; these tell the two apart */
int lkpi_host_service_hard_stop(void);
void lkpi_host_service_clear_soft(void);
uint64_t lkpi_host_boot_ns(void);
uint64_t lkpi_host_real_ns(void);
void lkpi_host_sleep_ns(uint64_t ns);

void lkpi_host_spin_ns(uint64_t ns);

#define LKPI_HOST_ALLOC_ALIGNMENT 64u
void *lkpi_host_alloc(size_t n, int zero);
void *lkpi_host_realloc(void *p, size_t n);
void lkpi_host_free(void *p);
size_t lkpi_host_usable_size(const void *p);

void lkpi_host_log(const char *s, size_t n);
const char *lkpi_host_getenv(const char *name);
__attribute__((noreturn)) void lkpi_host_abort(void);

int lkpi_host_read_file(const char *dir, const char *name, void **data, size_t *len, char *tried, size_t triedsz);
void lkpi_host_release_file(void *data, size_t len);

int lkpi_host_write_dump(const char *name, const void *data, size_t len, char *path, size_t pathsz);

void lkpi_host_random(void *buf, size_t len);
uint32_t lkpi_host_random_below(uint32_t ceil);

int lkpi_host_netif_route_begin(const char *name, uint32_t ip, uint32_t dst, void **cookie);
int lkpi_host_netif_route_apply(void *cookie);
/* An interface's live link-layer address (0, or a Linux errno: 19 no such interface / no address). */
int lkpi_host_netif_lladdr(const char *name, uint8_t mac[6]);
int lkpi_host_netif_route_end(void *cookie);
int lkpi_host_netif_open(char *name, size_t namesz, int *fd);
int lkpi_host_netif_config(const char *name, uint32_t ip, uint32_t mask, unsigned mtu);

int lkpi_host_netif_read(int fd, uint8_t *buf, size_t cap, size_t *len);
int lkpi_host_netif_write(int fd, const uint8_t *ip, size_t len);
void lkpi_host_netif_close(int fd);

int lkpi_host_netif_ping_start(const char *name, uint32_t src, uint32_t dst, unsigned count, const char *out, int *pid);
int lkpi_host_netif_ping_reap(int pid, const char *out, unsigned limit_ms, unsigned *sent, unsigned *recvd);

int32_t lkpi_host_bridge_open(void);
void lkpi_host_bridge_close(void);
bool lkpi_host_bridge_is_open(void);

int lkpi_host_bridge_publish_mac(const uint8_t mac[6]);

#define LKPI_HOST_INFO_N          10
#define LKPI_HOST_INFO_ABI        0
#define LKPI_HOST_INFO_CONFIG_ID  1
#define LKPI_HOST_INFO_BAR2_LEN   2
#define LKPI_HOST_INFO_MAPPER     3
#define LKPI_HOST_INFO_BUS_LEAD   4
#define LKPI_HOST_INFO_IRQ_ARMED  5
#define LKPI_HOST_INFO_IRQ_COUNT  6
#define LKPI_HOST_INFO_MSI_INDEX  7
#define LKPI_HOST_INFO_DMA_BUFS   8
#define LKPI_HOST_INFO_DMA_BYTES  9
#define LKPI_HOST_ABI_VERSION     2u
#define LKPI_HOST_PCI_ID          0x892210ecu
#define LKPI_HOST_DMA_MAX_BYTES   (4ull << 20)
#define LKPI_HOST_DMA_ADDR_BITS   32u
#define LKPI_HOST_IRQ_WAIT_MAX_MS 5000u
#define LKPI_HOST_CFG_LIMIT       0x1000u
#define LKPI_HOST_MSI_NONE        UINT64_MAX

int32_t lkpi_host_bridge_info(uint64_t *out, unsigned n);
void *lkpi_host_bridge_bar2(uint64_t *len);
void *lkpi_host_bridge_bar0(uint64_t *len);              /* NULL when the personality does not expose BAR 0 (ABI 3) */
int lkpi_host_bridge_abi3(uint64_t *flags);              /* 1 when the kext speaks ABI 3, else 0; flags = LKPI_HOST_INFO2_F_* */
#define LKPI_HOST_ABI_VERSION_BAR0 3u
#define LKPI_HOST_INFO2_F_BAR2_ABSENT 1u
int32_t lkpi_host_cfg_read(uint32_t off, unsigned width, uint32_t *val);
int32_t lkpi_host_cfg_write(uint32_t off, unsigned width, uint32_t val);
int32_t lkpi_host_bus_lead(int on);

int32_t lkpi_host_dma_alloc(uint64_t size, uint64_t *handle, uint64_t *iova, void **va, uint64_t *got);
int32_t lkpi_host_dma_free(uint64_t handle);
int32_t lkpi_host_irq_arm(int on);

int32_t lkpi_host_irq_wait(uint64_t last, uint32_t ms, uint64_t *count);
const char *lkpi_host_kr_str(int32_t kr);

int32_t lkpi_host_hmac_sha1(const uint8_t *key, unsigned keylen, const uint8_t *const *chunks,
    const unsigned *lens, unsigned n, uint8_t *mac);

int32_t lkpi_host_pbkdf2_sha1(const char *pass, unsigned passlen, const uint8_t *salt, unsigned saltlen,
    unsigned iters, uint8_t *out, unsigned outlen);

int32_t lkpi_host_aes_unwrap(const uint8_t *kek, unsigned keklen, const uint8_t *in, unsigned inlen,
    uint8_t *out, unsigned outlen);

int32_t lkpi_host_aes_wrap(const uint8_t *kek, unsigned keklen, const uint8_t *in, unsigned inlen,
    uint8_t *out, unsigned outlen);

#ifdef __cplusplus
}
#endif
#endif
