# Combat Auto Target

Auto Target changes client selection. The selection normally backs the next
attack request, and the selection change itself does not send a targeted
attack. It is independent of Auto Repeat Attack and Target In View.

## Triggers

The installed 2015 client takes the following routes to its Auto Target
routine (0x56C9D0):

| Trigger | Conditions |
|---|---|
| Selection changes to zero | Melee or missile mode and Auto Target enabled. Escape and the UI cleanup path flag their clear as intentional and suppress the reacquisition. |
| Combat mode changes | The new mode is melee or missile, Auto Target is enabled, and there is no attackable attack target. Retail's mode change normalizes the selection to the resolved attack target or clears an invalid selection other than self. |
| The player is hit or evades a weapon attack | Melee or missile mode, Auto Target enabled, and the selection is empty. The incoming notification also records the time for the last-attacker rule. |

The selection notice is at 0x56CAD0, the mode handler at 0x56CB80, and the
incoming notification callsites at 0x56D4C2 and 0x56E2BD. Removal of a selected
object clears it through the selection notice (0x58F2F0), which handles a
selected creature disappearing after a kill. Attack Done and outgoing hit,
miss, and kill messages are not acquisition triggers. Pressing attack with
no valid target follows the normal invalid-target path. Changing the option
does not itself acquire a target. Peace and magic cannot acquire a target
through these combat triggers. Weapon compatibility is checked by the
combat mode and attack paths, with no weapon-specific range in Auto Target.
The native worker waits until portal travel completes before consuming a
combat mode change or acquisition trigger, so selection uses the landed scene.

## Candidate order

The player's CurrentAttacker instance ID (private quality 0x0B) comes first
if an incoming attack was recorded strictly less than 15 seconds ago and the
attacker still exists and is not being removed. This shortcut does not run
the radar radius test used by the Last Attacker key.

The fallback calls the same selector as Closest Monster
(`SelectNext(1, 1, 2, 0)`). See [keyboard selection](native-selection-keys.md)
for the radar eligibility, 75 m outdoor and 25 m indoor radii, and the
distance score. A lower object ID wins a tied score. This route uses the
player's position and the radar list rules. It does not test a camera ray,
its view frustum, or a weapon's reach. If nothing qualifies, the selection
stays as the triggering event left it.

A target moving out of attack range is not an acquisition trigger by
itself. When the selection owner clears a target due to object loss, the
selection-change rule applies. The separate rules that retain or clear a
target as it leaves the view belong to selection, rather than this ranking.
