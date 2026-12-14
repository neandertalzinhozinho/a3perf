"""Offline triage for existing 154245 minidumps. Stack words are not unwound frames."""
import argparse
import mmap
import struct
from pathlib import Path

# Half-open search windows, not inferred function sizes.
WINDOWS = {
    "terrain_lock_reference": (0x2557DE0, 0x2557DE1),
    "terrain_acquire_return": (0x14F3EFE, 0x14F3EFF),
    "terrain_update_return": (0x14F3FD0, 0x14F3FD1),
    "allocation_return": (0x16A3F6, 0x16A3F7),
    "boot_return": (0x3D9ADD, 0x3D9ADE),
    "boot_outer": (0x191E2CE, 0x191E2CF),
    "visibility_caller": (0x162F70, 0x163F50),
    "visibility_submit": (0x15C5D0, 0x15C6D0),
    "visibility_item": (0x15EC40, 0x15ED40),
    "matrix_query": (0x160050, 0x160150),
    "matrix_refresh": (0x163F50, 0x164050),
    "terrain_collection": (0x161B5E0, 0x161B9E0),
    "terrain_tree": (0x14F4270, 0x14F4670),
}


def stack_words(data, sp, descriptor, ranges):
    # A thread descriptor may have a size but no file RVA. In that case the
    # stack can be embedded in a larger MemoryListStream region.
    for start, size, offset in (descriptor, *ranges):
        if not offset or offset + size > len(data) or not start <= sp < start + size:
            continue
        pos = offset + sp - start
        length = min(8192, start + size - sp)
        if length >= 8:
            return data[pos:pos + length - length % 8]
    return b""


def scan(data):
    def read(fmt, pos):
        return struct.unpack_from("<" + fmt, data, pos)

    if data[:4] != b"MDMP":
        raise ValueError("Expected a minidump")
    count, directory = read("II", 8)
    streams = {}
    for i in range(count):
        kind, _, offset = read("III", directory + 12 * i)
        streams[kind] = offset

    def records(kind, size):
        start = streams[kind]
        for i in range(read("I", start)[0]):
            yield start + 4 + size * i

    for mod in records(4, 108):
        base, _, _, _, name = read("QIIII", mod)
        length, = read("I", name)
        path = data[name + 4:name + 4 + length].decode("utf-16le")
        if path.lower().split(chr(92))[-1] == "arma3_x64.exe":
            break
    else:
        raise ValueError("Missing arma3_x64.exe module")

    hits = {key: set() for key in WINDOWS}
    ranges = [read("QII", p) for p in records(5, 16)] if 5 in streams else []
    # Windows x64 RTL_CRITICAL_SECTION, build 154245 terrain creation path.
    # A reference in a stack alone does not establish a wait or a write.
    lock = base + 0x2557DE0
    for addr, length, offset in ranges:
        if offset and offset + length <= len(data) and addr <= lock and lock + 40 <= addr + length:
            depth, owner = read("iQ", offset + lock - addr + 12)
            if depth > 0 and owner:
                hits["terrain_lock_owner"] = {owner}
            break
    threads = skipped = 0
    for thread in records(3, 48):
        threads += 1
        tid, = read("I", thread)
        start, size, offset, ctx_size, ctx = read("QIIII", thread + 24)
        if 6 in streams and tid == read("I", streams[6])[0]:
            ctx_size, ctx = read("II", streams[6] + 160)
        if not ctx or ctx_size < 256 or ctx + ctx_size > len(data):
            skipped += 1
            continue
        sp, = read("Q", ctx + 152)
        ip, = read("Q", ctx + 248)
        values = {ip - base}
        words = stack_words(data, sp, (start, size, offset), ranges)
        if words:
            values.update(x - base for x, in struct.iter_unpack("<Q", words))
        else:
            skipped += 1
        for label, (lo, hi) in WINDOWS.items():
            if any(lo <= x < hi for x in values):
                hits[label].add(tid)
    return threads, skipped, {k: sorted(v) for k, v in hits.items() if v}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dumps", type=Path, nargs="+")
    for dump in parser.parse_args().dumps:
        with dump.open("rb") as file, mmap.mmap(file.fileno(), 0, access=mmap.ACCESS_READ) as data:
            total, skipped, hits = scan(data)
            print(dump.name, "threads", total, "incomplete", skipped, "candidates", hits)
