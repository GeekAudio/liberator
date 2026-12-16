# fork_linux_idr.py <override/src/linux_idr.c>: the macOS form of LinuxKPI's idr_preload, made from the stock file by one
# anchored edit (the anchor must match exactly once).
#
# idr_preload() pins the thread, then fills a per-CPU cache with malloc(M_ZERO | gfp). FreeBSD's sched_pin() only keeps the
# thread on its CPU. Here it is a critical section with interrupts off, and drm's GEM handle creation calls idr_preload with
# a sleepable gfp: the allocator takes locks that may be contended, which with interrupts off is a hang or a panic, seen as
# soon as several clients opened devices at once (a community port of the same stack hit it with three). The allocation
# now runs unpinned; the thread pins again afterwards and works on the cache of whatever CPU it is then on.
import pathlib, sys
p = pathlib.Path(sys.argv[1])
s = p.read_text()
old = """		spin_unlock(&lic->lock);
		cacheval = malloc(sizeof(*cacheval), M_IDR, M_ZERO | gfp_mask);
		spin_lock(&lic->lock);
"""
new = """		spin_unlock(&lic->lock);
		/* macOS port: no allocation with interrupts off; the CPU may change while unpinned */
		sched_unpin();
		cacheval = malloc(sizeof(*cacheval), M_IDR, M_ZERO | gfp_mask);
		sched_pin();
		lic = &DPCPU_GET(linux_idr_cache);
		spin_lock(&lic->lock);
"""
assert s.count(old) == 1, s.count(old)
p.write_text(s.replace(old, new))
print("linux_idr forked")
