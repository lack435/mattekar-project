using System.Text.Json;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Pre-world (character select / character creation) presentation source data.
///
/// ADR 0020 keeps the hidden client authoritative for the character-generation
/// option catalog; this exporter only harvests the client's own *presentation*
/// material for those options -- the character-creation map art and the
/// heritage/profession/start-area lore prose -- so Mattekar can present what
/// acclient presents without maintaining a parallel hand-written catalog.
/// </summary>
internal static partial class PreWorldArt
{
    private static readonly JsonSerializerOptions Json = new() { WriteIndented = true };

    // Retail character-generation UI layouts (client_local_English.dat). The named
    // ones come from DidMapper 0x2500000E; the page fields are unnamed there and are
    // identified by their single root element (HeritageField, TownField, ...).
    private const uint LayoutCharGenProgress = 0x21000039u;
    private const uint LayoutHeritageField = 0x21000046u;
    private const uint LayoutProfessionField = 0x21000047u;
    private const uint LayoutTownField = 0x2100004Au;

    // The character-generation string table every layout above binds against.
    private const uint CharGenStringTable = 0x23000002u;

    // MasterProperty ids resolved once through m_emapper (see MasterPropertyNames).
    private const string PropertyTextEntry = "UICore_Text_entry";
    private const string PropertyTooltipEntry = "UICore_Element_tooltip_entry";

    /// <summary>
    /// The client names one heritage differently in its character-generation data
    /// (CharGen 0x0E000002) than in its UI layout state table. Both names are the
    /// client's own. The alias joins them so the authored illustration can be used.
    /// </summary>
    private static readonly Dictionary<string, string> HeritageStateAliases = new()
    {
        ["umbraen"] = "shadow",
    };

    /// <summary>
    /// The client's "Adventurer" template is the layout's "Custom" profession button.
    /// </summary>
    private static readonly Dictionary<string, string> ProfessionStateAliases = new()
    {
        ["adventurer"] = "custom",
    };

    /// <summary>
    /// Naming-convention prose shares the heritage vocabulary but is not lore; the
    /// lore resolver excludes any candidate carrying one of these markers.
    /// </summary>
    private static readonly string[] LoreExclusions =
    {
        "Examples:", "tend to take", "names are formed",
    };

    private const int LoreMinimumLength = 150;

    /// <summary>
    /// The client's own creation pages, in its authored order. The UE flow is built
    /// around exactly these, so a different set is an export failure.
    /// </summary>
    private static readonly string[] ExpectedPageKeys =
    {
        "heritage", "profession", "skills", "appearance", "town", "summary",
    };

    private sealed class ArtEntry
    {
        public string Key = "";
        public string CatalogName = "";
        public string DisplayName = "";
        public string State = "";
        public int Index = -1;
        public int HeritageKey;
        public string? Illustration;
        public string? Icon;
        public string? Tooltip;
        public List<(uint Id, string Text)> Lore = new();

        public string LoreReport => Lore.Count == 0
            ? "<none>"
            : string.Join("+", Lore.Select(passage => $"0x{passage.Id:X8}"));
    }

    /// <summary>
    /// Export the retail character-creation presentation set: the Dereth start-town
    /// map with its authoritative marker geometry, the per-heritage and per-profession
    /// illustrations, the client's page taxonomy, and the lore prose for each option.
    ///
    /// Every art data id and every screen coordinate comes from the client's own UI
    /// layout; every option identity comes from CharGen. Lore is resolved from the
    /// client's character-generation string table by the option's own display name.
    /// An option without authored lore can still be presented.
    /// </summary>
    /// <summary>
    /// The bounded set of retail 0x06 texture DIDs the pre-world screen references: per-heritage and
    /// per-profession illustrations + icons, gender icons, and the Dereth map image + its two shared
    /// markers. This is the exact selection <see cref="Export"/> registers, reused by the editorless
    /// runtime ACTX corpus so the two stay in lockstep. The texture DIDs come from CharGen and the
    /// chargen layouts in the language DAT.
    /// </summary>
    public static SortedSet<uint> CollectTextureDids()
    {
        if (Dats.Language is null)
        {
            throw new InvalidDataException(
                "export-runtime-preworld-art needs client_local_English.dat; pass --dat <install dir>");
        }
        var charGen = Dats.Portal.Get<DatCharGen>(DatCharGen.FileId);
        var problems = new List<string>();
        var heritages = ExportHeritages(charGen, problems);
        var professions = ExportProfessions(charGen, problems);
        var map = ExportMap(charGen, LoreCandidates(), problems);
        // Required sources still have to resolve. The per-option readers handle absent optional
        // layout art and town lore consistently with the source manifest export.
        if (problems.Count > 0)
        {
            throw new InvalidDataException(
                "pre-world art corpus has unresolved sources (would be incomplete): " +
                string.Join("; ", problems));
        }
        var dids = new SortedSet<uint>();

        void Add(string? did)
        {
            if (did is not null && did != "0x00000000")
            {
                dids.Add(Convert.ToUInt32(did[2..], 16));
            }
        }

        foreach (var entry in heritages.Concat(professions))
        {
            Add(entry.Illustration);
            Add(entry.Icon);
        }
        Add(map.Image);
        Add(map.MarkerNormal);
        Add(map.MarkerSelected);
        foreach (var heritage in charGen.HeritageGroups.OrderBy(pair => pair.Key).Select(pair => pair.Value))
        {
            foreach (var (_, gender) in heritage.Genders)
            {
                Add($"0x{gender.IconImage:X8}");
            }
        }
        return dids;
    }

    public static int Export(string outDir)
    {
        if (Dats.Language is null)
        {
            Console.Error.WriteLine(
                "export-preworld-art needs client_local_English.dat; pass --dat <install dir>");
            return 1;
        }
        Directory.CreateDirectory(outDir);

        var charGen = Dats.Portal.Get<DatCharGen>(DatCharGen.FileId);
        var lore = LoreCandidates();
        var textures = new SortedDictionary<string, string>();
        var problems = new List<string>();

        var pages = ExportPages(problems);
        var professions = ExportProfessions(charGen, problems);
        var unresolvedLore = new List<string>();
        AssignLore(professions, lore, problems, unresolvedLore);
        var heritages = ExportHeritages(charGen, problems);
        AssignLore(heritages, lore, problems, unresolvedLore);
        var map = ExportMap(charGen, lore, problems);
        var appearance = ExportAppearance(charGen, problems);

        foreach (var entry in heritages.Concat(professions))
        {
            Register(textures, entry.Illustration, outDir, problems);
            Register(textures, entry.Icon, outDir, problems);
        }
        Register(textures, map.Image, outDir, problems);
        Register(textures, map.MarkerNormal, outDir, problems);
        Register(textures, map.MarkerSelected, outDir, problems);

        // Gender art is heritage-independent in retail; publish one entry per key.
        var genders = new List<Dictionary<string, object>>();
        foreach (var heritage in charGen.HeritageGroups.OrderBy(pair => pair.Key).Select(pair => pair.Value))
        {
            foreach (var (genderKey, gender) in heritage.Genders.OrderBy(pair => pair.Key))
            {
                if (genders.Any(existing => (int)existing["gender_key"] == genderKey))
                    continue;
                var icon = $"0x{gender.IconImage:X8}";
                Register(textures, icon, outDir, problems);
                genders.Add(new Dictionary<string, object>
                {
                    ["gender_key"] = genderKey,
                    ["name"] = gender.Name,
                    ["icon"] = icon,
                });
            }
        }

        // The runtime joins on these, taking the first match, so a repeat would hand
        // one option another's art. Catch it here as well as at import.
        RequireDistinct(heritages.Select(entry => entry.Key), "heritage key", problems);
        RequireDistinct(
            heritages.Select(entry => entry.HeritageKey.ToString()),
            "heritage_key", problems);
        RequireDistinct(professions.Select(entry => entry.Key), "profession key", problems);
        RequireDistinct(
            professions.Select(entry => entry.Index.ToString()),
            "template_index", problems);
        RequireDistinct(map.Towns.Select(town => town.Key), "town key", problems);
        RequireDistinct(
            map.Towns.Select(town => town.StartArea.ToString()),
            "start_area", problems);

        var payload = new Dictionary<string, object>
        {
            ["schema"] = "mattekar.datpipe.preworld-art.v2",
            ["generator"] = "datpipe",
            ["source"] =
                "client_portal.dat CharGen 0x0E000002 + client_local_English.dat " +
                "chargen layouts 0x21000039/46/47/4A and string table 0x23000002",
            ["string_table"] = $"0x{CharGenStringTable:X8}",
            ["pages"] = pages,
            ["heritages"] = heritages.Select(Describe).ToList(),
            ["professions"] = professions.Select(Describe).ToList(),
            ["genders"] = genders,
            ["map"] = map.Describe(),
            // #2156: each appearance choice's colours (PreWorldArt.Appearance.cs).
            ["appearance"] = appearance,
            ["textures"] = textures,
            // Absent lore is honest, not a failure: a passage is only assigned when it
            // names its option in full, and retail's shared OLTHOI text never does.
            // Recorded so a reader can see exactly what carries no prose.
            ["options_without_lore"] = unresolvedLore,
            ["problem_count"] = problems.Count,
            ["problems"] = problems,
        };

        var path = Path.Combine(outDir, "preworld_art.json");
        File.WriteAllText(path, JsonSerializer.Serialize(payload, Json));

        Console.WriteLine(
            $"pre-world art: {heritages.Count} heritages, {professions.Count} professions, " +
            $"{map.Towns.Count} mapped towns, {pages.Count} pages, {textures.Count} textures -> {path}");
        foreach (var entry in heritages.Concat(professions))
            Console.WriteLine(
                $"  {entry.Key,-16} {entry.DisplayName,-16} art={entry.Illustration ?? "-"} " +
                $"lore={entry.LoreReport}");
        foreach (var town in map.Towns)
            Console.WriteLine(
                $"  town {town.Key,-11} {town.Name,-16} marker=({town.MarkerX},{town.MarkerY}) " +
                $"lore={town.LoreString ?? "<none>"}");
        if (problems.Count > 0)
        {
            Console.Error.WriteLine($"pre-world art: {problems.Count} unresolved:");
            foreach (var problem in problems)
                Console.Error.WriteLine($"  {problem}");
            return 1;
        }
        return 0;
    }

    private static void RequireDistinct(
        IEnumerable<string> values, string what, List<string> problems)
    {
        var repeated = values
            .GroupBy(value => value)
            .Where(group => group.Count() > 1)
            .Select(group => group.Key)
            .ToList();
        foreach (var value in repeated)
            problems.Add($"{what} \"{value}\" is used by more than one option");
    }

    private static Dictionary<string, object> Describe(ArtEntry entry)
    {
        var result = new Dictionary<string, object>
        {
            ["key"] = entry.Key,
            ["catalog_name"] = entry.CatalogName,
            ["display_name"] = entry.DisplayName,
            ["layout_state"] = entry.State,
        };
        if (entry.HeritageKey != 0)
            result["heritage_key"] = entry.HeritageKey;
        if (entry.Index >= 0)
            result["template_index"] = entry.Index;
        if (entry.Illustration is not null)
            result["illustration"] = entry.Illustration;
        if (entry.Icon is not null)
            result["icon"] = entry.Icon;
        if (entry.Tooltip is not null)
            result["tooltip"] = entry.Tooltip;
        if (entry.Lore.Count > 0)
        {
            result["lore_strings"] = entry.Lore.Select(p => $"0x{p.Id:X8}").ToList();
            result["lore"] = string.Join("\n\n", entry.Lore.Select(p => Clean(p.Text)));
        }
        return result;
    }

    /// <summary>
    /// Retail authors paragraph breaks in its UI strings as the literal two-character
    /// escape "\n" for the client's own text renderer to interpret, and pads passages
    /// with trailing breaks. Normalise to plain text with real newlines so any
    /// presentation can lay it out.
    /// </summary>
    private static string Clean(string text) =>
        text.Replace("\\r\\n", "\n")
            .Replace("\\n", "\n")
            .Replace("\\r", "\n")
            .Replace("\r\n", "\n")
            .Replace('\r', '\n')
            .Trim();

    private sealed class TownArt
    {
        public string Key = "";
        public string Name = "";
        public int StartArea = -1;
        public int MarkerX;
        public int MarkerY;
        public string? LoreString;
        public string? Lore;

        public Dictionary<string, object> Describe()
        {
            var result = new Dictionary<string, object>
            {
                ["key"] = Key,
                ["name"] = Name,
                ["marker_x"] = MarkerX,
                ["marker_y"] = MarkerY,
            };
            if (StartArea >= 0)
                result["start_area"] = StartArea;
            if (LoreString is not null)
                result["lore_strings"] = new List<string> { LoreString };
            if (Lore is not null)
                result["lore"] = Lore;
            return result;
        }
    }

    private sealed class MapArt
    {
        public string? Image;
        public int Width;
        public int Height;
        public string? MarkerNormal;
        public string? MarkerSelected;
        public int MarkerSize;
        public List<TownArt> Towns = new();

        public Dictionary<string, object> Describe()
        {
            var result = new Dictionary<string, object>
            {
                ["width"] = Width,
                ["height"] = Height,
                ["marker_size"] = MarkerSize,
                ["towns"] = Towns.Select(town => town.Describe()).ToList(),
            };
            if (Image is not null)
                result["image"] = Image;
            if (MarkerNormal is not null)
                result["marker_normal"] = MarkerNormal;
            if (MarkerSelected is not null)
                result["marker_selected"] = MarkerSelected;
            return result;
        }
    }

    /// <summary>
    /// The client's own character-creation page taxonomy and per-page guidance, read
    /// from the retail progress bar (chargen_progress) in its authored order.
    /// </summary>
    private static List<Dictionary<string, object>> ExportPages(List<string> problems)
    {
        var result = new List<Dictionary<string, object>>();
        var layout = ReadLayout(LayoutCharGenProgress, problems);
        if (layout is null)
            return result;
        foreach (var element in Flatten(layout))
        {
            var name = TextOf(element, PropertyTextEntry);
            var tooltip = TextOf(element, PropertyTooltipEntry);
            if (name is null || tooltip is null)
                continue;
            var entry = new Dictionary<string, object>
            {
                ["key"] = Normalize(name),
                ["name"] = name,
                ["tooltip"] = tooltip,
            };
            result.Add(entry);
        }
        // The UE creation flow is built around this exact taxonomy, so an unexpected
        // page set is an export failure here rather than only at import.
        var keys = result.Select(page => (string)page["key"]).ToList();
        if (!keys.SequenceEqual(ExpectedPageKeys))
            problems.Add(
                $"layout 0x{LayoutCharGenProgress:X8} published pages " +
                $"[{string.Join(", ", keys)}] rather than " +
                $"[{string.Join(", ", ExpectedPageKeys)}]");
        return result;
    }

    /// <summary>
    /// Join CharGen's heritage groups to the retail heritage page: per-heritage
    /// illustration state, radio label, tooltip, and lore passage.
    /// </summary>
    private static List<ArtEntry> ExportHeritages(DatCharGen charGen, List<string> problems)
    {
        var result = new List<ArtEntry>();
        var layout = ReadLayout(LayoutHeritageField, problems);
        if (layout is null)
            return result;
        var illustrations = StateImages(layout, "HeritageBackImage", problems);
        var labels = RadioLabels(layout, illustrations.Keys);

        foreach (var (heritageKey, heritage) in charGen.HeritageGroups.OrderBy(pair => pair.Key))
        {
            var entry = BuildHeritageArt(heritageKey, heritage, illustrations, labels, problems);
            if (entry is not null)
                result.Add(entry);
        }
        return result;
    }

    private static ArtEntry? BuildHeritageArt(uint heritageKey, DatHeritageGroup heritage,
        IReadOnlyDictionary<string, string> illustrations,
        IReadOnlyDictionary<string, (string Text, string? Tooltip)> labels,
        List<string> problems)
    {
        var state = ResolveState(heritage.Name, illustrations.Keys, HeritageStateAliases,
            out var stateProblem, out var noMatch);
        var displayName = heritage.Name;
        string? tooltip = null;
        if (state is null)
        {
            if (!noMatch)
            {
                problems.Add($"heritage {heritageKey} \"{heritage.Name}\": {stateProblem}");
                return null;
            }
            Console.Error.WriteLine($"  warning: heritage {heritageKey} \"{heritage.Name}\": " +
                $"{stateProblem}. Keeping the CharGen entry without a layout illustration.");
        }
        else if (labels.TryGetValue(state, out var label))
        {
            if (string.IsNullOrWhiteSpace(label.Text))
            {
                Console.Error.WriteLine($"  warning: heritage {heritageKey} \"{heritage.Name}\" " +
                    "has a blank layout label. Using the CharGen name.");
            }
            else
            {
                displayName = label.Text;
            }
            tooltip = label.Tooltip;
        }

        return new ArtEntry
        {
            Key = state ?? $"heritage_{heritageKey}",
            CatalogName = heritage.Name,
            DisplayName = displayName,
            State = state ?? "",
            HeritageKey = (int)heritageKey,
            Illustration = state is null ? null : illustrations[state],
            Icon = heritage.IconImage == 0 ? null : $"0x{heritage.IconImage:X8}",
            Tooltip = tooltip,
        };
    }

    /// <summary>
    /// Join the heritage-independent retail profession templates to the profession
    /// page's illustrations, labels, tooltips, and lore.
    /// </summary>
    private static List<ArtEntry> ExportProfessions(DatCharGen charGen, List<string> problems)
    {
        var result = new List<ArtEntry>();
        var layout = ReadLayout(LayoutProfessionField, problems);
        if (layout is null)
            return result;
        var illustrations = StateImages(layout, "ProfessionBackImage", problems);
        var labels = RadioLabels(layout, illustrations.Keys);

        // Retail publishes the same template list under every heritage; take the first
        // group's order so template_index matches what the client offers.
        var templates = charGen.HeritageGroups
            .OrderBy(pair => pair.Key)
            .Select(pair => pair.Value.Templates)
            .FirstOrDefault();
        if (templates is null || templates.Count == 0)
        {
            problems.Add("CharGen published no profession templates");
            return result;
        }
        for (var index = 0; index < templates.Count; ++index)
        {
            var template = templates[index];
            var state = ResolveState(
                template.Name, illustrations.Keys, ProfessionStateAliases, out var stateProblem, out _);
            if (state is null)
            {
                problems.Add($"profession \"{template.Name}\": {stateProblem}");
                continue;
            }
            var display = labels.TryGetValue(state, out var label) ? label.Text : template.Name;
            var entry = new ArtEntry
            {
                Key = state,
                CatalogName = template.Name,
                DisplayName = display,
                State = state,
                Index = index,
                Illustration = illustrations[state] == "0x00000000" ? null : illustrations[state],
                Icon = $"0x{template.IconImage:X8}",
                Tooltip = labels.TryGetValue(state, out var tip) ? tip.Tooltip : null,
            };
            // The retail Custom/Adventurer template has neither illustration nor prose.
            result.Add(entry);
        }
        return result;
    }

    /// <summary>
    /// Read the retail start-town page: the map of Dereth, its two marker states, and
    /// each town's marker centre in map-image space so any presentation can scale it.
    /// </summary>
    private static MapArt ExportMap(
        DatCharGen charGen, IReadOnlyList<(uint Id, string Text)> lore, List<string> problems)
    {
        var art = new MapArt();
        var layout = ReadLayout(LayoutTownField, problems);
        if (layout is null)
            return art;

        var mapBox = FindElement(layout, "MapBox");
        var map = FindElement(layout, "Map");
        if (mapBox is null || map is null)
        {
            problems.Add($"layout 0x{LayoutTownField:X8} has no MapBox/Map element");
            return art;
        }
        art.Width = (int)map.Width;
        art.Height = (int)map.Height;
        foreach (var media in map.Media.Where(m => m.Type == DatMediaType.Image))
            art.Image = $"0x{media.File:X8}";

        // Town hotspots are children of MapBox; their marker child carries the icon.
        foreach (var (_, town) in mapBox.Children.OrderBy(pair => pair.Key))
        {
            var marker = town.Children.Values.FirstOrDefault(
                child => child.Media.Any(m => m.Type == DatMediaType.Image) ||
                         child.States.Values.Any(s => s.Media.Any(m => m.Type == DatMediaType.Image)));
            if (marker is null)
                continue;
            var normal = marker.States.OrderBy(pair => pair.Key)
                .SelectMany(pair => pair.Value.Media)
                .Where(m => m.Type == DatMediaType.Image)
                .Select(m => $"0x{m.File:X8}")
                .ToList();
            if (normal.Count > 0)
            {
                art.MarkerNormal ??= normal[0];
                if (normal.Count > 1)
                    art.MarkerSelected ??= normal[1];
            }
            art.MarkerSize = art.MarkerSize == 0 ? (int)marker.Width : art.MarkerSize;

            var label = town.Children.Values
                .Select(child => TextOf(child, PropertyTextEntry))
                .FirstOrDefault(text => text is not null);
            var name = label ?? "";
            if (name.Length == 0)
                continue;
            // Marker position is relative to MapBox; the map image itself is inset.
            var entry = new TownArt
            {
                Key = Normalize(name),
                Name = name,
                MarkerX = (int)(town.X + marker.X + marker.Width / 2 - map.X),
                MarkerY = (int)(town.Y + marker.Y + marker.Height / 2 - map.Y),
                StartArea = StartAreaIndex(charGen, name),
            };
            // A marker the client's own start-area list does not name has nothing to
            // join onto, so it is an export failure rather than a silent omission.
            if (entry.StartArea < 0)
            {
                problems.Add(
                    $"map marker \"{name}\" matches no CharGen start area");
            }
            AssignTownLore(entry, lore, problems);
            art.Towns.Add(entry);
        }
        if (art.Towns.Count == 0)
            problems.Add($"layout 0x{LayoutTownField:X8} published no town markers");
        // The map is only presentable with its image and both marker states.
        if (art.Image is null)
            problems.Add($"layout 0x{LayoutTownField:X8} published no map image");
        if (art.MarkerNormal is null || art.MarkerSelected is null)
            problems.Add(
                $"layout 0x{LayoutTownField:X8} published fewer than two marker states");
        if (art.Width <= 0 || art.Height <= 0)
            problems.Add($"layout 0x{LayoutTownField:X8} published no map extent");
        if (art.MarkerSize <= 0)
            problems.Add($"layout 0x{LayoutTownField:X8} published no marker size");
        return art;
    }

    private static int StartAreaIndex(DatCharGen charGen, string name)
    {
        for (var index = 0; index < charGen.StarterAreas.Count; ++index)
            if (string.Equals(charGen.StarterAreas[index].Name, name, StringComparison.OrdinalIgnoreCase))
                return index;
        return -1;
    }

    /// <summary>
    /// Decode one referenced data id into the shared texture output dir and record its
    /// relative path. Absent ids (0x00000000) are legitimate -- the retail Custom
    /// profession has no illustration.
    /// </summary>
    private static void Register(
        SortedDictionary<string, string> textures, string? did,
        string outDir, List<string> problems)
    {
        if (did is null || did == "0x00000000" || textures.ContainsKey(did))
            return;
        var id = Convert.ToUInt32(did[2..], 16);
        try
        {
            if (!Exporter.ExportTextureById(id, outDir))
            {
                problems.Add($"texture {did} did not decode");
                return;
            }
        }
        catch (Exception ex)
        {
            problems.Add($"texture {did}: {ex.Message}");
            return;
        }
        var stem = $"{id:X8}";
        if (File.Exists(Path.Combine(outDir, "textures", stem + ".png")))
            textures[did] = $"textures/{stem}.png";
        else if (File.Exists(Path.Combine(outDir, "textures", stem + ".jpg")))
            textures[did] = $"textures/{stem}.jpg";
        else
            problems.Add($"texture {did} produced no image file");
    }

    private static DatLayout? ReadLayout(uint id, List<string> problems)
    {
        try
        {
            return (Dats.Language ?? throw new InvalidOperationException("client_local_English.dat is not open"))
                .Get<DatLayout>(id);
        }
        catch (Exception ex)
        {
            problems.Add($"layout 0x{id:X8} unreadable: {ex.Message}");
            return null;
        }
    }

    private static IEnumerable<DatElementDesc> Flatten(DatLayout layout) =>
        layout.Elements.OrderBy(pair => pair.Key).SelectMany(pair => Flatten(pair.Value));

    private static IEnumerable<DatElementDesc> Flatten(DatElementDesc element)
    {
        yield return element;
        foreach (var child in element.Children.OrderBy(pair => pair.Key).Select(pair => pair.Value))
            foreach (var descendant in Flatten(child))
                yield return descendant;
    }

    private static DatElementDesc? FindElement(DatLayout layout, string name)
    {
        var elementNames = EnumNames(0x2200001Bu);
        return Flatten(layout).FirstOrDefault(
            element => elementNames.TryGetValue(element.ElementId, out var n) && n == name);
    }

    /// <summary>
    /// Read a per-state image element (the heritage/profession illustration panels),
    /// returning client state name -&gt; image data id.
    /// </summary>
    private static Dictionary<string, string> StateImages(
        DatLayout layout, string elementName, List<string> problems)
    {
        var result = new Dictionary<string, string>();
        var element = FindElement(layout, elementName);
        if (element is null)
        {
            problems.Add($"layout 0x{layout.Id:X8} has no {elementName} element");
            return result;
        }
        var stateNames = StateNames();
        foreach (var (stateId, state) in element.States.OrderBy(pair => pair.Key))
        {
            if (!stateNames.TryGetValue(stateId, out var stateName))
                continue;
            var image = state.Media.FirstOrDefault(m => m.Type == DatMediaType.Image);
            if (image is null)
                continue;
            result[stateName] = $"0x{image.File:X8}";
        }
        if (result.Count == 0)
            problems.Add($"{elementName} published no per-state images");
        return result;
    }

    /// <summary>
    /// Map each option's client UI state to the radio/button label and tooltip the retail
    /// page shows for it.
    ///
    /// The client names those buttons after the same options ("RadioOlthoiAcid",
    /// "SoldierButton"), so the element name is the primary join and the visible label is
    /// the fallback. Both are matched exactly before any prefix/suffix relationship is
    /// considered, which keeps "Umbraen" from claiming the "penumbraen" state.
    /// </summary>
    private static Dictionary<string, (string Text, string? Tooltip)> RadioLabels(
        DatLayout layout, IEnumerable<string> states)
    {
        var elementNames = EnumNames(0x2200001Bu);
        var buttons = Flatten(layout)
            .Where(element => TextOf(element, PropertyTextEntry) is not null &&
                              TextOf(element, PropertyTooltipEntry) is not null)
            .Select(element => new
            {
                Element = element,
                ElementKey = Normalize(
                    StripButtonAffixes(
                        elementNames.TryGetValue(element.ElementId, out var name) ? name : "")),
                LabelKey = Normalize(TextOf(element, PropertyTextEntry) ?? ""),
            })
            .ToList();

        var result = new Dictionary<string, (string, string?)>();
        var claimed = new HashSet<uint>();
        foreach (var pass in new[] { 0, 1, 2, 3 })
        {
            foreach (var state in states)
            {
                if (result.ContainsKey(state))
                    continue;
                var stateKey = Normalize(state);
                var matches = buttons
                    .Where(button => !claimed.Contains(button.Element.ElementId))
                    .Where(button => pass switch
                    {
                        0 => button.ElementKey == stateKey,
                        1 => button.LabelKey == stateKey,
                        2 => StatesAgree(button.ElementKey, stateKey),
                        _ => StatesAgree(button.LabelKey, stateKey),
                    })
                    .ToList();
                if (matches.Count != 1)
                    continue;
                claimed.Add(matches[0].Element.ElementId);
                result[state] = (
                    TextOf(matches[0].Element, PropertyTextEntry) ?? "",
                    TextOf(matches[0].Element, PropertyTooltipEntry));
            }
        }
        return result;
    }

    /// <summary>Drop the client's UI-element role affixes ("RadioSho" -&gt; "Sho").</summary>
    private static string StripButtonAffixes(string name)
    {
        foreach (var affix in new[] { "Radio", "Button" })
        {
            if (name.StartsWith(affix, StringComparison.Ordinal))
                name = name[affix.Length..];
            if (name.EndsWith(affix, StringComparison.Ordinal))
                name = name[..^affix.Length];
        }
        return name;
    }

    private static string? TextOf(DatStateDesc element, string propertyName)
    {
        var propertyNames = MasterPropertyNames();
        foreach (var (key, property) in element.Properties)
        {
            if (!propertyNames.TryGetValue(key, out var name) || name != propertyName)
                continue;
            if (property.Type != DatPropertyType.StringInfo || property.StringInfo is null)
                continue;
            return ResolveString(property.StringInfo.TableId, property.StringInfo.StringId);
        }
        return null;
    }

    /// <summary>
    /// Join a CharGen option name to a client UI state name. Exact normalized equality
    /// wins; otherwise a documented alias, then a unique prefix/suffix relationship
    /// among the states no exact match claimed.
    /// </summary>
    private static string? ResolveState(
        string catalogName, IEnumerable<string> states,
        IReadOnlyDictionary<string, string> aliases, out string problem, out bool noMatch)
    {
        problem = "";
        noMatch = false;
        var normalized = Normalize(catalogName);
        var candidates = states.ToList();
        var exact = candidates.Where(state => Normalize(state) == normalized).ToList();
        if (exact.Count == 1)
            return exact[0];
        if (aliases.TryGetValue(normalized, out var alias))
        {
            var aliased = candidates.Where(state => Normalize(state) == alias).ToList();
            if (aliased.Count == 1)
                return aliased[0];
            problem = $"alias \"{alias}\" matched {aliased.Count} states";
            return null;
        }
        if (exact.Count > 1)
        {
            problem = $"matched {exact.Count} states ({string.Join(", ", exact)})";
            return null;
        }
        // Only states that no catalog name matches exactly are open to a looser join.
        var loose = candidates
            .Where(state => !aliases.Values.Contains(Normalize(state)))
            .Where(state => StatesAgree(normalized, Normalize(state)))
            .ToList();
        if (loose.Count == 1)
            return loose[0];
        noMatch = loose.Count == 0;
        problem = noMatch
            ? "no client UI state matched"
            : $"matched {loose.Count} states ({string.Join(", ", loose)})";
        return null;
    }

    /// <summary>
    /// Two client-authored names describe the same option when one contains the other
    /// as a prefix or suffix (Viamontian/viamont, Gear/gearknight, Tumerok/auntumerok).
    /// </summary>
    private static bool StatesAgree(string left, string right) =>
        left.Length > 0 && right.Length > 0 &&
        (left == right ||
         left.StartsWith(right, StringComparison.Ordinal) ||
         right.StartsWith(left, StringComparison.Ordinal) ||
         left.EndsWith(right, StringComparison.Ordinal) ||
         right.EndsWith(left, StringComparison.Ordinal));

    private static string Normalize(string value) =>
        new(value.ToLowerInvariant().Where(char.IsLetterOrDigit).ToArray());

    /// <summary>Resolve a client StringInfo (table + hashed id) to its retail text.</summary>
    public static string? ResolveString(uint tableId, uint stringId)
    {
        var language = Dats.Language;
        if (language is null || tableId == 0 || !language.Contains(tableId))
            return null;
        DatStringTable table;
        try { table = Dats.Language!.Get<DatStringTable>(tableId); }
        catch { return null; }
        foreach (var row in table.StringTableData)
            if (row.Id == stringId)
                return row.Strings.Count > 0 ? row.Strings[0] : null;
        return null;
    }

    private static Dictionary<uint, string> LayoutNames()
    {
        var result = new Dictionary<uint, string>();
        try
        {
            var mapper = Dats.Portal.Get<DatDidMapper>(0x2500000Eu);
            foreach (var (enumValue, did) in mapper.ClientEnumToID)
                if (mapper.ClientEnumToName.TryGetValue(enumValue, out var name))
                    result[did] = name;
            foreach (var (enumValue, did) in mapper.ServerEnumToID)
                if (mapper.ServerEnumToName.TryGetValue(enumValue, out var name))
                    result.TryAdd(did, name);
        }
        catch
        {
            // The mapper is a naming convenience only; ids remain authoritative.
        }
        return result;
    }

    private static Dictionary<uint, string>? CachedStateNames;

    /// <summary>Client-authored UI state names (EnumMapper 0x2200001C).</summary>
    private static Dictionary<uint, string> StateNames() =>
        CachedStateNames ??= EnumNames(0x2200001Cu);

    private static Dictionary<uint, string> EnumNames(uint mapperId)
    {
        try
        {
            return new Dictionary<uint, string>(
                Dats.Portal.Get<DatEnumMapper>(mapperId).IdToStringMap);
        }
        catch
        {
            return new Dictionary<uint, string>();
        }
    }

    private static Dictionary<uint, string> MasterPropertyNames()
    {
        var result = new Dictionary<uint, string>();
        try
        {
            foreach (var (id, name) in Dats.Portal.Get<DatMasterProperty>(DatMasterProperty.FileId).PropertyNames)
                result[id] = name;
        }
        catch
        {
            // Property names are a diagnostic convenience only.
        }
        return result;
    }

    private static string Flatten(string text) =>
        text.Replace("\r", "\\r").Replace("\n", "\\n").Replace("\t", " ");
}
