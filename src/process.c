#include "rv32nix.h"
#include "isa.h"
#include "process.h"

typedef char stack_align_ok[((SHELL_STACK_SIZE % ISA_STACK_ALIGN == 0) &&
                                                                        (PROC_STACK_SIZE % ISA_STACK_ALIGN == 0)) ? 1 : -1];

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
    int i;
    int j;
    for (i = 0; i < MAX_PROCS; i++)
    {
        kctx.procs[i].sp4 = (uint8_t)(proc_stack_size(i) >> 2);
        kctx.procs[i].cwd = (uint8_t)root_cwd;
        kctx.procs[i].pending = 0;
        kctx.procs[i].blocked = 0;
        kctx.procs[i].state = PROC_UNUSED;
        kctx.procs[i].redirect = 0;
        kctx.procs[i].status = 0;
        kctx.procs[i].parent = 0xFF;
        for (j = 0; j < PROC_MAX_FDS; j++)
            rv32fs_open_clear(&kctx.open_state[i][j][0]);
    }
    kctx.procs[0].state = PROC_RUNNING;
    kctx.procs[0].parent = 0xFF;
    kctx.current_pid = 0;
    kctx.sched_last_cycle = hal_ticks();
    kctx.sched_quantum = kctx.hal->timer_enable ? 0 : kctx.hal->quantum_ticks;
    kctx.proc_switch_count = 0;
    kctx.need_sched = 0;
}

struct proc *proc_current(void)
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
    if (len < 0 || a < lo || a > hi)
        return 0;
    return (uintptr_t)len <= hi - a;
}

int proc_spawn(void (*entry)(void))
{
    int i;
    for (i = 1; i < MAX_PROCS; i++)
    {
        if (kctx.procs[i].state == PROC_UNUSED)
        {
            uint32_t *top = &uctx.bg_stack[i - 1][PROC_STACK_SIZE / 4];
            struct proc *p = &kctx.procs[i];
            uint8_t used = isa_ctx_init(top, entry);
            p->sp4 = (uint8_t)(PROC_STACK_SIZE / 4 - used);
            p->cwd = kctx.procs[kctx.current_pid].cwd;
            p->pending = 0;
            p->blocked = 0;
            p->state = PROC_READY;
            p->redirect = 0;
            p->status = 0;
            p->parent = kctx.current_pid;
            rv32fs_open_clear(&kctx.open_state[i][0][0]);
            rv32fs_open_clear(&kctx.open_state[i][1][0]);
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

__attribute__((noinline)) static void proc_set_state(struct proc *p, uint8_t state, uint8_t status)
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
            proc_set_state(cur, PROC_ZOMBIE, (uint8_t)(128 + sig));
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
                kctx.current_pid = next_pid;
                kctx.need_sched = 0;
                if (kctx.sched_quantum != 0)
                    kctx.sched_last_cycle = hal_ticks();
                kctx.proc_switch_count++;
                isa_ctx_switch(&kctx.procs[prev_pid].sp4, kctx.sched_prev_base, kctx.sched_new_sp);
                return;
            }
        }
        kctx.need_sched = 0;
        if (cur->state != PROC_ZOMBIE)
            return;
    }
}
