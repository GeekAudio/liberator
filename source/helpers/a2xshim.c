/* a2xshim.c - the Intel half of the command-line developer-tool launchers (/usr/bin/git, clang, strings, ...).
 *
 * On macOS 27 on an Intel PC the launcher's own Intel half loads the developer tools' launcher library, which exists
 * for ARM only, and stops with "unable to load libxcrun". This program takes its place. It does the one thing the
 * launcher is for: find the active developer folder and start the tool of the same name from it. The tool itself is
 * an ARM program; starting it is the kernel's and the interpreter's business, as for any other ARM program.
 *
 * The developer folder is, in this order: DEVELOPER_DIR, the link xcode-select keeps, the command-line tools' own
 * folder. Run as "xcrun" it understands: xcrun <tool> [args], xcrun --find <tool>, xcrun --show-sdk-path.
 * SDKROOT is set for the tool when it is not set and the folder has an SDK, as the launcher does.
 */
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int is_dir(const char *p) { struct stat st; return stat(p, &st) == 0 && S_ISDIR(st.st_mode); }
static int is_exe(const char *p) { struct stat st; return stat(p, &st) == 0 && S_ISREG(st.st_mode) && access(p, X_OK) == 0; }

/* the active developer folder, or 0 */
static const char *developer_dir(char *buf, size_t n) {
    const char *e = getenv("DEVELOPER_DIR");
    if (e && e[0] == '/' && is_dir(e)) { snprintf(buf, n, "%s", e); return buf; }
    char link[PATH_MAX];
    ssize_t k = readlink("/var/db/xcode_select_link", link, sizeof link - 1);
    if (k > 0) { link[k] = 0; if (link[0] == '/' && is_dir(link)) { snprintf(buf, n, "%s", link); return buf; } }
    if (is_dir("/Library/Developer/CommandLineTools")) { snprintf(buf, n, "/Library/Developer/CommandLineTools"); return buf; }
    if (is_dir("/Applications/Xcode.app/Contents/Developer")) { snprintf(buf, n, "/Applications/Xcode.app/Contents/Developer"); return buf; }
    return 0;
}
/* where the tool is under that folder, or 0 */
static const char *find_tool(const char *dev, const char *tool, char *buf, size_t n) {
    static const char *const sub[] = { "usr/bin", "Toolchains/XcodeDefault.xctoolchain/usr/bin", "usr/libexec", 0 };
    if (strchr(tool, '/')) return 0;
    for (int i = 0; sub[i]; i++) { snprintf(buf, n, "%s/%s/%s", dev, sub[i], tool); if (is_exe(buf)) return buf; }
    return 0;
}
static const char *sdk_path(const char *dev, char *buf, size_t n) {
    snprintf(buf, n, "%s/SDKs/MacOSX.sdk", dev); if (is_dir(buf)) return buf;
    snprintf(buf, n, "%s/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk", dev); if (is_dir(buf)) return buf;
    return 0;
}
int main(int argc, char **argv) {
    const char *me = argc > 0 && argv[0] ? argv[0] : "xcrun";
    const char *name = strrchr(me, '/') ? strrchr(me, '/') + 1 : me;
    char dev[PATH_MAX], path[PATH_MAX], sdk[PATH_MAX];
    if (!developer_dir(dev, sizeof dev)) {
        fprintf(stderr, "%s: the command-line developer tools are not installed. Install them with: xcode-select --install\n", name);
        return 1;
    }
    char **av = argv; const char *tool = name;
    if (!strcmp(name, "xcrun")) {
        int i = 1, find = 0;
        for (; i < argc && argv[i][0] == '-'; i++) {
            if (!strcmp(argv[i], "--find") || !strcmp(argv[i], "-f")) find = 1;
            else if (!strcmp(argv[i], "--show-sdk-path")) { const char *s = sdk_path(dev, sdk, sizeof sdk); if (!s) { fprintf(stderr, "xcrun: no SDK in %s\n", dev); return 1; } puts(s); return 0; }
            else if (!strcmp(argv[i], "--sdk") || !strcmp(argv[i], "--toolchain")) i++;          /* takes a value; one SDK here */
            else if (!strcmp(argv[i], "--run") || !strcmp(argv[i], "-r") || !strcmp(argv[i], "--no-cache") || !strcmp(argv[i], "-n")
                     || !strcmp(argv[i], "--log") || !strcmp(argv[i], "-l") || !strcmp(argv[i], "--verbose") || !strcmp(argv[i], "-v")) ;
            else { fprintf(stderr, "xcrun: option not supported here: %s\n", argv[i]); return 64; }
        }
        if (i >= argc) { fprintf(stderr, "usage: xcrun [--find] <tool> [arguments]\n"); return 64; }
        tool = argv[i];
        if (find) { if (!find_tool(dev, tool, path, sizeof path)) { fprintf(stderr, "xcrun: error: unable to find utility \"%s\" in %s\n", tool, dev); return 72; } puts(path); return 0; }
        av = argv + i;
    }
    if (!find_tool(dev, tool, path, sizeof path)) {
        fprintf(stderr, "%s: error: unable to find utility \"%s\" in %s\n", name, tool, dev);
        return 72;
    }
    if (!getenv("SDKROOT") && sdk_path(dev, sdk, sizeof sdk)) setenv("SDKROOT", sdk, 1);
    execv(path, av);
    fprintf(stderr, "%s: cannot start %s: %s\n", name, path, strerror(errno));
    return 71;
}
