import contextlib
import hashlib
import io
import json
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from tools.map import local_world_maps as maps, map_pack
from tools.map.make_synthetic_fixture import write_sources
from tools.rendition import active_record_v1, activation_v1, artifact_v1, dat_source_v1, install_record_v1


class LocalWorldMapsTests(unittest.TestCase):
    def setUp(self):
        self.root = activation_v1._extended(Path(tempfile.mkdtemp()))
        self.addCleanup(shutil.rmtree, self.root)
        self.game = self.root / "game"
        self.cache = self.root / "cache"
        self.local = self.game / "Mattekar" / "Content" / "Mattekar" / "Rendition" / "Local"
        self.map_source = self.root / "map-source"
        write_sources(self.map_source)
        self.addCleanup(setattr, maps.cookless, "DAT_OVERLAY", maps.cookless.DAT_OVERLAY)

    def prepare_slot(self, key: str) -> tuple[Path, bytes]:
        slot = self.local / key
        dat = self.root / ("dat-" + key[-1])
        dat.mkdir()
        for name in maps.cookless.REQUIRED_DATS:
            (dat / name).write_bytes(name.encode("ascii"))
        source = {"key": key, "dat": str(dat), "overlay": None,
                  "dat_files": dat_source_v1.file_stamps(dat.iterdir()), "overlay_files": {}}
        content_id = hashlib.sha256(key.encode("ascii")).hexdigest()
        installed = slot / "Sets" / content_id
        loose = installed / "AcAssets"
        loose.mkdir(parents=True)
        for name in maps.EXPORTED:
            shutil.copyfile(self.map_source / name, loose / name)
        marker = hashlib.sha256(b"fixture").digest()
        record = install_record_v1.InstallRecord.create(
            state=install_record_v1.InstallState.COMPLETE, accepted_contract_revision=7,
            accepted_contract_min=7, accepted_contract_max=7,
            built_against_base_content_id=marker, required_capabilities=(),
            local_pack_id="fixture", local_content_id=content_id,
            envelope=artifact_v1.ArtifactEntry(install_record_v1.ENVELOPE_NAME, 7, marker),
            catalog_slot=artifact_v1.ArtifactEntry(install_record_v1.CATALOG_NAME, 7, marker),
            containers=(), loose=tuple(
                artifact_v1.ArtifactEntry(f"AcAssets/{name}", (loose / name).stat().st_size,
                                          hashlib.sha256((loose / name).read_bytes()).digest())
                for name in maps.EXPORTED),
            producer_id="fixture", producer_version="1.0.0", corpus_id=marker, commit_generation=1)
        record.publish(installed / install_record_v1.RECORD_NAME)
        pointer = active_record_v1.ActivePackRecord.create(
            commit_generation=1, pack_id="fixture", content_id=content_id,
            install_record_sha256=hashlib.sha256(record.canonical_json()).digest())
        pointer.publish(slot / "active.json")
        dat_source_v1.register_slot(self.local, source, make_default=False)
        return slot / "world-map", pointer.canonical_json()

    def export_footprints(self, _source, directory):
        shutil.copyfile(self.map_source / maps.FOOTPRINTS, directory / maps.FOOTPRINTS)

    def run_maps(self):
        output = io.StringIO()
        with (mock.patch.object(maps.cookless, "_datpipe_binary_fingerprint", return_value="fixture"),
              contextlib.redirect_stdout(output)):
            maps.prepare_local_maps(self.game, self.cache)
        return output.getvalue()

    def test_maps_bind_to_each_slot_and_reuse_equal_inputs(self):
        first, active = self.prepare_slot("10086-10009-10002-" + "1" * 64)
        with mock.patch.object(maps, "_footprints", side_effect=self.export_footprints) as export:
            self.assertIn("built", self.run_maps())
            original_pointer = (first / "active.json").read_bytes()
            self.assertIn("already current", self.run_maps())
            self.assertEqual(export.call_count, 1)
            second, _ = self.prepare_slot("10086-10009-10002-" + "2" * 64)
            self.assertIn("reused cached pack", self.run_maps())
            self.assertEqual(export.call_count, 2)
        self.assertEqual((first.parent / "active.json").read_bytes(), active)
        self.assertEqual((first / "active.json").read_bytes(), original_pointer)
        first_pointer = json.loads(original_pointer)
        second_pointer = json.loads((second / "active.json").read_bytes())
        self.assertNotEqual(first_pointer["local_content_id"], second_pointer["local_content_id"])
        self.assertEqual(first_pointer["pack_sha256"], second_pointer["pack_sha256"])
        generation = first / first_pointer["generation"]
        self.assertEqual(map_pack.validate_pack(generation / maps.PACK, generation / maps.IDENTITY)["sha256"],
                         first_pointer["pack_sha256"])

    def test_failed_map_leaves_committed_local_and_previous_map_intact(self):
        directory, active = self.prepare_slot("10086-10009-10002-" + "1" * 64)
        with mock.patch.object(maps, "_footprints", side_effect=self.export_footprints):
            self.assertIn("built", self.run_maps())
        previous = (directory / "active.json").read_bytes()
        with (mock.patch.object(map_pack, "GENERATOR_VERSION", map_pack.GENERATOR_VERSION + 1),
              mock.patch.object(maps, "_footprints", side_effect=OSError("disk full"))):
            self.assertIn("warning: disk full", self.run_maps())
        self.assertEqual((directory / "active.json").read_bytes(), previous)
        self.assertEqual((directory.parent / "active.json").read_bytes(), active)

    @unittest.skipUnless(os.name == "nt", "Windows ACLs")
    def test_a_map_cache_this_account_cannot_write_still_gives_a_map(self):
        # #9056: an administrator run left cache/local-world-maps unwritable to this account.
        directory, _ = self.prepare_slot("10086-10009-10002-" + "1" * 64)
        cache = self.cache / "local-world-maps"
        cache.mkdir(parents=True)
        account = f"{os.environ['USERDOMAIN']}\\{os.environ['USERNAME']}"
        subprocess.run(["icacls", str(cache), "/deny", f"{account}:(OI)(CI)(WD,AD)"], check=True,
                       capture_output=True)
        self.addCleanup(subprocess.run, ["icacls", str(self.cache), "/reset", "/T"], capture_output=True)
        with mock.patch.object(maps, "_footprints", side_effect=self.export_footprints):
            output = self.run_maps()
        self.assertIn("cannot be used", output)
        self.assertIn("built", output)
        self.assertTrue((directory / "active.json").is_file())

    def test_a_map_cache_that_cannot_be_replaced_builds_uncached(self):
        directory, _ = self.prepare_slot("10086-10009-10002-" + "1" * 64)
        denied = PermissionError(13, "Access is denied")
        with (mock.patch.object(maps, "_footprints", side_effect=self.export_footprints),
              mock.patch.object(dat_source_v1, "require_writable_directory", side_effect=denied),
              mock.patch.object(dat_source_v1, "set_aside", return_value=False)):
            self.assertIn("built", self.run_maps())
        self.assertTrue((directory / "active.json").is_file())

    @unittest.skipUnless(os.name == "nt", "Windows ACLs")
    def test_a_denied_cached_pair_file_builds_uncached(self):
        # map_pack._publish_pair wraps publication OSErrors in MapPackError; a held or
        # access-denied cached file in a writable cache directory must still fall back.
        directory, _ = self.prepare_slot("10086-10009-10002-" + "1" * 64)
        with mock.patch.object(maps, "_footprints", side_effect=self.export_footprints):
            self.assertIn("built", self.run_maps())
        shutil.rmtree(directory)
        cache_root = self.cache / "local-world-maps"
        pairs = [path for path in cache_root.iterdir() if path.is_dir() and (path / maps.PACK).is_file()]
        self.assertEqual(len(pairs), 1)
        cached_pack = pairs[0] / maps.PACK
        (pairs[0] / maps.IDENTITY).write_text("{corrupt", encoding="ascii")
        account = f"{os.environ['USERDOMAIN']}\\{os.environ['USERNAME']}"
        subprocess.run(["icacls", str(cached_pack), "/deny", f"{account}:(W,D)"], check=True,
                       capture_output=True)
        self.addCleanup(subprocess.run, ["icacls", str(self.cache), "/reset", "/T"], capture_output=True)
        with mock.patch.object(maps, "_footprints", side_effect=self.export_footprints):
            output = self.run_maps()
        self.assertIn("cannot be written", output)
        self.assertIn("built", output)
        self.assertTrue((directory / "active.json").is_file())

    def test_non_filesystem_map_pack_error_does_not_retry_uncached(self):
        directory, _ = self.prepare_slot("10086-10009-10002-" + "1" * 64)
        with (mock.patch.object(maps, "_footprints", side_effect=self.export_footprints),
              mock.patch.object(map_pack, "build_pack",
                                side_effect=map_pack.MapPackError("invalid source")) as build):
            output = self.run_maps()
        self.assertEqual(build.call_count, 1)
        self.assertIn("warning: invalid source", output)
        self.assertFalse((directory / "active.json").exists())

    def test_matching_signed_map_skips_local_generation(self):
        iterations = "10086-10009-10002"
        directory, _ = self.prepare_slot(iterations + "-" + "1" * 64)
        signed = self.game / "world-maps" / iterations
        staged = signed / "staged"
        pack = staged / maps.PACK
        identity = staged / maps.IDENTITY
        built = map_pack.build_pack(self.map_source, pack, identity)
        manifest = json.dumps({
            "schema": "mattekar.world-map-component.v1", "source_identity": iterations,
            "map_format": map_pack.PACK_FORMAT, "pack": built["pack"],
            "identity": {"sha256": hashlib.sha256(identity.read_bytes()).hexdigest()},
        }).encode("ascii")
        digest = hashlib.sha256(manifest).hexdigest()
        (staged / "world-map.json").write_bytes(manifest)
        staged.rename(signed / digest)
        (signed / "active.json").write_text(json.dumps({"manifest_sha256": digest}), encoding="ascii")
        with mock.patch.object(maps, "_footprints", side_effect=AssertionError("unexpected footprint export")):
            self.assertIn("signed pack already installed", self.run_maps())
        self.assertFalse(directory.exists())

