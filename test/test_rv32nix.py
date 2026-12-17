#!/usr/bin/env python3
import os
import socket
import subprocess
import sys
import time

from qemu_gdb import GdbClient, GpioProbe, find_symbol

HERE = os.path.dirname(os.path.abspath(__file__))
ELF = os.path.join(os.path.dirname(HERE), "build", "rv32nix.elf")
SOCK = "/tmp/rv32nixtest"
CPU = "rv32,e=true,i=false,h=false,m=false,a=false,c=false,f=false,d=false,v=false"
PROMPT = "root@rv32nix:"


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
        ok = ser.wait_for("[0] Kernel initialized", 90)
        ok = ser.wait_for("[0] Filesystem mounted", 30) and ok
        ok = ser.wait_for("[0] Ready for commands", 30) and ok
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
        gpio = GpioProbe(gdb, find_symbol(ELF, "qemu_gpio_store"))
        sym_standby = find_symbol(ELF, "standby_ticks")
        sym_spawn = find_symbol(ELF, "spawn_second_result")
        sym_switches = find_symbol(ELF, "proc_switch_count")

        def gdb_read(addr):
            gdb.pause()
            try:
                return gdb.read32(addr)
            finally:
                gdb.resume()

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

        t0 = gdb_read(sym_standby)
        t1 = t0
        deadline = time.time() + 2.0
        while t1 <= t0 and time.time() < deadline:
            time.sleep(0.1)
            t1 = gdb_read(sym_standby)
        check("standby process runs via cooperative yield", t1 > t0, f"{t0} -> {t1}")
        sw = gdb_read(sym_switches)
        check("context switches occurred", sw > 0, f"switches={sw}")
        second = gdb_read(sym_spawn)
        if second & 0x80000000:
            second -= 1 << 32
        check("second spawn returns -ENOSPC", second == -28, f"got {second}")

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
        ser.command("cd missing", "cd nosuch", "No such directory.")
        ser.command("ls missing path", "ls /nosuch", "No such directory.")
        ser.command("cat missing", "cat missing", "File not found.")
        ser.command("cat < missing", "cat < missing", "File not found.")
        ser.command("cat usage", "cat", "Usage: cat <file>")
        ser.command("cat < usage", "cat <", "Usage: cat <file>")
        ser.command("echo redirect usage", "echo 1 >", "Usage: echo <text> > <file>")
        ser.command("unknown command", "frobnicate", "Unknown command.")
        ser.command("empty line prompt", "", prompt=PROMPT)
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
