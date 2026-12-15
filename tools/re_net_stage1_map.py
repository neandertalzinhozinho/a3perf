import idc, idautils, idaapi, ida_funcs, ida_name
import json, os, time

t0 = time.time()
idaapi.auto_wait()
base = idaapi.get_imagebase()
out_dir = r'd:\PROJETOS\ARMA3PERFORMANCE\scratch\re245\extracted_net_full'
os.makedirs(out_dir, exist_ok=True)
os.makedirs(os.path.join(out_dir, 'shards'), exist_ok=True)
os.makedirs(os.path.join(out_dir, 'decompiled'), exist_ok=True)
os.makedirs(os.path.join(out_dir, 'logs'), exist_ok=True)

# 1. ALL xrefs to GNetworkManager (0x02506E38) — 100% of MP/SP/Host/HC checks in the entire game!
gnet_ea = base + 0x02506E38
gnet_funcs = set()
gnet_xrefs = []
for x in idautils.XrefsTo(gnet_ea):
    f = ida_funcs.get_func(x.frm)
    if f:
        gnet_funcs.add(f.start_ea)
        gnet_xrefs.append({"func_rva": hex(f.start_ea - base), "size": f.end_ea - f.start_ea, "xref_rva": hex(x.frm - base)})

# 2. Seed functions: CreateServer, NetworkServer::Init, NetworkServer ctor, LocalClient, HeadlessClient, Lobby
seeds = set(gnet_funcs)
for rva in [0x0E03580, 0x0F164D0, 0x0EDD160, 0x0ECF4A0, 0x0188970, 0x0F02EF0, 0x0D74BC0, 0x0C85730, 0x0CFDF80]:
    f = ida_funcs.get_func(base + rva)
    if f:
        seeds.add(f.start_ea)

# 3. ALL string xrefs for network / HC / groupOwner / mission loading / lobby / roles
needles = [
    "headless", "localclient", "groupowner", "clientowner", "ismultiplayer",
    "isserver", "hasinterface", "createserver", "networkserver", "networkclient",
    "networkmanager", "loadmission", "mpmissions", "singlemission", "selectplayer",
    "playable", "assignrole", "slot", "loopback", "changeowner", "transferowner",
    "virtualman", "steamMPMission", "RscDisplaySingleMission", "RscDisplayMultiplayer"
]
str_map = []
for s in idautils.Strings():
    try:
        st = str(s)
    except Exception:
        continue
    low = st.lower()
    if len(st) <= 96 and any(n in low for n in needles):
        refs = []
        for x in idautils.XrefsTo(s.ea):
            f = ida_funcs.get_func(x.frm)
            if f:
                seeds.add(f.start_ea)
                refs.append({"xref_rva": hex(x.frm - base), "func_rva": hex(f.start_ea - base)})
        if refs:
            str_map.append({"rva": hex(s.ea - base), "text": st, "refs": refs[:15]})

# 4. Expand 1-hop callers + callees around core NetworkServer/CreateServer/Headless seeds (capped cleanly)
core_expand = [0x0E03580, 0x0F164D0, 0x0EDD160, 0x0ECF4A0, 0x0188970, 0x0F02EF0, 0x0D74BC0, 0x0C85730]
for rva in core_expand:
    f = ida_funcs.get_func(base + rva)
    if not f:
        continue
    for x in idautils.XrefsTo(f.start_ea):
        cf = ida_funcs.get_func(x.frm)
        if cf:
            seeds.add(cf.start_ea)
    for ea in idautils.FuncItems(f.start_ea):
        for xr in idautils.CodeRefsFrom(ea, 0):
            tf = ida_funcs.get_func(xr)
            if tf:
                seeds.add(tf.start_ea)

# Build balanced worklist (filter huge >40KB functions)
worklist = []
for fea in sorted(seeds):
    f = ida_funcs.get_func(fea)
    if not f:
        continue
    sz = f.end_ea - f.start_ea
    if sz < 16 or sz > 45000:
        continue
    worklist.append({"rva": hex(fea - base), "ea": fea, "size": sz, "name": ida_name.get_name(fea) or f"sub_{fea:X}"})

# Split into 10 byte-balanced shards
num_shards = 10
shards = [[] for _ in range(num_shards)]
loads = [0] * num_shards
for item in sorted(worklist, key=lambda x: -x["size"]):
    idx = min(range(num_shards), key=lambda i: loads[i])
    shards[idx].append(item)
    loads[idx] += item["size"]

for i in range(num_shards):
    with open(os.path.join(out_dir, 'shards', f'shard_{i}.json'), 'w', encoding='utf-8') as fp:
        json.dump(shards[i], fp)

meta = {
    "elapsed_sec": round(time.time() - t0, 2),
    "gnet_xref_count": len(gnet_xrefs),
    "gnet_unique_funcs": len(gnet_funcs),
    "matched_strings_count": len(str_map),
    "total_worklist_functions": len(worklist),
    "shard_counts": [len(s) for s in shards],
    "shard_byte_loads": loads,
}
with open(os.path.join(out_dir, 'net_stage1_meta.json'), 'w', encoding='utf-8') as fp:
    json.dump(meta, fp, indent=2)
with open(os.path.join(out_dir, 'gnet_xrefs.json'), 'w', encoding='utf-8') as fp:
    json.dump(gnet_xrefs, fp, indent=2)
with open(os.path.join(out_dir, 'net_strings.json'), 'w', encoding='utf-8') as fp:
    json.dump(str_map, fp, indent=2)
idc.qexit(0)