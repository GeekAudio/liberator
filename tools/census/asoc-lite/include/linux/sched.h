/* ASoC-lite overlay: LinuxKPI's linux/sched.h, then Linux's "struct pid *" view of a task: sound/core/control.c keeps task_pid(current) in a
 * struct pid pointer and reads it back with pid_vnr(). LinuxKPI's task_pid() is a plain pid_t, so the pointer carries the number. */
#include_next <linux/sched.h>
struct pid;
#undef task_pid
#define task_pid(task) ((struct pid *)(long)((task)->pid))
#undef pid_vnr
#define pid_vnr(p) ((int)(long)(p))
