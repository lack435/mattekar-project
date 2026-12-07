# Outbound game-message boundaries

The 2015 client queues complete messages through `PacketController::SendBlob`
(`0x5417D0`). `Proto_UI::SendToWeenie` (`0x5473D0`) selects gameplay queue
3. Its 157 distinct action writers use `0xF7B1`, a u32 action sequence, and a
u32 action ID before the action payload. The action field also carries
high-valued movement actions such as `0xF61E`.

| Queue | Top-level message IDs |
|---:|---|
| 2 | `0xF6EA` request missing object description, `0xF7CC` staff server-version query, `0xF7CD` legacy friends migration, `0xF7D9` character restore |
| 3 | `0xF7B1` GameAction |
| 4 | `0xF653` logoff, `0xF655` delete, `0xF656` create, `0xF657` enter, `0xF7C8` enter readiness |
| 5 | `0xF7E3` DAT record request, `0xF7E6` interrogation reply, `0xF7EA` end DAT negotiation |
| 8 | `0xF7DE` Turbine chat |

See [login](login-messages.md), [communication](communication-events.md),
and [inventory](inventory-events.md) for selected payload layouts.
[Transport](transport.md) covers cookies, acknowledgments, and fragments
below the complete message boundary.

## Legacy control requests

`Proto_UI::SendFriendsCommand` (`0x547810`) sends `0xF7CD` for
`/friends old` on queue 2. The 12-byte request is the opcode, u32 zero,
and an empty packed string. An ACE spot check returned that the command
is unused in the emulator. Regular friends add, remove, and clear are
separate queue-3 GameActions.

The `/version` handler (`0x57EEC0`) only reaches the server-version
writer (`0x547610`) when the PSR role predicate (`0x57B9F0`) passes.

## Report Abuse and Urgent Assistance

In the installed 2015 build the ordinary path goes through the toolbar
Options button to Gameplay Options, layout `0x2100002A`. Report Abuse
(`0x10000207`) and Urgent Assistance (`0x10000206`) both reach
`gmGameplayOptionsUI::ListenToElementMessage` (`0x49E390`). Their calls at
`0x49E487` and `0x49E3EB` respectively hand off to the same Turbine
Support ticket page through `ShellExecuteA`. Live stock presses reached
both calls without entering the gameplay send path. The February 2013
release notes describe this redirect.

The old form in layout `0x21000018` retains its own Continue control
(`0x10000109`). Its writer (`0x6A3850`) emits action `0x0140` followed
by the packed character name, u32 category 1, and packed complaint.
The stock Gameplay Options buttons bypass this form. The dormant
writer's ACE handling was not exercised by the ordinary-player check.
