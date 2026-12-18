rv32nix is a v6 UNIX-like OS for RISC-V 32-bit MMU-less microcontrollers which:

- targets RISC-V 32-bit cores with RV32E and Zicsr capabilities
- is currently tested with QEMU (qemu-system-riscv32) using the GCC toolchain
- aims to run on real hardware such as the WCH CH32V003

Project goals are:
- a minimal kernel with busybox-style userland, separated cleanly by a syscall layer
- a small in-memory filesystem
- portability to other similar ISAs like ARM and MIPS

Current State:
- applets supported: ls, pwd, cd, echo and cat
- basic redirection with '<' and '>' is supported; pipes are not supported
- GPIO pins for CH32V003 are mapped, but not yet tested on the real board

The docs/ directory contains detailed documentation for each submodule and instructions for building and testing with QEMU.

This project uses GenAI tools liberally, including for generating C code and linker scripts.
