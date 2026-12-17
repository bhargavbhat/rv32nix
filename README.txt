rv32nix is a v6-like UNIX for RISC microcontrollers

It currently targeting small parts such as the WCH CH32V003
It targets RISC-V 32bit cores with RV32E and Zicsr and as on date has been test with QEMU using gcc as the toolchain
It has a minimal kernel, a lightweigh in-SRAM filesystem, a tiny cooperative/hybrid scheduler with 2 process slots and a busybox-style userland
Currently, applets supported are: ls, pwd, cd, echo and cat
Basic redirection with '<' and '>' is supported, pipes are not supported
GPIO pins for CH32V003 are mapped, but not tested yet on the real board

doc directory contains detailed documentation for each submodule and instructions for building & testing with QEMU
