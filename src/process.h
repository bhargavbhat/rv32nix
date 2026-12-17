#pragma once
#include <stdint.h>
#include "syscall.h"

enum
{
    MAX_PROCS = 2,
    PROC_STACK_SIZE = 64,
    PROC_MAX_FDS = 2
};
enum
{
    PROC_UNUSED = 0,
    PROC_READY = 1,
    PROC_RUNNING = 2
};

static const uint32_t PROC_QUANTUM_CYCLES = 1000000u;

struct proc_fd
{
    int16_t id;
    uint8_t pos;
};

struct proc
{
    uint32_t sp;
    int cwd_inum;
    uint8_t pid;
    uint8_t state;
    struct proc_fd fd[PROC_MAX_FDS];
};

extern volatile uint32_t proc_switch_count;

void proc_init(int root_cwd);
struct proc *proc_current(void);
int proc_spawn(void (*entry)(void));
void proc_exit(int status);
void sched(void);
void proc_preempt(void);
