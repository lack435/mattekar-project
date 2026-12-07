import hashlib
import tempfile
import unittest
import wave
from decimal import Decimal
from pathlib import Path

from ue.Tools import sound_manifest


def _fixture(root):
    waves = {}
    for index, codec in enumerate(("pcm", "mp3-decoded"), start=1):
        did = f"0x0A{index:06X}"
        relative = f"sounds/{did[2:]}.wav"
        path = root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        with wave.open(str(path), "wb") as handle:
            handle.setnchannels(1)
            handle.setsampwidth(2)
            handle.setframerate(22050)
            handle.writeframes(b"\x00\x00" * 100)
        exported_hash = hashlib.sha256(path.read_bytes()).hexdigest()
        waves[did] = {
            "did": did,
            "codec": codec,
            "format_tag": 1 if codec == "pcm" else 0x55,
            "channels": 1,
            "sample_rate": 22050,
            "bits_per_sample": 16 if codec == "pcm" else 0,
            "block_align": 2 if codec == "pcm" else 1,
            "avg_bytes_per_sec": 44100 if codec == "pcm" else 2500,
            "header_bytes": 18 if codec == "pcm" else 30,
            "data_bytes": 200,
            "duration_s": float(sound_manifest._rounded_duration(100, 22050)),
            "duration_exact": True,
            "pcm_exported": True,
            "file": relative,
            "sha256": hashlib.sha256(f"source-{index}".encode()).hexdigest(),
            "exported_sha256": exported_hash,
        }
        if codec == "mp3-decoded":
            waves[did]["decoded_sha256"] = exported_hash
            waves[did]["decoded_channels"] = 1
            waves[did]["decoded_sample_rate"] = 22050
            waves[did]["decoded_bits_per_sample"] = 16
            waves[did]["decoded_frames"] = 100
    return {
        "generator": "datpipe",
        "schema_version": 1,
        "source": "client_portal.dat 0x0A Wave records",
        "sounds_dir": "sounds",
        "wave_count": 2,
        "pcm_count": 1,
        "pcm_exported_count": 2,
        "mp3_count": 1,
        "mp3_decoded_count": 1,
        "source_pcm_count": 1,
        "other_codec_count": 0,
        "malformed_header_count": 0,
        "waves": waves,
    }


class SoundManifestTests(unittest.TestCase):
    def test_frozen_manifest_hash_fails_closed(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "sound_manifest.json"
            path.write_bytes(b"canonical")
            expected = hashlib.sha256(b"canonical").hexdigest()
            sound_manifest.require_frozen_sound_manifest(path, expected_sha256=expected)
            path.write_bytes(b"tampered")
            with self.assertRaises(sound_manifest.SoundManifestError):
                sound_manifest.require_frozen_sound_manifest(path, expected_sha256=expected)

    def test_complete_manifest_validates(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            result = sound_manifest.validate_sound_manifest(_fixture(root), root, expected_count=2)
            self.assertEqual([did for did, _ in result], ["0x0A000001", "0x0A000002"])

    def test_identity_path_and_hash_tampering_fail_closed(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            for mutate in (
                    lambda doc: doc["waves"]["0x0A000001"].__setitem__("did", "0x0A000002"),
                    lambda doc: doc["waves"]["0x0A000001"].__setitem__("file", "../escape.wav"),
                    lambda doc: doc["waves"]["0x0A000001"].__setitem__("exported_sha256", "0" * 64),
                    lambda doc: doc["waves"]["0x0A000001"].__setitem__("pcm_exported", 1)):
                document = _fixture(root)
                mutate(document)
                with self.assertRaises(sound_manifest.SoundManifestError):
                    sound_manifest.validate_sound_manifest(document, root, expected_count=2)

    def test_schema_and_decode_counters_fail_closed(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            document = _fixture(root)
            document["schema_version"] = 2
            with self.assertRaises(sound_manifest.SoundManifestError):
                sound_manifest.validate_sound_manifest(document, root, expected_count=2)

    def test_decoded_hash_alias_tampering_fails_closed(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            document = _fixture(root)
            document["waves"]["0x0A000002"]["decoded_sha256"] = "0" * 64
            with self.assertRaises(sound_manifest.SoundManifestError):
                sound_manifest.validate_sound_manifest(document, root, expected_count=2)

    def test_codec_tag_and_negative_counter_tampering_fails_closed(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            document = _fixture(root)
            document["waves"]["0x0A000002"]["format_tag"] = 1
            with self.assertRaises(sound_manifest.SoundManifestError):
                sound_manifest.validate_sound_manifest(document, root, expected_count=2)

            document = _fixture(root)
            document["mp3_count"] = -1
            document["pcm_count"] = 3
            document["mp3_decoded_count"] = -1
            with self.assertRaises(sound_manifest.SoundManifestError):
                sound_manifest.validate_sound_manifest(document, root, expected_count=2)

    def test_duration_tampering_fails_closed(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            document = _fixture(root)
            document["waves"]["0x0A000001"]["duration_s"] = 99.0
            with self.assertRaises(sound_manifest.SoundManifestError):
                sound_manifest.validate_sound_manifest(document, root, expected_count=2)

    def test_duration_uses_exact_decimal_half_even_rounding(self):
        self.assertEqual(sound_manifest._rounded_duration(3662, 8000), Decimal("0.4578"))
        self.assertEqual(sound_manifest._rounded_duration(65802, 8000), Decimal("8.2252"))

    def test_decoded_fields_fail_closed(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            document = _fixture(root)
            document["waves"]["0x0A000001"]["decoded_sha256"] = (
                document["waves"]["0x0A000001"]["exported_sha256"])
            with self.assertRaises(sound_manifest.SoundManifestError):
                sound_manifest.validate_sound_manifest(document, root, expected_count=2)

    def test_source_metadata_fields_fail_closed(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            for mutate in (
                    lambda doc: doc.__setitem__("source_pcm_count", True),
                    lambda doc: doc["waves"]["0x0A000001"].__setitem__(
                        "avg_bytes_per_sec", "bad"),
                    lambda doc: doc["waves"]["0x0A000001"].__setitem__("header_bytes", -1),
                    lambda doc: doc["waves"]["0x0A000001"].__setitem__("block_align", 1),
                    lambda doc: doc["waves"]["0x0A000001"].__setitem__("data_bytes", 201),
                    lambda doc: doc["waves"]["0x0A000002"].__setitem__("channels", 999)):
                document = _fixture(root)
                mutate(document)
                with self.assertRaises(sound_manifest.SoundManifestError):
                    sound_manifest.validate_sound_manifest(document, root, expected_count=2)

            document = _fixture(root)
            document["mp3_decoded_count"] = 0
            with self.assertRaises(sound_manifest.SoundManifestError):
                sound_manifest.validate_sound_manifest(document, root, expected_count=2)


if __name__ == "__main__":
    unittest.main()
