# Native crafting, chess and social routes

The native character session sends these actions on the same ordered game
queue used by movement, inventory and chat. The Unreal domains present the
session's snapshots. A retail session continues to use the bridge channels.

## Crafting

The inventory planner uses the native owned graph and secure trade state.
An item staged in the salvage strip also counts as in trade. The target
cursor submits its source and target through the inventory operation. A
local warning holds that operation until the player answers. Accepting
rechecks the current pair and declining releases the operation without
sending. Server chance prompts are queued by their own type and context.
They can arrive after UseDone and retire on the matching confirmation
event. An accepted local use waits until any queued server questions
settle, then revalidates the items. The chance sentence comes from ACE
and ends in ` Continue?`. Remastered presents the question in the Inventory
footer. Original View presents it through its hosted confirmation dialog.
Switching views moves the same pending question without answering it.

Using an owned Ust opens the session's salvage panel. The core expands an
owned pack in contained-item order and plans the batch in reverse strip
order. A submitted batch releases its staged items. The inventory and
salvage result come from the server, and the window reconciles the returned
material rows against the updated pack. The result has no request id, so
a timed-out batch retains its slot until the result arrives or the player
logs off. See [crafting](crafting.md).

## Chess

Using a game-board item joins the board. The chess window reads the
session's board, seat, turn and outcome. Core validation previews a legal
move and restores the whole board on a matching refusal. Closing the
window hides it. Using the board again shows it, and resigning sends Quit.
The session says the retail client's own chess lines (join, start, move
results, the opponent's move, stalemate offers, the end) in chat and on the
centre line, as [ui-minigame](ui-minigame.md) lists them.
See [chess](chess.md).

## Social

Fellowship, allegiance and friends have separate server state. A native
recruit or swear captures the world selection when submitted. Dismiss,
assign leader, kick and friend removal use the selected roster row. The
local allegiance prompt retains its target until answered. Incoming
fellowship and allegiance requests keep independent server contexts. A
leader quitting a fellowship sends the planner's successor assignment
before Quit. Openness, share-XP preference and friend clear update their
local display when the action goes out.

The fellowship roster shows the retail even-share percentages and computes
weighted shares from the installed experience table. Allegiance profiles
carry rank, gender and heritage through to the roster, with a locally
resolved title or numeric rank fallback. See [native social roster display
data](native-social-roster.md). The profile's self node determines membership,
including a solo monarch.

The native chat entry accepts `/friends add`, `/friends remove`,
`/friends remove -all`, and the `name`, `motd`, `boot`, `officer`,
and `title` subcommands of `/allegiance`. See
[social actions](social-actions.md).
