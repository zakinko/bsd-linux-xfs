#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause
#
# Copyright (c) 2026 Showta Ishizaki <zakinko@snowrabbit.org>
#
# Stands in for xfsread when os/user/tests/corrupt.py runs, and writes down
# what that did to the image instead of reading it.  PRISTINE is the image as
# it was, and PATCHES the file to add to; patchdev.c reads it.
#
# usage: corrupt.py savediff.py image rounds

import os
import sys

STEP = 4096


def differences(a, b, size):
    """Runs of bytes that differ, none of them across a multiple of STEP."""
    off = 0
    while off < size:
        try:
            off = os.lseek(b, off, os.SEEK_DATA)
        except OSError:
            return
        off -= off % STEP
        x, y = os.pread(a, STEP, off), os.pread(b, STEP, off)
        if x != y:
            diff = [i for i in range(len(y)) if x[i] != y[i]]
            yield off + diff[0], x[diff[0]:diff[-1] + 1], \
                y[diff[0]:diff[-1] + 1]
        off += STEP


def main():
    img = sys.argv[-2]
    out = os.environ["PATCHES"]
    count = out + ".count"
    n = 1
    if os.path.exists(count):
        with open(count) as f:
            n = int(f.read()) + 1
    a = os.open(os.environ["PRISTINE"], os.O_RDONLY)
    b = os.open(img, os.O_RDONLY)
    with open(out, "a") as f:
        for off, old, new in differences(a, b, os.path.getsize(img)):
            f.write("%d %d %s %s\n" % (n, off, old.hex(), new.hex()))
    with open(count, "w") as f:
        f.write(str(n))


main()
