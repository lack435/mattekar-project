"""Which client's bridge section the stack tools read when several run on one machine (#4238):
instance 0 (the plain names) unless AC_BRIDGE_INSTANCE names another, whose section and input
mutex carry '.i<n>'."""

import os
import sys
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "stack"))

import ac_preworld  # noqa: E402
import checkout_settings  # noqa: E402
import protocol_layout  # noqa: E402
import win32_support  # noqa: E402


class InstanceNameTests(unittest.TestCase):
    def leaf_matches(self, leaf):
        return bool(win32_support._section_leaf_re().match(leaf))

    def test_instance_zero_reads_only_the_plain_section(self):
        # Hermetic: the checkout running the test may configure its own BridgeInstance.
        with mock.patch.dict(os.environ, {}, clear=False), \
                mock.patch.object(checkout_settings, "configured_bridge_instance", return_value=None):
            os.environ.pop(protocol_layout.INSTANCE_ENV, None)
            self.assertEqual(protocol_layout.instance_suffix(), "")
            self.assertTrue(self.leaf_matches("AC1Bridge.State.v161"))
            self.assertFalse(self.leaf_matches("AC1Bridge.State.v161.i1"))
        with mock.patch.dict(os.environ, {protocol_layout.INSTANCE_ENV: "0"}):
            self.assertEqual(protocol_layout.instance_suffix(), "")

    def test_a_named_instance_reads_only_its_own_section(self):
        with mock.patch.dict(os.environ, {protocol_layout.INSTANCE_ENV: "2"}):
            self.assertEqual(protocol_layout.instance_suffix(), ".i2")
            self.assertTrue(self.leaf_matches("AC1Bridge.State.v161.i2"))
            self.assertFalse(self.leaf_matches("AC1Bridge.State.v161"))
            self.assertFalse(self.leaf_matches("AC1Bridge.State.v161.i12"))

    def test_a_value_the_bridge_refuses_is_an_error(self):
        for bad in ("16", "-1", "01", "x", " 1"):
            with mock.patch.dict(os.environ, {protocol_layout.INSTANCE_ENV: bad}):
                with self.assertRaises(ValueError):
                    protocol_layout.instance_suffix()

    def test_the_input_mutex_follows_its_section(self):
        self.assertEqual(ac_preworld._preworld_mutex_name("Global\\AC1Bridge.State.v161"),
                         "Global\\AC1Bridge.InputMutex")
        self.assertEqual(ac_preworld._preworld_mutex_name("Local\\AC1Bridge.State.v161.i3"),
                         "Local\\AC1Bridge.InputMutex.i3")


if __name__ == "__main__":
    unittest.main()
