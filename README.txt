rv32nix is a v6 UNIX-like OS for RISC-V 32-bit MMU-less microcontrollers which:

- targets RISC-V 32-bit cores with RV32E, compressed instructions and Zicsr
- is currently tested with QEMU (qemu-system-riscv32) using the GCC toolchain
- aims to run on real hardware such as the WCH CH32V003

Project goals are:
- a minimal kernel with busybox-style userland, separated cleanly by a syscall layer
- a small persistent V6-inspired flash record-log filesystem
- portability to other similar ISAs like ARM and MIPS

Current State:
- 22 applet names supported: echo, cd, pwd, ls, cat, cp, rm, mv, mkdir,
  rmdir, mount, umount, ps, kill, sleep, date, uptime, true, false, test,
  jobs, fg (rename alias removed; mv retains rename); /etc is an alias of
  /home; /etc/rc runs once at boot and /etc/profile per login (getty stub
  session_run, no banner/login);
  removed commands are no longer linked; ls always prints detailed entries
  (`dir name/` or `size name`); echo -x, cat -n and ls -l were removed;
  diagnostics/usage print one raw line `Exxx` where `xxx` is the three-digit
  errno code (e.g. `E002` ENOENT, `E022` EINVAL)
- shell supports '<', '>', '>>' redirection, background jobs (`cmd &`,
  jobs/fg), kernel canonical tty input (echo/erase/Ctrl+U/Ctrl+D in
  con_read), and pipelines over a single circular 16 B ring: 2-stage
  pipelines run concurrently with blocking full/empty semantics when a
  slot is free, 3+ stages run sequentially; ';' and '>>>' remain literal words; at most
  3 words per stage (command + 2 args) and 23 stored input chars; line editing
  keeps printable echo, backspace and CR/LF only (ESC and other control bytes
  are ignored)
- current sizing: QEMU text 12270 B, CH32 text 12278 B (both <=12288 B
  12 KiB flash gate enforced by linker script assertions, make check-size, and
  the build-time geometry gate make check-geom;
  CH32 has 1 KiB internal + 1 KiB SD storage reserved below its 14 KiB
  linker flash region); linked SRAM 1136 B (768 B U region of 3 uniform
  256 B stacks, 264 B .bss holding 220 B kctx plus tool/ring, 104 B
  interrupt stack; K region 368/384 B used; static stack estimate
  main (boot/init path) 132/256 B, trap 96/104 B; QEMU GDB-only runtime
  probe high-water shell 232/256 B, istack 80/104 B, no instrumentation)
- Makefile OBJS order (uhelp, userland, kernel, ubox, process, hal,
  board_hal, rv32fs) is layout-tuned for the single LTO text block so
  -mrelax compresses more calls/jumps; preserve it when re-measuring
- pow2 alignment invariants retained (64 B records, 8 B dirents, mount
  shift 6; static assertions cover record/dirent pow2 sizes; task is 60 B)
- HAL is bound at link time through const hal_ops and hal_core wrappers; no
  runtime kctx.hal pointer (hal_state starts at kctx offset 0)
- shell append redirection '>>' uses SYS_O_CREATE|SYS_O_APPEND and
  preserves existing contents; '>>>' and ';' remain literal words
- persistent flash record filesystem: 64 B records (8 B header + 56 B
  payload), 1 KiB internal media shared by /home and /etc, separate /sd0
  media (QEMU 4 KiB, CH32 1 KiB), 1024 B max files, 7-char names, 28-char
  paths, persistent directories with mkdir/rmdir/mv (rename), mount/umount,
  synthetic read-only / and /dev; no GC/compaction yet
- filesystem hardens media descriptors (build-time ELF geometry gate plus
  minimal boot assert in rv32fs_init),
  record headers/blank state, SUPER "VFS1", inode metadata and dirent
  metadata; kctx tracks fg_pid and console Ctrl+C maps to SIGINT for
  the foreground pid (Ctrl+Z is ignored under signals-lite); three
  uniform preemptive process slots (timer-tick trap switching,
  voluntary MSIP switches for blocking paths) with pid 0 as init
  spawning/respawning the shell; a fourth slot would exceed the
  1152 B SRAM gate
- shell prompt is "#" with no cwd or banner
- console exposed as /dev/ttyS0 with stdin/stdout/stderr aliases; /dev
  also exposes 16 GPIO pins as /dev/gpio0..gpio15
- GPIO pins for CH32V003 are mapped, but not yet tested on the real board

The docs/ directory contains detailed documentation for each submodule (see docs/errors.txt for every Exxx code and its producers) and instructions for building and testing with QEMU.

This project uses GenAI tools liberally, including for generating C code and linker scripts.
