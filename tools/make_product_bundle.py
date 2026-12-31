"""Assemble the shippable player bundle.

The player receives the already-packaged Shipping Base, the client host, the setup
wizard, packaged datpipe, embeddable Python, and the small cookless processor tree.
The bundle deliberately contains no editor, UE project, importer, or cooker.
"""

from __future__ import annotations

import argparse
from contextlib import nullcontext
import glob
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
import zipfile
from pathlib import Path

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS_DIR)
sys.path.insert(0, os.path.dirname(TOOLS_DIR))
import _provision as p  # noqa: E402
import brand_fonts  # noqa: E402
import export_step_closure  # noqa: E402
import release_budget  # noqa: E402
import third_party_notices  # noqa: E402
from tools.biome import canyon_tier, canyon_tile, obsidian_tier, tundra_tier, wetland_tier  # noqa: E402
from tools.biome import desert_coast_tier  # noqa: E402
from tools.biome import barren_mountains_tier  # noqa: E402
from tools.rendition import classic_runtime_policy_v1 as classic_runtime_policy  # noqa: E402
from tools.rendition import production_pack_v1 as production  # noqa: E402


DEFAULT_PYTHON_VERSION = "3.12.10"
OWNED_COMPONENTS = ("engine", "ue", "game", "datpipe", "python", "tools", "re", "wizard",
                    "licenses", "NOTICE.md", "SOURCE.txt")
# How the bundle publishes datpipe (self-contained single file). tools/check_datpipe_reproducible.py
# publishes the same way (#7471); the player's export cache keys on datpipe's source instead.
DATPIPE_PUBLISH_OPTIONS = ("-c", "Release", "-r", "win-x64", "--self-contained", "true",
                           "-p:PublishSingleFile=true", "-p:DatPipePlayerBundle=true",
                           "-v", "quiet", "--nologo")
# Third-party licence texts the packaged game needs beside it (NOTICE.md lists them): the
# OFL text of every face the game ships.
BUNDLED_FONT_LICENCE_DIR = os.path.join("licenses", "fonts")
BUNDLE_MARKER = ".mattekar-product-bundle"
BUNDLE_INVALID_FILE = ".mattekar-product-bundle.invalid"
BUNDLE_INVENTORY_FILE = "bundle_inventory.json"
# The public Mattekar commit the bundle was built from: release_symbols.py and
# player_release.py check-source read it.
SOURCE_RECORD = "SOURCE.txt"
BUNDLE_INVENTORY_SCHEMA = "mattekar.player-bundle-inventory.v2"

# UAT's list of the files it put in the pak, at the root of the stage and of the shipped game.
UFS_MANIFEST = "Manifest_UFSFiles_Win64.txt"
BASE_GAME_EXCLUDE_FILES = (
    "pakchunk1-Windows.*", "Manifest_DebugFiles_Win64.txt", "*.pdb", "install.lock",
    ".Mattekar-Windows.*.restore",
)
BASE_GAME_EXCLUDE_PATHS = (
    os.path.join("Mattekar", "Content", "AcAssets"),
    os.path.join("Mattekar", "Content", "Mattekar", "Rendition", "Base"),
    os.path.join("Mattekar", "Content", "Mattekar", "Rendition", "Local"),
    os.path.join("Mattekar", "Saved"),
)

# Root-level tools imported by the runtime processor. Package modules are listed
# separately so the bundle does not inherit unrelated developer utilities.
BUNDLED_TOOL_FILES = ("commit_charge.py", "content_pipeline_contract.py")
BUNDLED_TOOL_DIRS = (
    "biome", "map", "terrain_conformance", "water",
)
# Maintainer-only tools inside a bundled directory: map publication talks to the project's
# hosting, is not part of the published source, and no player install runs it.
BUNDLED_TOOL_DIR_EXCLUDES = {
    "map": ("publish_map_r2.py", "publish_world_map.py", "certify_map_publication_*.py"),
}
BUNDLED_TOOL_DATA_FILES = (
    os.path.join("product_data", "audio-interface-catalog-v1.json"),
    os.path.join("product_data", "cursor-catalog-v1.json"),
    os.path.join("product_data", "item-icon-required-dids.json"),
)
BUNDLED_EXTERNAL_TOOL_FILES = (
    (os.path.join("ue", "Tools", "manifest_io.py"), "manifest_io.py"),
    (os.path.join("ue", "Tools", "preworld_art_manifest.py"), "preworld_art_manifest.py"),
)
BUNDLED_TOOL_PACKAGE_FILES = (
    os.path.join("rendition", "__init__.py"),
    os.path.join("rendition", "activation_v1.py"),
    os.path.join("rendition", "active_record_v1.py"),
    os.path.join("rendition", "artifact_v1.py"),
    os.path.join("rendition", "authority_v1.py"),
    os.path.join("rendition", "base_manifest_v1.py"),
    os.path.join("rendition", "catalog_model_v1.py"),
    os.path.join("rendition", "catalog_v1.py"),
    os.path.join("rendition", "catalog_v2.py"),
    os.path.join("rendition", "classic_runtime_policy_v1.py"),
    os.path.join("rendition", "combined_install_v1.py"),
    os.path.join("rendition", "cookless_content_pack_v1.py"),
    os.path.join("rendition", "cookless_export_cache_v1.py"),
    os.path.join("rendition", "cookless_install_v1.py"),
    os.path.join("rendition", "cookless_loose_tidy_v1.py"),
    os.path.join("rendition", "cookless_manifests_v1.py"),
    os.path.join("rendition", "cookless_validation_v1.py"),
    os.path.join("rendition", "dat_overlay_v1.py"),
    os.path.join("rendition", "dat_snapshot_v1.py"),
    os.path.join("rendition", "compact_files_v1.py"),
    os.path.join("rendition", "dat_source_v1.py"),
    os.path.join("rendition", "envelope_v1.py"),
    os.path.join("rendition", "envelope_v2.py"),
    os.path.join("rendition", "install_record_v1.py"),
    os.path.join("rendition", "meshrep_cache_v1.py"),
    os.path.join("rendition", "biome_coverage_tier_v1.py"),
    os.path.join("rendition", "biome_family_dressing_tier_v1.py"),
    os.path.join("rendition", "biome_ground_fields_tier_v1.py"),
    os.path.join("rendition", "biome_town_wear_tier_v1.py"),
    os.path.join("rendition", "biome_tier_v1.py"),
    os.path.join("rendition", "export_memory_v1.py"),
    os.path.join("rendition", "process_speed.py"),
    os.path.join("rendition", "production_pack_v1.py"),
    os.path.join("rendition", "representation_plan_v1.py"),
    os.path.join("rendition", "step_equivalence_v1.py"),
    os.path.join("rendition", "shared_archives_v1.py"),
    os.path.join("rendition", "strict_json.py"),
    os.path.join("rendition", "tier_files_v1.py"),
    os.path.join("rendition", "cursor_route_install_v1.py"),
    os.path.join("rendition", "envcell_route_install_v1.py"),
    os.path.join("rendition", "item_icon_route_install_v1.py"),
    os.path.join("rendition", "particle_route_install_v1.py"),
    os.path.join("rendition", "preworld_art_route_install_v1.py"),
    os.path.join("rendition", "skeletal_route_install_v1.py"),
    os.path.join("rendition", "sound_route_install_v1.py"),
    os.path.join("rendition", "spell_icon_route_install_v1.py"),
    os.path.join("interface_art", "__init__.py"),
    os.path.join("interface_art", "restored_icons_catalog.py"),
    os.path.join("world_art", "__init__.py"),
    os.path.join("world_art", "restored_terrain_catalog.py"),
    os.path.join("effects", "__init__.py"),
    os.path.join("effects", "particle_identity.py"),
    os.path.join("effects", "restored_particles_catalog.py"),
    os.path.join("environment", "__init__.py"),
    os.path.join("environment", "restored_sky_catalog.py"),
    os.path.join("characters", "__init__.py"),
    os.path.join("characters", "restored_part_catalog.py"),
    os.path.join("characters", "setup_provider_catalog.py"),
)
BUNDLED_REPO_DATA_FILES = (
    os.path.join("tests", "water", "p0", "source_inventory_v1.json"),
    os.path.join("tests", "water", "p0", "contracts_v1", "contract_manifest_v1.json"),
    os.path.join("tests", "water", "p0", "contracts_v1", "water_index.acwb"),
    os.path.join("tests", "water", "p0", "contracts_v1", "water_masks.acwm"),
    os.path.join("tests", "water", "p0", "contracts_v1", "water_surface_registry.acwr"),
    os.path.join("tests", "water", "p0", "contracts_v1", "water_tiles.acwt"),
    os.path.join("tests", "water", "p1", "classifier_overrides_v2.json"),
    os.path.join("tests", "biome", "p0", "contracts_v1", "biome_dressing.acbd"),
    os.path.join("tests", "biome", "p0", "contracts_v1", "biome_exclusions.acbx"),
    os.path.join("tests", "biome", "p0", "contracts_v1", "contract_manifest_v1.json"),
    os.path.join("tests", "biome", "p0", "contracts_v1", "dynamic_bounds.acbo"),
    os.path.join("tests", "biome", "p0", "contracts_v1", "semantic_clearance_registry.acbr"),
    os.path.join("tests", "presentation", "p0", "references", "water-beach-fort-reference.json"),
    # The biome producer fits the promoted volcanic relief kit and hillside outcrops to the
    # player's terrain during install (volcanic_wall_v1, volcanic_corner_v1, hillside_outcrop_mesh_v1),
    # reading these meshes from their source-art path. They are the only files the bundle may carry under ue/.
    *(os.path.join("ue", "SourceArt", "Mattekar", "Rendition", "Biome", "R3",
                   "VolcanicFractureRelief", f"volcanic-fracture-{name}.mesh.json")
      for name in ("crown", "flakes", "ribbon", "shelf", "split")),
)
BUNDLED_RE_FILES = (os.path.join("tools", "data", "setup_motiontable.world.json"),)
# The client-host binaries a player build ships (ADR 0006) and the bridge/*.vcxproj each is built
# from: the host alone. Player builds run native only (#6607), so the retail backend's injector,
# bridge DLL and loader-launch boot DLL stay in a developer's bridge\Release (p.HOST_BINARIES).
HOST_PROJECTS = tuple(entry for entry in p.HOST_BINARIES if entry[1] == "MattekarHost.exe")
# The Shipping game's UBT target receipt: the engine version and every plugin the build enables.
SHIPPING_RECEIPT = os.path.join("ue", "Binaries", "Win64", "Mattekar-Win64-Shipping.target")
# Beside the host in game/; bridge/tools/mod_scan.h reads it (kShippedPluginsName).
SHIPPED_PLUGINS_NAME = "shipped_plugins.json"
# ADR 0050 section 2: the release cook keeps its release data under this label
# (-createreleaseversion=Player), and a UI mod's DLC cook is based on it. The bundle carries the
# part a cook needs as the mod kit, which publishing puts beside the release (never installed).
MOD_KIT_RELEASE = "Player"
MOD_KIT_SOURCE = os.path.join("ue", "Releases", MOD_KIT_RELEASE, "Windows")
MOD_KIT_NAME = "modkit.zip"
MOD_KIT_SCHEMA = "mattekar.modkit.v1"
MOD_KIT_FILES = ("AssetRegistry.bin", "Metadata/DevelopmentAssetRegistry.bin")
# The host's optional config, shipped only as an example beside it: the real MattekarHost.cfg is
# the player's, at the install root (ADR 0047), and never part of a release.
HOST_CONFIG_EXAMPLE = "MattekarHost.cfg.example"
# The game's splash (tools/make_brand_assets.py), plain and with the NVIDIA RTX attribution, the
# bundle's copy of it, and the manifest id of the NVIDIA SDK whose shipping calls for the
# attribution (#1809).
PLAIN_SPLASH = os.path.join("ue", "Content", "Splash", "Splash.bmp")
RTX_SPLASH = os.path.join("assets", "brand", "mattekar_splash_rtx.bmp")
GAME_SPLASH = os.path.join("game", "Mattekar", "Content", "Splash", "Splash.bmp")
NVIDIA_COMPONENT = "nvidia-rtx-sdk"
# The ADR 0047 front door, shipped in the wizard folder (a release's setup\), from which setup
# places it at %LocalAppData%\Mattekar\Mattekar.exe. Never in game\: game\Mattekar.exe is the game.
FRONT_DOOR_PROJECT = ("frontdoor.vcxproj", "Mattekar.exe")
# The native backend's x86 Decal plugin host (tools/decal_plugin_host, #5875): built against the
# build machine's Decal install, and placed in game/ where the packaged game looks for it
# (AcNativeDecalSidecar.cpp). These are the files its --native-actions mode runs from; the
# player supplies Decal itself.
DECAL_HOST_BUILD = os.path.join("tools", "decal_plugin_host", "build.ps1")
DECAL_HOST_OUTPUT = os.path.join("out", "decal_plugin_host")
DECAL_HOST_DIR = "DecalHost"
DECAL_HOST_FILES = ("MattekarPlugins.exe", "MattekarPluginsNative.dll", "MattekarPluginsManaged.dll",
                    "MattekarPlugins.exe.config", "MattekarPluginsWine.exe", "MattekarPluginsWine.exe.config",
                    os.path.join("compat", "Inject.dll"),
                    os.path.join("compat", "Decal.dll"))


def _rm(path: str) -> None:
    try:
        if os.path.isdir(path):
            shutil.rmtree(p._long(path))
        elif os.path.lexists(path):
            os.remove(p._long(path))
    except OSError as exc:
        p.die(f"cannot remove stale bundle output {path}: {exc}")


def _prepare_output(out: str) -> str:
    out = os.path.abspath(out)
    repo = os.path.abspath(p.REPO)
    try:
        contains_repo = os.path.normcase(os.path.commonpath((out, repo))) == os.path.normcase(out)
        inside_repo = os.path.normcase(os.path.commonpath((out, repo))) == os.path.normcase(repo)
        inside_dist = os.path.normcase(os.path.commonpath((out, p.DIST))) == os.path.normcase(
            os.path.abspath(p.DIST))
    except ValueError:
        contains_repo = inside_repo = inside_dist = False
    if contains_repo:
        p.die("--out must not be the repo or one of its parents")
    if inside_repo and not inside_dist:
        p.die("--out inside the repo must be under the designated dist directory")
    marker = os.path.join(out, BUNDLE_MARKER)
    if os.path.exists(out) and not os.path.isdir(out):
        p.die(f"--out exists but is not a directory: {out}")
    if os.path.isdir(out):
        with os.scandir(out) as entries:
            nonempty = next(entries, None) is not None
        if nonempty and not os.path.isfile(marker):
            p.die(f"refusing to replace non-empty unmarked output directory: {out}")
    os.makedirs(out, exist_ok=True)
    with open(marker, "w", encoding="ascii") as stream:
        stream.write("Mattekar player bundle output. Owned component directories may be replaced.\n")
    with open(os.path.join(out, BUNDLE_INVALID_FILE), "w", encoding="ascii") as stream:
        stream.write("Assembly is incomplete until bundle_inventory.json is written.\n")
    _rm(os.path.join(out, BUNDLE_INVENTORY_FILE))
    for component in OWNED_COMPONENTS:
        _rm(os.path.join(out, component))
    return out


def _packed_and_loose(game: str) -> list[str]:
    """The files under `game` (a stage or a bundle's copy) that its pak also holds, as the stage's
    manifest of packed files names them. UAT stages a RuntimeDependencies entry with a source file twice: into
    the pak as declared (UFS), and loose, because UBT also lists the copy it makes as a build product."""
    manifest = os.path.join(game, UFS_MANIFEST)
    if not os.path.isfile(manifest):
        p.die(f"the staged game has no {UFS_MANIFEST}, so its loose files cannot be checked against its "
              "pak; stage it again (BuildCookRun ... -stage -pak)")
    with open(manifest, encoding="utf-8-sig") as stream:
        packed = [line.partition("\t")[0].strip() for line in stream]
    # The list ends with the pak itself.
    return [relative for relative in packed if relative and not relative.lower().endswith(".pak")
            and os.path.isfile(os.path.join(game, relative))]


def _require_single_copies(game: str) -> None:
    """Refuse a bundle that ships a file both packed and loose (#9251)."""
    if twice := _packed_and_loose(game):
        p.die(f"{len(twice):,} files ship twice, in the pak and loose, e.g. {', '.join(twice[:3])}")


def _copy_base_game(staged: str, out: str) -> None:
    exclude_paths = [os.path.join(staged, relative) for relative in BASE_GAME_EXCLUDE_PATHS]
    # The game opens these through Unreal's file layer, which looks in the pak first: ship that copy alone.
    twice = [os.path.join(staged, relative) for relative in _packed_and_loose(staged)]
    exclude_paths.extend(twice)
    p.log(f"product: left out {len(twice):,} loose files the pak already holds "
          f"({sum(map(os.path.getsize, twice)) / 1024 ** 3:.2f} GiB)")
    staged_rendition = os.path.join(staged, "Mattekar", "Content", "Mattekar", "Rendition")
    if os.path.isdir(staged_rendition):
        world_directories = {tier.DIRECTORY_NAME for tier in production.BASE_TIERS} | {"WorldSets"}
        exclude_paths.extend(
            os.path.join(staged_rendition, name)
            for name in os.listdir(staged_rendition)
            if name in world_directories or name.startswith(".Base")
            or any(name.startswith(f".{directory}.") for directory in world_directories)
        )
    p.copytree_filtered(
        staged, os.path.join(out, "game"), exclude_files=BASE_GAME_EXCLUDE_FILES,
        exclude_paths=exclude_paths,
    )
    leaked = glob.glob(os.path.join(
        out, "game", "Mattekar", "Content", "Paks", "pakchunk1-Windows.*"))
    if leaked:
        p.die("base game payload contains retired DAT-derived pakchunk1 files")


def _publish_base_identity(repo: str, out: str) -> str:
    """Bind the copied Shipping containers to the loose Base metadata the installer needs."""
    content_root = os.path.join(out, "game", "Mattekar", "Content")
    # Ship the Base a player installation runs from (the Classic runtime policy in place of the
    # authored one). An in-place (ADR 0047) install only compares its Base against this and
    # publishes nothing, so files a release installs never change afterwards; a separate --out
    # install republishes from it byte for byte.
    with tempfile.TemporaryDirectory(prefix="mattekar-scoped-base-") as scoped:
        classic_runtime_policy.scope_runtime_base(
            Path(repo) / "ue" / "Content" / "Mattekar" / "Rendition" / "Base", Path(scoped))
        # _prepare_output owns this fresh tree and no runtime can hold it. Skip creating the
        # installed-runtime lease file: bundle validation correctly forbids shipping install.lock.
        try:
            return production.publish_base_identity(
                source_root=Path(scoped),
                installed_paks=Path(content_root) / "Paks",
                destination_root=Path(content_root) / "Mattekar" / "Rendition" / "Base",
                _lock_held=True,
            )
        except production.ProductionPackError as exc:
            p.die(f"cannot publish the bundle Base identity: {exc}")


def _copy_tool_dir(source: str, target: str, name: str) -> None:
    p.copytree_filtered(os.path.join(source, name), os.path.join(target, name),
                        exclude_dir_names=["__pycache__"],
                        exclude_files=["*.pyc", *BUNDLED_TOOL_DIR_EXCLUDES.get(name, ())])


def _copy_runtime_tools(repo: str, out: str) -> None:
    source = os.path.join(repo, "tools")
    target = os.path.join(out, "tools")
    os.makedirs(target, exist_ok=True)
    for name in BUNDLED_TOOL_FILES:
        shutil.copy2(os.path.join(source, name), os.path.join(target, name))
    for name in BUNDLED_TOOL_DIRS:
        _copy_tool_dir(source, target, name)
    for name in (*BUNDLED_TOOL_DATA_FILES, *BUNDLED_TOOL_PACKAGE_FILES):
        destination = os.path.join(target, name)
        os.makedirs(os.path.dirname(destination), exist_ok=True)
        shutil.copy2(os.path.join(source, name), destination)
    for source_name, target_name in BUNDLED_EXTERNAL_TOOL_FILES:
        shutil.copy2(os.path.join(repo, source_name), os.path.join(target, target_name))
    for name in BUNDLED_REPO_DATA_FILES:
        destination = os.path.join(out, name)
        os.makedirs(os.path.dirname(destination), exist_ok=True)
        shutil.copy2(os.path.join(repo, name), destination)


def _require_export_step_closure(repo: str, out: str) -> None:
    """ADR 0055: the player's content export runs on the bundle alone, so every export step's
    entry module, imports and producer inputs must be in it (tools/export_step_closure.py)."""
    gaps = export_step_closure.export_step_gaps(Path(repo), Path(out))
    if gaps:
        p.die("the player's content export would fail: these steps need files the bundle does "
              "not carry (ADR 0055)\n" + export_step_closure.describe(gaps))


def _copy_runtime_re_files(repo: str, out: str) -> None:
    for name in BUNDLED_RE_FILES:
        destination = os.path.join(out, "re", name)
        os.makedirs(os.path.dirname(destination), exist_ok=True)
        shutil.copy2(os.path.join(repo, "re", name), destination)


def _copy_licences(repo: str, out: str) -> None:
    """Mattekar's licence, the player terms and NOTICE.md at the bundle root, and each shipped
    face's OFL text under licenses/fonts. The third-party notices come last (_write_notices)."""
    for name in ("LICENSE", "TERMS.md", "NOTICE.md"):
        shutil.copy2(os.path.join(repo, name), os.path.join(out, name))
    target = os.path.join(out, BUNDLED_FONT_LICENCE_DIR)
    os.makedirs(target, exist_ok=True)
    for name in brand_fonts.shipped_licences():
        shutil.copy2(os.path.join(repo, brand_fonts.FONT_SOURCE_DIR, name), os.path.join(target, name))


def _write_notices(repo: str, out: str) -> list[str]:
    """Every third-party component the bundle ships, with its licence and notices
    (licenses/components.json, tools/third_party_notices.py); refuses a bundle that ships
    something the manifest does not account for. Returns the ids of the shipped components."""
    try:
        engine_modules = third_party_notices.shipping_external_modules(
            Path(p.ENGINE), Path(repo) / "ue" / "Mattekar.uproject")
        shipped = third_party_notices.write(
            Path(out), repo=Path(repo), engine=Path(p.ENGINE),
            packages=third_party_notices.datpipe_packages(
                Path(repo) / "datpipe" / "obj" / "project.assets.json"),
            engine_modules=engine_modules)
    except third_party_notices.NoticeError as exc:
        p.die(str(exc))
    p.log(f"product: third-party notices for {', '.join(shipped)}")
    return shipped


def _attribute_splash(repo: str, out: str, shipped: list[str]) -> None:
    """NVIDIA's RTX SDK EULA (6.1(b)) puts the NVIDIA RTX marks on the splash of a game that
    ships the SDK (#1809). The committed splash is plain, since a clone may build without
    NVIDIA's optional plugins; a bundle that ships NVIDIA's runtime gets the attributed one.
    Either way the splash comes from the repository, not from whatever an older stage left."""
    target = os.path.join(out, GAME_SPLASH)
    if not os.path.isfile(target):
        p.die(f"the staged game has no splash at {target}")
    attributed = NVIDIA_COMPONENT in shipped
    shutil.copy2(os.path.join(repo, RTX_SPLASH if attributed else PLAIN_SPLASH), target)
    if attributed:
        p.log("product: splash with the NVIDIA RTX attribution")


def _bundle_inventory(out: str) -> dict[str, object]:
    components: dict[str, int] = {}
    total = 0
    files = 0
    forbidden = ("engine", os.path.join("tools", "make_content_pack.py"))
    present = [path for path in forbidden if os.path.exists(os.path.join(out, path))]
    # No UE project or editor tree: the only files allowed under ue/ are declared runtime data.
    declared_ue = {os.path.normcase(name) for name in BUNDLED_REPO_DATA_FILES
                   if name.split(os.sep, 1)[0] == "ue"}
    for current, _dirs, names in os.walk(os.path.join(out, "ue")):
        present += [relative for relative in (
            os.path.relpath(os.path.join(current, name), out) for name in names)
            if os.path.normcase(relative) not in declared_ue]
    if present:
        p.die("player bundle contains editor/cooker inputs: " + ", ".join(present))
    for current, dirs, names in os.walk(out):
        dirs.sort(key=str.casefold)
        names.sort(key=str.casefold)
        for name in names:
            path = os.path.join(current, name)
            relative = os.path.relpath(path, out).replace(os.sep, "/")
            if relative in (BUNDLE_INVENTORY_FILE, BUNDLE_INVALID_FILE):
                continue
            if name.casefold().endswith(".pdb"):
                p.die(f"player bundle contains debug symbol: {relative}")
            folded = relative.casefold()
            if "/mattekar/rendition/local/" in "/" + folded or \
                    folded.endswith("/mattekar/rendition/local"):
                p.die(f"player bundle contains generated Local state: {relative}")
            if name.casefold() == "install.lock":
                p.die(f"player bundle contains runtime install lock: {relative}")
            if name.casefold().startswith("pakchunk1-windows."):
                p.die(f"player bundle contains retired Classic container: {relative}")
            size = os.path.getsize(path)
            total += size
            files += 1
            component = relative.split("/", 1)[0]
            components[component] = components.get(component, 0) + size
    return {
        "schema": BUNDLE_INVENTORY_SCHEMA,
        "payload_size_bytes": total,
        "payload_file_count": files,
        "components": [
            {"path": name, "size_bytes": size}
            for name, size in sorted(components.items(), key=lambda item: item[0].casefold())
        ],
    }


def _write_inventory(out: str, rehearsal: bool = False, *, private_source_revision: str | None = None) -> None:
    report = _bundle_inventory(out)
    if private_source_revision is not None:
        # The inventory is maintainer bookkeeping excluded from the published release.
        report["private_source_revision"] = private_source_revision
    if rehearsal:
        # Built from a commit with no published source snapshot: player_release.py reads
        # this flag and publishes the bundle only to a local folder (the rehearsal), never R2.
        report["rehearsal"] = True
    with open(os.path.join(out, BUNDLE_INVENTORY_FILE), "w", encoding="ascii") as stream:
        json.dump(report, stream, indent=2)
        stream.write("\n")
    _rm(os.path.join(out, BUNDLE_INVALID_FILE))
    p.log(
        f"product: inventory {report['payload_file_count']} files, "
        f"{report['payload_size_bytes'] / (1024 ** 3):.1f} GiB")


def _clean_repository_revision(repo: str, name: str) -> str:
    """Return HEAD only when repo is the requested, reproducibly clean worktree."""
    rc, toplevel = p.capture(["git", "-C", repo, "rev-parse", "--show-toplevel"])
    if rc != 0 or not toplevel.strip():
        p.die(f"cannot inspect the {name} worktree in {repo}")
    if os.path.normcase(os.path.realpath(toplevel.strip())) != \
            os.path.normcase(os.path.realpath(repo)):
        p.die(
            f"{name} source directory is not its own Git worktree: {repo} "
            f"(resolved to {toplevel.strip()})")

    rc, status = p.capture([
        "git", "-C", repo, "status", "--porcelain=v1",
        "--untracked-files=all", "--ignore-submodules=none",
    ])
    if rc != 0:
        p.die(f"cannot inspect the {name} worktree in {repo}")
    if status.strip():
        p.die(
            f"{name} worktree is dirty; refusing to build a bundle with an inexact "
            "source pin:\n" + status.rstrip())

    rc, revision = p.capture(["git", "-C", repo, "rev-parse", "HEAD"])
    revision = revision.strip()
    if rc != 0 or not revision:
        p.die(f"cannot pin the {name} commit in {repo}")
    return revision


def _corresponding_mattekar_revision(head: str) -> str:
    """The public commit this build comes from. A public checkout
    builds a public commit, so that is HEAD. The private source repository, the one that
    carries tools/public_export/, publishes its commits as snapshots, so HEAD maps to
    the snapshot with the same public tree."""
    mapper = os.path.join(p.REPO, "tools", "public_export", "sync.py")
    if not os.path.isfile(mapper):
        return head
    import importlib.util
    spec = importlib.util.spec_from_file_location("public_export_sync", mapper)
    sync = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(sync)
    public = sync.published_revision(p.MATTEKAR_REPOSITORY_URL, head)
    if not public:
        p.die(f"Mattekar commit {head} has no published snapshot at "
              f"{p.MATTEKAR_REPOSITORY_URL}; sync and push it before building a bundle")
    p.log(f"product: Mattekar {head} is published as {public}")
    return public


# The source probe fetches the commit object alone (--filter=tree:0): that proves the commit is
# published and fetchable in about a second instead of pulling the whole snapshot (82 MiB took
# four minutes on a slow link and broke a 60 s bound, #1967). A server that ignores the filter
# sends everything, which this generous bound still allows.
PUBLIC_SOURCE_FETCH_TIMEOUT_S = 900


def _require_public_revision(name: str, url: str, revision: str) -> None:
    """Fail unless the exact source revision is fetchable from public upstream. It runs with
    the maintainer's git credentials; `player_release.py check-source` repeats it anonymously."""
    with tempfile.TemporaryDirectory(prefix="mattekar-source-probe-") as probe:
        rc, _, stderr = p.capture_diagnostics([
            "git", "init", "--bare", "--quiet", probe,
        ])
        if rc != 0:
            detail = stderr.strip() or f"git exited {rc} without diagnostics"
            p.die(f"cannot create temporary {name} source probe: {detail}")
        rc, _, stderr = p.capture_diagnostics([
            "git", "-C", probe, "fetch", "--no-write-fetch-head", "--no-tags",
            "--depth=1", "--filter=tree:0", url, revision,
        ], env={"GIT_TERMINAL_PROMPT": "0"}, timeout=PUBLIC_SOURCE_FETCH_TIMEOUT_S)
    if rc != 0:
        detail = stderr.strip() or f"git exited {rc} without diagnostics"
        p.die(
            f"cannot verify {name} commit {revision} in the public source "
            f"repository {url}: {detail}")


def _require_same_revision(name: str, before: str, after: str) -> None:
    if after != before:
        p.die(
            f"{name} HEAD changed while the bundle was being built; refusing to write "
            "an ambiguous source pin")


def _build_host_binaries(repo: str) -> None:
    """Build the client-host binaries and the front door from the commit being bundled.

    Day-to-day builds refresh only acbridge.dll, so copying bridge/Release as found once
    shipped a weeks-old host built against another protocol version."""
    msbuild = p.find_msbuild()
    if not msbuild:
        p.die("MSBuild not found; the player bundle builds the x86 client-host binaries")
    for project, _name in (*HOST_PROJECTS, FRONT_DOOR_PROJECT):
        p.log(f"product: building {project} (Release|Win32)...")
        p.run([msbuild, os.path.join(repo, "bridge", project), "/p:Configuration=Release",
               "/p:Platform=Win32", "/v:minimal", "/nologo"])


def _build_decal_host(repo: str) -> None:
    """Build the Decal plugin host from the commit being bundled. It compiles against Decal's
    type libraries and interop assemblies, so the release machine needs Decal installed
    (docs/release-runbook.md)."""
    p.log("product: building the Decal plugin host...")
    _set_aside_held_outputs(os.path.join(repo, DECAL_HOST_OUTPUT))
    p.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
           os.path.join(repo, DECAL_HOST_BUILD)])


HELD_MARK = ".held-"


def _set_aside_held_outputs(output: str) -> None:
    """A running native session keeps the host's images loaded, from any checkout on the machine
    (its test plugin is registered machine-wide at one checkout's out\\ path), and the compilers
    cannot overwrite a loaded image (CS0016, #7306). Windows lets a loaded image be renamed, so
    move a held one aside and let the build write a fresh one; the session keeps the old file.
    Earlier set-aside copies are deleted once nothing holds them."""
    for directory in (output, os.path.join(output, "compat")):
        if not os.path.isdir(directory):
            continue
        for name in os.listdir(directory):
            path = os.path.join(directory, name)
            if HELD_MARK in name:
                try:
                    os.remove(path)
                except OSError:
                    pass  # still loaded: the next build tries again
                continue
            if not name.lower().endswith((".dll", ".exe")) or not os.path.isfile(path):
                continue
            try:
                with open(path, "r+b"):
                    pass
            except PermissionError:
                aside = f"{path}{HELD_MARK}{time.time_ns()}"
                os.replace(path, aside)
                p.log(f"product: {name} is held by a running process; set aside as "
                      f"{os.path.basename(aside)}")


def _copy_decal_host(repo: str, game: str, copy_file=shutil.copy2) -> None:
    source = os.path.join(repo, DECAL_HOST_OUTPUT)
    missing = [name for name in DECAL_HOST_FILES if not os.path.isfile(os.path.join(source, name))]
    if missing:
        p.die("the Decal plugin host build left out " + ", ".join(missing))
    for name in DECAL_HOST_FILES:
        target = os.path.join(game, DECAL_HOST_DIR, name)
        os.makedirs(os.path.dirname(target), exist_ok=True)
        copy_file(Path(source) / name, Path(target))


def shipped_plugins(receipt_path: str) -> dict:
    """What the host's mod scan checks a player's mod against (ADR 0050 section 4): the
    build's engine version and the names of the plugins it ships. The build's own plugin
    manifest is inside its pak, so the release writes them loose, from UBT's target receipt."""
    with open(receipt_path, encoding="utf-8") as stream:
        receipt = json.load(stream)
    version = receipt["Version"]
    return {
        "engine_version": f"{version['MajorVersion']}.{version['MinorVersion']}."
                          f"{version['PatchVersion']}",
        "plugins": sorted(set(receipt["BuildPlugins"]), key=str.lower),
    }


def _write_mod_kit(out_zip: str | Path, engine_version: str, commit: str, read) -> None:
    """The mod kit (ADR 0050 section 2): the release data a UI mod's DLC cook is based on, and
    modkit.json naming the engine that cooked the release. Deterministic: fixed entry order,
    times and attributes, so the same release data makes the same archive."""
    info = {"schema": MOD_KIT_SCHEMA, "engine_version": engine_version,
            "mattekar_commit": commit}
    with zipfile.ZipFile(out_zip, "w") as kit:
        def add(name: str, data: bytes) -> None:
            entry = zipfile.ZipInfo(name, date_time=(1980, 1, 1, 0, 0, 0))
            entry.compress_type = zipfile.ZIP_DEFLATED
            entry.external_attr = 0o644 << 16
            kit.writestr(entry, data)
        add("modkit.json", (json.dumps(info, indent=2) + "\n").encode("ascii"))
        for name in MOD_KIT_FILES:
            add(name, read(name))


def write_mod_kit(source: str, engine_version: str, commit: str, out_zip: str) -> None:
    _write_mod_kit(out_zip, engine_version, commit, lambda name: (Path(source) / name).read_bytes())


def _require_mod_kit_source(repo: str) -> None:
    """The release data must come from the cook that built this Shipping game: a kit older than
    the target receipt belongs to an earlier build."""
    source = os.path.join(repo, MOD_KIT_SOURCE)
    files = [os.path.join(source, *name.split("/")) for name in MOD_KIT_FILES]
    if not all(os.path.isfile(path) for path in files):
        p.die(f"no release data at {source}: cook the Shipping release with "
              f"-createreleaseversion={MOD_KIT_RELEASE} (packaging.md)")
    built = os.path.getmtime(os.path.join(repo, SHIPPING_RECEIPT))
    stale = [os.path.relpath(path, source) for path in files if os.path.getmtime(path) < built]
    if stale:
        p.die(f"the release data at {source} predates the Shipping build ({', '.join(stale)}); "
              f"cook again with -createreleaseversion={MOD_KIT_RELEASE}")


def _write_shipped_plugins(repo: str, game: str) -> None:
    with open(os.path.join(game, SHIPPED_PLUGINS_NAME), "w", encoding="utf-8",
              newline="\n") as stream:
        json.dump(shipped_plugins(os.path.join(repo, SHIPPING_RECEIPT)), stream, indent=2)
        stream.write("\n")


def _require_shipping_stage(staged: str) -> None:
    """The player runs whichever runtime the host resolves, and it prefers a Development
    `Mattekar.exe` over the Shipping one, so a stray Development binary would silently ship."""
    binaries = os.path.join(staged, "Mattekar", "Binaries", "Win64")
    if not os.path.isfile(os.path.join(staged, "Mattekar.exe")) or not os.path.isfile(
            os.path.join(binaries, "Mattekar-Win64-Shipping.exe")):
        p.die(f"no staged Shipping Base game at {staged} "
              "(BuildCookRun -clientconfig=Shipping ... -stage)")
    development = os.path.join(binaries, "Mattekar.exe")
    if os.path.isfile(development):
        p.die(f"staged Shipping game also carries a Development runtime ({development}); "
              "the host would run it instead of the Shipping build. Restage.")


def _require_music_bank(repo: str, staged: str) -> None:
    """ADR 0048: the recordings are fetched, not tracked, and a game build without them only
    warns. A player bundle must not ship silent, so the source bank must be complete and the
    Shipping stage must postdate it (a pak cannot be listed without the engine's tools, so its
    age stands in: the fetch never rewrites a verified recording). A checkout without the fetch
    tool (the public mirror) cannot check."""
    tool = os.path.join(repo, "tools", "music", "fetch_bank.py")
    if not os.path.isfile(tool):
        p.warn("no tools/music/fetch_bank.py in this checkout; the music bank is unverified")
        return
    if p.run([sys.executable, "-m", "tools.music.fetch_bank", "--check"], cwd=repo, check=False) != 0:
        p.die("the music bank is incomplete: run `py -m tools.music.fetch_bank`, then restage "
              "(BuildCookRun ... -stage) so the Shipping build carries every recording")
    bank = os.path.join(repo, "ue", "SourceArt", "Mattekar", "Audio", "Music")
    newest = max(os.path.getmtime(os.path.join(bank, name)) for name in os.listdir(bank)
                 if name.endswith(".wav") or name == "manifest.json")
    paks = glob.glob(os.path.join(staged, "Mattekar", "Content", "Paks", "*.pak"))
    loose = os.path.join(staged, "Mattekar", "Content", "Mattekar", "Audio", "Music")
    staged_at = max((os.path.getmtime(path) for path in paks), default=None)
    if staged_at is None and os.path.isdir(loose):
        staged_at = min((os.path.getmtime(os.path.join(loose, name)) for name in os.listdir(loose)),
                        default=None)
    if staged_at is None or staged_at < newest:
        p.die("the staged Shipping build predates the current music bank (or carries none): "
              "restage (BuildCookRun ... -stage) so it includes every fetched recording")


def _require_item_icons(repo: str, staged: str) -> None:
    """ADR 0051: the Remastered item icon textures are fetched, not tracked, and a build without them shows
    the retail icons instead. A player bundle must carry them, so the set must be complete and the Shipping
    stage must postdate it, as for the music bank. A checkout without the fetch tool (the public mirror)
    cannot check."""
    tool = os.path.join(repo, "tools", "interface_art", "fetch_item_icons.py")
    if not os.path.isfile(tool):
        p.warn("no tools/interface_art/fetch_item_icons.py in this checkout; the item icons are unverified")
        return
    if p.run([sys.executable, "-m", "tools.interface_art.fetch_item_icons", "--check"], cwd=repo, check=False) != 0:
        p.die("the item icon textures are incomplete: run `py -m tools.interface_art.fetch_item_icons`, then "
              "restage (BuildCookRun ... -stage) so the Shipping build carries every icon")
    folder = os.path.join(repo, "ue", "Content", "Mattekar", "UI", "RemasteredItemIcons")
    newest = max((os.path.getmtime(os.path.join(folder, name)) for name in os.listdir(folder)
                  if name.endswith(".uasset")), default=0)
    paks = glob.glob(os.path.join(staged, "Mattekar", "Content", "Paks", "*.pak"))
    staged_at = max((os.path.getmtime(path) for path in paks), default=None)
    if staged_at is None or staged_at < newest:
        p.die("the staged Shipping build predates the current item icon textures (or carries none): "
              "restage (BuildCookRun ... -stage) so it includes every fetched icon")


def _require_fetched_payloads(repo: str, staged: str, label: str, package: str, folder: str) -> None:
    """ADR 0052: the Remastered item payloads, and the promoted worn payloads (ADR 0056), are fetched, not tracked,
    and a build without them draws the retail meshes. A player bundle must carry them, so the set must be complete and
    the Shipping stage must postdate it (UBT stages them into the pak), as for the item icons. A checkout without the
    fetch tool (the public mirror) cannot check."""
    tool = os.path.join(repo, "tools", package, "fetch_payloads.py")
    if not os.path.isfile(tool):
        p.warn(f"no tools/{package}/fetch_payloads.py in this checkout; the {label} are unverified")
        return
    if p.run([sys.executable, "-m", f"tools.{package}.fetch_payloads", "--check"], cwd=repo, check=False) != 0:
        p.die(f"the {label} are incomplete: run `py -m tools.{package}.fetch_payloads`, then "
              "restage (BuildCookRun ... -stage) so the Shipping build carries every payload")
    root = os.path.join(repo, "ue", "SourceArt", "Mattekar", folder)
    newest = max((os.path.getmtime(os.path.join(directory, name)) for directory, _, names in os.walk(root)
                  for name in names if name.endswith((".json", ".png"))), default=0)
    paks = glob.glob(os.path.join(staged, "Mattekar", "Content", "Paks", "*.pak"))
    staged_at = max((os.path.getmtime(path) for path in paks), default=None)
    if staged_at is None or staged_at < newest:
        p.die(f"the staged Shipping build predates the current {label} (or carries none): "
              "restage (BuildCookRun ... -stage) so it includes every fetched payload")


def _require_size_budget(staged: str) -> None:
    """#3510: no cooked package over its size budget (tools/release_budget.py). The stage is
    paked from the cooked tree, so that tree is what ships, unless something cooked again after
    staging."""
    registry = release_budget.COOKED / "Metadata" / "DevelopmentAssetRegistry.bin"
    paks = glob.glob(os.path.join(staged, "Mattekar", "Content", "Paks", "*.pak"))
    if not registry.is_file() or not paks or registry.stat().st_mtime > max(map(os.path.getmtime, paks)):
        p.die(f"the cooked tree ({release_budget.COOKED}) is missing or newer than the staged paks, so "
              "it is not what the stage shipped: recook and restage (BuildCookRun ... -cook -stage -pak)")
    try:
        report = release_budget.check_cook()
    except release_budget.BudgetError as exc:
        p.die(str(exc))
    p.log(f"product: cooked content {report['bytes'] / release_budget.GIB:.2f} GiB in "
          f"{report['packages']:,} packages; within the size budget")


def missing_source_inputs(repo: str) -> list[str]:
    """The checked-in files and folders the bundle copies or builds from that are not there. They
    exist before the cook, so the release preflight checks them too (#7937)."""
    required = [os.path.join(repo, "bridge", HOST_CONFIG_EXAMPLE)]
    required += [os.path.join(repo, "bridge", project) for project, _name in HOST_PROJECTS]
    required.append(os.path.join(repo, DECAL_HOST_BUILD))
    required += [os.path.join(repo, "tools", name) for name in (
        *BUNDLED_TOOL_FILES, *BUNDLED_TOOL_DATA_FILES, *BUNDLED_TOOL_PACKAGE_FILES)]
    required += [os.path.join(repo, source) for source, _target in BUNDLED_EXTERNAL_TOOL_FILES]
    required += [os.path.join(repo, name) for name in BUNDLED_REPO_DATA_FILES]
    required += [os.path.join(repo, "re", name) for name in BUNDLED_RE_FILES]
    required += [os.path.join(repo, name) for name in ("NOTICE.md", "LICENSE", "TERMS.md")]
    required += [str(third_party_notices.MANIFEST), os.path.join(repo, PLAIN_SPLASH),
                 os.path.join(repo, RTX_SPLASH)]
    required += [os.path.join(repo, brand_fonts.FONT_SOURCE_DIR, name)
                 for name in brand_fonts.shipped_licences()]
    missing = [path for path in required if not os.path.isfile(path)]
    missing += [os.path.join(repo, "tools", name) for name in BUNDLED_TOOL_DIRS
                if not os.path.isdir(os.path.join(repo, "tools", name))]
    return missing


def source_record(commit: str, rehearsal: bool = False) -> str:
    notice = ("REHEARSAL BUILD -- not for distribution. The commit below was not "
              "verified as published.\n") if rehearsal else ""
    return f"{notice}Source: {p.MATTEKAR_REPOSITORY_URL} at commit {commit}\n"


def build(out: str | None = None, python_version: str = DEFAULT_PYTHON_VERSION,
          python_cache: str | None = None, rehearsal: bool = False, unsigned: bool = False,
          step_equivalence: str | None = None) -> str:
    """Assemble the player bundle. `rehearsal` measures a commit that has no published
    source snapshot yet: it skips the public-repository proof and marks the bundle so
    player_release.py refuses to publish it anywhere but a local folder. `unsigned` skips
    Authenticode signing (a dev build); player_release.py refuses to publish such a bundle."""
    repo = p.REPO
    out = os.path.abspath(out or os.path.join(p.DIST, "product-bundle"))
    python_cache = python_cache or os.path.join(p.DIST, "python-embed")
    staged = os.path.join(repo, "ue", "Saved", "StagedBuilds", "Windows")
    _require_shipping_stage(staged)
    _require_music_bank(repo, staged)
    _require_item_icons(repo, staged)
    _require_fetched_payloads(repo, staged, "item payloads", "items", "Items")
    _require_fetched_payloads(repo, staged, "worn payloads", "garments", "Worn")
    staged_canyon = Path(staged) / "Mattekar/Content" / canyon_tier.CONTENT_PATH
    if not canyon_tile.current(staged_canyon, canyon_tier.source_identity(Path(repo) / "ue/Content/AcAssets")):
        p.die("the staged Northern Direlands canyon is missing, incomplete or stale; "
              "run `py tools/release_preflight.py --fix`, then cook and stage again")
    staged_tundra = Path(staged) / "Mattekar/Content" / tundra_tier.CONTENT_PATH
    if not tundra_tier.current(staged_tundra, tundra_tier.source_identity(Path(repo) / "ue/Content/AcAssets")):
        p.die("the staged tundra outcrop tier is missing, incomplete or stale; "
              "run `py tools/release_preflight.py --fix`, then cook and stage again")
    staged_obsidian = Path(staged) / "Mattekar/Content" / obsidian_tier.CONTENT_PATH
    if not obsidian_tier.current(staged_obsidian, obsidian_tier.source_identity(Path(repo) / "ue/Content/AcAssets")):
        p.die("the staged Obsidian Plains tier is missing, incomplete or stale; "
              "run `py tools/release_preflight.py --fix`, then cook and stage again")
    staged_wetland = Path(staged) / "Mattekar/Content" / wetland_tier.CONTENT_PATH
    if not wetland_tier.current(staged_wetland, wetland_tier.source_identity(Path(repo) / "ue/Content/AcAssets")):
        p.die("the staged wetland banks tier is missing, incomplete or stale; "
              "run `py tools/release_preflight.py --fix`, then cook and stage again")
    staged_coast = Path(staged) / "Mattekar/Content" / desert_coast_tier.CONTENT_PATH
    if not desert_coast_tier.current(staged_coast, desert_coast_tier.source_identity(Path(repo) / "ue/Content/AcAssets")):
        p.die("the staged desert coast is missing, incomplete or stale; "
              "run `py tools/release_preflight.py --fix`, then cook and stage again")
    staged_mountains = Path(staged) / "Mattekar/Content" / barren_mountains_tier.CONTENT_PATH
    if not barren_mountains_tier.current(staged_mountains, barren_mountains_tier.source_identity(Path(repo) / "ue/Content/AcAssets")):
        p.die("the staged barren mountain tier is missing, incomplete or stale; "
              "run `py tools/release_preflight.py --fix`, then cook and stage again")
    _require_size_budget(staged)
    host_source = os.path.join(repo, "bridge", "Release")
    missing = missing_source_inputs(repo)
    if not os.path.isfile(os.path.join(repo, SHIPPING_RECEIPT)):
        missing.append(os.path.join(repo, SHIPPING_RECEIPT))
    if missing:
        p.die("player bundle inputs missing: " + ", ".join(missing))
    _require_mod_kit_source(repo)

    mattekar_commit = _clean_repository_revision(p.REPO, "Mattekar")
    if rehearsal:
        p.log("product: REHEARSAL bundle -- the source is not checked against the public "
              "repository, and this bundle cannot be published")
        mattekar_source = mattekar_commit
    else:
        mattekar_source = _corresponding_mattekar_revision(mattekar_commit)
        _require_public_revision("Mattekar", p.MATTEKAR_REPOSITORY_URL, mattekar_source)

    _build_host_binaries(repo)
    _build_decal_host(repo)
    _prepare_output(out)
    p.log("product: packaged Shipping Base...")
    _copy_base_game(staged, out)
    base_content_id = _publish_base_identity(repo, out)
    p.log(f"product: published Base identity {base_content_id}")
    for _project, name in HOST_PROJECTS:
        shutil.copy2(os.path.join(host_source, name), os.path.join(out, "game", name))
    shutil.copy2(os.path.join(repo, "bridge", HOST_CONFIG_EXAMPLE),
                 os.path.join(out, "game", HOST_CONFIG_EXAMPLE))
    _copy_decal_host(repo, os.path.join(out, "game"))
    _write_shipped_plugins(repo, os.path.join(out, "game"))
    write_mod_kit(os.path.join(repo, MOD_KIT_SOURCE),
                  shipped_plugins(os.path.join(repo, SHIPPING_RECEIPT))["engine_version"],
                  mattekar_source, os.path.join(out, MOD_KIT_NAME))

    p.log("product: packaged datpipe...")
    p.run(["dotnet", "publish", os.path.join(repo, "datpipe"), *DATPIPE_PUBLISH_OPTIONS,
           "-o", os.path.join(out, "datpipe")])
    _require_same_revision("Mattekar", mattekar_commit,
                           _clean_repository_revision(p.REPO, "Mattekar"))
    for path in glob.glob(os.path.join(out, "datpipe", "*.pdb")):
        _rm(path)
    # The player's export cache keys on datpipe's source, not on the published bytes, which a
    # .NET patch on this machine changes throughout (cookless_content_pack_v1).
    from tools.rendition import cookless_export_cache_v1 as export_cache
    from tools.rendition import step_equivalence_v1 as step_equiv
    datpipe_source_fp = export_cache.datpipe_source_fingerprint(Path(repo) / "datpipe")
    with open(os.path.join(out, "datpipe", export_cache.DATPIPE_SOURCE_FINGERPRINT_NAME), "w",
              encoding="ascii", newline="\n") as stream:
        stream.write(datpipe_source_fp + "\n")
    _stage_step_equivalence(repo, out, datpipe_source_fp, step_equivalence, step_equiv)
    shutil.copy2(os.path.join(repo, "datpipe", "README.md"), os.path.join(out, "datpipe", "README.md"))
    with open(os.path.join(out, SOURCE_RECORD), "w", encoding="ascii") as stream:
        stream.write(source_record(mattekar_source, rehearsal))

    p.log(f"product: embeddable CPython {python_version}...")
    python_zip = os.path.join(python_cache, f"python-{python_version}-embed-amd64.zip")
    if not os.path.isfile(python_zip):
        p.download(f"https://www.python.org/ftp/python/{python_version}/"
                   f"python-{python_version}-embed-amd64.zip", python_zip)
    p.unzip(python_zip, os.path.join(out, "python"))

    _copy_licences(repo, out)

    p.log("product: cookless processor...")
    _copy_runtime_tools(repo, out)
    _copy_runtime_re_files(repo, out)
    _require_export_step_closure(repo, out)

    p.log("product: setup wizard...")
    p.run(["dotnet", "publish", os.path.join(repo, "wizard"), "-c", "Release", "-r", "win-x64",
           "--self-contained", "true", "-o", os.path.join(out, "wizard"), "-v", "quiet", "--nologo"])
    for path in glob.glob(os.path.join(out, "wizard", "*.pdb")):
        _rm(path)
    shutil.copy2(os.path.join(repo, "bridge", "Release", FRONT_DOOR_PROJECT[1]),
                 os.path.join(out, "wizard", FRONT_DOOR_PROJECT[1]))
    _attribute_splash(repo, out, _write_notices(repo, out))
    _require_single_copies(os.path.join(out, "game"))
    # Before the inventory and before anything hashes the bundle: signing rewrites the files.
    _sign_binaries(out, unsigned)
    _write_inventory(out, rehearsal, private_source_revision=mattekar_commit)
    p.log(f"product done: {'REHEARSAL ' if rehearsal else ''}player bundle at {out}")
    return out


def _stage_step_equivalence(repo: str, out: str, datpipe_source_fp: str,
                            explicit_path: str | None, step_equiv) -> None:
    """Copy a verified per-step datpipe equivalence table into ``out/datpipe/`` when available."""
    if explicit_path is not None:
        source = Path(explicit_path)
        table = step_equiv.load_table(source, expected_source_fingerprint=datpipe_source_fp)
        if table is None:
            p.die(f"product: step-equivalence table {source} is invalid or does not match datpipe "
                  f"source fingerprint {datpipe_source_fp}")
        shutil.copy2(source, os.path.join(out, "datpipe", step_equiv.STEP_EQUIVALENCE_NAME))
        p.log(f"product: bundled step-equivalence table ({len(table['dat_sets'])} DAT set(s))")
        return
    default_source = Path(repo) / step_equiv.REPO_STEP_EQUIVALENCE_PATH
    if default_source.is_file():
        table = step_equiv.load_table(default_source, expected_source_fingerprint=datpipe_source_fp)
        if table is not None:
            shutil.copy2(default_source, os.path.join(out, "datpipe", step_equiv.STEP_EQUIVALENCE_NAME))
            p.log(f"product: bundled step-equivalence table ({len(table['dat_sets'])} DAT set(s))")


def _sign_binaries(out: str, unsigned: bool) -> None:
    """Authenticode-sign the bundle's own binaries (tools/release_codesign.py, #8405). It fails
    the build when it cannot sign: only an explicit --unsigned skips it."""
    if unsigned:
        p.log("product: UNSIGNED binaries (--unsigned): player_release.py will not publish this "
              "bundle to the release host")
        return
    if not (Path(TOOLS_DIR) / "release_codesign.py").is_file():
        # The public source snapshot carries the builder without the maintainer release tools.
        p.log("product: no signing tool in this checkout; the binaries stay unsigned")
        return
    import release_codesign
    try:
        signed = release_codesign.sign_bundle(Path(out), log=p.log)
    except release_codesign.SigningError as exc:
        p.die(f"product: code signing failed: {exc}\n"
              "  (a dev or rehearsal build that will never be published may pass --unsigned)")
    p.log(f"product: signed {len(signed)} of {len(release_codesign.BUNDLE_BINARIES)} binaries")


def main() -> None:
    parser = argparse.ArgumentParser(description="Assemble the shippable Mattekar player bundle.")
    parser.add_argument("--out", default=None)
    parser.add_argument("--unsigned", action="store_true",
                        help="skip Authenticode signing (dev and rehearsal builds without the Azure "
                             "login); the bundle cannot then be published to the release host")
    parser.add_argument("--python-version", default=None)
    parser.add_argument("--python-cache", default=None)
    parser.add_argument("--step-equivalence", default=None,
                        help="path to a datpipe.step-equivalence.v1.json from compare_datpipe_outputs.py")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--rehearsal", action="store_true",
                      help="measure an unpublished commit: skip the public source "
                           "check and mark the bundle unpublishable")
    # The source snapshot carries the regular builder without the maintainer release tools.
    parser.set_defaults(from_rehearsal=None)
    if (Path(TOOLS_DIR) / "release_reuse.py").is_file():
        mode.add_argument("--from-rehearsal", type=Path, metavar="FOLDER",
                          help="reuse a passed Shipping rehearsal of this commit and its inputs")
    args = parser.parse_args()
    lock = nullcontext(True)
    # release_rehearsal.py holds the lock already and builds in <its folder>/product-bundle. A bundle built where the
    # clean-up looks (release_disk_artifacts._bundles: dist/release/* and dist/release/*/bundle) takes it as well.
    out = Path(args.out or "").resolve()
    release = (Path(p.DIST) / "release").resolve()
    in_release = out.name != "product-bundle" and (
        out.parent == release or (out.name == "bundle" and out.parent.parent == release))
    if (not args.rehearsal or in_release) and (Path(TOOLS_DIR) / "release_disk.py").is_file():
        import release_disk

        lock = release_disk.rehearsal_lock(release_disk.roots()[0])
    with lock as locked:
        if not locked:
            p.die("product: another rehearsal, release or cleanup is running in this checkout")
        _build_requested_bundle(parser, args)


def _build_requested_bundle(parser: argparse.ArgumentParser, args: argparse.Namespace) -> None:
    if args.from_rehearsal is not None:
        if args.python_version or args.python_cache or args.unsigned:
            parser.error("--from-rehearsal copies the rehearsed bundle as built (Python runtime and signatures)")
        import release_reuse
        from player_release_format import ReleaseError
        try:
            release_reuse.build(
                args.from_rehearsal, Path(args.out or os.path.join(p.DIST, "product-bundle")),
                step_equivalence=args.step_equivalence)
        except (ReleaseError, OSError, ValueError, subprocess.CalledProcessError) as exc:
            p.die(f"cannot reuse the rehearsal: {exc}")
    else:
        build(args.out, args.python_version or DEFAULT_PYTHON_VERSION, args.python_cache, args.rehearsal,
              args.unsigned, args.step_equivalence)


if __name__ == "__main__":
    main()
