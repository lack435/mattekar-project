# Book game actions

Each request is a queue-3 [GameAction](physics-messages.md#0xf7b1-gameaction-envelope).
The little-endian header is u32 0xF7B1, u32 UI sequence, and u32 action type.
The first body word is the book object IID. The page index is signed and
zero-based. The action builder hands the aligned message to `0x5473D0`.

| Type | Action | Retail builder VA | Body at byte 12 | Bytes |
|---|---|---|---|---|
| 0x00AA | BookData | `0x6AA260` | u32 book IID | 16 |
| 0x00AB | BookModifyPage | `0x6AA6E0` | u32 book IID, i32 page index, packed narrow text | variable |
| 0x00AC | BookAddPage | `0x6AA190` | u32 book IID | 16 |
| 0x00AD | BookDeletePage | `0x6AA330` | u32 book IID, i32 page index | 20 |
| 0x00AE | BookPageData | `0x6AA440` | u32 book IID, i32 page index | 20 |

Modify calls the narrow string packer at `0x4FD290`. The Windows-1252 payload
uses the [legacy packed narrow string](login-messages.md#packed-text) starting
at byte 20 and pads to four bytes. The other request bodies need no padding.
The senders advance the UI sequence on success. See [Book events](book-events.md)
for the replies. Closing an open book has no action opcode.
