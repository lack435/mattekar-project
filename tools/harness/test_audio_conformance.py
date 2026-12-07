import json
import math
import struct
import tempfile
import unittest
from unittest import mock
from pathlib import Path

from tools.harness import audio_conformance as conformance
from tools.harness.optional_inputs import requires_audio_evidence


# Two DIDs are enough: every assertion below is about run-level outcomes and one
# deliberately altered case, so nothing here depends on the shipped 24-DID corpus. (At 24 the two sealed-run tests wrote and compared
# ~2,600 files and cost 23 s.) The harness's corpus rule is patched for the whole module.
CORPUS_DIDS = 2
CASE_COUNT = CORPUS_DIDS * len(conformance.PANS) * len(conformance.GAINS) * len(conformance.SCENARIO_VOICES)
_CORPUS_PATCH = mock.patch.object(conformance, "CORPUS_DID_COUNT", CORPUS_DIDS)


def setUpModule() -> None:
    _CORPUS_PATCH.start()


def tearDownModule() -> None:
    _CORPUS_PATCH.stop()


def _contract():
    corpus = [f"0x0A{i:06X}" for i in range(1, CORPUS_DIDS + 1)]
    cases = []
    quantum = 16
    for did in corpus:
        for pan in conformance.PANS:
            for gain in conformance.GAINS:
                for scenario, count in conformance.SCENARIO_VOICES.items():
                    key = f"{did[2:]}_p{pan:+05d}_g{gain:+05d}_{scenario}".replace("+", "p").replace("-", "m")
                    voices = [{
                        "did": did,
                        "pan": pan,
                        "gain": gain,
                        "ring_priority": float(index % 4),
                        "start_frame": quantum,
                    } for index in range(count)]
                    cases.append({
                        "id": key,
                        "artifact": f"cases/{key}.f32le",
                        "primary_did": did,
                        "pan": pan,
                        "gain": gain,
                        "scenario": scenario,
                        "capture_frames": quantum * 8,
                        "voices": voices,
                    })
    return {
        "schema": conformance.CONTRACT_SCHEMA,
        "conditions": {
            "endpoint": "named-test-endpoint",
            "endpoint_id": "named-test-endpoint-id",
            "endpoint_native_format": "named-test-native-format",
            "sample_rate": 48000,
            "channels": 2,
            "sample_format": "float32le",
            "channel_layout": "stereo-fl-fr",
            "render_quantum_frames": quantum,
            "directsound_resampler": "pinned-directsound",
            "unreal_resampler": "pinned-unreal",
              "endpoint_master_volume": 1.0,
              "system_effects": False,
              "system_effects_probe":
                  "Disable_SysFx=absent; Default=[Other]; Raw=[Other]",
              "spatial_processing": False,
            "normalization": False,
        },
        "corpus": corpus,
        "corpus_wav_sha256": {did: "0" * 64 for did in corpus},
        "cases": cases,
    }


def _write_json(path: Path, value) -> None:
    path.write_text(json.dumps(value, indent=2) + "\n", encoding="ascii")


def _write_pcm(path: Path, frames) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("wb") as handle:
        for frame in frames:
            handle.write(struct.pack("<" + "f" * len(frame), *frame))


def _write_capture_metadata(
        root: Path, contract: dict, engine: str, presentation_path: str | None = None,
        contract_sha256: str | None = None) -> Path:
    root.mkdir(parents=True, exist_ok=True)
    entries = []
    for case in contract["cases"]:
        denied, evicted = conformance._expected_ring_outcome(case["scenario"])
        if engine == "directsound":
            entries.append({
                "Id": case["id"],
                "Artifact": case["artifact"],
                "Frames": case["capture_frames"],
                "Denied": denied,
                "Evicted": evicted,
            })
        else:
            entries.append({
                "id": case["id"],
                "artifact": case["artifact"],
                "frames": case["capture_frames"],
                "voices": len(case["voices"]),
                "denied": denied,
                "evicted": evicted,
            })
    conditions = contract["conditions"]
    if engine == "directsound":
        document = {
            "Schema": "mattekar.audio-conformance-directsound-capture.v1",
            "Endpoint": conditions["endpoint"].split(" {", 1)[0],
            "endpoint_id": conditions["endpoint_id"],
            "native_format": conditions["endpoint_native_format"],
            "system_effects_probe": conditions["system_effects_probe"],
            "source_wav_sha256": contract["corpus_wav_sha256"],
            "Cases": entries,
        }
    else:
        document = {
            "schema": (conformance.UE_CAPTURE_SCHEMA_V2 if presentation_path
                       else conformance.UE_CAPTURE_SCHEMA_V1),
            "sample_rate": conditions["sample_rate"],
            "channels": conditions["channels"],
            "render_quantum_frames": conditions["render_quantum_frames"],
            "source_wav_sha256": contract["corpus_wav_sha256"],
            "cases": entries,
        }
        if presentation_path:
            document["presentation_path"] = presentation_path
            document["contract_sha256"] = contract_sha256
    path = root / "capture.json"
    _write_json(path, document)
    return path


class ContractTests(unittest.TestCase):
    def test_complete_frozen_matrix_validates(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "contract.json"
            _write_json(path, _contract())
            self.assertEqual(len(conformance.validate_contract(path)["cases"]), CASE_COUNT)

    def test_endpoint_master_volume_is_exact_numeric_one(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "contract.json"
            for invalid in (True, 0.03, None):
                value = _contract()
                value["conditions"]["endpoint_master_volume"] = invalid
                _write_json(path, value)
                with self.assertRaises(conformance.ContractError):
                    conformance.validate_contract(path)

    def test_system_effects_probe_is_required(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "contract.json"
            for invalid in ("", None, []):
                value = _contract()
                value["conditions"]["system_effects_probe"] = invalid
                _write_json(path, value)
                with self.assertRaises(conformance.ContractError):
                    conformance.validate_contract(path)

    def test_missing_cell_and_path_escape_fail_closed(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "contract.json"
            value = _contract()
            value["cases"].pop()
            _write_json(path, value)
            with self.assertRaises(conformance.ContractError):
                conformance.validate_contract(path)
            value = _contract()
            value["cases"][0]["artifact"] = "../escape.f32le"
            _write_json(path, value)
            with self.assertRaises(conformance.ContractError):
                conformance.validate_contract(path)

    def test_voice_count_and_quantum_are_contractual(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "contract.json"
            value = _contract()
            value["cases"][0]["voices"] = []
            _write_json(path, value)
            with self.assertRaises(conformance.ContractError):
                conformance.validate_contract(path)
            value = _contract()
            value["cases"][0]["voices"][0]["start_frame"] = 1
            _write_json(path, value)
            with self.assertRaises(conformance.ContractError):
                conformance.validate_contract(path)

            value = _contract()
            simultaneous = next(
                case for case in value["cases"] if case["scenario"] == "simultaneous8")
            simultaneous["voices"][1]["did"] = value["corpus"][1]
            _write_json(path, value)
            with self.assertRaises(conformance.ContractError):
                conformance.validate_contract(path)

            value = _contract()
            simultaneous = next(
                case for case in value["cases"] if case["scenario"] == "simultaneous8")
            simultaneous["voices"][1]["ring_priority"] = 3.0
            _write_json(path, value)
            with self.assertRaises(conformance.ContractError):
                conformance.validate_contract(path)

    def test_primary_voice_and_corpus_membership_are_contractual(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "contract.json"
            value = _contract()
            value["cases"][0]["voices"][0]["pan"] = 0
            _write_json(path, value)
            with self.assertRaises(conformance.ContractError):
                conformance.validate_contract(path)

            value = _contract()
            value["cases"][1]["voices"][0]["did"] = "0x0AFFFFFF"
            _write_json(path, value)
            with self.assertRaises(conformance.ContractError):
                conformance.validate_contract(path)

    def test_source_wav_hashes_are_contractual(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "contract.json"
            value = _contract()
            value["corpus_wav_sha256"].pop(value["corpus"][0])
            _write_json(path, value)
            with self.assertRaises(conformance.ContractError):
                conformance.validate_contract(path)

            value = _contract()
            value["corpus_wav_sha256"][value["corpus"][0]] = "A" * 64
            _write_json(path, value)
            with self.assertRaises(conformance.ContractError):
                conformance.validate_contract(path)

    @requires_audio_evidence
    def test_checked_in_contract_validates_under_the_production_rule(self):
        # The module patches the corpus rule down for its synthetic matrix; the shipped
        # contract must still validate under the production rule.
        repo = Path(__file__).resolve().parents[2]
        contract_path = repo / "tests" / "audio" / "adr-0025-contract.json"
        _CORPUS_PATCH.stop()  # observe the production constant, not a value chosen here
        try:
            production_count = conformance.CORPUS_DID_COUNT
            contract = conformance.validate_contract(contract_path)
        finally:
            _CORPUS_PATCH.start()
        self.assertEqual(production_count, 24)
        self.assertEqual(len(contract["corpus"]), production_count)
        self.assertEqual(len(contract["cases"]), production_count * len(conformance.PANS)
                         * len(conformance.GAINS) * len(conformance.SCENARIO_VOICES))
        with self.assertRaises(conformance.ContractError):
            conformance.validate_contract(contract_path)  # the synthetic rule rejects it

    def test_identical_signal_passes(self):
        rate = 1000
        signal = [0.0] * 10 + [0.25 * math.sin(i * 0.3) for i in range(300)] + [0.0] * 10
        metrics = conformance.compare_channel(signal, signal, rate)
        self.assertTrue(metrics.passed)
        self.assertAlmostEqual(metrics.correlation, 1.0, places=6)
        self.assertTrue(all(math.isfinite(value) for value in metrics.__dict__.values()))

    @unittest.skipIf(conformance._np is None, "numpy is not installed")
    def test_fft_lag_search_matches_delayed_candidate(self):
        reference = conformance._np.asarray(
            [0.0] * 20 + [math.sin(i * 0.37) for i in range(100)] + [0.0] * 20,
            dtype=conformance._np.float64,
        )
        candidate = conformance._np.concatenate((conformance._np.zeros(7), reference[:-7]))
        lag, correlation = conformance._best_lag(candidate, reference, center=0, radius=12)
        self.assertEqual(lag, 7)
        self.assertAlmostEqual(correlation, 1.0, places=6)

    @unittest.skipIf(conformance._np is None, "numpy is not installed")
    def test_tonal_lag_tie_prefers_search_center(self):
        tone = conformance._np.asarray(
            [math.sin(2.0 * math.pi * i / 16.0) for i in range(512)],
            dtype=conformance._np.float64,
        )
        lag, correlation = conformance._best_lag(tone, tone, center=0, radius=40)
        self.assertEqual(lag, 0)
        self.assertAlmostEqual(correlation, 1.0, places=6)

    def test_level_and_onset_failures_are_visible(self):
        rate = 1000
        reference = [0.0] * 10 + [0.5 * math.sin(i * 0.2) for i in range(300)]
        quiet = [0.0] * 10 + [sample * 0.5 for sample in reference[10:]]
        delayed = [0.0] * 20 + reference[10:-10]
        self.assertFalse(conformance.compare_channel(quiet, reference, rate).passed)
        self.assertFalse(conformance.compare_channel(delayed, reference, rate).passed)

    def test_two_below_onset_signals_still_apply_absolute_error_bound(self):
        rate = 48000
        reference = [0.0] * 4800
        candidate = [0.0] * 4800
        for index in range(0, len(reference), 48):
            reference[index] = 0.002
            candidate[index] = -0.002
        metrics = conformance.compare_channel(candidate, reference, rate)
        self.assertFalse(metrics.passed)
        self.assertGreater(metrics.worst_silence_error_dbfs, conformance.SILENCE_DBFS)
        self.assertTrue(conformance.compare_channel(reference, reference, rate).passed)


class RunTests(unittest.TestCase):
    def _complete_run(self, contract_path: Path, contract: dict, root: Path,
                      engine: str, run_id: str, frames) -> Path:
        _write_capture_metadata(root, contract, engine)
        for case in contract["cases"]:
            _write_pcm(root / case["artifact"], frames)
        run_path = root / "run.json"
        conformance.seal_run(
            contract_path, root, engine, run_id, run_path)
        return run_path

    def test_seal_hashes_every_exact_length_artifact(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            contract_path = root / "contract.json"
            value = _contract()
            _write_json(contract_path, value)
            capture = root / "capture"
            _write_capture_metadata(capture, value, "unreal")
            frames = [(0.25, -0.25)] * (16 * 8)
            for case in value["cases"]:
                _write_pcm(capture / case["artifact"], frames)
            run_path = capture / "run.json"
            run = conformance.seal_run(
                contract_path, capture, "unreal", "a", run_path)
            self.assertEqual(len(run["cases"]), CASE_COUNT)
            conformance.validate_run(contract_path, run_path)

            first_case = value["cases"][0]
            first_artifact = capture / first_case["artifact"]
            _write_pcm(first_artifact, [(float("nan"), 0.0)] + frames[1:])
            run["cases"][first_case["id"]]["sha256"] = conformance._sha256(first_artifact)
            _write_json(run_path, run)
            with self.assertRaises(conformance.ContractError):
                conformance.validate_run(contract_path, run_path)

    def test_silent_run_fails_closed(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            contract_path = root / "contract.json"
            value = _contract()
            _write_json(contract_path, value)
            capture = root / "capture"
            _write_capture_metadata(capture, value, "directsound")
            frames = [(0.0, 0.0)] * (16 * 8)
            for case in value["cases"]:
                _write_pcm(capture / case["artifact"], frames)
            with self.assertRaises(conformance.ContractError):
                conformance.seal_run(
                    contract_path, capture, "directsound", "silent", capture / "run.json")

            one_dead_channel = [(0.25, 0.0)] * (16 * 8)
            for case in value["cases"]:
                _write_pcm(capture / case["artifact"], one_dead_channel)
            with self.assertRaises(conformance.ContractError):
                conformance.seal_run(
                    contract_path, capture, "directsound", "dead-right", capture / "run.json")

    def test_capture_conditions_and_ring_outcomes_are_bound_to_run(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            contract_path = root / "contract.json"
            value = _contract()
            _write_json(contract_path, value)
            capture = root / "capture"
            metadata_path = _write_capture_metadata(capture, value, "directsound")
            frames = [(0.25, -0.25)] * (16 * 8)
            for case in value["cases"]:
                _write_pcm(capture / case["artifact"], frames)

            document = json.loads(metadata_path.read_text(encoding="ascii"))
            document["endpoint_id"] = "wrong-endpoint"
            _write_json(metadata_path, document)
            with self.assertRaises(conformance.ContractError):
                conformance.seal_run(
                    contract_path, capture, "directsound", "bad-endpoint", capture / "run.json")

            document = _write_capture_metadata(capture, value, "directsound")
            document_value = json.loads(document.read_text(encoding="ascii"))
            document_value["Endpoint"] = ""
            _write_json(document, document_value)
            with self.assertRaises(conformance.ContractError):
                conformance.seal_run(
                    contract_path, capture, "directsound", "bad-endpoint-type",
                    capture / "run.json")

            document = _write_capture_metadata(capture, value, "directsound")
            document_value = json.loads(document.read_text(encoding="ascii"))
            document_value["source_wav_sha256"][value["corpus"][0]] = "1" * 64
            _write_json(document, document_value)
            with self.assertRaises(conformance.ContractError):
                conformance.seal_run(
                    contract_path, capture, "directsound", "bad-source",
                    capture / "run.json")

            document = _write_capture_metadata(capture, value, "directsound")
            document_value = json.loads(document.read_text(encoding="ascii"))
            burst = next(entry for entry in document_value["Cases"]
                         if entry["Id"].endswith("_burst20"))
            burst["Denied"] = 0
            _write_json(document, document_value)
            with self.assertRaises(conformance.ContractError):
                conformance.seal_run(
                    contract_path, capture, "directsound", "bad-ring", capture / "run.json")

            _write_capture_metadata(capture, value, "directsound")
            run_path = capture / "run.json"
            conformance.seal_run(
                contract_path, capture, "directsound", "good", run_path)
            metadata = json.loads(metadata_path.read_text(encoding="ascii"))
            metadata["Endpoint"] = "changed"
            _write_json(metadata_path, metadata)
            with self.assertRaises(conformance.ContractError):
                conformance.validate_run(contract_path, run_path)

    def test_run_manifest_must_be_inside_capture_root(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            contract_path = root / "contract.json"
            capture = root / "capture"
            _write_json(contract_path, _contract())
            with self.assertRaises(conformance.ContractError):
                conformance.seal_run(
                    contract_path, capture, "unreal", "a", root / "outside.json")

    @unittest.skipIf(conformance._np is None, "numpy is not installed")
    def test_p5_panner_model_threshold_miss_triggers_failure_class(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            contract_path = root / "contract.json"
            contract = _contract()
            _write_json(contract_path, contract)
            directsound_frames = [(0.25, -0.25)] * (16 * 8)
            unreal_frames = [(0.125, -0.125)] * (16 * 8)
            paths = []
            for name, engine, frames in (
                    ("ds-a", "directsound", directsound_frames),
                    ("ds-b", "directsound", directsound_frames),
                    ("ue-a", "unreal", unreal_frames),
                    ("ue-b", "unreal", unreal_frames)):
                capture = root / name
                _write_capture_metadata(
                    capture, contract, engine,
                    conformance.P5_PANNER_MODEL_PATH if engine == "unreal" else None,
                    conformance.contract_sha256(contract_path) if engine == "unreal" else None)
                for case in contract["cases"]:
                    _write_pcm(capture / case["artifact"], frames)
                run_path = capture / "run.json"
                conformance.seal_run(
                    contract_path, capture, engine, name, run_path)
                paths.append(run_path)

            report_path = root / "p5-report.json"
            report = conformance.certify_p5_runs(contract_path, paths, report_path)
            self.assertFalse(report["p5_certification_passed"])
            self.assertFalse(report["p5_thresholds_passed"])
            self.assertEqual(report["p5_failure_classes"], ["waveform_threshold_miss"])
            self.assertIn(
                "cross_engine_shipped_faithful_panner_model", report["comparisons"])
            self.assertEqual(
                {entry["presentation_path"] for entry in report["run_presentation_paths"]},
                {conformance.DIRECTSOUND_PRESENTATION_PATH,
                 conformance.P5_PANNER_MODEL_PATH})

            report_path.unlink()
            for index, name in ((2, "ue-a"), (3, "ue-b")):
                metadata_path = root / name / "capture.json"
                metadata = json.loads(metadata_path.read_text(encoding="ascii"))
                metadata["schema"] = conformance.UE_CAPTURE_SCHEMA_V1
                metadata.pop("presentation_path")
                _write_json(metadata_path, metadata)
                conformance.seal_run(
                    contract_path, root / name, "unreal", name, paths[index])
            with self.assertRaisesRegex(conformance.ContractError, "panner-model"):
                conformance.certify_p5_runs(contract_path, paths, report_path)
            self.assertFalse(report_path.exists())

    def test_contract_snapshot_reads_once_and_hashes_validated_bytes(self):
        with tempfile.TemporaryDirectory() as temp:
            contract_path = Path(temp) / "contract.json"
            _write_json(contract_path, _contract())
            expected = conformance.contract_sha256(contract_path)
            original = conformance._read_json_bytes
            with mock.patch.object(
                    conformance, "_read_json_bytes", wraps=original) as read_snapshot:
                contract, digest = conformance._load_contract_snapshot(
                    contract_path)
            read_snapshot.assert_called_once_with(contract_path)
            self.assertEqual(contract["schema"], conformance.CONTRACT_SCHEMA)
            self.assertEqual(digest, expected)

    @unittest.skipIf(conformance._np is None, "numpy is not installed")
    def test_compare_runs_gates_repeatability_and_cli_exit(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            contract_path = root / "contract.json"
            contract = _contract()
            _write_json(contract_path, contract)
            frames = [(0.25, -0.25)] * (16 * 8)
            paths = [
                self._complete_run(contract_path, contract, root / "ds-a", "directsound", "ds-a", frames),
                self._complete_run(contract_path, contract, root / "ds-b", "directsound", "ds-b", frames),
                self._complete_run(contract_path, contract, root / "ue-a", "unreal", "ue-a", frames),
                self._complete_run(contract_path, contract, root / "ue-b", "unreal", "ue-b", frames),
            ]
            report_path = root / "report.json"
            args = ["compare", str(contract_path), *(str(path) for path in paths), str(report_path)]
            self.assertEqual(conformance.main(args), 0)
            report = json.loads(report_path.read_text(encoding="ascii"))
            self.assertTrue(report["p3_repeatability_passed"])
            self.assertFalse(report["cross_engine_certification_ready"])
            self.assertIn(
                "cross_engine_provisional_harness_panner", report["comparisons"])

            first_case = contract["cases"][0]
            _write_pcm(
                root / "ue-b" / first_case["artifact"],
                [(0.5, -0.5)] * (16 * 8))
            conformance.seal_run(
                contract_path, root / "ue-b", "unreal", "ue-b", paths[3])
            self.assertEqual(conformance.main(args), 1)

            duplicate = json.loads(paths[1].read_text(encoding="ascii"))
            duplicate["run_id"] = "ds-a"
            _write_json(paths[1], duplicate)
            with self.assertRaises(conformance.ContractError):
                conformance.compare_runs(contract_path, paths, report_path)


if __name__ == "__main__":
    unittest.main()
