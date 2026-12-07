# Social panel

The Social button opens panel 12 in the [panels window](ui-panels.md#the-panels-window).
The panels window's child `0x1000018F` inherits `0x1000028B` in layout `0x21000031`.
The child fits the 300 x 362 page container. The source tab panel is 300 x 600,
so its list and bottom controls re-anchor inside the fitted page.

| Tab button | Page element | Source layout and root |
|---|---|---|
| `0x1000028C`, Allegiance | `0x10000291` | `0x2100002F` / `0x1000024F` |
| `0x1000028E`, Fellowship | `0x10000292` | `0x21000030` / `0x1000026A` |
| `0x10000512`, Friends | `0x10000513` | `0x2100005D` / `0x10000511` |
| `0x1000053B`, Squelch | `0x1000054A` | `0x21000060` / `0x1000053C` |

The tab buttons use states `0x0B` (closed) and `0x0C` (open). The close button
is `0x10000290`. See [tab panels](ui-panels.md#tab-panels) and
[social actions](social-actions.md) for the common UI and action rules.

## Page trees

- Allegiance's header has player (`0x10000250`), monarch (`0x10000255`) and
  patron (`0x1000025A`) groups. The vassal list `0x10000260` uses row template
  `0x10000266`. The bottom controls are Swear `0x10000263`, Break `0x10000264`
  and Kick `0x10000265`.
- Fellowship switches between the creation group `0x1000026B` and member group
  `0x10000275`. The creation group has the name field `0x1000026F` and Create
  `0x10000274`. Its introduction wraps string `0x049A77A3` from table
  `0x23000001` in element `0x1000026C`. The member list `0x10000279` uses row
  template `0x10000281` with name and level/share labels and three meters.
  Leader, Quit, Recruit, Dismiss and Disband are `0x1000027B`, `0x1000027C`,
  `0x1000027E`, `0x1000027F` and `0x10000280`.
- Friends displays list `0x10000517` with row template `0x10000519`. The name
  field `0x1000051B` sits by Add `0x10000514`. Remove `0x10000515` and Send Tell
  `0x10000516` act on the selected friend. Appear Offline is `0x1000052C`.
- Squelch (`gmSquelchUI`) displays list `0x1000053E` (scrollbar `0x10000543`)
  under the static headers Type `0x1000051E` and Squelch `0x1000053D`. Its row
  template `0x10000541` (270 x 24, selected state 6) holds the name text
  `0x10000542`, whose child `0x1000054D` is the scope text, right-justified:
  state `0x10000056` (IsCharacter) reads "Character" and `0x10000057`
  (IsAccount) "Account", from table `0x23000001`. The name field `0x10000540`
  (34 characters) sits under Remove `0x10000547`; Squelch Character
  `0x1000054B` and Squelch Account `0x1000054C` are at the bottom.

Allegiance and Fellowship take the checkboxes' labels and help from the
player options string-table enum `0x10000003`, as set during PostInit.

## Live fields

- Allegiance reads the allegiance name, rank and follower count from the current
  profile. It hides the monarch group when the player is the monarch and folds
  the patron into the monarch group when they are the same character. The
  monarch's Followers field counts other members of the allegiance. The
  patron's XP Produced field is the player's tithed XP. Vassal rows show each
  vassal's full name and tithed XP, with the layout's Offline marker when bit 0
  of AllegianceData's flags is clear (IsLoggedIn at VA `0x5B7640`). The
  monarch and patron groups use state `1` online and `0x0D` offline.
- Fellowship uses the installed string table for member vitals and level/share
  text. The meters use the current value divided by the maximum (float
  attribute `0x69`). When experience sharing is disabled the share is zero.
- Friends uses child states `0x10000054` (online) and `0x10000055` (offline).
  List selection follows the selected member's object id across snapshot changes.
  Add starts in the normal button state when the page opens and the roster has
  room. After the name field changes, an empty field ghosts Add. Pressing Add
  on the initial empty field also ghosts it. An accepted Add request clears the
  field. The model validates the request before sending and a local refusal
  keeps the name in the field.
- The two name boxes declare a 34-code-unit limit in property `0x1E`. The
  hosted fields hold a draft while focused. The action buttons use the existing
  Social model, which validates the world and player generation before sending.
- Swear and Recruit use the current world selection and require a resolved
  other player outside the relevant roster. Native resolves the selection with
  the session's player descriptions, and the bridge uses the player bit on the
  nameplate roster. The presentation frame's player flag identifies the local
  character only.
  The Allegiance commands show a local Yes/No question before sending. With
  the native session the buttons answer the core's local question generation.
  Fellowship actions use the existing requests directly, and server requests
  use the hosted confirmation dialog even while the Social page is open.

- Squelch rebuilds its list from the client's squelch table on every change,
  one row per entry in the table's order, the row's scope state from its
  account flag, and selects nothing. Remove is ghosted (`0x0D`) without a
  selected row and otherwise removes it in its own scope (account or
  character). Squelch Character and Squelch Account take the typed name,
  clear the field and ghost themselves; both are ghosted while the field is
  empty or the table holds 100 entries. The page never uses the world
  selection. The hosted page reads the Social model's squelch list (both
  backends) and its add and remove rules, which also wait out a pending
  operation ([re/offsets/squelch.md](../offsets/squelch.md)).

The hosted page implements all four tabs. The Allegiance rank label currently uses the reported
profile rank and title. The temporary buffed rank label is still unbound.
