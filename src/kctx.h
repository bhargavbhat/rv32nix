#pragma once
#include <stdint.h>
#include <stddef.h>
#include "config.h"
#include "rv32fs.h"
#include "process.h"

struct hal_ops;

struct kctx
{
    const struct hal_ops *hal;
    uint32_t hal_state[2];
    uint32_t sched_last_cycle;
    uint32_t sched_quantum;
    volatile uint32_t irq_count;
    struct proc procs[MAX_PROCS];
    uint8_t open_state[MAX_PROCS][PROC_MAX_FDS][RV32FS_OPEN_BYTES];
    volatile uint8_t need_sched;
    uint8_t current_pid;
    struct rv32fs_work fs_work;
};

typedef char kctx_size_ok[(sizeof(struct kctx) == 96) ? 1 : -1];
typedef char kctx_ptr_ok[(sizeof(void *) == 4) ? 1 : -1];
typedef char kctx_hal_state_off[(offsetof(struct kctx, hal_state) == 4) ? 1 : -1];
typedef char kctx_irq_count_off[(offsetof(struct kctx, irq_count) == 20) ? 1 : -1];
typedef char kctx_procs_off[(offsetof(struct kctx, procs) == 24) ? 1 : -1];
typedef char kctx_open_state_off[(offsetof(struct kctx, open_state) == 38) ? 1 : -1];
typedef char kctx_fs_work_off[(offsetof(struct kctx, fs_work) == 56) ? 1 : -1];

extern struct kctx kctx;
