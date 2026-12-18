#!/usr/bin/env python3
import os
import re
import shutil
import socket
import subprocess
import sys
import tempfile
import time

from qemu_gdb import GdbClient, GpioProbe, find_symbol, find_symbol_info

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
ELF = os.path.join(ROOT, "build", "rv32nix.elf")
SOCK = "/tmp/rv32nixtest"
CPU = "rv32,e=true,i=false,h=false,m=false,a=false,c=false,f=false,d=false,v=false"
PROMPT = "root@rv32nix:"
CC = "riscv64-unknown-elf-gcc"


def elf_metrics(elf):
    out = subprocess.check_output(["riscv64-unknown-elf-readelf", "-S", "-W", elf], text=True)
    sizes = {}
    for line in out.splitlines():
        match = re.match(r"\s*\[\s*\d+\]\s+(\.\S+)\s+\S+\s+[0-9a-fA-F]+\s+[0-9a-fA-F]+\s+([0-9a-fA-F]+)", line)
        if match:
            sizes[match.group(1)] = int(match.group(2), 16)
    text = sizes.get(".text", 0)
    data = sizes.get(".data", 0)
    bss = sizes.get(".bss", 0) + sizes.get(".ubss", 0) + sizes.get(".proc_bss", 0)
    nm = subprocess.check_output(["riscv64-unknown-elf-nm", "-n", elf], text=True)
    syms = {}
    for line in nm.splitlines():
        parts = line.split()
        if len(parts) >= 3 and parts[0].strip("0123456789abcdefABCDEF") == "":
            try:
                syms[parts[2]] = int(parts[0], 16)
            except ValueError:
                pass
    kernel_used = syms.get("_kernel_end", 0) - syms.get("_kernel_start", 0)
    proc_used = syms.get("_proc_end", 0) - syms.get("_proc_start", 0)
    return {"flash": text + data, "text": text, "data": data, "bss": bss,
            "static_sram": data + bss, "kernel_used": kernel_used,
            "proc_used": proc_used}


def build_ch32_metrics():
    tmp = tempfile.mkdtemp(prefix="rv32nix-ch32-")
    try:
        shutil.copytree(os.path.join(ROOT, "src"), os.path.join(tmp, "src"))
        src_dir = os.path.join(tmp, "src")
        hal = os.path.join(src_dir, "hal.h")
        with open(hal) as f:
            hal_text = f.read()
        hal_text = hal_text.replace("HAL_PLATFORM_QEMU_VIRT;", "HAL_PLATFORM_CH32V003;")
        with open(hal, "w") as f:
            f.write(hal_text)
        arch = ["-march=rv32e_zicsr", "-mabi=ilp32e"]
        cflags = arch + ["-std=c99", "-pedantic", "-Os", "-ffreestanding",
                         "-fno-builtin", "-ffunction-sections", "-fdata-sections",
                         "-I" + src_dir, "-Wall", "-Wextra", "-Werror", "-flto",
                         "-msmall-data-limit=512", "-mrelax"]
        objs = []
        asm_files = ["board/start.s", "board/trap.s", "board/switch.s"]
        c_files = ["kernel.c", "userland.c", "filesystem.c", "process.c", "hal.c",
                   "board/qemu-riscv32/hal_qemu.c", "board/ch32v003/hal_ch32v003.c"]
        for index, rel in enumerate(asm_files + c_files):
            src = os.path.join(src_dir, rel)
            obj = os.path.join(tmp, f"obj{index}.o")
            flags = arch if rel.endswith(".s") else cflags
            subprocess.run([CC] + flags + ["-c", src, "-o", obj], check=True,
                           capture_output=True, text=True)
            objs.append(obj)
        libgcc = subprocess.check_output(
            [CC, "-march=rv32e", "-mabi=ilp32e", "-print-libgcc-file-name"],
            text=True).strip()
        out_elf = os.path.join(tmp, "rv32nix-ch32.elf")
        subprocess.run(
            [CC] + arch + ["-nostdlib", "-Wl,-m,elf32lriscv",
                           "-Wl,-T," + os.path.join(src_dir, "board", "ch32v003", "ch32v003.ld"),
                           "-Wl,--gc-sections", "-flto", "-o", out_elf] +
            objs + [libgcc], check=True, capture_output=True, text=True)
        return elf_metrics(out_elf)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def stack_hwm_from_min_sp4(gdb, procs_addr, pid, stack_size):
    gdb.pause()
    try:
        min_sp4 = gdb.read_bytes(procs_addr + pid * 8 + 5, 1)[0]
    finally:
        gdb.resume()
    return stack_size - min_sp4 * 4


def free_port():
    sock = socket.socket()
    sock.bind(("127.0.0.1", 0))
    port = sock.getsockname()[1]
    sock.close()
    return port

results = []


def check(name, ok, detail=""):
    results.append((name, ok))
    print(("PASS " if ok else "FAIL ") + name + ("" if ok else "  " + detail), flush=True)


class Serial:
    def __init__(self):
        self.buf = b""
        self.pos = 0

    def text(self):
        return self.buf.decode("utf-8", "replace")

    def wait_for(self, needle, timeout=20.0):
        deadline = time.time() + timeout
        while time.time() < deadline:
            idx = self.text().find(needle, self.pos)
            if idx >= 0:
                self.pos = idx + len(needle)
                return True
            try:
                chunk = self.sock.recv(4096)
            except socket.timeout:
                continue
            if not chunk:
                break
            self.buf += chunk
        return self.text().find(needle, self.pos) >= 0

    def command(self, name, cmd, *expect, prompt=PROMPT, timeout=30.0):
        mark = len(self.text())
        self.sock.sendall((cmd + "\n").encode())
        ok = True
        for needle in expect:
            if not self.wait_for(needle, timeout):
                ok = False
                break
        if ok and prompt is not None:
            ok = self.wait_for(prompt, timeout)
        check(name, ok, "log tail: " + repr(self.text()[mark:mark + 300]))
        return ok


def main():
    if os.path.exists(SOCK):
        os.unlink(SOCK)
    gdb_port = free_port()
    proc = subprocess.Popen(
        ["qemu-system-riscv32", "-machine", "virt", "-cpu", CPU,
         "-display", "none", "-bios", "none", "-kernel", ELF,
         "-chardev", f"socket,id=ser0,path={SOCK},server=on,wait=on",
         "-serial", "chardev:ser0",
         "-gdb", f"tcp:127.0.0.1:{gdb_port}"],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    ser = Serial()
    gdb = None
    try:
        for _ in range(100):
            if os.path.exists(SOCK):
                break
            time.sleep(0.05)
        ser.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        ser.sock.settimeout(0.5)
        ser.sock.connect(SOCK)
        t0 = time.time()
        ok = ser.wait_for("Kernel initialized", 90)
        ok = ser.wait_for("Filesystem mounted", 30) and ok
        ok = ser.wait_for("Ready for commands", 30) and ok
        check("boot printk messages", ok)
        ok = ser.wait_for("rv32nix v1.0 (RV32E+Zicsr)", 30)
        ok = ser.wait_for("Applets: ls pwd cd echo cat", 30) and ok
        ok = ser.wait_for(PROMPT, 30) and ok
        print(f"-- banner after {time.time() - t0:.2f}s", flush=True)
        check("boot banner and prompt", ok)

        for _ in range(100):
            try:
                gdb = GdbClient(gdb_port)
                break
            except OSError:
                time.sleep(0.05)
        if gdb is None:
            raise RuntimeError("could not connect to QEMU gdbstub")
        kctx_addr, kctx_size = find_symbol_info(ELF, "kctx")
        uctx_addr, uctx_size = find_symbol_info(ELF, "uctx")
        gpio = GpioProbe(gdb, kctx_addr + 44)
        stack_bottom = find_symbol_info(ELF, "_stack_bottom")[0]
        stack_top = find_symbol_info(ELF, "_stack_top")[0]
        proc_start = find_symbol_info(ELF, "_proc_start")[0]
        proc_end = find_symbol_info(ELF, "_proc_end")[0]
        kernel_start = find_symbol_info(ELF, "_kernel_start")[0]
        kernel_end = find_symbol_info(ELF, "_kernel_end")[0]
        istack_bottom = find_symbol_info(ELF, "_istack_bottom")[0]
        istack_top = find_symbol_info(ELF, "_istack_top")[0]
        procs_addr = kctx_addr + 80
        irq_count_addr = kctx_addr + 76
        proc_stacks_size = 64
        check("context struct sizes",
              kctx_size == 256 and uctx_size == 384,
              f"kctx={kctx_size} uctx={uctx_size}")
        check("region layout boundaries",
              uctx_addr == proc_start == stack_bottom and
              stack_top - stack_bottom == 128 and
              proc_end - proc_start == 384 and
              kctx_addr == istack_top and
              kernel_start == istack_bottom and
              kctx_addr + kctx_size == kernel_end and
              istack_top - istack_bottom == 128 and
              kernel_end - kernel_start == 384,
              f"U {proc_start:#x}..{proc_end:#x}, K {kernel_start:#x}..{kernel_end:#x}")
        gdb.pause()
        try:
            slot_states = [gdb.read_bytes(procs_addr + pid * 8 + 4, 1)[0]
                           for pid in range(4)]
        finally:
            gdb.resume()
        check("four process slots initialized",
              slot_states == [2, 0, 0, 0], f"states={slot_states}")

        def gdb_read(addr):
            gdb.pause()
            try:
                return gdb.read32(addr)
            finally:
                gdb.resume()

        def gdb_read16(addr):
            gdb.pause()
            try:
                return int.from_bytes(gdb.read_bytes(addr, 2), "little")
            finally:
                gdb.resume()

        def gdb_read8_signed(addr):
            gdb.pause()
            try:
                value = gdb.read_bytes(addr, 1)[0]
            finally:
                gdb.resume()
            return value - 256 if value >= 128 else value

        def gpio_check(name, expected):
            ok = True
            detail = []
            gdb.pause()
            try:
                for pin, reg, value in expected:
                    got = gpio.read(pin, reg)
                    if got != value:
                        ok = False
                        detail.append(f"pin{pin} reg{reg}={got} want {value}")
            finally:
                gdb.resume()
            check(name, ok, "; ".join(detail))

        ser.command("ls root", "ls", "dev/")
        ser.command("pwd root", "pwd", "\r\n/\r\n")
        ser.command("ls absolute /dev", "ls /dev", "gpio0", "gpio9", "gpio15")
        ser.command("cd dev", "cd dev", prompt="root@rv32nix:/dev/#")
        ser.command("pwd in dev", "pwd", "/dev/")
        ser.command("ls dev gpio nodes", "ls", "gpio0", "gpio9", "gpio15")

        gpio_check("qemu gpio store reset state",
                   [(2, gpio.MODE, 0), (2, gpio.OUT, 0), (2, gpio.IN, 0),
                    (13, gpio.MODE, 0), (13, gpio.OUT, 0)])
        ser.command("echo 1 > gpio2", "echo 1 > gpio2", prompt=PROMPT)
        ser.command("cat gpio2 reads 1", "cat gpio2", "1\r\n")
        gpio_check("qemu gpio2 registers after echo 1",
                   [(2, gpio.MODE, 1), (2, gpio.OUT, 1), (2, gpio.IN, 0),
                    (3, gpio.MODE, 0), (3, gpio.OUT, 0)])
        ser.command("echo 0 > gpio2", "echo 0 > gpio2", prompt=PROMPT)
        ser.command("cat gpio2 reads 0", "cat gpio2", "0\r\n")
        ser.command("cat < gpio2 reads 0", "cat < gpio2", "0\r\n")
        gpio_check("qemu gpio2 registers after echo 0",
                   [(2, gpio.MODE, 1), (2, gpio.OUT, 0)])
        ser.command("echo 1 > gpio15", "echo 1 > gpio15", prompt=PROMPT)
        ser.command("cat gpio15 reads 1", "cat gpio15", "1\r\n")
        gpio_check("qemu gpio15 registers and isolation",
                   [(15, gpio.MODE, 1), (15, gpio.OUT, 1), (2, gpio.OUT, 0)])

        ser.command("cd .. returns root", "cd ..", prompt="root@rv32nix:/#")
        ser.command("pwd root again", "pwd", "\r\n/\r\n")
        ser.command("echo 1 > /dev/gpio13", "echo 1 > /dev/gpio13", prompt=PROMPT)
        ser.command("cat /dev/gpio13 reads 1", "cat /dev/gpio13", "1\r\n")
        ser.command("cat < /dev/gpio13 reads 1", "cat < /dev/gpio13", "1\r\n")
        ser.command("echo 0 > /dev/gpio2", "echo 0 > /dev/gpio2", prompt=PROMPT)
        ser.command("cat /dev/gpio2 reads 0", "cat /dev/gpio2", "0\r\n")
        gpio_check("qemu gpio13/2 registers via absolute paths",
                   [(13, gpio.MODE, 1), (13, gpio.OUT, 1),
                    (15, gpio.OUT, 1), (2, gpio.OUT, 0)])

        gdb.pause()
        gpio.write(7, gpio.MODE, 0)
        gpio.write(7, gpio.IN, 1)
        gdb.resume()
        ser.command("qemu gpio7 external input high", "cat /dev/gpio7", "1\r\n")
        gdb.pause()
        gpio.write(7, gpio.IN, 0)
        gdb.resume()
        ser.command("qemu gpio7 external input low", "cat < /dev/gpio7", "0\r\n")
        gpio_check("qemu gpio7 input registers",
                   [(7, gpio.MODE, 0), (7, gpio.OUT, 0), (7, gpio.IN, 0)])

        ser.command("echo plain", "echo hello world", "hello world\r\n")
        ser.command("echo creates file", "echo hello > note", prompt=PROMPT)
        ser.command("cat note", "cat note", "hello\r\n")
        ser.command("cat < note", "cat < note", "hello\r\n")
        ser.command("ls root shows note", "ls", "dev/", "note")
        ser.command("echo overwrites file", "echo again > note", prompt=PROMPT)
        ser.command("cat note overwritten", "cat note", "again\r\n")

        ser.command("cd /dev absolute", "cd /dev", prompt="root@rv32nix:/dev/#")
        ser.command("cd /", "cd /", prompt="root@rv32nix:/#")
        ser.command("cd missing", "cd nosuch", "not found")
        ser.command("ls missing path", "ls /nosuch", "not found")
        ser.command("cat missing", "cat missing", "not found")
        ser.command("cat < missing", "cat < missing", "not found")
        ser.command("cat usage", "cat", "usage: cat")
        ser.command("cat < usage", "cat <", "usage: cat")
        ser.command("echo redirect usage", "echo 1 >", "usage: echo")
        ser.command("unknown command", "frobnicate", "invalid op")
        ser.command("empty line prompt", "", prompt=PROMPT)

        irq_count = gdb_read(irq_count_addr)
        check("timer IRQ flag fires", irq_count > 0,
              f"irq_count={irq_count}")

        gdb.write_bytes(procs_addr + 3, b"\x10")
        gdb.write_bytes(procs_addr + 2, b"\x10")
        gdb.resume()
        ser.command("shell runs while TERM blocked", "echo blocked", prompt=PROMPT)
        gdb.pause()
        try:
            pending = gdb.read_bytes(procs_addr + 2, 1)[0]
            state = gdb.read_bytes(procs_addr + 4, 1)[0]
        finally:
            gdb.resume()
        check("signal blocked TERM deferred",
              pending == 0x10 and state == 2,
              f"pending={pending:#x} state={state}")

        gdb.write_bytes(procs_addr + 3, b"\x00")
        gdb.resume()
        ser.sock.sendall(b"echo dying\n")
        time.sleep(0.5)
        gdb.pause()
        try:
            pending = gdb.read_bytes(procs_addr + 2, 1)[0]
            state = gdb.read_bytes(procs_addr + 4, 1)[0]
            status = gdb.read_bytes(procs_addr + 6, 1)[0]
        finally:
            gdb.resume()
        check("signal TERM kills shell process",
              pending == 0 and state == 4 and status == 128 + 4,
              f"pending={pending} state={state} status={status}")

        main_hwm = stack_hwm_from_min_sp4(gdb, procs_addr, 0, stack_top - stack_bottom)
        standby_hwm = stack_hwm_from_min_sp4(gdb, procs_addr, 1, proc_stacks_size)
        check("main stack HWM within 128 B",
              main_hwm <= stack_top - stack_bottom,
              f"main_hwm={main_hwm} size={stack_top - stack_bottom}")
        qemu = elf_metrics(ELF)
        ch32 = build_ch32_metrics()
        check("regions within 384 B on both targets",
              qemu["kernel_used"] <= 384 and qemu["proc_used"] <= 384 and
              ch32["kernel_used"] <= 384 and ch32["proc_used"] <= 384,
              f"QEMU K={qemu['kernel_used']} U={qemu['proc_used']} "
              f"CH32 K={ch32['kernel_used']} U={ch32['proc_used']}")
        flash_gate = max(qemu["flash"], ch32["flash"])
        sram_gate = max(qemu["static_sram"], ch32["static_sram"])
        print("")
        print("Memory report:")
        print(f"  QEMU ELF: flash {qemu['flash']} B (text {qemu['text']}, data {qemu['data']}), static SRAM {qemu['static_sram']} B (data {qemu['data']}, bss {qemu['bss']})")
        print(f"  CH32 ELF: flash {ch32['flash']} B (text {ch32['text']}, data {ch32['data']}), static SRAM {ch32['static_sram']} B (data {ch32['data']}, bss {ch32['bss']})")
        print(f"  QEMU stack high-water: main {main_hwm} B of {stack_top - stack_bottom} B, standby {standby_hwm} B of {proc_stacks_size} B")
        print(f"  Gates (higher of QEMU/CH32): flash {flash_gate} B / 16384 B ({100.0 * flash_gate / 16384:.1f}%; 10 KiB soft gate {flash_gate} / 10240)")
        print(f"  Gates (higher of QEMU/CH32): static SRAM {sram_gate} B / 2048 B; static + main stack HWM {sram_gate + main_hwm} B / 2048 B")
        print(f"  Regions QEMU: K {qemu['kernel_used']} / 384 B, U {qemu['proc_used']} / 384 B; CH32: K {ch32['kernel_used']} / 384 B, U {ch32['proc_used']} / 384 B")
    finally:
        if gdb is not None:
            gdb.close()
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()
        if os.path.exists(SOCK):
            os.unlink(SOCK)

    failed = [name for name, ok in results if not ok]
    print(f"\n{len(results) - len(failed)}/{len(results)} checks passed")
    if failed:
        print("FAILED:", ", ".join(failed))
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
