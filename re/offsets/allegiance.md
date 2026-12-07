# Allegiance profile and actions (2015 client)

ADR 0034's Allegiance slice (`bridge/src/social_capture_gather.cpp`,
`social_capture_operations.cpp`) reads the retained
client model and calls its semantic actions. It does not derive an allegiance from
nearby players, chat, or ACE database state. Addresses are module-relative RVAs;
layouts are from the cvdump of `acclient.pdb`, and addresses were promoted from
`re/chorizite/social.md` after static and live checks agreed.

Server meanings (ACE `AllegianceProfile.cs`, `AllegianceHierarchy.cs`,
`AllegianceData.cs`): the allegiance name is the Monarch's name, `TotalFollowers`
is player-relative, and the returned profile contains the root, Patron path, self,
and direct Vassals.

## Retained layout

`ClientAllegianceSystem` is 296 bytes and embeds `AllegianceProfile` at `+0x10`.
Offsets relative to the system:

| Offset | Field |
|---:|---|
| `+0x1c` | hierarchy root `AllegianceNode*` |
| `+0x20` | retained tree node count |
| `+0x3c` | allegiance-name `PStringBase<char>` |
| `+0x120` | total allegiance members |
| `+0x124` | player-relative total followers |

`AllegianceNode` is 72 bytes: Patron `+0x04`, next peer `+0x08`, first Vassal
`+0x0c`, and embedded `AllegianceData` `+0x10`. `AllegianceData` is 56 bytes:
IID `+0x04`, name `+0x08`, gender `+0x0c`, heritage `+0x10`, rank `+0x14`, level
`+0x18`, bitfield `+0x1c`, XP produced/tithed `+0x20`, cached XP `+0x24`, loyalty
`+0x28`, and leadership `+0x2c`.

The bridge walks the retained tree with cycle and bound guards, then publishes
self, Monarch, direct Patron, and direct Vassals. The published Vassal array is not
the complete descendant hierarchy.

## Semantic functions

| RVA | Function/use |
|---:|---|
| `0x16ad30` | get `ClientAllegianceSystem` |
| `0x1b7620` | `AllegianceData::GetTitle(PStringBase*)` |
| `0x2a80f0` | swear to selected player IID |
| `0x2a78e0` | break from Patron or kick direct Vassal by IID |
| `0x2a8380` | incoming swear-request notice (name plus context) |
| `0x2a2030` | typed confirmation response; Allegiance type is `1` |
| `0x2a3280` | typed confirmation cancellation/abort notice |

## Retail rules

- The retail UI confirms Swear, Break, and Kick before dispatch. Swear is eligible
  when the player has no Patron (including a root player who already has Vassals)
  and the selected player is not already in the retained tree. Break targets the
  authoritative direct Patron; Kick an authoritative direct Vassal. Row activation
  goes through the common world Select path.
- Summary rows (`gmAllegianceUI::UpdatePatronData` / `UpdateMonarchData`): both
  rows are hidden for the Monarch. For another member the row is `PATRON/MONARCH`
  when the direct Patron is the Monarch; deeper members get distinct `MONARCH` and
  `PATRON` rows. The Monarch follower count is total members minus one. The XP
  shown on the Patron path is the current player's `_cp_tithed`, not the Patron's
  own value. Mattekar projects self, Monarch, and Patron records separately.
- Titles come from the client's own `AllegianceData::GetTitle`; Mattekar does not
  duplicate the rank/heritage/gender table. A bridge cache keyed by those three
  inputs avoids calling the formatter every frame.
- `re/tools/frida/social_allegiance_profile_probe.js` is a read-only guarded walk
  of the retained profile.
