using System.Buffers.Binary;

using DatPipe.Dat;

namespace DatPipe;

internal static partial class RuntimeContentArchive
{
    private static void RigidAnimationSelfTest(string outDir)
    {
        if (!IsAuthoritativeClipCompatible(17, 17, 2))
            throw new InvalidOperationException("exact-part authoritative clip was rejected");
        if (!IsAuthoritativeClipCompatible(18, 17, 2))
            throw new InvalidOperationException("oversized authoritative clip was rejected");
        if (!IsAuthoritativeClipCompatible(16, 17, 2))
            throw new InvalidOperationException("partial authoritative clip was rejected");
        if (IsAuthoritativeClipCompatible(0, 17, 2))
            throw new InvalidOperationException("zero-part authoritative clip was accepted");
        if (IsAuthoritativeClipCompatible(18, 17, 0))
            throw new InvalidOperationException("empty authoritative clip was accepted");

        // Decode a synthetic retail clip through the 0x03 parser.
        // Distinct tracks in two frames catch accidental rig-size truncation or wrong frame stride
        // in the shared ACAN clip that can serve both two-part and three-part setups.
        const uint animationId = 0x03000001;
        using var source = new MemoryStream();
        using (var writer = new BinaryWriter(source, System.Text.Encoding.UTF8, leaveOpen: true))
        {
            writer.Write(animationId);
            writer.Write(0u); // No positional frames.
            writer.Write(3u);
            writer.Write(2u);
            for (var frame = 0; frame < 2; ++frame)
            {
                for (var part = 0; part < 3; ++part)
                {
                    writer.Write((float)(frame * 10 + part + 1));
                    writer.Write(2.0f);
                    writer.Write(3.0f);
                    writer.Write(1.0f); // Retail quaternion is w, x, y, z.
                    writer.Write(0.0f);
                    writer.Write(0.0f);
                    writer.Write(0.0f);
                }
                writer.Write(0u); // No hooks.
            }
        }
        var sourceCursor = new DatCursor(source.ToArray());
        var animation = DatAnimation.Unpack(animationId, ref sourceCursor);
        if (!IsAuthoritativeClipCompatible(animation.NumParts, 2, animation.PartFrames.Count))
            throw new InvalidOperationException("decoded oversized clip was rejected");
        var payload = BuildRigidAnimationClipPayload(animationId, animation);
        if (BinaryPrimitives.ReadUInt32LittleEndian(payload.AsSpan(24, 4)) != 3 ||
            BinaryPrimitives.ReadUInt32LittleEndian(payload.AsSpan(28, 4)) != 2 ||
            payload.Length != 64 + 2 * 3 * 28)
            throw new InvalidOperationException("shared ACAN clip discarded excess source tracks");
        for (var frame = 0; frame < 2; ++frame)
        {
            for (var part = 0; part < 3; ++part)
            {
                var offset = 64 + (frame * 3 + part) * 28;
                if (BinaryPrimitives.ReadSingleLittleEndian(payload.AsSpan(offset, 4)) !=
                        (frame * 10 + part + 1) * 100.0f ||
                    BinaryPrimitives.ReadSingleLittleEndian(payload.AsSpan(offset + 4, 4)) != -200.0f ||
                    BinaryPrimitives.ReadSingleLittleEndian(payload.AsSpan(offset + 8, 4)) != 300.0f)
                    throw new InvalidOperationException("shared ACAN source tracks or frame stride changed");
            }
        }
        WriteSkeletalPreparationFixture(outDir, animation);
        var encodings = new RigidExportCache();
        var encoded = EncodeRigidClip(animationId, animation, encodings);
        var reused = EncodeRigidClip(animationId, animation, encodings);
        if (!ReferenceEquals(encoded, reused) || !encoded.Payload.Span.SequenceEqual(payload) ||
            encodings.Clips.Count != 1 || encodings.ClipReuses != 1 ||
            encodings.ReusedPayloadBytes != payload.Length)
            throw new InvalidOperationException("shared clip encoding was not reused intact");
        const uint failedId = 0x03000010;
        try
        {
            var emptyCursor = new DatCursor(new byte[] { 0x10, 0, 0, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 });
            EncodeRigidClip(failedId, DatAnimation.Unpack(failedId, ref emptyCursor), encodings);
            throw new InvalidOperationException("invalid clip unexpectedly encoded");
        }
        catch (InvalidDataException)
        {
            if (encodings.Clips.ContainsKey(failedId))
                throw new InvalidOperationException("failed encoding poisoned the shared cache");
        }
        var recovered = EncodeRigidClip(failedId, animation, encodings);
        if (!recovered.Payload.Span.SequenceEqual(BuildRigidAnimationClipPayload(failedId, animation)))
            throw new InvalidOperationException("a failed clip prevented later successful encoding");
    }

    // A small, wholly synthetic rig for the native asynchronous-cache regressions.
    // Generated by runtime-content-archive-self-test; independent of the retail corpus.
    private static void WriteSkeletalPreparationFixture(string outDir, DatAnimation animation)
    {
        const uint setupId = 0x02000001;
        const uint meshId = 0x01000002;
        const uint surfaceId = 0x08000001;
        const uint textureId = 0x05000001;
        var setup = DatTestRecords.Setup(new[] { meshId, meshId }, id: setupId);
        var binding = RuntimeMaterialBindingCodec.BuildCanonical(
            surfaceId, SurfaceFlags.Base1Image, textureId, 0, 0, 0.0f, 0.0f, 1.0f);
        var records = new List<RuntimeContentRecord>
        {
            new(RuntimeContentKind.Skeleton, setupId, 0,
                BuildRigidRigPayload(setup, setupId, new HashSet<uint> { meshId })),
            new(RuntimeContentKind.StaticMesh, meshId, 0, SyntheticStaticMeshPayload()),
            new(RuntimeContentKind.MaterialBinding, surfaceId, 0, binding.Payload),
            new(RuntimeContentKind.Texture2D, textureId, binding.TextureVariant, SyntheticTexturePayload()),
        };
        for (uint clipId = 0x03000001; clipId <= 0x03000003; ++clipId)
        {
            var descriptor = new byte[96];
            "ACAN"u8.CopyTo(descriptor);
            BinaryPrimitives.WriteUInt16LittleEndian(descriptor.AsSpan(4), 2);
            foreach (var (offset, value) in new (int, uint)[]
            {
                (8, 64), (12, 2), (16, 32), (20, setupId), (24, 0x09000001),
                (28, clipId), (32, 1), (36, 64), (64, clipId), (72, 1), (76, 2),
            })
                BinaryPrimitives.WriteUInt32LittleEndian(descriptor.AsSpan(offset), value);
            BinaryPrimitives.WriteSingleLittleEndian(descriptor.AsSpan(40), 2.0f / 30.0f);
            BinaryPrimitives.WriteSingleLittleEndian(descriptor.AsSpan(80), 30.0f);
            BinaryPrimitives.WriteSingleLittleEndian(descriptor.AsSpan(88), 2.0f / 30.0f);
            records.Add(new(RuntimeContentKind.Animation, setupId, clipId, descriptor));
            records.Add(new(RuntimeContentKind.Animation, clipId, 0,
                BuildRigidAnimationClipPayload(clipId, animation)));
        }
        Write(Path.Combine(outDir, "synthetic-skeletal.accontent"), records,
            System.Security.Cryptography.SHA256.HashData("mattekar.synthetic.skeletal.v1"u8));
    }
}
