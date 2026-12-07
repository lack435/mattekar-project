# UI chat: the main chat window

How the 2015 client prints, colours, wraps and scrolls its main chat window (layout `0x2100006F`,
`classic_floatymainchat`, root `0x10000600`, 410 x 100), and how its input line, buttons and indicator
behave. Element trees and states are in [ui-panels.md](ui-panels.md), the pointer model (buttons,
scrollbars, the wheel) in [ui-input.md](ui-input.md). The core implements the log and the caret in
`FUiPanel`'s text functions (`AcUiPanelText.cpp`).

## Elements

The keyboard's `ToggleChatEntry` action toggles the main entry's keyboard
focus. The first press enters chat and the next returns focus to the world,
retaining the draft. Its factory key is Tab in its own input map. Floating
chat actions 1 through 4 toggle the corresponding window, using the same
visibility and numbered-button state path as a pointer click. Their factory
keys are Alt+1 through Alt+4. See [retail input actions](../offsets/retail-input-actions.md)
for the live-verified map and action IDs.

| Element | What |
|---|---|
| `0x10000011` | the log: a text element (type `0xC`) 368 x 73 at (21, 5), margins left 2 and right 2, left/top justified, vertical scrollbar `0x10000012` (property `0x72`) |
| `0x1000048C` | the new-text indicator, a 16 x 16 button inside the log at (0, 57) |
| `0x10000012` | the log's scrollbar, 16 x 73 at (384, 0) of the content area |
| `0x10000013` | the input strip, 400 x 17 at (5, 78); its image tiles from 46 pixels in (`ImageTileOffset_X = -46`, [ui-panels.md](ui-panels.md)) |
| `0x10000014` / `0x10000015` | the talk-focus menu and its label ("Chat") |
| `0x10000016` | the entry: a one-line editable text element, 306 x 17, centred vertically, margins 2 and 2, at most 255 characters |
| `0x10000019` | Send |
| `0x10000522` .. `0x10000525` | the buttons that show floating chat windows 1 to 4 |
| `0x1000046F` | maximize / restore |

Each numbered button toggles its window on an admitted press and release. With the button still under
the pointer after the first release, a rapid second press and release at the same point toggles it
again. Starting hidden, all four windows opened on the first click and closed on the second in the
stock 1024 x 768 crawler retake. The pointer did not move between clicks.

## How a line is printed

The server sends a message's parts (the sender's name and id, the text, the chat type). The client
writes the sentence with fixed English formats (`ClientCommunicationSystem::Handle_Communication_HearSpeech`,
VA `0x572070`, and its neighbours):

- the player's own speech: `You say, "<text>"`;
- another speaker: `<name> says, "<text>"`; a tell: `<name> tells you, "<text>"`;
- a player's name (an id from `0x50000001` to `0x6FFFFFFF`) is a clickable tell link;
- channel, fellowship and allegiance lines add their prefix (`[Fellowship] ...`).

System, magic and combat lines arrive as text already. `ClientSystem::AddTextToScroll` (VA `0x5649F0`)
strips line feeds at either end and, with the time stamp option, prefixes `H:MM:SS ` (never for type
26). `ChatInterface::RecvNotice_DisplayFinalStringInfo` (VA `0x4F52A0`) then:

1. appends a line feed when the log holds text, in the new line's colour: lines are separated, not ended;
2. notes whether the log's last character is in view (below);
3. appends the time stamp (colour 12) and the message, in the colour of its text type;
4. trims the log past 10000 characters (`TruncateChatLog`, VA `0x4F4EF0`): the cut is 7500 from the end,
   moved to a line feed found within a tenth of the log before it, else after it, else exact;
5. if the last character was in view, scrolls to the end; otherwise sets the indicator to state 1.

Display Timestamps is Character option 33, secondary word bit 6. On the stock Character options page,
Apply changes that indexed option and saves the player module through `CPlayerModule::SaveToServer`
(VA `0x59B670`). The receiver is the module embedded at `CPlayerSystem + 0x30`, four bytes before
the `PlayerModule` base used by GetOption and SetOption. The option is deferred and goes in the
player-options snapshot instead of individual action `0x0005`. The time is local wall-clock time
when the line prints, with an unpadded 24-hour hour and two-digit minutes and seconds. Toggling
the option leaves existing lines as they were.

## Colours

The colours are a table in code (`ChatInterface::BuildChatColorLookupTable`, VA `0x4F3E20`) that replaces
the log's DAT colours, indexed by text type (ACE's chat type numbers). Each character keeps the colour it
was appended with. A clickable name takes the log's tag colour (property `0x1D`, `#00B200`).

| Text type | Colour |
|---|---|
| 2 (speech) | `#FFFFFF` |
| 3, 10, 19, 31 (tells received, social, fellowship) | `#FFFF3F` |
| 4, 11 (tells sent) | `#D2D264` |
| 5 (system) | `#FF7FFF` |
| 6, 15, 21 (combat, help, combat enemy) | `#FF3F3F` |
| 22 (combat self) | `#F57572` |
| 7, 17 (magic) | `#3FBFFF` |
| 8, 9 (channels) | `#FF9696` |
| 12 (emote, and the time stamp) | `#D2D2C7` |
| 13 (advancement) | `#3FDCDC` |
| 14, 27-30, 32 (abuse, chat rooms) | `#B4DCF0` |
| 18, 33 (allegiance) | `#EE921E` |
| 26 | `#FF0000` |
| any other | `#80FF7F` |

## Wrapping (`GlyphList::Recalculate`, VA `0x473BC0`)

The width is the element's less its left and right margins (364 for the log). A character's advance is
its leading bearing, width and trailing bearing; every line is as tall as the font's tallest glyph, with
no extra spacing.

- A break may come before a character when the previous one is a line feed (always), or when the previous
  one is white space (tab, carriage return, space) or either is East Asian, unless the character may not
  start a line (`! ) , . ?` and their full-width forms) or the previous may not end one (`(`).
- Walking the text: at a break opportunity the word restarts; a character that is neither space nor line
  feed and would carry its word past the width also starts a word there (a word wider than a line splits
  at the first character that overflows). A line ends at its last break opportunity once the line's
  visible width (trailing space or line feed not counted) passes the width, or right after a line feed.
- A text that ends with a line feed ends with an empty line. The preceding line's
  stored width includes that final line feed's font advance. Interior breaks
  trim it. Glyph setup (`0x474D60`) uses the current font's width lookup for
  the line feed. The Character Information report's font returns 5 pixels,
  which moves the final centered burden sentence 3 pixels left. The draw pass
  still skips the line feed itself.

## Drawing (`UIElement_Text::DrawSelf`, VA `0x467D30`)

The text is drawn clipped to the element, its first line at the top margin less the scroll offset; each
line starts at the left margin (left justified); line feeds draw nothing and do not advance. Each run of
characters is drawn as a text line in its colour, with no outline for the log.

The log's descriptor sets `UICore_Element_ObjectMode` (property `0xCD`) to 3. The live log owns a
surface, and the maximize button shares the main chat surface. `UIRegion::DrawChildren` (VA
`0x6A0B20`) skips children with their own object. `UIElementManager::DrawRegion` (VA `0x45B8A0`)
links the surfaced regions in tree order, and `UISurfaceObject::Render` (VA `0x695140`) submits the
main chat surface immediately followed by the log's. The glyphs therefore cover the maximize button
at the overlap, and the clear parts of the log surface let the button show through.

## Log selection

`UIElement_Text::MouseDown`, `MouseMove` and `MouseUp` (VA `0x469600`, `0x469880`, `0x469780`)
map a pointer to the wrapped glyph list using the text margins, scroll offset and line justification.
`GlyphList::FindPosFromLineAndPixels` (VA `0x473690`) snaps at half a glyph's advance. The press
sets the anchor, and held movement and release set the other end. Shift preserves the existing
anchor. Moving the selection end outside the visible rows scrolls its line into view.
`GetSelectedText` uses the ordered range, including explicit line feeds and without adding
feeds at wraps.

The draw pass reverses the colour bits of each selected glyph cell, leaving the log's alpha in place.
The rectangle starts at the pen, has the glyph's advance and line height, and is clipped to the log.
In a live drag across three drawn rows, 836 opaque white glyph pixels turned black and the transparent
parts of the log continued to show the world behind it.

On release over a linked name, `TextTag_IIDString::HandleClick` (VA `0x478C40`) forwards the tag to
the UI notice `0x186B2`. A live click in main chat and in the floating Speech log both called
`ChatInterface::StartTell` (VA `0x4F4E50`) on the same main entry. It put `@tell <name>, ` in that
entry, gave it the keyboard, and placed the caret at the end. A drag starting in the message and
ending on its name also fired the tag on release.

### Decal links in the hosted log

In the htpc comparison (#6855), stock rendered the loot coordinate as a
tag and a click set GoArrow's destination. Native Original View displayed
the parsed label but lost the tag at the hosted log boundary. Preserve each
plugin link's label span, ID, and payload in the main and floating logs.
The label takes the log's tag color. A release on that label passes its ID
and payload to the same Decal chat click event used in Remastered. A release
on a speaker tag still addresses the main chat entry. Adjacent plugin tags
remain separate hit targets, and wrapped labels keep the same payload on
each visible line.

## Scrolling

- The scrollable height is the lines' heights plus the top and bottom margins; the view is the element's
  height (73). The offset is clamped to the content less the view; the scrollbar's proportion and position
  follow it as for an item list.
- **In view.** The last character is in view when the offset is at most its line's top and that top plus
  the font height (at most the view) is within the view (`IsPositionInView`, VA `0x468D30`).
- **To the end** (`ScrollToPosition`, VA `0x469440`): the last line's top, or, when that line is below the
  view, its bottom at the view's bottom; clamped. The first visible line can show cut at the top.
- **Steps** (`InqScrollDelta`, VA `0x468C40`): a line is the height of the line at the view's top (at most
  the view); a page is the view less that line (at least a line). Arrows step a line, the track a page,
  the wheel a line per notch.
- **Indicator.** A line arriving while scrolled up sets `0x1000048C` to state 1; clicking it scrolls to
  the end and sets it to `0xD`.

## The input line

- The entry inserts printable characters (up to 255); Enter sends its text to the command processor with
  the talk focus, adds it to a 100-line history (Up and Down recall it) and clears it; unless the "stay in
  chat mode" option is on, the entry then gives up the keyboard. Escape gives it up. Send (`0x10000019`)
  sends as Enter does.
- **Caret.** While the entry has the keyboard, a one-pixel bar in its text colour, as tall as the font,
  after the character before the cursor; it blinks at Windows' caret blink time (530 ms by default) and
  shows at once whenever the cursor moves. A one-line entry wider than its box scrolls so the caret is two
  pixels clear of the right edge.
- The talk-focus menu routes the line and sets its label; it does not change the text.
- On the native backend, Original View's retail main entry remains available
  regardless of the selected Remastered chat tab. Selecting Combat in
  Remastered must not collapse the keyboard field when retail adopts it.
  Enter, Tab and an unbound chat-start key address that retail entry without
  changing the Remastered tab selection. Returning to Remastered restores that
  tab's normal entry visibility; Combat remains a read-only tab. A retail log
  link may prepare a tell without selecting a Remastered tab.
- **States.** While it has the keyboard the entry is active (state 4: image `0x060011AB`, the strip's
  gradient with a yellow top and bottom row, and the yellow 1 x 17 sides `0x06004D67`); at rest it is in
  its default state and draws no image of its own, so the strip's shows.

## Opacity

`ChatInterface::ListenToGlobalMessage` (VA `0x4F44A0`) advances the fade on global message 3. The window
targets opacity 1.0 during mouse-over or while its text entry has the keyboard, and 0.5 when neither is true.
Each update moves by 5% of the difference between the two endpoint opacities, with the result
clamped at the current target. The window's drawing takes the alpha as a whole, including the log.

## Talk focus

The main chat menu `0x10000014` takes its popup `0x1000001C`, list `0x1000001D` and entry template
`0x1000001E` from layout `0x21000006`. The label is `0x10000015` in the main window.
`gmMainChatUI::InitTalkFocusMenu` (entry construction starts at VA `0x4CE913`) adds these rows in order.
The strings resolve through table enum `0x10000001` to `0x23000001`. Focus is enum property
`0x1000000B` on each routing entry.

| Row | Row string id | Caption string id | Focus | Action or route |
|---:|---|---|---:|---|
| 0 | `0x01352C3E` | -- | -- | Squelch selected (label updates when opened) |
| 1 | `0x0B796878` | `0x0AC83FD8` | 5 | Monarch |
| 2 | `0x0996BD9E` | `0x06E0DA84` | 2 | Selected |
| 3 | `0x0AFB675E` | `0x00C6742E` | 4 | Patron |
| 4 | `0x0DE0DF1C` | `0x0AAECB75` | 1 | All |
| 5 | `0x05B77893` | `0x06662133` | 6 | Vassals |
| 6 | `0x05A0D633` | `0x066FA1D3` | 3 | Fellows |
| 7 | `0x05D29665` | `0x00ACA975` | 7 | Allegiance |
| 8 | `0x049928AC` | `0x07687F4C` | 8 | General |
| 9 | `0x00A2BA45` | `0x07016B15` | 9 | Trade |
| 10 | `0x0DE0E997` | `0x0CB74A47` | 10 | LFG |
| 11 | `0x07F278A9` | `0x0CE722B9` | 11 | Roleplay |
| 12 | `0x01641C19` | `0x04B54BB9` | 12 | Society |
| 13 | `0x0ED07159` | `0x050D6629` | 13 | Olthoi |

The live popup fills across two 191-pixel columns, then moves down in 17-pixel rows. At 1400 x 868
with default layout, the menu is at (5, 846). On its first open after login the popup takes the top
from the 104-pixel template, at (5, 742), and expands to 382 x 121. The list starts two pixels down.
On the next open, its existing 121-pixel height puts the top at (5, 725).
Unavailable entries take state `0x0D`; Squelch Selected and Tell Selected both take that state
with no selected target or with the player selected. With no target, the opened Squelch row uses
the text of table row `0x0FACDE34`, which ends after "(ignore) ". `gmMainChatUI::HandleSelection`
(VA `0x4CE1B0`) marks the chosen route
with `0x10000001`. General changes the label to `Gen` and All changes it to `Chat`. After those
routes were chosen, the list reported selection index -1 while the chosen row used the checked state.

## Buttons

- `0x10000522` .. `0x10000525` show state 6 while their floating chat window is shown and 1 while hidden;
  a click toggles the window. All four gameplay elements inherit layout `0x2100005B`, root
  `0x100004F7`. The root's authored size is 250 x 108 and the gameplay layout places each window
  at 250 x 104. The first floating window at its default (0, 35, 250, 104) has log
  `0x10000011` at (5, 25, 224, 56), scrollbar `0x10000012` at (229, 25, 16, 56), and entry
  `0x10000016` at (5, 81, 202, 18), relative to the window. Its new-text indicator is also `0x1000048C`.
  Gameplay setup fills title element `0x100004D9` from table `0x23000001`, using rows
  `0x0997AF25`, `0x0997AAB5`, `0x0997AA45` and `0x0997AA55` in window order. The close button
  is `0x1000052A` and the title drag area is `0x10000529`.
- The default floating filters for Speech, Allegiance, Fellowship and Channels are `0x101C`,
  `0x40C00`, `0x80000` and `0x78000000`. A live read of `ChatInterface::TypeIsActive`
  (VA `0x4F3B70`) during local speech saw those masks on window ids 2 through 5. The filter is
  a bit per retail text type. A hidden window still collects matching lines. Its close button
  hides the same window that the numbered button reopens.
- Plain text from a floating entry uses local speech independently of the main window's talk
  focus. With Trade selected in main chat, a live Send from the Speech window emitted game
  action `0x15` on queue 3. The same plain-text test from the main entry emitted a Turbine Chat
  send to ACE's Trade room on queue 4.
- Each floating entry keeps its own 100-line input history. With different lines sent from
  Speech, Allegiance, and main chat, Up in Speech recalled only its own line. Down past the newest
  line cleared a draft that had been present before Up. Down also cleared a draft with no line
  currently recalled (`ChatInterface::SelectCommandFromHistory`, VA `0x4F4690`).
- `0x1000046F` toggles maximize (`gmMainChatUI::HandleMaximizeButton`, VA `0x4CDAC0`). It keeps
  the current left and width. On maximize, it saves the top and height and adds half the parent
  height (rounded down) to the current height. If the top is in the upper half and the old bottom
  is short of the parent's bottom, the top stays where it is. Otherwise the top moves up by half
  the parent height, with a minimum of zero. The new bottom is clipped at the parent's bottom,
  and the button takes state `0x10000047`. Restore uses the saved top and height and sets state
  `0x10000048`. The hosted chat clamps the restored box to fit within the current viewport even
  when it has shrunk since maximize.
  - The size-box toggle changes the live rectangle for the current UI session. At 1024 x 768,
    stock expanded the default 100 px panel to 484 px and reopened at 100 px after logout while
    expanded. Original View keeps the ordinary layout underneath the toggle. The next login
    places chat from the active layout file or saved window geometry, with the gameplay layout's
    default when neither supplies a box. A deliberate move or resize still stores the edited
    position or size. In Original View, a move while expanded also moves the restore position,
    and a manual resize becomes the ordinary box immediately. An explicit `@saveui` still
    captures the live boxes, as described in
    [UI layout state](ui-layout-state.md#local-layout-files).
- A chat resize (`ChatInterface::ResizeTo`, VA `0x4F4640`) tests whether the log follows the end
  before the size changes. If so, it scrolls to the end again after reflow.

## Log font face and size

The retail client stores the chat typeface and size separately. Its initial values are face 2
(Palatino Linotype) and size 1 (Small). `ChatInterface::RecvNotice_FontSettingsChanged`
(VA `0x4F50C0`) resolves `Chat_<Face>_<Size>` through the portal FONT enum map, replaces the
font of the existing glyphs and sets the font for subsequent text.

In the installed 2015 portal DAT, category 9 (FONT) in the master enum map leads to
`0x25000012`. Each chat face has five consecutive enum values in the order Tiny, Small, Medium,
Large and XL.

| `UI.ChatFontFace` name | Tiny enum | Small font DID |
|---|---|---|
| `Arial` | `0x10000004` | `0x40000027` |
| `CourierNew` | `0x10000009` | `0x4000001A` |
| `PalatinoLinotype` | `0x1000000E` | `0x40000000` |
| `Tahoma` | `0x10000013` | `0x40000009` |
| `TimesNewRoman` | `0x10000018` | `0x4000002B` |

Original View reads the face from the shared retail preference, including the Config page's preview.
The existing Original View Chat Font Size setting supplies the size, shared by all characters.
The main and floating logs use the glyphs and metrics from the selected DAT record. Missing or
unknown faces use Palatino Linotype, and its size-specific stock DIDs also provide the fallback
when a selected font record is absent. The entry keeps its layout font.

A font change rewraps retained text and keeps the selection. It keeps the old scroll offset in
pixels, clamped to the new content bounds. In a live Small-to-XL change the content height grew
from 336 to 506 pixels and the offset stayed at 263.

## Retained login history

A hosted log can join a retail session that already has text. On request, the bridge copies
the retained UTF-16 glyphs of Main, Speech, Allegiance, Fellowship and Channels from their
stock text elements. Each window keeps its own colors, links, timestamps and explicit line
breaks. Wraps are recomputed for the current font and box. A valid empty log has a presence
bit and zero glyphs. The stock log caps the retained text at 10,000 code units.

The v190 extension pairs the response with the request serial and character login epoch
under a seqlock. It is sampled on the retail thread immediately after publishing the UI
event ring. The response records that ring's next sequence. Each window displays any sampled
glyphs followed by live lines at or after that sequence, even when its stock log was unavailable. History
is display state and does not replay notifications, unread counts or semantic chat events.
The host drops the snapshot when the retail login ends or changes.

## Local clear and title commands

The command's source is the window where its entry was committed. Both `/` and
`@` prefixes and command names are case-insensitive.

`ClientCommunicationSystem::DoClear` (`0x56F3B0`) sends the local
ClearChatBuffer notice with that source window id. If its first argument is
`all`, ignoring case, it uses window id zero instead, clearing every chat
window. Other arguments, including arguments after `all`, do not change the
result. It prints nothing, sends no game action, and does not erase command
recall history. New messages still append normally.

The native presentation keeps a per-view arrival cutoff rather than deleting
shared lines. Original View clears its main chat or the originating floating
window, including any imported retained text. Remastered clears the active
tab. `all` clears all retail windows and all Remastered tabs. A view rebuild,
filter change or view toggle cannot restore text cleared from that view;
other views retain their own text. These cutoffs end with the world session.

`DoTitle` (`0x57B410`) joins its arguments with spaces. Sources 1 and 8
(main chat) print `This command must be issued from a popup chat window.`
before checking the arguments. A popup with no title prints
`You must provide a new title for the window.` A title of 99 or more UTF-16
units prints `Window title length cannot exceed 100 characters.`; the
effective accepted limit is 98 units because the stored length includes its
terminal NUL. These errors are ordinary chat type zero, directed to the
originating window. Native local errors stay in that originating view and
window or tab; they do not appear in sibling tabs or increment their unread
counts. A valid title sends the local SetChatWindowTitle notice
(`0x47A3A0`) and prints nothing.

Each floating window (ids 2 through 5) keeps its title as the literal
StringInfo property `0x1000008D` in its per-window gameplay-options struct
under array `0x1000008C`. Its next normal player-module save (`0x01A1`,
periodic or logoff) persists the title; login restores it. An absent title
keeps the layout's string-table title. Renaming sends no chat message or new
game action. Native uses the same archive field and save path. Original
View's four popup windows accept `/title`; Remastered gives the popup-window
message and retains its existing tab Rename menu and its own tab-name limit.

## Per-character text filters

`ChatInterface::UpdateFromPlayerModule` (VA `0x4F4580`) reads the window's unsigned 64-bit
filter at property `0x1000007F`. Main uses player-module window id 8. Speech, Allegiance,
Fellowship and Channels use 2 through 5. `TypeIsActive` tests the appropriate bit of the
effective mask at `ChatInterface +0x618`. The UI element lookup returns the subobject at
`ChatInterface +4`. A live check matched all five window ids at `+0x5FC` and their log
pointers at `+0x610`.

The v192 bridge publishes the effective stock masks with the retail layout seqlock. The
native backend takes saved masks from the character's decoded gameplay property archive.
An explicit zero mask excludes all text types. A missing mask leaves the hosted defaults.
Each live line keeps its window routing at arrival so reopening a log preserves the old
routes after a filter changes. The retained stock snapshot already holds each window's
accepted text. Filter projection does not edit the player's saved options.

## Logging chat to a file (`/log`)

The `@log` / `/log` command (`ClientCommunicationSystem::DoSetOutput`, VA `0x57F200`) copies the chat
the player sees into a text file. Checked against the installed client, and live on stock (#5964):

- **`/log <name>`.** If the name's extension is empty, `.txt` is appended (`log` becomes `log.txt`;
  `chat.log` is kept). `StartCopyOutputToFile` (VA `0x57D670`) closes any open log first (below), then
  opens the name with `fopen(name, "a+")`. That is append, text mode, so lines end CRLF. A relative name
  resolves against the client's working folder, the Asheron's Call install folder. On success the
  client prints `Copying chat to <name>.  Run command again with no arguments to turn off logging.`
  (two spaces after the full stop), after the open, so that line is the first one written. On failure it
  prints `Failed to redirect to file <name>!`.
- **Bare `/log`.** With a log open, `CloseLogFile` (VA `0x57BA90`) prints `Chat log <name> closed.` while
  the file is still open, so that is its last line, then closes it. The command then prints `Chat output
  now directed only to the screen.`, which reaches only the screen. With no log open it prints `Please
  specify a file to append chat messages to.`
- All of these are ordinary chat lines of type 0.
- **What is written.** `ClientSystem::AddTextToScroll` (VA `0x5649F0`) writes each line it prints:
  - after the plugins' `OnChatText` (a line a plugin handles is neither shown nor written);
  - after stripping line feeds at either end (and censoring, with the profanity filter on);
  - never a centre-screen line (type 26);
  - the time stamp prefix when Display Timestamps is on, then the line, as `fprintf("%ls%ls\n")`.

  The text is the sentence the log shows (`You say, "..."`, `<name> tells you, "..."`, a combat or
  system line as printed). `%ls` converts through the C runtime's narrow code page.
- **Long lines.** A line that writes more than 2048 bytes goes to the file only. The screen shows
  `Wrote long string (<n> characters) to log file instead of to the screen.` in its place.
- **Lifetime.** The log stays open across logoff and character changes. Only a bare `/log`, another
  `/log <name>`, and client shutdown (`ClientCommunicationSystem::OnShutdown`) close it. Shutdown writes
  the `Chat log <name> closed.` line too.

**Native.** The native backend recognises `log` after the Decal plugins' first look at the typed line,
sends nothing to the server, and hands the argument to the UE chat log. That log writes the line it adds
at the point every shown line passes, so the file holds what the player saw:
- the retail sentence for speech and tells (as the hosted window shows it), with the time stamp when
  Display Timestamps is on;
- never a centre-screen line, nor a Mattekar-only line that retail would not print.

A relative name resolves against the installed client folder (the folder the DATs are read from). A
full path is taken only inside that folder or the player's Documents, as `/loadfile`'s
([native-gameplay-input.md](native-gameplay-input.md), "Chat scripts"); any other fails as an
unopenable file does. The file is closed when play ends, with the closing line written. Characters outside Windows-1252 are written
as `?`. The long-line diversion and the profanity censor are not reproduced: the whole line is written
and shown.

## Not covered

- The centre-screen lines (type 26) are left out of the hosted chat.
- The retail typeface preference is still open.
