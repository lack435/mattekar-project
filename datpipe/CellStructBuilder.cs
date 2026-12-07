using System.Numerics;
using DatPipe.Dat;

namespace DatPipe;

// A synthetic cell structure for the geometry self-tests: polygons on a vertex list, written as a retail
// CCellStruct record and read back through DatCellStruct, so extraction runs without retail DATs.
internal sealed class CellStructBuilder
{
    private const float Height = 3f;

    public readonly List<Vector3> Vertices = new();
    public readonly List<(int[] Ids, bool Portal, short Surface, short Back)> Polygons = new();

    // A polygon whose winding normal (its positive face's front) points along Front. Back >= 0
    // also draws the negative face with that surface.
    public void Add(Vector3[] points, Vector3 front, bool portal = false, short surface = 0, short back = -1)
    {
        var normal = Vector3.Cross(points[1] - points[0], points[2] - points[0]);
        if (Vector3.Dot(normal, front) < 0) points = points.Reverse().ToArray();
        var ids = new int[points.Length];
        for (int i = 0; i < points.Length; i++)
        {
            ids[i] = Vertices.Count;
            Vertices.Add(points[i]);
        }
        Polygons.Add((ids, portal, surface, back));
    }

    // A wall standing on the floor; its positive face looks into the room unless PositiveOutside.
    public void Wall(Vector2 a, Vector2 b, Vector2 inward, float lean = 0f, short surface = 0, short back = -1,
        bool positiveOutside = false)
    {
        var shift = inward * lean * Height;
        var front = new Vector3(inward, -lean);
        Add(new[] { new Vector3(a, 0), new Vector3(b, 0), new Vector3(b + shift, Height), new Vector3(a + shift, Height) },
            positiveOutside ? -front : front, surface: surface, back: back);
    }

    // The shape as a retail CCellStruct record, read back through DatCellStruct: one-node cell and
    // physics trees, no drawing tree. dropPortal leaves that portal (by order) off the portal list;
    // extraPortals lists more polygon ids as portals.
    public DatCellStruct Build(int dropPortal = -1, IEnumerable<ushort>? extraPortals = null)
    {
        using var bytes = new MemoryStream();
        using var writer = new BinaryWriter(bytes);
        var portals = Enumerable.Range(0, Polygons.Count).Where(id => Polygons[id].Portal)
            .Where((_, order) => order != dropPortal).Select(id => (ushort)id)
            .Concat(extraPortals ?? Enumerable.Empty<ushort>()).ToArray();
        writer.Write(0u); // struct id
        writer.Write((uint)Polygons.Count);
        writer.Write(0u); // physics polygons
        writer.Write((uint)portals.Length);
        writer.Write(1); // CVertexArray.VertexType
        writer.Write((uint)Vertices.Count);
        for (int i = 0; i < Vertices.Count; i++)
        {
            writer.Write((ushort)i);
            writer.Write((ushort)0); // no UVs
            writer.Write(Vertices[i].X); writer.Write(Vertices[i].Y); writer.Write(Vertices[i].Z);
            writer.Write(0f); writer.Write(0f); writer.Write(1f);
        }
        for (ushort id = 0; id < Polygons.Count; id++)
        {
            var (ids, portal, surface, back) = Polygons[id];
            writer.Write(id);
            writer.Write((byte)ids.Length);
            writer.Write((byte)(portal ? PolygonStippling.NoPosUVs : PolygonStippling.None));
            writer.Write((int)(back >= 0 ? PolygonSides.Both : PolygonSides.Single));
            writer.Write(surface);
            writer.Write(back >= 0 ? back : (short)0);
            foreach (var vertex in ids) writer.Write((short)vertex);
            if (!portal) foreach (var _ in ids) writer.Write((byte)0);
            if (back >= 0) foreach (var _ in ids) writer.Write((byte)0);
        }
        foreach (var portal in portals) writer.Write(portal);
        while (bytes.Length % 4 != 0) writer.Write((byte)0);
        // A tag is a little-endian dword whose high byte is its first character.
        writer.Write(System.Text.Encoding.ASCII.GetBytes("LFPB")); // cell tree: one 'BPFL' node
        writer.Write(0f); writer.Write(0f); writer.Write(1f); writer.Write(0f);
        writer.Write(System.Text.Encoding.ASCII.GetBytes("FAEL")); // physics tree: one leaf
        writer.Write(0); writer.Write(0); writer.Write(0f); writer.Write(0f); writer.Write(0f); writer.Write(0f);
        writer.Write(0); // no physics polygons in the leaf
        writer.Write(0); // no drawing tree
        var cursor = new DatCursor(bytes.ToArray());
        return DatCellStruct.Unpack(ref cursor);
    }
}
