#pragma once
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// GoldHEN SDK commands, exposed through Orbis syscall 500.
// Command IDs and structures for Orbis syscall 500.
#define GOLDHEN_SDK_CMD_VERSION            0
#define GOLDHEN_SDK_CMD_KLOG               1
#define GOLDHEN_SDK_CMD_JAILBREAK          2
#define GOLDHEN_SDK_CMD_UNJAILBREAK        3
#define GOLDHEN_SDK_CMD_PROCESS_INFO       4
#define GOLDHEN_SDK_CMD_PROCESS_RW         5
#define GOLDHEN_SDK_CMD_PROCESS_PRX_LOAD   6
#define GOLDHEN_SDK_CMD_PROCESS_PRX_UNLOAD 7

#define GOLDHEN_SDK_VERSION 0x00000100

#define PROC_RW_FLAG_NONE_R  0x00
#define PROC_RW_FLAG_DISABLE 0x01
#define PROC_RW_FLAG_ENABLE_W 0x02
#define PROC_RW_FLAG_FORCE_W  0x04

struct jailbreak_backup
{
    uint32_t cr_uid;
    uint32_t cr_ruid;
    uint32_t cr_rgid;
    uint32_t cr_groups;
    uint64_t cr_paid;
    uint64_t cr_caps[2];
    void* cr_prison;
    void* fd_cdir;
    void* fd_jdir;
    void* fd_rdir;
};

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

struct proc_prx_load {
    char process_name[32];
    char prx_path[100];
    uint64_t res;
} __attribute__((packed));

struct proc_prx_unload {
    char process_name[32];
    uint64_t prx_handle;
    uint64_t res;
} __attribute__((packed));

int gh_proc_info(struct proc_info* info);
int gh_read(void* dest, uint64_t address, uint32_t nbytes);
int gh_write(void* source, uint64_t destination, uint32_t nbytes);

uint32_t gh_version(void);
int gh_klog(const char* message);
int gh_jailbreak(struct jailbreak_backup* jb);
int gh_unjailbreak(struct jailbreak_backup* jb);
int gh_prx_load(const char* process_name, const char* prx_path, uint64_t* res);
int gh_prx_unload(const char* process_name, uint64_t prx_handle, uint64_t* res);

#ifdef __cplusplus
}
#endif
