# Retail character pages

Both character entries use the [panels window](ui-panels.md). The installed
English layout mounts them in the window's 300 x 362 page container.

| Panel | Layout and root | Use |
|---|---|---|
| `3` | `0x2100001A`, `0x1000011B` | Character Information |
| `11` | `0x2100002E`, `0x10000227` | Attributes, Skills, and Titles |

The installed Character Information and Skills Management layouts have no standalone Augmentations or Property tab.
Augmentation ranks are part of the scrollable Character Information report. Property is shown under the [World panel's
House tab](ui-map.md#house-report). The Original View CharacterSheet gate refuses the corresponding Remastered-only
tab selectors 3 and 5 on both backends.

## Character Information

The title and close button sit above one scrollable text element
(`0x1000011D`), bound to scrollbar `0x1000011E`. The text includes the local
character's birth, play time, death count, innate traits, and activity ranks.
The root has bool `0x10000049` set. Opening it over the ordinary Skills page
hides Skills and remembers it. Hiding the Character Information element
restores Skills in the same panels window. The visibility change sends the
notice after the element has hidden. Broadcasting the hide notice while
the element is still visible can trigger a second hide notification and
end with the panels window hidden.
Opening an ordinary page over Character Information drops the remembered
page. Hiding an inactive page affects only that page.

The report built at VA `0x4BB420` reads the local player's qualities. The retail-backed host reads the message shadow,
and the native host uses the current native session's retained character snapshot. Its
birth, play time and deaths block (`0x4B98D0`) reads integer keys 98 (Unix birth
time, formatted in local time), 125 (played seconds), and 43 (deaths). Zero,
one, two, and more deaths have different string rows in table enum
`0x10000001`. The innate attribute block (`0x4B9400`) reads the initial value,
in order 1, 2, 4, 3, 5, 6. The chess and fishing block (`0x4B9550`) reads
integer keys 181 and 192, with defaults 1400 and zero.

The resistances and recovery block (`0x4B9B40`) uses base Strength and
Endurance. The natural and drain resistance rank uses their sum, with inclusive
upper limits 200, 260, 320, 380 and 440. Recovery uses Strength plus twice
Endurance, with inclusive upper limits 200, 346, 470, 580 and 690. Both use
the same six ranks. The installed string table supplies the report's labels
and interleaves the formatted values.

The lower report tests integer keys 354, 355 and 362 for melee, ranged and
summoning masteries (`0x4B9C90`). Ranged values start at 8; melee and summoning
start at 1. A zero mastery does not add a line.

The Luminance header follows mastery. The optional rows all read positive
integer qualities and resolve their text in the UI table enum `0x10000001`.
Their count token is `NUM_AUGMENTATIONS`. The lower block emits rows in this
order:

| Group | Keys in report order | Count |
|---|---|---|
| Luminance damage, reduction, critical damage, critical reduction | 333, 334, 335, 336 | For each, show up to five base ranks, then a separate specialized row for the remainder. |
| Other Luminance | 338, 339, 340, 342, 343, 344, 365 | Multiply keys 339 and 340 by five and 344 by two. Use the rank for the others. |
| Attribute augmentations | 218 through 223 | Rank. |
| Resistances | 240, 241, 242, 243, 327, 244, 245, 246 | Rank. Nether goes between acid and fire. |
| Specialization and pack slot | 224 through 228, 293, 229 | Presence. |
| Carrying capacity, death item loss, spells past death, critical defense, bonus XP, salvage, imbue, regeneration, spell duration | 230 through 238 | Rank for 230, 231, 235, 237 and 238. Presence for the others. |
| Magic schools, skilled combat, flat rating, critical and Jack of All Trades | 294 through 297, 328, 300 through 302, 309, 310, 298, 299, 326 | Pass the rank through key 310. The final three are presence rows. |

The carry rank has an additional line in the separate load block. The displayed load follows
the inventory's weight and capacity; the report describes how many burden
units are over capacity, and the carrying-capacity augmentation uses key 230.

## Skills management

The toolbar's Skills button toggles panel `11`. Its type-8 root opens the
Attributes tab by default. The tab buttons `0x10000228`, `0x10000229`, and
`0x10000538` open Attributes, Skills, and Titles respectively. The close
button is `0x1000022A`.

Attributes and Skills share a base layout (`0x21000045`, `0x1000022F`).
They differ in the contents of the scrollable rows and the kind of selected
entry the training controls act on. The Titles tab uses `0x2100005E` and
root `0x1000052D`.

The shared name header (`0x10000231`, update VA `0x4F1400`) prefixes the
character's name with the allegiance rank title. It reads rank integer 30,
heritage 188, and gender 113 from the current character qualities and
passes them to the installed client's title lookup (`0x5B7A40`). It is
independent of the selected display title on the Titles tab and does not
require opening Social. An unresolved rank leaves the name unchanged.

### Selected advancement footer

The selected footer title is child `0x1000024E` under the active footer,
not the first child with that id in the window. An attribute or an untrained
skill uses plain parent `0x10000241` (state `0x10000012`). A trained skill
uses parent `0x10000247` (state `0x10000013`), which contains the next-rank
XP meter. Stock selects these branches at `0x49C310`. Reversing them puts
the trained skill's blue meter over the untrained skill's credit label.

The installed attribute and trained-skill routines (`0x49D4F0`, `0x49BAD0`)
format `Name: effective`. The vital routine (`0x49D920`) formats
`Name: current/effective-max`. A nonzero effective-minus-raw difference
adds ` (+n)` in green or ` (-n)` in red, leaving the prefix in the layout's
normal color. Vital and skill footers first append a negative vitae delta
in cyan (`0xFF7FFFFF`), then subtract that delta when computing the other modifier.
The vitae delta rounds `raw * multiplier` with a 0.5 bias before subtracting
raw (`0x4F1C30`, `0x4F1D90`). It uses the unrounded multiplier; the
percentage rounded for the Vitae panel is insufficient. Raw skill queries
exclude effective-only bonuses such as Jack of All Trades, and read the
active backend's qualities even when there is no retail message shadow.
The host replaces text and color ranges independently; every footer update
supplies its complete range list, including an empty list to clear modifiers.
Repeating the same text is a no-op and never implicitly changes its styling.

The untrained routine (`0x49B5C0`) shows only the skill name in its title.
Line one is `Skill Credits To Train:` and the training cost; line two is
`Skill Credits Available:` and the remaining available credits. The
installed rows are named `ID_StatManagement_Footer_SkillCreditsToRaiseLabel`
and `ID_StatManagement_Footer_SkillCreditsLabel` despite the first row's
English wording. Their children are `0x10000242`/`43` and `0x10000244`/`45`.
The train arrow (`0x10000246`) is ghosted when training is unavailable.
The +10 arrow (`0x100005EB`) is hidden, rather than merely ghosted.
Raise retains the two XP lines and its +1/+10 controls. The existing
advancement controller still owns quotes, confirmation and dispatch.
The trained skill's meter (also id `0x10000247`, type 7) shows XP spent
since this rank over XP between this rank and the next, from the trained
or specialized experience table. At the cap that fraction is zero. A
meter edit resolves the meter type, rather than the enclosing group with
the same id. The hosted meter is placed behind its sibling text labels:
its added descriptor and the inherited first label both have read order 2.

### Train confirmation freshness

The hosted confirmation retains its original skill, class, base/effective
values, credit cost, available credits, identity and 30-second deadline.
A newer character snapshot may keep the question open only when all those
inputs and trainability remain valid. Validation runs after replacing the
model; an unrelated vital or effect refresh then binds the unchanged quote
to that newer generation. A changed quote, identity, older snapshot or
expired deadline ends the proposal. Confirm still submits the latest exact
generation through the existing operation guard; no request is sent while
the question is open.

### Experience header

The Attributes and Skills base layout also owns the XP display. Its level is
`0x1000023B`, total XP is `0x10000235`, the meter is `0x10000236`, and
XP to the next level is `0x10000238`. There is no separate Experience
window in the stock gameplay layout.

The update at VA `0x4F1700` reads int64 quality 1 (total XP) and integer
quality 25 (level). The thresholds for the current and next level come from
the installed experience table. Its lookup at `0x5CAC10` clamps a level
above the table's maximum to the last entry. The meter receives
`(total - current) / (next - current)`, with zero for a zero-width interval
(`0x4F1A4F`). At the cap both thresholds are the last entry, so even a
previously filled meter becomes empty.

The text comes from the [UI string table](ui-strings.md), enum `0x10000001`.
The total row is `0x09EDDCC5` with integer variable `TOTAL_EXPERIENCE`.
For a nonzero `next - total`, the remaining row is `0x0DD20B95` with
integer variable `EXPERIENCE_TO_LEVEL`. For a zero difference it uses row
`0x0C4EAC89` (English `Infinity!`). The hosted header clears the remaining
label and meter when its character model has no usable threshold. It uses
the modern expansion-account rules; the stock non-expansion account branch
has a separate XP ceiling.

The same update reads int64 qualities 6 and 7 for available and maximum
luminance. At level 200 or higher with a nonzero maximum, elements
`0x100005C5` and `0x100005C6` show `Luminance:` and the grouped values
in the form `available / maximum` (`0x4F1932`, formatter `0x5C92B0`).
Below that level or without a maximum, both elements are hidden.

### Stat rows and advancement

The stat list `0x1000023D` puts a heading or a stat row at each position, in
the same scrollbar. The stat template `0x10000248` has the icon, name and
value at `0x10000129` through `0x1000012B`. Its normal and selected states
are 1 and 6. The Specialized, Trained, Untrained and Unusable headings are
templates `0x10000249` through `0x1000024C` respectively. Primary attribute
icons come from enum map category `0x10000002`; the vital icons use category
`0x10000003` and keys 2, 4 and 6. The skill table `0x0E000004` names the
skill icons. The Skills page leaves all four class headings in its list
even when a section is empty. It omits slots that the character snapshot
marks unavailable because they lack a definition in the installed skill
table. The character model retains those slots for other consumers.

The attributes page creates its primary rows in the same order
as the innate report, then Health, Stamina and Mana. A vital row shows the
current value and maximum.

Skill rows keep the effective number and use the non-Vitae modifier for
its tint. Compare the effective skill against the raw skill after applying
Vitae with the same rounding as the selected footer. A positive difference
is green, a negative difference is red, and zero keeps the layout color.
Without Vitae, the reference is the unadjusted raw skill. The snapshot's
neutral skill is a separate value: it can include effective-only bonuses
such as Jack of All Trades.

The stock row's two live `InqSkill` calls (`0x4F27B2` and `0x4F27C7`)
returned raw 77 and effective 67 for Finesse Weapons at 20% Vitae. The
row was green and its footer showed a cyan `(-15)` and green `(+5)`,
giving a reference of 62 for the color. A no-Vitae Life Magic control
displayed 60 with no ordinary enchantment, 70 with Mastery, and 50 with
Ineptitude. Its raw value was 55. The first two were green and the last
was red.

The three footer groups use the states `0x10000011` through `0x10000013` on
the shared body. The groups have repeated child ids, so their labels and
buttons are looked up under the chosen group. `0x10000246` and `0x100005EB`
are the improve buttons. The Titles list `0x10000532` uses row `0x10000536`,
with label `0x10000537` and selected state 6. `0x10000535` applies the
selected title. The stat and title list elements omit the list-level normal
and selected state properties (`0x5D` and `0x5E`). The individual row
templates provide the highlight.
