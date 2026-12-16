#include <dlfcn.h>
#include <libgen.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nmx_vkctx.h"

struct nmx_vkctx {
    void *lib;
    PFN_vkGetInstanceProcAddr gipa;
    PFN_vkGetDeviceProcAddr gdpa;
    VkInstance inst;
    PFN_vkDestroyInstance destroy_inst;
    PFN_vkDestroyDevice destroy_dev;
    struct nmx_vkfns fn;
    struct nmx_vkdev dv;
    unsigned codecs;
    void *icd_lib[2];
    int nicd;
    VkDirectDriverLoadingInfoLUNARG direct[2];
    VkDirectDriverLoadingListLUNARG list;
};

const struct nmx_vkfns *nmx_vkctx_fns(const struct nmx_vkctx *c) { return &c->fn; }
const struct nmx_vkdev *nmx_vkctx_dev(const struct nmx_vkctx *c) { return &c->dv; }
unsigned nmx_vkctx_codecs(const struct nmx_vkctx *c) { return c->codecs; }

void nmx_vkctx_close(struct nmx_vkctx *c)
{
    if (!c)
        return;
    if (c->dv.dev && c->destroy_dev)
        c->destroy_dev(c->dv.dev, 0);
    if (c->inst && c->destroy_inst)
        c->destroy_inst(c->inst, 0);
    if (c->lib)
        dlclose(c->lib);
    for (int n = 0; n < c->nicd; n++)
        dlclose(c->icd_lib[n]);
    free(c);
}

static PFN_vkVoidFunction resolve_dev(void *ctx, const char *name)
{
    struct nmx_vkctx *c = ctx;

    return c->gdpa(c->dv.dev, name);
}

/* the instance-level entry points the table also holds */
static void instance_fns(struct nmx_vkctx *c)
{
#define I(n) c->fn.n = (PFN_vk##n)c->gipa(c->inst, "vk" #n)
    I(GetPhysicalDeviceVideoCapabilitiesKHR); I(GetPhysicalDeviceVideoFormatPropertiesKHR); I(GetPhysicalDeviceMemoryProperties);
#undef I
}

int nmx_vkctx_open(struct nmx_vkctx **out, const char *loader_path)
{
    struct nmx_vkctx *c = calloc(1, sizeof(*c));
    VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO };
    VkInstanceCreateInfo ici = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
    PFN_vkCreateInstance create_inst;
    PFN_vkEnumeratePhysicalDevices enum_pd;
    PFN_vkGetPhysicalDeviceQueueFamilyProperties qfp;
    PFN_vkEnumerateDeviceExtensionProperties enum_ext;
    PFN_vkCreateDevice create_dev;
    VkPhysicalDevice pds[8];
    uint32_t npd = 8, i;
    int rc = NMX_VKDEC_EUNSUPPORTED;

    *out = 0;
    if (!c)
        return NMX_VKDEC_ENOMEM;
    if (loader_path) {
        c->lib = dlopen(loader_path, RTLD_NOW | RTLD_LOCAL);
    } else {   /* beside this library's package (gpu-userland/video -> gpu-userland/lib), the installed place, then the dynamic loader's path */
        Dl_info di;
        char p[1100];

        if (dladdr((const void *)nmx_vkctx_open, &di) && di.dli_fname) {
            char d[1024];

            strlcpy(d, di.dli_fname, sizeof d);
            snprintf(p, sizeof p, "%s/../libvulkan.1.dylib", dirname(d));
            c->lib = dlopen(p, RTLD_NOW | RTLD_LOCAL);
        }
        if (!c->lib)
            c->lib = dlopen("/Library/NullMoth/gpu-userland/libvulkan.1.dylib", RTLD_NOW | RTLD_LOCAL);
        if (!c->lib)
            c->lib = dlopen("/Library/GPUBundles/nvmtl/libvulkan.1.dylib", RTLD_NOW | RTLD_LOCAL);
        if (!c->lib)
            c->lib = dlopen("libvulkan.1.dylib", RTLD_NOW | RTLD_LOCAL);
    }
    if (!c->lib)
        goto fail;
    c->gipa = (PFN_vkGetInstanceProcAddr)dlsym(c->lib, "vkGetInstanceProcAddr");
    if (!c->gipa)
        goto fail;
    create_inst = (PFN_vkCreateInstance)c->gipa(0, "vkCreateInstance");
    if (!create_inst)
        goto fail;
    app.pApplicationName = "nmx-video";
    app.apiVersion = VK_MAKE_API_VERSION(0, 1, 3, 0);
    ici.pApplicationInfo = &app;
    /* VideoToolbox decoders run inside the application, so this must not touch its environment (VK_DRIVER_FILES would change the application's
       own Vulkan for good). The drivers beside the loader are handed over directly (VK_LUNARG_direct_driver_loading), exclusively: this instance
       sees them and nothing else, and the application's loaders are left alone. */
    {
        Dl_info li;
        void *g = dlsym(c->lib, "vkGetInstanceProcAddr");
        static const char *const names[2] = { "libvulkan_radeon.dylib", "libvulkan_intel.dylib" };
        int n;

        if (g && dladdr(g, &li) && li.dli_fname) {
            char dd[1024], p[1100];
            const char *dir;

            strlcpy(dd, li.dli_fname, sizeof dd);
            dir = dirname(dd);
            for (n = 0; n < 2; n++) {
                void *h;
                PFN_vkGetInstanceProcAddrLUNARG f;

                snprintf(p, sizeof p, "%s/%s", dir, names[n]);
                h = dlopen(p, RTLD_NOW | RTLD_LOCAL);
                f = h ? (PFN_vkGetInstanceProcAddrLUNARG)dlsym(h, "vk_icdGetInstanceProcAddr") : 0;
                if (f) {
                    c->icd_lib[c->nicd] = h;
                    c->direct[c->nicd].sType = VK_STRUCTURE_TYPE_DIRECT_DRIVER_LOADING_INFO_LUNARG;
                    c->direct[c->nicd].pfnGetInstanceProcAddr = f;
                    c->nicd++;
                } else if (h) {
                    dlclose(h);
                }
            }
        }
        if (c->nicd) {
            static const char *const ext[1] = { VK_LUNARG_DIRECT_DRIVER_LOADING_EXTENSION_NAME };

            c->list.sType = VK_STRUCTURE_TYPE_DIRECT_DRIVER_LOADING_LIST_LUNARG;
            c->list.mode = VK_DIRECT_DRIVER_LOADING_MODE_EXCLUSIVE_LUNARG;
            c->list.driverCount = (uint32_t)c->nicd;
            c->list.pDrivers = c->direct;
            ici.pNext = &c->list;
            ici.enabledExtensionCount = 1;
            ici.ppEnabledExtensionNames = ext;
        }
    }
    {
        VkResult ir = create_inst(&ici, 0, &c->inst);

        if (ir != VK_SUCCESS) {
            if (getenv("NMXVT_LOG"))
                fprintf(stderr, "nmxvt: vkCreateInstance failed (%d) with %d direct drivers\n", (int)ir, c->nicd);
            rc = NMX_VKDEC_EVULKAN;
            goto fail;
        }
    }
    c->destroy_inst = (PFN_vkDestroyInstance)c->gipa(c->inst, "vkDestroyInstance");
    enum_pd = (PFN_vkEnumeratePhysicalDevices)c->gipa(c->inst, "vkEnumeratePhysicalDevices");
    qfp = (PFN_vkGetPhysicalDeviceQueueFamilyProperties)c->gipa(c->inst, "vkGetPhysicalDeviceQueueFamilyProperties");
    enum_ext = (PFN_vkEnumerateDeviceExtensionProperties)c->gipa(c->inst, "vkEnumerateDeviceExtensionProperties");
    create_dev = (PFN_vkCreateDevice)c->gipa(c->inst, "vkCreateDevice");
    c->gdpa = (PFN_vkGetDeviceProcAddr)c->gipa(c->inst, "vkGetDeviceProcAddr");
    if (!enum_pd || !qfp || !enum_ext || !create_dev || !c->gdpa || enum_pd(c->inst, &npd, pds) < 0)
        goto fail;
    instance_fns(c);

    for (i = 0; i < npd; i++) {
        VkQueueFamilyProperties qp[16];
        uint32_t nq = 16, nx = 0, k, dfam, cfam;
        VkExtensionProperties *xp;
        const char *want[10];
        uint32_t nw = 0;
        unsigned codecs = 0;
        float prio = 1.0f;
        VkDeviceQueueCreateInfo qci[2];
        VkPhysicalDeviceVulkan13Features f13 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES };
        VkDeviceCreateInfo dci = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };

        qfp(pds[i], &nq, qp);
        if (nmx_vk_pick_queues(qp, nq, &dfam, &cfam))
            continue;
        enum_ext(pds[i], 0, &nx, 0);
        xp = calloc(nx ? nx : 1, sizeof(*xp));
        if (!xp)
            continue;
        enum_ext(pds[i], 0, &nx, xp);
        for (k = 0; k < nx; k++) {
            if (!strcmp(xp[k].extensionName, VK_KHR_VIDEO_DECODE_AV1_EXTENSION_NAME)) codecs |= 1;
            if (!strcmp(xp[k].extensionName, VK_KHR_VIDEO_DECODE_VP9_EXTENSION_NAME)) codecs |= 2;
            if (!strcmp(xp[k].extensionName, VK_KHR_VIDEO_DECODE_H264_EXTENSION_NAME)) codecs |= 4;
            if (!strcmp(xp[k].extensionName, VK_KHR_VIDEO_DECODE_H265_EXTENSION_NAME)) codecs |= 8;
        }
        free(xp);
        if (!codecs)
            continue;
        want[nw++] = VK_KHR_VIDEO_QUEUE_EXTENSION_NAME;
        want[nw++] = VK_KHR_VIDEO_DECODE_QUEUE_EXTENSION_NAME;
        if (codecs & 1) want[nw++] = VK_KHR_VIDEO_DECODE_AV1_EXTENSION_NAME;
        if (codecs & 2) want[nw++] = VK_KHR_VIDEO_DECODE_VP9_EXTENSION_NAME;
        if (codecs & 4) want[nw++] = VK_KHR_VIDEO_DECODE_H264_EXTENSION_NAME;
        if (codecs & 8) want[nw++] = VK_KHR_VIDEO_DECODE_H265_EXTENSION_NAME;
        f13.synchronization2 = VK_TRUE;
        memset(qci, 0, sizeof qci);
        qci[0].sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        qci[0].queueFamilyIndex = dfam; qci[0].queueCount = 1; qci[0].pQueuePriorities = &prio;
        qci[1] = qci[0];
        qci[1].queueFamilyIndex = cfam;
        dci.pNext = &f13;
        dci.queueCreateInfoCount = dfam == cfam ? 1 : 2;
        dci.pQueueCreateInfos = qci;
        dci.enabledExtensionCount = nw;
        dci.ppEnabledExtensionNames = want;
        if (create_dev(pds[i], &dci, 0, &c->dv.dev) != VK_SUCCESS)
            continue;
        c->dv.phys = pds[i];
        c->dv.decode_family = dfam;
        c->dv.copy_family = cfam;
        c->codecs = codecs;
        break;
    }
    if (!c->dv.dev)
        goto fail;
    c->destroy_dev = (PFN_vkDestroyDevice)c->gdpa(c->dv.dev, "vkDestroyDevice");
    {
        PFN_vkGetDeviceQueue gdq = (PFN_vkGetDeviceQueue)c->gdpa(c->dv.dev, "vkGetDeviceQueue");

        if (!gdq)
            goto fail;
        gdq(c->dv.dev, c->dv.decode_family, 0, &c->dv.decode_queue);
        gdq(c->dv.dev, c->dv.copy_family, 0, &c->dv.copy_queue);
    }
    {
        /* the device-level table: the instance-level entries stay as resolved above */
        PFN_vkVoidFunction (*r)(void *, const char *) = resolve_dev;
        struct nmx_vkfns keep = c->fn;
        int missing = nmx_vkfns_load(&c->fn, r, c);

        c->fn.GetPhysicalDeviceVideoCapabilitiesKHR = keep.GetPhysicalDeviceVideoCapabilitiesKHR;
        c->fn.GetPhysicalDeviceVideoFormatPropertiesKHR = keep.GetPhysicalDeviceVideoFormatPropertiesKHR;
        c->fn.GetPhysicalDeviceMemoryProperties = keep.GetPhysicalDeviceMemoryProperties;
        /* the three physical-device entries are not device functions: they account for the unresolved count */
        if (missing > 3)
            goto fail;
    }
    *out = c;
    return 0;
fail:
    nmx_vkctx_close(c);
    return rc;
}
