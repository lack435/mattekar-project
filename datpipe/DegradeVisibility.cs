using System;
using System.Collections.Generic;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Retail marks some EnvCell static objects as collision-only by giving their GfxObj a degrade
/// (LOD) chain that selects NOTHING at every distance a viewer can actually be. The client honours
/// it at runtime and draws air; a naive exporter takes the base GfxObj's drawing polygons and turns
/// the same stab into a solid wall.
///
/// LIVE-VERIFIED (2026-09-15, dungeon landblock 0x545A, issue: "fence visible in Mattekar, hidden in
/// retail"). Hooking CPhysicsPart::Draw (RVA 0x10E270) while standing beside one of these:
///   GfxObj 0x010028C6 -- 140,075 calls, deg_level == 1 on 100% of them, and the gfxobj slot for
///   level 1 is NULL on 100% of them. draw_state was 0 throughout, so this is NOT the NODRAW_DS
///   suppression that hides a used door (bridge/src/draw_suppression.h) -- it is pure LOD selection.
/// Its DegradeInfo (0x1100012B) is:
///   degrade[0] id=0x010028C6 min=0 ideal=0 max=0      <- zero-extent band, covers no real distance
///   degrade[1] id=0x00000000 min/ideal/max=FLT_MAX    <- the band that actually applies: nothing
///
/// The rule separates every object sampled in that dungeon, with no exceptions:
///   never drawn : 0x010028C6, 0x010028C7, 0x010001EC  (all "max=0 then a null entry")
///   drawn       : 0x01001E4F, 0x01001EDD, 0x01001EDF, 0x01001E4A, 0x01001EE2, 0x01002956
///                 (LOD 0 carries a real positive MaxDist), and 0x010029C1 (no degrade chain at all)
///
/// SCOPE -- deliberately narrow. The never-rendered rule is applied ONLY to EnvCell static provenance, never globally,
/// because the same GfxObj can be legitimately drawn in another runtime context. 0x010001EC is the
/// proof: as a cell static it degrades to the null band (9,551 draws at level 1), but as the
/// humanoid null-part sentinel on the local player it draws at level 0 (54,111 draws in the same
/// sample). A global "this GfxObj is invisible" deny list would wrongly hide it there.
///
/// ClosestDrawnGfxObj is the world-object rule every mesh bake uses (#3413, #3414, #3416): a part
/// whose close-range band is null bakes nothing. The local player's forced level 0 differs only for
/// such parts, and the only one on any rig is 0x010001EC, whose fully translucent surface bakes no
/// triangles either way.
/// </summary>
internal static class DegradeVisibility
{
    /// <summary>One authored degrade band: the GfxObj it selects, and the far edge of its range.</summary>
    internal readonly record struct Band(uint Id, float MaxDist);

    /// <summary>
    /// The pure rule, DAT-independent so it is testable without the retail files.
    ///
    /// A band whose MaxDist is 0 covers no distance a viewer can occupy (viewer distance is always
    /// positive), so it can never be selected. EVERY other band is treated as potentially selectable
    /// and must select nothing before we call the object invisible.
    ///
    /// Deliberately NOT "the first selectable band wins". Degrade selection is distance-dependent and
    /// this exporter does not model the client's thresholds, so a chain whose first selectable band is
    /// null but which carries a real band further out (drawn at some other distance) must be KEPT.
    /// Requiring every selectable band to be null makes the answer independent of the selection rule:
    /// if nothing in the chain can ever resolve to geometry, no threshold formula can produce any.
    ///
    /// A non-finite MaxDist (NaN) is malformed, so it counts as potentially selectable rather than
    /// being skipped -- a NaN band carrying a real GfxObj keeps the object. The LAST band is always
    /// treated as selectable whatever its MaxDist, because an AC-style chain can fall back to its
    /// final entry when no earlier threshold matches (cross-review f1): a trailing real GfxObj with
    /// MaxDist 0 is a fallback, not unreachable geometry. The cases answering "false" (keep the
    /// geometry) are: no chain at all, and any selectable band resolving to a real GfxObj.
    /// </summary>
    public static bool SelectsNothingAtEveryViewerDistance(IReadOnlyList<Band> bands)
    {
        if (bands is null) return false;
        var sawSelectable = false;
        for (var i = 0; i < bands.Count; i++)
        {
            // An exactly-zero far edge is unreachable ONLY for a non-final band; the final band is
            // the chain's fallback. NaN is malformed, not proof of unreachability.
            var isFinal = i == bands.Count - 1;
            if (!isFinal && bands[i].MaxDist == 0f) continue;
            sawSelectable = true;
            if (bands[i].Id != 0u) return false; // something in this chain can still be drawn
        }
        return sawSelectable;
    }

    /// <summary>
    /// The GfxObj retail draws for a Setup part at close range, or 0 when it draws nothing.
    /// CPhysicsPart::LoadGfxObjArray (0x50E7C0) builds a part's drawable array from the degrade
    /// table alone, so a part with a chain draws its own GfxObj only where a band names it, and
    /// SetGfxObjArray binds that array's own surfaces. get_degrade (0x51EFC0) selects the first
    /// band whose threshold exceeds the distance, else the final band. The live client publishes
    /// bias 1 (threshold = MaxDist) and a 50 m distance offset, so any viewer within 50 m selects
    /// at distance 0: the first band with a positive MaxDist. 229 retail GfxObjs select another
    /// GfxObj there -- the tree family 0x020002F1-F6 draws six crossed tree cards (0x01003AF2 for
    /// 0x01000D23), not the base mesh's leaf clumps (#3413) -- and 11, the collision-only
    /// markers IsNeverRendered also knows, select a null band and draw nothing. (The local
    /// player always draws band 0; this serves world objects.)
    /// </summary>
    public static uint ClosestDrawnGfxObj(uint partId, IReadOnlyList<Band> bands)
    {
        if (bands is null || bands.Count == 0) return partId;
        foreach (var band in bands)
        {
            // Strict, as get_degrade compares: a zero or NaN MaxDist is never selected.
            if (0f < band.MaxDist) return band.Id;
        }
        return bands[bands.Count - 1].Id;
    }

    /// <summary>ClosestDrawnGfxObj for a part read from the DAT.</summary>
    public static uint ClosestDrawnGfxObj(uint partId) => ClosestDrawnGfxObj(partId, BandsForGfxObj(partId));

    /// <summary>Read a GfxObj's degrade bands, or an empty list when it has no chain.</summary>
    private static List<Band> BandsForGfxObj(uint gfxObjId)
    {
        var bands = new List<Band>();
        var gfx = Dats.Portal.Get<DatGfxObj>(gfxObjId);
        if (gfx.DidDegrade == 0) return bands;
        var degrade = Dats.Portal.Get<DatDegradeInfo>(gfx.DidDegrade);
        foreach (var d in degrade.Degrades) bands.Add(new Band(d.GfxObjId, d.MaxDist));
        return bands;
    }

    /// <summary>
    /// True when this EnvCell static id (0x01 GfxObj or 0x02 Setup) renders nothing in retail and so
    /// must not be exported as visible geometry. A Setup qualifies only when EVERY one of its parts
    /// does, so a composite that is partly visible is still exported whole. Any read failure returns
    /// false: an unreadable record must never silently delete world art.
    ///
    /// Cross-review f2: a Setup placement carries more than geometry. The UE streamer attaches this
    /// Setup's authored LIGHTS and its static particle program to the spawned actor, and those are
    /// visible in retail even when the mesh is not. A Setup that declares either is therefore kept
    /// whatever its parts do, so dropping invisible geometry can never take an effect with it.
    /// </summary>
    public static bool IsNeverRendered(uint id, Dictionary<uint, bool> cache)
    {
        if (cache != null && cache.TryGetValue(id, out var cached)) return cached;
        var result = false;
        try
        {
            var kind = (byte)(id >> 24);
            if (kind == 0x01)
            {
                result = SelectsNothingAtEveryViewerDistance(BandsForGfxObj(id));
            }
            else if (kind == 0x02)
            {
                var setup = Dats.Portal.Get<DatSetup>(id);
                var carriesEffects = setup.Lights.Count > 0 ||
                                     setup.DefaultScript != 0 || setup.DefaultScriptTable != 0;
                if (setup.Parts.Count > 0 && !carriesEffects)
                {
                    result = true;
                    foreach (var part in setup.Parts)
                    {
                        if (SelectsNothingAtEveryViewerDistance(BandsForGfxObj(part))) continue;
                        result = false;
                        break;
                    }
                }
            }
        }
        catch (Exception)
        {
            result = false; // unreadable -> keep it
        }
        if (cache != null) cache[id] = result;
        return result;
    }

    /// <summary>DAT-independent assertions for the band-selection rule (CI: degrade-visibility-self-test).</summary>
    public static int SelfTest()
    {
        const float Far = 3.4028235E+38f;
        var cases = new (string Name, Band[] Bands, bool Expected)[]
        {
            // The live case: a zero-extent LOD 0 falling through to an explicitly null band.
            ("barrier 0x010028C6", new[] { new Band(0x010028C6u, 0f), new Band(0u, Far) }, true),
            ("barrier 0x010028C7", new[] { new Band(0x010028C7u, 0f), new Band(0u, Far) }, true),
            // Drawn neighbours: LOD 0 carries a real range, so it is reachable and non-null.
            ("prop 0x01001E4A", new[] { new Band(0x01001E4Au, 12f), new Band(0x01001F3Du, 50f), new Band(0u, Far) }, false),
            ("prop 0x01001EDD", new[] { new Band(0x01001EDDu, 12f), new Band(0x01001F5Cu, 50f), new Band(0u, Far) }, false),
            ("prop 0x01002956", new[] { new Band(0x01002956u, 5f), new Band(0x0100295Au, 15f), new Band(0u, Far) }, false),
            // No chain at all: always drawn.
            ("no degrade chain", Array.Empty<Band>(), false),
            // A chain that ends in null only beyond real LODs is normal distance culling, not a marker.
            ("ordinary cull", new[] { new Band(0x01000001u, 25f), new Band(0u, Far) }, false),
            // Cross-review f1: a null band FOLLOWED by a real one must be kept. The client's
            // threshold rule is not modelled here, so any chain that can still resolve to geometry
            // at some distance stays.
            ("null band then a real band", new[] { new Band(0u, 5f), new Band(0x01000001u, 50f), new Band(0u, Far) }, false),
            ("real band last", new[] { new Band(0u, 5f), new Band(0x01000001u, Far) }, false),
            // Cross-review f1 (turn 2): the FINAL band is the chain's fallback, so a trailing real
            // GfxObj is selectable even with MaxDist 0 and must be kept.
            ("real final band, MaxDist 0", new[] { new Band(0u, float.NaN), new Band(0x01000001u, 0f) }, false),
            ("single real band, MaxDist 0", new[] { new Band(0x01000001u, 0f) }, false),
            ("single null band, MaxDist 0", new[] { new Band(0u, 0f) }, true),
            // Degenerate input: an unreachable real band ahead of a null fallback renders nothing.
            ("unreachable real band, null fallback", new[] { new Band(0x01000001u, 0f), new Band(0u, 0f) }, true),
            ("NaN band carrying real geometry", new[] { new Band(0x01000001u, float.NaN), new Band(0u, Far) }, false),
            ("NaN band selecting nothing", new[] { new Band(0u, float.NaN), new Band(0u, Far) }, true),
            ("negative band", new[] { new Band(0x01000001u, -5f), new Band(0x01000002u, 10f) }, false),
        };
        var failures = 0;
        foreach (var (name, bands, expected) in cases)
        {
            var actual = SelectsNothingAtEveryViewerDistance(bands);
            if (actual != expected)
            {
                Console.Error.WriteLine($"FAIL {name}: expected {expected}, got {actual}");
                failures++;
            }
        }
        var drawnCases = new (string Name, Band[] Bands, uint Expected)[]
        {
            // #3413: the tree's chain names its crossed-card mesh at every reachable level.
            ("tree draws its level-0 cards", new[] { new Band(0x01003AF2u, 50f), new Band(0x01003AF2u, 100f),
                new Band(0x01003AF2u, 200f), new Band(0u, Far) }, 0x01003AF2u),
            // A body part draws its finer level 0, not the coarser base named at level 1.
            ("body part draws the finer level 0", new[] { new Band(0x01001791u, 6f), new Band(0x01000D23u, 8f),
                new Band(0u, Far) }, 0x01001791u),
            ("chain naming the part itself", new[] { new Band(0x01000D23u, 12f), new Band(0u, Far) }, 0x01000D23u),
            ("no degrade chain", Array.Empty<Band>(), 0x01000D23u),
            // An unreachable band 0 falls through to the next band, never back to the base part.
            ("zero-extent band 0 falls through", new[] { new Band(0x01000D23u, 0f), new Band(0x01001791u, 8f),
                new Band(0u, Far) }, 0x01001791u),
            // The collision-only marker 0x010028C6: a selected null band draws nothing.
            ("marker selects nothing", new[] { new Band(0x010028C6u, 0f), new Band(0u, Far) }, 0u),
            ("null band 0 draws nothing", new[] { new Band(0u, 6f), new Band(0x01001791u, Far) }, 0u),
            ("NaN band 0 falls through", new[] { new Band(0x01001791u, float.NaN), new Band(0u, Far) }, 0u),
            ("single band is the fallback", new[] { new Band(0x01001791u, 0f) }, 0x01001791u),
            ("no band reachable selects the final band", new[] { new Band(0x01001791u, 0f),
                new Band(0x01003AF2u, 0f) }, 0x01003AF2u),
        };
        foreach (var (name, bands, expected) in drawnCases)
        {
            var actual = ClosestDrawnGfxObj(0x01000D23u, bands);
            if (actual != expected)
            {
                Console.Error.WriteLine($"FAIL {name}: expected 0x{expected:X8}, got 0x{actual:X8}");
                failures++;
            }
        }
        var total = cases.Length + drawnCases.Length;
        Console.WriteLine(failures == 0
            ? $"degrade-visibility self-test: {total}/{total} cases passed"
            : $"degrade-visibility self-test: {failures} of {total} cases FAILED");
        return failures == 0 ? 0 : 1;
    }
}
