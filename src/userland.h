#pragma once
#include <stdint.h>
#include "config.h"
#include "syscall.h"

enum
{
    SHELL_MAX_ARGS = CFG_SHELL_ARGS,
    INPUT_LEN = CFG_INPUT_LEN,
    NAME_LEN = CFG_NAME_LEN,
    PIPE_BYTES = CFG_PIPE_BYTES,
    TOOL_BYTES = CFG_TOOL_BYTES
};

enum
{
    UFD_RING = 0xFF,
    UFD_NONE = 0xFD
};

union tool_mem
{
    uint8_t buf[TOOL_BYTES];
    struct
    {
        char name[NAME_LEN];
        struct sys_stat st;
    } ls;
};

struct uctx
{
    uint32_t stacks[CFG_MAX_PROCS][CFG_STACK_BYTES / 4];
};

typedef char uctx_size_ok[(sizeof(struct uctx) == 768) ? 1 : -1];

extern struct uctx uctx;
extern union tool_mem tool;

void userland_run(void);
void session_run(void);
