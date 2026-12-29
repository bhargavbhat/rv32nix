#include "rv32nix.h"
#include "isa.h"
#include "process.h"

typedef char stack_align_ok[((SHELL_STACK_SIZE % ISA_STACK_ALIGN == 0) &&
                                                                        (PROC_STACK_SIZE % ISA_STACK_ALIGN == 0)) ? 1 : -1];

static uintptr_t proc_stack_base(int pid)
{
    return (uintptr_t)&uctx.shell_stack[0] +
           (pid != 0 ? (uintptr_t)SHELL_STACK_SIZE : 0);
}

static uintptr_t proc_stack_size(int pid)
{
    return pid != 0 ? PROC_STACK_SIZE : SHELL_STACK_SIZE;
}

void proc_init(int root_cwd)
{
    int i;
    for (i = 0; i < MAX_PROCS; i++)
    {
        kctx.procs[i].sp4 = (uint8_t)(proc_stack_size(i) >> 2);
        kctx.procs[i].cwd = (uint16_t)root_cwd;
        kctx.procs[i].parent = 0xFF;
    }
    kctx.procs[0].state = PROC_RUNNING;
    kctx.current_pid = 0;
    kctx.fg_pid = 0;
    kctx.need_sched = 0;
}

__attribute__((noinline)) struct proc *proc_current(void)
{
    return &kctx.procs[kctx.current_pid];
}

uint8_t *proc_open_state(int pid, int slot)
{
    return &kctx.procs[pid].open[slot][0];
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
        p->parent = (uint8_t)kctx.current_pid;
        for (j = 0; j < PROC_MAX_FDS; j++)
            rv32fs_open_clear(&p->open[j][0]);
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
    int parent;
    p->state = state;
    p->status = status;
    if (state == PROC_ZOMBIE && kctx.fg_pid == kctx.current_pid)
        kctx.fg_pid = 0;
    parent = p->parent;
    if (parent != 0xFF &&
            (unsigned int)(kctx.procs[parent].state - PROC_READY) < 3u)
        kctx.procs[parent].pending |= (uint8_t)(1u << SIGCHLD);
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

__attribute__((noinline)) void sched0(void)
{
    sched(0);
}

void sched(int force)
{
    uint8_t prev = (uint8_t)kctx.current_pid;
    struct proc *cur = &kctx.procs[prev];
    struct proc *other = &kctx.procs[(uint8_t)(prev ^ 1u)];
    uint8_t eff = (uint8_t)((cur->pending & (uint8_t)~(cur->blocked | 0x48u)) |
                            (cur->pending & 0x48u));
    if (eff != 0)
    {
        cur->pending = (uint8_t)(cur->pending & (uint8_t)~eff);
        if ((eff & 0x1Fu) != 0)
        {
            int i = 0;
            while ((eff & (1u << i)) == 0)
                i++;
            proc_set_state(cur, PROC_ZOMBIE, (uint8_t)(128 + i));
            force = 1;
        }
        else if ((eff & 0x20u) != 0)
        {
            proc_set_state(cur, PROC_STOPPED, SIGTSTP);
            force = 1;
        }
    }
    for (;;)
    {
        int i;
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
        if (force == 0 && kctx.need_sched == 0)
            return;
        if (other->state == PROC_READY)
        {
            if (cur->state == PROC_RUNNING)
                cur->state = PROC_READY;
            other->state = PROC_RUNNING;
            kctx.current_pid = (uint8_t)(prev ^ 1u);
            kctx.need_sched = 0;
            isa_ctx_switch(&cur->sp4, proc_stack_base(prev),
                           proc_stack_base((int)(prev ^ 1u)) +
                           ((uintptr_t)other->sp4 << 2));
            return;
        }
        if (cur->state == PROC_READY)
        {
            cur->state = PROC_RUNNING;
            kctx.need_sched = 0;
            return;
        }
        kctx.need_sched = 0;
        if (cur->state != PROC_ZOMBIE &&
                cur->state != PROC_STOPPED)
            return;
    }
}
