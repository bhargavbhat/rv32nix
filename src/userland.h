#pragma once
#include <stdint.h>
#include "config.h"
#include "syscall.h"

enum
{
    SHELL_MAX_ARGS = CFG_SHELL_ARGS,
    INPUT_LEN = CFG_INPUT_LEN,
    NAME_LEN = CFG_NAME_LEN,
    SHELL_STACK_SIZE = CFG_SHELL_STACK_SIZE,
    PROC_STACK_SIZE = CFG_PROC_STACK_SIZE,
    BG_STACK_COUNT = CFG_BG_STACK_COUNT,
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
    uint32_t shell_stack[SHELL_STACK_SIZE / 4];
    uint32_t bg_stack[BG_STACK_COUNT][PROC_STACK_SIZE / 4];
    char input_buffer[INPUT_LEN];
    uint8_t arg_off[SHELL_MAX_ARGS];
    char num_buf[4];
    uint8_t input_len;
    uint8_t esc;
    uint8_t in_fd;
    uint8_t out_fd;
    uint8_t ring_pos[2];
    uint8_t ring_len[2];
    uint8_t cmd_argc;
    uint8_t cmd_stage;
    uint8_t cmd_delim;
    union tool_mem tool;
    uint8_t pipe_ring[2][PIPE_BYTES];
};

typedef char uctx_size_ok[(sizeof(struct uctx) == 356) ? 1 : -1];

extern struct uctx uctx;

void userland_run(void);
