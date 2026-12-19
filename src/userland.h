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
        const char *base;
        char name[NAME_LEN];
        char full[CFG_PATH_LEN];
        struct sys_stat st;
        uint8_t index;
        uint8_t long_mode;
    } ls;
    struct
    {
        int i;
        int j;
        int argc;
        int fd;
        uint16_t bytes;
        uint16_t lines;
        uint16_t words;
        uint8_t flags;
        uint8_t inword;
        char ch;
    } wc;
    struct
    {
        int fd;
        int number;
        int start;
        int stdin_mode;
        int line;
        int new_line;
        char ch;
    } cat;
    struct
    {
        const char *inpath;
        const char *outpath;
        const char *arg;
        const char *v;
        int argc;
        uint16_t count;
        uint8_t has_count;
        uint8_t i;
        char ch;
    } dd;
    struct
    {
        int in_fd;
        int out_fd;
        int rc;
        int copied;
        int limit;
        char ch;
    } copy;
    struct
    {
        const char *path;
        struct sys_stat st;
    } stat;
    struct
    {
        int index;
        int info;
    } ps;
    struct
    {
        int i;
        int start;
        int newline;
        char ch;
    } echo;
    struct
    {
        int fd;
        int start;
        int count;
        uint16_t limit;
        char mode;
        char ch;
    } head;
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
    uint8_t in_ring;
    uint8_t out_ring;
    uint8_t ring_pos[2];
    uint8_t ring_len[2];
    uint8_t cmd_argc;
    uint8_t cmd_stage;
    uint8_t cmd_delim;
    union tool_mem tool;
    uint8_t pipe_ring[2][PIPE_BYTES];
};

typedef char uctx_size_ok[(sizeof(struct uctx) == 320) ? 1 : -1];

extern struct uctx uctx;

void userland_run(void);
