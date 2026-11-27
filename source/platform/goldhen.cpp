#include "goldhen.h"
#include "log.hpp"
#include <kernel.h>
#include <atomic>
#include <string.h>

// GoldHEN commands are exposed via Orbis syscall 500. Replicate the exact
// GoldHEN SDK approach: a standalone asm stub that loads RAX=number and issues
// the syscall, avoiding compiler inline-asm register-allocation pitfalls.
//
// FreeBSD syscall convention: number in RAX; args in RDI, RSI, RDX, R10...
extern "C" long gh_syscall_cmd(long number, uint64_t cmd, void* data);

__asm__(
    ".att_syntax prefix\n"
    ".globl gh_syscall_cmd\n"
    ".type gh_syscall_cmd,@function\n"
    "gh_syscall_cmd:\n"
    "  movq %rdi, %rax\n"   // number (arg1) -> RAX
    "  movq %rsi, %rdi\n"   // cmd (arg2) -> RDI
    "  movq %rdx, %rsi\n"   // data (arg3) -> RSI
    "  syscall\n"
    "  retq\n"
);

// Failed process_rw calls are expected during bounded memory scans, so throttle
// the diagnostic to four lines a second instead of flooding log.txt.
static void ghLogFailure(uint64_t cmd, int rc) {
    static std::atomic<uint64_t> s_lastWarnUs{0};
    uint64_t now = sceKernelGetProcessTime();
    uint64_t prev = s_lastWarnUs.load(std::memory_order_relaxed);
    if (now - prev < 250000ULL) return;
    s_lastWarnUs.store(now, std::memory_order_relaxed);
    DO_WARN("goldhen", "syscall 500 cmd=%llu failed rc=%d",
        (unsigned long long)cmd, rc);
}

static int gh_cmd(uint64_t cmd, void* data) {
    int rc = (int)gh_syscall_cmd(500, cmd, data);
    if (rc < 0) ghLogFailure(cmd, rc);
    return rc;
}

int gh_proc_info(struct proc_info* info) {
    return gh_cmd(GOLDHEN_SDK_CMD_PROCESS_INFO, info);
}

int gh_read(void* dest, uint64_t address, uint32_t nbytes) {
    struct proc_rw rw;
    rw.write_flags = PROC_RW_FLAG_NONE_R;
    rw.data = dest;
    rw.address = address;
    rw.length = nbytes;
    return gh_cmd(GOLDHEN_SDK_CMD_PROCESS_RW, &rw);
}

int gh_write(void* source, uint64_t destination, uint32_t nbytes) {
    struct proc_rw rw;
    rw.write_flags = PROC_RW_FLAG_ENABLE_W | PROC_RW_FLAG_FORCE_W;
    rw.data = source;
    rw.address = destination;
    rw.length = nbytes;
    return gh_cmd(GOLDHEN_SDK_CMD_PROCESS_RW, &rw);
}

uint32_t gh_version(void) {
    return (uint32_t)gh_cmd(GOLDHEN_SDK_CMD_VERSION, nullptr);
}

int gh_klog(const char* message) {
    return gh_cmd(GOLDHEN_SDK_CMD_KLOG, (void*)message);
}

int gh_jailbreak(struct jailbreak_backup* jb) {
    return gh_cmd(GOLDHEN_SDK_CMD_JAILBREAK, jb);
}

int gh_unjailbreak(struct jailbreak_backup* jb) {
    if (!jb) return -1;
    return gh_cmd(GOLDHEN_SDK_CMD_UNJAILBREAK, jb);
}

int gh_prx_load(const char* process_name, const char* prx_path, uint64_t* res) {
    struct proc_prx_load args;
    memset(&args, 0, sizeof(args));
    if (process_name)
        strncpy(args.process_name, process_name, sizeof(args.process_name) - 1);
    if (prx_path)
        strncpy(args.prx_path, prx_path, sizeof(args.prx_path) - 1);
    int rc = gh_cmd(GOLDHEN_SDK_CMD_PROCESS_PRX_LOAD, &args);
    if (res) *res = args.res;
    return rc;
}

int gh_prx_unload(const char* process_name, uint64_t prx_handle, uint64_t* res) {
    struct proc_prx_unload args;
    memset(&args, 0, sizeof(args));
    if (process_name)
        strncpy(args.process_name, process_name, sizeof(args.process_name) - 1);
    args.prx_handle = prx_handle;
    int rc = gh_cmd(GOLDHEN_SDK_CMD_PROCESS_PRX_UNLOAD, &args);
    if (res) *res = args.res;
    return rc;
}
