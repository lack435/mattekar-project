"""Synthesize shared_materials_*.gltf harvest files from a datpipe export.

Every datpipe glTF names materials by globally-unique AC surface id
(surface_0x08XXXXXX) and references textures from the shared textures/ dir by
globally-unique id (06XXXXXX.png); a full-world scan found zero conflicting
definitions per name. So the material graph can be imported ONCE: this script
scans setup_/gfxobj_/envcell_ glTFs, takes the first definition of each surface
(material JSON + its texture/sampler wiring, verbatim), and emits chunked
carrier glTFs -- one degenerate-quad mesh with one primitive per surface -- into
the datpipe output dir (so the relative textures/ URIs resolve).

import_assets.py imports these with AcSharedMaterialsPipeline in Harvest mode,
which drops the carrier meshes and lands each surface MIC / texture exactly once
under /Game/AcAssets/Shared/{Materials,Textures}. Model imports then run the
same pipeline in Reference mode and create no materials or textures at all.

Standalone python (no unreal module) -- runs outside the editor.

Usage: py ue/Tools/gen_shared_materials.py [--src <datpipe/out>] [--chunk 512]
"""
import argparse
import base64
import glob
import json
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import manifest_io  # noqa: E402  (path bootstrap above)

PREFIX = "shared_materials_"


def collect_surfaces(src):
    """First-seen definition per surface name: (material json, images-by-uri, sampler json)."""
    surfaces = {}   # name -> {"material": dict, "textures": {local key -> (uri, sampler dict)}}
    files = []
    for fam, subdir in (("setup", ""), ("gfxobj", ""), ("envcell", ""), ("skel", "skel")):
        # skel glTFs live in the out/skel subdir (datpipe export-skel-all --out), with their own
        # textures/ next to them; the others sit at the src root.
        fam_files = (glob.glob(os.path.join(src, subdir, f"{fam}_0x*.gltf"))
                     or glob.glob(os.path.join(src, f"{fam}_0x*.gltf")))
        if not fam_files:
            # A family missing from this export means its surfaces won't be harvested; imports of
            # that family later fall back to per-asset materials (the pipeline's per-surface disk
            # check), so this is safe -- but regenerate + re-run the harvest once it IS exported.
            print(f"warn: no {fam}_0x*.gltf under {src}; its surfaces won't be in the harvest",
                  file=sys.stderr)
        files += fam_files
    # datpipe's envcell surface carrier (envcell_surfaces.gltf): DEFINES every surface a dungeon cell
    # references, including per-cell tileset variants that are never baked into a shape mesh (so they
    # match none of the envcell_0x*.gltf globs above). Without harvesting these, a variant cell has no
    # shared MIC and the runtime falls back to the baked canonical tileset (wrong). See datpipe EnvCells.cs.
    carrier = os.path.join(src, "envcell_surfaces.gltf")
    if os.path.exists(carrier):
        files.append(carrier)
    else:
        print("warn: no envcell_surfaces.gltf under src; per-cell envcell variant surfaces won't be "
              "harvested (dungeon tileset variants may mistexture)", file=sys.stderr)
    for path in sorted(files):
        try:
            g = json.load(open(path))
        except Exception as e:
            print(f"warn: parse failed {path}: {e}", file=sys.stderr)
            continue
        # Image URIs are relative to the SOURCE glTF's dir, but the carrier files are emitted at
        # the src root -- so a subdir family's URIs (skel/textures/...) must be re-based.
        rel = os.path.relpath(os.path.dirname(path), src).replace(os.sep, "/")
        images = g.get("images", [])
        if rel != ".":
            images = [dict(im, uri=f"{rel}/{im['uri']}") if "uri" in im else im for im in images]
        textures = g.get("textures", [])
        samplers = g.get("samplers", [])
        for mat in g.get("materials", []):
            name = mat.get("name")
            if not name or name in surfaces:
                continue
            mat = json.loads(json.dumps(mat))  # deep copy, source stays untouched
            texrefs = {}

            def remap(node):
                """Replace glTF texture 'index' refs with placeholders keyed into texrefs."""
                if isinstance(node, dict):
                    if "index" in node and isinstance(node["index"], int):
                        ti = node["index"]
                        if 0 <= ti < len(textures):
                            tex = textures[ti]
                            uri = images[tex["source"]]["uri"] if "source" in tex else None
                            sampler = samplers[tex["sampler"]] if "sampler" in tex and tex["sampler"] < len(samplers) else None
                            if uri:
                                key = f"tex{len(texrefs)}"
                                texrefs[key] = (uri, sampler)
                                node["index"] = key   # placeholder; resolved at emit
                    for v in node.values():
                        remap(v)
                elif isinstance(node, list):
                    for v in node:
                        remap(v)

            remap(mat)
            surfaces[name] = {"material": mat, "texrefs": texrefs}
    return surfaces


def carrier_buffer():
    """One tiny triangle: 3 x vec3 position + 3 x vec2 uv, little-endian float32."""
    pos = struct.pack("<9f", 0, 0, 0, 1, 0, 0, 0, 1, 0)
    uv = struct.pack("<6f", 0, 0, 1, 0, 0, 1)
    data = pos + uv
    return {
        "uri": "data:application/octet-stream;base64," + base64.b64encode(data).decode(),
        "byteLength": len(data),
    }, len(pos)


def emit_chunk(src, index, names, surfaces):
    buffer, uv_offset = carrier_buffer()
    g = {
        "asset": {"version": "2.0", "generator": "acclient gen_shared_materials"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"mesh": 0, "name": f"{PREFIX}{index:03d}"}],
        "buffers": [buffer],
        "bufferViews": [
            {"buffer": 0, "byteOffset": 0, "byteLength": uv_offset},
            {"buffer": 0, "byteOffset": uv_offset, "byteLength": buffer["byteLength"] - uv_offset},
        ],
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3",
             "min": [0, 0, 0], "max": [1, 1, 0]},
            {"bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC2"},
        ],
        "materials": [],
        "images": [],
        "textures": [],
        "samplers": [],
        "meshes": [{"name": f"{PREFIX}{index:03d}", "primitives": []}],
    }
    image_idx = {}     # uri -> images[] index
    sampler_idx = {}   # canonical sampler json -> samplers[] index
    texture_idx = {}   # (uri, sampler key) -> textures[] index
    for name in names:
        entry = surfaces[name]
        mat = json.loads(json.dumps(entry["material"]))
        for key, (uri, sampler) in entry["texrefs"].items():
            if uri not in image_idx:
                image_idx[uri] = len(g["images"])
                g["images"].append({"uri": uri})
            skey = json.dumps(sampler, sort_keys=True) if sampler else None
            si = None
            if sampler is not None:
                if skey not in sampler_idx:
                    sampler_idx[skey] = len(g["samplers"])
                    g["samplers"].append(sampler)
                si = sampler_idx[skey]
            tkey = (uri, skey)
            if tkey not in texture_idx:
                texture_idx[tkey] = len(g["textures"])
                tex = {"source": image_idx[uri]}
                if si is not None:
                    tex["sampler"] = si
                g["textures"].append(tex)

            def resolve(node):
                if isinstance(node, dict):
                    if node.get("index") == key:
                        node["index"] = texture_idx[tkey]
                    for v in node.values():
                        resolve(v)
                elif isinstance(node, list):
                    for v in node:
                        resolve(v)

            resolve(mat)
        mat_i = len(g["materials"])
        g["materials"].append(mat)
        g["meshes"][0]["primitives"].append(
            {"attributes": {"POSITION": 0, "TEXCOORD_0": 1}, "material": mat_i})
    if not g["samplers"]:
        del g["samplers"]
    # Copied materials retain their glTF extensions. Rebuild the document-level
    # declaration from the actual chunk instead of maintaining a second hardcoded list.
    extensions_used = sorted({
        extension
        for material in g["materials"]
        for extension in material.get("extensions", {})
    })
    if extensions_used:
        g["extensionsUsed"] = extensions_used
    out = os.path.join(src, f"{PREFIX}{index:03d}.gltf")
    # These carrier glTFs are inputs to the shared-material harvest, and a torn one
    # would be submitted to Interchange as a valid file. Same atomic writer as the
    # manifests; compact separators preserve the previous bytes exactly.
    manifest_io.write_json_atomic(out, g, indent=None)
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", default=os.path.join(os.path.dirname(__file__), "..", "..", "datpipe", "out"))
    ap.add_argument("--chunk", type=int, default=512)
    args = ap.parse_args()
    src = os.path.abspath(args.src)

    surfaces = collect_surfaces(src)
    names = sorted(surfaces)
    print(f"{len(names)} distinct surfaces from {src}")

    # Remove stale chunks so a shrinking surface set doesn't leave orphans behind.
    for old in glob.glob(os.path.join(src, f"{PREFIX}*.gltf")):
        os.remove(old)

    outs = []
    for i in range(0, len(names), args.chunk):
        outs.append(emit_chunk(src, i // args.chunk, names[i:i + args.chunk], surfaces))
    print(f"wrote {len(outs)} harvest glTF(s): {outs[0] if outs else '-'} ..")


if __name__ == "__main__":
    main()
