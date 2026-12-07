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
    private sealed record RuntimeStressCandidate(
        uint SourceId,
        byte[] MeshPayload,
        int Vertices,
        int Triangles,
        int Sections,
        RuntimeMaterialBindingDefinition[] Bindings);

    private static byte[] BuildDiagnosticQuadPayload(uint surfaceId)
    {
        const int headerBytes = 64;
        const int sectionBytes = 16;
        const int vertexBytes = 32;
        const int vertexCount = 4;
        const int indexCount = 6;
        var payload = new byte[headerBytes + sectionBytes + vertexCount * vertexBytes +
                               indexCount * sizeof(uint)];
        "ACSM"u8.CopyTo(payload);
        BinaryPrimitives.WriteUInt16LittleEndian(payload.AsSpan(4, 2), 1);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(8, 4), headerBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(12, 4), sectionBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(16, 4), vertexBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(20, 4), vertexCount);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(24, 4), indexCount);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(28, 4), 1);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(32, 4), headerBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(36, 4), headerBytes + sectionBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(40, 4),
            headerBytes + sectionBytes + vertexCount * vertexBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(headerBytes, 4), surfaceId);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(headerBytes + 8, 4), indexCount);
        (Vector3 Position, Vector2 Uv)[] vertices =
        [
            (new Vector3(-100, 0, -100), new Vector2(0, 1)),
            (new Vector3(-100, 0,  100), new Vector2(0, 0)),
            (new Vector3( 100, 0,  100), new Vector2(1, 0)),
            (new Vector3( 100, 0, -100), new Vector2(1, 1)),
        ];
        var cursor = headerBytes + sectionBytes;
        foreach (var (position, uv) in vertices)
        {
            WriteVector3(payload, cursor, position);
            WriteVector3(payload, cursor + 12, -Vector3.UnitY);
            WriteFloat(payload, cursor + 24, uv.X);
            WriteFloat(payload, cursor + 28, uv.Y);
            cursor += vertexBytes;
        }
        foreach (uint index in new uint[] { 0, 1, 2, 0, 2, 3 })
        {
            BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(cursor, 4), index);
            cursor += sizeof(uint);
        }
        return payload;
    }

    /// <summary>
    /// Build the deterministic, bounded input for the packaged cache gate. Selection is made
    /// from renderable DatGfxObj records in source-id order. The first entries provide pressure;
    /// later entries are admitted only when needed to close a diagnostic visual role. Keeping
    /// this producer DAT-driven avoids baking fragile retail ids into the packaged harness.
    /// </summary>
    internal static int ExportPackagedStress(string outDir, int limit)
    {
        var targetEntries = limit > 0 ? limit : 48;
        if (targetEntries is < 24 or > 128)
            throw new ArgumentOutOfRangeException(nameof(limit),
                "packaged stress entry count must be between 24 and 128");

        const uint normalTangentSourceId = 0x01000007;
        string[] requiredRoles =
        [
            "opaque", "masked", "translucent", "additive", "palette_override",
            "solid_color", "single_sided", "normal_tangent",
        ];
        var roleSources = new SortedDictionary<
            string, (uint SourceId, uint SurfaceId, uint ReferenceSurfaceId)>(StringComparer.Ordinal);
        var selected = new List<RuntimeStressCandidate>();
        var selectedIds = new HashSet<uint>();
        var roleBindings = new SortedDictionary<string, RuntimeMaterialBindingDefinition>(StringComparer.Ordinal);
        uint paletteReferenceSurfaceId = 0;
        string cookedMaterialRoot = Path.Combine(
            System.Environment.CurrentDirectory, "ue", "Content", "AcAssets", "Shared", "Materials");
        if (!Directory.Exists(cookedMaterialRoot))
            throw new DirectoryNotFoundException(
                $"packaged stress requires the cooked material source tree at {cookedMaterialRoot}");
        bool HasCookedReference(RuntimeMaterialBindingDefinition binding) => File.Exists(
            Path.Combine(cookedMaterialRoot, $"surface_0x{binding.SurfaceId:X8}.uasset"));

        foreach (uint sourceId in Dats.Portal.Ids
                     .Where(id => (id >> 24) == 0x01).Order())
        {
            byte[] meshPayload;
            int vertexCount;
            int triangleCount;
            int sectionCount;
            SortedSet<uint> surfaceIds;
            try
            {
                meshPayload = BuildStaticMeshPayload(
                    sourceId, out vertexCount, out triangleCount, out sectionCount,
                    out _, out surfaceIds);
            }
            catch (EmptyRuntimeMeshException)
            {
                continue;
            }

            RuntimeMaterialBindingDefinition[] bindings = surfaceIds
                .Select(RuntimeMaterialBindingCodec.Build).ToArray();
            foreach (RuntimeMaterialBindingDefinition binding in bindings)
            {
                void Discover(string role, bool matches)
                {
                    if (matches && HasCookedReference(binding))
                        roleBindings.TryAdd(role, binding);
                }
                Discover("opaque", binding.BlendMode == RuntimeMaterialBlendMode.Opaque &&
                                   binding.TextureSourceId != 0 && binding.PaletteId == 0);
                Discover("masked", binding.BlendMode == RuntimeMaterialBlendMode.Masked);
                Discover("translucent", binding.BlendMode == RuntimeMaterialBlendMode.Translucent &&
                                        binding.TextureSourceId != 0 && binding.Translucency < 0.8f);
                Discover("additive", binding.BlendMode == RuntimeMaterialBlendMode.Additive);
                Discover("solid_color", binding.TextureSourceId == 0);
                if (!roleBindings.ContainsKey("palette_override") && binding.TextureSourceId != 0 &&
                    HasCookedReference(binding))
                {
                    uint textureId = binding.TextureSourceId;
                    if ((textureId >> 24) == 0x05)
                    {
                        ImgTex surfaceTexture =
                            Dats.Portal.Get<ImgTex>(textureId);
                        textureId = surfaceTexture.Textures.FirstOrDefault(IsTexturePresent);
                    }
                    if ((textureId >> 24) == 0x06)
                    {
                        RenderSurface texture = Dats.SourceOf(textureId).Read<RenderSurface>(textureId);
                        if ((texture.Format is PixelFormatId.PFID_INDEX16 or
                                               PixelFormatId.PFID_P8) &&
                            texture.DefaultPaletteId is uint paletteId && paletteId != 0)
                        {
                            const uint diagnosticSurfaceId = 0x08FFF100;
                            roleBindings.Add("palette_override",
                                RuntimeMaterialBindingCodec.BuildCanonical(
                                    diagnosticSurfaceId, binding.SurfaceFlags,
                                    binding.TextureSourceId, paletteId, binding.ColorArgb,
                                    binding.Translucency, binding.Luminosity, binding.Diffuse));
                            paletteReferenceSurfaceId = binding.SurfaceId;
                        }
                    }
                }
            }
            bool select = selected.Count < targetEntries || sourceId == normalTangentSourceId;
            if (select && selectedIds.Add(sourceId))
            {
                selected.Add(new RuntimeStressCandidate(
                    sourceId, meshPayload, vertexCount, triangleCount, sectionCount, bindings));
            }
            if (selected.Count >= targetEntries && selectedIds.Contains(normalTangentSourceId) &&
                roleBindings.Count == 6)
                break;
        }

        string[] missingRoles = requiredRoles.Take(6)
            .Where(role => !roleBindings.ContainsKey(role)).ToArray();
        if (missingRoles.Length != 0)
            throw new InvalidDataException($"retail DAT did not provide packaged stress bindings: " +
                                           string.Join(", ", missingRoles));

        var diagnosticRoles = requiredRoles.Take(6).Append("single_sided").ToArray();
        for (var index = 0; index < diagnosticRoles.Length; ++index)
        {
            string role = diagnosticRoles[index];
            RuntimeMaterialBindingDefinition binding = role == "single_sided"
                ? roleBindings["opaque"] : roleBindings[role];
            uint sourceId = checked(0x01FFF100u + (uint)index);
            byte[] payload = BuildDiagnosticQuadPayload(binding.SurfaceId);
            selected.Add(new RuntimeStressCandidate(
                sourceId, payload, 4, 2, 1, [binding]));
            uint referenceSurfaceId = role == "palette_override"
                ? paletteReferenceSurfaceId : binding.SurfaceId;
            roleSources.Add(role, (sourceId, binding.SurfaceId, referenceSurfaceId));
        }
        RuntimeStressCandidate normalCandidate = selected.FirstOrDefault(
            candidate => candidate.SourceId == normalTangentSourceId)
            ?? throw new InvalidDataException("normal/tangent reference GfxObj 0x01000007 is unavailable");
        roleSources.Add("normal_tangent",
            (normalCandidate.SourceId, normalCandidate.Bindings[0].SurfaceId,
             normalCandidate.Bindings[0].SurfaceId));

        var records = new List<RuntimeContentRecord>();
        var bindingRecords = new SortedDictionary<uint, RuntimeContentRecord>();
        var textureRecords = new SortedDictionary<(uint SourceId, uint Variant), RuntimeContentRecord>();
        var estimatedCharges = new SortedDictionary<uint, ulong>();
        foreach (RuntimeStressCandidate candidate in selected)
        {
            records.Add(new RuntimeContentRecord(
                RuntimeContentKind.StaticMesh, candidate.SourceId, 0, candidate.MeshPayload));
            ulong estimatedCharge = checked(4096UL + (ulong)candidate.MeshPayload.Length +
                                            (ulong)candidate.Bindings.Length * 2048UL);
            var entryTextures = new HashSet<(uint SourceId, uint Variant)>();
            foreach (RuntimeMaterialBindingDefinition binding in candidate.Bindings)
            {
                bindingRecords.TryAdd(binding.SurfaceId, new RuntimeContentRecord(
                    RuntimeContentKind.MaterialBinding, binding.SurfaceId, 0, binding.Payload));
                if (binding.TextureSourceId == 0) continue;
                var key = (binding.TextureSourceId, binding.TextureVariant);
                if (!textureRecords.TryGetValue(key, out RuntimeContentRecord? textureRecord))
                {
                    textureRecord = EncodeBoundTexture(binding);
                    textureRecords.Add(key, textureRecord);
                }
                if (entryTextures.Add(key))
                    estimatedCharge = checked(estimatedCharge + 2048UL +
                                              (ulong)textureRecord.Payload.Length);
            }
            estimatedCharges.Add(candidate.SourceId, estimatedCharge);
        }
        records.AddRange(bindingRecords.Values);
        records.AddRange(textureRecords.Values);

        Directory.CreateDirectory(outDir);
        var archivePath = Path.Combine(outDir, "runtime-packaged-stress.accontent");
        Write(archivePath, records, BoundContentIdentity(records));
        string archiveHash;
        using (FileStream archive = File.OpenRead(archivePath))
            archiveHash = Convert.ToHexString(SHA256.HashData(archive)).ToLowerInvariant();

        var manifest = new
        {
            schema = 1,
            contract = "mattekar.runtime-content-packaged-stress.v1",
            archive = Path.GetFileName(archivePath),
            archive_sha256 = archiveHash,
            source_count = selected.Count,
            binding_count = bindingRecords.Count,
            texture_count = textureRecords.Count,
            estimated_total_charge_bytes = estimatedCharges.Values.Aggregate(0UL, checked((a, b) => a + b)),
            maximum_estimated_entry_charge_bytes = estimatedCharges.Values.Max(),
            sources = selected.Select(candidate => new
            {
                source_id = $"0x{candidate.SourceId:X8}",
                vertices = candidate.Vertices,
                triangles = candidate.Triangles,
                sections = candidate.Sections,
                estimated_charge_bytes = estimatedCharges[candidate.SourceId],
            }),
            visual_cases = requiredRoles.Select(role => new
            {
                role,
                source_id = $"0x{roleSources[role].SourceId:X8}",
                surface_id = $"0x{roleSources[role].SurfaceId:X8}",
                reference_surface_id = $"0x{roleSources[role].ReferenceSurfaceId:X8}",
            }),
        };
        var manifestPath = Path.Combine(outDir, "runtime-packaged-stress-manifest.json");
        File.WriteAllText(manifestPath,
            JsonSerializer.Serialize(manifest, new JsonSerializerOptions { WriteIndented = true }) + "\n",
            new UTF8Encoding(encoderShouldEmitUTF8Identifier: false));
        Console.WriteLine(
            $"export-runtime-packaged-stress: sources={selected.Count} bindings={bindingRecords.Count} " +
            $"textures={textureRecords.Count} estimated_charge={estimatedCharges.Values.Sum(value => (decimal)value)} " +
            $"sha256={archiveHash} -> {archivePath}");
        Console.WriteLine($"export-runtime-packaged-stress: manifest -> {manifestPath}");
        return 0;
    }

}
