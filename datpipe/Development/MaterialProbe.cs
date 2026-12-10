using System.Text.Json;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Diagnostic: walk the surfaces of a set of models and classify what our current exporter gets
/// wrong, to size the object-material work. For each distinct Surface (0x08) it reports the AC
/// surface model fields the exporter ignores -- OrigPaletteId, Translucency, Luminosity, and the
/// SurfaceFlags flags (ClipMap/Translucent/Luminous) -- plus whether the referenced texture is
/// paletted with a null DefaultPaletteId (the case where ExportTexture throws -> we render black).
/// Read-only; needs only client_portal.dat.
/// </summary>
internal static class MaterialProbe
{
    public static int Run(IEnumerable<uint> modelIds, string label)
    {
        var portal = Dats.Portal;
        var hires = Dats.HighRes;
        var surfacesSeen = new HashSet<uint>();
        int surfTotal = 0, image = 0, clipmap = 0, solid = 0;
        int texInPortal = 0, texInHires = 0, texMissing = 0, needsAlpha = 0, needsEmissive = 0;
        var hiresModels = new SortedSet<string>();
        var missingModels = new SortedSet<string>();
        var alphaModels = new SortedSet<string>();
        var lumModels = new SortedSet<string>();

        foreach (var modelId in modelIds.Distinct())
        {
            foreach (var surfId in SurfacesOf(modelId))
            {
                if (!surfacesSeen.Add(surfId)) continue; // each surface analysed once globally
                if ((surfId >> 24) != 0x08 || !portal.Contains(surfId)) continue;
                surfTotal++;
                SurfaceMaterial s;
                try { s = Dats.Portal.Get<SurfaceMaterial>(surfId); } catch { continue; }

                var t = s.Type;
                bool isImage = t.HasFlag(SurfaceFlags.Base1Image);
                bool isClip = t.HasFlag(SurfaceFlags.Base1ClipMap);
                if (isImage) image++; else if (isClip) clipmap++; else solid++;

                if (t.HasFlag(SurfaceFlags.Translucent) || t.HasFlag(SurfaceFlags.Alpha) ||
                    t.HasFlag(SurfaceFlags.InvAlpha) || isClip || s.Translucency > 0f)
                { needsAlpha++; foreach (var m in OwnerHex(modelId)) alphaModels.Add(m); }
                if (t.HasFlag(SurfaceFlags.Luminous) || s.Luminosity > 0f)
                { needsEmissive++; foreach (var m in OwnerHex(modelId)) lumModels.Add(m); }

                if (!(isImage || isClip)) continue;       // solid-colour surfaces have no texture
                var texId = ResolveTextureId(s);
                if (texId is not { } tid) continue;
                bool inPortal = portal.Contains(tid);
                bool inHires = hires is not null && hires.Contains(tid);
                if (inPortal) texInPortal++;
                else if (inHires) { texInHires++; foreach (var m in OwnerHex(modelId)) hiresModels.Add(m); }   // black NOW, fixed by reading highres
                else { texMissing++; foreach (var m in OwnerHex(modelId)) missingModels.Add(m); }              // black, in neither dat
            }
        }

        Console.WriteLine($"material probe [{label}]: {surfTotal} distinct surfaces "
            + $"({image} image, {clipmap} clipmap, {solid} solid)");
        Console.WriteLine($"  texture in client_portal.dat (exports today):          {texInPortal}");
        Console.WriteLine($"  texture ONLY in client_highres.dat (BLACK now -> fix): {texInHires}"
            + $"  across {hiresModels.Count} models");
        Console.WriteLine($"  texture in NEITHER dat (black, unrecoverable):         {texMissing}"
            + $"  across {missingModels.Count} models");
        Console.WriteLine($"  NEEDS alpha (clipmap/translucent/alpha):               {needsAlpha}"
            + $"  across {alphaModels.Count} models");
        Console.WriteLine($"  NEEDS emissive (luminous):                             {needsEmissive}"
            + $"  across {lumModels.Count} models");
        Console.WriteLine($"  sample HIGHRES-only models: {string.Join(",", hiresModels.Take(8))}");
        Console.WriteLine($"  sample ALPHA models:        {string.Join(",", alphaModels.Take(8))}");
        Console.WriteLine($"  sample LUMINOUS models:     {string.Join(",", lumModels.Take(8))}");
        return 0;
    }

    /// <summary>Verify the review's blocker: does ExportTexture's hardcoded PortalDat palette read ever
    /// fail? Reports (1) the highres dat's file-type histogram -- if it has no 0x04 Palettes, a highres
    /// texture can never need a highres-only palette; and (2) a scan of all 0x02 setup textures for any
    /// paletted texture whose DefaultPaletteId is missing from PortalDat (the case that would throw -> black).
    /// Also reports SurfaceFlags flag co-occurrence for the alpha-precedence question.</summary>
    public static int ProbeHighres()
    {
        var portal = Dats.Portal;
        var hires = Dats.HighRes;
        if (hires is null) { Console.WriteLine("client_highres.dat NOT loaded"); }
        else
        {
            var byType = new SortedDictionary<byte, int>();
            foreach (var id in hires.Ids) { var hi = (byte)(id >> 24); byType.TryGetValue(hi, out var c); byType[hi] = c + 1; }
            Console.WriteLine($"client_highres.dat: {hires.Count} files");
            foreach (var (hi, n) in byType) Console.WriteLine($"  0x{hi:X2}______ {n,8}");
            Console.WriteLine($"  -> palettes (0x04) in highres: {(byType.ContainsKey(0x04) ? byType[0x04].ToString() : "0 (blocker impossible)")}");
        }

        // Scan every referenced texture for the palette-throw risk + flag co-occurrence.
        int paletted = 0, paletteMissingPortal = 0, clipAndTransl = 0, alphaOpaque = 0;
        var seenTex = new HashSet<uint>();
        var seenSurf = new HashSet<uint>();
        foreach (var setupId in portal.Ids.Where(k => (k >> 24) == 0x02))
        {
            foreach (var surfId in SurfacesOf(setupId))
            {
                if (!seenSurf.Add(surfId) || (surfId >> 24) != 0x08 || !Dats.Portal.Contains(surfId)) continue;
                SurfaceMaterial s; try { s = Dats.Portal.Get<SurfaceMaterial>(surfId); } catch { continue; }
                var ty = s.Type;
                if (ty.HasFlag(SurfaceFlags.Base1ClipMap) && ty.HasFlag(SurfaceFlags.Translucent)) clipAndTransl++;
                if ((ty.HasFlag(SurfaceFlags.Alpha) || ty.HasFlag(SurfaceFlags.InvAlpha)) && !ty.HasFlag(SurfaceFlags.Translucent) && s.Translucency == 0f) alphaOpaque++;
                if (ResolveTextureId(s) is not { } tid || !seenTex.Add(tid)) continue;
                RenderSurface tex; try { tex = Dats.SourceOf(tid).Read<RenderSurface>(tid); } catch { continue; }
                bool isPal = tex.Format is PixelFormatId.PFID_P8 or PixelFormatId.PFID_INDEX16 or PixelFormatId.PFID_A8P8;
                if (!isPal) continue;
                paletted++;
                if (tex.DefaultPaletteId is { } pal && !portal.Contains(pal)) paletteMissingPortal++; // would throw in ExportTexture
            }
        }
        Console.WriteLine($"all-setup texture scan: {paletted} paletted textures referenced");
        Console.WriteLine($"  paletted with palette MISSING from portal (would throw -> black): {paletteMissingPortal}  <- the blocker's incidence");
        Console.WriteLine($"surface flags: ClipMap+Translucent co-occur: {clipAndTransl};  Alpha/InvAlpha but opaque (transl=0): {alphaOpaque}");
        return 0;
    }

    /// <summary>Dump the full surface->texture chain for one model, to pin why it renders black/wrong.</summary>
    public static int Detail(uint modelId)
    {
        var portal = Dats.Portal;
        Console.WriteLine($"=== model 0x{modelId:X8} ===");
        foreach (var surfId in SurfacesOf(modelId).Distinct())
        {
            if ((surfId >> 24) != 0x08 || !portal.Contains(surfId))
            {
                Console.WriteLine($"  surface 0x{surfId:X8}: not a 0x08 surface / missing");
                continue;
            }
            var s = Dats.Portal.Get<SurfaceMaterial>(surfId);
            var texId = ResolveTextureId(s);
            string texInfo = "(none)";
            if (texId is { } tid)
            {
                var hires = Dats.HighRes;
                bool inPortal = portal.Contains(tid);
                bool inHires = hires is not null && hires.Contains(tid);
                if (!inPortal && !inHires) texInfo = $"0x{tid:X8} MISSING (not in portal OR highres)";
                else
                {
                    var src = inPortal ? Dats.Portal : Dats.HighRes!;
                    var where = inPortal ? "portal" : "HIGHRES";
                    try { var tx = src.Read<RenderSurface>(tid); texInfo = $"0x{tid:X8} [{where}] fmt={tx.Format} defPal={(tx.DefaultPaletteId?.ToString("X8") ?? "null")} {tx.Width}x{tx.Height}"; }
                    catch (Exception e) { texInfo = $"0x{tid:X8} [{where}] READ-THREW: {e.GetType().Name}"; }
                }
            }
            Console.WriteLine($"  surf 0x{surfId:X8}: Type={s.Type} origTex=0x{s.OrigTextureId:X8} origPal=0x{s.OrigPaletteId:X8} "
                + $"color=0x{s.ColorValue:X8} transl={s.Translucency:0.##} lum={s.Luminosity:0.##}");
            Console.WriteLine($"      -> resolvedTex {texInfo}");
        }
        return 0;
    }

    /// <summary>Find "marker" setups: server-only spawn/safe-spot markers (e.g. 0x02000C39, a red+green
    /// glowing shape) that the AC client does NOT draw but datpipe exports as EnvCell/LandblockInfo statics.
    /// AC's skip is client-runtime (not a DAT flag), so we detect them by their tell: they are built ENTIRELY
    /// from the dedicated solid-colour "marker" textures (0x060038EA red / 0x060038EB green, etc.). A setup
    /// is a marker iff it has textured surfaces and EVERY one resolves to a marker texture. Pass a custom
    /// texture set as a comma-list; default is the red/green pair 0x02000C39 uses. Prints a paste-ready
    /// deny-list initializer. NOTE this OVER-includes (always hand-prune the output against a live render):
    /// (1) some real props are built only from these textures; (2) SOLID-COLOUR surfaces resolve to null and
    /// are ignored, so an object mixing marker-textured + flat-shaded surfaces still passes the .All() test.</summary>
    public static int FindMarkers(HashSet<uint> markerTextures)
    {
        var portal = Dats.Portal;
        var markers = new List<(uint setup, int surfCount)>();
        foreach (var setupId in portal.Ids.Where(k => (k >> 24) == 0x02).OrderBy(k => k))
        {
            var texes = SurfacesOf(setupId).Select(SurfaceTexOf).Where(t => t is not null).Select(t => t!.Value).ToList();
            if (texes.Count == 0) continue;                 // no textured surfaces -> not this kind of marker
            if (texes.All(markerTextures.Contains)) markers.Add((setupId, texes.Count));
        }
        Console.WriteLine($"find-markers: marker textures {string.Join(",", markerTextures.Select(t => $"0x{t:X8}"))}");
        Console.WriteLine($"  {markers.Count} setup(s) built entirely from marker textures:");
        foreach (var (setup, n) in markers)
            Console.WriteLine($"  0x{setup:X8}  ({n} textured surfaces)");
        Console.WriteLine("\n// paste into MarkerSetups deny list:");
        Console.WriteLine(string.Join(", ", markers.Select(m => $"0x{m.setup:X8}u")));
        return 0;
    }

    // Resolve a surface id (0x08) to its underlying Texture (0x06) id, or null (non-0x08 / solid-colour).
    private static uint? SurfaceTexOf(uint surfId)
    {
        if ((surfId >> 24) != 0x08 || !Dats.Portal.Contains(surfId)) return null;
        try { return ResolveTextureId(Dats.Portal.Get<SurfaceMaterial>(surfId)); } catch { return null; }
    }

    // The model ids (modelId) whose surface we're attributing -- just the model itself; helper keeps call sites tidy.
    private static IEnumerable<string> OwnerHex(uint modelId) { yield return $"0x{modelId:X8}"; }

    private static IEnumerable<uint> SurfacesOf(uint modelId)
    {
        var portal = Dats.Portal;
        var hi = (byte)(modelId >> 24);
        if (hi == 0x01)
        {
            if (portal.Contains(modelId))
                foreach (var s in Dats.Portal.Get<DatGfxObj>(modelId).Surfaces) yield return s;
        }
        else if (hi == 0x02 && portal.Contains(modelId))
        {
            var setup = Dats.Portal.Get<DatSetup>(modelId);
            foreach (var part in setup.Parts)
                if ((part >> 24) == 0x01 && portal.Contains(part))
                    foreach (var s in Dats.Portal.Get<DatGfxObj>(part).Surfaces) yield return s;
        }
    }

    // Same resolution the exporter uses: Surface(0x08) -> SurfaceTexture(0x05).Textures[0] or a direct Texture(0x06).
    private static uint? ResolveTextureId(SurfaceMaterial s)
    {
        var t = s.OrigTextureId;
        if (t == 0) return null;
        var hi = (byte)(t >> 24);
        if (hi == 0x05 && Dats.Portal.Contains(t))
        {
            var st = Dats.Portal.Get<ImgTex>(t);
            return st.Textures.Count > 0 ? st.Textures[0] : null;
        }
        return hi == 0x06 ? t : null;
    }

    /// <summary>Probe the distinct models referenced by a landblock_objects.json manifest.</summary>
    public static int RunFromManifest(string manifestPath)
    {
        if (!File.Exists(manifestPath))
        {
            Console.Error.WriteLine($"manifest not found: {manifestPath} (run export-objects first)");
            return 1;
        }
        var models = new HashSet<uint>();
        using var doc = JsonDocument.Parse(File.ReadAllText(manifestPath));
        foreach (var block in doc.RootElement.GetProperty("objects").EnumerateObject())
            foreach (var obj in block.Value.EnumerateArray())
            {
                var m = obj.GetProperty("model").GetString()!;
                models.Add(Convert.ToUInt32(m.AsSpan(2).ToString(), 16));
            }
        return Run(models, $"{Path.GetFileName(manifestPath)}: {models.Count} models");
    }
}
