#include "rv32nix.h"
#include "process.h"

extern void ctx_switch(uint8_t *old_sp4, uintptr_t stack_base, uintptr_t new_sp);
extern void proc_trampoline(void);

static uintptr_t proc_stack_base(int pid)
{
    return pid == 0 ? (uintptr_t)&uctx.shell_stack[0]
           : (uintptr_t)&uctx.bg_stack[pid - 1][0];
}
static uintptr_t proc_stack_size(int pid)
{
    return pid == 0 ? SHELL_STACK_SIZE : PROC_STACK_SIZE;
}

void proc_init(int root_cwd)
{
    int i, j;
    for (i = 0; i < MAX_PROCS; i++)
    {
        kctx.procs[i].sp4 = (uint8_t)(proc_stack_size(i) >> 2);
        kctx.procs[i].cwd = (uint8_t)root_cwd;
        kctx.procs[i].pending = 0;
        kctx.procs[i].blocked = 0;
        kctx.procs[i].state = PROC_UNUSED;
        kctx.procs[i].min_sp4 = (uint8_t)(proc_stack_size(i) >> 2);
        kctx.procs[i].status = 0;
        kctx.procs[i].parent = 0xFF;
        for (j = 0; j < PROC_MAX_FDS; j++)
            kctx.fd_table[i][j].id = -1;
    }
    kctx.procs[0].state = PROC_RUNNING;
    kctx.procs[0].parent = 0xFF;
    kctx.current_pid = 0;
    kctx.sched_last_cycle = hal_ticks();
    kctx.sched_quantum = kctx.hal->timer_enable ? 0 : kctx.hal->quantum_ticks;
    kctx.proc_switch_count = 0;
    kctx.need_sched = 0;
}

static __attribute__((always_inline)) inline void sample_sp(void)
{
    uint32_t sp;
    uintptr_t base = proc_stack_base(kctx.current_pid);
    uint8_t off4;
    __asm__ volatile("mv %0, sp" : "=r"(sp));
    if ((uintptr_t)sp < base || (uintptr_t)sp > base + proc_stack_size(kctx.current_pid))
        panic("stack fault");
    off4 = (uint8_t)(((uintptr_t)sp - base) >> 2);
    if (off4 < kctx.procs[kctx.current_pid].min_sp4)
        kctx.procs[kctx.current_pid].min_sp4 = off4;
}

struct proc *proc_current(void)
{
    return &kctx.procs[kctx.current_pid];
}

int proc_current_pid(void)
{
    return kctx.current_pid;
}

struct proc_fd *proc_fd_table(int pid)
{
    if (pid < 0 || pid >= MAX_PROCS)
        return 0;
    return &kctx.fd_table[pid][0];
}

int proc_stack_ok(const void *p, int len)
{
    uintptr_t lo = proc_stack_base(kctx.current_pid);
    uintptr_t hi = lo + proc_stack_size(kctx.current_pid);
    uintptr_t a = (uintptr_t)p;
    if (len < 0 || a < lo || a > hi)
        return 0;
    return (uintptr_t)len <= hi - a;
}

int proc_spawn(void (*entry)(void))
{
    int i, j;
    for (i = 1; i < MAX_PROCS; i++)
    {
        if (kctx.procs[i].state == PROC_UNUSED)
        {
            uint32_t *top = &uctx.bg_stack[i - 1][PROC_STACK_SIZE / 4];
            uint32_t *frame = top - 3;
            struct proc *p = &kctx.procs[i];
            frame[0] = (uint32_t)(uintptr_t)proc_trampoline;
            frame[1] = (uint32_t)(uintptr_t)entry;
            frame[2] = 0;
            p->sp4 = (uint8_t)(PROC_STACK_SIZE / 4 - 3);
            p->cwd = kctx.procs[kctx.current_pid].cwd;
            p->pending = 0;
            p->blocked = 0;
            p->state = PROC_READY;
            p->min_sp4 = (uint8_t)(PROC_STACK_SIZE / 4);
            p->status = 0;
            p->parent = kctx.current_pid;
            for (j = 0; j < PROC_MAX_FDS; j++)
                kctx.fd_table[i][j].id = -1;
            return i;
        }
    }
    return -ENOSPC;
}

int proc_kill(int pid, int sig)
{
    if (sig < 0 || sig >= 8 || pid < 0 || pid >= MAX_PROCS ||
            kctx.procs[pid].state == PROC_UNUSED || kctx.procs[pid].state == PROC_ZOMBIE)
        return -ESRCH;
    kctx.procs[pid].pending |= (uint8_t)(1u << sig);
    return 0;
}

void proc_exit(int status)
{
    struct proc *p = &kctx.procs[kctx.current_pid];
    sample_sp();
    p->status = (uint8_t)status;
    p->state = PROC_ZOMBIE;
    if (p->parent != 0xFF && kctx.procs[p->parent].state != PROC_UNUSED &&
            kctx.procs[p->parent].state != PROC_ZOMBIE)
        kctx.procs[p->parent].pending |= (uint8_t)(1u << SIGCHLD);
    for (;;)
        sched(1);
}

int proc_wait(int pid)
{
    if (pid < 0 || pid >= MAX_PROCS || kctx.procs[pid].parent != kctx.current_pid)
        return -EINVAL;
    for (;;)
    {
        if (kctx.procs[pid].state == PROC_ZOMBIE)
        {
            int status = kctx.procs[pid].status;
            kctx.procs[pid].state = PROC_UNUSED;
            kctx.procs[pid].pending = 0;
            return status;
        }
        if (kctx.procs[pid].state == PROC_UNUSED)
            return -ESRCH;
        sched(1);
    }
}

void sched(int force)
{
    uint8_t prev_pid = kctx.current_pid;
    struct proc *cur = &kctx.procs[prev_pid];
    uint8_t pend, eff;
    int i;
    sample_sp();
    pend = cur->pending;
    eff = (uint8_t)(pend & ~cur->blocked);
    eff |= (uint8_t)(pend & ((1u << SIGKILL) | (1u << SIGCONT)));
    if (eff != 0)
    {
        static const uint8_t term_mask = (uint8_t)((1u << SIGHUP) | (1u << SIGINT) |
                                         (1u << SIGQUIT) | (1u << SIGKILL) |
                                         (1u << SIGTERM));
        cur->pending = (uint8_t)(pend & ~eff);
        if ((eff & term_mask) != 0)
        {
            int sig = 0;
            while (sig < 8 && (eff & (1u << sig)) == 0)
                sig++;
            cur->status = (uint8_t)(128 + sig);
            cur->state = PROC_ZOMBIE;
            if (cur->parent != 0xFF && kctx.procs[cur->parent].state != PROC_UNUSED &&
                    kctx.procs[cur->parent].state != PROC_ZOMBIE)
                kctx.procs[cur->parent].pending |= (uint8_t)(1u << SIGCHLD);
            sample_sp();
            for (;;)
                sched(1);
        }
        if ((eff & (1u << SIGTSTP)) != 0)
        {
            cur->state = PROC_STOPPED;
            cur->status = SIGTSTP;
            if (cur->parent != 0xFF && kctx.procs[cur->parent].state != PROC_UNUSED &&
                    kctx.procs[cur->parent].state != PROC_ZOMBIE)
                kctx.procs[cur->parent].pending |= (uint8_t)(1u << SIGCHLD);
            force = 1;
        }
    }
    if (!force && !kctx.need_sched)
    {
        int other_ready = 0;
        for (i = 0; i < MAX_PROCS; i++)
        {
            if (kctx.procs[i].state == PROC_STOPPED &&
                    (kctx.procs[i].pending & (1u << SIGCONT)) != 0)
            {
                kctx.procs[i].pending &= (uint8_t)~((1u << SIGCONT) | (1u << SIGTSTP));
                kctx.procs[i].state = PROC_READY;
            }
            if (i != kctx.current_pid && kctx.procs[i].state == PROC_READY)
                other_ready = 1;
        }
        if (!other_ready)
            return;
        if (kctx.sched_quantum != 0 &&
                (uint32_t)(hal_ticks() - kctx.sched_last_cycle) < kctx.sched_quantum)
            return;
    }
    for (i = 1; i <= MAX_PROCS; i++)
    {
        uint8_t next_pid = (uint8_t)((prev_pid + i) & (MAX_PROCS - 1));
        struct proc *next = &kctx.procs[next_pid];
        if (next->state == PROC_STOPPED &&
                (next->pending & (1u << SIGCONT)) != 0)
        {
            next->pending &= (uint8_t)~((1u << SIGCONT) | (1u << SIGTSTP));
            next->state = PROC_READY;
        }
        if (next->state == PROC_READY)
        {
            if ((uintptr_t)kctx.procs[prev_pid].sp4 > proc_stack_size(prev_pid) >> 2 ||
                    (uintptr_t)next->sp4 > proc_stack_size(next_pid) >> 2)
                panic("bad sp");
            kctx.sched_prev_base = proc_stack_base(prev_pid);
            kctx.sched_new_sp = proc_stack_base(next_pid) + ((uintptr_t)next->sp4 << 2);
            if (kctx.procs[prev_pid].state == PROC_RUNNING)
                kctx.procs[prev_pid].state = PROC_READY;
            next->state = PROC_RUNNING;
            sample_sp();
            kctx.current_pid = next_pid;
            kctx.need_sched = 0;
            if (kctx.sched_quantum != 0)
                kctx.sched_last_cycle = hal_ticks();
            kctx.proc_switch_count++;
            ctx_switch(&kctx.procs[prev_pid].sp4, kctx.sched_prev_base, kctx.sched_new_sp);
            return;
        }
    }
    kctx.need_sched = 0;
}
