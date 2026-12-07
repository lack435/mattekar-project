"""Source-file checks and fingerprints for the generated asset importer."""

import hashlib
import inspect
import json
import os

def gltf_fingerprint(gltf_path):
    """Content hash of a glTF and its sidecar .bin buffer, so a re-import can skip files whose
    bytes are unchanged. datpipe rewrites every file on each export (so mtimes always change even
    when the DATs -- which never change for this abandoned game -- produced identical geometry),
    so a content hash, not mtime, is what lets a re-run touch only what actually differs."""
    h = hashlib.sha1()
    for p in (gltf_path, os.path.splitext(gltf_path)[0] + ".bin"):
        try:
            with open(p, "rb") as f:
                for block in iter(lambda: f.read(1 << 20), b""):
                    h.update(block)
        except FileNotFoundError:
            pass  # .bin is optional (tiny meshes can be self-contained); hash what exists
    return h.hexdigest()


def gltf_has_importable_geometry(gltf_path):
    """Return False for a valid glTF that contains no mesh primitives.

    Some AC Setups/GfxObjs are non-visual records. datpipe still writes a small, valid
    asset-only glTF for them so the export remains complete and deterministic. UE 5.8
    changed Interchange's handling of these files: "nothing to import" is now logged as
    an Error, which makes an otherwise successful Python commandlet exit 1. Do not submit
    known-empty files to Interchange. Malformed/unreadable input deliberately returns True
    so the importer sees it and reports the real source error instead of silently skipping it.
    """
    try:
        with open(gltf_path, encoding="utf-8") as f:
            doc = json.load(f)
    except (OSError, ValueError, TypeError):
        return True
    meshes = doc.get("meshes")
    return bool(meshes and any(isinstance(mesh, dict) and mesh.get("primitives")
                               for mesh in meshes))


def files_fingerprint(paths, salt=""):
    """SHA-1 over a set of input files (each file's basename + bytes), for gating a whole singleton
    pass (terrain / overrides) that isn't keyed per-file. Sorted so order is stable; a file's presence
    is folded in via its name, so an added/removed input changes the hash even if the others don't.
    `salt` folds in a build-code version so a change to that pass's build code invalidates the gate
    without needing AC_IMPORT_FORCE (bump the version constant when you change the build logic)."""
    h = hashlib.sha1()
    h.update(salt.encode())
    for p in sorted(paths):
        h.update(b"\x00" + os.path.basename(p).encode())
        try:
            with open(p, "rb") as f:
                for block in iter(lambda: f.read(1 << 20), b""):
                    h.update(block)
        except OSError:
            pass  # missing input still contributes its name (so add/remove flips the hash)
    return h.hexdigest()


_BLOB_SAMPLE = 1 << 20  # head+tail bytes hashed per large blob (see blob_fingerprint)


def blob_fingerprint(paths, meta_path=None):
    """Cheap fingerprint for LARGE raw blobs (terrain_control.bin v1 was ~32 GiB): hash each file's
    (name + byte SIZE + first & last _BLOB_SAMPLE bytes), NOT its full content, so a gated nightly
    doesn't read tens of GB just to decide whether to re-copy. datpipe's terrain export is
    deterministic, so identical content => identical size; sampling the head+tail additionally catches
    a content change at equal size (a bake/exporter change rewrites the data throughout), and the small
    meta_path (terrain_world.json) is folded in whole. A change that alters ONLY the interior at exactly
    equal size would slip through -- AC_IMPORT_FORCE re-copies regardless. (Full content hashing here
    would defeat the gate's purpose: it would read the entire artifact every run.)"""
    h = hashlib.sha1()
    for p in sorted(paths):
        try:
            size = os.path.getsize(p)
            h.update(f"{os.path.basename(p)}:{size}".encode())
            with open(p, "rb") as f:
                h.update(f.read(_BLOB_SAMPLE))                 # head
                if size > _BLOB_SAMPLE:
                    f.seek(max(0, size - _BLOB_SAMPLE))
                    h.update(f.read(_BLOB_SAMPLE))             # tail
        except OSError:
            h.update(f"{os.path.basename(p)}:missing".encode())
    if meta_path:
        try:
            with open(meta_path, "rb") as f:
                h.update(f.read())
        except OSError:
            pass
    return h.hexdigest()


def code_salt(*funcs):
    """A salt derived from the SOURCE of the given build functions, so a change to that build code
    auto-invalidates the pass's input fingerprint -- no manual version bump to forget. This is what
    makes a material-graph tweak (with unchanged input files) actually rebuild on the next run instead
    of silently skipping. Falls back to a constant if source isn't retrievable (still gates on inputs)."""
    try:
        return hashlib.sha1("".join(inspect.getsource(f) for f in funcs).encode()).hexdigest()[:12]
    except (OSError, TypeError):
        return "nosrc"
