#pragma once
#include <stdint.h>
#include <stddef.h>
#include "filesystem.h"
#include "process.h"

struct hal_ops;

struct kctx
{
    uint8_t reserve[40];
    const struct hal_ops *hal;
    uint32_t hal_state[4];
    uint32_t sched_last_cycle;
    uint32_t sched_quantum;
    uintptr_t sched_prev_base;
    uintptr_t sched_new_sp;
    volatile uint32_t irq_count;
    struct proc procs[MAX_PROCS];
    struct proc_fd fd_table[MAX_PROCS][PROC_MAX_FDS];
    struct inode inode_list[FS_MAX_INODES];
    struct block block_pool[FS_POOL_BLOCKS];
    volatile uint16_t proc_switch_count;
    volatile uint8_t need_sched;
    uint8_t current_pid;
    uint8_t block_pool_used;
};

typedef char kctx_size_ok[(sizeof(struct kctx) == 256) ? 1 : -1];
typedef char kctx_ptr_ok[(sizeof(void *) == 4) ? 1 : -1];
typedef char kctx_hal_state_off[(offsetof(struct kctx, hal_state) == 44) ? 1 : -1];
typedef char kctx_irq_count_off[(offsetof(struct kctx, irq_count) == 76) ? 1 : -1];
typedef char kctx_procs_off[(offsetof(struct kctx, procs) == 80) ? 1 : -1];

extern struct kctx kctx;
