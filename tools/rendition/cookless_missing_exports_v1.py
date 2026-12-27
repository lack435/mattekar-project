"""Export the runtime loose files a loose root lacks or holds stale, and nothing else.

An upgrade that adds a corpus to production_pack_v1.RUNTIME_LOOSE_FILES leaves an existing loose
root one file short, and Local-set assembly then refuses it (issue #5696). One that changes what an
export step writes (a bumped ExportStep.version) leaves the old file in place, which a launch would
otherwise keep silently (#5568). This runs only the cached export steps that declare a missing file,
with the steps they depend on, and the steps whose recorded version is older, with the steps that
consume their outputs. The developer editor launch calls it before its reconcile; a player install
already runs the full cached export, where either case is a cache miss.
"""

from __future__ import annotations

from pathlib import Path

from tools.rendition import activation_v1 as activation
from tools.rendition import cookless_content_pack_v1 as pack
from tools.rendition import production_pack_v1 as production


def steps_writing(steps, outputs) -> list:
    """The steps that declare any of `outputs`, with every step they depend on, in declaration order."""
    steps = list(steps)
    wanted = {Path(output).resolve() for output in outputs}
    dependencies = pack._export_step_dependencies(steps)
    selected = {step.label for step in steps
                if any(Path(output).resolve() in wanted for output in step.outputs)}
    frontier = list(selected)
    while frontier:
        for label in dependencies[frontier.pop()]:
            if label not in selected:
                selected.add(label)
                frontier.append(label)
    return [step for step in steps if step.label in selected]


def stale_steps(steps, entries, *, dat=None, loose_root=None, source_dir=None) -> list:
    """The steps whose version is newer than the one their cache entry recorded (an entry without one
    recorded 1; a step never cached counts as 1), or whose pure-Python producer changed since the
    cache entry was written (#9878), with every step that consumes their outputs, in declaration
    order."""
    steps = list(steps)
    dependencies = pack._export_step_dependencies(steps)
    selected = {step.label for step in steps
                if step.version > (entries.get(step.label) or {}).get("version", 1)}
    dat_fingerprint = None
    dat_ready = (dat is not None
                 and all((Path(dat) / name).is_file() for name in pack.REQUIRED_DATS))
    for step in steps:
        if step.label in selected or step.uses_datpipe:
            continue
        producer = pack._step_producer_fingerprint(step)
        if producer is None:
            continue
        cached = entries.get(step.label)
        if isinstance(cached, dict) and "producer" in cached:
            if cached["producer"] != producer:
                selected.add(step.label)
            continue
        if not dat_ready:
            continue
        # Pre-producer cache entry (or uncached pure-Python step): verify once against the full
        # step fingerprint using the DATs, so an existing checkout catches stale biome recipes
        # without re-running an unchanged water build.
        if not isinstance(cached, dict) or not cached.get("fingerprint"):
            selected.add(step.label)
            continue
        if dat_fingerprint is None:
            dat_fingerprint = pack._dat_content_fingerprint(dat)
        try:
            expected = pack._step_fingerprint(
                step, dat_fingerprint, None, loose_root=loose_root, source_dir=source_dir)
        except OSError:
            selected.add(step.label)
            continue
        if cached["fingerprint"] != expected:
            selected.add(step.label)
    grew = True
    while grew:
        grew = False
        for step in steps:
            if step.label not in selected and dependencies[step.label] & selected:
                selected.add(step.label)
                grew = True
    return [step for step in steps if step.label in selected]


def stale_export_labels(dat) -> list[str]:
    """The labels stale_steps selects for this checkout's export cache: cheap, it runs nothing. Empty
    without the complete DATs, which could not re-export them."""
    if any(not (Path(dat) / name).is_file() for name in pack.REQUIRED_DATS):
        return []
    steps = pack.cookless_export_steps(Path(dat), pack.CONTENT_ACASSETS, pack.EXPORT_SOURCE_DIR)
    return [step.label for step in stale_steps(
        steps, pack._load_export_cache(pack.EXPORT_CACHE_PATH), dat=Path(dat))]


def export_missing_loose_files(dat, timings, *, max_workers=pack.DEFAULT_EXPORT_WORKERS) -> list[str] | None:
    """Exports the missing and the stale loose files. Returns the names still missing afterwards (empty
    when complete; a name no export step writes stays listed), or None when the DATs are absent or an
    export step failed."""
    loose_root = pack.CONTENT_ACASSETS
    missing = [name for name in production.RUNTIME_LOOSE_FILES if not (loose_root / name).is_file()]
    stale = stale_export_labels(dat)
    if not missing and not stale:
        return []
    if any(not (Path(dat) / name).is_file() for name in pack.REQUIRED_DATS):
        print(f"[cookless] cannot export {missing + stale}: the DAT folder {dat} is incomplete")
        return None

    stale_set = set(stale)
    stale_outputs: list[Path] = []

    def select(steps):
        wanted = {step.label for step in steps_writing(steps, [loose_root / name for name in missing])}
        changed = [step for step in steps if step.label in stale_set]
        wanted.update(step.label for step in changed)
        missing_inputs = [inp for step in changed for inp in step.inputs if not Path(inp).is_file()]
        if missing_inputs:
            wanted.update(step.label for step in steps_writing(steps, missing_inputs))
        stale_outputs.extend(output for step in changed for output in step.outputs)
        chosen = [step for step in steps if step.label in wanted]
        print("[cookless] exporting only: " + ", ".join(step.label for step in chosen), flush=True)
        return chosen

    if not pack.do_export(dat, timings, max_workers=max_workers, select_steps=select):
        # A failed step can leave a partial file behind. Nothing was there before, so remove it: the
        # Local-set preflight only checks that each name is a file, and the next launch must retry.
        for name in missing:
            activation.remove_name(loose_root / name, missing_ok=True)
        # Forget every stale step's entry, including a producer that succeeded, so the next launch
        # finds the whole closure stale again and retries a consumer that failed after it. If the cache
        # cannot be written, remove the closure's outputs instead: a missing file retries just as well.
        entries = pack._load_export_cache(pack.EXPORT_CACHE_PATH)
        if not all([pack._evict_cache_entry(pack.EXPORT_CACHE_PATH, entries, label) for label in stale]):
            for output in stale_outputs:
                activation.remove_name(output, missing_ok=True)
        return None
    return [name for name in missing if not (loose_root / name).is_file()]
