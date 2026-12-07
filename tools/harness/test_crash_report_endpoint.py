"""Mirror check: the game and the host send crash reports to the same Sentry project.

The game's Crash Reporter reads its endpoint from ue/Config/DefaultEngine.ini
[CrashReportClient] DataRouterUrl; the host's legacy-client reports use the constants in
bridge/tools/crash_report.h. Both are hand-maintained, so this parses each side and compares
the ingest host, project id and public key.
"""
from __future__ import annotations

import re
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
ENGINE_INI = REPO / "ue" / "Config" / "DefaultEngine.ini"
CRASH_REPORT_H = REPO / "bridge" / "tools" / "crash_report.h"


def game_endpoint() -> tuple[str, str, str]:
    section = None
    for line in ENGINE_INI.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if line.startswith("["):
            section = line
        elif section == "[CrashReportClient]" and line.startswith("DataRouterUrl="):
            url = line.split("=", 1)[1].strip('"')
            match = re.fullmatch(r"https://([^/]+)/api/(\d+)/unreal/([0-9a-f]+)/", url)
            if not match:
                raise AssertionError(f"unexpected DataRouterUrl {url!r}")
            return match.group(1), match.group(2), match.group(3)
    raise AssertionError("no [CrashReportClient] DataRouterUrl in DefaultEngine.ini")


def host_endpoint() -> tuple[str, str, str]:
    text = CRASH_REPORT_H.read_text(encoding="utf-8")

    def constant(name: str) -> str:
        match = re.search(rf'{name}\[\] = L"([^"]+)";', text)
        if not match:
            raise AssertionError(f"no {name} in crash_report.h")
        return match.group(1)

    return constant("kIngestHost"), constant("kProjectId"), constant("kPublicKey")


class CrashReportEndpointMirror(unittest.TestCase):
    def test_game_and_host_report_to_the_same_project(self):
        self.assertEqual(game_endpoint(), host_endpoint())


if __name__ == "__main__":
    unittest.main()
