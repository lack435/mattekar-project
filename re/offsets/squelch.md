# Squelch profile and actions (2015 client)

ADR 0034's Squelch slice (`bridge/src/social_capture_gather.cpp`,
`social_capture_operations.cpp`) reads the retail
client's retained communication-policy table and calls its semantic
character/account modification functions. It does not infer blocks from chat,
expose account identities, or add Mattekar-owned persistence. Addresses are
module-relative RVAs; layouts are from the cvdump of `acclient.pdb`.

The retail `gmSquelchUI` has a 100-row limit, name-only input, selected-row
removal, explicit Character/Account display, and two scoped add paths that call
the semantic functions below (it never builds packets itself).

## Retained layout

The global communication-system pointer is at RVA `0x470be4`. Its
`PackableHashTable<uint32, SquelchInfo>` is embedded at `+0x34`:

| Offset | Field |
|---:|---|
| `+0x08` | bucket-array pointer |
| `+0x0c` | bucket count |
| `+0x10` | element count |

The table node is 36 bytes: its key starts at `+0x00`, embedded
`SquelchInfo` at `+0x04`, and next-node pointer at `+0x1c`.
`SquelchInfo` is 24 bytes:

| Offset | Field |
|---:|---|
| `+0x00` | PackObj/vtable |
| `+0x04` | message-category policy |
| `+0x10` | nonzero for account scope |
| `+0x14` | character-name `PStringBase<char>` |

The bridge bounds both the declared count and traversal at 100, rejects cycles,
duplicate names, malformed strings, and unknown entry flags, and publishes the
retained hash iteration order. Account rows carry only the supplied character
name plus an Account flag; no account name or identifier crosses IPC.
`SquelchInfo::IsEmpty` excludes empty policy records. For Character-row removal
only, the bridge keeps the table key (the IID) privately and passes it back to the
native function; this avoids a second name lookup after an emulator normalizes an
admin-marked display name. It is not an IPC field or a selection input.

## Semantic functions and reconciliation

| RVA | Function/use |
|---:|---|
| `0x2a5000` | `CM_Communication_Event_ModifyAccountSquelch(add, name)` |
| `0x2a50f0` | `CM_Communication_Event_ModifyCharacterSquelch(add, character_iid, name, message_type)` |
| `0x2b1af0` | `SquelchInfo::IsEmpty` |
| `0x470be4` | communication-system global |

- Character add passes IID zero so the server resolves the typed name; Character
  remove passes the retained table key. Both use retail's all-messages type.
- Account add/remove passes add `1/0` and the same typed character name.
- Removing a retained row dispatches through the function matching that row's
  authoritative scope. Adding the same name with the other scope is allowed at the
  100-row boundary.
- Add succeeds only after a later retained snapshot contains that name with the
  requested scope; Remove only after the name disappears. No row is changed
  optimistically.
- The pane never uses world selection for Squelch; both add buttons take trimmed
  typed names only. The list spells out `Character` and `Account`; color is not the
  sole scope signal.
- `re/tools/frida/social_squelch_profile_probe.js` is a read-only bounded walk.
- An Account add whose scope change could not be observed live (only one test
  account exists) is fixed by static analysis and ACE; it is a known live-test gap.

## Server authority and privacy

ACE (`SquelchManager.cs`, `SquelchDB.cs`) persists squelches on the owning
character. For account scope it resolves the supplied character to an account
internally and merges the affected characters back into the character-keyed list
sent to the client; the account identity is not in that payload. Delivery checks
account scope before character scope and suppresses recipient-side delivery
without notifying the sender or the squelched player. Mattekar therefore presents
native terminal/chat feedback but never tries to determine delivery or disclose a
block to a sender.
