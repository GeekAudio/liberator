/* ASoC-lite overlay: the FreeBSD LinuxKPI notifier.h plus the blocking notifier chain that sound/soc/sof uses (census: declarations only). */
#ifndef NMX_ASOC_NOTIFIER_H
#define NMX_ASOC_NOTIFIER_H
#include_next <linux/notifier.h>

struct blocking_notifier_head {
	struct notifier_block *head;
};
#define BLOCKING_INIT_NOTIFIER_HEAD(name) do { (name)->head = NULL; } while (0)
#define BLOCKING_NOTIFIER_HEAD(name) struct blocking_notifier_head name = { NULL }
int blocking_notifier_chain_register(struct blocking_notifier_head *, struct notifier_block *);
int blocking_notifier_chain_unregister(struct blocking_notifier_head *, struct notifier_block *);
int blocking_notifier_call_chain(struct blocking_notifier_head *, unsigned long, void *);
#endif
