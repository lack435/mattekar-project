# Book window (2015 client)

Protocol v159 (#3987) publishes the book retail's book window holds and drives it with two of its own
calls. Addresses are module-relative RVAs (acclient.exe has no ASLR, base 0x400000). Everything in this
file was read or called live on 2026-11-08 (`run_frida_probe`, a 44-page prewritten book and the window
closed again), against the layouts from the cvdump of `acclient.pdb` and the client's own code
(`gmBookUI`, `CM_Writing`, `PageDataList`).

## How a book opens

Using a readable item is the ordinary Use (ItemHolder::UseObject). The server answers with the whole book
(game event 0xB4), which the client fans out as `CM_Writing::SendNotice_OpenBook` (VA 0x6AA670) to its
listeners: `gmBookUI::RecvNotice_OpenBook` closes any open book, keeps the new one and shows the window.
A page sent without its text is fetched when the window turns to it (`gmBookUI::SetCurPage` sends
`CM_Writing::Event_BookPageData`), and arrives through `SendNotice_BookPageDataResponse` (VA 0x6AA610).
The prewritten book tried had every page's text up front (`packWithText` 1).

## Finding the window (no detour)

As the Friends and chess captures do: the global event handler (`[0x438374]`), its FindListeners
(vtable slot 0x10, the registrar `0x03C930`) for the OpenBook notice `0x004DD1E9`; walk the collection
(head `+0x04`, node `{listener, next}`). The listener is the window's `gmNoticeHandler` subobject:

| RVA / value | Meaning |
|---:|---|
| `0x3B4318` | `gmBookUI` vtable |
| `0x3B4070` | its `gmNoticeHandler` subobject's vtable (the listener) |
| `+0x5F8` | the subobject's offset in the window |

Exactly one listener was registered in world.

## gmBookUI (0x638 bytes)

| Offset | Member |
|---:|---|
| `+0x618` | `bookID` (0 = no book) |
| `+0x61C` | `maxNumPages` |
| `+0x620` | `PageDataList*` (null = no book) |
| `+0x624` | `curPage` (-1 = none) |
| `+0x628` | `requestPending` |
| `+0x62C` | `inscription` (`AC1Legacy::PStringBase<char>`) |
| `+0x630` | `scribeID` |
| `+0x634` | `scribeName` (`AC1Legacy::PStringBase<char>`) |

The window's title is the inscription when `scribeID != 0`, else the book's object name.

`PageDataList` (0x1C): vtable `0x3E9A5C`, first page `+0x04`, last `+0x08`, `numPages` `+0x0C`,
`maxNumPages` `+0x10`, `maxNumCharsPerPage` `+0x14`, `packWithText` `+0x18`.

`PageData` (0x24): `authorID` `+0x04` (0xFFFFFFFF on a prewritten page), `authorName` `+0x08`,
`authorAccount` `+0x0C` ("prewritten"), `textIncluded` `+0x10`, `ignoreAuthor` `+0x14`, `pageText`
`+0x18`, next `+0x20`. A page is editable when `authorID` is the player's id (`[0x43DA58]+0xF4`) or
`ignoreAuthor != 0` (`gmBookUI::DisplayPageData`).

Strings are `AC1Legacy::PStringBase<char>`: a pointer to a buffer with length `+0x08` (counting the NUL;
an empty string is 1) and the characters at `+0x14`. Plain single-byte text, not nibble-swapped.

## Calls (thiscall on the window, made on the client's main thread)

| RVA | Prologue | Call |
|---:|---|---|
| `0x0BC200` | `81 EC 98 00 00 00 56 8B` | `gmBookUI::SetCurPage(int page)`: closes the current page, shows `page`, fetches its text if it has none |
| `0x0603A0` | `A1 3C E0 83 00 85 C0 56` | `UIElement::IsVisible()` |
| `0x062390` | `51 53 56 57 8B 3D 3C E0` | `UIElement::SetVisible(bool)`, the window's vtable slot `0x18` |

`SetVisible(false)` runs the window's visibility handler (`0x0BC8F0`), which closes the book
(`gmBookUI::CloseBook`, `0x0BC190`): live, `bookID` 0, the list freed, `curPage` -1.

Closing the current page (`gmBookUI::CloseCurPage`, `0x0BBFD0`, on a page turn and on close) sends the
page back with `CM_Writing::Event_BookModifyPage` when the player may edit it, with the text the window's
page field holds, and deletes a blank page the player wrote (`Event_BookDeletePage`). A prewritten page
sends nothing. No close event goes to the server.

## Writing (v160)

Retail edits a page in place: its page field (`gmBookUI.m_pageText`, a `UIElement_Text*` at `+0x60C`) is
editable when the page is the player's own or `ignoreAuthor` is set (`gmBookUI::DisplayPageData`), and
retail saves only in `CloseCurPage` (on a page turn or close): the field's text replaces the page and goes to
the server (`Event_BookModifyPage`), or, for the player's own page left blank (spaces and newlines only), the
page is deleted (`Event_BookDeletePage`). A page turn to `numPages` while `numPages < maxNumPages` adds a page:
`SetCurPage` sends `Event_BookAddPage` and sets `requestPending`; the answer appends the player's own empty
page and clears it. The client caps no length (`maxNumCharsPerPage` is never read) and neither does the
server, so the writer caps it. Retail has no explicit delete and no explicit save.

`CloseCurPage` does nothing at all while `requestPending` is set: its first test is `bookID != 0 &&
pageDataList != 0 && requestPending == 0`. A page fetch (`SetCurPage` on a page without its text) and a page
add both set `requestPending` until the server answers, and the answer stores the text and shows it before
clearing it. So a page turn or a close while a fetch or an add is in flight saves and deletes nothing: the page
field is never sent before the server's text is in it.

The bridge writes a UE edit the way typing does, by setting the field's text; retail's own page turn or close
then saves it:

| RVA | Prologue | Call |
|---:|---|---|
| `0x002730` | `56 57 8B 7C 24 0C 85 FF` | `PStringBase<unsigned short>(const wchar_t*)`, thiscall on a 4-byte string slot |
| `0x06A740` | `81 EC 90 00 00 00 56 8B` | `UIElement_Text::SetText(PStringBase<unsigned short>*)`, thiscall on the field; copies the text |
| `0x0BBFD0` | `83 EC 0C 56 8B F1 8B 86` | `gmBookUI::CloseCurPage()` (not called by the bridge; the save) |

The wide string's slot points at the characters; its buffer is 0x14 bytes before them (vtable `+0x00`,
refcount `+0x04`, so the characters' `-0x10`). `SetText` leaves the refcount at 1 (it copied), so the caller
releases its own reference. Live, 2026-11-08, on a blank `Book` (wcid 364): `SetText` with two lines, then
`SetCurPage(1)` past the last page: the page saved, a page added (`numPages` 1 -> 2, `requestPending` 1 -> 0
within a few frames); closed and reopened, page 1 held the text, and the empty added page had been deleted.

## Book generation

The bridge has no detour, so it sees a book open by sampling the window between frames: `book_generation`
bumps when the book's id changes or the window goes from no book to a book. Retail reopening the same book
inside one frame (using it again while it is open: `RecvNotice_OpenBook` closes and reopens it in one call)
keeps the generation, so a request sent for the earlier opening still applies: at worst a page turn or a
close of that same book, one frame old. Telling those apart would need a detour on `SendNotice_OpenBook`.

## Sizes

Retail's client has no cap of its own: `PageDataList_UnPack` (0x5D30B0) takes the counts the server sends.
In the ACE world data (v0.9.296) a book holds at most 100 pages (blank writable books; no prewritten book
has more than 64), at most 2,000 characters a page (1,000 for all but six), and the longest page written is
1,024 characters, over its book's own 1,000. The protocol's 100 pages x 2,048 bytes holds all of them.
