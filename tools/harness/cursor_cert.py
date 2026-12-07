"""ADR 0024 cursor-conformance journal codec and evaluator (offline) -- facade.

This mirrors the AC_CURSOR_CERT_* ABI in shared/include/ac_bridge_protocol.h. It
encodes and decodes the runner-created certification journal, merges the
per-producer rings into one ordered per-generation trace, and evaluates that
trace against the issue #453 conformance rules, returning the earliest failing
authority boundary.

The journal is diagnostic-only: nothing here selects a cursor, mutates a lease,
or advances any production decision. C0 uses this module entirely offline --
authored fixtures stand in for the live producers -- so a known-bad trace fails
at the correct boundary and the matching known-good trace passes before any live
process opens the mapping.

Ordering rule proven by the evaluator: a defect fails at its earliest boundary,
NONE (journal integrity) < CLIENT < BRIDGE < UE < WIN32 < OWNERSHIP < INPUT.

The implementation is split across cursor_cert_model (ABI codec + dataclasses),
cursor_cert_ab (A/B observations and equivalence), cursor_cert_eval (the evaluator
core and small phases), and cursor_cert_eval_{semantic,cursor,boundary,win32} segment
modules. This facade keeps
the `cursor_cert` name and re-exports every symbol so callers read `cc.<symbol>`
unchanged.
"""

from __future__ import annotations

import json
import os
import sys
import xml.sax.saxutils as _xml
from pathlib import Path
from typing import Iterable

# cursor_cert is a thin facade: cursor_cert_model owns the ABI and journal/cost
# helpers and re-exports cursor_cert_ab's A/B helpers. cursor_cert_eval owns the
# evaluator. Every model symbol is re-exported for existing `cc.<symbol>` callers.
_HARNESS_DIR = os.path.dirname(os.path.abspath(__file__))
if _HARNESS_DIR not in sys.path:
    sys.path.insert(0, _HARNESS_DIR)

try:  # package import (tools.harness.cursor_cert) or flat/file-path load
    from .cursor_cert_model import *  # noqa: F401,F403
    from .cursor_cert_model import (  # noqa: F401
        _load_cursor_artwork_oracles,
        _CATALOG_ROLE,
        _EVENT_FORMAT,
        _CONTROL_FORMAT,
        _RING_HEADER_FORMAT,
        _COST_FORMAT,
        _EVENT_FIELDS,
        _COST_P95_FIRST_OVER_BUCKET,
        _COST_OUTLIER_BUCKET,
        _cost_p95_ceiling_ns,
        _ab_obs_to_dict,
        _require_control,
        _BRIDGE_PRODUCERS,
        _CORRELATED_BOUNDARIES,
        _validate_event_shape,
        _interval,
    )
except ImportError:  # pragma: no cover - flat import fallback
    from cursor_cert_model import *  # type: ignore[no-redef]  # noqa: F401,F403
    from cursor_cert_model import (  # type: ignore[no-redef]  # noqa: F401
        _load_cursor_artwork_oracles,
        _CATALOG_ROLE,
        _EVENT_FORMAT,
        _CONTROL_FORMAT,
        _RING_HEADER_FORMAT,
        _COST_FORMAT,
        _EVENT_FIELDS,
        _COST_P95_FIRST_OVER_BUCKET,
        _COST_OUTLIER_BUCKET,
        _cost_p95_ceiling_ns,
        _ab_obs_to_dict,
        _require_control,
        _BRIDGE_PRODUCERS,
        _CORRELATED_BOUNDARIES,
        _validate_event_shape,
        _interval,
    )


try:  # the evaluator lives in cursor_cert_eval + segment modules
    from .cursor_cert_eval import evaluate, evaluate_journal  # noqa: F401
except ImportError:  # pragma: no cover
    from cursor_cert_eval import evaluate, evaluate_journal  # noqa: F401


def results_to_json(results: Iterable[Result]) -> str:
    results = list(results)
    payload = {
        "schema": "mattekar.cursor-cert.result.v1",
        "protocol_version": CERT_PROTOCOL_VERSION,
        "passed": all(r.passed for r in results),
        "scenarios": [r.to_dict() for r in results],
    }
    return json.dumps(payload, indent=2, sort_keys=True)


def results_to_junit(results: Iterable[Result], suite: str = "cursor-cert") -> str:
    results = list(results)
    failures = sum(0 if r.passed else 1 for r in results)
    lines = ['<?xml version="1.0" encoding="UTF-8"?>']
    lines.append(
        f'<testsuite name="{_xml.quoteattr(suite)[1:-1]}" '
        f'tests="{len(results)}" failures="{failures}">'
    )
    for r in results:
        case = _xml.quoteattr(r.name or f"scenario-{r.scenario_id}")[1:-1]
        if r.passed:
            lines.append(f'  <testcase name="{case}" classname="{suite}"/>')
        else:
            msg = _xml.quoteattr(f"[{r.boundary_name}] {r.reason}")
            lines.append(f'  <testcase name="{case}" classname="{suite}">')
            lines.append(f'    <failure message={msg}></failure>')
            lines.append("  </testcase>")
    lines.append("</testsuite>")
    return "\n".join(lines) + "\n"


def write_results(results: Iterable[Result], json_path: Path, junit_path: Path) -> None:
    results = list(results)
    json_path.write_text(results_to_json(results), encoding="ascii")
    junit_path.write_text(results_to_junit(results), encoding="ascii")
