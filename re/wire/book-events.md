# Book contents and page events

The [GameEvent envelope](physics-messages.md#0xf7b0-gameevent-envelope)
puts these inbound payloads at offset 16. All fields are little-endian.
The retail UI dispatcher (VA `0x55BCD0`) routes the following types.

| Type | Event | Case VA | Payload in wire order |
|---|---|---|---|
| 0x00B4 | Book contents | `0x55C0BA` | u32 book id, i32 page limit, PageDataList, packed inscription, u32 scribe id, packed scribe name |
| 0x00B6 | Add page response | `0x55C1AE` | u32 book id, i32 page index, u32 success word |
| 0x00B7 | Delete page response | `0x55C1EC` | u32 book id, i32 page index, u32 result word |
| 0x00B8 | Page data response | `0x55C22A` | u32 book id, i32 page index, PageData |

The book id is in the payload, independently of the envelope object id.
The page index is zero-based. The add notice consumer (`0x4BCB20`, with
the branch at `0x4BC4B0`) treats any nonzero success word as success. The add and delete
responses carry no author or text. The 0x00B5 slot has no retail case.

## PageDataList

PageDataList::UnPack (VA `0x5D30B0`) reads i32 list page limit, i32
characters per page, and i32 page count, in that order. It then consumes
that many sequential PageData records, in book order. A nonpositive count
produces an empty list. The outer page limit supplies the window limit.
The list page limit is a separate wire field. The bridge publishes the
outer limit and the list's character limit and actual page count.

## PageData

PageData::UnPack (VA `0x5D3460`) reads the following fields:

| Order | Type | Field |
|---:|---|---|
| 1 | u32 | Author id |
| 2 | packed narrow string | Author name |
| 3 | packed narrow string | Author account |
| 4 | u32 | Version tag or legacy text-included word |
| 5 | u32, u32 | For tag 0xFFFF0002 only, text-included and ignore-author words |
| 6 | packed narrow string | Page text, present if the effective text-included word is nonzero |

If the upper half of the word at step 4 is anything other than 0xFFFF,
the word itself is the text-included word, and ignore-author is zero.
For a 0xFFFF tag with any lower half other than 2, retail consumes only
the tag and retains the freshly constructed defaults (text included,
ignore-author zero). The core keeps the tag and uses the same defaults.
Text excluded and text present but empty are distinct. All strings use
[legacy packed text](login-messages.md#packed-text), including the long
length form, terminal NUL handling, and four-byte alignment.

Retail opens the book with this list. It uses the inscription as the
window title when the scribe id is nonzero and looks up the object's
name otherwise. It requests data when the selected page's text is absent
(`0x4BC200`), and replaces the indexed record when data comes back for the
same book (`0x4BC100`). Existing text can be displayed on a page turn
without another inbound message. Window visibility, selection, requests
in flight and local edits belong to the retail UI.

## First page of an empty book

When the open window has no rows, selecting page zero
(`gmBookUI::SetCurPage`, VA `0x4BC200`) clears the field, disables
editing and sets request pending. If the page limit permits the index,
retail sends GameAction `0x00AC` (VA `0x6AA190`, u32 book id). A
successful `0x00B6` for the selected index on the current book creates
the row locally (`0x4BC4B0`). The player ID is the author and player
string quality 1 is the author name. The author account and page text
are empty. Text is included and ignore-author is clear. The field is
now editable and the pending request clears. A response for another
index can request updated contents.

Live on ACE with a new writable Book (WCID 364), `0x00B4` contained
zero rows, followed by outbound `0x00AC` and inbound `0x00B6` with
page index zero and success word one. The retail window showed the
local player's name and one editable blank page at index zero.

The shadow applies contents and indexed page data. A successful local
first-page add updates the shadow page list and its observation revision.
The decoded contents keep the page count sent by the server. Other add
and delete notices carry no author or text. A page data response past the
end appends one record, as retail's list insertion does. The shadow ignores
negative indices and responses for a different book.

The core bounds all required fields including string padding, clears the
result on failure and ignores bytes after the known payload. The decoded
page list keeps all wire pages even when the bridge snapshot caps the
number it can publish.
