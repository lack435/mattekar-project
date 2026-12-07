# Decal ObjectDestroyed

The x86 Decal Automation interface `IACHooksEvents.ObjectDestroyed(objectId)`
uses DISPID 1 with one `VT_I4` argument. The argument preserves the 32-bit
object instance ID.

Deliver after the ordinary inbound `0xF747` removal of a known matching
instance. The world filter's `ReleaseObject` and network dispatch for that
record precede `MessageProcessed`. `ObjectDestroyed` follows
`MessageProcessed` for the same record. A stock observer on Decal 2.9.8.3
saw this sequence for every one of 70 distinct `0xF747` deletions during
the paired generated-character sweep. The native baseline logged one
corresponding release, dispatch and processed sequence with no hook.

The observations cover ordinary world removals by `0xF747`, including
removed creatures and inventory objects. They do not establish notification
behavior for a selected object, an unknown or stale instance, logout resets,
or replacement by a new object creation. Keep those outside this rule until
measured. Private capture: AC/Reports/6787/20261204-paired-v3.
