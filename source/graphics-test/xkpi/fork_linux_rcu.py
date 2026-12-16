# fork_linux_rcu.py <override/src/linux_rcu.c>: the macOS form of LinuxKPI's RCU read sections and grace-period wait,
# made from the stock file by anchored edits (each anchor must match exactly once).
#
# LinuxKPI ends a read section on the epoch record of the CPU the unlock runs on, which is the record the lock used
# only because FreeBSD's sched_pin() keeps the thread on its CPU. Here sched_pin() only turns interrupts off, so a reader
# that blocks inside a section (any SRCU reader may, and so may a contended lock taken under rcu_read_lock) resumes on a
# different CPU. Its section was begun on one record and ended on another; the first record stayed active for ever and
# every synchronize_rcu() spun on it. The outermost lock now remembers its record's CPU on the thread, the unlock ends
# the section on that record wherever the thread runs, each record has a small lock because a migrated unlock reaches
# another CPU's record, and the grace-period wait yields (sched_bind() does nothing here) instead of spinning.
import pathlib, sys
p = pathlib.Path(sys.argv[1])
s = p.read_text()


def once(old, new):
    global s
    assert s.count(old) == 1, (old[:70], s.count(old))
    s = s.replace(old, new)


once("""	int cpuid;
	int type;
} __aligned(CACHE_LINE_SIZE);
""", """	int cpuid;
	int type;
	volatile u_int nmx_busy;	/* macOS port: guards the record, which a migrated unlock reaches from another CPU */
} __aligned(CACHE_LINE_SIZE);

/* macOS port: always taken inside a critical section, so the holder is never preempted */
static inline void
nmx_record_lock(struct linux_epoch_record *record)
{
	while (!atomic_cmpset_acq_int(&record->nmx_busy, 0, 1))
		cpu_spinwait();
}

static inline void
nmx_record_unlock(struct linux_epoch_record *record)
{
	atomic_store_rel_int(&record->nmx_busy, 0);
}
""")

once("""	critical_enter();
	ck_epoch_begin(&record->epoch_record,
	    (ck_epoch_section_t *)&ts->rcu_section[type]);
	TAILQ_INSERT_TAIL(&record->ts_head, ts, rcu_entry[type]);
	critical_exit();
}
""", """	critical_enter();
	/* macOS port: the unlock ends the section on this record, wherever the thread is by then */
	ts->task_thread->td_rcu_cpu[type] = record->cpuid + 1;
	nmx_record_lock(record);
	ck_epoch_begin(&record->epoch_record,
	    (ck_epoch_section_t *)&ts->rcu_section[type]);
	TAILQ_INSERT_TAIL(&record->ts_head, ts, rcu_entry[type]);
	nmx_record_unlock(record);
	critical_exit();
}
""")

once("""	record = &DPCPU_GET(linux_epoch_record[type]);

	/*
	 * Use a critical section to prevent recursion inside
	 * ck_epoch_end(). Else this function supports recursion.
	 */
	critical_enter();
	ck_epoch_end(&record->epoch_record,
	    (ck_epoch_section_t *)&ts->rcu_section[type]);
	TAILQ_REMOVE(&record->ts_head, ts, rcu_entry[type]);
	critical_exit();
""", """	/*
	 * Use a critical section to prevent recursion inside
	 * ck_epoch_end(). Else this function supports recursion.
	 */
	critical_enter();
	/* macOS port: the record the section began on, which is not this CPU's after a migration */
	{
		int begun_on = ts->task_thread->td_rcu_cpu[type] - 1;

		MPASS(begun_on >= 0);
		record = &DPCPU_ID_GET(begun_on, linux_epoch_record[type]);
		ts->task_thread->td_rcu_cpu[type] = 0;
	}
	nmx_record_lock(record);
	ck_epoch_end(&record->epoch_record,
	    (ck_epoch_section_t *)&ts->rcu_section[type]);
	TAILQ_REMOVE(&record->ts_head, ts, rcu_entry[type]);
	nmx_record_unlock(record);
	critical_exit();
""")

# the grace-period wait: sched_bind() does nothing here, so waiting for a record on another CPU means yielding
a = s.index("static void\nlinux_synchronize_rcu_cb(")
b = s.index("void\nlinux_synchronize_rcu(unsigned type)")
s = s[:a] + """static void
linux_synchronize_rcu_cb(ck_epoch_t *epoch __unused, ck_epoch_record_t *epoch_record __unused, void *arg __unused)
{
	struct thread *td = curthread;

	/*
	 * macOS port: a reader can be on any CPU and sched_bind() cannot move this thread to it, so the wait gives the
	 * CPU away for a tick instead of spinning on a record whose reader may be asleep on this very CPU.
	 */
	thread_unlock(td);
	pause("W", 1);
	thread_lock(td);
}

""" + s[b:]
p.write_text(s)
print("linux_rcu forked")
