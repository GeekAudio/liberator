#!/usr/bin/env python3
"""The frequency floor's thread call is never armed after stop() has begun, never used after it is freed, and the raised
clock is put back while the device is still attached (xkpi/xnu/nmx_kext.cpp: floorArm, floorTick, setProperties, stop).

Part 1 models the locking protocol and walks every interleaving of three threads: the timer tick, a setProperties late-frame
report, and stop(). It runs the order the code had (stop cancels and frees the call before taking the lock) and the order it
has now (stop sets floorStopping_, releases the floor and takes the call away under the lock, then cancels and frees outside
it). The first must show a use-after-free; the second none. Part 2 ties the model to the source text.
  usage: test_floor_stop.py"""
import pathlib, sys

ROOT = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else pathlib.Path(__file__).resolve().parents[1]
bad = 0


def check(name, ok, detail=""):
    global bad
    bad += not ok
    print(("ok   " if ok else "FAIL ") + name + (f"  [{detail}]" if detail else ""))


# State: lock holder, stopping flag, call (live / taken / freed), dev (attached), raised, plus violation records.
def initial():
    return dict(lock=None, stopping=False, call="live", dev=True, raised=True, uaf=False, released_valid=False, armed_after_stop=False)


def acquire(t):
    def f(s):
        if s["lock"] is not None:
            return None            # blocked
        s["lock"] = t
        return s
    return f


def release(t):
    def f(s):
        assert s["lock"] == t
        s["lock"] = None
        return s
    return f


def arm_if_allowed(check_stopping):
    def f(s):
        # floorArm: the (new) guards; the old code had none and used floorCall_ as it was
        if check_stopping and (s["stopping"] or s["call"] != "live" or not s["dev"]):
            return s
        if s["call"] == "freed":
            s["uaf"] = True
        elif s["stopping"]:
            s["armed_after_stop"] = True
        return s
    return f


def worker(name, check_stopping):
    return (name, [acquire(name), arm_if_allowed(check_stopping), release(name)])


def stop_old():
    def free(s): s["call"] = "freed"; return s
    def clear(s): s["dev"] = False; return s
    return ("stop", [free, acquire("stop"), clear, release("stop")])


def stop_new():
    def mark(s):
        s["stopping"] = True
        if s["raised"] and s["dev"]:
            s["released_valid"] = True
        s["raised"] = False
        s["call"] = "taken"
        return s
    def free(s): s["call"] = "freed"; return s
    def clear(s): s["dev"] = False; return s
    return ("stop", [acquire("stop"), mark, release("stop"), free, acquire("stop"), clear, release("stop")])


def explore(threads):
    results = []

    def go(state, pcs, history):
        runnable = False
        for i, (name, steps) in enumerate(threads):
            if pcs[i] >= len(steps):
                continue
            # thread_call_free waits for a tick in flight: the free step of stop cannot run while a worker holds or has begun
            step = steps[pcs[i]]
            if name == "stop" and getattr(step, "__name__", "") == "free":
                if any(0 < pcs[j] < len(threads[j][1]) for j in range(len(threads)) if threads[j][0] != "stop"):
                    continue
            ns = dict(state)
            r = step(ns)
            if r is None:
                continue
            runnable = True
            npcs = list(pcs); npcs[i] += 1
            go(r, npcs, history + [name])
        if not runnable:
            results.append(state)
    go(initial(), [0] * len(threads), [])
    return results


def run(stop, check_stopping):
    return explore([worker("tick", check_stopping), worker("report", check_stopping), stop()])


old = run(stop_old, False)
new = run(stop_new, True)
check("the old order (free the call, then take the lock) has an interleaving that arms a freed call", any(s["uaf"] for s in old))
check("the new order has no interleaving that arms or uses a freed call", not any(s["uaf"] for s in new), str(sum(s["uaf"] for s in new)))
check("the new order never arms the call once stop() has begun", not any(s["armed_after_stop"] for s in new))
check("the new order puts the raised clock back while the device is still attached", all(s["released_valid"] for s in new))
check("every interleaving of the new order ends with nothing blocked (no deadlock)", all(s["lock"] is None for s in new) and len(new) > 0, f"{len(new)} interleavings")

src = (ROOT / "xkpi/xnu/nmx_kext.cpp").read_text()
stop = src[src.index("void NMXGPU::stop(IOService *provider)"):]
stop = stop[:stop.index("\n}\n")]
arm = src[src.index("void floorArm()"):src.index("static void floorTick")]
tick = src[src.index("static void floorTick"):]
tick = tick[:tick.index("\n    }\n")]
rep = src[src.index('OSDynamicCast(OSNumber, d->getObject("nullmoth-frame-late"))'):]
rep = rep[:rep.index("return kIOReturnSuccess;")]
check("floorArm refuses once floorStopping_ is set, the call is gone or the device is detached",
      "floorStopping_ || floorCall_ == nullptr || dev_ == nullptr" in arm)
check("the tick does its work only while floorStopping_ is clear", "!me->floorStopping_" in tick)
check("the late-frame report checks floorStopping_ under the lock before it arms anything",
      rep.index("IOLockLock(devLock_)") < rep.index("floorStopping_") < rep.index("floorArm()"))
a, b, c = stop.index("floorStopping_ = true"), stop.index("nmx_fb_gpu_floor(dev_, 0"), stop.index("floorCall_ = nullptr")
check("stop() marks stopping, puts the clock back and takes the call, in that order, under the lock",
      stop.index("IOLockLock(devLock_)") < a < b < c < stop.index("IOLockUnlock(devLock_)"))
check("the call is cancelled and freed after the lock is dropped, and dev_ is cleared later still",
      stop.index("IOLockUnlock(devLock_)") < stop.index("thread_call_free(call)") < stop.index("dev_ = nullptr"))
sys.exit(1 if bad else 0)
