#pragma once

#include <stdint.h>
#include <stddef.h>

// Bounded, read-only pattern and code-flow helpers shared by the game modules.
// All game memory is read through GoldHEN, so a bad address never faults us.
namespace scan {

// Pattern is hex byte pairs; "??" or "**" are wildcards.
bool aob(const char* pattern, uintptr_t start, uintptr_t size, uintptr_t* out);
uintptr_t string(const char* needle, uintptr_t start, uintptr_t size);
uintptr_t stringXref(const char* needle, uintptr_t start, uintptr_t size);
uintptr_t ripTarget(uintptr_t insn);
uintptr_t funcStart(uintptr_t addr);
uintptr_t callTarget(uintptr_t insn);
uintptr_t calleeAfterString(const char* needle, uintptr_t start, uintptr_t size);
uintptr_t findSetText(uintptr_t base, uintptr_t size);

} // namespace scan
