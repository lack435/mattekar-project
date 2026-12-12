"""No-cook (cookless) content pipeline -- see ADR 0033.

The production make_content_pack path is validate -> build -> export -> IMPORT -> catalog -> LABEL ->
COOK -> place. A cookless build has no cooked pakchunk1: every runtime family resolves from loose
corpora admitted by the accepted Local set (Phase 1-3). So this orchestrator drops the three
editor/cook legs entirely:

    install the shipped Base game when --out is used
    -> validate DATs + Base
    -> build the Development GAME only for the developer --stage path
    -> cookless export leg (datpipe writes every RUNTIME_LOOSE_FILES corpus straight into the loose
       root; the sole derived preworld manifest is rebuilt in pure Python by cookless_manifests_v1)
    -> build_combined_catalog + zero-container assemble_local_candidate + activate
       (all via cookless_install_v1, which also retires any staged pakchunk1)

Base (pakchunk0) is a developer-cooked-once artifact and is NOT rebuilt here; it must already be in
the staged Content/Paks. Import (~95m) and cook (~16m) vanish; the corpus generators are heavy
(item-icons is the full 0x06 namespace, the sound corpus, the declared particle mesh closure), so the real
cost is honest export wall-clock, reported at the end.
"""

from __future__ import annotations

import argparse
from concurrent.futures import FIRST_COMPLETED, ThreadPoolExecutor, wait
import contextlib
import fnmatch
import hashlib
import json
import ntpath
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from dataclasses import dataclass
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO))
sys.path.insert(0, str(REPO / "tools"))

from tools import commit_charge  # noqa: E402
from tools.rendition import classic_runtime_policy_v1 as classic_runtime_policy  # noqa: E402
from tools.content_pipeline_contract import EDITOR_RECONCILE_DEFERRED  # noqa: E402
from tools.rendition import authority_v1 as authority  # noqa: E402
from tools.rendition import base_manifest_v1 as base_manifest  # noqa: E402
from tools.rendition import activation_v1 as activation  # noqa: E402
from tools.rendition import cookless_install_v1  # noqa: E402
from tools.rendition import cookless_validation_v1 as validation  # noqa: E402
from tools.rendition.cookless_validation_v1 import (  # noqa: E402
    AC_INSTALL_GUIDE, DAT_PROMPT_ENV, _confirm_incomplete_dats, _dat_validation_error,
    _has_readable_cell_directory)
from tools.rendition import cookless_manifests_v1 as manifests  # noqa: E402
from tools.rendition import dat_source_v1 as dat_source  # noqa: E402
from tools.rendition import dat_snapshot_v1 as dat_snapshot  # noqa: E402
from tools.rendition import biome_coverage_tier_v1 as biome_coverage  # noqa: E402
from tools.rendition import biome_family_dressing_tier_v1 as biome_family_dressing  # noqa: E402
from tools.rendition import biome_ground_fields_tier_v1 as biome_ground_fields  # noqa: E402
from tools.rendition import biome_town_wear_tier_v1 as biome_town_wear  # noqa: E402
from tools.rendition import meshrep_cache_v1 as meshrep_cache  # noqa: E402
from tools.rendition import process_speed, production_pack_v1 as production  # noqa: E402
from tools.rendition.cookless_export_cache_v1 import (  # noqa: E402  (re-exported)
    EXPORT_CACHE_SCHEMA, _evict_cache_entry, _export_step_dependencies, _hash_paths, _load_export_cache,
    _output_stats, _python_closure_fingerprint, _prior_path, _same_bytes, _set_aside_outputs, _settle_priors, _write_export_cache)

UPROJECT = str(REPO / "ue" / "Mattekar.uproject")
CONTENT_ACASSETS = REPO / "ue" / "Content" / "AcAssets"
STAGED_INSTALL_ROOT = REPO / "ue" / "Saved" / "StagedBuilds" / "Windows"
DATPIPE_PUBLISHED = REPO / "datpipe" / "datpipe.exe"
# Raw datpipe source manifests the two pure-Python producers consume. Kept OUT of the loose root:
# the raw-DID preworld_art.json here would otherwise collide with the object-path one we emit.
EXPORT_SOURCE_DIR = REPO / "ue" / "Saved" / "Rendition" / "CooklessExportSource"
EXPORT_CACHE_PATH = REPO / "ue" / "Saved" / "Rendition" / "CooklessExportCacheV1.json"
# ADR 0047: a player install keeps the DAT-export corpora, the export manifests and cache and
# the Local assembly work area in %LocalAppData%\Mattekar\cache\, shared by every installed
# version, instead of under the toolchain (--cache). None keeps the developer layout above.
CACHE_ROOT: Path | None = None
# #7539: the native client keeps a DAT-patching server's records in an overlay, one folder per server
# under <cache>/dat-overlay/, and names the last server it played in that root's `last-server`. The
# export reads the DATs through that server's folder (datpipe --dat-overlay); None reads them as installed.
DAT_OVERLAY: Path | None = None
DAT_OVERLAY_ROOT_NAME = "dat-overlay"
DAT_OVERLAY_MARKER = "last-server"
DAT_OVERLAY_HEADER = b"MKDO\x01\x00\x00\x00"


def _default_export_workers() -> int:
    logical_cpus = os.cpu_count() or 1
    # Eight independent DAT readers helped on a 32-thread Windows host. Limit that path to
    # machines that also have headroom in both physical RAM and system commit.
    if logical_cpus >= 32 and commit_charge.available_worker_memory() >= 32 * (1 << 30):
        return 8
    return max(1, min(4, (logical_cpus + 3) // 4))


DEFAULT_EXPORT_WORKERS = _default_export_workers()
# Leave headroom for slow disks and CPUs while bounding a stuck producer's wait.
EXPORT_STEP_TIMEOUT_SECONDS = 60 * 60

REQUIRED_DATS = (
    "client_portal.dat", "client_cell_1.dat",
    "client_highres.dat", "client_local_English.dat",
)


@dataclass(frozen=True)
class ExportStep:
    """One independently cacheable cookless export operation."""

    label: str
    command: tuple[str, ...]
    outputs: tuple[Path, ...]
    inputs: tuple[Path, ...] = ()
    # A Python producer (uses_datpipe=False): its entry script, whose import closure is the code
    # fingerprinted, and the data files it reads (Python source under them is not hashed raw).
    producer_script: Path | None = None
    producer_inputs: tuple[Path, ...] = ()
    uses_datpipe: bool = True
    # Some legacy exporters also write undeclared diagnostic GLTF sidecars. Name an earlier step when
    # those sidecars share a directory so the disposable diagnostics cannot be written concurrently.
    after: tuple[str, ...] = ()
    # Water optionally consumes its previous report. Preserve it through clean-output execution without
    # making that self-produced output part of the fingerprint (which would create a cycle).
    previous_output: Path | None = None
    previous_output_args: tuple[str, ...] = ()
    # Bump when the same inputs now give different outputs: a developer launch re-runs the step (#5568).
    version: int = 1


def configure_cache(cache: Path) -> None:
    """Re-root the generated export state under a shared cache folder (ADR 0047 cache\\)."""
    global CACHE_ROOT, CONTENT_ACASSETS, EXPORT_SOURCE_DIR, EXPORT_CACHE_PATH
    CACHE_ROOT = Path(cache).resolve()
    CONTENT_ACASSETS = CACHE_ROOT / "AcAssets"
    EXPORT_SOURCE_DIR = CACHE_ROOT / "export-source"
    EXPORT_CACHE_PATH = CACHE_ROOT / dat_source.EXPORT_CACHE_NAME


def _dat_overlay_inputs(folder):
    # Native login creates these headers even when the server sends no patches.
    # Datpipe sees no records in a header-only file, so it must not change the export key.
    for name in REQUIRED_DATS:
        path = folder / Path(name).with_suffix(".ovl")
        try:
            with path.open("rb") as stream:
                prefix = stream.read(len(DAT_OVERLAY_HEADER) + 1)
        except FileNotFoundError:
            continue
        if prefix and prefix != DAT_OVERLAY_HEADER:
            yield path


def resolve_dat_overlay(root: Path) -> Path | None:
    """Select the last played server's overlay, which may receive records during export."""
    try:
        key = (Path(root) / DAT_OVERLAY_MARKER).read_text(encoding="ascii").strip()
    except (OSError, UnicodeDecodeError):
        return None
    if not key or key.strip(".") == "" or any(char in key for char in "/\\:"):
        return None
    folder = Path(root) / key
    return folder if folder.is_dir() else None


def configure_dat_overlay(root: Path | None, *, server: Path | None = None) -> None:
    """Use an explicit server folder or the legacy last server under root."""
    global DAT_OVERLAY
    DAT_OVERLAY = server.resolve() if server is not None else (
        resolve_dat_overlay(root) if root is not None else None)


def _dat_args(dat):
    overlay = ["--dat-overlay", str(DAT_OVERLAY)] if DAT_OVERLAY is not None else []
    return ["--dat", str(dat)] + overlay


def _datpipe(dat, cmd_args):
    if DATPIPE_PUBLISHED.is_file():
        return [str(DATPIPE_PUBLISHED)] + _dat_args(dat) + list(cmd_args)
    return ["dotnet", "run", "--project", str(REPO / "datpipe"), "-c", "Release", "--no-build",
            "--"] + _dat_args(dat) + list(cmd_args)


def _observe_dat_source(dat) -> str:
    result = subprocess.run(_datpipe(dat, ("world-source-identity",)),
                            capture_output=True, text=True, timeout=60)
    if result.returncode:
        raise ValueError(result.stderr.strip() or result.stdout.strip()
                         or f"datpipe exited {result.returncode}")
    return dat_source.require_source_identity(result.stdout.strip())


def _dat_source_stamps(dat):
    return {
        "dat_files": dat_source.file_stamps(Path(dat) / name for name in REQUIRED_DATS),
        "overlay_files": (dat_source.file_stamps(_dat_overlay_inputs(DAT_OVERLAY))
                          if DAT_OVERLAY is not None else {}),
    }


def _prepare_dat_source(dat, cache: Path) -> dict:
    stamps = _dat_source_stamps(dat)
    with dat_snapshot.readable_dats(dat, REQUIRED_DATS, cache) as readable:
        iterations = _observe_dat_source(readable)
        digest = _dat_content_fingerprint(readable)
    if _dat_source_stamps(dat) != stamps:
        raise OSError("DAT input changed while Setup read it; run Setup again")
    return {"key": f"{iterations}-{digest}", "dat": dat,
            "overlay": str(DAT_OVERLAY) if stamps["overlay_files"] else None, **stamps}


def _require_unchanged_dat_source(dat, source: dict, *, exported: bool) -> None:
    try:
        if all(source[name] == stamps for name, stamps in _dat_source_stamps(dat).items()):
            return
    except OSError:
        pass
    if exported:
        # Some steps may already have committed hits using the initial fingerprint.
        EXPORT_CACHE_PATH.unlink(missing_ok=True)
    raise OSError("DAT input changed during processing; run Setup again")


def cookless_export_steps(dat, loose_root, source_dir):
    """Ordered cacheable steps that write every RUNTIME_LOOSE_FILES entry into loose_root.

    Corpora/bins/payload go straight to loose_root (extra datpipe byproducts land there too --
    harmless: the installer stages only the exact RUNTIME_LOOSE_FILES names). The pre-world source
    goes to source_dir and is transformed afterwards; particle playback maps are copied into the
    accepted Local root after their pair is validated."""
    def dp(args):
        return _datpipe(dat, args)

    water_output = loose_root / "payload" / "environment" / "water"
    biome_output = loose_root / "payload" / "environment" / "biome"
    water_source = loose_root / "water_reconstruction_source_v1.acws"
    water_command = [sys.executable, "-B",
                     str(REPO / "tools" / "water" / "reconstruction_v1.py"),
                     str(water_source), str(water_output)]
    previous_water_report = water_output / "reconstruction_report_v1.json"
    biome_command = [sys.executable, "-B",
                     str(REPO / "tools" / "biome" / "stage_production_group_v1.py"),
                       str(loose_root / "biome_production_source_v1.acbs"),
                       str(water_output / "water_masks.acwm"),
                       str(loose_root / "biome_scenery_footprints_v1.acbf"),
                       str(biome_output),
                         "--terrain-control", str(loose_root / "terrain_control.bin")]
    lr = str(loose_root)
    sd = str(source_dir)
    shared_corpora = [loose_root / "runtime-bound-mesh-corpus.accontent",
                      loose_root / "runtime-particle-meshes.accontent"]
    def step(label, command, outputs, *, inputs=(), producer_script=None, producer_inputs=(),
             uses_datpipe=True, after=(), previous_output=None, previous_output_args=(), version=1):
        return ExportStep(
            label=label,
            command=tuple(str(value) for value in command),
            outputs=tuple(Path(value) for value in outputs),
            inputs=tuple(Path(value) for value in inputs),
            producer_script=Path(producer_script) if producer_script is not None else None,
            producer_inputs=tuple(Path(value) for value in producer_inputs),
            uses_datpipe=uses_datpipe,
            after=tuple(after),
            previous_output=Path(previous_output) if previous_output is not None else None,
            previous_output_args=tuple(str(value) for value in previous_output_args), version=version,
        )

    water_script = REPO / "tools" / "water" / "reconstruction_v1.py"
    biome_script = REPO / "tools" / "biome" / "stage_production_group_v1.py"
    return [
        # List order is scheduling priority: among ready steps the scheduler starts the earliest
        # listed (issue #1923). The critical chain goes first -- envcell (terrain cut), water and
        # terrain feed the single-threaded biome bake, the export's tail -- then the long corpora,
        # then the small steps. Dependencies come from inputs/outputs and `after`, not from order.
        # --- critical chain: envcell + water + terrain -> biome payload group ---
        # V2 refreshes room archives that predate Original View's indexed mip chains.
        step("runtime envcell shapes + envcell bins",
             dp(["export-envcells", "--all", "--runtime-acsm", "--out", lr]),
             [loose_root / "runtime-envcell-shapes.accontent",
              loose_root / "landblock_envcells.bin",
              loose_root / "landblock_envcell_portals.bin",
              loose_root / "landblock_terrain_cut.bin",
              loose_root / "envcell_shapes.json"], version=2),
        step("water reconstruction source", dp(["export-water-reconstruction-source", "--out", lr]),
             [water_source]),
        step("build water reconstruction artifacts", water_command,
             [water_output / "water_index.acwb", water_output / "water_masks.acwm",
              water_output / "water_surface_registry.acwr", water_output / "water_tiles.acwt",
              water_output / "reconstruction_report_v1.json"],
               inputs=[water_source], producer_script=water_script,
               producer_inputs=[REPO / "tests" / "water" / "p0",
                              REPO / "tests" / "water" / "p1" / "classifier_overrides_v2.json",
                              REPO / "tests" / "presentation" / "p0" / "references"
                                     / "water-beach-fort-reference.json"],
             uses_datpipe=False, previous_output=previous_water_report,
             previous_output_args=["--previous-report", "{previous_output}",
                                   "--allow-incompatible-previous"]),
        step("terrain world", dp(["export-terrain-world", "--out", lr]),
             [loose_root / "terrain_control.bin", loose_root / "terrain_world.bin"]),
        step("biome production source", dp(["export-biome-production-source", "--out", lr]),
             [loose_root / "biome_production_source_v1.acbs"]),
        # One whole-world ACBF serves the sparse bake; a target the exporter failed closed
        # bakes as an ExclusionIncomplete block. Compact coverage is no longer baked here: the
        # whole-world tier ships in the Base (issue #1295, biome_coverage_tier_v1).
        step("biome scenery footprints",
             dp(["export-biome-scenery-footprints", "--all", "--out", lr]),
             [loose_root / "biome_scenery_footprints_v1.acbf"]),
        step("build biome production artifacts", biome_command,
             [biome_output / "biome_dressing.bin", biome_output / "biome_exclusions.bin",
              biome_output / "biome_species_bindings.json", biome_output / "dynamic_bounds.bin",
               biome_output / "production_report_v1.json"],
               inputs=[loose_root / "biome_production_source_v1.acbs",
                       water_output / "water_masks.acwm",
                       loose_root / "biome_scenery_footprints_v1.acbf",
                        loose_root / "terrain_control.bin"],
               producer_script=biome_script,
               # tools/biome for its data (data/, the outcrop recipes); its code is the closure.
               producer_inputs=[biome_script.parent,
                                REPO / "tests" / "biome" / "p0" / "contracts_v1",
                              REPO / "tests" / "water" / "p0",
                              REPO / "tests" / "presentation" / "p0" / "references"
                                     / "water-beach-fort-reference.json",
                              # The volcanic relief meshes the outcrop and wall builders fit
                              # (the bundle carries exactly these, make_product_bundle).
                              *(REPO / "ue" / "SourceArt" / "Mattekar" / "Rendition" / "Biome"
                                / "R3" / "VolcanicFractureRelief" / f"volcanic-fracture-{name}.mesh.json"
                                for name in ("crown", "flakes", "ribbon", "shelf", "split"))],
             uses_datpipe=False),
        # --- the long runtime corpora (.accontent) ---
        step("runtime restored textures", dp(["export-runtime-restored-textures", "--out", lr]),
             [loose_root / "runtime-restored-textures.accontent",
              loose_root / "runtime-restored-particles.json",
              loose_root / "runtime-restored-spell-icons.json",
              loose_root / "runtime-restored-item-icons.json",
              loose_root / "runtime-restored-sky.json"]),
        # Restored Characters (#2722): the joint tables of every human and creature Setup; the game
        # rounds the pieces itself.
        step("runtime restored characters",
             dp(["export-runtime-restored-parts", "--map",
                 str(REPO / "re" / "tools" / "data" / "setup_motiontable.world.json"), "--out", lr]),
             [loose_root / "runtime-restored-parts.accontent",
              loose_root / "runtime-restored-parts.json"],
             inputs=[REPO / "re" / "tools" / "data" / "setup_motiontable.world.json"]),
        # Zero-cook world-art A1: the broadened bound-mesh corpus carries every renderable 0x02 Setup
        # (composed from parts, keyed by Setup DID) so live objects render real meshes instead of cubes,
        # superseding the single-DID runtime-bound-mesh-0x02000001 slice.
        step("runtime bound mesh corpus",
             dp(["export-runtime-bound-static-mesh-corpus", "--out", lr]),
             [loose_root / "runtime-bound-mesh-corpus.accontent"]),
        step("weather coverage world", dp(["export-coverage", "--all", "--out", lr]),
             [loose_root / "landblock_coverage.bin", loose_root / "landblock_coverage.json"]),
        step("runtime item icons", dp(["export-runtime-item-icons", "--out", lr]),
             [loose_root / "runtime-item-icons.accontent"]),
        # Zero-cook world-art A2a: the broadened rig corpus carries every renderable skeletal Setup's
        # rig + idle loop (idle normalized per-Setup), so live characters/creatures render as animated
        # bodies instead of cubes -- superseding the single-DID runtime-rig-0x02000001 slice. The
        # harvested motion-table map broadens creature coverage well past the DAT-stored tables.
        step("runtime rig corpus",
             dp(["export-runtime-rig-corpus", "--map",
                 str(REPO / "re" / "tools" / "data" / "setup_motiontable.world.json"), "--out", lr]),
             [loose_root / "runtime-rig-corpus.accontent"],
             inputs=[REPO / "re" / "tools" / "data" / "setup_motiontable.world.json"]),
        # --- the small runtime corpora and DAT-authored semantics ---
        step("runtime terrain array", dp(["export-runtime-terrain-array", "--out", lr]),
             [loose_root / "runtime-terrain-array.acta"]),
        # Issue #1682: the Restored World Art terrain array, restored from the player's own DAT
        # terrain textures (DAT-derived Local content; never part of the Base).
        step("runtime restored terrain array",
             dp(["export-runtime-terrain-array-restored", "--out", lr]),
             [loose_root / "runtime-terrain-array-restored.acta"]),
        # The product cursor catalog (hotspots, roles) is a real input: a hotspot fix must re-export
        # an installed corpus, not reuse the cached one (issue #2622).
        step("runtime cursors", dp(["export-runtime-cursors", "--out", lr]),
             [loose_root / "runtime-cursors.accontent", loose_root / "runtime-cursors.json"],
             inputs=[REPO / "tools" / "product_data" / "cursor-catalog-v1.json"]),
        step("runtime particle meshes", dp(["export-runtime-particle-meshes", "--out", lr]),
             [loose_root / "runtime-particle-meshes.accontent"]),
        step("runtime preworld art", dp(["export-runtime-preworld-art", "--out", lr]),
             [loose_root / "runtime-preworld-art.accontent"]),
        step("runtime sound corpus", dp(["export-runtime-sound-corpus", "--out", lr]),
             [loose_root / "runtime-sounds.accontent"]),
        step("runtime ambient profiles", dp(["export-ambient", "--out", lr]),
             [loose_root / "ambient_profiles.json"]),
        # Small DAT-authored semantics consumed directly from the accepted Local set. They
        # replace checkout-primary manifests; no imported UE payload paths are carried.
        step("runtime setup lights", dp(["export-setup-lights", "--out", lr]),
             [loose_root / "setup_lights.json"]),
        step("runtime setup part defaults", dp(["export-part-defaults", "--out", lr]),
             [loose_root / "setup_part_defaults.json"]),
        step("runtime surface response", dp(["export-surface-response", "--out", lr]),
             [loose_root / "surface_response.json"]),
        step("runtime weather profiles", dp(["export-weather", "--out", lr]),
             [loose_root / "weather_profiles.json"]),
        step("runtime spell icons", dp(["export-runtime-spell-icons", "--out", lr]),
             [loose_root / "runtime-spell-icons.accontent"]),
        # Issue #2345: the timed spells (name, category, power, duration, icon) behind estimated effects
        # on nameplates. A set without it shows no estimates.
        step("runtime spell effects", dp(["export-spell-effects", "--out", lr]),
             [loose_root / "spell_effects.json"]),
        # Issue #1437: the celestial disc textures (sun/moons, keyed by GfxObj DID) the lighting
        # controller resolves to draw Auberean's two moons from the AcSky channel.
        step("runtime celestial art", dp(["export-runtime-celestial-art", "--out", lr]),
             [loose_root / "runtime-celestial-art.accontent"]),
        # Issue #5668: Original View's sky meshes and BGRA8 textures (a pure DAT export).
        step("runtime original view sky", dp(["export-original-view-sky", "--out", lr]),
             [loose_root / "runtime-original-view-sky.accontent"], version=2),
        # Issue #5680: Original View's entity (~70 MB) and world scenery (~138 MB) model data, less what
        # the shared corpora carry byte for byte. Pure DAT exports (datpipe encodes the mip chains).
        step("runtime original view entities",
             dp(["export-runtime-original-view-entities", *shared_corpora, "--out", lr]),
             [loose_root / "runtime-original-view-entities.accontent"], inputs=shared_corpora),
        step("runtime original view scenery",
             dp(["export-runtime-original-view-scenery", *shared_corpora, "--out", lr]),
             [loose_root / "runtime-original-view-scenery.accontent"], inputs=shared_corpora, version=2),
        # Canonical source programs are already runtime-shaped Local JSON. They remain separate
        # from legacy flattened playback maps and use the same content hashing/staging contract.
        step("particle program catalog", dp(["export-particle-programs", "--out", str(loose_root)]),
             [loose_root / "particle_programs_v1.json"]),
        # --- world placement ---
        step("objects world", dp(["export-objects", "--all", "--out", lr]),
             [loose_root / "landblock_objects.bin", loose_root / "landblock_scenery.bin",
              loose_root / "landblock_object_cells.bin"],
             # Both whole-world exporters also emit overlapping diagnostic gfxobj_*.gltf sidecars.
             after=["runtime envcell shapes + envcell bins"]),
        # --- raw sources transformed or pair-staged after every producer succeeds ---
        step("setup particle source manifest", dp(["export-particles", "--out", sd]),
             [source_dir / "setup_particles.json"]),
        step("script particle source manifest", dp(["export-scripts-all", "--out", sd]),
             [source_dir / "script_particles.json"],
             # Setup/script scans emit overlapping diagnostic gfxobj_*.gltf sidecars into source_dir.
             after=["setup particle source manifest"]),
        step("pre-world art source manifest", dp(["export-preworld-art", "--out", sd]),
             [source_dir / "preworld_art.json"],
             # This decoder also writes DID-keyed textures plus a fixed textures/_tmp scratch dir.
             after=["script particle source manifest"]),
    ]


def _dat_content_fingerprint(dat):
    installed = _hash_paths((Path(dat) / name for name in REQUIRED_DATS), root=dat)
    if DAT_OVERLAY is None:
        return installed
    # The overlay's records are part of what the export reads: a new patch re-runs it.
    inputs = list(_dat_overlay_inputs(DAT_OVERLAY))
    if not inputs:
        return installed
    overlay = _hash_paths(inputs, root=DAT_OVERLAY)
    return hashlib.sha256(f"{installed}:{overlay}".encode()).hexdigest()


def _datpipe_binary_fingerprint():
    if DATPIPE_PUBLISHED.is_file():
        # Product bundles publish a self-contained single file. Hash siblings too so a developer's
        # non-single-file publish cannot leave an unchanged apphost blessing changed DLL payloads.
        files = [DATPIPE_PUBLISHED]
        files.extend(path for path in DATPIPE_PUBLISHED.parent.iterdir()
                     if path.is_file() and path != DATPIPE_PUBLISHED
                     and path.suffix.lower() in {".dll", ".json"})
        return _hash_paths(files, root=DATPIPE_PUBLISHED.parent)
    output_root = REPO / "datpipe" / "bin" / "Release"
    files = [path for path in output_root.rglob("*") if path.is_file() and path.suffix.lower() in {".dll", ".exe", ".json"}
             and "win-x64" not in path.relative_to(output_root).parts]  # not the bundle's publish output (#7306)
    if not any(path.name.lower() == "datpipe.dll" for path in files):
        raise FileNotFoundError(f"built datpipe.dll missing under {output_root}")
    return _hash_paths(files, root=output_root)


def _portable_command(command) -> list[str]:
    """The command with the machine-specific roots replaced by placeholders, so the same step in
    another installed version (versions\\<v>\\ is a different folder, with its own python\\), with
    the cache or the DATs elsewhere, has the same fingerprint (ADR 0047: the DAT export reruns only
    when its real inputs change). The content of those inputs is fingerprinted separately."""
    roots = sorted(((str(path), token) for path, token in (
        (REPO, "{repo}"), (Path(sys.executable), "{python}"),
        (CONTENT_ACASSETS, "{loose}"), (EXPORT_SOURCE_DIR, "{source}"))),
        key=lambda item: len(item[0]), reverse=True)
    portable = []
    after_dat = None
    for value in command:
        if after_dat == "{dat-overlay}":
            # Keep the real argv pointed at the live overlay. Its path only
            # distinguishes cache entries when DatPipe can read patch records.
            if any(_dat_overlay_inputs(Path(value))):
                portable.extend(("--dat-overlay", after_dat))
            after_dat = None
            continue
        if after_dat is not None:
            portable.append(after_dat)
            after_dat = None
            continue
        if value == "--dat-overlay":
            after_dat = "{dat-overlay}"
            continue
        after_dat = "{dat}" if value == "--dat" else None
        for root, token in roots:
            if value == root or value.startswith(root + os.sep) or value.startswith(root + "/"):
                value = token + value[len(root):].replace("\\", "/")
                break
        portable.append(value)
    return portable


def _step_fingerprint(step, dat_fingerprint, datpipe_fingerprint):
    inputs_fingerprint = _hash_paths(step.inputs, root=REPO) if step.inputs else None
    if step.uses_datpipe:
        producer_fingerprint = datpipe_fingerprint
    elif step.producer_script is not None:
        producer_fingerprint = {
            "code": _python_closure_fingerprint(step.producer_script, root=REPO),
            "data": _hash_paths(step.producer_inputs, root=REPO, skip_python=True),
        }
    else:
        producer_fingerprint = _hash_paths(step.producer_inputs, root=REPO)
    model = {
        "schema": EXPORT_CACHE_SCHEMA,
        "label": step.label,
        "command": _portable_command(step.command),
        # Steps that run on this Python (water, biome) depend on which Python it is; its path is
        # a placeholder above, so a version carrying a different interpreter must still miss.
        "python": None if step.uses_datpipe else sys.version,
        "previous_output_args": list(step.previous_output_args),
        "dat": dat_fingerprint,
        "producer": producer_fingerprint,
        "inputs": inputs_fingerprint,
    }
    if step.version != 1:  # absent at 1: the unversioned steps' fingerprints stay as they were
        model["version"] = step.version
    return hashlib.sha256(json.dumps(model, sort_keys=True, separators=(",", ":")).encode()).hexdigest()


def _execute_export_step(step, scratch_dir):
    """Run one cache miss without touching shared cache state.

    Returns (failure reason or None, stats to cache, timings). A successful step whose earlier outputs could
    not all be settled returns no stats: it is left uncached, so its next run settles them."""
    task_timings = []
    previous_dir = None
    command = list(step.command)
    priors = {}
    try:
        print(f"[cookless] {step.label} resources: {process_speed.describe_export_resources(scratch_dir)}", flush=True)
        priors = _set_aside_outputs(step.outputs)
        previous = priors.get(step.previous_output, step.previous_output)
        if previous is not None and previous.is_file():
            Path(scratch_dir).mkdir(parents=True, exist_ok=True)
            previous_dir = tempfile.TemporaryDirectory(
                prefix="cookless-previous-", dir=scratch_dir)
            preserved = Path(previous_dir.name) / step.previous_output.name
            shutil.copy2(previous, preserved)
            command.extend(value.format(previous_output=str(preserved))
                           for value in step.previous_output_args)
        if not _run(step.label, command, task_timings):
            failure = f"exit code {task_timings[-1][2]}" if task_timings else "process failed before reporting an exit code"
            return failure, None, task_timings
    except subprocess.TimeoutExpired as exc:
        return f"timed out after {exc.timeout:g} seconds", None, task_timings
    except OSError as exc:
        return f"preparing or running the step: {type(exc).__name__}: {exc}", None, task_timings
    finally:
        if previous_dir is not None:
            previous_dir.cleanup()

    settled = True
    try:
        current_stats = _output_stats(step.outputs)
        if current_stats is not None and priors:
            settled = _settle_priors(step.label, priors)
            current_stats = _output_stats(step.outputs)
    except Exception as exc:
        return f"inspecting outputs: {type(exc).__name__}: {exc}", None, task_timings
    if current_stats is None:
        missing = [str(path) for path in step.outputs
                   if not path.is_file() or path.stat().st_size == 0]
        return f"exit code 0, but did not produce required outputs: {missing}", None, task_timings
    return None, current_stats if settled else None, task_timings


def _run_cached_export_steps(steps, cache_path, dat_fingerprint, datpipe_fingerprint, timings,
                             *, use_cache=True, max_workers=DEFAULT_EXPORT_WORKERS, failure_lines=None):
    steps = list(steps)
    if max_workers < 1:
        raise ValueError("max_workers must be at least 1")
    try:
        dependencies = _export_step_dependencies(steps)
    except ValueError as exc:
        return _report_export_failure("resolve export dependencies", exc, failure_lines)

    entries = _load_export_cache(cache_path) if use_cache else {}
    if not use_cache:
        try:
            _write_export_cache(cache_path, entries)
        except OSError as exc:
            return _report_export_failure("clear export cache for forced rebuild", exc, failure_lines)

    pending = {step.label: step for step in steps}
    completed = set()
    running = {}
    failures = []

    with ThreadPoolExecutor(max_workers=max_workers, thread_name_prefix="cookless-export") as executor:
        while pending or running:
            # Preserve declaration order among equally-ready work for stable submission and warm-hit order.
            made_progress = True
            while not failures and made_progress and len(running) < max_workers:
                made_progress = False
                for label, step in list(pending.items()):
                    if not dependencies[label].issubset(completed):
                        continue
                    made_progress = True
                    del pending[label]
                    try:
                        fingerprint = _step_fingerprint(
                            step, dat_fingerprint, datpipe_fingerprint)
                        current_stats = _output_stats(step.outputs)
                    except OSError as exc:
                        failures.append((step.label, f"checking the export cache: {type(exc).__name__}: {exc}"))
                        break
                    cached = entries.get(step.label)
                    if (use_cache and isinstance(cached, dict)
                            and cached.get("fingerprint") == fingerprint
                            and cached.get("outputs") == current_stats):
                        print(f"[cookless] === {step.label} (cached) ===", flush=True)
                        timings.append((f"{step.label} (cached)", 0.0, 0))
                        completed.add(label)
                        break
                    # Invalidate before touching outputs. A failed forced rebuild must never leave an old
                    # entry that can make the next normal run skip retrying the failed step.
                    try:
                        _evict_cache_entry(cache_path, entries, step.label)
                    except OSError as exc:
                        failures.append((step.label, f"invalidating the export cache: {type(exc).__name__}: {exc}"))
                        break
                    future = executor.submit(_execute_export_step, step, Path(cache_path).parent)
                    running[future] = (step, fingerprint)
                    break

            if not running:
                if pending and not failures:
                    blocked = ", ".join(
                        f"{label} <- {sorted(dependencies[label] - completed)}"
                        for label in pending)
                    return _report_export_failure(
                        "resolve export dependencies", f"unresolved steps: {blocked}", failure_lines)
                break

            done, _ = wait(running, return_when=FIRST_COMPLETED)
            for future in done:
                step, fingerprint = running.pop(future)
                try:
                    failure, current_stats, task_timings = future.result()
                except Exception as exc:
                    failure, current_stats, task_timings = f"{type(exc).__name__}: {exc}", None, []
                timings.extend(task_timings)
                if failure is not None:
                    failures.append((step.label, failure))
                    continue
                if current_stats is not None:
                    entries[step.label] = dict(fingerprint=fingerprint, outputs=current_stats, version=step.version)
                    try:
                        _write_export_cache(cache_path, entries)
                    except OSError as exc:
                        failures.append((step.label, f"committing the export cache: {type(exc).__name__}: {exc}"))
                        continue
                completed.add(step.label)

    # Report after the other workers finish printing.
    for label, failure in failures:
        _report_export_failure(label, failure, failure_lines)
    return not failures


def _report_export_failure(label, failure, failure_lines):
    if isinstance(failure, Exception):
        failure = f"{type(failure).__name__}: {failure}"
    line = f"[cookless] export step failed: {label}: {failure}"
    if failure_lines is None:
        print(line, flush=True)
    else:
        failure_lines.append(line)
    return False


def _run(label, cmd, timings, *, export_step=True):
    print(f"[cookless] === {label} ===", flush=True)
    start = time.monotonic()
    timeout = EXPORT_STEP_TIMEOUT_SECONDS if export_step else None
    try:
        returncode = process_speed.run_process(cmd, cwd=str(REPO), timeout=timeout)
    except subprocess.TimeoutExpired:
        elapsed = time.monotonic() - start
        print(f"[cookless] {label}: {elapsed:6.1f}s (timed out)", flush=True)
        raise
    elapsed = time.monotonic() - start
    timings.append((label, elapsed, returncode))
    print(f"[cookless] {label}: {elapsed:6.1f}s (exit {returncode})", flush=True)
    return returncode == 0


def _check_player_dats(dat):
    return validation.check_player_dats(dat, DATPIPE_PUBLISHED, REQUIRED_DATS)


def validate(dat, stage):
    return validation.validate(dat, stage, REQUIRED_DATS)


def build_game(timings):
    cmd = [sys.executable, "-B", str(REPO / "tools" / "run_ubt.py"),
           "Mattekar", "Win64", "Development", f"-project={UPROJECT}", "-WaitMutex"]
    return _run("build Development game (Mattekar)", cmd, timings, export_step=False)


def _export_from(dat, timings, *, use_cache, max_workers, select_steps=None, failure_lines=None,
                 input_digest=None):
    print("[cookless] === fingerprint DATs + exporters ===", flush=True)
    start = time.monotonic()
    try:
        dat_fingerprint = input_digest if input_digest is not None else _dat_content_fingerprint(dat)
        datpipe_fingerprint = _datpipe_binary_fingerprint()
    except (OSError, ValueError) as exc:
        return _report_export_failure("fingerprint DATs + exporters", exc, failure_lines)
    elapsed = time.monotonic() - start
    timings.append(("fingerprint DATs + exporters", elapsed, 0))
    print(f"[cookless] export inputs: {elapsed:6.1f}s "
          f"(dat {dat_fingerprint[:12]}, datpipe {datpipe_fingerprint[:12]})", flush=True)
    print(f"[ACPACK] input_fingerprint {dat_fingerprint}:{datpipe_fingerprint}", flush=True)
    steps = cookless_export_steps(dat, CONTENT_ACASSETS, EXPORT_SOURCE_DIR)
    if select_steps is not None:
        try:
            steps = select_steps(steps)
        except ValueError as exc:
            return _report_export_failure("select export steps", exc, failure_lines)
    return _run_cached_export_steps(
        steps, EXPORT_CACHE_PATH, dat_fingerprint, datpipe_fingerprint, timings,
        use_cache=use_cache, max_workers=max_workers, failure_lines=failure_lines)


def do_export(dat, timings, *, use_cache=True, max_workers=DEFAULT_EXPORT_WORKERS, select_steps=None,
              failure_lines=None, input_digest=None):
    """Run the cookless export. `select_steps` narrows the step list to a subset (a partial export,
    as cookless_missing_exports_v1 runs); a partial export skips the derived pre-world manifest."""
    if DATPIPE_PUBLISHED.is_file():
        print(f"[cookless] using published datpipe: {DATPIPE_PUBLISHED}", flush=True)
    else:
        try:
            if not _run("build datpipe", ["dotnet", "build", str(REPO / "datpipe"), "-c", "Release"], timings):
                return _report_export_failure("build datpipe", f"exit code {timings[-1][2]}", failure_lines)
        except (OSError, subprocess.TimeoutExpired) as exc:
            return _report_export_failure("build datpipe", exc, failure_lines)
    try:
        CONTENT_ACASSETS.mkdir(parents=True, exist_ok=True)
        EXPORT_SOURCE_DIR.mkdir(parents=True, exist_ok=True)
    except OSError as exc:
        return _report_export_failure("prepare export directories", exc, failure_lines)
    with contextlib.ExitStack() as stack:
        # A running client holds the DATs open for writing, which datpipe's reader cannot share;
        # then every step reads one private copy (fingerprinted below, so the cache keys match).
        start = time.monotonic()
        try:
            readable = stack.enter_context(
                dat_snapshot.readable_dats(dat, REQUIRED_DATS, EXPORT_SOURCE_DIR.parent))
        except OSError as exc:
            return _report_export_failure("read the DATs", exc, failure_lines)
        if readable != Path(dat):
            timings.append(("copy DATs held open", time.monotonic() - start, 0))
        if not _export_from(readable, timings, use_cache=use_cache, max_workers=max_workers,
                            select_steps=select_steps, failure_lines=failure_lines, input_digest=input_digest):
            return False
    if select_steps is not None:
        return True
    # Character-creation semantics remain a compact Local manifest. Particle payload paths are no
    # longer synthesized: the runtime derives authorization identities from the raw playback maps.
    try:
        preworld_path = manifests.write_preworld_manifest(EXPORT_SOURCE_DIR, CONTENT_ACASSETS)
    except (OSError, ValueError) as exc:
        return _report_export_failure("write pre-world manifest", exc, failure_lines)
    print(f"[cookless] wrote {preworld_path.name}", flush=True)
    return True


_INSTALL_COPY_EXCLUDED_PREFIXES = (
    # Excluding the cooked AcAssets tree prevents checkout/import manifests from masking the
    # accepted Local loose-artifact routes.
    "mattekar/content/acassets/",
    # Exclude active Local plus retained diagnostic/rollback names such as Local-pre-*.
    "mattekar/content/mattekar/rendition/local",
    # The shipped Base tiers are mirrored separately so stale files from an earlier bundle are
    # removed, not accumulated (the Base identity binds exactly the mirrored set).
    "mattekar/content/mattekar/rendition/meshrepcache/",
    "mattekar/content/mattekar/rendition/biomecoverage/",
    "mattekar/content/mattekar/rendition/biomefamilydressing/",
    "mattekar/content/mattekar/rendition/biomegroundfields/",
    "mattekar/content/mattekar/rendition/biometownwear/",
    "mattekar/content/mattekar/rendition/worldsets/",
)
_INSTALL_COPY_EXCLUDED_FILES = {
    "mattekar/content/mattekar/rendition/install.lock",
    *(f"mattekar/content/paks/{name.lower()}" for name in production.LOCAL_CONTAINER_FILES),
}


@dataclass(frozen=True)
class BaseGameInstall:
    copied: int
    kept: int
    # Shipped Base tiers already installed byte for byte: nothing was staged for them, and the
    # place phase binds the installed directory where it stands.
    current_tiers: tuple = ()


# (tier module, label, error class) for each shipped Base tier the install mirrors.
_SHIPPED_TIERS = (
    (meshrep_cache, "meshrep cache", meshrep_cache.MeshRepCacheError),
    (biome_coverage, "biome coverage tier", biome_coverage.BiomeCoverageTierError),
    (biome_family_dressing, "biome family dressing tier",
     biome_family_dressing.BiomeFamilyDressingTierError),
    (biome_ground_fields, "biome ground fields tier",
     biome_ground_fields.BiomeGroundFieldsTierError),
    (biome_town_wear, "biome town wear tier", biome_town_wear.BiomeTownWearTierError),
)


def _installed_tier_matches_bundle(tier, game_source: Path, install_root: Path) -> bool:
    """Whether the installed tier already holds exactly the files the bundle's Base binds.

    A setup re-run or an update with an unchanged tier would otherwise re-copy every file into
    staging and swap the copy in, and on a system drive each fresh copy then waits on an
    antivirus scan when it is hashed (issue #1670). Proof is the bundle's own tier index
    sidecar: every installed file's name, length and SHA-256 must match it."""
    shipped = (game_source / "Mattekar" / "Content" / "Mattekar" / "Rendition" / "Base"
               / tier.SIDECAR_NAME)
    installed = tier.installed_cache_directory(install_root / "Mattekar" / "Content")
    if not shipped.is_file() or not os.path.lexists(installed):
        return False
    try:
        tier.validate_directory(installed, tier.parse(shipped.read_bytes()))
    except (OSError, ValueError):
        return False
    return True


def install_base_game(game_source: Path, install_root: Path) -> BaseGameInstall:
    """Copy the shipped Base game without importing any generated Local state."""
    game_source = game_source.resolve()
    install_root = install_root.resolve()
    if game_source == install_root or install_root.is_relative_to(game_source):
        raise ValueError("install root must not be the source game directory or one of its children")
    if not any((game_source / name).is_file() for name in ("Mattekar.exe", "AC.exe")):
        raise FileNotFoundError(f"Base game payload missing under {game_source}")

    copied = kept = 0
    for source in game_source.rglob("*"):
        if not source.is_file():
            continue
        relative = source.relative_to(game_source)
        key = relative.as_posix().lower()
        if key in _INSTALL_COPY_EXCLUDED_FILES or any(
                key.startswith(prefix) for prefix in _INSTALL_COPY_EXCLUDED_PREFIXES):
            continue
        destination = install_root / relative
        destination.parent.mkdir(parents=True, exist_ok=True)
        if destination.is_file():
            source_stat = source.stat()
            destination_stat = destination.stat()
            if (destination_stat.st_size == source_stat.st_size
                    and destination_stat.st_mtime_ns == source_stat.st_mtime_ns):
                kept += 1
                continue
        try:
            shutil.copy2(source, destination)
        except OSError as exc:
            raise OSError(f"cannot copy Base game file {source} -> {destination}: {exc}") from exc
        copied += 1
    # Each shipped Base tier goes to its staging sibling; prepare_content_root's
    # publish_base_identity swaps it into place together with the Base sidecars it binds. A tier
    # already installed exactly as shipped is left where it is and nothing is staged for it.
    current_tiers = []
    for tier, label, error in _SHIPPED_TIERS:
        staging = tier.staging_directory(install_root / "Mattekar" / "Content")
        try:
            if _installed_tier_matches_bundle(tier, game_source, install_root):
                # A staging directory an interrupted run left would otherwise be swapped in.
                if os.path.lexists(staging):
                    shutil.rmtree(staging)
                current_tiers.append(tier)
                continue
            mirrored = tier.mirror(
                tier.installed_cache_directory(game_source / "Mattekar" / "Content"), staging)
        except error as exc:
            raise OSError(f"cannot mirror the shipped {label}: {exc}") from exc
        copied += mirrored.copied
        kept += mirrored.kept
    return BaseGameInstall(copied, kept, tuple(current_tiers))


def _base_snapshot(stage: Path) -> dict[str, str]:
    """Name -> SHA-256 of every file in the installed Base metadata directory."""
    base = stage / "Mattekar" / "Content" / "Mattekar" / "Rendition" / "Base"
    return {path.relative_to(base).as_posix(): hashlib.sha256(path.read_bytes()).hexdigest()
            for path in sorted(base.rglob("*")) if path.is_file()}


def base_game_source(repo: Path = REPO) -> Path:
    """Select the shipped bundle payload, or the developer's existing staged Base."""
    candidates = (
        repo / "game",
        repo / "ue" / "Saved" / "StagedBuilds" / "Windows",
    )
    for candidate in candidates:
        if any((candidate / name).is_file() for name in ("Mattekar.exe", "AC.exe")):
            return candidate
    raise FileNotFoundError(
        "Base game payload missing (expected bundle/game or ue/Saved/StagedBuilds/Windows)")


def _mark(phase: int, total: int, step: str, status: str, elapsed: float = 0.0) -> None:
    """Emit the setup wizard's stable progress-marker contract."""
    print(f"[ACPACK] phase={phase}/{total} step={step} status={status} "
          f"elapsed={elapsed:.0f}", flush=True)


_HEX_DIGITS = set("0123456789abcdefABCDEF")


def _shape_key_nonzero(key: str) -> bool:
    """Whether the runtime loader would parse this shape key to a non-zero id (and thus keep the shape).

    Mirrors LoadEnvCellShapeSlots: strip an optional "0x", then a lenient Strtoui64(key, 16) over the
    leading hex-digit run. A key that parses to 0 (e.g. "0x00000000", or a non-hex string) is skipped.
    """
    body = key[2:] if key[:2].lower() == "0x" else key
    run = ""
    for char in body:
        if char in _HEX_DIGITS:
            run += char
        else:
            break
    return bool(run) and int(run, 16) != 0


def stage_envcell_slot_map(content_acassets: Path) -> Path:
    """Validate the exported envcell surface slot map before Local-set assembly.

    export-envcells writes envcell_shapes.json to the loose-root ROOT and the cookless runtime resolves
    that exact Local artifact. Without a usable map, EnvCellShapeSlots is empty and ApplyEnvCellSurfaces early-returns,
    and every interior keeps its mesh's baked canonical tileset (wrong for variant cells like dungeons).
    A whole-world export always has interior shapes, so an unparseable or empty map means a broken export
    -- fail closed rather than ship a silently unretextured world. Called for BOTH the full-export and
    --skip-export paths (a pre-fix loose tree has the map at the root but not yet under manifests).
    Raises FileNotFoundError if the map is absent, ValueError if it is malformed or empty. Returns the
    validated Local source path.
    """
    source = content_acassets / "envcell_shapes.json"
    if not source.is_file():
        raise FileNotFoundError(f"envcell slot map missing: {source} (run the cookless export first)")
    try:
        data = json.loads(source.read_text())
    except (OSError, ValueError) as exc:
        raise ValueError(f"envcell slot map is not valid JSON: {source}: {exc}") from exc
    # A non-object root (`[]`, `null`) is malformed; guard before `.get` so it fails as ValueError, not
    # an uncaught AttributeError.
    shapes = data.get("shapes") if isinstance(data, dict) else None
    if not isinstance(shapes, dict) or not shapes:
        raise ValueError(f"envcell slot map has no shapes (broken export?): {source}")
    # Require at least one shape the runtime loader would actually use -- otherwise the map stages
    # "successfully" but ApplyEnvCellSurfaces iterates nothing and every interior keeps its baked
    # canonical tileset. LoadEnvCellShapeSlots (AcAssetLibrary.cpp) accepts a shape only when its key
    # parses NON-ZERO as hex (lenient Strtoui64) AND its value is an object; a zero key (e.g.
    # "0x00000000") is skipped, and an empty per-shape object adds no slots. So require at least one
    # shape with a non-zero key AND a non-empty slot map. We deliberately stop there: the loader is
    # otherwise tolerant (skips individual malformed entries, and slot names are matched against the mesh
    # at spawn -- which staging cannot see), so a stricter per-entry gate would false-reject usable maps.
    if not any(_shape_key_nonzero(key) and isinstance(slots, dict) and slots
               for key, slots in shapes.items()):
        raise ValueError(
            f"envcell slot map has no usable shape (non-zero key with slots; broken export?): {source}")
    return source


# Paths, relative to the loose root, that an earlier export wrote and this one no longer does: Local
# contract files that left RUNTIME_LOOSE_FILES, and byproducts of steps that were retired or moved
# into a Base tier. The export never overwrites them, so without a prune they stay on disk
# indefinitely (a developer's ue/Content/AcAssets, a player's cache\AcAssets), where a stale copy can
# hide a producer that is gone (#4455; the wide Olthoi rooms hid their failed install that way,
# #1690). When an entry leaves RUNTIME_LOOSE_FILES, add it here.
RETIRED_LOOSE_PATHS = (
    "landblock_envcell_sweep.bin",                  # #4449: dungeon courses sweep at run time
    "landblock_olthoi_wide_rooms.bin",              # #4432: wide rooms generate at run time
    "runtime-restored-skins.accontent",             # #2722: per-part outfits replaced fused skins
    "runtime-restored-skins.json",
    "payload/environment/biome/biome_town_wear_catalog_v1.json",   # #2620: a Base tier now
    "payload/environment/biome/biome_town_wear_v1.acbw",
    "payload/environment/biome/biome_compact_coverage.acbc",       # #1295: a Base tier now
    "payload/environment/biome/biome_compact_coverage_report_v1.json",
    "biome_scenery_footprint_report_v1.json",       # no longer written by the footprint export
    "_biome_compact_a0b0",                          # scratch folder of the retired compact bake
)

# Top-level names the export writes beside RUNTIME_LOOSE_FILES and its declared step outputs:
# datpipe's diagnostic sidecars and reports. Anything else at the top of the loose root is reported,
# not deleted (another tool, such as the legacy UE importer, may own it).
EXPORT_BYPRODUCT_PATTERNS = (
    "envcell_0x*.bin", "envcell_0x*.gltf", "gfxobj_0x*.bin", "gfxobj_0x*.gltf",
    "envcell_surfaces.bin", "envcell_surfaces.gltf", "textures",
    "ambient_coverage.json", "interface_coverage.json", "surface_response_coverage.json",
    "terrain_world.json", "biome_production_source_v1.json", "water_reconstruction_source_v1.json",
)


def _strictly_inside(root: Path, path: Path) -> bool:
    """Whether path resolves to something below root (not root itself, not elsewhere)."""
    root_real, path_real = os.path.realpath(root), os.path.realpath(path)
    try:
        return path_real != root_real and os.path.commonpath([root_real, path_real]) == root_real
    except ValueError:  # another drive
        return False


def _is_link(path: Path) -> bool:
    return path.is_symlink() or getattr(path, "is_junction", lambda: False)()


def prune_retired_loose_paths(loose_root: Path, retired=RETIRED_LOOSE_PATHS) -> list[str]:
    """Delete the retired paths under loose_root; returns the ones removed.

    Never touches a current contract file, anything that resolves outside loose_root, or a link (a
    junction or symlink is reported and left alone). A path that cannot be removed is reported and
    kept: the reconcile itself does not depend on it."""
    loose_root = Path(loose_root)
    current = set(production.RUNTIME_LOOSE_FILES)
    removed = []
    for name in retired:
        if name in current:
            print(f"[cookless] WARNING: {name} is retired and in RUNTIME_LOOSE_FILES; kept")
            continue
        path = loose_root / name
        if not os.path.lexists(path):
            continue
        # Any link on the way (a junctioned payload folder, say) would redirect the delete.
        on_the_way = [loose_root.joinpath(*Path(name).parts[:depth])
                      for depth in range(1, len(Path(name).parts) + 1)]
        if any(_is_link(step) for step in on_the_way):
            print(f"[cookless] WARNING: retired {name} is or lies under a link; left in place")
            continue
        if not _strictly_inside(loose_root, path):
            print(f"[cookless] WARNING: retired {name} is outside the loose root; left in place")
            continue
        try:
            if path.is_dir():
                activation.remove_tree(path)
            else:
                activation.remove_name(path)
        except OSError as exc:
            print(f"[cookless] WARNING: could not remove retired {name}: {exc}")
            continue
        removed.append(name)
    return removed


def unrecognized_loose_entries(loose_root: Path, steps=()) -> list[str]:
    """Top-level entries of loose_root that neither the Local contract, a step's declared output nor
    a known export byproduct accounts for, sorted."""
    loose_root = Path(loose_root)
    known = {name.split("/", 1)[0] for name in production.RUNTIME_LOOSE_FILES}
    for step in steps:
        for output in step.outputs:
            try:
                known.add(Path(output).relative_to(loose_root).parts[0])
            except ValueError:
                pass  # written outside the loose root (the export source folder)
    unknown = []
    with os.scandir(loose_root) as entries:
        for entry in entries:
            if entry.name in known or entry.name.startswith("."):
                continue
            if any(fnmatch.fnmatchcase(entry.name, pattern) for pattern in EXPORT_BYPRODUCT_PATTERNS):
                continue
            unknown.append(entry.name)
    return sorted(unknown)


def tidy_loose_root(loose_root: Path, steps=()) -> None:
    """Prune the retired paths, then report what else the export does not account for. Advisory:
    a failure here is reported and never fails the export."""
    try:
        removed = prune_retired_loose_paths(loose_root)
        unknown = unrecognized_loose_entries(loose_root, steps)
    except OSError as exc:
        print(f"[cookless] WARNING: could not tidy the loose root {loose_root}: {exc}")
        return
    if removed:
        print(f"[cookless] removed {len(removed)} retired loose file(s): {', '.join(removed)}",
              flush=True)
    if unknown:
        shown = ", ".join(unknown[:10]) + (f" (+{len(unknown) - 10} more)" if len(unknown) > 10 else "")
        print(f"[cookless] WARNING: {len(unknown)} loose file(s) in {loose_root} that this export does "
              f"not produce: {shown}. If one was retired from the Local contract, add it to "
              "RETIRED_LOOSE_PATHS.", flush=True)


def _tidy_export_loose_root(dat) -> None:
    """Tidy the loose root after a successful export, a player's --cache root included (#4666).

    That cache is shared by every installed version (ADR 0047), and pruning it is still safe: each
    version's activated Local set holds its own name for every artifact (a hard link the seal does
    not stop being removed, or a copy), so removing the cache's name never changes a set. The bytes
    are freed once the last set linking them retires. Only an older version's processor, if it ever
    ran again, would miss the file, and its export cache then re-runs that step."""
    tidy_loose_root(CONTENT_ACASSETS, cookless_export_steps(dat, CONTENT_ACASSETS, EXPORT_SOURCE_DIR))


def authored_base_root(stage: Path) -> Path:
    """Prefer the Base metadata shipped with the installed player payload.

    Developer runs can still fall back to the source tree, but a player bundle deliberately
    contains no ``ue/`` checkout and must be self-contained after ``install_base_game``.
    """
    installed = stage / "Mattekar" / "Content" / "Mattekar" / "Rendition" / "Base"
    required = (base_manifest.CATALOG_NAME, authority.SIDECAR_NAME)
    if all((installed / name).is_file() for name in required):
        return installed
    return REPO / "ue" / "Content" / "Mattekar" / "Rendition" / "Base"


_UPROJECT_ARGUMENT = re.compile(r'"([^"]*mattekar\.uproject)"|(\S*mattekar\.uproject)')


def _command_line_opens_project(command_line: str, uproject: str = UPROJECT) -> bool:
    """Does a process command line open `uproject`? Paths compare case-insensitively with either
    slash, the way Windows resolves them, so an editor of ANOTHER checkout on the machine does not
    count. A Mattekar.uproject named without an absolute path (a relative launch from some working
    directory) cannot be told apart, so it counts: holding off one night is cheap, a half checkout
    is not."""
    wanted = ntpath.normcase(ntpath.normpath(uproject))
    for match in _UPROJECT_ARGUMENT.finditer((command_line or "").lower()):
        # The option form (-project=<path>, quoted or not) names the path after its prefix; an '='
        # anywhere else is part of the path.
        named = match.group(1) or match.group(2)
        if named.startswith("-project="):
            named = named[len("-project="):]
        named = named.replace("/", "\\")
        if not ntpath.isabs(named) or ntpath.normcase(ntpath.normpath(named)) == wanted:
            return True
    return False


def _editor_holds_project(uproject: str = UPROJECT, *, strict: bool = False) -> bool:
    """Best-effort: is an editor holding THIS checkout's Mattekar.uproject open? The reconcile
    republishes the Local set on disk; although activation itself fails safely under the runtime lease,
    skip cleanly rather than surface a lock error, and avoid the export work entirely. An editor of
    another checkout on the same machine does not count. On a detection error, proceed (the nightly
    runs at 03:00 with editors normally closed) but say so. Strict callers require a successful probe."""
    query = ("$ErrorActionPreference = 'Stop'; Get-CimInstance Win32_Process -Filter \"name like 'UnrealEditor%'\" | ")
    command_lines = ("ForEach-Object { if (-not $_.CommandLine) { throw 'Editor command line unavailable' }; "
                     "$_.CommandLine }" if strict else "Select-Object -ExpandProperty CommandLine")
    try:
        out = subprocess.run(["powershell", "-NoProfile", "-Command", query + command_lines],
                             capture_output=True, text=True, timeout=25, check=True).stdout
    except (OSError, ValueError, subprocess.SubprocessError) as exc:
        if strict:
            raise
        print(f"[cookless] WARNING: could not check for a running editor ({exc}); proceeding.")
        return False
    return any(_command_line_opens_project(line, uproject) for line in (out or "").splitlines())


def _editor_reconcile(dat, *, use_cache=True, max_workers=DEFAULT_EXPORT_WORKERS) -> int:
    """Nightly reconcile (no cook): refresh the full loose corpora, then reassemble the source-tree
    editor Local set against the checked-in Base identity so every machine converges to identical
    editor content for the same DATs + commit. See cookless_install_v1.reconcile_editor_local_set."""
    missing_dats = [name for name in REQUIRED_DATS if not (Path(dat) / name).is_file()]
    if missing_dats:
        print(f"[cookless] DAT folder {dat} is missing: {', '.join(missing_dats)}")
        return 2
    if _editor_holds_project():
        print("[cookless] an editor has Mattekar.uproject open; skipping the reconcile (it republishes "
              "the Local set on disk). Close the editor and re-run; the next nightly reconciles.")
        return EDITOR_RECONCILE_DEFERRED
    timings = []
    overall = time.monotonic()
    if not do_export(dat, timings, use_cache=use_cache, max_workers=max_workers):
        return 1
    _tidy_export_loose_root(dat)
    try:
        # Stage + validate the DAT-authored maps the export writes to CooklessExportSource (the envcell
        # slot map and the paired particle playback manifests) into the loose root, exactly as the player
        # place phase does -- with NO stale fallback, so a clean machine gets them freshly and a stale
        # machine cannot reuse an old map. Only then is the RUNTIME_LOOSE_FILES completeness check sound.
        staged_map = stage_envcell_slot_map(CONTENT_ACASSETS)
        print(f"[cookless] validated envcell slot map -> {staged_map}", flush=True)
        staged_particles = manifests.stage_particle_playback_manifests(
            EXPORT_SOURCE_DIR, CONTENT_ACASSETS, allow_staged_fallback=False)
        print("[cookless] staged particle playback manifests -> "
              + ", ".join(str(path) for path in staged_particles), flush=True)
        # Fail before assembly with a precise list if the export leg did not produce every corpus.
        missing = [name for name in production.RUNTIME_LOOSE_FILES
                   if not (CONTENT_ACASSETS / name).is_file()]
        if missing:
            raise production.ProductionPackError(
                f"loose root incomplete after export -- missing: {missing}")
        content_id = cookless_install_v1.reconcile_editor_local_set(REPO)
    except (OSError, ValueError, activation.ActivationError,
            production.ProductionPackError) as exc:
        # ActivationError (a RuntimeError) covers a lock the advisory editor check missed or another
        # concurrent activator -- surface it as a clean logged failure, not an uncaught traceback.
        print(f"[cookless] editor reconcile failed: {exc}")
        return 1
    total = time.monotonic() - overall
    print(f"\n[cookless] ---- wall-clock (up to {max_workers} export steps overlap) ----")
    for label, elapsed, code in timings:
        print(f"[cookless]   {elapsed:7.1f}s  {label}" + ("" if code == 0 else f"  (exit {code})"))
    print(f"[cookless]   {total:7.1f}s  TOTAL")
    print(f"[cookless] editor content reconciled: content={content_id}")
    return 0


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dat", required=True, help="folder holding the client DAT files")
    destination = parser.add_mutually_exclusive_group()
    destination.add_argument("--stage", type=Path,
                             help="developer staged-build root (defaults to ue/Saved/StagedBuilds/Windows)")
    destination.add_argument("--out", type=Path,
                             help="player install root; copies the shipped game/Base before generation")
    destination.add_argument("--in-place", action="store_true",
                             help="ADR 0047 player version folder: process this toolchain's own game folder "
                                  "where it stands. Nothing is copied, and the run fails if it would "
                                  "change a file the release installed")
    parser.add_argument("--cache", type=Path,
                        help="shared folder for the DAT export and Local work (the ADR 0047 cache folder); "
                             "default: under the toolchain")
    overlays = parser.add_mutually_exclusive_group()
    overlays.add_argument("--dat-overlay", type=Path,
                          help="native DAT overlay root; reads its last-server marker")
    overlays.add_argument("--server-overlay", type=Path,
                          help="specific server overlay to apply to this DAT folder")
    parser.add_argument("--source-slot", action="store_true",
                        help="prepare a Local slot keyed by the effective DAT input")
    parser.add_argument("--additional-dat-source", action="store_true",
                        help="prepare an additional Local slot without changing the default")
    parser.add_argument("--refresh-source-stamps", action="store_true",
                        help="refresh a prepared DAT slot's timestamps if its contents are identical")
    parser.add_argument("--skip-build", action="store_true",
                        help="reuse the current Development game binary")
    parser.add_argument("--skip-export", action="store_true",
                        help="reuse the loose corpora already in ue/Content/AcAssets")
    parser.add_argument("--no-export-cache", action="store_true",
                        help="run every export step and refresh the content-hash cache")
    parser.add_argument("--export-workers", type=int, choices=range(1, DEFAULT_EXPORT_WORKERS + 1),
                        default=DEFAULT_EXPORT_WORKERS,
                        help=f"parallel export worker cap (1-{DEFAULT_EXPORT_WORKERS}; default: "
                             f"{DEFAULT_EXPORT_WORKERS})")
    parser.add_argument("--editor-reconcile", action="store_true",
                        help="nightly reconcile: run the full cookless export, then reassemble the "
                             "source-tree editor Local set against the CHECKED-IN Base identity. No cook "
                             "and no player stage -- every machine converges to identical editor content "
                             "for the same DATs + commit. Ignores --stage/--out/--skip-build.")
    args = parser.parse_args(argv)
    if (args.source_slot or args.additional_dat_source) and not (args.in_place and args.cache is not None):
        parser.error("DAT source slots require --in-place and --cache")
    process_speed.run_at_full_speed()
    dat = os.path.abspath(args.dat)
    if args.refresh_source_stamps:
        try:
            local = activation.resolve_local_root(base_game_source() / "Mattekar/Content/Mattekar/Rendition/Local")
            return 0 if dat_source.refresh_slot_stamps(local, Path(dat), REQUIRED_DATS) else 1
        except (OSError, ValueError, TypeError, KeyError, activation.ActivationError) as exc:
            print(f"[cookless] could not verify Local DAT stamps: {exc}")
            return 1
    if args.cache is not None:
        configure_cache(args.cache)
    shared_cache = CACHE_ROOT
    overlay_root = args.dat_overlay
    if (overlay_root is None and shared_cache is not None and not args.additional_dat_source
            and args.server_overlay is None):
        overlay_root = shared_cache / DAT_OVERLAY_ROOT_NAME
    configure_dat_overlay(overlay_root, server=args.server_overlay)
    if DAT_OVERLAY is not None:
        print(f"[cookless] reading the DATs through the server overlay {DAT_OVERLAY}", flush=True)
    if args.editor_reconcile:
        return _editor_reconcile(dat, use_cache=not args.no_export_cache,
                                 max_workers=args.export_workers)
    try:
        stage = (args.out if args.out is not None
                 else base_game_source() if args.in_place
                 else args.stage if args.stage is not None
                 else STAGED_INSTALL_ROOT).resolve()
    except FileNotFoundError as exc:
        print(f"[cookless] install validation failed: {exc}")
        return 2
    player = args.out is not None or args.in_place

    timings = []
    overall = time.monotonic()
    phases = ["validate"]
    if player:
        phases.append("base")
    elif not args.skip_build:
        phases.append("build")
    if not args.skip_export:
        phases.append("export")
    phases.append("place")
    phase_number = 1

    started = time.monotonic()
    _mark(phase_number, len(phases), "validate", "start")
    source_stage = stage
    source_record = None
    try:
        if args.out is not None:
            source_stage = base_game_source()
        valid = validate(dat, source_stage)
        if valid and player:
            missing = _check_player_dats(dat)
            valid = missing is not None and (missing == 0 or _confirm_incomplete_dats(missing))
        if valid and (args.source_slot or args.additional_dat_source):
            source_record = _prepare_dat_source(dat, shared_cache)
            source_cache = dat_source.prepare_cache(
                shared_cache, source_record["key"],
                adopt_legacy=not (args.no_export_cache or args.additional_dat_source),
                create=not args.skip_export)
            if args.skip_export and not _load_export_cache(source_cache / dat_source.EXPORT_CACHE_NAME):
                raise ValueError("No matching DAT source export cache; run without --skip-export to prepare it")
            configure_cache(source_cache)
            print(f"[cookless] Local DAT source: {source_record['key']}", flush=True)
    except (OSError, ValueError, subprocess.TimeoutExpired) as exc:
        print(f"[cookless] install validation failed: {exc}")
        valid = False
    _mark(phase_number, len(phases), "validate", "ok" if valid else "fail",
          time.monotonic() - started)
    if not valid:
        return 2

    current_tiers = ()
    if args.in_place:
        phase_number += 1
        started = time.monotonic()
        _mark(phase_number, len(phases), "base", "start")
        # Older releases still bind their own tiers. A new release has no world tier rows;
        # the wizard independently installs the optional world set after Local activation.
        try:
            manifest = base_manifest.parse((authored_base_root(stage) / base_manifest.MANIFEST_NAME).read_bytes())
            bound = {row.relative_name for row in manifest.loose}
            broken = [label for tier, label, _error in _SHIPPED_TIERS
                      if tier.SIDECAR_NAME in bound and not _installed_tier_matches_bundle(tier, stage, stage)]
            if broken:
                raise ValueError(", ".join(broken))
        except (ValueError, OSError) as exc:
            print(f"[cookless] the installed release does not match its Base: {exc}")
            _mark(phase_number, len(phases), "base", "fail", time.monotonic() - started)
            return 2
        print("[cookless] Base in place", flush=True)
        _mark(phase_number, len(phases), "base", "ok", time.monotonic() - started)
    elif args.out is not None:
        phase_number += 1
        started = time.monotonic()
        _mark(phase_number, len(phases), "base", "start")
        try:
            base_install = install_base_game(source_stage, stage)
            current_tiers = base_install.current_tiers
            installed = validate(dat, stage)
            if not installed:
                raise OSError("copied Base game failed post-copy validation")
        except ValueError as exc:
            print(f"[cookless] Base game install rejected: {exc}")
            _mark(phase_number, len(phases), "base", "fail", time.monotonic() - started)
            return 2
        except OSError as exc:
            print(f"[cookless] Base game install failed: {exc}")
            _mark(phase_number, len(phases), "base", "fail", time.monotonic() - started)
            return 1
        print(f"[cookless] Base game installed: {base_install.copied} copied, "
              f"{base_install.kept} up to date"
              + "".join(f", {tier.DIRECTORY_NAME} already current" for tier in current_tiers),
              flush=True)
        _mark(phase_number, len(phases), "base", "ok", time.monotonic() - started)
    elif not args.skip_build:
        phase_number += 1
        started = time.monotonic()
        _mark(phase_number, len(phases), "build", "start")
        built = build_game(timings)
        _mark(phase_number, len(phases), "build", "ok" if built else "fail",
              time.monotonic() - started)
        if not built:
            return 1
    if not args.skip_export:
        phase_number += 1
        started = time.monotonic()
        _mark(phase_number, len(phases), "export", "start")
        failure_lines = []
        exported = do_export(
            dat, timings, use_cache=not args.no_export_cache,
            max_workers=args.export_workers, failure_lines=failure_lines,
            input_digest=source_record["key"].rsplit("-", 1)[1] if source_record else None)
        if source_record:
            try:
                _require_unchanged_dat_source(dat, source_record, exported=True)
            except OSError as exc:
                _report_export_failure("verify DAT inputs", exc, failure_lines)
                exported = False
        _mark(phase_number, len(phases), "export", "ok" if exported else "fail",
              time.monotonic() - started)
        if not exported:
            for line in failure_lines:
                print(line, flush=True)
            return 1
        _tidy_export_loose_root(dat)

    phase_number += 1
    place_started = time.monotonic()
    _mark(phase_number, len(phases), "place", "start")
    try:
        # Validate the paired particle playback maps before publishing either into the Local root.
        staged_map = stage_envcell_slot_map(CONTENT_ACASSETS)
        print(f"[cookless] validated envcell slot map -> {staged_map}", flush=True)
        staged_particles = manifests.stage_particle_playback_manifests(
            EXPORT_SOURCE_DIR, CONTENT_ACASSETS,
            allow_staged_fallback=args.skip_export)
        print("[cookless] staged particle playback manifests -> " +
              ", ".join(str(path) for path in staged_particles), flush=True)

        # Fail before assembly with a precise list if the export leg did not produce every corpus.
        missing = [name for name in production.RUNTIME_LOOSE_FILES
                   if not (CONTENT_ACASSETS / name).is_file()]
        if missing:
            raise production.ProductionPackError(
                f"loose root incomplete after export -- missing: {missing}")

        # Publish the permanent Classic runtime policy beside the shipped Base identity. Preserve
        # the shipped catalog and authority policy so authored Restored/Remastered providers remain.
        scoped_base = (shared_cache / "scoped-base" if shared_cache is not None
                       else stage / "Mattekar" / "Saved" / "CooklessScopedBase")
        print("[cookless] === publish permanent Classic runtime policy ===", flush=True)
        try:
            classic_runtime_policy.scope_runtime_base(authored_base_root(stage), scoped_base)
        except FileNotFoundError as exc:
            raise production.ProductionPackError(str(exc)) from exc

        print("[cookless] === assemble + activate cookless Local set ===", flush=True)
        release_base = _base_snapshot(stage) if args.in_place else None
        if args.in_place:
            # Nothing is published: the release's Base is checked against the scoped Base first
            # and activated as installed, so no release file is replaced (ADR 0047).
            if source_record:
                _require_unchanged_dat_source(dat, source_record, exported=False)
            content_id = cookless_install_v1.activate_in_place(
                REPO, stage / "Mattekar" / "Content", scoped_base, cache_root=CACHE_ROOT,
                source_record=source_record, make_default=not args.additional_dat_source)
        elif player:
            content_root = stage / "Mattekar" / "Content"

            def tier_source(tier):
                # None binds a tier the base phase found already installed where it stands.
                return None if tier in current_tiers else tier.staging_directory(content_root)

            content_id = cookless_install_v1.prepare_content_root(
                REPO, content_root, base_source=scoped_base,
                meshrep_cache_source=tier_source(meshrep_cache),
                biome_coverage_source=tier_source(biome_coverage),
                biome_family_dressing_source=tier_source(biome_family_dressing),
                biome_ground_fields_source=tier_source(biome_ground_fields),
                biome_town_wear_source=tier_source(biome_town_wear))
        else:
            content_id = cookless_install_v1.prepare(REPO, stage, base_source=scoped_base)
        if release_base is not None and _base_snapshot(stage) != release_base:
            # Defense in depth: activate_in_place never publishes, so this cannot move.
            raise production.ProductionPackError("the processor changed the release's Base files")
    except (OSError, ValueError, production.ProductionPackError, activation.ActivationError) as exc:
        print(f"[cookless] install failed: {exc}")
        _mark(phase_number, len(phases), "place", "fail",
              time.monotonic() - place_started)
        return 1
    _mark(phase_number, len(phases), "place", "ok", time.monotonic() - place_started)
    total = time.monotonic() - overall

    print(f"\n[cookless] ---- wall-clock (up to {args.export_workers} export steps overlap) ----")
    for label, elapsed, code in timings:
        print(f"[cookless]   {elapsed:7.1f}s  {label}" + ("" if code == 0 else f"  (exit {code})"))
    print(f"[cookless]   {total:7.1f}s  TOTAL")
    print(f"[cookless] cookless content pack activated: content={content_id}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
