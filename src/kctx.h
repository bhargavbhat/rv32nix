#pragma once
#include <stdint.h>
#include <stddef.h>
#include "rv32fs.h"
#include "process.h"

struct hal_ops;

enum
{
    RV32PIPE_BYTES = 104
};

struct rv32pipe
{
    uint8_t buf[RV32PIPE_BYTES];
    uint8_t head;
    uint8_t tail;
    uint8_t count;
    uint8_t writer_done;
};

struct kctx
{
    const struct hal_ops *hal;
    uint32_t hal_state[4];
    uint32_t sched_last_cycle;
    uint32_t sched_quantum;
    uintptr_t sched_prev_base;
    uintptr_t sched_new_sp;
    volatile uint32_t irq_count;
    struct proc procs[MAX_PROCS];
    uint8_t open_state[MAX_PROCS][PROC_MAX_FDS][RV32FS_OPEN_BYTES];
    volatile uint16_t proc_switch_count;
    volatile uint8_t need_sched;
    uint8_t current_pid;
    struct rv32fs_work fs_work;
    struct rv32pipe pipe;
};

typedef char kctx_size_ok[(sizeof(struct kctx) == 256) ? 1 : -1];
typedef char kctx_ptr_ok[(sizeof(void *) == 4) ? 1 : -1];
typedef char kctx_hal_state_off[(offsetof(struct kctx, hal_state) == 4) ? 1 : -1];
typedef char kctx_irq_count_off[(offsetof(struct kctx, irq_count) == 36) ? 1 : -1];
typedef char kctx_procs_off[(offsetof(struct kctx, procs) == 40) ? 1 : -1];

extern struct kctx kctx;
