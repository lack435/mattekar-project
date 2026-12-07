"""Third-party notices for the player bundle (#1806).

Everything a player receives that someone else wrote is claimed in licenses/components.json: a
component (who made it, what it is for, its licence, the files that ship it, its notice files),
and every third-party engine module the Shipping game links. write() checks that manifest
against the bundle actually built and gives the bundle what those licences ask for:

    licenses/<id>/...          each shipped component's licence and notice files
    licenses/unreal-engine/    the licences of the engine's third-party libraries in the game
    THIRD-PARTY-NOTICES.md     the index: what each component is, its licence, where its notices are

It refuses (NoticeError) a bundle that ships something the manifest does not claim -- a DLL, EXE
or PYD no `shipped` pattern matches, a datpipe NuGet package no component lists, an external
engine module the Shipping game links that no entry lists -- or a shipped component whose notice
file is missing. Adding a dependency therefore means adding its notice.

Notice sources: `repo:<path>` (this checkout), `engine:<path>` (the engine root) and
`bundle:<path>` (already in the bundle, referenced in place). `shipped` patterns are fnmatch
patterns over bundle-relative paths with `/`, where `*` also crosses folders; `"always"` marks
a component with no file of its own to find (inside the paks). An `own` component (Mattekar's
code) only claims its binaries and is not listed.
"""

from __future__ import annotations

import datetime
import fnmatch
import json
import shutil
import subprocess
import tempfile
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
MANIFEST = REPO / "licenses" / "components.json"
# The game's Credits page reads the same manifest (#1809), staged with the game's content. Edit
# licenses/components.json and copy it here; test_third_party_notices keeps the two in step.
GAME_CREDITS = REPO / "ue" / "Content" / "Mattekar" / "UI" / "Credits" / "components.json"
SCHEMA = "mattekar.third-party.v1"
INDEX_NAME = "THIRD-PARTY-NOTICES.md"
LICENCE_DIR = "licenses"
ENGINE_LICENCE_DIR = "Engine/Source/ThirdParty/Licenses"
BINARY_SUFFIXES = (".dll", ".exe", ".pyd")
# A player's installed version folder names the bundle's wizard\ setup\ (player_release.RENAMES).
INSTALLED_NAMES = {"wizard": "setup"}
NONE_REASONS = ("epic", "platform-sdk", "not-shipped")
# Statements quote notices exactly (Epic's has the registered sign and an en dash); the manifest
# is ASCII, so it writes them {registered} and {dash}, and the index gets the real characters.
STATEMENT_MARKS = {"registered": chr(0xAE), "dash": chr(0x2013)}


class NoticeError(RuntimeError):
    """The bundle ships something whose licence the manifest does not account for."""


def load_manifest(path: Path = MANIFEST) -> dict:
    manifest = json.loads(Path(path).read_text(encoding="ascii"))
    if manifest.get("schema") != SCHEMA:
        raise NoticeError(f"{path} is not a {SCHEMA} manifest")
    return manifest


def bundle_files(bundle: Path) -> list[str]:
    return sorted(path.relative_to(bundle).as_posix() for path in bundle.rglob("*") if path.is_file())


def _matches(patterns, files: list[str]) -> list[str]:
    return [name for name in files if any(fnmatch.fnmatch(name, pattern) for pattern in patterns)]


def datpipe_packages(assets_json: Path) -> list[str]:
    """The NuGet packages whose files ship in datpipe: those that give some restore target runtime
    or native assets (its project.assets.json). Build-time tools, such as the trimmer's
    Microsoft.NET.ILLink.Tasks, give none and do not ship."""
    assets = json.loads(Path(assets_json).read_text(encoding="utf-8"))
    shipped = set()
    for target in assets["targets"].values():
        for name, entry in target.items():
            if entry.get("type") != "package":
                continue
            files = [*entry.get("runtime", {}), *entry.get("native", {}), *entry.get("runtimeTargets", {})]
            if any(not path.endswith("_._") for path in files):
                shipped.add(name.split("/", 1)[0])
    return sorted(shipped)


def shipping_external_modules(engine: Path, uproject: Path, target: str = "Mattekar") -> list[str]:
    """The third-party (External) engine modules the Shipping game target links, from
    UnrealBuildTool's JSON export of the target (a few seconds; no build)."""
    ubt = Path(engine) / "Engine" / "Binaries" / "DotNET" / "UnrealBuildTool" / "UnrealBuildTool.exe"
    with tempfile.TemporaryDirectory(prefix="mattekar-ubt-export-") as scratch:
        export = Path(scratch) / "target.json"
        result = subprocess.run([str(ubt), "-Mode=JsonExport", target, "Win64", "Shipping",
                                 f"-Project={uproject}", f"-OutputFile={export}", "-NoMutex"],
                                capture_output=True, text=True, check=False)
        if result.returncode != 0 or not export.is_file():
            raise NoticeError("UnrealBuildTool could not export the Shipping target's modules:\n"
                              + (result.stdout + result.stderr)[-3000:])
        modules = json.loads(export.read_text(encoding="utf-8"))["Modules"]
    return sorted(name for name, module in modules.items() if module.get("Type") == "External")


def _resolve(source: str, repo: Path, engine: Path, bundle: Path) -> tuple[Path, bool]:
    """(the path a notice source names, whether it is already in the bundle)."""
    kind, _, relative = source.partition(":")
    roots = {"repo": repo, "engine": engine, "bundle": bundle}
    if kind not in roots or not relative:
        raise NoticeError(f"notice source {source!r} is not repo:, engine: or bundle:")
    return roots[kind] / relative, kind == "bundle"


def _shown(path: str) -> str:
    """A bundle path as a player finds it in the installed version folder."""
    first, _, rest = path.partition("/")
    return "\\".join([INSTALLED_NAMES.get(first, first), *rest.split("/")]) if rest else path


def write(bundle: Path, repo: Path, engine: Path, packages: list[str], engine_modules: list[str],
          manifest: dict | None = None, year: int | None = None) -> list[str]:
    """Check the manifest against `bundle` and write its licences and index; returns the ids of
    the components the bundle ships. `packages` are datpipe's NuGet packages, `engine_modules`
    the external modules the Shipping game links."""
    manifest = manifest or load_manifest()
    year = year or datetime.date.today().year
    components = manifest["components"]
    modules = {entry["module"]: entry for entry in manifest.get("engine_modules", [])}
    files = bundle_files(bundle)
    problems: list[str] = []

    claims = [entry.get("shipped", []) for entry in (*components, *modules.values())
              if entry.get("shipped") != "always"]
    unclaimed = [name for name in files if name.lower().endswith(BINARY_SUFFIXES)
                 and not any(_matches(patterns, [name]) for patterns in claims)]
    problems += [f"{name} ships, but no component in licenses/components.json claims it"
                 for name in unclaimed]
    listed = {package for component in components for package in component.get("packages", [])}
    problems += [f"datpipe uses the NuGet package {package}, which no component lists"
                 for package in packages if package not in listed]
    problems += [f"the Shipping game links the engine module {module}, which engine_modules does not list"
                 for module in engine_modules if module not in modules]

    # (source, bundle-relative target) of every licence file to copy; nothing is written until
    # the whole manifest has checked out, so a refused bundle gains no partial licenses/ tree.
    copies: list[tuple[Path, str]] = []
    shipped: list[dict] = []
    for component in components:
        present = component.get("shipped") == "always" or bool(_matches(component["shipped"], files))
        if not present:
            if component.get("required"):
                problems.append(f"{component['id']} is required but none of its files are in the bundle "
                                f"({', '.join(component['shipped'])})")
            continue
        notices = []
        for source in component.get("notices", []):
            path, in_bundle = _resolve(source, repo, bundle=bundle, engine=engine)
            if not path.exists():
                problems.append(f"{component['id']} ships, but its notice {source} is missing")
            elif in_bundle:
                notices.append(path.relative_to(bundle).as_posix())
            else:
                target = f"{LICENCE_DIR}/{component['id']}/{path.name}"
                copies.append((path, target))
                notices.append(target)
        if not component.get("own"):
            shipped.append({**component, "notice_paths": notices})

    shipped_ids = {component["id"] for component in shipped}
    libraries = []
    for name in engine_modules:
        entry = modules.get(name)
        if entry is None:
            continue
        reason = entry.get("none_reason")
        if reason == "component":
            # Its licence is a listed component's, which must then ship too.
            if entry.get("covered_by") not in shipped_ids:
                problems.append(f"engine module {name} is covered by {entry.get('covered_by')!r}, "
                                "which does not ship")
            continue
        if reason is not None:
            if reason not in NONE_REASONS:
                problems.append(f"engine module {name}: unknown none_reason {reason!r}")
            continue
        # The licence files Epic keeps for it, then any other source (repo:, engine:), which goes in
        # a folder of the module's own since those are often all called LICENSE.
        sources = [(Path(engine) / ENGINE_LICENCE_DIR / file_name, f"{LICENCE_DIR}/unreal-engine/{file_name}")
                   for file_name in entry.get("files", [])]
        for source in entry.get("notices", []):
            path, _in_bundle = _resolve(source, repo, bundle=bundle, engine=engine)
            sources.append((path, f"{LICENCE_DIR}/unreal-engine/{name}/{path.name}"))
        if not sources:
            problems.append(f"engine module {name} ships, but its entry names no licence")
        notices = []
        for source, target in sources:
            if not source.is_file():
                problems.append(f"engine module {name} ships, but its licence {source.name} is missing")
                continue
            copies.append((source, target))
            notices.append(target)
        if notices:
            libraries.append({**entry, "notice_paths": notices})

    if problems:
        raise NoticeError("the bundle's third-party notices are incomplete:\n  " + "\n  ".join(problems))
    for source, target in copies:
        (bundle / target).parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, bundle / target)
    (bundle / INDEX_NAME).write_text(_index(shipped, libraries, year), encoding="utf-8", newline="\n")
    return [component["id"] for component in shipped]


def _index(components: list[dict], libraries: list[dict], year: int) -> str:
    lines = [
        "# Third-party software in Mattekar",
        "",
        "Mattekar's own code, datpipe included, is under the MIT License (`LICENSE`). The player "
        "terms are in `TERMS.md`. This "
        "file lists the software from others in this release, its licence, and where its licence "
        "and notices are (paths are in this version's folder).",
        "",
    ]
    for component in components:
        lines += [f"## {component['name']}", ""]
        lines.append(f"By {component['by'].rstrip('.')}. {component['use']}.")
        licence = component["licence"] + (f" ({component['url']})" if component.get("url") else "")
        lines += ["", f"Licence: {licence}."]
        if component["notice_paths"]:
            lines.append("Notices: " + ", ".join(f"`{_shown(path)}`" for path in component["notice_paths"]) + ".")
        for statement in component.get("statement", []):
            lines += ["", statement.format(year=year, **STATEMENT_MARKS)]
        lines.append("")
    if libraries:
        lines += ["## Libraries inside Unreal Engine", "",
                  "Unreal Engine builds these into the game; their licences are in "
                  "`licenses\\unreal-engine\\`.", "",
                  "| Library | Licence | Files |", "|---|---|---|"]
        lines += [f"| {library['library']} | {library['licence']} | "
                  + ", ".join(f"`{_shown(path).split(chr(92), 2)[2]}`" for path in library["notice_paths"])
                  + " |" for library in libraries]
        lines.append("")
    return "\n".join(lines)
