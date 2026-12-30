using System.Collections.Concurrent;
using System.Numerics;
using System.Text.Json;
using System.Drawing;
using System.Drawing.Imaging;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Exports AC GfxObj/Setup geometry to glTF 2.0 (.gltf + .bin + textures/).
///
/// A GfxObj becomes one mesh with one primitive per Surface (so materials map
/// 1:1 to AC surfaces). A Setup becomes ONE merged mesh: every part's GfxObj is
/// baked into a shared mesh by its placement-frame transform (+ default scale),
/// so each setup_id maps to a single StaticMesh on UE import.
///
/// Geometry is converted from AC (right-handed, Z-up, meters) to glTF's
/// right-handed Y-up convention (x,y,z)->(x,z,-y) so UE imports models upright.
/// UVs are V-flipped for glTF's top-left origin.
/// </summary>
internal static partial class Exporter
{
    internal enum PolygonDrawFace { Positive, Negative }

    /// <summary>Emit the textured sides of a cell polygon. Type 0 has one side, type 1
    /// repeats the positive surface/UVs in reverse (Polygon.Unpack aliases those streams),
    /// and type 2 has independent positive and negative streams. Missing cell streams are
    /// apertures, unlike solid-colour object surfaces.</summary>
    internal static IEnumerable<PolygonDrawFace> CellDrawFaces(DatPolygon poly) => CellDrawFaces(
        poly.Stippling, poly.SidesType, poly.NegSurface, poly.VertexIds.Count,
        poly.NegUVIndices.Count);

    internal static IEnumerable<PolygonDrawFace> CellDrawFaces(PolygonStippling stippling, PolygonSides sidesType,
                                                  int negSurface, int vertexCount, int negUvCount)
    {
        var positive = !stippling.HasFlag(PolygonStippling.NoPosUVs);
        if (positive)
            yield return PolygonDrawFace.Positive;
        if ((sidesType == PolygonSides.Double && positive) ||
            (sidesType == PolygonSides.Both &&
               !stippling.HasFlag(PolygonStippling.NoNegUVs) &&
               negSurface >= 0 && negUvCount >= vertexCount))
            yield return PolygonDrawFace.Negative;
    }

    /// <summary>Emit an object's authored sides, including untextured solid-colour faces
    /// (the Throwing Dart, Setup 0x02000131). Missing streams on drawing-BSP portals and
    /// fully transparent surfaces remain absent from rendering and camera collision.</summary>
    internal static IEnumerable<PolygonDrawFace> ObjectDrawFaces(DatPolygon poly,
        IReadOnlyList<uint> surfaces, bool drawingPortal)
    {
        bool Transparent(int index) => index >= 0 && index < surfaces.Count &&
            IsFullyTransparentSurface(surfaces[index]);
        // A portal reference suppresses only its missing streams. Textured portal faces
        // remain drawable, including an independent negative stream on a NoPos polygon.
        bool positiveAperture = Transparent(poly.PosSurface) ||
            (drawingPortal && poly.Stippling.HasFlag(PolygonStippling.NoPosUVs));
        bool negativeAperture = Transparent(poly.NegSurface) ||
            (drawingPortal && poly.Stippling.HasFlag(PolygonStippling.NoNegUVs));
        foreach (var face in ObjectDrawFaces(poly.SidesType, poly.NegSurface,
                     positiveAperture, negativeAperture))
            yield return face;
    }

    internal static IEnumerable<PolygonDrawFace> ObjectDrawFaces(PolygonSides sidesType,
        int negSurface, bool positiveAperture, bool negativeAperture)
    {
        // NoPos/NoNeg describe missing UV streams, not absent solid-colour faces.
        // ConstructMesh emits both sides of type 2 even when a UV pointer is null.
        if (!positiveAperture)
            yield return PolygonDrawFace.Positive;
        if ((sidesType == PolygonSides.Double && !positiveAperture) ||
            (sidesType == PolygonSides.Both && negSurface >= 0 && !negativeAperture))
            yield return PolygonDrawFace.Negative;
    }

    /// <summary>The polygon ids a GfxObj's drawing BSP names as portals (BSPPortal InPortals) -- the
    /// object-side counterpart of a CellStruct's Portals list. Missing streams on these polygons
    /// identify apertures into a building's EnvCells; any textured streams still draw.</summary>
    internal static HashSet<ushort> DrawingPortalPolygons(DatGfxObj gfx)
    {
        var portals = new HashSet<ushort>();
        var pending = new Stack<DatBspNode>();
        if (gfx.DrawingBsp is { } root)
            pending.Push(root);
        while (pending.Count > 0)
        {
            var node = pending.Pop();
            // A portal entry is (polygon id, cell portal index), in that order
            // (BSPPORTAL_UnPackPortal 0x53E8D0).
            if (node.IsPortal)
                foreach (var portalPoly in node.Portals)
                    portals.Add(unchecked((ushort)portalPoly.PolygonId));
            if (node.PosNode is { } pos) pending.Push(pos);
            if (node.NegNode is { } neg) pending.Push(neg);
        }
        return portals;
    }

    private static readonly ConcurrentDictionary<uint, bool> FullyTransparentSurfaces = new();

    // Asked for every polygon from every thread, so a known surface must not take a lock (issue #8044).
    private static bool IsFullyTransparentSurface(uint surfaceId) =>
        FullyTransparentSurfaces.GetOrAdd(surfaceId, static id =>
            (id >> 24) == 0x08 && Dats.Portal.Contains(id) &&
            Dats.Portal.Get<SurfaceMaterial>(id).Translucency >= 1.0f);

    internal static int DrawSurfaceIndex(DatPolygon poly, PolygonDrawFace face) =>
        face == PolygonDrawFace.Negative ? poly.NegSurface : poly.PosSurface;

    internal static (int a, int b, int c) TriangleCorners(int k, bool negative) =>
        negative ? (0, k + 1, k) : (0, k, k + 1);

    /// <summary>The order the RUNTIME (ACSM) emitters write a fan triangle's corners in, and the
    /// single place that decision lives. Both BuildStaticMeshPayload and BuildEnvCellShapePayload
    /// call this, so they cannot drift onto different conventions -- which is exactly the class of
    /// bug issue #1426 was.
    ///
    /// The AC order emits UNCHANGED. Two reversals are in play and they cancel: AC-&gt;UE (x,-y,z)
    /// is a determinant -1 mirror, which flips the sense of any same-order cross product, and UE's
    /// own front-face normal is already the REVERSED cross product Cross(P2-P0, P1-P0)
    /// (FStaticMeshOperations::ComputeTriangleTangentsAndNormals: "left-handed coordinate system,
    /// counter-clockwise winding order"). Reversing here as well was a third flip, and put UE's
    /// front face on the back of every authored normal.
    ///
    /// For the returned order, UE's front-face normal is Cross(pos[Third]-pos[First],
    /// pos[Second]-pos[First]) -- which is what both emitters use as the fallback normal, so a
    /// vertex with an unusable authored normal agrees by construction.</summary>
    internal static (int First, int Second, int Third) RuntimeCornerOrder(int k, bool negative) =>
        TriangleCorners(k, negative);

    internal static byte DrawUvIndex(IReadOnlyList<byte> positive, IReadOnlyList<byte> negative,
                                     int corner, bool drawNegative)
    {
        var stream = drawNegative ? negative : positive;
        return corner < stream.Count ? stream[corner] : (byte)0;
    }

    /// <summary>DAT-independent assertions for the polygon-side policy used by every mesh path.</summary>
    public static int GeometrySelfTest()
    {
        var positive = new[] { PolygonDrawFace.Positive };
        var both = new[] { PolygonDrawFace.Positive, PolygonDrawFace.Negative };
        var negative = new[] { PolygonDrawFace.Negative };
        var none = Array.Empty<PolygonDrawFace>();
        var cases = new[]
        {
            ("one-sided cell", CellDrawFaces(PolygonStippling.None, PolygonSides.Single, 0, 4, 4), positive),
            ("two-sided cell", CellDrawFaces(PolygonStippling.None, PolygonSides.Double, 0, 4, 4), both),
            ("distinct negative", CellDrawFaces(PolygonStippling.None, PolygonSides.Both, 2, 4, 4), both),
            ("portal NoPos", CellDrawFaces(PolygonStippling.NoPosUVs, PolygonSides.Single, -1, 4, 0), none),
            ("negative only", CellDrawFaces(PolygonStippling.NoPosUVs, PolygonSides.Both, 2, 4, 4), negative),
            ("negative suppressed", CellDrawFaces(PolygonStippling.NoNegUVs, PolygonSides.Both, 2, 4, 0), positive),
            ("missing negative UV", CellDrawFaces(PolygonStippling.None, PolygonSides.Both, 2, 4, 3), positive),
            ("object solid NoPos", ObjectDrawFaces(PolygonSides.Single, -1, false, false), positive),
            ("object solid two-sided", ObjectDrawFaces(PolygonSides.Double, 0, false, false), both),
            ("object solid distinct negative", ObjectDrawFaces(PolygonSides.Both, 2, false, false), both),
            ("object transparent positive", ObjectDrawFaces(PolygonSides.Both, 2, true, false), negative),
            ("object transparent negative", ObjectDrawFaces(PolygonSides.Both, 2, false, true), positive),
            ("object transparent two-sided", ObjectDrawFaces(PolygonSides.Double, 0, true, true), none),
        };
        foreach (var (name, actual, expected) in cases)
            if (!actual.SequenceEqual(expected))
            {
                Console.Error.WriteLine($"GEOMETRY SELF-TEST FAIL: {name}");
                return 1;
            }
        if (TriangleCorners(1, negative: false) != (0, 1, 2) ||
            TriangleCorners(1, negative: true) != (0, 2, 1) ||
            DrawUvIndex(new byte[] { 3, 4, 5 }, new byte[] { 6, 7, 8 }, 1, true) != 7)
        {
            Console.Error.WriteLine("GEOMETRY SELF-TEST FAIL: negative winding/UV policy");
            return 1;
        }
        // Issue #1426: the runtime emitters pass the AC order through. Both ACSM producers read
        // this one function, so pinning it here covers the producer the payload self-test does not
        // reach (BuildStaticMeshPayload needs a DAT; BuildEnvCellShapePayload does not).
        if (RuntimeCornerOrder(1, negative: false) != (0, 1, 2) ||
            RuntimeCornerOrder(2, negative: false) != (0, 2, 3) ||
            RuntimeCornerOrder(1, negative: true) != (0, 2, 1))
        {
            Console.Error.WriteLine("GEOMETRY SELF-TEST FAIL: runtime ACSM corner order");
            return 1;
        }
        Gltf.PolygonSidesSelfTest();
        Console.WriteLine("GEOMETRY SELF-TEST PASS");
        return 0;
    }

    public static int Export(uint id, string outDir, IReadOnlyDictionary<uint, uint>? retexture = null)
    {
        var hi = (byte)(id >> 24);
        if (!Dats.Portal.Contains(id))
        {
            Console.Error.WriteLine($"0x{id:X8} not present in client_portal.dat");
            return 1;
        }
        foreach (var texture in (retexture ?? new Dictionary<uint, uint>()).Values.Where(texture => !Dats.Portal.Contains(texture)))
        {
            Console.Error.WriteLine($"--retexture: 0x{texture:X8} not present in client_portal.dat");
            return 1;
        }

        Directory.CreateDirectory(outDir);
        var gltf = new Gltf(outDir) { Retexture = retexture ?? new Dictionary<uint, uint>() };

        switch (hi)
        {
            case 0x01:
            {
                var mesh = gltf.AddGfxObj(Dats.Portal.Get<DatGfxObj>(id), id);
                if (mesh >= 0) gltf.AddNode(mesh, null);
                break;
            }
            case 0x02:
                gltf.AddSetupMerged(Dats.Portal.Get<DatSetup>(id), id);
                break;
            default:
                Console.Error.WriteLine($"export supports GfxObj (0x01..) and Setup (0x02..); 0x{id:X8} is type 0x{hi:X2}");
                return 1;
        }

        var name = $"{(hi == 0x02 ? "setup" : "gfxobj")}_0x{id:X8}";
        var (gltfPath, tris, verts) = gltf.Write(outDir, name);
        Console.WriteLine($"exported {name}: {verts:N0} verts, {tris:N0} tris, {gltf.MaterialCount} materials, {gltf.TextureCount} textures");
        Console.WriteLine($"  -> {gltfPath}");
        return 0;
    }

    /// <summary>"0x05000EC2=0x05000EC9,0x05000EC3=0x05000EC8" (export --retexture) as old -> new SurfaceTexture
    /// ids; null when an entry is not two 0x05 ids, names an old texture twice, or changes one to itself.</summary>
    public static Dictionary<uint, uint>? ParseRetexture(string text)
    {
        var map = new Dictionary<uint, uint>();
        foreach (var entry in text.Split(',', StringSplitOptions.RemoveEmptyEntries))
        {
            var sides = entry.Split('=');
            if (sides.Length != 2 || !TryParseSurfaceTexture(sides[0], out var old) ||
                !TryParseSurfaceTexture(sides[1], out var changed) || old == changed || !map.TryAdd(old, changed))
                return null;
        }
        return map.Count > 0 ? map : null;
    }

    private static bool TryParseSurfaceTexture(string text, out uint id)
    {
        id = 0;
        return text.StartsWith("0x", StringComparison.OrdinalIgnoreCase) && text.Length == 10 &&
            uint.TryParse(text.AsSpan(2), System.Globalization.NumberStyles.HexNumber, null, out id) && id >> 24 == 0x05;
    }

    public static int RetextureSelfTest()
    {
        var failures = 0;
        void Check(bool condition, string what)
        {
            if (!condition)
            {
                Console.Error.WriteLine($"FAIL: {what}");
                ++failures;
            }
        }
        var leather = ParseRetexture("0x05000EC2=0x05000EC9,0x05000ec3=0x05000EC8");
        Check(leather is { Count: 2 } && leather[0x05000EC2] == 0x05000EC9 && leather[0x05000EC3] == 0x05000EC8,
            "two changes parse, old -> new, either case");
        Check(ParseRetexture("") == null, "no change is refused");
        Check(ParseRetexture("0x05000EC2=0x05000EC2") == null, "a change to the same texture is refused");
        Check(ParseRetexture("0x05000EC2=0x05000EC9,0x05000EC2=0x05000EC4") == null, "one texture changed twice is refused");
        Check(ParseRetexture("0x08000EC2=0x05000EC9") == null, "a surface id is refused");
        Check(ParseRetexture("0x05000EC2") == null, "an entry without a new texture is refused");
        Console.WriteLine(failures == 0 ? "retexture self-test: ok" : $"retexture self-test: {failures} failure(s)");
        return failures == 0 ? 0 : 1;
    }

    /// <summary>Export one EnvCell SHAPE (dungeon/interior geometry, ADR 0003 P3) as
    /// envcell_0x{shapeKey:X8}.gltf -- ONE mesh per shape, one primitive per variant-aware slot
    /// class (computed by EnvCells.ExportRegion). Each class is textured by its representative
    /// surface id, which is unique within the mesh so UE Interchange keeps one material slot per
    /// class (it merges primitives with the same material name); the runtime retextures per cell
    /// via material overrides against the shared MICs. Kept here (not in EnvCells.cs) because the
    /// Gltf builder is private to Exporter. Returns false if the cellstruct is absent/empty.</summary>
    public static bool ExportEnvCellShape(uint shapeKey, DatEnvironment env,
                                          ushort cellStruct,
                                          IReadOnlyList<(uint repId, int[] memberIndices)> slots,
                                          string outDir, bool writeGltf = true)
    {
        if (!env.Cells.TryGetValue(cellStruct, out var cs)) return false;
        // Without the sidecar (export-envcells --no-gltf) only the outcome matters: whether the
        // shape has a drawable triangle, the same test the mesh builder applies.
        if (!writeGltf) return Gltf.HasCellStructTriangles(cs, slots, $"envcell_0x{shapeKey:X8}");
        var gltf = new Gltf(outDir);
        var name = $"envcell_0x{shapeKey:X8}";
        var mesh = gltf.AddCellStructByClass(cs, slots, name);
        if (mesh < 0) return false;
        gltf.AddNode(mesh, null);
        gltf.Write(outDir, name);
        return true;
    }

    /// <summary>Emit envcell_surfaces.gltf: a harvest carrier that DEFINES every distinct surface a
    /// dungeon cell references (canonical reps + per-cell tileset variants), materializing each one's
    /// texture + material into the export so gen_shared_materials lands a shared MIC for it. Per-shape
    /// meshes bake only the CANONICAL surface per slot; a cell that is a tileset variant retextures at
    /// runtime to cell.Surfaces[i], which only works if that surface has a shared MIC. Variant surfaces
    /// are never baked into any mesh, so without this carrier they have no MIC and the runtime falls
    /// back to the baked canonical texture (wrong tileset). Named so import_assets (envcell_0x*.gltf)
    /// skips it as a mesh, while gen_shared_materials harvests it. Returns false if nothing to emit.</summary>
    public static bool ExportEnvCellSurfaceCarrier(IReadOnlyCollection<uint> surfaceIds, string outDir)
    {
        if (surfaceIds.Count == 0) return false;
        var gltf = new Gltf(outDir);
        if (gltf.AddSurfaceCarrier(surfaceIds, "envcell_surfaces") == 0) return false;
        gltf.Write(outDir, "envcell_surfaces");
        return true;
    }

    // Highres-aware dat access (the patch overrides portal). Mirrors Gltf.DatHas.
    private static bool DatHas(uint id) =>
        Dats.Portal.Contains(id) ||
        (Dats.HighRes?.Contains(id) ?? false);

    // The texture family through datpipe's own reader (issue #3982); the same high-res-first lookup.
    private static RenderSurface ReadImage(uint id) => Dats.SourceOf(id).Read<RenderSurface>(id);

    private static ImgTex ReadImgTex(uint id) => Dats.SourceOf(id).Get<ImgTex>(id);

    private static SurfaceMaterial ReadSurface(uint id) => Dats.SourceOf(id).Get<SurfaceMaterial>(id);

    private static DatPalette ReadPalette(uint id) => Dats.SourceOf(id).Get<DatPalette>(id);

    /// <summary>Decode a SurfaceTexture (0x05, resolved to Textures[0]) or Texture (0x06) to
    /// PNG/JPG under &lt;out&gt;/textures/, named by the GIVEN id. Used to materialize runtime
    /// texture-map override targets (the bridge publishes override new_tex as a 0x05 id) for
    /// UE import, keyed by that id. Returns true if the file exists afterward.</summary>
    public static bool ExportTextureById(uint id, string outDir)
    {
        uint texId = id;
        if ((id >> 24) == 0x05)
        {
            if (!DatHas(id)) return false;
            var st = ReadImgTex(id);
            if (st.Textures.Count == 0) return false;
            texId = st.Textures[0];
        }
        if ((texId >> 24) != 0x06 || !DatHas(texId)) return false;
        var dir = Path.Combine(outDir, "textures");
        Directory.CreateDirectory(dir);
        var tex = ReadImage(texId);
        var ext = tex.Format == PixelFormatId.PFID_CUSTOM_RAW_JPEG ? "jpg" : "png";
        var dest = Path.Combine(dir, $"{id:X8}.{ext}");
        if (File.Exists(dest)) return true;
        // ExportTexture names by the 0x06 id; decode into a temp dir then rename to the
        // requested id (so UE can load an override by its 0x05 SurfaceTexture id directly).
        // A unique scratch directory: a fixed one left by an elevated run would refuse our decode.
        var tmp = FileReplace.TemporaryPathFor(Path.Combine(dir, "_tmp"));
        Directory.CreateDirectory(tmp);
        try
        {
            ImageDecode.Export(tex, tmp);
            var produced = Path.Combine(tmp, $"{texId:X8}.{ext}");
            if (File.Exists(produced)) FileReplace.Move(produced, dest);
        }
        finally
        {
            FileReplace.TryDelete(tmp);
        }
        return File.Exists(dest);
    }

    /// <summary>The canonical per-part placement frames (Resting ?? Default ?? first) the mesh
    /// export bakes -- public passthrough to the private Gltf helper, for callers outside Gltf
    /// (Particles composes emitter offsets against these so swirls sit at the part, not origin).</summary>
    public static IReadOnlyList<DatFrame>? CanonicalFrames(DatSetup setup) =>
        Gltf.CanonicalFrames(setup);

    /// <summary>Do two placement frame lists pose a setup's parts identically? Only the first
    /// partCount entries matter (a part with no frame gets no transform on either side).
    /// Quaternions compare sign-insensitively (q and -q are the same rotation).</summary>
    internal static bool FramesEqual(IReadOnlyList<DatFrame>? a,
                                     IReadOnlyList<DatFrame>? b, int partCount)
    {
        const float eps = 1e-4f;
        for (var i = 0; i < partCount; i++)
        {
            var fa = a is not null && i < a.Count ? a[i] : null;
            var fb = b is not null && i < b.Count ? b[i] : null;
            if (fa is null && fb is null) continue;
            if (fa is null || fb is null) return false;
            if (MathF.Abs(fa.Origin.X - fb.Origin.X) > eps ||
                MathF.Abs(fa.Origin.Y - fb.Origin.Y) > eps ||
                MathF.Abs(fa.Origin.Z - fb.Origin.Z) > eps) return false;
            var dot = fa.Orientation.W * fb.Orientation.W + fa.Orientation.X * fb.Orientation.X
                    + fa.Orientation.Y * fb.Orientation.Y + fa.Orientation.Z * fb.Orientation.Z;
            if (MathF.Abs(dot) < 1f - eps) return false;
        }
        return true;
    }

    /// <summary>Bulk-export every Setup (0x02) to glTF and write a setup_id -> asset manifest.json.</summary>
    public static int ExportAll(string outDir, int limit)
    {
        Directory.CreateDirectory(outDir);
        var setups = Dats.Portal.Ids.Where(k => (k >> 24) == 0x02).OrderBy(k => k).ToList();
        if (limit > 0 && setups.Count > limit) setups = setups.Take(limit).ToList();

        var assets = new Dictionary<string, object>();
        // setup_id -> { OrigTextureId(0x05) -> material slot name }. Lets the UE side map a
        // runtime override's old_tex to the material slot to re-skin (see setup_overrides.json).
        var overrideMap = new Dictionary<string, object>();
        // setup_id -> { material slot -> Surface DID }. Response semantics live in the separate
        // Surface-DID table; this sidecar carries identity through merged setup meshes.
        var responseMap = new Dictionary<string, object>();
        // setup_id -> { placement key -> mesh-key suffix }: "" = the canonical setup_0x.. mesh,
        // "_p<k>" = the variant baked for that placement's frames. Keys whose frames match the
        // canonical bake alias to "" so no redundant mesh is written or imported.
        var placementMap = new Dictionary<string, object>();
        int ok = 0, fail = 0, variants = 0;
        foreach (var id in setups)
        {
            try
            {
                var setup = Dats.Portal.Get<DatSetup>(id);
                var canonical = Gltf.CanonicalFrames(setup);
                var gltf = new Gltf(outDir);
                gltf.AddSetupPlacement(setup, id, canonical);
                var (path, tris, verts) = gltf.Write(outDir, $"setup_0x{id:X8}");
                assets[$"0x{id:X8}"] = new Dictionary<string, object>
                {
                    ["gltf"] = Path.GetFileName(path), ["type"] = "setup",
                    ["verts"] = verts, ["tris"] = tris,
                    ["materials"] = gltf.MaterialCount, ["textures"] = gltf.TextureCount,
                };
                if (gltf.OrigTexToSlot.Count > 0)
                    overrideMap[$"0x{id:X8}"] = gltf.OrigTexToSlot.ToDictionary(
                        kv => $"0x{kv.Key:X8}", kv => (object)kv.Value);
                  if (gltf.SurfaceSlots.Count > 0)
                      responseMap[$"0x{id:X8}"] = gltf.SurfaceSlots.ToDictionary(
                          kv => kv.Key, kv => (object)new Dictionary<string, object>
                          {
                              ["surface_did"] = $"0x{kv.Value.surfaceDid:X8}",
                              ["gfx_did"] = $"0x{kv.Value.gfxDid:X8}",
                          });

                // Bake a variant mesh per DISTINCT placement pose (the client poses parts by the
                // object's live placement id -- ground=Resting, wielded=wield frame -- so one mesh
                // per setup can't be right for both). Dedup by frame content: keys that pose the
                // parts identically share one variant, named by the smallest such key.
                var suffixByKey = new Dictionary<int, string>();
                var variantRep = new List<(int key, IReadOnlyList<DatFrame> frames)>();
                foreach (var (key, pf) in setup.PlacementFrames.OrderBy(p => p.Key))
                {
                    var fr = pf;
                    if (FramesEqual(fr, canonical, setup.Parts.Count)) { suffixByKey[key] = ""; continue; }
                    var rep = variantRep.FirstOrDefault(v => FramesEqual(fr, v.frames, setup.Parts.Count));
                    if (rep.frames is null)
                    {
                        variantRep.Add((key, fr));
                        var vg = new Gltf(outDir);
                        vg.AddSetupPlacement(setup, id, fr);
                        vg.Write(outDir, $"setup_0x{id:X8}_p{key}");
                        variants++;
                        suffixByKey[key] = $"_p{key}";
                    }
                    else
                        suffixByKey[key] = $"_p{rep.key}";
                }
                if (suffixByKey.Values.Any(s => s.Length > 0))
                    placementMap[$"0x{id:X8}"] = suffixByKey.ToDictionary(
                        kv => kv.Key.ToString(), kv => (object)kv.Value);
                ok++;
            }
            catch (Exception ex) { fail++; Console.Error.WriteLine($"  skip 0x{id:X8}: {ex.Message}"); }
            if ((ok + fail) % 250 == 0) Console.WriteLine($"  {ok + fail}/{setups.Count}...");
        }

        var placementsManifest = new Dictionary<string, object>
        {
            ["generator"] = "datpipe",
            ["kind"] = "setup_id -> { placement key -> mesh-key suffix } ('' = canonical setup_0x.. mesh)",
            ["setups"] = placementMap,
        };
        File.WriteAllText(Path.Combine(outDir, "setup_placements.json"),
            JsonSerializer.Serialize(placementsManifest, Json));

        var overridesManifest = new Dictionary<string, object>
        {
            ["generator"] = "datpipe",
            ["kind"] = "setup_id -> { OrigTextureId(0x05) -> material slot } (runtime texture-override map)",
            ["setups"] = overrideMap,
        };
        File.WriteAllText(Path.Combine(outDir, "setup_overrides.json"),
            JsonSerializer.Serialize(overridesManifest, Json));

        var responseSlotsManifest = new Dictionary<string, object>
        {
            ["generator"] = "datpipe",
            ["schema_version"] = 2,
            ["kind"] = "setup_id -> { material slot -> { Surface DID, exact GfxObj context or 0 } }",
            ["setups"] = responseMap,
        };
        File.WriteAllText(Path.Combine(outDir, "setup_surface_slots.json"),
            JsonSerializer.Serialize(responseSlotsManifest, Json));

        var manifest = new Dictionary<string, object>
        {
            ["generator"] = "datpipe",
            ["kind"] = "setup_id -> UE asset map",
            ["count"] = ok,
            ["assets"] = assets,
        };
        var manifestPath = Path.Combine(outDir, "manifest.json");
        File.WriteAllText(manifestPath, JsonSerializer.Serialize(manifest, Json));
        Console.WriteLine($"export-all: {ok} setups exported ({variants} placement variants), {fail} failed -> {manifestPath}");
        return ok == 0 && fail > 0 ? 1 : 0;
    }

    /// <summary>Export one landblock's terrain heightfield to glTF. `id` may be a landblock word
    /// (0xXXYY) or a full cell id (the high word is the landblock). 9x9 vertex grid over an 8x8 cell
    /// block (192m), Z from the region LandHeightTable, AC's per-cell diagonal split. Baked through the
    /// same (x,z,-y) AC->glTF conversion as models so it lands in the runtime's C = (x,-y,z) frame.</summary>
    public static int ExportLandblock(uint id, string outDir)
    {
        if (Dats.Cell is null)
        {
            Console.Error.WriteLine("client_cell_1.dat not loaded (terrain needs loadCell=true; close the running client and retry)");
            return 1;
        }
        var lbWord = id <= 0xFFFF ? id : (id >> 16);
        int lbX = (int)((lbWord >> 8) & 0xFF), lbY = (int)(lbWord & 0xFF);
        var region = Dats.Portal.Get<DatRegion>(0x13000000);
        Directory.CreateDirectory(outDir);
        var baker = new TerrainBaker();
        baker.ExportTypeTextures(Path.Combine(outDir, "terrain"));
        if (!BuildLandblock(lbWord, region, baker, outDir, verbose: true)) return 1;
        BakeRegion(baker, outDir, new List<(int, int)> { (lbX, lbY) }, lbX, lbY, 1, 1);
        return 0;
    }

    /// <summary>Export a square region of (2*radius+1)^2 landblocks centered on a landblock, skipping
    /// ocean/missing blocks. center may be a landblock word (0xXXYY) or a full cell id.</summary>
    public static int ExportRegion(uint center, int radius, string outDir)
    {
        if (Dats.Cell is null)
        {
            Console.Error.WriteLine("client_cell_1.dat not loaded (terrain needs loadCell=true; close the running client and retry)");
            return 1;
        }
        var c = center <= 0xFFFF ? center : (center >> 16);
        int cx = (int)((c >> 8) & 0xFF), cy = (int)(c & 0xFF);
        var region = Dats.Portal.Get<DatRegion>(0x13000000);
        Directory.CreateDirectory(outDir);
        var baker = new TerrainBaker(); // shared so the terrain/alpha texture decode is cached across blocks
        baker.ExportTypeTextures(Path.Combine(outDir, "terrain"));

        var present = new List<(int x, int y)>();
        int ok = 0, missing = 0;
        for (var dx = -radius; dx <= radius; dx++)
        {
            for (var dy = -radius; dy <= radius; dy++)
            {
                int x = cx + dx, y = cy + dy;
                if (x < 0 || x > 0xFF || y < 0 || y > 0xFF) continue; // off the 255x255 world grid
                var word = (uint)((x << 8) | y);
                if (!Dats.Cell!.Contains((word << 16) | 0xFFFF)) { missing++; continue; }
                if (BuildLandblock(word, region, baker, outDir, verbose: false)) { present.Add((x, y)); ok++; }
            }
        }
        // One continuous control texture over the full requested region box (centered on the center
        // block), so the world-positioned terrain has no per-block edges/seams.
        BakeRegion(baker, outDir, present, cx - radius, cy - radius, 2 * radius + 1, 2 * radius + 1);
        Console.WriteLine($"export-region: center 0x{c:X4} ({cx},{cy}) radius {radius} -> {ok} landblocks exported, {missing} missing (ocean) -> {outDir}");
        return ok > 0 ? 0 : 1;
    }

    // Bake the region control texture pair + write terrain_manifest.json (texture-array slice types +
    // the region's world-space bounds so UE can map world position -> control UV).
    private static void BakeRegion(TerrainBaker baker, string outDir, List<(int x, int y)> present,
        int minX, int minY, int nx, int ny)
    {
        baker.BakeRegionControl(present, minX, minY, nx, ny,
            Path.Combine(outDir, "terrain_region_idx.png"),
            Path.Combine(outDir, "terrain_region_wt.png"));
        var types = baker.TerrainTypes().Select(t => $"0x{t:X2}").OrderBy(s => s).ToArray();
        var manifest = new Dictionary<string, object>
        {
            ["generator"] = "datpipe",
            ["kind"] = "terrain splat (texture array + region control map)",
            ["types"] = types,                       // terrain_0xNN.png present under terrain/ (array slice = NN)
            ["region"] = new Dictionary<string, object> // one idx+wt texture; world bounds in landblock units
            {
                ["idx"] = "terrain_region_idx.png",
                ["wt"] = "terrain_region_wt.png",
                ["minLbX"] = minX, ["minLbY"] = minY, ["nx"] = nx, ["ny"] = ny,
            },
        };
        File.WriteAllText(Path.Combine(outDir, "terrain_manifest.json"), JsonSerializer.Serialize(manifest, Json));
    }

    /// <summary>Build + write one landblock's terrain heightmesh + low-res splat control map, recording
    /// the block's layer types in layersOut. Returns false if the landblock has no CellLandblock (ocean).</summary>
    private static bool BuildLandblock(uint lbWord, DatRegion region, TerrainBaker baker, string outDir,
        bool verbose)
    {
        var fileId = (lbWord << 16) | 0xFFFF;
        int lbX = (int)((lbWord >> 8) & 0xFF), lbY = (int)(lbWord & 0xFF);
        if (!Dats.Cell!.Contains(fileId))
        {
            if (verbose) Console.Error.WriteLine($"landblock 0x{lbWord:X4} (file 0x{fileId:X8}) not present in client_cell_1.dat");
            return false;
        }

        var cell = Dats.Cell!.Get<DatLandblock>(fileId);
        var table = region.LandHeightTable; // 256 floats; byte height index -> world Z (m)

        const int VertexDim = 9, CellDim = 8, CellSize = 24; // 9x9 verts, 8x8 cells, 24m cells (192m block)
        var verts = new List<Vector3>(VertexDim * VertexDim);
        var uvs = new List<Vector2>(VertexDim * VertexDim);
        for (var x = 0; x < VertexDim; x++)
            for (var y = 0; y < VertexDim; y++)
            {
                verts.Add(new Vector3(x * CellSize, y * CellSize, table[cell.Height[x * VertexDim + y]]));
                uvs.Add(new Vector2(x / (float)CellDim, y / (float)CellDim)); // 0..1 across the landblock
            }

        var normals = HeightmeshNormals(verts, VertexDim, CellSize, lbX, lbY, table);

        // Per-cell two triangles; the diagonal is the client's per-cell hash (LandSplit, ConstructPolygons).
        var indices = new List<uint>(CellDim * CellDim * 6);
        for (var x = 0; x < CellDim; x++)
        {
            for (var y = 0; y < CellDim; y++)
            {
                // Vertex index must match how verts are stored above (x-major: x*VertexDim + y), or the
                // per-cell split is computed for the TRANSPOSED cell and picks the wrong diagonal
                // on off-diagonal cells -- which on steep cells flips the interpolated ground height
                // (e.g. buries objects 2-3 m on a cliff cell).
                uint ll = (uint)(x * VertexDim + y), lr = (uint)((x + 1) * VertexDim + y);
                uint tl = (uint)(x * VertexDim + (y + 1)), tr = (uint)((x + 1) * VertexDim + (y + 1));
                // Winding is reversed vs the natural corner order so the up-facing side is the FRONT
                // face: fixing the index transpose flipped the geometric winding, which (with the
                // two-sided material flipping the normal on back faces) lit the ground from below = dark.
                if (!LandSplit.CutsSouthWestToNorthEast(lbX, lbY, x, y))
                    indices.AddRange(new[] { ll, lr, tl, lr, tr, tl });
                else
                    indices.AddRange(new[] { ll, lr, tr, tl, ll, tr });
            }
        }

        var name = $"land_0x{lbWord:X4}";
        // Control maps are NOT per-block: ExportRegion bakes one continuous region idx/wt texture
        // (BakeRegionControl) sampled by world position, so there are no per-block seams. This just
        // builds the heightmesh; the UE material samples the shared region control by world position.
        var gltf = new Gltf(outDir);
        gltf.AddHeightmeshUV(name, verts, normals, uvs, indices);
        var (path, tris, vc) = gltf.Write(outDir, name);

        if (verbose)
        {
            float zmin = float.MaxValue, zmax = float.MinValue;
            foreach (var v in verts) { zmin = Math.Min(zmin, v.Z); zmax = Math.Max(zmax, v.Z); }
            Console.WriteLine($"exported {name}: {vc} verts, {tris} tris, landblock=({lbX},{lbY}) " +
                              $"origin=({lbX * 192},{lbY * 192})m z=[{zmin:0.##}..{zmax:0.##}]m");
            Console.WriteLine($"  -> {path}");
        }
        return true;
    }

    // Central-difference vertex normals over the height grid, in AC Z-up space (AddHeightmesh converts).
    // Cache of CellLandblocks by word, for reading neighbour heights during normal computation.
    private static readonly Dictionary<int, DatLandblock?> _cellCache = new();

    private static DatLandblock? GetCellCached(int lbX, int lbY)
    {
        if (lbX < 0 || lbX > 0xFF || lbY < 0 || lbY > 0xFF) return null;
        int word = (lbX << 8) | lbY;
        if (_cellCache.TryGetValue(word, out var c)) return c;
        var fileId = ((uint)word << 16) | 0xFFFF;
        DatLandblock? cell = Dats.Cell!.Contains(fileId)
            ? Dats.Cell!.Get<DatLandblock>(fileId)
            : null;
        _cellCache[word] = cell;
        return cell;
    }

    // Region-aware vertex normals: at the block edges, read the adjacent landblock's heights (AC shares
    // boundary vertices, so this block's x=0 row is the west neighbour's x=8 row). That makes the central
    // difference correct at edges, so both blocks compute the SAME normal at a shared vertex -- no shading
    // seam between landblock meshes. Falls back to one-sided at the region/world edge (no neighbour).
    private static List<Vector3> HeightmeshNormals(List<Vector3> verts, int dim, int cellSize, int lbX, int lbY, IReadOnlyList<float> table)
    {
        int last = dim - 1; // 8
        float H(int gx, int gy)
        {
            if (gx >= 0 && gx < dim && gy >= 0 && gy < dim) return verts[gx * dim + gy].Z;
            int nbX = lbX, nbY = lbY, vx = gx, vy = gy;
            if (gx < 0) { nbX = lbX - 1; vx = gx + last; }        // gx=-1 -> west neighbour vx=7
            else if (gx >= dim) { nbX = lbX + 1; vx = gx - last; } // gx=9 -> east neighbour vx=1
            if (gy < 0) { nbY = lbY - 1; vy = gy + last; }
            else if (gy >= dim) { nbY = lbY + 1; vy = gy - last; }
            var cell = GetCellCached(nbX, nbY);
            if (cell == null) return verts[Math.Clamp(gx, 0, last) * dim + Math.Clamp(gy, 0, last)].Z; // edge of world
            return table[cell.Height[vx * dim + vy]];
        }
        var n = new List<Vector3>(verts.Count);
        for (var x = 0; x < dim; x++)
            for (var y = 0; y < dim; y++)
            {
                var dzdx = (H(x + 1, y) - H(x - 1, y)) / (2f * cellSize);
                var dzdy = (H(x, y + 1) - H(x, y - 1)) / (2f * cellSize);
                n.Add(Vector3.Normalize(new Vector3(-dzdx, -dzdy, 1f)));
            }
        return n;
    }

    private static readonly JsonSerializerOptions Json = new() { WriteIndented = true };
}
