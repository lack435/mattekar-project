using System.Text.Json;
using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Export every ClothingTable's part swaps per Setup as plain JSON, for the worn-clothing survey (tools/garments,
/// ADR 0056). Each swap names the table's GfxObj and the GfxObj the client actually draws for it (its closest drawn
/// degrade level, DegradeVisibility.ClosestDrawnGfxObj): a retail part swap reports the drawn one and a native
/// session the table's, so a remastered piece is registered under both (#9519: the Celdon girth's table pelvis
/// 0x0100123C draws 0x01001808).
/// Also lists the character-creation bodies and their hairstyle alternates, whose live Setup the clothing tables do not
/// name. Generated locally from the player's DATs; never committed or shipped.
/// </summary>
internal static class ClothingTablesExport
{
    private static readonly JsonSerializerOptions Json = new() { WriteIndented = false };

    public static int Export(string outDir)
    {
        Directory.CreateDirectory(outDir);
        var drawn = new Dictionary<uint, uint>();
        uint Drawn(uint gfxObj)
        {
            if (!drawn.TryGetValue(gfxObj, out var id))
                drawn[gfxObj] = id = Dats.Portal.Contains(gfxObj) ? DegradeVisibility.ClosestDrawnGfxObj(gfxObj) : 0;
            return id;
        }

        var setupParts = new Dictionary<uint, IReadOnlyList<uint>?>();
        IReadOnlyList<uint>? Parts(uint setup)
        {
            if (!setupParts.TryGetValue(setup, out var parts))
                setupParts[setup] = parts = Dats.Portal.Contains(setup) ? Dats.Portal.Get<DatSetup>(setup).Parts : null;
            return parts;
        }

        var tables = new List<Dictionary<string, object>>();
        foreach (var id in Dats.Portal.Ids.Where(key => key >> 24 == 0x10).OrderBy(key => key))
        {
            var table = Dats.Portal.Read<DatClothingTable>(id);
            var setups = new List<Dictionary<string, object>>();
            foreach (var (setup, effect) in table.ClothingBaseEffects.OrderBy(pair => pair.Key))
            {
                var parts = Parts(setup);
                var swaps = effect.CloObjectEffects.Select(swap => new Dictionary<string, object>
                {
                    ["part"] = swap.Index,
                    ["gfxobj"] = swap.ModelId,
                    ["drawn"] = Drawn(swap.ModelId),
                    ["default_drawn"] = parts != null && swap.Index < parts.Count ? Drawn(parts[(int)swap.Index]) : 0u,
                    ["textures"] = swap.CloTextureEffects
                        .Select(texture => new[] { texture.OldTexture, texture.NewTexture }).ToList(),
                }).ToList();
                setups.Add(new Dictionary<string, object>
                {
                    ["setup"] = setup,
                    ["part_count"] = parts?.Count ?? -1,
                    ["swaps"] = swaps,
                });
            }
            tables.Add(new Dictionary<string, object>
            {
                ["clothing_base"] = id,
                ["setups"] = setups,
                ["palette_templates"] = table.ClothingSubPalEffects.Keys.OrderBy(key => key).ToList(),
            });
        }

        var bodies = new List<Dictionary<string, object>>();
        var chargen = Dats.Portal.Read<DatCharGen>(DatCharGen.FileId);
        foreach (var (heritage, group) in chargen.HeritageGroups.OrderBy(pair => pair.Key))
            foreach (var (sex, body) in group.Genders.OrderBy(pair => pair.Key))
                bodies.Add(new Dictionary<string, object>
                {
                    ["heritage"] = heritage,
                    ["heritage_name"] = group.Name,
                    ["sex"] = sex,
                    ["sex_name"] = body.Name,
                    ["setup"] = body.SetupId,
                    ["alternates"] = body.HairStyleList.Select(style => style.AlternateSetup).Where(alt => alt != 0)
                        .Distinct().ToList(),
                });

        var path = Path.Combine(outDir, "clothing_tables.json");
        File.WriteAllText(path, JsonSerializer.Serialize(new Dictionary<string, object>
        {
            ["schema"] = "mattekar.datpipe.clothing-tables.v1",
            ["generator"] = "datpipe",
            ["source"] = "client_portal.dat ClothingTable 0x10 ClothingBaseEffects, CharGen 0x0E000002",
            ["tables"] = tables,
            ["bodies"] = bodies,
        }, Json));
        Console.WriteLine($"clothing tables: {tables.Count} tables, {drawn.Count} GfxObjs, {bodies.Count} bodies -> {path}");
        return tables.Count > 0 ? 0 : 1;
    }
}
