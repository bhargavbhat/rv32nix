#!/usr/bin/env python3
import socket
import subprocess


class GdbClient:
    def __init__(self, port, auto_continue=True):
        self.sock = socket.create_connection(("127.0.0.1", port), timeout=5)
        self.sock.settimeout(5)
        self.halted = not auto_continue
        try:
            self.sock.settimeout(1.0)
            self._recv()
        except (socket.timeout, EOFError):
            pass
        self.sock.settimeout(5)
        if auto_continue:
            self._send(b"c")

    def _send(self, data: bytes):
        checksum = sum(data) & 0xFF
        self.sock.sendall(b"$" + data + b"#" + f"{checksum:02x}".encode())

    def _recv(self) -> bytes:
        buf = b""
        while True:
            while buf[:1] in (b"+", b"-"):
                buf = buf[1:]
            if buf.startswith(b"$"):
                end = buf.find(b"#")
                if end >= 0 and len(buf) >= end + 3:
                    data = buf[1:end]
                    self.sock.sendall(b"+")
                    return data
            chunk = self.sock.recv(4096)
            if not chunk:
                raise EOFError("gdbstub closed")
            buf += chunk

    def pause(self):
        if not self.halted:
            self.sock.sendall(b"\x03")
            self._recv()
            self.halted = True

    def resume(self):
        if self.halted:
            self._send(b"c")
            self.halted = False

    def continue_until_stop(self):
        self._send(b"c")
        self.halted = False
        reply = self._recv()
        self.halted = True
        return reply

    def set_breakpoint(self, addr: int, kind: int = 2):
        self._send(f"Z0,{addr:x},{kind}".encode())
        reply = self._recv()
        if reply != b"OK":
            raise RuntimeError(f"gdb breakpoint set failed: {reply!r}")

    def remove_breakpoint(self, addr: int, kind: int = 2):
        self._send(f"z0,{addr:x},{kind}".encode())
        reply = self._recv()
        if reply != b"OK":
            raise RuntimeError(f"gdb breakpoint clear failed: {reply!r}")

    def read32(self, addr: int) -> int:
        self.pause()
        self._send(f"m{addr:x},4".encode())
        data = bytes.fromhex(self._recv().decode())
        if len(data) != 4:
            raise RuntimeError(f"short read at {addr:#x}")
        return int.from_bytes(data, "little")

    def write32(self, addr: int, value: int):
        self.pause()
        self._send(f"M{addr:x},4:{value.to_bytes(4, 'little').hex()}".encode())
        reply = self._recv()
        if reply != b"OK":
            raise RuntimeError(f"gdb write failed: {reply!r}")

    def write_bytes(self, addr: int, data: bytes, chunk: int = 256):
        self.pause()
        cur = addr
        remaining = len(data)
        pos = 0
        while remaining > 0:
            n = min(chunk, remaining)
            part = data[pos:pos + n]
            self._send(f"M{cur:x},{n:x}:{part.hex()}".encode())
            reply = self._recv()
            if reply != b"OK":
                raise RuntimeError(f"gdb write failed: {reply!r}")
            cur += n
            pos += n
            remaining -= n

    def get_regs(self) -> bytes:
        self.pause()
        self._send(b"g")
        return bytes.fromhex(self._recv().decode())

    def read_bytes(self, addr: int, length: int, chunk: int = 512) -> bytes:
        self.pause()
        out = bytearray()
        cur = addr
        remaining = length
        while remaining > 0:
            n = min(chunk, remaining)
            self._send(f"m{cur:x},{n:x}".encode())
            reply = self._recv()
            if reply[:1] == b"E":
                raise RuntimeError(f"gdb read error at {cur:#x}: {reply!r}")
            data = bytes.fromhex(reply.decode())
            if len(data) != n:
                raise RuntimeError(f"short read at {cur:#x}: {len(data)}/{n}")
            out += data
            cur += n
            remaining -= n
        return bytes(out)

    def close(self):
        try:
            if self.halted:
                self.resume()
        finally:
            self.sock.close()


def find_symbol_info(elf: str, name: str):
    nm = subprocess.check_output(["riscv64-unknown-elf-nm", "-aS", elf], text=True)
    for line in nm.splitlines():
        parts = line.split()
        if len(parts) >= 4 and parts[3] == name:
            return int(parts[0], 16), int(parts[1], 16)
        if len(parts) == 3 and parts[2] == name:
            return int(parts[0], 16), 0
    raise RuntimeError(f"symbol not found: {name}")


def find_symbol(elf: str, name: str) -> int:
    return find_symbol_info(elf, name)[0]


class GpioProbe:
    MODE = 0
    OUT = 1
    IN = 2

    def __init__(self, gdb: GdbClient, store_addr: int):
        self.gdb = gdb
        self.store = store_addr

    def _get(self, pin: int) -> int:
        byte = self.gdb.read_bytes(self.store + (pin >> 1), 1)[0]
        return (byte >> 4) & 0x0F if (pin & 1) != 0 else byte & 0x0F

    def _set(self, pin: int, flags: int):
        addr = self.store + (pin >> 1)
        byte = self.gdb.read_bytes(addr, 1)[0]
        if (pin & 1) != 0:
            byte = (byte & 0x0F) | ((flags & 0x0F) << 4)
        else:
            byte = (byte & 0xF0) | (flags & 0x0F)
        self.gdb.write_bytes(addr, bytes([byte]))

    def read(self, pin: int, reg: int) -> int:
        flags = self._get(pin)
        if reg == self.MODE:
            return flags & 0x03
        if reg == self.OUT:
            return (flags >> 2) & 1
        return (flags >> 3) & 1

    def write(self, pin: int, reg: int, value: int):
        flags = self._get(pin)
        if reg == self.MODE:
            flags = (flags & ~0x03) | (value & 0x03)
        elif reg == self.OUT:
            flags = (flags & ~0x04) | ((value & 1) << 2)
        else:
            flags = (flags & ~0x08) | ((value & 1) << 3)
        self._set(pin, flags)
