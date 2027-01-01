#include "rv32nix.h"
#include "isa.h"
#include "process.h"

struct proc *volatile utask;

static uintptr_t proc_stack_base(int pid)
{
    return (uintptr_t)&uctx.stacks[pid][0];
}

static void proc_clear_slot(struct proc *p, int root_cwd)
{
    int j;
    uint8_t *open = &p->open_state[0][0];
    p->mepc = 0;
    p->cwd = (uint8_t)root_cwd;
    p->sp4 = (uint8_t)(PROC_STACK_BYTES / 4);
    p->pending = 0;
    p->state = PROC_UNUSED;
    p->status = 0;
    p->parent = 0;
    for (j = 0; j < CFG_MAX_FDS; j++)
    {
        rv32fs_open_clear(open);
        open += RV32FS_OPEN_BYTES;
    }
    p->input_buffer[0] = '\0';
    p->input_len = 0;
    p->in_fd = SYS_FD_STDIN;
    p->out_fd = SYS_FD_STDOUT;
    p->ring_pos = 0;
    p->ring_len = 0;
    p->cmd_argc = 0;
    p->cmd_stage = 0;
    p->cmd_delim = 0;
}

void proc_init(int root_cwd)
{
    int i;
    for (i = 0; i < MAX_PROCS; i++)
        proc_clear_slot(&kctx.procs[i], root_cwd);
    kctx.procs[0].state = PROC_RUNNING;
    kctx.current_pid = 0;
    kctx.fg_pid = 0;
    kctx.need_sched = 0;
    utask = &kctx.procs[0];
}

__attribute__((noinline)) struct proc *proc_current(void)
{
    utask = &kctx.procs[kctx.current_pid];
    return utask;
}

uint8_t *proc_open_state(int pid, int slot)
{
    return &kctx.procs[pid].open_state[slot][0];
}

int proc_stack_ok(const void *p, int len)
{
    uintptr_t lo = proc_stack_base(kctx.current_pid);
    uintptr_t hi = lo + PROC_STACK_BYTES;
    uintptr_t a = (uintptr_t)p;
    return len >= 0 && a >= lo && a <= hi &&
           (uintptr_t)len <= hi - a;
}

int proc_spawn(void (*entry)(void))
{
    int i;
    struct proc *cur = proc_current();
    for (i = 0; i < MAX_PROCS; i++)
    {
        struct proc *p = &kctx.procs[i];
        if (p->state != PROC_UNUSED)
            continue;
        proc_clear_slot(p, (int)cur->cwd);
        p->sp4 = (uint8_t)(PROC_STACK_BYTES / 4 -
                           isa_ctx_init(&uctx.stacks[i][PROC_STACK_BYTES / 4],
                                        entry));
        ((uint32_t *)&uctx.stacks[i][PROC_STACK_BYTES / 4 - 12])[0] =
            (uint32_t)(uintptr_t)proc_exit;
        p->mepc = (uint32_t)(uintptr_t)entry;
        p->state = PROC_READY;
        p->parent = kctx.current_pid;
        return i;
    }
    return -ENOSPC;
}

int proc_kill(int pid, int sig)
{
    if (sig < 0 || sig > 4 || pid < 0 || pid >= MAX_PROCS ||
            kctx.procs[pid].state == PROC_UNUSED ||
            kctx.procs[pid].state == PROC_ZOMBIE)
        return -ESRCH;
    kctx.procs[pid].pending |= (uint8_t)(1u << sig);
    return 0;
}

static __attribute__((noinline, noipa)) void proc_set_state(struct proc *p, uint8_t state,
        uint8_t status)
{
    int i;
    p->state = state;
    p->status = status;
    if (state == PROC_ZOMBIE)
    {
        int pid = (int)kctx.current_pid;
        int j;
        uint8_t *open = &p->open_state[0][0];
        if (p == &kctx.procs[0])
            panic();
        for (j = 0; j < CFG_MAX_FDS; j++)
        {
            rv32fs_open_clear(open);
            open += RV32FS_OPEN_BYTES;
        }
        if (kctx.fg_pid == pid)
            kctx.fg_pid = 0;
        for (i = 0; i < MAX_PROCS; i++)
        {
            if (kctx.procs[i].parent == pid && i != pid)
                kctx.procs[i].parent = 0;
        }
        proc_wakeup(1);
        proc_wakeup(3);
        proc_wakeup(4);
    }
}

void proc_exit(int status)
{
    proc_set_state(proc_current(), PROC_ZOMBIE, (uint8_t)status);
    for (;;)
        sched(1);
}

int proc_wait(int pid)
{
    if (pid < 0 || pid >= MAX_PROCS ||
            kctx.procs[pid].parent != kctx.current_pid ||
            pid == 0)
        return -EINVAL;
    for (;;)
    {
        struct proc *p = &kctx.procs[pid];
        kctx.preempt_count++;
        if (p->state == PROC_ZOMBIE)
        {
            int status = p->status;
            kctx.preempt_count--;
            proc_clear_slot(p, (int)p->cwd);
            return status;
        }
        if (p->state == PROC_UNUSED)
        {
            kctx.preempt_count--;
            return -ESRCH;
        }
        proc_sleep_locked(1);
    }
}

void proc_sleep_locked(int chan)
{
    struct proc *cur = proc_current();
    cur->state = PROC_SLEEP;
    cur->status = (uint8_t)chan;
    for (;;)
    {
        kctx.preempt_count--;
        sched(1);
        if (cur->state != PROC_SLEEP)
            break;
        kctx.preempt_count++;
        if (cur->state != PROC_SLEEP)
        {
            kctx.preempt_count--;
            break;
        }
    }
    if (cur->state == PROC_READY)
        cur->state = PROC_RUNNING;
}

void proc_wakeup(int chan)
{
    int i;
    for (i = 0; i < MAX_PROCS; i++)
    {
        struct proc *p = &kctx.procs[i];
        if (p->state == PROC_SLEEP && p->status == (uint8_t)chan)
            p->state = PROC_READY;
    }
}

static void sched_deliver(struct proc *cur, int *force)
{
    uint8_t eff = (uint8_t)(cur->pending & 0x1Fu);
    cur->pending = 0;
    if (eff != 0)
    {
        int i = 0;
        while ((eff & (1u << i)) == 0)
            i++;
        proc_set_state(cur, PROC_ZOMBIE, (uint8_t)(128 + i));
        *force = 1;
    }
}

static int sched_pick(int prev)
{
    int step;
    for (step = 1; step < MAX_PROCS; step++)
    {
        int cand = prev + step;
        if (cand >= MAX_PROCS)
            cand -= MAX_PROCS;
        if (kctx.procs[cand].state == PROC_READY)
            return cand;
    }
    return -1;
}

void sched(int force)
{
    struct proc *cur = proc_current();
    sched_deliver(cur, &force);
    if (force == 0 && kctx.need_sched == 0)
        return;
    if (sched_pick((int)kctx.current_pid) < 0)
    {
        kctx.need_sched = 0;
        return;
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
    for (i = 0; i < 12; i++)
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
        if ((uintptr_t)dest < base ||
                (uintptr_t)dest + sizeof(struct trap_frame) >
                base + PROC_STACK_BYTES)
            return 0;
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
    utask = nx;
    kctx.need_sched = 0;
    return 1;
}
