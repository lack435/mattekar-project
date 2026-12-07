namespace DatPipe.Dat;

// The cell-DAT family (issue #3982), read from the retail layouts: CLandBlock_UnPack 0x530050 with
// CLandBlockStruct_UnPack 0x532D10, CLandBlockInfo_UnPack 0x52F900, CBldPortal_UnPack 0x53C9A0,
// CEnvCell_UnPack 0x52E0D0 and CCellPortal_UnPack 0x53C810. Every record leads with its own id.
// Cell ids stored as u16 are kept as stored: the record's own landblock (id & 0xFFFF0000) is their
// implied high half, which retail adds on load.

/// <summary>A landblock's terrain (cell-DAT id 0xXXYYFFFF): 9 x 9 terrain words and heights.</summary>
internal sealed class DatLandblock : IDatObject<DatLandblock>
{
    public const int VertexCount = 81;

    private DatLandblock(uint id, bool hasObjects, ushort[] terrain, byte[] height)
    {
        Id = id;
        HasObjects = hasObjects;
        Terrain = terrain;
        Height = height;
    }

    public uint Id { get; }

    /// <summary>Whether the landblock has a 0xXXYYFFFE info record (objects, buildings).</summary>
    public bool HasObjects { get; }

    /// <summary>A terrain word's road bits (0-1): nonzero on a road (CLandBlock::on_road 0x530D30).</summary>
    public static int Road(ushort terrain) => terrain & 0x3;

    /// <summary>A terrain word's terrain type (bits 2-6, CLandBlock::get_terrain 0x5308B0).</summary>
    public static int TerrainType(ushort terrain) => (terrain >> 2) & 0x1F;

    /// <summary>A terrain word's scene slot (bits 11-15, CLandBlock::get_land_scenes 0x5311A0).</summary>
    public static int Scenery(ushort terrain) => terrain >> 11;

    /// <summary>The raw terrain words, column-major (index = 9 * x + y) as stored.</summary>
    public IReadOnlyList<ushort> Terrain { get; }

    /// <summary>Indices into the region's land height table.</summary>
    public IReadOnlyList<byte> Height { get; }

    public static DatLandblock Unpack(uint id, ref DatCursor cursor)
    {
        cursor.UInt32(); // object id
        var hasObjects = cursor.UInt32() != 0;
        var terrain = new ushort[VertexCount];
        for (var index = 0; index < VertexCount; ++index)
        {
            terrain[index] = cursor.UInt16();
        }
        var height = cursor.Bytes(VertexCount);
        cursor.Align4();
        return new DatLandblock(id, hasObjects, terrain, height);
    }
}

/// <summary>A placed object: its id and frame (retail stab).</summary>
internal sealed class DatStab
{
    public DatStab(uint id, DatFrame frame)
    {
        Id = id;
        Frame = frame;
    }

    public uint Id { get; }
    public DatFrame Frame { get; }

    public static DatStab Unpack(ref DatCursor cursor) => new(cursor.UInt32(), DatFrame.Unpack(ref cursor));
}

/// <summary>A building's portal into its cells (retail CBldPortal).</summary>
internal sealed class DatBuildingPortal
{
    private DatBuildingPortal(ushort flags, ushort otherCellId, ushort otherPortalId, ushort[] stabList)
    {
        Flags = flags;
        OtherCellId = otherCellId;
        OtherPortalId = otherPortalId;
        StabList = stabList;
    }

    public ushort Flags { get; }
    public bool ExactMatch => (Flags & 0x1) != 0;

    /// <summary>Retail portal_side: flag bit 0x2 set means side 0.</summary>
    public bool PortalSide => (Flags & 0x2) == 0;

    /// <summary>The low half of the cell the portal opens into (same landblock).</summary>
    public ushort OtherCellId { get; }
    /// <summary>The portal's index in the other cell, as stored (retail sign-extends it: 0xFFFF is -1).</summary>
    public ushort OtherPortalId { get; }

    /// <summary>Low halves of the cells this portal makes visible (same landblock).</summary>
    public IReadOnlyList<ushort> StabList { get; }

    public static DatBuildingPortal Unpack(ref DatCursor cursor)
    {
        var flags = cursor.UInt16();
        var otherCell = cursor.UInt16();
        var otherPortal = cursor.UInt16();
        var count = cursor.UInt16();
        var stabs = new ushort[count];
        for (var index = 0; index < count; ++index)
        {
            stabs[index] = cursor.UInt16();
        }
        cursor.Align4();
        return new DatBuildingPortal(flags, otherCell, otherPortal, stabs);
    }
}

/// <summary>A building on a landblock (retail BuildInfo).</summary>
internal sealed class DatBuilding
{
    private DatBuilding(uint modelId, DatFrame frame, uint numLeaves, DatBuildingPortal[] portals)
    {
        ModelId = modelId;
        Frame = frame;
        NumLeaves = numLeaves;
        Portals = portals;
    }

    public uint ModelId { get; }
    public DatFrame Frame { get; }
    public uint NumLeaves { get; }
    public IReadOnlyList<DatBuildingPortal> Portals { get; }

    public static DatBuilding Unpack(ref DatCursor cursor)
    {
        var model = cursor.UInt32();
        var frame = DatFrame.Unpack(ref cursor);
        var leaves = cursor.UInt32();
        var portals = new DatBuildingPortal[cursor.Count(cursor.Int32(), 4)];
        for (var index = 0; index < portals.Length; ++index)
        {
            portals[index] = DatBuildingPortal.Unpack(ref cursor);
        }
        return new DatBuilding(model, frame, leaves, portals);
    }
}

/// <summary>A landblock's objects and buildings (cell-DAT id 0xXXYYFFFE, retail CLandBlockInfo).</summary>
internal sealed class DatLandblockInfo : IDatObject<DatLandblockInfo>
{
    private DatLandblockInfo(uint id, uint numCells, DatStab[] objects, DatBuilding[] buildings,
        Dictionary<uint, uint> restrictions)
    {
        Id = id;
        NumCells = numCells;
        Objects = objects;
        Buildings = buildings;
        RestrictionTable = restrictions;
    }

    public uint Id { get; }

    /// <summary>The number of EnvCells (0xXXYY0100 upward) the landblock has.</summary>
    public uint NumCells { get; }
    public IReadOnlyList<DatStab> Objects { get; }
    public IReadOnlyList<DatBuilding> Buildings { get; }
    public IReadOnlyDictionary<uint, uint> RestrictionTable { get; }

    public static DatLandblockInfo Unpack(uint id, ref DatCursor cursor)
    {
        cursor.UInt32(); // object id
        var numCells = cursor.UInt32();
        var objects = new DatStab[cursor.Count(cursor.Int32(), 4)];
        for (var index = 0; index < objects.Length; ++index)
        {
            objects[index] = DatStab.Unpack(ref cursor);
        }
        var packed = cursor.UInt32();
        var buildings = new DatBuilding[packed & 0xFFFF];
        for (var index = 0; index < buildings.Length; ++index)
        {
            buildings[index] = DatBuilding.Unpack(ref cursor);
        }
        var restrictions = new Dictionary<uint, uint>();
        if ((packed & 0x10000) != 0)
        {
            // PackableHashTable<uint, uint>: entry count (low 16 bits), bucket count (high 16 bits).
            var count = (int)(cursor.UInt32() & 0xFFFF);
            for (var index = 0; index < count; ++index)
            {
                var key = cursor.UInt32();
                restrictions[key] = cursor.UInt32();
            }
        }
        return new DatLandblockInfo(id, numCells, objects, buildings, restrictions);
    }
}

/// <summary>A dungeon or building cell's portal (retail CCellPortal).</summary>
internal sealed class DatCellPortal
{
    private DatCellPortal(ushort flags, ushort polygonId, ushort otherCellId, ushort otherPortalId)
    {
        Flags = flags;
        PolygonId = polygonId;
        OtherCellId = otherCellId;
        OtherPortalId = otherPortalId;
    }

    public ushort Flags { get; }
    public bool ExactMatch => (Flags & 0x1) != 0;

    /// <summary>Retail portal_side: flag bit 0x2 set means side 0.</summary>
    public bool PortalSide => (Flags & 0x2) == 0;

    /// <summary>The portal polygon in the cell's shape.</summary>
    public ushort PolygonId { get; }

    /// <summary>The low half of the cell on the other side (same landblock), as stored. Flag 0x4 marks
    /// a portal to the outside, whose stored value retail ignores.</summary>
    public ushort OtherCellId { get; }
    /// <summary>The portal's index in the other cell, as stored (retail sign-extends it: 0xFFFF is -1).</summary>
    public ushort OtherPortalId { get; }

    public static DatCellPortal Unpack(ref DatCursor cursor) =>
        new(cursor.UInt16(), cursor.UInt16(), cursor.UInt16(), cursor.UInt16());
}

/// <summary>A dungeon or building interior cell (cell-DAT id 0xXXYY0100 upward, retail CEnvCell).</summary>
internal sealed class DatEnvCell : IDatObject<DatEnvCell>
{
    private const uint SeenOutsideFlag = 0x1;
    private const uint HasStaticsFlag = 0x2;
    private const uint HasRestrictionFlag = 0x8;

    private DatEnvCell(uint id)
    {
        Id = id;
    }

    public uint Id { get; }
    public uint Flags { get; private set; }
    public bool SeenOutside => (Flags & SeenOutsideFlag) != 0;

    /// <summary>Full 0x08 surface ids, indexed by the shape's polygon surface slots.</summary>
    public IReadOnlyList<uint> Surfaces { get; private set; } = Array.Empty<uint>();

    /// <summary>The full 0x0D environment id.</summary>
    public uint EnvironmentId { get; private set; }

    /// <summary>The cell shape's key in the environment.</summary>
    public ushort CellStructure { get; private set; }
    public DatFrame Position { get; private set; } = null!;
    public IReadOnlyList<DatCellPortal> CellPortals { get; private set; } = Array.Empty<DatCellPortal>();

    /// <summary>Low halves of the cells visible from this one (same landblock).</summary>
    public IReadOnlyList<ushort> VisibleCells { get; private set; } = Array.Empty<ushort>();
    public IReadOnlyList<DatStab> StaticObjects { get; private set; } = Array.Empty<DatStab>();
    public uint RestrictionObj { get; private set; }

    public static DatEnvCell Unpack(uint id, ref DatCursor cursor)
    {
        cursor.UInt32(); // object id
        var cell = new DatEnvCell(id) { Flags = cursor.UInt32() };
        cursor.UInt32(); // the cell id again
        var surfaceCount = cursor.Byte();
        var portalCount = cursor.Byte();
        var visibleCount = cursor.UInt16();
        var surfaces = new uint[surfaceCount];
        for (var index = 0; index < surfaceCount; ++index)
        {
            surfaces[index] = 0x08000000u | cursor.UInt16();
        }
        cell.Surfaces = surfaces;
        cell.EnvironmentId = 0x0D000000u | cursor.UInt16();
        cell.CellStructure = cursor.UInt16();
        cell.Position = DatFrame.Unpack(ref cursor);
        var portals = new DatCellPortal[portalCount];
        for (var index = 0; index < portalCount; ++index)
        {
            portals[index] = DatCellPortal.Unpack(ref cursor);
        }
        cell.CellPortals = portals;
        var visible = new ushort[visibleCount];
        for (var index = 0; index < visibleCount; ++index)
        {
            visible[index] = cursor.UInt16();
        }
        cell.VisibleCells = visible;
        if ((cell.Flags & HasStaticsFlag) != 0)
        {
            var statics = new DatStab[cursor.Count(cursor.Int32(), 4)];
            for (var index = 0; index < statics.Length; ++index)
            {
                statics[index] = DatStab.Unpack(ref cursor);
            }
            cell.StaticObjects = statics;
        }
        if ((cell.Flags & HasRestrictionFlag) != 0)
        {
            cell.RestrictionObj = cursor.UInt32();
        }
        return cell;
    }
}
