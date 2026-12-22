/*
 * Reading and writing another process's memory from a driver thread. Compiled with Apple's headers only.
 *
 * Linux drivers do this with kthread_use_mm() followed by copy_to_user(): the worker borrows the process's address
 * space. xnu has no such borrowing for a kext, so the port remembers each mm's Mach task (recorded on the process's
 * own thread when the mm is created) and copies through an IOMemoryDescriptor over the user range in that task,
 * which wires the pages for the duration of the copy. When the caller is already that process, plain copyin/copyout
 * is used.
 *
 * Each record holds a reference on its task. The mm can outlive the process (xe keeps it for userptr invalidation),
 * and a worker that wired through a bare task pointer then walked a destroyed map, or another process's map once the
 * pointer was reused. With the reference the exited task and its emptied map stay valid and the wiring fails with
 * EFAULT. A lookup hands out a reference of its own, so forgetting a record meanwhile cannot free the task under the
 * caller.
 */
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <sys/errno.h>
#include <sys/systm.h>
#include <sys/kauth.h>
#include "nmx_xnu.h"

extern "C" {
void task_reference(task_t task);
void task_deallocate(task_t task);
}

namespace {
struct MmTask {
    void *mm;
    task_t task;
    uid_t uid;          /* the process's uid when the mm was recorded, on its own thread */
    MmTask *next;
};
MmTask *gList;
IOLock *gLock;

IOLock *lock()
{
    if (gLock == nullptr) {
        IOLock *l = IOLockAlloc();
        if (!OSCompareAndSwapPtr(nullptr, l, (void * volatile *)&gLock))
            IOLockFree(l);
    }
    return gLock;
}

/* the mm's task with a reference the caller drops with task_deallocate, or nullptr; *uid (if asked) is its uid */
task_t find_ref(void *mm, uid_t *uid = nullptr)
{
    task_t task = nullptr;
    IOLockLock(lock());
    for (MmTask *e = gList; e != nullptr; e = e->next)
        if (e->mm == mm) {
            task = e->task;
            task_reference(task);
            if (uid != nullptr)
                *uid = e->uid;
            break;
        }
    IOLockUnlock(gLock);
    return task;
}

/* a wired user range: the descriptor, and the task reference that keeps its map valid until the unwire */
struct UserWire {
    IOMemoryDescriptor *md;
    task_t task;
};
}

extern "C" void nmx_xnu_mm_note_task(void *mm)
{
    MmTask *e = IONew(MmTask, 1);
    if (e == nullptr)
        return;     /* the copy helpers then report EFAULT for this process: nothing is written blindly */
    e->mm = mm;
    e->task = current_task();
    e->uid = kauth_getuid();
    task_reference(e->task);
    IOLockLock(lock());
    e->next = gList;
    gList = e;
    IOLockUnlock(gLock);
}

extern "C" void nmx_xnu_mm_forget(void *mm)
{
    IOLockLock(lock());
    for (MmTask **pp = &gList; *pp != nullptr; pp = &(*pp)->next) {
        if ((*pp)->mm == mm) {
            MmTask *e = *pp;
            *pp = e->next;
            IOLockUnlock(gLock);
            task_deallocate(e->task);
            IODelete(e, MmTask, 1);
            return;
        }
    }
    IOLockUnlock(gLock);
}

extern "C" int nmx_xnu_mm_copy(void *mm, uint64_t uaddr, void *kbuf, size_t len, int to_user)
{
    if (len == 0)
        return 0;
    task_t task = find_ref(mm);
    if (task == nullptr)
        return EFAULT;

    int err = EFAULT;
    if (task == current_task()) {
        err = to_user ? copyout(kbuf, (user_addr_t)uaddr, len) : copyin((user_addr_t)uaddr, kbuf, len);
    } else {
        IOMemoryDescriptor *md = IOMemoryDescriptor::withAddressRange((mach_vm_address_t)uaddr, len,
                                                                      kIODirectionOutIn, task);
        if (md == nullptr) {
            err = ENOMEM;
        } else {
            if (md->prepare() == kIOReturnSuccess) {
                IOByteCount done = to_user ? md->writeBytes(0, kbuf, len) : md->readBytes(0, kbuf, len);
                md->complete();
                err = done == len ? 0 : EFAULT;
            }
            md->release();
        }
    }
    task_deallocate(task);
    return err;
}

extern "C" int nmx_xnu_user_wire(void *mm, uint64_t uaddr, size_t npages, int write, uint64_t *phys, void **handle)
{
    *handle = nullptr;
    if (npages == 0)
        return 0;
    if ((uaddr & PAGE_MASK) != 0)
        return EINVAL;
    task_t task = current_task();
    task_t held = nullptr;      /* the reference this call holds on a recorded mm's task */
    uid_t uid = kauth_getuid();
    if (mm != nullptr) {
        task = held = find_ref(mm, &uid);
        if (task == nullptr)
            return EFAULT;
    }
    /* the device writes the pages when the mapping is writable (kIODirectionIn), and always reads them */
    IOMemoryDescriptor *md = IOMemoryDescriptor::withAddressRange((mach_vm_address_t)uaddr, npages * PAGE_SIZE,
                                                                  write ? kIODirectionOutIn : kIODirectionOut, task);
    if (md == nullptr) {
        if (held != nullptr)
            task_deallocate(held);
        return ENOMEM;
    }
    IOReturn pr = md->prepare();
    if (pr != kIOReturnSuccess && write && (uid == 0 || uid == 88)) {
        /*
         * A range this task may only read cannot be wired for writing: for example a full-screen surface another
         * process renders into, mapped read-only by the compositor. The device still needs the pages, and wired for
         * reading they are the same physical pages the owner writes, so wire them that way instead of failing the
         * whole bind. (Only this path falls back: a copy into the range, nmx_xnu_mm_copy, must keep failing.)
         *
         * Only for root and the window server (88), whose mm uid is the one recorded on their own thread. The driver
         * asked for write access because the GPU will write, and still maps the pages writable: for anyone else this
         * fallback handed the GPU pages the process may only read - a root-owned file mapped read-only, a private
         * mapping's shared original - so a userptr buffer over them let an ordinary process rewrite the cached
         * contents of files it cannot write. Everyone else gets EFAULT, as Linux's get_user_pages(FOLL_WRITE) does.
         */
        md->release();
        md = IOMemoryDescriptor::withAddressRange((mach_vm_address_t)uaddr, npages * PAGE_SIZE, kIODirectionOut, task);
        if (md == nullptr) {
            if (held != nullptr)
                task_deallocate(held);
            return ENOMEM;
        }
        IOReturn pr2 = md->prepare();
        IOLog("NullMoth GPU: wiring 0x%llx + %lu pages for writing failed (0x%x); for reading: 0x%x\n",
              (unsigned long long)uaddr, (unsigned long)npages, pr, pr2);
        pr = pr2;
    }
    UserWire *uw = pr == kIOReturnSuccess ? IONew(UserWire, 1) : nullptr;
    if (uw == nullptr) {
        if (pr == kIOReturnSuccess)
            md->complete();
        md->release();
        if (held != nullptr)
            task_deallocate(held);
        return pr == kIOReturnSuccess ? ENOMEM : EFAULT;
    }
    uw->md = md;
    uw->task = held;
    for (size_t i = 0; i < npages; i++) {
        IOByteCount len = 0;
        addr64_t pa = md->getPhysicalSegment(i * PAGE_SIZE, &len, kIOMemoryMapperNone);
        if (pa == 0) {
            md->complete();
            md->release();
            if (held != nullptr)
                task_deallocate(held);
            IODelete(uw, UserWire, 1);
            return EFAULT;
        }
        phys[i] = pa;
    }
    *handle = uw;
    return 0;
}

extern "C" void nmx_xnu_user_unwire(void *handle)
{
    UserWire *uw = (UserWire *)handle;
    if (uw == nullptr)
        return;
    uw->md->complete();
    uw->md->release();
    if (uw->task != nullptr)
        task_deallocate(uw->task);
    IODelete(uw, UserWire, 1);
}
