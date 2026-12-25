using System.Buffers.Binary;
using DatPipe.Dat;

namespace DatPipe;

// How much of a face each skin palette entry colours (partial of <see cref="PreWorldArt"/>, issue #9498).
// A skin palette is a long ramp and a face shows little of its dark end, so the plain mean of a stop is
// darker than the face, and bluer for a set whose shadows are blue (the Viamontian one).
internal static partial class PreWorldArt
{
    /// <summary>The head's part in every playable body, as the CharGen face strips address it.</summary>
    private const int HeadPart = 16;

    /// <summary>Sample points along one edge of a triangle; a face triangle covers a few texels each way.</summary>
    private const int UsageSteps = 24;

    /// <summary>An indexed image: its palette entry per texel, row-major.</summary>
    internal sealed record IndexedTexels(int Width, int Height, IReadOnlyList<int> Entries);

    /// <summary>
    /// The visible weight of each palette entry on the front of a gender's head, wearing its first
    /// hair, eyes, nose and mouth. Empty when the head draws no indexed image.
    /// </summary>
    private static Dictionary<int, double> SkinUsage(DatCharGenSex sex)
    {
        var hair = sex.HairStyleList.FirstOrDefault();
        var eyes = sex.EyeStripList.FirstOrDefault();
        var descriptions = new[]
        {
            sex.BaseObjDesc,
            hair?.ObjDesc,
            hair is { Bald: true } ? eyes?.ObjDescBald : eyes?.ObjDesc,
            sex.NoseStripList.FirstOrDefault()?.ObjDesc,
            sex.MouthStripList.FirstOrDefault()?.ObjDesc,
        };
        var setup = Dats.Portal.Get<DatSetup>(hair is { AlternateSetup: not 0 } ? hair.AlternateSetup : sex.SetupId);
        var headId = setup.Parts[HeadPart];
        var textures = new Dictionary<uint, uint>();
        foreach (var description in descriptions.OfType<DatObjDesc>())
        {
            foreach (var part in description.AnimPartChanges.Where(change => change.PartIndex == HeadPart))
            {
                headId = part.PartId;
            }
            foreach (var texture in description.TextureChanges.Where(change => change.PartIndex == HeadPart))
            {
                textures[texture.OldTexture] = texture.NewTexture;
            }
        }
        var head = Dats.Portal.Get<DatGfxObj>(headId);
        return FrontUsage(head, surface =>
        {
            var texture = Dats.Portal.Get<SurfaceMaterial>(head.Surfaces[surface]).OrigTextureId;
            return texture == 0 ? null : ReadIndexed(textures.GetValueOrDefault(texture, texture));
        });
    }

    private static IndexedTexels? ReadIndexed(uint textureId)
    {
        var image = Dats.FindImage(Dats.FindSurfaceTextureImageId(textureId));
        if (image is not { IsIndexed: true })
        {
            return null;
        }
        var bytesEach = image.Format == PixelFormatId.PFID_P8 ? 1 : 2;
        var entries = new int[image.Width * image.Height];
        for (var texel = 0; texel < entries.Length; ++texel)
        {
            entries[texel] = bytesEach == 1
                ? image.SourceData[texel]
                : BinaryPrimitives.ReadUInt16LittleEndian(image.SourceData.AsSpan(texel * 2));
        }
        return new IndexedTexels(image.Width, image.Height, entries);
    }

    /// <summary>
    /// Each palette entry's share of the area a viewer in front of the mesh sees (a body faces -Y),
    /// with ReadSurface giving a surface's texels or null when it has none. Parts hidden behind others count.
    /// </summary>
    internal static Dictionary<int, double> FrontUsage(DatGfxObj mesh, Func<int, IndexedTexels?> readSurface)
    {
        var usage = new Dictionary<int, double>();
        foreach (var surfacePolygons in mesh.Polygons.Values
            .Where(polygon => polygon.PosSurface >= 0 && polygon.PosUVIndices.Count == polygon.NumPts)
            .GroupBy(polygon => (int)polygon.PosSurface))
        {
            if (readSurface(surfacePolygons.Key) is not { } texels)
            {
                continue;
            }
            foreach (var polygon in surfacePolygons)
            {
                for (var corner = 1; corner + 1 < polygon.NumPts; ++corner)
                {
                    AddTriangle(usage, mesh, polygon, new[] { 0, corner, corner + 1 }, texels);
                }
            }
        }
        return usage;
    }

    private static void AddTriangle(Dictionary<int, double> usage, DatGfxObj mesh, DatPolygon polygon,
        int[] corners, IndexedTexels texels)
    {
        var vertices = corners.Select(corner => mesh.VertexArray.Vertices[(ushort)polygon.VertexIds[corner]]).ToArray();
        if (vertices.Sum(vertex => vertex.Normal.Y) >= 0)
        {
            return;
        }
        var uvs = corners.Select((corner, index) => vertices[index].UVs[polygon.PosUVIndices[corner]]).ToArray();
        var first = vertices[1].Origin - vertices[0].Origin;
        var second = vertices[2].Origin - vertices[0].Origin;
        var seenArea = Math.Abs(first.X * second.Z - first.Z * second.X);
        for (var row = 0; row < UsageSteps; ++row)
        {
            for (var column = 0; column < UsageSteps - row; ++column)
            {
                var toFirst = (row + 1f / 3) / UsageSteps;
                var toSecond = (column + 1f / 3) / UsageSteps;
                var rest = 1 - toFirst - toSecond;
                var x = Texel(rest * uvs[0].U + toFirst * uvs[1].U + toSecond * uvs[2].U, texels.Width);
                var y = Texel(rest * uvs[0].V + toFirst * uvs[1].V + toSecond * uvs[2].V, texels.Height);
                var entry = texels.Entries[y * texels.Width + x];
                usage[entry] = usage.GetValueOrDefault(entry) + seenArea;
            }
        }
    }

    /// <summary>The texel a wrapped texture coordinate falls on.</summary>
    private static int Texel(float coordinate, int size) =>
        Math.Min(size - 1, (int)((coordinate - MathF.Floor(coordinate)) * size));

    /// <summary>A self-test mesh of one upright triangle per entry, each on a surface of its own, read
    /// through the real parsers.</summary>
    private static DatGfxObj TriangleMesh(params (float Size, float NormalY)[] triangles)
    {
        using var vertexBytes = new MemoryStream();
        using var vertices = new BinaryWriter(vertexBytes);
        using var polygonBytes = new MemoryStream();
        using var polygons = new BinaryWriter(polygonBytes);
        vertices.Write(1u); // software vertices
        vertices.Write(3 * triangles.Length);
        for (var index = 0; index < triangles.Length; ++index)
        {
            var (size, normalY) = triangles[index];
            polygons.Write((ushort)index);
            polygons.Write((byte)3);
            polygons.Write((byte)PolygonStippling.None);
            polygons.Write((uint)PolygonSides.Single);
            polygons.Write((short)index);
            polygons.Write((short)-1);
            for (var corner = 0; corner < 3; ++corner)
            {
                var id = (ushort)(3 * index + corner);
                polygons.Write(id);
                vertices.Write(id);
                vertices.Write((ushort)1); // texture coordinates
                foreach (var value in new[] { corner == 1 ? size : 0, 0, corner == 2 ? size : 0, 0, normalY, 0, 0.5f, 0.5f })
                {
                    vertices.Write(value);
                }
            }
            polygons.Write(new byte[3]); // texture coordinate indices
        }
        var vertexCursor = new DatCursor(vertexBytes.ToArray());
        var polygonCursor = new DatCursor(polygonBytes.ToArray());
        return new DatGfxObj(0x01000001, new uint[triangles.Length], DatVertexArray.Unpack(ref vertexCursor),
            DatPolygon.UnpackList(ref polygonCursor, triangles.Length), null);
    }
}
