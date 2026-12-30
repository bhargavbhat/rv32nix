#include "rv32nix.h"
#include "isa.h"
#include "process.h"

typedef char stack_align_ok[((SHELL_STACK_SIZE % ISA_STACK_ALIGN == 0) &&
                                                                        (PROC_STACK_SIZE % ISA_STACK_ALIGN == 0)) ? 1 : -1];

static uintptr_t proc_stack_base(int pid)
{
    if (pid == 0)
        return (uintptr_t)&uctx.shell_stack[0];
    return (uintptr_t)&uctx.shell_stack[0] + SHELL_STACK_SIZE +
           (uintptr_t)(pid - 1) * PROC_STACK_SIZE;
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
    int idx = pid == 0 ? slot : PROC_MAX_FDS + (pid - 1) * BG_MAX_FDS + slot;
    return &kctx.open_state[idx][0];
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
        p->mepc = (uint32_t)(uintptr_t)entry;
        {
            uint8_t *open = proc_open_state(i, 0);
            for (j = 0; j < proc_fd_count(i); j++)
            {
                rv32fs_open_clear(open);
                open += RV32FS_OPEN_BYTES;
            }
        }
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
    if (state == PROC_ZOMBIE && kctx.fg_pid == kctx.current_pid)
        kctx.fg_pid = 0;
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

static __attribute__((noinline)) void proc_resume(struct proc *p)
{
    if (p->state == PROC_STOPPED &&
            (p->pending & (uint8_t)(1u << SIGCONT)) != 0)
    {
        p->pending &= (uint8_t)~((1u << SIGCONT) | (1u << SIGTSTP));
        p->state = PROC_READY;
    }
}

static void sched_deliver(struct proc *cur, int *force)
{
    uint8_t eff = (uint8_t)(cur->pending &
                            (uint8_t)(~cur->blocked | 0x48u));
    if (eff != 0)
    {
        cur->pending = (uint8_t)(cur->pending & (uint8_t)~eff);
        if ((eff & 0x1Fu) != 0)
        {
            int i = 0;
            while ((eff & (1u << i)) == 0)
                i++;
            proc_set_state(cur, PROC_ZOMBIE, (uint8_t)(128 + i));
            *force = 1;
        }
        else if ((eff & 0x20u) != 0)
        {
            proc_set_state(cur, PROC_STOPPED, SIGTSTP);
            *force = 1;
        }
    }
}

static int sched_pick(int prev)
{
    int step;
    for (step = 1; step < MAX_PROCS; step++)
    {
        int cand = (prev + step) & (MAX_PROCS - 1);
        if (kctx.procs[cand].state == PROC_READY)
            return cand;
    }
    return -1;
}

static void sched_promote(void)
{
    int i;
    for (i = 0; i < MAX_PROCS; i++)
        proc_resume(&kctx.procs[i]);
}

void sched(int force)
{
    struct proc *cur = proc_current();
    sched_deliver(cur, &force);
    sched_promote();
    if (force == 0 && kctx.need_sched == 0)
        return;
    if (sched_pick((int)kctx.current_pid) < 0)
    {
        kctx.need_sched = 0;
        if (cur->state != PROC_ZOMBIE && cur->state != PROC_STOPPED)
            return;
        while (sched_pick((int)kctx.current_pid) < 0)
            sched_promote();
    }
    kctx.need_sched = 1;
    isa_raise_soft_irq();
}

static void trap_frame_copy(struct trap_frame *dst,
                            const struct trap_frame *src)
{
    uint32_t *dw = (uint32_t *)dst;
    const uint32_t *sw = (const uint32_t *)src;
    int i;
    for (i = 0; i < 10; i++)
        dw[i] = sw[i];
}

int sched_trap_preempt(struct trap_frame *frame)
{
    uint8_t prev = (uint8_t)kctx.current_pid;
    struct proc *cur = &kctx.procs[prev];
    struct proc *nx;
    uintptr_t base;
    uintptr_t nbase;
    struct trap_frame *dest;
    struct trap_frame *nf;
    int force = 0;
    int next;
    sched_deliver(cur, &force);
    sched_promote();
    next = sched_pick((int)prev);
    if (next < 0)
    {
        kctx.need_sched = 0;
        return 0;
    }
    if (cur->state != PROC_ZOMBIE)
    {
        base = proc_stack_base((int)prev);
        dest = (struct trap_frame *)(isa_read_mscratch() -
                                     sizeof(struct trap_frame));
        trap_frame_copy(dest, frame);
        cur->sp4 = (uint8_t)(((uintptr_t)dest - base) >> 2);
        cur->mepc = (uint32_t)isa_trap_epc();
        if (cur->state == PROC_RUNNING)
            cur->state = PROC_READY;
    }
    nx = &kctx.procs[next];
    nbase = proc_stack_base(next);
    nf = (struct trap_frame *)(nbase + ((uintptr_t)nx->sp4 << 2));
    trap_frame_copy(frame, nf);
    isa_trap_set_epc((uintptr_t)nx->mepc);
    isa_write_mscratch(nbase + ((uintptr_t)nx->sp4 << 2) +
                       sizeof(struct trap_frame));
    nx->state = PROC_RUNNING;
    kctx.current_pid = (uint8_t)next;
    kctx.need_sched = 0;
    return 1;
}
