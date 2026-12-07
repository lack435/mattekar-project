# UtilityBelt 0.2.7 sidecar startup dependencies

An offline audit of the installed UtilityBelt 0.2.7 network filter ran
in two x86 sidecar processes. The compatibility goal is to keep the
installed plugin unchanged. These notes describe the call sites and
data it needs.

## Observed writes and protection calls

The strict run started with the whole retail range (0x00400000 through
0x008FFFFF) no-access. The second run put five confirmation call bytes at
0x006A3C25 and a synthetic pointer in the Client singleton slot. Only the
fixture changed those two pages from no-access to read-only before CLR
startup. The pointed-to page stayed no-access to identify attempted field reads.
The regular sidecar retains its original guard.

CDB recorded VirtualProtect, VirtualProtectEx, NtProtectVirtualMemory and
NtWriteVirtualMemory calls with destinations in the range. Hardware write
breakpoints covered the three destination addresses below. Each watched store
wrote four bytes. The debugger saw no NtWriteVirtualMemory call into
the range and no module load named for Detours or MinHook. The helper's
[published patch code](https://gitlab.com/utilitybelt/utilitybelt.helper/-/blob/308fa7f93e8c7c67c1de94a5c80746e77747a2b4/P.cs#L289)
uses a direct store between two VirtualProtectEx calls.

| Run and phase | Write VA | Value | VirtualProtectEx transitions |
| --- | --- | --- | --- |
| Both, startup | 0x00439381 | Zero | 0x40, then 0x01 |
| Both, startup | 0x0043938B | Zero | 0x40, then 0x01 |
| Seeded, startup | 0x006A3C26 | Displacement to installed delegate | 0x40, then 0x02 |
| Seeded, shutdown | 0x006A3C26 | Original displacement | 0x40, then 0x02 |

The first two are the minimum-width and minimum-height fields in the helper's
[startup routine](https://gitlab.com/utilitybelt/utilitybelt.helper/-/blob/308fa7f93e8c7c67c1de94a5c80746e77747a2b4/Core.cs#L40).
The strict run faulted reading the confirmation opcode at 0x006A3C25.
The seeded run installed the confirmation hook and next faulted reading
0x00564E27, the vendor-close call site. Its five-byte retail instruction
calls CM_Vendor::SendNotice_CloseVendor at 0x006AB1D0. No write at that
site was observed. This is startup and shutdown coverage. The shim did
not receive or invoke an in-world event.

## Confirmation behavior

The instruction at 0x006A3C25 is the CALL rel32 in
CM_Character::DispatchUI_ConfirmationRequest that calls
ClientUISystem::Handle_Character__ConfirmationRequest at 0x00564E40.
The helper validates the direct-call opcode
and resolved target, then replaces the four-byte operand at 0x006A3C26 with
a displacement to its managed delegate. The observed replacement points to
0x05741ED6 in this process. Its address changes across runs. Shutdown
restores the original operand. See the
[retail dispatch and response seams](server-dialogs.md) and the
[published helper addresses and ABI](https://gitlab.com/utilitybelt/utilitybelt.helper/-/blob/308fa7f93e8c7c67c1de94a5c80746e77747a2b4/P.cs#L124).

The [confirmation handler](https://gitlab.com/utilitybelt/utilitybelt.helper/-/blob/308fa7f93e8c7c67c1de94a5c80746e77747a2b4/ConfirmationRequest.cs)
raises an event with confirmation type and prompt text. If a subscriber
chooses yes or no, the helper suppresses the window and sends the decision
with the original context on a render-frame callback after 250 ms. The
negative path also decrements a client busy counter. An unanswered request
continues to the original handler. UtilityBelt 0.2.7 uses this for
[PrepClick](https://gitlab.com/utilitybelt/utilitybelt.gitlab.io/-/blob/6edb6c083c26c8c46afe1bcd6adfd50ea12bdc86/UtilityBelt/Tools/PrepClick.cs#L82),
[a tinker confirmation](https://gitlab.com/utilitybelt/utilitybelt.gitlab.io/-/blob/6edb6c083c26c8c46afe1bcd6adfd50ea12bdc86/UtilityBelt/Lib/Tinker/TinkerJob.cs#L225),
and [professor prompts](https://gitlab.com/utilitybelt/utilitybelt.gitlab.io/-/blob/6edb6c083c26c8c46afe1bcd6adfd50ea12bdc86/UtilityBelt/Tools/Professors.cs#L112).

A future x86 sidecar can expose the call-site record and a sidecar-owned
fallback at its expected target. When the native core receives a 0x0274
confirmation, the sidecar would invoke the registered delegate with the
three x86 stack arguments (type, context and a compatible narrow
PStringBase buffer). Retail passes ClientUISystem in ECX and cleans up
with ret 0x0C. The managed stdcall delegate accepts the same stack
layout and ignores ECX. The published helper calls 0x00564E40 with that
same stdcall signature when forwarding an unanswered prompt. The
sidecar fallback should accept both call paths with the shared stack
layout and use sidecar-owned state to present the normal prompt.
[Retail stack contract](crafting-salvaging-tinkering.md#client-seams)
and [helper forwarding signature](https://gitlab.com/utilitybelt/utilitybelt.helper/-/blob/308fa7f93e8c7c67c1de94a5c80746e77747a2b4/P.cs#L124).

The existing plugin's response call at 0x006A2030 would go to a
sidecar-owned cdecl entry point that hands the reply back to the
authoritative native core. Preserve frame-callback timing and the
busy-counter behavior. Tie each reply to the still-pending type,
context and session, and clear a pending reply on server
ConfirmationDone (0x0276). This requires a synthetic fixture for the
unanswered, yes and no paths including a stale request. Both the vendor hook and the later startup hooks need
their own audits before the full plugin path is supported.

## Client singleton reads

The slot at 0x008379E4 holds the 32-bit Client::m_instance pointer.
The strict run saw three direct reads of the slot by the plugin. With a synthetic pointer value of 0x008C0000 in the seeded run,
the reads faulted at 0x008C00A8 once and 0x008C00B0 twice. The helper's
[published accessors](https://gitlab.com/utilitybelt/utilitybelt.helper/-/blob/308fa7f93e8c7c67c1de94a5c80746e77747a2b4/Core.cs)
identify +0xA8 as the wide world-name string and +0xB0 as a pointer
whose +0x98 field leads to persistent UI data. The fixture blocked the first
read of that pointer chain. The source also defines +0x74 for
the account name, +0x8C for the server address and +0x100 for the
network object. Those fields were outside the observed startup reads.
See the [Client global map](../chorizite/player-client.md#globals).

Give the plugin a sidecar-owned Client projection with the observed fields,
backed by accepted native session metadata and the relevant UI model.
Any deeper UI records should be derived from the helper's consumers and
verified independently. The audit used local synthetic memory and observed
behavior along with published source. No plugin or retail binary is included.

The [sidecar allowlist](utilitybelt-compatibility.md) records the later
startup sites and the approved run-time data ranges.
