#pragma once
#include <stdint.h>
#include <stddef.h>
#include "config.h"
#include "rv32fs.h"
#include "process.h"

struct kctx
{
    uint32_t hal_state[2];
    struct proc procs[MAX_PROCS];
    uint8_t open_state[MAX_PROCS][CFG_MAX_FDS][RV32FS_OPEN_BYTES];
    volatile uint8_t need_sched;
    uint8_t current_pid;
    uint8_t fs_mounted;
    uint8_t fg_pid;
    struct rv32fs_work fs_work;
    uint16_t fs_seq[2];
    uint8_t fs_cursor[2];
    volatile uint16_t irq_count;
};

typedef char kctx_size_ok[(sizeof(struct kctx) == 76) ? 1 : -1];
typedef char kctx_ptr_ok[(sizeof(void *) == 4) ? 1 : -1];
typedef char kctx_hal_state_off[(offsetof(struct kctx, hal_state) == 0) ? 1 : -1];
typedef char kctx_irq_count_off[(offsetof(struct kctx, irq_count) == 74) ? 1 : -1];
typedef char kctx_procs_off[(offsetof(struct kctx, procs) == 8) ? 1 : -1];
typedef char kctx_open_state_off[(offsetof(struct kctx, open_state) == 24) ? 1 : -1];
typedef char kctx_need_sched_off[(offsetof(struct kctx, need_sched) == 48) ? 1 : -1];
typedef char kctx_current_pid_off[(offsetof(struct kctx, current_pid) == 49) ? 1 : -1];
typedef char kctx_fs_work_off[(offsetof(struct kctx, fs_work) == 52) ? 1 : -1];
typedef char kctx_fs_seq_off[(offsetof(struct kctx, fs_seq) == 68) ? 1 : -1];
typedef char kctx_fs_cursor_off[(offsetof(struct kctx, fs_cursor) == 72) ? 1 : -1];
typedef char kctx_fs_mounted_off[(offsetof(struct kctx, fs_mounted) == 50) ? 1 : -1];
typedef char kctx_fg_pid_off[(offsetof(struct kctx, fg_pid) == 51) ? 1 : -1];

extern struct kctx kctx;
