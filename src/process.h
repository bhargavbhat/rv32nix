#pragma once
#include <stdint.h>
#include <stddef.h>
#include "config.h"
#include "syscall.h"
#include "userland.h"
#include "rv32fs.h"

enum
{
    MAX_PROCS = CFG_MAX_PROCS,
    PROC_MAX_FDS = CFG_MAX_FDS,
    OPEN_SLOTS = CFG_OPEN_SLOTS,
    PROC_STACK_BYTES = CFG_STACK_BYTES
};

enum
{
    PROC_UNUSED = 0,
    PROC_READY = 1,
    PROC_RUNNING = 2,
    PROC_SLEEP = 3,
    PROC_ZOMBIE = 4
};

typedef char proc_stack_ok_assert[(PROC_STACK_BYTES % 4 == 0) ? 1 : -1];

struct proc
{
    uint32_t mepc;
    uint8_t cwd;
    uint8_t sp4;
    uint8_t pending;
    uint8_t state;
    uint8_t status;
    uint8_t parent;
    uint8_t open_state[CFG_MAX_FDS][RV32FS_OPEN_BYTES];
    char input_buffer[CFG_INPUT_LEN];
    uint8_t arg_off[CFG_SHELL_ARGS];
    uint8_t input_len;
    uint8_t in_fd;
    uint8_t out_fd;
    uint8_t ring_pos;
    uint8_t ring_len;
    uint8_t cmd_argc;
    uint8_t cmd_stage;
    uint8_t cmd_delim;
};

typedef char proc_size_ok[(sizeof(struct proc) == 60) ? 1 : -1];
typedef char proc_mepc_off[(offsetof(struct proc, mepc) == 0) ? 1 : -1];
typedef char proc_cwd_off[(offsetof(struct proc, cwd) == 4) ? 1 : -1];
typedef char proc_pending_off[(offsetof(struct proc, pending) == 6) ? 1 : -1];
typedef char proc_state_off[(offsetof(struct proc, state) == 7) ? 1 : -1];
typedef char proc_status_off[(offsetof(struct proc, status) == 8) ? 1 : -1];
typedef char proc_open_off[(offsetof(struct proc, open_state) == 10) ? 1 : -1];
typedef char proc_input_off[(offsetof(struct proc, input_buffer) == 22) ? 1 : -1];

extern struct proc *volatile utask;

void proc_init(int root_cwd);
struct proc *proc_current(void);
uint8_t *proc_open_state(int pid, int slot);
static inline int proc_fd_count(int pid)
{
    (void)pid;
    return PROC_MAX_FDS;
}
int proc_stack_ok(const void *p, int len);
int proc_spawn(void (*entry)(void));
void proc_exit(int status);
int proc_kill(int pid, int sig);
int proc_wait(int pid);
void proc_sleep_locked(int chan);
void proc_wakeup(int chan);
void sched(int force);
struct trap_frame;
int sched_trap_preempt(struct trap_frame *frame);
