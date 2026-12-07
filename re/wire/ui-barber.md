# Barber window

`StartBarber` opens the same editor session described in [barber-events.md](barber-events.md).
Original View renders the window from the installed DATs. The session owns the draft,
appearance preview, Apply, and Cancel.

## Layout

The 800 x 600 layout `0x21000068` holds barber root `0x10000599`. In the retail
1400 x 868 frame the root occupies `[20,20,520,460)` in screen pixels. Live element
rectangles use inclusive right and bottom coordinates. Child coordinates in the
layout are relative to their immediate parent.

| Element IDs | Role |
| --- | --- |
| `0x1000059A`, `0x1000059B` | Frame and the 200 x 200 figure view at (236,4) inside the root |
| `0x100005A4` / `0x100005A5` | Left / right rotation buttons |
| `0x100005A6` / `0x100005A7` | Apply / Cancel |
| `0x1000059E` through `0x100005A2` | Hair, eyes, nose, mouth, skin, in order |
| `0x1000030A` / `0x1000030B` | Spin arrows, repeated inside each feature row |
| `0x1000030F` through `0x10000317` | Nine color spots in the feature color panel |
| `0x10000318` through `0x10000320` | Selection pointers for the color spots |
| `0x10000321` | Vertical shade slider |
| `0x100005C9` through `0x100005CB` | Optional body checkboxes |

`InitializePage` (`0x4E0CD0`) selects hair on open. It displays the body option
supported by the current heritage. The no-option path places Apply and Cancel at
y=274 inside the root. At `0x4E1982` the option path moves both to y=298.
See [the barber observations](../offsets/barber.md) for the option meanings and
the `ListenToElementMessage` cases (`0x4DFEF0`).

The Tumerok and Olthoi branches hide Nose and Mouth, ghost both Eyes arrows,
and move the Skin row to y=88 in its feature group (`0x4E112D` and `0x4E12C9`).
They replace the Hair, Eyes, and Skin labels from the character-generation
string table. The optional body labels also come from the installed UI string
table, selected by heritage in the same initialization routine.

The initial Sho male capture has three tinted hair spots, six idle gold spots,
and only the selected hair color pointer visible. The shade thumb is at the
bottom for shade 1 and at the top for shade 0. The selected feature row uses
state 6, and the other rows use state 1. The skin spin arrows are dimmed while
the skin row can still select the shade panel.

## Swatches and rotation

`SetSelection` (`0x4DFA80`) samples entry `0xD0` of each expanded hair palette
and averages each channel across that color's palette set, using integer
division. Eye colors sample entry `0x103` from each palette. The nose, mouth,
and skin rows all show one skin spot and the skin shade slider. They sample
entry `0xB0` and average across the skin palette set. A 256-entry DAT palette
expands to eight adjacent copies of each entry (`0x53EDC0`). The installed
Sho hair and eye palettes already have 2048 entries and keep their indices.
The eye row is the only row without a shade slider.

The category-7 enum map gives the color spot artwork. Active spots copy
`0x06004D46` and replace opaque black with the sampled color (`0x4DF2D0`,
`0x4416D0`). Inactive spots use `0x06005DA5`. The disk underneath its rim uses
`0x06004D45` modulated by the current color (`0x4DF510`). The eye row uses
the unmodulated `0x06005DA6` disk.

The rotation buttons toggle the preview's continuous turn. `Rotate`
(`0x4DF1B0`) turns off the current direction if clicked again and switches to
the other direction otherwise. The tick (`0x4DF0E0`) uses 360 degrees over the
three-second period initialized at `0x4DEECC`.

## Preview camera

`gmCG3DView::Update` (`0x4EF660`) places the environment Setup of the
selected heritage in the preview cell. The live Sho value is `0x020005A5`.
`InitializePage` sets a level camera at (0, -0.65, 1.7) in retail metres,
with (0, -0.8, 1.5) for heritage 6, 12, and 13. The viewport draws its
`CreatureMode` perspective (`0x452A10`), initialized to pi/4 at `0x45447E`.
