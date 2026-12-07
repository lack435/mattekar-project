"""Diagnostic: report the imported UE material properties (blend mode, two-sided, emissive) for a set
of model ids, to confirm datpipe's glTF alphaMode/emissive survived Interchange import. Read-only.

  AC_INSPECT_IDS=0x0100069a,0x020001bd  UnrealEditor-Cmd <uproject> -run=pythonscript \
      -script=ue/Tools/inspect_materials.py -unattended -nullrhi -stdout
"""
import os, json
import unreal

def env(n, d=""):
    v = os.environ.get(n); return v if v is not None else d

def blend_info(mat):
    """Return (effective_blend_mode, two_sided, class) for a UMaterialInterface. get_blend_mode()/
    is_two_sided() give the EFFECTIVE value (instance override resolved against the base), which is what
    the renderer uses -- unlike reading the base material's own properties."""
    bm = two = "?"
    cls = type(mat).__name__
    try:
        bm = str(mat.get_blend_mode())
    except Exception as e:
        bm = f"err:{e}"
    try:
        two = str(mat.is_two_sided())
    except Exception:
        try:
            ov = mat.get_editor_property("base_property_overrides")
            two = str(ov.get_editor_property("two_sided")) if ov else "?"
        except Exception:
            two = "?"
    return bm, two, cls

def main():
    ids = [s.strip().lower() for s in env("AC_INSPECT_IDS").split(",") if s.strip()]
    # Runtime manifests moved to AcAssets/manifests/ (ADR 0004 staging); fall back to the legacy root.
    mp_path = os.path.abspath(os.path.join(unreal.Paths.project_content_dir(), "AcAssets", "manifests", "setup_meshes.json"))
    if not os.path.exists(mp_path):
        mp_path = os.path.abspath(os.path.join(unreal.Paths.project_content_dir(), "AcAssets", "setup_meshes.json"))
    mp = json.load(open(mp_path))
    mp = {k.lower(): v for k, v in mp.items()}
    lines = []
    for i in ids:
        path = mp.get(i)
        if not path:
            lines.append(f"{i}: not in setup_meshes.json"); continue
        mesh = unreal.load_object(None, path)
        if not mesh:
            lines.append(f"{i}: mesh load failed {path}"); continue
        mats = mesh.get_editor_property("static_materials")
        lines.append(f"{i}: {len(mats)} material(s)")
        for sm in mats:
            mi = sm.get_editor_property("material_interface")
            if not mi:
                lines.append("    (empty slot)"); continue
            bm, two, cls = blend_info(mi)
            emis = "?"
            try:
                # glTF Interchange sets an 'emissiveFactor' vector param on the instance (0 when not emissive).
                ev = unreal.MaterialEditingLibrary.get_material_instance_vector_parameter_value(mi, "emissiveFactor")
                emis = f"({ev.r:.2f},{ev.g:.2f},{ev.b:.2f})"
            except Exception:
                emis = "n/a"
            lines.append(f"    {mi.get_name()} [{cls}]: blend={bm} two_sided={two} emissive={emis}")
    out = env("AC_INSPECT_OUT") or os.path.abspath(os.path.join(unreal.Paths.project_saved_dir(), "inspect_result.txt"))
    open(out, "w").write("\n".join(lines) + "\n")

main()
