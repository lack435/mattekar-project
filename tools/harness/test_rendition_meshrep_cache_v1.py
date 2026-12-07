"""Shipped meshrep cache index (issue #1182): binding, validation, mirroring, staging guard."""

import hashlib
import os
import re
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

from tools.rendition import activation_v1 as activation
from tools.rendition import artifact_v1 as artifact
from tools.rendition import base_manifest_v1 as base_manifest
from tools.rendition import catalog_v1 as catalog
from tools.rendition import cookless_install_v1
from tools.rendition import envelope_v1 as envelope
from tools.rendition import install_record_v1 as install
from tools.rendition import meshrep_cache_v1 as meshrep_cache
from tools.rendition import production_pack_v1 as production
from tools.rendition import cookless_content_pack_v1 as pack
from tools.harness.base_fixture import copy_checked_in_base
from tools.harness.optional_inputs import requires_authored_art


REPO = Path(__file__).resolve().parents[2]
MARKER = meshrep_cache.VersionMarker(4, 3)


def make_cache(directory: Path, count: int = 3, marker: meshrep_cache.VersionMarker = MARKER,
               salt: bytes = b""):
    directory.mkdir(parents=True, exist_ok=True)
    for index in range(count):
        (directory / f"{0xc0ffee00 + index:016x}.mkrep").write_bytes(
            b"MKRP" + salt + bytes([index]) * (16 + index))
    (directory / meshrep_cache.VERSION_MARKER_NAME).write_text(
        marker.to_text(), encoding="ascii", newline="\n")


def make_base(root: Path):
    """A source Base plus an installed Content root with a container trio."""
    source = copy_checked_in_base(root / "source-base")
    content_root = root / "Mattekar" / "Content"
    paks = content_root / "Paks"
    paks.mkdir(parents=True)
    for name in production.BASE_CONTAINER_FILES:
        (paks / name).write_bytes(name.encode("ascii"))
    return source, content_root, paks, content_root / "Mattekar" / "Rendition" / "Base"


def _slot(path: Path, name: str) -> artifact.ArtifactEntry:
    data = path.read_bytes()
    return artifact.ArtifactEntry(name, len(data), hashlib.sha256(data).digest())


def make_local_candidate(root: Path, generation: int, base_id: bytes):
    """A zero-container Local candidate with fixed content, built against base_id."""
    source = root / f"source-{generation}-{base_id[:2].hex()}"
    source.mkdir()
    catalog_bytes = catalog.build_catalog((), (), {}).data
    catalog_path = source / install.CATALOG_NAME
    catalog_path.write_bytes(catalog_bytes)
    loose_path = source / "AcAssets" / "terrain_world.bin"
    loose_path.parent.mkdir(parents=True)
    loose_path.write_bytes(b"terrain")
    loose = (_slot(loose_path, "AcAssets/terrain_world.bin"),)
    table = artifact.ArtifactTable(catalog.PackRole.LOCAL, (), loose)
    pack_envelope = envelope.PackEnvelope.create(
        pack_id="test-local", role=catalog.PackRole.LOCAL, producer_id="tests",
        producer_version="1.0.0", content_contract_min=9, content_contract_max=9,
        catalog_bytes=catalog_bytes, artifact_table_sha256=table.table_hash(),
        provenance=envelope.catalog_provenance(catalog_bytes))
    envelope_path = source / install.ENVELOPE_NAME
    envelope_path.write_bytes(pack_envelope.canonical_json())
    record = install.InstallRecord.create(
        state=install.InstallState.COMPLETE, accepted_contract_revision=9,
        accepted_contract_min=9, accepted_contract_max=9,
        built_against_base_content_id=base_id, required_capabilities=(),
        local_pack_id="test-local", local_content_id=pack_envelope.value["pack_content_id"],
        envelope=_slot(envelope_path, install.ENVELOPE_NAME),
        catalog_slot=_slot(catalog_path, install.CATALOG_NAME), containers=(), loose=loose,
        producer_id="tests", producer_version="1.0.0",
        corpus_id=hashlib.sha256(b"corpus").digest(), commit_generation=generation)
    sources = {install.ENVELOPE_NAME: envelope_path, install.CATALOG_NAME: catalog_path,
               "AcAssets/terrain_world.bin": loose_path}
    return record, sources


class MeshRepCacheIndexTests(unittest.TestCase):
    def test_version_marker_round_trips_and_rejects_noise(self):
        parsed = meshrep_cache.parse_version_marker(MARKER.to_text().encode("ascii"))
        self.assertEqual(parsed, MARKER)
        for bad in (b"builder=4\nfile=3\n", b"builder=4\nfile=03\ntier=props\n",
                    b"builder=4\nfile=3\ntier=props", b"builder=4\nbuilder=3\ntier=props\n",
                    b"file=3\nbuilder=x\ntier=props\n", b"builder=4\nfile=3\ntier=terrain\n"):
            with self.subTest(bad=bad):
                with self.assertRaises(meshrep_cache.MeshRepCacheError):
                    meshrep_cache.parse_version_marker(bad)

    def test_source_versions_match_the_runtime_marker_format(self):
        # The staging guard compares the commandlet's marker against these constants, and the
        # C++ side must write exactly the name and shape the Python side looks for.
        versions = meshrep_cache.source_versions(REPO)
        # Monotonic floors, not pins. The builder version is hashed into the local cache key,
        # and builder 3 cached poisoned terrain fields (MkRepresentationDiskCache.cpp): rolling
        # the constant back would make those persisted entries reachable again.
        self.assertGreaterEqual(versions.builder_version, 4)
        self.assertGreaterEqual(versions.file_version, 3)
        walker = (REPO / "ue/Plugins/AcBridge/Source/AcBridge/Private/AcMeshRepPrecompute.cpp"
                  ).read_text(encoding="ascii")
        written = set(re.findall(r'return TEXT\("([^"]+\.txt)"\);', walker))
        self.assertEqual(written, {meshrep_cache.VERSION_MARKER_NAME})

    def test_index_round_trips_and_binds_the_directory(self):
        with tempfile.TemporaryDirectory() as temporary:
            cache = Path(temporary) / meshrep_cache.DIRECTORY_NAME
            make_cache(cache)
            index = meshrep_cache.build_index(cache)
            self.assertEqual(index.builder_version, 4)
            self.assertEqual(len(index.entries), 4)  # three files + the marker
            parsed = meshrep_cache.parse(index.canonical_json())
            self.assertEqual(parsed.entries, index.entries)
            meshrep_cache.validate_directory(cache, parsed)
            # Tampering a payload byte (same length) fails validation.
            victim = cache / index.entries[0].relative_name
            data = bytearray(victim.read_bytes())
            data[-1] ^= 0xFF
            victim.write_bytes(bytes(data))
            with self.assertRaisesRegex(meshrep_cache.MeshRepCacheError, "digest mismatch"):
                meshrep_cache.validate_directory(cache, parsed)
            # An unlisted cache file is rejected too, not silently served.
            victim.write_bytes(bytes(data[:-1]) + bytes([data[-1] ^ 0xFF]))
            (cache / f"{0xabcdef:016x}.mkrep").write_bytes(b"extra")
            with self.assertRaisesRegex(meshrep_cache.MeshRepCacheError, "unlisted"):
                meshrep_cache.validate_directory(cache, parsed)

    def test_foreign_entries_and_missing_marker_are_refused(self):
        with tempfile.TemporaryDirectory() as temporary:
            cache = Path(temporary) / meshrep_cache.DIRECTORY_NAME
            make_cache(cache)
            (cache / "notes.txt").write_text("x", encoding="ascii")
            with self.assertRaisesRegex(meshrep_cache.MeshRepCacheError, "foreign"):
                meshrep_cache.build_index(cache)
            (cache / "notes.txt").unlink()
            (cache / meshrep_cache.VERSION_MARKER_NAME).unlink()
            with self.assertRaisesRegex(meshrep_cache.MeshRepCacheError, "re-run"):
                meshrep_cache.build_index(cache)

    def test_mirror_copies_keeps_removes_and_clears(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            source = root / "src" / meshrep_cache.DIRECTORY_NAME
            destination = root / "dst" / meshrep_cache.DIRECTORY_NAME
            make_cache(source, count=3)
            result = meshrep_cache.mirror(source, destination)
            self.assertEqual((result.copied, result.kept, result.removed), (4, 0, 0))
            result = meshrep_cache.mirror(source, destination)
            self.assertEqual((result.copied, result.kept, result.removed), (0, 4, 0))
            # A stale file from an earlier tier is removed; a changed file is recopied.
            stale = destination / f"{0xdead:016x}.mkrep"
            stale.write_bytes(b"stale")
            changed = source / f"{0xc0ffee00:016x}.mkrep"
            changed.write_bytes(b"MKRP-new-bytes")
            result = meshrep_cache.mirror(source, destination)
            self.assertEqual((result.copied, result.kept, result.removed), (1, 3, 1))
            self.assertFalse(stale.exists())
            self.assertEqual((destination / changed.name).read_bytes(), b"MKRP-new-bytes")
            # A temporary an interrupted copy left behind is swept, not treated as foreign.
            leftover = destination / f".{0xc0ffee00:016x}.mkrep.{'0' * 32}.tmp"
            leftover.write_bytes(b"partial")
            result = meshrep_cache.mirror(source, destination)
            self.assertEqual((result.copied, result.kept, result.removed), (0, 4, 0))
            self.assertFalse(leftover.exists())
            # Same size and timestamp but different bytes is still a change: content decides.
            drifted = destination / f"{0xc0ffee01:016x}.mkrep"
            source_stat = (source / drifted.name).stat()
            drifted.write_bytes(bytes(len(drifted.read_bytes())))
            os.utime(drifted, ns=(source_stat.st_atime_ns, source_stat.st_mtime_ns))
            result = meshrep_cache.mirror(source, destination)
            self.assertEqual((result.copied, result.kept, result.removed), (1, 3, 0))
            self.assertEqual(drifted.read_bytes(), (source / drifted.name).read_bytes())
            # No source tier: the destination is cleared entirely, leftovers and all.
            leftover.write_bytes(b"partial")
            result = meshrep_cache.mirror(root / "absent", destination)
            self.assertEqual(result.removed, 4)
            self.assertFalse(destination.exists())

    def test_stage_refuses_a_tier_from_another_builder_version(self):
        with tempfile.TemporaryDirectory() as temporary:
            repo = Path(temporary) / "repo"
            source_file = repo / meshrep_cache._DISK_CACHE_SOURCE
            source_file.parent.mkdir(parents=True)
            source_file.write_text(
                "constexpr uint32 GMeshRepBuilderVersion = 5;\n"
                "constexpr uint32 GMeshRepFileVersion = 3;\n", encoding="ascii")
            make_cache(meshrep_cache.project_cache_directory(repo), marker=MARKER)
            content_root = Path(temporary) / "stage" / "Mattekar" / "Content"
            with self.assertRaisesRegex(meshrep_cache.MeshRepCacheError, "Re-run"):
                meshrep_cache.stage(repo, content_root)
            self.assertFalse(meshrep_cache.staging_directory(content_root).exists())
            make_cache(meshrep_cache.project_cache_directory(repo),
                       marker=meshrep_cache.VersionMarker(5, 3))
            result = meshrep_cache.stage(repo, content_root)
            self.assertEqual(result.copied, 4)
            # The stage fills the staging sibling; publish_base_identity swaps it live.
            self.assertEqual(len(os.listdir(meshrep_cache.staging_directory(content_root))), 4)
            self.assertFalse(meshrep_cache.installed_cache_directory(content_root).exists())

    @requires_authored_art
    def test_base_identity_binds_the_cache_and_release_validation_checks_it(self):
        with tempfile.TemporaryDirectory() as temporary:
            source, content_root, paks, base_root = make_base(Path(temporary))

            # Without a cache directory the Base has no index row and validates as before.
            plain_id = production.publish_base_identity(
                source_root=source, installed_paks=paks, destination_root=base_root)
            self.assertEqual(production.validate_installed_base_release(content_root), plain_id)
            self.assertFalse((base_root / meshrep_cache.SIDECAR_NAME).exists())

            cache = meshrep_cache.installed_cache_directory(content_root)
            make_cache(cache)
            # An unbound directory (published before the cache arrived) fails the gate.
            with self.assertRaisesRegex(production.ProductionPackError, "not bound"):
                production.validate_installed_base_release(content_root)

            bound_id = production.publish_base_identity(
                source_root=source, installed_paks=paks, destination_root=base_root)
            self.assertNotEqual(bound_id, plain_id)
            manifest = base_manifest.parse((base_root / base_manifest.MANIFEST_NAME).read_bytes())
            self.assertIn(meshrep_cache.SIDECAR_NAME,
                          [row.relative_name for row in manifest.loose])
            self.assertEqual(production.validate_installed_base_release(content_root), bound_id)
            self.assertEqual(production.validated_base_content_id(base_root), bound_id)

            # A changed cache changes the identity; a tampered installed file fails the gate.
            (cache / f"{0xc0ffee00:016x}.mkrep").write_bytes(b"MKRP-other")
            with self.assertRaisesRegex(production.ProductionPackError, "meshrep cache"):
                production.validate_installed_base_release(content_root)
            rebound_id = production.publish_base_identity(
                source_root=source, installed_paks=paks, destination_root=base_root)
            self.assertNotEqual(rebound_id, bound_id)
            self.assertEqual(production.validate_installed_base_release(content_root), rebound_id)

            # A foreign file in the cache directory refuses to bind at all.
            (cache / "README.txt").write_text("no", encoding="ascii")
            with self.assertRaisesRegex(production.ProductionPackError, "cannot be bound"):
                production.publish_base_identity(
                    source_root=source, installed_paks=paks, destination_root=base_root)

    @requires_authored_art
    def test_staged_cache_is_swapped_in_with_the_sidecars_and_rolled_back_together(self):
        with tempfile.TemporaryDirectory() as temporary:
            source, content_root, paks, base_root = make_base(Path(temporary))
            live = meshrep_cache.installed_cache_directory(content_root)
            staging = meshrep_cache.staging_directory(content_root)
            previous = base_root.parent / meshrep_cache.PREVIOUS_DIRECTORY_NAME
            make_cache(live, count=2, salt=b"old")
            old_id = production.publish_base_identity(
                source_root=source, installed_paks=paks, destination_root=base_root)

            # A staged tier replaces the live one in the same publish; the staging path is gone.
            make_cache(staging, count=3, salt=b"new")
            new_id = production.publish_base_identity(
                source_root=source, installed_paks=paks, destination_root=base_root,
                meshrep_cache_source=staging)
            self.assertNotEqual(new_id, old_id)
            self.assertFalse(staging.exists())
            self.assertFalse(previous.exists())
            self.assertEqual(len(os.listdir(live)), 4)
            self.assertEqual(production.validate_installed_base_release(content_root), new_id)

            # A failure after the swap puts the previous tier and the staged one back exactly.
            make_cache(staging, count=1, salt=b"third")
            original_replace = activation._replace_write_through

            def fail_on_base_commit(source_path, destination_path):
                # Fail the commit of the staged sidecars only; the rollback's own restore of the
                # retained unit into the same destination must still run.
                if Path(destination_path) == base_root and ".staging" in Path(source_path).name:
                    raise OSError("injected publish interruption")
                original_replace(source_path, destination_path)

            with mock.patch.object(activation, "_replace_write_through", fail_on_base_commit):
                with self.assertRaisesRegex(OSError, "injected"):
                    production.publish_base_identity(
                        source_root=source, installed_paks=paks, destination_root=base_root,
                        meshrep_cache_source=staging)
            self.assertEqual(len(os.listdir(live)), 4)
            self.assertEqual(len(os.listdir(staging)), 2)
            self.assertFalse(previous.exists())
            self.assertEqual(production.validate_installed_base_release(content_root), new_id)

            # An absent staged source removes the live tier and unbinds it.
            none_id = production.publish_base_identity(
                source_root=source, installed_paks=paks, destination_root=base_root,
                meshrep_cache_source=Path(temporary) / "no-such-staging")
            self.assertFalse(live.exists())
            self.assertFalse((base_root / meshrep_cache.SIDECAR_NAME).exists())
            self.assertEqual(production.validate_installed_base_release(content_root), none_id)

            # A crash between the two swap renames leaves only `previous`; the next publish
            # restores it before doing anything else.
            make_cache(live, count=2, salt=b"crash")
            crashed_id = production.publish_base_identity(
                source_root=source, installed_paks=paks, destination_root=base_root)
            os.rename(live, previous)
            self.assertEqual(production.publish_base_identity(
                source_root=source, installed_paks=paks, destination_root=base_root), crashed_id)
            self.assertEqual(production.validate_installed_base_release(content_root), crashed_id)

            # A crash after both renames but before the sidecars committed leaves `previous`
            # (bound by the installed sidecars) beside a live staged tier: the bound one wins.
            os.rename(live, previous)
            make_cache(live, count=3, salt=b"never-committed")
            self.assertEqual(production.publish_base_identity(
                source_root=source, installed_paks=paks, destination_root=base_root), crashed_id)
            self.assertEqual(len(os.listdir(live)), 3)
            self.assertFalse(previous.exists())
            self.assertEqual(production.validate_installed_base_release(content_root), crashed_id)

            # A crash after the sidecars committed but before the retained copy was discarded
            # leaves `previous` (stale) beside the bound live tier: the live one is kept.
            make_cache(previous, count=1, salt=b"stale")
            self.assertEqual(production.publish_base_identity(
                source_root=source, installed_paks=paks, destination_root=base_root), crashed_id)
            self.assertFalse(previous.exists())
            self.assertEqual(production.validate_installed_base_release(content_root), crashed_id)

            # A crash after the sidecar unit was moved aside (no current Base, retained
            # .Base.previous) with both cache directories present: the retained unit is the
            # authority, so its bound tier (previous) is restored before anything else.
            os.rename(live, previous)
            make_cache(live, count=3, salt=b"never-committed-2")
            os.rename(base_root, base_root.with_name(".Base.previous"))
            self.assertEqual(production.publish_base_identity(
                source_root=source, installed_paks=paks, destination_root=base_root), crashed_id)
            self.assertEqual(len(os.listdir(live)), 3)
            self.assertFalse(previous.exists())
            self.assertEqual(production.validate_installed_base_release(content_root), crashed_id)

            # Neither directory matching the sidecars is tampering, not a crash: refused.
            make_cache(previous, count=1, salt=b"junk")
            (live / f"{0xc0ffee00:016x}.mkrep").write_bytes(b"tampered")
            with self.assertRaisesRegex(production.ProductionPackError, "installer repair"):
                production.publish_base_identity(
                    source_root=source, installed_paks=paks, destination_root=base_root)
            (live / f"{0xc0ffee00:016x}.mkrep").write_bytes(b"MKRP" + b"crash" + bytes([0]) * 16)

            # A tampered index (bytes no longer matching the manifest row) never steers
            # recovery either.
            index_path = base_root / meshrep_cache.SIDECAR_NAME
            tampered = index_path.read_bytes().replace(b'"MeshRepCache"', b'"MeshRepCachX"', 1)
            self.assertNotEqual(tampered, index_path.read_bytes())
            index_path.write_bytes(tampered)
            with self.assertRaisesRegex(production.ProductionPackError, "manifest row"):
                production.publish_base_identity(
                    source_root=source, installed_paks=paks, destination_root=base_root)

    @requires_authored_art
    def test_cleanup_failure_after_commit_does_not_roll_back(self):
        with tempfile.TemporaryDirectory() as temporary:
            source, content_root, paks, base_root = make_base(Path(temporary))
            live = meshrep_cache.installed_cache_directory(content_root)
            staging = meshrep_cache.staging_directory(content_root)
            previous = base_root.parent / meshrep_cache.PREVIOUS_DIRECTORY_NAME
            make_cache(live, count=2, salt=b"old")
            production.publish_base_identity(
                source_root=source, installed_paks=paks, destination_root=base_root)
            make_cache(staging, count=3, salt=b"new")
            original_rmtree = production.shutil.rmtree

            def fail_on_retained_cache(path, *args, **kwargs):
                if Path(path) == previous:
                    raise OSError("injected cleanup failure")
                original_rmtree(path, *args, **kwargs)

            with mock.patch.object(production.shutil, "rmtree", fail_on_retained_cache):
                with self.assertRaisesRegex(OSError, "injected cleanup"):
                    production.publish_base_identity(
                        source_root=source, installed_paks=paks, destination_root=base_root,
                        meshrep_cache_source=staging)
            # The new unit stayed committed: new sidecars bind the new live tier, and the
            # retained copy is the only residue -- discarded by the next publish's recovery.
            self.assertEqual(len(os.listdir(live)), 4)
            self.assertTrue(previous.exists())
            committed_id = production.validate_installed_base_release(content_root)
            self.assertEqual(production.publish_base_identity(
                source_root=source, installed_paks=paks, destination_root=base_root), committed_id)
            self.assertFalse(previous.exists())

    @requires_authored_art
    def test_base_release_transaction_refuses_a_cache_it_cannot_carry(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            source = copy_checked_in_base(root / "source-base")
            game = root / "game"
            game_paks = game / "Mattekar" / "Content" / "Paks"
            game_paks.mkdir(parents=True)
            content = root / "install" / "Mattekar" / "Content"
            (content / "Paks").mkdir(parents=True)
            for name in production.BASE_CONTAINER_FILES:
                (game_paks / name).write_bytes(name.encode("ascii"))
            make_cache(meshrep_cache.installed_cache_directory(game / "Mattekar" / "Content"))
            with self.assertRaisesRegex(production.ProductionPackError, "does not transact"):
                production.publish_base_release(
                    source_root=source, game_root=game, content_root=content)
            self.assertFalse((content / "Mattekar" / "Rendition" / "Base").exists())

    def test_activation_retires_a_same_content_set_built_against_another_base(self):
        # Re-binding the shipped cache moves the Base id while the corpora do not. The Local
        # content id does not cover the Base, so without the rebind hint the existing set is
        # reused; with it, the set is retired under the lock and the candidate published.
        base_b = ("b" * 32).encode().hex()
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            local = root / "Local"
            first, first_sources = make_local_candidate(root, 1, b"a" * 32)
            self.assertTrue(activation.activate(local, first, first_sources).changed)
            second, second_sources = make_local_candidate(root, 2, b"b" * 32)
            self.assertEqual(second.value["local_content_id"], first.value["local_content_id"])
            reused = activation.activate(local, second, second_sources)
            self.assertFalse(reused.changed)
            self.assertEqual(reused.active.commit_generation, 1)
            rebound = activation.activate(
                local, second, second_sources, rebind_base_content_id=base_b)
            self.assertTrue(rebound.changed)
            self.assertEqual(rebound.active.commit_generation, 2)
            _pointer, record = activation.inspect_active(local)
            self.assertEqual(record.value["built_against_base_content_id"], base_b)
            self.assertFalse((local / activation.BACKUP_NAME).exists())
            # Same Base again: the existing set is reused, nothing retired.
            third, third_sources = make_local_candidate(root, 3, b"b" * 32)
            self.assertFalse(activation.activate(
                local, third, third_sources, rebind_base_content_id=base_b).changed)
            # A retirement interrupted after the pointers were removed leaves an orphan set of
            # the same content id; the next activation replaces it instead of wedging on it.
            (local / activation.ACTIVE_NAME).unlink()
            for name in os.listdir(local):
                if name.endswith(".json"):
                    (local / name).unlink()
            fourth, fourth_sources = make_local_candidate(root, 4, b"c" * 32)
            replaced = activation.activate(
                local, fourth, fourth_sources, rebind_base_content_id=("c" * 32).encode().hex())
            self.assertTrue(replaced.changed)
            _pointer, record = activation.inspect_active(local)
            self.assertEqual(record.value["built_against_base_content_id"], ("c" * 32).encode().hex())

    def test_installer_passes_the_base_id_as_the_rebind_hint(self):
        with tempfile.TemporaryDirectory() as temporary:
            repo = Path(temporary).resolve()
            content_root = repo / "ue" / "Content"
            catalog_path = repo / "catalog.bin"
            catalog_path.write_bytes(b"catalog")
            active = SimpleNamespace(commit_generation=7, content_id="same")
            candidate = SimpleNamespace(install=object(), sources={})
            with mock.patch.object(cookless_install_v1, "build_combined_catalog",
                                   return_value=catalog_path), \
                    mock.patch.object(production, "require_runtime_loose_files"), \
                    mock.patch.object(cookless_install_v1.activation, "recover",
                                      return_value=SimpleNamespace(
                                          outcome=activation.RecoveryOutcome.ACTIVE_VALID,
                                          active=active, diagnostic="")), \
                    mock.patch.object(production, "assemble_local_candidate",
                                      return_value=candidate), \
                    mock.patch.object(production, "validated_base_content_id",
                                      return_value="22" * 32) as installed, \
                    mock.patch.object(cookless_install_v1.activation, "activate",
                                      return_value=SimpleNamespace(active=active)) as activate:
                cookless_install_v1._prepare_local_set(repo, content_root, "22" * 32)
                # A Base that moved between publication and activation is refused, not paired.
                installed.return_value = "33" * 32
                with self.assertRaisesRegex(production.ProductionPackError, "changed while"):
                    cookless_install_v1._prepare_local_set(repo, content_root, "22" * 32)
            self.assertEqual(activate.call_args.kwargs["rebind_base_content_id"], "22" * 32)
            self.assertEqual(activate.call_count, 1)

    def test_player_install_stages_the_shipped_cache_for_the_publish_swap(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            game = root / "game"
            install_root = root / "install"
            (game / "Mattekar" / "Content" / "Paks").mkdir(parents=True)
            (game / "Mattekar.exe").write_bytes(b"launcher")
            for name in production.BASE_CONTAINER_FILES:
                (game / "Mattekar" / "Content" / "Paks" / name).write_bytes(name.encode())
            source_cache = meshrep_cache.installed_cache_directory(game / "Mattekar" / "Content")
            make_cache(source_cache, count=2)
            content_root = install_root / "Mattekar" / "Content"
            live = meshrep_cache.installed_cache_directory(content_root)
            staging = meshrep_cache.staging_directory(content_root)
            stale = live / f"{0xdead:016x}.mkrep"
            stale.parent.mkdir(parents=True)
            stale.write_bytes(b"stale")

            result = pack.install_base_game(game, install_root)
            self.assertEqual(result.copied, 1 + 3 + 3)  # launcher, trio, two files + marker
            self.assertEqual(result.kept, 0)
            # The live tier is untouched until publish swaps the staged one in.
            self.assertTrue(stale.exists())
            self.assertEqual(sorted(os.listdir(staging)), sorted(os.listdir(source_cache)))
            result = pack.install_base_game(game, install_root)
            self.assertEqual((result.copied, result.kept, result.current_tiers), (0, 7, ()))

    def test_player_rerun_leaves_a_tier_that_already_matches_the_bundle(self):
        # Issue #1670: re-staging an unchanged 40k-file tier cost minutes on a system drive.
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            game = root / "game"
            install_root = root / "install"
            (game / "Mattekar" / "Content" / "Paks").mkdir(parents=True)
            (game / "Mattekar.exe").write_bytes(b"launcher")
            source_cache = meshrep_cache.installed_cache_directory(game / "Mattekar" / "Content")
            make_cache(source_cache, count=2)
            shipped_base = game / "Mattekar" / "Content" / "Mattekar" / "Rendition" / "Base"
            shipped_base.mkdir(parents=True)
            (shipped_base / meshrep_cache.SIDECAR_NAME).write_bytes(
                meshrep_cache.build_index(source_cache).canonical_json())
            content_root = install_root / "Mattekar" / "Content"
            live = meshrep_cache.installed_cache_directory(content_root)
            staging = meshrep_cache.staging_directory(content_root)
            make_cache(live, count=2)
            make_cache(staging, count=1)  # residue an interrupted run left

            result = pack.install_base_game(game, install_root)
            self.assertEqual(result.current_tiers, (meshrep_cache,))
            self.assertFalse(staging.exists())

            # A same-size edit is not the shipped tier: it is staged again for the publish swap.
            changed = live / f"{0xc0ffee00:016x}.mkrep"
            changed.write_bytes(changed.read_bytes()[:-1] + b"\xff")
            result = pack.install_base_game(game, install_root)
            self.assertEqual(result.current_tiers, ())
            self.assertEqual(sorted(os.listdir(staging)), sorted(os.listdir(source_cache)))

    def test_bundle_refuses_a_cache_from_another_builder(self):
        from tools import make_product_bundle
        with tempfile.TemporaryDirectory() as temporary:
            repo = Path(temporary) / "repo"
            source_file = repo / meshrep_cache._DISK_CACHE_SOURCE
            source_file.parent.mkdir(parents=True)
            source_file.write_text(
                "constexpr uint32 GMeshRepBuilderVersion = 5;\n"
                "constexpr uint32 GMeshRepFileVersion = 3;\n", encoding="ascii")
            out = Path(temporary) / "bundle"
            cache = meshrep_cache.installed_cache_directory(out / "game" / "Mattekar" / "Content")
            # No cache: nothing to check. Current marker: accepted. Stale marker: refused.
            make_product_bundle._require_current_meshrep_cache(str(repo), str(out))
            make_cache(cache, marker=meshrep_cache.VersionMarker(5, 3))
            make_product_bundle._require_current_meshrep_cache(str(repo), str(out))
            make_cache(cache, marker=MARKER)
            with mock.patch.object(make_product_bundle.p, "die",
                                   side_effect=SystemExit("died")) as die:
                with self.assertRaises(SystemExit):
                    make_product_bundle._require_current_meshrep_cache(str(repo), str(out))
            self.assertIn("builder v4", die.call_args.args[0])

    def test_bundle_ships_the_index_module_and_skips_swap_residue(self):
        from tools import make_product_bundle
        self.assertIn(os.path.join("rendition", "meshrep_cache_v1.py"),
                      make_product_bundle.BUNDLED_TOOL_PACKAGE_FILES)
        # The installer excludes the cache from the plain copy so mirror() owns it.
        self.assertTrue(any(re.fullmatch(r"mattekar/content/mattekar/rendition/meshrepcache/", p)
                            for p in pack._INSTALL_COPY_EXCLUDED_PREFIXES))
        self.assertTrue(meshrep_cache.STAGING_DIRECTORY_NAME.startswith(".MeshRepCache"))
        self.assertTrue(meshrep_cache.PREVIOUS_DIRECTORY_NAME.startswith(".MeshRepCache"))


if __name__ == "__main__":
    unittest.main()
