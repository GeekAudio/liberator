/*
 * a2x_hook_logic.c - turn a refused arm64 exec into the kernel's own
 * interpreter exec, pointed at the host.
 *
 *  UNTESTED ON A MACHINE. The selftest at the bottom is the only part of
 * this directory that has any check at all behind it, and it proves the
 * mutation, not the exec.
 *
 *  THE MECHANISM, AND WHY IT IS NOT A TRANSLATOR LOADER
 * ---------------------------------------------------------
 * Apple's own answer to "foreign binary" is load_rosetta() in
 * bsd/kern/mach_loader.c:3353: it loads a NATIVE translator image for a
 * FOREIGN main binary, replaces the load result's entry point, and passes the
 * dyld load address plus two file descriptors on the new stack
 * (kern_exec.c:2013). Mirroring that means inventing kernel code: a grade
 * exemption, a cputype exemption in parse_machfile (mach_loader.c:1121), and
 * a whole second parse_machfile at depth 2.
 *
 * The kernel already has a second, much older mechanism for "this file is not
 * code I can run; run THAT binary and hand it this file": the interpreter
 * path. exec_shell_imgact() (kern_exec.c:603) sets IMGPF_INTERPRET, writes
 * the interpreter into imgp->ip_interp_buffer, re-saves the exec path, and
 * returns -3. exec_activate_image() (kern_exec.c:2468) then drops the vnode,
 * re-does namei() on the saved path and runs the activators again - and
 * exec_extract_strings() (kern_exec.c:6073) builds argv as
 *
 *      [ interp_buffer tokens... , ip_user_fname , original argv[1..] ]
 *
 * discarding the original argv[0]. That is exactly `a2xhost <guest> <args>`,
 * which is the host's existing CLI form - argv[1] is the guest, and
 * host.c:700 hands argc-1/argv+1 to the guest so the guest's own argv[0] is
 * its path, which is what bundle_relative() in host.c:413 needs to resolve
 * @executable_path.
 *
 *  So the whole OS-level hook is: when the Mach-O activator is about to
 * return EBADARCH for an arm64 image, hand it back as an interpreter exec
 * instead. No grader change, no loader change, no new stack layout, no fd
 * passing, no entry-point substitution.
 *
 *  AND THAT IS THE SAFETY PROPERTY: we only ever run on the error path.
 * grade_binary() keeps returning 0 for arm64 and every other gate stays
 * exactly as Apple shipped it. A binary that launches on this machine today
 * never reaches a single instruction of this file - WindowServer, launchd,
 * kextd and every x86_64 program are untouched by construction, not by care.
 */

#ifdef A2X_SELFTEST
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define A2X_NCARGS      (1024 * 1024)   /* NCARGS = ARG_MAX, sys/param.h:99 */
#define A2X_PAGE_SIZE   4096
#else
#include <sys/param.h>                  /* NCARGS */
#include <sys/systm.h>
#include <mach/machine.h>
#define A2X_NCARGS      NCARGS
#define A2X_PAGE_SIZE   PAGE_SIZE
#endif

#include "a2x_hook_logic.h"

volatile int a2x_hook_enabled = 0;      /*  off until a sysctl says otherwise */
struct a2x_hook_stats a2x_hook_stats;
int (*a2x_read_slice)(void *imgp, unsigned long long off, void *buf, unsigned long len);   /* kext sets; NULL = no reads */

/* Field accessors. Deliberately ugly so every access names its offset. */
#define IPU64(p, off)   (*(volatile uint64_t *)((char *)(p) + (off)))
#define IPI32(p, off)   (*(volatile int32_t  *)((char *)(p) + (off)))
#define IPPTR(p, off)   (*(char **)((char *)(p) + (off)))
#define IPFIELD(p, off) ((char *)(p) + (off))

static void
a2x_memcpy(char *dst, const char *src, unsigned long n)
{
	while (n--) {
		*dst++ = *src++;
	}
}

static void
a2x_memset0(char *dst, unsigned long n)
{
	while (n--) {
		*dst++ = '\0';
	}
}

static unsigned long
a2x_strlen(const char *s)
{
	const char *p = s;
	while (*p) {
		p++;
	}
	return (unsigned long)(p - s);
}

/*
 * a2x_save_path - the body of exec_save_path() (kern_exec.c:513) for a
 * kernel-space path, inlined here because that function is static and this
 * code cannot call it.
 *
 *  The length accounting must match the original exactly. copystr() reports
 * bytes copied INCLUDING the NUL, the original then adds strlen(key) and
 * advances ip_strendp/ip_strspace by the total. A short count leaves
 * ip_strendp inside the path and exec_extract_strings() then writes argv[0]
 * over the path the relookup is about to read.
 */
static int
a2x_streq(const char *a, const char *b)
{
	while (*a && *a == *b) { a++; b++; }
	return *a == *b;
}

static void
a2x_save_path(void *imgp, const char *path)
{
	char *strings = IPPTR(imgp, A2X_IP_STRINGS);
	unsigned long plen = a2x_strlen(path) + 1;      /* + NUL, as copystr */
	unsigned long total = A2X_EXECUTABLE_KEY_LEN + plen;

	/*  ip_strings comes out of a cache; the original obliterates the old
	 * path first (kern_exec.c:521) or a longer previous path's tail
	 * survives after ours. */
	a2x_memset0(strings, A2X_EXECUTABLE_KEY_LEN + 1024 /* MAXPATHLEN */);

	a2x_memcpy(strings, A2X_EXECUTABLE_KEY, A2X_EXECUTABLE_KEY_LEN);
	a2x_memcpy(strings + A2X_EXECUTABLE_KEY_LEN, path, plen);

	IPPTR(imgp, A2X_IP_STRENDP) = strings + total;
	IPI32(imgp, A2X_IP_STRSPACE) -= (int32_t)total;
}

/* exec_reset_save_path(), kern_exec.c:572 - verbatim. */
static void
a2x_reset_save_path(void *imgp)
{
	IPPTR(imgp, A2X_IP_STRENDP) = IPPTR(imgp, A2X_IP_STRINGS);
	IPI32(imgp, A2X_IP_ARGSPACE) = A2X_NCARGS;
	IPI32(imgp, A2X_IP_STRSPACE) = A2X_NCARGS + A2X_PAGE_SIZE;
}

/* Little-endian 32-bit load from bytes: the buffers here are not promised to be aligned. */
static uint32_t
a2x_le32(const unsigned char *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

int
a2x_cat_scan(const unsigned char *buf, unsigned long base, unsigned long len,
    unsigned long total, uint32_t *ncmds, unsigned long *pos)
{
	while (*ncmds > 0) {
		unsigned long p = *pos;
		uint32_t cmd, csz;

		/*  The header says there are more commands but the region has no room for another command header:
		 * the file is malformed, and a malformed file is not Catalyst. */
		if (p > total || total - p < 8) {
			return A2X_CAT_NO;
		}
		if (p < base || len < 8 || p - base > len - 8) {
			return A2X_CAT_NEED_MORE;       /* this command's header is not in the buffer yet */
		}
		cmd = a2x_le32(buf + (p - base));
		csz = a2x_le32(buf + (p - base) + 4);
		/*  cmdsize below 8 would never advance (0) or point back into its own header; one that runs past
		 * sizeofcmds points outside the region. Both stop the scan. A multiple-of-4 rule is deliberately not
		 * enforced: the kernel's own parser is stricter, and a file it would refuse never gets here. */
		if (csz < 8 || csz > total - p) {
			return A2X_CAT_NO;
		}
		if (cmd == A2X_LC_BUILD_VERSION) {
			if (csz < 12) {
				return A2X_CAT_NO;      /* too small to hold a platform */
			}
			if (len < 12 || p - base > len - 12) {
				return A2X_CAT_NEED_MORE;
			}
			if (a2x_le32(buf + (p - base) + 8) == A2X_PLATFORM_MACCATALYST) {
				return A2X_CAT_YES;
			}
		}
		*pos = p + csz;
		(*ncmds)--;
	}
	return A2X_CAT_NO;
}

/* Plain substring test; the kext has no libc strstr. NUL-terminated inputs only. */
static int
a2x_has(const char *hay, const char *needle)
{
	for (; *hay; hay++) {
		const char *h = hay, *n = needle;
		while (*n && *h == *n) { h++; n++; }
		if (*n == 0) {
			return 1;
		}
	}
	return 0;
}

/*
 *  Only a main app executable may skip the launcher. The launcher exists because a full interpreter as the first
 * exec is still starting (about 50 ms) when RunningBoard suspends a process it spawned for an extension (about
 * 10 ms): widgets froze, and a service host (sshd-keygen-wrapper) broke. Catalyst widget and app extensions are
 * platform 6 as well, so the platform alone is not enough: the executed path must be ABSOLUTE and sit in
 * ".app/Contents/MacOS/", and must not sit in an extension, plug-in or XPC bundle. A relative or odd path fails
 * this test and keeps the launcher, which is the old and safe behaviour.
 */
static int
a2x_cat_path_ok(const char *path)
{
	if (path == NULL || path[0] != '/') {
		return 0;
	}
	return a2x_has(path, ".app/Contents/MacOS/") && !a2x_has(path, ".appex/") && !a2x_has(path, "/PlugIns/") &&
	    !a2x_has(path, "/Extensions/") && !a2x_has(path, ".xpc/");
}

/*
 * a2x_is_catalyst - does the guest carry a build-version command for Mac Catalyst?
 *
 *  ip_vdata holds only the first page of the slice, and on real apps the platform-6 command ends inside it for
 * only 2 of 14, so the first page is scanned and, when it runs out, the rest is read through a2x_read_slice.
 *
 *  THE READ SHAPE: a window of 256 bytes read at the next unseen command's offset, scanned, then the next window
 * at the first command that did not fit. No state crosses a window edge (a command cut by the edge is simply read
 * again from its own start), the stack cost is the one 256-byte window, and only the 8 or 12 leading bytes of
 * a command are ever needed, so a command larger than the window costs nothing extra. Worst case is about 256
 * reads for a maximal 65536-byte region, against one read per command (hundreds) for the simpler form. Every
 * read starts at a command boundary inside [header, header + sizeofcmds) and stays inside it.
 *
 *  Any failure answers no: the guest goes to the launcher exactly as it did before this check existed.
 */
static int
a2x_is_catalyst(void *imgp, const char *vdata)
{
	unsigned char win[256];
	uint32_t ncmds = a2x_le32((const unsigned char *)vdata + 16);
	unsigned long total = a2x_le32((const unsigned char *)vdata + 20);
	unsigned long pos = 0, base, want, plen;
	int r, counted = 0;

	if (total == 0 || total > A2X_CAT_MAX_CMDS_SIZE) {
		return 0;
	}
	plen = A2X_PAGE_SIZE - A2X_MACH_HEADER_64_SIZE;
	if (plen > total) {
		plen = total;
	}
	r = a2x_cat_scan((const unsigned char *)vdata + A2X_MACH_HEADER_64_SIZE, 0, plen, total, &ncmds, &pos);

	while (r == A2X_CAT_NEED_MORE) {
		if (!counted) {
			a2x_hook_stats.cat_read++;
			counted = 1;
		}
		/*  pos is a command boundary and at least 8 bytes of the region remain (the scan said so), so
		 * want >= 8 and the window always makes progress. */
		base = pos;
		want = total - pos;
		if (want > sizeof(win)) {
			want = sizeof(win);
		}
		if (a2x_read_slice == NULL ||
		    a2x_read_slice(imgp, (unsigned long long)(A2X_MACH_HEADER_64_SIZE + base), win, want) != 0) {
			a2x_hook_stats.cat_read_fail++;
			return 0;
		}
		r = a2x_cat_scan(win, base, want, total, &ncmds, &pos);
	}
	return r == A2X_CAT_YES;
}

int
a2x_exec_decide(void *imgp)
{
	const char *vdata;
	uint32_t magic, filetype;
	int32_t cputype;
	char *interp;
	unsigned long hlen;
	const char *host = A2X_LAUNCH_PATH;
	int launcher = 1;
	const char *saved;

	a2x_hook_stats.seen++;

	if (!a2x_hook_enabled) {
		a2x_hook_stats.disabled++;
		return A2X_NOT_OURS;
	}

	/*  Never redirect a redirect. exec_shell_imgact() guards itself the
	 * same way (kern_exec.c:616). Without this, a host that somehow graded
	 * 0 itself would loop until EAI_ITERLIMIT and report EBADEXEC. */
	if (IPI32(imgp, A2X_IP_FLAGS) & A2X_IMGPF_INTERPRET) {
		a2x_hook_stats.already++;
		return A2X_NOT_OURS;
	}

	/*
	 *  The guest path we hand the host is imgp->ip_user_fname, the path as
	 * the caller passed it to execve/posix_spawn - that is what
	 * exec_extract_strings() inserts as the interpreter's first argument.
	 * If there is no such path (a spawn that only had a descriptor) we have
	 * nothing to name, so leave the kernel's EBADARCH alone rather than
	 * exec the host with a wrong or empty guest.
	 */
	if (IPU64(imgp, A2X_IP_USER_FNAME) == 0) {
		a2x_hook_stats.no_fname++;
		return A2X_NOT_OURS;
	}

	vdata = IPPTR(imgp, A2X_IP_VDATA);
	if (vdata == NULL) {
		a2x_hook_stats.not_mach++;
		return A2X_NOT_OURS;
	}

	/*  ip_vdata already holds the first page of the image - and for a fat
	 * file, exec_fat_imgact() re-read it at the chosen slice's offset
	 * (kern_exec.c:849). So the header below is the real header either way
	 * and this costs no I/O. */
	magic    = *(const uint32_t *)(const void *)(vdata + 0);
	cputype  = *(const int32_t  *)(const void *)(vdata + 4);
	filetype = *(const uint32_t *)(const void *)(vdata + 12);

	/*  64-bit, host-endian, MH_EXECUTE only. A byte-swapped header
	 * (MH_CIGAM_64) is refused by exec_mach_imgact with EBADARCH before the
	 * grade gate and must stay refused; a dylib or bundle is not something
	 * the host can be given as argv[1]. */
	if (magic != A2X_MH_MAGIC_64) {
		a2x_hook_stats.not_mach++;
		return A2X_NOT_OURS;
	}
	if (filetype != A2X_MH_EXECUTE) {
		a2x_hook_stats.not_mach++;
		return A2X_NOT_OURS;
	}

	/*  CPU_TYPE_ARM64 only. arm64_32 and 32-bit arm are different
	 * instruction sets and the host does not interpret them; claiming them
	 * would turn a clean EBADARCH into a confusing host failure. arm64e
	 * shares CPU_TYPE_ARM64 and is accepted here - whether the host can
	 * run signed-pointer code is the host's problem to report, not ours to
	 * pre-judge. */
	if (cputype != A2X_CPU_TYPE_ARM64) {
		a2x_hook_stats.not_arm64++;
		return A2X_NOT_OURS;
	}

	/* ---- claimed: rewrite imgp into the kernel's interpreter form ---- */

	/* The path being executed was saved at ip_strings behind the key by the kernel before this pass. */
	saved = IPPTR(imgp, A2X_IP_STRINGS);
	if (saved != NULL && a2x_streq(saved + A2X_EXECUTABLE_KEY_LEN, A2X_XPCPROXY_PATH)) {
		host = A2X_HOST_PATH;
		launcher = 0;
	}

	/*
	 *  A Mac Catalyst guest skips the launcher. This must run BEFORE ip_arch_offset is zeroed below: the kext's
	 * reader adds it to find the slice inside a fat file, and a zero would read the wrong bytes of the file.
	 * xpcproxy keeps the host whatever its own header says.
	 */
	if (launcher && saved != NULL && a2x_cat_path_ok(saved + A2X_EXECUTABLE_KEY_LEN) &&
	    a2x_is_catalyst(imgp, vdata)) {
		host = A2X_CAT_PATH;
		a2x_hook_stats.cat++;
	}

	hlen = a2x_strlen(host);
	if (hlen + 1 > A2X_IMG_SHSIZE) {
		/* Unreachable with the compiled-in path, but a check that cannot
		 * run must not report clean. */
		a2x_hook_stats.not_mach++;
		return A2X_NOT_OURS;
	}

	IPI32(imgp, A2X_IP_FLAGS) |= A2X_IMGPF_INTERPRET;
	IPI32(imgp, A2X_IP_INTERP_SUGID_FD) = -1;

	interp = IPFIELD(imgp, A2X_IP_INTERP_BUFFER);
	a2x_memset0(interp, A2X_IMG_SHSIZE);
	a2x_memcpy(interp, host, hlen + 1);

	a2x_reset_save_path(imgp);
	a2x_save_path(imgp, host);

	/*
	 *  THE TRAP THAT WOULD HAVE LOOKED LIKE "THE HOOK DOES NOTHING".
	 * exec_mach_imgact() set imgp->ip_origcputype to the arm64 header's
	 * cputype on this pass (kern_exec.c:1371). On the NEXT pass - the host -
	 * the very first thing it does with a non-zero ip_origcputype is
	 *   if (ip_origcputype != mach_header->cputype) { error = EBADARCH; }
	 * (kern_exec.c:1365). The host is x86_64, so without this reset the
	 * redirect fails with the same EBADARCH the redirect exists to avoid,
	 * and every symptom - the shell message, the errno, the log line - is
	 * identical to not having installed the hook at all.
	 *
	 *  ip_arch_offset/ip_arch_size are the slice window inside a FAT
	 * guest. Left set, load_machfile() reads the host at the guest's slice
	 * offset. Zero means "the whole file", which is what a thin host is.
	 */
	IPI32(imgp, A2X_IP_ORIGCPUTYPE) = 0;
	IPI32(imgp, A2X_IP_ORIGCPUSUBTYPE) = 0;
	IPU64(imgp, A2X_IP_ARCH_OFFSET) = 0;
	IPU64(imgp, A2X_IP_ARCH_SIZE) = 0;

	a2x_claim_note(imgp);
	a2x_hook_stats.claimed++;
	return A2X_CLAIMED;
}

/* ------------------------------------------------------------ claim table */
struct a2x_bind_slot {
	volatile uint32_t seq;          /* odd while a writer is inside */
	int32_t           pid;          /* 0 = empty: pid 0 never execs through the hook */
	const void       *vp;
	uint32_t          vid;
};
static struct a2x_bind_slot a2x_bind_tab[A2X_BIND_SLOTS];

int
a2x_bind_note(int pid, const void *vp, uint32_t vid)
{
	struct a2x_bind_slot *b = &a2x_bind_tab[(uint32_t)pid % A2X_BIND_SLOTS];
	uint32_t s = b->seq;

	if (pid <= 0 || vp == 0 || (s & 1) || !__sync_bool_compare_and_swap(&b->seq, s, s + 1)) {
		return 0;
	}
	b->pid = pid;
	b->vp = vp;
	b->vid = vid;
	(void)__sync_fetch_and_add(&b->seq, 1);
	return 1;
}

int
a2x_bind_match(int pid, const void *vp, uint32_t vid, int consume)
{
	struct a2x_bind_slot *b = &a2x_bind_tab[(uint32_t)pid % A2X_BIND_SLOTS];

	for (int tries = 0; tries < 8; tries++) {
		uint32_t s = b->seq;
		if (s & 1) {
			continue;
		}
		int32_t rpid = b->pid;
		const void *rvp = b->vp;
		uint32_t rvid = b->vid;
		if (b->seq != s) {
			continue;               /* a writer came through: read again */
		}
		if (pid <= 0 || rpid != pid) {
			return A2X_BIND_NO_CLAIM;
		}
		if (rvp != vp || rvid != vid) {
			return A2X_BIND_OTHER_FILE;
		}
		if (consume) {
			if (!__sync_bool_compare_and_swap(&b->seq, s, s + 1)) {
				continue;       /* changed under us: judge the new contents */
			}
			b->pid = 0;
			b->vp = 0;
			b->vid = 0;
			(void)__sync_fetch_and_add(&b->seq, 1);
		}
		return A2X_BIND_OK;
	}
	return A2X_BIND_BUSY;
}

/* ===================================================================== */
#ifdef A2X_SELFTEST
/*
 * Build (on a machine with a compiler - NOT run by anything in this
 * directory):
 *   cc -DA2X_SELFTEST -Wall -Wextra -o a2x_logic_selftest a2x_hook_logic.c
 *   ./a2x_logic_selftest --selftest
 *
 *  Arms are named sentences. Every negative arm must FIRE - a run where the
 * negatives all "pass" because the hook claimed nothing at all is caught by
 * A1, which requires a claim.
 */

#define IMGP_SZ 0x400           /* > offsetof(ip_interp_sugid_fd) + 8 */

static int fails;
static int arms;

static void
arm(const char *name, int ok)
{
	arms++;
	if (!ok) {
		fails++;
	}
	printf("%s %s\n", ok ? "ok  " : "FAIL", name);
}

/* The kernel side is not in this build: count the calls and note a fixed claim so the arms can see both. */
static int a2x_selftest_notes;
void
a2x_claim_note(void *imgp)
{
	(void)imgp;
	a2x_selftest_notes++;
}

struct fake {
	char imgp[IMGP_SZ];
	char page[4096];
	char strings[8192];
};

static struct fake *
mk(uint32_t magic, int32_t cputype, uint32_t filetype)
{
	struct fake *f = calloc(1, sizeof(*f));
	memset(f->imgp, 0, IMGP_SZ);
	*(uint32_t *)(void *)(f->page + 0) = magic;
	*(int32_t *)(void *)(f->page + 4) = cputype;
	*(uint32_t *)(void *)(f->page + 12) = filetype;
	IPU64(f->imgp, A2X_IP_USER_FNAME) = 0xdead0000ull;  /* non-zero path */
	IPPTR(f->imgp, A2X_IP_VDATA) = f->page;
	IPPTR(f->imgp, A2X_IP_STRINGS) = f->strings;
	IPPTR(f->imgp, A2X_IP_STRENDP) = f->strings + 777;  /* junk to reset */
	IPI32(f->imgp, A2X_IP_STRSPACE) = 12;               /* junk to reset */
	IPI32(f->imgp, A2X_IP_ARGSPACE) = 13;               /* junk to reset */
	/* as exec_mach_imgact left them before the grade gate */
	IPI32(f->imgp, A2X_IP_ORIGCPUTYPE) = cputype;
	IPI32(f->imgp, A2X_IP_ORIGCPUSUBTYPE) = 2;
	IPU64(f->imgp, A2X_IP_ARCH_OFFSET) = 0x4000;
	IPU64(f->imgp, A2X_IP_ARCH_SIZE) = 0x9000;
	return f;
}

/* ---- Catalyst check: a fake file behind a fake reader that checks every read it is given ---- */
static unsigned char g_file[A2X_CAT_MAX_CMDS_SIZE + 4096];
static uint32_t g_sizeofcmds;           /* what the header of g_file says */
static int g_reads, g_rd_oob, g_rd_arch_bad, g_rd_fail, g_rd_cmds_after;
static unsigned long long g_rd_lo, g_rd_hi;
static int g_reader_set;

static int
fake_reader(void *imgp, unsigned long long off, void *buf, unsigned long len)
{
	g_reads++;
	/* every read must stay inside the load commands the header declares, and be slice-relative */
	if (off < A2X_MACH_HEADER_64_SIZE || off + len > A2X_MACH_HEADER_64_SIZE + g_sizeofcmds ||
	    off + len > sizeof(g_file)) {
		g_rd_oob++;
		return 22;
	}
	if (g_reads == 1 || off < g_rd_lo) {
		g_rd_lo = off;
	}
	if (off + len > g_rd_hi) {
		g_rd_hi = off + len;
	}
	/* the kext adds ip_arch_offset itself, so it must still be set when we are called */
	if (IPU64(imgp, A2X_IP_ARCH_OFFSET) != 0x4000) {
		g_rd_arch_bad++;
	}
	if (g_rd_fail) {
		return 5;
	}
	memcpy(buf, g_file + off, len);
	return 0;
}

struct cspec { uint32_t cmd, size, plat; };

/* Lay out header + commands in g_file. Non-build-version commands are filled with 0xaa after their 8 byte head. */
static void
build(const struct cspec *c, int n, uint32_t ncmds_hdr, uint32_t sizeofcmds_hdr)
{
	unsigned long o = A2X_MACH_HEADER_64_SIZE;

	memset(g_file, 0, sizeof(g_file));
	*(uint32_t *)(void *)(g_file + 0) = A2X_MH_MAGIC_64;
	*(int32_t *)(void *)(g_file + 4) = A2X_CPU_TYPE_ARM64;
	*(uint32_t *)(void *)(g_file + 12) = A2X_MH_EXECUTE;
	for (int i = 0; i < n; i++) {
		*(uint32_t *)(void *)(g_file + o) = c[i].cmd;
		*(uint32_t *)(void *)(g_file + o + 4) = c[i].size;
		if (c[i].cmd == A2X_LC_BUILD_VERSION) {
			*(uint32_t *)(void *)(g_file + o + 8) = c[i].plat;
		} else if (c[i].size > 8) {
			memset(g_file + o + 8, 0xaa, c[i].size - 8);
		}
		o += c[i].size ? c[i].size : 8;         /* a zero-size command still takes room in the test file */
	}
	*(uint32_t *)(void *)(g_file + 16) = ncmds_hdr;
	*(uint32_t *)(void *)(g_file + 20) = sizeofcmds_hdr;
	g_sizeofcmds = sizeofcmds_hdr;
}

/* A fake imgp whose first page is the first page of g_file; a fat guest's slice offset is left set like mk() does. */
static struct fake *
mkcat(void)
{
	struct fake *f = mk(A2X_MH_MAGIC_64, A2X_CPU_TYPE_ARM64, A2X_MH_EXECUTE);

	memcpy(f->page, g_file, sizeof(f->page));
	strcpy(f->strings, A2X_EXECUTABLE_KEY "/Applications/Foo.app/Contents/MacOS/Foo");
	g_reads = g_rd_oob = g_rd_arch_bad = 0;
	g_rd_lo = g_rd_hi = 0;
	return f;
}

static int
chose(struct fake *f, const char *path)
{
	return strcmp(IPFIELD(f->imgp, A2X_IP_INTERP_BUFFER), path) == 0 &&
	    strcmp(f->strings + A2X_EXECUTABLE_KEY_LEN, path) == 0;
}

/* The pure scanner on an exact-size heap copy, so a read past the end is caught by the sanitizer build. */
static int
scan_exact(const struct cspec *c, int n, uint32_t ncmds, unsigned long total_hdr, unsigned long cut)
{
	unsigned long len;
	unsigned char *b;
	uint32_t nc = ncmds;
	unsigned long pos = 0;
	int r;

	build(c, n, ncmds, (uint32_t)total_hdr);
	len = cut;
	b = malloc(len ? len : 1);
	memcpy(b, g_file + A2X_MACH_HEADER_64_SIZE, len);
	r = a2x_cat_scan(b, 0, len, total_hdr, &nc, &pos);
	free(b);
	return r;
}

int
main(int argc, char **argv)
{
	struct fake *f;
	int r;

	(void)argc; (void)argv;
	a2x_hook_enabled = 1;

	/* ---------- positive arms ---------- */

	f = mk(A2X_MH_MAGIC_64, A2X_CPU_TYPE_ARM64, A2X_MH_EXECUTE);
	r = a2x_exec_decide(f->imgp);
	arm("A1 a thin arm64 MH_EXECUTE is claimed", r == A2X_CLAIMED);
	arm("A2 the interpreter buffer names the host, NUL terminated",
	    strcmp(IPFIELD(f->imgp, A2X_IP_INTERP_BUFFER), A2X_LAUNCH_PATH) == 0);
	arm("A3 IMGPF_INTERPRET is set, so the kernel relooks up the host",
	    (IPI32(f->imgp, A2X_IP_FLAGS) & A2X_IMGPF_INTERPRET) != 0);
	arm("A4 the sugid fd is -1, so argv gets the path and not /dev/fd/N",
	    IPI32(f->imgp, A2X_IP_INTERP_SUGID_FD) == -1);
	arm("A5 the relookup reads the host at ip_strings+strlen(key)",
	    strcmp(f->strings + A2X_EXECUTABLE_KEY_LEN, A2X_LAUNCH_PATH) == 0);
	arm("A6 the EXECUTABLE_KEY prefix is intact for the applev entry",
	    memcmp(f->strings, A2X_EXECUTABLE_KEY, A2X_EXECUTABLE_KEY_LEN) == 0);
	arm("A7 ip_strendp lands past the saved path, not inside it",
	    IPPTR(f->imgp, A2X_IP_STRENDP) ==
	    f->strings + A2X_EXECUTABLE_KEY_LEN + strlen(A2X_LAUNCH_PATH) + 1);
	arm("A8 argspace/strspace are reset to the kernel's own values",
	    IPI32(f->imgp, A2X_IP_ARGSPACE) == A2X_NCARGS &&
	    IPI32(f->imgp, A2X_IP_STRSPACE) ==
	    (int32_t)(A2X_NCARGS + A2X_PAGE_SIZE -
	    (A2X_EXECUTABLE_KEY_LEN + strlen(A2X_LAUNCH_PATH) + 1)));

	f = mk(A2X_MH_MAGIC_64, A2X_CPU_TYPE_ARM64, A2X_MH_EXECUTE);
	strcpy(f->strings, A2X_EXECUTABLE_KEY A2X_XPCPROXY_PATH);
	r = a2x_exec_decide(f->imgp);
	arm("X1 xpcproxy is handed to the interpreter itself, not the launcher",
	    r == A2X_CLAIMED && strcmp(IPFIELD(f->imgp, A2X_IP_INTERP_BUFFER), A2X_HOST_PATH) == 0 &&
	    strcmp(f->strings + A2X_EXECUTABLE_KEY_LEN, A2X_HOST_PATH) == 0);
	f = mk(A2X_MH_MAGIC_64, A2X_CPU_TYPE_ARM64, A2X_MH_EXECUTE);
	strcpy(f->strings, A2X_EXECUTABLE_KEY A2X_XPCPROXY_PATH "2");
	r = a2x_exec_decide(f->imgp);
	arm("X2 a path that only begins like xpcproxy goes to the launcher",
	    r == A2X_CLAIMED && strcmp(IPFIELD(f->imgp, A2X_IP_INTERP_BUFFER), A2X_LAUNCH_PATH) == 0);
	f = mk(A2X_MH_MAGIC_64, A2X_CPU_TYPE_ARM64, A2X_MH_EXECUTE);
	strcpy(f->strings, A2X_EXECUTABLE_KEY "/System/Applications/Weather.app/Contents/PlugIns/WeatherWidget.appex/Contents/MacOS/WeatherWidget");
	r = a2x_exec_decide(f->imgp);
	arm("X3 a widget extension goes to the launcher",
	    r == A2X_CLAIMED && strcmp(IPFIELD(f->imgp, A2X_IP_INTERP_BUFFER), A2X_LAUNCH_PATH) == 0);
	/*  the trap: without these the host pass returns EBADARCH */
	arm("A9 ip_origcputype is zeroed, or the host pass returns EBADARCH",
	    IPI32(f->imgp, A2X_IP_ORIGCPUTYPE) == 0 &&
	    IPI32(f->imgp, A2X_IP_ORIGCPUSUBTYPE) == 0);
	arm("A10 ip_arch_offset/size are zeroed, or the host is read at the "
	    "guest's slice offset",
	    IPU64(f->imgp, A2X_IP_ARCH_OFFSET) == 0 &&
	    IPU64(f->imgp, A2X_IP_ARCH_SIZE) == 0);
	free(f);

	/* ---------- negative arms: each of these MUST fire ---------- */

	f = mk(A2X_MH_MAGIC_64, A2X_CPU_TYPE_X86_64, A2X_MH_EXECUTE);
	r = a2x_exec_decide(f->imgp);
	arm("N1 an x86_64 executable is NOT claimed", r == A2X_NOT_OURS);
	arm("N2 a refused image is left completely untouched",
	    (IPI32(f->imgp, A2X_IP_FLAGS) & A2X_IMGPF_INTERPRET) == 0 &&
	    IPI32(f->imgp, A2X_IP_ORIGCPUTYPE) == A2X_CPU_TYPE_X86_64 &&
	    IPU64(f->imgp, A2X_IP_ARCH_OFFSET) == 0x4000);
	free(f);

	f = mk(A2X_MH_CIGAM_64, A2X_CPU_TYPE_ARM64, A2X_MH_EXECUTE);
	arm("N3 a byte-swapped Mach-O header is NOT claimed",
	    a2x_exec_decide(f->imgp) == A2X_NOT_OURS);
	free(f);

	f = mk(A2X_MH_MAGIC, A2X_CPU_TYPE_ARM64, A2X_MH_EXECUTE);
	arm("N4 a 32-bit Mach-O header is NOT claimed",
	    a2x_exec_decide(f->imgp) == A2X_NOT_OURS);
	free(f);

	f = mk(A2X_FAT_MAGIC, A2X_CPU_TYPE_ARM64, A2X_MH_EXECUTE);
	arm("N5 a fat header is NOT claimed (the slice is, one pass later)",
	    a2x_exec_decide(f->imgp) == A2X_NOT_OURS);
	free(f);

	f = mk(0x23212f62u /* '#!/b' */, 0, 0);
	arm("N6 a #! script is NOT claimed - the kernel's own activator owns it",
	    a2x_exec_decide(f->imgp) == A2X_NOT_OURS);
	free(f);

	f = mk(0x00000000u, 0, 0);
	arm("N7 a non-Mach-O file of zeroes is NOT claimed",
	    a2x_exec_decide(f->imgp) == A2X_NOT_OURS);
	free(f);

	f = mk(A2X_MH_MAGIC_64, A2X_CPU_TYPE_ARM64, 0x6 /* MH_DYLIB */);
	arm("N8 an arm64 dylib is NOT claimed",
	    a2x_exec_decide(f->imgp) == A2X_NOT_OURS);
	free(f);

	f = mk(A2X_MH_MAGIC_64, A2X_CPU_TYPE_ARM64_32, A2X_MH_EXECUTE);
	arm("N9 arm64_32 is NOT claimed",
	    a2x_exec_decide(f->imgp) == A2X_NOT_OURS);
	free(f);

	f = mk(A2X_MH_MAGIC_64, A2X_CPU_TYPE_ARM, A2X_MH_EXECUTE);
	arm("N10 32-bit arm is NOT claimed",
	    a2x_exec_decide(f->imgp) == A2X_NOT_OURS);
	free(f);

	f = mk(A2X_MH_MAGIC_64, A2X_CPU_TYPE_ARM64, A2X_MH_EXECUTE);
	IPI32(f->imgp, A2X_IP_FLAGS) |= A2X_IMGPF_INTERPRET;
	arm("N11 an image already being interpreted is NOT claimed twice",
	    a2x_exec_decide(f->imgp) == A2X_NOT_OURS);
	free(f);

	f = mk(A2X_MH_MAGIC_64, A2X_CPU_TYPE_ARM64, A2X_MH_EXECUTE);
	IPU64(f->imgp, A2X_IP_USER_FNAME) = 0;
	arm("N12 an exec with no path to hand the host is NOT claimed",
	    a2x_exec_decide(f->imgp) == A2X_NOT_OURS);
	free(f);

	/* ---------- the kill switch, measured in both directions ---------- */
	a2x_hook_enabled = 0;
	f = mk(A2X_MH_MAGIC_64, A2X_CPU_TYPE_ARM64, A2X_MH_EXECUTE);
	arm("K1 with the hook disabled the SAME image is NOT claimed",
	    a2x_exec_decide(f->imgp) == A2X_NOT_OURS);
	free(f);
	a2x_hook_enabled = 1;
	f = mk(A2X_MH_MAGIC_64, A2X_CPU_TYPE_ARM64, A2X_MH_EXECUTE);
	arm("K2 re-enabling claims it again, so K1 measured the switch and "
	    "not the image",
	    a2x_exec_decide(f->imgp) == A2X_CLAIMED);
	free(f);

	/*  Every call must land in exactly one counter. A path that returns
	 * without counting is a path nobody can see from a sysctl, and the
	 * negative arms in TEST.md are all read off these counters. */
	arm("S1 every call is accounted for in exactly one counter",
	    a2x_hook_stats.seen ==
	    a2x_hook_stats.claimed + a2x_hook_stats.not_mach +
	    a2x_hook_stats.not_arm64 + a2x_hook_stats.no_fname +
	    a2x_hook_stats.already + a2x_hook_stats.disabled);
	arm("S2 the 17 decide() calls above were all seen",
	    a2x_hook_stats.seen == 17);

	/* ---------- Mac Catalyst guests go to the Catalyst host ---------- */
	a2x_read_slice = fake_reader;
	g_reader_set = 1;
	{
		/* a plain Catalyst app, every command inside the first page */
		struct cspec in_page[] = { { 0x19, 72, 0 }, { A2X_LC_BUILD_VERSION, 24, 6 }, { 0x1b, 24, 0 } };
		/* the platform-6 command lies after one command bigger than the first page */
		struct cspec past[] = { { 0x19, 5000, 0 }, { A2X_LC_BUILD_VERSION, 24, 6 } };
		struct cspec macos_past[] = { { 0x19, 5000, 0 }, { A2X_LC_BUILD_VERSION, 24, 1 }, { 0x1b, 24, 0 } };
		/* the platform-6 command starts 4 bytes before the end of the first page's command bytes */
		struct cspec edge[] = { { 0x19, 4060, 0 }, { A2X_LC_BUILD_VERSION, 24, 6 } };
		struct cspec zip_in[] = { { A2X_LC_BUILD_VERSION, 24, 1 }, { A2X_LC_BUILD_VERSION, 24, 6 } };
		struct cspec zip_split[] = { { A2X_LC_BUILD_VERSION, 24, 1 }, { 0x19, 5000, 0 }, { A2X_LC_BUILD_VERSION, 24, 6 } };
		struct cspec macos_in[] = { { 0x19, 72, 0 }, { A2X_LC_BUILD_VERSION, 24, 1 } };
		uint64_t cat0, rd0, rf0;

		build(in_page, 3, 3, 72 + 24 + 24);
		f = mkcat();
		cat0 = a2x_hook_stats.cat; rd0 = a2x_hook_stats.cat_read;
		r = a2x_exec_decide(f->imgp);
		arm("C1 a Catalyst guest whose platform-6 command is in the first page goes to the Catalyst host with no read",
		    r == A2X_CLAIMED && chose(f, A2X_CAT_PATH) && g_reads == 0 &&
		    a2x_hook_stats.cat == cat0 + 1 && a2x_hook_stats.cat_read == rd0);
		arm("C2 the Catalyst claim zeroes the slice window and the original cputype like any other claim",
		    IPU64(f->imgp, A2X_IP_ARCH_OFFSET) == 0 && IPU64(f->imgp, A2X_IP_ARCH_SIZE) == 0 &&
		    IPI32(f->imgp, A2X_IP_ORIGCPUTYPE) == 0 && (IPI32(f->imgp, A2X_IP_FLAGS) & A2X_IMGPF_INTERPRET));
		free(f);

		build(past, 2, 2, 5000 + 24);
		f = mkcat();
		cat0 = a2x_hook_stats.cat; rd0 = a2x_hook_stats.cat_read;
		r = a2x_exec_decide(f->imgp);
		arm("C3 a Catalyst guest whose platform-6 command lies past the first page goes to the Catalyst host after a read",
		    r == A2X_CLAIMED && chose(f, A2X_CAT_PATH) && g_reads >= 1 &&
		    a2x_hook_stats.cat == cat0 + 1 && a2x_hook_stats.cat_read == rd0 + 1);
		arm("C4 the read offsets are slice-relative (no slice offset added) and inside header plus sizeofcmds",
		    g_rd_oob == 0 && g_rd_lo >= A2X_MACH_HEADER_64_SIZE &&
		    g_rd_hi <= A2X_MACH_HEADER_64_SIZE + g_sizeofcmds && g_rd_lo < 0x4000);
		arm("C5 the reader was called while ip_arch_offset was still set, so the Catalyst check runs before it is zeroed",
		    g_rd_arch_bad == 0 && g_reads >= 1 && IPU64(f->imgp, A2X_IP_ARCH_OFFSET) == 0);
		free(f);

		build(edge, 2, 2, 4060 + 24);
		f = mkcat();
		r = a2x_exec_decide(f->imgp);
		arm("C6 a build-version command cut by the page edge is read again from its own start and found",
		    r == A2X_CLAIMED && chose(f, A2X_CAT_PATH) && g_reads == 1 && g_rd_lo == A2X_MACH_HEADER_64_SIZE + 4060 &&
		    g_rd_oob == 0);
		free(f);

		/* many small commands: more than one window must be read, and the answer still comes out right */
		{
			struct cspec many[401];
			for (int i = 0; i < 400; i++) {
				many[i].cmd = 0x19; many[i].size = 56; many[i].plat = 0;
			}
			many[400].cmd = A2X_LC_BUILD_VERSION; many[400].size = 24; many[400].plat = 6;
			build(many, 401, 401, 400 * 56 + 24);
			f = mkcat();
			r = a2x_exec_decide(f->imgp);
			arm("C7 401 commands spanning many read windows still find the platform-6 command at the end",
			    r == A2X_CLAIMED && chose(f, A2X_CAT_PATH) && g_reads > 2 && g_rd_oob == 0 &&
			    g_rd_hi <= A2X_MACH_HEADER_64_SIZE + g_sizeofcmds);
			free(f);
			many[400].plat = 1;
			build(many, 401, 401, 400 * 56 + 24);
			f = mkcat();
			r = a2x_exec_decide(f->imgp);
			arm("C8 the same 401 commands with platform 1 are scanned to the end and go to the launcher",
			    r == A2X_CLAIMED && chose(f, A2X_LAUNCH_PATH) && g_reads > 2 && g_rd_oob == 0);
			free(f);
		}

		build(macos_in, 2, 2, 72 + 24);
		f = mkcat();
		cat0 = a2x_hook_stats.cat;
		r = a2x_exec_decide(f->imgp);
		arm("C9 a plain macOS guest (platform 1) in the first page still goes to the launcher, with no read",
		    r == A2X_CLAIMED && chose(f, A2X_LAUNCH_PATH) && g_reads == 0 && a2x_hook_stats.cat == cat0);
		free(f);

		build(macos_past, 3, 3, 5000 + 24 + 24);
		f = mkcat();
		cat0 = a2x_hook_stats.cat;
		r = a2x_exec_decide(f->imgp);
		arm("C10 a plain macOS guest whose commands run past the first page is read, found not Catalyst, and goes to the launcher",
		    r == A2X_CLAIMED && chose(f, A2X_LAUNCH_PATH) && g_reads >= 1 && g_rd_oob == 0 && a2x_hook_stats.cat == cat0);
		free(f);

		build(in_page, 3, 3, 72 + 24 + 24);
		f = mkcat();
		strcpy(f->strings, A2X_EXECUTABLE_KEY A2X_XPCPROXY_PATH);
		cat0 = a2x_hook_stats.cat;
		r = a2x_exec_decide(f->imgp);
		arm("C11 xpcproxy still goes to the host even when its header says platform 6, and nothing is read for it",
		    r == A2X_CLAIMED && chose(f, A2X_HOST_PATH) && g_reads == 0 && a2x_hook_stats.cat == cat0);
		free(f);
		build(past, 2, 2, 5000 + 24);
		f = mkcat();
		strcpy(f->strings, A2X_EXECUTABLE_KEY A2X_XPCPROXY_PATH);
		r = a2x_exec_decide(f->imgp);
		arm("C12 xpcproxy whose platform-6 command is past the first page is not read at all",
		    r == A2X_CLAIMED && chose(f, A2X_HOST_PATH) && g_reads == 0);
		free(f);

		build(zip_in, 2, 2, 48);
		f = mkcat();
		r = a2x_exec_decide(f->imgp);
		arm("C13 a zippered file with platform 1 then platform 6 is Catalyst",
		    r == A2X_CLAIMED && chose(f, A2X_CAT_PATH) && g_reads == 0);
		free(f);
		build(zip_split, 3, 3, 24 + 5000 + 24);
		f = mkcat();
		r = a2x_exec_decide(f->imgp);
		arm("C14 a zippered file whose platform-6 command is past the first page is Catalyst after a read",
		    r == A2X_CLAIMED && chose(f, A2X_CAT_PATH) && g_reads >= 1 && g_rd_oob == 0);
		free(f);

		/* ---- the reader fails or is missing: strictly additive, the old launcher path ---- */
		build(past, 2, 2, 5000 + 24);
		f = mkcat();
		g_rd_fail = 1;
		cat0 = a2x_hook_stats.cat; rf0 = a2x_hook_stats.cat_read_fail;
		r = a2x_exec_decide(f->imgp);
		arm("C15 a guest needing a read when the reader fails goes to the launcher, is still claimed, and the failure is counted",
		    r == A2X_CLAIMED && chose(f, A2X_LAUNCH_PATH) && g_reads == 1 &&
		    a2x_hook_stats.cat_read_fail == rf0 + 1 && a2x_hook_stats.cat == cat0);
		free(f);
		g_rd_fail = 0;
		a2x_read_slice = NULL;
		f = mkcat();
		rf0 = a2x_hook_stats.cat_read_fail;
		r = a2x_exec_decide(f->imgp);
		arm("C16 with no reader installed the same guest goes to the launcher and the miss is counted",
		    r == A2X_CLAIMED && chose(f, A2X_LAUNCH_PATH) && g_reads == 0 && a2x_hook_stats.cat_read_fail == rf0 + 1);
		free(f);
		build(in_page, 3, 3, 72 + 24 + 24);
		f = mkcat();
		r = a2x_exec_decide(f->imgp);
		arm("C17 with no reader installed a Catalyst guest whose command is in the first page is still Catalyst",
		    r == A2X_CLAIMED && chose(f, A2X_CAT_PATH));
		free(f);
		a2x_read_slice = fake_reader;

		/* ---- malformed commands: NO, and no read outside the declared region ---- */
		{
			struct cspec z[] = { { 0x19, 0, 0 }, { A2X_LC_BUILD_VERSION, 24, 6 } };
			struct cspec four[] = { { 0x19, 4, 0 }, { A2X_LC_BUILD_VERSION, 24, 6 } };
			struct cspec over[] = { { 0x19, 72, 0 }, { A2X_LC_BUILD_VERSION, 24, 6 } };
			struct cspec tiny_bv[] = { { A2X_LC_BUILD_VERSION, 8, 6 }, { A2X_LC_BUILD_VERSION, 24, 6 } };
			struct cspec zero_past[] = { { 0x19, 5000, 0 }, { 0x19, 0, 0 }, { A2X_LC_BUILD_VERSION, 24, 6 } };
			struct cspec four_past[] = { { 0x19, 5000, 0 }, { 0x19, 4, 0 }, { A2X_LC_BUILD_VERSION, 24, 6 } };
			struct cspec run_past[] = { { 0x19, 5000, 0 }, { A2X_LC_BUILD_VERSION, 200, 6 } };
			struct cspec ok[] = { { 0x19, 72, 0 }, { A2X_LC_BUILD_VERSION, 24, 6 } };

			build(z, 2, 2, 24 + 24);
			f = mkcat(); r = a2x_exec_decide(f->imgp);
			arm("M1 a command of size 0 stops the scan: not Catalyst, launcher, no read", r == A2X_CLAIMED &&
			    chose(f, A2X_LAUNCH_PATH) && g_reads == 0);
			free(f);
			build(four, 2, 2, 24 + 24);
			f = mkcat(); r = a2x_exec_decide(f->imgp);
			arm("M2 a command of size 4 stops the scan: not Catalyst, launcher, no read", r == A2X_CLAIMED &&
			    chose(f, A2X_LAUNCH_PATH) && g_reads == 0);
			free(f);
			build(over, 2, 2, 72 + 20);     /* the platform-6 command runs 4 bytes past sizeofcmds */
			f = mkcat(); r = a2x_exec_decide(f->imgp);
			arm("M3 a command running past sizeofcmds is not Catalyst, even though its bytes are in the page",
			    r == A2X_CLAIMED && chose(f, A2X_LAUNCH_PATH) && g_reads == 0);
			free(f);
			build(tiny_bv, 2, 2, 8 + 24);
			f = mkcat(); r = a2x_exec_decide(f->imgp);
			arm("M4 a build-version command too small to hold a platform stops the scan", r == A2X_CLAIMED &&
			    chose(f, A2X_LAUNCH_PATH));
			free(f);
			build(zero_past, 3, 3, 5000 + 8 + 24);
			f = mkcat(); r = a2x_exec_decide(f->imgp);
			arm("M5 a size-0 command found past the first page is not Catalyst and every read stayed inside the region",
			    r == A2X_CLAIMED && chose(f, A2X_LAUNCH_PATH) && g_reads >= 1 && g_rd_oob == 0);
			free(f);
			build(four_past, 3, 3, 5000 + 8 + 24);
			f = mkcat(); r = a2x_exec_decide(f->imgp);
			arm("M6 a size-4 command found past the first page is not Catalyst and every read stayed inside the region",
			    r == A2X_CLAIMED && chose(f, A2X_LAUNCH_PATH) && g_reads >= 1 && g_rd_oob == 0);
			free(f);
			build(run_past, 2, 2, 5000 + 100);
			f = mkcat(); r = a2x_exec_decide(f->imgp);
			arm("M7 a command that runs past sizeofcmds, found past the first page, is not Catalyst and nothing is read past it",
			    r == A2X_CLAIMED && chose(f, A2X_LAUNCH_PATH) && g_rd_oob == 0);
			free(f);

			build(ok, 2, 2, 72 + 24);
			*(uint32_t *)(void *)(g_file + 20) = A2X_CAT_MAX_CMDS_SIZE + 1;
			f = mkcat(); r = a2x_exec_decide(f->imgp);
			arm("M8 a sizeofcmds over 65536 is not Catalyst and nothing is read", r == A2X_CLAIMED &&
			    chose(f, A2X_LAUNCH_PATH) && g_reads == 0);
			free(f);
			build(ok, 2, 2, 72 + 24);
			*(uint32_t *)(void *)(g_file + 20) = 0;
			f = mkcat(); r = a2x_exec_decide(f->imgp);
			arm("M9 a sizeofcmds of 0 is not Catalyst", r == A2X_CLAIMED && chose(f, A2X_LAUNCH_PATH) && g_reads == 0);
			free(f);
			build(ok, 2, 1000, 72 + 24);    /* header promises 1000 commands, the region holds 2 */
			f = mkcat(); r = a2x_exec_decide(f->imgp);
			arm("M10 an ncmds larger than the region holds still finds the command that is there",
			    r == A2X_CLAIMED && chose(f, A2X_CAT_PATH));
			free(f);
			build(ok, 2, 1, 72 + 24);       /* only the first command is counted: the platform-6 one is out of ncmds */
			f = mkcat(); r = a2x_exec_decide(f->imgp);
			arm("M11 a command beyond ncmds is not looked at", r == A2X_CLAIMED && chose(f, A2X_LAUNCH_PATH));
			free(f);
			build(past, 2, 1000, 5000 + 24);
			f = mkcat(); r = a2x_exec_decide(f->imgp);
			arm("M12 an ncmds larger than the region holds, scanned past the first page, ends cleanly",
			    r == A2X_CLAIMED && chose(f, A2X_CAT_PATH) && g_rd_oob == 0);
			free(f);

			/* the pure scanner, on exactly-sized heap buffers (the sanitizer build makes an overread fatal) */
			arm("P1 the scanner says YES for platform 6 inside the buffer",
			    scan_exact(ok, 2, 2, 96, 96) == A2X_CAT_YES);
			arm("P2 the scanner says NO when every command was inside the buffer and none matched",
			    scan_exact(macos_in, 2, 2, 96, 96) == A2X_CAT_NO);
			arm("P3 the scanner says NEED_MORE when the buffer ends before the commands do",
			    scan_exact(ok, 2, 2, 96, 80) == A2X_CAT_NEED_MORE && scan_exact(ok, 2, 2, 96, 7) == A2X_CAT_NEED_MORE);
			arm("P4 the scanner says NEED_MORE when only part of the build-version command is in the buffer",
			    scan_exact(ok, 2, 2, 96, 72 + 11) == A2X_CAT_NEED_MORE &&
			    scan_exact(ok, 2, 2, 96, 72 + 12) == A2X_CAT_YES);
			arm("P5 the scanner says NO on size 0, size 4 and a command past total, never NEED_MORE",
			    scan_exact(z, 2, 2, 48, 48) == A2X_CAT_NO && scan_exact(four, 2, 2, 48, 48) == A2X_CAT_NO &&
			    scan_exact(over, 2, 2, 92, 92) == A2X_CAT_NO);
			arm("P6 the scanner says NO for an empty region and for a short tail with commands still owed",
			    scan_exact(ok, 2, 2, 5, 5) == A2X_CAT_NO && scan_exact(macos_in, 2, 3, 96, 96) == A2X_CAT_NO);
		}

		/* ---- extensions and odd paths keep the launcher, whatever their platform says ---- */
		{
			static const struct { const char *path; int cat; const char *what; } pt[] = {
				{ "/Applications/Foo.app/Contents/MacOS/Foo", 1, "an app executable" },
				{ "/System/Applications/Maps.app/Contents/MacOS/Maps", 1, "a system app" },
				{ "/Applications/Foo.app/Contents/PlugIns/W.appex/Contents/MacOS/W", 0, "a widget extension (.appex, PlugIns)" },
				{ "/Applications/Foo.app/Contents/Extensions/W.appex/Contents/MacOS/W", 0, "an extension under Extensions" },
				{ "/Applications/Foo.app/Contents/Foo.appex/Contents/MacOS/W", 0, "an .appex outside PlugIns" },
				{ "/Applications/Foo.app/Contents/PlugIns/Bar/Contents/.app/Contents/MacOS/W", 0, "anything under PlugIns" },
				{ "/Applications/Foo.app/Contents/XPCServices/S.xpc/Contents/MacOS/S", 0, "an XPC service" },
				{ "Foo.app/Contents/MacOS/Foo", 0, "a relative path" },
				{ "/usr/local/bin/tool", 0, "a command line tool" },
				{ "", 0, "an empty path" },
			};
			build(in_page, 3, 3, 72 + 24 + 24);
			for (unsigned i = 0; i < sizeof(pt) / sizeof(pt[0]); i++) {
				char name[160];
				f = mkcat();
				strcpy(f->strings, A2X_EXECUTABLE_KEY);
				strcat(f->strings, pt[i].path);
				r = a2x_exec_decide(f->imgp);
				snprintf(name, sizeof(name), "PA%u a platform-6 guest that is %s goes to the %s", i, pt[i].what,
				    pt[i].cat ? "Catalyst host" : "launcher");
				arm(name, r == A2X_CLAIMED && chose(f, pt[i].cat ? A2X_CAT_PATH : A2X_LAUNCH_PATH));
				free(f);
			}
			/* an extension whose commands run past the first page is not even read */
			build(past, 2, 2, 5000 + 24);
			f = mkcat();
			strcpy(f->strings, A2X_EXECUTABLE_KEY "/Applications/Foo.app/Contents/PlugIns/W.appex/Contents/MacOS/W");
			r = a2x_exec_decide(f->imgp);
			arm("PB an extension with its platform-6 command past the first page goes to the launcher with no read",
			    r == A2X_CLAIMED && chose(f, A2X_LAUNCH_PATH) && g_reads == 0);
			free(f);
		}

		/* ---- the Catalyst check does not fire where the hook does not claim ---- */
		build(in_page, 3, 3, 72 + 24 + 24);
		f = mkcat();
		*(int32_t *)(void *)(f->page + 4) = A2X_CPU_TYPE_X86_64;
		cat0 = a2x_hook_stats.cat;
		r = a2x_exec_decide(f->imgp);
		arm("C18 an x86_64 file with a platform-6 command is not claimed and not counted as Catalyst",
		    r == A2X_NOT_OURS && a2x_hook_stats.cat == cat0 && g_reads == 0);
		free(f);
		(void)macos_past; (void)zip_split; (void)edge;
	}
	arm("S3 every call is still accounted for in exactly one counter",
	    a2x_hook_stats.seen ==
	    a2x_hook_stats.claimed + a2x_hook_stats.not_mach +
	    a2x_hook_stats.not_arm64 + a2x_hook_stats.no_fname +
	    a2x_hook_stats.already + a2x_hook_stats.disabled);
	arm("S4 Catalyst claims never exceed claims, and a failed read was always a read",
	    a2x_hook_stats.cat <= a2x_hook_stats.claimed && a2x_hook_stats.cat_read_fail <= a2x_hook_stats.cat_read);
	(void)g_reader_set; (void)g_rd_cmds_after;

	/* The claim table. Every refusal arm must fire: B1 proves a match is possible at all. */
	{
		static int fileA, fileB;        /* two distinct addresses stand in for two vnodes */
		arm("B0 each claimed exec above told the kernel side once, and no refused one did",
		    (uint64_t)a2x_selftest_notes == a2x_hook_stats.claimed && a2x_selftest_notes > 0);
		arm("B1 a process the hook started may adopt the file it was started with",
		    a2x_bind_note(500, &fileA, 7) == 1 && a2x_bind_match(500, &fileA, 7, 0) == A2X_BIND_OK);
		arm("B2 a process with no claim is refused",
		    a2x_bind_match(501, &fileA, 7, 1) == A2X_BIND_NO_CLAIM);
		arm("B3 naming another file than the one started is refused",
		    a2x_bind_match(500, &fileB, 7, 1) == A2X_BIND_OTHER_FILE);
		arm("B4 the same vnode address after it was recycled for another file is refused",
		    a2x_bind_match(500, &fileA, 8, 1) == A2X_BIND_OTHER_FILE);
		arm("B5 refusals above did not use the claim up: the right file still adopts, once",
		    a2x_bind_match(500, &fileA, 7, 1) == A2X_BIND_OK);
		arm("B6 a claim adopts once: the second try has no claim",
		    a2x_bind_match(500, &fileA, 7, 1) == A2X_BIND_NO_CLAIM);
		arm("B7 a later claim in the same slot replaces the earlier one, and the earlier process is "
		    "refused rather than given the newer file",
		    a2x_bind_note(600, &fileA, 1) == 1 && a2x_bind_note(600 + A2X_BIND_SLOTS, &fileB, 2) == 1 &&
		    a2x_bind_match(600, &fileB, 2, 1) == A2X_BIND_NO_CLAIM &&
		    a2x_bind_match(600 + A2X_BIND_SLOTS, &fileB, 2, 1) == A2X_BIND_OK);
		arm("B8 pid 0, a negative pid and a null file are never noted",
		    a2x_bind_note(0, &fileA, 1) == 0 && a2x_bind_note(-5, &fileA, 1) == 0 &&
		    a2x_bind_note(700, 0, 1) == 0 && a2x_bind_match(0, 0, 0, 0) == A2X_BIND_NO_CLAIM);
		arm("B9 a second exec by the same process replaces its own claim (the service a launcher execs)",
		    a2x_bind_note(800, &fileA, 3) == 1 && a2x_bind_note(800, &fileB, 4) == 1 &&
		    a2x_bind_match(800, &fileA, 3, 1) == A2X_BIND_OTHER_FILE &&
		    a2x_bind_match(800, &fileB, 4, 1) == A2X_BIND_OK);
	}

	printf("\n%d arms, %d failed\n", arms, fails);
	printf("seen=%llu claimed=%llu not_mach=%llu not_arm64=%llu "
	    "no_fname=%llu already=%llu disabled=%llu cat=%llu cat_read=%llu cat_read_fail=%llu\n",
	    a2x_hook_stats.seen, a2x_hook_stats.claimed,
	    a2x_hook_stats.not_mach, a2x_hook_stats.not_arm64,
	    a2x_hook_stats.no_fname, a2x_hook_stats.already,
	    a2x_hook_stats.disabled, a2x_hook_stats.cat, a2x_hook_stats.cat_read, a2x_hook_stats.cat_read_fail);
	return fails ? 1 : 0;
}
#endif /* A2X_SELFTEST */
