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
    struct proc procs[MAX_PROCS];
    volatile uint8_t need_sched;
    uint8_t current_pid;
    uint8_t fs_mounted;
    uint8_t fg_pid;
    struct rv32fs_work fs_work;
    uint16_t fs_seq[2];
    uint8_t fs_cursor[2];
    volatile uint16_t irq_count;
};

typedef char kctx_size_ok[(sizeof(struct kctx) == 80) ? 1 : -1];
typedef char kctx_ptr_ok[(sizeof(void *) == 4) ? 1 : -1];
typedef char kctx_hal_state_off[(offsetof(struct kctx, hal_state) == 4) ? 1 : -1];
typedef char kctx_irq_count_off[(offsetof(struct kctx, irq_count) == 78) ? 1 : -1];
typedef char kctx_procs_off[(offsetof(struct kctx, procs) == 12) ? 1 : -1];
typedef char kctx_need_sched_off[(offsetof(struct kctx, need_sched) == 52) ? 1 : -1];
typedef char kctx_current_pid_off[(offsetof(struct kctx, current_pid) == 53) ? 1 : -1];
typedef char kctx_fs_work_off[(offsetof(struct kctx, fs_work) == 56) ? 1 : -1];
typedef char kctx_fs_seq_off[(offsetof(struct kctx, fs_seq) == 72) ? 1 : -1];
typedef char kctx_fs_cursor_off[(offsetof(struct kctx, fs_cursor) == 76) ? 1 : -1];
typedef char kctx_fs_mounted_off[(offsetof(struct kctx, fs_mounted) == 54) ? 1 : -1];
typedef char kctx_fg_pid_off[(offsetof(struct kctx, fg_pid) == 55) ? 1 : -1];

extern struct kctx kctx;
