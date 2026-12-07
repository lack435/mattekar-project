"""Import the project-authored Remastered moon discs and night sky."""

import hashlib
import json
import os
import shutil

import unreal

from import_assets_manifests import authored_manifest_path
from import_assets_materials import import_texture
from manifest_io import write_json_atomic

REMASTERED_MOON_SIDECAR = "celestial_discs.json"
REMASTERED_MOON_CONTENT_ROOT = "/Game/Mattekar/Rendition/Sky/Authored"
REMASTERED_MOON_DISCS = {
    "rezarel-remastered-disc": "0x01001F67",
    "albarel-remastered-disc": "0x01001F6A",
}


def import_remastered_moons(tools, src):
    """Promote the clean-room Remastered moon discs (issue #1478, ADR 0027).

    Verifies the promoted disc-set bundle and each provenance record against the payload
    hashes, imports the albedo (sRGB) and surface (linear masks) maps under
    /Game/Mattekar/Rendition/Sky/Authored at the fixed names AcLightingControllerMoons.cpp
    loads, and records the promotion in the celestial_discs.json sidecar the harness pins.
    """
    bundle_path = os.path.join(src, "remastered-moons.disc-set.json")
    try:
        with open(bundle_path, "r", encoding="ascii") as handle:
            bundle = json.load(handle)
    except (OSError, ValueError, TypeError) as exc:
        raise RuntimeError(f"remastered moons require a readable disc-set bundle ({exc})") from exc
    if (bundle.get("schema") != "mattekar.authored-celestial-disc-set.v1"
            or bundle.get("set_id") != "remastered-moons"
            or bundle.get("provenance") != "ProjectAuthored"):
        raise RuntimeError("remastered moons disc-set bundle identity is invalid")
    bundle_sha = hashlib.sha256(open(bundle_path, "rb").read()).hexdigest()
    discs = {entry.get("asset_id"): entry for entry in bundle.get("discs") or [] if isinstance(entry, dict)}
    if set(discs) != set(REMASTERED_MOON_DISCS):
        raise RuntimeError(f"remastered moons bundle must carry exactly {sorted(REMASTERED_MOON_DISCS)}")

    settings = {
        "albedo": (True, unreal.TextureCompressionSettings.TC_DEFAULT),
        "surface": (False, unreal.TextureCompressionSettings.TC_MASKS),
        "storm": (True, unreal.TextureCompressionSettings.TC_DEFAULT),   # optional live cloud sheet
    }
    required_roles = {"albedo", "surface"}
    promoted = {}
    for asset_id, gfx_did in sorted(REMASTERED_MOON_DISCS.items()):
        disc = discs[asset_id]
        if disc.get("gfx_did") != gfx_did:
            raise RuntimeError(f"remastered moons {asset_id} is bound to {disc.get('gfx_did')}, expected {gfx_did}")
        provenance_path = os.path.join(src, f"{asset_id}.provenance.json")
        try:
            with open(provenance_path, "r", encoding="ascii") as handle:
                provenance = json.load(handle)
        except (OSError, ValueError, TypeError) as exc:
            raise RuntimeError(f"remastered moons {asset_id} requires a readable provenance record ({exc})") from exc
        if (provenance.get("schema") != "mattekar.art-asset.v1"
                or provenance.get("asset_id") != asset_id
                or provenance.get("provenance") != "ProjectAuthored"
                or provenance.get("spdx_license") != "MIT"
                or (provenance.get("promotion") or {}).get("sha256") != bundle_sha
                or (provenance.get("export") or {}).get("sha256") != bundle_sha
                or provenance.get("authored_revision") != bundle.get("authored_revision")
                or (provenance.get("integration") or {}).get("role") != "EnvironmentCelestialDisc"):
            raise RuntimeError(f"remastered moons {asset_id} provenance does not match the promoted bundle")
        by_role = {entry.get("role"): entry for entry in disc.get("maps") or [] if isinstance(entry, dict)}
        # The provenance duplicates the bundle's map records and DID; a stale copy fails closed.
        texture_set = provenance.get("texture_set") or {}
        provenance_maps = {entry.get("role"): entry.get("sha256")
                           for entry in texture_set.get("maps") or [] if isinstance(entry, dict)}
        if (texture_set.get("gfx_did") != gfx_did
                or provenance_maps != {role: entry.get("sha256") for role, entry in by_role.items()}):
            raise RuntimeError(f"remastered moons {asset_id} provenance texture set does not match the bundle")
        if not required_roles <= set(by_role) or not set(by_role) <= set(settings):
            raise RuntimeError(f"remastered moons {asset_id} maps must be {sorted(required_roles)} plus optional storm")
        imported = {}
        if "storm" in by_role:
            storm = disc.get("storm") or {}
            eye = storm.get("eye")
            if (not isinstance(eye, list) or len(eye) != 2
                    or not isinstance(storm.get("sheet_radius"), (int, float))):
                raise RuntimeError(f"remastered moons {asset_id} storm sheet has no placement record")
            imported["storm_eye"] = [float(eye[0]), float(eye[1])]
            imported["storm_sheet_radius"] = float(storm["sheet_radius"])
        for role in sorted(by_role):
            srgb, compression = settings[role]
            record = by_role[role]
            filename = os.path.basename(str(record.get("relative_path") or ""))
            source_path = os.path.join(src, filename)
            if not filename or not os.path.isfile(source_path):
                raise RuntimeError(f"remastered moons {asset_id} {role} map is missing: {source_path}")
            actual_sha = hashlib.sha256(open(source_path, "rb").read()).hexdigest()
            if actual_sha != record.get("sha256"):
                raise RuntimeError(
                    f"remastered moons {asset_id} {role} hash mismatch: {actual_sha} != {record.get('sha256')}")
            expected_name = f"{asset_id}-{role}"
            if os.path.splitext(filename)[0] != expected_name:
                raise RuntimeError(f"remastered moons {asset_id} {role} must be named {expected_name}.png")
            imported[role] = import_texture(
                tools, source_path, REMASTERED_MOON_CONTENT_ROOT, srgb=srgb, compression=compression)
            if not imported[role]:
                raise RuntimeError(f"remastered moons failed to import {asset_id} {role}: {source_path}")
            imported[f"{role}_sha256"] = actual_sha
        promoted[asset_id] = {
            "gfx_did": gfx_did,
            "authored_revision": provenance.get("authored_revision"),
            "maps": imported,
        }

    sidecar = {
        "schema": "mattekar.celestial-discs.v1",
        "set_id": bundle["set_id"],
        "authored_revision": bundle.get("authored_revision"),
        "bundle_sha256": bundle_sha,
        "content_root": REMASTERED_MOON_CONTENT_ROOT,
        "discs": promoted,
    }
    write_json_atomic(authored_manifest_path(REMASTERED_MOON_SIDECAR), sidecar, indent=1)
    unreal.log(f"[import_assets] remastered moons -> {REMASTERED_MOON_CONTENT_ROOT} ({len(promoted)} discs)")


REMASTERED_SKY_SIDECAR = "celestial_sky.json"
REMASTERED_SKY_STARS_RUNTIME = "remastered_sky_stars.json"   # AcRemasteredSky.cpp StarCatalogueName
REMASTERED_SKY_CONTENT_ROOT = "/Game/Mattekar/Rendition/Sky/Authored"


def import_remastered_sky(tools, src):
    """Promote the authored Remastered night sky (issue #1832, ADR 0027).

    Verifies the promoted sky-set bundle and its provenance record against the payload hashes,
    imports the galactic dust band (sRGB, u repeat / v clamp) under
    /Game/Mattekar/Rendition/Sky/Authored at the fixed name AcRemasteredSky.cpp loads, publishes
    the star catalogue unchanged as the staged authored sidecar it reads at runtime, and records
    the promotion in the celestial_sky.json sidecar the harness pins.
    """
    bundle_path = os.path.join(src, "remastered-sky.sky-set.json")
    try:
        with open(bundle_path, "r", encoding="ascii") as handle:
            bundle = json.load(handle)
    except (OSError, ValueError, TypeError) as exc:
        raise RuntimeError(f"remastered sky requires a readable sky-set bundle ({exc})") from exc
    if (bundle.get("schema") != "mattekar.authored-celestial-sky-set.v1"
            or bundle.get("set_id") != "remastered-sky"
            or bundle.get("provenance") != "ProjectAuthored"
            or bundle.get("spdx_license") != "MIT"):
        raise RuntimeError("remastered sky bundle identity is invalid")
    bundle_sha = hashlib.sha256(open(bundle_path, "rb").read()).hexdigest()
    provenance_path = os.path.join(src, "remastered-sky.provenance.json")
    try:
        with open(provenance_path, "r", encoding="ascii") as handle:
            provenance = json.load(handle)
    except (OSError, ValueError, TypeError) as exc:
        raise RuntimeError(f"remastered sky requires a readable provenance record ({exc})") from exc
    payloads = {entry.get("role"): entry for entry in bundle.get("payloads") or [] if isinstance(entry, dict)}
    provenance_payloads = {entry.get("role"): entry.get("sha256")
                           for entry in provenance.get("payloads") or [] if isinstance(entry, dict)}
    if (provenance.get("schema") != "mattekar.art-asset.v1"
            or provenance.get("asset_id") != "remastered-sky"
            or provenance.get("provenance") != "ProjectAuthored"
            or provenance.get("spdx_license") != "MIT"
            or (provenance.get("promotion") or {}).get("sha256") != bundle_sha
            or (provenance.get("export") or {}).get("sha256") != bundle_sha
            or provenance.get("authored_revision") != bundle.get("authored_revision")
            or (provenance.get("integration") or {}).get("role") != "EnvironmentCelestialSky"
            or provenance_payloads != {role: entry.get("sha256") for role, entry in payloads.items()}):
        raise RuntimeError("remastered sky provenance does not match the promoted bundle")
    if set(payloads) != {"stars", "dust"}:
        raise RuntimeError("remastered sky bundle must carry exactly the stars and dust payloads")

    def payload_file(role, expected_name):
        record = payloads[role]
        filename = os.path.basename(str(record.get("relative_path") or ""))
        path = os.path.join(src, filename)
        if filename != expected_name or not os.path.isfile(path):
            raise RuntimeError(f"remastered sky {role} payload must be {expected_name}: {path}")
        actual = hashlib.sha256(open(path, "rb").read()).hexdigest()
        if actual != record.get("sha256"):
            raise RuntimeError(f"remastered sky {role} hash mismatch: {actual} != {record.get('sha256')}")
        return path, actual

    stars_path, stars_sha = payload_file("stars", "remastered-sky-stars.json")
    dust_path, dust_sha = payload_file("dust", "remastered-sky-dust.png")
    with open(stars_path, "r", encoding="ascii") as handle:
        catalogue = json.load(handle)
    if (catalogue.get("schema") != "mattekar.remastered-sky-stars.v1"
            or len(catalogue.get("stars") or []) != (bundle.get("stars") or {}).get("count")):
        raise RuntimeError("remastered sky star catalogue does not match its bundle record")

    # strict: a failed reimport must not hand back the previous asset under the new payload's hash.
    # Skip Interchange's reimport record: it embeds the machine's absolute source path ("Factory_C:/...")
    # in the .uasset, which the public-export guard rejects; the sidecar already binds the source hash.
    skip_import_data = "Interchange.Import.SkipTextureAssetImportData"
    previous_skip = unreal.SystemLibrary.get_console_variable_int_value(skip_import_data)
    unreal.SystemLibrary.execute_console_command(None, f"{skip_import_data} 1")
    try:
        dust = import_texture(tools, dust_path, REMASTERED_SKY_CONTENT_ROOT, srgb=True,
                              compression=unreal.TextureCompressionSettings.TC_BC7, save=False, strict=True)
    finally:
        # Restore whatever the caller had (a cold import passes it on via -dpcvars).
        unreal.SystemLibrary.execute_console_command(None, f"{skip_import_data} {previous_skip}")
    if not dust:
        raise RuntimeError(f"remastered sky failed to import the dust band: {dust_path}")
    texture = unreal.load_asset(dust)
    # The runtime samples the top mip by direction (no longitude seam); v must not wrap pole to pole.
    texture.set_editor_property("mip_gen_settings", unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS)
    texture.set_editor_property("address_y", unreal.TextureAddress.TA_CLAMP)
    unreal.EditorAssetLibrary.save_asset(dust)
    # The catalogue ships byte-identical beside the other staged authored sidecars.
    shutil.copyfile(stars_path, authored_manifest_path(REMASTERED_SKY_STARS_RUNTIME))

    sidecar = {
        "schema": "mattekar.celestial-sky.v1",
        "set_id": bundle["set_id"],
        "authored_revision": bundle.get("authored_revision"),
        "bundle_sha256": bundle_sha,
        "content_root": REMASTERED_SKY_CONTENT_ROOT,
        "dust": dust,
        "dust_sha256": dust_sha,
        "stars": REMASTERED_SKY_STARS_RUNTIME,
        "stars_sha256": stars_sha,
        "star_count": len(catalogue["stars"]),
    }
    write_json_atomic(authored_manifest_path(REMASTERED_SKY_SIDECAR), sidecar, indent=1)
    unreal.log(f"[import_assets] remastered sky -> {dust} + {REMASTERED_SKY_STARS_RUNTIME} "
               f"({sidecar['star_count']} stars)")
