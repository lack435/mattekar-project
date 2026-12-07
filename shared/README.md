# shared/

The IPC contract -- the spine of the project. [`include/ac_bridge_protocol.h`](include/ac_bridge_protocol.h)
defines the shared-memory layout that the bridge DLL (x86 writer), Unreal Engine (x64 reader
and input writer) and the Python stack tools (x64 readers) all agree on. Its header comment is
the authoritative description; `AC_BRIDGE_PROTOCOL_VERSION` there is the live version.

## Rules

- **Fixed-width types only** (`uint32_t`, `float`, ...). No pointers, no `size_t`, nothing
  whose size differs between 32- and 64-bit.
- **Natural alignment, identical on x86 and x64** (no `#pragma pack`), with every struct size
  `static_assert`ed.
- **Additive, versioned changes only.** Any layout change bumps `AC_BRIDGE_PROTOCOL_VERSION`
  and never repurposes a field. The section name embeds the version
  (`Global\AC1Bridge.State.v<N>`, falling back to `Local\` when the client cannot create a
  global object), so a writer and reader on different versions simply do not find each
  other: both sides must be rebuilt, and the Python mirror (`stack/protocol_layout.py`)
  updated. A bump with no layout change edits four lines: the `#define` here,
  `LAYOUT_VERSION` in `stack/protocol_layout.py` (every Python reader takes the version
  from it; the harness mirror-checks the two), and the `protocol_version` field of
  `tools/harness/fixtures/synthetic-original-view.json` and `lighting-baseline.json`, which
  refuse to replay against another version.
- **One channel per client.** With several clients on one machine (#4238) each bridge owns an
  instance: instance 0 uses the names above, instance n appends `.i<n>` to the section, the
  input mutex and the legacy-frame section (`AcBridge_InstanceName`). The host hands the
  instance to the client and UE in `AC_BRIDGE_INSTANCE`; the layout is the same for every one.

## Sync model

**Double buffer plus per-buffer seqlock.** The region holds a control block and two frame
buffers. The single writer fills the back buffer and atomically flips
`control.active_index`; readers copy the active buffer, so they are wait-free in the common
case. The per-buffer `header.seq` (odd = write in progress) catches the rare reader that is
lapped; it then retries. Use the `AcBridge_*` inline helpers, which carry the memory
barriers -- never hand-roll the sequence/flip dance. Independent channels (vitals,
inventory, pre-world, magic, ...) follow the same begin/end seqlock pattern.

**Reader -> client requests.** `AcInput` and the request channels carry intent from UE to
the bridge, which applies it through the client's own functions. UE takes the named input
mutex around each publication (an exclusive harness writer holds it for its whole run), and
a `seq` heartbeat lets the bridge release held motion when the writer goes stale. One-shot
requests (emotes, spell select/cast, combat power, ...) are a payload plus a counter: the
bridge latches the counter at attach, acts once per new value, and never retries. The spell
request pairs are published and read as aligned 64-bit values so payload and sequence
cannot tear across processes. Semantic operations (inventory, pre-world, actions) go through dedicated
mailboxes with immutable terminal results.

## Other headers

`include/` also holds portable policy shared by the bridge, UE and tests: animation
(`ac_animation_policy.h`), writer liveness (`ac_bridge_writer_liveness.h`), cursor
certification (`ac_cursor_cert_producer.h`, `ac_cursor_fingerprint.h`), journal strings
(`ac_journal_policy.h`), and Original View frames and input (`ac_legacy_frame_policy.h`,
`ac_legacy_input_policy.h`). `ac_lobby_link.h` is not shared memory. It is the frame format of
the named pipe between `MattekarHost.exe` and UE in lobby mode (ADR 0054).

## Tests

`tests/contract_assert.cpp` compiles the contract for both architectures, which fires every
layout `static_assert`; CI builds it x86 and x64 with
`cl /std:c++17 /EHsc /W4 /WX /I shared\include shared\tests\contract_assert.cpp`.
`tests/cursor_fingerprint_test.cpp` checks the cursor hash against its known vector.
