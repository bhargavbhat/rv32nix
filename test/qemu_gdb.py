#!/usr/bin/env python3
import socket
import subprocess


class GdbClient:
    def __init__(self, port):
        self.sock = socket.create_connection(("127.0.0.1", port), timeout=5)
        self.sock.settimeout(5)
        self.halted = False
        try:
            self.sock.settimeout(1.0)
            self._recv()
        except (socket.timeout, EOFError):
            pass
        self.sock.settimeout(5)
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

    def close(self):
        try:
            if self.halted:
                self.resume()
        finally:
            self.sock.close()


def find_symbol(elf: str, name: str) -> int:
    nm = subprocess.check_output(["riscv64-unknown-elf-nm", "-a", elf], text=True)
    for line in nm.splitlines():
        parts = line.split()
        if len(parts) >= 3 and parts[2] == name:
            return int(parts[0], 16)
    raise RuntimeError(f"symbol not found: {name}")


class GpioProbe:
    MODE = 0
    OUT = 1
    IN = 2

    def __init__(self, gdb: GdbClient, store_addr: int):
        self.gdb = gdb
        self.store = store_addr

    def _addr(self, pin: int, reg: int) -> int:
        return self.store + (pin * 4 + reg) * 4

    def read(self, pin: int, reg: int) -> int:
        return self.gdb.read32(self._addr(pin, reg))

    def write(self, pin: int, reg: int, value: int):
        self.gdb.write32(self._addr(pin, reg), value)
