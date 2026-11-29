#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// Returns a heap copy of the compiled blob; release it with GSC_CompileFree.
const void* GSC_CompileT6(const char* name, const void* src, size_t srcLen, size_t* outLen);
void GSC_CompileFree(void* p);

const char* GSC_CompileError(void);

void GSC_CompileShutdown(void);

#ifdef __cplusplus
}
#endif
