# Native Original View character creation

The installed English portal DAT names the 800 x 600 master layout
`chargen_master` (`0x21000038`, root `0x100003CC`). Background child
`0x100003CD` draws RenderSurface `0x06004D26`. It inherits the progress strip
`0x21000039` (root `0x100003EE`) and bottom controls `0x2100003A`
(root `0x100003C5`). Selector `0x100003D0` projects states `0x10000025`
through `0x1000002A` onto its six page children.

| Page | Layout | Root | Main controls |
| --- | --- | --- | --- |
| Heritage | `0x21000046` | `0x100003BD` | Heritage radio buttons, illustration and description |
| Profession | `0x21000047` | `0x100003D7` | Custom and six presets, sliders `0x100003E6` through `0x100003EB`, credits and vitals |
| Skills | `0x21000048` | `0x100003F5` | List `0x100003F7`, credits `0x100003F9`, selected skill detail |
| Appearance | `0x21000049` | `0x100003A6` | Gender, face/clothes selectors, choices `0x100003AD`, color wheel `0x100003B9`, viewport `0x100003BB`, camera control `0x100003BC` |
| Town | `0x2100004A` | `0x10000407` | Town name, description and map `0x1000040A` |
| Summary | `0x2100004B` | `0x100003FE` | Summary list `0x10000400`, name `0x10000402`, viewport `0x10000406` |

Progress buttons `0x100003EF` through `0x100003F4` select the pages directly.
Bottom controls `0x100003C6` through `0x100003CB` are Back, Next, Finish,
Help, Exit and Random. The DAT supplies their stock art and tooltips.

## Stock observations

On a generated human draft, each progress button selected its page even before
a name was entered. Back and Next drew arrows. Next was absent on Summary;
Finish appeared there and remained clickable with an empty name. That click
opened the message "You must enter a name for this character!" with OK.

Random on Summary opened a Yes/No question: "Warning! Randomizing your character
will reset all customizations you have made to appearance and abilities.
Do you wish to continue?" No kept the draft. Exit opened "Warning! You are
about to return to the Main Menu. All character information will be lost.
Do you wish to continue?" Yes returned to the character roster without closing
the connection. These controls were observed through their hit-tested stock
callbacks, with unchanged OS pointer, capture and foreground state, then captured
from the stock backbuffer.

## Native state and authority

Both presentations edit the existing local creation draft and submit through
the existing pre-world operations. See [Character creation](character-creation.md)
for validation, appearance composition and server messages. Page and unsent name,
including an explicitly empty name, belong to the native pre-world domain so a
presentation switch cannot discard them. Beginning a fresh draft resets both.

G switches views outside name entry. Inside name entry it types G, while F7
switches views without losing the draft. Only the active presentation takes
input. Returning to Remastered gives keyboard focus to the current creator page's
tab, or to the selected character on the roster. Prepare the target surface before
removing the old one; leave Remastered usable when the installed layout is
unavailable. A presentation switch submits no creation, cancellation or selection
operation.

The master contains all six inherited page instances. The host explicitly
shows only the active page. Its figure column uses the same pixel-to-layout
conversion as the retail surface, and pointer events use their current Slate
geometry, including the fitted master transform. Heritage, gender, profession
and town radios pick only values offered by the current catalog. Identity
choices retain the existing native refit and queued-edit behavior.

The primary create and view-switch path uses the existing native preview and
validation.

## Help, Random and attribute locks (#6456)

Measured on the stock client against ACE with a hidden client. Each control
was driven through the client's own handler for that control. The client was
then read back.

### Help

Help (`0x100003C9`) carries the DAT click action 123. That is the help
action, the same one F1 sends in game. The creator's global-message handler
(`0x4E9C90`) passes action 123 to the KeyStone help browser (`0x557C50`).
KeyStone is an external component that the installed client does not load,
so its handle (`0x870C2C`) is null. The call returns without opening
anything; the mode and page stay as they were. Stock Help is therefore an
enabled button with its tooltip ("Bring up the in-game help system.") that
does nothing on this install.

### Random

Random (`0x100003CB`) on Summary asks the Yes/No question above; Yes and every
other page call the main UI's DoRandom (`0x4E8A00`). DoRandom switches on the
current page. Each page's Random changes only that page's choices:

| Page | What changes | What stays |
| --- | --- | --- |
| Heritage | Heritage, rolled uniformly from 1 to 3, or 1 to 4 with Throne of Destiny (the current one can come up again). The new heritage applies the current template index, which resets attributes, skills and locks. The town is re-rolled from the heritage's primary towns. Appearance is refitted to the heritage. | Gender, and appearance where it is still valid |
| Profession | Template, rolled from 1 to N-1 excluding the current one (Olthoi heritages keep their single template). The template's attributes and skills apply, and locks clear. | Everything else |
| Skills | Skills only. They are reset to the heritage's base levels. Then up to 100 picks are made while credits remain: a random skill that is untrained is trained on odd-numbered picks only, and a random trained skill is specialized. Finally, skills are walked in id order while credits remain: an untrained skill is trained, or a trained one specialized, when affordable. | Attributes, template, everything else |
| Appearance, face selected | Eyes, nose, mouth, hair colour, eye colour and hair style, each a new index other than the current one; skin and hair shade | Clothing |
| Appearance, clothes selected | Headgear (none included) and its colour, shirt, trousers and footwear, each with a new style, colour and shade; style and colour exclude the current ones | Face |
| Town | Town index rolled from 0 to 2, or 0 to 3 with Throne of Destiny (Holtburg, Shoushi, Yaraq, Sanamar; never the Olthoi lair) | Everything else |
| Summary (after Yes) | The whole character: heritage 1 to 3 or 4, gender, face, clothing, template, and town from the heritage's primary towns | The name |

### Attribute sliders and locks

Each slider row has a lock button (`0x100002EC`, states unlocked
`0x10000018` and locked `0x10000019`). The tooltip says: "Locks and unlocks
the attribute. While an attribute is locked, it will not change when you
adjust other attributes." Locking changes only the lock's art and the
slider track's art. A locked slider still drags.

A drag on attribute A to value V (the slider handler `0x482C50`, which then
calls the attribute setter with balancing):

1. A rise is clamped to what A could reach if every unlocked attribute other
   than A fell to 10: A may rise by at most the total credits minus A's value,
   minus each locked attribute's value, minus 10 for each unlocked attribute
   other than A. A fall is taken as asked.
2. A is set. If the six now exceed the total credits, the excess is taken from
   the others one point at a time, round-robin in screen order (Strength,
   Endurance, Coordination, Quickness, Focus, Self). A is skipped, as are
   locked attributes and attributes already at 10. The round-robin resumes, on
   the next drag, after the last attribute it lowered.
3. The remaining credits are recomputed and the template is refitted to the
   build (custom when no template scores 0.75).

The sequence measured from template 1 of a Sho (330 credits). Values are in
screen order, and the lock is on Endurance.

| Action | Result |
| --- | --- |
| Strength 40 to 10 | 10 30 100 100 50 10, 30 credits left |
| Focus to 200 | 10 10 50 50 200 10 |
| Lock Endurance, Self to 200 | 10 10 10 10 90 200 |
| Self to 250 | 10 10 10 10 40 250 |
| Endurance (locked) +40 | 10 50 10 10 20 230 |
| Strength to 300 | 240 50 10 10 10 10: the rise is capped at 230 |
| Choose template 2 | the template's values; every lock clears |

A template choice, a new heritage, the Profession page's Random and the
Summary's Random all clear the locks.

### Mattekar

The hosted native creator follows these rules. Help is enabled with its
tooltip, and clicking it opens nothing, as in stock. Random uses the page's
scope, Summary's only after Yes. The Remastered creator's Random keeps the
face scope. Slider rows show their lock buttons, and a drag balances as above
over the presented draft. Locks and the round-robin position are presentation
state of the native creator: they clear when the player applies a profession
or heritage, or starts a new draft, and survive a view switch. A direct attribute
or skill edit refits the displayed profession in both views and preserves the
build, locks, and balancing position. The Skills page's Random rolls the skill
levels together and keeps the displayed profession, as in the stock table above.
Choosing a profession or changing heritage applies the corresponding template's
build. The native creator acknowledges the fitted echo before taking the next
local edit, so consecutive edits use the current classification.
