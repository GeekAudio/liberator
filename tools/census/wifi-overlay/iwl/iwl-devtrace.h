/*
 * SPDX-License-Identifier: BSD-3-Clause
 * iwl-devtrace.h
 * RTW89 for macOS
 *
 * Trace hooks for iwlwifi, all no-ops: this port has no tracepoint facility. The names are those the driver calls; the arguments
 * are not evaluated.
 *
 * Written for this port from the public API (names, argument order, values); no Linux source text is copied. This file would ship in place
 * of the corresponding file of the Linux iwlwifi driver, whose licence line is GPL-2.0 only for it.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 */
#ifndef NMX_IWL_DEVTRACE_H
#define NMX_IWL_DEVTRACE_H
struct sk_buff;
struct iwl_trans;

/* "is this frame worth tracing with its payload": never, with tracing off */
static inline bool iwl_trace_data(struct sk_buff *skb)
{
	(void)skb;
	return false;
}

/* how many bytes of a received buffer a trace would keep: the whole buffer, the header offset is left unset */
static inline size_t iwl_rx_trace_len(const struct iwl_trans *trans, void *rxbuf, size_t len, size_t *out_hdr_offset)
{
	(void)trans; (void)rxbuf; (void)out_hdr_offset;
	return len;
}

#define maybe_trace_iwlwifi_dev_rx(...) ((void)0)
#define trace_iwlwifi_crit(...) ((void)0)
#define trace_iwlwifi_info(...) ((void)0)
#define trace_iwlwifi_warn(...) ((void)0)
#define trace_iwlwifi_dbg(...) ((void)0)
#define trace_iwlwifi_err(...) ((void)0)
#define trace_iwlwifi_dev_hcmd(...) ((void)0)
#define trace_iwlwifi_dev_ict_read(...) ((void)0)
#define trace_iwlwifi_dev_ioread_prph32(...) ((void)0)
#define trace_iwlwifi_dev_ioread32(...) ((void)0)
#define trace_iwlwifi_dev_iowrite_prph32(...) ((void)0)
#define trace_iwlwifi_dev_iowrite_prph64(...) ((void)0)
#define trace_iwlwifi_dev_iowrite32(...) ((void)0)
#define trace_iwlwifi_dev_iowrite64(...) ((void)0)
#define trace_iwlwifi_dev_iowrite8(...) ((void)0)
#define trace_iwlwifi_dev_irq(...) ((void)0)
#define trace_iwlwifi_dev_irq_msix(...) ((void)0)
#define trace_iwlwifi_dev_rx(...) ((void)0)
#define trace_iwlwifi_dev_rx_data(...) ((void)0)
#define trace_iwlwifi_dev_tx(...) ((void)0)
#define trace_iwlwifi_dev_tx_data(...) ((void)0)
#define trace_iwlwifi_dev_tx_tb(...) ((void)0)
#endif
