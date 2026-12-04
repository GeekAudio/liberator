/* a2xentkey <file>...: for each arm64 main executable print "<key> <path>"; with -x <file>, write that program's
   entitlements XML to standard output (nothing when it has none). Exit 1 when no file qualified. */
#include "ent_key.h"
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
int main(int argc, char **argv) {
    int x = argc > 1 && !strcmp(argv[1], "-x"), any = 0;
    for (int i = 1 + x; i < argc; i++) {
        int fd = open(argv[i], O_RDONLY); struct stat st;
        if (fd < 0) continue;
        if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 32) { close(fd); continue; }
        unsigned char *m = mmap(0, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0); close(fd);
        if (m == MAP_FAILED) continue;
        const unsigned char *xml; size_t len; char key[17];
        if (a2x_ent_blob(m, (size_t)st.st_size, &xml, &len)) {
            any = 1;
            if (x) { fwrite(xml, 1, len, stdout); }
            else { a2x_ent_key(xml, len, key); printf("%s %s\n", key, argv[i]); }
        }
        munmap(m, (size_t)st.st_size);
    }
    return any ? 0 : 1;
}
