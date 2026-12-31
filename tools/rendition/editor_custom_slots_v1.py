"""Keep a dev checkout's custom-DAT Local slots usable across Base changes (#9088).

tools/dev_custom_world.py prepares a slot against the Base the checkout has then, and the editor
refuses a slot built against another Base. The editor launch calls refresh(): a slot the Base moved
past is assembled again from its export cache, which takes seconds and needs no DATs. A slot that
cannot be is left as it is, still refused by the editor, and reported with the command that fixes it.
"""

from __future__ import annotations

from pathlib import Path

from tools.rendition import activation_v1 as activation
from tools.rendition import cookless_content_pack_v1 as pack
from tools.rendition import cookless_install_v1 as cookless_install
from tools.rendition import cookless_missing_exports_v1 as missing_exports
from tools.rendition import dat_overlay_v1
from tools.rendition import dat_source_v1 as dat_source
from tools.rendition import production_pack_v1 as production
from tools.rendition import shared_archives_v1 as shared_archives
from tools.rendition import strict_json

# Under the checkout: the export caches tools/dev_custom_world.py fills.
CACHE_RELATIVE = Path("ue") / "Saved" / "CustomWorlds"


def refresh(repo: Path, content_root: Path) -> list[dict]:
    """Check every slot the editor index lists and rebuild the outdated ones. Each result has `key`,
    `dat`, `status` (current, rebuilt, stale_exports or unusable) and, unless the slot is good, a
    `warning`."""
    rendition = content_root / "Mattekar" / "Rendition"
    local_root = activation.resolve_local_root(rendition / "Local")
    index = strict_json.loads((local_root / dat_source.EDITOR_SOURCES_NAME).read_bytes())
    base_id = production.validated_base_content_id(rendition / "Base")
    results = []
    for slot in index["slots"]:
        key, dat = dat_source.require_slot_key(slot["key"]), slot["dat"]
        result = {"key": key, "dat": dat}
        hint = _prepare_hint(dat, slot.get("overlay"))
        try:
            result["status"] = _refresh_slot(repo, content_root, local_root / key, key, dat, base_id)
            if result["status"] == "stale_exports":
                result["warning"] = (f"custom-DAT slot {key} ({dat}) works but holds content from before an "
                                     f"export step changed; {hint}")
        except (OSError, ValueError, KeyError, RuntimeError) as error:
            result["status"] = "unusable"
            result["warning"] = (f"custom-DAT slot {key} ({dat}) does not match this checkout and could not be "
                                 f"rebuilt: {error}. A session on it will be refused; {hint}")
        results.append(result)
    return results


def _prepare_hint(dat: str, overlay: str | None) -> str:
    patches = f' --server-overlay "{overlay}"' if overlay else ""
    return f'close the editor and run `py tools\\dev_custom_world.py prepare --dat "{dat}"{patches}`'


def _slot_mismatch(slot_root: Path, base_id: str) -> str | None:
    """Why the slot's active set is not one for this Base and runtime loose contract, or None."""
    try:
        _pointer, record = activation.inspect_active(slot_root)
    except (activation.ActivationError, OSError, ValueError) as error:
        return str(error)
    if record.value["built_against_base_content_id"] != base_id:
        return "it was built against another Base"
    if {entry.relative_name for entry in record.loose
            if not entry.relative_name.startswith(f"AcAssets/{shared_archives.SHARED_DIRECTORY}/")} != {
            f"AcAssets/{name}" for name in production.RUNTIME_LOOSE_FILES}:
        return "the runtime loose contract changed"
    return None


def _refresh_slot(repo: Path, content_root: Path, slot_root: Path, key: str, dat: str, base_id: str) -> str:
    """An export step counts as changed when its declared version was bumped, the rule the retail set's
    launch follows (#5568). The exporter's own fingerprint is no use here: it covers the datpipe
    binaries, which every build of them changes and a launch does not build."""
    mismatch = _slot_mismatch(slot_root, base_id)
    try:
        cache = dat_source.prepare_cache((repo / CACHE_RELATIVE).resolve(), key, adopt_legacy=False, create=False)
    except (OSError, ValueError) as error:
        if mismatch is None:  # the editor reads the slot, never its cache
            print(f"[custom world] the export cache of slot {key} cannot be read: {error}", flush=True)
            return "current"
        raise
    steps = pack.cookless_export_steps(Path(dat), cache / "AcAssets", cache / "export-source")
    entries = pack._load_export_cache(cache / dat_source.EXPORT_CACHE_NAME)
    stale = [step.label for step in missing_exports.stale_steps(
        steps, entries, dat=Path(dat),
        loose_root=cache / "AcAssets", source_dir=cache / "export-source")] if entries else []
    if mismatch is None:
        return "stale_exports" if stale else "current"
    if not entries:
        raise production.ProductionPackError(f"{mismatch}, and its export cache is gone")
    if stale:
        raise production.ProductionPackError(f"{mismatch}, and export steps changed since ({', '.join(stale)})")
    altered = [step.label for step in steps
               if (entries.get(step.label) or {}).get("outputs") != pack._output_stats(step.outputs)]
    if altered:
        raise production.ProductionPackError(
            f"{mismatch}, and its export cache is incomplete or was modified ({', '.join(altered)})")
    print(f"[custom world] rebuilding slot {key}: {mismatch}", flush=True)
    # The slot keeps the overlay records it was prepared from: its content is the same, on a new Base.
    records = slot_root / dat_overlay_v1.PREPARED_RECORDS_NAME
    prepared = records.read_bytes() if records.is_file() else None
    activation.reset_repair_required(slot_root)
    cookless_install._prepare_local_set(repo, content_root, base_id, cache, key)
    if prepared is not None:
        try:
            records.write_bytes(prepared)
        except OSError as error:
            print(f"[custom world] the server's changed places will draw from the DATs: {error}", flush=True)
    return "rebuilt"
