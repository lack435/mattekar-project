# UI map (the World page)

How the 2015 client shows its map: a page of the panels window ([ui-panels.md](ui-panels.md), "The panels window"),
the World page, whose Map tab is one fixed painted image with the player's and the house's markers, the coordinates
and a date and time line. There is no zoom, no pan, no dungeon or local map. VAs are from the disassembly.

## The page

The World page is panel 16 of the panels window (`WorldPanel_Field` `0x1000018C`), layout `0x21000027`
(`classic_world`), root `0x100001F2` (`RootWorld_Field`, a tab panel, 300 x 600). The toolbar's World button
(`0x1000019A`, [ui-toolbar.md](ui-toolbar.md)) and the `ToggleWorldPanel` input action (`0x10000016`, retail's F10)
open and close it; the root's visibility toggle is that action.

| Element | Name | Box | Notes |
|---|---|---|---|
| `0x100001F3` | MapTab | 0, 0, 138 x 25 | text "Map" |
| `0x100001F4` | HouseTab | 138, 0, 138 x 25 | text "House" |
| `0x100001F5` | CloseWorldPanelButton | 276, 0, 24 x 25 | click action `0x10000016` |
| `0x100001F6` | MapPage | 0, 25, 300 x 575 | base `0x100001E8` of layout `0x21000026` (gmMapUI) |
| `0x100001F7` | HousePage | 0, 25, 300 x 575 | base `0x100001E5` of layout `0x21000025` (gmHouseUI) |

The tab records open the Map tab first (the tab states are those of [ui-panels.md](ui-panels.md), "Tab panels": `0x0C`
open, `0x0B` closed).

The Map tab (`classic_map`, root `0x100001E8`, element type `0x10000026`, 300 x 600) holds a background and, in a
300 x 330 field centred vertically (`MapArea` `0x100001EA`, at y 135):

| Element | Name | Box (in its parent) | Notes |
|---|---|---|---|
| `0x100001EB` | Map_DateTimeLabel | 21, 4, 227 x 30 in MapArea | centred text |
| `0x100001EC` | Map | 21, 36, 257 x 267 in MapArea | the image `0x0600127D`; marker box properties |
| `0x100001ED` | Map_PlayerPosition_Icon | 17 x 16 in Map | image `0x06004D10` |
| `0x100001EE` | Map_HousePosition_Icon | 8 x 8 in Map | image `0x06004D11`; tooltip "Your House"; a green hover outline |
| `0x100001EF` | Map_CoordinateLabel | 21, 303, 257 x 20 in MapArea | the coordinates |
| `0x100001F0` | Map_MapNote | 10 x 10 | the town hot spot template (a sibling of the root) |

The image is one 257 x 267 R8G8B8 RenderSurface in `client_portal.dat`: the painted Dereth with its town glyphs and
compass rose. It is drawn 1:1, never scaled. The Map element's properties give the marker box: `UI_Map_MapX0` 6,
`MapX1` 247, `MapY0` 8, `MapY1` 258. Fitted to the panels window's 300 x 362 page container (the Map tab's page then
337 high under the tabs, the map's field centred in it) the map stands at (21, 64) in the page, by the core's placement;
not yet compared with a retail capture.

## gmMapUI

`PostInit` (`0x4A1FA0`) finds the labels, the markers and the map, reads the marker box, and creates 53 town hot spots
from the note template (`AddMapNote`, `0x4A1EE0`): a button each, moved and sized over its town's glyph from a table in
the executable, with the town's English name as its tooltip. `AddMapNote` creates the template (`Map_MapNote`, named by
the Map element's properties `0x47` and `0x48`) as a child of the Map (`UIElementManager::CreateChildElement`), moves
and sizes it, and sets the name as its tooltip. The names are hardcoded English, not string-table rows. The boxes, in the
Map's pixels, are about one glyph each: Holtburg 164, 77, 9 x 8; Aerlinthe Island 178, 20, 11 x 12; Singularity Caul
Island 6, 239, 15 x 16; Zaikhal 123, 112, 7 x 6 (the full table is in `AcMapRetailLayout.h`'s `GetMapNotes`).

The note template and the house marker are the same kind of button: a rollover button (`0x13`) whose states 1 (rest)
and 2 (hovered) pass to a `Field_ThinGreenOutline` child (`0x100001F1`, base `0x100002B7` of layout `0x21000042`: four
1-pixel edges of image `0x06004CC9`), which state 1 hides and state 2 shows. A note has no image of its own, so it is
invisible but for that outline while hovered; its tooltip uses the standard template (`0x10000398` of `0x21000041`). The
house marker's layout gives it its "Your House" tooltip (string `0x0F69F1C5` of table `0x23000001`) and hides it (`0x3B`)
until `Update` places it.

`Update` (`0x4A21E0`) runs as the page shows and then every 5 seconds while it shows (a global tick checks the time), so
the markers lag by up to 5 s:

1. **Date and time:** "Date: " and the game date, a line break, "Time: " and the time-of-day name, from the client's
   GameTime (`GameTime::GetDateTimeString`, `0x5A78B0`; [game-time.md](game-time.md)); a space each without one
   ("Date:  " and "Time:  "). The text is set only when it changed.
2. **The player:** in any EnvCell (`CPlayerSystem::IsOutside` false: a dungeon or a building's interior) the coordinates
   are blank and the player's marker hides. Outside, `InqPlayerCoords` (`0x560E00`) gives the land cell's coordinates,
   `(lcoord - 1024) * 0.1 + 0.5` each, in steps of one 24 m cell. The line is `"%.1f%s, %.1f%s"`: the north-south value
   and N or S, then the east-west value and E or W, each without its sign; the letter is empty when the value is
   exactly 0 ("42.1N, 33.6E" at Holtburg). A failed query outside leaves both 0.
3. **PlaceMarkerOnMap** (`0x4A1BE0`): for a marker of width w and height h at coordinates (x east, y north), with the
   marker box W = x1 - x0 + 1 (242) and H = y1 - y0 + 1 (251):
   - left = x0 - w / 2 + (W * (10x + 1024) / 2048);
   - top = y0 - h / 2 + (H * (2047 - (10y + 1024)) / 2048);
   each quotient truncated toward zero, so north is up. Then the marker moves there (in the Map's pixels) and shows.
   Holtburg puts the player's marker's centre at (166, 81). The marker has no heading; there are no other markers.
4. **The house:** the owned house's position (HouseData, from the house notices; a house of type 4 is not kept) through
   its outside cell (`Position::get_outside_cell_id`, the land cell under its origin) and the same placement; with none
   the house marker hides. Its button shows the thin green outline while hovered and the "Your House" tooltip.

The only click: a PSR's press inside the marker box teleports there (`CM_Advocate::Event_Teleport`). Everyone else's
press does nothing.

## How Original View hosts it

`UAcRetailMapDomain` builds the World page from the player's DATs and shows it as
the panels window's page (`UAcRetailUiDomain::HostPanelPage`), opening on the Map tab with both markers hidden until the
first update. As `PostInit` does, it creates the 53 town hot spots under the Map from the note template
(`IAcOriginalViewRetailWindow::AddTemplateChild`, the core's `FUiPanel::AddTemplateChild`: the template placed at the
note's box, its outline re-anchored to the size) with run-time ids from `0xA0000000`, and sets each name as its
tooltip. They draw, take the pointer and show tooltips as layout elements do, and the window creates them again when it
is rebuilt. A note sits in the Map's sibling order by Z level and read order, under the house marker, so where the two
overlap (Holtburg's west edge) the house marker's tooltip shows; retail's order there is not verified. A click on a note
does nothing. The house marker's tooltip and outline come from its layout. While the host shows retail's UI the Mattekar Map window's open, close and toggle reach it
(`UAcMapDomain`'s window hooks and its `ui.map` key, which the retail keymap binds to F10), so the toolbar's World button
and the map key open and close it, and the World button's on image follows it. The close button closes it; another page
opened over it closes it, as `gmPanelUI` shows one page at a time. Outside Original View the Mattekar map is unchanged.

The Map tab updates as it opens and then every 5 seconds while shown, as `Update` does:

- **The date and time** on the region calendar of the player's portal DAT (read once), at the frame's
  `AcLighting.game_time`: the client's `Timer::cur_time` from the bridge, the clock `GameTime` runs on, or the native
  session's synchronized clock. The core computes `GetDateTimeString`'s two strings afresh at that time
  (`AcCore::FormatCalendarDateTime`; the arithmetic is in [game-time.md](game-time.md)), and the label reads
  "Date: <date>\nTime: <time>". Without a calendar or a valid lighting clock each string is a space, as retail shows
  without a `GameTime`.
- **The player** from the bridge's map player snapshot (`AcMapPlayerSnapshot`, the client's own `IsOutside` and
  `InqPlayerCoords`) for the current bridge epoch and player. The native session gives the player's cell instead: a land
  cell is outside, at its coordinates; any other cell is an EnvCell. Until a reading for the current player arrives the
  page tries again each frame.
- **The house** from the housing model (`UAcHousingModel`): an owned house, not of type 4, at the land cell under its
  position's origin. An unknown or unowned house hides the marker. Both backends fill the model's house position.

## House report

The House tab uses the `classic_house` layout `0x21000025`, with list `0x100001E6` and row template `0x100001E7`.
Both tabs share the World page. Pressing a tab shows its content and sets its open state `0x0C` while the other takes
state `0x0B`. The initial tab is Map. Closing and reopening World in the same session keeps the selected tab.

`gmHouseUI::DisplayHouseData` (`0x4A36B0`) presents the purchase requirements, rent paid and required, purchase date,
end of the current maintenance period, next maintenance due, landscape coordinates, payment status and purchase
eligibility. Apartments omit the location. The current maintenance period starts at the housing snapshot's rent
time. A period is 30 days for landscape houses and 90 days for apartments. The next payment is due at the current
period's end while rent is still owed, or one period later once all rows are paid or maintenance is waived.
The report uses one fitted text row per section, with the installed font, wrapped lines and bottom margin. The retail
client sets the row's fit-to-text property (`0x29`) at run time. Purchase and rent quantities are grouped into comma-
separated lists. The rent row shows paid/required quantities, and the status uses green when rent is covered.

The report preserves stock's text: "The purchase price for this dwelling is:", "Rent:", "Bought:",
"This maintenance period ends:", "Maintenance is next due:" and "Location:". With no house it says
"You do not currently own a house." Paid or waived rent says "The maintenance has already been paid
for this period. You may not prepay next period's maintenance." The unpaid warning at `0x5BC4A0` is
"Warning!  You have not paid your maintenance costs for the last <days> day maintenance period.  Please
pay these costs by this deadline or you will lose your house, and all your items within it.", with
30 days for a landscape house or 90 for an apartment. Its double spaces are literal.

During the purchase wait, stock says "You may buy another landscape house at <time>. This restriction
does not apply to apartments." Once the wait expires it says "You may buy another house immediately."
without a house, or "You may buy another house immediately after you abandon this one." while owned.

The landscape purchase wait uses the local player's integer quality 199 and the real-time clock. The wait ends after
30 days and does not cover apartments. After the wait, a player who still owns a house must relinquish it before buying
another. Dates use local time. An explicit no-house response produces the unowned report. Without a housing response,
the report stays empty. Both backends supply the housing snapshot and local player qualities through their existing
models. The report refreshes when shown and at the same five-second interval as the Map. House is read-only. Buying
and paying remain on [Slumlord](ui-slumlord.md), and the PSR click to teleport remains outside the hosted Map.
