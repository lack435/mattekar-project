"""The stack lifecycle without the optional frida action layer (a checkout without mcp/):
there is no gate to lift and no quarantine to clear, so neither is a failure."""

import os
import sys
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "stack"))


@unittest.skipUnless(os.name == "nt", "stack_tools loads Win32 DLLs at import")
class FridaOptionalTests(unittest.TestCase):
    def test_rebuild_gate_and_quarantine_succeed_without_frida_actions(self):
        import stack_tools
        with mock.patch.dict(sys.modules, {"frida_actions": None}):  # import raises
            self.assertTrue(stack_tools._begin_frida_rebuild()["clean"])
            self.assertTrue(stack_tools._end_frida_rebuild()["ok"])
            self.assertTrue(stack_tools._clear_frida_quarantine()["ok"])


if __name__ == "__main__":
    unittest.main()
