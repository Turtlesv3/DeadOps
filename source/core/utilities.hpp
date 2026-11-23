#pragma once

#include <stddef.h>
#include <stdint.h>
#include "definitions.hpp"

#define rebaseAddress(base) ((uintptr_t)(base) + getBaseAddress())

uint64_t getBaseAddress();
uint64_t getModuleSize();
uintptr_t findDbFindXAssetHeader();
inline uintptr_t g_scannedDbAddr = 0;
inline int g_scannedAssetType = 0;
uintptr_t readableEnd(uintptr_t addr, size_t need);
bool hasValidOffset(uint64_t address);
bool quickPtr(uintptr_t p);
bool safeStrStr(uintptr_t addr, const char* target, size_t maxScan = 64);
char* readWholeFile(const char* path, size_t* outSize, size_t maxSize);
uint32_t adler32(const uint8_t* data, size_t len);
size_t zlibStoredSize(size_t len);
size_t zlibStore(uint8_t* out, const uint8_t* data, size_t len);
void dbgPrint(const char* fmt, ...);
// Always-written error logger (visible in release).
void errPrint(const char* fmt, ...);
// Always-written general feedback (visible in release, no prefix).
void infoPrint(const char* fmt, ...);
// Release logging: verbose dbgPrint() output is suppressed unless debug logging
// is enabled via /data/DeadOps/debug.txt (non-empty / "1"). Errors and user
// feedback (menuLog) are always written.
bool isDebugLogEnabled();
void refreshDebugLogFlag();
// Generic logger: writes "[DeadOps] <prefix><msg>\n" to /data/DeadOps/log.txt.
void logPrint(const char* prefix, const char* fmt, ...);
// Trim leading/trailing ASCII whitespace in place.
void trimWhitespace(char* s);
// Read a small text file into out (max cap-1 bytes); returns true on success.
bool readSmallTextFile(const char* path, char* out, size_t cap);
// Read a single key=value from a small config file into out; returns true if found.
bool readConfigValue(const char* path, const char* key, char* out, size_t cap);
// Resolve a function export from a system/SPRX library by path + symbol name.
// Uses sceKernelLoadStartModule(path,0,0,0,0) + sceKernelDlsym (verified pattern
// from the BO2 scene). Works for any game/title. Returns 0 on failure.
uint64_t resolveLibraryExport(const char* sprxPath, const char* symbol);
// Dump runtime state (base, detected mode, hook addresses, config) to
// /data/DeadOps/diag.txt for development/debugging. Safe on all games.
void dumpDiagnostics();
void detectAndNotifyGame();
