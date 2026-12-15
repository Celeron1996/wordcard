#!/usr/bin/env python3
"""Build the WordCard application with Keil UV4 and export wordcard.bin for OTA."""

import os
import shutil
import subprocess
import sys
import time
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BUILD = os.path.join(ROOT, "_build")
AXF = os.path.join(BUILD, "wordcard.axf")
BIN = os.path.join(BUILD, "wordcard.bin")
LOG = os.path.join(BUILD, "keil_build.log")
MAX_OTA_SIZE = 0x28000


def find_first(candidates, name):
    for candidate in candidates:
        if candidate and os.path.isfile(candidate):
            return candidate
    found = shutil.which(name)
    if found:
        return found
    raise SystemExit("Could not find %s; edit the path list in tools/build_fw.py" % name)


def main():
    uv4 = find_first([
        r"C:\Users\zhusl\AppData\Local\Keil_v5\UV4\UV4.exe",
        r"C:\Keil_v5\UV4\UV4.exe",
        r"C:\Keil\UV4\UV4.exe",
    ], "UV4.exe")
    fromelf = find_first([
        r"C:\Users\zhusl\AppData\Local\Keil_v5\ARM\ARMC5\bin\fromelf.exe",
        r"C:\Keil_v5\ARM\ARMC5\bin\fromelf.exe",
        r"C:\Keil\ARM\ARMCC\bin\fromelf.exe",
    ], "fromelf.exe")

    os.makedirs(BUILD, exist_ok=True)
    if os.path.exists(LOG):
        os.remove(LOG)

    proc = subprocess.run(
        [uv4, "-r", os.path.join(ROOT, "wordcard.uvprojx"), "-t", "wordcard",
         "-j0", "-o", LOG],
        cwd=ROOT, timeout=240)
    if os.path.exists(LOG):
        with open(LOG, "r", encoding="utf-8", errors="replace") as f:
            lines = [line.rstrip() for line in f if line.strip()]
        for line in lines[-6:]:
            print(line)
    if proc.returncode != 0:
        raise SystemExit("Keil build failed (exit %d)" % proc.returncode)

    subprocess.run([fromelf, "--bin", "--output=" + BIN, AXF],
                   cwd=ROOT, check=True)
    with open(BIN, "rb") as f:
        data = f.read()
    if len(data) > MAX_OTA_SIZE:
        raise SystemExit("wordcard.bin is %d bytes, exceeds Bank size %d" %
                         (len(data), MAX_OTA_SIZE))
    crc = zlib.crc32(data) & 0xFFFFFFFF
    print("OTA image: %s" % BIN)
    print("size=%d bytes (%.1f KB, limit %d), crc32=0x%08X, built=%s" %
          (len(data), len(data) / 1024.0, MAX_OTA_SIZE, crc,
           time.strftime("%Y-%m-%d %H:%M:%S")))


if __name__ == "__main__":
    main()
