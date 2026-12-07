# Environment panel Slumlord page

The environment panel embeds Slumlord at element `0x10000060`, using
`classic_slumlord` (layout `0x2100000E`, root `0x1000008C`). The installed
layout supplies the frame, fonts, tab art, slots, and buttons.

| Control | Buy | Maintenance |
| --- | --- | --- |
| Tab | `0x1000008E` | `0x1000008F` |
| Page | `0x10000090` | `0x10000097` |
| Requirements | `0x10000091` | `0x10000098` |
| Owner | `0x10000093` | `0x1000009A` |
| Action | `0x10000094` | `0x1000009B` |
| Staged list | `0x10000095` | `0x1000009C` |
| Scrollbar | `0x10000096` | `0x1000009D` |

An active marker profile opens the page. Refreshes of the same marker preserve
the selected tab. Only the active tab's page shows, using tab state `0x0C`
for the selection and `0x0B` for the other tab. The close control is
`0x1000009E`. A range exit closes the marker session.

The profile supplies the owner and the ordered purchase and maintenance rows.
The owner field prefixes the owner name and uses the empty-owner label when
the profile has no name. Buy joins rows of `required name` with comma-space.
Maintenance joins `paid/required name` the same way. Show grouped decimal
quantities and choose singular or plural using the required quantity.
Both requirement fields wrap the joined text within the installed element. At
1024 x 768 the stock cottage price wraps over two centered lines, ending with
"Siraluun Claw". The short "0/30,000 Pyreals" maintenance requirement stays on
one line.

Drop on the active list to stage a payment. Buy is eligible for an unowned
property with the purchase requirements covered. Maintenance is eligible for
an owned property and accepts partial payment with at least one staged item.
Dragging a staged item out removes the reference without moving the inventory
item. An apartment purchase and owner maintenance submit directly. A landscape
purchase or maintenance paid for another owner asks for confirmation first.
The [housing action spec](housing-actions.md) covers the existing transaction
envelope and result handling.
