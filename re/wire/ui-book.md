# Retail Book window

The stock Book is page 2 of the [panels window](ui-panels.md#the-panels-window).
The Use response opens it, with the title, author, limits and page records
described in [book-events.md](book-events.md). Page requests and mutations use
the existing [book actions](book-actions.md).

The installed layout `0x21000019` defines the 300 x 362 root `0x1000010D`.
Its `0x10000049` option saves the ordinary panel page it replaces. Closing
the Book restores that page if the panels window still remembers it.

| Element | Purpose |
|---|---|
| `0x1000010E` | Close button |
| `0x1000010F` | Title |
| `0x10000111` | Page text, linked to scrollbar `0x1000048A` |
| `0x10000114`, `0x10000115` | Previous and next page |
| `0x10000470` | Page menu |

The text field is 262 x 240 pixels at (22, 56) in the root. The effective
page limit and character limit come from the open book. The editable state
follows the current page's authority, as described in
[book-presentation.md](book-presentation.md).

## Page turns and menu

The arrows go one page at a time. The menu shows slots through the book's
limit, including unallocated pages. It shows a one-based page number and
the author's name for an allocated row. An unallocated slot says `(blank)`.
The selected row uses author field `0x10000473` and page number
`0x1000047B`. Layout `0x21000043` supplies popup `0x10000475`, list
`0x10000476`, and author row `0x10000478` with page number `0x10000479`.
The dropdown opens below the selected row and shows five 18-pixel rows
at most.

The page selection at VA `0x4BC200` accepts an existing page or the first
unallocated page within the limit. A selection beyond that unallocated
page stays on the current page. An empty final page owned by the player
also prevents an add. The current draft reaches the book action before
an accepted turn or close.

The Next arrow stays green while another slot exists, including when
the player owns the empty final page. The arrow has the same appearance
before and after typing on that page. Page selection still applies the
empty-page rule when the player presses Next.

Live with a new writable Book at 1024 x 768, the initial page was blank
and editable. Stock displayed the author in the footer and offered 50
slots in the dropdown. Typing two lines displayed the line break and the
caret. Choosing a slot past the first available blank left the page where
it was. The next arrow saved the first page and opened the second with
blank, editable text.
