// a2x_setid.h arms, run as an ordinary user (the checks are pure functions of the file system and the environment).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../a2x_setid.h"
static int fails;
static void arm(const char *n, int ok) { printf("%s %s\n", ok ? "ok  " : "FAIL", n); fails += !ok; }
int main(void) {
    char rp[PATH_MAX], tmpl[] = "/private/tmp/a2xsetid.XXXXXX", link[PATH_MAX];
    arm("a root-owned system program in root-owned folders is trusted (/usr/bin/sudo)", a2x_setid_trusted_path("/usr/bin/sudo", rp) && strcmp(rp, "/usr/bin/sudo") == 0);
    int fd = mkstemp(tmpl); if (fd >= 0) close(fd);
    arm("negative: a file in /tmp (world-writable folder) is refused", !a2x_setid_trusted_path(tmpl, rp));
    snprintf(link, sizeof link, "%s.lnk", tmpl); unlink(link);
    int sl = symlink("/usr/bin/sudo", link);
    arm("a symlink in /tmp to /usr/bin/sudo resolves to /usr/bin/sudo, which is what runs", sl == 0 && a2x_setid_trusted_path(link, rp) && strcmp(rp, "/usr/bin/sudo") == 0);
    char home[PATH_MAX]; snprintf(home, sizeof home, "%s/.a2xsetid-test", getenv("HOME") ? getenv("HOME") : "/nonexistent");
    FILE *h = fopen(home, "w"); if (h) fclose(h);
    arm("negative: a file the user owns in the home folder is refused", !a2x_setid_trusted_path(home, rp));
    arm("negative: a missing path is refused", !a2x_setid_trusted_path("/usr/bin/no-such-a2x-program", rp));
    arm("negative: a folder is refused", !a2x_setid_trusted_path("/usr/bin", rp));
    setenv("A2X_CACHESET", "/private/tmp/evil", 1); setenv("DYLD_INSERT_LIBRARIES", "/private/tmp/evil.dylib", 1);
    setenv("DYLD_LIBRARY_PATH", "/private/tmp", 1); setenv("A2X_STOP_PAUSE", "1", 1); setenv("KEEP_ME", "1", 1);
    a2x_setid_scrub_env();
    arm("the caller's A2X_CACHESET, A2X_STOP_PAUSE and every DYLD_* are gone",
        !getenv("A2X_CACHESET") && !getenv("DYLD_INSERT_LIBRARIES") && !getenv("DYLD_LIBRARY_PATH") && !getenv("A2X_STOP_PAUSE"));
    arm("other variables are kept", getenv("KEEP_ME") != NULL);
    arm("an ordinary process is not a set-id launch (the guard leaves it alone)", !a2x_setid_process());
    unlink(tmpl); unlink(link); unlink(home);
    printf("%d failed\n", fails);
    return fails ? 1 : 0;
}
