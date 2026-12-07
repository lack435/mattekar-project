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
    internal static int ExportRuntimeCursors(string outDir, string cursorCatalogPath)
    {
        Directory.CreateDirectory(outDir);
        // Reuse the cert-critical cursor pipeline unchanged: it decodes the retail DIDs, renders the
        // authored generated-fallback artwork, and nearest-scales every mapping across the DPI/scale
        // buckets, writing cursor_catalog.json + one PNG per variant. Run it into a private working
        // directory and consume its public file output -- the runtime corpus is byte-parity with the
        // cooked variants because it encodes the SAME PNG pixels.
        var workRoot = Path.Combine(
            Path.GetTempPath(), "mattekar-runtime-cursors-" + Guid.NewGuid().ToString("N"));
        try
        {
            Directory.CreateDirectory(workRoot);
            if (Cursors.Export(workRoot, cursorCatalogPath) != 0)
            {
                throw new InvalidDataException("cursor export failed while building the runtime corpus");
            }
            var catalogPath = Path.Combine(workRoot, "cursor_catalog.json");
            using var document = JsonDocument.Parse(File.ReadAllBytes(catalogPath));
            var catalogRoot = document.RootElement;
            if (catalogRoot.GetProperty("schema").GetString() != "mattekar.datpipe.cursor-catalog.v1")
            {
                throw new InvalidDataException("cursor catalog has an unsupported schema");
            }

            var mappings = new Dictionary<string, JsonElement>(StringComparer.Ordinal);
            foreach (var mapping in catalogRoot.GetProperty("mappings").EnumerateArray())
            {
                mappings[mapping.GetProperty("key").GetString()!] = mapping;
            }

            var records = new List<RuntimeContentRecord>();
            var manifestVariants = new List<object>();
            var bindings = new List<CursorBinding>();
            uint ordinal = 0;
            foreach (var variant in catalogRoot.GetProperty("variants").EnumerateArray())
            {
                var mappingKey = variant.GetProperty("mapping").GetString()!;
                if (!mappings.TryGetValue(mappingKey, out var mapping))
                {
                    throw new InvalidDataException(
                        $"cursor variant references absent mapping '{mappingKey}'");
                }
                var pngPath = Path.Combine(workRoot, variant.GetProperty("path").GetString()!);
                using var bitmap = new Bitmap(pngPath);
                var width = variant.GetProperty("width").GetInt32();
                var height = variant.GetProperty("height").GetInt32();
                if (bitmap.Width != width || bitmap.Height != height)
                {
                    throw new InvalidDataException(
                        $"cursor variant {mappingKey} PNG is {bitmap.Width}x{bitmap.Height}, " +
                        $"catalog says {width}x{height}");
                }
                // forceBgra8: a hardware cursor needs uncompressed, CPU-readable BGRA at the exact
                // size. Cursor art is small and frequently block-aligned (e.g. 32x32), so the default
                // format selector would pick BC1/BC3 and both lose the alpha contour and stop the
                // runtime from reading mip0 as raw pixels. sRGB matches the cooked TC_EDITOR_ICON
                // import; mip0 (the only level the cursor path reads) is a straight normalized copy.
                var encoded = RuntimeTextureCodec.Encode(bitmap, sRgb: true, forceBgra8: true);
                records.Add(new RuntimeContentRecord(
                    RuntimeContentKind.Texture2D, ordinal, 0, encoded.Payload));

                var didText = mapping.TryGetProperty("source_did", out var did) &&
                    did.ValueKind == JsonValueKind.String ? did.GetString() : null;
                var roleText = mapping.GetProperty("role").GetString()!;
                var modeText = mapping.TryGetProperty("mode", out var mode) &&
                    mode.ValueKind == JsonValueKind.String ? mode.GetString() : null;
                var classText = mapping.GetProperty("classification").GetString()!;
                var dpi = variant.GetProperty("platform_dpi").GetInt32();
                var scale = variant.GetProperty("accessibility_scale_percent").GetInt32();
                var hotspot = variant.GetProperty("hotspot");
                var hotX = hotspot[0].GetInt32();
                var hotY = hotspot[1].GetInt32();
                bindings.Add(new CursorBinding(
                    ordinal, didText is null ? 0u : Convert.ToUInt32(didText[2..], 16),
                    roleText, modeText ?? "", classText, mappingKey,
                    dpi, scale, width, height, hotX, hotY));

                manifestVariants.Add(new
                {
                    record = ordinal,
                    mapping = mappingKey,
                    source_did = didText,
                    role = roleText,
                    mode = modeText,
                    classification = classText,
                    platform_dpi = dpi,
                    accessibility_scale_percent = scale,
                    width,
                    height,
                    hotspot = new[] { hotX, hotY },
                    actx_sha256 = Convert.ToHexString(
                        SHA256.HashData(encoded.Payload)).ToLowerInvariant(),
                });
                ++ordinal;
            }

            var fallbackMapping = catalogRoot.GetProperty("fallback_mapping").GetString()!;
            var bindingsDigest = ComputeCursorBindingsDigest(bindings, fallbackMapping);
            WriteTextureCorpus(
                records, outDir,
                "AC-RUNTIME-CURSORS-V1\0"u8,
                "runtime-cursors.accontent",
                $"export-runtime-cursors (variants={records.Count})",
                bindingsDigest);

            var manifest = new
            {
                schema = "mattekar.datpipe.runtime-cursors.v1",
                generator = "datpipe",
                fallback_mapping = fallbackMapping,
                // The archive content id folds this digest of the ordered semantic bindings below, so a
                // stale manifest (a hotspot/role/mode/DPI/scale edit with unchanged pixels) no longer
                // validates against the same archive -- the validator recomputes it and the folded id.
                bindings_digest = Convert.ToHexString(bindingsDigest).ToLowerInvariant(),
                variant_count = manifestVariants.Count,
                variants = manifestVariants,
            };
            var manifestPath = Path.Combine(outDir, "runtime-cursors.json");
            File.WriteAllText(manifestPath, JsonSerializer.Serialize(manifest, RuntimeCursorsJson));
            Console.WriteLine(
                $"export-runtime-cursors: {manifestVariants.Count} variants -> {manifestPath}");
            return 0;
        }
        finally
        {
            if (Directory.Exists(workRoot))
            {
                Directory.Delete(workRoot, recursive: true);
            }
        }
    }

    private static readonly JsonSerializerOptions RuntimeCursorsJson = new()
    {
        WriteIndented = true,
    };

    private sealed record CursorBinding(
        uint Ordinal, uint SourceDid, string Role, string Mode, string Classification,
        string Mapping, int Dpi, int Scale, int Width, int Height, int HotspotX, int HotspotY);

    // Canonical, cross-language digest of the ordered cursor bindings plus the fallback-mapping
    // policy field. The field order and framing (little-endian fixed integers; u16-length-prefixed
    // ASCII strings) are mirrored exactly by tools/runtime_content_cursors.py so the independent
    // validator can recompute this digest from the manifest and confirm it is the one folded into the
    // archive content id. Bindings are hashed in ordinal order (the record key), which the caller emits
    // densely from 0; the fallback mapping is appended once at the end so a fallback swap -- which
    // selects different default artwork without touching any variant -- changes the archive provenance.
    // Strings must be ASCII (cursor mapping keys, roles, modes, and classifications are ASCII
    // identifiers by contract): non-ASCII is rejected here rather than silently transliterated, which
    // would diverge from the validator's strict-ASCII decode.
    private static byte[] ComputeCursorBindingsDigest(
        IReadOnlyList<CursorBinding> bindings, string fallbackMapping)
    {
        using var stream = new MemoryStream();
        void WriteU32(uint value)
        {
            var buffer = new byte[sizeof(uint)];
            BinaryPrimitives.WriteUInt32LittleEndian(buffer, value);
            stream.Write(buffer);
        }
        void WriteI32(int value) => WriteU32(unchecked((uint)value));
        void WriteString(string value)
        {
            if (value.Any(character => character > '\x7f'))
            {
                throw new InvalidDataException(
                    $"cursor binding string '{value}' is not ASCII");
            }
            var bytes = Encoding.ASCII.GetBytes(value);
            var length = new byte[sizeof(ushort)];
            BinaryPrimitives.WriteUInt16LittleEndian(length, checked((ushort)bytes.Length));
            stream.Write(length);
            stream.Write(bytes);
        }
        foreach (var binding in bindings)
        {
            WriteU32(binding.Ordinal);
            WriteU32(binding.SourceDid);
            WriteU32((uint)binding.Dpi);
            WriteU32((uint)binding.Scale);
            WriteU32((uint)binding.Width);
            WriteU32((uint)binding.Height);
            WriteI32(binding.HotspotX);
            WriteI32(binding.HotspotY);
            WriteString(binding.Role);
            WriteString(binding.Mode);
            WriteString(binding.Classification);
            WriteString(binding.Mapping);
        }
        WriteString(fallbackMapping);
        return SHA256.HashData(stream.ToArray());
    }

}
