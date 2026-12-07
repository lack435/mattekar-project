# Outbound title action

## 0x002C SetDisplayCharacterTitle

`CM_Social::Event_SetDisplayCharacterTitle` (VA `0x6A6680`) sends one
16-byte GameAction on the weenie queue (3) through `Proto_UI::SendToWeenie`
(VA `0x5473D0`). All fields are little-endian.

| Offset | Type | Field |
|---:|---|---|
| 0 | u32 | GameAction message type, 0xF7B1 |
| 4 | u32 | UI action sequence |
| 8 | u32 | SetDisplayCharacterTitle action type, 0x002C |
| 12 | u32 | requested title ID |

`OrderHdr::Pack` (VA `0x6B4010`) writes the message type and sequence.
Retail increments the shared UI action counter before packing
(`0x5473A0`) and decrements it on local send failure (`0x5473B0`).
The final alignment check adds no padding to this layout.

The encoder takes the already chosen sequence and copies the complete
32-bit title ID into the request. The caller owns the action counter
and send. The server decides whether to display the requested title.

The native Character Sheet submits against its current character and earned
title revision. It waits for a newer authoritative title table that displays
the requested ID. An earned-only update can refresh the page while a selection
is in flight. It does not confirm that selection.
