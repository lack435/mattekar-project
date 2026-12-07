# Book presentation from inbound events

The game-event formats and local window behavior are documented in
[Book contents and page events](book-events.md).

The Books source can project the open book's limits, scribe, inscription and
page rows once those fields match a complete retail publication. Decode book
strings with the same Windows-1252 conversion as the bridge. An uninscribed
title comes from the local book object. Visibility, page selection, editable
flags, pending requests, action results and the book generation come from the
retail window, as do the fallback and action paths.

Pair by book ID and the complete published contents. A newly received page
waits for the matching retail publication. The [first-page add
acknowledgement](book-events.md#first-page-of-an-empty-book) supplies the
local blank row in the core's book state. The matching retail publication
supplies the selected index, editable flag, generation and request status.
Local edits and later page mutations can change the window before newer
contents reach the core. Use the bridge in those cases, and for a closed,
unavailable, truncated or incompatible publication.
A switch between paired sources at the same sequence does not deliver a
second update to the book window.

Books defaults to the paired core projection. Select
`ac.DomainSource.Books bridge` or launch with `-MattekarBooksSource=bridge`
to read the retail window directly.

## Native session

The native session opens the viewer when book contents (0x00B4) answer
the item's Use. It selects page zero and requests missing text, or requests
the first page of an empty book with room. Included empty text is already
loaded. The player can write on a loaded page they authored or one with
ignore-author set. Turning or closing saves the current editable page
through [the native action codec](book-actions.md). A blank own page sends
Delete. The viewer waits for confirmation before moving to the requested
page at its shifted index. A refusal refreshes the contents and keeps the
current selection. A turn past the last page requests Add when the
book has room and the current own page is nonblank. A successful add
inserts the blank page at the expected index. A refusal or an unexpected
index asks for fresh contents for that opening.

On ACE, deleting an owned page produced a 0x00B7 with its zero-based index
and result 1. A subsequent Use returned one fewer page.

A live trial suppressed the included text for one test page in the client
after decoding 0x00B4. ACE answered the ordinary 0x00AE request with
0x00B8 for page zero, and the viewer restored the saved text.

The replies carry the book ID and page index where applicable. They
carry no opening generation or request sequence. The native session binds
each outstanding request to its opening. Closing releases the viewer
immediately. A delete in the current opening blocks edits and turns until
its reply identifies the current page indices. Reads and adds leave the
pending state after six seconds and reserve their reply slot until the
reply arrives or the session ends. A fresh request for the same book waits
behind that slot, including after its deadline. The older reply retires
its request before the fresh one goes out.
