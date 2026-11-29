#include "t9_xasset.h"
#include "headers.hpp"
#include "utilities.hpp"
#include "goldhen.h"
#include "ini.h"
#include "detour.hpp"

// T9 / Black Ops Cold War GSC injection for CUSA15010.
//
// The method is a buffer swap with no detour and no linker call:
//   1. resolve the target SPT entry by hash (read-only DB lookup)
//   2. for each of 5 surrogate scripts, if resident, ensure the target hash is
//      in the surrogate's include table (append, or overwrite a known-safe
//      slot) so the game's own script loader pulls our target in
//   3. copy the compiled .gscc into a malloc'd buffer, copy the original
//      checksum/ScriptName, redirect the target SPT entry's buffer (+8)
//   4. the game's own loader links and runs it on the next parsetree build
//
// It does not hook DB_FindXAssetHeader, call ScrLink, or repoint the string
// table. A DB detour (teardown race), calling the linker from the pad hook,
// and a missing include-table patch all caused failures during development.

static constexpr uint32_t kMaxScriptSize   = 16u * 1024u * 1024u;
static constexpr uint64_t kGsccMagic       = 0x38000A0D43534780ULL;
// Target script whose SPT entry we redirect. DIFFERENT per mode:
//   ZM (server): 0x124CECFF7280BE52 = scripts/core_common/clientids_shared.gsc
//   MP (client): 0x10AEB2E4F2B455A1
static constexpr uint64_t kTargetHashZM    = 0x124CECFF7280BE52ULL;
static constexpr uint64_t kTargetHashMP    = 0x10AEB2E4F2B455A1ULL;
static constexpr uint64_t kDbLookupAddr    = 0x94D840ULL;           // VA sub_54D840 (RVA 0x54D840), v1.42

static uint64_t targetHashForMode(t9::Mode mode) {
    return (mode == t9::MODE_MP) ? kTargetHashMP : kTargetHashZM;
}

// Surrogate include hosts tried in order. Names are matched by 63-bit FNV-1a
// over the script path:
//   0x00FD2E9FE6934867 = scripts/core_common/load_shared.gsc
//   0x5F85E82374C52031 = scripts/zm_common/load.gsc   (ZM include host)
//   0x27C3142D6F9A8B5B = scripts/core_common/load.gsc
//   0x494D5EE03F7570DD = scripts/mp_common/load.gsc   (MP include host)
//   0x044A808F35432AA1 = unresolved (runtime/hashed name)
static constexpr uint64_t kSurrogates[5] = {
    0x00FD2E9FE6934867ULL, // core_common/load_shared.gsc
    0x5F85E82374C52031ULL, // zm_common/load.gsc
    0x27C3142D6F9A8B5BULL, // core_common/load.gsc
    0x494D5EE03F7570DDULL, // mp_common/load.gsc
    0x044A808F35432AA1ULL, // unknown
};
// The "safe" include slot 5 in the first surrogate holds math_shared and may
// be overwritten when the include table has no slack.
static constexpr uint64_t kSafeSlotValue  = 0x49E73DD2E9D9D345ULL;

// ScriptParseTree field offsets verified against the game's layout.
static constexpr uint32_t kOffBuffer      = 0x08; // SPT entry -> buffer ptr
static constexpr uint32_t kOffName        = 0x10; // GSC buffer -> ScriptName
static constexpr uint32_t kOffIncCount    = 0x24; // GSC buffer -> include count (u16)
static constexpr uint32_t kOffNextSec     = 0x2C; // GSC buffer -> next section (u32)
static constexpr uint32_t kOffCrc         = 0x08; // GSC buffer -> checksum (u32)
static constexpr uint32_t kOffIncTable    = 0x34; // GSC buffer -> include table offset (u32)

// ---- state ----------------------------------------------------------------
static uint64_t g_base = 0;
static char*    g_staged = nullptr;
static size_t   g_stagedLen = 0;
static uint64_t g_stagedHash = 0;   // FNV-1a64 of the currently staged bytes
static uint64_t g_installed = 0;
static bool     g_installing = false;
static uint64_t g_savedHeader = 0;
static uint8_t  g_savedEntry[0x18] = {0};
static bool     g_hasSavedEntry = false;
static int      g_appliedIndex = -1;      // which configured script is installed
static uint64_t g_installedTarget = 0;    // target hash used for the current install (re-resolve helper)

// The installed buffer is owned by the game until it rebuilds its parsetree.
// restoreInstalledEntry() must not free it immediately. Retire it into a ring
// and free the oldest entry only when the ring wraps, or at shutdown.
static constexpr int kRetiredCapacity = 16;
static char* g_retiredBuffers[kRetiredCapacity] = {};
static int g_retiredHead = 0;

static void retireBuffer(char* p) {
    if (!p) return;
    if (g_retiredBuffers[g_retiredHead])
        free(g_retiredBuffers[g_retiredHead]);
    g_retiredBuffers[g_retiredHead] = p;
    g_retiredHead = (g_retiredHead + 1) % kRetiredCapacity;
}

static void freeRetiredBuffers() {
    for (int i = 0; i < kRetiredCapacity; ++i) {
        free(g_retiredBuffers[i]);
        g_retiredBuffers[i] = nullptr;
    }
    g_retiredHead = 0;
}

static t9::ConfigScript g_scripts[64];
static int g_scriptCount = 0;
static bool g_ready = false;

using DbFindFn = uint64_t (*)(int type, uint64_t hash, char flag, int a4);
static DbFindFn g_dbFind = nullptr;

// Every surrogate include-table edit patchSurrogateInclude() makes is recorded
// so restoreInstalledEntry() can put the exact original bytes back. Game-owned
// buffers are never ours to leave modified.
struct IncludePatch {
    uint64_t buf;         // surrogate GSC buffer address
    uint32_t countOff;    // offset of include count inside that buffer
    uint16_t oldCount;    // include count before our edit
    uint32_t slotOff;     // offset of the include slot we wrote
    uint64_t oldSlot;     // 8-byte slot value before our edit
    bool     countChanged;// true for an append (count field was modified)
};
static IncludePatch g_includePatches[5];
static int g_includePatchCount = 0;

static bool readBytes(void* dst, uint64_t addr, uint32_t len) {
    if (!addr || !len) return false;
    // The pool-descriptor candidates below are version-specific guesses. A
    // wrong one must read as a failure, not fault the plugin.
    if (!readableEnd((uintptr_t)addr, len)) return false;
    memcpy(dst, (const void*)addr, len);
    return true;
}
static bool writeBytes(void* src, uint64_t addr, uint32_t len) {
    if (!addr || !len) return false;
    return gh_write(src, addr, len) == 0;
}

static bool isGsccPath(const char* path) {
    size_t len=strlen(path);
    return (len>5 && !strcasecmp(path+len-5,".gscc")) ||
           (len>7 && !strcasecmp(path+len-7,".gscbin"));
}
// Cheap content fingerprint for staged .gscc bytes (FNV-1a 64).
static uint64_t stagedFingerprint(const char* data, size_t len) {
    uint64_t h = 0xCBF29CE484222325ULL;
    for (size_t i=0;i<len;++i) { h ^= (uint8_t)data[i]; h *= 0x100000001B3ULL; }
    return h;
}
struct DirentT9 { uint32_t d_fileno; uint16_t d_reclen; uint8_t d_type, d_namlen; char d_name[256]; };
static void scanFolder(const char* folder, t9::Mode mode) {
    int dfd=sceKernelOpen(folder, SCE_KERNEL_O_RDONLY|SCE_KERNEL_O_DIRECTORY, 0);
    if (dfd<0) return;
    char buf[8192];
    int bytes=sceKernelGetdents(dfd, buf, sizeof(buf));
    sceKernelClose(dfd);
    if (bytes<=0) return;
    int off=0;
    while (off+8<=bytes && g_scriptCount<64) {
        DirentT9* e=(DirentT9*)(buf+off);
        if (e->d_reclen<8 || off+e->d_reclen>bytes) break;
        e->d_name[e->d_namlen]='\0';
        if (isGsccPath(e->d_name)) {
            char full[512];
            snprintf(full,sizeof(full),"%s/%s",folder,e->d_name);
            // Avoid duplicating a path already added via file.data in the INI.
            bool dup=false;
            for (int k=0;k<g_scriptCount;++k)
                if (!strcmp(g_scripts[k].dataPath,full)) { dup=true; break; }
            if (!dup) {
                t9::ConfigScript* s=&g_scripts[g_scriptCount++];
                memset(s,0,sizeof(*s));
                snprintf(s->name,sizeof(s->name),"%s",e->d_name);
                snprintf(s->dataPath,sizeof(s->dataPath),"%s",full);
                s->mode=mode; s->index=-1;
            }
        }
        off+=e->d_reclen;
    }
}
static void parseConfigFile(const char* path) {
    size_t len=0;
    char* text=readWholeFile(path,&len,64*1024);
    if (!text) return;
    IniParser ini(text);
    char dataPath[512]={0}, name[128]={0};
    t9::Mode pendingMode = t9::MODE_ZM;
    const char* key,*val;
    while (ini.next(&key,&val) && g_scriptCount<64) {
        if (!strcmp(key,"file.data")||!strcmp(key,"file_data")||!strcmp(key,"data")) {
            strncpy(dataPath,val,sizeof(dataPath)-1);
            if (dataPath[0]) {
                t9::ConfigScript* sc=&g_scripts[g_scriptCount++];
                memset(sc,0,sizeof(*sc));
                strncpy(sc->dataPath,dataPath,sizeof(sc->dataPath)-1);
                strncpy(sc->name,name[0]?name:dataPath,sizeof(sc->name)-1);
                // Mode from explicit file.mode, else infer from the /mp/ path.
                t9::Mode m = pendingMode;
                char pathLower[512];
                snprintf(pathLower,sizeof(pathLower),"%s",dataPath);
                for (char* p=pathLower; *p; ++p) if (*p>='A'&&*p<='Z') *p+=32;
                if (strstr(pathLower,"/mp/") || strstr(pathLower,"\\mp\\")) m = t9::MODE_MP;
                sc->mode=m; sc->index=-1;
                name[0]='\0'; dataPath[0]='\0'; pendingMode=t9::MODE_ZM;
            }
        } else if (!strcmp(key,"name")) strncpy(name,val,sizeof(name)-1);
        else if (!strcmp(key,"file.mode")||!strcmp(key,"file_mode")) {
            pendingMode = (!strcasecmp(val,"mp")||!strcmp(val,"1")) ? t9::MODE_MP : t9::MODE_ZM;
        }
    }
}

// ---- SPT entry lookup -----------------------------------------------------
// Resolve an SPT entry by name hash. Prefer the game's read-only DB lookup;
// fall back to scanning the SPT pool via its descriptor. Both possible base
// conventions are tried.
static uint64_t findSptEntry(uint64_t hash) {
    if (g_dbFind) {
        uint64_t hdr = g_dbFind(68, hash, 1, -1);
        if (hdr) return hdr;
    }
    const uint64_t descs[2] = {
        g_base + 0x5ABB480ULL,  // value as VA (base 0x400000)
        g_base + 0x1ABB480ULL,  // value as RVA
    };
    for (uint64_t desc : descs) {
        uint64_t base = 0; uint32_t count = 0;
        if (!readBytes(&base, desc, 8) || !readBytes(&count, desc + 0x14, 4)) continue;
        if (!base || count == 0 || count > 1000000) continue;
        dbgPrint("[T9] SPT pool desc=0x%llX base=0x%llX count=%u",
                 (unsigned long long)desc, (unsigned long long)base, count);
        uint8_t chunk[0x18 * 128];
        for (uint32_t i = 0; i < count; i += 128) {
            uint32_t n = (count - i) > 128 ? 128 : (count - i);
            if (!readBytes(chunk, base + i * 0x18, n * 0x18)) break;
            for (uint32_t j = 0; j < n; ++j) {
                uint64_t h = *(uint64_t*)(chunk + j * 0x18);
                if ((h & 0x7FFFFFFFFFFFFFFFULL) == hash) {
                    uint64_t e = base + (i + j) * 0x18;
                    dbgPrint("[T9] pool hit hash=0x%llX entry=0x%llX",
                             (unsigned long long)hash, (unsigned long long)e);
                    return e;
                }
            }
        }
    }
    return 0;
}

// Undo the surrogate include-table edits recorded by patchSurrogateInclude().
// Restore the count first so the appended slot drops out of the counted range,
// then put back the exact slot bytes we overwrote.
static void revertIncludePatches() {
    for (int i = 0; i < g_includePatchCount; ++i) {
        const IncludePatch& p = g_includePatches[i];
        uint16_t oldCount = p.oldCount;
        uint64_t oldSlot = p.oldSlot;
        if (p.countChanged)
            writeBytes(&oldCount, p.buf + p.countOff, sizeof(oldCount));
        writeBytes(&oldSlot, p.buf + p.slotOff, sizeof(oldSlot));
    }
    g_includePatchCount = 0;
}

// Restore the pristine SPT entry for the installed target. Re-resolve the
// header by hash at restore time: after a map reload / parsetree rebuild the
// pool may have been reallocated, so g_savedHeader can be stale. Prefer a
// freshly-resolved header; if resolution fails, fall back to the saved one as
// the game may simply not have rebuilt the pool.
//
// installStaged() touched only the buffer pointer (+0x08) and the size (+0x10).
// Restore just those two fields on top of the freshly-read entry; copying the
// whole 0x18 snapshot would clobber the new pool's hash/metadata with stale
// values from the old pool.
static void restoreInstalledEntry() {
    if (!g_hasSavedEntry) return;
    uint64_t hdr = 0;
    if (g_installedTarget) hdr = findSptEntry(g_installedTarget);
    if (!hdr) hdr = g_savedHeader;
    if (hdr) {
        uint8_t entry[0x18];
        if (readBytes(entry, hdr, sizeof(entry))) {
            memcpy(entry + kOffBuffer, g_savedEntry + kOffBuffer, 8);
            memcpy(entry + 0x10, g_savedEntry + 0x10, 4);
            if (writeBytes(entry, hdr, sizeof(entry)))
                dbgPrint("[T9] restored SPT entry via hdr=0x%llX (saved=0x%llX)",
                         (unsigned long long)hdr, (unsigned long long)g_savedHeader);
            else
                errPrint("[T9] restore SPT entry write failed hdr=0x%llX",
                         (unsigned long long)hdr);
        }
    }
    // Put the surrogate include tables back before retiring our buffer.
    revertIncludePatches();
    retireBuffer((char*)g_installed);
    g_installed = 0;
    g_hasSavedEntry = false;
    g_savedHeader = 0;
    g_installedTarget = 0;
}

// ---- include-table patch (the step that makes the game load our script) ---
static void recordIncludePatch(uint64_t buf, uint32_t countOff, uint16_t oldCount,
                               uint32_t slotOff, uint64_t oldSlot, bool countChanged) {
    if (g_includePatchCount >= (int)(sizeof(g_includePatches) / sizeof(g_includePatches[0])))
        return;
    IncludePatch& p = g_includePatches[g_includePatchCount++];
    p.buf = buf;
    p.countOff = countOff;
    p.oldCount = oldCount;
    p.slotOff = slotOff;
    p.oldSlot = oldSlot;
    p.countChanged = countChanged;
}

static bool patchSurrogateInclude(uint64_t surHash, uint64_t surHdr, uint64_t targetHash) {
    uint64_t surBuf = 0;
    if (!readBytes(&surBuf, surHdr + kOffBuffer, 8) || !surBuf) return false;

    uint16_t incCount = 0;
    uint32_t incOff = 0, nextSec = 0;
    if (!readBytes(&incCount, surBuf + kOffIncCount, 2)) return false;
    if (!readBytes(&incOff,   surBuf + kOffIncTable, 4) || !incOff) return false;
    readBytes(&nextSec, surBuf + kOffNextSec, 4);
    dbgPrint("[T9] surrogate 0x%llX buf=0x%llX incCount=%u incOff=0x%X nextSec=0x%X",
             (unsigned long long)surHash, (unsigned long long)surBuf,
             incCount, incOff, nextSec);
    if (incCount > 256) return false;

    uint64_t table[256];
    if (!readBytes(table, surBuf + incOff, incCount * 8)) return false;
    for (uint16_t i = 0; i < incCount; ++i) {
        if ((table[i] & 0x7FFFFFFFFFFFFFFFULL) == targetHash) {
            dbgPrint("[T9] surrogate already includes target");
            return true;
        }
    }

    // Append if the include table still has slack before the next section.
    uint32_t end = incOff + (uint32_t)(incCount + 1) * 8;
    if (!nextSec || end <= nextSec) {
        uint64_t h = targetHash;
        const uint32_t slotOff = incOff + (uint32_t)incCount * 8;
        uint64_t oldSlot = 0;
        readBytes(&oldSlot, surBuf + slotOff, 8); // slack bytes, restored verbatim
        if (!writeBytes(&h, surBuf + slotOff, 8)) return false;
        uint16_t nc = incCount + 1;
        if (!writeBytes(&nc, surBuf + kOffIncCount, 2)) {
            // Slot is already changed even though the count write failed.
            recordIncludePatch(surBuf, kOffIncCount, incCount, slotOff, oldSlot, false);
            return false;
        }
        recordIncludePatch(surBuf, kOffIncCount, incCount, slotOff, oldSlot, true);
        dbgPrint("[T9] APPENDED target at include slot %u", incCount);
        return true;
    }

    // Table full: overwrite the known-safe slot 5 (math_shared) in the first
    // surrogate, exactly as the working PRX does.
    if (surHash == kSurrogates[0] && incCount > 5) {
        uint64_t slot = 0;
        const uint32_t slotOff = incOff + 5 * 8;
        if (!readBytes(&slot, surBuf + slotOff, 8)) return false;
        if (slot == kSafeSlotValue) {
            uint64_t h = targetHash;
            if (!writeBytes(&h, surBuf + slotOff, 8)) return false;
            // The count field was not touched by an overwrite.
            recordIncludePatch(surBuf, kOffIncCount, incCount, slotOff, slot, false);
            dbgPrint("[T9] OVERWROTE safe slot 5 with target");
            return true;
        }
    }
    dbgPrint("[T9] include table full, no safe slot");
    return false;
}

// ---- the buffer swap ------------------------------------------------------
static void installStaged(uint64_t header) {
    if (g_installing) return;
    if (!g_staged || g_stagedLen < 0x58 || !header) return;
    g_installing = true;

    uint64_t curBuf = 0;
    if (!readBytes(&curBuf, header + kOffBuffer, 8) || !curBuf) { g_installing=false; return; }
    if (curBuf == g_installed) { g_installing=false; return; }

    // Copy the original checksum (u32 @ +0x08) and ScriptName (u64 @ +0x10).
    uint8_t ob[0x18] = {0};
    if (!readBytes(ob, curBuf, sizeof(ob))) { g_installing=false; return; }
    uint64_t magic = *(uint64_t*)ob;
    uint64_t crc8  = *(uint64_t*)(ob + kOffCrc);   // 8-byte "oldCrc8"
    uint64_t name  = *(uint64_t*)(ob + kOffName);
    if (magic != kGsccMagic || *(uint64_t*)g_staged != magic) { g_installing=false; return; }

    char* dst = (char*)malloc(g_stagedLen);
    if (!dst) { g_installing=false; return; }
    memcpy(dst, g_staged, g_stagedLen);

    if (name) *(uint64_t*)(dst + kOffName) = name; // ScriptName
    *(uint64_t*)(dst + kOffCrc) = crc8;            // oldCrc8 (8 bytes)

    // Some compiled menus prefix every string-table entry with a 0x8B byte.
    // The game's loader expects offsets past that
    // prefix, so shift each string offset +3. Guarded by the exact 0x8B/0x00
    // pattern over ALL entries plus the section-end check, so menu files from
    // other compilers (which have no such prefix) are left untouched.
    {
        // All cursor math is 64-bit and every access is checked by subtraction,
        // so a corrupt .gscc cannot wrap an offset into a valid-looking range.
        const uint64_t limit = (uint64_t)g_stagedLen;
        uint16_t strCount = *(uint16_t*)(dst + 0x18);
        uint64_t strOff   = *(uint32_t*)(dst + 0x30);
        bool ok = (strCount > 0) && (strOff <= limit) && (limit - strOff >= 8);
        uint64_t p = strOff;
        for (uint16_t i = 0; ok && i < strCount; ++i) {
            if (p > limit || limit - p < 8) { ok = false; break; }
            uint64_t so = *(uint32_t*)(dst + p);
            uint64_t na = *(uint8_t*)(dst + p + 4);
            if (so > limit || limit - so < 4 ||
                (uint8_t)dst[so] != 0x8B || (uint8_t)dst[so + 2] != 0x00) { ok = false; break; }
            uint64_t step = 8 + 4 * na;
            if (p > limit || limit - p < step) { ok = false; break; }
            p += step;
        }
        if (ok && p == *(uint32_t*)(dst + 0x44)) {
            p = strOff;
            for (uint16_t i = 0; i < strCount; ++i) {
                if (p > limit || limit - p < 8) break;
                *(uint32_t*)(dst + p) += 3u;
                uint64_t step = 8 + 4 * (uint64_t)(uint8_t)dst[p + 4];
                if (p > limit || limit - p < step) break;
                p += step;
            }
            dbgPrint("[T9] string-table repointed %u entries", strCount);
        }
    }

    // NOTE: no $notif_checkum bytecode patch. The canonical method only copies
    // oldCrc8/oldName into the compiled buffer. Patching the export's bytecode
    // corrupted the script (black screen).

    // Redirect the whole SPT entry (buffer pointer AND size field). Leaving the
    // old size would make the loader read only part of the script. The game
    // links it on the next parsetree build (no ScrLink call).
    uint8_t entry[0x18];
    if (!readBytes(entry, header, sizeof(entry))) { free(dst); g_installing=false; return; }
    uint8_t original[0x18];
    memcpy(original, entry, sizeof(entry));
    *(uint64_t*)(entry + kOffBuffer) = (uint64_t)dst;
    *(uint32_t*)(entry + 0x10) = (uint32_t)g_stagedLen;
    if (!writeBytes(entry, header, sizeof(entry))) {
        errPrint("[T9] SPT entry write failed, install aborted");
        free(dst);
        g_installing = false;
        return; // g_installed / g_savedEntry / g_savedHeader stay untouched
    }
    // Commit state only after the entry really points at the new buffer.
    if (!g_savedHeader) g_savedHeader = header;
    if (!g_hasSavedEntry) { memcpy(g_savedEntry, original, sizeof(original)); g_hasSavedEntry = true; }
    g_installed = (uint64_t)dst;

    dbgPrint("[T9] INSTALLED hdr=0x%llX orig=0x%llX -> 0x%llX len=%u crc8=0x%llX",
             (unsigned long long)header, (unsigned long long)curBuf,
             (unsigned long long)dst, (unsigned)g_stagedLen,
             (unsigned long long)crc8);
    g_installing=false;
}

// ---- public API -----------------------------------------------------------
uint64_t t9::hashString(const char* text) {
    uint64_t h=0xCBF29CE484222325ULL;
    if (!text) return 0;
    for (const unsigned char* p=(const unsigned char*)text; *p; ++p) {
        char c=(char)*p;
        if (c>='A'&&c<='Z') c+='a'-'A';
        if (c=='\\') c='/';
        h^=(uint64_t)c; h*=0x100000001B3ULL;
    }
    return h & 0x7FFFFFFFFFFFFFFFULL; // 63-bit FNV-1a, as used by the game
}

// Re-read config + rescan the mode folders into g_scripts. Used by both init()
// and reloadConfig() so a GUI refresh picks up new/changed .gscc files.
// Returns the new script count. Does NOT touch the installed slot.
static int loadConfigScripts() {
    g_scriptCount = 0;
    static const char* folders[] = { "/data/DeadOps/t9", "/data/t9" };
    for (const char* f : folders) {
        char path[512];
        snprintf(path,sizeof(path),"%s/t9_offsets.ini",f);
        parseConfigFile(path);
    }
    scanFolder("/data/DeadOps/t9/zm", t9::MODE_ZM);
    scanFolder("/data/DeadOps/t9/mp", t9::MODE_MP);
    return g_scriptCount;
}

bool t9::init(uint64_t base) {
    g_base = base;
    g_ready = false;
    if (!base) { DO_ERR("inject", "T9 init FAILED: no base"); return false; }

    loadConfigScripts();

    if (g_scriptCount > 0) {
        size_t len=0;
        char* data=readWholeFile(g_scripts[0].dataPath,&len,kMaxScriptSize);
        if (data && len>=0x40 && *(uint64_t*)data==kGsccMagic) {
            if (g_staged) free(g_staged);
            g_staged=data; g_stagedLen=len;
            g_stagedHash=stagedFingerprint(data, len);
            dbgPrint("[T9] staged %s len=%zu", g_scripts[0].name, len);
        } else {
            if (data) free(data);
            DO_ERR("inject", "T9 stage failed for %s", g_scripts[0].dataPath);
        }
    }

    // Read-only DB lookup; no detour is installed (that caused the crash).
    // The address is version-specific, so bind it only when it lands in an
    // executable mapping and starts with a plausible x86-64 prologue. On a
    // mismatch stay null and findSptEntry() falls back to the pool scan only.
    g_dbFind = nullptr;
    const uint64_t fn = g_base + (kDbLookupAddr - 0x400000ULL);
    SceKernelVirtualQueryInfo vq;
    memset(&vq, 0, sizeof(vq));
    const bool exec = sceKernelVirtualQuery((void*)(uintptr_t)fn, 0, &vq, sizeof(vq)) >= 0 &&
                      (vq.protection & 4) != 0 &&
                      fn >= (uint64_t)vq.start && fn < (uint64_t)vq.end;
    uint8_t pro[8] = {0};
    if (exec && readBytes(pro, fn, sizeof(pro))) {
        // push rbp / push r12-r15 / REX prefix / sub rsp / xor / push / jmp-call
        static const uint8_t kPrologueBytes[] = {
            0x55, 0x41, 0x40, 0x48, 0x49, 0x4C, 0x4D,
            0x31, 0x33, 0x53, 0x56, 0x57, 0xe8, 0xe9, 0xf3
        };
        bool plausible = false;
        for (uint8_t b : kPrologueBytes) {
            if (pro[0] == b) { plausible = true; break; }
        }
        if (plausible) g_dbFind = (DbFindFn)fn;
    }
    dbgPrint("[T9] DB lookup %s @0x%llX", g_dbFind ? "bound" : "unbound - pool scan only",
             (unsigned long long)fn);
    g_ready = true;
    dbgPrint("[T9] init OK scripts=%d", g_scriptCount);
    return true;
}

bool t9::isReady() { return g_ready; }
void t9::logStatus() {
    dbgPrint("[T9] ready=%d staged=%d installed=0x%llX scripts=%d",
             g_ready?1:0, g_staged?1:0, (unsigned long long)g_installed, g_scriptCount);
}
int t9::reloadConfig() {
    // Remember the path/name of the script currently installed so we can keep
    // the applied badge and hot-reload its (possibly updated) file from disk.
    char appliedPath[512] = {0};
    if (g_installed && g_appliedIndex >= 0 && g_appliedIndex < g_scriptCount)
        snprintf(appliedPath, sizeof(appliedPath), "%s", g_scripts[g_appliedIndex].dataPath);

    loadConfigScripts(); // re-parse t9_offsets.ini + rescan zm/mp folders

    // Re-resolve the applied index against the freshly-scanned list by path.
    int newApplied = -1;
    if (appliedPath[0]) {
        for (int i = 0; i < g_scriptCount; ++i) {
            if (!strcmp(g_scripts[i].dataPath, appliedPath)) { newApplied = i; break; }
        }
    }

    // If a script is currently installed, re-read its file from disk and
    // re-install it with the fresh bytes. installStaged refuses to overwrite
    // the same buffer (curBuf == g_installed), so restore the original SPT
    // entry first, re-stage the new file, then install again. This makes a GUI
    // refresh hot-swap an updated .gscc without needing an unload+inject.
    if (g_installed) {
        if (newApplied < 0) {
            // Applied file was removed — just unload it.
            restoreInstalledEntry();
            g_appliedIndex = -1;
            dbgPrint("[T9] refresh: applied file gone, unloaded");
        } else {
            g_appliedIndex = newApplied;
            size_t len = 0;
            char* data = readWholeFile(g_scripts[newApplied].dataPath, &len, kMaxScriptSize);
            if (data && len >= 0x40 && *(uint64_t*)data == kGsccMagic) {
                uint64_t freshHash = stagedFingerprint(data, len);
                if (freshHash == g_stagedHash && g_installed) {
                    // File unchanged — no reinstall needed.
                    free(data);
                    dbgPrint("[T9] refresh: %s unchanged", g_scripts[newApplied].name);
                } else {
                    // File changed: restore pristine entry, re-stage, re-install.
                    restoreInstalledEntry();
                    if (g_staged) free(g_staged);
                    g_staged = data; g_stagedLen = len; g_stagedHash = freshHash;
                    dbgPrint("[T9] refresh re-staged %s len=%zu", g_scripts[newApplied].name, len);
                    t9::Mode mode = g_scripts[newApplied].mode;
                    uint64_t targetHash = targetHashForMode(mode);
                    // restoreInstalledEntry() reverted the surrogate include
                    // edits, so re-apply them before the fresh install.
                    for (uint64_t sh : kSurrogates) {
                        uint64_t surHdr = findSptEntry(sh);
                        if (surHdr) patchSurrogateInclude(sh, surHdr, targetHash);
                    }
                    uint64_t hdr = findSptEntry(targetHash);
                    if (hdr) { g_installedTarget = targetHash; installStaged(hdr); }
                    else dbgPrint("[T9] refresh WARN: target not found");
                    if (!g_installed) revertIncludePatches();
                }
            } else {
                if (data) free(data);
                dbgPrint("[T9] refresh stage failed for %s", g_scripts[newApplied].dataPath);
            }
        }
    } else if (newApplied >= 0) {
        // Nothing installed yet — just keep the badge correct and re-stage so
        // the next inject uses the fresh file.
        g_appliedIndex = newApplied;
        size_t len = 0;
        char* data = readWholeFile(g_scripts[newApplied].dataPath, &len, kMaxScriptSize);
        if (data && len >= 0x40 && *(uint64_t*)data == kGsccMagic) {
            if (g_staged) free(g_staged);
            g_staged = data; g_stagedLen = len; g_stagedHash = stagedFingerprint(data, len);
            dbgPrint("[T9] refresh re-staged %s len=%zu", g_scripts[newApplied].name, len);
        } else if (data) free(data);
    }
    dbgPrint("[T9] config refreshed: %d script(s)", g_scriptCount);
    return g_scriptCount;
}
int t9::getCount() { return g_scriptCount; }
const t9::ConfigScript* t9::get(int i) { return (i>=0&&i<g_scriptCount)?&g_scripts[i]:nullptr; }

// Stage the compiled .gscc for configured script i into g_staged.
static bool stageScript(int i) {
    if (i < 0 || i >= g_scriptCount) return false;
    size_t len = 0;
    char* data = readWholeFile(g_scripts[i].dataPath, &len, kMaxScriptSize);
    if (!data || len < 0x40 || *(uint64_t*)data != kGsccMagic) {
        if (data) free(data);
        return false;
    }
    if (g_staged) free(g_staged);
    g_staged = data; g_stagedLen = len;
    g_stagedHash = stagedFingerprint(data, len);
    dbgPrint("[T9] staged %s len=%zu", g_scripts[i].name, len);
    return true;
}

bool t9::apply(int i, char* status, size_t statusCap) {
    // Single slot: if another script is installed, restore the original SPT
    // entry first so the newly selected menu can take the slot.
    if (g_installed && g_appliedIndex != i) {
        restoreInstalledEntry();
    }

    // Stage the specifically selected script (not always #0), then install.
    if (!g_installed && stageScript(i)) {
        // Pick the target by mode: ZM and MP use DIFFERENT clientids scripts.
        t9::Mode mode = (i >= 0 && i < g_scriptCount) ? g_scripts[i].mode : t9::MODE_ZM;
        uint64_t targetHash = targetHashForMode(mode);
        dbgPrint("[T9] mode=%s target=0x%llX", mode==t9::MODE_MP?"MP":"ZM", (unsigned long long)targetHash);

        // Resolve all surrogates first and patch their include tables so the
        // game's own script loader will pull our target in on map reload.
        // The surrogate list covers both ZM (zm_common/load) and MP (mp_common/load).
        int patched = 0;
        for (uint64_t sh : kSurrogates) {
            uint64_t surHdr = findSptEntry(sh);
            dbgPrint("[T9] surrogate 0x%llX -> hdr 0x%llX", (unsigned long long)sh, (unsigned long long)surHdr);
            if (!surHdr) continue;
            if (patchSurrogateInclude(sh, surHdr, targetHash)) ++patched;
        }
        dbgPrint("[T9] surrogates patched=%d", patched);

        uint64_t hdr = findSptEntry(targetHash);
        dbgPrint("[T9] target lookup -> 0x%llX", (unsigned long long)hdr);
        if (hdr) { g_installedTarget = targetHash; installStaged(hdr); }
        else dbgPrint("[T9] WARN: target not found for this mode");
        if (!g_installed) revertIncludePatches();
    }
    bool ok = g_installed != 0;
    if (ok) g_appliedIndex = i;
    if (status && statusCap)
        snprintf(status,statusCap, ok?"installed - reload map to activate":"install failed");
    return ok;
}
bool t9::unapply(int i) {
    if (!g_installed || i != g_appliedIndex) return false;
    // Restore the original SPT entry (buffer + size). The game's teardown and
    // next parsetree build will walk the real asset again.
    restoreInstalledEntry();
    g_appliedIndex = -1;
    return true;
}
bool t9::isApplied(int i) { return g_installed != 0 && i == g_appliedIndex; }
void t9::tick() { /* no-op: the game loads our buffer on map reload */ }

void t9::shutdown() {
    // No detour to remove - the canonical method installs none.
    // Restore the whole SPT entry (buffer + size) to the original asset so
    // teardown walks a real game buffer. The installed buffer is retired, not
    // freed here: the game may still hold a pointer into it during teardown.
    restoreInstalledEntry();
    retireBuffer((char*)g_installed);
    freeRetiredBuffers();
    free(g_staged);
    g_staged=nullptr; g_stagedLen=0; g_stagedHash=0; g_installed=0;
    g_savedHeader=0;
    g_hasSavedEntry=false;
    g_appliedIndex=-1;
    g_ready=false; g_scriptCount=0;
    memset(g_scripts,0,sizeof(g_scripts));
}
