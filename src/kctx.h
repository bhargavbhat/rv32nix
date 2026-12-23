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
    volatile uint32_t irq_count;
    struct proc procs[MAX_PROCS];
    uint8_t open_state[MAX_PROCS][PROC_MAX_FDS][RV32FS_OPEN_BYTES];
    volatile uint8_t need_sched;
    uint8_t current_pid;
    uint8_t fs_mounted;
    uint8_t pad0;
    struct rv32fs_work fs_work;
    uint32_t fs_seq[2];
    uint8_t fs_cursor[2];
};

typedef char kctx_size_ok[(sizeof(struct kctx) == 92) ? 1 : -1];
typedef char kctx_ptr_ok[(sizeof(void *) == 4) ? 1 : -1];
typedef char kctx_hal_state_off[(offsetof(struct kctx, hal_state) == 4) ? 1 : -1];
typedef char kctx_irq_count_off[(offsetof(struct kctx, irq_count) == 12) ? 1 : -1];
typedef char kctx_procs_off[(offsetof(struct kctx, procs) == 16) ? 1 : -1];
typedef char kctx_open_state_off[(offsetof(struct kctx, open_state) == 32) ? 1 : -1];
typedef char kctx_need_sched_off[(offsetof(struct kctx, need_sched) == 56) ? 1 : -1];
typedef char kctx_fs_work_off[(offsetof(struct kctx, fs_work) == 60) ? 1 : -1];
typedef char kctx_fs_seq_off[(offsetof(struct kctx, fs_seq) == 80) ? 1 : -1];
typedef char kctx_fs_cursor_off[(offsetof(struct kctx, fs_cursor) == 88) ? 1 : -1];
typedef char kctx_fs_mounted_off[(offsetof(struct kctx, fs_mounted) == 58) ? 1 : -1];

extern struct kctx kctx;
