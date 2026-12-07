namespace DatPipe.Dat;

// The texture family of DAT objects (issue #3982), read from the retail layouts:
// RenderSurface_Serialize 0x444640, Palette_UnPack 0x53F070, PalSet_UnPack 0x5AD730,
// CSurface_Serialize 0x537330 and the DBObj header (DBObj_Serialize). Retail's 0x05 ImgTex reader is
// not among the routines identified; its layout below is read from the DAT bytes and matches the shape of
// retail's RenderTexture::Serialize (a type byte, a count, then 0x06 ids).

/// <summary>Retail PixelFormatID (ac_enums.h). The DXT values are the FourCC codes retail switches on.
/// Member names keep the retail spelling because they appear verbatim in export reports.</summary>
internal enum PixelFormatId : uint
{
    PFID_UNKNOWN = 0,
    PFID_R8G8B8 = 20,
    PFID_A8R8G8B8 = 21,
    PFID_X8R8G8B8 = 22,
    PFID_R5G6B5 = 23,
    PFID_X1R5G5B5 = 24,
    PFID_A1R5G5B5 = 25,
    PFID_A4R4G4B4 = 26,
    PFID_R3G3B2 = 27,
    PFID_A8 = 28,
    PFID_A8R3G3B2 = 29,
    PFID_X4R4G4B4 = 30,
    PFID_A2B10G10R10 = 31,
    PFID_A8B8G8R8 = 32,
    PFID_X8B8G8R8 = 33,
    PFID_A2R10G10B10 = 35,
    PFID_A8P8 = 40,
    PFID_P8 = 41,
    PFID_L8 = 50,
    PFID_A8L8 = 51,
    PFID_A4L4 = 52,
    PFID_V8U8 = 60,
    PFID_L6V5U5 = 61,
    PFID_X8L8V8U8 = 62,
    PFID_Q8W8V8U8 = 63,
    PFID_V16U16 = 64,
    PFID_A2W10V10U10 = 67,
    PFID_D16_LOCKABLE = 70,
    PFID_D32 = 71,
    PFID_D15S1 = 73,
    PFID_D24S8 = 75,
    PFID_D24X8 = 77,
    PFID_D24X4S4 = 79,
    PFID_D16 = 80,
    PFID_VERTEXDATA = 100,
    PFID_INDEX16 = 101,
    PFID_INDEX32 = 102,
    PFID_CUSTOM_R8G8B8A8 = 240,
    PFID_CUSTOM_A8B8G8R8 = 241,
    PFID_CUSTOM_B8G8R8 = 242,
    PFID_CUSTOM_LSCAPE_R8G8B8 = 243,
    PFID_CUSTOM_LSCAPE_ALPHA = 244,
    PFID_CUSTOM_RAW_JPEG = 500,
    PFID_DXT1 = 0x31545844,
    PFID_DXT2 = 0x32545844,
    PFID_DXT3 = 0x33545844,
    PFID_DXT4 = 0x34545844,
    PFID_DXT5 = 0x35545844,
}

/// <summary>CSurface type flags. The first eight are retail's names (ac_enums.h); retail names no
/// other bit, and 0x10000 is the only other bit the DATs set.</summary>
[Flags]
internal enum SurfaceFlags : uint
{
    None = 0,
    Base1Solid = 0x1,
    Base1Image = 0x2,
    Base1ClipMap = 0x4,
    Translucent = 0x10,
    Diffuse = 0x20,
    Luminous = 0x40,
    Alpha = 0x100,
    InvAlpha = 0x200,
    Additive = 0x10000,
}

/// <summary>A 0x06 image (retail RenderSurface): dimensions, pixel format, the raw pixel bytes and,
/// for an indexed format, the palette it is drawn with by default.</summary>
internal sealed class RenderSurface : IDatObject<RenderSurface>
{
    private RenderSurface(uint id, int width, int height, PixelFormatId format, byte[] sourceData,
        uint? defaultPaletteId)
    {
        Id = id;
        Width = width;
        Height = height;
        Format = format;
        SourceData = sourceData;
        DefaultPaletteId = defaultPaletteId;
    }

    public uint Id { get; }
    public int Width { get; }
    public int Height { get; }
    public PixelFormatId Format { get; }
    public byte[] SourceData { get; }

    /// <summary>The 0x04 palette of a P8/INDEX16 image; null for every other format.</summary>
    public uint? DefaultPaletteId { get; }

    public bool IsIndexed => Format is PixelFormatId.PFID_P8 or PixelFormatId.PFID_INDEX16;

    public static RenderSurface Unpack(uint id, ref DatCursor cursor)
    {
        cursor.UInt32(); // DBObj id
        cursor.UInt32(); // data category (0x06 is a categorized type)
        var width = cursor.Int32();
        var height = cursor.Int32();
        var format = (PixelFormatId)cursor.UInt32();
        var size = cursor.Int32();
        var data = cursor.Bytes(cursor.Count(size, 1));
        uint? palette = null;
        if (format is PixelFormatId.PFID_P8 or PixelFormatId.PFID_INDEX16)
        {
            cursor.Align4();
            palette = cursor.UInt32();
        }
        return new RenderSurface(id, width, height, format, data, palette);
    }
}

/// <summary>A 0x05 texture (retail ImgTex): the 0x06 images it can draw, best detail first
/// (ImgTex_GetSurfaceDID 0x53FE40 takes the second when the renderer drops high detail).</summary>
internal sealed class ImgTex : IDatObject<ImgTex>
{
    private ImgTex(uint id, uint category, byte textureType, uint[] textures)
    {
        Id = id;
        Category = category;
        TextureType = textureType;
        Textures = textures;
    }

    public uint Id { get; }

    /// <summary>The DBObj data category (0x05 is a categorized type).</summary>
    public uint Category { get; }

    public byte TextureType { get; }
    public IReadOnlyList<uint> Textures { get; }

    public static ImgTex Unpack(uint id, ref DatCursor cursor)
    {
        cursor.UInt32(); // DBObj id
        var category = cursor.UInt32();
        var textureType = cursor.Byte();
        var count = cursor.Count(cursor.Int32(), 4);
        var textures = new uint[count];
        for (var index = 0; index < count; ++index)
        {
            textures[index] = cursor.UInt32();
        }
        return new ImgTex(id, category, textureType, textures);
    }
}

/// <summary>A 0x08 material (retail CSurface): a solid colour or an ImgTex with an optional palette,
/// plus translucency, luminosity and diffuse.</summary>
internal sealed class SurfaceMaterial : IDatObject<SurfaceMaterial>
{
    private SurfaceMaterial(uint id, SurfaceFlags type, uint colorValue, uint origTextureId,
        uint origPaletteId, float translucency, float luminosity, float diffuse)
    {
        Id = id;
        Type = type;
        ColorValue = colorValue;
        OrigTextureId = origTextureId;
        OrigPaletteId = origPaletteId;
        Translucency = translucency;
        Luminosity = luminosity;
        Diffuse = diffuse;
    }

    public uint Id { get; }
    public SurfaceFlags Type { get; }

    /// <summary>ARGB colour of a surface with neither Base1Image nor Base1ClipMap; 0 otherwise.</summary>
    public uint ColorValue { get; }

    /// <summary>The 0x05 ImgTex of an image or clip-map surface; 0 for a solid colour.</summary>
    public uint OrigTextureId { get; }

    /// <summary>The 0x04 palette an indexed image is drawn with, or 0 for its own default.</summary>
    public uint OrigPaletteId { get; }

    public float Translucency { get; }
    public float Luminosity { get; }
    public float Diffuse { get; }

    public static SurfaceMaterial Unpack(uint id, ref DatCursor cursor)
    {
        var type = (SurfaceFlags)cursor.UInt32();
        uint color = 0, texture = 0, palette = 0;
        if ((type & (SurfaceFlags.Base1Image | SurfaceFlags.Base1ClipMap)) != 0)
        {
            texture = cursor.UInt32();
            palette = cursor.UInt32();
        }
        else
        {
            color = cursor.UInt32();
        }
        var translucency = cursor.Single();
        var luminosity = cursor.Single();
        var diffuse = cursor.Single();
        return new SurfaceMaterial(id, type, color, texture, palette, translucency, luminosity, diffuse);
    }
}

/// <summary>A 0x04 palette: ARGB colours (0xAARRGGBB), indexed by P8/INDEX16 texels.</summary>
internal sealed class DatPalette : IDatObject<DatPalette>
{
    private DatPalette(uint id, uint[] colors)
    {
        Id = id;
        Colors = colors;
    }

    public uint Id { get; }
    public IReadOnlyList<uint> Colors { get; }

    public static DatPalette Unpack(uint id, ref DatCursor cursor)
    {
        cursor.UInt32(); // object id
        var count = cursor.Count(cursor.Int32(), 4);
        var colors = new uint[count];
        for (var index = 0; index < count; ++index)
        {
            colors[index] = cursor.UInt32();
        }
        return new DatPalette(id, colors);
    }
}

/// <summary>A 0x0F palette set (retail PalSet): palettes a 0..1 shade chooses between.</summary>
internal sealed class PalSet : IDatObject<PalSet>
{
    private PalSet(uint id, uint[] paletteIds)
    {
        Id = id;
        PaletteIds = paletteIds;
    }

    public uint Id { get; }
    public IReadOnlyList<uint> PaletteIds { get; }

    /// <summary>Retail PalSet::GetPaletteID (0x5AD620): [0,1] split into equal bands, 1.0 picking
    /// the last; 0 for an empty set or a shade outside [0,1].</summary>
    public uint GetPaletteId(double shade)
    {
        if (PaletteIds.Count == 0 || double.IsNaN(shade) || shade < 0 || shade > 1)
        {
            return 0;
        }
        return PaletteIds[(int)(uint)Math.Truncate((PaletteIds.Count - 1e-6) * shade)];
    }

    public static PalSet Unpack(uint id, ref DatCursor cursor)
    {
        cursor.UInt32(); // object id
        var count = cursor.Count(cursor.Int32(), 4);
        var ids = new uint[count];
        for (var index = 0; index < count; ++index)
        {
            ids[index] = cursor.UInt32();
        }
        return new PalSet(id, ids);
    }
}
