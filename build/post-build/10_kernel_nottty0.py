#!/usr/bin/env python3
"""Post-build: make the 2t57/2t80 kernel segment (NoTTY0).

The kernel image built from source has the builtin command line
  console=tty0 console=ttyS0,921600n1 ...
2t57..2t80 boot with the tty0 console replaced by `null` (the "NoTTY0" image,
12,291,864 B, sha256 c587c746...).  That change is a 4-byte string patch on
the decompressed Image, done here and then gzipped again.

Input : $TARGETS/kernel/Image.gz
Output: $TARGETS/kernel/Image.gz.nottty0
"""
import gzip
import os
from pathlib import Path


def main():
    targets = Path(os.environ.get("TARGETS", Path(__file__).resolve().parents[2] / "src" / "targets"))
    src = targets / "kernel" / "Image.gz"
    dst = targets / "kernel" / "Image.gz.nottty0"
    raw = gzip.decompress(src.read_bytes())
    n = raw.count(b"console=tty0 ")
    assert n == 1, f"expected exactly one 'console=tty0 ' in the built-in cmdline, got {n}"
    out = raw.replace(b"console=tty0 ", b"console=null ")
    dst.write_bytes(gzip.compress(out, compresslevel=9, mtime=0))
    print(f"[post-build] NoTTY0 kernel written: {dst} ({dst.stat().st_size} B)")


if __name__ == "__main__":
    main()
