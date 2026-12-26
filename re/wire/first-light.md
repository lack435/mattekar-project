# Native first-light application flow

The [transport](transport.md) delivers a complete blob and its queue ID. The
standalone client uses the [login message layouts](login-messages.md) over the
following queues. It services transport deadlines while waiting for every
application response, including logoff.

| Queue | Messages | Retail sender |
|---:|---|---|
| 3 | GameActions, including LoginComplete | Proto_UI::SendToWeenie (`0x5473D0`) |
| 4 | Character create, enter request, enter, logoff | Proto_UI::SendToLogon (`0x5474B0`) |
| 5 | DAT negotiation | CLCache::AdoptAndDeliverMessage (`0x4F85B0`) |

The developer client advertises English and empty iteration lists on a
patch-free test server. An interrogation response has opcode 0xF7E6, language
2, and three zero u32 words (two lists and the final wire word). It sends
0xF7EA on a BeginDDD with no patch work, or echoes an EndDDD received before
sending its own (CLCache::OnEndDDD, `0x4FB450`). A BeginDDD that requests
download or purge work stops the experiment.

## 0xF656 CharacterCreate

Proto_UI::SendCharGenResult (`0x547630`) sends the opcode, the aligned account
name, then the ACCharGenResult (`0x5C81E0`, pack size in `0x5C8550`).
The sizes below exclude the opcode and account name.

| Order | Type | Fields |
|---:|---|---|
| 1 | u32 | Version 1 |
| 2 | 8 x u32 | Heritage, gender, eyes, nose, mouth, hair color, eye color, hair style |
| 3 | 8 x i32 | Headgear, shirt, trousers and footwear, each as style then color |
| 4 | 6 x f64 | Skin, hair, headgear, shirt, trousers, footwear shades |
| 5 | 9 x i32 | Template, six attributes (strength, endurance, coordination, quickness, focus, self), slot, class ID |
| 6 | u32 and count x u32 | Number of skill advancement classes, then classes in skill ID order |
| 7 | packed text | Character name |
| 8 | 4 x u32 | Starting area, admin, envoy, checksum |

There is no extra alignment around the shades. The allocation is 172 bytes
plus four bytes per skill and the packed name. The checksum wraps modulo
2^32. Sum heritage through hair style, the four clothing style indices,
template, and the six attributes. It omits clothing colors, all shades,
slot, class ID, skills and the final name/area/admin/envoy fields. An absent
headgear style, an unset template or slot uses -1. The send routine's
separate create-as-admin argument selects the same queue in both branches.

The starter uses the first roster slot and the Adventurer template. It uses
the first Aluvian male shirt, trousers and footwear, each with palette
template 2. These styles and palettes occur in retail's
character-generation and clothing tables. The skill list has 55 entries,
with retired IDs undefined. Aluvian's free trained skill is Arcane Lore (14).
The remaining defined skills start untrained, following
CharGenState::ResetSkillLevels (`0x5C5390`).

## Logout

Proto_UI::LogOffCharacter (`0x5475E0`) sends 0xF653 followed by the u32 player
ID on queue 4. The inbound 0xF653 has no fields after the opcode: the UI
dispatch at `0x55D66E` calls CPlayerSystem::ExecuteLogOff (`0x55E4A0`)
without passing the message body. ACE sends this confirmation and a refreshed
character list. The test client waits for the confirmation, sends the
[direct transport close](transport.md#shutdown-and-reconnect), and ends the
session in the same step.

## Native session in Unreal

The Unreal driver uses the same queues and DAT negotiation for existing
characters. It publishes the roster once it sends EndDDD, which lets a list
that arrived earlier wait for patch negotiation. It refuses a patch request.
After the player's selection it sends EnterWorldRequest on queue 4, waits
for EnterGameServerReady, and sends EnterWorld with the selected ID and
login account. Initial LoginComplete on queue 3, action sequence 1, waits for
an accepted PlayerDescription for the selected player and that player's actual
object description. Every ID in the player's current containment lists must
also have an object description. Listed containers recursively require their
known contained objects. These lists are populated by PlayerDescription's
content profiles, container-contents messages and containment updates.
The native gate recognizes both pack-list entries and objects whose actual
description has the container item type, including ordinary-slot containers.

Equipment placements are a separate list used for inventory layout. The
initial acknowledgment must also wait for the selected player's wielded and
worn object descriptions. An empty character can complete once its own object
and PlayerDescription exist. Ownership placeholder rows alone do not satisfy
an object-description requirement. Unrelated world objects have no effect on
readiness.

The source-only Decal observer on the installed stock client saw the wielded
Training Wand's CreateObject before outbound F7B1/00A1, and all 92 owned objects
were readable in CharacterFilter.LoginComplete. Native's contained-only gate
sent 00A1 with 91 objects; the wand's CreateObject was the next filter event.
The wand was declared in PlayerDescription's equipment list in both sessions.
These observations require the equipment-description boundary as well as the
containment boundary. They do not establish a fixed delay or a required count
of unrelated world objects. Private paired records are under
`Y:\AC\Reports\6617\20261203-login-events\`.

After each accepted world update during initial entry, the driver reevaluates
the current containment graph. It takes the initial acknowledgment once and
sends it outside the state lock, then publishes InWorld through the existing
completion path. The entry deadline and close handling remain active while
objects are missing. Later teleports use the movement completion path.

The retail readiness operations are CPlayerSystem::AttemptSendLoginCompleteNotification
(0x563CC0), CPlayerSystem::SendLoginCompleteNotification (0x563C30), and
ACCWeenieObject::AllContainedObjectsExist. The last operation checks direct
items for existence and recurses through the container list.

The log-off button is refused without ground contact, "Cannot log off while
in mid-air." (gmGamePlayUI::EndSession, `0x4EAE40`), and waits for an item
move the server has not answered (CPlayerSystem::LogOffCharacter,
`0x5642C0`); an item use is not waited for. Either way the chat says
"Logging off..." (`0x563B70`). Native does both (#9712), but waits 15
seconds at most, and closing the game waits for neither.

Closing an active character sends the queue 4 logoff request. The driver
keeps running transport maintenance while it waits, then disconnects on
confirmation or after 25 seconds. Closing from the roster goes straight to
transport disconnect. The lobby reports the result once the transport has
closed.
