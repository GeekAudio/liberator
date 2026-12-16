/*
 * mt76_surface_check.c
 * RTW89 for macOS
 *
 * Syntax-only: the declarations mt76 makes that used to trip the compat headers. A struct member named jiffies (jiffies is a macro in
 * lkpi/time.h), seq_file output in debugfs code, net_device.threaded, and the WED command ids.
 *
 * Copyright (c) 2026 NullMoth Systems. All rights reserved.
 * SPDX-License-Identifier: BSD-3-Clause
 */
#include <lkpi/lkpi.h>
#include <linux/seq_file.h>
#include <linux/soc/mediatek/mtk_wed.h>
#include <linux/tracepoint.h>
#include <linux/debugfs.h>
#include <linux/soc/airoha/airoha_offload.h>
#include <net/page_pool/helpers.h>
#include <net/mac80211.h>

struct mt76_wcid_like {
	unsigned long jiffies;	/* mt76.h declares exactly this */
};

static unsigned long age(struct mt76_wcid_like *w) { return jiffies - w->jiffies; }

#ifndef NO_SEQ
static int show(struct seq_file *s, void *data)
{
	seq_printf(s, "%d\n", 1);
	seq_puts(s, "x");
	return data != NULL;
}
#endif

static int cmd(struct net_device *nd) { nd->threaded = true; return WED_WO_STA_REC; }
unsigned long (*keep_age)(struct mt76_wcid_like *) = age;
int (*keep_cmd)(struct net_device *) = cmd;

/* debugfs, tracepoints, PCI id and netdev feature names mt76 uses */
static int get_v(void *data, u64 *val) { (void)data; *val = 1; return 0; }
static int set_v(void *data, u64 val) { (void)data; (void)val; return 0; }
DEFINE_DEBUGFS_ATTRIBUTE(fops_regval, get_v, set_v, "0x%08llx\n");
static int sh_show(struct seq_file *s, void *d) { (void)s; (void)d; return 0; }
EXPORT_TRACEPOINT_SYMBOL_GPL(nmx_trace);
static void dbg(struct device *dev, struct dentry *dir, struct net_device *nd)
{
	unsigned int v;

	debugfs_create_file_unsafe("regval", 0600, dir, nd, &fops_regval);
	debugfs_create_devm_seqfile(dev, "sh", dir, sh_show);
	debugfs_create_u32("v", 0400, dir, &v);
	debugfs_file_put(dir);
	nd->features |= NETIF_F_RXCSUM | NETIF_F_SG;
}
static const int mt_vendor = PCI_VENDOR_ID_MEDIATEK;
void (*keep_dbg)(struct device *, struct dentry *, struct net_device *) = dbg;

/* names the mt7925 census asked for: TX control flag, 802.1Q ethertype, ethtool string set */
static const unsigned long nmx_names[] = { IEEE80211_TX_CTL_NO_PS_BUFFER, ETH_P_8021Q, ETH_SS_STATS };

/* the function surface mt7925's PCIe files call (undeclared before: each became an int and broke the next use) */
static void fn_surface(struct pci_dev *pdev, struct sk_buff *skb, struct net_device *nd, struct led_classdev *led)
{
	void __iomem *regs;
	u32 tmp[4] = { 0 };
	struct list_head rx;

	INIT_LIST_HEAD(&rx);
	pcim_enable_device(pdev);
	pcim_iomap_regions(pdev, BIT(0), "mt7925e");
	regs = pcim_iomap_table(pdev)[0];
	pci_disable_link_state(pdev, PCIE_LINK_STATE_L0S | PCIE_LINK_STATE_L1);
	__ioread32_copy(tmp, regs, 4);
	__iowrite32_copy(regs, tmp, 4);
	__skb_put_zero(skb, 4);
	dev_alloc_pages(get_order(8192));
	if (dev_set_threaded(nd, true))
		return;
	(void)L1_CACHE_ALIGN(100);
	devm_kasprintf(&pdev->dev, GFP_KERNEL, "mt76-%d", 1);
	devm_request_irq(&pdev->dev, 1, NULL, IRQF_SHARED, "x", pdev);
	memzero_explicit(tmp, sizeof(tmp));
	netif_receive_skb_list(&rx);
	led->blink_set = NULL;
	led_classdev_register(&pdev->dev, led);
	led_classdev_unregister(led);
	if (time_after32(2u, 1u))
		mtk_wed_device_update_msg(NULL, 1, tmp, 4);
}
void (*keep_fn_surface)(struct pci_dev *, struct sk_buff *, struct net_device *, struct led_classdev *) = fn_surface;

/* ethtool callbacks in ieee80211_ops take struct ethtool_stats: it must be a complete, file-scope type */
static void get_stats(struct ieee80211_hw *hw, struct ieee80211_vif *vif, struct ethtool_stats *st, u64 *data)
{
	(void)hw; (void)vif; (void)st; (void)data;
}
static const struct ieee80211_ops nmx_ops = { .get_et_stats = get_stats };

/* mt76 7.x: the NPU message helpers, tc setup, and the page_pool inlines in mt76.h (written the way mt76.h writes them) */
static int npu_send(struct airoha_npu *npu, int ifindex, enum airoha_npu_wlan_set_cmd cmd, u32 val, gfp_t gfp)
{
	return airoha_npu_wlan_send_msg(npu, ifindex, cmd, &val, sizeof(val), gfp);
}
static int npu_get(struct airoha_npu *npu, int ifindex, enum airoha_npu_wlan_get_cmd cmd, u32 *val, gfp_t gfp)
{
	return airoha_npu_wlan_get_msg(npu, ifindex, cmd, val, sizeof(*val), gfp);
}
static int tc_setup(struct net_device *nd, enum tc_setup_type type, void *type_data)
{
	(void)nd; (void)type_data;
	return type == TC_SETUP_FT ? 0 : -EOPNOTSUPP;
}
static void put_buf(void *buf, bool allow_direct)
{
	struct page *page = virt_to_head_page(buf);

	page_pool_put_full_page(pp_page_to_nmdesc(page)->pp, page, allow_direct);
}
static void *get_buf(struct page_pool *pool, u32 *offset, u32 size)
{
	struct page *page = page_pool_alloc_frag(pool, offset, size, GFP_ATOMIC | __GFP_NOWARN);

	return page ? page_address(page) + *offset : NULL;
}
int (*keep_npu_send)(struct airoha_npu *, int, enum airoha_npu_wlan_set_cmd, u32, gfp_t) = npu_send;
int (*keep_npu_get)(struct airoha_npu *, int, enum airoha_npu_wlan_get_cmd, u32 *, gfp_t) = npu_get;
int (*keep_tc)(struct net_device *, enum tc_setup_type, void *) = tc_setup;
void (*keep_put)(void *, bool) = put_buf;
void *(*keep_get)(struct page_pool *, u32 *, u32) = get_buf;

/* Linux 7.x ABI values the vendor headers must carry (they travel through netlink and frame layouts) */
_Static_assert(NL80211_IFTYPE_MONITOR == 6 && NL80211_IFTYPE_P2P_DEVICE == 10 && NL80211_IFTYPE_OCB == 11, "iftype order is Linux's");
_Static_assert(NL80211_IFTYPE_NAN == 12 && NL80211_IFTYPE_NAN_DATA == 13 && NL80211_IFTYPE_NAN != NL80211_IFTYPE_NAN_DATA, "NAN and NAN_DATA differ");
_Static_assert(IEEE80211_EML_CAP_EML_PADDING_DELAY == 0x000e && IEEE80211_EML_CAP_TRANSITION_TIMEOUT == 0x7800, "EML capability masks");
/* an action frame: category, action code, then the fields; the ADDBA request capab ends at byte 29 of the frame (24-byte header) */
_Static_assert(IEEE80211_MIN_ACTION_SIZE(addba_req.capab) == 29, "ADDBA capab offset");
_Static_assert(IEEE80211_MIN_ACTION_SIZE(action_code) == 26, "action code offset");
#ifdef EXPECT_WRONG
_Static_assert(NL80211_IFTYPE_NAN == NL80211_IFTYPE_NAN_DATA, "control: this must fail");
#endif
static void strscpy_forms(char *big, size_t n)
{
	char small[8];

	strscpy(small, "abc");		/* two arguments: the size is the array's */
	strscpy(big, "abc", n);		/* three arguments */
	(void)ENVIRON_ANY;
	(void)CFG80211_NAN_INVALID_MAP_ID;
}
void (*keep_strscpy)(char *, size_t) = strscpy_forms;
