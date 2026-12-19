#pragma once
#include <stdint.h>

enum
{
    SHELL_MAX_ARGS = 6,
    INPUT_LEN = 26,
    NAME_LEN = 8,
    SHELL_STACK_SIZE = 128,
    PROC_STACK_SIZE = 64,
    BG_STACK_COUNT = 3
};

struct uctx
{
    uint32_t shell_stack[SHELL_STACK_SIZE / 4];
    uint32_t bg_stack[BG_STACK_COUNT][PROC_STACK_SIZE / 4];
    char input_buffer[INPUT_LEN];
    uint8_t input_len;
    uint8_t esc;
    uint8_t pl_idx;
    uint8_t pl_start;
    uint16_t pl_argc;
    char *shell_argv[SHELL_MAX_ARGS];
    char scratch_name[NAME_LEN];
};

typedef char uctx_size_ok[(sizeof(struct uctx) == 384) ? 1 : -1];

extern struct uctx uctx;

void userland_run(void);
