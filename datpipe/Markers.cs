namespace DatPipe;

/// <summary>
/// Deny list of "marker" setups the AC client does NOT draw but that live in the cell DAT as static
/// objects (server-only spawn / safe-spot / editor markers -- e.g. 0x02000C39, a red+green glowing shape
/// at dungeon teleport-in points). AC's skip is client-runtime, NOT a DAT flag, so it can't be derived
/// per-object; instead this is the family of setups built ENTIRELY from the dedicated solid-colour marker
/// textures 0x060038EA (red) / 0x060038EB (green), enumerated by `datpipe find-markers`. The static-object
/// exporters (EnvCells, LandblockObjects) skip these so they don't render in UE, matching the client.
///
/// find-markers OVER-includes: a few real objects also use only those textures, so the raw output was
/// hand-pruned against a live render (removed non-markers). This is the curated result.
///
/// STOPGAP (2026-07-01): a curated list, not a runtime rule. If a marker slips through, add its texture(s)
/// to find-markers and regenerate; if a real object is wrongly hidden, remove it here.
/// </summary>
internal static class Markers
{
    public static readonly HashSet<uint> MarkerSetups = new()
    {
        0x02000C39u, 0x02000C3Au, 0x02000C3Bu, 0x02000C3Cu, 0x02000C3Du, 0x02000C3Eu, 0x02000C3Fu,
        0x02000C40u, 0x02000C41u, 0x02000C42u, 0x02000C43u, 0x02000C44u, 0x02000C45u, 0x02000C46u,
        0x02000C47u, 0x02000C48u, 0x02000C7Du, 0x02000F4Au, 0x02000F4Bu, 0x02000F4Cu, 0x02000F4Du,
        0x02000F4Eu, 0x02000F4Fu, 0x02000F50u, 0x02000F53u, 0x02000F55u, 0x02000F57u, 0x020017DDu,
        0x02001A3Eu, 0x02001A3Fu, 0x02001A40u,
    };

    /// <summary>True if this static-object id is a client-hidden marker (skip it on export).</summary>
    public static bool IsMarker(uint id) => MarkerSetups.Contains(id);
}
