// a2x_setid.h: what a set-id program may and may not take from the caller when the 27 exec hook runs it through
// a2xdispatch and a2xhost.
//
// The hook marks an arm64 program as interpreted and the kernel starts our launcher in its place. For a set-id program
// (sudo, su, login and the other setuid tools), the launcher and host then run with the program's effective IDs but
// the CALLER's environment and the caller's choice of path. Without this, an ordinary user could:
//   - point A2X_CACHESET at their own folder, so the host loads their arm64 code as the guest's, as root;
//   - set A2X_GUEST (and A2X_ARGV_SHIFT) to any root-owned program, /bin/bash for one, and have the host run that
//     program with the set-id program's rights;
//   - name a file in SLOT_MAPFILE or SLOT_DUMP_SKILL, which the host creates or truncates as root;
//   - pass DYLD_INSERT_LIBRARIES or the lab knobs, which dyld itself ignores for set-id programs but the host read;
//   - run a hard link to a setuid binary from a folder they can write (/tmp, their home) and swap the file before the
//     host opens it again by name.
// So when the process is set-id the caller chooses nothing:
//   - the environment keeps no name any part of the interpreter or the drivers it loads reads (a2x_setid_scrub_env);
//     the names the host may still read from it are XPC_FLAGS, XPC_SERVICE_NAME and RB_DISABLE_GPU, which name
//     nothing on disk (tests/test_setid_guard.py holds every name the interpreter reads to that). The per-program
//     settings file (/Library/NullMoth/a2x/env) cannot put a dropped name back for a set-id program either;
//   - the program to run is the kernel's argv[1], never a variable; it must be a root-owned file, not writable by
//     group or others, in a chain of root-owned folders no one else can write (/usr/bin, /usr/libexec, /System, ...),
//     AND it must be the set-id program itself: setuid with the owner the effective user, or setgid with the group
//     the effective group. A root-owned program that is not set-id (/bin/bash) is refused;
//   - the file-creation mask is 022, so nothing the host creates is writable by others;
//   - the resolved path replaces the one given, so every later open by name reaches that same file.
// A process that is not set-id is not touched.
#ifndef A2X_SETID_H
#define A2X_SETID_H
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

// A set-id launch is one where the exec raised privilege for a caller that is not root: the real user is not root and
// the effective user or group differs from the real one (an ordinary user running a setuid or setgid program). That is
// the only case in which the caller's environment and choice of program must not count.
// Not set-id: issetugid() alone, and a root caller with other effective IDs. Measured on macOS 27 (12-07): WindowServer
// runs with effective uid 88 and real uid 0 and loginwindow with 501 and 0, neither file setuid (launchd, as root, set
// them); AssetCache runs with equal IDs but P_SUGID set by its exec label change. Counting those as set-id refused every
// one of them at start (exit 126) and the system never came up.
static inline int a2x_setid_ids(uid_t ruid, uid_t euid, gid_t rgid, gid_t egid)
{
    return ruid != 0 && (ruid != euid || rgid != egid);
}
static inline int a2x_setid_process(void)
{
    return a2x_setid_ids(getuid(), geteuid(), getgid(), getegid());
}

// 1 when an environment entry ("NAME=value" or "NAME") is one the set-id scrub removes. Every name the host, the
// launcher, the early-start library, the slot compiler, the NullMoth Metal and Vulkan drivers, dyld and the malloc
// debug switches read starts with one of these. CFProcessPath is set again from the checked program. Kept: XPC_*
// (launchd's) and RB_DISABLE_GPU, which only the guest's drawing library reads.
static inline int a2x_setid_dropped(const char *entry)
{
    static const char *const prefix[] = { "A2X", "ARM2X86_", "SLOT_", "DYLD_", "NVMTL_", "NVK_", "NVRM_", "MESA_",
                                          "VK_", "MTL_", "Malloc", "KREQ_", "CFProcessPath", 0 };
    for (int i = 0; prefix[i]; i++)
        if (strncmp(entry, prefix[i], strlen(prefix[i])) == 0) return 1;
    return 0;
}

// Every variable a caller could use to steer the host, removed (A2X_GUEST and A2X_ARGV_SHIFT included).
static inline void a2x_setid_scrub_env(void)
{
    extern char **environ;
    for (int again = 1; again; ) {                 // unsetenv changes environ, so start over after each
        again = 0;
        for (char **e = environ; e && *e; e++) {
            if (!a2x_setid_dropped(*e)) continue;
            char name[256]; const char *eq = strchr(*e, '=');
            size_t n = eq ? (size_t)(eq - *e) : strlen(*e);
            if (n == 0 || n >= sizeof name) {      // a name too long to copy: the whole entry goes
                for (char **m = e; *m; m++) m[0] = m[1];
                again = 1; break;
            }
            memcpy(name, *e, n); name[n] = 0;
            unsetenv(name); again = 1; break;
        }
    }
}

// 1 when `p` resolves to a regular root-owned file not writable by group or others, every folder above it root-owned
// and not writable by group or others; `out` then holds the resolved path. 0 otherwise.
static inline int a2x_setid_trusted_path(const char *p, char out[PATH_MAX])
{
    struct stat st;
    if (!p || !*p || !realpath(p, out)) return 0;
    if (stat(out, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != 0 || (st.st_mode & 022)) return 0;
    char d[PATH_MAX];
    strncpy(d, out, sizeof d - 1); d[sizeof d - 1] = 0;
    for (;;) {
        char *s = strrchr(d, '/');
        if (!s) return 0;
        if (s == d) d[1] = 0; else *s = 0;
        if (stat(d, &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != 0 || (st.st_mode & 022)) return 0;
        if (d[0] == '/' && d[1] == 0) return 1;
    }
}

// 1 when the file at `rp` is the set-id program a process with these IDs was started from: setuid with its owner the
// effective user, or setgid with its group the effective group. An effective user that differs from the real one
// must come from the setuid bit, and an effective group that differs from the real one from the setgid bit.
static inline int a2x_setid_is_the_program_ids(const char *rp, uid_t ruid, uid_t euid, gid_t rgid, gid_t egid)
{
    struct stat st;
    if (!rp || stat(rp, &st) != 0 || !S_ISREG(st.st_mode)) return 0;
    int u = (st.st_mode & S_ISUID) && st.st_uid == euid;
    int g = (st.st_mode & S_ISGID) && st.st_gid == egid;
    if (ruid != euid && !u) return 0;
    if (rgid != egid && !g) return 0;
    return u || g;
}
static inline int a2x_setid_is_the_program(const char *rp)
{
    return a2x_setid_is_the_program_ids(rp, getuid(), geteuid(), getgid(), getegid());
}

// The set-id launch's one choice: scrub the environment, set the file-creation mask, and take the program from the
// kernel's argv[1] (the exec hook builds [interpreter, program, args...]). 1 with `out` = its resolved path when it is
// a trusted file and the set-id program itself; 0 when it must not run.
static inline int a2x_setid_choose_guest(int argc, char **argv, char out[PATH_MAX])
{
    a2x_setid_scrub_env();
    umask(022);
    const char *p = argc >= 2 ? argv[1] : NULL;
    return a2x_setid_trusted_path(p, out) && a2x_setid_is_the_program(out);
}
#endif
