using System.Buffers.Binary;

using DatPipe.Dat;

namespace DatPipe;

internal enum RuntimeMaterialBlendMode : uint
{
    Opaque = 0,
    Masked = 1,
    Translucent = 2,
    Additive = 3,
}

internal sealed record RuntimeMaterialBindingDefinition(
    uint SurfaceId,
    SurfaceFlags SurfaceFlags,
    uint TextureSourceId,
    uint PaletteId,
    uint ColorArgb,
    float Translucency,
    float Luminosity,
    float Diffuse,
    RuntimeMaterialBlendMode BlendMode,
    uint TextureFlags,
    byte[] Payload)
{
    // Base1ClipMap changes the encoded pixels (cut-out alpha) while sharing TextureSourceId and
    // PaletteId with a plain Base1Image binding, so it must be part of the runtime texture identity
    // or the two collapse to one ACTX record and the loser receives incompatible pixels (the spike's
    // clipmap texture-key finding, first tripped by the particle corpus). Palette ids only use the
    // 0x04 high byte, so bit 30 is free alongside the inverted-alpha bit 31. The native ACMB decoder
    // folds the same bit, so both sides derive one lookup key.
    internal uint TextureVariant =>
        PaletteId
        | ((TextureFlags & 1) << 31)
        | (SurfaceFlags.HasFlag(SurfaceFlags.Base1ClipMap) ? (1u << 30) : 0u);
}

/// <summary>
/// Canonical ACMB v1 material binding derived from one retail Surface record.
/// The payload describes source semantics; textures remain separate ACTX records.
/// </summary>
internal static class RuntimeMaterialBindingCodec
{
    internal const int HeaderBytes = 64;
    // ACMB v2 has a policy-flags word in the formerly-reserved bytes at offset 52; datpipe writes it
    // zero. Bit 0 is retired: it once kept fractional-border additive art on a plain linear sum
    // (#1226), which matched retail only over black and hid dim additive art over lit scenes (#4097).
    // Local sets written before then may still carry it; the runtime decoders accept and ignore it.
    // Bytes 56..63 stay reserved (zero). See the runtime AcRuntimeMaterialBinding.cpp decoder.
    internal const ushort Version = 2;
    internal const uint KnownSurfaceFlags = 0xD0030377;
    internal const uint InvertedAlphaTextureFlag = 1;
    internal const uint PortalInnerSurfaceId = 0x08000C31;
    internal const uint PortalInnerSurfaceTextureId = 0x05000E0F;
    internal const uint PortalInnerRetailImageId = 0x06003F2A;
    private const SurfaceFlags BaseMask =
        SurfaceFlags.Base1Solid | SurfaceFlags.Base1Image | SurfaceFlags.Base1ClipMap;

    internal static RuntimeMaterialBindingDefinition Build(uint surfaceId)
    {
        if (surfaceId == 0)
        {
            return BuildCanonical(
                0, SurfaceFlags.Base1Solid, 0, 0, 0xFFFFFFFF,
                0.0f, 0.0f, 1.0f);
        }
        if ((surfaceId >> 24) != 0x08)
        {
            throw new InvalidDataException($"surface 0x{surfaceId:X8} is not a surface id");
        }
        if (!Dats.Portal.Contains(surfaceId))
        {
            // A custom server can publish cells ahead of the portal records they use. The rooms
            // that name the surface draw solid; everything else still exports.
            Console.Error.WriteLine($"warning: surface 0x{surfaceId:X8} is not in client_portal.dat; using a solid fallback");
            return BuildCanonical(surfaceId, SurfaceFlags.Base1Solid, 0, 0, 0xFFFFFFFF, 0.0f, 0.0f, 1.0f);
        }
        SurfaceMaterial surface = Dats.Portal.Get<SurfaceMaterial>(surfaceId);
        var binding = BuildCanonical(
            surfaceId, surface.Type, surface.OrigTextureId, surface.OrigPaletteId,
            surface.ColorValue, surface.Translucency, surface.Luminosity, surface.Diffuse);
        uint textureId = binding.TextureSourceId;
        if ((textureId >> 24) == 0x05 && Dats.Portal.Contains(textureId) &&
            Dats.FindSurfaceTextureImageId(textureId) == 0)
        {
            // Keep the mesh section and its binding even when the server supplied no usable image.
            Console.Error.WriteLine($"warning: surface texture 0x{textureId:X8} has no valid texture records; " +
                                    $"using a solid fallback for surface 0x{surfaceId:X8}");
            var fallbackType = (binding.SurfaceFlags & ~(BaseMask | SurfaceFlags.InvAlpha)) |
                               SurfaceFlags.Base1Solid;
            return BuildCanonical(surfaceId, fallbackType, 0, 0, 0xFFFFFFFF,
                binding.Translucency, binding.Luminosity, binding.Diffuse);
        }
        return binding;
    }

    internal static RuntimeMaterialBindingDefinition BuildCanonical(
        uint surfaceId,
        SurfaceFlags surfaceType,
        uint textureSourceId,
        uint paletteId,
        uint colorArgb,
        float translucency,
        float luminosity,
        float diffuse)
    {
        textureSourceId = ResolveTextureSourceId(surfaceId, textureSourceId);
        var baseType = surfaceType & BaseMask;
        if (((uint)surfaceType & ~KnownSurfaceFlags) != 0)
        {
            throw new InvalidDataException(
                $"surface 0x{surfaceId:X8} carries unknown SurfaceFlags flags");
        }
        if (baseType is not (SurfaceFlags.Base1Solid or
                             SurfaceFlags.Base1Image or
                             SurfaceFlags.Base1ClipMap))
        {
            throw new InvalidDataException(
                $"surface 0x{surfaceId:X8} does not select exactly one base representation");
        }
        var textured = baseType is SurfaceFlags.Base1Image or SurfaceFlags.Base1ClipMap;
        if (textured)
        {
            if ((textureSourceId >> 24) is not (0x05 or 0x06))
            {
                throw new InvalidDataException(
                    $"surface 0x{surfaceId:X8} has an invalid texture source");
            }
            if (paletteId != 0 && (paletteId >> 24) != 0x04)
            {
                throw new InvalidDataException(
                    $"surface 0x{surfaceId:X8} has an invalid palette source");
            }
        }
        else if (textureSourceId != 0 || paletteId != 0)
        {
            throw new InvalidDataException(
                $"solid surface 0x{surfaceId:X8} carries texture references");
        }
        if (!float.IsFinite(translucency) || !float.IsFinite(luminosity) ||
            !float.IsFinite(diffuse))
        {
            throw new InvalidDataException(
                $"surface 0x{surfaceId:X8} carries non-finite material coefficients");
        }

        var blend = SelectBlendMode(surfaceType, translucency);
        var textureFlags = surfaceType.HasFlag(SurfaceFlags.InvAlpha)
            ? InvertedAlphaTextureFlag : 0u;
        var payload = new byte[HeaderBytes];
        "ACMB"u8.CopyTo(payload);
        BinaryPrimitives.WriteUInt16LittleEndian(payload.AsSpan(4, 2), Version);
        BinaryPrimitives.WriteUInt16LittleEndian(payload.AsSpan(6, 2), 0);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(8, 4), HeaderBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(12, 4), surfaceId);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(16, 4), (uint)surfaceType);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(20, 4), textureSourceId);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(24, 4), paletteId);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(28, 4), colorArgb);
        WriteFloat(payload, 32, translucency);
        WriteFloat(payload, 36, luminosity);
        WriteFloat(payload, 40, diffuse);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(44, 4), (uint)blend);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(48, 4), textureFlags);
        return new RuntimeMaterialBindingDefinition(
            surfaceId, surfaceType, textureSourceId, paletteId, colorArgb,
            translucency, luminosity, diffuse, blend, textureFlags, payload);
    }

    internal static RuntimeMaterialBlendMode SelectBlendMode(
        SurfaceFlags surfaceType, float translucency)
    {
        if (surfaceType.HasFlag(SurfaceFlags.Additive))
            return RuntimeMaterialBlendMode.Additive;
        if (surfaceType.HasFlag(SurfaceFlags.Translucent) ||
            surfaceType.HasFlag(SurfaceFlags.Alpha) ||
            surfaceType.HasFlag(SurfaceFlags.InvAlpha) || translucency > 0.0f)
            return RuntimeMaterialBlendMode.Translucent;
        if (surfaceType.HasFlag(SurfaceFlags.Base1ClipMap))
            return RuntimeMaterialBlendMode.Masked;
        return RuntimeMaterialBlendMode.Opaque;
    }

    internal static uint ResolveTextureSourceId(uint surfaceId, uint textureSourceId)
    {
        // Retail portal space binds the 32x32 portal image from this SurfaceTexture directly, while
        // ordinary surfaces choose its 64x64 highres sibling. Put that effective source in ACMB so
        // both records can coexist under their natural archive keys in the full bound-mesh corpus.
        return surfaceId == PortalInnerSurfaceId && textureSourceId == PortalInnerSurfaceTextureId
            ? PortalInnerRetailImageId
            : textureSourceId;
    }

    private static void WriteFloat(byte[] target, int offset, float value) =>
        BinaryPrimitives.WriteUInt32LittleEndian(
            target.AsSpan(offset, 4), BitConverter.SingleToUInt32Bits(value));
}
