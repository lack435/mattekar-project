"""Per-checkout settings that let two full checkouts share one machine.

Both live in the checkout's own, gitignored editor user settings,
ue/Saved/Config/WindowsEditor/EditorPerProjectUserSettings.ini, over the project default in
ue/Config/DefaultEditorPerProjectUserSettings.ini, the layering the engine itself uses:

  [/Script/ModelContextProtocolEngine.ModelContextProtocolSettings]
  ServerPortNumber=8010        the port this checkout's editor serves MCP on (default 8000)

  [Mattekar.DevCheckout]
  BridgeInstance=1             this checkout's bridge instance: its own live AC client, shared
                               memory and client slot (default 0, the one every machine has)

`py tools/checkout_instance.py set <n>` writes both; docs/setup.md "A second checkout on the
same machine" explains them. AC_BRIDGE_INSTANCE in the environment overrides BridgeInstance,
which is how MattekarHost hands a packaged game its instance (#4238).

Stdlib only: the UE editor's Python, the stack and the tools all read it.
"""
from __future__ import annotations

import os
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]

MCP_SETTINGS_SECTION = "/Script/ModelContextProtocolEngine.ModelContextProtocolSettings"
MCP_PORT_KEY = "ServerPortNumber"
DEFAULT_MCP_PORT = 8000  # UModelContextProtocolSettings::ServerPortNumber's own default

CHECKOUT_SECTION = "Mattekar.DevCheckout"
BRIDGE_INSTANCE_KEY = "BridgeInstance"
from protocol_layout import INSTANCE_ENV, MAX_INSTANCES  # noqa: E402 -- the stack's mirror of the contract

# The editor port that goes with an instance when checkout_instance.py sets one: 8000, 8010, ...
# so the -game window's port (editor + 1) never meets another checkout's editor.
PORT_STEP = 10


def default_layer(root: os.PathLike | str = REPO) -> Path:
    return Path(root) / "ue" / "Config" / "DefaultEditorPerProjectUserSettings.ini"


def user_layer(root: os.PathLike | str = REPO) -> Path:
    return Path(root) / "ue" / "Saved" / "Config" / "WindowsEditor" / "EditorPerProjectUserSettings.ini"


def _read_text(path: Path) -> str | None:
    """A UE ini's text, or None when it is absent. UE writes a Saved ini as UTF-8 or UTF-16."""
    try:
        data = path.read_bytes()
    except OSError:
        return None
    if data[:2] in (b"\xff\xfe", b"\xfe\xff"):
        return data.decode("utf-16")
    return data.decode("utf-8-sig", errors="replace")


def ini_value(path: Path, section: str, key: str) -> str | None:
    """The last value one UE ini layer gives `key` in `section`, or None. Sections and keys
    match case-insensitively, as UE looks them up (keys are FNames)."""
    text = _read_text(path)
    if text is None:
        return None
    in_section = False
    value = None
    for raw in text.splitlines():
        line = raw.strip()
        if line.startswith("[") and line.endswith("]"):
            in_section = line[1:-1].lower() == section.lower()
            continue
        name, separator, rest = line.partition("=")
        if in_section and separator and name.strip().lower() == key.lower():
            value = rest.strip()
    return value


def setting(root: os.PathLike | str, section: str, key: str) -> str | None:
    """The checkout's value for a setting: the user layer over the project default."""
    for layer in (user_layer(root), default_layer(root)):
        value = ini_value(layer, section, key)
        if value is not None:
            return value
    return None


def _int_in(value: str | None, low: int, high: int) -> int | None:
    if value is None or not value.isdigit():
        return None
    number = int(value)
    return number if low <= number <= high else None


def editor_mcp_port(root: os.PathLike | str = REPO) -> int:
    """The port this checkout's editor serves MCP on (a value the engine would refuse is ignored)."""
    port = _int_in(setting(root, MCP_SETTINGS_SECTION, MCP_PORT_KEY), 1, 65535)
    return DEFAULT_MCP_PORT if port is None else port


def configured_bridge_instance(root: os.PathLike | str = REPO) -> int | None:
    """BridgeInstance as the checkout's settings give it, ignoring the environment; None when unset
    or not an instance the bridge accepts."""
    return _int_in(setting(root, CHECKOUT_SECTION, BRIDGE_INSTANCE_KEY), 0, MAX_INSTANCES - 1)


def bridge_instance(root: os.PathLike | str = REPO) -> int:
    """This checkout's bridge instance: AC_BRIDGE_INSTANCE when set (an invalid value raises
    ValueError, as the bridge would not accept it either), else BridgeInstance, else 0."""
    text = os.environ.get(INSTANCE_ENV, "")
    if text:
        if text != "0" and (not text.isascii() or not text.isdigit() or text.startswith("0")
                            or int(text) >= MAX_INSTANCES):
            raise ValueError(f"{INSTANCE_ENV}={text!r} is not a bridge instance (0..{MAX_INSTANCES - 1})")
        return int(text)
    configured = configured_bridge_instance(root)
    return 0 if configured is None else configured


def write_setting(path: Path, section: str, key: str, value: str | None) -> None:
    """Set (or, with None, remove) one key in a UE ini, keeping every other line as it is.
    A missing section is appended. Close this checkout's editor first: it rewrites the file
    from memory when it exits."""
    text = _read_text(path)
    lines = text.splitlines() if text is not None else []
    out: list[str] = []
    in_section = False
    seen_section = False
    written = False
    for raw in lines:
        stripped = raw.strip()
        if stripped.startswith("[") and stripped.endswith("]"):
            if in_section and not written and value is not None:
                out.append(f"{key}={value}")
                written = True
            in_section = stripped[1:-1].lower() == section.lower()
            seen_section = seen_section or in_section
            out.append(raw)
            continue
        name, separator, _rest = stripped.partition("=")
        if in_section and separator and name.strip().lower() == key.lower():
            if value is not None and not written:
                out.append(f"{key}={value}")
                written = True
            continue
        out.append(raw)
    if in_section and not written and value is not None:
        out.append(f"{key}={value}")
        written = True
    if not seen_section and value is not None:
        if out and out[-1].strip():
            out.append("")
        out += [f"[{section}]", f"{key}={value}"]
    path.parent.mkdir(parents=True, exist_ok=True)
    # Bytes, not write_text: text mode on Windows would turn each "\r\n" into "\r\r\n".
    path.write_bytes(("\r\n".join(out) + "\r\n").encode("utf-8"))
