/*
 * auxkcload — load the Auxiliary Kernel Collection on x86_64 Macs.
 *
 * WHY THIS EXISTS
 *   On x86_64 the kernel maps the Pageable (System) KC and the Auxiliary KC
 *   from files, at the request of the IOKit daemon, in ONE "loadfilesetkc"
 *   request (xnu libkern/c++/OSKext.cpp, OSKext::loadFileSetKexts):
 *
 *     - allow_fileset_load = !daemon_ready, and daemon_ready is a function
 *       static set to true at the END of the first call, whatever happened.
 *       A second request can never map a KC again this boot: the kernel logs
 *       "KextLog: Ignoring AuxKC load from <path>" and answers
 *       kOSKextReturnUnsupported.  So the aux KC path MUST ride in the first
 *       request of the boot, next to PageableKCName.
 *     - The Aux KC may only be mapped after the Pageable KC
 *       (loadKCFileSet: "Trying to load the Aux KC without loading the
 *       Pageable KC"), which is why both names go in the same request.
 *     - The caller must hold host_priv (root) and the
 *       com.apple.private.security.kext-collection-management entitlement
 *       (OSKext::handleRequest, "Access Failure - client not entitled to
 *       manage file sets").
 *     - The kernel checks the Aux KC's prelink-info _BootKCID against the
 *       booted KC and _PageableKCID against the Pageable KC it just mapped
 *       (validateKCFileSetUUID), and with SIP on requires SF_RESTRICTED on
 *       the file.
 *
 *   An IOKit daemon that does not put AuxKCName in its first request leaves
 *   the Aux KC unloaded for the whole boot.  This tool makes that first
 *   request, Intel-style, before the daemon does, after proving every
 *   precondition the kernel will check.  It never builds, rewrites, or
 *   deletes a collection: every file is opened O_RDONLY.
 *
 *   If the daemon has already checked in (DaemonReady answers success, or
 *   kern.systemfilesetuuid exists) the one-shot is spent; we refuse loudly
 *   and change nothing.  The daemon then sees DaemonReady == active and takes
 *   its own "already active" path, delivering only codeless personalities,
 *   the same path it takes after any relaunch.
 *
 * Usage:
 *   auxkcload                 verify, then load (needs root + entitlement)
 *   auxkcload --check         verify only, send nothing that changes state
 *   auxkcload --skip <file>   bundle IDs (one per line, # comments) NOT to
 *                             start after the collection is mapped
 *
 *   kmutil stamps OSBundleRequireExplicitLoad=true on every extension it
 *   puts in an Aux KC, and the kernel omits the personalities of those
 *   (OSKext.cpp, "requires an explicit kextload; omitting its personalities"),
 *   so mapping the collection alone starts nothing.  An Intel IOKit daemon
 *   follows the map with one LoadFromKC per approved extension; this tool
 *   does the same for every extension in the collection minus the skip list.
 *   auxkcload --selftest [dir-with-real-KCs]
 */

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/kext/KextManager.h>
#include <errno.h>
#include <fcntl.h>
#include <mach-o/loader.h>
#include <mach/mach.h>
#include <mach/host_priv.h>
#include <os/log.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <time.h>
#include <unistd.h>
#include <uuid/uuid.h>

/* libsystem_kernel exports this; it is not in the public SDK headers. */
extern int csr_check(uint32_t mask);
#define CSR_ALLOW_UNRESTRICTED_FS (1u << 1)

#ifndef MH_FILESET
#define MH_FILESET 0xc
#endif
#ifndef SF_RESTRICTED
#define SF_RESTRICTED 0x00080000
#endif

/* Values from xnu libkern/libkern/OSKextLib.h — libkern_kext_err(code). */
#define KEXT_ERR(c)                    ((kern_return_t)(0xDC008000u | (c)))
#define kOSKextReturnNotPrivileged     KEXT_ERR(0x04)
#define kOSKextReturnInvalidArgument   KEXT_ERR(0x05)
#define kOSKextReturnUnsupported       KEXT_ERR(0x09)
#define kOSKextReturnDisabled          KEXT_ERR(0x0a)
#define kOSKextReturnKCLoadFailure     KEXT_ERR(0x1c)
#define kOSKextReturnKCLoadFailureSys  KEXT_ERR(0x1d)
#define kOSKextReturnKCLoadFailureAux  KEXT_ERR(0x1e)
#define kIOReturnNotReadyValue         ((kern_return_t)0xe00002d8)

/* Keys from xnu libkern/libkern/kext_request_keys.h and prelink.h. */
#define kPredicateKey     "Kext Request Predicate"
#define kArgumentsKey     "Kext Request Arguments"
#define kPredLoadFileSet  "loadfilesetkc"
#define kPredDaemonReady  "DaemonReady"
#define kArgPageableKC    "PageableKCName"
#define kArgAuxKC         "AuxKCName"
#define kPredLoadFromKC   "LoadFromKC"
#define kArgBundleID      "CFBundleIdentifier"
#define kEntitlement      "com.apple.private.security.kext-collection-management"

#define DEFAULT_AUX_KC    "/Library/KernelCollections/AuxiliaryKernelExtensions.kc"
#define DEFAULT_SYS_KC    "/System/Library/KernelCollections/SystemKernelExtensions.kc"

/* Exit codes: each refusal class has its own so launchd's last-exit-status
 * alone says what happened. */
enum {
	EXIT_LOADED = 0,     /* loaded now, or the same aux KC already loaded */
	EXIT_ENV = 6,        /* not a native x86_64 kernel / not root */
	EXIT_VERIFY = 2,     /* a file precondition the kernel would reject */
	EXIT_TOO_LATE = 3,   /* the boot's one fileset load is already spent */
	EXIT_NOT_PRIV = 4,   /* kernel refused us: entitlement / root */
	EXIT_KERNEL = 5,     /* kernel attempted and failed, or lied */
};

/* Bounds: a KC header is a few KB; prelink info a few MB on the System KC.
 * Anything far past that is a corrupt or hostile file, not a KC. */
#define MAX_CMDS_BYTES   (8u << 20)
#define MAX_INFO_BYTES   (64u << 20)
#define MAX_BUNDLES      64

/* ------------------------------------------------------------------ log */

static os_log_t g_log;
static bool g_quiet;   /* selftest silences per-arm chatter */

/*
 * Step stamps. Measured on a desktop PC: the process was started early
 * (pid 418) but its first line came at boot +130 s, so something before
 * verification blocked for over a minute. Each stamp gives seconds since
 * kern.boottime and since the previous stamp, written with write(2) only:
 * no localtime (tz / notifyd), no os_log, no stdio buffering, so the stamp
 * itself cannot be what blocks and a hang leaves the last step on disk.
 */
static double g_boot_s = -1, g_prev_s = -1;

static double
now_s(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_REALTIME, &ts);
	return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void
stamp(const char *what, const char *detail)
{
	if (g_quiet) {
		return;
	}
	if (g_boot_s < 0) {
		struct timeval bt = {0, 0};
		size_t l = sizeof(bt);
		g_boot_s = (sysctlbyname("kern.boottime", &bt, &l, NULL, 0) == 0) ? (double)bt.tv_sec + bt.tv_usec / 1e6 : 0;
	}
	double t = now_s();
	char line[512];
	int n = snprintf(line, sizeof(line), "auxkcload[%d]: step boot+%.3f s (+%.3f) %s%s%s\n", getpid(),
	    g_boot_s > 0 ? t - g_boot_s : -1.0, g_prev_s > 0 ? t - g_prev_s : 0.0, what,
	    detail ? " " : "", detail ? detail : "");
	g_prev_s = t;
	if (n > 0) {
		(void)write(2, line, (size_t)(n < (int)sizeof(line) ? n : (int)sizeof(line) - 1));
	}
}

/* Before main: after dyld has bound every library and run their initializers.
 * With the process start time read in main, this splits exec -> main. */
__attribute__((constructor)) static void
stamp_ctor(void)
{
	stamp("initializers done (dyld + CoreFoundation + IOKit loaded)", NULL);
}

static void say(bool err, const char *fmt, ...) __printflike(2, 3);
static void
say(bool err, const char *fmt, ...)
{
	char buf[1024];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	if (g_quiet) {
		return;
	}
	/* stderr goes to a file via launchd StandardErrorPath: the unified log
	 * reader may not run on a freshly brought-up system, a flat file does. */
	time_t t = time(NULL);
	struct tm tm;
	localtime_r(&t, &tm);
	char ts[32];
	strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", &tm);
	fprintf(stderr, "%s auxkcload[%d]: %s%s\n", ts, getpid(), err ? "error: " : "", buf);
	if (!g_log) {
		g_log = os_log_create("com.apple.kernelmanagement", "auxkcload");
	}
	if (err) {
		os_log_error(g_log, "%{public}s", buf);
	} else {
		os_log(g_log, "%{public}s", buf);
	}
}

/* ------------------------------------------------------------ KC reading */

typedef struct {
	uuid_t lc_uuid;          bool has_lc_uuid;
	uuid_t boot_kcid;        bool has_boot_kcid;
	uuid_t pageable_kcid;    bool has_pageable_kcid;
	uuid_t prelink_kcid;     bool has_prelink_kcid;
	uint32_t st_flags;
	int nbundles;
	char bundles[MAX_BUNDLES][128];
} kc_info_t;

static bool
cfdata_uuid(CFDictionaryRef d, const char *key, uuid_t out)
{
	CFStringRef k = CFStringCreateWithCString(NULL, key, kCFStringEncodingUTF8);
	CFTypeRef v = CFDictionaryGetValue(d, k);
	CFRelease(k);
	if (!v || CFGetTypeID(v) != CFDataGetTypeID() || CFDataGetLength(v) != sizeof(uuid_t)) {
		return false;
	}
	memcpy(out, CFDataGetBytePtr(v), sizeof(uuid_t));
	return true;
}

/*
 * Read a fileset KC header-only (want_info=false) or with its
 * __PRELINK_INFO,__info plist.  Every offset is checked against the file
 * size before use; a malformed file is an error, never a crash.
 */
static bool
kc_read(const char *path, bool want_info, kc_info_t *kc, char *why, size_t whylen)
{
	memset(kc, 0, sizeof(*kc));
	bool ok = false;
	uint8_t *cmds = NULL, *info = NULL;
	stamp("open", path);
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	stamp("opened", path);
	if (fd < 0) {
		snprintf(why, whylen, "%s: %s", path, strerror(errno));
		return false;
	}
	struct stat st;
	if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
		snprintf(why, whylen, "%s: not a regular file", path);
		goto out;
	}
	kc->st_flags = st.st_flags;
	struct mach_header_64 mh;
	if (pread(fd, &mh, sizeof(mh), 0) != (ssize_t)sizeof(mh)) {
		snprintf(why, whylen, "%s: short read of Mach-O header", path);
		goto out;
	}
	if (mh.magic != MH_MAGIC_64 || mh.cputype != CPU_TYPE_X86_64) {
		snprintf(why, whylen, "%s: not an x86_64 Mach-O (magic 0x%x cpu 0x%x)", path, mh.magic, mh.cputype);
		goto out;
	}
	if (mh.filetype != MH_FILESET) {
		snprintf(why, whylen, "%s: filetype %u is not MH_FILESET", path, mh.filetype);
		goto out;
	}
	if (mh.sizeofcmds == 0 || mh.sizeofcmds > MAX_CMDS_BYTES ||
	    (off_t)sizeof(mh) + mh.sizeofcmds > st.st_size) {
		snprintf(why, whylen, "%s: load commands (%u bytes) out of range", path, mh.sizeofcmds);
		goto out;
	}
	cmds = malloc(mh.sizeofcmds);
	if (!cmds || pread(fd, cmds, mh.sizeofcmds, sizeof(mh)) != (ssize_t)mh.sizeofcmds) {
		snprintf(why, whylen, "%s: cannot read load commands", path);
		goto out;
	}
	uint64_t info_off = 0, info_size = 0;
	bool has_info = false;
	uint32_t pos = 0;
	for (uint32_t i = 0; i < mh.ncmds; i++) {
		if (pos + sizeof(struct load_command) > mh.sizeofcmds) {
			snprintf(why, whylen, "%s: load command %u runs past sizeofcmds", path, i);
			goto out;
		}
		struct load_command *lc = (struct load_command *)(cmds + pos);
		if (lc->cmdsize < sizeof(*lc) || pos + lc->cmdsize > mh.sizeofcmds) {
			snprintf(why, whylen, "%s: load command %u has bad size %u", path, i, lc->cmdsize);
			goto out;
		}
		if (lc->cmd == LC_UUID && lc->cmdsize >= sizeof(struct uuid_command)) {
			memcpy(kc->lc_uuid, ((struct uuid_command *)lc)->uuid, sizeof(uuid_t));
			kc->has_lc_uuid = true;
		} else if (lc->cmd == LC_SEGMENT_64 && lc->cmdsize >= sizeof(struct segment_command_64)) {
			struct segment_command_64 *sg = (struct segment_command_64 *)lc;
			if (strncmp(sg->segname, "__PRELINK_INFO", 16) == 0) {
				uint64_t need = sizeof(*sg) + (uint64_t)sg->nsects * sizeof(struct section_64);
				if (need > lc->cmdsize) {
					snprintf(why, whylen, "%s: __PRELINK_INFO section table overruns its command", path);
					goto out;
				}
				struct section_64 *sc = (struct section_64 *)(sg + 1);
				for (uint32_t s = 0; s < sg->nsects; s++) {
					if (strncmp(sc[s].sectname, "__info", 16) == 0) {
						info_off = sc[s].offset;
						info_size = sc[s].size;
						has_info = true;
					}
				}
			}
		}
		pos += lc->cmdsize;
	}
	if (!kc->has_lc_uuid) {
		snprintf(why, whylen, "%s: no LC_UUID", path);
		goto out;
	}
	if (!want_info) {
		ok = true;
		goto out;
	}
	if (!has_info) {
		snprintf(why, whylen, "%s: no __PRELINK_INFO,__info section", path);
		goto out;
	}
	if (info_size == 0 || info_size > MAX_INFO_BYTES || info_off + info_size > (uint64_t)st.st_size) {
		snprintf(why, whylen, "%s: __PRELINK_INFO,__info (off %llu size %llu) outside the file (%lld bytes)",
		    path, info_off, info_size, (long long)st.st_size);
		goto out;
	}
	stamp("load commands read", path);
	info = malloc(info_size);
	if (!info || pread(fd, info, info_size, (off_t)info_off) != (ssize_t)info_size) {
		snprintf(why, whylen, "%s: cannot read prelink info", path);
		goto out;
	}
	/* The section is zero-padded to a page; the plist ends at the first NUL. */
	size_t plen = strnlen((const char *)info, info_size);
	CFDataRef data = CFDataCreateWithBytesNoCopy(NULL, info, (CFIndex)plen, kCFAllocatorNull);
	stamp("prelink info read, parsing plist", path);
	CFPropertyListRef pl = CFPropertyListCreateWithData(NULL, data, kCFPropertyListImmutable, NULL, NULL);
	stamp("plist parsed", path);
	CFRelease(data);
	if (!pl || CFGetTypeID(pl) != CFDictionaryGetTypeID()) {
		snprintf(why, whylen, "%s: prelink info is not a plist dictionary", path);
		if (pl) {
			CFRelease(pl);
		}
		goto out;
	}
	kc->has_boot_kcid = cfdata_uuid(pl, "_BootKCID", kc->boot_kcid);
	kc->has_pageable_kcid = cfdata_uuid(pl, "_PageableKCID", kc->pageable_kcid);
	kc->has_prelink_kcid = cfdata_uuid(pl, "_PrelinkKCID", kc->prelink_kcid);
	CFArrayRef arr = CFDictionaryGetValue(pl, CFSTR("_PrelinkInfoDictionary"));
	if (arr && CFGetTypeID(arr) == CFArrayGetTypeID()) {
		for (CFIndex i = 0; i < CFArrayGetCount(arr) && kc->nbundles < MAX_BUNDLES; i++) {
			CFDictionaryRef b = CFArrayGetValueAtIndex(arr, i);
			if (!b || CFGetTypeID(b) != CFDictionaryGetTypeID()) {
				continue;
			}
			CFStringRef id = CFDictionaryGetValue(b, CFSTR("CFBundleIdentifier"));
			if (id && CFGetTypeID(id) == CFStringGetTypeID() &&
			    CFStringGetCString(id, kc->bundles[kc->nbundles], sizeof(kc->bundles[0]), kCFStringEncodingUTF8)) {
				kc->nbundles++;
			}
		}
	}
	CFRelease(pl);
	ok = true;
out:
	free(cmds);
	free(info);
	close(fd);
	return ok;
}

/* ------------------------------------------------- environment (injectable) */

typedef struct env {
	/* 0 and fills buf, or an errno (ENOENT = the kernel has no value yet). */
	int (*sysctl_str)(struct env *, const char *name, char *buf, size_t len);
	int (*sysctl_int)(struct env *, const char *name, int64_t *out);
	bool (*sip_requires_restricted)(struct env *);
	bool (*is_root)(struct env *);
	/* Sends an XML request; returns the mach status, fills the OSReturn. */
	kern_return_t (*request)(struct env *, const char *xml, size_t len, kern_return_t *op);
	int (*count_loaded)(struct env *, kc_info_t *aux);
	void (*sleep_s)(struct env *, unsigned);
	void *ctx;
} env_t;

static int
real_sysctl_str(env_t *e, const char *name, char *buf, size_t len)
{
	(void)e;
	size_t l = len;
	if (sysctlbyname(name, buf, &l, NULL, 0) != 0) {
		return errno;
	}
	buf[len - 1] = 0;
	return 0;
}

static int
real_sysctl_int(env_t *e, const char *name, int64_t *out)
{
	(void)e;
	int64_t v = 0;
	size_t l = sizeof(v);
	if (sysctlbyname(name, &v, &l, NULL, 0) != 0) {
		return errno;
	}
	*out = (l == sizeof(int32_t)) ? (int64_t)(int32_t)v : v;
	return 0;
}

static bool
real_sip(env_t *e)
{
	(void)e;
	/* Mirrors loadKCFileSet: SF_RESTRICTED is required unless
	 * CSR_ALLOW_UNRESTRICTED_FS is set (csr_check returns 0 when allowed). */
	return csr_check(CSR_ALLOW_UNRESTRICTED_FS) != 0;
}

static bool
real_is_root(env_t *e)
{
	(void)e;
	return geteuid() == 0;
}

static kern_return_t
real_request(env_t *e, const char *xml, size_t len, kern_return_t *op)
{
	(void)e;
	mach_port_t hp = MACH_PORT_NULL;
	kern_return_t kr = host_get_host_priv_port(mach_host_self(), &hp);
	if (kr != KERN_SUCCESS) {
		return kr;
	}
	vm_offset_t resp = 0, logd = 0;
	mach_msg_type_number_t rlen = 0, llen = 0;
	*op = KERN_FAILURE;
	kr = kext_request(hp, 0, (vm_offset_t)xml, (mach_msg_type_number_t)len,
	    &resp, &rlen, &logd, &llen, op);
	if (resp) {
		vm_deallocate(mach_task_self(), resp, rlen);
	}
	if (logd) {
		vm_deallocate(mach_task_self(), logd, llen);
	}
	mach_port_deallocate(mach_task_self(), hp);
	return kr;
}

static int
real_count_loaded(env_t *e, kc_info_t *aux)
{
	(void)e;
	CFMutableArrayRef ids = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
	for (int i = 0; i < aux->nbundles; i++) {
		CFStringRef s = CFStringCreateWithCString(NULL, aux->bundles[i], kCFStringEncodingUTF8);
		CFArrayAppendValue(ids, s);
		CFRelease(s);
	}
	CFDictionaryRef d = KextManagerCopyLoadedKextInfo(ids, NULL);
	CFRelease(ids);
	int n = 0;
	if (d) {
		for (int i = 0; i < aux->nbundles; i++) {
			CFStringRef s = CFStringCreateWithCString(NULL, aux->bundles[i], kCFStringEncodingUTF8);
			bool loaded = CFDictionaryContainsKey(d, s);
			CFRelease(s);
			say(false, "  %s %s", loaded ? "loaded    " : "not loaded", aux->bundles[i]);
			n += loaded;
		}
		CFRelease(d);
	}
	return n;
}

static void
real_sleep(env_t *e, unsigned s)
{
	(void)e;
	sleep(s);
}

static env_t g_real_env = {
	real_sysctl_str, real_sysctl_int, real_sip, real_is_root,
	real_request, real_count_loaded, real_sleep, NULL,
};

/* ------------------------------------------------------- requests */

/* Builds the XML the kernel parses with OSUnserializeXML.  The kernel
 * rejects a buffer whose last byte is not NUL (handleRequest, BadData), so
 * the returned length INCLUDES the terminator. */
static char *
build_request(const char *predicate, const char *pageable, const char *aux, size_t *len)
{
	CFMutableDictionaryRef req = CFDictionaryCreateMutable(NULL, 0,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	CFStringRef p = CFStringCreateWithCString(NULL, predicate, kCFStringEncodingUTF8);
	CFDictionarySetValue(req, CFSTR(kPredicateKey), p);
	CFRelease(p);
	if (pageable || aux) {
		CFMutableDictionaryRef args = CFDictionaryCreateMutable(NULL, 0,
		    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
		if (pageable) {
			CFStringRef s = CFStringCreateWithCString(NULL, pageable, kCFStringEncodingUTF8);
			CFDictionarySetValue(args, CFSTR(kArgPageableKC), s);
			CFRelease(s);
		}
		if (aux) {
			CFStringRef s = CFStringCreateWithCString(NULL, aux, kCFStringEncodingUTF8);
			CFDictionarySetValue(args, CFSTR(kArgAuxKC), s);
			CFRelease(s);
		}
		CFDictionarySetValue(req, CFSTR(kArgumentsKey), args);
		CFRelease(args);
	}
	CFDataRef d = CFPropertyListCreateData(NULL, req, kCFPropertyListXMLFormat_v1_0, 0, NULL);
	CFRelease(req);
	if (!d) {
		return NULL;
	}
	size_t n = (size_t)CFDataGetLength(d);
	char *buf = malloc(n + 1);
	if (buf) {
		memcpy(buf, CFDataGetBytePtr(d), n);
		buf[n] = 0;
		*len = n + 1;
	}
	CFRelease(d);
	return buf;
}

static const char *
osreturn_name(kern_return_t r)
{
	switch (r) {
	case KERN_SUCCESS:                   return "success";
	case kOSKextReturnNotPrivileged:     return "kOSKextReturnNotPrivileged";
	case kOSKextReturnInvalidArgument:   return "kOSKextReturnInvalidArgument";
	case kOSKextReturnUnsupported:       return "kOSKextReturnUnsupported";
	case kOSKextReturnDisabled:          return "kOSKextReturnDisabled";
	case kIOReturnNotReadyValue:         return "kIOReturnNotReady";
	default:                             break;
	}
	/* loadFileSetKexts returns KCLoadFailure OR'd with the per-KC codes,
	 * which only share the 0xDC008000 prefix: decode by the low bits. */
	if (((uint32_t)r & 0xFFFFC000u) == 0xDC008000u && ((uint32_t)r & 0x1c) == 0x1c) {
		bool sys = ((uint32_t)r & 0x1f) == 0x1d || ((uint32_t)r & 0x1f) == 0x1f;
		bool aux = ((uint32_t)r & 0x1f) == 0x1e || ((uint32_t)r & 0x1f) == 0x1f;
		if (sys && aux) {
			return "kOSKextReturnKCLoadFailure (System KC and Aux KC)";
		}
		if (sys) {
			return "kOSKextReturnKCLoadFailure (System KC)";
		}
		if (aux) {
			return "kOSKextReturnKCLoadFailure (Aux KC)";
		}
		return "kOSKextReturnKCLoadFailure";
	}
	return "unrecognized";
}

/* ------------------------------------------------------- the policy */

typedef struct {
	const char *aux_path;
	const char *sys_path;
	unsigned wait_file_s;    /* bounded wait for the aux KC to appear */
	unsigned wait_match_s;   /* bounded wait for its kexts to load */
	bool check_only;
	const char *skip_path;   /* NULL = start every extension in the collection */
} cfg_t;

typedef struct {
	int exit_code;
	char why[512];
	int requests_sent;           /* every kext_request, any predicate */
	int loadfileset_sent;        /* the consequential one */
	int loadfromkc_sent, loadfromkc_failed, skipped;
} result_t;

static int
refuse(result_t *r, int code, const char *fmt, ...) __printflike(3, 4);
static int
refuse(result_t *r, int code, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(r->why, sizeof(r->why), fmt, ap);
	va_end(ap);
	r->exit_code = code;
	say(code != EXIT_LOADED, "%s", r->why);
	return code;
}

static bool
sysctl_uuid(env_t *e, const char *name, uuid_t out, int *err)
{
	char s[64] = {0};
	*err = e->sysctl_str(e, name, s, sizeof(s));
	if (*err) {
		return false;
	}
	if (uuid_parse(s, out) != 0) {
		*err = EINVAL;
		return false;
	}
	return true;
}

/* The skip list is a plain text file the installer owns.  A missing file
 * means "skip nothing"; an unreadable or oversized one is an error, because
 * silently starting an extension someone held back is the worse failure. */
#define MAX_SKIP 64
static int
read_skip(const char *path, char ids[MAX_SKIP][128], int *n, char *why, size_t whylen)
{
	*n = 0;
	if (!path) {
		return 0;
	}
	FILE *f = fopen(path, "r");
	if (!f) {
		if (errno == ENOENT) {
			return 0;
		}
		snprintf(why, whylen, "skip list %s: %s", path, strerror(errno));
		return -1;
	}
	char line[512];
	int rc = 0;
	while (fgets(line, sizeof(line), f)) {
		char *p = line, *h = strchr(line, '#');
		if (h) {
			*h = 0;
		}
		while (*p == ' ' || *p == '\t') {
			p++;
		}
		size_t l = strlen(p);
		while (l && (p[l - 1] == '\n' || p[l - 1] == '\r' || p[l - 1] == ' ' || p[l - 1] == '\t')) {
			p[--l] = 0;
		}
		if (!l) {
			continue;
		}
		if (*n >= MAX_SKIP || l >= 128) {
			snprintf(why, whylen, "skip list %s: more than %d entries or an entry over 127 bytes", path, MAX_SKIP);
			rc = -1;
			break;
		}
		strlcpy(ids[(*n)++], p, 128);
	}
	fclose(f);
	return rc;
}

static char *
build_loadfromkc(const char *bundle_id, size_t *len)
{
	CFMutableDictionaryRef req = CFDictionaryCreateMutable(NULL, 0,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	CFMutableDictionaryRef args = CFDictionaryCreateMutable(NULL, 0,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	CFStringRef id = CFStringCreateWithCString(NULL, bundle_id, kCFStringEncodingUTF8);
	CFDictionarySetValue(req, CFSTR(kPredicateKey), CFSTR(kPredLoadFromKC));
	CFDictionarySetValue(args, CFSTR(kArgBundleID), id);
	CFDictionarySetValue(req, CFSTR(kArgumentsKey), args);
	CFRelease(id);
	CFRelease(args);
	CFDataRef d = CFPropertyListCreateData(NULL, req, kCFPropertyListXMLFormat_v1_0, 0, NULL);
	CFRelease(req);
	if (!d) {
		return NULL;
	}
	size_t n = (size_t)CFDataGetLength(d);
	char *buf = malloc(n + 1);
	if (buf) {
		memcpy(buf, CFDataGetBytePtr(d), n);
		buf[n] = 0;
		*len = n + 1;
	}
	CFRelease(d);
	return buf;
}

/* One LoadFromKC per extension not on the skip list.  Every one is tried
 * even if an earlier one fails, so one bad extension cannot hold the rest
 * back; the failures are named. Returns the number that failed. */
static int
start_aux_extensions(const cfg_t *c, env_t *e, kc_info_t *aux, result_t *r, char *failed, size_t flen)
{
	char skip[MAX_SKIP][128];
	int nskip = 0;
	char why[300];
	failed[0] = 0;
	if (read_skip(c->skip_path, skip, &nskip, why, sizeof(why)) != 0) {
		strlcpy(failed, why, flen);
		r->loadfromkc_failed = aux->nbundles;
		return aux->nbundles;
	}
	for (int i = 0; i < aux->nbundles; i++) {
		bool held = false;
		for (int k = 0; k < nskip; k++) {
			if (!strcmp(skip[k], aux->bundles[i])) {
				held = true;
			}
		}
		if (held) {
			r->skipped++;
			say(false, "  held back by the skip list: %s", aux->bundles[i]);
			continue;
		}
		size_t len = 0;
		char *xml = build_loadfromkc(aux->bundles[i], &len);
		kern_return_t op = KERN_FAILURE;
		kern_return_t kr = xml ? e->request(e, xml, len, &op) : KERN_RESOURCE_SHORTAGE;
		free(xml);
		r->requests_sent++;
		r->loadfromkc_sent++;
		if (kr != KERN_SUCCESS || op != KERN_SUCCESS) {
			r->loadfromkc_failed++;
			char one[200];
			snprintf(one, sizeof(one), "%s%s (mach 0x%x, 0x%x %s)", failed[0] ? ", " : "", aux->bundles[i], kr, op, osreturn_name(op));
			strlcat(failed, one, flen);
			say(true, "  LoadFromKC %s: mach 0x%x op 0x%x (%s)", aux->bundles[i], kr, op, osreturn_name(op));
		} else {
			say(false, "  LoadFromKC %s: started", aux->bundles[i]);
		}
	}
	return r->loadfromkc_failed;
}

static int
run(const cfg_t *c, env_t *e, result_t *r)
{
	memset(r, 0, sizeof(*r));
	char why[400];
	uuid_string_t a, b;

	stamp("run: environment checks", NULL);
	/* 1. Only a native x86_64 kernel maps file-backed KCs (loadFileSetKexts
	 *    forces allow_fileset_load=false elsewhere).  A translated process
	 *    would see a fake cputype, so check that too. */
	int64_t cputype = 0, translated = 0;
	if (e->sysctl_int(e, "hw.cputype", &cputype) != 0 || cputype != CPU_TYPE_X86) {
		return refuse(r, EXIT_ENV, "not an x86 kernel (hw.cputype %lld): file-backed collections are x86_64 only", cputype);
	}
	if (e->sysctl_int(e, "sysctl.proc_translated", &translated) == 0 && translated) {
		return refuse(r, EXIT_ENV, "running translated: refusing (the kernel here is not x86_64)");
	}
	if (!c->check_only && !e->is_root(e)) {
		return refuse(r, EXIT_ENV, "must run as root (kext_request needs host_priv)");
	}

	stamp("run: waiting for the aux KC file", c->aux_path);
	/* 2. Wait (bounded) for the aux KC: it lives on the Data volume. */
	struct stat st;
	unsigned waited = 0;
	while (stat(c->aux_path, &st) != 0 && waited < c->wait_file_s) {
		e->sleep_s(e, 1);
		waited++;
	}
	kc_info_t aux, sys;
	if (!kc_read(c->aux_path, true, &aux, why, sizeof(why))) {
		return refuse(r, EXIT_VERIFY, "aux KC unusable after %us: %s", waited, why);
	}
	if (!kc_read(c->sys_path, true, &sys, why, sizeof(why))) {
		return refuse(r, EXIT_VERIFY, "system KC unusable: %s", why);
	}
	if (!aux.has_boot_kcid || !aux.has_pageable_kcid || !aux.has_prelink_kcid) {
		return refuse(r, EXIT_VERIFY, "aux KC prelink info lacks _BootKCID/_PageableKCID/_PrelinkKCID");
	}
	if (!sys.has_boot_kcid) {
		return refuse(r, EXIT_VERIFY, "system KC prelink info lacks _BootKCID");
	}

	stamp("run: reading the booted KC UUID", NULL);
	/* 3. Linkage: what validateKCFileSetUUID will check, checked first so a
	 *    mismatch never spends the boot's one fileset request. */
	uuid_t boot;
	int err = 0;
	if (!sysctl_uuid(e, "kern.kernelcacheuuid", boot, &err) &&
	    !sysctl_uuid(e, "kern.filesetuuid", boot, &err)) {
		return refuse(r, EXIT_VERIFY, "cannot read the booted KC UUID (kern.kernelcacheuuid / kern.filesetuuid: %s)", strerror(err));
	}
	if (uuid_compare(aux.boot_kcid, boot) != 0) {
		uuid_unparse_upper(aux.boot_kcid, a);
		uuid_unparse_upper(boot, b);
		return refuse(r, EXIT_VERIFY, "aux KC _BootKCID %s != booted KC %s: it was linked against another boot KC", a, b);
	}
	if (uuid_compare(sys.boot_kcid, boot) != 0) {
		uuid_unparse_upper(sys.boot_kcid, a);
		uuid_unparse_upper(boot, b);
		return refuse(r, EXIT_VERIFY, "system KC _BootKCID %s != booted KC %s", a, b);
	}
	if (uuid_compare(aux.pageable_kcid, sys.lc_uuid) != 0) {
		uuid_unparse_upper(aux.pageable_kcid, a);
		uuid_unparse_upper(sys.lc_uuid, b);
		return refuse(r, EXIT_VERIFY, "aux KC _PageableKCID %s != %s UUID %s: it was linked against another system KC", a, c->sys_path, b);
	}
	stamp("run: csr_check", NULL);
	if (e->sip_requires_restricted(e)) {
		if (!(aux.st_flags & SF_RESTRICTED)) {
			return refuse(r, EXIT_VERIFY, "SIP is enforcing and %s is not SF_RESTRICTED: the kernel would refuse to map it", c->aux_path);
		}
		if (!(sys.st_flags & SF_RESTRICTED)) {
			return refuse(r, EXIT_VERIFY, "SIP is enforcing and %s is not SF_RESTRICTED", c->sys_path);
		}
	}
	uuid_unparse_upper(aux.prelink_kcid, a);
	stamp("run: verified, writing the first log line (localtime + os_log)", NULL);
	say(false, "aux KC %s verified: links to booted KC and %s; %d extension(s)", a, c->sys_path, aux.nbundles);
	stamp("run: first log line written", NULL);

	/* 4. Kernel state: already loaded? already too late? */
	uuid_t loaded;
	if (sysctl_uuid(e, "kern.auxiliaryfilesetuuid", loaded, &err)) {
		if (uuid_compare(loaded, aux.prelink_kcid) == 0) {
			return refuse(r, EXIT_LOADED, "aux KC %s is already loaded", a);
		}
		uuid_unparse_upper(loaded, b);
		return refuse(r, EXIT_VERIFY, "a different aux KC (%s) is loaded; this one is %s", b, a);
	}
	uuid_t pk;
	if (sysctl_uuid(e, "kern.systemfilesetuuid", pk, &err)) {
		return refuse(r, EXIT_TOO_LATE, "the system KC is already mapped, so this boot's one fileset load is spent; "
		    "the aux KC can load only on the next boot, before the IOKit daemon checks in");
	}
	if (c->check_only) {
		return refuse(r, EXIT_LOADED, "check only: all preconditions hold, nothing sent");
	}

	/* 5. DaemonReady never changes state; it tells us whether the daemon
	 *    already checked in (success) or not (kIOReturnNotReady). */
	size_t len = 0;
	stamp("run: kext_request DaemonReady", NULL);
	char *xml = build_request(kPredDaemonReady, NULL, NULL, &len);
	kern_return_t op = KERN_FAILURE;
	kern_return_t kr = xml ? e->request(e, xml, len, &op) : KERN_RESOURCE_SHORTAGE;
	free(xml);
	r->requests_sent++;
	stamp("run: DaemonReady returned", NULL);
	if (kr != KERN_SUCCESS) {
		return refuse(r, EXIT_NOT_PRIV, "kext_request(DaemonReady) failed: mach 0x%x (%s)", kr, mach_error_string(kr));
	}
	if (op == kOSKextReturnNotPrivileged) {
		return refuse(r, EXIT_NOT_PRIV, "kernel refused: this binary lacks %s (or is not root)", kEntitlement);
	}
	if (op == KERN_SUCCESS) {
		return refuse(r, EXIT_TOO_LATE, "the IOKit daemon already checked in this boot; the aux KC can load only on the next boot");
	}
	if (op != kIOReturnNotReadyValue) {
		return refuse(r, EXIT_KERNEL, "DaemonReady answered 0x%x (%s), expected kIOReturnNotReady", op, osreturn_name(op));
	}

	/* 6. The one request, Intel-shaped: Pageable first, then Aux. */
	stamp("run: kext_request loadfilesetkc", NULL);
	xml = build_request(kPredLoadFileSet, c->sys_path, c->aux_path, &len);
	op = KERN_FAILURE;
	kr = xml ? e->request(e, xml, len, &op) : KERN_RESOURCE_SHORTAGE;
	free(xml);
	r->requests_sent++;
	r->loadfileset_sent++;
	stamp("run: loadfilesetkc returned", NULL);
	if (kr != KERN_SUCCESS) {
		return refuse(r, EXIT_KERNEL, "kext_request(loadfilesetkc) failed: mach 0x%x (%s)", kr, mach_error_string(kr));
	}
	if (op == kOSKextReturnUnsupported) {
		return refuse(r, EXIT_TOO_LATE, "kernel ignored the KC paths (kOSKextReturnUnsupported): the IOKit daemon checked in first");
	}
	if (op != KERN_SUCCESS) {
		return refuse(r, EXIT_KERNEL, "loadfilesetkc returned 0x%x (%s); see dmesg 'KextLog:' lines", op, osreturn_name(op));
	}

	/* 7. Do not trust the return code alone: the kernel publishes the aux
	 *    UUID it mapped. */
	if (!sysctl_uuid(e, "kern.auxiliaryfilesetuuid", loaded, &err) ||
	    uuid_compare(loaded, aux.prelink_kcid) != 0) {
		return refuse(r, EXIT_KERNEL, "loadfilesetkc said success but kern.auxiliaryfilesetuuid does not name %s", a);
	}
	say(false, "aux KC %s loaded; starting its extensions", a);
	char failed[400];
	if (start_aux_extensions(c, e, &aux, r, failed, sizeof(failed)) != 0) {
		return refuse(r, EXIT_KERNEL, "aux KC %s loaded, but %d extension(s) did not start: %s", a, r->loadfromkc_failed, failed);
	}

	/* 8. Report (bounded) which of its extensions IOKit started. Absence is
	 *    reported, not fatal: matching depends on the hardware present. */
	int n = 0;
	for (unsigned t = 0; aux.nbundles > 0; t++) {
		n = e->count_loaded(e, &aux);
		if (n == aux.nbundles || t >= c->wait_match_s) {
			break;
		}
		e->sleep_s(e, 1);
	}
	return refuse(r, EXIT_LOADED, "aux KC %s loaded, %d of %d extension(s) running", a, n, aux.nbundles);
}

/* ================================================================ selftest */

typedef struct {
	const char *boot_uuid;      /* kern.kernelcacheuuid, NULL = ENOENT */
	const char *sys_loaded;     /* kern.systemfilesetuuid */
	const char *aux_loaded;     /* kern.auxiliaryfilesetuuid */
	const char *aux_after_load; /* what the kernel publishes on success */
	int64_t cputype, translated;
	bool sip, root;
	kern_return_t daemon_ready_op, load_op;
	int nreq, nload, nkc;
	char last_xml[4096];
	char last_load_xml[4096];
	char kc_ids[512];           /* every LoadFromKC bundle ID, comma separated */
	const char *kc_fail_id;     /* this ID's LoadFromKC answers NotLoadable */
} stub_t;

static int
st_sysctl_str(env_t *e, const char *name, char *buf, size_t len)
{
	stub_t *s = e->ctx;
	const char *v = NULL;
	if (!strcmp(name, "kern.kernelcacheuuid") || !strcmp(name, "kern.filesetuuid")) {
		v = s->boot_uuid;
	} else if (!strcmp(name, "kern.systemfilesetuuid")) {
		v = s->sys_loaded;
	} else if (!strcmp(name, "kern.auxiliaryfilesetuuid")) {
		v = s->aux_loaded;
	}
	if (!v) {
		return ENOENT;
	}
	strlcpy(buf, v, len);
	return 0;
}

static int
st_sysctl_int(env_t *e, const char *name, int64_t *out)
{
	stub_t *s = e->ctx;
	if (!strcmp(name, "hw.cputype")) {
		*out = s->cputype;
		return 0;
	}
	if (!strcmp(name, "sysctl.proc_translated")) {
		*out = s->translated;
		return 0;
	}
	return ENOENT;
}

static bool st_sip(env_t *e) { return ((stub_t *)e->ctx)->sip; }
static bool st_root(env_t *e) { return ((stub_t *)e->ctx)->root; }
static void st_sleep(env_t *e, unsigned x) { (void)e; (void)x; }
static int st_count(env_t *e, kc_info_t *a) { (void)e; return a->nbundles; }

static kern_return_t
st_request(env_t *e, const char *xml, size_t len, kern_return_t *op)
{
	stub_t *s = e->ctx;
	s->nreq++;
	/* Mirror the kernel's own guard (handleRequest): last byte must be NUL. */
	if (len == 0 || xml[len - 1] != 0) {
		*op = KEXT_ERR(0x07);
		return KERN_SUCCESS;
	}
	strlcpy(s->last_xml, xml, sizeof(s->last_xml));
	if (strstr(xml, "<string>" kPredLoadFromKC "</string>")) {
		s->nkc++;
		const char *k = strstr(xml, "<key>" kArgBundleID "</key>");
		const char *v = k ? strstr(k, "<string>") : NULL;
		const char *ve = v ? strstr(v, "</string>") : NULL;
		char id[128] = "?";
		if (v && ve && ve - v - 8 < (long)sizeof(id)) {
			memcpy(id, v + 8, (size_t)(ve - v - 8));
			id[ve - v - 8] = 0;
		}
		if (s->kc_ids[0]) {
			strlcat(s->kc_ids, ",", sizeof(s->kc_ids));
		}
		strlcat(s->kc_ids, id, sizeof(s->kc_ids));
		*op = (s->kc_fail_id && !strcmp(id, s->kc_fail_id)) ? KEXT_ERR(0x13) : KERN_SUCCESS;
	} else if (strstr(xml, kPredLoadFileSet)) {
		strlcpy(s->last_load_xml, xml, sizeof(s->last_load_xml));
		s->nload++;
		*op = s->load_op;
		if (s->load_op == KERN_SUCCESS) {
			s->aux_loaded = s->aux_after_load;
		}
	} else {
		*op = s->daemon_ready_op;
	}
	return KERN_SUCCESS;
}

/* Writes a minimal x86_64 MH_FILESET: header, LC_UUID, one __PRELINK_INFO
 * segment whose __info section holds a prelink plist.  bad_off pushes the
 * section offset past EOF; filetype lets an arm make a non-fileset. */
static bool
mk_kc(const char *path, const char *lc, const char *bootid, const char *pageid,
    const char *prelinkid, uint32_t filetype, bool bad_off, bool with_info)
{
	char plist[2048];
	uuid_t u;
	char b64[3][32] = {{0}};
	const char *ids[3] = {bootid, pageid, prelinkid};
	for (int i = 0; i < 3; i++) {
		if (!ids[i]) {
			continue;
		}
		uuid_parse(ids[i], u);
		CFDataRef d = CFDataCreate(NULL, u, 16);
		/* base64 via CF: serialize then pick the <data> body is overkill;
		 * encode by hand (16 bytes -> 24 chars). */
		static const char t[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
		const uint8_t *p = CFDataGetBytePtr(d);
		int o = 0;
		for (int k = 0; k < 16; k += 3) {
			uint32_t v = (uint32_t)p[k] << 16 | (k + 1 < 16 ? (uint32_t)p[k + 1] << 8 : 0) | (k + 2 < 16 ? p[k + 2] : 0);
			b64[i][o++] = t[(v >> 18) & 63];
			b64[i][o++] = t[(v >> 12) & 63];
			b64[i][o++] = k + 1 < 16 ? t[(v >> 6) & 63] : '=';
			b64[i][o++] = k + 2 < 16 ? t[v & 63] : '=';
		}
		CFRelease(d);
	}
	static const char *keys[3] = {"_BootKCID", "_PageableKCID", "_PrelinkKCID"};
	strlcpy(plist, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>", sizeof(plist));
	for (int i = 0; i < 3; i++) {
		if (ids[i]) {
			char kv[128];
			snprintf(kv, sizeof(kv), "<key>%s</key><data>%s</data>", keys[i], b64[i]);
			strlcat(plist, kv, sizeof(plist));
		}
	}
	strlcat(plist,
	    "<key>_PrelinkInfoDictionary</key><array>"
	    "<dict><key>CFBundleIdentifier</key><string>com.example.driver.A</string></dict>"
	    "<dict><key>CFBundleIdentifier</key><string>com.example.driver.B</string></dict>"
	    "</array></dict></plist>\n", sizeof(plist));
	const char *full = plist;
	size_t plen = strlen(full) + 1;
	uint32_t cmdsz = sizeof(struct uuid_command) + (with_info ? sizeof(struct segment_command_64) + sizeof(struct section_64) : 0);
	uint32_t data_off = 4096;
	struct {
		struct mach_header_64 mh;
		uint8_t cmds[512];
	} h;
	memset(&h, 0, sizeof(h));
	h.mh.magic = MH_MAGIC_64;
	h.mh.cputype = CPU_TYPE_X86_64;
	h.mh.cpusubtype = 3;
	h.mh.filetype = filetype;
	h.mh.ncmds = with_info ? 2 : 1;
	h.mh.sizeofcmds = cmdsz;
	struct uuid_command *uc = (struct uuid_command *)h.cmds;
	uc->cmd = LC_UUID;
	uc->cmdsize = sizeof(*uc);
	uuid_parse(lc, uc->uuid);
	if (with_info) {
		struct segment_command_64 *sg = (struct segment_command_64 *)(h.cmds + sizeof(*uc));
		sg->cmd = LC_SEGMENT_64;
		sg->cmdsize = sizeof(*sg) + sizeof(struct section_64);
		strlcpy(sg->segname, "__PRELINK_INFO", 16);
		sg->fileoff = data_off;
		sg->filesize = plen;
		sg->nsects = 1;
		struct section_64 *sc = (struct section_64 *)(sg + 1);
		strlcpy(sc->sectname, "__info", 16);
		strlcpy(sc->segname, "__PRELINK_INFO", 16);
		sc->offset = bad_off ? data_off + 1000000 : data_off;
		sc->size = plen;
	}
	FILE *f = fopen(path, "wb");
	if (!f) {
		return false;
	}
	fwrite(&h, 1, sizeof(h), f);
	fseek(f, data_off, SEEK_SET);
	fwrite(full, 1, plen, f);
	fclose(f);
	return true;
}

static int g_pass, g_fail, g_skip;

static void
arm(const char *name, bool ok, const char *detail)
{
	printf("%s %s%s%s\n", ok ? "  ok  " : "  FAIL", name, detail && *detail ? " — " : "", detail ? detail : "");
	if (ok) {
		g_pass++;
	} else {
		g_fail++;
	}
}

static void
skip(const char *name, const char *why)
{
	printf("  SKIP %s — %s (UNKNOWN, not a pass)\n", name, why);
	g_skip++;
}

static void
fp_file(const char *path, char out[64])
{
	struct stat st;
	if (stat(path, &st) != 0) {
		strlcpy(out, "missing", 64);
		return;
	}
	/* size + mtime(ns) + a rolling sum: enough to see any write. */
	uint64_t sum = 1469598103934665603ull;
	FILE *f = fopen(path, "rb");
	int ch;
	while (f && (ch = fgetc(f)) != EOF) {
		sum = (sum ^ (uint8_t)ch) * 1099511628211ull;
	}
	if (f) {
		fclose(f);
	}
	snprintf(out, 64, "%lld/%ld.%ld/%016llx", (long long)st.st_size, st.st_mtimespec.tv_sec, st.st_mtimespec.tv_nsec, sum);
}

#define BOOT  "11111111-2222-3333-4444-555555555555"
#define SYSK  "AAAAAAAA-BBBB-CCCC-DDDD-EEEEEEEEEEEE"
#define AUXK  "12345678-9ABC-DEF0-1234-56789ABCDEF0"
#define OTHER "DEADBEEF-0000-0000-0000-000000000000"

static void
stub_default(stub_t *s)
{
	memset(s, 0, sizeof(*s));
	s->boot_uuid = BOOT;
	s->aux_after_load = AUXK;
	s->cputype = CPU_TYPE_X86;
	s->root = true;
	s->daemon_ready_op = kIOReturnNotReadyValue;
	s->load_op = KERN_SUCCESS;
}

static const char *g_skiplist;   /* skip list for the next go(), NULL = none */
static int
go(stub_t *s, const char *aux, const char *sys, result_t *r)
{
	env_t e = {st_sysctl_str, st_sysctl_int, st_sip, st_root, st_request, st_count, st_sleep, s};
	cfg_t c = {aux, sys, 2, 2, false, g_skiplist};
	g_quiet = true;
	int x = run(&c, &e, r);
	g_quiet = false;
	return x;
}

static int
selftest(const char *realdir)
{
	char dir[] = "/tmp/auxkcload-selftest.XXXXXX";
	const char *td = getenv("TMPDIR");
	char tmpl[1024];
	snprintf(tmpl, sizeof(tmpl), "%s/auxkcload-selftest.XXXXXX", td ? td : "/tmp");
	char *d = mkdtemp(td ? tmpl : dir);
	if (!d) {
		perror("mkdtemp");
		return 1;
	}
	char aux[1100], sys[1100], p[1100];
	snprintf(aux, sizeof(aux), "%s/aux.kc", d);
	snprintf(sys, sizeof(sys), "%s/sys.kc", d);
	mk_kc(aux, AUXK, BOOT, SYSK, AUXK, MH_FILESET, false, true);
	mk_kc(sys, SYSK, BOOT, NULL, SYSK, MH_FILESET, false, true);
	char fa0[64], fs0[64], fa1[64], fs1[64];
	fp_file(aux, fa0);
	fp_file(sys, fs0);

	stub_t s;
	result_t r;
	char det[700];
	int x;

	printf("auxkcload selftest (fixtures in %s)\n", d);

	/* the happy path */
	stub_default(&s);
	x = go(&s, aux, sys, &r);
	snprintf(det, sizeof(det), "exit %d, %d request(s), %d loadfilesetkc: %s", x, s.nreq, s.nload, r.why);
	arm("a matching set is loaded with ONE loadfilesetkc after DaemonReady says not-ready",
	    x == EXIT_LOADED && s.nload == 1 && s.nreq == 2 + s.nkc, det);
	bool has_both = strstr(s.last_load_xml, "<key>" kArgPageableKC "</key>") && strstr(s.last_load_xml, "<key>" kArgAuxKC "</key>") &&
	    strstr(s.last_load_xml, aux) && strstr(s.last_load_xml, sys) && strstr(s.last_load_xml, kPredLoadFileSet);
	arm("that one request carries PageableKCName AND AuxKCName (the kernel maps aux only after pageable, same call)",
	    has_both, has_both ? "" : s.last_load_xml);
	snprintf(det, sizeof(det), "%d LoadFromKC: %s", s.nkc, s.kc_ids);
	arm("with no skip list, EVERY extension in the collection gets one LoadFromKC (kmutil marks them explicit-load)",
	    s.nkc == 2 && !strcmp(s.kc_ids, "com.example.driver.A,com.example.driver.B"), det);

	/* skip list, both directions */
	char skipf[1100];
	snprintf(skipf, sizeof(skipf), "%s/skip.txt", d);
	FILE *sf = fopen(skipf, "w");
	fputs("# held back\n  com.example.driver.B   \n\n", sf);
	fclose(sf);
	stub_default(&s);
	g_skiplist = skipf;
	x = go(&s, aux, sys, &r);
	g_skiplist = NULL;
	snprintf(det, sizeof(det), "exit %d, LoadFromKC: %s, skipped %d", x, s.kc_ids, r.skipped);
	arm("an ID on the skip list is NEVER sent; the one not on it IS (comments and padding ignored)",
	    x == EXIT_LOADED && !strcmp(s.kc_ids, "com.example.driver.A") && r.skipped == 1, det);
	snprintf(p, sizeof(p), "%s/no-such-skip.txt", d);
	stub_default(&s);
	g_skiplist = p;
	x = go(&s, aux, sys, &r);
	g_skiplist = NULL;
	snprintf(det, sizeof(det), "exit %d, %d LoadFromKC", x, s.nkc);
	arm("a missing skip file skips nothing", x == EXIT_LOADED && s.nkc == 2, det);
	snprintf(p, sizeof(p), "%s/skipdir", d);
	mkdir(p, 0700);
	char skipdir_file[1100];
	snprintf(skipdir_file, sizeof(skipdir_file), "%s/locked.txt", p);
	sf = fopen(skipdir_file, "w");
	fputs("com.example.driver.B\n", sf);
	fclose(sf);
	chmod(skipdir_file, 0000);
	stub_default(&s);
	g_skiplist = skipdir_file;
	x = go(&s, aux, sys, &r);
	g_skiplist = NULL;
	chmod(skipdir_file, 0600);
	unlink(skipdir_file);
	rmdir(p);
	snprintf(det, sizeof(det), "exit %d, %d LoadFromKC: %s", x, s.nkc, r.why);
	if (geteuid() == 0) {
		skip("an unreadable skip list starts NOTHING", "running as root: mode 000 does not stop root");
	} else {
		arm("an unreadable skip list starts NOTHING and says so (never silently start a held-back extension)",
		    x == EXIT_KERNEL && s.nkc == 0 && strstr(r.why, "skip list"), det);
	}

	/* one extension fails to start */
	stub_default(&s);
	s.kc_fail_id = "com.example.driver.A";
	x = go(&s, aux, sys, &r);
	snprintf(det, sizeof(det), "exit %d, %d LoadFromKC: %s", x, s.nkc, r.why);
	arm("one failed LoadFromKC is named, nonzero, and does NOT stop the next one",
	    x == EXIT_KERNEL && s.nkc == 2 && strstr(r.why, "com.example.driver.A") && !strstr(r.why, "driver.B"), det);

	/* request encoding */
	size_t len = 0;
	char *xml = build_request(kPredLoadFileSet, sys, aux, &len);
	CFDataRef dd = CFDataCreate(NULL, (const UInt8 *)xml, (CFIndex)len - 1);
	CFDictionaryRef back = CFPropertyListCreateWithData(NULL, dd, 0, NULL, NULL);
	CFDictionaryRef args = back ? CFDictionaryGetValue(back, CFSTR(kArgumentsKey)) : NULL;
	bool enc_ok = xml && len > 1 && xml[len - 1] == 0 && back && args && CFDictionaryGetCount(args) == 2 &&
	    CFDictionaryGetCount(back) == 2;
	snprintf(det, sizeof(det), "len %zu, last byte %d, %ld top key(s), %ld arg(s)", len, xml ? xml[len - 1] : -1,
	    back ? (long)CFDictionaryGetCount(back) : -1L, args ? (long)CFDictionaryGetCount(args) : -1L);
	arm("the request is NUL-terminated (handleRequest rejects otherwise) and parses back to predicate + 2 args", enc_ok, det);
	if (back) {
		CFRelease(back);
	}
	CFRelease(dd);
	free(xml);

	/* wrong _BootKCID */
	stub_default(&s);
	s.boot_uuid = OTHER;
	x = go(&s, aux, sys, &r);
	snprintf(det, sizeof(det), "exit %d, %d request(s): %s", x, s.nreq, r.why);
	arm("an aux KC linked against another boot KC is refused, ZERO requests sent",
	    x == EXIT_VERIFY && s.nreq == 0 && strstr(r.why, "_BootKCID"), det);

	/* wrong _PageableKCID */
	snprintf(p, sizeof(p), "%s/sys-other.kc", d);
	mk_kc(p, OTHER, BOOT, NULL, OTHER, MH_FILESET, false, true);
	stub_default(&s);
	x = go(&s, aux, p, &r);
	snprintf(det, sizeof(det), "exit %d, %d request(s): %s", x, s.nreq, r.why);
	arm("an aux KC linked against another system KC is refused, ZERO requests sent",
	    x == EXIT_VERIFY && s.nreq == 0 && strstr(r.why, "_PageableKCID"), det);

	/* missing file */
	snprintf(p, sizeof(p), "%s/does-not-exist.kc", d);
	stub_default(&s);
	x = go(&s, p, sys, &r);
	snprintf(det, sizeof(det), "exit %d, %d request(s): %s", x, s.nreq, r.why);
	arm("a missing aux KC is refused after the bounded wait, ZERO requests sent",
	    x == EXIT_VERIFY && s.nreq == 0 && strstr(r.why, "No such file"), det);

	/* not a fileset */
	snprintf(p, sizeof(p), "%s/exec.kc", d);
	mk_kc(p, AUXK, BOOT, SYSK, AUXK, MH_EXECUTE, false, true);
	stub_default(&s);
	x = go(&s, p, sys, &r);
	snprintf(det, sizeof(det), "exit %d: %s", x, r.why);
	arm("a Mach-O that is not MH_FILESET is refused", x == EXIT_VERIFY && s.nreq == 0 && strstr(r.why, "MH_FILESET"), det);

	/* truncated / out-of-range section */
	snprintf(p, sizeof(p), "%s/trunc.kc", d);
	mk_kc(p, AUXK, BOOT, SYSK, AUXK, MH_FILESET, true, true);
	stub_default(&s);
	x = go(&s, p, sys, &r);
	snprintf(det, sizeof(det), "exit %d: %s", x, r.why);
	arm("a prelink section pointing past EOF is refused, not read", x == EXIT_VERIFY && s.nreq == 0 && strstr(r.why, "outside the file"), det);

	/* no prelink info at all */
	snprintf(p, sizeof(p), "%s/noinfo.kc", d);
	mk_kc(p, AUXK, BOOT, SYSK, AUXK, MH_FILESET, false, false);
	stub_default(&s);
	x = go(&s, p, sys, &r);
	snprintf(det, sizeof(det), "exit %d: %s", x, r.why);
	arm("a fileset without __PRELINK_INFO,__info is refused", x == EXIT_VERIFY && s.nreq == 0, det);

	/* no KCIDs in the plist */
	snprintf(p, sizeof(p), "%s/noid.kc", d);
	mk_kc(p, AUXK, NULL, NULL, AUXK, MH_FILESET, false, true);
	stub_default(&s);
	x = go(&s, p, sys, &r);
	snprintf(det, sizeof(det), "exit %d: %s", x, r.why);
	arm("prelink info without _BootKCID/_PageableKCID is refused", x == EXIT_VERIFY && s.nreq == 0, det);

	/* SIP enforcing, file not restricted (fixtures are plain files) */
	stub_default(&s);
	s.sip = true;
	x = go(&s, aux, sys, &r);
	snprintf(det, sizeof(det), "exit %d: %s", x, r.why);
	arm("with SIP enforcing, an aux KC without SF_RESTRICTED is refused (loadKCFileSet would)",
	    x == EXIT_VERIFY && s.nreq == 0 && strstr(r.why, "SF_RESTRICTED"), det);

	/* pageable already mapped */
	stub_default(&s);
	s.sys_loaded = SYSK;
	x = go(&s, aux, sys, &r);
	snprintf(det, sizeof(det), "exit %d, %d request(s): %s", x, s.nreq, r.why);
	arm("system KC already mapped (one-shot spent) is TOO LATE, ZERO requests sent", x == EXIT_TOO_LATE && s.nreq == 0, det);

	/* daemon already checked in */
	stub_default(&s);
	s.daemon_ready_op = KERN_SUCCESS;
	x = go(&s, aux, sys, &r);
	snprintf(det, sizeof(det), "exit %d, %d request(s), %d loadfilesetkc: %s", x, s.nreq, s.nload, r.why);
	arm("IOKit daemon already active is TOO LATE: DaemonReady only, NO loadfilesetkc", x == EXIT_TOO_LATE && s.nreq == 1 && s.nload == 0, det);

	/* not entitled */
	stub_default(&s);
	s.daemon_ready_op = kOSKextReturnNotPrivileged;
	x = go(&s, aux, sys, &r);
	snprintf(det, sizeof(det), "exit %d, %d loadfilesetkc: %s", x, s.nload, r.why);
	arm("kernel says not privileged: refused naming the entitlement, NO loadfilesetkc",
	    x == EXIT_NOT_PRIV && s.nload == 0 && strstr(r.why, kEntitlement), det);

	/* lost the race */
	stub_default(&s);
	s.load_op = kOSKextReturnUnsupported;
	x = go(&s, aux, sys, &r);
	snprintf(det, sizeof(det), "exit %d: %s", x, r.why);
	arm("kernel ignores the KC paths (daemon got in first) is reported TOO LATE, nonzero, and starts NOTHING",
	    x == EXIT_TOO_LATE && s.nkc == 0, det);

	/* aux mapping failed in the kernel */
	stub_default(&s);
	s.load_op = (kern_return_t)(kOSKextReturnKCLoadFailure | kOSKextReturnKCLoadFailureAux);
	x = go(&s, aux, sys, &r);
	snprintf(det, sizeof(det), "exit %d: %s", x, r.why);
	arm("KCLoadFailure|AuxKC is decoded as an Aux KC failure, nonzero", x == EXIT_KERNEL && strstr(r.why, "(Aux KC)"), det);

	/* success code but no published UUID */
	stub_default(&s);
	s.aux_after_load = NULL;
	x = go(&s, aux, sys, &r);
	snprintf(det, sizeof(det), "exit %d: %s", x, r.why);
	arm("a success code without kern.auxiliaryfilesetuuid is NOT believed, and starts NOTHING", x == EXIT_KERNEL && s.nkc == 0, det);

	/* already loaded */
	stub_default(&s);
	s.aux_loaded = AUXK;
	x = go(&s, aux, sys, &r);
	snprintf(det, sizeof(det), "exit %d, %d request(s): %s", x, s.nreq, r.why);
	arm("the same aux KC already loaded is success with ZERO requests (safe to rerun)", x == EXIT_LOADED && s.nreq == 0, det);

	/* wrong machine */
	stub_default(&s);
	s.cputype = 0x0100000c; /* CPU_TYPE_ARM64 */
	x = go(&s, aux, sys, &r);
	snprintf(det, sizeof(det), "exit %d: %s", x, r.why);
	arm("an arm64 kernel is refused before anything is read or sent", x == EXIT_ENV && s.nreq == 0, det);
	stub_default(&s);
	s.translated = 1;
	x = go(&s, aux, sys, &r);
	snprintf(det, sizeof(det), "exit %d: %s", x, r.why);
	arm("a translated process is refused (its cputype is not the kernel's)", x == EXIT_ENV && s.nreq == 0, det);

	/* this host, for real, must refuse too (arm64 Mac = not ours) */
	{
		cfg_t c = {aux, sys, 0, 0, true, NULL};
		g_quiet = true;
		int xr = run(&c, &g_real_env, &r);
		g_quiet = false;
		/* Rosetta reports hw.cputype x86, so "native x86" means x86 AND
		 * not translated; anything else must refuse with EXIT_ENV. */
		int64_t ct = 0, tr = 0;
		real_sysctl_int(NULL, "hw.cputype", &ct);
		real_sysctl_int(NULL, "sysctl.proc_translated", &tr);
		if (ct == CPU_TYPE_X86 && !tr) {
			skip("this non-x86 build host refuses with the REAL environment", "this host IS x86; --check ran instead");
			printf("        real --check on fixtures: exit %d: %s\n", xr, r.why);
		} else {
			snprintf(det, sizeof(det), "exit %d: %s", xr, r.why);
			arm("this non-x86 build host refuses with the REAL environment (nothing sent)", xr == EXIT_ENV, det);
		}
	}

	/* real collections from the target build, when given */
	if (realdir) {
		char ra[1100], rs[1100], rb[1100];
		snprintf(ra, sizeof(ra), "%s/AuxiliaryKernelExtensions.kc", realdir);
		snprintf(rs, sizeof(rs), "%s/SystemKernelExtensions.kc", realdir);
		snprintf(rb, sizeof(rb), "%s/BootKernelExtensions.kc", realdir);
		char fr0[64], fr1[64];
		fp_file(ra, fr0);
		kc_info_t ka, ks, kb;
		char w[400] = "";
		bool ok = kc_read(ra, true, &ka, w, sizeof(w)) && kc_read(rs, true, &ks, w, sizeof(w)) && kc_read(rb, false, &kb, w, sizeof(w));
		if (!ok) {
			arm("the real collections parse", false, w);
		} else {
			uuid_string_t u1, u2, u3, u4, u5;
			uuid_unparse_upper(ka.boot_kcid, u1);
			uuid_unparse_upper(kb.lc_uuid, u2);
			uuid_unparse_upper(ka.pageable_kcid, u3);
			uuid_unparse_upper(ks.lc_uuid, u4);
			uuid_unparse_upper(ka.prelink_kcid, u5);
			snprintf(det, sizeof(det), "_BootKCID %s vs boot LC_UUID %s", u1, u2);
			arm("the real aux KC names the real boot KC", ka.has_boot_kcid && uuid_compare(ka.boot_kcid, kb.lc_uuid) == 0, det);
			snprintf(det, sizeof(det), "_PageableKCID %s vs system LC_UUID %s", u3, u4);
			arm("the real aux KC names the real system KC", ka.has_pageable_kcid && uuid_compare(ka.pageable_kcid, ks.lc_uuid) == 0, det);
			uuid_string_t u6;
			uuid_unparse_upper(ks.boot_kcid, u6);
			snprintf(det, sizeof(det), "system _BootKCID %s", u6);
			arm("the real system KC names the same boot KC", ks.has_boot_kcid && uuid_compare(ks.boot_kcid, kb.lc_uuid) == 0, det);
			det[0] = 0;
			for (int i = 0; i < ka.nbundles; i++) {
				strlcat(det, ka.bundles[i], sizeof(det));
				strlcat(det, i + 1 < ka.nbundles ? ", " : "", sizeof(det));
			}
			arm("the real aux KC lists its extensions", ka.nbundles > 0, det);

			/* full policy on the real files, kernel stubbed as booted from that boot KC */
			stub_default(&s);
			s.boot_uuid = u2;
			s.aux_after_load = u5;
			x = go(&s, ra, rs, &r);
			snprintf(det, sizeof(det), "exit %d, %d loadfilesetkc: %s", x, s.nload, r.why);
			arm("the real set passes the full policy against a kernel booted from that boot KC", x == EXIT_LOADED && s.nload == 1, det);
			snprintf(det, sizeof(det), "LoadFromKC: %s", s.kc_ids);
			arm("the real set gets one LoadFromKC per real extension", s.nkc == ka.nbundles, det);
			stub_default(&s);
			s.boot_uuid = OTHER;
			x = go(&s, ra, rs, &r);
			snprintf(det, sizeof(det), "exit %d, %d request(s): %s", x, s.nreq, r.why);
			arm("NEGATIVE CONTROL: the real aux KC against a different booted KC is refused, ZERO requests",
			    x == EXIT_VERIFY && s.nreq == 0, det);
		}
		fp_file(ra, fr1);
		snprintf(det, sizeof(det), "%s", fr1);
		arm("the real aux KC is byte- and mtime-identical after every arm", strcmp(fr0, fr1) == 0, det);
	} else {
		skip("real-collection arms", "no directory with the target's KC files given");
	}

	fp_file(aux, fa1);
	fp_file(sys, fs1);
	arm("no arm wrote a collection (fixtures unchanged)", !strcmp(fa0, fa1) && !strcmp(fs0, fs1), "");

	/* clean the sandbox (fixtures only, by exact name) */
	const char *names[] = {"aux.kc", "sys.kc", "sys-other.kc", "exec.kc", "trunc.kc", "noinfo.kc", "noid.kc", "skip.txt"};
	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		snprintf(p, sizeof(p), "%s/%s", d, names[i]);
		unlink(p);
	}
	rmdir(d);

	printf("selftest: %d ok, %d FAIL, %d skipped\n", g_pass, g_fail, g_skip);
	return g_fail ? 1 : 0;
}

/* ================================================================ main */

int
main(int argc, char **argv)
{
	if (argc >= 2 && !strcmp(argv[1], "--selftest")) {
		return selftest(argc >= 3 ? argv[2] : NULL);
	}
	cfg_t c = {DEFAULT_AUX_KC, DEFAULT_SYS_KC, 30, 30, false, NULL};
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--check")) {
			c.check_only = true;
		} else if (!strcmp(argv[i], "--skip") && i + 1 < argc) {
			c.skip_path = argv[++i];
		} else {
			fprintf(stderr, "usage: %s [--check] [--skip <file>] | --selftest [kc-dir]\n", argv[0]);
			return 64;
		}
	}
	{
		/* when the kernel says this process started: exec -> here is dyld,
		 * library initializers and code-signing checks */
		struct kinfo_proc kp;
		size_t l = sizeof(kp);
		int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, getpid()};
		char d[96] = "unknown";
		if (sysctl(mib, 4, &kp, &l, NULL, 0) == 0 && l == sizeof(kp) && g_boot_s > 0) {
			double st = (double)kp.kp_proc.p_starttime.tv_sec + kp.kp_proc.p_starttime.tv_usec / 1e6;
			snprintf(d, sizeof(d), "process started at boot+%.3f s", st - g_boot_s);
		}
		stamp("main", d);
	}
	result_t r;
	int x = run(&c, &g_real_env, &r);
	stamp("exit", r.why[0] ? r.why : NULL);
	return x;
}
