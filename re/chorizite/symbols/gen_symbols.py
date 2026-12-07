#!/usr/bin/env python3
"""Convert Chorizite's address-enum .cs files into clean TSV symbol tables.

Each enum line looks like:   NAME = 0xADDRESS,
The NAME often has the source address appended (..._0x0048D033); we strip that
trailing _0x.... so the symbol name is clean, and keep the enum VALUE as the
authoritative virtual address. RVA = VA - 0x400000 (acclient.exe base, no ASLR).
"""
import os, re, sys, pathlib

SRC = pathlib.Path(os.environ.get("CHORIZITE_DIR", "chorizite")) / "Chorizite.NativeClientBootstrapper" / "AcClient"
OUT = pathlib.Path(__file__).resolve().parent
BASE = 0x400000

LINE = re.compile(r'^\s*([A-Za-z0-9_]+)\s*=\s*0x([0-9A-Fa-f]+)\s*,')

def convert(infile, outfile, strip_addr_suffix):
    rows = []
    for line in (SRC / infile).read_text(encoding="utf-8", errors="replace").splitlines():
        m = LINE.match(line)
        if not m:
            continue
        name, addr = m.group(1), int(m.group(2), 16)
        if strip_addr_suffix:
            name = re.sub(r'_0x[0-9A-Fa-f]+$', '', name)
        rva = addr - BASE if addr >= BASE else addr
        rows.append((addr, rva, name))
    rows.sort(key=lambda r: r[0])
    lines = ["# name\tVA\tRVA"]
    for addr, rva, name in rows:
        lines.append(f"{name}\t0x{addr:08X}\t0x{rva:06X}")
    (OUT / outfile).write_text("\n".join(lines) + "\n", encoding="utf-8")
    return len(rows)

n_ep = convert("enum_Entrypoint.cs", "entrypoints.tsv", strip_addr_suffix=False)
n_jmp = convert("enum_JMP.cs", "jumps.tsv", strip_addr_suffix=True)
n_call = convert("enum_Call.cs", "callsites.tsv", strip_addr_suffix=True)
print(f"entrypoints={n_ep} jumps={n_jmp} callsites={n_call}")
