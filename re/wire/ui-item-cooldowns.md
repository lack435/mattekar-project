# Item cooldown overlays

How the 2015 client's item slots show a running item cooldown (a healing kit's, a potion's): every item element,
the toolbar's shortcuts, the Inventory's lists, the paper doll and the environment panel's lists alike. Where the
cooldowns come from (the player's enchantment registry, the bridge's `AcItemCooldowns`) is in
[re/offsets/item-shortcuts.md](../offsets/item-shortcuts.md), "Availability and cooldown".

## The overlays

`UIElement_UIItem::PostInit` (VA `0x4E2500`) looks up ten overlay elements in the slot's template, one per 10% of the
cooldown left:

| Element | Shown for stage |
|---|---|
| `0x1000054F` | 1 (up to 10% left) |
| `0x10000550` | 2 |
| `0x10000551` | 3 |
| `0x10000552` | 4 |
| `0x10000553` | 5 |
| `0x10000554` | 6 |
| `0x10000555` | 7 |
| `0x10000556` | 8 |
| `0x10000557` | 9 |
| `0x10000558` | 10 and up (more than 90% left) |

## The stage (`UIElement_UIItem::UpdateCooldownDisplay`, VA `0x4E2AB0`)

- It runs on the element's heartbeat (`DoHeartbeat`, VA `0x4E2D00`), about once a second.
- It does nothing in a slot without a structure bar (`0x10000348`): the overlays keep whatever they showed.
- The item's cooldown group is its weenie's `_cooldown_id` (`+0x134`). While the player's registry reports that group
  running (`CEnchantmentRegistry::OnCooldown`, id `+ 0x8000`), the stage is `trunc(remaining / duration x 100 x 0.1 + 1)`,
  with duration the item's `_cooldown_duration` (`+0x138`); a duration of 0 gives stage 0.
- Exactly one overlay shows: 10% to 90% for stages 1 to 9, 100% for 10 or more (11 at a cooldown's first instant);
  none when the group is not running.

## What else the stock client shows

- No countdown: the tile shows only the overlay; no seconds are drawn on it.
- No refusal of its own: the client sends a use while the group runs, and only the server
  refuses it, with its own chat text. The native session shows that text as it shows any other.
- Wire source: the server starts a group with a cooldown enchantment (StatModifierType bit
  `0x1000000`, spell id `0x8000 + cooldown_id`) in PlayerDescription's enchantment list (mask
  `0x8`) and in the UpdateEnchantment events; every item of the group reads that one record, which
  is why a shared cooldown (Blackmoor's Favor's, say) shows on each of its items at once.

## Mattekar

Both sources feed the same `FAcItemCooldownsState`. Under the bridge it is the bridge's `AcItemCooldowns`
channel. Under the native client (#7100) the reader projects it each frame from the cooldown records in
the native player's enchantment registry (`AcProjectNativeItemCooldowns`), with remaining time measured
on the session's own receive clock, and takes a group's first running record as the stock registry does.
The Remastered tiles also draw the seconds left, which the stock tile does not.

Original View's hosted retail windows fill each item slot's stage from `UAcInventoryDomain::GetItemCooldowns`
(`AcInventoryRetail::GetCooldownStage`, the remaining share the Remastered tiles read), and the core's slot fill shows the
stage's overlay in a slot whose template has a structure bar (`FUiPanel::FillSlot`). The real toolbar shortcut and
Inventory grid templates carry both. The toolbar's shortcuts, the Inventory (grid, packs, paper doll) and the
environment panel's pages show them: loot, the vendor's sell list, both sides of a trade, salvage and the slumlord's
items.

Differences from retail:

- The stage follows the bridge's snapshot every frame instead of a one-second heartbeat, and uses the running group's
  own duration (the registry's) where retail uses the item's `_cooldown_duration`; they agree for an item of the group.
- A vendor's own goods show no overlay (the running cooldowns are the player's items' groups).
