"""Behavioral coverage for the ASCII guard's fast path and diagnostics."""

import contextlib
import io
from pathlib import Path
import tempfile
import unittest

from tools import check_ascii


class AsciiGuardTests(unittest.TestCase):
    def test_empty_and_all_ascii_characters_pass(self):
        for text in ("", "plain text\r\n", "".join(map(chr, range(128)))):
            with self.subTest(text=text):
                self.assertEqual(check_ascii.scan_text("probe.py", text), [])

    def test_unicode_diagnostics_preserve_lines_and_character_columns(self):
        text = "plain\r\nA\u00e9\U0001f600\n\u0085\u2028\u2029\ufeff\x7f\u0080"
        self.assertEqual(check_ascii.scan_text("probe.py", text), [
            "probe.py:2:2  U+00E9  LATIN SMALL LETTER E WITH ACUTE",
            "probe.py:2:3  U+1F600  GRINNING FACE",
            "probe.py:3:1  U+0085  ?",
            "probe.py:3:2  U+2028  LINE SEPARATOR",
            "probe.py:3:3  U+2029  PARAGRAPH SEPARATOR",
            "probe.py:3:4  U+FEFF  ZERO WIDTH NO-BREAK SPACE",
            "probe.py:3:6  U+0080  ?",
        ])

    def test_vendored_code_and_licence_legal_code_are_out_of_scope(self):
        for path, expected in (("source/recipe.py", True),
                               ("source/LICENSE.txt", True),
                               ("bridge/third_party/minhook/hook.c", False),
                               ("source/audio/Freesound/CC-BY-4.0-LEGALCODE.txt", False),
                               ("docs/legalcode.txt", False),
                               ("tools/legalcode_parser.py", True),
                               ("docs/legalcode-notes.md", True),
                               ("docs/mylegalcode.txt", True)):
            with self.subTest(path=path):
                self.assertEqual(check_ascii.in_scope(path), expected)

    def test_file_check_rejects_unicode_and_invalid_utf8(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "probe.py"
            for content, expected, diagnostic in (
                (b"plain\n", 0, "all ASCII"),
                ("x\u00e9\n".encode("utf-8"), 1, ":1:2  U+00E9"),
                (b"x\xff\n", 1, "non-UTF-8 bytes"),
            ):
                with self.subTest(content=content):
                    path.write_bytes(content)
                    output = io.StringIO()
                    with contextlib.redirect_stdout(output):
                        result = check_ascii.main(["check_ascii", str(path)])
                    self.assertEqual(result, expected)
                    self.assertIn(diagnostic, output.getvalue())


if __name__ == "__main__":
    unittest.main()
