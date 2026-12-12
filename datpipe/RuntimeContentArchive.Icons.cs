using System.Buffers.Binary;
using System.Drawing;
using System.Drawing.Imaging;
using System.Numerics;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

using DatPipe.Dat;

namespace DatPipe;

internal static partial class RuntimeContentArchive
{
    // Retail spell art (ClientMagicSystem_CompositeSpellIcon, RVA 0x1682F0) is keyed by two
    // DidMappers: 0x2500000A maps the scarab power level to the level bubble, and 0x2500000B holds
    // the white fills (key 1 for Reversed spells, key 2 otherwise) and the corner marks (key 3
    // self-targeted, key 4 fellowship).
    private const uint SpellLevelBubbleMapperId = 0x2500000A;
    private const uint SpellChromeMapperId = 0x2500000B;
    private const uint ReversedSpellFillKey = 1;
    private const uint NonReversedSpellFillKey = 2;
    private const uint SelfSpellMarkKey = 3;
    private const uint FellowshipSpellMarkKey = 4;
    private const uint ReversedSpellBitfield = 0x10;

    // The spell icon corpus (issue #2334). Every spell icon DID is written at variant 0 with the
    // NonReversed white fill baked in; the icons some Reversed spell uses also get a variant 1 with
    // the Reversed fill. The spell chrome -- the level bubbles and the two corner marks -- is added
    // unmodified at variant 0 under its own DID, so UE can compose retail's full spell art from this
    // one corpus. The fill is baked here because the BC1/BC3 encoding does not keep exact white.
    internal static int ExportSpellIconCorpus(string outDir)
    {
        var spells = Dats.Portal.Get<DatSpellTable>(DatSpellTable.FileId).Spells;
        var iconIds = new SortedSet<uint>();
        var reversedIconIds = new HashSet<uint>();
        foreach (var (_, spell) in spells)
        {
            if ((spell.Icon >> 24) == 0x06)
            {
                iconIds.Add(spell.Icon);
                if ((spell.Bitfield & ReversedSpellBitfield) != 0)
                {
                    reversedIconIds.Add(spell.Icon);
                }
            }
        }
        if (iconIds.Count == 0)
        {
            throw new InvalidDataException(
                "spell icon corpus found no 0x06 icon DIDs in the spell table");
        }

        var chromeIds = new SortedSet<uint>(
            Dats.Portal.Get<DatDidMapper>(SpellLevelBubbleMapperId).ClientEnumToID.Values
                .Where(did => did != 0));
        chromeIds.Add(ReadSpellChromeDid(SelfSpellMarkKey));
        chromeIds.Add(ReadSpellChromeDid(FellowshipSpellMarkKey));
        var collisions = chromeIds.Where(iconIds.Contains).ToArray();
        if (collisions.Length != 0)
        {
            throw new InvalidDataException(
                "spell chrome DIDs collide with spell icon DIDs: " +
                string.Join(", ", collisions.Select(did => $"0x{did:X8}")));
        }

        using var nonReversedFill = ReadTextureBitmap(ReadSpellChromeDid(NonReversedSpellFillKey)).Bitmap;
        using var reversedFill = ReadTextureBitmap(ReadSpellChromeDid(ReversedSpellFillKey)).Bitmap;
        var records = new List<RuntimeContentRecord>();
        var failures = new List<string>();
        var reversedCount = 0;
        foreach (var iconId in iconIds)
        {
            try
            {
                var decoded = ReadTextureBitmap(iconId);
                using var bitmap = decoded.Bitmap;
                records.Add(EncodeSpellIconVariant(iconId, 0, bitmap, nonReversedFill, decoded.Srgb));
                if (reversedIconIds.Contains(iconId))
                {
                    records.Add(EncodeSpellIconVariant(iconId, 1, bitmap, reversedFill, decoded.Srgb));
                    ++reversedCount;
                }
            }
            catch (Exception exception) when (exception is not OutOfMemoryException)
            {
                failures.Add($"0x{iconId:X8}: {exception.Message}");
            }
        }
        foreach (var chromeId in chromeIds)
        {
            try
            {
                var decoded = ReadTextureBitmap(chromeId);
                using var bitmap = decoded.Bitmap;
                var encoded = RuntimeTextureCodec.Encode(bitmap, decoded.Srgb);
                records.Add(new RuntimeContentRecord(
                    RuntimeContentKind.Texture2D, chromeId, 0, encoded.Payload));
            }
            catch (Exception exception) when (exception is not OutOfMemoryException)
            {
                failures.Add($"chrome 0x{chromeId:X8}: {exception.Message}");
            }
        }
        if (failures.Count != 0)
        {
            throw new InvalidDataException(
                $"spell icon corpus rejected {failures.Count:N0} of " +
                $"{iconIds.Count + chromeIds.Count:N0} textures: " + string.Join(", ", failures));
        }

        WriteTextureCorpus(
            records, outDir,
            "AC-SPELL-ICON-CORPUS-V1\0"u8,
            "runtime-spell-icons.accontent",
            $"export-runtime-spell-icons (icons={iconIds.Count} reversed={reversedCount} " +
            $"chrome={chromeIds.Count})");
        return 0;
    }

    private static uint ReadSpellChromeDid(uint key)
    {
        var mapper = Dats.Portal.Get<DatDidMapper>(SpellChromeMapperId).ClientEnumToID;
        if (!mapper.TryGetValue(key, out var did) || did == 0)
        {
            throw new InvalidDataException(
                $"spell chrome DidMapper 0x{SpellChromeMapperId:X8} has no texture for key {key}");
        }
        return did;
    }

    private static RuntimeContentRecord EncodeSpellIconVariant(
        uint iconId, uint variant, Bitmap icon, Bitmap fill, bool srgb)
    {
        var filled = ApplySpellWhiteFill(icon, fill);
        try
        {
            var encoded = RuntimeTextureCodec.Encode(filled, srgb);
            return new RuntimeContentRecord(RuntimeContentKind.Texture2D, iconId, variant, encoded.Payload);
        }
        finally
        {
            if (!ReferenceEquals(filled, icon)) { filled.Dispose(); }
        }
    }

    // Retail's spell white fill (ClientMagicSystem_CompositeSpellIcon -> SurfaceWindow::ReplaceColor):
    // every exact opaque-white pixel (A == 255, RGB 255,255,255) takes the fill texture's pixel at the
    // same (x, y). A fill smaller than the icon changes nothing (retail's size guard). Like
    // ApplyItemIconWhiteKey this returns the SAME bitmap when nothing changes, so the caller owns (and
    // must dispose) the result only when it differs by identity from the source. The source is never
    // modified.
    internal static Bitmap ApplySpellWhiteFill(Bitmap icon, Bitmap fill)
    {
        if (fill.Width < icon.Width || fill.Height < icon.Height)
        {
            return icon;
        }
        Bitmap? filled = null;
        for (var y = 0; y < icon.Height; ++y)
        {
            for (var x = 0; x < icon.Width; ++x)
            {
                var pixel = icon.GetPixel(x, y);
                if (pixel.A != 255 || pixel.R != 255 || pixel.G != 255 || pixel.B != 255)
                {
                    continue;
                }
                filled ??= icon.Clone(
                    new Rectangle(0, 0, icon.Width, icon.Height), PixelFormat.Format32bppArgb);
                filled.SetPixel(x, y, fill.GetPixel(x, y));
            }
        }
        return filled ?? icon;
    }

    // DAT-independent check of ApplySpellWhiteFill on a synthetic 32x32 icon (CI runs it in
    // runtime-content-archive-self-test).
    private static void SpellWhiteFillSelfTest()
    {
        using var icon = new Bitmap(32, 32, PixelFormat.Format32bppArgb);
        using var fill = new Bitmap(32, 32, PixelFormat.Format32bppArgb);
        for (var y = 0; y < 32; ++y)
        {
            for (var x = 0; x < 32; ++x)
            {
                icon.SetPixel(x, y, Color.FromArgb(255, 10, 20, 30));
                fill.SetPixel(x, y, Color.FromArgb(255, x * 8, y * 8, 77));
            }
        }
        icon.SetPixel(0, 0, Color.FromArgb(255, 255, 255, 255));
        icon.SetPixel(17, 9, Color.FromArgb(255, 255, 255, 255));
        icon.SetPixel(1, 0, Color.FromArgb(255, 254, 255, 255));
        icon.SetPixel(2, 0, Color.FromArgb(128, 255, 255, 255));
        icon.SetPixel(3, 0, Color.FromArgb(0, 255, 255, 255));
        var filled = ApplySpellWhiteFill(icon, fill);
        try
        {
            if (ReferenceEquals(filled, icon))
            {
                throw new InvalidOperationException("spell white fill did not replace opaque white");
            }
            bool Same(Color left, Color right) => left.ToArgb() == right.ToArgb();
            if (!Same(filled.GetPixel(0, 0), fill.GetPixel(0, 0)) ||
                !Same(filled.GetPixel(17, 9), fill.GetPixel(17, 9)))
            {
                throw new InvalidOperationException(
                    "spell white fill did not take the fill pixel at the same position");
            }
            for (var x = 1; x <= 4; ++x)
            {
                if (!Same(filled.GetPixel(x, 0), icon.GetPixel(x, 0)))
                {
                    throw new InvalidOperationException(
                        $"spell white fill changed a pixel that is not exact opaque white (x={x})");
                }
            }
            if (!Same(icon.GetPixel(0, 0), Color.FromArgb(255, 255, 255, 255)))
            {
                throw new InvalidOperationException("spell white fill modified its source bitmap");
            }
        }
        finally
        {
            if (!ReferenceEquals(filled, icon)) { filled.Dispose(); }
        }
        using var smallFill = new Bitmap(16, 16, PixelFormat.Format32bppArgb);
        if (!ReferenceEquals(ApplySpellWhiteFill(icon, smallFill), icon))
        {
            throw new InvalidOperationException("spell white fill ignored the fill size guard");
        }
    }

    // Retail 32x32 item art uses exact white as the default-transparent contour. Mirror
    // ItemIcons.ApplyDefaultWhiteKey in memory: an exact-white pixel (A != 0, R == G == B == 255)
    // becomes transparent. The keyed pixels are baked into the ACTX record because the editorless
    // player has no cook step to apply the transform. Returns the SAME bitmap unchanged when no
    // transform applies -- non-32x32 art, or 32x32 art with no exact-white pixel -- so the caller
    // only owns (and must dispose) a returned bitmap when it differs by identity from the source.
    private static Bitmap ApplyItemIconWhiteKey(Bitmap source)
    {
        if (source.Width != 32 || source.Height != 32)
        {
            return source;
        }
        var needsKey = false;
        for (var y = 0; y < source.Height && !needsKey; ++y)
        {
            for (var x = 0; x < source.Width && !needsKey; ++x)
            {
                var pixel = source.GetPixel(x, y);
                needsKey = pixel.A != 0 && pixel.R == 255 && pixel.G == 255 && pixel.B == 255;
            }
        }
        if (!needsKey)
        {
            return source;
        }
        var keyed = source.Clone(
            new Rectangle(0, 0, source.Width, source.Height), PixelFormat.Format32bppArgb);
        for (var y = 0; y < keyed.Height; ++y)
        {
            for (var x = 0; x < keyed.Width; ++x)
            {
                var pixel = keyed.GetPixel(x, y);
                if (pixel.A != 0 && pixel.R == 255 && pixel.G == 255 && pixel.B == 255)
                {
                    keyed.SetPixel(x, y, Color.FromArgb(0, 255, 255, 255));
                }
            }
        }
        return keyed;
    }

    // Interface Art (ADR 0033 P3, second brush slice): the full retail 0x06 icon namespace (portal +
    // highres) as standalone ACTX Texture2D records (variant 0), the same set and default-white key
    // ItemIcons.Export bakes for the cooked path -- but written as the runtime archive the by-key UI
    // texture route consumes. Client-authored chrome (type backgrounds 0x25000008, effect icons
    // 0x25000009, the player icon) keeps its authored alpha and is excluded from the key.
    internal static int ExportItemIconCorpus(string outDir)
    {
        var chrome = new HashSet<uint>();
        foreach (var did in Dats.Portal.Get<DatDidMapper>(0x25000008).ClientEnumToID.Values)
        {
            if (did != 0) chrome.Add(did);
        }
        foreach (var did in Dats.Portal.Get<DatDidMapper>(0x25000009).ClientEnumToID.Values)
        {
            if (did != 0) chrome.Add(did);
        }
        chrome.Add(0x0600127E);

        var iconIds = new SortedSet<uint>(
            Dats.Portal.Ids.Where(id => (id >> 24) == 0x06));
        if (Dats.HighRes is not null)
        {
            foreach (var id in Dats.HighRes.Ids.Where(id => (id >> 24) == 0x06))
            {
                iconIds.Add(id);
            }
        }
        if (iconIds.Count == 0)
        {
            throw new InvalidDataException("item icon corpus found no 0x06 icon DIDs");
        }

        var records = new List<RuntimeContentRecord>();
        var failures = new List<string>();
        var keyedCount = 0;
        var progressLock = new object();
        var processed = 0;
        var total = iconIds.Count;
        Console.WriteLine($"[ACPACK] item_icons 0/{total}");
        // Issue #1669: icons decode and encode on the ParallelExport workers; the results merge in
        // DID order, so the failure list and the archive match a serial run.
        var bakes = ParallelExport.Map<uint, (RuntimeContentRecord? Record, bool Keyed, string? Failure)>(
            iconIds.ToArray(), iconId =>
        {
            try
            {
                var decoded = ReadTextureBitmap(iconId);
                using var bitmap = decoded.Bitmap;
                // Match the cooked path exactly (ItemIcons.Export): the default-white key is applied
                // only to non-chrome art the cooked exporter writes as PNG -- i.e. every source EXCEPT
                // raw JPEG, which Exporter writes as .jpg and never keys. ApplyItemIconWhiteKey further
                // restricts to 32x32 and only clones when a pixel actually needs keying.
                var keyable = !chrome.Contains(iconId) &&
                    decoded.SourceFormat != PixelFormatId.PFID_CUSTOM_RAW_JPEG;
                Bitmap encodeSource = keyable ? ApplyItemIconWhiteKey(bitmap) : bitmap;
                var wasKeyed = !ReferenceEquals(encodeSource, bitmap);
                try
                {
                    var encoded = RuntimeTextureCodec.Encode(encodeSource, decoded.Srgb);
                    return (new RuntimeContentRecord(
                        RuntimeContentKind.Texture2D, iconId, 0, encoded.Payload), wasKeyed, null);
                }
                finally
                {
                    if (wasKeyed) { encodeSource.Dispose(); }
                }
            }
            catch (Exception exception) when (exception is not OutOfMemoryException)
            {
                return (null, false, $"0x{iconId:X8}: {exception.Message}");
            }
            finally
            {
                lock (progressLock)
                {
                    ++processed;
                    if (processed % 1000 == 0 && processed < total)
                    {
                        Console.WriteLine($"[ACPACK] item_icons {processed}/{total}");
                    }
                }
            }
        });
        foreach (var (record, keyed, failure) in bakes)
        {
            if (record is null)
            {
                failures.Add(failure!);
                continue;
            }
            records.Add(record);
            if (keyed) { ++keyedCount; }
        }
        if (failures.Count != 0)
        {
            throw new InvalidDataException(
                $"item icon corpus rejected {failures.Count:N0} of {iconIds.Count:N0} icons: " +
                string.Join(", ", failures));
        }

        WriteTextureCorpus(
            records, outDir,
            "AC-ITEM-ICON-CORPUS-V1\0"u8,
            "runtime-item-icons.accontent",
            $"export-runtime-item-icons (chrome={chrome.Count} keyed={keyedCount})");
        Console.WriteLine($"[ACPACK] item_icons {total}/{total}");
        return 0;
    }

    // Interface Art (ADR 0033 P3, third brush slice): the bounded pre-world texture DID set
    // (PreWorldArt.CollectTextureDids -- heritage/profession illustrations + icons, gender icons, the
    // Dereth map + markers), each written as one standalone ACTX Texture2D record (variant 0). Unlike
    // item icons this is a small closed selection, not a namespace scan, and there is no white-key
    // (pre-world art is full-color illustration, not keyed 0x06 chrome).
    internal static int ExportPreWorldArtCorpus(string outDir)
    {
        var textureIds = PreWorldArt.CollectTextureDids();
        if (textureIds.Count == 0)
        {
            throw new InvalidDataException("pre-world art corpus found no texture DIDs");
        }

        var records = new List<RuntimeContentRecord>();
        var failures = new List<string>();
        foreach (var textureId in textureIds)
        {
            try
            {
                var decoded = ReadTextureBitmap(textureId);
                using var bitmap = decoded.Bitmap;
                var encoded = RuntimeTextureCodec.Encode(bitmap, decoded.Srgb);
                records.Add(new RuntimeContentRecord(
                    RuntimeContentKind.Texture2D, textureId, 0, encoded.Payload));
            }
            catch (Exception exception) when (exception is not OutOfMemoryException)
            {
                failures.Add($"0x{textureId:X8}: {exception.Message}");
            }
        }
        if (failures.Count != 0)
        {
            throw new InvalidDataException(
                $"pre-world art corpus rejected {failures.Count:N0} of {textureIds.Count:N0} textures: " +
                string.Join(", ", failures));
        }

        WriteTextureCorpus(
            records, outDir,
            "AC-PREWORLD-ART-CORPUS-V1\0"u8,
            "runtime-preworld-art.accontent",
            "export-runtime-preworld-art");
        return 0;
    }

    // Interface Art (ADR 0033 P3, cursors slice -- the last per-player cook-blocker). Unlike the
    // three brush families this is NOT a by-DID UI texture route: the cooked path imports 272
    // pre-scaled cursor variants (17 mappings x 4 platform DPI x 4 accessibility scale) as
    // UTexture2D assets whose mip0 CPU pixels the runtime reads to build a hardware cursor via
    // ICursor::CreateCursorFromRGBABuffer (ADR 0023). So the runtime archive carries those exact 272
    // pre-scaled pixel buffers -- one uncompressed BGRA8 ACTX record per variant, keyed by a stable
    // per-variant ordinal (0..N-1) rather than a retail DID (generated fallback artwork has no DID,
    // and one DID appears at multiple scales). The companion runtime-cursors.json manifest carries the
    // same semantic per-variant fields as the editor-produced cursor_assets.json (source_did, role,
    // mode, classification, platform_dpi, accessibility_scale_percent, width, height, hotspot) under a
    // distinct schema, but replaces the artifact reference: the cooked "texture" object path becomes an
    // archive "record" ordinal, and the source-PNG "sha256" becomes the encoded "actx_sha256". So the
    // subsystem's catalog loader can read pixels from the archive instead of LoadObject<UTexture2D>.
    // This is the editorless replacement for import_assets.import_cursors: the same deterministic
    // Cursors export produces the source variants; here they are encoded into the runtime corpus +
    // manifest with no editor.
}
