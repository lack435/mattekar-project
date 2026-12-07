"""Select expensive CI jobs from the complete PR or push diff."""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import re
import urllib.error
import urllib.request


JOBS = ("biome", "windows", "terrain", "activation")
TERRAIN = re.compile(
    r"datpipe/Terrain.*\.cs|datpipe/.*[Tt]errain|ue/Tools/import_assets\.py|"
    r"ue/Tools/terrain_visual_capture\.py|AcWorldStreamer.*\.(cpp|h)|"
    r"AcFrameMath\.h|AcTerrainMath\.h|^tools/terrain_conformance/.*\.(py|json)$|"
    r"^tests/terrain/.*\.(py|cpp|txt|json|ps1)$"
)
ACTIVATION = re.compile(
    r"datpipe/Exporter\.Skeletal\.cs|AcObjectMirror\.(cpp|h)|"
    r"re/tools/data/setup_motiontable\.world\.json|"
    r"^tools/activation_conformance/.*\.(py|json)$"
)


def select_jobs(paths: list[str]) -> dict[str, bool]:
    selected = dict.fromkeys(JOBS, False)
    for path in paths:
        # Documentation cannot change generated placement or compiled code.
        if Path(path).suffix.lower() in {".md", ".rst"}:
            continue
        selected["windows"] = True
        if path.startswith(".github/workflows/") or path == "tools/ci_changes.py":
            return dict.fromkeys(JOBS, True)
        selected["terrain"] |= bool(TERRAIN.search(path))
        selected["activation"] |= bool(ACTIVATION.search(path))
        # Include the bake's shared codecs, terrain/water readers, catalog and
        # authored inputs. UE runtime-only changes cannot alter this Python bake.
        selected["biome"] |= (
            path.startswith(("tools/biome/", "tools/water/", "tools/rendition/",
                             "tools/terrain_conformance/", "tests/biome/", "tests/water/",
                             "ue/SourceArt/Mattekar/Rendition/Biome/",
                             "ue/SourceArt/Mattekar/Rendition/WorldArt/"))
            or path.startswith(("tools/harness/test_biome", "tools/harness/test_desert"))
            or path in {"tools/harness/slow_tests.py", "tools/harness/__init__.py",
                        "tools/harness/biome_production_fixtures.py",
                        "ue/Tools/manifest_io.py"}
            or path.startswith(("datpipe/Biome", "datpipe/Terrain", "datpipe/Water"))
        )
    return selected


# The compare API lists at most this many files; a longer list is incomplete.
COMPARE_FILE_LIMIT = 300


def github_get(path: str, token: str) -> dict:
    request = urllib.request.Request(
        f"https://api.github.com/repos/{path}",
        headers={"Accept": "application/vnd.github+json", "Authorization": f"Bearer {token}",
                 "X-GitHub-Api-Version": "2022-11-28"})
    with urllib.request.urlopen(request, timeout=60) as response:
        return json.load(response)


def compare(repository: str, base: str, head: str, token: str) -> dict:
    """GitHub's merge-base compare of base...head: the PR diff, with no clone needed."""
    return github_get(f"{repository}/compare/{base}...{head}", token)


def last_successful_push(repository: str, workflow: str, branch: str, token: str) -> str:
    """The commit of the workflow's newest successful push run on the branch.

    A newer push to main cancels the run before it, so a push's own range (before..sha) would
    leave the cancelled run's changes ungated; diffing from the last green run covers them.
    """
    runs = github_get(
        f"{repository}/actions/workflows/{workflow}/runs"
        f"?branch={branch}&event=push&status=success&per_page=1", token)["workflow_runs"]
    if not runs:
        raise ValueError(f"no successful push run of {workflow} on {branch}")
    return runs[0]["head_sha"]


def branch_tip(repository: str, branch: str, token: str) -> str:
    """The branch's current commit. GitHub can admit an older push's run to the concurrency
    group after a newer one, which it then cancels, so a push run tests the tip rather than
    its own event commit."""
    return github_get(f"{repository}/git/ref/heads/{branch}", token)["object"]["sha"]


def tested_record_name(tree: str, parent: str) -> str:
    """The artifact a PR run uploads to say it tested `tree` as one commit on top of `parent`."""
    return f"ci-tested-{tree}-on-{parent}"


def pull_request_record(repository: str, merge_commit: str, token: str) -> str:
    """The record name for a PR run's merge commit: its tree on its first parent (the base)."""
    commit = github_get(f"{repository}/git/commits/{merge_commit}", token)
    return tested_record_name(commit["tree"]["sha"], commit["parents"][0]["sha"])


def tested_by_pull_request(repository: str, workflow: str, base: str, head: str,
                           token: str) -> int | None:
    """The id of a successful PR run of `workflow` that already tested main's tip, if any.

    Only when the tip is one commit on the last green push (`base`) and a PR run tested that
    exact tree on that exact parent: then its gates, selected from the same diff, covered
    everything since the last green push, and the push run only adds its push-only checks.
    A tip with more commits since the last green run (a cancelled push run between) is
    tested in full, since no single PR run saw the combination.
    """
    tip = github_get(f"{repository}/git/commits/{head}", token)
    if [parent["sha"] for parent in tip["parents"]] != [base]:
        return None
    name = tested_record_name(tip["tree"]["sha"], base)
    artifacts = github_get(f"{repository}/actions/artifacts?name={name}&per_page=100",
                           token)["artifacts"]
    for artifact in artifacts:
        run_id = artifact["workflow_run"]["id"]
        run = github_get(f"{repository}/actions/runs/{run_id}", token)
        # A fork's run could upload any name, so only this repository's own branches count.
        if (run["event"] == "pull_request" and run["conclusion"] == "success"
                and run["path"] == f".github/workflows/{workflow}"
                and run["head_repository"]["full_name"] == repository):
            return run_id
    return None


def changed_paths(comparison: dict, *, pull_request: bool) -> list[str]:
    # A push must fast-forward: the merge-base diff would miss what the old tip changed and
    # the new one dropped.
    if not pull_request and comparison["status"] not in {"ahead", "identical"}:
        raise ValueError(f"push is {comparison['status']}, not a fast-forward; run all gates")
    files = comparison.get("files", [])
    if len(files) >= COMPARE_FILE_LIMIT:
        raise ValueError(f"compare lists {len(files)} files and may be truncated; run all gates")
    paths = []
    for entry in files:
        paths.append(entry["filename"])
        # Both paths of a rename, so a moved dependency still selects its gate.
        if entry.get("previous_filename"):
            paths.append(entry["previous_filename"])
    return paths


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repository", required=True, help="owner/name")
    parser.add_argument("--base", default="")
    parser.add_argument("--head", required=True)
    parser.add_argument("--pull-request", action="store_true")
    parser.add_argument("--since-last-success", metavar="WORKFLOW",
                        help="use the workflow's last successful push run on --branch as the base")
    parser.add_argument("--branch", default="main")
    parser.add_argument("--merge-commit", default="",
                        help="a PR run's merge commit, to name the record of the tree it tests")
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    # The commit downstream jobs check out; empty keeps the event's own commit.
    checkout = ""
    # A push the PR run already tested skips the gates; push-only checks still run.
    tested = False
    record = ""
    # Whether the change list is known: only then can a PR run's record stand in for the gates.
    complete = False
    token = os.environ.get("GITHUB_TOKEN", "")
    base, head = args.base, args.head
    try:
        if not token:
            raise ValueError("GITHUB_TOKEN is not set")
        if args.since_last_success:
            # Resolve the tip first, so it is tested even if the base lookup fails.
            head = checkout = branch_tip(args.repository, args.branch, token)
            print(f"Testing {args.branch} at {head} (this run's push: {args.head})")
            base = last_successful_push(args.repository, args.since_last_success, args.branch,
                                        token)
            print(f"Base: last successful push run at {base}")
        if not base or set(base) == {"0"}:
            raise ValueError("No usable base revision; run all gates")
        comparison = compare(args.repository, base, head, token)
        paths = changed_paths(comparison, pull_request=args.pull_request)
        jobs = select_jobs(paths)
        complete = True
        print("Changed paths:", *paths, sep="\n")
    except (ValueError, KeyError, OSError, urllib.error.URLError) as error:
        print(f"Cannot determine complete change: {error}; running all gates")
        jobs = dict.fromkeys(JOBS, True)
    # The Windows-only telemetry never runs on a PR, so a tested push still needs it.
    telemetry = jobs["windows"]
    try:
        if args.merge_commit and token:
            record = pull_request_record(args.repository, args.merge_commit, token)
        elif args.since_last_success and complete:
            run = tested_by_pull_request(args.repository, args.since_last_success, base, head,
                                         token)
            if run:
                print(f"PR run {run} already tested {head}'s tree on {base}; skipping the gates")
                tested = True
                jobs = dict.fromkeys(JOBS, False)
    except (ValueError, KeyError, IndexError, OSError, urllib.error.URLError) as error:
        print(f"Cannot look up the tested-tree record: {error}")
    lines = "".join(f"{name}={str(enabled).lower()}\n" for name, enabled in jobs.items())
    lines += f"telemetry={str(telemetry).lower()}\ntested={str(tested).lower()}\n"
    lines += f"record={record}\nsha={checkout}\n"
    print(lines, end="")
    with args.output.open("a", encoding="utf-8") as output:
        output.write(lines)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
