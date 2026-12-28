# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Copyright (c) 2026 MM ComTech
"""Exercise the offline report with synthetic positions. No receiver needed."""
import subprocess
import sys


def line(body):
    check = 0
    for c in body:
        check ^= ord(c)
    return f"${body}*{check:02X}"


def run(data, status, expected):
    result = subprocess.run([sys.argv[1]], input=data.encode(), capture_output=True)
    if result.returncode != status or result.stdout.decode().strip() != f"bytes={len(data)} {expected}":
        raise RuntimeError((result.returncode, result.stdout, result.stderr))


fix = line("GNGGA,120000,4030.000,N,10530.000,W,1,08,1.0,10.0,M,0.0,M,,")
empty = line("GPRMC,120001,V,,,,,,,010126,,,N")
run("", 1, "valid=0 bad=0 fix_sentences=0 no_fix=0 other=0")
run("$GPGGA*ZZ\n", 1, "valid=0 bad=1 fix_sentences=0 no_fix=0 other=0")
run(empty, 0, "valid=1 bad=0 fix_sentences=0 no_fix=1 other=0")
run((fix + "\r\n") * 10 + "$GPGGA*ZZ\n" + line("PMTK010,001") + "\n" + empty,
    0, "valid=12 bad=1 fix_sentences=10 no_fix=1 other=1")
