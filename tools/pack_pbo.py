#!/usr/bin/env python3
"""Minimal, standards-compliant Arma 3 PBO packer (sreV header + SHA1 footer)."""
import hashlib
import os
import struct
import sys


def pack_pbo(src_dir: str, out_pbo: str, prefix: str | None = None) -> None:
    src_dir = os.path.abspath(src_dir)
    if not os.path.isdir(src_dir):
        raise SystemExit(f"Source directory not found: {src_dir}")

    # Check for $PBOPREFIX$ file if prefix not explicitly passed
    prefix_file = os.path.join(src_dir, "$PBOPREFIX$")
    if prefix is None and os.path.isfile(prefix_file):
        with open(prefix_file, "r", encoding="utf-8") as f:
            prefix = f.read().strip()

    entries: list[tuple[str, bytes, int]] = []
    for root, dirs, files in os.walk(src_dir):
        dirs.sort()
        files.sort()
        for fname in files:
            if fname == "$PBOPREFIX$":
                continue
            full = os.path.join(root, fname)
            rel = os.path.relpath(full, src_dir).replace("/", "\\")
            with open(full, "rb") as f:
                data = f.read()
            mtime = int(os.path.getmtime(full))
            entries.append((rel, data, mtime))

    buf = bytearray()

    # 1. Header property entry (sreV)
    buf.extend(b"\x00")                       # empty filename
    buf.extend(b"sreV")                       # packingMethod = 0x56657273 ('sreV')
    buf.extend(struct.pack("<IIII", 0, 0, 0, 0))
    if prefix:
        buf.extend(b"prefix\x00")
        buf.extend(prefix.encode("utf-8") + b"\x00")
    buf.extend(b"\x00")                       # end of properties

    # 2. File table entries
    for rel, data, mtime in entries:
        buf.extend(rel.encode("utf-8") + b"\x00")
        buf.extend(struct.pack("<IIIII", 0, len(data), 0, mtime, len(data)))

    # 3. Terminating empty entry
    buf.extend(b"\x00")
    buf.extend(struct.pack("<IIIII", 0, 0, 0, 0, 0))

    # 4. File payloads
    for _, data, _ in entries:
        buf.extend(data)

    # 5. Trailing 0x00 + SHA1 checksum of all preceding bytes
    sha1 = hashlib.sha1(buf).digest()
    buf.extend(b"\x00")
    buf.extend(sha1)

    os.makedirs(os.path.dirname(os.path.abspath(out_pbo)), exist_ok=True)
    with open(out_pbo, "wb") as f:
        f.write(buf)
    print(f"Packed {len(entries)} files -> {out_pbo} ({len(buf)} bytes, prefix={prefix!r})")


if __name__ == "__main__":
    if len(sys.argv) < 3:
        print("Usage: pack_pbo.py <src_dir> <out.pbo> [prefix]")
        sys.exit(2)
    pack_pbo(sys.argv[1], sys.argv[2], sys.argv[3] if len(sys.argv) > 3 else None)
