/* ASoC-lite overlay: LinuxKPI's linux/wait.h, plus init_waitqueue_entry(), which it lacks. */
#include_next <linux/wait.h>
#ifndef NMX_WAIT_ENTRY
#define NMX_WAIT_ENTRY
struct task_struct;
static inline void init_waitqueue_entry(wait_queue_entry_t *wq_entry, struct task_struct *p)
{
	wq_entry->flags = 0;
	wq_entry->private = (void *)p;
	wq_entry->func = 0;
}
#endif
