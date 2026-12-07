using System.Numerics;

namespace DatPipe.Dat;

// The geometry family of DAT objects (issue #3982), read from the retail layouts:
// CGfxObj_Serialize 0x5356B0, CVertexArray_UnPack 0x53CD90, CSWVertex_UnPack 0x53EBB0,
// CPolygon_UnPack 0x539390, BSPTREE_UnPack 0x53A590, BSPNODE_UnPackChild 0x53D4D0 (mirrored by
// BSPNODE_Pack 0x53D1F0), BSPPORTAL_UnPackPortal 0x53E8D0, CSetup_Pack 0x5210A0 (retail's unpack
// reads the same stream), Frame_UnPack 0x535EE0, AnimFrame_UnPack 0x5203F0, CCylSphere_UnPack
// 0x53B6C0, CSphere_UnPack 0x520830, GfxObjDegradeInfo_UnPack 0x51EF10, CEnvironment_UnPack
// 0x531A30 and CCellStruct_UnPack 0x534A40. Which children an internal BSP node carries and the
// leaf records are not in those routines; they are read from the DAT bytes, where every GfxObj and
// Environment record then parses to its exact end.

/// <summary>A position and rotation (retail Frame: origin x,y,z then quaternion w,x,y,z). A class,
/// so a part without a placement frame reads as null.</summary>
internal sealed class DatFrame
{
    public DatFrame(Vector3 origin, Quaternion orientation)
    {
        Origin = origin;
        Orientation = orientation;
    }

    public Vector3 Origin { get; }
    public Quaternion Orientation { get; }

    public static DatFrame Unpack(ref DatCursor cursor)
    {
        var origin = cursor.Vector3();
        var w = cursor.Single();
        var x = cursor.Single();
        var y = cursor.Single();
        var z = cursor.Single();
        return new DatFrame(origin, new Quaternion(x, y, z, w));
    }
}

internal readonly record struct DatSphere(Vector3 Center, float Radius)
{
    public static DatSphere Unpack(ref DatCursor cursor) => new(cursor.Vector3(), cursor.Single());
}

/// <summary>A vertical capsule (retail CCylSphere: low point, radius, height).</summary>
internal readonly record struct DatCylSphere(Vector3 LowPoint, float Radius, float Height)
{
    public static DatCylSphere Unpack(ref DatCursor cursor) =>
        new(cursor.Vector3(), cursor.Single(), cursor.Single());
}

/// <summary>One texture coordinate pair. A class, so a missing UV index reads as null.</summary>
internal sealed class DatUv
{
    public DatUv(float u, float v)
    {
        U = u;
        V = v;
    }

    public float U { get; }
    public float V { get; }
}

/// <summary>One vertex (retail CSWVertex): position, normal and its texture coordinates.</summary>
internal sealed class DatVertex
{
    private DatVertex(ushort id, Vector3 origin, Vector3 normal, DatUv[] uvs)
    {
        Id = id;
        Origin = origin;
        Normal = normal;
        UVs = uvs;
    }

    public ushort Id { get; }
    public Vector3 Origin { get; }
    public Vector3 Normal { get; }
    public IReadOnlyList<DatUv> UVs { get; }

    public static DatVertex Unpack(ref DatCursor cursor)
    {
        var id = cursor.UInt16();
        var uvCount = cursor.UInt16();
        var origin = cursor.Vector3();
        var normal = cursor.Vector3();
        var uvs = new DatUv[cursor.Count(uvCount, 8)];
        for (var index = 0; index < uvCount; ++index)
        {
            uvs[index] = new DatUv(cursor.Single(), cursor.Single());
        }
        return new DatVertex(id, origin, normal, uvs);
    }
}

/// <summary>A mesh's vertices (retail CVertexArray), keyed by vertex id in file order.</summary>
internal sealed class DatVertexArray
{
    private DatVertexArray(uint vertexType, Dictionary<ushort, DatVertex> vertices)
    {
        VertexType = vertexType;
        Vertices = vertices;
    }

    /// <summary>1 for software vertices (CSWVertexType), the only kind the DATs store.</summary>
    public uint VertexType { get; }
    public IReadOnlyDictionary<ushort, DatVertex> Vertices { get; }

    public static DatVertexArray Unpack(ref DatCursor cursor)
    {
        var vertexType = cursor.UInt32();
        var rawCount = cursor.Int32();
        if (vertexType != 1 && rawCount != 0)
        {
            throw new InvalidDataException($"vertex array of unknown type {vertexType}");
        }
        var count = cursor.Count(rawCount, 28);
        var vertices = new Dictionary<ushort, DatVertex>(count);
        if (vertexType == 1)
        {
            for (var index = 0; index < count; ++index)
            {
                var vertex = DatVertex.Unpack(ref cursor);
                vertices[vertex.Id] = vertex;
            }
        }
        return new DatVertexArray(vertexType, vertices);
    }
}

/// <summary>Retail polygon sides type: drawn one-sided, two-sided with the same face data, or
/// two-sided with its own negative-side surface and UVs.</summary>
internal enum PolygonSides : uint
{
    Single = 0,
    Double = 1,
    Both = 2,
}

/// <summary>Retail polygon stippling bits (ac_enums.h).</summary>
[Flags]
internal enum PolygonStippling : byte
{
    None = 0,
    Positive = 1,
    Negative = 2,
    NoPosUVs = 4,
    NoNegUVs = 8,
}

/// <summary>One polygon (retail CPolygon). For <see cref="PolygonSides.Double"/> the negative side
/// repeats the positive surface and UVs, as retail sets them after reading.</summary>
internal sealed class DatPolygon
{
    private DatPolygon(ushort id, PolygonStippling stippling, PolygonSides sides, short posSurface,
        short negSurface, short[] vertexIds, byte[] posUVIndices, byte[] negUVIndices)
    {
        Id = id;
        Stippling = stippling;
        SidesType = sides;
        PosSurface = posSurface;
        NegSurface = negSurface;
        VertexIds = vertexIds;
        PosUVIndices = posUVIndices;
        NegUVIndices = negUVIndices;
    }

    public ushort Id { get; }
    public int NumPts => VertexIds.Count;
    public PolygonStippling Stippling { get; }
    public PolygonSides SidesType { get; }

    /// <summary>Index into the owner's surface list for the positive face.</summary>
    public short PosSurface { get; }
    public short NegSurface { get; }
    public IReadOnlyList<short> VertexIds { get; }
    public IReadOnlyList<byte> PosUVIndices { get; }
    public IReadOnlyList<byte> NegUVIndices { get; }

    public static DatPolygon Unpack(ref DatCursor cursor)
    {
        var id = cursor.UInt16();
        var count = cursor.Byte();
        var stippling = (PolygonStippling)cursor.Byte();
        var sides = (PolygonSides)cursor.UInt32();
        var posSurface = (short)cursor.UInt16();
        var negSurface = (short)cursor.UInt16();
        var vertexIds = new short[cursor.Count(count, 2)];
        for (var index = 0; index < count; ++index)
        {
            vertexIds[index] = (short)cursor.UInt16();
        }
        var posUVs = (stippling & PolygonStippling.NoPosUVs) == 0 ? cursor.Bytes(count) : Array.Empty<byte>();
        var negUVs = sides == PolygonSides.Both && (stippling & PolygonStippling.NoNegUVs) == 0
            ? cursor.Bytes(count)
            : Array.Empty<byte>();
        if (sides == PolygonSides.Double)
        {
            negSurface = posSurface;
            negUVs = posUVs;
        }
        return new DatPolygon(id, stippling, sides, posSurface, negSurface, vertexIds, posUVs, negUVs);
    }

    /// <summary>A polygon list keyed by polygon id, in file order.</summary>
    public static Dictionary<ushort, DatPolygon> UnpackList(ref DatCursor cursor, int count)
    {
        var polygons = new Dictionary<ushort, DatPolygon>(cursor.Count(count, 12));
        for (var index = 0; index < count; ++index)
        {
            var polygon = Unpack(ref cursor);
            polygons[polygon.Id] = polygon;
        }
        return polygons;
    }
}

internal enum BspTreeType
{
    Drawing = 0,
    Physics = 1,
    Cell = 2,
}

/// <summary>A portal reference in a drawing-tree portal node: the polygon and the cell portal.</summary>
internal readonly record struct DatBspPortalRef(short PolygonId, short PortalIndex);

/// <summary>
/// One BSP node (retail BSPNODE / BSPLEAF / BSPPORTAL). Every node starts with a 4-character tag:
/// 'LEAF', 'PORT', or an internal node whose tag says which children follow its splitting plane.
/// Drawing and physics nodes carry a bounding sphere; drawing nodes also list polygon ids. Drawing
/// and cell leaves are a leaf index; physics leaves add a solid flag, sphere and polygon ids.
/// </summary>
internal sealed class DatBspNode
{
    private const uint LeafTag = 0x4C454146; // 'LEAF'
    private const uint PortalTag = 0x504F5254; // 'PORT'

    private DatBspNode(string tag)
    {
        Tag = tag;
    }

    public string Tag { get; }
    public bool IsLeaf => Tag == "LEAF";
    public bool IsPortal => Tag == "PORT";
    public Plane SplittingPlane { get; private set; }
    public DatBspNode? PosNode { get; private set; }
    public DatBspNode? NegNode { get; private set; }
    public DatSphere? Sphere { get; private set; }
    public IReadOnlyList<ushort> InPolys { get; private set; } = Array.Empty<ushort>();
    public IReadOnlyList<DatBspPortalRef> Portals { get; private set; } = Array.Empty<DatBspPortalRef>();
    public int LeafIndex { get; private set; } = -1;
    public bool Solid { get; private set; }

    public static DatBspNode Unpack(ref DatCursor cursor, BspTreeType tree, int depth = 0)
    {
        if (depth > 256)
        {
            throw new InvalidDataException("BSP tree is deeper than any valid tree");
        }
        var raw = cursor.UInt32();
        var node = new DatBspNode(TagText(raw));
        if (raw == LeafTag)
        {
            if (tree == BspTreeType.Cell)
            {
                throw new InvalidDataException("cell BSP leaf: no DAT has one and its layout is unknown");
            }
            node.LeafIndex = cursor.Int32();
            if (tree == BspTreeType.Physics)
            {
                node.Solid = cursor.UInt32() != 0;
                node.Sphere = DatSphere.Unpack(ref cursor);
                node.InPolys = PolygonIds(ref cursor);
            }
            return node;
        }
        node.SplittingPlane = new Plane(cursor.Vector3(), cursor.Single());
        if (raw == PortalTag)
        {
            node.PosNode = Unpack(ref cursor, tree, depth + 1);
            node.NegNode = Unpack(ref cursor, tree, depth + 1);
            if (tree == BspTreeType.Drawing)
            {
                node.Sphere = DatSphere.Unpack(ref cursor);
                var polygonCount = cursor.Count(cursor.Int32(), 2);
                var portalCount = cursor.Count(cursor.Int32(), 4);
                node.InPolys = PolygonIds(ref cursor, polygonCount);
                var portals = new DatBspPortalRef[portalCount];
                for (var index = 0; index < portalCount; ++index)
                {
                    portals[index] = new DatBspPortalRef((short)cursor.UInt16(), (short)cursor.UInt16());
                }
                node.Portals = portals;
            }
            return node;
        }
        var (hasPos, hasNeg) = Children(node.Tag);
        if (hasPos)
        {
            node.PosNode = Unpack(ref cursor, tree, depth + 1);
        }
        if (hasNeg)
        {
            node.NegNode = Unpack(ref cursor, tree, depth + 1);
        }
        if (tree != BspTreeType.Cell)
        {
            node.Sphere = DatSphere.Unpack(ref cursor);
        }
        if (tree == BspTreeType.Drawing)
        {
            node.InPolys = PolygonIds(ref cursor);
        }
        return node;
    }

    // The internal-node tags the DATs use and the children each carries. 'BPOL' (drawing) and
    // 'BPFL' (cell) end a branch with no children.
    private static (bool Pos, bool Neg) Children(string tag) => tag switch
    {
        "BPnN" or "BPIN" => (true, true),
        "BPnn" or "BPIn" => (true, false),
        "BpIN" => (false, true),
        "BpIn" or "BPOL" or "BPFL" => (false, false),
        _ => throw new InvalidDataException($"unknown BSP node tag '{tag}'"),
    };

    private static string TagText(uint raw) => new(new[]
    {
        (char)(raw >> 24), (char)((raw >> 16) & 0xFF), (char)((raw >> 8) & 0xFF), (char)(raw & 0xFF),
    });

    private static ushort[] PolygonIds(ref DatCursor cursor) => PolygonIds(ref cursor, cursor.Int32());

    private static ushort[] PolygonIds(ref DatCursor cursor, int count)
    {
        var ids = new ushort[cursor.Count(count, 2)];
        for (var index = 0; index < count; ++index)
        {
            ids[index] = cursor.UInt16();
        }
        return ids;
    }
}

/// <summary>A 0x01 mesh (retail CGfxObj).</summary>
internal sealed class DatGfxObj : IDatObject<DatGfxObj>
{
    private const uint HasPhysicsFlag = 0x1;
    private const uint HasDrawingFlag = 0x2;
    private const uint HasDegradeFlag = 0x8;

    private DatGfxObj(uint id)
    {
        Id = id;
    }

    /// <summary>A drawable mesh assembled from parsed parts, for the synthetic self-tests.</summary>
    internal DatGfxObj(uint id, IReadOnlyList<uint> surfaces, DatVertexArray vertices,
        IReadOnlyDictionary<ushort, DatPolygon> polygons, DatBspNode? drawingBsp)
        : this(id)
    {
        Flags = HasDrawingFlag;
        Surfaces = surfaces;
        VertexArray = vertices;
        Polygons = polygons;
        DrawingBsp = drawingBsp;
    }

    public uint Id { get; }
    public uint Flags { get; private set; }
    public IReadOnlyList<uint> Surfaces { get; private set; } = Array.Empty<uint>();
    public DatVertexArray VertexArray { get; private set; } = null!;
    public IReadOnlyDictionary<ushort, DatPolygon> PhysicsPolygons { get; private set; } =
        new Dictionary<ushort, DatPolygon>();
    public DatBspNode? PhysicsBsp { get; private set; }
    public Vector3 SortCenter { get; private set; }
    public IReadOnlyDictionary<ushort, DatPolygon> Polygons { get; private set; } =
        new Dictionary<ushort, DatPolygon>();
    public DatBspNode? DrawingBsp { get; private set; }

    /// <summary>The 0x11 degrade info, or 0 when the mesh has none.</summary>
    public uint DidDegrade { get; private set; }

    public static DatGfxObj Unpack(uint id, ref DatCursor cursor)
    {
        cursor.UInt32(); // object id
        var gfx = new DatGfxObj(id) { Flags = cursor.UInt32() };
        var surfaces = new uint[cursor.Count(cursor.PackedUInt32(), 4)];
        for (var index = 0; index < surfaces.Length; ++index)
        {
            surfaces[index] = cursor.UInt32();
        }
        gfx.Surfaces = surfaces;
        gfx.VertexArray = DatVertexArray.Unpack(ref cursor);
        if ((gfx.Flags & HasPhysicsFlag) != 0)
        {
            gfx.PhysicsPolygons = DatPolygon.UnpackList(ref cursor, (int)cursor.PackedUInt32());
            gfx.PhysicsBsp = DatBspNode.Unpack(ref cursor, BspTreeType.Physics);
        }
        gfx.SortCenter = cursor.Vector3();
        if ((gfx.Flags & HasDrawingFlag) != 0)
        {
            gfx.Polygons = DatPolygon.UnpackList(ref cursor, (int)cursor.PackedUInt32());
            gfx.DrawingBsp = DatBspNode.Unpack(ref cursor, BspTreeType.Drawing);
        }
        if ((gfx.Flags & HasDegradeFlag) != 0)
        {
            gfx.DidDegrade = cursor.UInt32();
        }
        return gfx;
    }
}

/// <summary>One cell shape of an environment (retail CCellStruct).</summary>
internal sealed class DatCellStruct
{
    private DatCellStruct(uint id)
    {
        Id = id;
    }

    /// <summary>A shape assembled from parsed parts, for the synthetic self-tests.</summary>
    internal DatCellStruct(uint id, DatVertexArray vertices, IReadOnlyDictionary<ushort, DatPolygon> polygons,
        IReadOnlyList<ushort>? portals = null)
        : this(id)
    {
        VertexArray = vertices;
        Polygons = polygons;
        Portals = portals ?? Array.Empty<ushort>();
    }

    public uint Id { get; }
    public DatVertexArray VertexArray { get; private set; } = null!;
    public IReadOnlyDictionary<ushort, DatPolygon> Polygons { get; private set; } =
        new Dictionary<ushort, DatPolygon>();

    /// <summary>Polygon ids of the shape's portals, in file order.</summary>
    public IReadOnlyList<ushort> Portals { get; private set; } = Array.Empty<ushort>();
    public DatBspNode? CellBsp { get; private set; }
    public IReadOnlyDictionary<ushort, DatPolygon> PhysicsPolygons { get; private set; } =
        new Dictionary<ushort, DatPolygon>();
    public DatBspNode? PhysicsBsp { get; private set; }
    public DatBspNode? DrawingBsp { get; private set; }

    public static DatCellStruct Unpack(ref DatCursor cursor)
    {
        var shape = new DatCellStruct(cursor.UInt32());
        var polygonCount = cursor.Count(cursor.Int32(), 12);
        var physicsCount = cursor.Count(cursor.Int32(), 12);
        var portalCount = cursor.Count(cursor.Int32(), 2);
        shape.VertexArray = DatVertexArray.Unpack(ref cursor);
        shape.Polygons = DatPolygon.UnpackList(ref cursor, polygonCount);
        var portals = new ushort[portalCount];
        for (var index = 0; index < portalCount; ++index)
        {
            portals[index] = cursor.UInt16();
        }
        shape.Portals = portals;
        cursor.Align4();
        shape.CellBsp = DatBspNode.Unpack(ref cursor, BspTreeType.Cell);
        shape.PhysicsPolygons = DatPolygon.UnpackList(ref cursor, physicsCount);
        shape.PhysicsBsp = DatBspNode.Unpack(ref cursor, BspTreeType.Physics);
        if (cursor.UInt32() != 0)
        {
            shape.DrawingBsp = DatBspNode.Unpack(ref cursor, BspTreeType.Drawing);
        }
        cursor.Align4();
        return shape;
    }
}

/// <summary>A 0x0D environment: the cell shapes dungeon and building cells are built from.</summary>
internal sealed class DatEnvironment : IDatObject<DatEnvironment>
{
    internal DatEnvironment(uint id, IReadOnlyDictionary<uint, DatCellStruct> cells)
    {
        Id = id;
        Cells = cells;
    }

    public uint Id { get; }

    /// <summary>Cell shapes keyed by their struct id, in file order.</summary>
    public IReadOnlyDictionary<uint, DatCellStruct> Cells { get; }

    public static DatEnvironment Unpack(uint id, ref DatCursor cursor)
    {
        cursor.UInt32(); // object id
        var count = cursor.Count(cursor.Int32(), 16);
        var cells = new Dictionary<uint, DatCellStruct>(count);
        for (var index = 0; index < count; ++index)
        {
            var shape = DatCellStruct.Unpack(ref cursor);
            cells[shape.Id] = shape;
        }
        return new DatEnvironment(id, cells);
    }
}

/// <summary>One level of detail in a 0x11 degrade table.</summary>
internal readonly record struct DatDegrade(uint GfxObjId, uint DegradeMode, float MinDist, float IdealDist,
    float MaxDist);

/// <summary>A 0x11 degrade table (retail GfxObjDegradeInfo): the meshes a part swaps by distance.</summary>
internal sealed class DatDegradeInfo : IDatObject<DatDegradeInfo>
{
    private DatDegradeInfo(uint id, DatDegrade[] degrades)
    {
        Id = id;
        Degrades = degrades;
    }

    public uint Id { get; }
    public IReadOnlyList<DatDegrade> Degrades { get; }

    public static DatDegradeInfo Unpack(uint id, ref DatCursor cursor)
    {
        cursor.UInt32(); // object id
        var degrades = new DatDegrade[cursor.Count(cursor.Int32(), 20)];
        for (var index = 0; index < degrades.Length; ++index)
        {
            degrades[index] = new DatDegrade(cursor.UInt32(), cursor.UInt32(), cursor.Single(),
                cursor.Single(), cursor.Single());
        }
        return new DatDegradeInfo(id, degrades);
    }
}

/// <summary>A part-attached point: the part and its frame (retail LocationType).</summary>
internal readonly record struct DatLocation(int PartId, DatFrame Frame);

/// <summary>A light a setup carries (retail LIGHTINFO). Color is 0xFFRRGGBB.</summary>
internal readonly record struct DatLight(DatFrame ViewerSpaceLocation, uint Color, float Intensity, float Falloff,
    float ConeAngle);

/// <summary>A 0x02 object setup (retail CSetup): its parts, placements, collision and defaults.</summary>
internal sealed class DatSetup : IDatObject<DatSetup>
{
    private const uint HasParentFlag = 0x1;
    private const uint HasDefaultScaleFlag = 0x2;

    private DatSetup(uint id)
    {
        Id = id;
    }

    public uint Id { get; }
    public uint Flags { get; private set; }
    public IReadOnlyList<uint> Parts { get; private set; } = Array.Empty<uint>();

    /// <summary>Whether the setup collides by its parts' physics BSPs (flag 0x8) rather than by
    /// its spheres and cylinders.</summary>
    public bool HasPhysicsBsp => (Flags & 0x8) != 0;

    /// <summary>Flag 0x4: the object may turn freely.</summary>
    public bool AllowFreeHeading => (Flags & 0x4) != 0;

    /// <summary>Each part's parent part index; empty when the setup stores none.</summary>
    public IReadOnlyList<uint> ParentIndex { get; private set; } = Array.Empty<uint>();

    /// <summary>Each part's scale; empty when the setup stores none.</summary>
    public IReadOnlyList<Vector3> DefaultScale { get; private set; } = Array.Empty<Vector3>();
    public IReadOnlyDictionary<int, DatLocation> HoldingLocations { get; private set; } = null!;
    public IReadOnlyDictionary<int, DatLocation> ConnectionPoints { get; private set; } = null!;

    /// <summary>Per placement key, one frame per part, in file order.</summary>
    public IReadOnlyDictionary<int, IReadOnlyList<DatFrame>> PlacementFrames { get; private set; } = null!;
    public IReadOnlyList<DatCylSphere> CylSpheres { get; private set; } = Array.Empty<DatCylSphere>();
    public IReadOnlyList<DatSphere> Spheres { get; private set; } = Array.Empty<DatSphere>();
    public float Height { get; private set; }
    public float Radius { get; private set; }
    public float StepUpHeight { get; private set; }
    public float StepDownHeight { get; private set; }
    public DatSphere SortingSphere { get; private set; }
    public DatSphere SelectionSphere { get; private set; }
    public IReadOnlyDictionary<int, DatLight> Lights { get; private set; } = null!;
    public uint DefaultAnimation { get; private set; }
    public uint DefaultScript { get; private set; }
    public uint DefaultMotionTable { get; private set; }
    public uint DefaultSoundTable { get; private set; }
    public uint DefaultScriptTable { get; private set; }

    public static DatSetup Unpack(uint id, ref DatCursor cursor)
    {
        cursor.UInt32(); // object id
        var setup = new DatSetup(id) { Flags = cursor.UInt32() };
        // Each part takes its id, plus a parent index and a scale when the flags say they follow.
        var partBytes = 4 + ((setup.Flags & HasParentFlag) != 0 ? 4 : 0) + ((setup.Flags & HasDefaultScaleFlag) != 0 ? 12 : 0);
        var partCount = cursor.Count(cursor.Int32(), partBytes);
        var parts = new uint[partCount];
        for (var index = 0; index < partCount; ++index)
        {
            parts[index] = cursor.UInt32();
        }
        setup.Parts = parts;
        if ((setup.Flags & HasParentFlag) != 0)
        {
            var parents = new uint[partCount];
            for (var index = 0; index < partCount; ++index)
            {
                parents[index] = cursor.UInt32();
            }
            setup.ParentIndex = parents;
        }
        if ((setup.Flags & HasDefaultScaleFlag) != 0)
        {
            var scales = new Vector3[partCount];
            for (var index = 0; index < partCount; ++index)
            {
                scales[index] = cursor.Vector3();
            }
            setup.DefaultScale = scales;
        }
        setup.HoldingLocations = Locations(ref cursor);
        setup.ConnectionPoints = Locations(ref cursor);
        var placementCount = cursor.Count(cursor.Int32(), 8 + 28 * partCount);
        var placements = new Dictionary<int, IReadOnlyList<DatFrame>>(placementCount);
        for (var index = 0; index < placementCount; ++index)
        {
            var key = cursor.Int32();
            var frames = new DatFrame[partCount];
            for (var part = 0; part < partCount; ++part)
            {
                frames[part] = DatFrame.Unpack(ref cursor);
            }
            if (cursor.UInt32() != 0)
            {
                throw new InvalidDataException("setup placement frame carries animation hooks");
            }
            placements[key] = frames;
        }
        setup.PlacementFrames = placements;
        var cylSpheres = new DatCylSphere[cursor.Count(cursor.Int32(), 20)];
        for (var index = 0; index < cylSpheres.Length; ++index)
        {
            cylSpheres[index] = DatCylSphere.Unpack(ref cursor);
        }
        setup.CylSpheres = cylSpheres;
        var spheres = new DatSphere[cursor.Count(cursor.Int32(), 16)];
        for (var index = 0; index < spheres.Length; ++index)
        {
            spheres[index] = DatSphere.Unpack(ref cursor);
        }
        setup.Spheres = spheres;
        setup.Height = cursor.Single();
        setup.Radius = cursor.Single();
        setup.StepUpHeight = cursor.Single();
        setup.StepDownHeight = cursor.Single();
        setup.SortingSphere = DatSphere.Unpack(ref cursor);
        setup.SelectionSphere = DatSphere.Unpack(ref cursor);
        var lightCount = cursor.Count(cursor.Int32(), 48);
        var lights = new Dictionary<int, DatLight>(lightCount);
        for (var index = 0; index < lightCount; ++index)
        {
            var key = cursor.Int32();
            lights[key] = new DatLight(DatFrame.Unpack(ref cursor), cursor.UInt32(), cursor.Single(),
                cursor.Single(), cursor.Single());
        }
        setup.Lights = lights;
        setup.DefaultAnimation = cursor.UInt32();
        setup.DefaultScript = cursor.UInt32();
        setup.DefaultMotionTable = cursor.UInt32();
        setup.DefaultSoundTable = cursor.UInt32();
        setup.DefaultScriptTable = cursor.UInt32();
        cursor.Align4();
        return setup;
    }

    private static Dictionary<int, DatLocation> Locations(ref DatCursor cursor)
    {
        var count = cursor.Count(cursor.Int32(), 36);
        var locations = new Dictionary<int, DatLocation>(count);
        for (var index = 0; index < count; ++index)
        {
            var key = cursor.Int32();
            locations[key] = new DatLocation(cursor.Int32(), DatFrame.Unpack(ref cursor));
        }
        return locations;
    }
}
