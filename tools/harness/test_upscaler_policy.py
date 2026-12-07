"""Mirror checks between the upscaler policy and the vendor plugins it drives (ADR 0042).

AcUpscalerPolicy links no vendor module: it reaches DLSS, Streamline and FSR through console
variable names, reflected class paths and function names, and enum values it copies by hand. A
vendor rename or renumbering breaks nothing at compile time -- the policy just finds no cvar,
resolves no class or function, or sends the wrong mode, and reports the feature unsupported. So
each copied value is parsed out of the policy and out of the vendor's own source and compared.
Comments are blanked first, so a commented-out declaration cannot satisfy a mirror.

The FSR plugin is tracked, so its checks always run. The NVIDIA package is developer-supplied
and gitignored (ADR 0042 s1); its checks skip on a clone without it. The policy's behaviour is
covered by the Mattekar.Upscaler.* automation tests, not here.
"""

from __future__ import annotations

import re
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
POLICY_CPP = ROOT / "ue" / "Plugins" / "AcBridge" / "Source" / "AcBridge" / "Private" / "AcUpscalerPolicy.cpp"
THIRD_PARTY = ROOT / "ue" / "Plugins" / "third_party"
FSR_SOURCE = THIRD_PARTY / "AMD" / "FSR" / "Source"
NVIDIA = THIRD_PARTY / "NVIDIA"
STREAMLINE_DLSSG_H = (NVIDIA / "StreamlineDLSSG" / "Source" / "StreamlineDLSSGBlueprint" / "Public"
                      / "StreamlineLibraryDLSSG.h")
STREAMLINE_REFLEX_H = (NVIDIA / "StreamlineReflex" / "Source" / "StreamlineReflexBlueprint" / "Public"
                       / "StreamlineLibraryReflex.h")

CVAR_REGISTRATION = re.compile(
    r'(?:TAutoConsoleVariable<[^>]*>|FAutoConsoleVariableRef|FAutoConsoleVariable)\s+\w+\s*\(\s*'
    r'TEXT\("([^"]+)"\)')
# A string or char literal (kept) or a comment (blanked).
COMMENT_OR_LITERAL = re.compile(
    r'("(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\')|//[^\n]*|/\*.*?\*/', re.S)


def _code(path: Path) -> str:
    text = path.read_text(encoding="utf-8", errors="replace")
    return COMMENT_OR_LITERAL.sub(lambda m: m.group(1) or " ", text)


def _policy_strings() -> dict[str, str]:
    """{constant: value} for the policy's `const TCHAR* const X = TEXT("...")` declarations."""
    return dict(re.findall(r'const TCHAR\* const (\w+) =\s*TEXT\("([^"]+)"\);', _code(POLICY_CPP)))


def _policy_bytes(prefix: str) -> dict[str, int]:
    """{suffix: value} for the policy's `constexpr uint8 <prefix><suffix> = N;` declarations."""
    return {name: int(value) for name, value in
            re.findall(rf"constexpr uint8 {prefix}(\w+) = (\d+);", _code(POLICY_CPP))}


def _enum_values(header: Path, enum: str) -> dict[str, int]:
    body = re.search(rf"enum class {enum}\s*:\s*\w+\s*\{{(.*?)\}};", _code(header), re.S)
    if body is None:
        raise AssertionError(f"{enum} not found in {header}")
    return {name: int(value) for name, value in re.findall(r"(\w+)\s*=\s*(\d+)", body.group(1))}


def _sources(roots: list[Path], skip: tuple[str, ...] = ()) -> list[Path]:
    files: list[Path] = []
    for root in roots:
        for path in root.rglob("*"):
            if path.suffix in (".cpp", ".h") and not any(part in skip for part in path.parts):
                files.append(path)
    return files


def _registered_cvars(files: list[Path]) -> set[str]:
    names: set[str] = set()
    for path in files:
        names.update(CVAR_REGISTRATION.findall(_code(path)))
    return names


def _nvidia_sources() -> list[Path]:
    return [plugin / "Source" for plugin in NVIDIA.iterdir() if (plugin / "Source").is_dir()]


def _require_nvidia(test: unittest.TestCase) -> None:
    if not NVIDIA.is_dir() or not _nvidia_sources():
        test.skipTest("NVIDIA package not installed (developer-supplied, ADR 0042 s1)")


def _class_body(library_path: str) -> str | None:
    """The body of the class a `/Script/<Module>.<Class>` path names, from the NVIDIA module's
    headers, or None if no header there declares it."""
    module, cls = library_path[len("/Script/"):].split(".", 1)
    module_dirs = [src / module for src in _nvidia_sources() if (src / module).is_dir()]
    declares = re.compile(rf"\bclass\s+(?:[A-Z0-9_]+_API\s+)?U{cls}\b[^;{{]*\{{")
    for header in _sources(module_dirs):
        if header.suffix != ".h":
            continue
        code = _code(header)
        match = declares.search(code)
        if match:
            depth, end = 1, match.end()
            while depth and end < len(code):
                depth += {"{": 1, "}": -1}.get(code[end], 0)
                end += 1
            return code[match.end():end]
    return None


class UpscalerVendorMirrorTests(unittest.TestCase):
    def test_policy_cvars_are_the_ones_fsr_registers(self) -> None:
        wanted = {v for v in _policy_strings().values() if v.startswith("r.FidelityFX.")}
        self.assertTrue(wanted, "the policy's FSR cvar constants did not parse")
        # Tracked, so absent only from a sparse checkout: say so rather than report every
        # cvar unregistered (#4191).
        self.assertTrue(FSR_SOURCE.is_dir(), f"the tracked FSR plugin source is absent: {FSR_SOURCE}")
        registered = _registered_cvars(_sources([FSR_SOURCE], skip=("fidelityfx-sdk",)))
        self.assertEqual(wanted - registered, set(), "the FSR plugin no longer registers these")

    def test_policy_cvars_are_the_ones_nvidia_registers(self) -> None:
        _require_nvidia(self)
        wanted = {v for v in _policy_strings().values()
                  if v.startswith(("r.NGX.", "r.Streamline."))}
        self.assertTrue(wanted, "the policy's NVIDIA cvar constants did not parse")
        registered = _registered_cvars(_sources(_nvidia_sources()))
        self.assertEqual(wanted - registered, set(), "the NVIDIA plugins no longer register these")

    def test_reflected_library_classes_exist_where_the_policy_looks(self) -> None:
        _require_nvidia(self)
        paths = [v for v in _policy_strings().values() if v.startswith("/Script/")]
        self.assertTrue(paths, "the policy's reflected class paths did not parse")
        for path in paths:
            with self.subTest(path=path):
                self.assertIsNotNone(_class_body(path), f"nothing declares {path}")

    def test_reflected_functions_are_declared_on_their_library(self) -> None:
        _require_nvidia(self)
        strings = _policy_strings()
        # <Library>Function<Name> is called on the class at <Library>LibraryPath.
        functions = [(m.group(1), value) for name, value in strings.items()
                     if (m := re.fullmatch(r"(Dlss|Reflex|Dlssg)Function\w+", name))]
        self.assertTrue(functions, "the policy's reflected function constants did not parse")
        for library, function in functions:
            with self.subTest(function=function):
                path = strings.get(library + "LibraryPath")
                self.assertIsNotNone(path, f"no {library}LibraryPath for {function}")
                body = _class_body(path)
                self.assertIsNotNone(body, f"nothing declares {path}")
                self.assertRegex(body, rf"UFUNCTION\([^)]*\)[^;{{]*?\b{function}\s*\(",
                                 f"{path} declares no UFUNCTION {function}")

    def test_dlssg_mode_values_match_streamline(self) -> None:
        _require_nvidia(self)
        ours = _policy_bytes("StreamlineDlssgMode")
        self.assertTrue(ours, "the policy's DLSS-G mode constants did not parse")
        theirs = _enum_values(STREAMLINE_DLSSG_H, "EStreamlineDLSSGMode")
        # The policy names them 2X/3X/4X; the plugin names them On2X/On3X/On4X.
        self.assertEqual({k: theirs.get("On" + k) for k in ours}, ours)

    def test_reflex_mode_values_match_streamline(self) -> None:
        _require_nvidia(self)
        ours = _policy_bytes("StreamlineReflexMode")
        self.assertTrue(ours, "the policy's Reflex mode constants did not parse")
        theirs = _enum_values(STREAMLINE_REFLEX_H, "EStreamlineReflexMode")
        self.assertEqual({k: theirs.get(k) for k in ours}, ours)


if __name__ == "__main__":
    unittest.main()
