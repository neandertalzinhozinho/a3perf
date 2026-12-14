"""
Stage 1 Global Engine Mapper for Arma 3 x64 (build 154245) — IDAPython (IDA 9.3 headless).
Extracts in a single fast pass:
  - E3: Complete MSVC x64 RTTI classes, hierarchies, and Vtables (rtti_vtables.json)
  - E4: Engine strings, SQF command handlers, Dynamic Simulation & Job markers (strings_and_sqf.json)
  - E5/E6: Concurrency (CriticalSection/SRWLock/WaitOnAddress/TLS/Fiber) & Allocator (MemAlloc/MemFree)
           callers + ALL callers of JobManagerWait (0x40A320) & NativeParallelFor (0x138C700)
           (concurrency_and_alloc.json)
  - E2/E7: Balanced N-shard worklist covering all critical subsystem call trees & top simulation loops
           (shards/shard_0..N-1.json + worklist_meta.json)
"""
import json
import os
import struct
import time
from collections import deque

import ida_auto
import ida_bytes
import ida_funcs
import ida_nalt
import ida_name
import ida_segment
import ida_strlist
import ida_xref
import idaapi
import idautils


def get_env_int(key, default):
    try:
        return int(os.environ.get(key, str(default)))
    except Exception:
        return default


def read_cstring(buf, off, max_len=256):
    end = buf.find(b"\x00", off, min(len(buf), off + max_len))
    if end < 0:
        end = min(len(buf), off + max_len)
    return buf[off:end].decode("latin-1", errors="replace")


def demangle_msvc_td(raw_name):
    d = ida_name.demangle_name("??_R0" + raw_name[1:], 0)
    if d:
        return d.replace(" `RTTI Type Descriptor'", "").strip()
    return raw_name


def extract_rtti_and_vtables(base):
    t0 = time.time()
    seg_buffers = []
    text_ranges = []
    for seg_ea in idautils.Segments():
        seg = ida_segment.getseg(seg_ea)
        if not seg:
            continue
        sname = ida_segment.get_segm_name(seg) or ""
        sz = seg.end_ea - seg.start_ea
        if sname == ".text":
            text_ranges.append((seg.start_ea, seg.end_ea))
        if sname in (".rdata", ".data") and 0 < sz <= 128 * 1024 * 1024:
            raw = ida_bytes.get_bytes(seg.start_ea, sz)
            if raw:
                seg_buffers.append((sname, seg.start_ea - base, raw))

    def in_text(va):
        for lo, hi in text_ranges:
            if lo <= va < hi:
                return True
        return False

    # 1. Find all TypeDescriptors (.?AV / .?AU at +0x10)
    type_descs = {}  # td_rva -> class_name
    for sname, seg_rva, buf in seg_buffers:
        for prefix in (b".?AV", b".?AU"):
            pos = 0
            while True:
                idx = buf.find(prefix, pos)
                if idx < 0:
                    break
                pos = idx + 4
                if idx >= 0x10:
                    td_rva = seg_rva + idx - 0x10
                    mangled = read_cstring(buf, idx, 240)
                    if mangled.endswith("@@"):
                        type_descs[td_rva] = demangle_msvc_td(mangled)

    # 2. Find all CompleteObjectLocators (signature==1 and pSelf==col_rva and pTypeDescriptor in type_descs)
    cols = {}  # col_va -> (class_name, offset, chd_rva)
    rdata_lookup = {sname: (seg_rva, buf) for sname, seg_rva, buf in seg_buffers}
    for sname, seg_rva, buf in seg_buffers:
        if sname != ".rdata":
            continue
        limit = len(buf) - 24
        for off in range(0, limit, 4):
            sig, v_off, cd_off, td_rva, chd_rva, self_rva = struct.unpack_from("<IIIiii", buf, off)
            if sig == 1 and self_rva == (seg_rva + off) and td_rva in type_descs:
                col_va = base + seg_rva + off
                cols[col_va] = (type_descs[td_rva], v_off, chd_rva)

    # 3. Find all Vtables in .rdata ([vtable - 8] == col_va, [vtable + 0] in .text)
    classes = {}
    if ".rdata" in rdata_lookup:
        seg_rva, buf = rdata_lookup[".rdata"]
        limit = len(buf) - 16
        for off in range(0, limit, 8):
            ptr = struct.unpack_from("<Q", buf, off)[0]
            if ptr in cols:
                vtable_off = off + 8
                first_fn = struct.unpack_from("<Q", buf, vtable_off)[0]
                if not in_text(first_fn):
                    continue
                cls_name, v_off, chd_rva = cols[ptr]
                vtable_rva = seg_rva + vtable_off
                methods = []
                cur = vtable_off
                while cur + 8 <= len(buf) and len(methods) < 1024:
                    fn_va = struct.unpack_from("<Q", buf, cur)[0]
                    if not in_text(fn_va):
                        break
                    # Stop if we hit the COL pointer of the next vtable
                    if fn_va in cols:
                        break
                    methods.append(hex(fn_va - base))
                    cur += 8
                entry = classes.setdefault(cls_name, {"class": cls_name, "vtables": []})
                entry["vtables"].append({
                    "vtable_rva": hex(vtable_rva),
                    "subobject_offset": v_off,
                    "method_count": len(methods),
                    "methods_preview": methods[:64],
                    "all_methods": methods if any(k in cls_name for k in (
                        "World", "Entity", "Brain", "Group", "Center", "Sensor",
                        "Target", "Landscape", "Job", "Scene", "ObjectList", "Script", "GameState"
                    )) else []
                })

    interesting = [
        v for k, v in sorted(classes.items())
        if any(w in k.lower() for w in (
            "world", "entity", "person", "soldier", "vehicle", "transport",
            "brain", "group", "subgroup", "center", "sensor", "target",
            "landscape", "road", "objectlist", "scene", "job", "thread",
            "script", "gamestate", "dyn", "simul", "visib", "grid"
        ))
    ]
    return {
        "elapsed_sec": round(time.time() - t0, 2),
        "total_type_descriptors": len(type_descs),
        "total_complete_object_locators": len(cols),
        "total_classes_with_vtables": len(classes),
        "key_engine_classes_count": len(interesting),
        "key_engine_classes": interesting,
    }


def func_start_rva(base, ea):
    f = ida_funcs.get_func(ea)
    return (f.start_ea - base) if f else None


def callers_of_ea(base, target_ea):
    out = []
    seen = set()
    for xr in idautils.XrefsTo(target_ea, 0):
        f = ida_funcs.get_func(xr.frm)
        frva = (f.start_ea - base) if f else None
        callsite_rva = xr.frm - base
        key = (frva, callsite_rva)
        if key in seen:
            continue
        seen.add(key)
        out.append({
            "func_rva": hex(frva) if frva is not None else None,
            "func_size": (f.end_ea - f.start_ea) if f else 0,
            "callsite_rva": hex(callsite_rva),
        })
    return out


def extract_strings_and_sqf(base):
    t0 = time.time()
    keywords = (
        "enabledynamicsimulation", "dynamicsimulation", "enablesimulation",
        "enablesimulationglobal", "simulationenabled", "hideobject",
        "setviewdistance", "setobjectviewdistance",
        "jobvispar", "usens", "mtvehs", "csim", "dmomt", "endhl",
        "enfwork", "parallelfor", "eachframe", "waitonaddress",
        "tbb4malloc", "memalloc", "fastalloc", "rendering command buffer",
        "targetlist", "sensorlist", "aisubgroup", "aibrain", "aicenter"
    )
    hits = []
    dynsim_funcs = set()
    sc = ida_strlist.get_strlist_qty()
    si = ida_strlist.string_info_t()
    for i in range(sc):
        if not ida_strlist.get_strlist_item(si, i):
            continue
        raw = ida_bytes.get_strlit_contents(si.ea, si.length, si.type)
        if not raw:
            continue
        s = raw.decode("utf-8", errors="replace")
        sl = s.lower()
        if any(kw in sl for kw in keywords):
            refs = []
            for xr in idautils.XrefsTo(si.ea, 0):
                frva = func_start_rva(base, xr.frm)
                refs.append({
                    "xref_rva": hex(xr.frm - base),
                    "func_rva": hex(frva) if frva is not None else None
                })
                if frva is not None and ("simulation" in sl or "jobvis" in sl or "usens" in sl or "mtveh" in sl):
                    dynsim_funcs.add(frva)
                    # Also check data xrefs (e.g. SQF Unary/Binary command registration structs pointing to handler fn!)
                if frva is None:
                    # Inspect neighboring qwords in .rdata/.data table (SQF command descriptor!)
                    aligned = xr.frm & ~7
                    for delta in range(-24, 48, 8):
                        q = ida_bytes.get_qword(aligned + delta)
                        qf = ida_funcs.get_func(q)
                        if qf and qf.start_ea == q:
                            refs.append({
                                "table_fn_rva": hex(q - base),
                                "table_delta": delta
                            })
                            if "simulation" in sl:
                                dynsim_funcs.add(q - base)
            hits.append({
                "rva": hex(si.ea - base),
                "text": s[:200],
                "refs": refs[:24],
            })
    return {
        "elapsed_sec": round(time.time() - t0, 2),
        "matched_strings": len(hits),
        "dynsim_and_job_seed_funcs": [hex(x) for x in sorted(dynsim_funcs)],
        "items": hits,
    }, dynsim_funcs


def extract_imports_and_concurrency(base):
    t0 = time.time()
    sync_apis = {
        "EnterCriticalSection", "TryEnterCriticalSection", "LeaveCriticalSection",
        "InitializeCriticalSection", "InitializeCriticalSectionAndSpinCount", "InitializeCriticalSectionEx",
        "AcquireSRWLockExclusive", "AcquireSRWLockShared", "ReleaseSRWLockExclusive", "ReleaseSRWLockShared",
        "WaitOnAddress", "WakeByAddressSingle", "WakeByAddressAll",
        "WaitForSingleObject", "WaitForSingleObjectEx", "WaitForMultipleObjects", "WaitForMultipleObjectsEx",
        "TlsGetValue", "TlsSetValue", "FlsGetValue", "FlsSetValue",
        "ConvertThreadToFiber", "SwitchToFiber", "CreateFiber", "CreateThread",
        "MemAlloc", "MemFree", "MemSize", "MemAllocA", "MemFreeA", "MemFlushCache",
    }
    found_imports = {}

    nimps = ida_nalt.get_import_module_qty()
    for i in range(nimps):
        mname = ida_nalt.get_import_module_name(i) or ""

        def cb(ea, name, ordinal):
            if name and any(k.lower() == name.lower() for k in sync_apis):
                callers = callers_of_ea(base, ea)
                found_imports[f"{mname}!{name}"] = {
                    "iat_rva": hex(ea - base),
                    "caller_count": len(callers),
                    "callers": callers[:200],
                    "all_caller_funcs": sorted({c["func_rva"] for c in callers if c["func_rva"]}),
                }
            return True

        ida_nalt.enum_import_names(i, cb)

    # Known critical RV4 engine primitives in 154245
    key_primitives = {
        "JobManagerWait_0x40A320": 0x40A320,
        "NativeParallelFor_0x138C700": 0x138C700,
        "JobVisParSubmit_0x15C5D0": 0x15C5D0,
        "BatchDispatch_0x40BC20": 0x40BC20,
        "FiberGroupRun_0x4038A0": 0x4038A0,
        "SensorVisQuery_0x160050": 0x160050,
        "SensorMatrixRefresh_0x163F50": 0x163F50,
        "TerrainLOS_0x14F7850": 0x14F7850,
        "TerrainRay_0x14E4070": 0x14E4070,
        "TerrainRegion_0x161B5E0": 0x161B5E0,
    }
    prim_callers = {}
    for label, rva in key_primitives.items():
        cs = callers_of_ea(base, base + rva)
        prim_callers[label] = {
            "rva": hex(rva),
            "caller_count": len(cs),
            "callers": cs,
        }

    return {
        "elapsed_sec": round(time.time() - t0, 2),
        "imports": found_imports,
        "engine_primitives": prim_callers,
    }


def build_worklist_shards(base, conc_data, extra_seeds, num_shards):
    t0 = time.time()
    # Direct lock/tls/alloc function sets
    lock_funcs = set()
    tls_funcs = set()
    alloc_funcs = set()
    for imp_name, info in conc_data["imports"].items():
        low = imp_name.lower()
        fn_set = {int(x, 16) for x in info["all_caller_funcs"]}
        if any(w in low for w in ("criticalsection", "srwlock", "waitonaddress", "waitfor")):
            lock_funcs |= fn_set
        if any(w in low for w in ("tls", "fls", "fiber")):
            tls_funcs |= fn_set
        if "mem" in low:
            alloc_funcs |= fn_set

    # Core roots covering 100% of remaining frame time in v0.9.15 (Other + JobWait + uSens/LOS + SQF + DynSim)
    roots = {
        # Tree A: World::Simulate & Entity Simulation loops (Other = 11-48 ms)
        0x13E2F10, 0x13E5AF0, 0x13EBE20, 0x13E8A60, 0x13EBCF0,
        0x10F89D0, 0x10F8390, 0x138A8A0, 0x13C8710, 0x13EAB70,
        0x13E6E10, 0x139D8C0, 0x13D72A0,
        # Tree B: JobManagerWait callers & mystery 0x15250F0 / 0x404510 micro-jobs (JobWait = 6-15 ms)
        0x15250F0, 0x153CD80, 0x404510, 0x404580, 0x404A70,
        0x7B0284, 0x191A89D, 0x40A320, 0x409600, 0x406D10, 0x407B20, 0x40BC20, 0x138C700, 0x40C230,
        # Tree C: SensorList 12T jobVisPar <-> uSens & Terrain LOS
        0x13DA870, 0x162F70, 0x15E140, 0x15F420, 0x15C5D0, 0x15EC40, 0x15FE40, 0x15FE90,
        0x160050, 0x163F50, 0x13F1730, 0x161B5E0, 0x14DA270, 0x14F7850, 0x14F2520,
        0x14F15F0, 0x14E4070, 0x14F3E20, 0x14F4120, 0x14F4270, 0x14F3BF0,
        0x13C73D0, 0x13B1E40, 0x15B24E0, 0x158FD30, 0x7CDFA0, 0x7C74B0, 0x7CE6D0,
        # Tree D: Unscheduled SQF / EachFrame / ScriptVM / SceneDraw
        0x138C340, 0x4D5560, 0x369830, 0x37E620, 0x13EA130, 0x13CC1B0, 0x13CE410,
        # Tree E: Spatial quadtree & streaming
        0x12DD800, 0x12CBD30, 0x12DD9B0, 0x15559D0, 0x17EF9F0,
    }
    roots |= set(extra_seeds)

    # Add EVERY caller of JobManagerWait (0x40A320) and NativeParallelFor (0x138C700)!
    for prim_key in ("JobManagerWait_0x40A320", "NativeParallelFor_0x138C700", "BatchDispatch_0x40BC20"):
        for c in conc_data["engine_primitives"].get(prim_key, {}).get("callers", []):
            if c["func_rva"]:
                roots.add(int(c["func_rva"], 16))

    # Normalize roots to exact function starts
    valid_roots = set()
    for r in roots:
        f = ida_funcs.get_func(base + r)
        if f:
            valid_roots.add(f.start_ea - base)

    def direct_callees(fn_rva):
        f = ida_funcs.get_func(base + fn_rva)
        if not f:
            return []
        callees = set()
        for head in idautils.Heads(f.start_ea, f.end_ea):
            for xr in idautils.CodeRefsFrom(head, 0):
                cf = ida_funcs.get_func(xr)
                if cf and cf.start_ea == xr and cf.start_ea != f.start_ea:
                    callees.add(cf.start_ea - base)
        # Also inspect immediate data/offset refs inside the function (e.g., job functor callbacks / vtables!)
        for head in idautils.Heads(f.start_ea, f.end_ea):
            for dr in idautils.DataRefsFrom(head):
                cf = ida_funcs.get_func(dr)
                if cf and cf.start_ea == dr and cf.start_ea != f.start_ea:
                    callees.add(cf.start_ea - base)
        return sorted(callees)

    visited = {}  # rva -> depth
    callees_map = {}
    q = deque()
    for r in sorted(valid_roots):
        visited[r] = 0
        q.append((r, 0))

    max_depth = 3
    max_funcs = 2400
    while q and len(visited) < max_funcs:
        cur, d = q.popleft()
        cs = direct_callees(cur)
        callees_map[cur] = cs
        if d < max_depth:
            for nxt in cs:
                if nxt not in visited and len(visited) < max_funcs:
                    f = ida_funcs.get_func(base + nxt)
                    if f and (f.end_ea - f.start_ea) >= 16:
                        visited[nxt] = d + 1
                        q.append((nxt, d + 1))

    # Ensure callees_map populated for leaf layer
    for rva in list(visited.keys()):
        if rva not in callees_map:
            callees_map[rva] = direct_callees(rva)

    # Compute 3-hop transitive lock/tls/alloc flags
    trans_lock = set(lock_funcs)
    trans_tls = set(tls_funcs)
    trans_alloc = set(alloc_funcs)
    for _ in range(4):
        for rva, cs in callees_map.items():
            if any(c in trans_lock for c in cs):
                trans_lock.add(rva)
            if any(c in trans_tls for c in cs):
                trans_tls.add(rva)
            if any(c in trans_alloc for c in cs):
                trans_alloc.add(rva)

    items = []
    for rva, depth in visited.items():
        f = ida_funcs.get_func(base + rva)
        sz = (f.end_ea - f.start_ea) if f else 0
        fname = ida_name.get_name(base + rva) or f"sub_{base + rva:X}"
        items.append({
            "rva": hex(rva),
            "rva_int": rva,
            "name": fname,
            "size": sz,
            "depth": depth,
            "direct_lock": rva in lock_funcs,
            "transitive_lock": rva in trans_lock,
            "direct_tls": rva in tls_funcs,
            "transitive_tls": rva in trans_tls,
            "direct_alloc": rva in alloc_funcs,
            "transitive_alloc": rva in trans_alloc,
            "callees": [hex(c) for c in callees_map.get(rva, [])[:40]],
        })

    # Sort descending by function byte size for optimal LPT multi-process balancing
    items.sort(key=lambda x: x["size"], reverse=True)
    shards = [[] for _ in range(num_shards)]
    shard_loads = [0] * num_shards
    for it in items:
        idx = min(range(num_shards), key=lambda k: shard_loads[k])
        shards[idx].append(it)
        shard_loads[idx] += max(it["size"], 32)

    return {
        "elapsed_sec": round(time.time() - t0, 2),
        "root_count": len(valid_roots),
        "total_worklist_functions": len(items),
        "num_shards": num_shards,
        "shard_counts": [len(s) for s in shards],
        "shard_byte_loads": shard_loads,
    }, items, shards


def main():
    out_dir = os.environ.get("A3RE_OUT_DIR", r"d:\PROJETOS\ARMA3PERFORMANCE\scratch\re245\extracted")
    num_shards = get_env_int("A3RE_NUM_SHARDS", 8)
    os.makedirs(os.path.join(out_dir, "shards"), exist_ok=True)

    ida_auto.auto_wait()
    base = ida_nalt.get_imagebase()
    t_all = time.time()

    rtti = extract_rtti_and_vtables(base)
    with open(os.path.join(out_dir, "rtti_vtables.json"), "w", encoding="utf-8") as f:
        json.dump(rtti, f, indent=2)

    str_data, dynsim_seeds = extract_strings_and_sqf(base)
    with open(os.path.join(out_dir, "strings_and_sqf.json"), "w", encoding="utf-8") as f:
        json.dump(str_data, f, indent=2)

    conc = extract_imports_and_concurrency(base)
    with open(os.path.join(out_dir, "concurrency_and_alloc.json"), "w", encoding="utf-8") as f:
        json.dump(conc, f, indent=2)

    meta, all_items, shards = build_worklist_shards(base, conc, dynsim_seeds, num_shards)
    meta["total_stage1_sec"] = round(time.time() - t_all, 2)
    with open(os.path.join(out_dir, "worklist_meta.json"), "w", encoding="utf-8") as f:
        json.dump(meta, f, indent=2)
    with open(os.path.join(out_dir, "worklist_all.json"), "w", encoding="utf-8") as f:
        json.dump(all_items, f, indent=2)

    for idx, sh in enumerate(shards):
        with open(os.path.join(out_dir, "shards", f"shard_{idx}.json"), "w", encoding="utf-8") as f:
            json.dump(sh, f, indent=2)

    idaapi.qexit(0)


if __name__ == "__main__":
    main()
