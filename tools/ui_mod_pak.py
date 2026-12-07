"""Cook a content-only UI mod as a pak and install it where a Mattekar game finds it.

A mod is a content-only plugin under ``ue/Mods/`` (docs/ui-mods.md, ADR 0050). Its pak is a
UAT DLC cook based on a release's mod kit, with versioned (tagged) properties so it survives
later builds whose classes gain or lose properties. The installed folder is the distributable
mod: its descriptor enabled and stamped with the cooking engine's version, its own
``Config/Default<Name>.ini`` loose (the game reads it before the mod's paks mount), and its
``Content/Paks/Windows`` containers.

    py tools/ui_mod_pak.py cook ue/Mods/AcSampleUiMod/AcSampleUiMod.uplugin --kit modkit.zip
    py tools/ui_mod_pak.py cook ue/Mods/AcSampleUiMod/AcSampleUiMod.uplugin --release ModProof
    py tools/ui_mod_pak.py install ue/Mods/AcSampleUiMod/AcSampleUiMod.uplugin --root <root>
    py tools/ui_mod_pak.py install ue/Mods/AcSampleUiMod/AcSampleUiMod.uplugin --game <stage>

``--kit`` is a release's published ``modkit.zip`` (releases/<version>/modkit.zip at the release
host); ``--release`` names release data already under ``ue/Releases/`` (packaging.md). ``--root`` is a
player install root (``%LocalAppData%\\Mattekar``; the mod lands in ``Mods\\<Name>``), and
``--game`` a packaged game folder (``<game>/Mattekar/Mods/<Name>``).
"""

from __future__ import annotations

import argparse
import hashlib
import io
import json
import os
from pathlib import Path
import shutil
import sys
from typing import Sequence
import zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import run_uat  # noqa: E402
import ue_engine  # noqa: E402


REPO = Path(__file__).resolve().parents[1]
PROJECT = REPO / "ue" / "Mattekar.uproject"
PLATFORM = "Windows"
# The mod kit's format, as make_product_bundle.py writes it (MOD_KIT_SCHEMA, MOD_KIT_FILES).
KIT_SCHEMA = "mattekar.modkit.v1"
KIT_FILES = ("AssetRegistry.bin", "Metadata/DevelopmentAssetRegistry.bin")


def unpack_kit(kit: Path, repo: Path = REPO) -> str:
    """Unpack a release's mod kit (ADR 0050 section 2) as release data under
    ue/Releases/Kit-<hash>/Windows and return that release name for -BasedOnReleaseVersion.
    A kit from another engine is refused: the host would skip the mod it cooks."""
    data = kit.read_bytes()
    with zipfile.ZipFile(io.BytesIO(data)) as archive:
        info = json.loads(archive.read("modkit.json").decode("utf-8"))
        if not isinstance(info, dict) or info.get("schema") != KIT_SCHEMA:
            raise ValueError(f"{kit} is not a Mattekar mod kit")
        version = engine_version(repo)
        if info.get("engine_version") != version:
            raise ValueError(f"{kit} was made by engine {info.get('engine_version')}; this "
                             f"checkout's engine is {version}")
        release = "Kit-" + hashlib.sha256(data).hexdigest()[:12]
        target = repo / "ue" / "Releases" / release / PLATFORM
        for name in KIT_FILES:  # only the names the kit format has: nothing else is written
            path = target.joinpath(*name.split("/"))
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(archive.read(name))
    return release


def staged_mod(plugin: Path) -> Path:
    """The folder a DLC cook of ``plugin`` stages: Mattekar/Mods/<Name>."""
    return (plugin.parent / "Saved" / "StagedBuilds" / PLATFORM / PROJECT.stem / "Mods"
            / plugin.stem)


def cook_arguments(plugin: Path, release: str, configuration: str) -> list[str]:
    # -VersionCookedContent: an unversioned mod crashed a later build at startup (ADR 0050).
    return [
        "BuildCookRun", f"-project={PROJECT}", "-platform=Win64",
        f"-clientconfig={configuration}", f"-DLCName={plugin.stem}",
        f"-BasedOnReleaseVersion={release}", "-VersionCookedContent", "-cook", "-stage",
        "-pak", "-skipdeploy", "-unattended", "-utf8output",
    ]


def engine_version(repo: Path = REPO) -> str:
    """The checkout's engine as Major.Minor.Patch, from Engine/Build/Build.version."""
    build = json.loads((ue_engine.engine_root(repo) / "Engine" / "Build" / "Build.version")
                       .read_text(encoding="utf-8"))
    return f"{build['MajorVersion']}.{build['MinorVersion']}.{build['PatchVersion']}"


def installed_descriptor(plugin: Path, version: str) -> str:
    """The source descriptor, enabled and stamped with the cooking engine's version. The game
    only discovers a mod; one whose descriptor disables itself stays off (the sample's source
    descriptor is disabled to keep it out of the base build), and the host leaves out a mod
    cooked by another engine."""
    descriptor = json.loads(plugin.read_text(encoding="utf-8"))
    descriptor["EnabledByDefault"] = True
    descriptor["EngineVersion"] = version
    return json.dumps(descriptor, indent="\t") + "\n"


def install(plugin: Path, mods: Path, version: str) -> Path:
    """Replace ``<mods>/<Name>`` with the cooked mod; return that folder."""
    source = staged_mod(plugin)
    if not any((source / "Content" / "Paks" / PLATFORM).glob("*.utoc")):
        raise FileNotFoundError(f"no cooked {plugin.stem} container under {source}; "
                                "run cook first")
    target = mods / plugin.stem
    # Build the replacement and swap it in, so a failed copy leaves the previous install
    # as it was. The work folder sits outside the mods folder: the game discovers every
    # .uplugin there, so a leftover copy would be a second plugin of the same name.
    work = mods.parent / "ModInstall"
    incoming = work / (plugin.stem + ".incoming")
    previous = work / (plugin.stem + ".previous")
    if previous.exists():
        if target.exists():
            shutil.rmtree(previous)
        else:
            previous.rename(target)  # an interrupted swap: put the old install back
    if incoming.exists():
        shutil.rmtree(incoming)
    work.mkdir(exist_ok=True)
    mods.mkdir(exist_ok=True)
    try:
        shutil.copytree(source, incoming)
        config = plugin.parent / "Config"
        if config.is_dir():
            shutil.copytree(config, incoming / "Config", dirs_exist_ok=True)
        (incoming / plugin.name).write_text(installed_descriptor(plugin, version),
                                            encoding="utf-8")
    except OSError:
        shutil.rmtree(incoming, ignore_errors=True)
        raise
    if target.exists():
        target.rename(previous)
    try:
        incoming.rename(target)
    except OSError:
        if previous.exists():
            previous.rename(target)
        raise
    shutil.rmtree(previous, ignore_errors=True)
    try:
        work.rmdir()
    except OSError:
        pass
    return target


def mods_folder(root: Path | None, game: Path | None) -> Path:
    """The folder mods install into: <root>/Mods, or a packaged game's Mattekar/Mods."""
    if root is not None:
        if not root.is_dir():
            raise FileNotFoundError(f"{root} is not a folder")
        return root / "Mods"
    project_dir = game / PROJECT.stem
    if not (project_dir / "Binaries").is_dir():
        raise FileNotFoundError(f"{game} is not a packaged game root (no Mattekar/Binaries)")
    return project_dir / "Mods"


def main(argv: Sequence[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    commands = parser.add_subparsers(dest="command", required=True)
    cook = commands.add_parser("cook", help="DLC-cook the mod against a release's mod kit")
    cook.add_argument("plugin", type=Path)
    based_on = cook.add_mutually_exclusive_group(required=True)
    based_on.add_argument("--kit", type=Path, help="a release's published modkit.zip")
    based_on.add_argument("--release", help="release data already under ue/Releases/")
    cook.add_argument("--config", default="Development",
                      choices=("Development", "Shipping"))
    put = commands.add_parser("install", help="install the cooked mod")
    put.add_argument("plugin", type=Path)
    where = put.add_mutually_exclusive_group(required=True)
    where.add_argument("--root", type=Path,
                       help="player install root (%%LocalAppData%%\\Mattekar): <root>/Mods")
    where.add_argument("--game", type=Path,
                       help="packaged game root (the folder holding Mattekar/)")
    args = parser.parse_args(argv)
    plugin = args.plugin.resolve()
    if not plugin.is_file():
        parser.error(f"{plugin} is not a .uplugin file")
    if args.command == "cook":
        release = args.release
        if args.kit is not None:
            try:
                release = unpack_kit(args.kit.resolve())
            except (OSError, ValueError, KeyError, zipfile.BadZipFile) as exc:
                print(f"ui_mod_pak: {exc}", file=sys.stderr)
                return 1
            print(f"mod kit {args.kit} -> ue/Releases/{release}")
        return run_uat.run(cook_arguments(plugin, release, args.config))
    try:
        mods = mods_folder(args.root and args.root.resolve(), args.game and args.game.resolve())
        target = install(plugin, mods, engine_version())
    except (OSError, ValueError, KeyError) as exc:
        print(f"ui_mod_pak: {exc}", file=sys.stderr)
        return 1
    print(f"installed {plugin.stem} -> {target}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
