#!/usr/bin/env python3
"""Headless DSKY: drives yaAGC over its socket protocol and checks a few
verb/noun sequences on a freshly assembled rope.

Usage: dsky_test.py YAAGC ROPE.bin [--port N]
"""
import argparse
import os
import socket
import subprocess
import sys
import tempfile
import time

# DSKY 5-bit segment codes -> character
DIGITS = {0: " ", 21: "0", 3: "1", 25: "2", 27: "3", 15: "4",
          30: "5", 28: "6", 19: "7", 29: "8", 31: "9"}

# Keyboard codes for input channel 015
KEYS = {"V": 0o21, "N": 0o37, "E": 0o34, "C": 0o36, "R": 0o22, "K": 0o31,
        "+": 0o32, "-": 0o33, "0": 0o20}
KEYS.update({str(d): d for d in range(1, 10)})


class Dsky:
    """Display state rebuilt from channel 010 relay words and channel 011."""

    def __init__(self):
        self.rows = {}      # row number -> (bit11, left code, right code)
        self.ch11 = 0

    def feed(self, channel, value):
        if channel == 0o10:
            row = (value >> 11) & 0o17
            if 1 <= row <= 12:
                self.rows[row] = ((value >> 10) & 1, (value >> 5) & 0o37, value & 0o37)
        elif channel == 0o11:
            self.ch11 = value

    def _d(self, row, side):
        r = self.rows.get(row)
        return DIGITS.get(r[side] if r else 0, "?")

    def _b(self, row):
        r = self.rows.get(row)
        return bool(r and r[0])

    def _reg(self, plus_row, minus_row, digits):
        sign = "+" if self._b(plus_row) else "-" if self._b(minus_row) else " "
        return sign + "".join(self._d(r, s) for r, s in digits)

    @property
    def prog(self):
        return self._d(11, 1) + self._d(11, 2)

    @property
    def verb(self):
        return self._d(10, 1) + self._d(10, 2)

    @property
    def noun(self):
        return self._d(9, 1) + self._d(9, 2)

    @property
    def r1(self):
        return self._reg(7, 6, [(8, 2), (7, 1), (7, 2), (6, 1), (6, 2)])

    @property
    def r2(self):
        return self._reg(5, 4, [(5, 1), (5, 2), (4, 1), (4, 2), (3, 1)])

    @property
    def r3(self):
        return self._reg(2, 1, [(3, 2), (2, 1), (2, 2), (1, 1), (1, 2)])

    @property
    def lamps(self):
        names = {2: "COMP ACTY", 3: "UPLINK", 4: "TEMP", 5: "KEY REL",
                 6: "V/N FLASH", 7: "OPR ERR"}
        return [n for bit, n in names.items() if self.ch11 & (1 << (bit - 1))]

    def show(self):
        return (f"PROG {self.prog}  VERB {self.verb}  NOUN {self.noun}\n"
                f"  R1 {self.r1}\n  R2 {self.r2}\n  R3 {self.r3}\n"
                f"  lamps {self.lamps}")


def packet(channel, value):
    return bytes([(channel >> 3) & 0x1F,
                  0x40 | ((channel & 7) << 3) | ((value >> 12) & 7),
                  0x80 | ((value >> 6) & 0x3F),
                  0xC0 | (value & 0x3F)])


class Link:
    def __init__(self, port):
        self.sock = None
        deadline = time.time() + 10
        while time.time() < deadline:
            try:
                self.sock = socket.create_connection(("127.0.0.1", port), timeout=1)
                break
            except OSError:
                time.sleep(0.2)
        if not self.sock:
            raise SystemExit("could not connect to yaAGC")
        self.sock.settimeout(0.05)
        self.buf = b""
        self.dsky = Dsky()

    def pump(self, seconds):
        end = time.time() + seconds
        while time.time() < end:
            try:
                data = self.sock.recv(4096)
                if not data:
                    raise SystemExit("yaAGC closed the socket")
                self.buf += data
            except socket.timeout:
                pass
            while len(self.buf) >= 4:
                b = self.buf
                if (b[0] & 0xC0, b[1] & 0xC0, b[2] & 0xC0, b[3] & 0xC0) != (0, 0x40, 0x80, 0xC0):
                    self.buf = b[1:]
                    continue
                self.buf = b[4:]
                if b[0] & 0x20:      # mask packet
                    continue
                ch = ((b[0] & 0x1F) << 3) | ((b[1] >> 3) & 7)
                val = ((b[1] & 7) << 12) | ((b[2] & 0x3F) << 6) | (b[3] & 0x3F)
                self.dsky.feed(ch, val)

    def keys(self, seq):
        for k in seq:
            self.sock.sendall(packet(0o15, KEYS[k]))
            self.pump(0.3)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("yaagc")
    ap.add_argument("rope")
    ap.add_argument("--port", type=int, default=19797)
    a = ap.parse_args()

    work = tempfile.mkdtemp(prefix="agc-")
    proc = subprocess.Popen(
        [os.path.abspath(a.yaagc), "--quiet", "--nodebug", "--no-resume",
         "--dump-time=100000", f"--port={a.port}", os.path.abspath(a.rope)],
        cwd=work, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL)
    failures = 0

    def check(name, ok):
        nonlocal failures
        print(("PASS " if ok else "FAIL ") + name)
        failures += 0 if ok else 1

    try:
        link = Link(a.port)
        link.pump(4)
        print("-- after boot\n" + link.dsky.show())

        link.keys("V35E")          # lamp test: every segment lit for ~5 s
        link.pump(1.5)
        d = link.dsky
        print("-- V35E\n" + d.show())
        check("V35E shows 88 in PROG/VERB/NOUN",
              (d.prog, d.verb, d.noun) == ("88", "88", "88"))
        check("V35E shows +88888 in R1-R3",
              (d.r1, d.r2, d.r3) == ("+88888",) * 3)
        link.pump(8)               # let the lamp test finish

        link.keys("R")             # RSET clears any lamps left by the test
        link.keys("V16N36E")       # monitor mission elapsed time
        link.pump(1.5)
        first = link.dsky.r3
        link.pump(2.5)
        d = link.dsky
        print("-- V16N36E\n" + d.show())
        check("V16N36E selected", (d.verb, d.noun) == ("16", "36"))
        check("clock R3 (centiseconds) advances",
              first.strip("+ ").isdigit() and d.r3.strip("+ ").isdigit()
              and int(d.r3.strip("+ ")) != int(first.strip("+ ")))
    finally:
        proc.terminate()
        proc.wait(timeout=5)

    print("OK" if failures == 0 else f"{failures} check(s) failed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
