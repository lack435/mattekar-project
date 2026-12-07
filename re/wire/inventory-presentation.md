# Retail inventory presentation

On the retail backend, the Inventory domain defaults to the core's
[owned inventory graph](inventory-events.md). Select `ac.DomainSource.Inventory bridge`
or launch with `-MattekarInventorySource=bridge` to use the retail snapshot.
`ac.DomainSources` reports when the requested core projection is available or
the reader is using the bridge while waiting for it.

The core supplies owned item membership, parent containers, pack slots,
wield locations and observed stack counts. The inventory window uses these
rows for the grid, side packs and paper doll. Selection stays local to the
window. The displayed burden comes from the core's character properties and
effective Strength.

The projection applies pending placements, departures, and full container
contents updates in wire order until a fresh retail snapshot supplies the
current grid order. The bridge supplies presentation metadata, including item
appraisal details and cooldowns. It also supplies the player epoch
and inventory generation used by the retail action mailbox and completion
results. Requests still go through the retail client. The open external
container session, including its permissions and contents, uses its
dedicated bridge channel.

An unavailable or damaged message ring, missing PlayerDescription, or
unavailable or malformed retail transaction snapshot uses the bridge
graph when available. The core resumes when it can publish a complete
projection for the current player.

## Death closes the carried Inventory

The paired generated-character transition capture for issue 6809 used an open
Inventory, magic stance, self-selection and an active timed buff. After ordinary
`/die`, accepting Yes and reaching the tied lifestone with positive health, retail
has closed Inventory. Selection remains on the player, combat is peace and the
buff is gone. Portal travel and lifestone recall alone keep Inventory open.
Private observations are under `AC/Reports/6795/w680-transition-state-2026-12-04`
on the LAN NAS. This rule is based on the paired live observations.

The native presentation must close the carried Inventory once when the same
player's valid health changes from positive to zero. Missing or invalid vitals
are unknown, not a death. Forget the prior observation on leaving the world or
changing players. Clear the two views' remembered Inventory-open state together,
so changing views cannot restore the pre-death window. This is presentation only:
it does not change corpse contents, inventory ownership, combat or selection.
Opening Inventory again after the death is still an ordinary player action.
