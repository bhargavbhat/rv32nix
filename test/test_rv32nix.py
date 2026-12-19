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
CPU = "rv32,e=true,i=false,h=false,m=false,a=false,c=true,f=false,d=false,v=false"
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
        subprocess.run(
            ["make", "-s", "-C", ROOT, "BOARD=ch32v003", "BUILD_DIR=" + tmp, "all"],
            check=True, capture_output=True, text=True)
        elf = os.path.join(tmp, "rv32nix.elf")
        metrics = elf_metrics(elf)
        stack = stack_estimate(elf)
        metrics.update({"stack_est": stack[0], "stack_chain": stack[1],
                        "trap_est": stack[2], "trap_chain": stack[3]})
        return metrics
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def stack_estimate(elf):
    nm = subprocess.check_output(["riscv64-unknown-elf-nm", "-S", elf], text=True)
    by_name = {}
    for line in nm.splitlines():
        parts = line.split()
        if len(parts) >= 4 and parts[2] in ("t", "T"):
            by_name[parts[3]] = int(parts[0], 16)
        elif len(parts) == 3 and parts[1] in ("t", "T"):
            by_name[parts[2]] = int(parts[0], 16)

    def canon(name):
        if name in by_name:
            return name
        for cand in by_name:
            if cand.startswith(name + "."):
                return cand
        return None

    dis = subprocess.check_output(["riscv64-unknown-elf-objdump", "-d", elf], text=True)
    frames = {}
    edges = {}
    tail_edges = {}
    save_targets = {}
    cur = None
    seen_insns = 0
    for line in dis.splitlines():
        m = re.match(r"[0-9a-f]+ <(.+)>:", line)
        if m:
            cur = m.group(1)
            frames.setdefault(cur, 0)
            edges.setdefault(cur, set())
            seen_insns = 0
            continue
        if cur is None:
            continue
        m = re.match(r"\s*[0-9a-f]+:\s+[0-9a-f]+\s+(\S+)\s*(.*)", line)
        if not m:
            continue
        seen_insns += 1
        mnemonic, rest = m.group(1), m.group(2)
        tm = re.search(r"<([^>+]+)>", rest)
        if mnemonic in ("jal", "j") and tm:
            raw_dst = tm.group(1)
            dst = canon(raw_dst)
            if raw_dst.startswith("__riscv_save_"):
                if mnemonic == "jal":
                    save_targets[cur] = dst if dst is not None else raw_dst
            elif raw_dst.startswith("__riscv_restore_"):
                pass
            elif dst is not None and dst != cur:
                if mnemonic == "jal":
                    edges[cur].add(dst)
                else:
                    tail_edges.setdefault(cur, set()).add(dst)
        if mnemonic in ("addi", "add"):
            fm = re.match(r"sp,sp,-(\d+)", rest.strip())
            if fm:
                frames[cur] = max(frames[cur], int(fm.group(1)))
    for src, dst in save_targets.items():
        frames[src] = frames.get(src, 0) + frames.get(dst, 12)
    applet_fns = [
        "applet_ls", "applet_pwd", "applet_cd", "applet_echo", "applet_cat",
        "applet_cp", "applet_wc", "applet_head", "applet_tail", "applet_stat",
        "applet_ps", "applet_kill", "applet_rm", "applet_mv", "applet_touch",
        "applet_clear", "applet_od", "applet_dd", "applet_grep", "applet_exit",
    ]
    manual = {
        "run_line": applet_fns,
        "hal_ticks": ["qemu_ticks", "ch32_ticks"],
        "hal_console_putc": ["qemu_console_putc", "ch32_console_putc"],
        "hal_console_getc": ["qemu_console_getc", "ch32_console_getc"],
        "hal_gpio_configure": ["qemu_gpio_configure", "ch32_gpio_configure"],
        "hal_gpio_write": ["qemu_gpio_write", "ch32_gpio_write"],
        "hal_gpio_read": ["qemu_gpio_read", "ch32_gpio_read"],
        "hal_gpio_valid": ["qemu_gpio_valid", "ch32_gpio_valid"],
        "trap_handler": ["qemu_timer_irq", "ch32_timer_irq"],
    }
    for src, dsts in manual.items():
        s = canon(src)
        if s is None:
            continue
        for d in dsts:
            t = canon(d)
            if t is not None and t != s:
                edges.setdefault(s, set()).add(t)
    syswrite_sym = canon("sys_write")
    if syswrite_sym is not None:
        frames["sys_write_stdout"] = frames.get(syswrite_sym, 0)
        edges["sys_write_stdout"] = set()
        putc_sym = canon("hal_console_putc")
        if putc_sym is not None:
            edges["sys_write_stdout"].add(putc_sym)
        for src_name in ("uraw_write", "uline", "uusage"):
            src_sym = canon(src_name)
            if src_sym is None:
                continue
            if syswrite_sym in edges.get(src_sym, set()):
                edges[src_sym].discard(syswrite_sym)
                edges[src_sym].add("sys_write_stdout")
            if syswrite_sym in tail_edges.get(src_sym, set()):
                tail_edges[src_sym].discard(syswrite_sym)
                tail_edges[src_sym].add("sys_write_stdout")
    sys.setrecursionlimit(10000)

    def worst(root_name, collect=False):
        root = canon(root_name)
        if root is None:
            return 0, "", []
        best = [0, []]
        leaves = []

        def dfs(node, total, path, onpath):
            if total > best[0]:
                best[0] = total
                best[1] = list(path)
            nxts = [("call", n) for n in edges.get(node, ()) if n not in onpath]
            nxts += [("tail", n) for n in tail_edges.get(node, ()) if n not in onpath]
            if not nxts and collect:
                leaves.append((total, list(path)))
            for kind, nxt in nxts:
                next_total = total + frames.get(nxt, 0)
                if kind == "tail":
                    next_total -= frames.get(node, 0)
                onpath.add(nxt)
                path.append(nxt)
                dfs(nxt, next_total, path, onpath)
                path.pop()
                onpath.remove(nxt)

        dfs(root, frames.get(root, 0), [root], {root})
        chain = " -> ".join(f"{n}({frames.get(n, 0)})" for n in best[1])
        leaves.sort(key=lambda item: -item[0])
        top3 = []
        for total, path in leaves[:3]:
            top3.append(str(total) + ": " + " -> ".join(path))
        return best[0], chain, top3

    main_est, main_chain, top3 = worst("main", collect=True)
    trap_est, trap_chain, _unused = worst("trap_entry")
    return main_est, main_chain, trap_est, trap_chain, top3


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
        ok = ser.wait_for("rv32nix v1.0 ---", 90)
        ok = ser.wait_for("Applets: ls pwd cd echo cat cp wc head tail stat ps kill rm mv rename touch clear od hexdump dd grep exit", 30) and ok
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
        gpio = GpioProbe(gdb, kctx_addr + 4)
        stack_bottom = find_symbol_info(ELF, "_stack_bottom")[0]
        stack_top = find_symbol_info(ELF, "_stack_top")[0]
        proc_start = find_symbol_info(ELF, "_proc_start")[0]
        proc_end = find_symbol_info(ELF, "_proc_end")[0]
        kernel_start = find_symbol_info(ELF, "_kernel_start")[0]
        kernel_end = find_symbol_info(ELF, "_kernel_end")[0]
        istack_bottom = find_symbol_info(ELF, "_istack_bottom")[0]
        istack_top = find_symbol_info(ELF, "_istack_top")[0]
        procs_addr = kctx_addr + 24
        open_state_addr = kctx_addr + 38
        irq_count_addr = kctx_addr + 20
        check("context struct sizes",
              kctx_size == 96 and uctx_size == 320,
              f"kctx={kctx_size} uctx={uctx_size}")
        check("region layout boundaries",
              uctx_addr == proc_start == stack_bottom and
              stack_top - stack_bottom == 112 and
              proc_end - proc_start == 320 and
              kctx_addr == istack_top and
              kernel_start == istack_bottom and
              kctx_addr + kctx_size == kernel_end and
              istack_top - istack_bottom == 96 and
              kernel_end - kernel_start == 192,
              f"U {proc_start:#x}..{proc_end:#x}, K {kernel_start:#x}..{kernel_end:#x}")
        gdb.pause()
        try:
            slot_states = [gdb.read_bytes(procs_addr + pid * 7 + 4, 1)[0]
                           for pid in range(2)]
        finally:
            gdb.resume()
        check("process slots initialized",
              slot_states == [2, 0], f"states={slot_states}")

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
        ser.command("ls dev tty aliases", "ls /dev", "ttyS0", "ttyS1", "stdin", "stdout", "stderr")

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
        ser.command("echo to ttyS0 writes console", "echo viaTTY > /dev/ttyS0", "viaTTY")
        ser.command("echo to ttyS1 not available", "echo x > /dev/ttyS1", "not available")
        ser.command("pipeline echo to cat", "echo piped | cat", "piped\r\n")

        ser.command("cp copies file", "cp note copy", prompt=PROMPT)
        ser.command("cat copied file", "cat copy", "again\r\n")
        ser.command("cp missing source", "cp missing copy", "not found")
        ser.command("cp usage", "cp note", "usage: cp")
        ser.command("wc counts file", "wc note", "1 1 7 note")
        ser.command("wc line and word flags", "wc -lw note", "1 1 note")
        ser.command("wc counts pipeline", "echo a b | wc", "1 2 5")
        ser.command("stat file size", "stat note", "size=7 note")
        ser.command("stat directory", "stat /dev", "dir /dev")
        ser.command("stat missing", "stat nope", "not found")
        ser.command("stat usage", "stat", "usage: stat")
        ser.command("echo -n suppresses newline", "echo -n raw",
                    "rawroot@rv32nix:/# ", prompt=None)
        ser.command("echo -n redirects without newline", "echo -n hi > nf", prompt=PROMPT)
        ser.command("stat echo -n file", "stat nf", "size=2 nf")
        ser.command("ls -l shows sizes", "ls -l", "dir dev/", "7 note")
        ser.command("ls -l dev entries", "ls -l /dev", "0 gpio0", "0 ttyS0")
        ser.command("cat -n numbers file", "cat -n note", "1\tagain")
        ser.command("cat -n numbers pipeline", "echo hai | cat -n", "1\thai\r\n")
        ser.command("head file bytes", "head -c2 note", "ag")
        ser.command("head pipeline bytes", "echo abcdef | head -c2", "ab")
        ser.command("head missing", "head nope", "not found")
        ser.command("head usage", "head -c", "usage: head")
        ser.command("tail file bytes", "tail -c4 note", "in\r\n")
        ser.command("tail pipeline last line", "echo b | tail -n1", "b\r\n")
        ser.command("tail missing", "tail nope", "not found")
        ser.command("ps lists processes", "ps", "0 R / 0", "1 U / 0")
        ser.command("ps through pipeline", "ps | cat", "0 R / 0")
        ser.command("kill usage", "kill", "usage: kill")
        ser.command("kill bad pid", "kill 9 4", "not found")
        ser.command("kill delivers signal", "kill 0 7", prompt=PROMPT)
        ser.command("echo creates file a", "echo alpha > a", prompt=PROMPT)
        ser.command("mv renames file", "mv a b", prompt=PROMPT)
        ser.command("cat renamed file", "cat b", "alpha\r\n")
        ser.command("old name gone after mv", "cat a", "not found")
        ser.command("rename alias works", "rename b c", prompt=PROMPT)
        ser.command("cat rename alias result", "cat c", "alpha\r\n")
        ser.command("create mv conflict target", "echo beta > d", prompt=PROMPT)
        ser.command("mv rejects existing destination", "mv c d", "exists")
        ser.command("mv conflict preserves source", "cat c", "alpha\r\n")
        ser.command("mv missing source", "mv missing x", "not found")
        ser.command("mv usage", "mv c", "usage: mv")
        ser.command("mv absolute destination", "mv c /e", prompt=PROMPT)
        ser.command("cat mv absolute result", "cat e", "alpha\r\n")
        ser.command("rm deletes file", "rm d", prompt=PROMPT)
        ser.command("cat removed file", "cat d", "not found")
        ser.command("rm missing file", "rm d", "not found")
        ser.command("rm usage", "rm", "usage: rm")
        ser.command("rm rejects device", "rm /dev/gpio2", "not found")
        ser.command("echo creates hold file", "echo hold > hold", prompt=PROMPT)
        gdb.pause()
        try:
            gdb.write_bytes(open_state_addr, b"\x05\x80")
        finally:
            gdb.resume()
        ser.command("rm open file reports busy", "rm hold", "busy")
        gdb.pause()
        try:
            gdb.write_bytes(open_state_addr, b"\x00\x00")
        finally:
            gdb.resume()
        ser.command("rm works after fd closes", "rm hold", prompt=PROMPT)
        ser.command("cat removed open file", "cat hold", "not found")
        ser.command("mv absolute source to new name", "mv /e f", prompt=PROMPT)
        ser.command("cat absolute source rename", "cat f", "alpha\r\n")
        ser.command("rm absolute path", "rm /f", prompt=PROMPT)
        ser.command("cat absolute removed file", "cat f", "not found")

        ser.command("echo creates t1", "echo one > t1", prompt=PROMPT)
        ser.command("append with echo >>", "echo two >> t1", prompt=PROMPT)
        ser.command("cat appended file", "cat t1", "one\r\ntwo\r\n")
        ser.command("stat appended size", "stat t1", "size=10 t1")
        ser.command("redirection input and output", "cat < t1 > t2", prompt=PROMPT)
        ser.command("cat redirected copy", "cat t2", "one\r\ntwo\r\n")
        ser.command("ls to file", "ls > t3", prompt=PROMPT)
        ser.command("cat ls output file", "cat t3", "t1", "t2")
        ser.command("three stage pipeline", "cat t1 | tail -n1 | cat", "two\r\n")
        ser.command("redirection overrides pipe input", "echo hi | cat < t2",
                    "one\r\ntwo\r\n")
        ser.command("semicolon sequencing", "echo a ; echo b", "a\r\n", "b\r\n")
        ser.command("touch creates empty file", "touch nf2", prompt=PROMPT)
        ser.command("stat touched file", "stat nf2", "size=0 nf2")
        ser.command("touch preserves existing file", "touch t1", prompt=PROMPT)
        ser.command("stat preserved file", "stat t1", "size=10 t1")
        ser.command("clear emits escape", "clear", "\x1b[2J\x1b[H")
        ser.command("od dumps hex bytes", "od t1", "6f 6e 65")
        ser.command("hexdump alias works", "hexdump t2", "6f 6e 65")
        ser.command("od works in pipeline", "echo ab | od", "61 62 0d 0a")
        ser.command("dd copies with count", "dd if=t1 of=t4 count=3", prompt=PROMPT)
        ser.command("stat dd output", "stat t4", "size=3 t4")
        ser.command("od dd output", "od t4", "6f 6e 65")
        ser.command("dd missing source", "dd if=missing of=t4", "not found")
        ser.command("dd usage", "dd if=t1", "usage: dd")
        ser.command("grep matches line", "grep one t1", "one\r\n")
        ser.command("grep pipeline", "echo findme | grep find", "findme\r\n")
        ser.command("grep missing file", "grep one missing", "not found")
        ser.command("grep usage", "grep", "usage: grep")
        ser.command("rm multiple operands", "rm t1 t2 t3 t4 nf2", prompt=PROMPT)
        ser.command("rm multiple removed files", "cat t1", "not found")
        ser.command("rm multiple removed second", "cat t2", "not found")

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
            status = gdb.read_bytes(procs_addr + 5, 1)[0]
        finally:
            gdb.resume()
        check("signal TERM kills shell process",
              pending == 0 and state == 4 and status == 128 + 4,
              f"pending={pending} state={state} status={status}")

        qemu = elf_metrics(ELF)
        ch32 = build_ch32_metrics()
        attrs = subprocess.check_output(["riscv64-unknown-elf-readelf", "-A", ELF], text=True)
        dis = subprocess.check_output(["riscv64-unknown-elf-objdump", "-d", ELF], text=True)
        compressed = len(re.findall(r"^\s*[0-9a-f]+:\s+[0-9a-f]{4}\s", dis, re.M))
        check("RV32EC compressed code enabled",
              "c2p0" in attrs and compressed > 100,
              f"attrs={attrs.strip()} compressed={compressed}")
        check("CH32 flash within 15360 B firmware region",
              ch32["flash"] <= 15360, f"flash={ch32['flash']}")
        stack_est, stack_chain, trap_est, trap_chain, top_chains = stack_estimate(ELF)
        check("main and trap stack estimates within budget",
              stack_est <= 112 and trap_est <= 96,
              f"main={stack_est} chain={stack_chain} trap={trap_est} chain={trap_chain}")
        check("CH32 stack estimate within budget",
              ch32["stack_est"] <= 112 and ch32["trap_est"] <= 96,
              f"main={ch32['stack_est']} chain={ch32['stack_chain']} "
              f"trap={ch32['trap_est']} chain={ch32['trap_chain']}")
        check("regions within K 192 / U 320 B on both targets",
              qemu["kernel_used"] <= 192 and qemu["proc_used"] <= 320 and
              ch32["kernel_used"] <= 192 and ch32["proc_used"] <= 320,
              f"QEMU K={qemu['kernel_used']} U={qemu['proc_used']} "
              f"CH32 K={ch32['kernel_used']} U={ch32['proc_used']}")
        flash_gate = max(qemu["flash"], ch32["flash"])
        sram_gate = max(qemu["static_sram"], ch32["static_sram"])
        print("")
        print("Memory report:")
        print(f"  QEMU ELF: flash {qemu['flash']} B (text {qemu['text']}, data {qemu['data']}), static SRAM {qemu['static_sram']} B (data {qemu['data']}, bss {qemu['bss']})")
        print(f"  CH32 ELF: flash {ch32['flash']} B (text {ch32['text']}, data {ch32['data']}), static SRAM {ch32['static_sram']} B (data {ch32['data']}, bss {ch32['bss']})")
        print(f"  Gates (higher of QEMU/CH32): flash {flash_gate} B; CH32 cap 15360 B (1 KiB storage reserve); 10 KiB soft gate {flash_gate} / 10240")
        print(f"  Gates (higher of QEMU/CH32): static SRAM {sram_gate} B; linked RAM {sram_gate + 96} B / 512 B")
        print(f"  Stack estimate main (static, QEMU ELF): {stack_est} / 112 B; chain: {stack_chain}")
        print("  Top main chains: " + " | ".join(top_chains))
        print(f"  Stack estimate istack: {trap_est} / 96 B; chain: {trap_chain}")
        print(f"  CH32 stack estimate main: {ch32['stack_est']} / 112 B; trap: {ch32['trap_est']} / 96 B")
        print(f"  Regions QEMU: K {qemu['kernel_used']} / 192 B, U {qemu['proc_used']} / 320 B; CH32: K {ch32['kernel_used']} / 192 B, U {ch32['proc_used']} / 320 B")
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
