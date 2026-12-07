using System.Numerics;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Procedural scenery (trees, bushes, rocks, ground clutter) -- generated, not placed. The client derives it
/// per landblock vertex from the region's terrain scene tables and integer hashes of the global vertex
/// coordinates, so it is in neither LandblockInfo nor the bridge object table. This replays the client's
/// CLandBlock::get_land_scenes (0x5311A0) so placement matches it:
///   - each of the 9x9 vertices picks one Scene of its terrain type's scene type (the vertex's scenery bits);
///   - each ObjectDesc of that scene survives a frequency draw, is displaced and quarter-turned about the
///     vertex (ObjectDesc::Place 0x5A6CC0), and is dropped when it leaves the block, lands on a road
///     (CLandBlock::on_road 0x530D30), in a land cell that holds a building, or on a slope outside its range;
///   - a survivor stands on the terrain triangle under it (the client's CLandCell::find_terrain_poly 0x533A30
///     and Plane::set_height 0x52FD90, evaluated here on datpipe's heightmesh), takes its frame
///     (ObjectDesc::GetObjFrame / ObjAlign) and its scale (ObjectDesc::ScaleObj 0x52FE00).
///
/// Every hash is 32-bit wrapping unsigned arithmetic, as the client's IMUL/ADD are. A draw maps its hash to
/// [0,1) in double precision (the client's x87 runs at 53-bit precision) by its float 2^-32 constant. Here
/// that constant is the double literal 2.3283064e-10, a hair below 2^-32: datpipe's published placements
/// were built with it, and the exact 2^-32 moves a sizeable share of them by an ulp.
///
/// Output is the same per-landblock placement shape as buildings (model id + landblock-local frame),
/// plus a per-object scale, so it flows through the existing landblock_objects.json -> UE scene-actor path.
/// </summary>
internal static class SceneryGen
{
    private const int VertexDim = 9;          // terrain vertices per landblock side
    private const int CellDim = 8;            // land cells per landblock side
    private const float CellLength = 24f;     // metres per land cell side
    private const float BlockLength = 192f;   // metres per landblock side
    private const float RoadWidth = 5f;       // on_road's distance from a road vertex's cell edges
    private const double HashScale = 2.3283064e-10; // the client's float 2^-32 draw scale, as a double literal

    // Draw salts: the object's index plus each routine's constant (the quarter turn takes no index).
    private const uint FrequencySalt = 0x5B67;    // get_land_scenes' keep draw
    private const uint DisplaceXSalt = 0xB2CD;    // ObjectDesc::Place, x displacement
    private const uint DisplaceYSalt = 0x11C0F;   // ObjectDesc::Place, y displacement
    private const uint QuarterTurnSalt = 0xE7EB;  // ObjectDesc::Place, quarter turn: retail's folded form
                                                  // y*0x6C1AC587 - (y*0x6F7BD965 + 0x421BE3BD)*x - 0x17FCEDFD
    private const uint RotationSalt = 0xF697;     // ObjectDesc::GetObjFrame, max_rot heading
    private const uint ScaleSalt = 0x7F51;        // ObjectDesc::ScaleObj exponent

    public sealed class Placement
    {
        public uint ModelId;
        public Vector3 Pos;     // landblock-local meters (AC frame, same as buildings/stabs)
        public Quaternion Rotation = Quaternion.Identity; // landblock-local AC frame orientation
        public float HeadingDeg; // clockwise compass heading of Rotation's +Y (forward) axis, degrees
        public float Scale = 1.0f;
    }

    /// <summary>Generate one landblock's scenery.</summary>
    public static List<Placement> Generate(uint lbWord, DatRegion region) => Generate(lbWord, region, null);

    /// <summary>Generate one landblock's scenery, reading Scenes from sceneCache when it holds them.</summary>
    internal static List<Placement> Generate(
        uint lbWord,
        DatRegion region,
        IReadOnlyDictionary<uint, DatScene>? sceneCache)
    {
        var placements = new List<Placement>();
        uint landId = (lbWord << 16) | 0xFFFF;
        if (!Dats.Cell!.Contains(landId)) return placements;
        DatLandblock land = Dats.Cell!.Get<DatLandblock>(landId);
        if (land.Terrain.Count < VertexDim * VertexDim) return placements;

        int lbX = (int)(lbWord >> 8) & 0xFF;
        int lbY = (int)lbWord & 0xFF;
        // LScape::get_all sets block_coord to the landblock coordinate * 8: the block's first global vertex.
        uint firstX = (uint)lbX * CellDim;
        uint firstY = (uint)lbY * CellDim;
        IReadOnlyList<float> heightTable = region.LandHeightTable;
        bool[]? buildingCells = null;

        // get_land_scenes walks the vertices x-major, then each scene's objects in order.
        for (int vertexX = 0; vertexX < VertexDim; vertexX++)
        {
            for (int vertexY = 0; vertexY < VertexDim; vertexY++)
            {
                uint globalX = firstX + (uint)vertexX;
                uint globalY = firstY + (uint)vertexY;
                ushort terrain = land.Terrain[vertexX * VertexDim + vertexY];
                DatScene? scene = LoadScene(PickScene(region, terrain, globalX, globalY), sceneCache);
                if (scene is null) continue;

                for (int index = 0; index < scene.Objects.Count; index++)
                {
                    DatSceneObject obj = scene.Objects[index];
                    uint k = (uint)index;
                    // The frequency draw keeps an object while it falls below freq; a weenie object is the
                    // server's to create, never the landscape's.
                    if (!(Draw(globalX, globalY, k + FrequencySalt) < obj.Freq) || obj.WeenieObj != 0) continue;

                    Vector3 point = Place(obj, globalX, globalY, k);
                    point.X = (float)(vertexX * (double)CellLength + point.X);
                    point.Y = (float)(vertexY * (double)CellLength + point.Y);
                    if (!(point.X >= 0f && point.Y >= 0f && point.X < BlockLength && point.Y < BlockLength)) continue;
                    if (OnRoad(land, point)) continue;

                    int cellX = (int)Math.Floor(point.X / (double)CellLength);
                    int cellY = (int)Math.Floor(point.Y / (double)CellLength);
                    buildingCells ??= BuildingCells(lbWord);
                    if (buildingCells[cellX * CellDim + cellY]) continue;

                    if (!HeightNormalAt(land, heightTable, lbX, lbY, point.X, point.Y, out float height, out Vector3 normal))
                        continue;
                    // ObjectDesc::CheckSlope (0x52FDD0): the polygon normal's z lies in [min_slope, max_slope].
                    if (!(obj.MinSlope <= normal.Z && normal.Z <= obj.MaxSlope)) continue;
                    point.Z = height;

                    float drawnHeading = obj.MaxRotation > 0f
                        ? (float)(Draw(globalX, globalY, k + RotationSalt) * obj.MaxRotation)
                        : 0f;
                    Quaternion rotation = ObjectRotation(obj.BaseLoc.Orientation, obj.Align, obj.MaxRotation,
                        drawnHeading, normal);
                    placements.Add(new Placement
                    {
                        ModelId = obj.ObjectId,
                        Pos = point,
                        Rotation = rotation,
                        HeadingDeg = CompassHeadingDeg(Vector3.Transform(Vector3.UnitY, rotation)),
                        Scale = ScaleObj(obj, globalX, globalY, k),
                    });
                }
            }
        }
        return placements;
    }

    /// <summary>get_land_scenes' scene pick for one vertex, through CRegionDesc::NumSceneType (0x4FF3E0),
    /// SceneCount (0x4FF3F0) and GetScene (0x4FF570): the terrain type (bits 2-6) and scenery slot (bits
    /// 11-15) name a scene type, and a vertex hash picks one of its scenes. 0 when there is none.</summary>
    private static uint PickScene(DatRegion region, ushort terrain, uint globalX, uint globalY)
    {
        int terrainType = (terrain >> 2) & 0x1F;
        int sceneSlot = terrain >> 11;
        if (terrainType >= region.TerrainTypes.Count) return 0;
        var slots = region.TerrainTypes[terrainType].SceneTypes;
        if (sceneSlot >= slots.Count) return 0;
        uint sceneTypeIndex = slots[sceneSlot];
        if (sceneTypeIndex >= (uint)region.SceneTypes.Count) return 0;
        var scenes = region.SceneTypes[(int)sceneTypeIndex].Scenes;
        int count = scenes.Count;
        if (count == 0) return 0;

        int pick = 0;
        if (count != 1)
        {
            uint hash = unchecked((globalX * 0x2A7F2B89u + 0x6C1AC587u) * globalY - globalX * 0x421BE3BDu + 0x7F8CDA01u);
            pick = (int)Math.Floor(hash * HashScale * count);
            if (pick >= count) pick = 0;
        }
        return scenes[pick];
    }

    private static DatScene? LoadScene(uint sceneId, IReadOnlyDictionary<uint, DatScene>? sceneCache)
    {
        if (sceneId == 0) return null;
        if (sceneCache is not null && sceneCache.TryGetValue(sceneId, out DatScene? cached)) return cached;
        if (!Dats.Portal.Contains(sceneId)) return null;
        return Dats.Portal.Get<DatScene>(sceneId);
    }

    // ---- ObjectDesc draws (Place 0x5A6CC0, GetObjFrame 0x5A6E60, ScaleObj 0x52FE00) ----

    /// <summary>The per-object draw the ObjectDesc routines share: a hash of the global vertex (x, y) and a
    /// salt (the object's index plus a routine-specific constant), mapped to [0,1).</summary>
    private static double Draw(uint x, uint y, uint salt) =>
        unchecked(y * 0x6C1AC587u - (x * y * 0x5111BFEFu + 0x70892FB7u) * salt - x * 0x421BE3BDu) * HashScale;

    /// <summary>ObjectDesc::Place (0x5A6CC0): BaseLoc's origin, displaced by up to displace_x / displace_y, then
    /// turned about the vertex by a quarter-turn draw.</summary>
    private static Vector3 Place(DatSceneObject obj, uint x, uint y, uint k)
    {
        Vector3 origin = obj.BaseLoc.Origin;
        float alongX = obj.DisplaceX <= 0f
            ? origin.X
            : (float)(Draw(x, y, k + DisplaceXSalt) * obj.DisplaceX + origin.X);
        float alongY = obj.DisplaceY <= 0f
            ? origin.Y
            : (float)(Draw(x, y, k + DisplaceYSalt) * obj.DisplaceY + origin.Y);
        // The quarter turn hashes the vertex alone, with no object index.
        double turn = Draw(x, y, QuarterTurnSalt);
        if (turn < 0.25) return new Vector3(alongX, alongY, origin.Z);
        if (turn < 0.5) return new Vector3(-alongY, alongX, origin.Z);
        if (turn < 0.75) return new Vector3(-alongX, -alongY, origin.Z);
        return new Vector3(alongY, -alongX, origin.Z);
    }

    /// <summary>ObjectDesc::ScaleObj (0x52FE00): max_scale when the range is empty, else
    /// min_scale * (max_scale / min_scale)^draw. The ratio is rounded to float before the power, as datpipe's
    /// published scales were computed (the client keeps it in an x87 register).</summary>
    private static float ScaleObj(DatSceneObject obj, uint x, uint y, uint k)
    {
        if (obj.MinScale == obj.MaxScale) return obj.MaxScale;
        float ratio = obj.MaxScale / obj.MinScale;
        return (float)(Math.Pow(ratio, Draw(x, y, k + ScaleSalt)) * obj.MinScale);
    }

    /// <summary>The frame starts as the scene object's BaseLoc. An align object then turns to the compass
    /// heading of its reversed terrain normal; otherwise a positive max_rot draw turns it. With neither,
    /// BaseLoc's orientation stands as authored (the volcanic conifer 0200071F carries a quarter-turn).</summary>
    internal static Quaternion ObjectRotation(Quaternion baseRotation, uint align, float maxRotation,
        float drawnHeadingDeg, Vector3 terrainNormal)
    {
        // ObjectDesc::ObjAlign (0x5A6F60): the heading of the reversed polygon normal.
        if (align != 0) return SetHeading(baseRotation, CompassHeadingDeg(-terrainNormal));
        // ObjectDesc::GetObjFrame (0x5A6E60): a heading only when max_rot is positive.
        if (maxRotation > 0f) return SetHeading(baseRotation, drawnHeadingDeg);
        return baseRotation;
    }

    /// <summary>Frame::set_heading (0x536B80) through set_vector_heading (0x536AF0): heading increases
    /// clockwise from +Y, so the yaw about +Z is its negative. The base frame keeps only its forward
    /// (+Y) axis' elevation, as a pitch about local X applied before the yaw.</summary>
    internal static Quaternion SetHeading(Quaternion baseRotation, float headingDeg)
    {
        // Frame::set_heading (0x536B80) feeds set_vector_heading (0x536AF0) v = (sin h, cos h, m[5]), m[5]
        // being the z of the cached +Y column, 2(yz + wx) (Frame::cache 0x535B30). Normalized, v's
        // horizontal part is a unit vector at compass heading h, so the yaw is -h; its z becomes
        // m[5] / sqrt(1 + m[5]^2), whose asin is atan(m[5]). Frame::euler_set_rotate (0x536930) in static
        // XYZ order turns the X pitch first, then the Z yaw.
        float forwardZ = Vector3.Transform(Vector3.UnitY, baseRotation).Z;
        Quaternion yaw = Quaternion.CreateFromAxisAngle(Vector3.UnitZ, -headingDeg * MathF.PI / 180f);
        Quaternion pitch = Quaternion.CreateFromAxisAngle(Vector3.UnitX, MathF.Atan(forwardZ));
        return yaw * pitch;
    }

    internal static int FrameSelfTest()
    {
        int failures = 0;
        void Expect(string name, Quaternion rotation, Vector3 local, Vector3 expected)
        {
            // q and -q are the same frame; both must place the asymmetric point identically.
            var negative = new Quaternion(-rotation.X, -rotation.Y, -rotation.Z, -rotation.W);
            if (Vector3.Distance(Vector3.Transform(local, rotation), expected) > .0001f ||
                Vector3.Distance(Vector3.Transform(local, negative), expected) > .0001f)
            {
                Console.Error.WriteLine($"scenery frame {name}: {Vector3.Transform(local, rotation)} != {expected}");
                failures++;
            }
        }

        // Plain max_rot draws turn clockwise from +Y (#3468).
        var local = new Vector3(-1.57982f, .291619f, 3f);
        var drawn = ObjectRotation(Quaternion.Identity, 0, 360f, 0f, Vector3.UnitZ);
        Expect("heading 0", drawn, local, local);
        drawn = ObjectRotation(Quaternion.Identity, 0, 360f, 45f, Vector3.UnitZ);
        Expect("heading 45", drawn, local, new Vector3(-.91089466f, 1.32330722f, 3f));
        // Read-only live CPhysicsObj evidence from the asymmetric 02000251 at C6B8 (rounded heading).
        var native = new Quaternion(0, 0, -.5347279310f, -.8450242877f);
        if (Math.Abs(Quaternion.Dot(ObjectRotation(Quaternion.Identity, 0, 360f, 295.35f, Vector3.UnitZ), native)) < .999999f)
        {
            Console.Error.WriteLine("scenery frame: heading 295.35 did not match the measured native frame");
            failures++;
        }

        // No max_rot draw: BaseLoc stands, as the volcanic conifer's -90 deg turn (#3716) does. Forward
        // +Y lands on +X (heading 90); the old port dropped the base and left it on +Y.
        var conifer = new Quaternion(0f, 0f, -.70710677f, .70710677f);
        Expect("base only", ObjectRotation(conifer, 0, 0f, 0f, Vector3.UnitZ), Vector3.UnitY, Vector3.UnitX);
        if (Math.Abs(CompassHeadingDeg(Vector3.Transform(Vector3.UnitY, conifer)) - 90f) > .001f)
        {
            Console.Error.WriteLine("scenery frame: base-only compass heading was not 90");
            failures++;
        }

        // A drawn heading replaces the base yaw; a slightly tilted base keeps its forward elevation.
        var tilted = Quaternion.Normalize(new Quaternion(-.0095f, -.0011f, .1149f, .9933f));
        float elevation = Vector3.Transform(Vector3.UnitY, tilted).Z;
        var turned = ObjectRotation(tilted, 0, 105.6f, 30f, Vector3.UnitZ);
        Expect("tilted base", turned, Vector3.UnitY,
            Vector3.Normalize(new Vector3(MathF.Sin(MathF.PI / 6f), MathF.Cos(MathF.PI / 6f), elevation)));
        Expect("tilted base keeps local X level", turned, Vector3.UnitX,
            new Vector3(MathF.Cos(MathF.PI / 6f), -MathF.Sin(MathF.PI / 6f), 0f));

        // Align objects face their reversed terrain normal and ignore max_rot; flat ground is heading 0.
        var slope = Vector3.Normalize(new Vector3(.3f, 0f, 1f)); // ground falls away toward +X
        Expect("align", ObjectRotation(Quaternion.Identity, 1, 360f, 123f, slope), Vector3.UnitY, -Vector3.UnitX);
        Expect("align flat", ObjectRotation(Quaternion.Identity, 1, 360f, 123f, Vector3.UnitZ), local, local);

        if (failures == 0)
            Console.WriteLine("scenery frame self-test passed: headings, live native frame, base, tilt and align");
        return failures == 0 ? 0 : 1;
    }

    /// <summary>AC1Legacy_Vector3::get_heading (0x4576F0): the clockwise compass heading of a vector's
    /// horizontal part, 0 when that part is too short to normalize.</summary>
    internal static float CompassHeadingDeg(Vector3 direction)
    {
        var horizontal = new Vector2(direction.X, direction.Y);
        if (horizontal.Length() < .0002f) return 0f;
        double degrees = 450.0 - Math.Atan2(horizontal.Y, horizontal.X) * 180.0 / Math.PI;
        return (float)(degrees % 360.0);
    }

    // ---- road suppression (CLandBlock::on_road 0x530D30) ----

    /// <summary>True when a landblock-local point lies within RoadWidth of the road the corner road bits of its
    /// land cell describe. The in-cell x offset stays in double, the y offset is rounded to float, and every
    /// edge sum is compared unrounded, as the client's x87 evaluates them.</summary>
    private static bool OnRoad(DatLandblock land, Vector3 point)
    {
        int cellX = (int)Math.Floor(point.X / 24.0);
        int cellY = (int)Math.Floor(point.Y / 24.0);
        int index = cellX * VertexDim + cellY;
        bool southWest = (land.Terrain[index] & 3) != 0;
        bool northWest = (land.Terrain[index + 1] & 3) != 0;
        bool southEast = (land.Terrain[index + VertexDim] & 3) != 0;
        bool northEast = (land.Terrain[index + VertexDim + 1] & 3) != 0;
        if (!southWest && !northWest && !southEast && !northEast) return false;

        double offsetX = (double)point.X - cellX * 24.0;
        float offsetY = (float)((double)point.Y - cellY * 24.0);
        const double Far = 24.0 - RoadWidth;
        if (southWest)
        {
            if (northWest)
            {
                if (southEast) return northEast || offsetX < RoadWidth || offsetY < RoadWidth;
                if (northEast) return offsetX < RoadWidth || offsetY > Far;
                return offsetX < RoadWidth;
            }
            if (southEast) return northEast ? offsetX > Far || offsetY < RoadWidth : offsetY < RoadWidth;
            if (northEast) return Math.Abs(offsetX - offsetY) < RoadWidth;
            return offsetY + offsetX < RoadWidth;
        }
        if (northWest)
        {
            if (southEast)
            {
                if (northEast) return offsetX > Far || offsetY > Far;
                return Math.Abs(offsetY + offsetX - 24.0) < RoadWidth;
            }
            if (northEast) return offsetY > Far;
            return 24.0 + offsetX - offsetY < RoadWidth;
        }
        if (southEast) return northEast ? offsetX > Far : 24.0 - offsetX + offsetY < RoadWidth;
        if (northEast) return 48.0 - offsetX - offsetY < RoadWidth;
        return false;
    }

    // ---- terrain height + up-facing face normal at a landblock-local point (from the heightmesh) ----
    // datpipe's stand-in for the client's CLandCell::find_terrain_poly (0x533A30) + Plane::set_height
    // (0x52FD90): the same triangle and plane, evaluated on the exported heightmesh in cell-local floats.

    /// <summary>Retail terrain height (metres) at a landblock-local point, NaN outside the block.</summary>
    internal static float TerrainHeightAt(DatLandblock cell, IReadOnlyList<float> table, int lbX, int lbY,
        float lx, float ly) =>
        HeightNormalAt(cell, table, lbX, lbY, lx, ly, out float z, out _) ? z : float.NaN;

    private static bool HeightNormalAt(DatLandblock cell, IReadOnlyList<float> table, int lbX, int lbY,
        float lx, float ly, out float z, out Vector3 normal)
    {
        z = 0f; normal = Vector3.UnitZ;
        int cx = (int)(lx / CellLength), cy = (int)(ly / CellLength);
        if (cx < 0 || cy < 0 || cx >= CellDim || cy >= CellDim) return false;
        float fx = (lx - cx * CellLength) / CellLength, fy = (ly - cy * CellLength) / CellLength; // 0..1 in-cell

        float H(int vx, int vy) => table[cell.Terrain.Count > vx * VertexDim + vy ? cell.Height[vx * VertexDim + vy] : 0];
        float z00 = H(cx, cy), z10 = H(cx + 1, cy), z01 = H(cx, cy + 1), z11 = H(cx + 1, cy + 1);

        // Two triangles split by AC's per-cell diagonal hash (matches the exported heightmesh winding).
        Vector3 p00 = new(0, 0, z00), p10 = new(CellLength, 0, z10), p01 = new(0, CellLength, z01), p11 = new(CellLength, CellLength, z11);
        float px = fx * CellLength, py = fy * CellLength;
        Vector3 a, b, c;
        if (!LandSplit.CutsSouthWestToNorthEast(lbX, lbY, cx, cy)) // NW-SE: triangles (p00,p10,p01) and (p10,p11,p01)
            (a, b, c) = (fx + fy <= 1f) ? (p00, p10, p01) : (p10, p11, p01);
        else                              // NE-SW: triangles (p00,p10,p11) and (p00,p11,p01)
            (a, b, c) = (fx <= fy) ? (p00, p11, p01) : (p00, p10, p11);

        var n = Vector3.Normalize(Vector3.Cross(b - a, c - a));
        if (n.Z < 0) n = -n; // up-facing
        normal = n;
        // plane height at (px,py): solve n*(P-a)=0 for P.z
        if (Math.Abs(n.Z) < 1e-6f) return false;
        z = a.Z - (n.X * (px - a.X) + n.Y * (py - a.Y)) / n.Z;
        return true;
    }

    // ---- land cells holding a building (CLandBlock::init_buildings 0x530AC0, CSortCell::has_building) ----

    private static bool[] BuildingCells(uint lbWord)
    {
        var cells = new bool[CellDim * CellDim];
        var fileId = (lbWord << 16) | 0xFFFE;
        if (!Dats.Cell!.Contains(fileId)) return cells;
        foreach (var building in Dats.Cell!.Get<DatLandblockInfo>(fileId).Buildings)
        {
            var origin = building.Frame.Origin;
            int cx = (int)Math.Floor(origin.X / CellLength), cy = (int)Math.Floor(origin.Y / CellLength);
            // An origin outside this block resolves to a neighbor's cell, which retail rejects (no building).
            if (cx < 0 || cy < 0 || cx >= CellDim || cy >= CellDim) continue;
            cells[cx * CellDim + cy] = true;
        }
        return cells;
    }
}
