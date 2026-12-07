using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Per-part composition exports (ADR 0005, static-attach form): the UE runtime composes a
/// clothed character from the bridge's AcPartSwap set (protocol v10) by attaching one
/// per-gfx STATIC piece per body-part slot to the leader skeleton's slot bone. The two
/// exports here feed that:
///   - export-gfx-all: every 0x01 GfxObj as a part-local static glTF + gfx_meshes.json
///     (with per-gfx tex_slots for runtime re-texturing) -- setup-independent, complete
///     by construction
///   - export-part-defaults: every Setup's per-slot default gfx DID + DefaultScale in one
///     setup_part_defaults.json (the only per-setup data the composition needs)
/// (The interim per-setup skeletal piece export was removed once the static path was
/// verified live; see ADR 0005 and git history for the leader-pose form.)
/// </summary>
internal static partial class Exporter
{
    /// <summary>Emit the per-slot DEFAULTS (gfx DID + DefaultScale) for EVERY Setup into one
    /// setup_part_defaults.json (import_gfx.py merges it into the runtime setup_parts.json).</summary>
    public static int ExportPartDefaults(string outDir)
    {
        Directory.CreateDirectory(outDir);
        var inv = System.Globalization.CultureInfo.InvariantCulture;
        var entries = new List<string>();
        int ok = 0, failed = 0;
        foreach (var id in Dats.Portal.Ids.Where(k => (k >> 24) == 0x02).OrderBy(k => k))
        {
            DatSetup setup;
            try { setup = Dats.Portal.Get<DatSetup>(id); }
            catch { failed++; continue; }
            if (setup.Parts.Count == 0) continue;
            var defaults = string.Join(", ", setup.Parts.Select(p => $"\"0x{p:X8}\""));
            var scales = string.Join(", ", Enumerable.Range(0, setup.Parts.Count).Select(i =>
            {
                var s = i < setup.DefaultScale.Count ? setup.DefaultScale[i] : System.Numerics.Vector3.One;
                return string.Format(inv, "[{0:R}, {1:R}, {2:R}]", s.X, s.Y, s.Z);
            }));
            entries.Add($"  \"0x{id:X8}\": {{\"defaults\": [{defaults}], \"default_scale\": [{scales}]}}");
            ok++;
        }
        var path = Path.Combine(outDir, "setup_part_defaults.json");
        File.WriteAllText(path,
            "{\n\"kind\": \"setup_id -> {defaults: gfx per slot, default_scale: Vector3 per slot}\",\n" +
            "\"setups\": {\n" + string.Join(",\n", entries) + "\n}\n}\n");
        Console.WriteLine($"export-part-defaults: {ok} setup(s), {failed} unreadable -> {path}");
        return 0;
    }

    /// <summary>Bulk per-GfxObj STATIC export (ADR 0005 deferred optimization, adopted): every
    /// 0x01 GfxObj as one static glTF in PART-LOCAL space + a manifest with per-gfx tex_slots.
    /// AC parts are rigid (one bone each), so the UE runtime attaches these to the leader's
    /// slot bone directly -- setup-independent, so the piece roster can never be incomplete
    /// (unlike the per-setup skeletal pieces, which stay as a fallback). ~15.3k meshes.</summary>
    public static int ExportGfxAll(string outDir, int limit, bool dryRun)
    {
        var ids = Dats.Portal.Ids.Where(k => (k >> 24) == 0x01).OrderBy(k => k).ToList();
        if (limit > 0 && ids.Count > limit) ids = ids.Take(limit).ToList();
        Console.WriteLine($"export-gfx-all: {ids.Count} GfxObj(s){(dryRun ? " (dry-run)" : "")}");
        if (dryRun) return 0;

        Directory.CreateDirectory(outDir);
        var manifest = new List<string>();
        var palTextures = new SortedSet<(uint texId, uint palId)>(); // referenced paletted textures
        int ok = 0, empty = 0, failed = 0;
        foreach (var id in ids)
        {
            var name = $"gfxobj_0x{id:X8}";
            try
            {
                var gltf = new Gltf(outDir);
                // One pass over every mesh: read, do not keep (Get would hold the whole corpus).
                var mesh = gltf.AddGfxObj(Dats.Portal.Read<DatGfxObj>(id), id);
                if (mesh < 0) { empty++; continue; }  // no geometry (placeholder/emitter-only)
                gltf.AddNode(mesh, null);
                gltf.Write(outDir, name);
                var texSlots = string.Join(", ", gltf.OrigTexToSlot.Select(
                    kv => $"\"0x{kv.Key:X8}\": \"{kv.Value}\""));
                // Palette-indexed slots: slot -> {tex, pal, orig 0x05} (LUT-tintable at runtime;
                // orig lets the runtime follow TextureChange overrides to the CURRENT texture).
                var palSlots = string.Join(", ", gltf.PalSlots.Select(
                    kv => $"\"{kv.Key}\": {{\"tex\": \"0x{kv.Value.texId:X8}\", \"pal\": \"0x{kv.Value.palId:X8}\", " +
                          $"\"orig\": \"0x{kv.Value.origTex:X8}\"}}"));
                var responseSlots = string.Join(", ", gltf.SurfaceSlots.Select(
                    kv => $"\"{kv.Key}\": {{\"surface_did\": \"0x{kv.Value.surfaceDid:X8}\", " +
                          $"\"gfx_did\": \"0x{kv.Value.gfxDid:X8}\"}}"));
                foreach (var ps in gltf.PalSlots.Values) palTextures.Add((ps.texId, ps.palId));
                manifest.Add($"  \"0x{id:X8}\": {{\"file\": \"{name}.gltf\", \"tex_slots\": {{{texSlots}}}, " +
                             $"\"pal_slots\": {{{palSlots}}}, \"response_slots\": {{{responseSlots}}}}}");
                ok++;
            }
            catch (Exception ex) { failed++; Console.Error.WriteLine($"  FAIL {name}: {ex.Message}"); }
            if ((ok + empty + failed) % 1000 == 0)
                Console.WriteLine($"  {ok + empty + failed}/{ids.Count}...");
        }
        var manifestPath = Path.Combine(outDir, "gfx_meshes.json");
        File.WriteAllText(manifestPath,
            "{\n\"kind\": \"gfx_did -> {file, tex_slots (OrigTextureId -> material slot), " +
            "pal_slots (slot -> {tex, pal}), response_slots (slot -> Surface DID)}\",\n" +
            "\"gfx\": {\n" + string.Join(",\n", manifest) + "\n}\n}\n");
        Console.WriteLine($"export-gfx-all: {ok} exported, {empty} empty, {failed} failed");
        Console.WriteLine($"  -> {manifestPath}");

        // Index maps for EVERY paletted 0x06 texture (portal + highres) -- not just the ones
        // pieces reference as defaults: TextureChange overrides retarget slots to arbitrary
        // paletted textures (armor variants), and the tinting runtime needs the CURRENT
        // texture's index map. Bounded (~2.6k of 20.7k 0x06 files are paletted).
        int idxOk = 0, idxFail = 0;
        var idxManifest = new List<string>();
        var allTexIds = new SortedSet<uint>(Dats.Portal.Ids.Where(k => (k >> 24) == 0x06));
        if (Dats.HighRes != null)
            foreach (var k in Dats.HighRes.Ids.Where(k => (k >> 24) == 0x06))
                allTexIds.Add(k);
        foreach (var texId in allTexIds)
        {
            try
            {
                var rel = Gltf.ExportPalIndexMap(outDir, texId);
                if (rel == null) continue; // not a paletted format
                var texRec = Gltf.ReadTex(texId);
                var palId = texRec?.DefaultPaletteId ?? 0;
                idxManifest.Add($"  \"0x{texId:X8}\": {{\"file\": \"{rel}\", \"pal\": \"0x{palId:X8}\"}}");
                idxOk++;
            }
            catch (Exception ex) { idxFail++; Console.Error.WriteLine($"  FAIL palidx 0x{texId:X8}: {ex.Message}"); }
        }

        // SurfaceTexture (0x05) -> its 0x06, so the runtime can translate a TextureChange
        // override's 0x05 target into the index map to sample.
        var surfTex = new List<string>();
        foreach (var stId in Dats.Portal.Ids.Where(k => (k >> 24) == 0x05).OrderBy(k => k))
        {
            try
            {
                var st = Dats.Portal.Get<ImgTex>(stId);
                if (st.Textures.Count > 0)
                    surfTex.Add($"  \"0x{stId:X8}\": \"0x{st.Textures[0]:X8}\"");
            }
            catch { /* skip unreadable */ }
        }

        File.WriteAllText(Path.Combine(outDir, "palidx.json"),
            "{\n\"kind\": \"paletted 0x06 texture -> {index-map png (R=idx low byte, G=idx high byte), default pal}; " +
            "surftex: 0x05 -> 0x06\",\n" +
            "\"textures\": {\n" + string.Join(",\n", idxManifest) + "\n},\n" +
            "\"surftex\": {\n" + string.Join(",\n", surfTex) + "\n}\n}\n");
        Console.WriteLine($"export-gfx-all: {idxOk} palette index map(s), {idxFail} failed; {surfTex.Count} surftex entries");
        return failed == 0 ? 0 : 1;
    }

    /// <summary>Diagnostic: find every DAT source (ClothingTable CBE / CharGen ObjDesc) that
    /// references a GfxObj id as a part swap, printing the owning file + setup key + slot.
    /// Used to chase live-observed AcPartSwap DIDs missing from the export universe.</summary>
    public static int FindPartGfx(uint gfxId)
    {
        int hits = 0;
        foreach (var id in Dats.Portal.Ids.Where(k => (k >> 24) == 0x10))
        {
            DatClothingTable ct;
            try { ct = Dats.Portal.Read<DatClothingTable>(id); }
            catch { continue; }
            foreach (var (setupKey, cbe) in ct.ClothingBaseEffects)
                foreach (var eff in cbe.CloObjectEffects)
                    if (eff.ModelId == gfxId)
                    {
                        Console.WriteLine($"clothing 0x{id:X8} setup=0x{setupKey:X8} slot={eff.Index}");
                        hits++;
                    }
        }
        if (Dats.Portal.Contains(DatCharGen.FileId))
        {
            var cg = Dats.Portal.Get<DatCharGen>(DatCharGen.FileId);
            foreach (var (hgKey, hg) in cg.HeritageGroups)
                foreach (var (sexKey, sex) in hg.Genders)
                {
                    foreach (var apc in sex.BaseObjDesc.AnimPartChanges)
                        if (apc.PartId == gfxId)
                        {
                            Console.WriteLine($"chargen heritage={hgKey} sex={sexKey} setup=0x{sex.SetupId:X8} " +
                                              $"base slot={apc.PartIndex}");
                            hits++;
                        }
                    for (int h = 0; h < sex.HairStyleList.Count; h++)
                        foreach (var apc in sex.HairStyleList[h].ObjDesc.AnimPartChanges)
                            if (apc.PartId == gfxId)
                            {
                                Console.WriteLine($"chargen heritage={hgKey} sex={sexKey} setup=0x{sex.SetupId:X8} " +
                                                  $"hair[{h}] slot={apc.PartIndex}");
                                hits++;
                            }
                }
        }
        // Also scan every SetupModel's default part list -- ACE builds worn appearance
        // from the ITEM's own setup when it has no ClothingBase (the item's parts map
        // onto the wearer's slots), so a live swap DID can originate from a 0x02 file.
        foreach (var id in Dats.Portal.Ids.Where(k => (k >> 24) == 0x02))
        {
            DatSetup sm;
            try { sm = Dats.Portal.Get<DatSetup>(id); }
            catch { continue; }
            for (int i = 0; i < sm.Parts.Count; i++)
                if (sm.Parts[i] == gfxId)
                {
                    Console.WriteLine($"setup 0x{id:X8} part[{i}] (of {sm.Parts.Count})");
                    hits++;
                }
        }
        Console.WriteLine($"{hits} reference(s) to 0x{gfxId:X8}" +
                          (Dats.Portal.Contains(gfxId) ? "" : "  [gfx NOT in portal dat!]"));
        return 0;
    }
}
