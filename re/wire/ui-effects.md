# In-world spell effects

The indicators in `INDI` (layout `0x21000071`, root `0x10000610`) are the
beneficial button `0x100000F5` and harmful button `0x100000F6`. The mode
attribute `0x1000000C` is 1 and 2 respectively. The indicator update (VA
`0x4E76E0`) tests the matching list's count in the player's enchantment
registry. It sets normal state 1 for a non-empty list and ghosted state
`0x0D` otherwise. The button setter (VA `0x472160`) also sets the
ghosted property; a ghosted button cannot send a click (VA `0x4724A0`).
The two click actions are `0x10000006` and `0x10000007`.

The [panels window](ui-panels.md#the-panels-window) holds both pages. Layout
`0x2100001B` derives the root for panel 4 (`0x1000011F`, beneficial) and
panel 5 (`0x10000121`, harmful) from `0x10000122`. The beneficial root has
the remember-previous-page flag `0x10000049`. The minimize button
`0x100000FC` closes its own page. The list `0x10000123` scrolls separately
from the detail text `0x10000126`.

The page walks the current enchantment registry (VA `0x4B8F70`), looking up
each low-16-bit spell id in the spell table. The helpful flag (bit
`0x04` in the spell definition) separates the two lists (VA `0x4B82E0`).
Missing spell definitions are skipped. Rows insert before the first name
whose byte string compares greater (VA `0x4B84E0`).

Live stock checks in Tufa show one winner per spell category. Strength Self
II hides the still-timed Strength Self I, which returns when II expires. An
equipped wand's sustained Item Enchantment Mastery Self II similarly hides
timed I until the wand is removed. A newer timed Mana Conversion Mastery
Self II wins over the wand's equal-power sustained record and shows its
countdown. These outcomes follow the [unfiltered enchantment category
selection](qualities.md#selection-and-application).

The row template `0x10000128` is 300 x 32. Its icon field `0x10000129`
uses the composed spell icon (VA `0x4F31C0`), its name `0x1000012A` uses
the full spell name as input, and its time field `0x1000012B` is
right-aligned. Time comes from enchantment start plus duration minus
client time. The formatter at VA `0x4F2860` leaves the field empty for a
negative time. Otherwise it truncates seconds and shows minutes and
two-digit seconds, adding hours and padding the minutes when hours are
nonzero. While the page is visible, the timer update runs about once
per second (VA `0x4B8B60`, VA `0x4B8290`). Display Spell Durations,
indexed player option 21, gates this countdown through
`PlayerModule::SpellDuration` (VA `0x5D4110`). An off setting leaves the
countdown blank; the effect name, icon and description remain visible.

The name field has the string trailer property `0xC7`.
`UIElement_Text::OnSetAttribute` (VA `0x46A8D0`, case `0xC7`) enables
truncation and resolves the trailer. For a single line wider than the
field, the text fitter (VA `0x467210`) reserves the trailer's width before
choosing the last fitting glyph. Property `0xD0` additionally makes
retail publish the full text as a tooltip while truncated.

Selecting a row toggles its base spell id (VA `0x4B8EB0`), so rows for
different layers of the same spell share the selection state. The
detail updater at VA `0x4B8BB0` sets selected rows to 6, other rows to 1,
and displays the spell name, a blank line and its description. The
empty and no-selection prompts come from table `0x23000001`, keys
`0x0C8B7BF3` and `0x080E6E5C` respectively. Confirmed on the 2015 client
with a 61-enchantment beneficial list, one selected spell, and an empty
harmful page.
