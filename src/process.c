#include "rv32nix.h"
#include "isa.h"
#include "process.h"

typedef char stack_align_ok[((SHELL_STACK_SIZE % ISA_STACK_ALIGN == 0) &&
                                                                        (PROC_STACK_SIZE % ISA_STACK_ALIGN == 0)) ? 1 : -1];

static uintptr_t proc_stack_base(int pid)
{
    return pid == 0 ? (uintptr_t)&uctx.shell_stack[0] :
           (uintptr_t)&uctx.bg_stack[pid - 1][0];
}

static uintptr_t proc_stack_size(int pid)
{
    return pid == 0 ? SHELL_STACK_SIZE : PROC_STACK_SIZE;
}

__attribute__((noinline)) void proc_init(int root_cwd)
{
    int i;
    for (i = 0; i < MAX_PROCS; i++)
    {
        kctx.procs[i].sp4 = (uint8_t)(proc_stack_size(i) >> 2);
        kctx.procs[i].cwd = (uint8_t)root_cwd;
        kctx.procs[i].parent = 0xFF;
    }
    kctx.procs[0].state = PROC_RUNNING;
    kctx.current_pid = 0;
    kctx.need_sched = 0;
}

__attribute__((noinline)) struct proc *proc_current(void)
{
    return &kctx.procs[kctx.current_pid];
}

int proc_current_pid(void)
{
    return kctx.current_pid;
}

uint8_t *proc_open_state(int pid, int slot)
{
    if (pid < 0 || pid >= MAX_PROCS || slot < 0 || slot >= PROC_MAX_FDS)
        return 0;
    return &kctx.open_state[pid][slot][0];
}

int proc_stack_ok(const void *p, int len)
{
    uintptr_t lo = proc_stack_base(kctx.current_pid);
    uintptr_t hi = lo + proc_stack_size(kctx.current_pid);
    uintptr_t a = (uintptr_t)p;
    return len >= 0 && a >= lo && a <= hi &&
           (uintptr_t)len <= hi - a;
}

int proc_spawn(void (*entry)(void))
{
    int i;
    int j;
    for (i = 1; i < MAX_PROCS; i++)
    {
        struct proc *p = &kctx.procs[i];
        if (p->state != PROC_UNUSED)
            continue;
        p->sp4 = (uint8_t)(PROC_STACK_SIZE / 4 -
                           isa_ctx_init(&uctx.bg_stack[i - 1][PROC_STACK_SIZE / 4],
                                        entry));
        p->cwd = kctx.procs[kctx.current_pid].cwd;
        p->pending = 0;
        p->blocked = 0;
        p->state = PROC_READY;
        p->status = 0;
        p->parent = kctx.current_pid;
        for (j = 0; j < PROC_MAX_FDS; j++)
            rv32fs_open_clear(&kctx.open_state[i][j][0]);
        return i;
    }
    return -ENOSPC;
}

int proc_kill(int pid, int sig)
{
    if (sig < 0 || sig >= 8 || pid < 0 || pid >= MAX_PROCS ||
            kctx.procs[pid].state == PROC_UNUSED ||
            kctx.procs[pid].state == PROC_ZOMBIE)
        return -ESRCH;
    kctx.procs[pid].pending |= (uint8_t)(1u << sig);
    return 0;
}

static __attribute__((noinline)) void proc_set_state(struct proc *p, uint8_t state,
        uint8_t status)
{
    p->state = state;
    p->status = status;
    if (p->parent != 0xFF && kctx.procs[p->parent].state != PROC_UNUSED &&
            kctx.procs[p->parent].state != PROC_ZOMBIE)
        kctx.procs[p->parent].pending |= (uint8_t)(1u << SIGCHLD);
}

void proc_exit(int status)
{
    proc_set_state(&kctx.procs[kctx.current_pid], PROC_ZOMBIE, (uint8_t)status);
    for (;;)
        sched(1);
}

int proc_wait(int pid)
{
    if (pid < 0 || pid >= MAX_PROCS ||
            kctx.procs[pid].parent != kctx.current_pid)
        return -EINVAL;
    for (;;)
    {
        struct proc *p = &kctx.procs[pid];
        if (p->state == PROC_ZOMBIE)
        {
            p->state = PROC_UNUSED;
            p->pending = 0;
            return p->status;
        }
        if (p->state == PROC_UNUSED)
            return -ESRCH;
        sched(1);
    }
}

void sched(int force)
{
    uint8_t prev_pid = kctx.current_pid;
    struct proc *cur = &kctx.procs[prev_pid];
    uint8_t eff = (uint8_t)((cur->pending & (uint8_t)~cur->blocked) |
                            (cur->pending & (uint8_t)((1u << SIGKILL) |
                                    (1u << SIGCONT))));
    int i;
    if (eff != 0)
    {
        cur->pending = (uint8_t)(cur->pending & (uint8_t)~eff);
        if ((eff & 0x1Fu) != 0)
        {
            i = 0;
            while ((eff & (1u << i)) == 0)
                i++;
            proc_set_state(cur, PROC_ZOMBIE, (uint8_t)(128 + i));
            force = 1;
        }
        if ((eff & (1u << SIGTSTP)) != 0)
        {
            proc_set_state(cur, PROC_STOPPED, SIGTSTP);
            force = 1;
        }
    }
    for (;;)
    {
        for (i = 0; i < MAX_PROCS; i++)
        {
            struct proc *p = &kctx.procs[i];
            if (p->state == PROC_STOPPED &&
                    (p->pending & (uint8_t)(1u << SIGCONT)) != 0)
            {
                p->pending &= (uint8_t)~((1u << SIGCONT) | (1u << SIGTSTP));
                p->state = PROC_READY;
            }
        }
        if (!force && !kctx.need_sched)
            return;
        for (i = 1; i <= MAX_PROCS; i++)
        {
            uint8_t next_pid = (uint8_t)((prev_pid + (uint8_t)i) & (MAX_PROCS - 1));
            struct proc *next = &kctx.procs[next_pid];
            if (next->state != PROC_READY)
                continue;
            if (cur->state == PROC_RUNNING)
                cur->state = PROC_READY;
            next->state = PROC_RUNNING;
            kctx.current_pid = next_pid;
            kctx.need_sched = 0;
            isa_ctx_switch(&cur->sp4, proc_stack_base(prev_pid),
                           proc_stack_base(next_pid) + ((uintptr_t)next->sp4 << 2));
            return;
        }
        kctx.need_sched = 0;
        if (cur->state != PROC_ZOMBIE)
            return;
    }
}
