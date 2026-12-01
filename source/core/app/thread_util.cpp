#include "thread_util.hpp"
#include "../log/log.hpp"

#include <kernel.h>

namespace thread_util {

bool spawn(ScePthread* out, void* (*entry)(void*), void* arg, const char* name,
           size_t stackSize) {
    if (!out || !entry) return false;

    ScePthreadAttr attr;
    if (scePthreadAttrInit(&attr) != 0) return false;

    scePthreadAttrSetinheritsched(&attr, SCE_PTHREAD_EXPLICIT_SCHED);
    scePthreadAttrSetschedpolicy(&attr, SCE_KERNEL_SCHED_FIFO);
    SceKernelSchedParam param{};
    param.sched_priority = SCE_KERNEL_PRIO_FIFO_LOWEST;
    scePthreadAttrSetschedparam(&attr, &param);
    scePthreadAttrSetdetachstate(&attr, SCE_PTHREAD_CREATE_JOINABLE);
    if (stackSize < SCE_PTHREAD_STACK_MIN) stackSize = SCE_PTHREAD_STACK_MIN;
    scePthreadAttrSetstacksize(&attr, stackSize);

    const int rc = scePthreadCreate(out, &attr, entry, arg, name);
    scePthreadAttrDestroy(&attr);
    if (rc == 0)
        DO_DBG("thread", "spawned '%s' stack=%zu priority=FIFO_LOWEST",
               name ? name : "?", stackSize);
    else
        DO_ERR("thread", "spawn '%s' FAILED rc=%d", name ? name : "?", rc);
    return rc == 0;
}

} // namespace thread_util
