import json
import tempfile
import unittest
from pathlib import Path

from tools.harness import audio_contract


def _manifest():
    waves = {}
    for index in range(audio_contract.EXPECTED_WAVES):
        did = f"0x0A{index + 1:06X}"
        is_mp3 = index == 392
        waves[did] = {
            "did": did,
            "format_tag": 0x55 if is_mp3 else 1,
            "sample_rate": 11025,
            "channels": 1,
            "bits_per_sample": 16,
            "block_align": 2,
            "data_bytes": 2,
            "duration_s": 0.1 + index / 1000.0,
            "codec": "mp3-decoded" if is_mp3 else "pcm",
            "pcm_exported": True,
            "file": f"sounds/{did[2:]}.wav",
            "sha256": "f" * 64,
            "exported_sha256": f"{index:064x}",
        }
        if is_mp3:
            waves[did]["decoded_sha256"] = waves[did]["exported_sha256"]
            waves[did]["decoded_channels"] = 1
            waves[did]["decoded_sample_rate"] = 11025
            waves[did]["decoded_bits_per_sample"] = 16
            waves[did]["decoded_frames"] = 1
    return {
        "generator": "datpipe",
        "schema_version": 1,
        "wave_count": audio_contract.EXPECTED_WAVES,
        "pcm_count": audio_contract.EXPECTED_WAVES - 1,
        "pcm_exported_count": audio_contract.EXPECTED_WAVES,
        "mp3_count": 1,
        "mp3_decoded_count": 1,
        "other_codec_count": 0,
        "malformed_header_count": 0,
        "waves": waves,
    }


class CorpusTests(unittest.TestCase):
    def test_selection_is_deterministic_and_includes_the_single_mp3_stratum(self):
        root = _manifest()
        first = audio_contract.select_corpus(root)
        second = audio_contract.select_corpus(root)
        self.assertEqual(first, second)
        self.assertEqual(len(first), 24)
        self.assertEqual(len(set(first)), 24)
        self.assertIn("0x0A000189", first)

    def test_contract_is_the_complete_matrix_and_exercises_ring_outcomes(self):
        contract = audio_contract.build_contract(root=_manifest(), endpoint="endpoint",
                                                 endpoint_id="endpoint-id",
                                                 endpoint_native_format="native-format",
                                                 directsound_resampler="ds",
                                                 unreal_resampler="ue")
        self.assertEqual(len(contract["cases"]), 648)
        burst = next(case for case in contract["cases"] if case["scenario"] == "burst20")
        self.assertEqual([voice["ring_priority"] for voice in burst["voices"]],
                         [float(index % 4) for index in range(20)])
        self.assertTrue(all(voice["start_frame"] == audio_contract.QUANTUM_FRAMES
                            for voice in burst["voices"]))

    def test_non_renderable_wave_fails_closed(self):
        root = _manifest()
        root["waves"]["0x0A000001"]["pcm_exported"] = False
        with self.assertRaises(audio_contract.ContractGenerationError):
            audio_contract.select_corpus(root)

    def test_metadata_type_coercion_fails_closed(self):
        for field, value in (("format_tag", True), ("sample_rate", "11025"),
                             ("channels", 1.0), ("duration_s", False)):
            root = _manifest()
            root["waves"]["0x0A000001"][field] = value
            with self.subTest(field=field):
                with self.assertRaises(audio_contract.ContractGenerationError):
                    audio_contract.select_corpus(root)

    def test_manifest_reader_requires_real_hash_verified_wavs(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "sound_manifest.json"
            path.write_text(json.dumps(_manifest()), encoding="ascii")
            with self.assertRaisesRegex(audio_contract.ContractGenerationError, "invalid sound export"):
                audio_contract._read_manifest(path)


if __name__ == "__main__":
    unittest.main()
