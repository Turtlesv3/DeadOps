#include "goldhen.h"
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

static int gh_cmd(uint64_t cmd, void* data) {
    return (int)gh_syscall_cmd(500, cmd, data);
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
