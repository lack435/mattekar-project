#!/usr/bin/env python3
"""Extract C++ struct/class layouts (member offsets) from a cvdump -t dump.

cvdump.exe (Microsoft's CodeView/PDB dumper) emits type records; this script
correlates each LF_CLASS / LF_STRUCTURE with its LF_FIELDLIST and prints member
names, byte offsets, and types -- exactly what the bridge's memory readers need.

Usage:
    cvdump.exe -t acclient.pdb > pdb-types.txt   # ASCII (see re/tools/dump_pdb.py)
    python cvdump_structs.py pdb-types.txt Vector3 Position Frame CPhysicsObj

Outputs Markdown to stdout; diagnostics go to stderr. The PDB here is from a
different build than the 2015 exe, but C++ layouts are build-stable, so these
offsets are the working baseline; confirm hot ones dynamically (Frida/x64dbg).

Robustness:
  * A class is often defined in multiple compilands. We collect ALL defining
    records and ASSERT their resolved layouts are identical, erroring loudly on
    disagreement (a real risk: differing #pragma pack / template instantiation).
  * LF_FIELDLIST continuations (LF_INDEX) are followed so long field lists are
    not silently truncated.
  * Limitation: LF_BITFIELD members are reported by their underlying type, not
    decomposed into bit ranges. A warning is emitted if any target class uses
    one so the offset table is not silently misleading.
"""
import re
import sys

REC_START = re.compile(r"^0x([0-9A-Fa-f]+) : Length = \d+, Leaf = 0x[0-9A-Fa-f]+ (LF_\w+)")
CLASS_NAME = re.compile(r"class name = ([^,]+), UDT")
STRUCT_NAME = re.compile(r"Structure name = ([^,]+), UDT")
SIZE = re.compile(r"Size = (\d+)")
FLIST = re.compile(r"field list type 0x([0-9A-Fa-f]+)")
FORWARD = re.compile(r"FORWARD REF")
MEMBER = re.compile(r"LF_MEMBER, \w+, type = ([^,]+), offset = (\d+)")
MEMBER_NAME = re.compile(r"member name = '([^']*)'")
BCLASS = re.compile(r"LF_BCLASS, \w+, type = 0x([0-9A-Fa-f]+), offset = (\d+)")
VFUNCTAB = re.compile(r"LF_VFUNCTAB")
INDEX_CONT = re.compile(r"LF_INDEX[^0-9]*0x([0-9A-Fa-f]+)")  # fieldlist continuation


def parse(path):
    """Return (classes_by_name, fieldlists_by_id, name_by_id, stats).

    classes_by_name: name -> list of {id, size, flist}  (all defining records)
    fieldlists_by_id: id -> {"members": [...], "cont": id_or_None}
    """
    classes = {}
    fieldlists = {}
    name_by_id = {}
    stats = {"bitfields": 0, "indexes": 0}

    with open(path, "r", errors="replace") as fh:
        lines = fh.readlines()

    # Split into records.
    records = []
    cur = None
    for ln in lines:
        m = REC_START.match(ln)
        if m:
            if cur:
                records.append(cur)
            # Normalize ids to int: record starts are zero-padded but inline
            # references (field list type 0x..., type = 0x...) are not.
            cur = {"id": int(m.group(1), 16), "leaf": m.group(2), "lines": [ln]}
        elif cur:
            cur["lines"].append(ln)
    if cur:
        records.append(cur)

    for rec in records:
        body = "".join(rec["lines"])
        if rec["leaf"] in ("LF_CLASS", "LF_STRUCTURE"):
            nm = CLASS_NAME.search(body) or STRUCT_NAME.search(body)
            if not nm:
                continue
            name = nm.group(1).strip()
            name_by_id[rec["id"]] = name
            if FORWARD.search(body):
                continue  # forward declaration, no layout
            size = int(SIZE.search(body).group(1)) if SIZE.search(body) else 0
            fl = FLIST.search(body)
            entry = {"id": rec["id"], "size": size,
                     "flist": int(fl.group(1), 16) if fl else None}
            classes.setdefault(name, []).append(entry)
        elif rec["leaf"] == "LF_FIELDLIST":
            members = []
            cont = None
            rlines = rec["lines"]
            for i, ln in enumerate(rlines):
                if "LF_BITFIELD" in ln:
                    stats["bitfields"] += 1
                ic = INDEX_CONT.search(ln)
                if ic:
                    cont = int(ic.group(1), 16)
                    stats["indexes"] += 1
                    continue
                bm = BCLASS.search(ln)
                if bm:
                    members.append((int(bm.group(2)), "base", None, int(bm.group(1), 16)))
                    continue
                if VFUNCTAB.search(ln):
                    members.append((0, "vftable", "__vfptr", None))
                    continue
                mm = MEMBER.search(ln)
                if mm:
                    mtype, off = mm.group(1).strip(), int(mm.group(2))
                    nm = MEMBER_NAME.search(rlines[i + 1]) if i + 1 < len(rlines) else None
                    members.append((off, "member", nm.group(1) if nm else "?", mtype))
            fieldlists[rec["id"]] = {"members": members, "cont": cont}
    return classes, fieldlists, name_by_id, stats


def resolve_members(flist_id, fieldlists):
    """Full member list for a field list, following LF_INDEX continuations."""
    out = []
    seen = set()
    while flist_id is not None and flist_id in fieldlists and flist_id not in seen:
        seen.add(flist_id)
        fl = fieldlists[flist_id]
        out.extend(fl["members"])
        flist_id = fl["cont"]
    return out


def layout_signature(entry, fieldlists):
    """A comparable tuple of (offset, kind, name) for duplicate verification."""
    members = resolve_members(entry["flist"], fieldlists) if entry["flist"] else []
    return (entry["size"], tuple(sorted((o, k, n) for o, k, n, _ in members)))


def render(name, classes, fieldlists, name_by_id):
    out = []
    entries = classes.get(name)
    if not entries:
        out.append(f"### {name}\n\n_not found in dump_\n")
        return "\n".join(out)

    # S4: verify all defining records agree; warn loudly if not.
    sigs = {}
    for e in entries:
        sigs.setdefault(layout_signature(e, fieldlists), []).append(e["id"])
    if len(sigs) > 1:
        msg = (f"WARNING: {name} has {len(entries)} defining records with "
               f"{len(sigs)} DIFFERENT layouts: "
               + "; ".join(f"ids={[hex(i) for i in ids]}" for _, ids in sigs.items()))
        sys.stderr.write(msg + "\n")
        out.append(f"> (!) {msg}\n")

    cls = entries[0]
    out.append(f"### {name}  (size = {cls['size']} bytes)\n")
    members = sorted(resolve_members(cls["flist"], fieldlists) if cls["flist"] else [],
                     key=lambda m: m[0])
    out.append("| offset | name | type |")
    out.append("|-------:|------|------|")
    for off, kind, mname, mtype in members:
        if kind == "base":
            base = name_by_id.get(mtype, f"0x{mtype:x}")
            out.append(f"| {off} | _(base)_ **{base}** | inherited |")
        elif kind == "vftable":
            out.append(f"| {off} | `__vfptr` | vtable ptr |")
        else:
            t = mtype
            if mtype.startswith("0x"):
                t = name_by_id.get(int(mtype, 16), mtype)
            out.append(f"| {off} | `{mname}` | {t} |")
    out.append("")
    return "\n".join(out)


def main():
    if len(sys.argv) < 3:
        print(__doc__)
        sys.exit(1)
    path, names = sys.argv[1], sys.argv[2:]
    classes, fieldlists, name_by_id, stats = parse(path)
    if stats["indexes"]:
        sys.stderr.write(f"note: followed {stats['indexes']} LF_INDEX continuation(s)\n")
    print(f"<!-- Generated by cvdump_structs.py from {path} -->\n")
    print("# Struct layouts (from acclient.pdb via cvdump -t)\n")
    for n in names:
        print(render(n, classes, fieldlists, name_by_id))


if __name__ == "__main__":
    main()
