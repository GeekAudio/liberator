/*
 * The display bridge, IOKit side: an IOFramebuffer whose VRAM is the scan-out buffer the DRM side lit
 * (override/src/nmx_fb_bridge.c). WindowServer draws into it and the GPU's display engine scans it out; there is no
 * copy. XRGB8888. The modes are the bridge's table (nmx_fb_modes.h): the one lit mode by default, every mode of the
 * connected outputs when several modes are enabled (boot argument nmxfb_modes=1 or the property "nullmoth-fb-modes"
 * on the GPU). The first connected output's EDID is served to macOS, and a hotplug that changes the table is
 * announced with the connect interrupt so WindowServer asks for the modes again.
 *
 * The IOFramebuffer behaviour (one fixed mode, timing, power acknowledged at once, the colour answers WindowServer
 * asks, a 60 Hz timer as the VBL until the display interrupt is wired) is the same as NMIntelFB's, which met the
 * same WindowServer.
 */
#include <IOKit/IOLib.h>
#include <IOKit/graphics/IOFramebuffer.h>
#include <IOKit/IODeviceMemory.h>
#include <kern/thread_call.h>
#include <libkern/c++/OSBoolean.h>
#include <pexpert/pexpert.h>
#include <sys/errno.h>
#include "nmx_port.h"
#include "nmx_hybrid.h"
#include <IOKit/graphics/IODisplay.h>
#include "nmx_brightness.h"
#include <pexpert/pexpert.h>

#define FBLOG(fmt, ...) IOLog("NullMoth display: " fmt "\n", ##__VA_ARGS__)

static IOPMPowerState kFbPowerStates[2] = {
    { kIOPMPowerStateVersion1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    { kIOPMPowerStateVersion1, kIOPMDeviceUsable, kIOPMPowerOn, kIOPMPowerOn, 0, 0, 0, 0, 0, 0, 0, 0 },
};

/*
 * The panel's brightness as a native macOS control: the slider and the brightness keys reach the GPU's backlight register.
 * AppleBacklightDisplay looks for a framebuffer child named "backlight" that adds the brightness parameters to the display;
 * this is that child. The register work stays in the GPU service (its "nullmoth-backlight-*" properties); this class only
 * maps macOS's 0 to 65535 range to the register's range (nmx_brightness.h) and reads the level back, so what macOS shows is
 * what the hardware took. Behind nmxfb_backlight=1 (or the GPU property "nullmoth-fb-backlight"); a GPU that does not drive
 * its panel's brightness answers the probe with an error and no handler is made.
 */
class NMXBacklightHandler : public IODisplayParameterHandler {
    OSDeclareDefaultStructors(NMXBacklightHandler)
    IOService *fGpu = nullptr;
    uint32_t fPeriod = 0;
    uint32_t fLogical = NMX_BL_LOGICAL_MAX;
    OSDictionary *fParameters = nullptr;
    static const OSSymbol *sBrightnessProbe, *sLinearBrightnessProbe;
public:
    static NMXBacklightHandler *withGpu(IOService *gpu) {
        OSDictionary *ask = OSDictionary::withCapacity(1);
        if (!ask) return nullptr;
        ask->setObject("nullmoth-backlight-probe", kOSBooleanTrue);
        IOReturn r = gpu->setProperties(ask);
        ask->release();
        if (r != kIOReturnSuccess) return nullptr;
        OSNumber *max = OSDynamicCast(OSNumber, gpu->getProperty("nullmoth-backlight-max"));
        OSNumber *lvl = OSDynamicCast(OSNumber, gpu->getProperty("nullmoth-backlight-level"));
        if (!max || max->unsigned32BitValue() == 0) return nullptr;
        NMXBacklightHandler *h = OSTypeAlloc(NMXBacklightHandler);
        if (!h || !h->init()) { OSSafeReleaseNULL(h); return nullptr; }
        h->fGpu = gpu; gpu->retain();
        h->fPeriod = max->unsigned32BitValue();
        if (lvl) h->fLogical = nmx_bl_reg_to_logical(lvl->unsigned32BitValue(), h->fPeriod);
        if (!sBrightnessProbe) sBrightnessProbe = OSSymbol::withCStringNoCopy("brightness-probe");
        if (!sLinearBrightnessProbe) sLinearBrightnessProbe = OSSymbol::withCStringNoCopy("linear-brightness-probe");
        return h;
    }
    void free() override {
        OSSafeReleaseNULL(fGpu);
        OSSafeReleaseNULL(fParameters);
        IODisplayParameterHandler::free();
    }
    bool setDisplay(IODisplay *display) override {
        if (!display) return false;
        OSObject *old = display->copyProperty(gIODisplayParametersKey);
        OSDictionary *cur = OSDynamicCast(OSDictionary, old);
        OSDictionary *params = cur ? OSDictionary::withDictionary(cur) : OSDictionary::withCapacity(2);
        OSSafeReleaseNULL(old);
        if (!params) return false;
        const OSSymbol *keys[4] = { gIODisplayBrightnessKey, gIODisplayLinearBrightnessKey, sBrightnessProbe, sLinearBrightnessProbe };
        for (const OSSymbol *k : keys) {
            IODisplay::addParameter(params, k, 0, NMX_BL_LOGICAL_MAX);
            IODisplay::setParameter(params, k, (SInt32)fLogical);
        }
        display->setProperty(gIODisplayParametersKey, params);
        OSSafeReleaseNULL(fParameters);
        fParameters = params;
        FBLOG("backlight: brightness parameters on %s, level %u/65535", display->getName(), fLogical);
        return true;
    }
    bool doIntegerSet(OSDictionary *, const OSSymbol *name, UInt32 value) override {
        const bool probe = name == sBrightnessProbe || name == sLinearBrightnessProbe;
        if (!probe && name != gIODisplayBrightnessKey && name != gIODisplayLinearBrightnessKey) return false;
        const uint32_t level = value > NMX_BL_LOGICAL_MAX ? NMX_BL_LOGICAL_MAX : value;
        if (probe) return fParameters && IODisplay::setParameter(fParameters,
            name == sBrightnessProbe ? sLinearBrightnessProbe : sBrightnessProbe, (SInt32)level);
        OSDictionary *ask = OSDictionary::withCapacity(1);
        OSNumber *reg = OSNumber::withNumber(nmx_bl_logical_to_reg(level, fPeriod), 32);
        if (!ask || !reg) { OSSafeReleaseNULL(ask); OSSafeReleaseNULL(reg); return false; }
        ask->setObject("nullmoth-backlight-level", reg);
        reg->release();
        IOReturn r = fGpu->setProperties(ask);
        ask->release();
        if (r != kIOReturnSuccess) { FBLOG("backlight: the panel did not take level %u (0x%x)", level, r); return false; }
        /* the GPU service publishes the register as read back; macOS is told that value, not the one it asked for */
        OSNumber *back = OSDynamicCast(OSNumber, fGpu->getProperty("nullmoth-backlight-level"));
        fLogical = back ? nmx_bl_reg_to_logical(back->unsigned32BitValue(), fPeriod) : level;
        if (fParameters) {
            IODisplay::setParameter(fParameters, gIODisplayBrightnessKey, (SInt32)fLogical);
            IODisplay::setParameter(fParameters, gIODisplayLinearBrightnessKey, (SInt32)fLogical);
        }
        return true;
    }
    bool doDataSet(const OSSymbol *, OSData *) override { return false; }
    bool doUpdate() override { return true; }
};
OSDefineMetaClassAndStructors(NMXBacklightHandler, IODisplayParameterHandler)
const OSSymbol *NMXBacklightHandler::sBrightnessProbe = nullptr;
const OSSymbol *NMXBacklightHandler::sLinearBrightnessProbe = nullptr;

class NMXGPUFB : public IOFramebuffer {
    OSDeclareDefaultStructors(NMXGPUFB)
    void *fDev = nullptr;
    nmx_fb_info fInfo = {};
    uint32_t fRefresh16 = 60 << 16;
    uint64_t fFrameNs = 16666667ull;
    struct Irq { IOFBInterruptProc proc = nullptr; OSObject *target = nullptr; void *ref = nullptr; };
    Irq fVbl, fConnect;
    /* fLock guards fCur, fReported and the mode table, EDID and output count in fInfo: changeFire (a thread call)
       rewrites them while WindowServer's threads read them. Held only for copies; nothing blocks under it. */
    IOLock *fLock = nullptr;
    IOItemCount fReported = 1;          /* the mode count last returned by getDisplayModeCount */
    IODisplayModeID fCur = 1;           /* current mode id (1-based position in fInfo.modes) */
    thread_call_t fVblTimer = nullptr;
    thread_call_t fChangeCall = nullptr;
    uint64_t fVblNext = 0;
    volatile bool fStopping = false;
    bool fHdr = false;                  /* nmxfb_hdr=1: HDR metadata and variable refresh are passed to the connector */
    uint32_t fTileIdle = 0, fTileSkip = 0, fTileTicks = 0;   /* tile copy: blanks in a row that found nothing changed; the counters below are cumulative */
    uint64_t fTileNs = 0, fTileSyncs = 0, fTileBands = 0;
    /* One vertical blank of the Tile4 copy: only the 32-row bands that changed are written. After four blanks with nothing
       changed the desktop is idle and the linear buffer is looked at every fourth blank only. The time spent and the bands
       written are published once a second (properties nullmoth-tile-*) so the cost of the copy can be seen. */
    void tileTick() {
        if (fTileIdle >= 4 && ((++fTileSkip) & 3)) return;
        uint64_t t0 = mach_absolute_time(), ns;
        uint32_t bands = 0;
        nmx_fb_tile_sync(fDev, &bands);
        absolutetime_to_nanoseconds(mach_absolute_time() - t0, &ns);
        fTileNs += ns; fTileSyncs++; fTileBands += bands;
        fTileIdle = bands ? 0 : fTileIdle + 1;
        if ((++fTileTicks % 60) == 0) {
            setProperty("nullmoth-tile-copy-ns", fTileNs, 64);
            setProperty("nullmoth-tile-syncs", fTileSyncs, 64);
            setProperty("nullmoth-tile-bands", fTileBands, 64);
        }
    }
    bool fTile = false;                 /* the bridge scans out a Tile4 copy: every vertical blank copies the linear buffer into it */
    bool fGamma = false;                /* nmxfb_gamma=1 or property "nullmoth-fb-gamma" */
    int fSlot = -1;                     /* independent displays: this framebuffer's output slot; -1 = the one shared buffer */
    uint32_t fGen = 0;                  /* the table generation this framebuffer last took */
    NMXBacklightHandler *fBacklight = nullptr;   /* nmxfb_backlight=1: the panel's brightness as a macOS display parameter */
    int fHybrid = 0;   /* boot-arg nmhybrid: this panel belongs to a laptop whose NVIDIA GPU composites (nmx_hybrid.h) */

    static void vblFire(thread_call_param_t p0, thread_call_param_t) {
        NMXGPUFB *me = (NMXGPUFB *)p0;
        if (me->fStopping) return;
        if (me->fTile) me->tileTick();                    /* WindowServer draws into the linear buffer; the display reads the tiled one */
        if (me->fVbl.proc) me->fVbl.proc(me->fVbl.target, me->fVbl.ref);
        uint64_t period;
        nanoseconds_to_absolutetime(me->fFrameNs, &period);
        uint64_t now = mach_absolute_time();
        me->fVblNext = (me->fVblNext && me->fVblNext + period > now) ? me->fVblNext + period : now + period;
        thread_call_enter_delayed(me->fVblTimer, me->fVblNext);
    }

public:
    void enableGamma(bool on) { fGamma = on; }
    void enableHdr(bool on) { fHdr = on; if (on) publishRange(); }
    /* the timing range with the colour and dynamic-range modes the display allows: WindowServer reads
       supportedDynamicRangeModes from it before it offers an HDR option. Published only with nmxfb_hdr=1. */
    void publishRange() {
        static_assert(NMX_ENC_RGB444 == kIORangePixelEncodingRGB444 && NMX_BITS_8 == kIORangeBitsPerColorComponent8 &&
                      NMX_BITS_10 == kIORangeBitsPerColorComponent10 && NMX_COLORIMETRY_SRGB == kIORangeColorimetrysRGB &&
                      NMX_COLORIMETRY_BT2020 == kIORangeColorimetryBT2020 && NMX_RANGE_SDR == kIORangeDynamicRangeSDR &&
                      NMX_RANGE_HDR10 == kIORangeDynamicRangeHDR10, "nmx_hdr.h no longer matches the timing range constants");
        IODisplayTimingRange range;
        bzero(&range, sizeof range);
        IOLockLock(fLock);
        struct nmx_range r = nmx_timing_range(&fInfo.modes, 1, fInfo.format, fInfo.caps.hdr_eotf, fInfo.caps.bt2020);
        const bool vrr = fInfo.caps.vrr_capable;
        IOLockUnlock(fLock);
        range.version = kIOTimingRangeV2;
        range.minPixelClock = r.min_pclk_hz; range.maxPixelClock = r.max_pclk_hz;
        range.supportedSyncFlags = kIORangeSupportsSeparateSyncs | (vrr ? kIORangeSupportsVRR : 0);
        range.supportedSignalLevels = kIORangeSupportsSignal_0700_0300;
        range.minFrameRate = r.min_fps; range.maxFrameRate = r.max_fps;
        range.maxHorizontalTotal = r.max_htotal; range.maxVerticalTotal = r.max_vtotal;
        range.supportedPixelEncoding = r.pixel_encoding; range.supportedBitsPerColorComponent = r.bits;
        range.supportedColorimetryModes = r.colorimetry; range.supportedDynamicRangeModes = r.dynamic_range;
        OSData *d = OSData::withBytes(&range, sizeof range);
        if (d) { setProperty(kIOFBTimingRangeKey, d); d->release(); }
    }
    void setSlot(int slot) { fSlot = slot; }
    int slot() const { return fSlot; }
    /* the output's table or EDID changed (the manager saw a newer generation): take it and tell macOS */
    void changed() { if (fChangeCall && !fStopping) thread_call_enter(fChangeCall); }
    bool initWith(void *dev, const nmx_fb_info &info) {
        if (!init()) return false;
        fLock = IOLockAlloc();
        if (!fLock) return false;
        fDev = dev;
        fInfo = info;
        fCur = info.cur_mode ? (IODisplayModeID)info.cur_mode : 1;
        fReported = info.modes.n ? info.modes.n : 1;
        fGen = info.generation;
        nmx_fb_mode m;
        if (getMode(fCur, &m)) applyRefresh(m);
        return true;
    }

    void free() override {
        if (fLock) { IOLockFree(fLock); fLock = nullptr; }
        IOFramebuffer::free();
    }

    /* the frame rate of the current mode drives the timer that stands in for the vertical blank */
    void applyRefresh(const nmx_fb_mode &m) {
        if (m.refresh_mhz >= 20000 && m.refresh_mhz <= 500000) {
            fRefresh16 = (uint32_t)(((uint64_t)m.refresh_mhz << 16) / 1000);
            fFrameNs = 1000000000000ull / m.refresh_mhz;
        }
    }

    uint32_t defaultId() {
        IOLockLock(fLock);
        uint32_t id = nmx_modes_default_id(&fInfo.modes);
        IOLockUnlock(fLock);
        return id;
    }

    /* a copy of mode 'id' of the current table (the table can change under the caller, so never a pointer into it) */
    bool getMode(IODisplayModeID id, nmx_fb_mode *out) {
        bool ok = false;
        IOLockLock(fLock);
        if (id >= 1 && (uint32_t)id <= fInfo.modes.n) { *out = fInfo.modes.m[id - 1]; ok = true; }
        IOLockUnlock(fLock);
        return ok;
    }

    /* a hotplug changed the table: take the bridge's new state and tell macOS to ask again */
    static void changeFire(thread_call_param_t p0, thread_call_param_t) {
        NMXGPUFB *me = (NMXGPUFB *)p0;
        if (me->fStopping) return;
        nmx_fb_info fresh;
        if (me->fSlot >= 0) {
            if (nmx_fb_out_state(me->fDev, me->fSlot, &fresh) != NMX_SLOT_ACTIVE) return;
        } else if (nmx_fb_refresh(me->fDev, &fresh) != 0) return;
        if (me->fSlot >= 0 && fresh.generation == me->fGen) return;     /* nothing new for this output */
        nmx_fb_mode cur = {};
        IOLockLock(me->fLock);
        /* the buffer (size, pitch, address) never changes; only what a hotplug can change is replaced */
        me->fInfo.modes = fresh.modes;
        me->fInfo.generation = fresh.generation;
        me->fGen = fresh.generation;
        me->fInfo.outputs = fresh.outputs;
        me->fInfo.edid_len = fresh.edid_len;
        bcopy(fresh.edid, me->fInfo.edid, sizeof(me->fInfo.edid));
        me->fInfo.cur_mode = fresh.cur_mode;
        me->fCur = fresh.cur_mode ? (IODisplayModeID)fresh.cur_mode : 1;
        if ((uint32_t)me->fCur <= fresh.modes.n) cur = fresh.modes.m[me->fCur - 1];
        IOLockUnlock(me->fLock);
        if (cur.width) me->applyRefresh(cur);
        FBLOG("outputs changed: %u connected, %u modes", fresh.outputs, fresh.modes.n);
        if (me->fConnect.proc) me->fConnect.proc(me->fConnect.target, me->fConnect.ref);
    }
    static void bridgeChanged(void *arg) {
        NMXGPUFB *me = (NMXGPUFB *)arg;
        if (me->fChangeCall && !me->fStopping) thread_call_enter(me->fChangeCall);
    }

    bool start(IOService *provider) override {
        if (!IOFramebuffer::start(provider)) return false;
        fChangeCall = thread_call_allocate(changeFire, this);
        if (fChangeCall && fSlot < 0) nmx_fb_set_notify(fDev, bridgeChanged, this);
        fVblTimer = thread_call_allocate(vblFire, this);
        if (fVblTimer) {
            uint64_t d;
            clock_interval_to_deadline((uint32_t)(fFrameNs / 1000), kMicrosecondScale, &d);
            fVblNext = d;
            thread_call_enter_delayed(fVblTimer, d);
        }
        registerPowerDriver(this, kFbPowerStates, 2);
        if (fSlot < 0 && nmx_fb_tile_sync(fDev, nullptr) == 0) { fTile = true; FBLOG("scanning out a Tile4 copy of the framebuffer"); }
        nmx_fb_mode cm = {};
        bool cur = getMode(fCur, &cm);
        FBLOG("framebuffer %ux%u at %u.%02u Hz, %u mode%s, %u output%s%s", cur ? cm.width : fInfo.width,
              cur ? cm.height : fInfo.height, fRefresh16 >> 16, ((fRefresh16 & 0xFFFF) * 100) >> 16, fInfo.modes.n,
              fInfo.modes.n == 1 ? "" : "s", fInfo.outputs, fInfo.outputs == 1 ? "" : "s",
              fInfo.edid_len ? ", EDID read" : "");
        /* what the display says it can do; nothing here switches HDR or variable refresh on */
        if (fInfo.caps.valid) {
            setProperty("nullmoth-edid-hdr-eotf", (unsigned long long)fInfo.caps.hdr_eotf, 32);
            setProperty("nullmoth-edid-max-nits", (unsigned long long)fInfo.caps.max_nits, 32);
            setProperty("nullmoth-edid-vrr-min-hz", (unsigned long long)fInfo.caps.vrr_min_hz, 32);
            setProperty("nullmoth-edid-vrr-max-hz", (unsigned long long)fInfo.caps.vrr_max_hz, 32);
            FBLOG("display reports: HDR transfer functions 0x%x, %u nits, BT.2020 %u, vertical range %u-%u Hz%s",
                  fInfo.caps.hdr_eotf, fInfo.caps.max_nits, fInfo.caps.bt2020, fInfo.caps.vrr_min_hz,
                  fInfo.caps.vrr_max_hz, fInfo.caps.vrr_capable ? " (adaptive sync possible)" : "");
        }
        publishBacklight(provider);
        { int lv = 0; const int present = PE_parse_boot_argn("nmhybrid", &lv, sizeof lv);
          fHybrid = nmx_hybrid_level_for_slot(nmx_hybrid_level(present, lv), fSlot);
          if (fHybrid) {
              /* head 4 of the NVIDIA accelerator: frames composited there are copied into this scan-out buffer */
              setProperty("IOFBDependentID", (unsigned long long)NMX_HYBRID_DEPENDENT_ID, 64);
              setProperty("IOFBDependentIndex", (unsigned long long)NMX_HYBRID_DEPENDENT_INDEX, 32);
              setProperty("built-in", kOSBooleanTrue);
              FBLOG("hybrid: provider NMXGPUFB %ux%u pitch %u (CPU-mapped scanout, no VRAM)", fInfo.width, fInfo.height, fInfo.pitch);
          } }
        return true;
    }

    /* the panel belongs to the first framebuffer only; the handler is registered after this framebuffer is up */
    void publishBacklight(IOService *gpu) {
        int on = 0;
        if (!PE_parse_boot_argn("nmxfb_backlight", &on, sizeof on)) {
            OSBoolean *b = gpu ? OSDynamicCast(OSBoolean, gpu->getProperty("nullmoth-fb-backlight")) : nullptr;
            on = b && b->isTrue();
        }
        if (!on || !gpu || fSlot > 0) return;
        fBacklight = NMXBacklightHandler::withGpu(gpu);
        if (!fBacklight) { FBLOG("backlight: this GPU is not driving a panel's brightness; no control published"); return; }
        fBacklight->setName("backlight");
        if (!fBacklight->attach(this)) { OSSafeReleaseNULL(fBacklight); FBLOG("backlight: attach failed"); return; }
        fBacklight->registerService(kIOServiceSynchronous);
    }

    void stop(IOService *provider) override {
        fStopping = true;
        if (fBacklight) { fBacklight->detach(this); OSSafeReleaseNULL(fBacklight); }
        if (fSlot < 0) nmx_fb_set_notify(fDev, nullptr, nullptr);
        if (fChangeCall) {
            thread_call_cancel(fChangeCall);
            while (!thread_call_free(fChangeCall)) { thread_call_cancel(fChangeCall); IOSleep(5); }
            fChangeCall = nullptr;
        }
        /* thread_call_cancel_wait is not exported to kexts: cancel and retry the free until the callback is out */
        if (fVblTimer) {
            thread_call_cancel(fVblTimer);
            while (!thread_call_free(fVblTimer)) { thread_call_cancel(fVblTimer); IOSleep(5); }
            fVblTimer = nullptr;
        }
        IOFramebuffer::stop(provider);
    }

    IOReturn enableController() override { return kIOReturnSuccess; }
    IOReturn callPlatformFunction(const OSSymbol *fn, bool wait, void *p1, void *p2, void *p3, void *p4) override {
        if (fHybrid && fn && fn->isEqualTo(NMX_HYBRID_FN_SCANOUT)) {
            const int rc = nmx_hybrid_scanout_reply(fHybrid, (NMXVramRequest *)p1, fInfo.kva, fInfo.width, fInfo.height, fInfo.pitch);
            return rc == NMX_HYBRID_OK ? kIOReturnSuccess : (rc == NMX_HYBRID_NOT_READY ? kIOReturnNotReady : kIOReturnBadArgument);
        }
        return IOFramebuffer::callPlatformFunction(fn, wait, p1, p2, p3, p4);
    }
    bool isConsoleDevice() override { return fSlot <= 0; }
    IODeviceMemory *getApertureRange(IOPixelAperture aperture) override {
        if (aperture != kIOFBSystemAperture) return nullptr;
        return IODeviceMemory::withRange(fInfo.phys, (IOPhysicalLength)fInfo.pitch * fInfo.height);
    }
    IODeviceMemory *getVRAMRange() override { return IODeviceMemory::withRange(fInfo.phys, fInfo.size); }
    const char *getPixelFormats() override {
        return fInfo.format ? kIO30BitDirectPixels "\0" : IO32BitDirectPixels "\0";
    }
    IOItemCount getDisplayModeCount() override {
        IOLockLock(fLock);
        fReported = fInfo.modes.n ? fInfo.modes.n : 1;
        IOItemCount n = fReported;
        IOLockUnlock(fLock);
        return n;
    }
    /* the caller sized its array from the last count; never write more than that, whatever the table holds now */
    IOReturn getDisplayModes(IODisplayModeID *modes) override {
        IOLockLock(fLock);
        IOItemCount n = fInfo.modes.n ? fInfo.modes.n : 1;
        if (n > fReported) n = fReported;
        IOLockUnlock(fLock);
        for (IOItemCount i = 0; i < n; i++) modes[i] = (IODisplayModeID)(i + 1);
        return kIOReturnSuccess;
    }
    IOReturn getInformationForDisplayMode(IODisplayModeID mode, IODisplayModeInformation *info) override {
        nmx_fb_mode mv;
        const nmx_fb_mode *m = getMode(mode, &mv) ? &mv : nullptr;
        if (!m || !info) return kIOReturnBadArgument;
        bzero(info, sizeof(*info));
        info->nominalWidth = m->width;
        info->nominalHeight = m->height;
        info->refreshRate = (uint32_t)(((uint64_t)m->refresh_mhz << 16) / 1000);
        info->flags = kDisplayModeValidFlag | kDisplayModeSafeFlag;
        /* a scaled entry is a HiDPI backing size: without ValidForHiRes macOS would show it as a plain, blurry resolution */
        if (m->flags & NMX_FB_MODE_SCALED) info->flags |= kDisplayModeNotPresetFlag | kDisplayModeValidForHiResFlag;
        if ((uint32_t)mode == defaultId()) info->flags |= kDisplayModeDefaultFlag;
        return kIOReturnSuccess;
    }
    UInt64 getPixelFormatsForDisplayMode(IODisplayModeID, IOIndex) override { return 0; }
    IOReturn getPixelInformation(IODisplayModeID mode, IOIndex depth, IOPixelAperture aperture,
                                 IOPixelInformation *pi) override {
        nmx_fb_mode mv;
        const nmx_fb_mode *m = getMode(mode, &mv) ? &mv : nullptr;
        if (!m || depth != 0 || aperture != kIOFBSystemAperture || !pi) return kIOReturnUnsupportedMode;
        bzero(pi, sizeof(*pi));
        pi->bytesPerRow = fInfo.pitch;
        pi->bitsPerPixel = 32;
        pi->pixelType = kIORGBDirectPixels;
        pi->componentCount = 3;
        if (fInfo.format) {            /* XRGB2101010 */
            pi->bitsPerComponent = 10;
            pi->componentMasks[0] = 0x3FF00000;
            pi->componentMasks[1] = 0x000FFC00;
            pi->componentMasks[2] = 0x000003FF;
            strlcpy(pi->pixelFormat, kIO30BitDirectPixels, sizeof(pi->pixelFormat));
        } else {
            pi->bitsPerComponent = 8;
            pi->componentMasks[0] = 0x00FF0000;
            pi->componentMasks[1] = 0x0000FF00;
            pi->componentMasks[2] = 0x000000FF;
            strlcpy(pi->pixelFormat, IO32BitDirectPixels, sizeof(pi->pixelFormat));
        }
        pi->activeWidth = m->width;
        pi->activeHeight = m->height;
        return kIOReturnSuccess;
    }
    IOReturn getCurrentDisplayMode(IODisplayModeID *mode, IOIndex *depth) override {
        IOLockLock(fLock); *mode = fCur; IOLockUnlock(fLock); *depth = 0; return kIOReturnSuccess;
    }
    IOReturn getStartupDisplayMode(IODisplayModeID *mode, IOIndex *depth) override {
        *mode = (IODisplayModeID)defaultId(); if (*mode == 0) *mode = 1; *depth = 0; return kIOReturnSuccess;
    }
    /* without a timing, WindowServer shows the display at 0.00 Hz (NMIntelFB) */
    IOReturn getTimingInfoForDisplayMode(IODisplayModeID mode, IOTimingInformation *info) override {
        nmx_fb_mode tv;
        const nmx_fb_mode *t = getMode(mode, &tv) ? &tv : nullptr;
        if (!t || !info) return kIOReturnUnsupportedMode;
        bzero(info, sizeof(*info));
        info->appleTimingID = kIOTimingIDInvalid;
        if (!t->pclk_khz || t->htotal <= t->width || t->vtotal <= t->height) return kIOReturnSuccess;
        IODetailedTimingInformationV2 &d = info->detailedInfo.v2;
        d.pixelClock = d.minPixelClock = d.maxPixelClock = (uint64_t)t->pclk_khz * 1000;
        d.horizontalActive = t->width;
        d.horizontalBlanking = t->htotal - t->width;
        d.horizontalSyncOffset = t->hsync_start > t->width ? t->hsync_start - t->width : 0;
        d.horizontalSyncPulseWidth = t->hsync_end > t->hsync_start ? t->hsync_end - t->hsync_start : 0;
        d.verticalActive = t->height;
        d.verticalBlanking = t->vtotal - t->height;
        d.verticalSyncOffset = t->vsync_start > t->height ? t->vsync_start - t->height : 0;
        d.verticalSyncPulseWidth = t->vsync_end > t->vsync_start ? t->vsync_end - t->vsync_start : 0;
        /* macOS asks for HDR only of a mode that says it can do it: the colour description of the timing */
        static_assert(NMX_ENC_RGB444 == kIOPixelEncodingRGB444 && NMX_BITS_8 == kIOBitsPerColorComponent8 &&
                      NMX_BITS_10 == kIOBitsPerColorComponent10 && NMX_COLORIMETRY_SRGB == kIOColorimetrysRGB &&
                      NMX_COLORIMETRY_BT2020 == kIOColorimetryBT2020 && NMX_RANGE_SDR == kIODynamicRangeSDR &&
                      NMX_RANGE_HDR10 == kIODynamicRangeHDR10, "nmx_hdr.h no longer matches IOGraphicsTypes.h");
        if (fHdr) {
            IOLockLock(fLock);
            nmx_mode_color c = nmx_hdr_mode_color(1, fInfo.format, fInfo.caps.hdr_eotf, fInfo.caps.bt2020);
            IOLockUnlock(fLock);
            d.pixelEncoding = c.encoding;
            d.bitsPerColorComponent = c.bits;
            d.colorimetry = c.colorimetry;
            d.dynamicRange = c.dynamic_range;
        }
        info->flags = kIODetailedTimingValid;
        return kIOReturnSuccess;
    }
    /* another mode of the table: the bridge switches the outputs, the buffer and its pitch stay */
    IOReturn setDisplayMode(IODisplayModeID mode, IOIndex depth) override {
        nmx_fb_mode want;
        if (depth != 0 || !getMode(mode, &want)) return kIOReturnUnsupported;
        if (mode == fCur) return kIOReturnSuccess;
        int err = fSlot >= 0 ? nmx_fb_out_set_mode(fDev, fSlot, (uint32_t)mode) : nmx_fb_set_mode(fDev, (uint32_t)mode);
        if (err) { FBLOG("mode %u not set (%d)", (unsigned)mode, err); return kIOReturnUnsupportedMode; }
        IOLockLock(fLock); fCur = mode; IOLockUnlock(fLock);
        applyRefresh(want);
        return kIOReturnSuccess;
    }
    /* the EDID read by the bridge, 128 bytes a block, so macOS names the display and finds its colour profile */
    bool hasDDCConnect(IOIndex connectIndex) override { return connectIndex == 0 && edidLen() >= 128; }
    uint32_t edidLen() { IOLockLock(fLock); uint32_t n = fInfo.edid_len; IOLockUnlock(fLock); return n; }
    IOReturn getDDCBlock(IOIndex connectIndex, UInt32 blockNumber, IOSelect blockType, IOOptionBits,
                         UInt8 *data, IOByteCount *length) override {
        if (connectIndex != 0 || blockType != kIODDCBlockTypeEDID || !data || !length) return kIOReturnUnsupported;
        /* block numbers start at one */
        /* one lock hold: all of a block comes from one monitor's EDID */
        IOReturn r = kIOReturnBadArgument;
        IOLockLock(fLock);
        if (blockNumber >= 1 && blockNumber * 128 <= fInfo.edid_len && blockNumber * 128 <= sizeof(fInfo.edid)) {
            IOByteCount n = *length < 128 ? *length : 128;
            bcopy(fInfo.edid + (blockNumber - 1) * 128, data, n);
            *length = n;
            r = kIOReturnSuccess;
        }
        IOLockUnlock(fLock);
        return r;
    }
    IOItemCount getConnectionCount() override { return 1; }
    IOReturn registerForInterruptType(IOSelect type, IOFBInterruptProc proc, OSObject *target, void *ref,
                                      void **iref) override {
        if (type == kIOFBVBLInterruptType) { fVbl = { proc, target, ref }; if (iref) *iref = &fVbl; return kIOReturnSuccess; }
        if (type == kIOFBConnectInterruptType) { fConnect = { proc, target, ref }; if (iref) *iref = &fConnect; return kIOReturnSuccess; }
        return kIOReturnUnsupported;
    }
    IOReturn unregisterInterrupt(void *) override { return kIOReturnSuccess; }
    IOReturn setInterruptState(void *, UInt32) override { return kIOReturnSuccess; }
    /* with nmxfb_gamma=1 the ramps go to the CRTCs' gamma LUTs; without it they are accepted and ignored, as before */
    IOReturn applyGamma(UInt32 channels, UInt32 count, UInt32 width, void *data) {
        if (!fGamma || !data) return kIOReturnSuccess;
        int err = fSlot >= 0 ? nmx_fb_out_set_gamma(fDev, fSlot, data, channels, count, width)
                             : nmx_fb_set_gamma(fDev, data, channels, count, width);
        if (err == 0) return kIOReturnSuccess;
        if (err == EINVAL) return kIOReturnBadArgument;
        return kIOReturnSuccess;        /* no LUT on this CRTC: nothing to apply, nothing to complain about */
    }
    IOReturn setGammaTable(UInt32 channels, UInt32 count, UInt32 width, void *data) override {
        return applyGamma(channels, count, width, data);
    }
    IOReturn setGammaTable(UInt32 channels, UInt32 count, UInt32 width, void *data, bool) override {
        return applyGamma(channels, count, width, data);
    }
    IOReturn setCLUTWithEntries(IOColorEntry *, UInt32, UInt32, IOOptionBits) override { return kIOReturnSuccess; }
    IOReturn setApertureEnable(IOPixelAperture, IOOptionBits) override { return kIOReturnSuccess; }
    IOReturn setStartupDisplayMode(IODisplayModeID, IOIndex) override { return kIOReturnSuccess; }
    /* power acknowledged at once; left to IOFramebuffer it waits on a shared thread (NVRMFB) */
    IOReturn setPowerState(unsigned long ordinal, IOService *) override {
        handleEvent(ordinal ? kIOFBNotifyDidPowerOn : kIOFBNotifyWillPowerOff);
        return kIOPMAckImplied;
    }
    IOReturn setAttribute(IOSelect attribute, uintptr_t value) override {
        if (attribute == kIOWindowServerActiveAttribute) return kIOReturnSuccess;
        if (attribute == kIOPowerAttribute) {
            /* display sleep turns the outputs off; wake lights them again with the same buffer */
            if (fDev) nmx_fb_power(fDev, value != 0);
            if (value) {
                IOReturn r = IOFramebuffer::setAttribute(attribute, value);
                handleEvent(kIOFBNotifyDidPowerOn);
                return r == kIOReturnUnsupported ? kIOReturnSuccess : r;
            }
            handleEvent(kIOFBNotifyWillPowerOff);
            IOReturn r = IOFramebuffer::setAttribute(attribute, value);
            return r == kIOReturnUnsupported ? kIOReturnSuccess : r;
        }
        return IOFramebuffer::setAttribute(attribute, value);
    }
    IOReturn setAttributeForConnection(IOIndex idx, IOSelect attribute, uintptr_t value) override {
        if (fHdr && idx == 0) {
            if (attribute == kIOFBHDRMetaDataAttribute) {
                nmx_hdr_meta meta;
                int r = 1;
                if (value) {
                    const IOFBHDRMetaDataV1 *m = (const IOFBHDRMetaDataV1 *)value;
                    uint16_t v[12] = { m->displayPrimary_X0, m->displayPrimary_Y0, m->displayPrimary_X1, m->displayPrimary_Y1,
                                       m->displayPrimary_X2, m->displayPrimary_Y2, m->displayPrimary_X, m->displayPrimary_Y,
                                       m->desiredLuminance_Max, m->desiredLuminance_Min, m->desiredLightLevel_Avg,
                                       m->desiredLightLevel_Max };
                    r = nmx_hdr_from_mac(v, &meta);
                }
                if (r < 0) return kIOReturnBadArgument;
                int err = fSlot >= 0 ? nmx_fb_set_hdr(fDev, fSlot, r == 0 ? &meta : nullptr)
                                     : nmx_fb_set_hdr(fDev, -1, r == 0 ? &meta : nullptr);
                FBLOG("HDR metadata %s (%d)", r == 0 ? "set" : "cleared", err);
                return err == 0 ? kIOReturnSuccess : kIOReturnUnsupported;
            }
            if (attribute == kIOFBVariableRefreshRate) {
                int err = nmx_fb_set_vrr(fDev, fSlot >= 0 ? fSlot : -1, value != 0);
                FBLOG("variable refresh %s (%d)", value ? "on" : "off", err);
                return err == 0 ? kIOReturnSuccess : kIOReturnUnsupported;
            }
        }
        switch (attribute) {
        case kConnectionPower: case kConnectionColorModesSupported: case kConnectionColorDepthsSupported:
        case kConnectionControllerColorDepth: case kConnectionControllerDepthsSupported: case kConnectionColorMode:
        case kConnectionDisplayFlags: case kConnectionFlags:
            return kIOReturnSuccess;
        default:
            return IOFramebuffer::setAttributeForConnection(idx, attribute, value);
        }
    }
    IOReturn connectFlags(IOIndex, IODisplayModeID, IOOptionBits *flags) override {
        if (flags) *flags = kDisplayModeValidFlag | kDisplayModeSafeFlag | kDisplayModeDefaultFlag;
        return kIOReturnSuccess;
    }
    IOReturn getAttribute(IOSelect attribute, uintptr_t *value) override {
        if (attribute == kIOWindowServerActiveAttribute) { if (value) *value = 1; return kIOReturnSuccess; }
        return IOFramebuffer::getAttribute(attribute, value);
    }
    IOReturn getAttributeForConnection(IOIndex idx, IOSelect attr, uintptr_t *value) override {
        if (idx != 0 || !value) return kIOReturnBadArgument;
        switch (attr) {
        case kConnectionEnable: case kConnectionCheckEnable: *value = 1; return kIOReturnSuccess;
        case kConnectionSupportsHLDDCSense: return edidLen() >= 128 ? kIOReturnSuccess : kIOReturnUnsupported;
        case kConnectionColorModesSupported: case kConnectionColorMode: *value = 0x00000001; return kIOReturnSuccess;
        case kConnectionColorDepthsSupported: case kConnectionControllerColorDepth: case kConnectionControllerDepthsSupported:
            *value = 0x00000002; return kIOReturnSuccess;
        default: return IOFramebuffer::getAttributeForConnection(idx, attr, value);
        }
    }
};
OSDefineMetaClassAndStructors(NMXGPUFB, IOFramebuffer)

/*
 * Independent displays (nmxfb_outputs=1 or the property "nullmoth-fb-outputs"): one NMXGPUFB per lit output, each with its
 * own buffer, so macOS sees an extended desktop. The manager keeps the set of framebuffers equal to the bridge's active
 * slots: a plugged output gets a new framebuffer, an unplugged one's is terminated before the bridge frees its buffer.
 */
struct OutMgr {
    void *dev = nullptr;
    IOService *gpu = nullptr;
    NMXGPUFB *fb[NMX_FB_MAXOUT] = {};
    thread_call_t call = nullptr;
    volatile bool stopping = false;
    bool gamma = false;
    bool hdr = false;
};
static OutMgr g_mgr[2];

static OutMgr *mgrOf(void *dev)
{
    for (auto &m : g_mgr) if (m.dev == dev) return &m;
    return nullptr;
}

static IOService *mgrReconcile(OutMgr *m)
{
    IOService *first = nullptr;
    for (int sl = 0; sl < NMX_FB_MAXOUT && !m->stopping; sl++) {
        nmx_fb_info info;
        int st = nmx_fb_out_state(m->dev, sl, &info);
        if (st == NMX_SLOT_ACTIVE && !m->fb[sl]) {
            NMXGPUFB *fb = OSTypeAlloc(NMXGPUFB);
            if (fb) { fb->setSlot(sl); fb->enableGamma(m->gamma); fb->enableHdr(m->hdr); }
            if (fb == nullptr || !fb->initWith(m->dev, info) || !fb->attach(m->gpu) || !fb->start(m->gpu)) {
                if (fb) { fb->detach(m->gpu); fb->release(); }
                FBLOG("output %d: no framebuffer", sl);
                continue;
            }
            fb->registerService();
            m->fb[sl] = fb;
            FBLOG("output %d published", sl);
        } else if (st == NMX_SLOT_ACTIVE && m->fb[sl]) {
            m->fb[sl]->changed();
        } else if (st == NMX_SLOT_DRAINING) {
            if (m->fb[sl]) {
                m->fb[sl]->terminate(kIOServiceSynchronous);
                m->fb[sl]->release();
                m->fb[sl] = nullptr;
                FBLOG("output %d removed", sl);
            }
            nmx_fb_out_release(m->dev, sl);
        }
        if (!first && m->fb[sl]) first = m->fb[sl];
    }
    return first;
}

static void mgrFire(thread_call_param_t p0, thread_call_param_t) { OutMgr *m = (OutMgr *)p0; if (!m->stopping) mgrReconcile(m); }
static void mgrNotify(void *arg) { OutMgr *m = (OutMgr *)arg; if (m->call && !m->stopping) thread_call_enter(m->call); }

/* lights the device's outputs and publishes them under 'gpu'; nullptr when there is nothing to show (reason logged) */
IOService *nmx_fb_publish(IOService *gpu, void *dev)
{
    nmx_fb_info info;
    int multi = 0;
    if (!PE_parse_boot_argn("nmxfb_modes", &multi, sizeof(multi))) {
        OSBoolean *b = OSDynamicCast(OSBoolean, gpu->getProperty("nullmoth-fb-modes"));
        multi = b && b->isTrue();
    }
    nmx_fb_options(multi != 0);
    int hdr = 0;
    if (!PE_parse_boot_argn("nmxfb_hdr", &hdr, sizeof(hdr))) {
        OSBoolean *h = OSDynamicCast(OSBoolean, gpu->getProperty("nullmoth-fb-hdr"));
        hdr = h && h->isTrue();
    }
    nmx_fb_hdr_options(hdr != 0);
    int hidpi = 0;
    if (!PE_parse_boot_argn("nmxfb_hidpi", &hidpi, sizeof(hidpi))) {
        OSBoolean *h = OSDynamicCast(OSBoolean, gpu->getProperty("nullmoth-fb-hidpi"));
        hidpi = h && h->isTrue();
    }
    nmx_fb_hidpi_options(hidpi != 0);
    int tile = 0;
    if (!PE_parse_boot_argn("nmxfb_tile", &tile, sizeof(tile))) {
        OSBoolean *t = OSDynamicCast(OSBoolean, gpu->getProperty("nullmoth-fb-tile"));
        tile = t && t->isTrue();
    }
    nmx_fb_tile_options(tile != 0);
    int gamma = 0;
    if (!PE_parse_boot_argn("nmxfb_gamma", &gamma, sizeof(gamma))) {
        OSBoolean *g = OSDynamicCast(OSBoolean, gpu->getProperty("nullmoth-fb-gamma"));
        gamma = g && g->isTrue();
    }
    int outs = 0;
    if (!PE_parse_boot_argn("nmxfb_outputs", &outs, sizeof(outs))) {
        OSBoolean *o = OSDynamicCast(OSBoolean, gpu->getProperty("nullmoth-fb-outputs"));
        outs = o && o->isTrue();
    }
    if (outs) {
        OutMgr *m = nullptr;
        for (auto &x : g_mgr) if (!x.dev) { m = &x; break; }
        nmx_fb_output_options(1);
        int n = m ? nmx_fb_open_outputs(dev) : -1;
        if (n > 0) {
            m->dev = dev; m->gpu = gpu; m->gamma = gamma != 0; m->hdr = hdr != 0; m->stopping = false;
            m->call = thread_call_allocate(mgrFire, m);
            IOService *first = mgrReconcile(m);
            if (m->call) nmx_fb_set_notify(dev, mgrNotify, m);
            if (first) return first;
            /* the bridge has lit the outputs but no framebuffer could be made for any of them; its client lives until the
               driver detaches, so there is no second try with one shared buffer here */
            FBLOG("no output could be published");
            nmx_fb_set_notify(dev, nullptr, nullptr);
            m->stopping = true;
            if (m->call) { thread_call_cancel(m->call); while (!thread_call_free(m->call)) { thread_call_cancel(m->call); IOSleep(5); } }
            m->call = nullptr; m->dev = nullptr;
            nmx_fb_close(dev);
            return nullptr;
        } else {
            FBLOG("independent outputs not available (%d); using one shared buffer", n);
        }
        nmx_fb_output_options(0);
    }
    int err = nmx_fb_open(dev, &info);
    if (err || !info.ok) {
        FBLOG("no framebuffer (%d)", err);
        return nullptr;
    }
    NMXGPUFB *fb = OSTypeAlloc(NMXGPUFB);
    if (fb) { fb->enableGamma(gamma != 0); fb->enableHdr(hdr != 0); }
    if (fb == nullptr || !fb->initWith(dev, info) || !fb->attach(gpu)) {
        OSSafeReleaseNULL(fb);
        nmx_fb_close(dev);
        return nullptr;
    }
    if (!fb->start(gpu)) {
        fb->detach(gpu);
        fb->release();
        nmx_fb_close(dev);
        return nullptr;
    }
    fb->registerService();
    return fb;
}

void nmx_fb_unpublish(IOService *fbsvc, IOService *gpu, void *dev)
{
    if (fbsvc == nullptr)
        return;
    if (OutMgr *m = mgrOf(dev)) {
        m->stopping = true;
        nmx_fb_set_notify(dev, nullptr, nullptr);       /* returns only when no notification is running */
        if (m->call) { thread_call_cancel(m->call); while (!thread_call_free(m->call)) { thread_call_cancel(m->call); IOSleep(5); } }
        m->call = nullptr;
        for (int sl = 0; sl < NMX_FB_MAXOUT; sl++)
            if (m->fb[sl]) { m->fb[sl]->terminate(kIOServiceSynchronous); m->fb[sl]->release(); m->fb[sl] = nullptr; }
        m->dev = nullptr; m->gpu = nullptr;
        nmx_fb_close(dev);
        return;
    }
    fbsvc->terminate(kIOServiceSynchronous);
    fbsvc->release();
    nmx_fb_close(dev);
}
