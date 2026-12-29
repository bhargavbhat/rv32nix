rv32nix is a v6 UNIX-like OS for RISC-V 32-bit MMU-less microcontrollers which:

- targets RISC-V 32-bit cores with RV32E, compressed instructions and Zicsr
- is currently tested with QEMU (qemu-system-riscv32) using the GCC toolchain
- aims to run on real hardware such as the WCH CH32V003

Project goals are:
- a minimal kernel with busybox-style userland, separated cleanly by a syscall layer
- a small persistent V6-inspired flash record-log filesystem
- portability to other similar ISAs like ARM and MIPS

Current State:
- commands supported: echo, cd, pwd, ls, cat, cp, rm, mv/rename, mkdir,
  rmdir, mount, umount, ps and kill; removed commands are no longer linked
- shell supports '<', '>' redirection and sequential '|' pipelines using
  alternating 16 B rings; '>>' and ';' are literal words, not operators;
  diagnostics use raw console stdout
- current sizing: QEMU text 12100 B, CH32 text 12280 B (both <=12288 B
  12 KiB flash gate enforced by linker script assertions and make check-size;
  CH32 has 1 KiB internal + 1 KiB SD storage reserved below its 14 KiB
  linker flash region); linked SRAM 640 B (408 B U region including 264 B
  shell stack, 96 B .bss including 92 B kctx, 136 B interrupt stack; static
  stack estimate main 200/264 B, trap 92/136 B; QEMU GDB-only runtime probe
  high-water shell 180/264 B, istack 84/136 B, no firmware instrumentation)
- persistent flash record filesystem: 64 B records (8 B header + 56 B
  payload), 1 KiB internal media shared by /home and /etc, separate /sd0
  media (QEMU 4 KiB, CH32 1 KiB), 1024 B max files, 7-char names, 28-char
  paths, persistent directories with mkdir/rmdir/rename, mount/umount,
  synthetic read-only / and /dev; no GC/compaction yet
- filesystem hardens media descriptors (rv32fs_geom_chk in rv32fs_init),
  record headers/blank state, SUPER "VFS1", inode metadata and dirent
  metadata; kctx tracks fg_pid and console Ctrl+C/Ctrl+Z map to
  SIGINT/SIGTSTP for the foreground pid; two process slots retained because
  four slots would need 728 B linked SRAM (>640 B budget and region caps)
- console exposed as /dev/ttyS0 with stdin/stdout/stderr aliases; /dev
  also exposes 16 GPIO pins as /dev/gpio0..gpio15
- GPIO pins for CH32V003 are mapped, but not yet tested on the real board

The docs/ directory contains detailed documentation for each submodule and instructions for building and testing with QEMU.

This project uses GenAI tools liberally, including for generating C code and linker scripts.
