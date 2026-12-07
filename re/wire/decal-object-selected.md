# Decal ObjectSelected

The x86 Decal Automation interface `IACHooksEvents.ObjectSelected(objectId)`
uses DISPID 5 with one `VT_I4` argument. Preserve the 32-bit instance ID bit
pattern. The callback runs after `IACHooks.CurrentSelection` has been updated,
so a sink can read the new selection before returning from the callback.

Emit once when the observed selection changes. Selecting the same instance a
second time leaves the selection unchanged and emits nothing. Clearing a
nonzero selection emits one callback with zero. This notification describes
selection state and can occur without an inbound game message.

A public Decal 2.9.8.3 observer in the generated stock fixture read
`CurrentSelection` inside 11 callbacks. In every callback the getter matched
the argument. A controlled sequence selected the same Training Wand twice,
then cleared it. The sink received one wand callback and one zero callback.
Private capture: AC/Reports/6787/20261204-stock-v2-partial.
