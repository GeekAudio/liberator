// Build on macOS with clang -fobjc-arc -O2 dock_frame.m -framework Foundation.
// This test exercises the scheduling and locking rules without touching a GPU
// or launching the system service.
#include <assert.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <libproc.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char *test_name, *path;
static int submitted, ready, attempts, g_state;
static pthread_mutex_t g_desc_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t nvmtl_submit_mutex = PTHREAD_MUTEX_INITIALIZER;

static int nvmtl_xlate_ready(void) { return ready; }
static int ensure_descriptors_locked(void)
{
    assert(pthread_mutex_trylock(&g_desc_lock) == EBUSY);
    assert(pthread_mutex_trylock(&nvmtl_submit_mutex) == EBUSY);
    attempts++;
    return 0;
}

static int test_path(pid_t pid, char *out, size_t capacity)
{
    assert(pid == getpid());
    if (!path) return -1;
    size_t len = strlcpy(out, path, capacity);
    assert(len < capacity);
    return (int)len;
}

static void test_schedule(dispatch_queue_t queue, void *context, dispatch_function_t work)
{
    assert(queue && !context);
    submitted++;
    work(context);
}

#define getprogname() test_name
#define proc_pidpath test_path
#define dispatch_async_f test_schedule
#include "../../source/nvidia/plugin/NVMTLDock.m"
#undef getprogname
#undef proc_pidpath
#undef dispatch_async_f

static void unlocked(pthread_mutex_t *lock)
{
    assert(pthread_mutex_trylock(lock) == 0);
    assert(pthread_mutex_unlock(lock) == 0);
}

int main(void)
{
    const char *helper = "/System/Library/CoreServices/Dock.app/Contents/XPCServices/"
                         "DockHelper.xpc/Contents/MacOS/DockHelper";
    ready = g_state = 1;
    path = helper;
    nvmtl_dock_prepare_frame();
    test_name = "Dock";
    nvmtl_dock_prepare_frame();
    test_name = "DockHelper";
    path = NULL;
    nvmtl_dock_prepare_frame();
    path = "/tmp/DockHelper";
    nvmtl_dock_prepare_frame();
    assert(submitted == 0 && attempts == 0);

    path = helper;
    ready = 0;
    nvmtl_dock_prepare_frame();
    ready = 1;
    g_state = -1;
    nvmtl_dock_prepare_frame();
    g_state = 1;
    assert(pthread_mutex_lock(&g_desc_lock) == 0);
    nvmtl_dock_prepare_frame();
    assert(pthread_mutex_unlock(&g_desc_lock) == 0);
    assert(pthread_mutex_lock(&nvmtl_submit_mutex) == 0);
    nvmtl_dock_prepare_frame();
    assert(pthread_mutex_unlock(&nvmtl_submit_mutex) == 0);
    assert(submitted == 4 && attempts == 0);
    nvmtl_dock_prepare_frame();
    assert(submitted == 5 && attempts == 1);
    unlocked(&g_desc_lock);
    unlocked(&nvmtl_submit_mutex);
    puts("DockHelper frame preparation passed");
}
