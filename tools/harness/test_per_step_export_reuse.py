"""Behavior tests for release-time per-step datpipe equivalence and export cache reuse (#9913)."""

from __future__ import annotations

import hashlib
import io
import json
import os
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from unittest import mock

from tools import compare_datpipe_outputs as compare_tool
from tools import make_product_bundle as bundle_tool
from tools.map import local_world_maps
from tools.rendition import activation_v1 as activation
from tools.rendition import cookless_content_pack_v1 as pack
from tools.rendition import cookless_export_cache_v1 as export_cache
from tools.rendition import step_equivalence_v1 as equiv
from tools.rendition import strict_json
from tools.rendition import tier_files_v1 as tier_files


FP_R1 = "1" * 64
FP_R2 = "2" * 64
FP_R3 = "3" * 64
DAT_RETAIL = "a" * 64
DAT_CUSTOM = "b" * 64
DAT_UNCOMPARED = "c" * 64


def _write_step_script(script: Path, marker_file: Path, payload: bytes) -> None:
    script.write_text(
        "import sys\n"
        "from pathlib import Path\n"
        f"Path({str(marker_file)!r}).open('a', encoding='ascii').write('run\\n')\n"
        f"Path(sys.argv[1]).write_bytes({payload!r})\n",
        encoding="ascii",
    )


def _make_step(label: str, script: Path, output: Path, *,
               inputs=(), version: int = 1, extra_args=(), uses_datpipe: bool = True):
    return pack.ExportStep(
        label=label,
        command=(sys.executable, "-B", str(script), str(output), *extra_args),
        outputs=(output,),
        inputs=tuple(inputs),
        uses_datpipe=uses_datpipe,
        version=version,
    )


class PerStepEquivalenceChainTests(unittest.TestCase):
    def test_multi_release_chain_skips_unchanged_and_handles_skipped_builds(self):
        """R1 -> R2 changes step B only; R2 -> R3 changes step C only.
        - A player on R2 updating to R3 skips A and B, re-exporting only C.
        - A player skipping R2 (R1 -> R3) skips A, re-exporting BOTH B and C.
        - An uncompared DAT set always re-exports A, B, and C."""
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            loose = root / "AcAssets"
            source = root / "export-source"
            loose.mkdir()
            source.mkdir()

            def build_release_table(new_fp, prev_fp, prev_table, payloads):
                steps_out = {}
                for label, payload in payloads.items():
                    out_path = loose / f"{label}.bin"
                    cmd = pack._portable_command(
                        (sys.executable, "-B", str(root / f"{label}.py"), str(out_path)),
                        loose_root=loose, source_dir=source)
                    rec = {
                        "command_sha256": equiv.step_command_sha256(cmd, 1),
                        "inputs_sha256": None,
                        "outputs_sha256": {
                            equiv.portable_output_name(out_path, loose, source):
                                hashlib.sha256(payload).hexdigest(),
                        },
                    }
                    prev_entry = prev_table["dat_sets"][DAT_RETAIL]["steps"][label] if prev_table else None
                    prev_rec = (
                        {"command_sha256": prev_entry["command_sha256"],
                         "inputs_sha256": prev_entry["inputs_sha256"],
                         "outputs_sha256": prev_entry["outputs_sha256"]}
                        if prev_entry else None)
                    entry, _reused, _reason = equiv.merge_step_entry(
                        new_source_fp=new_fp, prev_source_fp=prev_fp,
                        prev_table_entry=prev_entry, new_record=rec,
                        prev_record=prev_rec, dat_content=DAT_RETAIL)
                    steps_out[label] = entry
                return equiv.build_table(new_fp, {DAT_RETAIL: {"label": "retail", "steps": steps_out}})

            t1 = build_release_table(FP_R1, None, None, {"step-a": b"A1", "step-b": b"B1", "step-c": b"C1"})
            t2 = build_release_table(FP_R2, FP_R1, t1, {"step-a": b"A1", "step-b": b"B2", "step-c": b"C1"})
            t3 = build_release_table(FP_R3, FP_R2, t2, {"step-a": b"A1", "step-b": b"B2", "step-c": b"C3"})

            # Check canonical pointers in R3: A -> R1, B -> R2, C -> R3.
            self.assertEqual(t3["dat_sets"][DAT_RETAIL]["steps"]["step-a"]["canonical_source_fingerprint"], FP_R1)
            self.assertEqual(t3["dat_sets"][DAT_RETAIL]["steps"]["step-b"]["canonical_source_fingerprint"], FP_R2)
            self.assertEqual(t3["dat_sets"][DAT_RETAIL]["steps"]["step-c"]["canonical_source_fingerprint"], FP_R3)

            def run_player_scenario(dat_fp, releases_to_run):
                cache_dir = root / f"player-{dat_fp[:8]}-{'-'.join(r[0][:2] for r in releases_to_run)}"
                p_loose = cache_dir / "AcAssets"
                p_source = cache_dir / "export-source"
                p_loose.mkdir(parents=True)
                p_source.mkdir(parents=True)
                cache_path = cache_dir / "export-cache-v1.json"
                runs_by_release = []
                for rel_fp, table, payloads in releases_to_run:
                    markers = {}
                    steps = []
                    # Re-key table outputs against this player's portable loose/source paths.
                    for label, payload in payloads.items():
                        script = root / f"{label}.py"
                        marker = cache_dir / f"{rel_fp[:4]}-{label}.runs"
                        _write_step_script(script, marker, payload)
                        markers[label] = marker
                        steps.append(_make_step(label, script, p_loose / f"{label}.bin"))
                    with (mock.patch.object(pack, "CONTENT_ACASSETS", p_loose),
                          mock.patch.object(pack, "EXPORT_SOURCE_DIR", p_source)):
                        timings = []
                        ok = pack._run_cached_export_steps(
                            steps, cache_path, dat_fp, export_cache._source_key(rel_fp),
                            timings, use_cache=True, max_workers=1, equivalence_table=table)
                        self.assertTrue(ok)
                    executed = sorted(label for label, m in markers.items() if m.exists())
                    runs_by_release.append(executed)
                return runs_by_release

            r1_payloads = {"step-a": b"A1", "step-b": b"B1", "step-c": b"C1"}
            r2_payloads = {"step-a": b"A1", "step-b": b"B2", "step-c": b"C1"}
            r3_payloads = {"step-a": b"A1", "step-b": b"B2", "step-c": b"C3"}

            # Scenario 1: R1 -> R2 -> R3 on compared retail DATs.
            self.assertEqual(
                run_player_scenario(DAT_RETAIL, [(FP_R1, t1, r1_payloads), (FP_R2, t2, r2_payloads), (FP_R3, t3, r3_payloads)]),
                [["step-a", "step-b", "step-c"], ["step-b"], ["step-c"]],
            )
            # Scenario 2: player skips R2 (R1 -> R3 directly).
            self.assertEqual(
                run_player_scenario(DAT_RETAIL, [(FP_R1, t1, r1_payloads), (FP_R3, t3, r3_payloads)]),
                [["step-a", "step-b", "step-c"], ["step-b", "step-c"]],
            )
            # Scenario 3: uncompared DAT set ALWAYS exports every step on every datpipe change.
            self.assertEqual(
                run_player_scenario(DAT_UNCOMPARED, [(FP_R1, t1, r1_payloads), (FP_R2, t2, r2_payloads)]),
                [["step-a", "step-b", "step-c"], ["step-a", "step-b", "step-c"]],
            )

    def test_fail_closed_on_command_version_input_or_reverted_input_change(self):
        """A changed CLI flag, bumped version, changed input, or reverted input across releases
        never falsely inherits an earlier canonical fingerprint."""
        cmd_v1 = equiv.step_command_sha256(["{repo}/datpipe/datpipe.exe", "export-a"], 1)
        cmd_v2 = equiv.step_command_sha256(["{repo}/datpipe/datpipe.exe", "export-a"], 2)
        in_a = "d" * 64
        in_b = "e" * 64
        out_same = {"{loose}/a.bin": "f" * 64}

        # Version bump starts a fresh chain even with identical output bytes.
        entry_v2, reused, _ = equiv.merge_step_entry(
            new_source_fp=FP_R2, prev_source_fp=FP_R1,
            prev_table_entry={"canonical_source_fingerprint": FP_R1, "command_sha256": cmd_v1,
                              "inputs_sha256": in_a, "outputs_sha256": out_same},
            new_record={"command_sha256": cmd_v2, "inputs_sha256": in_a, "outputs_sha256": out_same},
            prev_record={"command_sha256": cmd_v1, "inputs_sha256": in_a, "outputs_sha256": out_same},
            dat_content=DAT_RETAIL)
        self.assertFalse(reused)
        self.assertEqual(entry_v2["canonical_source_fingerprint"], FP_R2)

        # Static input change between R1 (in_a) and R2 (in_b) does not inherit FP_R1 when R3 reverts to in_a.
        prev_r2_table_entry = {
            "canonical_source_fingerprint": FP_R1,  # even if hypothetically pointing to FP_R1 under in_b
            "command_sha256": cmd_v1,
            "inputs_sha256": in_b,
            "outputs_sha256": out_same,
        }
        entry_r3, reused_r3, _ = equiv.merge_step_entry(
            new_source_fp=FP_R3, prev_source_fp=FP_R2,
            prev_table_entry=prev_r2_table_entry,
            new_record={"command_sha256": cmd_v1, "inputs_sha256": in_a, "outputs_sha256": out_same},
            prev_record={"command_sha256": cmd_v1, "inputs_sha256": in_a, "outputs_sha256": out_same},
            dat_content=DAT_RETAIL)
        self.assertTrue(reused_r3)
        self.assertEqual(entry_r3["canonical_source_fingerprint"], FP_R2,
                         "must not inherit FP_R1 across a differing previous-table inputs_sha256")

    def test_stale_table_corrupt_cache_and_wrong_release_digest_all_fail_closed(self):
        """A stale table (source fp mismatch), a corrupted/forged-mtime cache file, a repair bitrot
        check, or a bad table entry whose outputs_sha256 disagrees with the player's file all
        force a rebuild."""
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            bundle_dp = root / "datpipe" / "datpipe.exe"
            bundle_dp.parent.mkdir()
            bundle_dp.write_bytes(b"exe")
            (bundle_dp.parent / export_cache.DATPIPE_SOURCE_FINGERPRINT_NAME).write_text(FP_R2 + "\n", encoding="ascii")

            # Stale table bound to FP_R1 is ignored for FP_R2.
            stale_table = equiv.build_table(FP_R1, {})
            strict_json.publish(bundle_dp.parent / equiv.STEP_EQUIVALENCE_NAME, stale_table, label="stale")
            self.assertIsNone(equiv.load_for_published_datpipe(bundle_dp))

            # Now test runtime cache integrity with a valid FP_R2 table.
            loose = root / "AcAssets"
            source = root / "export-source"
            loose.mkdir()
            source.mkdir()
            cache_path = root / "export-cache-v1.json"
            out_file = loose / "runtime-item-icons.accontent"
            script = root / "emit.py"
            marker = root / "runs.txt"
            good_bytes = b"good-icons-payload-v1"
            _write_step_script(script, marker, good_bytes)
            step = _make_step("runtime item icons", script, out_file)

            with (mock.patch.object(pack, "CONTENT_ACASSETS", loose),
                  mock.patch.object(pack, "EXPORT_SOURCE_DIR", source)):
                # Seed cache under FP_R1.
                self.assertTrue(pack._run_cached_export_steps(
                    [step], cache_path, DAT_RETAIL, export_cache._source_key(FP_R1),
                    [], use_cache=True, max_workers=1))
                self.assertEqual(len(marker.read_text().splitlines()), 1)

                portable_cmd = pack._portable_command(step.command, loose_root=loose, source_dir=source)
                cmd_sha = equiv.step_command_sha256(portable_cmd, 1)
                out_key = equiv.portable_output_name(out_file, loose, source)
                good_table = equiv.build_table(FP_R2, {
                    DAT_RETAIL: {
                        "label": "retail",
                        "steps": {
                            step.label: {
                                "canonical_source_fingerprint": FP_R1,
                                "command_sha256": cmd_sha,
                                "inputs_sha256": None,
                                "outputs_sha256": {out_key: hashlib.sha256(good_bytes).hexdigest()},
                            },
                        },
                    },
                })
                bad_digest_table = equiv.build_table(FP_R2, {
                    DAT_RETAIL: {
                        "label": "retail",
                        "steps": {
                            step.label: {
                                "canonical_source_fingerprint": FP_R1,
                                "command_sha256": cmd_sha,
                                "inputs_sha256": None,
                                "outputs_sha256": {out_key: "9" * 64},
                            },
                        },
                    },
                })

                # 1. Bad outputs_sha256 in the table refuses reuse and re-exports!
                self.assertTrue(pack._run_cached_export_steps(
                    [step], cache_path, DAT_RETAIL, export_cache._source_key(FP_R2),
                    [], use_cache=True, max_workers=1, equivalence_table=bad_digest_table))
                self.assertEqual(len(marker.read_text().splitlines()), 2,
                                 "table digest mismatch must force rebuild")

                # Re-seed under FP_R1, seal the file, and verify O(1) hit with good_table.
                self.assertTrue(pack._run_cached_export_steps(
                    [step], cache_path, DAT_RETAIL, export_cache._source_key(FP_R1),
                    [], use_cache=True, max_workers=1))
                activation.seal_loose_source(out_file)
                st = out_file.stat()
                expected_loose = {
                    out_file: (st.st_size, hashlib.sha256(good_bytes).digest(), st.st_dev, st.st_ino),
                }
                runs_before = len(marker.read_text().splitlines())
                self.assertTrue(pack._run_cached_export_steps(
                    [step], cache_path, DAT_RETAIL, export_cache._source_key(FP_R2),
                    [], use_cache=True, max_workers=1, expected_loose=expected_loose,
                    equivalence_table=good_table))
                self.assertEqual(len(marker.read_text().splitlines()), runs_before,
                                 "sealed file matching release digest hits cache")

                # 2. Forged-mtime replacement with wrong bytes is caught and rebuilt!
                replacement = loose / "replacement.tmp"
                replacement.write_bytes(b"X" * len(good_bytes))
                os.utime(replacement, ns=(st.st_atime_ns, st.st_mtime_ns))
                os.replace(replacement, out_file)
                os.utime(out_file, ns=(st.st_atime_ns, st.st_mtime_ns))
                self.assertTrue(pack._run_cached_export_steps(
                    [step], cache_path, DAT_RETAIL, export_cache._source_key(FP_R2),
                    [], use_cache=True, max_workers=1, expected_loose=expected_loose,
                    equivalence_table=good_table))
                self.assertEqual(len(marker.read_text().splitlines()), runs_before + 1,
                                 "forged-mtime replacement must trigger rebuild even with equivalence table")
                self.assertEqual(out_file.read_bytes(), good_bytes)

                # 3. Setup repair (verify_outputs=True) catches in-place corruption preserving inode/size/mtime!
                self.assertTrue(pack._run_cached_export_steps(
                    [step], cache_path, DAT_RETAIL, export_cache._source_key(FP_R1),
                    [], use_cache=True, max_workers=1))
                st2 = out_file.stat()
                with out_file.open("r+b") as handle:
                    handle.seek(0)
                    handle.write(b"Z")
                os.utime(out_file, ns=(st2.st_atime_ns, st2.st_mtime_ns))
                runs_before = len(marker.read_text().splitlines())
                self.assertTrue(pack._run_cached_export_steps(
                    [step], cache_path, DAT_RETAIL, export_cache._source_key(FP_R2),
                    [], use_cache=True, max_workers=1, verify_outputs=True,
                    equivalence_table=good_table))
                self.assertEqual(len(marker.read_text().splitlines()), runs_before + 1,
                                 "repair must hash on disk against release outputs_sha256 and rebuild bitrot")
                self.assertEqual(out_file.read_bytes(), good_bytes)

    def test_virtual_steps_cover_map_source_identity_and_local_world_maps(self):
        """Virtual-step keys bind canonical source fp, command_sha256, and outputs_sha256 so
        identical results reuse across releases while command or output changes always invalidate
        even when the datpipe source fingerprint is unchanged."""
        cmd_map = equiv.virtual_command_sha256(equiv.VIRTUAL_MAP_SOURCE_COMMAND)
        cmd_map_overlay = equiv.virtual_command_sha256(equiv.VIRTUAL_MAP_SOURCE_COMMAND, overlay=True)
        cmd_map_v2 = equiv.step_command_sha256((*equiv.VIRTUAL_MAP_SOURCE_COMMAND, "--v2"), 1)
        cmd_fp = equiv.virtual_command_sha256(equiv.VIRTUAL_FOOTPRINTS_COMMAND)
        cmd_fp_overlay = equiv.virtual_command_sha256(equiv.VIRTUAL_FOOTPRINTS_COMMAND, overlay=True)

        def make_table(source_fp, canonical_fp, *, map_cmd=cmd_map, map_out="7" * 64, fp_out="8" * 64):
            return equiv.build_table(source_fp, {
                DAT_RETAIL: {
                    "label": "retail",
                    "steps": {
                        equiv.MAP_SOURCE_IDENTITY_STEP: {
                            "canonical_source_fingerprint": canonical_fp,
                            "command_sha256": map_cmd,
                            "inputs_sha256": None,
                            "outputs_sha256": {"stdout": map_out},
                        },
                    },
                },
                DAT_CUSTOM: {
                    "label": "custom",
                    "steps": {
                        equiv.BUILDING_FOOTPRINTS_STEP: {
                            "canonical_source_fingerprint": canonical_fp,
                            "command_sha256": cmd_fp,
                            "inputs_sha256": None,
                            "outputs_sha256": {"building_footprints.bin": fp_out},
                        },
                    },
                },
            })

        t1 = make_table(FP_R1, FP_R1)
        t2_unchanged = make_table(FP_R2, FP_R1)
        t1_cmd_changed = make_table(FP_R1, FP_R1, map_cmd=cmd_map_v2)
        t1_out_changed = make_table(FP_R1, FP_R1, map_out="6" * 64)

        key_r1 = equiv.resolve_virtual_step(t1, DAT_RETAIL, equiv.MAP_SOURCE_IDENTITY_STEP, command_sha256=cmd_map)
        key_r2 = equiv.resolve_virtual_step(
            t2_unchanged, DAT_RETAIL, equiv.MAP_SOURCE_IDENTITY_STEP, command_sha256=cmd_map)
        self.assertIsNotNone(key_r1)
        self.assertTrue(equiv._is_hex64(key_r1))
        self.assertEqual(key_r1, key_r2, "unchanged virtual step must share one key across releases")
        self.assertNotEqual(
            key_r1, export_cache._source_key(FP_R1),
            "virtual key must be domain-separated from raw datpipe-source fallback")

        # Same source fp, changed virtual command or changed virtual output -> must NOT reuse key_r1.
        key_cmd_changed = equiv.resolve_virtual_step(
            t1_cmd_changed, DAT_RETAIL, equiv.MAP_SOURCE_IDENTITY_STEP, command_sha256=cmd_map_v2)
        key_out_changed = equiv.resolve_virtual_step(
            t1_out_changed, DAT_RETAIL, equiv.MAP_SOURCE_IDENTITY_STEP, command_sha256=cmd_map)
        self.assertNotEqual(key_cmd_changed, key_r1)
        self.assertNotEqual(key_out_changed, key_r1)

        # Mismatched command (or active overlay) or uncompared DAT fails closed to None.
        self.assertIsNone(equiv.resolve_virtual_step(
            t1, DAT_RETAIL, equiv.MAP_SOURCE_IDENTITY_STEP, command_sha256=cmd_map_v2))
        self.assertIsNone(equiv.resolve_virtual_step(
            t1, DAT_RETAIL, equiv.MAP_SOURCE_IDENTITY_STEP, command_sha256=cmd_map_overlay))
        self.assertIsNone(equiv.resolve_virtual_step(
            t1, DAT_UNCOMPARED, equiv.MAP_SOURCE_IDENTITY_STEP, command_sha256=cmd_map))

        fp_r1 = equiv.resolve_virtual_step(t1, DAT_CUSTOM, equiv.BUILDING_FOOTPRINTS_STEP, command_sha256=cmd_fp)
        fp_r2 = equiv.resolve_virtual_step(
            t2_unchanged, DAT_CUSTOM, equiv.BUILDING_FOOTPRINTS_STEP, command_sha256=cmd_fp)
        self.assertEqual(fp_r1, fp_r2)
        self.assertTrue(equiv._is_hex64(fp_r1))
        self.assertIsNone(equiv.resolve_virtual_step(
            t1, DAT_CUSTOM, equiv.BUILDING_FOOTPRINTS_STEP, command_sha256=cmd_fp_overlay))
        self.assertIsNone(equiv.resolve_virtual_step(
            t1, DAT_UNCOMPARED, equiv.BUILDING_FOOTPRINTS_STEP, command_sha256=cmd_fp))

    def test_compare_datpipe_outputs_tool_and_bundle_staging(self):
        """compare_datpipe_outputs compares fake old/new datpipes across 2 DAT sets, extends
        the table across a second cut without re-running previous, and make_product_bundle
        accepts a matching table and refuses a mismatched one."""
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            dat1 = root / "dat-retail"
            dat2 = root / "dat-custom"
            for folder, tag in ((dat1, b"retail"), (dat2, b"custom")):
                folder.mkdir()
                for name in pack.REQUIRED_DATS:
                    (folder / name).write_bytes(tag + b":" + name.encode("ascii"))

            def make_fake_datpipe(folder: Path, fp: str, mode: str) -> Path:
                folder.mkdir(parents=True, exist_ok=True)
                exe = folder / "datpipe.exe"
                exe.write_bytes(mode.encode("ascii"))
                (folder / export_cache.DATPIPE_SOURCE_FINGERPRINT_NAME).write_text(fp + "\n", encoding="ascii")
                return exe

            dp1 = make_fake_datpipe(root / "dp1", FP_R1, "v1")
            dp2 = make_fake_datpipe(root / "dp2", FP_R2, "v2")
            dp3 = make_fake_datpipe(root / "dp3", FP_R3, "v3")

            def fake_steps(dat_dir, loose_root, source_dir, datpipe_exe):
                return [
                    pack.ExportStep("step alpha", (str(datpipe_exe), "--dat", str(dat_dir), "export-alpha", "--out", str(loose_root)),
                                    (loose_root / "alpha.bin",)),
                    pack.ExportStep("step beta", (str(datpipe_exe), "--dat", str(dat_dir), "export-beta", "--out", str(loose_root)),
                                    (loose_root / "beta.bin",)),
                ]

            def fake_run(command, *, capture_stdout=False, timeout=60):
                mode = Path(command[0]).read_bytes().decode("ascii")
                dat_name = Path(command[command.index("--dat") + 1]).name
                if "map-source-identity" in command:
                    return 0, f'{{"dat":"{dat_name}","ver":"v1"}}\n'.encode("ascii"), ""
                out_dir = Path(command[command.index("--out") + 1])
                out_dir.mkdir(parents=True, exist_ok=True)
                if "export-building-footprints" in command:
                    (out_dir / "building_footprints.bin").write_bytes(f"fp:{dat_name}".encode("ascii"))
                    return 0, b"", ""
                if "export-alpha" in command:
                    # v2 changes alpha on retail only; v3 leaves alpha unchanged.
                    ver = "v2" if (mode in ("v2", "v3") and dat_name == "dat-retail") else "v1"
                    (out_dir / "alpha.bin").write_bytes(f"alpha:{dat_name}:{ver}".encode("ascii"))
                    return 0, b"", ""
                if "export-beta" in command:
                    # v3 changes beta on both DATs.
                    ver = "v3" if mode == "v3" else "v1"
                    (out_dir / "beta.bin").write_bytes(f"beta:{dat_name}:{ver}".encode("ascii"))
                    return 0, b"", ""
                return 1, b"", "unknown"

            with (mock.patch.object(compare_tool, "_player_datpipe_steps", side_effect=fake_steps),
                  mock.patch.object(compare_tool, "_run_datpipe_command", side_effect=fake_run)):
                # Cut R1 -> R2 (no previous table, so runs both dp1 and dp2).
                t2_path = root / "t2.json"
                with redirect_stdout(io.StringIO()):
                    rc = compare_tool.main([
                        "--new-datpipe", str(dp2),
                        "--previous-datpipe", str(dp1),
                        "--dat", f"retail={dat1}",
                        "--dat", f"custom={dat2}",
                        "--out", str(t2_path),
                    ])
                self.assertEqual(rc, 0)
                t2 = equiv.load_table(t2_path, expected_source_fingerprint=FP_R2)
                self.assertIsNotNone(t2)
                retail_fp = pack._dat_content_fingerprint(str(dat1))
                custom_fp = pack._dat_content_fingerprint(str(dat2))
                # On retail: alpha changed (FP_R2), beta/map/footprints unchanged (FP_R1).
                self.assertEqual(t2["dat_sets"][retail_fp]["steps"]["step alpha"]["canonical_source_fingerprint"], FP_R2)
                self.assertEqual(t2["dat_sets"][retail_fp]["steps"]["step beta"]["canonical_source_fingerprint"], FP_R1)
                self.assertEqual(t2["dat_sets"][retail_fp]["steps"][equiv.MAP_SOURCE_IDENTITY_STEP]["canonical_source_fingerprint"], FP_R1)
                # On custom: ALL 4 steps unchanged (FP_R1).
                self.assertEqual(t2["dat_sets"][custom_fp]["steps"]["step alpha"]["canonical_source_fingerprint"], FP_R1)

                # Cut R2 -> R3 chaining from t2_path (no --previous-datpipe needed!).
                t3_path = root / "t3.json"
                with redirect_stdout(io.StringIO()):
                    rc = compare_tool.main([
                        "--new-datpipe", str(dp3),
                        "--previous-table", str(t2_path),
                        "--dat", f"retail={dat1}",
                        "--dat", f"custom={dat2}",
                        "--out", str(t3_path),
                    ])
                self.assertEqual(rc, 0)
                t3 = equiv.load_table(t3_path, expected_source_fingerprint=FP_R3)
                self.assertIsNotNone(t3)
                # Retail: alpha -> FP_R2 (changed in R2, unchanged in R3), beta -> FP_R3, map -> FP_R1.
                self.assertEqual(t3["dat_sets"][retail_fp]["steps"]["step alpha"]["canonical_source_fingerprint"], FP_R2)
                self.assertEqual(t3["dat_sets"][retail_fp]["steps"]["step beta"]["canonical_source_fingerprint"], FP_R3)
                self.assertEqual(t3["dat_sets"][retail_fp]["steps"][equiv.MAP_SOURCE_IDENTITY_STEP]["canonical_source_fingerprint"], FP_R1)
                # Custom: alpha -> FP_R1, beta -> FP_R3, footprints -> FP_R1.
                self.assertEqual(t3["dat_sets"][custom_fp]["steps"]["step alpha"]["canonical_source_fingerprint"], FP_R1)
                self.assertEqual(t3["dat_sets"][custom_fp]["steps"]["step beta"]["canonical_source_fingerprint"], FP_R3)
                self.assertEqual(t3["dat_sets"][custom_fp]["steps"][equiv.BUILDING_FOOTPRINTS_STEP]["canonical_source_fingerprint"], FP_R1)

                # Same-source fast path carries forward when commands match, and re-runs when a
                # virtual command changes even though datpipe_source_fingerprint is identical.
                with mock.patch.object(compare_tool, "_run_datpipe_command",
                                       side_effect=AssertionError("fast path must not run datpipe")):
                    carried, carried_summary = compare_tool.compare_dat_sets(
                        new_datpipe=dp3, new_source_fp=FP_R3,
                        dat_sets_arg=[("retail", dat1), ("custom", dat2)],
                        previous_source_fp=FP_R3, previous_table=t3, workers=1)
                self.assertTrue(carried_summary["retail"]["carried_forward"])
                self.assertEqual(carried, t3)

                new_map_cmd = (*equiv.VIRTUAL_MAP_SOURCE_COMMAND, "--v2")
                with (mock.patch.object(compare_tool, "VIRTUAL_MAP_SOURCE_COMMAND", new_map_cmd),
                      redirect_stdout(io.StringIO())):
                    rebuilt, rebuilt_summary = compare_tool.compare_dat_sets(
                        new_datpipe=dp3, new_source_fp=FP_R3,
                        dat_sets_arg=[("retail", dat1)],
                        previous_source_fp=FP_R3, previous_table=t3, workers=1)
                self.assertFalse(rebuilt_summary["retail"]["carried_forward"])
                self.assertEqual(
                    rebuilt["dat_sets"][retail_fp]["steps"][equiv.MAP_SOURCE_IDENTITY_STEP]["command_sha256"],
                    equiv.virtual_command_sha256(new_map_cmd))
                self.assertNotEqual(
                    equiv.resolve_virtual_step(
                        t3, retail_fp, equiv.MAP_SOURCE_IDENTITY_STEP,
                        command_sha256=equiv.virtual_command_sha256(equiv.VIRTUAL_MAP_SOURCE_COMMAND)),
                    equiv.resolve_virtual_step(
                        rebuilt, retail_fp, equiv.MAP_SOURCE_IDENTITY_STEP,
                        command_sha256=equiv.virtual_command_sha256(new_map_cmd)))

            # make_product_bundle._stage_step_equivalence copies a matching table and refuses a mismatch.
            out_bundle = root / "bundle"
            (out_bundle / "datpipe").mkdir(parents=True)
            with redirect_stdout(io.StringIO()):
                bundle_tool._stage_step_equivalence(str(root), str(out_bundle), FP_R3, str(t3_path), equiv)
            self.assertTrue((out_bundle / "datpipe" / equiv.STEP_EQUIVALENCE_NAME).is_file())
            with self.assertRaises(SystemExit), redirect_stdout(io.StringIO()):
                bundle_tool._stage_step_equivalence(str(root), str(out_bundle), FP_R1, str(t3_path), equiv)


if __name__ == "__main__":
    unittest.main()
