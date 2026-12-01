#pragma once

#include <stddef.h>
#include <pthread.h>

namespace thread_util {

// Spawn a joinable worker with explicit scheduling, a real stack and a low
// FIFO priority. A NULL attr inherits the creator's priority (usually the
// game thread at 700), which can starve that thread under SCHED_FIFO.
bool spawn(ScePthread* out, void* (*entry)(void*), void* arg, const char* name,
           size_t stackSize = 1024u * 1024u);

} // namespace thread_util
