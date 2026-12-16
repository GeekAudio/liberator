/* loadkc <bundle id>: asks the kernel to start a kernel extension that is already inside a loaded kernel collection
 * (the LoadFromKC request). The Wi-Fi package uses it for its own extensions. Needs root. Exit: 0 done, 1 refused or
 * no host privilege port, 2 usage.
 *
 *   cc -arch x86_64 -o loadkc loadkc.c
 */
#include <mach/mach.h>
#include <mach/kmod.h>
#include <stdio.h>

extern kern_return_t kext_request(host_priv_t host, uint32_t client_log_spec, vm_offset_t request,
                                  mach_msg_type_number_t request_count, vm_offset_t *response,
                                  mach_msg_type_number_t *response_count, vm_offset_t *log_data,
                                  mach_msg_type_number_t *log_count, kern_return_t *op_result);

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: loadkc <bundle id>\n");
        return 2;
    }
    host_priv_t host;
    kern_return_t kr = host_get_special_port(mach_host_self(), HOST_LOCAL_NODE, HOST_PRIV_PORT, &host);
    if (kr) {
        printf("host_priv 0x%x (root?)\n", kr);
        return 1;
    }
    char request[512];
    int n = snprintf(request, sizeof request,
                     "<dict><key>Kext Request Predicate</key><string>LoadFromKC</string>"
                     "<key>Kext Request Arguments</key><dict><key>CFBundleIdentifier</key><string>%s</string></dict></dict>",
                     argv[1]);
    vm_offset_t response = 0, log_data = 0;
    mach_msg_type_number_t response_count = 0, log_count = 0;
    kern_return_t op = 0;
    kr = kext_request(host, 0, (vm_offset_t)request, (mach_msg_type_number_t)(n + 1), &response, &response_count,
                      &log_data, &log_count, &op);
    printf("kext_request kr=0x%x op=0x%x\n", kr, op);
    if (log_count && log_data) printf("log: %.*s\n", (int)log_count, (char *)log_data);
    return kr != 0 || op != 0;
}
