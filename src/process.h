#pragma once
#include <stdint.h>
#include "syscall.h"
#include "userland.h"

enum
{
    MAX_PROCS = 4,
    PROC_MAX_FDS = 2
};
enum
{
    PROC_STDIN_PIPE = 1,
    PROC_STDOUT_PIPE = 2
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
    uint8_t sp4;
    uint8_t cwd;
    uint8_t pending;
    uint8_t blocked;
    uint8_t state;
    uint8_t redirect;
    uint8_t status;
    uint8_t parent;
};

void proc_init(int root_cwd);
struct proc *proc_current(void);
int proc_current_pid(void);
int proc_stack_ok(const void *p, int len);
uint8_t *proc_open_state(int pid, int slot);
int proc_spawn(void (*entry)(void));
void proc_exit(int status);
int proc_kill(int pid, int sig);
int proc_wait(int pid);
void sched(int force);
