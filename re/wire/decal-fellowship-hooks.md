# Decal Fellowship hooks

Installed Mag-Tools references IACHooks.FellowshipRecruit, FellowshipSetOpen,
FellowshipQuit and FellowshipDisband. GrantLeader and Dismiss are outside this
slice: the installed-plugin MemberRef audit found no caller for those methods.

## Retail SDK dispatch and failure

The native Decal.dll 2.9.8.3 implementations have these policies:

| Method | Client request | Argument policy |
|---|---|---|
| Recruit | 0x00A5 | Calls IsValidObject on the explicit IID; sends only for a known object. It does not test fellowship membership or leadership. |
| SetOpen | 0x0291 | Sends 1 only when the VARIANT_BOOL equals VARIANT_TRUE (-1); other values send 0. |
| Quit | 0x00A3 | Sends 0 directly, without the ordinary UI's leader reassignment. |
| Disband | 0x00A3 | Sends 1 directly. |

The public COM vtables identify Quit at DLL RVA 0x245A0, Disband at 0x24580,
SetOpen at 0x245C0 and Recruit at 0x24600. Their callback slots are RVAs
0x45A00, 0x45A04 and 0x45A0C, respectively (Quit and Disband share a slot).
One passive live read resolved those slots directly to acclient.exe RVAs
0x2A7140, 0x2A6FA0 and 0x2A7210, with prologues matching the on-disk client.
The object-lookup callback at DLL RVA 0x45A68 resolved to client RVA 0x1583F0.

The client senders are cdecl and finish with plain ret. The SDK wrappers push
their argument and call the callback without restoring that argument word
before their own ret 4 or ret 8. This unbalanced stack explains why the typed
stock calls did not return normally. On generated hidden sim-only stock:

- Quit while initially solo emitted F7B1/0x00A3 with value 0, but never returned
  an HRESULT. The process later exited with an unhandled CLR exception.
- A bounded retry created and verified a fresh one-member fellowship.
  SetOpen(VARIANT_FALSE) emitted F7B1/0x0291 with value 0 and likewise did not
  return; the initially responsive client later exited with a CLR exception.

No Recruit, invitation or consent was attempted after those failures. No
further mutating stock SDK sweep was run. The generated solo group and original
pose were subsequently restored through the established client path; that
cleanup reached the roster and closed normally. Captures, authored readers
and the passive ABI report remain local in out/decal-fellowship in the
measuring checkout. Recruit, Disband and true openness policy above are from
native retail-code inspection and the established [social codec](social-actions.md),
not successful live SDK returns.

## Native route

Action protocol v21 appends FellowshipRecruit (38), FellowshipSetOpen (39),
FellowshipQuit (40) and FellowshipDisband (41) after v20's DropItem. The request
remains 48 bytes. Rebuild the matching x86 host and editor after syncing.

Recruit carries the explicit target IID in First. The native worker sends
only for an object in the current world, mirroring IsValidObject. SetOpen
carries canonical 0 or 1 in First, using the SDK's exact VARIANT_TRUE test in
the host. Quit and Disband have no arguments. Every other argument word is
zero. Malformed requests retain an error; an unknown recruit target is a
refusal with no packet and uses the existing retail-request S_OK normalization.

The session uses the ordinary social encoder and game-action sequence and
acknowledges local dispatch immediately, without waiting for a server ACK.
Native returns normally instead of reproducing the retail stack defect.
Only incoming social events change the roster, leader and openness; requests
do not predict those values or create membership. The ordinary UI retains its
selection, membership, leadership and leader-handoff planner.

The native public-SDK check returned S_OK for all four hooks (six calls): solo
Quit, three openness values, solo Disband and Recruit of the resolved generated
partner. Server updates confirmed false/true/false openness and solo disband.
The Recruit packet named the intended partner, but the server reported that
the recipient was not accepting Fellowship requests. Consent and two-member
Quit therefore remain unqualified by this control. The first leg ended its
bounded partner wait before the partner was ready; the continuation recorded
that server refusal. Both legs cleared their generated groups and restored the
original pose before server-confirmed logoff and normal close. Native wire
validation covered the six SDK sends and two ordinary cleanup disbands.
