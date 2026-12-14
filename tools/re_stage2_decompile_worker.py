"""
Stage 2 Parallel Hex-Rays Decompiler Worker for Arma 3 x64 (build 154245) — IDAPython (IDA 9.3 headless).
Decompiles its assigned shard (shard_<ID>.json), writes clean pseudocode (.c), and analyzes loop/virtual/mutation
characteristics for E7 parallelization ranking. Exits immediately via idaapi.qexit(0).
"""
import json
import os
import re
import time

import ida_auto
import ida_hexrays
import ida_nalt
import idaapi


LOOP_RE = re.compile(r"\b(for|while|do)\b")
VCALL_RE = re.compile(r"\(\s*\*\s*\(")
INTERLOCK_RE = re.compile(r"_Interlocked")
GLOBAL_WRITE_RE = re.compile(r"\b(?:qword|dword|byte|word|xmmword)_14[0-9A-Fa-f]+\s*=")


def main():
    out_dir = os.environ.get("A3RE_OUT_DIR", r"d:\PROJETOS\ARMA3PERFORMANCE\scratch\re245\extracted")
    shard_id = int(os.environ.get("A3RE_SHARD_ID", "0"))
    shard_path = os.path.join(out_dir, "shards", f"shard_{shard_id}.json")
    c_dir = os.path.join(out_dir, "decompiled")
    os.makedirs(c_dir, exist_ok=True)

    ida_auto.auto_wait()
    if not ida_hexrays.init_hexrays_plugin():
        with open(os.path.join(out_dir, f"worker_{shard_id}_error.txt"), "w", encoding="utf-8") as ef:
            ef.write("Hex-Rays plugin failed to initialize\n")
        idaapi.qexit(1)

    base = ida_nalt.get_imagebase()
    with open(shard_path, "r", encoding="utf-8") as f:
        items = json.load(f)

    t0 = time.time()
    results = []
    ok_count = 0
    fail_count = 0

    for item in items:
        rva = int(item["rva"], 16)
        ea = base + rva
        t_fn = time.time()
        try:
            cfunc = ida_hexrays.decompile(ea)
            if cfunc is None:
                raise RuntimeError("decompile returned None")
            code = str(cfunc)
            ok = True
            ok_count += 1
        except Exception as exc:
            code = f"// DECOMPILE_ERROR at RVA 0x{rva:X}: {exc}\n"
            ok = False
            fail_count += 1

        c_file = os.path.join(c_dir, f"0x{rva:07X}.c")
        header = (
            f"// RVA: 0x{rva:07X} | VA: 0x{ea:X} | Size: {item['size']} B | Depth: {item['depth']}\n"
            f"// DirectLock: {item['direct_lock']} | TransLock: {item['transitive_lock']} | "
            f"TransTLS: {item['transitive_tls']} | TransAlloc: {item['transitive_alloc']}\n\n"
        )
        with open(c_file, "w", encoding="utf-8") as cf:
            cf.write(header + code)

        loops = len(LOOP_RE.findall(code)) if ok else 0
        vcalls = len(VCALL_RE.findall(code)) if ok else 0
        atomics = len(INTERLOCK_RE.findall(code)) if ok else 0
        gwrites = len(GLOBAL_WRITE_RE.findall(code)) if ok else 0

        rec = dict(item)
        rec.update({
            "decompile_ok": ok,
            "decompile_ms": round((time.time() - t_fn) * 1000.0, 1),
            "lines": code.count("\n") + 1,
            "loops": loops,
            "virtual_calls": vcalls,
            "interlocked_ops": atomics,
            "global_writes": gwrites,
            "c_file": f"decompiled/0x{rva:07X}.c",
        })
        results.append(rec)

    summary = {
        "shard_id": shard_id,
        "elapsed_sec": round(time.time() - t0, 2),
        "ok_count": ok_count,
        "fail_count": fail_count,
        "results": results,
    }
    with open(os.path.join(out_dir, f"shard_result_{shard_id}.json"), "w", encoding="utf-8") as sf:
        json.dump(summary, sf, indent=2)

    idaapi.qexit(0)


if __name__ == "__main__":
    main()
