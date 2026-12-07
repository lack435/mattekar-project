# Environment panel Salvage page

The floating environment panel embeds Salvage at element `0x1000005E`, using
`classic_salvage` (layout `0x2100000C`, root `0x10000073`). The installed layout
supplies the page, item slots, horizontal scrollbar, warning, and buttons.

| Element | Control |
| --- | --- |
| `0x10000074` | Staged items |
| `0x10000075` | Staged-list scrollbar |
| `0x10000076` | Submit |
| `0x10000077` | Destruction warning |
| `0x10000078` | Close |

Using an Ust opens a new staging session and takes the environment panel.
Refreshes within that session keep the selected page. Draw staged inventory
IDs in staging order. While the strip is empty the submit button is ghosted.

An owned item or pack drag onto the page uses the salvage domain's staging
rules. A staged item dragged back out releases its staging reference and stays
in inventory. Releasing it on the staging window keeps it there. Closing
releases the staging references and ends the visible session.

The submit control uses the existing salvage operation. If the action domain
requests the existing destructive confirmation,
present it on the host's confirmation window and bind the answer to the same
session and batch. See [the salvage action](crafting.md) for the retail action and order.
