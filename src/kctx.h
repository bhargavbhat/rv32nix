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
    volatile uint8_t need_sched;
    uint8_t current_pid;
    uint8_t fs_mounted;
    uint8_t fg_pid;
    uint8_t preempt_count;
    struct rv32fs_work fs_work;
    uint16_t fs_seq[2];
    uint8_t fs_cursor[2];
    uint8_t boot_done;
    uint8_t bg_pid;
};

typedef char kctx_size_ok[(sizeof(struct kctx) == 220) ? 1 : -1];
typedef char kctx_ptr_ok[(sizeof(void *) == 4) ? 1 : -1];
typedef char kctx_hal_state_off[(offsetof(struct kctx, hal_state) == 0) ? 1 : -1];
typedef char kctx_procs_off[(offsetof(struct kctx, procs) == 8) ? 1 : -1];
typedef char kctx_need_sched_off[(offsetof(struct kctx, need_sched) == 188) ? 1 : -1];
typedef char kctx_current_pid_off[(offsetof(struct kctx, current_pid) == 189) ? 1 : -1];
typedef char kctx_fs_work_off[(offsetof(struct kctx, fs_work) == 196) ? 1 : -1];
typedef char kctx_fs_seq_off[(offsetof(struct kctx, fs_seq) == 212) ? 1 : -1];
typedef char kctx_fs_cursor_off[(offsetof(struct kctx, fs_cursor) == 216) ? 1 : -1];
typedef char kctx_fs_mounted_off[(offsetof(struct kctx, fs_mounted) == 190) ? 1 : -1];
typedef char kctx_fg_pid_off[(offsetof(struct kctx, fg_pid) == 191) ? 1 : -1];
typedef char kctx_preempt_off[(offsetof(struct kctx, preempt_count) == 192) ? 1 : -1];
typedef char kctx_boot_done_off[(offsetof(struct kctx, boot_done) == 218) ? 1 : -1];
typedef char kctx_bg_pid_off[(offsetof(struct kctx, bg_pid) == 219) ? 1 : -1];

extern struct kctx kctx;
