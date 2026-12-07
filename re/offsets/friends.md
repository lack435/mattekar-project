# Friends profile and actions (2015 client)

ADR 0034's Friends slice (`bridge/src/social_capture_gather.cpp`,
`social_capture_operations.cpp`) reads the retail
client's retained one-way character list and calls its semantic add/remove
functions. It does not infer friendship or presence from nearby objects, radar,
chat, or Mattekar persistence. Addresses are module-relative RVAs; layouts are from
the cvdump of `acclient.pdb`. Server meanings (persistence, full/add/remove/status
updates) are corroborated by ACE `Player_Character.cs`, `GameActionAddFriend.cs`,
`GameActionRemoveFriend.cs`, and `GameEventFriendsListUpdate.cs`.

## Retained layout and discovery

`gmFriendsUI` is 1,572 bytes. Its embedded Friends update-notice handler is at `+0x5f8`
and its retained `List<FriendData>` is at `+0x610`. Locate the live owner
reload-safely through the global notice registrar rather than freezing a heap pointer:

| RVA/value | Meaning |
|---:|---|
| `0x03c930` | notice registrar `GetNoticeHandlers` |
| `0x438374` | global event-handler pointer |
| `0x3a5ab0` | `gmFriendsUI` vtable |
| `0x004dd26f` | Friends-list update notice id |

The retained list is 16 bytes: head `+0x04`, tail `+0x08`, count `+0x0c`. A list node is
68 bytes and embeds `FriendData` at offset zero: vtable `+0x00`, character IID `+0x04`,
name `PStringBase<char>` `+0x08`, online flag `+0x0c`, Appear Offline field `+0x10`,
then next/previous links at `+0x3c`/`+0x40`. The retail UI limit is 100 rows. The
bridge bounds count at 100, rejects cycles, invalid ids, and malformed names, and
publishes only IID, name, and the client-advertised online bit. The local
character's Appear Offline is owned by the player-option channel.

The client update receiver at VA `0x48e550` handles typed notice modes: full list
`0`, add `1`, remove `2`/`3`, and status update `4`. The bridge does not hook or
recreate those transitions; it observes the retained result after the client
consumes them.

## Semantic functions and option

| RVA/index | Function/use |
|---:|---|
| `0x2a6b70` | `CM_Social_Event_AddFriend(PStringBase<char>*)` |
| `0x2a65b0` | `CM_Social_Event_RemoveFriend(character_iid)` |
| player option `39` | `AppearOffline`, direct polarity (`CharacterOptions2` bit `0x1000`) |

- Add follows retail input precedence: trimmed non-empty typed text wins; otherwise
  the current world selection's IID and name, revalidated as a player at dispatch.
  Add reconciles case-insensitively by the returned authoritative name. A server can
  normalize a submitted name (an admin-marked `+Name` comes back as `Name`), which
  does not satisfy that predicate.
- Remove consumes only an IID already present in the authoritative snapshot and
  reconciles when the IID disappears. The server can apply a Remove after the
  bounded timeout; the timeout stays reported rather than masked.
- Neither action edits the copied list optimistically.
- Send Tell is presentation-only: an online row prefills the Mattekar chat composer
  with `/tell <name>, ` and focuses it; nothing is sent until the player submits.
  Offline rows are removable but not eligible for Send Tell.
- `re/tools/frida/social_friends_profile_probe.js` is a read-only registrar walk.
