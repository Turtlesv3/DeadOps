#pragma once
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// GoldHEN SDK commands (syscall 500).
#define GOLDHEN_SDK_CMD_VERSION        0
#define GOLDHEN_SDK_CMD_PROCESS_INFO   4
#define GOLDHEN_SDK_CMD_PROCESS_RW     5

#define PROC_RW_FLAG_NONE_R     0x00
#define PROC_RW_FLAG_DISABLE    0x01
#define PROC_RW_FLAG_ENABLE_W   0x02
#define PROC_RW_FLAG_FORCE_W    0x04

struct proc_rw {
    uint64_t address;
    void* data;
    uint64_t length;
    uint64_t write_flags;
} __attribute__((packed));

struct proc_info {
    int pid;
    char name[40];
    char path[64];
    char titleid[16];
    char contentid[64];
    char version[6];
    uint64_t base_address;
} __attribute__((packed));

int gh_proc_info(struct proc_info* info);
int gh_read(void* dest, uint64_t address, uint32_t nbytes);
int gh_write(void* source, uint64_t destination, uint32_t nbytes);

#ifdef __cplusplus
}
#endif
