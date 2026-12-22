/*
 * rename.h
 * RTW89 for macOS
 *
 * Gives every public function of the frozen copy of the skb layer (as it was before the page-pool work) an old_
 * prefix, so the old and the current implementation link into one test binary and can be run on the same inputs.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */
#define __dev_alloc_skb old___dev_alloc_skb
#define alloc_skb old_alloc_skb
#define consume_skb old_consume_skb
#define kfree_skb old_kfree_skb
#define lkpi_skb_over_panic old_lkpi_skb_over_panic
#define lkpi_skb_stats old_lkpi_skb_stats
#define pskb_expand_head old_pskb_expand_head
#define skb_clone old_skb_clone
#define skb_copy old_skb_copy
#define skb_copy_expand old_skb_copy_expand
#define skb_dequeue old_skb_dequeue
#define skb_dequeue_tail old_skb_dequeue_tail
#define skb_queue_head old_skb_queue_head
#define skb_queue_purge old_skb_queue_purge
#define skb_queue_tail old_skb_queue_tail
#define skb_unlink old_skb_unlink
