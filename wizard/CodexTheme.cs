using System.IO;
using System.Text.Json;
using System.Windows.Markup;
using System.Windows.Media;

namespace ACSetupWizard;

/// <summary>
/// The Codex colours (assets/brand/README.md) for setup's windows. They are the brand palette
/// itself -- assets/brand/codex_palette.json, embedded at build time, the same file
/// tools/make_brand_assets.py writes for the in-game theme -- so setup keeps no copy of its own.
/// XAML names a colour by its palette name: <c>Background="{c:Codex snowfield}"</c>.
/// </summary>
public static class CodexTheme
{
    public const string PaletteResource = "codex_palette.json";
    private const string PaletteSchema = "mattekar.brand.palette";

    private static readonly Lazy<IReadOnlyDictionary<string, SolidColorBrush>> Brushes = new(LoadBrushes);

    /// <summary>The palette colour <paramref name="name"/> (a codex_palette.json name such as
    /// "hoof" or "fur_shade") as a frozen brush. A name the palette lacks fails loudly, so a
    /// renamed brand colour cannot leave setup silently uncoloured.</summary>
    public static SolidColorBrush Brush(string name) =>
        Brushes.Value.TryGetValue(name, out SolidColorBrush? brush)
            ? brush
            : throw new InvalidDataException($"the brand palette ({PaletteResource}) has no colour '{name}'");

    /// <summary>Every colour and tint in a codex_palette.json document, by name.</summary>
    public static IReadOnlyDictionary<string, Color> ReadPalette(Stream json)
    {
        using JsonDocument document = JsonDocument.Parse(json);
        JsonElement root = document.RootElement;
        if (!root.TryGetProperty("schema", out JsonElement schema) || schema.GetString() != PaletteSchema)
        {
            throw new InvalidDataException($"{PaletteResource} is not a {PaletteSchema} document");
        }
        Dictionary<string, Color> colours = new(StringComparer.Ordinal);
        foreach (string group in new[] { "colors", "tints" })
        {
            if (!root.TryGetProperty(group, out JsonElement entries))
            {
                continue;
            }
            foreach (JsonElement entry in entries.EnumerateArray())
            {
                string name = entry.GetProperty("name").GetString() ?? "";
                string hex = entry.GetProperty("hex").GetString() ?? "";
                colours[name] = (Color)ColorConverter.ConvertFromString(hex);
            }
        }
        return colours;
    }

    private static IReadOnlyDictionary<string, SolidColorBrush> LoadBrushes()
    {
        using Stream stream = typeof(CodexTheme).Assembly.GetManifestResourceStream(PaletteResource)
            ?? throw new InvalidDataException($"setup was built without the brand palette ({PaletteResource})");
        Dictionary<string, SolidColorBrush> brushes = new(StringComparer.Ordinal);
        foreach ((string name, Color colour) in ReadPalette(stream))
        {
            SolidColorBrush brush = new(colour);
            brush.Freeze();
            brushes[name] = brush;
        }
        return brushes;
    }
}

/// <summary><c>{c:Codex hoof}</c>: a brand palette colour, by name, as a brush.</summary>
[MarkupExtensionReturnType(typeof(SolidColorBrush))]
public sealed class CodexExtension : MarkupExtension
{
    public CodexExtension()
    {
    }

    public CodexExtension(string name)
    {
        Name = name;
    }

    [ConstructorArgument("name")]
    public string Name { get; set; } = "";

    public override object ProvideValue(IServiceProvider serviceProvider) => CodexTheme.Brush(Name);
}
