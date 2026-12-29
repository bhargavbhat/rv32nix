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
    PROC_MAX_FDS = CFG_MAX_FDS
};
enum
{
    PROC_UNUSED = 0,
    PROC_READY = 1,
    PROC_RUNNING = 2,
    PROC_STOPPED = 3,
    PROC_ZOMBIE = 4
};

typedef char proc_stack_size_ok[(PROC_STACK_SIZE / 4 <= 255) ? 1 : -1];
typedef char shell_stack_ok[(SHELL_STACK_SIZE / 4 <= 255) ? 1 : -1];
typedef char proc_slots_ok[((MAX_PROCS - 1) <= BG_STACK_COUNT &&
                                             (MAX_PROCS & (MAX_PROCS - 1)) == 0) ? 1 : -1];
struct proc
{
    uint16_t cwd;
    uint8_t sp4;
    uint8_t pending;
    uint8_t blocked;
    uint8_t state;
    uint8_t status;
    uint8_t parent;
    uint8_t open[PROC_MAX_FDS][RV32FS_OPEN_BYTES];
};

typedef char proc_size_ok[(sizeof(struct proc) == 20) ? 1 : -1];
typedef char proc_open_off[(offsetof(struct proc, open) == 8) ? 1 : -1];
typedef char proc_sp4_off[(offsetof(struct proc, sp4) == 2) ? 1 : -1];

void proc_init(int root_cwd);
struct proc *proc_current(void);
uint8_t *proc_open_state(int pid, int slot);
int proc_stack_ok(const void *p, int len);
int proc_spawn(void (*entry)(void));
void proc_exit(int status);
int proc_kill(int pid, int sig);
int proc_wait(int pid);
void sched(int force);
void sched0(void);
