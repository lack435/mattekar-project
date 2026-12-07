# Decal world read HRESULTs

`IWorldObject.Longs(key, fallback)` returns `S_OK` for a resolved long and
`S_FALSE` for an absent long. The absent call still writes the caller-supplied
fallback. A present zero remains a successful value. The return status uses
the lookup result, independent of whether a resolved value equals the fallback.
The computed `Slot` and `SlotLegacy` keys retain `S_OK` even when they return
the fallback. Stock showed this for an object outside a container list and for
the first slot's legacy read, consistent with the existing computed-slot rules.

`IWorldIterator.Next` returns `S_OK` with an item and `VARIANT_TRUE` on a
successful step. Exhaustion returns `S_FALSE`. Keep the native exhaustion
outputs of a null item and `VARIANT_FALSE`. Do not apply this status change to
the legacy `get_Next_Old` or to unrelated typed getters.

The paired generated-character capture recorded 734 calls where stock
`Longs` returned `S_FALSE` and both clients wrote the `LONG_MIN` sentinel.
There were also 188 paired `S_OK` reads with matching non-sentinel values,
including zero. Stock returned `S_FALSE` at the end of eight shared world
queries with identical fixture membership. A nonterminal stock `Next`
returned `S_OK`, a present item and `VARIANT_TRUE`. The terminal rows captured
the result code and membership, so they do not independently identify both
output parameters. A stock `IVendor.Next` terminal control returned `S_FALSE`,
a null item and `VARIANT_FALSE`.

Private capture: AC/Reports/6814/20261204-paired-v3.
