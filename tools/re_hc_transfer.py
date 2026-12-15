import idaapi, idautils, idc, ida_hexrays, ida_funcs, ida_bytes, json, os

idaapi.auto_wait()
base = idaapi.get_imagebase()
out_dir = r"d:\PROJETOS\ARMA3PERFORMANCE\scratch\re245\extracted_hc_transfer"
os.makedirs(out_dir, exist_ok=True)

targets = {"setgroupowner", "groupowner", "allgroups", "setowner", "clientowner", "isplayer"}
results = {}

for s in idautils.Strings():
    txt = str(s)
    low = txt.lower()
    if low in targets:
        ea = s.ea
        xrefs = []
        for xr in idautils.XrefsTo(ea):
            fn = ida_funcs.get_func(xr.frm)
            xrefs.append({
                "frm_rva": hex(xr.frm - base),
                "func_rva": hex(fn.start_ea - base) if fn else None,
                "type": xr.type,
            })
        results.setdefault(low, []).append({
            "text": txt,
            "str_rva": hex(ea - base),
            "xrefs": xrefs,
        })

decompiled_eas = {}
table_hits = {}

for name, items in results.items():
    for it in items:
        for xr in it["xrefs"]:
            frm_ea = base + int(xr["frm_rva"], 16)
            if xr["func_rva"]:
                f_ea = base + int(xr["func_rva"], 16)
                decompiled_eas[f_ea] = name
            else:
                ptrs = []
                for off in range(-64, 96, 8):
                    q = ida_bytes.get_qword(frm_ea + off)
                    fn = ida_funcs.get_func(q)
                    if fn and fn.start_ea == q:
                        ptrs.append({"off": off, "func_rva": hex(q - base)})
                        decompiled_eas[q] = f"{name}_off{off}"
                table_hits[f"{name}@{xr['frm_rva']}"] = ptrs

def try_decompile(tag, ea):
    rva = ea - base
    safe_tag = "".join(c if c.isalnum() or c == "_" else "_" for c in tag)
    path = os.path.join(out_dir, f"{safe_tag}_0x{rva:07X}.c")
    try:
        cf = ida_hexrays.decompile(ea)
        if cf:
            code = str(cf)
            with open(path, "w", encoding="utf-8") as f:
                f.write(f"// {tag} RVA 0x{rva:07X}\n")
                f.write(code)
            return path
    except Exception:
        pass
    return None

decompiled_summary = []
extra_eas = {}

for ea, tag in sorted(decompiled_eas.items()):
    path = try_decompile(tag, ea)
    decompiled_summary.append({"tag": tag, "rva": hex(ea - base), "path": path})
    fn = ida_funcs.get_func(ea)
    if fn and (fn.end_ea - fn.start_ea) < 0x1200:
        for head in idautils.Heads(fn.start_ea, fn.end_ea):
            for xr in idautils.XrefsFrom(head, 0):
                if xr.type in (idaapi.fl_CN, idaapi.fl_CF):
                    tfn = ida_funcs.get_func(xr.to)
                    if tfn and tfn.start_ea == xr.to and xr.to not in decompiled_eas:
                        extra_eas[xr.to] = f"{tag}_callee"

for ea, tag in sorted(extra_eas.items()):
    path = try_decompile(tag, ea)
    decompiled_summary.append({"tag": tag, "rva": hex(ea - base), "path": path})

with open(os.path.join(out_dir, "index.json"), "w", encoding="utf-8") as f:
    json.dump({"strings": results, "table_hits": table_hits, "decompiled": decompiled_summary}, f, indent=2)

idc.qexit(0)
