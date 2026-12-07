# UI journal (the Quest Journal page)

How the 2015 client keeps its Quest Journal: a page of the panels window ([ui-panels.md](ui-panels.md), "The panels
window") with three tabs, Contracts, Journal and Page List. The Journal and Page List tabs are a player's own notebook of
pages kept in a text file beside the client's preferences, per world and character; neither the server nor the
character options hold them. There are no dialogs: Delete is immediate. VAs are from the disassembly.

## The window

The page is panel 25 of the panels window (`QuestManagementPanel_Field` `0x10000559`, 300 x 362), layout `0x21000063`
(`classic_questmanagement`), root `0x1000055F` (`RootQuestManagement_Field`, a tab panel, 300 x 600 at its own size).
The toolbar's quill (`0x1000055A`, [ui-toolbar.md](ui-toolbar.md)) and the `ToggleQuestManagementPanel` input action
(`0x10000127`) open and close it.

| Element | Name | Box | Notes |
|---|---|---|---|
| `0x100005D3` | ContractsTab | 0, 0, 92 x 25 | "Contracts"; the tab records' initial tab |
| `0x10000560` | JournalTab | 92, 0, 92 x 25 | "Journal" |
| `0x10000561` | PageListTab | 184, 0, 92 x 25 | "Page List" |
| `0x10000562` | CloseQuestPanelButton | 276, 0, 24 x 25 | click action `0x10000127` |
| `0x100005D4` | ContractsPage | 0, 25, 300 x 575 | base `0x100005CD` of layout `0x21000069` (gmContractsUI) |
| `0x10000563` | JournalPage | 0, 25, 300 x 575 | base `0x1000055B` of layout `0x21000066` (gmJournalUI) |
| `0x10000564` | PageListPage | 0, 25, 300 x 575 | base `0x1000055C` of layout `0x21000067` (gmPageListUI) |

The tab states are those of [ui-panels.md](ui-panels.md), "Tab panels": `0x0C` open, `0x0B` closed.

**The Journal tab** (`classic_journal`, root `0x1000055B`, 300 x 500). Its buttons share the green three-state template
`0x1000057E` (states 1, 2, 3 and `0x0D`); its boxes have image `0x06004CCA` and margins of 3.

| Element | Name | Box | Notes |
|---|---|---|---|
| `0x10000565` | JournalPreviousButton | 0, 0, 54 x 33 | arrow art |
| `0x10000566` | JournalNextButton | 235, 468, 65 x 32 | arrow art |
| `0x10000567` | NewPageButton | 50, 14, 60 x 18 | "New" |
| `0x10000569` | PageLabelEntryBox | 164, 14, 120 x 18 | edit, at most 16 characters ("Label:" beside it) |
| `0x1000056B` | PageTitleEntryBox | 50, 40, 234 x 18 | edit, at most 32 ("Title:") |
| `0x1000056D` | NotesEntryBox | 16, 84, 256 x 330 | edit, at most 2048, wrapped, top-justified; scrollbar `0x1000056E` |
| `0x1000056F` | FirstPageButton | 20, 464, 60 x 32 | "First" |
| `0x10000570` | PageNumberLabel | 100, 464, 100 x 32 | "~ 1 ~", centred |
| `0x10000571` | LastPageButton | 200, 464, 60 x 32 | "Last" |
| `0x10000573` | LocationText | 84, 420, 150 x 18 | the location ("Location:" beside it) |
| `0x10000574` | AddLocationButton | 240, 420, 52 x 18 | "Record" |
| `0x10000576`, `0x10000578`, `0x1000057A` | Days, Hours, Minutes boxes | 84 / 120 / 156, 442, 20 x 18 | edits, at most 2 each, with labels "d", "h", "m" (`0x10000577`, `0x10000579`, `0x1000057B`) |
| `0x1000057C` | TimerText | 84, 442, 120 x 18 | the countdown, over the three boxes |
| `0x1000057D` | StartTimerButton | 240, 442, 40 x 18 | "Start" or "Reset" |

**The Page List tab** (`classic_pagelist`, root `0x1000055C`, 300 x 500):

| Element | Name | Box | Notes |
|---|---|---|---|
| `0x1000057F` .. `0x10000582` | Page, Title, Timer, Label sort buttons | 8 / 28 / 118 / 208, 8 | "#", "Title", "Timer", "Label" |
| `0x10000583` | PageListBox | 8, 30, 270 x 430 | a list box; scrollbar `0x10000584` |
| `0x10000585` | DeletePageButton | 8, 468, 60 x 18 | "Delete" |
| `0x10000586` | SearchPageButton | 76, 468, 50 x 18 | "Search:", a button |
| `0x10000587` | SearchEntryBox | 130, 468, 118 x 18 | edit, at most 32 |
| `0x10000588` | ResetSearchButton | 250, 468, 42 x 18 | "Reset" |
| `0x10000589` | PageEntryTemplate | 270 x 20 | the row (a sibling of the root); state 6 is the selected look (image `0x06001AAF`) |

A row's fields are `0x1000058A` (the number, "%d", 20 wide), `0x1000058B` (the title, 90), `0x1000058C` (the timer text,
90) and `0x1000058D` (the label, 80), each truncated with "..." and tooltipped.

## The file

**Where.** `<prefs>Journal-<world>-<character>.txt` (`CreateJournalPath`, `0x496940`): the client's preferences folder
(the folder of its `UserPreferences.ini`, which is the user's Documents folder as Windows resolves it, plus
`Asheron's Call\`; a redirected Documents folder, OneDrive's for one, counts), then "Journal", the world's name (the
client's own, from its Client object: "ACEmulator" on ACE) and the player's name as the client names it ("+Name" for an
admin). Verified live, and the files on disk follow it.

**Format.** Narrow text written in text mode, so each line ends in CR LF. The strings are the client's wide strings
narrowed with the ANSI code page (Windows-1252 on a Western system; a character it cannot hold becomes "?"). Each page:

```
<NEWP>
<LABE> %s
<TITL> %s
<NOTE> %s
<DAYS> %d
<HOUR> %d
<MINU> %d
<LOC?> TRUE|FALSE
<LOCX> %f
<LOCY> %f
<TIM?> TRUE|FALSE
<TIME> %f
(a blank line)
```

An empty string still has its space after the tag. `LOCX` is the east-west coordinate and `LOCY` the north-south one;
`TIME` is the timer's end on the client's server-synchronised clock (`Timer::cur_time`, [game-time.md](game-time.md));
`TIM?` says whether it runs. The notes keep to one line: **saving turns each newline into a tab, loading turns each tab
back into a newline** (so a tab typed in the notes comes back as a line break).

**Loading** (`LoadPages`, `0x496DA0`) reads the file a line at a time (at most 2099 bytes a line) in text mode. A line's
tag is its first word (split at space, tab, CR and LF); a blank line is skipped. The first tag must be `<NEWP>`, else the
client says "Problem loading journal: Your journal file does not create a new page!" (as a type `0x1A` line) and stops
with the pages it has (none). Each `<NEWP>` appends a blank page numbered by its place. `<LABE>`, `<TITL>` and `<NOTE>`
take the rest of the line after the tag's space, untrimmed; the numbers are `%d` and the coordinates and `TIME` `%lf`,
each kept only when it parses; `<LOC?>` and `<TIM?>` are true only for `TRUE`. `<PNUM> %d` is read and ignored (pages
number by their order). Other tags are ignored.

**When.** Once a login (global message `0x0B`): load; with no pages make one blank page; then page 1. Saved every time
the Journal tab's page shows or hides (`0x497BD0`): the pages are sorted by number (on show), the open page's boxes
saved (`SaveThisPage`), and the whole file written (`SavePages`, `0x497550`; mode "w", else "w+"). Nothing else writes
it: a Delete made on the Page List reaches the file the next time the Journal tab shows or hides.

## gmJournalUI

The pages are one vector shared by both tabs; the Journal tab keeps a working copy of the open page and its number (1
based). Each page: label, title, notes, number, timer running, timer end, days, hours, minutes, location set, east-west,
north-south.

**Boxes.** Label, Title, Notes and the three timer boxes are the client's edit boxes. Nothing is kept per keystroke:
the text stays in the boxes until `SaveThisPage` (`0x495640`) copies label, title and notes into the working copy, reads
days, hours and minutes with `wcstoul` in base 0 (so no clamp, any 0 to 99 the two digits allow, and a leading 0 reads
as octal: "08" is 0) and copies the working copy into the vector. The location box is not an input: no save reads it,
and every refresh rewrites it.

**Buttons** (`0x496BB0`). Every navigation saves the open page first:

- Previous: save; unless on page 1, go to the page before. Next: save; unless on the last page, the page after.
- First: save; page 1. Last: save; the last page.
- New: save; append a blank page numbered count + 1 (no limit); go to it.
- Record (`ResetLocation`, `0x496540`): the location set from `CPlayerSystem::InqPlayerCoords` (`0x560E00`: the land
  cell's coordinates, `(lcoord - 1024) * 0.1 + 0.5` each, as the map's; it fails off the landscape). A failed query
  clears it: the location reads "None".
- Start/Reset: running, the timer stops (end 0) and the boxes come back with "Start"; else the boxes are read (as the
  save reads them) and the timer's end is the clock now plus days * 86400 + hours * 3600 + minutes * 60, and it runs
  with "Reset". A 0d 0h 0m timer runs too, and reads "Ready" at once. Start and Reset change the working copy, which the
  next save keeps.

**Going to a page** (`GotoPage`, `0x496710`) copies the page into the working copy and sets every box: the label, title
and notes, the three boxes "%d", the timer, the location and the number "~ %d ~". A running timer hides the three boxes
and their labels and shows the timer text, with the button "Reset"; a stopped one shows the boxes, hides the timer text
(set to "") and says "Start".

**Formats.**

- Location (`UpdateLocation`, `0x495BD0`): `"%.1f%s, %.1f%s"`, the north-south value and N or S first, then the
  east-west value and E or W, each without its sign; no letter for exactly 0 ("42.1N, 33.6E"). "None" when not set.
- Timer text (`GetTimerText`, `0x495980`): not running, or an end at or below 0: "None". Else the whole seconds left
  (truncated); 0 or less is "Ready"; more is `ClientUISystem::DeltaTimeToString` (`0x566BB0`): months of 30 days,
  days, hours and minutes each "%d<unit> " only when not 0, then the seconds always, units "mo", "d", "h", "m", "s",
  with no padding and the last space dropped ("1d 3h 5s", "59s"). Both tabs refresh the timers every half second
  while they show.

**Delete** (`DeletePage`, `0x4968B0`): with one page, the page is blanked (text, timer and its boxes, location) and
stays page 1; else it is removed, the pages renumber 1 to n in order, and the Journal tab goes to page 1.

## gmPageListUI

The Page List keeps its own rows, rebuilt from the pages, and a sort: a column and a reverse flag (defaults: the
number, ascending). Its clicks (`0x494AA0`):

- **Sort headers.** "#", Title, Label and Timer set the column; a click on the column already active flips the
  reverse instead (a new column starts with reverse off). Title and Label compare lower-cased; "#" the number; Timer
  puts running pages first, the earliest end first, then the stopped ones by number. Reverse flips the comparison.
  Every sort rebuilds the rows and clears the selection.
- **Search** (the "Search:" button): the rows rebuild from the pages that pass, then sort. A page passes when the box is
  empty or the box's text, lower-cased, is in the lower-cased label, title or notes. The text is not trimmed, and typing
  alone does not filter.
- **Reset:** the box cleared, every page listed, sorted.
- **Delete:** the selected row's page is deleted at once (no question), then every page is listed (the box keeps its
  text) and sorted. No selection, no delete.
- **Opening a page:** a press on a row selects it (state 6). A second press on the same row within 1.0 s
  (`CheckForDoubleClick`, `0x493420`) takes the Journal tab to that page (no save first: the Journal saved as it hid)
  and shows the Journal tab.
- **Showing:** the rows rebuild (filtered when the box has text) and sort.

## The Contracts tab (gmContractsUI)

`classic_contracts`, layout `0x21000069`, root `0x100005CD` (300 x 500, image `0x06004CC2`). Its three buttons inherit
the same green template `0x1000057E` as the Journal tab's.

| Element | Name | Box | Notes |
|---|---|---|---|
| `0x100005CE` | ContractNameSortButton | 8, 8, 80 x 18 | "Contract" |
| `0x100005D6` | ContractStatusSortButton | 160, 8, 80 x 18 | "Status" |
| `0x100005CF` | ContractsBox | 8, 30, 270 x 298 | a list box; scrollbar `0x100005D0` |
| `0x100005DF` | ContractStatusText | 64, 332, 232 x 18 | "Status:" beside it |
| `0x100005E0` | ContractContactText | 64, 352, 232 x 18 | "Contact:" |
| `0x100005E1` | ContractContactLocText | 124, 372, 168 x 18 | "Contact Location:" |
| `0x100005E2` | ContractAreaText | 124, 392, 168 x 18 | "Quest Location:" |
| `0x100005DE` | ContractNotesLabel | 8, 418, 270 x 52 | the description, at most 2048 |
| `0x100005E3` | ContractTimedText | 64, 468, 150 x 32 | "Timed:" |
| `0x100005DC` | ContractAbandonButton | 232, 468, 60 x 32 | "Abandon" |
| `0x100005D7` | ContractEntryTemplate | 270 x 20 | the row (a sibling of the root); state 6 is the selected look (image `0x06001AAF`) |

A row's fields are `0x100005D1` (the name, 152 wide) and `0x100005D2` (the status, 118), truncated with "...". There are
no dialogs.

**Data.** The rows are the player's contract trackers ([contract-tracker-events.md](contract-tracker-events.md)), each
with the time it arrived on the client's clock; the text is the portal's contract table (`0x0E00001D`): per contract a
name, description, description_progress, the start and end NPCs' names, six quest-flag strings (of which the tab reads
two: `questflag_timer` and `questflag_repeat_time`, set or not) and three positions (the start NPC, the end NPC, the quest
area). Each tracker table or tracker update rebuilds and sorts the list, even while the tab is hidden; showing the tab
does too. Rebuilding names each row from the table (`%s` of the name) and computes its status; retail does not check the
lookup, so a contract id missing from the table crashes the client.

**Status** (`0x4990C0`), against the clock now and the row's receipt time:

- stage 1 "Available"; stage 2 "In Progress";
- stage 3: with a repeat time over 0, the time left is the repeat time less the time since receipt; above 0 it reads
  "Done (<time left> to Repeat)" (`DeltaTimeToString` of the whole seconds, as the journal's timer), else "Available".
  With no repeat time it reads "Done" when the contract's `questflag_repeat_time` is empty, else "Available";
- stage 4 and up: "In Progress" with no description_progress, else description_progress used as a narrow `sprintf`
  format with stage - 4 ("%d/20 Tuskers" reads "7/20 Tuskers"; 92 of the table's contracts have one, each a single
  `%d`);
- stage 0: empty.

**The detail** (`UpdateButtons`, `0x4994E0`), for the selected row only; with no selection, or a contract the table
lacks, every field keeps its old text:

- Notes: the description (never the progress text);
- Contact: the end NPC's name when it is set and the stage is 2 or 4 and up (or the start NPC's name is empty); else the
  start NPC's. Its location, and the Quest Location, are set only when the position's cell is not 0 (a 0 cell keeps the
  old text): "Indoors" for a cell off the landscape, else the map's coordinates, north-south first ("42.1N, 33.6E");
- Status: as the row's;
- Timed: "None" when `questflag_timer` is empty; else the time when done less the time since receipt, as
  `DeltaTimeToString` when above 0, else "Finished".

**Clicks** (`0x49A690`): a header sorts by its column (the active column again flips the order; another starts
ascending). Abandon sends the selected contract's `0x0316` at once, with no question and no local removal; the server's
tracker update removes the row. A press on a row selects it and fills the detail; a double-click does nothing more.

**Sort** (`0x49A540`). Name compares the lower-cased names. Status puts two stage-3 rows in order of the time left to
repeat; any other pair compares the lower-cased statuses, ties by name. Reverse flips each comparison. The selection is
kept by position: after a sort or an update the same row number is selected, whichever contract is there now (none when
the list is shorter).

**Refresh:** while shown, every half second of the clock, each row's status and the detail are written again (the
countdowns tick).

## How Original View hosts it

`UAcRetailJournalDomain` builds the page from the player's DATs and shows it as the panels window's page (`UAcRetailUiDomain::HostPanelPage`). While the host shows retail's UI, the Journal window's
open, close and toggle reach it (`UAcJournalDomain`'s window hooks and its `ui.journal` key), so the toolbar's quill
and the journal key open and close it, and the quill's on image follows it. A login's first open shows the Contracts
tab (the layout's tab records' initial tab); later opens within the login show the tab it last showed; an open that
names one of the Journal window's tabs (0 Contracts, 1 Journal, 2 Page List) shows that tab. The close button closes it; another page opened
over it closes it. Outside Original View nothing changes, and the Remastered
journal keeps its own pages (ADR 0037); the two views do not share pages.

- **The file.** Original View reads and writes retail's own file where and when retail does, with nothing of
  Mattekar's carried over (ADR 0059): `<Documents>\Asheron's Call\Journal-<world>-<character>.txt`, Documents from the
  shell's known folder (the `ac.Keybinds.KeymapDirectory` folder instead, when that console variable is set). The
  world's and the character's names are the ones the retail UI layout files are named for (`UAcRetailUiDomain`: on the
  bridge the client's own world name, on the native session the login's; the player's name as the world names it). A
  name that could not stand in a file name (empty, "..", a path separator, a drive colon, a character Windows forbids
  in a file name, a control character) reads and writes nothing that login, with a warning in the log; the file is
  always in that folder itself. The strings are narrowed and widened with the system's ANSI code page, as the client's
  are. It loads once a login, once the host shows retail's UI and both names are known; the page
  opens after that. It saves as the Journal tab shows and hides (a tab change, the close, another page, leaving
  Original View, logging out), through a temporary file and a rename. The reader and writer, the pages and their rules
  are `AcRetailJournal` (`AcRetailJournal.h`).
- **The bridge backend.** The hidden retail client loaded the same file at its login and writes it only when its own
  Journal tab shows or hides, which never happens while Mattekar draws the UI. So Mattekar's writes stand, and the next
  login reads what Mattekar wrote.
- **Editing.** A press in Label, Title, Notes, a timer box or the Search box takes the keyboard there
  (`UAcRetailWindowSurface::BeginKeyboardEdit`), with retail's character limits; the timer boxes take digits only.
  Notes wraps and scrolls with its scrollbar, Enter is a new line, and the caret goes where the press was
  (`FindWrappedTextCaretAt`), moving with the arrows (Up and Down over the lines as they draw wrapped,
  `MoveWrappedTextCaret`), Home and End (the line between line breaks); the other boxes put the caret at the end. Escape, or
  a press elsewhere, ends the edit.
- **The buttons.** The green template every tab's buttons inherit (`0x1000057E`) carries the ghosted property (`0x0D`)
  set, but each button's default state is 1, and a button's creation makes its ghosting follow its default state
  ([ui-panels.md](ui-panels.md#buttons)), so they all click.
- **The location** from the bridge's map player snapshot (`InqPlayerCoords` in the client) for the current epoch and
  player; the native session gives the land cell's coordinates for a land cell and fails anywhere else. The timer runs
  on the frame's `AcLighting.game_time` (the client's `Timer::cur_time`, or the native session's synchronised clock).

- **The Contracts tab** (`AcRetailContracts`): the rows are the journal channel's trackers (the bridge's snapshot of
  the client's table, or the native session's own, with each row's receipt time on the game clock), named from the
  portal's contract table, which Mattekar reads itself (`AcCore::ReadContractTable`) on both backends. Status, detail,
  sort, positional selection and the stale detail follow retail. A progress format is never passed to a printf: each
  `%d` is the count and `%%` a percent sign, and anything else is copied as written (every format in the table is a
  single `%d`). Abandon goes through `UAcJournalDomain::AbandonContract` at its first click: on the bridge the
  contract action mailbox (ADR 0037) calls the client's own Abandon, on the native session the session sends `0x0316`;
  the Remastered journal's two-click confirmation does not apply here. The `questflag_repeat_time` flag reaches the
  bridge's snapshot as `AC_JOURNAL_CONTRACT_REPEATABLE` (v194).

**Not hosted** (#5403):
- A contract id missing from the portal's table shows a row named "Contract #<id>" with a blank status and keeps the
  old detail when selected; retail crashes. Abandon still works on it.
- ADR 0037's Abandon guards stay: a second Abandon while the first awaits its result, or before the journal is ready,
  sends nothing (retail would send it). On the native session the first awaits the server's tracker update removing
  its row, a new session epoch, or 10 s, whichever comes first.
- The Problem loading line goes centre-screen as Mattekar's notification, not as the client's own line.
- A file that is there but cannot be read (locked, say) is left alone: that login's pages start blank and are not
  written, where retail would write over it.
- The boxes' pressed and hover states are the core's; the timer boxes refuse anything but digits (retail's
  edit boxes may take any character, which `wcstoul` then reads as 0).
