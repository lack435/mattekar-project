"""Inspect the production zero-container Local set.

A cookless set is the zero-cook player-install shape: it carries all runtime loose
corpora and NO cooked pakchunk1 container trio. It asserts `containers == ()` and
that no retired fixed Local pak is staged. It
validates the installed *record shape*; the runtime verification is the per-family
`-Mattekar<Family>RouteProof -Mattekar<Family>RouteExpectLocalSet` arms run against it.
"""

from __future__ import annotations

import argparse
import stat
import sys
from dataclasses import dataclass
from pathlib import Path

from tools.rendition import activation_v1 as activation
from tools.rendition import dat_source_v1 as dat_source
from tools.rendition import install_record_v1 as install_record
from tools.rendition import production_pack_v1 as production
from tools.rendition import strict_json


class CooklessReleaseGateError(RuntimeError):
    """The installed set is not a valid cookless Local set."""


@dataclass(frozen=True)
class InstalledCookless:
    base_content_id: str
    content_id: str
    generation: int
    set_root: Path


def default_local_root(local_root: Path) -> Path:
    """Resolve the launch default, including installs with only a legacy pointer."""
    index = activation.resolve_local_root(local_root) / dat_source.LOCAL_SOURCES_NAME
    try:
        metadata = index.lstat()
    except FileNotFoundError:
        return local_root  # Older installs keep their active set directly under Local.
    attributes = getattr(metadata, "st_file_attributes", 0)
    reparse_flag = getattr(stat, "FILE_ATTRIBUTE_REPARSE_POINT", 0x400)
    if not stat.S_ISREG(metadata.st_mode) or attributes & reparse_flag:
        raise ValueError("Local DAT source index is not an ordinary file")
    with index.open("rb") as source:
        record = strict_json.loads(source.read(strict_json.MAX_RECORD_BYTES + 1))
    if not isinstance(record, dict) or not isinstance(record.get("default"), str):
        raise ValueError("Local DAT source index has no default slot key")
    key = dat_source.require_slot_key(record["default"])
    slots = record.get("slots")
    if not isinstance(slots, list) or not any(
            isinstance(slot, dict) and slot.get("key") == key for slot in slots):
        raise ValueError("Local DAT source index has no registered default slot")
    return local_root / key


def inspect_cookless_install(game_root: Path) -> InstalledCookless:
    game_root = game_root.resolve()
    content_root = game_root / "Mattekar" / "Content"
    paks = content_root / "Paks"
    try:
        base_content_id = production.validate_installed_base_release(content_root)
    except (OSError, ValueError, production.ProductionPackError) as exc:
        raise CooklessReleaseGateError(f"installed Base validation failed: {exc}") from exc
    # A cookless install must carry NO Local pakchunk1 trio anywhere in Content/Paks.
    staged_local = [name for name in production.LOCAL_CONTAINER_FILES if (paks / name).exists()]
    if staged_local:
        raise CooklessReleaseGateError(
            f"a cookless install must have no Local pak trio, found: {staged_local}")

    local_root = content_root / "Mattekar" / "Rendition" / "Local"
    if not local_root.is_dir():
        raise CooklessReleaseGateError(f"Local activation root is missing: {local_root}")
    try:
        local_root = default_local_root(local_root)
        pointer, record = activation.inspect_active(local_root)
    except (OSError, ValueError, activation.ActivationError) as exc:
        raise CooklessReleaseGateError(f"Local-set validation failed: {exc}") from exc
    if record.state != install_record.InstallState.COMPLETE:
        raise CooklessReleaseGateError("active install record is not Complete")

    expected_identity = {
        "accepted_contract_revision": production.CONTENT_CONTRACT_REVISION,
        "accepted_contract_min": production.CONTENT_CONTRACT_REVISION,
        "accepted_contract_max": production.CONTENT_CONTRACT_REVISION,
        "built_against_base_content_id": base_content_id,
        "local_pack_id": production.PACK_ID,
        "producer_id": production.PRODUCER_ID,
        "producer_version": production.PRODUCER_VERSION,
    }
    mismatched = {name: record.value.get(name)
                  for name, expected in expected_identity.items()
                  if record.value.get(name) != expected}
    if mismatched or record.capabilities:
        raise CooklessReleaseGateError(
            f"active Local identity differs from the expected contract: {mismatched}")

    if record.containers != ():
        raise CooklessReleaseGateError(
            f"a cookless set must have zero containers, found {len(record.containers)}")
    expected_loose = tuple(sorted(
        (f"AcAssets/{name}" for name in production.RUNTIME_LOOSE_FILES),
        key=lambda value: value.encode("ascii")))
    loose_names = tuple(entry.relative_name for entry in record.loose)
    if loose_names != expected_loose:
        raise CooklessReleaseGateError(
            "active Local loose-artifact table is not the complete runtime payload")
    return InstalledCookless(
        base_content_id=base_content_id,
        content_id=pointer.content_id,
        generation=pointer.commit_generation,
        set_root=local_root / pointer.value["set_relative_path"],
    )


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game-root", type=Path, required=True)
    args = parser.parse_args()
    try:
        installed = inspect_cookless_install(args.game_root)
    except CooklessReleaseGateError as exc:
        print(f"COOKLESS_RELEASE_GATE FAIL {exc}", file=sys.stderr)
        return 2
    print(f"COOKLESS_RELEASE_GATE PASS content={installed.content_id} "
          f"generation={installed.generation} containers=0")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
