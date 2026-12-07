using System.Text.Json;

using DatPipe.Dat;

namespace DatPipe;

// Read-only CLI diagnostics for the pre-world art source (partial of
// <see cref="PreWorldArt"/>): survey/dump/find probes over the client's
// character-generation layouts, string tables, and CharGen catalog. Split out of
// PreWorldArt.cs; writes nothing, shares all state via the partial class.
internal static partial class PreWorldArt
{
    /// <summary>
    /// Survey pass: report what the language dat carries and which string tables
    /// hold character-generation prose. Read-only; writes nothing.
    /// </summary>
    public static int Probe()
    {
        var language = Dats.Language;
        if (language is null)
        {
            Console.Error.WriteLine(
                "client_local_English.dat is not open; pass --dat <install dir> (the repo dat/ copy omits it)");
            return 1;
        }

        Console.WriteLine(
            $"client_local_English.dat -- {language.Count:N0} records (iteration {language.Iteration})");
        var byType = new SortedDictionary<byte, int>();
        foreach (var id in language.Ids)
        {
            var hi = (byte)(id >> 24);
            byType.TryGetValue(hi, out var count);
            byType[hi] = count + 1;
        }
        foreach (var (hi, count) in byType)
            Console.WriteLine($"  0x{hi:X2}______  {count,6:N0}");

        Console.WriteLine();
        Console.WriteLine("string tables (0x23):");
        foreach (var id in language.Ids.Where(k => (k >> 24) == 0x23).OrderBy(k => k))
        {
            DatStringTable table;
            try
            {
                table = Dats.Language!.Get<DatStringTable>(id);
            }
            catch (Exception ex)
            {
                Console.WriteLine($"  0x{id:X8}  <unreadable: {ex.GetType().Name}>");
                continue;
            }
            var rows = table.StringTableData.Count;
            var strings = table.StringTableData.Sum(d => d.VarNames.Count + d.Strings.Count);
            var sample = table.StringTableData
                .SelectMany(d => d.Strings)
                .FirstOrDefault(s => !string.IsNullOrWhiteSpace(s)) ?? "";
            if (sample.Length > 90)
                sample = sample[..90] + "...";
            Console.WriteLine(
                $"  0x{id:X8}  rows={rows,5:N0}  strings={strings,6:N0}  version={table.Version}  first={Flatten(sample)}");
        }
        return 0;
    }

    /// <summary>
    /// Dump one string table's rows so the exporter can be keyed against real content.
    /// </summary>
    public static int DumpStringTable(uint id, int limit)
    {
        var language = Dats.Language;
        if (language is null)
        {
            Console.Error.WriteLine("client_local_English.dat is not open; pass --dat <install dir>");
            return 1;
        }
        if (!language.Contains(id))
        {
            Console.Error.WriteLine($"0x{id:X8} is not in the language dat");
            return 1;
        }
        var table = Dats.Language!.Get<DatStringTable>(id);
        Console.WriteLine($"string table 0x{id:X8}: version={table.Version} rows={table.StringTableData.Count:N0}");
        var shown = 0;
        for (var row = 0; row < table.StringTableData.Count; ++row)
        {
            if (limit > 0 && shown >= limit)
            {
                Console.WriteLine($"  ... {table.StringTableData.Count - row:N0} more rows");
                break;
            }
            var data = table.StringTableData[row];
            Console.WriteLine($"  [{row}] id=0x{data.Id:X8} vars={data.VarNames.Count} strings={data.Strings.Count}");
            foreach (var name in data.VarNames)
                Console.WriteLine($"      var: {Flatten(name)}");
            for (var i = 0; i < data.Strings.Count; ++i)
            {
                var text = data.Strings[i];
                Console.WriteLine($"      [{i}] {Flatten(text.Length > 300 ? text[..300] + "..." : text)}");
            }
            ++shown;
        }
        return 0;
    }

    /// <summary>
    /// Find every string in the language dat containing <paramref name="needle"/>,
    /// reporting the exact table/row/index so lore can be addressed deterministically.
    /// </summary>
    public static int FindString(string needle)
    {
        var language = Dats.Language;
        if (language is null)
        {
            Console.Error.WriteLine("client_local_English.dat is not open; pass --dat <install dir>");
            return 1;
        }
        var hits = 0;
        foreach (var id in language.Ids.Where(k => (k >> 24) == 0x23).OrderBy(k => k))
        {
            DatStringTable table;
            try { table = Dats.Language!.Get<DatStringTable>(id); }
            catch { continue; }
            for (var row = 0; row < table.StringTableData.Count; ++row)
            {
                var data = table.StringTableData[row];
                for (var i = 0; i < data.Strings.Count; ++i)
                {
                    if (data.Strings[i].Contains(needle, StringComparison.OrdinalIgnoreCase))
                    {
                        var text = data.Strings[i];
                        Console.WriteLine(
                            $"0x{id:X8} row={row} rowId=0x{data.Id:X8} index={i} len={text.Length}: {Flatten(text.Length > 200 ? text[..200] + "..." : text)}");
                        ++hits;
                    }
                }
            }
        }
        Console.WriteLine($"{hits:N0} match(es) for \"{needle}\"");
        return 0;
    }

    /// <summary>
    /// List the language dat's UI layouts (0x21) with their client-authored enum
    /// names from DidMapper 0x2500000E.
    /// </summary>
    public static int ListLayouts()
    {
        var language = Dats.Language;
        if (language is null)
        {
            Console.Error.WriteLine("client_local_English.dat is not open; pass --dat <install dir>");
            return 1;
        }
        var names = LayoutNames();
        foreach (var id in language.Ids.Where(k => (k >> 24) == 0x21).OrderBy(k => k))
        {
            var name = names.TryGetValue(id, out var n) ? n : "<unnamed>";
            int width = 0, height = 0, elements = 0;
            try
            {
                var layout = Dats.Language!.Read<DatLayout>(id);
                width = layout.DisplayWidth;
                height = layout.DisplayHeight;
                elements = layout.Elements.Count;
            }
            catch (Exception ex)
            {
                name += $"  <unreadable: {ex.GetType().Name}>";
            }
            Console.WriteLine($"0x{id:X8}  {width,5}x{height,-5} elements={elements,3}  {name}");
        }
        return 0;
    }

    /// <summary>
    /// Dump one UI layout's element tree with its image DIDs and resolved strings,
    /// which is where the retail character-creation art and prose are bound.
    /// </summary>
    public static int DumpLayout(uint id)
    {
        var language = Dats.Language;
        if (language is null)
        {
            Console.Error.WriteLine("client_local_English.dat is not open; pass --dat <install dir>");
            return 1;
        }
        if (!language.Contains(id))
        {
            Console.Error.WriteLine($"0x{id:X8} is not in the language dat");
            return 1;
        }
        var layout = Dats.Language!.Read<DatLayout>(id);
        var names = LayoutNames();
        var elementNames = EnumNames(0x2200001Bu);
        var propertyNames = MasterPropertyNames();
        Console.WriteLine(
            $"layout 0x{id:X8} ({(names.TryGetValue(id, out var ln) ? ln : "<unnamed>")}) {layout.DisplayWidth}x{layout.DisplayHeight}");
        foreach (var (key, element) in layout.Elements.OrderBy(pair => pair.Key))
            DumpElement(key, element, elementNames, propertyNames, "  ");
        return 0;
    }

    private static void DumpElement(
        uint key, DatElementDesc element,
        IReadOnlyDictionary<uint, string> elementNames,
        IReadOnlyDictionary<uint, string> propertyNames,
        string indent)
    {
        var name = elementNames.TryGetValue(element.ElementId, out var n) ? n : $"id=0x{element.ElementId:X8}";
        Console.WriteLine(
            $"{indent}[{key}] {name} type={element.Type} at ({element.X},{element.Y}) {element.Width}x{element.Height} " +
            $"z={(int)element.ZLevel} read={element.ReadOrder} incorporation=0x{element.IncorporationFlags:X} " +
            $"baseLayout=0x{element.BaseLayout:X8} baseElement=0x{element.BaseElement:X8} default=0x{element.DefaultState:X}");
        DumpState(element, elementNames, propertyNames, indent + "  ");
        foreach (var (stateKey, state) in element.States.OrderBy(pair => pair.Key))
        {
            var stateNames = StateNames();
            var stateName = stateNames.TryGetValue(stateKey, out var s) ? s : "";
            Console.WriteLine(
                $"{indent}  state 0x{stateKey:X8}{(stateName.Length > 0 ? $" ({stateName})" : "")}:");
            DumpState(state, elementNames, propertyNames, indent + "    ");
        }
        foreach (var (childKey, child) in element.Children.OrderBy(pair => pair.Key))
            DumpElement(childKey, child, elementNames, propertyNames, indent + "  ");
    }

    private static void DumpState(
        DatStateDesc state,
        IReadOnlyDictionary<uint, string> elementNames,
        IReadOnlyDictionary<uint, string> propertyNames,
        string indent)
    {
        foreach (var media in state.Media)
        {
            if (media.Type == DatMediaType.Image)
                Console.WriteLine($"{indent}image 0x{media.File:X8} drawMode={media.DrawMode}");
            else if (media.File != 0)
                Console.WriteLine($"{indent}{media.Type} 0x{media.File:X8}");
        }
        foreach (var (propKey, property) in state.Properties.OrderBy(pair => pair.Key))
        {
            var propName = propertyNames.TryGetValue(propKey, out var p) ? p : $"0x{propKey:X8}";
            switch (property.Type)
            {
                case DatPropertyType.StringInfo when property.StringInfo is not null:
                {
                    var text = ResolveString(property.StringInfo.TableId, property.StringInfo.StringId);
                    Console.WriteLine(
                        $"{indent}{propName} = string 0x{property.StringInfo.TableId:X8}/0x{property.StringInfo.StringId:X8}" +
                        (text is null ? " <unresolved>" : $": {Flatten(text.Length > 160 ? text[..160] + "..." : text)}"));
                    break;
                }
                case DatPropertyType.DataFile when property.Value != 0:
                    Console.WriteLine($"{indent}{propName} = data 0x{property.Value:X8}");
                    break;
                case DatPropertyType.Bool:
                    Console.WriteLine($"{indent}{propName} = bool {property.Value}");
                    break;
                case DatPropertyType.Integer:
                    Console.WriteLine($"{indent}{propName} = {(int)property.Value}");
                    break;
                case DatPropertyType.Enum:
                    Console.WriteLine($"{indent}{propName} = enum {property.Value}");
                    break;
                case DatPropertyType.Color:
                    Console.WriteLine($"{indent}{propName} = color 0x{property.Value:X8}");
                    break;
            }
        }
    }

    /// <summary>
    /// Report the client-loaded character-generation catalog identity: start areas,
    /// heritage groups with their icon/illustration data ids, and profession templates.
    /// </summary>
    public static int DumpCharGen()
    {
        var charGen = Dats.Portal.Get<DatCharGen>(DatCharGen.FileId);
        Console.WriteLine($"start areas ({charGen.StarterAreas.Count}):");
        for (var i = 0; i < charGen.StarterAreas.Count; ++i)
            Console.WriteLine(
                $"  [{i}] {charGen.StarterAreas[i].Name}  locations={charGen.StarterAreas[i].Locations.Count}");
        Console.WriteLine($"heritage groups ({charGen.HeritageGroups.Count}):");
        foreach (var (key, heritage) in charGen.HeritageGroups.OrderBy(pair => pair.Key))
        {
            Console.WriteLine(
                $"  [{key}] {heritage.Name}  icon=0x{heritage.IconImage:X8} setup=0x{heritage.SetupId:X8} " +
                $"env=0x{heritage.EnvironmentSetupId:X8} attrCredits={heritage.AttributeCredits} " +
                $"skillCredits={heritage.SkillCredits} primaryAreas=[{string.Join(",", heritage.PrimaryStartAreas)}] " +
                $"secondaryAreas=[{string.Join(",", heritage.SecondaryStartAreas)}]");
            foreach (var template in heritage.Templates)
                Console.WriteLine($"      template {template.Name}  icon=0x{template.IconImage:X8}");
            foreach (var (genderKey, gender) in heritage.Genders)
                Console.WriteLine($"      gender [{genderKey}] {gender.Name}  icon=0x{gender.IconImage:X8}");
        }
        return 0;
    }
}
