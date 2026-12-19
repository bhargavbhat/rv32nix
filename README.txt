rv32nix is a v6 UNIX-like OS for RISC-V 32-bit MMU-less microcontrollers which:

- targets RISC-V 32-bit cores with RV32E and Zicsr capabilities
- is currently tested with QEMU (qemu-system-riscv32) using the GCC toolchain
- aims to run on real hardware such as the WCH CH32V003

Project goals are:
- a minimal kernel with busybox-style userland, separated cleanly by a syscall layer
- a small persistent XS flash-log filesystem
- portability to other similar ISAs like ARM and MIPS

Current State:
- applets supported: ls, pwd, cd, echo, cat, cp, wc, head, tail, stat,
  ps, kill, rm, mv/rename, touch, clear, od/hexdump, dd, grep and exit
- generic '<', '>', '>>' redirection, sequential '|' pipelines and ';'
  command sequencing are supported; diagnostics use a small shared table;
  background jobs/fork/exec are deferred
- current sizing: QEMU flash 13952 B / CH32 flash 14060 B (1 KiB storage
  reserve), static SRAM 416 B, linked RAM 512 B (112 B shell + 64 B bg +
  96 B istack); 2 process slots, fds 2..5, 32 B alternating pipeline rings
- persistent XS flash-log filesystem (flat root + synthetic /dev, 50 B
  inline files, 7-char names, flat rm and mv/rename); directories,
  chunked 511 B files and GC are deferred
- console exposed as /dev/ttyS0 with stdin/stdout/stderr aliases
- GPIO pins for CH32V003 are mapped, but not yet tested on the real board

The docs/ directory contains detailed documentation for each submodule and instructions for building and testing with QEMU.

This project uses GenAI tools liberally, including for generating C code and linker scripts.
