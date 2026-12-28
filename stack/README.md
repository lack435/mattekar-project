# stack/ -- live-stack Python library

Python that talks to the running stack: the shared-memory readers
for the bridge protocol, the action and pre-world mailboxes, and the client
lifecycle (build, inject, eject, launch, close). No MCP dependency; stdlib only,
except `picture_compare.py` (numpy and Pillow, from `tools/harness/requirements.txt`).

Consumers:

- the UE editor toolbar (Build/Inject/Eject Bridge, Start/Close AC, render policy,
  Decal) runs `editor_stack_control.py`;
- `re/tools/frida/ac_login.py` enters the world through `ac_preworld.py`;
- `tools/ac_credentials.py` manages login profiles through `credential_store.py`;
- the `ac-bridge` MCP server (`mcp/ac_mcp_server.py`) re-exports these modules as tools.

Modules use flat sibling imports (`import stack_tools`, not `from stack import ...`),
so callers put this directory on `sys.path`, as `mcp/ac_mcp_server.py` does.

| Module | What |
|---|---|
| `protocol_layout.py` | byte layout of `shared/include/ac_bridge_protocol.h`; keep in sync with the header |
| `win32_support.py` | section/mutex handles, process identity |
| `shared_state*.py` | the `STATE` reader singleton and its per-domain snapshots |
| `ac_readers.py` | passive status and channel reads (`status_logic`, `read_pre_world_logic`, ...) |
| `ac_preworld.py` | ADR 0020 pre-world operation mailbox (enter world, character list) |
| `ac_actions.py` | ADR 0043 action mailbox primitive and the ADR 0044 render-policy action |
| `audio_decode.py` | audio control/decode helpers shared by the readers |
| `render_policy.py` | render-policy names and launch environment |
| `credential_store.py` | login profiles; passwords in the Windows Credential Manager (ADR 0019) |
| `bridge_diag.py` | bridge exit reports and diagnostics log |
| `stack_process.py`, `stack_build.py`, `stack_status.py`, `stack_tools.py` | process enumeration, MSBuild, status/preflight, launch/rebuild/restart |
| `stack_cursor_cert.py` | cursor certification runner entry |
| `decal_launch_broker.py` | out-of-job launcher for Decal-at-creation launches |
| `editor_stack_control.py` | JSON CLI behind the UE editor stack toolbar |
| `picture_compare.py` | picture A/B numbers, difference and side-by-side pictures (ac-bridge `compare_pictures`; docs/running-the-stack.md "Comparing two pictures") |
