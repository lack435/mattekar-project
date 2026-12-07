# Client link-status telemetry

ADR 0039 connection, loss, and ping telemetry (`bridge/src/link_status.cpp`).
Addresses are module-relative RVAs; the bridge resolves them from the loaded module.

## Owners and functions

| Owner/function | RVA or offset | Meaning |
|---|---:|---|
| `Client::GetInstance` | `0x0114C0` | Returns the process-global `Client*` |
| `Client::LinkStatusHolder` | `Client + 0x28` | Embedded retained link owner (the same holder the retail HUD and `CPlayerSystem` use) |
| `LinkStatusHolder::GetPacketLossPercentage` | `0x0116D0` | Returns the retained normalized loss ratio |
| `LinkStatusHolder::GetConnectionStatus` | `0x0116E0` | Connected bit plus seconds since current-server heartbeat |
| `CM_Character::Event_RequestPing` | `0x2A27C0` | `__cdecl`; sends native opcode `0x1E9` through the existing game connection |
| `ClientUISystem::Handle_Character::ReturnPing` | `0x164E30` | thiscall, no stack arguments (`call; xor eax,eax; ret`); receives response opcode `0x1EA` and emits the retail Ping notice |

`LinkStatusHolder::m_eLinkState` is at holder offset `0x08` and uses the
`LinkStatus` values 0 through 4 (`Connected == 3`). The retained heartbeat
timestamp is at `0x10`; prefer the client function over duplicating the
client-time subtraction.

## Packet loss is a ratio

The getter is exactly `fld dword ptr [ecx+0x1c]; ret`. The upstream average is
`2 * (NAKs + retransmits) / (received + sent)`, a normalized ratio, not a 0-100
percentage; the bridge converts it to parts per million for the IPC contract.

## Ping

Request from the client UI (EndScene) thread and time the matching `ReturnPing`
hook; no second socket or UE timing source is used.

## Scope

Published: connection state, heartbeat age, the client-owned packet-loss
fraction, native ping round-trip milliseconds, and measurement age. There is no
separate loss counter, bandwidth estimate, or network optimization signal.

## Native backend (#5677)

The native session has no retail client to sample. Its transport thread fills the same
`AcLinkStatusSnapshot` (`FAcNativeLinkStatusTracker`, `AcClientNative/Private/AcNativeLinkStatus.h`)
from counters the native transport keeps, and the reader's native branch applies the same
validation, so `UAcLinkStatusDomain` and its 5 s staleness rule are unchanged:

| Field | Native source |
|---|---|
| `connection_state` | Transport state: `Idle` 0, `AwaitingConnect`/`AwaitingConfirmation` 2, `Connected` 3 (`CONNECTED`), `Closed`/`TimedOut`/`Refused`/`PeerReplaced` 4 |
| `heartbeat_age_ms` | Time since the last accepted packet (receive result `Accepted` or `Confirmed`). Retail stamps its heartbeat at most every 2 s while traffic flows (`ClientNet::ProcessConnection`); the native age is the same "time since we heard the server" without the 2 s grid, so it reads up to 2 s younger |
| `latency_ms`, `sample_age_ms` | The transport's echo round trip (TimeSync/EchoRequest about every 3 s), less the server's holding time when that is valid, else the raw elapsed time. `LATENCY_VALID` while the last echo is at most 10 s old (three missed probes). This is a network round trip, not retail's game-level `0x1E9`/`0x1EA` ping |
| `packet_loss_ppm` | Never valid: the native transport counts no NAKs, retransmits, or sent/received packets |
| `PING_PENDING` | Never set: the native session sends no game-level ping |

Published only while the session is in world, about once a second and at once when the flags or
the state change; `generation` is a process-unique revision and `bridge_epoch` is 1. Leaving the
connected state forgets the heartbeat and the latency, so a reconnect starts fresh. The native
transport times out after 140 s of silence; the HUD's red band at 20 s still shows the silence.
