/* a2xresp <pid> <version>: has the Quarantine policy build a program's responsibility record again, from the identity
 * the program has just adopted. The interpreter's host starts it right after it adopts an identity and waits for it,
 * so its own code never runs with the old record (source/interp/host.c). Exit: 0 done, 1 the policy refused, 2 usage.
 *
 *   cc -arch x86_64 -O1 -fno-stack-protector -o a2xresp a2xresp.c
 */
#include <stdint.h>
#include <stdlib.h>

int __mac_syscall(const char *policy, int call, void *arg);

int main(int argc, char **argv) {
    if (argc != 3) return 2;
    uint64_t args[2];
    args[0] = strtoull(argv[1], NULL, 10);
    args[1] = strtoull(argv[2], NULL, 10);
    return __mac_syscall("Quarantine", 183, args) != 0;
}
