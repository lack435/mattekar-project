"""Windows long paths are advisory during the prerequisite check."""

import unittest
from unittest import mock

from tools import bootstrap


class BootstrapPrerequisiteTests(unittest.TestCase):
    def test_long_paths_warning_does_not_fail_otherwise_ready_prerequisites(self):
        registry = mock.MagicMock()
        with mock.patch.dict("sys.modules", {"winreg": registry}), \
                mock.patch.object(bootstrap.os, "name", "nt"), \
                mock.patch.object(bootstrap.p, "find_msbuild", return_value="msbuild"), \
                mock.patch.object(bootstrap.p, "which", return_value="tool"), \
                mock.patch.object(bootstrap.p, "has_vc_toolset", return_value=True), \
                mock.patch.object(bootstrap, "_has_dotnet10", return_value=True), \
                mock.patch.object(bootstrap.third_party_plugins, "print_status"), \
                mock.patch.object(bootstrap.p, "log"), \
                mock.patch.object(bootstrap.p, "warn") as warn:
            for value in (0, 1, FileNotFoundError(), PermissionError()):
                with self.subTest(value=value):
                    warn.reset_mock()
                    registry.QueryValueEx.side_effect = value if isinstance(value, OSError) else None
                    registry.QueryValueEx.return_value = (value, 4)
                    self.assertTrue(bootstrap.report_prereqs())
                    if value == 1:
                        warn.assert_not_called()
                    else:
                        warn.assert_called_once()
                        command = warn.call_args.args[0]
                        self.assertIn('reg add "HKLM\\SYSTEM\\CurrentControlSet\\Control\\FileSystem"', command)
                        self.assertIn("/v LongPathsEnabled /t REG_DWORD /d 1 /f", command)


if __name__ == "__main__":
    unittest.main()
