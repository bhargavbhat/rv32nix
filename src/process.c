#include "rv32nix.h"
#include "process.h"

extern void ctx_switch(uint32_t *old_sp, uint32_t new_sp);
extern void proc_trampoline(void);

static struct proc procs[MAX_PROCS];
static uint32_t proc_stacks[MAX_PROCS - 1][PROC_STACK_SIZE / 4];
static struct proc *current;
static uint32_t sched_last_cycle;
volatile uint32_t proc_switch_count;

void proc_init(int root_cwd)
{
    int i, j;
    for (i = 0; i < MAX_PROCS; i++)
    {
        procs[i].sp = 0;
        procs[i].cwd_inum = root_cwd;
        procs[i].pid = (uint8_t)i;
        procs[i].state = PROC_UNUSED;
        for (j = 0; j < PROC_MAX_FDS; j++)
            procs[i].fd[j].id = -1;
    }
    procs[0].state = PROC_RUNNING;
    current = &procs[0];
    sched_last_cycle = hal_ticks();
    proc_switch_count = 0;
}

struct proc *proc_current(void)
{
    return current;
}

int proc_spawn(void (*entry)(void))
{
    int i, j;
    for (i = 1; i < MAX_PROCS; i++)
    {
        if (procs[i].state == PROC_UNUSED)
        {
            uint32_t *top = &proc_stacks[i - 1][PROC_STACK_SIZE / 4];
            uint32_t *frame = top - 3;
            struct proc *p = &procs[i];
            frame[0] = (uint32_t)(uintptr_t)proc_trampoline;
            frame[1] = (uint32_t)(uintptr_t)entry;
            frame[2] = 0;
            p->sp = (uint32_t)(uintptr_t)frame;
            p->cwd_inum = current->cwd_inum;
            p->pid = (uint8_t)i;
            for (j = 0; j < PROC_MAX_FDS; j++)
                p->fd[j].id = -1;
            p->state = PROC_READY;
            return i;
        }
    }
    return -ENOSPC;
}

void proc_exit(int status)
{
    (void)status;
    current->state = PROC_UNUSED;
    for (;;)
        sched();
}

void sched(void)
{
    struct proc *prev = current;
    int i;
    for (i = 1; i <= MAX_PROCS; i++)
    {
        struct proc *next = &procs[(prev->pid + i) % MAX_PROCS];
        if (next->state == PROC_READY)
        {
            if (prev->state == PROC_RUNNING)
                prev->state = PROC_READY;
            next->state = PROC_RUNNING;
            current = next;
            sched_last_cycle = hal_ticks();
            proc_switch_count++;
            ctx_switch(&prev->sp, next->sp);
            return;
        }
    }
}

void proc_preempt(void)
{
    int i;
    for (i = 0; i < MAX_PROCS; i++)
    {
        if (&procs[i] != current && procs[i].state == PROC_READY)
        {
            if ((uint32_t)(hal_ticks() - sched_last_cycle) >= PROC_QUANTUM_CYCLES)
                sched();
            return;
        }
    }
}
