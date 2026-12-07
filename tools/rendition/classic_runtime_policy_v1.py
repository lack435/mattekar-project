"""Publish the permanent zero-container Classic representation policy."""

from __future__ import annotations

from pathlib import Path

from tools.rendition import catalog_v1 as catalog
from tools.rendition import representation_plan_v1 as representation


def _scopes() -> tuple[representation.RepresentationPolicyScope, ...]:
    preference = representation.RepresentationPreference.PREFER_RUNTIME_ALLOW_COOKED
    return (
        representation.RepresentationPolicyScope(
            catalog.Namespace.AC_PORTAL, catalog.PresentationFamily.WORLD_ART,
            catalog.Rendition.CLASSIC, preference, catalog.AssetKind.SETUP),
        representation.RepresentationPolicyScope(
            catalog.Namespace.AC_PORTAL, catalog.PresentationFamily.CHARACTERS,
            catalog.Rendition.CLASSIC, preference, catalog.AssetKind.SETUP),
        representation.RepresentationPolicyScope(
            catalog.Namespace.AC_PORTAL, catalog.PresentationFamily.WORLD_ART,
            catalog.Rendition.CLASSIC, preference, catalog.AssetKind.GFX_OBJ),
        representation.RepresentationPolicyScope(
            catalog.Namespace.AC_PORTAL, catalog.PresentationFamily.AUDIO_SOURCES,
            catalog.Rendition.CLASSIC, preference, catalog.AssetKind.WAVE),
    )


def canonical_bytes() -> bytes:
    return representation.RepresentationPolicyV1(
        representation.CONTENT_CONTRACT_REVISION, scopes=_scopes()).canonical_json()


def write(output: Path) -> Path:
    output.mkdir(parents=True, exist_ok=True)
    path = output / representation.SIDECAR_NAME
    path.write_bytes(canonical_bytes())
    return path


def scope_runtime_base(authored_base: Path, output: Path) -> Path:
    """The Base metadata a player installation runs from: the authored catalog and authority
    policy (so authored Restored/Remastered providers remain) with this permanent Classic
    runtime representation policy in place of the authored one.

    One function for both sides, so they cannot drift: the product bundle publishes its Base
    identity from this, and the content processor uses it at install time. A separate
    (--out) install republishes from it, byte for byte. An in-place (ADR 0047) install
    publishes nothing and only compares the installed Base against it
    (cookless_install_v1.activate_in_place), so a release's installed Base files never change
    (files listed in a release are immutable once installed)."""
    from tools.rendition import authority_v1 as authority
    from tools.rendition import base_manifest_v1 as base_manifest

    output.mkdir(parents=True, exist_ok=True)
    for name in (base_manifest.CATALOG_NAME, authority.SIDECAR_NAME):
        source = Path(authored_base) / name
        if not source.is_file():
            raise FileNotFoundError(f"authored Base metadata is missing {source}")
        (output / name).write_bytes(source.read_bytes())
    write(output)
    return output
