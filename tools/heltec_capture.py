#!/usr/bin/env python3
"""Capture the SMK-37 dump streamed by the Heltec rescue firmware over COM3.

The board retries the key while the synth is off, then stashes the dump and
reboots into the boot that streams it; the port vanishes and returns around
that reboot, so this waits for the port, watches for the JLDUMP header (the
boot banner and the phase-1 logs may come first), then reads the raw flash,
writes smk37_dump.bin and prints its sha256.
"""
import hashlib
import sys
import time

import serial

PORT = sys.argv[1] if len(sys.argv) > 1 else "COM3"
OUT = sys.argv[2] if len(sys.argv) > 2 else "smk37_dump.bin"
SIZE = 0x100000

deadline = time.time() + 3600
while time.time() < deadline:
    try:
        port = serial.Serial(PORT, 115200, timeout=0.5)
    except serial.SerialException:
        time.sleep(2)
        continue
    header = ""
    window = time.time() + 90
    try:
        while time.time() < window:
            line = port.readline().decode(errors="replace").strip()
            if not line:
                continue
            print("line:", line)
            if line.startswith("JLDUMP"):
                header = line
                break
    except serial.SerialException:
        pass  # the board rebooted underneath us; the outer loop reopens
    if not header:
        port.close()
        time.sleep(1)
        continue
    parts = header.split()
    if int(parts[1]) != SIZE:
        sys.exit(f"header says {parts[1]} bytes, expected {SIZE}")
    port.timeout = 5
    data = bytearray()
    quiet = time.time()
    while len(data) < SIZE and time.time() - quiet < 30:
        b = port.read(min(65536, SIZE - len(data)))
        if b:
            data += b
            quiet = time.time()
    tail = port.readline().decode(errors="replace").strip()
    print("tail:", tail)
    with open(OUT, "wb") as f:
        f.write(data)
    print(OUT, len(data), "bytes")
    print("sha256", hashlib.sha256(data).hexdigest())
    sys.exit(0 if len(data) == SIZE else 1)
sys.exit("no JLDUMP header within the hour")