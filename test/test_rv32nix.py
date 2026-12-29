#!/usr/bin/env python3
import glob
import os
import re
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time

from qemu_gdb import GdbClient, GpioProbe, find_symbol, find_symbol_info

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
ELF = os.path.join(ROOT, "build", "rv32nix.elf")
CPU = "rv32,e=true,i=false,h=false,m=false,a=false,c=true,f=false,d=false,v=false"
PROMPT = "root@rv32nix:/# "
CC = "riscv64-unknown-elf-gcc"

results = []
_ch32_cache = None


def check(name, ok, detail=""):
    results.append((name, bool(ok)))
    print(("PASS " if ok else "FAIL ") + name + ("" if ok else "  " + detail), flush=True)


def free_port():
    sock = socket.socket()
    sock.bind(("127.0.0.1", 0))
    port = sock.getsockname()[1]
    sock.close()
    return port


def elf_metrics(elf):
    out = subprocess.check_output(["riscv64-unknown-elf-readelf", "-S", "-W", elf], text=True)
    sizes = {}
    for line in out.splitlines():
        match = re.match(
            r"\s*\[\s*\d+\]\s+(\.\S+)\s+\S+\s+[0-9a-fA-F]+\s+[0-9a-fA-F]+\s+([0-9a-fA-F]+)",
            line)
        if match:
            sizes[match.group(1)] = int(match.group(2), 16)
    nm = subprocess.check_output(["riscv64-unknown-elf-nm", "-n", elf], text=True)
    syms = {}
    for line in nm.splitlines():
        parts = line.split()
        if len(parts) >= 3:
            try:
                syms[parts[2]] = int(parts[0], 16)
            except ValueError:
                pass
    text = sizes.get(".text", 0)
    data = sizes.get(".data", 0)
    bss = (sizes.get(".bss", 0) + sizes.get(".ubss", 0) +
           sizes.get(".sbss", 0) + sizes.get(".proc_bss", 0))
    istack = sizes.get(".istack", 0)
    total_sram = data + bss + istack
    kernel_used = syms.get("_kernel_end", 0) - syms.get("_kernel_start", 0)
    proc_used = syms.get("_proc_end", 0) - syms.get("_proc_start", 0)
    return {
        "flash": text + data,
        "text": text,
        "data": data,
        "bss": bss,
        "istack": istack,
        "static_sram": data + bss,
        "total_sram": total_sram,
        "kernel_used": kernel_used,
        "proc_used": proc_used,
        "syms": syms,
        "sections": sizes,
    }


def build_ch32_metrics():
    global _ch32_cache
    if _ch32_cache is not None:
        return _ch32_cache
    tmp = tempfile.mkdtemp(prefix="rv32nix-ch32-")
    try:
        subprocess.run(
            ["make", "-s", "-C", ROOT, "BOARD=ch32v003", "BUILD_DIR=" + tmp, "all"],
            check=True, capture_output=True, text=True)
        elf = os.path.join(tmp, "rv32nix.elf")
        with open(elf, "rb") as handle:
            elf_bytes = handle.read()
        metrics = elf_metrics(elf)
        stack = stack_estimate(elf)
        disasm = subprocess.check_output(
            ["riscv64-unknown-elf-objdump", "-d", "--no-show-raw-insn", elf],
            text=True)
        metrics.update({
            "elf": elf,
            "elf_bytes": elf_bytes,
            "disasm": disasm,
            "stack_est": stack[0],
            "stack_chain": stack[1],
            "trap_est": stack[2],
            "trap_chain": stack[3],
        })
        _ch32_cache = metrics
        return metrics
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def elf32_vaddr_bytes(elf_data, vaddr, size):
    e_shoff = struct.unpack_from("<I", elf_data, 0x20)[0]
    e_shentsize = struct.unpack_from("<H", elf_data, 0x2E)[0]
    e_shnum = struct.unpack_from("<H", elf_data, 0x30)[0]
    for i in range(e_shnum):
        off = e_shoff + i * e_shentsize
        sh_type = struct.unpack_from("<I", elf_data, off + 4)[0]
        sh_addr = struct.unpack_from("<I", elf_data, off + 12)[0]
        sh_offset = struct.unpack_from("<I", elf_data, off + 16)[0]
        sh_size = struct.unpack_from("<I", elf_data, off + 20)[0]
        if sh_type == 1 and sh_addr <= vaddr and vaddr + size <= sh_addr + sh_size:
            start = sh_offset + (vaddr - sh_addr)
            data = elf_data[start:start + size]
            if len(data) == size:
                return data
    raise RuntimeError(f"vaddr range not in ELF file: {vaddr:#x}+{size}")


def disasm_function(disasm, name):
    match = re.search(
        rf"^[0-9a-f]+ <{re.escape(name)}>:\n(.*?)(?=^[0-9a-f]+ <|\Z)",
        disasm, re.M | re.S)
    if not match:
        raise RuntimeError(f"function not in disassembly: {name}")
    return match.group(1)


def unpack_media(data):
    fields = struct.unpack("<IHHHBBIIIII", data)
    return {
        "volume_bytes": fields[0],
        "record_size": fields[1],
        "program_unit": fields[2],
        "record_shift": fields[3],
        "erased_byte": fields[4],
        "rww": fields[5],
        "context": fields[6],
        "init": fields[7],
        "read16": fields[8],
        "program16": fields[9],
        "erase_block": fields[10],
    }


def pack_media(**over):
    media = {
        "volume_bytes": 1024,
        "record_size": 64,
        "program_unit": 2,
        "record_shift": 6,
        "erased_byte": 0xFF,
        "rww": 1,
        "context": 0x1000,
        "init": 0x2000,
        "read16": 0x3000,
        "program16": 0x4000,
        "erase_block": 0x5000,
    }
    media.update(over)
    return struct.pack(
        "<IHHHBBIIIII",
        media["volume_bytes"], media["record_size"], media["program_unit"],
        media["record_shift"], media["erased_byte"], media["rww"],
        media["context"], media["init"], media["read16"],
        media["program16"], media["erase_block"])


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
    for line in dis.splitlines():
        m = re.match(r"[0-9a-f]+ <(.+)>:", line)
        if m:
            cur = m.group(1)
            frames.setdefault(cur, 0)
            edges.setdefault(cur, set())
            continue
        if cur is None:
            continue
        m = re.match(r"\s*[0-9a-f]+:\s+[0-9a-f]+\s+(\S+)\s*(.*)", line)
        if not m:
            continue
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
        "echo_main", "builtin_cd", "builtin_pwd", "applet_ls", "applet_cat",
        "applet_cp", "applet_rm", "applet_mv", "applet_mkdir", "applet_rmdir",
        "applet_mount", "applet_umount", "applet_ps", "applet_kill",
    ]
    manual = {
        "run_line": applet_fns,
        "run_one": applet_fns,
        "run_one.isra.0": applet_fns,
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


class Serial:
    def __init__(self):
        self.buf = bytearray()
        self.pos = 0

    def text(self):
        return self.buf.decode("latin1")

    def wait_for(self, needle, timeout=30.0):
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
            self.buf.extend(chunk)
        return False

    def cmd_exact(self, name, cmd, expected="", prompt=PROMPT, timeout=30.0):
        mark = self.pos
        self.sock.sendall((cmd + "\n").encode())
        ok = self.wait_for(prompt, timeout)
        got = self.text()[mark:self.pos]
        want = cmd + "\r\n" + expected + prompt
        check(name, ok and got == want,
              f"got={got!r} want={want!r}")

    def raw_exact(self, name, data, expected, prompt=PROMPT, timeout=30.0):
        mark = self.pos
        self.sock.sendall(data)
        ok = self.wait_for(prompt, timeout)
        got = self.text()[mark:self.pos]
        want = expected + prompt
        check(name, ok and got == want,
              f"got={got!r} want={want!r}")


class Asm:
    def __init__(self, base=0x8000a000):
        self.base = base
        self.code = []

    def pc(self):
        return self.base + len(self.code) * 4

    def emit(self, word):
        self.code.append(word & 0xFFFFFFFF)

    def addi(self, rd, rs1, imm):
        self.emit((((imm & 0xFFF) << 20) | (rs1 << 15) | (rd << 7) | 0x13))

    def sw(self, rs2, rs1, imm):
        off = imm & 0xFFF
        self.emit((((off >> 5) & 0x7F) << 25) | (rs2 << 20) | (rs1 << 15) |
                  (2 << 12) | ((off & 0x1F) << 7) | 0x23)

    def lui(self, rd, imm20):
        self.emit((((imm20 & 0xFFFFF) << 12) | (rd << 7) | 0x37))

    def li(self, rd, value):
        value &= 0xFFFFFFFF
        hi = ((value + 0x800) >> 12) & 0xFFFFF
        lo = (value - ((hi << 12) & 0xFFFFFFFF)) & 0xFFF
        if hi != 0:
            self.lui(rd, hi)
            if lo != 0:
                self.addi(rd, rd, lo)
        else:
            self.addi(rd, 0, lo)

    def mv(self, rd, rs1):
        self.addi(rd, rs1, 0)

    def jal(self, rd, offset):
        off = offset & 0x1FFFFF
        imm20 = (off >> 20) & 1
        imm10_1 = (off >> 1) & 0x3FF
        imm11 = (off >> 11) & 1
        imm19_12 = (off >> 12) & 0xFF
        word = (imm20 << 31) | (imm10_1 << 21) | (imm11 << 20) | \
               (imm19_12 << 12) | (rd << 7) | 0x6F
        self.emit(word)

    def call(self, target):
        self.jal(1, target - self.pc())

    def irq_off(self):
        self.emit((0x300 << 20) | (8 << 15) | (7 << 12) | 0x73)

    def irq_on(self):
        self.emit((0x300 << 20) | (8 << 15) | (6 << 12) | 0x73)

    def end_loop(self):
        loop_pc = self.pc()
        self.jal(0, 0)
        return loop_pc


SCRATCH = 0x8000a000
MAILBOX = 0x8000b000
SCRATCH_STACK = 0x8000c800


def signed32(v):
    return v - 0x100000000 if v >= 0x80000000 else v


def find_any_symbol(elf, prefix):
    nm = subprocess.check_output(["riscv64-unknown-elf-nm", "-nS", elf], text=True)
    matches = []
    for line in nm.splitlines():
        parts = line.split()
        if len(parts) >= 4 and parts[2] in ("t", "T") and (
                parts[3] == prefix or parts[3].startswith(prefix + ".")):
            matches.append((parts[3], int(parts[0], 16)))
    if not matches:
        raise RuntimeError(f"symbol not found: {prefix}")
    matches.sort(key=lambda item: (len(item[0]), item[0]))
    return matches[0][1]


def guest_write(gdb, addr, data):
    gdb.pause()
    try:
        gdb.write_bytes(addr, data)
    finally:
        gdb.resume()


def guest_read(gdb, addr, length):
    gdb.pause()
    try:
        return gdb.read_bytes(addr, length)
    finally:
        gdb.resume()


def launch_scratch(gdb, prog, nwords, stack=SCRATCH_STACK, resume=True):
    gdb.pause()
    gdb._send(b"g")
    saved = bytes.fromhex(gdb._recv().decode())
    code = b"".join(w.to_bytes(4, "little") for w in prog.code)
    gdb.write_bytes(SCRATCH, code)
    for i in range(nwords):
        gdb.write32(MAILBOX + 4 * i, 0xDEADBEEF)
    regs = bytearray(saved)
    regs[8:12] = stack.to_bytes(4, "little")
    regs[32:36] = MAILBOX.to_bytes(4, "little")
    regs[128:132] = SCRATCH.to_bytes(4, "little")
    gdb._send(b"G" + regs.hex().encode())
    if gdb._recv() != b"OK":
        raise RuntimeError("gdb register set failed")
    if not resume:
        gdb.halted = True
        return saved
    gdb.halted = False
    gdb._send(b"c")
    return saved


def wait_scratch(gdb, prog, saved, nwords, timeout=5.0, resume=True):
    done = False
    deadline = time.time() + timeout
    while time.time() < deadline:
        time.sleep(0.05)
        gdb.pause()
        gdb._send(b"g")
        cur = bytes.fromhex(gdb._recv().decode())
        pc = int.from_bytes(cur[128:132], "little")
        if pc == prog.loop_pc:
            done = True
            break
        gdb.halted = False
        gdb._send(b"c")
    if not done:
        raise RuntimeError(f"scratch program did not finish, pc={pc:#x}")
    vals = [int.from_bytes(gdb.read_bytes(MAILBOX + 4 * i, 4), "little")
            for i in range(nwords)]
    gdb._send(b"G" + saved.hex().encode())
    if gdb._recv() != b"OK":
        raise RuntimeError("gdb register restore failed")
    if not resume:
        gdb.halted = True
        return [signed32(v) for v in vals]
    gdb.halted = False
    gdb._send(b"c")
    return [signed32(v) for v in vals]


def run_scratch(gdb, prog, nwords, stack=SCRATCH_STACK, resume=True):
    saved = launch_scratch(gdb, prog, nwords, stack)
    return wait_scratch(gdb, prog, saved, nwords, resume=resume)


def run_prog(gdb, prog, nwords, stack=SCRATCH_STACK, resume=True):
    prog.loop_pc = prog.end_loop()
    return run_scratch(gdb, prog, nwords, stack, resume=resume)


def abort_scratch(gdb, saved):
    gdb.pause()
    gdb._send(b"G" + saved.hex().encode())
    if gdb._recv() != b"OK":
        raise RuntimeError("gdb register restore failed")
    gdb.halted = False
    gdb._send(b"c")


def add_call(prog, func, args, slot, mailbox=MAILBOX):
    for reg, value in zip((10, 11, 12), args):
        prog.li(reg, value)
    prog.call(func)
    prog.sw(10, 8, 4 * slot)


def call1(gdb, fn, *args, resume=True):
    prog = Asm()
    add_call(prog, fn, args, 0)
    return run_prog(gdb, prog, 1, resume=resume)[0]


def call1_irq_safe(gdb, fn, *args, resume=True):
    prog = Asm()
    prog.irq_off()
    add_call(prog, fn, args, 0)
    prog.irq_on()
    return run_prog(gdb, prog, 1, resume=resume)[0]


class QemuSession:
    def __init__(self, elf=ELF, paused=False):
        self.sock_path = f"/tmp/rv32nix-test-{os.getpid()}-{free_port()}"
        self.gdb_port = free_port()
        cmd = ["qemu-system-riscv32", "-machine", "virt", "-cpu", CPU,
               "-display", "none", "-bios", "none", "-kernel", elf,
               "-chardev", f"socket,id=ser0,path={self.sock_path},server=on,wait=on",
               "-serial", "chardev:ser0",
               "-gdb", f"tcp:127.0.0.1:{self.gdb_port}"]
        if paused:
            cmd.insert(1, "-S")
        self.proc = subprocess.Popen(
            cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        self.ser = Serial()
        self.gdb = None
        try:
            for _ in range(200):
                if os.path.exists(self.sock_path):
                    break
                time.sleep(0.05)
            self.ser.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            self.ser.sock.settimeout(0.2)
            self.ser.sock.connect(self.sock_path)
        except Exception:
            self.close()
            raise

    def connect_gdb(self, auto_continue=True):
        for _ in range(100):
            try:
                self.gdb = GdbClient(self.gdb_port, auto_continue)
                return self.gdb
            except OSError:
                time.sleep(0.05)
        raise RuntimeError("could not connect to QEMU gdbstub")

    def close(self):
        if self.gdb is not None:
            try:
                self.gdb.close()
            except Exception:
                pass
            self.gdb = None
        if getattr(self, "ser", None) is not None and hasattr(self.ser, "sock"):
            try:
                self.ser.sock.close()
            except Exception:
                pass
        if self.proc is not None:
            try:
                self.proc.terminate()
                self.proc.wait(timeout=3)
            except Exception:
                try:
                    self.proc.kill()
                except Exception:
                    pass
        if os.path.exists(self.sock_path):
            try:
                os.unlink(self.sock_path)
            except OSError:
                pass


DEV_NAMES = ["gpio%d" % i for i in range(16)] + [
    "ttyS0", "ttyS1", "stdin", "stdout", "stderr"
]
LS_DEV = "".join(name + "  " for name in DEV_NAMES) + "\r\n"
LS_DEV_LONG = "".join("0 " + name + "\r\n" for name in DEV_NAMES)


def make_shell(s):
    state = [PROMPT]

    def sh(name, cmd, expected="", new_prompt=None, timeout=30):
        target = state[0] if new_prompt is None else new_prompt
        mark = s.ser.pos
        s.ser.sock.sendall((cmd + "\n").encode())
        ok = s.ser.wait_for(target, timeout)
        got = s.ser.text()[mark:s.ser.pos]
        want = cmd + "\r\n" + expected + target
        check(name, ok and got == want, f"got={got!r} want={want!r}")
        if ok:
            state[0] = target
        return ok

    def raw(name, data, expected, timeout=30):
        target = state[0]
        mark = s.ser.pos
        s.ser.sock.sendall(data)
        ok = s.ser.wait_for(target, timeout)
        got = s.ser.text()[mark:s.ser.pos]
        want = expected + target
        check(name, ok and got == want, f"got={got!r} want={want!r}")
        return ok

    return sh, raw, state


def boot_session():
    s = QemuSession()
    if not s.ser.wait_for(PROMPT, 30):
        s.close()
        raise RuntimeError("QEMU shell did not reach prompt")
    return s


def test_pointer_validation(gdb, kctx_addr, uctx_addr):
    uctx_size = 356
    path_buf = uctx_addr + 260
    stext = find_symbol(ELF, "_stext")
    etext = find_symbol(ELF, "_etext")
    is_ro = find_any_symbol(ELF, "is_ro_ptr")
    is_rw = find_any_symbol(ELF, "is_rw_ptr")
    str_ok = find_any_symbol(ELF, "str_ok")

    def run_prog(prog, nwords):
        prog.loop_pc = prog.end_loop()
        return run_scratch(gdb, prog, nwords)

    def unary(fn, values):
        prog = Asm()
        for i, value in enumerate(values):
            prog.li(10, value)
            prog.li(11, 1)
            prog.call(fn)
            prog.sw(10, 8, 4 * i)
        return run_prog(prog, len(values))

    ro_values = [
        0, stext, stext + 1, etext - 1, etext, uctx_addr,
        uctx_addr + 259, uctx_addr + 260, uctx_addr + 355,
        uctx_addr + 356, uctx_addr + 357, kctx_addr,
        kctx_addr + 4, SCRATCH,
    ]
    ro_expect = [0, 1, 1, 1, 0, 1, 1, 1, 1, 0, 0, 0, 0, 0]
    check("is_ro_ptr accepts text and uctx only",
          unary(is_ro, ro_values) == ro_expect,
          f"values={ro_values}")

    rw_values = [
        0, stext, etext - 1, uctx_addr, uctx_addr + 235,
        uctx_addr + 236, uctx_addr + 259, uctx_addr + 260,
        uctx_addr + 355, uctx_addr + 356, kctx_addr, SCRATCH,
    ]
    rw_expect = [0, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 0]
    check("is_rw_ptr accepts shell stack and input buffer only",
          unary(is_rw, rw_values) == rw_expect,
          f"values={rw_values}")

    def str_check(data):
        gdb.pause()
        try:
            gdb.write_bytes(path_buf, data)
        finally:
            gdb.resume()
        prog = Asm()
        prog.li(10, path_buf)
        prog.call(str_ok)
        prog.sw(10, 8, 0)
        return run_prog(prog, 1)[0]

    check("str_ok accepts 28-byte path", str_check(b"a" * 28 + b"\0") == 1)
    check("str_ok rejects 29-byte path", str_check(b"a" * 29 + b"\0") == 0)
    check("str_ok accepts empty string", str_check(b"\0") == 1)

    gdb.pause()
    try:
        gdb.write_bytes(path_buf, b"abc\0")
    finally:
        gdb.resume()
    prog = Asm()
    bad_ptrs = [0, kctx_addr, etext, uctx_addr + 356, uctx_addr + 355]
    for i, addr in enumerate(bad_ptrs):
        prog.li(10, addr)
        prog.call(str_ok)
        prog.sw(10, 8, 4 * i)
    check("str_ok rejects invalid/out-of-range pointers",
          run_prog(prog, len(bad_ptrs)) == [0] * len(bad_ptrs))


def test_syscall_validation(gdb, kctx_addr, uctx_addr):
    path_buf = uctx_addr + 260
    sys_open = find_symbol(ELF, "sys_open")
    sys_write = find_symbol(ELF, "sys_write")
    sys_read = find_any_symbol(ELF, "sys_read")

    def call1(fn, args):
        prog = Asm()
        for reg, value in zip((10, 11, 12), args):
            prog.li(reg, value)
        prog.call(fn)
        prog.sw(10, 8, 0)
        prog.loop_pc = prog.end_loop()
        return run_scratch(gdb, prog, 1)[0]

    def write_buf(data):
        gdb.pause()
        try:
            gdb.write_bytes(path_buf, data)
        finally:
            gdb.resume()

    write_buf(b"/home/nope\0")
    check("sys_open rejects null pointer", call1(sys_open, [0, 0]) == -14)
    check("sys_open rejects kernel pointer",
          call1(sys_open, [kctx_addr, 0]) == -14)
    write_buf(b"a" * 29 + b"\0")
    check("sys_open rejects overlong path",
          call1(sys_open, [path_buf, 0]) == -14)
    write_buf(b"/home/nope\0")
    check("sys_open reports missing path",
          call1(sys_open, [path_buf, 0]) == -2)

    write_buf(b"x\0")
    check("sys_write accepts zero length", call1(sys_write, [1, 0, 0]) == 0)
    check("sys_write rejects null buffer",
          call1(sys_write, [1, 0, 1]) == -22)
    check("sys_write rejects negative length",
          call1(sys_write, [1, path_buf, -1]) == -22)
    check("sys_write rejects non-readable buffer",
          call1(sys_write, [1, kctx_addr, 1]) == -14)
    check("sys_write rejects unopened fd with valid buffer",
          call1(sys_write, [99, path_buf, 1]) == -9)
    check("sys_write rejects closed fd 2",
          call1(sys_write, [2, path_buf, 1]) == -9)

    check("sys_read rejects null destination",
          call1(sys_read, [0, 0, 1]) == -22)
    check("sys_read rejects kernel destination",
          call1(sys_read, [0, kctx_addr, 1]) == -14)
    check("sys_read rejects end-of-uctx destination",
          call1(sys_read, [0, uctx_addr + 356, 1]) == -14)
    check("sys_read rejects unopened fd with valid buffer",
          call1(sys_read, [99, path_buf, 1]) == -9)
    check("sys_read rejects stdout fd",
          call1(sys_read, [1, path_buf, 1]) == -9)
    check("sys_read rejects closed fd 2",
          call1(sys_read, [2, path_buf, 1]) == -9)


def test_fs_geometry(gdb):
    geom_addr = 0x8000D000
    geom_fn = find_any_symbol(ELF, "rv32fs_geom_chk")

    def call_geom(blob):
        guest_write(gdb, geom_addr, blob)
        return call1(gdb, geom_fn, geom_addr)

    check("rv32fs_geom_chk rejects null media",
          call1(gdb, geom_fn, 0) == -22)
    check("rv32fs_geom_chk accepts valid SAFE media",
          call_geom(pack_media(rww=1)) == 0)
    check("rv32fs_geom_chk accepts valid NONE media",
          call_geom(pack_media(rww=2)) == 0)
    check("rv32fs_geom_chk accepts optional callbacks null",
          call_geom(pack_media(init=0, erase_block=0, rww=2)) == 0)
    check("rv32fs_geom_chk accepts volume boundaries",
          call_geom(pack_media(volume_bytes=128)) == 0 and
          call_geom(pack_media(volume_bytes=8192)) == 0)
    invalid = [
        ("null read16", {"read16": 0}),
        ("null program16", {"program16": 0}),
        ("record_size 32", {"record_size": 32}),
        ("record_size 128", {"record_size": 128}),
        ("program_unit 1", {"program_unit": 1}),
        ("program_unit 4", {"program_unit": 4}),
        ("record_shift 5", {"record_shift": 5}),
        ("record_shift 7", {"record_shift": 7}),
        ("erased_byte 0x00", {"erased_byte": 0x00}),
        ("erased_byte 0xFE", {"erased_byte": 0xFE}),
        ("rww unknown", {"rww": 0}),
        ("rww 3", {"rww": 3}),
        ("rww 255", {"rww": 255}),
        ("volume zero", {"volume_bytes": 0}),
        ("volume 64", {"volume_bytes": 64}),
        ("volume 96", {"volume_bytes": 96}),
        ("volume 192", {"volume_bytes": 192}),
        ("volume 1088", {"volume_bytes": 1088}),
        ("volume 16384", {"volume_bytes": 16384}),
        ("volume max uint32", {"volume_bytes": 0xFFFFFFFF}),
    ]
    bad = [name for name, over in invalid
           if call_geom(pack_media(**over)) != -22]
    check("rv32fs_geom_chk rejects invalid media descriptors",
          not bad, ", ".join(bad))
    fs_media = unpack_media(guest_read(
        gdb, find_symbol(ELF, "rv32fs_media"), 32))
    sd_media = unpack_media(guest_read(
        gdb, find_symbol(ELF, "rv32sd_media"), 32))
    check("QEMU media descriptors declare SAFE rww and valid geometry",
          fs_media["rww"] == 1 and sd_media["rww"] == 1 and
          fs_media["volume_bytes"] == 1024 and
          sd_media["volume_bytes"] == 4096 and
          fs_media["record_size"] == 64 and
          fs_media["program_unit"] == 2 and
          fs_media["record_shift"] == 6 and
          fs_media["erased_byte"] == 0xFF and
          sd_media["record_size"] == 64 and
          fs_media["init"] != 0 and sd_media["init"] != 0 and
          fs_media["read16"] != 0 and fs_media["program16"] != 0 and
          fs_media["erase_block"] != 0,
          f"fs={fs_media} sd={sd_media}")


def test_fs_validation(gdb, kctx_addr):
    storage = find_symbol(ELF, "_storage_start")
    sd = find_symbol(ELF, "_sd_start")
    fs_mount_addr = kctx_addr + 63
    fs_media_dev = find_symbol(ELF, "rv32fs_media")
    sd_media_dev = find_symbol(ELF, "rv32sd_media")
    fs_page_fn = find_any_symbol(ELF, "fs_page")
    fs_load_fn = find_any_symbol(ELF, "fs_load_inode")
    fs_find_fn = find_any_symbol(ELF, "fs_dir_find")
    fs_init_fn = find_any_symbol(ELF, "fs_init_media")
    fs_rd16_fn = find_any_symbol(ELF, "fs_rd16")
    fs_prog16_fn = find_any_symbol(ELF, "fs_prog16")
    fs_erase_fn = find_any_symbol(ELF, "fs_erase")
    name_addr = 0x8000D100
    out_addr = 0x8000D200

    orig_kctx = guest_read(gdb, kctx_addr, 80)
    orig_st = guest_read(gdb, storage, 1024)
    orig_sd = guest_read(gdb, sd, 4096)
    orig_init0 = guest_read(gdb, fs_media_dev + 16, 4)
    orig_init1 = guest_read(gdb, sd_media_dev + 16, 4)

    def call1_fn(fn, *args):
        prog = Asm()
        for reg, value in zip((10, 11, 12), args):
            prog.li(reg, value)
        prog.call(fn)
        prog.sw(10, 8, 0)
        return run_prog(gdb, prog, 1)[0]

    def restore_common():
        guest_write(gdb, kctx_addr, orig_kctx)
        guest_write(gdb, storage, orig_st[:192])
        guest_write(gdb, storage + 960, orig_st[960:])

    def restore_all():
        restore_common()
        guest_write(gdb, storage, orig_st)
        guest_write(gdb, sd, orig_sd)

    def make_page(kind, inode_id, idx, seq, payload=b"",
                  commit=0xA5, reserved=0xFFFF, word1_hi=0):
        h0 = commit | ((((kind << 6) | inode_id) & 0xFF) << 8)
        h1 = (idx & 0xFF) | ((word1_hi & 0xFF) << 8)
        hdr = struct.pack("<4H", h0, h1, seq & 0xFFFF, reserved)
        return hdr + payload.ljust(56, b"\x00")

    def inode_payload(size, inode_type, parent, blocks=0, spare=0):
        return struct.pack("<HBBBB", size, inode_type, parent,
                           blocks, spare).ljust(56, b"\x00")

    def write_page(page, data, base=storage):
        guest_write(gdb, base + page * 64, data)

    def set_internal():
        guest_write(gdb, fs_mount_addr, bytes([1]))

    def scan_media(which, roots):
        return call1_fn(fs_init_fn, which, roots)

    try:
        guest_write(gdb, fs_media_dev + 16, bytes(4))
        guest_write(gdb, sd_media_dev + 16, bytes(4))

        set_internal()
        check("fs_rd16 rejects unaligned/out-of-range seam offsets",
              call1_fn(fs_rd16_fn, 1023, out_addr) == -2 and
              call1_fn(fs_rd16_fn, 1024, out_addr) == -2 and
              call1_fn(fs_rd16_fn, 1022, out_addr) == 0 and
              guest_read(gdb, out_addr, 2) == orig_st[1022:1024])
        r1 = call1_fn(fs_prog16_fn, 1, 0x1234)
        r2 = call1_fn(fs_prog16_fn, 1023, 0x1234)
        r3 = call1_fn(fs_prog16_fn, 1024, 0x1234)
        same = guest_read(gdb, storage, 1024) == orig_st
        check("fs_prog16 rejects odd/out-of-range seam offsets",
              r1 == -2 and r2 == -2 and r3 == -2 and same,
              f"r={r1},{r2},{r3} same={same}")
        check("fs_prog16 accepts aligned in-range seam offset",
              call1_fn(fs_prog16_fn, 1022,
                       int.from_bytes(orig_st[1022:1024], "little")) == 0)
        er = call1_fn(fs_erase_fn, 16)
        esame = guest_read(gdb, storage, 1024) == orig_st
        check("fs_erase rejects out-of-range seam page",
              er == -2 and esame, f"r={er} same={esame}")
        check("fs_page reads blank page as state 2",
              call1_fn(fs_page_fn, 15) == 2)
        write_page(15, make_page(2, 40, 0, 7,
                                 inode_payload(0, 1, 1)))
        check("fs_page accepts valid INODE record",
              call1_fn(fs_page_fn, 15) == 1)
        write_page(15, make_page(3, 40, 15, 1, b"\x00" * 56))
        check("fs_page accepts valid DATA record",
              call1_fn(fs_page_fn, 15) == 1)
        page_cases = [
            ("bad commit", make_page(2, 40, 0, 1, b"", commit=0xA4)),
            ("reserved word1 high byte",
             make_page(2, 40, 0, 1, b"", word1_hi=1)),
            ("reserved word3 zero",
             make_page(2, 40, 0, 1, b"", reserved=0)),
            ("reserved word3 altered",
             make_page(2, 40, 0, 1, b"", reserved=0xFFFE)),
            ("kind zero", make_page(0, 3, 0, 1, b"")),
            ("SUPER nonzero id", make_page(1, 1, 0, 1, b"")),
            ("non-DATA nonzero idx", make_page(2, 40, 1, 1, b"")),
            ("DATA idx out of range", make_page(3, 40, 16, 1, b"")),
            ("partial blank payload",
             b"\xFF" * 8 + bytes([0]) + b"\xFF" * 55),
        ]
        bad = []
        for name, data in page_cases:
            write_page(15, data)
            if call1_fn(fs_page_fn, 15) != 0:
                bad.append(name)
        check("fs_page rejects malformed nonblank records",
              not bad, ", ".join(bad))
        check("fs_page rejects out-of-range page",
              call1_fn(fs_page_fn, 16) == 0)
        restore_common()

        set_internal()
        inode_cases = [
            ("valid file", inode_payload(1024, 1, 1), 0),
            ("valid dir", inode_payload(0, 2, 1), 0),
            ("file too large", inode_payload(1025, 1, 1), -5),
            ("dir nonzero size", inode_payload(1, 2, 1), -5),
            ("type zero", inode_payload(0, 0, 1), -5),
            ("type 3", inode_payload(0, 3, 1), -5),
            ("parent zero", inode_payload(0, 1, 0), -5),
            ("parent 64", inode_payload(0, 1, 64), -5),
            ("blocks nonzero", inode_payload(0, 1, 1, blocks=1), -5),
            ("spare nonzero", inode_payload(0, 1, 1, spare=1), -5),
        ]
        bad = []
        for name, payload, expected in inode_cases:
            write_page(15, make_page(2, 40, 0, 1, payload))
            got = call1_fn(fs_load_fn, 40)
            if got != expected:
                bad.append(f"{name}={got}")
        check("fs_load_inode validates metadata fields",
              not bad, ", ".join(bad))
        write_page(15, b"\xFF" * 64)
        check("fs_load_inode reports missing inode",
              call1_fn(fs_load_fn, 40) == -2)
        restore_common()

        guest_write(gdb, name_addr, b"abc\x00")
        for name, meta in [("bit7", 0x80), ("zero id", 0x40)]:
            payload = b"abc\x00\x00\x00\x00" + bytes([meta]) + bytes(48)
            write_page(15, make_page(3, 1, 0, 1, payload))
            check(f"fs_dir_find rejects malformed dirent {name}",
                  call1_fn(fs_find_fn, 1, name_addr, -1) == -5)
        valid_payload = b"abc\x00\x00\x00\x00" + bytes([0x41]) + bytes(48)
        write_page(15, make_page(3, 1, 0, 1, valid_payload))
        check("fs_dir_find accepts valid nonempty dirent",
              call1_fn(fs_find_fn, 1, name_addr, -1) == 1 and
              call1_fn(fs_find_fn, 1, name_addr, 0) == 0x41)
        restore_common()

        check("fs_init_media accepts existing internal media",
              scan_media(0, 2) == 0)
        check("fs_init_media preserves existing media bytes",
              guest_read(gdb, storage, 1024) == orig_st)
        restore_common()
        check("fs_init_media accepts existing SD media",
              scan_media(1, 1) == 0)
        check("fs_init_media preserves existing SD bytes",
              guest_read(gdb, sd, 4096) == orig_sd)

        restore_common()
        bad_super = bytearray(orig_st)
        bad_super[8:12] = b"BAD!"
        guest_write(gdb, storage, bytes(bad_super))
        check("fs_init_media rejects bad SUPER payload",
              scan_media(0, 2) == -5 and
              guest_read(gdb, storage, 1024) == bytes(bad_super))

        restore_common()
        write_page(0, b"\xFF" * 64)
        missing_super = bytearray(orig_st)
        missing_super[0:64] = b"\xFF" * 64
        check("fs_init_media rejects nonblank media without SUPER",
              scan_media(0, 2) == -5 and
              guest_read(gdb, storage, 1024) == bytes(missing_super))

        restore_common()
        write_page(1, b"\xFF" * 64)
        missing_root = bytearray(orig_st)
        missing_root[64:128] = b"\xFF" * 64
        check("fs_init_media rejects missing root inode",
              scan_media(0, 2) == -5 and
              guest_read(gdb, storage, 1024) == bytes(missing_root))

        restore_common()
        bad_root = bytearray(orig_st)
        bad_root[64 + 8 + 2] = 1
        guest_write(gdb, storage, bytes(bad_root))
        check("fs_init_media rejects root inode wrong type",
              scan_media(0, 2) == -5)

        restore_common()
        bad_root = bytearray(orig_st)
        bad_root[64 + 8 + 3] = 2
        guest_write(gdb, storage, bytes(bad_root))
        check("fs_init_media rejects root inode wrong parent",
              scan_media(0, 2) == -5)

        restore_common()
        bad_root = bytearray(orig_st)
        bad_root[64 + 8] = 1
        guest_write(gdb, storage, bytes(bad_root))
        check("fs_init_media rejects root dir nonzero size",
              scan_media(0, 2) == -5)

        restore_common()
        write_page(15, make_page(0, 3, 0, 1, b"", commit=0))
        stray = bytearray(orig_st)
        stray[960:1024] = make_page(0, 3, 0, 1, b"", commit=0)
        check("fs_init_media ignores stray invalid page",
              scan_media(0, 2) == 0 and
              guest_read(gdb, storage, 1024) == bytes(stray))
        restore_common()

        guest_write(gdb, storage, b"\xFF" * 1024)
        check("fs_init_media formats blank internal media",
              scan_media(0, 2) == 0)
        page0 = guest_read(gdb, storage, 12)
        check("blank internal format writes SUPER VFS1",
              page0[0] == 0xA5 and page0[8:12] == b"VFS1")
        check("formatted internal media mounts again",
              scan_media(0, 2) == 0)
        restore_all()

        guest_write(gdb, storage, b"\xFF" * 1024)
        guest_write(gdb, storage + 1000, b"\x00")
        check("fs_init_media rejects partially blank media",
              scan_media(0, 2) == -5 and
              guest_read(gdb, storage, 1024) ==
              b"\xFF" * 1000 + b"\x00" + b"\xFF" * 23)
        restore_all()

        guest_write(gdb, sd, b"\xFF" * 4096)
        check("fs_init_media formats blank SD media",
              scan_media(1, 1) == 0)
        sd0 = guest_read(gdb, sd, 12)
        check("blank SD format writes SUPER VFS1",
              sd0[0] == 0xA5 and sd0[8:12] == b"VFS1")
    finally:
        restore_all()
        guest_write(gdb, fs_media_dev + 16, orig_init0)
        guest_write(gdb, sd_media_dev + 16, orig_init1)


def test_main_session():
    s = boot_session()
    gdb = None
    try:
        check("boot prompt has no banner",
              s.ser.text() == PROMPT, f"got={s.ser.text()!r}")
        gdb = s.connect_gdb()
        gdb.pause()
        gdb.resume()

        kctx_addr, kctx_size = find_symbol_info(ELF, "kctx")
        uctx_addr, uctx_size = find_symbol_info(ELF, "uctx")
        stack_bottom, _ = find_symbol_info(ELF, "_stack_bottom")
        stack_top, _ = find_symbol_info(ELF, "_stack_top")
        proc_start, _ = find_symbol_info(ELF, "_proc_start")
        proc_end, _ = find_symbol_info(ELF, "_proc_end")
        istack_bottom, _ = find_symbol_info(ELF, "_istack_bottom")
        istack_top, _ = find_symbol_info(ELF, "_istack_top")
        kernel_start, _ = find_symbol_info(ELF, "_kernel_start")
        kernel_end, _ = find_symbol_info(ELF, "_kernel_end")
        bss_start, _ = find_symbol_info(ELF, "_bss_start")
        bss_end, _ = find_symbol_info(ELF, "_bss_end")
        check("context struct sizes",
              kctx_size == 80 and uctx_size == 356,
              f"kctx={kctx_size} uctx={uctx_size}")
        check("proc/stack/uctx layout boundaries",
              uctx_addr == proc_start == stack_bottom and
              stack_bottom + 236 == stack_top and
              stack_top < proc_end and
              proc_end - proc_start == 356 and
              uctx_addr + uctx_size == proc_end,
              f"U {proc_start:#x}..{proc_end:#x} top={stack_top:#x}")
        check("kernel/istack/bss layout boundaries",
              kernel_start == istack_bottom and
              istack_top - istack_bottom == 76 and
              bss_start == istack_top and
              kctx_addr == bss_start and
              kctx_addr + kctx_size == kernel_end and
              bss_end == kernel_end and
              kernel_end - kernel_start == 156,
              f"K {kernel_start:#x}..{kernel_end:#x} "
              f"kctx={kctx_addr:#x} bss={bss_start:#x}")

        procs_addr = kctx_addr + 12
        open_state_addr = procs_addr + 8
        irq_count_addr = kctx_addr + 78
        gdb.pause()
        try:
            slot_states = [gdb.read_bytes(procs_addr + pid * 20 + 5, 1)[0]
                           for pid in range(2)]
        finally:
            gdb.resume()
        check("process slots initialized",
              slot_states == [2, 0], f"states={slot_states}")

        def gdb_read16(addr):
            gdb.pause()
            try:
                return int.from_bytes(gdb.read_bytes(addr, 2), "little")
            finally:
                gdb.resume()

        gpio = GpioProbe(gdb, kctx_addr + 4)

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

        gpio_check("qemu gpio store reset state",
                   [(2, gpio.MODE, 0), (2, gpio.OUT, 0), (2, gpio.IN, 0),
                    (13, gpio.MODE, 0), (13, gpio.OUT, 0),
                    (15, gpio.MODE, 0), (15, gpio.OUT, 0),
                    (7, gpio.MODE, 0), (7, gpio.OUT, 0), (7, gpio.IN, 0)])

        sh, raw, _state = make_shell(s)

        sh("echo 1 to gpio2", "echo 1 > /dev/gpio2", "")
        sh("cat gpio2 reads 1", "cat /dev/gpio2", "1\r\n")
        gpio_check("qemu gpio2 registers after echo 1",
                   [(2, gpio.MODE, 1), (2, gpio.OUT, 1), (2, gpio.IN, 0),
                    (3, gpio.MODE, 0), (3, gpio.OUT, 0)])
        sh("echo 0 to gpio2", "echo 0 > /dev/gpio2", "")
        sh("cat gpio2 reads 0", "cat /dev/gpio2", "0\r\n")
        sh("cat < gpio2 reads 0", "cat < /dev/gpio2", "0\r\n")
        gpio_check("qemu gpio2 registers after echo 0",
                   [(2, gpio.MODE, 1), (2, gpio.OUT, 0)])
        sh("echo 1 to gpio15", "echo 1 > /dev/gpio15", "")
        sh("cat gpio15 reads 1", "cat /dev/gpio15", "1\r\n")
        gpio_check("qemu gpio15 registers isolate gpio2",
                   [(15, gpio.MODE, 1), (15, gpio.OUT, 1), (2, gpio.OUT, 0)])
        sh("echo 1 to gpio13", "echo 1 > /dev/gpio13", "")
        sh("cat /dev/gpio13 reads 1", "cat /dev/gpio13", "1\r\n")
        sh("cat < /dev/gpio13 reads 1", "cat < /dev/gpio13", "1\r\n")
        sh("echo 0 to gpio2 absolute", "echo 0 > /dev/gpio2", "")
        sh("cat /dev/gpio2 reads 0", "cat /dev/gpio2", "0\r\n")
        gpio_check("qemu gpio13/2 registers",
                   [(13, gpio.MODE, 1), (13, gpio.OUT, 1),
                    (15, gpio.OUT, 1), (2, gpio.OUT, 0)])

        gdb.pause()
        try:
            gpio.write(7, gpio.MODE, 0)
            gpio.write(7, gpio.IN, 1)
        finally:
            gdb.resume()
        sh("gpio7 external input high", "cat /dev/gpio7", "1\r\n")
        gdb.pause()
        try:
            gpio.write(7, gpio.IN, 0)
        finally:
            gdb.resume()
        sh("gpio7 external input low", "cat < /dev/gpio7", "0\r\n")
        gpio_check("qemu gpio7 input registers",
                   [(7, gpio.MODE, 0), (7, gpio.OUT, 0), (7, gpio.IN, 0)])

        test_pointer_validation(gdb, kctx_addr, uctx_addr)
        test_syscall_validation(gdb, kctx_addr, uctx_addr)
        test_fs_geometry(gdb)
        test_fs_validation(gdb, kctx_addr)

        sh("setup fd exhaustion file", "echo abc > /home/a", "")
        gdb.pause()
        try:
            gdb.write_bytes(uctx_addr + 260, b"/home/a\0")
            gdb.write_bytes(open_state_addr,
                            bytes([0, 1, 0x80]) * 4)
        finally:
            gdb.resume()
        sys_open = find_symbol(ELF, "sys_open")

        def call_open(addr, flags):
            prog = Asm()
            prog.li(10, addr)
            prog.li(11, flags)
            prog.call(sys_open)
            prog.sw(10, 8, 0)
            prog.loop_pc = prog.end_loop()
            return run_scratch(gdb, prog, 1)[0]

        check("sys_open fd exhaustion prevents truncation",
              call_open(uctx_addr + 260, 4) == -28)
        gdb.pause()
        try:
            gdb.write_bytes(uctx_addr + 260, b"/home/leak\0")
        finally:
            gdb.resume()
        check("sys_open fd exhaustion prevents create",
              call_open(uctx_addr + 260, 3) == -28)
        gdb.pause()
        try:
            gdb.write_bytes(open_state_addr, bytes(12))
        finally:
            gdb.resume()
        sh("file preserved after failed truncate", "cat /home/a", "abc\r\n")
        sh("file not created after failed create",
           "ls -l /home/leak", "not found\r\n")
        sh("rm fd test file", "rm /home/a", "")

        sh("setup open file", "echo hold > /home/hold", "")
        gdb.pause()
        try:
            gdb.write_bytes(uctx_addr + 260, b"/home/hold\0")
        finally:
            gdb.resume()
        check("direct sys_open opens held file",
              call_open(uctx_addr + 260, 0) == 2)
        sh("rm open file reports busy", "rm /home/hold", "busy\r\n")
        sh("cat open file still reads", "cat /home/hold", "hold\r\n")
        sh("mv open file allowed", "mv /home/hold /home/h2", "")
        sh("cat renamed open file", "cat /home/h2", "hold\r\n")
        sh("rm renamed open file busy", "rm /home/h2", "busy\r\n")
        gdb.pause()
        try:
            gdb.write_bytes(open_state_addr, bytes(12))
        finally:
            gdb.resume()
        sh("rm works after fd cleared", "rm /home/h2", "")
        sh("removed file gone", "cat /home/h2", "not found\r\n")

        irq_count = gdb_read16(irq_count_addr)
        check("timer IRQ flag fires", irq_count > 0,
              f"irq_count={irq_count}")

        gdb.pause()
        try:
            gdb.write_bytes(procs_addr + 3, b"\x10")
            gdb.write_bytes(procs_addr + 4, b"\x10")
        finally:
            gdb.resume()
        sh("shell runs while TERM blocked", "echo blocked", "blocked\r\n")
        gdb.pause()
        try:
            pending = gdb.read_bytes(procs_addr + 3, 1)[0]
            state = gdb.read_bytes(procs_addr + 5, 1)[0]
        finally:
            gdb.resume()
        check("signal blocked TERM deferred",
              pending == 0x10 and state == 2,
              f"pending={pending:#x} state={state}")
        gdb.pause()
        try:
            gdb.write_bytes(procs_addr + 4, b"\x00")
        finally:
            gdb.resume()
        s.ser.sock.sendall(b"echo dying\n")
        time.sleep(0.5)
        gdb.pause()
        try:
            pending = gdb.read_bytes(procs_addr + 3, 1)[0]
            state = gdb.read_bytes(procs_addr + 5, 1)[0]
            status = gdb.read_bytes(procs_addr + 6, 1)[0]
        finally:
            gdb.resume()
        check("signal TERM kills shell process",
              pending == 0 and state == 4 and status == 128 + 4,
              f"pending={pending} state={state} status={status}")
    finally:
        if gdb is not None:
            try:
                gdb.close()
            except Exception:
                pass
        s.close()


_runtime_probe_cache = None


def test_runtime_probes():
    global _runtime_probe_cache
    s = boot_session()
    gdb = None
    try:
        sh, _raw, _state = make_shell(s)
        gdb = s.connect_gdb()
        shell_bottom, _ = find_symbol_info(ELF, "_stack_bottom")
        shell_top, _ = find_symbol_info(ELF, "_stack_top")
        istack_bottom, _ = find_symbol_info(ELF, "_istack_bottom")
        istack_top, _ = find_symbol_info(ELF, "_istack_top")

        def sp_from_regs(regs):
            return int.from_bytes(regs[8:12], "little")

        marker = 0xA5
        gdb.pause()
        try:
            sp0 = sp_from_regs(gdb.get_regs())
            check("runtime probe starts on shell stack",
                  shell_bottom < sp0 <= shell_top,
                  f"sp={sp0:#x} stack={shell_bottom:#x}..{shell_top:#x}")
            if not (shell_bottom < sp0 <= shell_top):
                return
            gdb.write_bytes(shell_bottom, bytes([marker]) * (sp0 - shell_bottom))
            gdb.write_bytes(istack_bottom,
                            bytes([marker]) * (istack_top - istack_bottom))
        finally:
            gdb.resume()

        sh("probe workload ls long", "ls -l /dev", LS_DEV_LONG)
        sh("probe workload write file", "echo probe > /home/p", "")
        sh("probe workload read file", "cat /home/p", "probe\r\n")
        sh("probe workload pipeline", "echo hi | cat -n | cat", "1\thi\r\n")
        sh("probe workload ps", "ps", "0 R\r\n1 U\r\n")
        sh("probe workload ls home", "ls /home", "p  \r\n")
        sh("probe workload rm file", "rm /home/p", "")
        sh("probe workload mkdir", "mkdir /home/d", "")
        sh("probe workload gpio", "echo 1 > /dev/gpio2", "")
        sh("probe workload gpio read", "cat /dev/gpio2", "1\r\n")
        sh("probe workload rmdir", "rmdir /home/d", "")
        time.sleep(0.05)

        gdb.pause()
        try:
            sp1 = sp_from_regs(gdb.get_regs())
            shell_data = gdb.read_bytes(shell_bottom, sp0 - shell_bottom)
            istack_data = gdb.read_bytes(istack_bottom,
                                         istack_top - istack_bottom)
        finally:
            gdb.resume()

        lowest_shell = None
        for index, byte in enumerate(shell_data):
            if byte != marker:
                lowest_shell = shell_bottom + index
                break
        deepest_shell = lowest_shell if lowest_shell is not None else sp0
        shell_high = shell_top - deepest_shell
        lowest_istack = None
        for index, byte in enumerate(istack_data):
            if byte != marker:
                lowest_istack = istack_bottom + index
                break
        istack_high = 0 if lowest_istack is None else istack_top - lowest_istack

        check("runtime shell stack high-water fits 236 B stack",
              0 < shell_high <= 236 and marker in shell_data,
              f"high={shell_high} sp0={sp0:#x} sp1={sp1:#x} "
              f"deepest={deepest_shell:#x}")
        check("runtime interrupt stack high-water fits 76 B stack",
              40 <= istack_high <= 76,
              f"high={istack_high} deepest={lowest_istack}")
        _runtime_probe_cache = {
            "shell_high": shell_high,
            "shell_sp0": sp0,
            "shell_sp1": sp1,
            "shell_deepest": deepest_shell,
            "istack_high": istack_high,
            "istack_deepest": lowest_istack,
        }
        print(f"  Runtime QEMU probe: shell stack {shell_high}/236 B, "
              f"istack {istack_high}/76 B")
    finally:
        if gdb is not None:
            try:
                gdb.close()
            except Exception:
                pass
        s.close()


def test_scheduler_session():
    s = boot_session()
    gdb = None
    try:
        sh, _raw, _state = make_shell(s)
        gdb = s.connect_gdb()
        kctx_addr = find_symbol(ELF, "kctx")
        procs_addr = kctx_addr + 12
        proc_set_state_fn = find_any_symbol(ELF, "proc_set_state")
        sched_fn = find_symbol(ELF, "sched")
        proc_kill_fn = find_symbol(ELF, "proc_kill")
        con_read_fn = find_any_symbol(ELF, "con_read")
        buf_addr = 0x8000D200
        orig_kctx = guest_read(gdb, kctx_addr, 80)
        proc_names = ("cwd", "sp4", "pending", "blocked", "state", "status",
                      "parent")

        def proc_bytes(pid, **over):
            base = 12 + pid * 20
            vals = list(struct.unpack_from("<HBBBBBB", orig_kctx, base))
            for key, value in over.items():
                vals[proc_names.index(key)] = value
            return struct.pack("<HBBBBBB", *vals) + orig_kctx[base + 8:base + 20]

        def make_kctx(p0, p1, current, fg, need_sched=0):
            data = bytearray(orig_kctx)
            data[12:32] = p0
            data[32:52] = p1
            data[52] = need_sched
            data[53] = current
            data[55] = fg
            return bytes(data)

        def make_prog(fn, args, irq_safe=False):
            prog = Asm()
            for reg, value in zip((10, 11, 12), args):
                prog.li(reg, value)
            if irq_safe:
                prog.irq_off()
            prog.call(fn)
            if irq_safe:
                prog.irq_on()
            prog.loop_pc = prog.end_loop()
            return prog

        def reg_word(regs, reg):
            return int.from_bytes(regs[reg * 4:reg * 4 + 4], "little")

        def restore_after_scratch(saved, patched):
            gdb.write_bytes(kctx_addr, orig_kctx)
            gdb.remove_breakpoint(patched)
            gdb._send(b"G" + saved.hex().encode())
            if gdb._recv() != b"OK":
                raise RuntimeError("gdb register restore failed")
            gdb.halted = False
            gdb._send(b"c")

        def normal_call(patched, fn, args):
            gdb.pause()
            gdb.write_bytes(kctx_addr, patched)
            prog = make_prog(fn, args, irq_safe=True)
            saved = launch_scratch(gdb, prog, 1, resume=False)
            gdb.resume()
            vals = wait_scratch(gdb, prog, saved, 1, resume=False)
            after = gdb.read_bytes(kctx_addr, 80)
            gdb.write_bytes(kctx_addr, orig_kctx)
            gdb.resume()
            return signed32(vals[0]), after

        def breakpoint_call(patched, fn, args, bp_addr, serial_byte=None):
            gdb.pause()
            gdb.write_bytes(kctx_addr, patched)
            prog = make_prog(fn, args)
            saved = launch_scratch(gdb, prog, 1, resume=False)
            if serial_byte is not None:
                s.ser.sock.sendall(bytes([serial_byte]))
                time.sleep(0.05)
            gdb.set_breakpoint(bp_addr)
            try:
                gdb.continue_until_stop()
                return saved, gdb.get_regs()
            except Exception:
                restore_after_scratch(saved, bp_addr)
                raise

        def restore_breakpoint(saved, regs, bp_addr):
            after = gdb.read_bytes(kctx_addr, 80)
            gdb.write_bytes(kctx_addr, orig_kctx)
            gdb.remove_breakpoint(bp_addr)
            gdb._send(b"G" + saved.hex().encode())
            if gdb._recv() != b"OK":
                raise RuntimeError("gdb register restore failed")
            gdb.halted = False
            gdb._send(b"c")
            return after, regs

        p0_run = proc_bytes(0, pending=0, blocked=0, state=2, status=0,
                            parent=0xFF)
        p1_unused = proc_bytes(1, pending=0, blocked=0, state=0, status=0,
                               parent=0xFF)

        masked = make_kctx(
            proc_bytes(0, pending=0x10, blocked=0x10, state=2, status=0,
                       parent=0xFF),
            p1_unused, 0, 0)
        _, after = normal_call(masked, sched_fn, [0])
        check("blocked TERM leaves process running",
              after[12 + 5] == 2 and after[12 + 3] == 0x10 and
              after[12 + 4] == 0x10,
              f"state={after[12 + 5]} pending={after[12 + 3]:#x} "
              f"blocked={after[12 + 4]:#x}")

        for label, signo, blocked, state, status in [
                ("SIGKILL bypasses blocked mask", 0x08, 0xFF, 4, 131),
                ("pending TERM exits current", 0x10, 0, 4, 132),
                ("pending TSTP stops current", 0x20, 0, 3, 5)]:
            patched = make_kctx(
                proc_bytes(0, pending=signo, blocked=blocked, state=2,
                           status=0, parent=0xFF),
                p1_unused, 0, 0)
            saved, regs = breakpoint_call(patched, sched_fn, [0],
                                          proc_set_state_fn)
            after, regs = restore_breakpoint(saved, regs, proc_set_state_fn)
            ok = (reg_word(regs, 32) == proc_set_state_fn and
                  reg_word(regs, 10) == procs_addr and
                  reg_word(regs, 11) == state and
                  reg_word(regs, 12) == status and
                  after[12 + 3] == 0 and after[12 + 5] == 2)
            check(label, ok,
                  f"pc={reg_word(regs, 32):#x} "
                  f"args={reg_word(regs, 10):#x},"
                  f"{reg_word(regs, 11)},{reg_word(regs, 12)} "
                  f"pending={after[12 + 3]:#x} state={after[12 + 5]}")

        stopped_cont = make_kctx(
            p0_run,
            proc_bytes(1, pending=0x60, blocked=0, state=3, status=5,
                       parent=0xFF),
            0, 0)
        _, after = normal_call(stopped_cont, sched_fn, [0])
        check("pending CONT resumes STOPPED process and clears mask",
              after[32 + 5] == 1 and after[32 + 3] == 0,
              f"state={after[32 + 5]} pending={after[32 + 3]:#x}")

        fg_pat = make_kctx(
            p0_run,
            proc_bytes(1, pending=0, blocked=0, state=2, status=0,
                       parent=0xFF),
            1, 1)
        _, after = normal_call(fg_pat, proc_set_state_fn,
                                [procs_addr + 20, 4, 9])
        check("ZOMBIE foreground process clears fg_pid",
              after[32 + 5] == 4 and after[32 + 6] == 9 and
              after[55] == 0,
              f"state={after[32 + 5]} status={after[32 + 6]} "
              f"fg={after[55]}")

        bg_pat = make_kctx(
            proc_bytes(0, pending=0, blocked=0, state=2, status=0,
                       parent=0xFF),
            proc_bytes(1, pending=0, blocked=0, state=3, status=5,
                       parent=0xFF),
            0, 1)
        _, after = normal_call(bg_pat, proc_set_state_fn,
                                [procs_addr, 4, 7])
        check("ZOMBIE background process preserves fg_pid",
              after[12 + 5] == 4 and after[12 + 6] == 7 and
              after[55] == 1,
              f"state={after[12 + 5]} status={after[12 + 6]} "
              f"fg={after[55]}")

        mismatch = make_kctx(p0_run, p1_unused, 1, 0)
        saved, regs = breakpoint_call(mismatch, con_read_fn,
                                      [buf_addr, 1], sched_fn)
        after, regs = restore_breakpoint(saved, regs, sched_fn)
        check("con_read schedules when current pid is not foreground",
              reg_word(regs, 32) == sched_fn and
              reg_word(regs, 10) == 1 and
              after[53] == 1 and after[55] == 0 and
              after[12:52] == orig_kctx[12:52],
              f"pc={reg_word(regs, 32):#x} arg={reg_word(regs, 10)} "
              f"cur={after[53]} fg={after[55]}")

        for label, byte, sig in [("Ctrl+C maps to SIGINT", 3, 1),
                                 ("Ctrl+Z maps to SIGTSTP", 26, 5)]:
            patched = make_kctx(p0_run, p1_unused, 0, 0)
            saved, regs = breakpoint_call(patched, con_read_fn,
                                          [buf_addr, 1], proc_kill_fn,
                                          serial_byte=byte)
            after, regs = restore_breakpoint(saved, regs, proc_kill_fn)
            ok = (reg_word(regs, 32) == proc_kill_fn and
                  reg_word(regs, 10) == 0 and
                  reg_word(regs, 11) == sig and
                  after[53] == 0 and after[55] == 0 and
                  after[12:52] == orig_kctx[12:52])
            check(label, ok,
                  f"pc={reg_word(regs, 32):#x} "
                  f"args={reg_word(regs, 10)},{reg_word(regs, 11)} "
                  f"cur={after[53]} fg={after[55]}")

        sh("scheduler tests preserve live shell", "echo alive", "alive\r\n")
    finally:
        if gdb is not None:
            try:
                gdb.close()
            except Exception:
                pass
        s.close()


def test_shell_session():
    s = boot_session()
    try:
        sh, raw, _state = make_shell(s)

        sh("ls root", "ls", "dev/  home/  etc/  sd0/  \r\n")
        sh("ls -l root", "ls -l",
           "dir dev/\r\ndir home/\r\ndir etc/\r\ndir sd0/\r\n")
        sh("pwd root", "pwd", "/\r\n")
        sh("ls absolute root", "ls /", "dev/  home/  etc/  sd0/  \r\n")
        sh("ls dev entries", "ls /dev", LS_DEV)
        sh("ls -l dev entries", "ls -l /dev", LS_DEV_LONG)
        sh("ls -l dev node", "ls -l /dev/gpio2", "0 /dev/gpio2\r\n")
        sh("ls dev node as dir", "ls /dev/gpio2", "not found\r\n")
        sh("ls -l missing dev entry", "ls -l /dev/nope", "not found\r\n")
        sh("ls home empty", "ls /home", "\r\n")
        sh("ls etc empty", "ls /etc", "\r\n")
        sh("ls sd0 empty", "ls /sd0", "\r\n")
        sh("ls -l sd0 empty", "ls -l /sd0", "")
        sh("ls -l missing path", "ls -l /nosuch", "not found\r\n")

        sh("empty line prompt", "", "")
        raw("esc CSI swallowed", b"\x1b[Aecho ok\n", "echo ok\r\nok\r\n")
        raw("esc non-CSI swallowed", b"\x1bxecho ok2\n", "echo ok2\r\nok2\r\n")
        raw("esc SS3 swallowed", b"\x1bOPecho ok3\n", "echo ok3\r\nok3\r\n")
        raw("backspace edits input", b"ecX\x7fho hi\n",
            "ecX\x08 \x08ho hi\r\nhi\r\n")
        raw("backspace on empty ignored", b"\x7fecho b\n",
            "echo b\r\nb\r\n")
        raw("tab ignored", b"echo\thi\n", "echohi\r\ninvalid op\r\n")
        raw("line input truncates at 31 chars",
            b"echo 12345678901234567890123456789\n",
            "echo 12345678901234567890123456\r\n"
            "12345678901234567890123456\r\n")

        sh("echo no args", "echo", "\r\n")
        sh("echo words", "echo hello world", "hello world\r\n")
        sh("echo literal quotes", "echo \"\"", "\"\"\r\n")
        sh("echo creates file", "echo abc > /home/a", "")
        sh("ls -l sized file", "ls -l /home/a", "5 /home/a\r\n")
        sh("cat file", "cat /home/a", "abc\r\n")
        sh("cat -n file", "cat -n /home/a", "1\tabc\r\n")
        sh("cat stdin redirect", "cat < /home/a", "abc\r\n")
        sh("echo -x hex stdin", "echo -x < /home/a", "6162630d0a\r\n")
        sh("echo -x redirects to file", "echo -x > /home/hex < /home/a", "")
        sh("ls hex file size", "ls -l /home/hex", "12 /home/hex\r\n")
        sh("cat hex file", "cat /home/hex", "6162630d0a\r\n")
        sh("echo redirect writes CRLF", "echo > /home/empty", "")
        sh("ls empty echo size", "ls -l /home/empty", "2 /home/empty\r\n")
        sh("cat empty echo file", "cat /home/empty", "\r\n")
        sh("cat -n empty echo file", "cat -n /home/empty", "1\t\r\n")
        sh("bare redirect creates empty file", "> /home/e0", "")
        sh("ls bare redirect size", "ls -l /home/e0", "0 /home/e0\r\n")
        sh("cat multiple missing first",
           "cat /home/nope /home/a", "not found\r\nabc\r\n")
        sh("cat multiple missing last",
           "cat /home/a /home/nope", "abc\r\nnot found\r\n")
        sh("cp copies file", "cp /home/a /home/b", "")
        sh("ls -l copy", "ls -l /home/b", "5 /home/b\r\n")
        sh("cat copy", "cat /home/b", "abc\r\n")
        sh("cp missing source", "cp /home/nope /home/c", "not found\r\n")
        sh("cp usage one arg", "cp /home/a", "usage: cp\r\n")
        sh("cp usage no args", "cp", "usage: cp\r\n")
        sh("rm multiple operands", "rm /home/e0 /home/nope", "not found\r\n")
        sh("ls removed file", "ls -l /home/e0", "not found\r\n")
        sh("rm usage", "rm", "usage: rm\r\n")
        sh("rm temp files 1", "rm /home/a /home/b /home/empty", "")
        sh("rm temp files 2", "rm /home/hex", "")
        sh("ls home clean", "ls /home", "\r\n")

        sh("pipeline echo to cat", "echo hi | cat", "hi\r\n")
        sh("pipeline cat -n", "echo hi | cat -n", "1\thi\r\n")
        sh("pipeline three stages", "echo hi | cat -n | cat", "1\thi\r\n")
        sh("pipe truncates to 16 bytes", "ls /dev | cat",
           "gpio0  gpio1  gp\r\n")
        sh("ps output", "ps", "0 R\r\n1 U\r\n")
        sh("ps pipeline", "ps | cat", "0 R\r\n1 U\r\n")
        sh("echo to ttyS0", "echo tty > /dev/ttyS0", "tty\r\n")
        sh("echo to ttyS1 unavailable", "echo x > /dev/ttyS1",
           "not available\r\n")

        sh("echo file for redirection", "echo abc > /home/f", "")
        sh("pipeline input override", "echo hi | cat < /home/f", "abc\r\n")
        sh("pipeline output file", "echo a | cat > /home/g", "")
        sh("cat pipeline output", "cat /home/g", "a\r\n")
        sh("multiple output redirs", "echo a > /home/f > /home/g", "")
        sh("first output truncated empty", "ls -l /home/f", "0 /home/f\r\n")
        sh("second output gets data", "cat /home/g", "a\r\n")
        sh("echo missing redirect file", "echo 1 >", "usage: echo\r\n")
        sh("echo ignores input redirect", "echo 1 < /home/f", "1\r\n")
        sh("echo file then pipe", "echo a > /home/f | cat", "")
        sh("file data after pipe", "cat /home/f", "a\r\n")
        sh("empty pipeline left", "| cat", "")
        sh("empty pipeline right", "echo a |", "")
        sh("bare redirect operators", ">", "usage: \r\n")
        sh("bare input operator", "<", "usage: \r\n")
        sh("missing input fails parse",
           "echo a < /home/nope > /home/l3", "not found\r\n")
        sh("failed parse creates no file", "ls -l /home/l3", "not found\r\n")
        sh("semicolon literal spaced", "echo a ; echo b", "a ; echo b\r\n")
        sh("semicolon literal attached", "echo a; echo b", "a; echo b\r\n")
        sh("semicolon trailing", "echo a ;", "a ;\r\n")

        sh("root mount readonly write", "echo x > /bad", "not available\r\n")
        sh("root mount readonly mkdir", "mkdir /bad", "not available\r\n")
        sh("dev mount readonly write", "echo x > /dev/bad",
           "not available\r\n")
        sh("dev mount readonly mkdir", "mkdir /dev/bad", "not available\r\n")
        sh("rm device node rejected", "rm /dev/gpio2", "not found\r\n")
        sh("rmdir root rejected", "rmdir /", "not found\r\n")
        sh("rmdir dev rejected", "rmdir /dev", "not found\r\n")
        sh("rmdir mount root rejected", "rmdir /home", "not found\r\n")
        sh("mount root noop", "mount /", "")
        sh("mount dev noop", "mount /dev", "")
        sh("umount root busy", "umount /", "busy\r\n")
        sh("umount dev busy", "umount /dev", "busy\r\n")
        sh("inactive tmp ls", "ls /tmp", "not found\r\n")
        sh("inactive tmp cd", "cd /tmp", "not found\r\n")
        sh("inactive tmp mkdir", "mkdir /tmp", "not available\r\n")
        sh("inactive tmp mount", "mount /tmp", "not found\r\n")
        sh("inactive tmp umount", "umount /tmp", "not found\r\n")

        for cmd in [
            "touch /home/x", "clear", "wc /home/f", "stat /home/f",
            "head /home/f", "tail /home/f", "od /home/f",
            "dd if=/home/f of=/home/b", "grep a /home/f", "exit",
        ]:
            sh("removed command " + cmd.split()[0], cmd, "invalid op\r\n")
        sh("unknown command", "frobnicate", "invalid op\r\n")
        sh("mkdir usage", "mkdir", "usage: mkdir\r\n")
        sh("rmdir usage", "rmdir", "usage: rmdir\r\n")
        sh("mv usage", "mv", "usage: mv\r\n")
        sh("rename usage", "rename", "usage: rename\r\n")
        sh("kill usage", "kill", "usage: kill\r\n")
        sh("kill bad pid", "kill 9 4", "not found\r\n")
        sh("kill chld signal", "kill 0 7", "")
        sh("cat missing path", "cat /nosuch", "not found\r\n")
    finally:
        s.close()


def test_dirs_session():
    s = boot_session()
    try:
        sh, _raw, _state = make_shell(s)
        P_ROOT = PROMPT
        P_HOME = "root@rv32nix:/home# "
        P_D1 = "root@rv32nix:/home/d1# "
        P_D2 = "root@rv32nix:/home/d2# "

        sh("mkdir d1", "mkdir /home/d1", "")
        sh("mkdir duplicate reports exists", "mkdir /home/d1", "exists\r\n")
        sh("cd d1 updates prompt", "cd /home/d1", "", P_D1)
        sh("pwd in d1", "pwd", "/home/d1\r\n")
        sh("mkdir relative sub", "mkdir sub", "")
        sh("ls relative dir", "ls", "sub/  \r\n")
        sh("mkdir temp dir", "mkdir /home/empty", "")
        sh("rmdir empty dir", "rmdir /home/empty", "")
        sh("mv cwd dir updates prompt", "mv /home/d1 /home/d2", "", P_D2)
        sh("pwd after rename cwd", "pwd", "/home/d2\r\n")
        sh("cd .. updates prompt", "cd ..", "", P_HOME)
        sh("pwd after cd ..", "pwd", "/home\r\n")
        sh("ls home with dir", "ls /home", "d2/  \r\n")
        sh("ls -l home dir", "ls -l /home", "dir d2/\r\n")
        sh("cd d2 again", "cd /home/d2", "", P_D2)
        sh("mv cwd dir back", "mv /home/d2 /home/d1", "", P_D1)
        sh("rmdir cwd's sub", "rmdir sub", "")
        sh("cd root", "cd /", "", P_ROOT)
        sh("mv dir absolute", "mv /home/d1 /home/d2", "")
        sh("ls renamed dir", "ls /home", "d2/  \r\n")
        sh("mkdir existing dir", "mkdir /home/d2", "exists\r\n")
        sh("echo file in dir", "echo z > /home/d2/f", "")
        sh("rmdir nonempty dir", "rmdir /home/d2", "exists\r\n")
        sh("rm file in dir", "rm /home/d2/f", "")
        sh("rmdir emptied dir", "rmdir /home/d2", "")
        sh("rmdir missing dir", "rmdir /home/nope", "not found\r\n")
        sh("rmdir root", "rmdir /", "not found\r\n")
        sh("rmdir dev", "rmdir /dev", "not found\r\n")
        sh("rmdir home mount", "rmdir /home", "not found\r\n")
        sh("rmdir removed dir", "rmdir /home/d1", "not found\r\n")
        sh("ls home empty again", "ls /home", "\r\n")
        sh("mkdir under readonly root", "mkdir /bad", "not available\r\n")
        sh("mkdir existing mount root", "mkdir /home", "not available\r\n")

        sh("create persistent file", "echo keep > /home/keep", "")
        sh("create etc file", "echo etc > /etc/e", "")
        sh("cat etc file", "cat /etc/e", "etc\r\n")
        sh("ls -l etc file", "ls -l /etc/e", "5 /etc/e\r\n")
        sh("mount home explicit", "mount /home", "")
        sh("ls -l persistent size", "ls -l /home/keep", "6 /home/keep\r\n")
        sh("umount home", "umount /home", "")
        sh("home inaccessible after umount", "ls /home", "not found\r\n")
        sh("etc still mounted after home umount", "cat /etc/e", "etc\r\n")
        sh("mount home restores", "mount /home", "")
        sh("cat persistent after mount", "cat /home/keep", "keep\r\n")
        sh("cat etc after mount", "cat /etc/e", "etc\r\n")
        sh("cd home", "cd /home", "", P_HOME)
        sh("umount resets cwd prompt", "umount /home", "", P_ROOT)
        sh("pwd after umount reset", "pwd", "/\r\n")
        sh("mount home after reset", "mount /home", "")
        sh("cd home again", "cd /home", "", P_HOME)
        sh("umount all resets cwd", "umount", "", P_ROOT)
        sh("pwd after umount all", "pwd", "/\r\n")
        sh("home gone after umount all", "ls /home", "not found\r\n")
        sh("etc gone after umount all", "cat /etc/e", "not found\r\n")
        sh("sd0 gone after umount all", "ls /sd0", "not found\r\n")
        sh("mount all", "mount", "")
        sh("ls persistent after mount all", "ls -l /home/keep",
           "6 /home/keep\r\n")
        sh("ls etc after mount all", "ls -l /etc/e", "5 /etc/e\r\n")
        sh("cd home for rename tests", "cd /home", "", P_HOME)
        sh("mv across mounts rejected", "mv /home/keep /etc/keep",
           "not found\r\n")
        sh("file preserved after cross mount mv", "cat /home/keep",
           "keep\r\n")
        sh("mv to dev rejected", "mv /home/keep /dev/keep",
           "not available\r\n")
        sh("rename alias works", "rename /home/keep /home/k2", "")
        sh("ls renamed keep", "ls -l /home/k2", "6 /home/k2\r\n")
        sh("rename missing source", "rename /home/gone /home/k3",
           "not found\r\n")
        sh("rename same name noop", "mv /home/k2 /home/k2", "")
        sh("file still after same rename", "ls -l /home/k2",
           "6 /home/k2\r\n")
        sh("mkdir sub for move", "mkdir /home/sub", "")
        sh("echo file in sub", "echo x > /home/sub/f", "")
        sh("mv dir into descendant", "mv /home/sub /home/sub/inner",
           "not found\r\n")
        sh("ls home with file and dir", "ls /home", "k2  sub/  \r\n")
        sh("rm k2", "rm /home/k2", "")
        sh("rmdir nonempty sub", "rmdir /home/sub", "exists\r\n")
        sh("rm sub file", "rm /home/sub/f", "")
        sh("rmdir sub", "rmdir /home/sub", "")
        sh("rm missing original keep", "rm /home/keep", "not found\r\n")
        sh("rm etc file", "rm /etc/e", "")
        sh("ls home cleaned", "ls /home", "\r\n")
        sh("ls etc cleaned", "ls /etc", "\r\n")
    finally:
        s.close()


def test_limits_sessions():
    s = boot_session()
    try:
        sh, _raw, _state = make_shell(s)
        P_SD = "root@rv32nix:/sd0# "
        sh("cd sd0", "cd /sd0", "", P_SD)
        sh("sd0 create 16 bytes", "echo 12345678901234 > a", "")
        sh("sd0 ls 16 bytes", "ls -l a", "16 a\r\n")
        sh("sd0 cat 16 bytes", "cat a", "12345678901234\r\n")
        sh("sd0 multiply to 64", "cat a a a a > b", "")
        sh("sd0 ls 64 bytes", "ls -l b", "64 b\r\n")
        sh("sd0 multiply to 256", "cat b b b b > c", "")
        sh("sd0 ls 256 bytes", "ls -l c", "256 c\r\n")
        sh("sd0 multiply to 1024", "cat c c c c > big", "")
        sh("sd0 ls 1024 bytes", "ls -l big", "1024 big\r\n")
        sh("sd0 rm intermediates", "rm a b c", "")
        sh("sd0 overlong cat truncates", "cat big big > b2", "")
        sh("sd0 big unchanged", "ls -l big", "1024 big\r\n")
        sh("sd0 b2 capped at 1024", "ls -l b2", "1024 b2\r\n")
        sh("sd0 rm big files", "rm big b2", "")
        sh("sd0 empty after cleanup", "ls", "\r\n")
    finally:
        s.close()

    s = boot_session()
    try:
        sh, _raw, _state = make_shell(s)
        for i in range(10):
            sh("home fill file %02d" % i,
               "> /home/f%02d" % i, "")
        sh("home full rejects next file", "> /home/f10", "not found\r\n")
        sh("etc shares full home flash", "> /etc/g00", "not found\r\n")
        sh("etc remains empty", "ls /etc", "\r\n")
        sh("home full file 00 exists", "ls -l /home/f00",
           "0 /home/f00\r\n")
        sh("home full file 09 exists", "ls -l /home/f09",
           "0 /home/f09\r\n")
        sh("home full rm frees space", "rm /home/f00", "")
        sh("home removed file gone", "ls -l /home/f00", "not found\r\n")
        sh("home free slot creates f10", "> /home/f10", "")
        sh("home f10 size", "ls -l /home/f10", "0 /home/f10\r\n")
        sh("etc still no space for dir", "> /etc/g00", "not found\r\n")
    finally:
        s.close()


def test_ch32_media_and_guards(ch32):
    syms = ch32["syms"]
    disasm = ch32["disasm"]
    fs_media = unpack_media(elf32_vaddr_bytes(
        ch32["elf_bytes"], syms["rv32fs_media"], 32))
    sd_media = unpack_media(elf32_vaddr_bytes(
        ch32["elf_bytes"], syms["rv32sd_media"], 32))
    check("CH32 media descriptors declare NONE rww and valid geometry",
          fs_media["rww"] == 2 and sd_media["rww"] == 2 and
          fs_media["volume_bytes"] == 1024 and
          sd_media["volume_bytes"] == 1024 and
          fs_media["record_size"] == 64 and sd_media["record_size"] == 64 and
          fs_media["program_unit"] == 2 and sd_media["program_unit"] == 2 and
          fs_media["record_shift"] == 6 and sd_media["record_shift"] == 6 and
          fs_media["erased_byte"] == 0xFF and
          sd_media["erased_byte"] == 0xFF and
          fs_media["init"] == 0 and sd_media["init"] == 0 and
          fs_media["context"] == syms["_storage_start"] and
          sd_media["context"] == syms["_sd_start"] and
          fs_media["read16"] != 0 and fs_media["program16"] != 0 and
          fs_media["erase_block"] != 0 and
          sd_media["read16"] != 0 and sd_media["program16"] != 0 and
          sd_media["erase_block"] != 0,
          f"fs={fs_media} sd={sd_media}")

    target = disasm_function(disasm, "ch32_flash_target")
    check("CH32 flash target masks context to SD/storage window",
          re.search(r"\band\s+\w+,a0,-1025\b", target) is not None and
          re.search(r"\badd\s+\w+,\w+,-2048\b", target) is not None and
          syms["_sd_start"] == 0x3800 and
          syms["_storage_start"] == 0x3c00 and
          (syms["_storage_start"] & ~0x400) == syms["_sd_start"],
          target.strip())
    check("CH32 flash target enforces length, offset, and alignment",
          re.search(r"\bli\s+\w+,1024\b", target) is not None and
          re.search(r"\bbltu\s+\w+,a2\b", target) is not None and
          re.search(r"\bli\s+\w+,1023\b", target) is not None and
          re.search(r"\bbltu\s+\w+,a1\b", target) is not None and
          re.search(r"\badd\s+\w+,a2,-1\b", target) is not None and
          re.search(r"\band\s+\w+,a2,a1\b", target) is not None,
          target.strip())

    erase = disasm_function(disasm, "ch32_storage_erase")
    check("CH32 erase rejects index >= 16 and targets 64-byte pages",
          re.search(r"\bli\s+\w+,15\b", erase) is not None and
          re.search(r"\bbltu\s+\w+,a1\b", erase) is not None and
          re.search(r"\bli\s+\w+,64\b", erase) is not None and
          re.search(r"\bsll\s+a1,a1,0x6\b", erase) is not None and
          "ch32_flash_target" in erase and
          re.search(r"\blui\s+\w+,0x20\b", erase) is not None and
          re.search(r"\bsw\s+\w+,20\(\w+\)", erase) is not None and
          re.search(r"\bor\s+\w+,\w+,64\b", erase) is not None and
          "ch32_flash_end" in erase,
          erase.strip())
    program16 = disasm_function(disasm, "ch32_storage_program16")
    check("CH32 program16 checks aligned 2-byte target before PG write",
          re.search(r"\bli\s+\w+,2\b", program16) is not None and
          "ch32_flash_target" in program16 and
          re.search(r"\bor\s+\w+,\w+,1\b", program16) is not None and
          re.search(r"\bsh\s+", program16) is not None and
          "ch32_flash_end" in program16,
          program16.strip())
    flash_end = disasm_function(disasm, "ch32_flash_end")
    check("CH32 flash end uses merged CTLR read-modify-write",
          re.search(r"\blw\s+\w+,16\(\w+\)", flash_end) is not None and
          re.search(r"\bnot\s+", flash_end) is not None and
          re.search(r"\band\s+", flash_end) is not None and
          re.search(r"\bor\s+", flash_end) is not None and
          re.search(r"\bsw\s+\w+,16\(\w+\)", flash_end) is not None and
          re.search(r"\blui\s+\w+,0x8\b", flash_end) is not None and
          re.search(r"\badd\s+\w+,\w+,128\b", flash_end) is not None,
          flash_end.strip())


def test_build_gates():
    with open(os.path.join(ROOT, "Makefile"), encoding="utf-8") as handle:
        makefile = handle.read()
    check("Makefile defines flash/SRAM gates and runs check-size",
          re.search(r"FLASH_LIMIT\s*(?::=|\?=|=)\s*12288\b", makefile) is not None and
          re.search(r"SRAM_LIMIT\s*(?::=|\?=|=)\s*512\b", makefile) is not None and
          re.search(r"^all:\s*\$\(ELF\).*check-size", makefile, re.M) is not None and
          re.search(r"^check-size:\s*\$\(ELF\)", makefile, re.M) is not None and
          re.search(r'-gt\s+"\$\(FLASH_LIMIT\)"', makefile) is not None and
          re.search(r'-gt\s+"\$\(SRAM_LIMIT\)"', makefile) is not None and
          "exceeds $(FLASH_LIMIT) B" in makefile and
          "exceeds $(SRAM_LIMIT) B" in makefile)

    common = [
        r"\(_etext - _stext\) \+ \(_edata - _sdata\) <= 12288",
        r"_kernel_end - _kernel_start <= 156",
        r"_proc_end - _proc_start <= 356",
        r"\(_proc_end - _proc_start\) \+ \(_kernel_end - _kernel_start\) <= 512",
        r"_stack_bottom == ORIGIN\(proc_ram\)",
        r"_bss_start == _istack_top",
    ]
    scripts = {}
    for board, script_name, extra in [
            ("qemu-riscv32", "qemu.ld", [
                r"_etext <= _storage_start",
                r"_sidata \+ \(_edata - _sdata\) <= _storage_start",
                r"_storage_end <= _sd_start",
            ]),
            ("ch32v003", "ch32v003.ld", [
                r"_etext <= _sd_start",
                r"_sidata \+ \(_edata - _sdata\) <= _sd_start",
                r"_sd_end <= _storage_start",
            ])]:
        path = os.path.join(ROOT, "src", "board", board, script_name)
        with open(path, encoding="utf-8") as handle:
            script = handle.read()
        scripts[board] = script
        compact = re.sub(r"\s+", " ", script)
        check(f"{board} linker script asserts flash/SRAM and overlap bounds",
              all(re.search(r"ASSERT\(" + pat, compact) is not None
                  for pat in common + extra),
              compact)

    ok = subprocess.run(
        ["make", "-s", "-C", ROOT, "check-size"],
        capture_output=True, text=True)
    check("check-size passes current build", ok.returncode == 0,
          ok.stdout + ok.stderr)
    flash_low = subprocess.run(
        ["make", "-s", "-C", ROOT, "check-size", "FLASH_LIMIT=100"],
        capture_output=True, text=True)
    check("check-size failure probe rejects flash over FLASH_LIMIT",
          flash_low.returncode != 0 and
          "exceeds 100 B" in flash_low.stdout + flash_low.stderr,
          flash_low.stdout + flash_low.stderr)
    sram_low = subprocess.run(
        ["make", "-s", "-C", ROOT, "check-size", "SRAM_LIMIT=100"],
        capture_output=True, text=True)
    check("check-size failure probe rejects SRAM over SRAM_LIMIT",
          sram_low.returncode != 0 and
          "exceeds 100 B" in sram_low.stdout + sram_low.stderr,
          sram_low.stdout + sram_low.stderr)

    tmp = tempfile.mkdtemp(prefix="rv32nix-link-probe-")
    try:
        flash_script = os.path.join(tmp, "flash-probe.ld")
        sram_script = os.path.join(tmp, "sram-probe.ld")
        text = scripts["qemu-riscv32"]
        with open(flash_script, "w", encoding="utf-8") as handle:
            handle.write(text.replace(
                '<= 12288, "firmware exceeds 12 KiB flash"',
                '<= 100, "firmware exceeds 12 KiB flash"'))
        with open(sram_script, "w", encoding="utf-8") as handle:
            handle.write(text.replace(
                '<= 512, "linked SRAM exceeds 512 bytes"',
                '<= 100, "linked SRAM exceeds 512 bytes"'))
        probe = subprocess.run(
            ["make", "-s", "-C", ROOT, "BOARD=qemu-riscv32",
             "BUILD_DIR=" + tmp, "BOARD_LDSCRIPT=" + flash_script, "all"],
            capture_output=True, text=True)
        check("linker failure probe rejects flash assertion overflow",
              probe.returncode != 0 and
              "firmware exceeds 12 KiB flash" in
              probe.stdout + probe.stderr,
              probe.stdout + probe.stderr)
        probe = subprocess.run(
            ["make", "-s", "-C", ROOT, "BOARD=qemu-riscv32",
             "BUILD_DIR=" + tmp, "BOARD_LDSCRIPT=" + sram_script, "all"],
            capture_output=True, text=True)
        check("linker failure probe rejects SRAM assertion overflow",
              probe.returncode != 0 and
              "linked SRAM exceeds 512 bytes" in probe.stdout + probe.stderr,
              probe.stdout + probe.stderr)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def test_metrics():
    qemu = elf_metrics(ELF)
    ch32 = build_ch32_metrics()
    test_ch32_media_and_guards(ch32)
    test_build_gates()
    attrs = subprocess.check_output(
        ["riscv64-unknown-elf-readelf", "-A", ELF], text=True)
    dis = subprocess.check_output(
        ["riscv64-unknown-elf-objdump", "-d", ELF], text=True)
    nm = subprocess.check_output(
        ["riscv64-unknown-elf-nm", "-n", ELF], text=True)
    uncompressed = subprocess.check_output(
        ["riscv64-unknown-elf-nm", "-u", ELF], text=True).strip()
    compressed = len(re.findall(r"^\s*[0-9a-f]+:\s+[0-9a-f]{4}\s", dis, re.M))
    check("RV32EC compressed code enabled",
          "c2p0" in attrs and compressed > 100,
          f"attrs={attrs.strip()} compressed={compressed}")
    bad_ops = re.findall(
        r"^\s*[0-9a-f]+:\s+[0-9a-f]+\s+(mul\S*|div\S*|rem\S*)\b",
        dis, re.M)
    check("no multiply/divide/remainder instructions",
          not bad_ops, str(bad_ops[:5]))
    check("no undefined symbols or libgcc arithmetic helpers",
          uncompressed == "" and not re.search(
              r"__(mul|div|mod|adddi|subdi|ashldi|ashrdi|lshrdi)", nm),
          f"undefined={uncompressed!r}")
    qemu_sections = qemu["sections"]
    ch32_sections = ch32["sections"]
    check("QEMU links within 12 KiB flash and 512 B SRAM",
          qemu["flash"] == qemu["text"] and qemu["text"] <= 12288 and
          qemu["total_sram"] == 512 and
          qemu_sections.get(".ubss") == 356 and
          qemu_sections.get(".bss") == 80 and
          qemu_sections.get(".istack") == 76 and
          qemu["kernel_used"] == 156 and qemu["proc_used"] == 356,
          f"flash={qemu['flash']} sram={qemu['total_sram']} "
          f"K={qemu['kernel_used']} U={qemu['proc_used']} "
          f"sections={qemu_sections}")
    check("CH32 links within 12 KiB flash and 512 B SRAM",
          ch32["flash"] == ch32["text"] and ch32["text"] <= 12288 and
          ch32["total_sram"] == 512 and
          ch32_sections.get(".ubss") == 356 and
          ch32_sections.get(".bss") == 80 and
          ch32_sections.get(".istack") == 76 and
          ch32["kernel_used"] == 156 and ch32["proc_used"] == 356,
          f"flash={ch32['flash']} sram={ch32['total_sram']} "
          f"K={ch32['kernel_used']} U={ch32['proc_used']} "
          f"sections={ch32_sections}")
    stack_est, stack_chain, trap_est, trap_chain, top_chains = stack_estimate(ELF)
    check("QEMU stack estimates within 236/76 budgets",
          stack_est <= 236 and trap_est <= 76,
          f"main={stack_est} chain={stack_chain} "
          f"trap={trap_est} chain={trap_chain}")
    check("CH32 stack estimates within 236/76 budgets",
          ch32["stack_est"] <= 236 and ch32["trap_est"] <= 76,
          f"main={ch32['stack_est']} chain={ch32['stack_chain']} "
          f"trap={ch32['trap_est']} chain={ch32['trap_chain']}")
    four_ubss = 356 + 48
    four_kctx = 80 + 40
    four_bss = four_kctx
    four_sram = four_ubss + 76 + four_bss
    four_proc = four_ubss
    four_kernel = 76 + four_bss
    check("four process slots evaluated and exceed 512 B SRAM budget",
          356 == qemu["proc_used"] and 156 == qemu["kernel_used"] and
          four_proc == 404 and four_proc > 356 and
          four_kernel == 196 and four_kernel > 156 and
          four_sram == 600 and four_sram > 512,
          f"proc={four_proc} kernel={four_kernel} sram={four_sram}")
    print("")
    print("Memory report:")
    print(f"  QEMU ELF: flash {qemu['flash']} B (text {qemu['text']}, "
          f"data {qemu['data']}), linked SRAM {qemu['total_sram']} B "
          f"(ubss {qemu_sections.get('.ubss')}, bss {qemu_sections.get('.bss')}, "
          f"istack {qemu['istack']})")
    print(f"  CH32 ELF: flash {ch32['flash']} B (text {ch32['text']}, "
          f"data {ch32['data']}), linked SRAM {ch32['total_sram']} B "
          f"(ubss {ch32_sections.get('.ubss')}, bss {ch32_sections.get('.bss')}, "
          f"istack {ch32['istack']})")
    print(f"  Gates: text <= 12288 B both; linked SRAM == 512 B both")
    print(f"  Stack estimate main: {stack_est} / 236 B; chain: {stack_chain}")
    print("  Top main chains: " + " | ".join(top_chains))
    print(f"  Stack estimate trap: {trap_est} / 76 B; chain: {trap_chain}")
    print(f"  CH32 stack estimate main: {ch32['stack_est']} / 236 B; "
          f"trap: {ch32['trap_est']} / 76 B")
    print(f"  Regions QEMU: K {qemu['kernel_used']} / 156 B, "
          f"U {qemu['proc_used']} / 356 B; "
          f"CH32: K {ch32['kernel_used']} / 156 B, "
          f"U {ch32['proc_used']} / 356 B")


def main():
    test_main_session()
    test_shell_session()
    test_dirs_session()
    test_limits_sessions()
    test_scheduler_session()
    test_runtime_probes()
    test_metrics()
    failed = [name for name, ok in results if not ok]
    print(f"\n{len(results) - len(failed)}/{len(results)} checks passed")
    if failed:
        print("FAILED:", ", ".join(failed))
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
