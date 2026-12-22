/* abi_vproc.c - vproc_swap_integer(vproc, key, inval, outval).
   A daemon asks launchd whether it is a launchd job (key VPROC_GSK_IS_MANAGED, read only). launchd identifies the
   asker by pid and pidversion. A program that runs through this host was started by launchd and then exec'd once more
   (launcher -> host), which gives the process a new pidversion, so launchd answers 0. airportd treats 0 as "started by
   hand": it takes its factory-station branch and main returns 1, so the Wi-Fi service never runs. Measured in the VM
   with one probe started by launchd: native x86 answers 1, the same program through this host 0, with the same
   XPC_SERVICE_NAME and executable path.
   So when launchd says 0 to a process that is visibly its job - its parent is launchd and launchd gave it a service
   name (a shell started from Terminal carries XPC_SERVICE_NAME=0) - the answer is 1, as it is on the platform the
   program was built for. Every other key and every other answer goes through unchanged. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
void __arm2x86_abi_vproc_vproc_swap_integer(void) {
    static void *(*f)(void *, int, int64_t *, int64_t *);
    if (!f) f = (void *(*)(void *, int, int64_t *, int64_t *))a2x_need("vproc_swap_integer");
    void *vp = (void *)A2X_RX(0); const int key = (int)A2X_RX(1);
    int64_t *in = (int64_t *)A2X_RX(2); int64_t *out = (int64_t *)A2X_RX(3);
    void *r = f(vp, key, in, out);
    if (key == 5 /* VPROC_GSK_IS_MANAGED */ && !in && out && !r && *out == 0 && getppid() == 1) {
        const char *sn = getenv("XPC_SERVICE_NAME");
        if (sn && *sn && strcmp(sn, "0") != 0) *out = 1;
    }
    A2X_RX(0) = (uint64_t)(uintptr_t)r;
}
