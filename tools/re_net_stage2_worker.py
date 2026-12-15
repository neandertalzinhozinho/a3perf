import idc, idaapi, ida_funcs, ida_hexrays
import json, os, time

idaapi.auto_wait()
t0 = time.time()
shard_id = int(os.environ.get("A3PERF_SHARD_ID", "0"))
out_dir = r'd:\PROJETOS\ARMA3PERFORMANCE\scratch\re245\extracted_net_full'
shard_path = os.path.join(out_dir, 'shards', f'shard_{shard_id}.json')
dec_dir = os.path.join(out_dir, 'decompiled')

items = json.load(open(shard_path, encoding='utf-8'))
has_hr = ida_hexrays.init_hexrays_plugin()
ok = 0
fail = 0
hits_9d0 = []
hits_group_owner = []

for it in items:
    ea = int(it["ea"])
    rva = int(it["rva"], 16)
    cpath = os.path.join(dec_dir, f"0x{rva:07X}.c")
    if not has_hr:
        fail += 1
        continue
    try:
        cf = ida_hexrays.decompile(ea)
        if not cf:
            fail += 1
            continue
        code = str(cf)
        with open(cpath, 'w', encoding='utf-8') as fp:
            fp.write(f"// RVA: 0x{rva:07X} | VA: 0x{ea:X} | Size: {it['size']} B\n\n")
            fp.write(code)
        ok += 1
        # Fast static tagging while we have pseudocode in RAM!
        if "+ 2512" in code or "+ 0x9D0" in code or "headless" in code.lower():
            hits_9d0.append(hex(rva))
        if "groupowner" in code.lower() or "changeowner" in code.lower() or "+ 2512" in code:
            hits_group_owner.append(hex(rva))
    except Exception:
        fail += 1

res = {
    "shard_id": shard_id,
    "elapsed_sec": round(time.time() - t0, 2),
    "ok": ok,
    "fail": fail,
    "hits_headless_or_9d0": hits_9d0,
    "hits_owner": hits_group_owner,
}
with open(os.path.join(out_dir, f'shard_result_{shard_id}.json'), 'w', encoding='utf-8') as fp:
    json.dump(res, fp, indent=2)
idc.qexit(0)