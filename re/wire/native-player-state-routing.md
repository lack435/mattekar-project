# Native character options and shortcuts in Unreal

The native worker initializes the character's player module from
[PlayerDescription](player-description.md#character-options-and-favorites).
Settings, the item bar, the spell bar and the Magic window submit intents to
that character's session. The worker resolves each edit against its current
state and sends the actions described in [the option and shortcut wire
specification](player-state-actions.md) in order. Each accepted transport send
advances the session's GameAction sequence.

| UE surface | Native session behavior |
|---|---|
| Settings Gameplay | Optimistically applies character option edits and saves the dirty module on Apply, the player timer or logoff. |
| Item shortcuts | Projects the 18 stored entries. The inventory model supplies owned-item availability. A move removes its source before installing the alias and restoring a displaced item. |
| Spell bar | Projects all eight favorite lists with DAT spell definitions. The active bar and selected spell are local cursors. |
| Magic Spellbook | Persists school and level filters in the character module. Forget stores the spell ID in the prompt and waits for an inbound RemoveSpell before changing the learned list. |
| Magic Components | Lists purchasable components and looks up desired levels by the component's item class from the DAT. Set amount accepts an integer from 0 through 5,000. |

Retail Settings, item shortcuts and spell bar continue to use their existing
bridge mailboxes. The retail Magic filter follows the layout profile.

The retail option default getter (VA 0x5D3A30) returns true for indexed
options 0, 2, 6, 8, 10, 13, 14, 15, 20, 21, 25, 27, 35, 36, 37, and 42.
Its other cases return false. This default is independent of the options
in the character's login record.

## Retail-backed Settings projection

Retail Settings defaults to the core projection. Select the bridge reader
with `ac.DomainSource.Settings bridge` or `-MattekarSettingsSource=bridge`.
The observer seeds the indexed options from PlayerDescription and applies
the observed `0x0005` values and full `0x01A1` module saves in ring order.
An observed `0x0005` carries the result of retail's callbacks, so replay
uses that value directly. The default mask comes from the same retail
default getter mapping as the native session.

The retail module owns non-immediate options before it emits the full
save. For example, setting Vivid Targeting (ID 14) changes the bridge
getter result immediately with no outbound option message until save.
Settings overlays those locally staged bits from the matching live
bridge snapshot. The bridge still supplies capability, player epoch and
generation, and validates and acknowledges the existing write mailbox.
If the shadow is unseeded, incomplete or for a different player, Settings
uses the bridge snapshot.
