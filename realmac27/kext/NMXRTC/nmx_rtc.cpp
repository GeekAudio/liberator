/* NMXRTC: the real-time clock driver for a PC (ACPI PNP0B00, the AT CMOS clock at I/O ports 0x70 and 0x71).
   Written from the MC146818 data sheet and the ACPI specification, from the public IORTC and power-management
   interfaces of the kernel headers, and from the RTC RAM layout published under a BSD licence in
   acidanthera/OpenCorePkg (Include/Apple/IndustryStandard/AppleRtc.h). It publishes the "IORTC" resource the kernel
   waits for at start-up, keeps the wall clock in UTC, keeps the hibernation variables where the boot loader reads
   them, and programs the clock's wake alarm before sleep.

   Not provided, on purpose: a user client for the RTC RAM. The selector numbers an Apple tool would call are not in any
   public header, so a client written here would have no caller; the RAM is reached by the kernel's own paths below.
   Wake from the alarm also needs the platform to leave the RTC wake enable (PM1_EN.RTC_EN) armed; this driver has no
   access to the ACPI fixed registers and does not change it. */
#include <IOKit/IOService.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/IODeviceMemory.h>
/* The macOS 27 SDK's IOPM.h dropped these three typedefs that its RootDomain.h still uses; the same typedef twice is
   allowed, so they are repeated here with the types xnu gives them. */
typedef uint64_t IOPMDriverAssertionID;
typedef uint64_t IOPMDriverAssertionType;
typedef uint32_t IOPMDriverAssertionLevel;
#include <IOKit/pwr_mgt/RootDomain.h>
#include <IOKit/pwr_mgt/IOPM.h>
#include <IOKit/rtc/IORTCController.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSSymbol.h>
#include <pexpert/pexpert.h>
#include "nmx_rtc_calc.h"

#define RTC_INDEX 0x70
#define RTC_DATA  0x71
#define RTC_EXT_INDEX 0x72      /* the second 128 bytes (RAM offsets 0x80..0xFF) */
#define RTC_EXT_DATA  0x73
#define REG_SEC 0x00
#define REG_MIN 0x02
#define REG_HOUR 0x04
#define REG_DAY 0x07
#define REG_MON 0x08
#define REG_YEAR 0x09
#define REG_A 0x0a
#define REG_B 0x0b
#define REG_C 0x0c
#define REG_D 0x0d
#define REG_CENTURY 0x32
#define A_UIP 0x80
#define B_SET 0x80
#define B_PIE 0x40
#define B_AIE 0x20
#define B_UIE 0x10
#define D_VRT 0x80

#define kNMXHibernateRTCVariablesKey "IOHibernateRTCVariables"   /* the property the kernel sets before hibernating */
#define kNMXSleepServiceWakeKey "SleepServiceWakeCalendarKey"

static inline void outb(uint16_t port, uint8_t v) { __asm__ volatile("outb %0, %1" : : "a"(v), "Nd"(port)); }
static inline uint8_t inb(uint16_t port) { uint8_t v; __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port)); return v; }

enum { kWakeCalendar = 0, kWakeMaintenance, kWakeSleepService, kWakeRelative, kWakeSlots };

class NMXRTC : public IORTC {
    OSDeclareDefaultStructors(NMXRTC);

public:
    virtual bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
    virtual void stop(IOService *provider) APPLE_KEXT_OVERRIDE;
    virtual IOReturn setPowerState(unsigned long state, IOService *whatDevice) APPLE_KEXT_OVERRIDE;
    virtual long getGMTTimeOfDay(void) APPLE_KEXT_OVERRIDE;
    virtual void setGMTTimeOfDay(long secs) APPLE_KEXT_OVERRIDE;
    virtual void setAlarmEnable(IOOptionBits message) APPLE_KEXT_OVERRIDE;

private:
    IOSimpleLock *fLock;
    bool fBank1;                         /* RAM offsets 0x80..0xFF are reachable through ports 0x72/0x73 */
    int64_t fWake[kWakeSlots];           /* requested wake times, seconds since the epoch, 0 = none */
    OSObject *fSettingHandle;
    const OSSymbol *fKeys[5];

    /* Port access. The index port is write-only, so the NMI-disable bit (bit 7 of the index) cannot be read back and
       preserved. The index is written with that bit clear, which leaves NMI enabled, the state at reset. Intel chipsets
       from Ivy Bridge on offer ports 0x74..0x77 that ignore the bit, but AMD and older Intel parts do not, so the
       classic ports are used everywhere. */
    uint8_t rd(uint8_t reg) { outb(RTC_INDEX, reg); return inb(RTC_DATA); }
    void wr(uint8_t reg, uint8_t v) { outb(RTC_INDEX, reg); outb(RTC_DATA, v); }
    uint8_t ramRd(unsigned off) { if (off < 0x80) return rd((uint8_t)off); outb(RTC_EXT_INDEX, (uint8_t)(off - 0x80)); return inb(RTC_EXT_DATA); }
    void ramWr(unsigned off, uint8_t v) { if (off < 0x80) { wr((uint8_t)off, v); return; } outb(RTC_EXT_INDEX, (uint8_t)(off - 0x80)); outb(RTC_EXT_DATA, v); }

    bool readImage(struct nmx_rtc_image *img, uint8_t *regb);
    bool findBank1(IOService *provider);
    void writeRamBytes(const uint8_t *img, unsigned off, unsigned len);
    void publishHibernateVariables(void);
    void eraseHibernateVariables(void);
    void armAlarm(void);
    void disarmAlarm(void);
    static IOReturn wakeSetting(OSObject *target, const OSSymbol *type, OSObject *val, uintptr_t refcon);
    IOService *fCompat;                  /* the AppleRTC-class service below */
public:
    IOReturn ramAccess(uint64_t off, void *buf, uint32_t size, bool write);
};

/* Drivers built on Lilu find the RTC by class name ("AppleRTC", Lilu RTCStorage::init) and read and write its RAM
   through a user client of type 0x101beef (selector 0 read, 1 write: offset in scalar 0, the bytes in the structure).
   VirtualSMC waits for that service with no time limit while it starts, and the SMC platform plugin waits for
   VirtualSMC, so without it the I/O registry never goes quiet and WindowServer starts only after its own 240 s limit.
   This service answers that interface on the clock this driver owns. Only kernel callers reach it: the path user
   programs open user clients through (newUserClient with a properties dictionary) is refused. */
class AppleRTC : public IOService {
    OSDeclareDefaultStructors(AppleRTC);
public:
    NMXRTC *fOwner;
    IOReturn newUserClient(task_t owningTask, void *securityID, UInt32 type, IOUserClient **handler) override;
    IOReturn newUserClient(task_t owningTask, void *securityID, UInt32 type, OSDictionary *properties,
                           IOUserClient **handler) override;
};

class NMXRTCRamClient : public IOUserClient {
    OSDeclareDefaultStructors(NMXRTCRamClient);
public:
    NMXRTC *fOwner;
    IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *args, IOExternalMethodDispatch *dispatch,
                            OSObject *target, void *reference) override;
    void free(void) override;
};

#define super IORTC
OSDefineMetaClassAndStructors(NMXRTC, IORTC)
OSDefineMetaClassAndStructors(AppleRTC, IOService)
OSDefineMetaClassAndStructors(NMXRTCRamClient, IOUserClient)

#define kNMXRTCRamClientType 0x101beef

IOReturn AppleRTC::newUserClient(task_t owningTask, void *securityID, UInt32 type, IOUserClient **handler)
{
    if (!handler || type != kNMXRTCRamClientType || !fOwner) return kIOReturnBadArgument;
    NMXRTCRamClient *c = OSTypeAlloc(NMXRTCRamClient);
    if (!c || !c->initWithTask(owningTask, securityID, type)) { if (c) c->release(); return kIOReturnNoMemory; }
    fOwner->retain();
    c->fOwner = fOwner;
    *handler = c;
    return kIOReturnSuccess;
}

IOReturn AppleRTC::newUserClient(task_t, void *, UInt32, OSDictionary *, IOUserClient **)
{
    return kIOReturnUnsupported;      /* user programs: never */
}

IOReturn NMXRTCRamClient::externalMethod(uint32_t selector, IOExternalMethodArguments *a, IOExternalMethodDispatch *,
                                         OSObject *, void *)
{
    if (!fOwner || !a || a->scalarInputCount != 1 || !a->scalarInput) return kIOReturnBadArgument;
    if (selector == 0 && a->structureOutput && a->structureOutputSize)
        return fOwner->ramAccess(a->scalarInput[0], a->structureOutput, a->structureOutputSize, false);
    if (selector == 1 && a->structureInput && a->structureInputSize)
        return fOwner->ramAccess(a->scalarInput[0], (void *)a->structureInput, a->structureInputSize, true);
    return kIOReturnUnsupported;
}

void NMXRTCRamClient::free(void)
{
    if (fOwner) { fOwner->release(); fOwner = NULL; }
    IOUserClient::free();
}

/* A read returns the bytes as stored. A write changes only its bytes and then rewrites both Apple checksums, so the
   firmware keeps trusting the RAM; the range rules are nmx_ram_access_ok. */
IOReturn NMXRTC::ramAccess(uint64_t off, void *buf, uint32_t size, bool write)
{
    if (!fLock || !nmx_ram_access_ok(off, size, fBank1, write)) return kIOReturnBadArgument;
    uint8_t *p = (uint8_t *)buf;
    IOInterruptState s = IOSimpleLockLockDisableInterrupt(fLock);
    if (!write) {
        for (uint32_t i = 0; i < size; i++) p[i] = ramRd((unsigned)off + i);
    } else {
        uint8_t img[NMX_RAM_SIZE];
        unsigned top = fBank1 ? NMX_RAM_SIZE : 0x80;
        for (unsigned i = 0; i < NMX_RAM_START; i++) img[i] = 0;
        for (unsigned i = NMX_RAM_START; i < top; i++) img[i] = ramRd(i);
        for (unsigned i = top; i < NMX_RAM_SIZE; i++) img[i] = 0;
        memcpy(img + off, p, size);
        nmx_ram_fix_checksums(img);
        writeRamBytes(img, (unsigned)off, size);
        writeRamBytes(img, NMX_RAM_CORE_CKS1, 2);
        writeRamBytes(img, NMX_RAM_MAIN_CKS1, 2);
    }
    IOSimpleLockUnlockEnableInterrupt(fLock, s);
    return kIOReturnSuccess;
}

bool NMXRTC::findBank1(IOService *provider)
{
    int arg = 0;
    if (PE_parse_boot_argn("nmxrtc_bank1", &arg, sizeof(arg))) return arg != 0;   /* 1 forces on, 0 forces off */
    IOItemCount n = provider->getDeviceMemoryCount();
    for (IOItemCount i = 0; i < n; i++) {
        IODeviceMemory *m = provider->getDeviceMemoryWithIndex(i);
        if (!m) continue;
        uint64_t base = (uint64_t)m->getPhysicalAddress(), len = (uint64_t)m->getLength();
        if (base <= RTC_EXT_INDEX && base + len >= RTC_EXT_DATA + 1) return true;   /* the device claims 0x72 and 0x73 */
    }
    return false;
}

bool NMXRTC::start(IOService *provider)
{
    if (!super::start(provider)) return false;
    fLock = IOSimpleLockAlloc();
    if (!fLock) return false;
    for (int i = 0; i < kWakeSlots; i++) fWake[i] = 0;
    fSettingHandle = NULL;
    for (int i = 0; i < 5; i++) fKeys[i] = NULL;
    fBank1 = findBank1(provider);
    /* The alarm, periodic and update-ended interrupts stay off until a sleep arms the alarm. SET, 24-hour and binary
       bits are left as the firmware set them (the registers are read in whatever format B says). */
    IOInterruptState s = IOSimpleLockLockDisableInterrupt(fLock);
    uint8_t b = rd(REG_B);
    wr(REG_B, (uint8_t)(b & ~(B_PIE | B_AIE | B_UIE)));
    (void)rd(REG_C);   /* reading C clears any pending flag */
    uint8_t d = rd(REG_D);
    IOSimpleLockUnlockEnableInterrupt(fLock, s);
    if (!(d & D_VRT)) IOLog("NMXRTC: the clock battery is flat, so the time may be wrong\n");
    if (!fBank1) IOLog("NMXRTC: the second RTC RAM bank is not reachable; hibernation variables are not stored\n");

    /* wake requests from power management */
    fKeys[0] = OSSymbol::withCString(kIOPMSettingAutoWakeCalendarKey);
    fKeys[1] = OSSymbol::withCString(kIOPMSettingMaintenanceWakeCalendarKey);
    fKeys[2] = OSSymbol::withCString(kNMXSleepServiceWakeKey);
    fKeys[3] = OSSymbol::withCString(kIOPMSettingAutoWakeSecondsKey);
    fKeys[4] = NULL;
    IOPMrootDomain *root = getPMRootDomain();
    if (root && fKeys[0] && fKeys[1] && fKeys[2] && fKeys[3]) {
        root->registerPMSettingController(fKeys, &NMXRTC::wakeSetting, this, 0, &fSettingHandle);
    }

    /* power management: state 0 = system asleep, 1 = awake */
    static IOPMPowerState states[2] = {
        { kIOPMPowerStateVersion1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
        { kIOPMPowerStateVersion1, kIOPMPowerOn, kIOPMPowerOn, kIOPMPowerOn, 0, 0, 0, 0, 0, 0, 0, 0 },
    };
    PMinit();
    registerPowerDriver(this, states, 2);
    provider->joinPMtree(this);

    registerService();
    publishResource("IORTC", this);

    /* the class-named RTC that Lilu-based drivers wait for (see AppleRTC above); the clock works without it */
    AppleRTC *compat = OSTypeAlloc(AppleRTC);
    if (compat && compat->init() && compat->attach(this)) {
        compat->fOwner = this;
        compat->setName("AppleRTC");
        if (compat->start(this)) { compat->registerService(); fCompat = compat; }
        else { compat->detach(this); IOLog("NMXRTC: the AppleRTC-class service did not start\n"); }
    } else {
        IOLog("NMXRTC: the AppleRTC-class service could not be made\n");
    }
    if (compat) compat->release();       /* attached: the registry holds it */
    return true;
}

void NMXRTC::stop(IOService *provider)
{
    if (fCompat) { fCompat->terminate(); fCompat = NULL; }
    PMstop();
    if (fSettingHandle) { fSettingHandle->release(); fSettingHandle = NULL; }
    for (int i = 0; i < 5; i++) if (fKeys[i]) { fKeys[i]->release(); fKeys[i] = NULL; }
    if (fLock) { IOSimpleLockFree(fLock); fLock = NULL; }
    super::stop(provider);
}

/* Wake requests. The value is a calendar (IOPMCalendarStruct, year 0 = cancel) or, for the "wake" key, a number of
   seconds from now (0 = cancel). They are only recorded here; the alarm registers are written when the system sleeps. */
IOReturn NMXRTC::wakeSetting(OSObject *target, const OSSymbol *type, OSObject *val, uintptr_t refcon)
{
    NMXRTC *me = OSDynamicCast(NMXRTC, target);
    if (!me || !type || !val) return kIOReturnBadArgument;
    int slot = -1;
    if (type->isEqualTo(kIOPMSettingAutoWakeCalendarKey)) slot = kWakeCalendar;
    else if (type->isEqualTo(kIOPMSettingMaintenanceWakeCalendarKey)) slot = kWakeMaintenance;
    else if (type->isEqualTo(kNMXSleepServiceWakeKey)) slot = kWakeSleepService;
    else if (type->isEqualTo(kIOPMSettingAutoWakeSecondsKey)) slot = kWakeRelative;
    if (slot < 0) return kIOReturnBadArgument;
    int64_t when = 0;
    if (OSData *d = OSDynamicCast(OSData, val)) {
        if (d->getLength() < sizeof(IOPMCalendarStruct)) return kIOReturnBadArgument;
        const IOPMCalendarStruct *c = (const IOPMCalendarStruct *)d->getBytesNoCopy();
        if (c->year >= 1970 && c->year <= 2099 && c->month >= 1 && c->month <= 12 && c->day >= 1 && c->day <= 31) {
            /* a calendar is taken as UTC, the clock's own time base */
            when = nmx_days_from_civil(c->year, c->month, c->day) * 86400 + c->hour * 3600 + c->minute * 60 + c->second;
        }
    } else if (OSNumber *n = OSDynamicCast(OSNumber, val)) {
        uint64_t secs = n->unsigned64BitValue();
        if (secs) when = (int64_t)me->getGMTTimeOfDay() + (int64_t)secs;
    } else {
        return kIOReturnBadArgument;
    }
    me->fWake[slot] = when;
    return kIOReturnSuccess;
}

/* Sleep: store the hibernation variables where the boot loader reads them and arm the alarm. Wake: put both back. */
IOReturn NMXRTC::setPowerState(unsigned long state, IOService *whatDevice)
{
    if (state == 0) {
        publishHibernateVariables();
        armAlarm();
    } else {
        disarmAlarm();
        eraseHibernateVariables();
    }
    return IOPMAckImplied;
}

/* Writes img[off .. off+len) to the RAM. */
void NMXRTC::writeRamBytes(const uint8_t *img, unsigned off, unsigned len)
{
    for (unsigned i = 0; i < len; i++) ramWr(off + i, img[off + i]);
}

/* The kernel puts a copy of the hibernation key material (signature "AAPL", the boot signature and the wired key,
   44 bytes) in the root domain property before it writes the image; the boot loader reads it back from RTC RAM at 0x80
   when it wakes the machine. Both Apple checksums over the RAM are rewritten. */
void NMXRTC::publishHibernateVariables(void)
{
    IOPMrootDomain *root = getPMRootDomain();
    OSData *d = root ? OSDynamicCast(OSData, root->getProperty(kNMXHibernateRTCVariablesKey)) : NULL;
    if (!d) return;
    if (d->getLength() != NMX_RAM_HIB_LEN) { IOLog("NMXRTC: the hibernation variables are %u bytes, not %u; not stored\n", (unsigned)d->getLength(), NMX_RAM_HIB_LEN); return; }
    if (!fBank1) { IOLog("NMXRTC: no second RAM bank, so a hibernated image could not be resumed\n"); return; }
    uint8_t img[NMX_RAM_SIZE];
    IOInterruptState s = IOSimpleLockLockDisableInterrupt(fLock);
    for (unsigned i = NMX_RAM_START; i < NMX_RAM_SIZE; i++) img[i] = ramRd(i);
    for (unsigned i = 0; i < NMX_RAM_START; i++) img[i] = 0;   /* the clock bytes are not part of the image */
    memcpy(img + NMX_RAM_HIB_ADDR, d->getBytesNoCopy(), NMX_RAM_HIB_LEN);
    nmx_ram_fix_checksums(img);
    writeRamBytes(img, NMX_RAM_HIB_ADDR, NMX_RAM_HIB_LEN);
    writeRamBytes(img, NMX_RAM_CORE_CKS1, 2);
    writeRamBytes(img, NMX_RAM_MAIN_CKS1, 2);
    IOSimpleLockUnlockEnableInterrupt(fLock, s);
}

/* After wake the key material is dead: "AAPL" becomes "DEAD" and the rest is cleared, as the boot loader does. */
void NMXRTC::eraseHibernateVariables(void)
{
    if (!fBank1) return;
    uint8_t img[NMX_RAM_SIZE];
    IOInterruptState s = IOSimpleLockLockDisableInterrupt(fLock);
    if (ramRd(NMX_RAM_HIB_ADDR) != 'A' || ramRd(NMX_RAM_HIB_ADDR + 1) != 'A' || ramRd(NMX_RAM_HIB_ADDR + 2) != 'P' || ramRd(NMX_RAM_HIB_ADDR + 3) != 'L') {
        IOSimpleLockUnlockEnableInterrupt(fLock, s);
        return;
    }
    for (unsigned i = NMX_RAM_START; i < NMX_RAM_SIZE; i++) img[i] = ramRd(i);
    for (unsigned i = 0; i < NMX_RAM_START; i++) img[i] = 0;
    memset(img + NMX_RAM_HIB_ADDR, 0, NMX_RAM_HIB_LEN);
    img[NMX_RAM_HIB_ADDR] = 'D'; img[NMX_RAM_HIB_ADDR + 1] = 'E'; img[NMX_RAM_HIB_ADDR + 2] = 'A'; img[NMX_RAM_HIB_ADDR + 3] = 'D';
    nmx_ram_fix_checksums(img);
    writeRamBytes(img, NMX_RAM_HIB_ADDR, NMX_RAM_HIB_LEN);
    writeRamBytes(img, NMX_RAM_CORE_CKS1, 2);
    writeRamBytes(img, NMX_RAM_MAIN_CKS1, 2);
    IOSimpleLockUnlockEnableInterrupt(fLock, s);
}

/* The alarm registers hold seconds, minutes and hours only, so the earliest requested wake is programmed only when it is
   less than a day ahead; a later one is left unarmed (it would fire on the wrong day) and logged. */
void NMXRTC::armAlarm(void)
{
    int64_t now = (int64_t)getGMTTimeOfDay(), best = 0;
    if (now <= 0) return;
    for (int i = 0; i < kWakeSlots; i++) if (fWake[i] > now && (best == 0 || fWake[i] < best)) best = fWake[i];
    if (best == 0) return;
    struct nmx_rtc_image al;
    IOInterruptState s = IOSimpleLockLockDisableInterrupt(fLock);
    uint8_t regb = rd(REG_B);
    if (nmx_alarm_for(now, best, regb, &al) != 0) {
        IOSimpleLockUnlockEnableInterrupt(fLock, s);
        IOLog("NMXRTC: the wake time is a day or more ahead; the clock cannot hold it, so no alarm is set\n");
        return;
    }
    wr(NMX_REG_SEC_ALARM, al.sec); wr(NMX_REG_MIN_ALARM, al.min); wr(NMX_REG_HOUR_ALARM, al.hour);
    (void)rd(REG_C);
    wr(REG_B, (uint8_t)(regb | B_AIE));
    IOSimpleLockUnlockEnableInterrupt(fLock, s);
}

void NMXRTC::disarmAlarm(void)
{
    IOInterruptState s = IOSimpleLockLockDisableInterrupt(fLock);
    wr(REG_B, (uint8_t)(rd(REG_B) & ~B_AIE));
    (void)rd(REG_C);
    IOSimpleLockUnlockEnableInterrupt(fLock, s);
    for (int i = 0; i < kWakeSlots; i++) if (fWake[i] && fWake[i] <= (int64_t)getGMTTimeOfDay()) fWake[i] = 0;   /* a request that has passed is done */
}

/* A consistent read: wait out an update in progress, read every field, and read again until two reads agree. */
bool NMXRTC::readImage(struct nmx_rtc_image *img, uint8_t *regb)
{
    struct nmx_rtc_image a, b;
    for (int tries = 0; tries < 8; tries++) {
        for (int spin = 0; spin < 2000 && (rd(REG_A) & A_UIP); spin++) IODelay(1);
        a.sec = rd(REG_SEC); a.min = rd(REG_MIN); a.hour = rd(REG_HOUR); a.day = rd(REG_DAY);
        a.mon = rd(REG_MON); a.year = rd(REG_YEAR); a.century = rd(REG_CENTURY);
        for (int spin = 0; spin < 2000 && (rd(REG_A) & A_UIP); spin++) IODelay(1);
        b.sec = rd(REG_SEC); b.min = rd(REG_MIN); b.hour = rd(REG_HOUR); b.day = rd(REG_DAY);
        b.mon = rd(REG_MON); b.year = rd(REG_YEAR); b.century = rd(REG_CENTURY);
        if (a.sec == b.sec && a.min == b.min && a.hour == b.hour && a.day == b.day && a.mon == b.mon &&
            a.year == b.year && a.century == b.century) {
            *img = b; *regb = rd(REG_B);
            return true;
        }
    }
    return false;
}

long NMXRTC::getGMTTimeOfDay(void)
{
    struct nmx_rtc_image img; uint8_t regb = 0;
    IOInterruptState s = IOSimpleLockLockDisableInterrupt(fLock);
    bool ok = readImage(&img, &regb);
    IOSimpleLockUnlockEnableInterrupt(fLock, s);
    if (!ok) { IOLog("NMXRTC: the clock changed under every read\n"); return 0; }
    /* a century byte outside 19..99 is treated as absent: 20xx */
    int64_t t = nmx_rtc_to_epoch(img, regb, 1);
    if (t < 0) { IOLog("NMXRTC: the clock holds no valid date\n"); return 0; }
    return (long)t;
}

void NMXRTC::setGMTTimeOfDay(long secs)
{
    struct nmx_rtc_image img;
    IOInterruptState s = IOSimpleLockLockDisableInterrupt(fLock);
    uint8_t regb = rd(REG_B);
    if (nmx_epoch_to_rtc((int64_t)secs, regb, &img) != 0) {
        IOSimpleLockUnlockEnableInterrupt(fLock, s);
        IOLog("NMXRTC: %ld is outside 1970..2099; the clock was not changed\n", secs);
        return;
    }
    wr(REG_B, (uint8_t)(regb | B_SET));   /* halt updates while the fields are written */
    wr(REG_SEC, img.sec); wr(REG_MIN, img.min); wr(REG_HOUR, img.hour);
    wr(REG_DAY, img.day); wr(REG_MON, img.mon); wr(REG_YEAR, img.year); wr(REG_CENTURY, img.century);
    wr(REG_B, (uint8_t)(regb & ~B_SET));
    IOSimpleLockUnlockEnableInterrupt(fLock, s);
}

void NMXRTC::setAlarmEnable(IOOptionBits message)
{
    /* The alarm is armed from the recorded wake requests when the system sleeps; this entry only turns it off when
       power management asks for no alarm (message 0). Any other value leaves it as it is. */
    if (message != 0) return;
    IOInterruptState s = IOSimpleLockLockDisableInterrupt(fLock);
    wr(REG_B, (uint8_t)(rd(REG_B) & ~B_AIE));
    IOSimpleLockUnlockEnableInterrupt(fLock, s);
}
