using DatPipe.Dat;

namespace DatPipe;

// Character-creation appearance colours (partial of <see cref="PreWorldArt"/>, #2156): what each
// appearance choice looks like, so the creator can paint its swatches and shade stops. The hidden
// client stays the authority for which choices exist (ADR 0020); this is presentation data only,
// keyed exactly as the bridge publishes the choices (heritage, gender, kind, native index).
internal static partial class PreWorldArt
{
    // The bridge's option kinds for the clothing blocks (AcPreWorldCreationOptionKind in
    // shared/include/ac_bridge_protocol.h; the manifest validator mirror-checks the same numbers).
    private const int KindHeadgearStyle = 12;
    private const int KindShirtStyle = 13;
    private const int KindTrousersStyle = 14;
    private const int KindFootwearStyle = 15;

    /// <summary>
    /// The appearance block: <c>palette_sets</c> (each 0x0F set's colour per stop, in PaletteList order,
    /// so stop k is the palette PalSet::GetPaletteID picks for a shade in [k/N, (k+1)/N)),
    /// <c>palettes</c> (each eye colour's single 0x04 palette), and one <c>bodies</c> entry per
    /// (heritage, gender) naming the sets and palettes its choices use, in the client's own option
    /// order. Fails closed: an unreadable or empty set is a problem, never a guess.
    /// </summary>
    private static Dictionary<string, object> ExportAppearance(DatCharGen charGen, List<string> problems)
    {
        var colors = new AppearanceColors(problems);
        var bodies = new List<Dictionary<string, object>>();
        foreach (var (heritageKey, heritage) in charGen.HeritageGroups.OrderBy(pair => pair.Key))
        {
            foreach (var (genderKey, sex) in heritage.Genders.OrderBy(pair => pair.Key))
            {
                var where = $"heritage {heritageKey} gender {genderKey}";
                var body = new Dictionary<string, object>
                {
                    ["heritage_key"] = (int)heritageKey,
                    ["gender_key"] = genderKey,
                    ["skin"] = colors.SkinSet(sex, $"{where} skin"),
                    ["hair_colors"] = sex.HairColorList
                        .Select((set, index) => colors.Set(set, null, $"{where} hair color {index}"))
                        .ToList(),
                    ["eye_colors"] = colors.EyeColors(sex.EyeColorList, where),
                    ["headgear"] = ClothingStyles(colors, sex, sex.HeadgearList, KindHeadgearStyle, $"{where} headgear"),
                    ["shirt"] = ClothingStyles(colors, sex, sex.ShirtList, KindShirtStyle, $"{where} shirt"),
                    ["trousers"] = ClothingStyles(colors, sex, sex.PantsList, KindTrousersStyle, $"{where} trousers"),
                    ["footwear"] = ClothingStyles(colors, sex, sex.FootwearList, KindFootwearStyle, $"{where} footwear"),
                };
                bodies.Add(body);
            }
        }
        return new Dictionary<string, object>
        {
            ["palette_sets"] = colors.PaletteSets,
            ["palettes"] = colors.Palettes,
            ["bodies"] = bodies,
        };
    }

    /// <summary>
    /// One clothing slot's styles, in the client's order: each style's colours in the order its
    /// <c>*_color_index</c> counts them. That is retail's per-style list (the ClothingTable's palette
    /// templates in its hash-bucket order, filtered to the gender's ClothingColorsList), which the
    /// table's stored order already is; it is NOT ClothingColorsList's own order, which differs for most styles.
    /// </summary>
    private static List<Dictionary<string, object>> ClothingStyles(
        AppearanceColors colors, DatCharGenSex sex, IReadOnlyList<DatCharGenStyle> styles, int kind, string where)
    {
        var result = new List<Dictionary<string, object>>();
        for (var index = 0; index < styles.Count; ++index)
        {
            var style = styles[index];
            var styleWhere = $"{where} style {index}";
            var sets = new List<string>();
            DatClothingTable? table = null;
            try
            {
                table = Dats.Portal.Get<DatClothingTable>(style.ClothingTable);
            }
            catch (Exception ex)
            {
                colors.Problems.Add($"{styleWhere}: clothing table 0x{style.ClothingTable:X8} unreadable: {ex.Message}");
            }
            if (table is not null)
            {
                foreach (var template in RetailColorOrder(table.ClothingSubPalEffects.Keys, sex.ClothingColorsList))
                {
                    var effect = table.ClothingSubPalEffects[template];
                    if (effect.CloSubPalettes.Count == 0)
                    {
                        colors.Problems.Add($"{styleWhere}: palette template 0x{template:X8} has no sub-palette");
                        sets.Add("");
                        continue;
                    }
                    var subPalette = effect.CloSubPalettes[0];
                    sets.Add(colors.Set(subPalette.PaletteSet, subPalette.Ranges, $"{styleWhere} color 0x{template:X8}"));
                }
                if (sets.Count == 0)
                {
                    colors.Problems.Add($"{styleWhere}: clothing table 0x{style.ClothingTable:X8} offers none of the gender's colors");
                }
            }
            result.Add(new Dictionary<string, object>
            {
                ["kind"] = kind,
                ["style_index"] = index,
                ["name"] = style.Name,
                ["colors"] = sets,
            });
        }
        return result;
    }

    /// <summary>
    /// A clothing table's palette templates in retail's per-style colour order: the table's own order
    /// (retail walks its hash buckets, which the stored order already follows), keeping only the
    /// templates the gender's ClothingColorsList offers. ClothingColorsList's order plays no part.
    /// </summary>
    internal static List<uint> RetailColorOrder(IEnumerable<uint> tableOrder, IReadOnlyCollection<uint> offered)
    {
        var allowed = new HashSet<uint>(offered);
        return tableOrder.Where(allowed.Contains).ToList();
    }

    /// <summary>
    /// The representative colour of one palette: the sRGB mean of the entries the choice recolours
    /// (Indices), as "RRGGBB", each counted by its Usage when given. Null when no index with a weight
    /// is inside the palette.
    /// </summary>
    internal static string? MeanColor(IReadOnlyList<uint> palette, IEnumerable<int> indices,
        IReadOnlyDictionary<int, double>? usage = null)
    {
        double red = 0;
        double green = 0;
        double blue = 0;
        double total = 0;
        foreach (var index in indices)
        {
            if (index < 0 || index >= palette.Count)
            {
                continue;
            }
            var weight = usage is null ? 1 : usage.GetValueOrDefault(index);
            var argb = palette[index];
            red += weight * ((argb >> 16) & 0xFF);
            green += weight * ((argb >> 8) & 0xFF);
            blue += weight * (argb & 0xFF);
            total += weight;
        }
        if (total <= 0)
        {
            return null;
        }
        return $"{(int)Math.Round(red / total):X2}{(int)Math.Round(green / total):X2}" +
            $"{(int)Math.Round(blue / total):X2}";
    }

    /// <summary>
    /// The entries that differ between the palettes of one family (a set's stops, or a gender's eye
    /// colours): the range the choice recolours. Empty for a family of one.
    /// </summary>
    internal static List<int> VaryingEntries(IReadOnlyList<IReadOnlyList<uint>> family)
    {
        var result = new List<int>();
        if (family.Count < 2)
        {
            return result;
        }
        var length = family.Min(palette => palette.Count);
        for (var index = 0; index < length; ++index)
        {
            var first = family[0][index] & 0x00FFFFFFu;
            if (family.Any(palette => (palette[index] & 0x00FFFFFFu) != first))
            {
                result.Add(index);
            }
        }
        return result;
    }

    /// <summary>
    /// DAT-independent fixtures for the appearance colour rules: retail's per-style colour order (a
    /// table order that differs from ClothingColorsList, a colliding bucket kept in table order, an
    /// unoffered template dropped), the varying-entry range, one stop colour, and a skin stop weighted
    /// by what the front of the face shows.
    /// </summary>
    public static int AppearanceSelfTest()
    {
        var failures = 0;
        void Check(string what, bool passed)
        {
            if (passed)
            {
                Console.WriteLine($"  ok   {what}");
                return;
            }
            Console.Error.WriteLine($"  FAIL {what}");
            ++failures;
        }

        // ClothingColorsList names 0x10, 0x20, 0x30; the table lists them 0x30, 0x10, 0x20 (its bucket
        // order), plus 0x99, which this gender does not offer. Index 0 is the table's first, not 0x10.
        var order = RetailColorOrder(new uint[] { 0x30, 0x99, 0x10, 0x20 }, new uint[] { 0x10, 0x20, 0x30 });
        Check("colour order follows the table, not ClothingColorsList",
            order.SequenceEqual(new uint[] { 0x30, 0x10, 0x20 }));
        // Two templates sharing a bucket (0x13 and 0x03 with 16 buckets) keep the table's order.
        var colliding = RetailColorOrder(new uint[] { 0x13, 0x03 }, new uint[] { 0x03, 0x13 });
        Check("a colliding bucket keeps the table's order", colliding.SequenceEqual(new uint[] { 0x13, 0x03 }));

        var dark = new uint[] { 0xFF000000, 0xFF102030, 0xFF203040, 0xFFFFFFFF };
        var light = new uint[] { 0xFF000000, 0xFF304050, 0xFF405060, 0xFFFFFFFF };
        var varying = VaryingEntries(new IReadOnlyList<uint>[] { dark, light });
        Check("only the recoloured entries vary", varying.SequenceEqual(new[] { 1, 2 }));
        Check("a stop's colour is the mean of its recoloured entries", MeanColor(light, varying) == "384858");
        Check("a family of one has no varying entries",
            VaryingEntries(new IReadOnlyList<uint>[] { dark }).Count == 0);
        Check("no entry in range gives no colour", MeanColor(dark, new[] { 9 }) is null);

        // Entries 1 and 2 face the viewer, 2 covering nine times the area; the larger entry 3 faces away.
        var head = TriangleMesh((1, -1), (3, -1), (5, 1));
        var usage = FrontUsage(head, surface => new IndexedTexels(1, 1, new[] { surface + 1 }));
        Check("only the front of the face weighs a skin entry", usage.Keys.Order().SequenceEqual(new[] { 1, 2 }));
        Check("a skin stop weighs its entries by the area they show", MeanColor(light, varying, usage) == "3E4E5E");
        Check("a face that shows no skin entry gives no colour",
            MeanColor(light, varying, new Dictionary<int, double>()) is null);

        Console.WriteLine(
            failures == 0
                ? "preworld appearance self-test: all cases passed"
                : $"preworld appearance self-test: {failures} case(s) failed");
        return failures == 0 ? 0 : 1;
    }

    /// <summary>The palette sets and palettes the appearance block names, read once each.</summary>
    private sealed class AppearanceColors
    {
        public readonly SortedDictionary<string, List<string>> PaletteSets = new(StringComparer.Ordinal);
        public readonly SortedDictionary<string, string> Palettes = new(StringComparer.Ordinal);
        public readonly List<string> Problems;
        private readonly Dictionary<uint, IReadOnlyList<uint>?> PaletteCache = new();

        public AppearanceColors(List<string> problems)
        {
            Problems = problems;
        }

        /// <summary>
        /// Register a gender's skin set, each stop the colour the front of its face shows most (issue #9498).
        /// Genders that share a set keep the first one's face.
        /// </summary>
        public string SkinSet(DatCharGenSex sex, string where)
        {
            if (PaletteSets.ContainsKey($"0x{sex.SkinPalSet:X8}"))
            {
                return Set(sex.SkinPalSet, null, where);
            }
            Dictionary<int, double>? usage = null;
            try
            {
                usage = SkinUsage(sex);
            }
            catch (Exception ex)
            {
                // The swatch falls back to the plain mean; a custom DAT's odd head must not fail the export.
                Console.Error.WriteLine($"  warning: {where}: no face to weigh the colours by: {ex.Message}");
            }
            return Set(sex.SkinPalSet, null, where, usage);
        }

        /// <summary>
        /// Register a 0x0F set and return its key. Each stop's colour is the mean of the entries that vary
        /// across the set; a set of one stop falls back to its clothing ranges (Ranges, null for skin
        /// and hair), else to the whole palette. Usage weighs the entries when it covers any of them.
        /// </summary>
        public string Set(uint setId, IReadOnlyList<DatCloSubPaletteRange>? ranges, string where,
            IReadOnlyDictionary<int, double>? usage = null)
        {
            var key = $"0x{setId:X8}";
            if (PaletteSets.ContainsKey(key))
            {
                return key;
            }
            PalSet set;
            try
            {
                set = Dats.Portal.Get<PalSet>(setId);
            }
            catch (Exception ex)
            {
                Problems.Add($"{where}: palette set {key} unreadable: {ex.Message}");
                return key;
            }
            var family = new List<IReadOnlyList<uint>>();
            foreach (var paletteId in set.PaletteIds)
            {
                var palette = Read(paletteId, where);
                if (palette is null)
                {
                    return key;
                }
                family.Add(palette);
            }
            if (family.Count == 0)
            {
                Problems.Add($"{where}: palette set {key} has no palettes");
                return key;
            }
            IEnumerable<int> indices = VaryingEntries(family);
            if (!indices.Any())
            {
                indices = ranges is { Count: > 0 }
                    ? ranges.SelectMany(range => Enumerable.Range((int)range.Offset, (int)range.NumColors))
                    : Enumerable.Range(0, family[0].Count);
            }
            var indexList = indices.ToList();
            if (usage is not null && !indexList.Any(usage.ContainsKey))
            {
                usage = null;
            }
            var stops = new List<string>();
            foreach (var palette in family)
            {
                var color = MeanColor(palette, indexList, usage);
                if (color is null)
                {
                    Problems.Add($"{where}: palette set {key} has a stop with no colour in its range");
                    return key;
                }
                stops.Add(color);
            }
            PaletteSets[key] = stops;
            return key;
        }

        /// <summary>A gender's eye colours: each single palette's colour over the entries the family varies.</summary>
        public List<string> EyeColors(IReadOnlyList<uint> paletteIds, string where)
        {
            var family = new List<IReadOnlyList<uint>>();
            foreach (var paletteId in paletteIds)
            {
                var palette = Read(paletteId, $"{where} eye color");
                if (palette is null)
                {
                    return paletteIds.Select(id => $"0x{id:X8}").ToList();
                }
                family.Add(palette);
            }
            var varying = VaryingEntries(family);
            for (var index = 0; index < paletteIds.Count; ++index)
            {
                var key = $"0x{paletteIds[index]:X8}";
                if (Palettes.ContainsKey(key))
                {
                    continue;
                }
                var color = MeanColor(family[index], varying.Count > 0 ? varying : Enumerable.Range(0, family[index].Count));
                if (color is null)
                {
                    Problems.Add($"{where} eye color {index}: palette {key} is empty");
                    continue;
                }
                Palettes[key] = color;
            }
            return paletteIds.Select(id => $"0x{id:X8}").ToList();
        }

        private IReadOnlyList<uint>? Read(uint paletteId, string where)
        {
            if (PaletteCache.TryGetValue(paletteId, out var cached))
            {
                return cached;
            }
            IReadOnlyList<uint>? colors = null;
            try
            {
                var palette = Dats.Portal.Get<DatPalette>(paletteId);
                if (palette.Colors.Count > 0)
                {
                    colors = palette.Colors;
                }
                else
                {
                    Problems.Add($"{where}: palette 0x{paletteId:X8} is empty");
                }
            }
            catch (Exception ex)
            {
                Problems.Add($"{where}: palette 0x{paletteId:X8} unreadable: {ex.Message}");
            }
            PaletteCache[paletteId] = colors;
            return colors;
        }
    }
}
