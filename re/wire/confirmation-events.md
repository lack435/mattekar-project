# Confirmation messages

The [GameEvent and GameAction envelopes](physics-messages.md#0xf7b0-gameevent-envelope)
use little-endian fields. The offsets below start after the envelope and inner opcode.

| Direction | Inner opcode | Body in wire order | Retail routine (VA) |
|---|---|---|---|
| Inbound | 0x0274 | u32 confirmation type, u32 context, packed narrow prompt | `CM_Character::DispatchUI_ConfirmationRequest` (0x6A3BB0) |
| Inbound | 0x0276 | u32 confirmation type, u32 context | `CM_Character::DispatchUI_ConfirmationDone` (0x6A1C40) |
| Outbound | 0x0275 | u32 confirmation type, u32 context, u32 response (0 no, 1 yes) | `CM_Character::Event_ConfirmationResponse` (0x6A2030) |

The prompt uses [legacy packed text](login-messages.md#packed-text). The
retail request dispatcher passes the remaining size to the text reader but
continues regardless of its result. The done dispatcher reads fixed fields
without checking their length. The core rejects every truncated required
field, clears failed outputs, and ignores trailing bytes.

The response writer emits the type, context, and response as full words
with four-byte alignment checks which add no bytes at this layout. The core
emits a complete 24-byte GameAction with a caller-supplied sequence. The
caller owns matching the response to an unresolved request and sending it.

In a live allegiance offer on ACE (type 1), the packed text was just the
requester's display name, including its leading `+` for a test administrator.
For a social request with a bare character name, the presentation supplies the
type-specific invitation wording. A complete question in the packed text
already carries its own wording.

## Decal Confirmation Panel message

Installed Decal 2.9.8.3 `messages.xml` exposes `F7B0/0274` as a typed
Confirmation Panel message. The three fields follow `character`, `sequence`,
and `event` on the root message.

| Field | SDK schema | Native automation value |
|---|---|---|
| `type` | DWORD | `VT_I4` confirmation type |
| `number` | DWORD | `VT_I4` context, preserving all 32 bits |
| `text` | String | `VT_BSTR` prompt decoded from the packed narrow text |

Mag-Tools reads `event`, `type`, and `text` on its public server-dispatch
callback to recognize type 5 confirmation prompts. See its
[confirmation handler](https://github.com/Mag-nus/Mag-Plugins/blob/32304397b1abf42eb146db4968237f3ed47a2a9d/Mag-Tools/Macros/AutoPercentConfirmation.cs#L60-L62).

`text` keeps every byte, like the KillerNotification String in
[decal-server-chat.md](decal-server-chat.md): an offline x86 replay of a
generated `0274` packet through the installed Adapter returned a trailing NUL
and an embedded NUL in the value, and native does the same.

The native projection exposes the prompt carried by the message. The normal
gameplay dialog path can independently format it for display. Truncation
leaves the message available only through its raw interface.

## Social invitation text

Retail supplies the whole question for a bare-name social request. It does not
display the name alone and rely on the Yes/No buttons to finish the sentence.
The name is inserted before the template's suffix, with one separating space:

| Type | Question for requester `Name` | Retail dialog builder (VA) | English string row |
|---|---|---|---|
| 4, fellowship | `Name has invited you to join their fellowship. Do you accept?` | `gmFellowshipUI::MakeFellowRequestDialog` (0x490900) | 0x08D09E44 |
| 1, incoming allegiance | `Name would like to swear allegiance to you. Do you accept?` | `gmAllegianceUI::MakeAcceptSwearConfirmationDialog` (0x492C70) | 0x056EA6EE |

Both builders use `StringInfo` with the localized table enum 0x10000001,
substitute the received name, and pass the resulting text as the confirmation
dialog's text property (0xC5). This is the incoming allegiance request, distinct
from the local confirmation before sending an oath to a selected patron.

The English language DAT's table 0x23000001 has an empty leading string and the
suffix above in each row. These rows were inspected with datpipe's read-only
`find-string` and `dump-string-table` commands. The fellowship wording also
matches the paired stock/native observation in issue 6748. Display-name markers
such as `+`, spaces, hyphens and apostrophes remain part of the inserted name.
When the native presentation receives an already complete server question, it
keeps that question verbatim rather than adding another template or suffix.

Vendor close is a local UI notice, not an inbound confirmation message.
`ClientUISystem::CloseVendor` (0x564E10) sends the notice at 0x6AB1D0 only with
an active vendor. An update close keeps the vendor ID and an ordinary close
clears it. See [server dialogs](../offsets/server-dialogs.md).
