using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
using System.Security.Cryptography;

using DatPipe.Dat;

namespace DatPipe;

internal static partial class RuntimeContentArchive
{
    // One Local corpus, with disjoint variants for textures used by multiple owners:
    // particle and sky-star Gfx DID = 0, spell icon DID = 1, item icon DID = 2. Never cooked
    // into Base.
    internal static int ExportRestoredTextures(string outDir)
    {
        const string iconRecipe = "restored-icon-epx-scale2x-v1";
        const string particleRecipe = "restored-effects-linear-lanczos-v1";
        var records = new List<RuntimeContentRecord>();
        var particles = new SortedDictionary<string, object>();
        foreach (var (gfx, texture) in new (uint, uint)[]
            { (0x01000FC4, 0x06003AB4), (0x010010F2, 0x06004438), (0x01001101, 0x06004D92) })
        {
            // Validate the bounded recipe's identity against the player's DAT chain.
            var mesh = Dats.Portal.Get<DatGfxObj>(gfx);
            if (mesh.Surfaces.Count != 1) { throw new InvalidDataException($"Restored particle {gfx:X8} is not single-surface"); }
            var surface = Dats.Portal.Get<SurfaceMaterial>(mesh.Surfaces[0]);
            var map = Dats.Portal.Get<ImgTex>(surface.OrigTextureId);
            if (!surface.Type.HasFlag(SurfaceFlags.Additive) || !map.Textures.Contains(texture))
            {
                throw new InvalidDataException($"Restored particle {gfx:X8} changed texture/additive identity");
            }
            using var source = ReadTextureBitmap(texture).Bitmap;
            var pixels = ReadRestoredPixels(source);
            var restored = RestoredTextureRecipes.RestoreParticle(pixels, source.Width, source.Height);
            var payload = EncodeRestoredPixels(restored, 256, 256);
            records.Add(new(RuntimeContentKind.Texture2D, gfx, 0, payload));
            var row = RestoredRow(gfx, "Particles", pixels, payload, particleRecipe, 1);
            row["texture_did"] = $"0x{texture:X8}";
            row["additive"] = true;
            particles.Add($"0x{gfx:X8}", row);
        }
        var sky = RestoreSkyStars(records);

        var chrome = new HashSet<uint> { 0x0600127E };
        foreach (var mapper in new uint[] { 0x25000008, 0x25000009 })
        {
            chrome.UnionWith(Dats.Portal.Get<DatDidMapper>(mapper).ClientEnumToID.Values);
        }
        var spells = Dats.Portal.Get<DatSpellTable>(DatSpellTable.FileId).Spells.Values.Select(spell => spell.Icon).ToHashSet();
        var ids = new SortedSet<uint>(Dats.Portal.Ids.Where(id => id >> 24 == 0x06));
        if (Dats.HighRes is not null)
        {
            ids.UnionWith(Dats.HighRes.Ids.Where(id => id >> 24 == 0x06));
        }
        // Restored spell icons restore the NonReversed-filled Classic icon (issue #2334); a Reversed
        // spell keeps the Classic 32 px Reversed variant from the spell icon corpus.
        using var spellFill = ReadTextureBitmap(ReadSpellChromeDid(NonReversedSpellFillKey)).Bitmap;
        var spellRows = new SortedDictionary<string, object>();
        var itemRows = new SortedDictionary<string, object>();
        // One order-preserving map over the whole id set: the results hold only the encoded
        // payloads, never a whole-corpus array of decoded bitmaps, and a single map keeps every
        // worker busy instead of draining at a barrier every few dozen items (issue #1923).
        var candidates = ids.Where(id => !chrome.Contains(id)).ToArray();
        var baked = ParallelExport.Map<uint, List<(RuntimeContentRecord Record, Dictionary<string, object> Row)>>(
            candidates, id =>
        {
            var result = new List<(RuntimeContentRecord, Dictionary<string, object>)>();
            // Only textures smaller than the target are restored: skip the rest on their DAT
            // header before paying for a decode. The decoded size is still checked below.
            if (!IsRestoredIconCandidate(id)) { return result; }
            var decoded = ReadTextureBitmap(id);
            using var source = decoded.Bitmap;
            if (Math.Max(source.Width, source.Height) >= RestoredTextureRecipes.Target) { return result; }
            foreach (var variant in spells.Contains(id) ? new uint[] { 1, 2 } : new uint[] { 2 })
            {
                Bitmap keyed;
                if (variant == 1)
                {
                    // The workers share one fill bitmap, and GDI+ bitmaps are not thread-safe.
                    lock (spellFill) { keyed = ApplySpellWhiteFill(source, spellFill); }
                }
                else
                {
                    keyed = decoded.SourceFormat != PixelFormatId.PFID_CUSTOM_RAW_JPEG
                        ? ApplyItemIconWhiteKey(source) : source;
                }
                try
                {
                    var pixels = ReadRestoredPixels(keyed);
                    var restored = RestoredTextureRecipes.RestoreIcon(pixels, source.Width, source.Height);
                    var payload = EncodeRestoredPixels(restored.Pixels, restored.Width, restored.Height);
                    result.Add((new(RuntimeContentKind.Texture2D, id, variant, payload),
                        RestoredRow(id, variant == 1 ? "Spell" : "Item", pixels, payload, iconRecipe, 2)));
                }
                finally { if (!ReferenceEquals(keyed, source)) { keyed.Dispose(); } }
            }
            return result;
        });
        foreach (var entries in baked)
        {
            foreach (var (record, row) in entries)
            {
                records.Add(record);
                (record.Variant == 1 ? spellRows : itemRows).Add($"0x{record.SourceId:X8}", row);
            }
        }
        WriteTextureCorpus(records, outDir, "AC-RESTORED-TEXTURES-V1\0"u8,
            "runtime-restored-textures.accontent", "export-runtime-restored-textures");
        WriteRestoredManifest(outDir, "particles", particles);
        WriteRestoredManifest(outDir, "spell-icons", spellRows);
        WriteRestoredManifest(outDir, "item-icons", itemRows);
        WriteRestoredManifest(outDir, "sky", sky);
        return 0;
    }

    // The header size of the texture ReadTextureBitmap would decode (HighRes before Portal),
    // read without decoding it. A texture already at or above the restore target is skipped.
    private static bool IsRestoredIconCandidate(uint textureId)
    {
        var texture = Dats.SourceOf(textureId).Read<RenderSurface>(textureId);
        return Math.Max(texture.Width, texture.Height) < RestoredTextureRecipes.Target;
    }

    // The retail star layer: GfxObj 0x010015EF, one Base1Image surface over the 128x128
    // star tile 0x060037DA, restored 8x (1024x1024) by restored-sky-stars-pinpoint-v1.
    // Keyed by the Gfx DID at variant 0 (disjoint from the particle Gfx DIDs).
    internal const uint RestoredStarGfxId = 0x010015EF;
    internal const uint RestoredStarTextureId = 0x060037DA;

    private static SortedDictionary<string, object> RestoreSkyStars(List<RuntimeContentRecord> records)
    {
        var mesh = Dats.Portal.Get<DatGfxObj>(RestoredStarGfxId);
        if (mesh.Surfaces.Count != 1)
        {
            throw new InvalidDataException($"Restored sky stars {RestoredStarGfxId:X8} is not single-surface");
        }
        var surface = Dats.Portal.Get<SurfaceMaterial>(mesh.Surfaces[0]);
        var map = Dats.Portal.Get<ImgTex>(surface.OrigTextureId);
        if (!surface.Type.HasFlag(SurfaceFlags.Base1Image) || !map.Textures.Contains(RestoredStarTextureId))
        {
            throw new InvalidDataException($"Restored sky stars {RestoredStarGfxId:X8} changed texture/image identity");
        }
        using var source = ReadTextureBitmap(RestoredStarTextureId).Bitmap;
        var pixels = ReadRestoredPixels(source);
        const int scale = 8;
        var restored = RestoredTextureRecipes.RestoreStars(pixels, source.Width, source.Height, scale);
        // BGRA8: block compression would smear sparse pinpoints; the codec's sRGB-aware mip
        // chain keeps their energy as the sky is minified.
        var payload = EncodeRestoredPixels(restored, source.Width * scale, source.Height * scale, forceBgra8: true);
        records.Add(new(RuntimeContentKind.Texture2D, RestoredStarGfxId, 0, payload));
        var row = RestoredRow(RestoredStarGfxId, "Sky", pixels, payload, "restored-sky-stars-pinpoint-v1", 1);
        row["texture_did"] = $"0x{RestoredStarTextureId:X8}";
        return new SortedDictionary<string, object> { [$"0x{RestoredStarGfxId:X8}"] = row };
    }

    private static Dictionary<string, object> RestoredRow(uint id, string usage, byte[] source,
        byte[] payload, string recipe, int revision) => new()
    {
        ["path"] = $"/Game/AcAssets/RuntimeRestored/{usage}/{id:X8}.{id:X8}",
        ["source_sha256"] = Convert.ToHexString(SHA256.HashData(source)).ToLowerInvariant(),
        ["authoring_sha256"] = Convert.ToHexString(SHA256.HashData(payload)).ToLowerInvariant(),
        ["recipe_id"] = recipe,
        ["recipe_revision"] = revision,
    };

    private static void WriteRestoredManifest(string outDir, string usage, SortedDictionary<string, object> rows)
    {
        CharacterPresentationInventory.WriteJsonAtomic(Path.Combine(outDir, $"runtime-restored-{usage}.json"),
            new Dictionary<string, object>
            {
                ["schema"] = $"mattekar.runtime-restored-{usage}.v1",
                [usage is "particles" or "sky" ? usage : "icons"] = rows,
            });
    }

    internal static byte[] ReadRestoredPixels(Bitmap bitmap)
    {
        var pixels = new byte[checked(bitmap.Width * bitmap.Height * 4)];
        var data = bitmap.LockBits(new Rectangle(0, 0, bitmap.Width, bitmap.Height),
            ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
        try
        {
            for (var y = 0; y < bitmap.Height; ++y)
            {
                Marshal.Copy(data.Scan0 + y * data.Stride, pixels, y * bitmap.Width * 4, bitmap.Width * 4);
            }
        }
        finally { bitmap.UnlockBits(data); }
        return pixels;
    }

    private static byte[] EncodeRestoredPixels(byte[] pixels, int width, int height, bool forceBgra8 = false)
    {
        using var bitmap = RestoredBitmap(pixels, width, height);
        return RuntimeTextureCodec.Encode(bitmap, forceBgra8: forceBgra8).Payload;
    }

    internal static Bitmap RestoredBitmap(byte[] pixels, int width, int height)
    {
        var bitmap = new Bitmap(width, height, PixelFormat.Format32bppArgb);
        var data = bitmap.LockBits(new Rectangle(0, 0, width, height), ImageLockMode.WriteOnly, PixelFormat.Format32bppArgb);
        try
        {
            for (var y = 0; y < height; ++y)
            {
                Marshal.Copy(pixels, y * width * 4, data.Scan0 + y * data.Stride, width * 4);
            }
        }
        finally { bitmap.UnlockBits(data); }
        return bitmap;
    }
}
