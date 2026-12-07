using System.Numerics;
using System.Text.Json;
using System.Drawing;
using System.Drawing.Imaging;

using DatPipe.Dat;

namespace DatPipe;

internal static partial class Exporter
{
    // ---- minimal glTF 2.0 builder (one bufferView per accessor) ----
    private sealed partial class Gltf
    {
        // acclient's D3D9 material emissive is display-referred: Luminosity=1 keeps
        // the source texture at full output regardless of scene lighting. Mattekar's
        // fixed manual exposure is EV -4, so scene-linear emissive needs the exact
        // inverse 2^4 gain to preserve that authored meaning through UE's exposure.
        private const float AcEmissiveExposureCompensation = 16.0f;
        private readonly List<byte> _bin = new();
        private readonly List<object> _bufferViews = new();
        private readonly List<object> _accessors = new();
        private readonly List<object> _meshes = new();
        private readonly List<object> _materials = new();
        private readonly List<object> _nodes = new();
        private readonly List<int> _sceneNodes = new();
        private readonly Dictionary<uint, int> _materialBySurface = new();
        private readonly List<object> _images = new();
        private readonly List<object> _textures = new();
        // Keyed by (textureId, clipMap): a ClipMap surface needs the AC 1-bit cutout baked into the PNG
        // (index<8 -> transparent), so the same texture id used clipped vs unclipped is a different image.
        private readonly Dictionary<(uint texId, bool clip), int> _textureByTexId = new();
        // surface OrigTextureId (0x05.. SurfaceTexture) -> the glTF material/slot name we
        // emitted for that surface. The bridge publishes runtime texture-map overrides keyed
        // by OrigTextureId (CPhysicsPart::SetTextureMap old_tex), so the UE side maps an
        // override's old_tex -> this slot name to know which material to re-skin.
        private readonly Dictionary<uint, string> _origTexToSlot = new();
        private readonly string _outDir;
        private bool _usesEmissiveStrength;

        public Gltf(string outDir) => _outDir = outDir;

        // SurfaceTexture (0x05) old -> new: draw each surface whose texture is old with new instead, as a
        // weenie's ClothingTable texture changes draw an item's world model in another material (#4293). The
        // material slots stay named by surface, so the export still tags parts by retail surface.
        public IReadOnlyDictionary<uint, uint> Retexture { get; init; } = new Dictionary<uint, uint>();

        // OrigTextureId (hex string) -> material slot name, for the override sidecar.
        public IReadOnlyDictionary<uint, string> OrigTexToSlot => _origTexToSlot;

        // Material slot name -> (paletted 0x06 texture id, its DefaultPaletteId 0x04, the
        // surface's OrigTextureId 0x05) for every PALETTE-INDEXED surface this glTF
        // references. The tinting runtime resolves the slot's CURRENT texture through the
        // orig 0x05 (a runtime TextureChange override may have replaced it) before picking
        // the index map + palette family -- tinting the default would clobber armor
        // re-texturing with the naked-body texture.
        public IReadOnlyDictionary<string, (uint texId, uint palId, uint origTex)> PalSlots => _palSlots;
        private readonly Dictionary<string, (uint, uint, uint)> _palSlots = new();
        // Stable material-slot identity for ADR 0016 P6A. The slot name only transports the
        // Surface DID; semantic response is resolved from surface_response.json, never from text.
        public IReadOnlyDictionary<string, (uint surfaceDid, uint gfxDid)> SurfaceSlots => _surfaceSlots;
        private readonly Dictionary<string, (uint, uint)> _surfaceSlots = new();
        private readonly Dictionary<uint, uint> _surfaceGfxContext = new();

        public int MaterialCount => _materials.Count;
        // Distinct textures referenced by THIS glTF (not disk writes -- the textures/
        // dir is shared across export-all, so disk-write counts under-report).
        public int TextureCount => _textureByTexId.Count;

        /// <summary>Build a mesh (one primitive per surface) from a single GfxObj. Returns mesh index, or -1 if empty.</summary>
        public int AddGfxObj(DatGfxObj g, uint gfxId)
        {
            var bySurface = new Dictionary<uint, SurfaceMesh>();
            Accumulate(bySurface, g, gfxId, partKey: 0, xf: null);
            return BuildMesh(bySurface, $"0x{gfxId:X8}");
        }

        /// <summary>Build ONE merged mesh from a Setup's parts, baking each part's placement-frame
        /// transform (+ default scale) into the vertices, so each setup_id maps to a single
        /// StaticMesh on import. Adds a node referencing it.</summary>
        public void AddSetupMerged(DatSetup setup, uint setupId)
        {
            // AC assembles a static/at-rest object from its Resting (101) placement frame when present,
            // falling back to Default (0) -- this matches how the client (and ACViewer's Setup ctor:
            // Placement.Resting ?? Placement.Default) poses a placed object. Using Default(0)
            // unconditionally baked sunk geometry for objects whose Resting frame lifts the parts above
            // the object origin: e.g. the Holtburg banner (0x020006EF) is a HasParent, top-attached model
            // whose part hangs ~4.75m below the origin and whose Resting frame translates it +4.66m so the
            // pole base lands on the ground. Without Resting it sank ~4.66m into the terrain.
            //
            // This canonical bake is only correct for objects the client ALSO poses with that frame
            // (placed/ground objects). The client picks the placement frame per object STATE
            // (CPartArray::SetPlacementFrame): wielded weapons get their wield frame (1/2/3...), which
            // for most melee weapons differs from Resting by a large rotation. ExportAll additionally
            // bakes a mesh VARIANT per distinct placement frame (setup_0x.._p<key>) and the UE runtime
            // picks by the object's live placement_id (bridge protocol v9). See ExportAll.
            AddSetupPlacement(setup, setupId, CanonicalFrames(setup));
        }

        /// <summary>The frame list AddSetupMerged bakes by default: Resting ?? Default ?? first.</summary>
        public static IReadOnlyList<DatFrame>? CanonicalFrames(DatSetup setup)
        {
            const int RestingPlacement = 101, DefaultPlacement = 0;
            if (!setup.PlacementFrames.TryGetValue(RestingPlacement, out var placement) &&
                !setup.PlacementFrames.TryGetValue(DefaultPlacement, out placement))
                placement = setup.PlacementFrames.Values.FirstOrDefault();
            return placement;
        }

        /// <summary>AddSetupMerged with an explicit per-part frame list (one placement's pose).</summary>
        public void AddSetupPlacement(DatSetup setup, uint setupId,
                                      IReadOnlyList<DatFrame>? frames)
        {
            var bySurface = new Dictionary<uint, SurfaceMesh>();
            for (var i = 0; i < setup.Parts.Count; i++)
            {
                var partId = setup.Parts[i];
                if ((partId >> 24) != 0x01 || !Dats.Portal.Contains(partId))
                    continue; // non-GfxObj part (e.g. 0xFFFFFFFF placeholder)

                var g = Dats.Portal.Get<DatGfxObj>(partId);
                var scale = i < setup.DefaultScale.Count ? setup.DefaultScale[i] : Vector3.One;
                var frame = frames is not null && i < frames.Count ? frames[i] : null;
                (Quaternion rot, Vector3 scale, Vector3 trans)? xf =
                    frame is not null ? (frame.Orientation, scale, frame.Origin)
                    : scale != Vector3.One ? (Quaternion.Identity, scale, Vector3.Zero)
                    : null;
                Accumulate(bySurface, g, partId, partKey: i, xf: xf);
            }
            var mesh = BuildMesh(bySurface, $"setup_0x{setupId:X8}");
            if (mesh >= 0) AddNode(mesh, null);
        }

        /// <summary>Add one GfxObj's triangles into a shared per-surface accumulator (keyed by AC
        /// surface id), optionally transforming each vertex. partKey keeps dedup per source part.</summary>
        private void Accumulate(Dictionary<uint, SurfaceMesh> bySurface, DatGfxObj g, uint gfxId, int partKey,
                                (Quaternion rot, Vector3 scale, Vector3 trans)? xf)
        {
            foreach (var surfaceId in g.Surfaces)
            {
                if (!_surfaceGfxContext.TryAdd(surfaceId, gfxId) &&
                    _surfaceGfxContext[surfaceId] != gfxId)
                    _surfaceGfxContext[surfaceId] = 0;
            }
            AccumulateGeom(bySurface, g.Polygons, DrawingPortalPolygons(g), g.VertexArray, g.Surfaces,
                           partKey, xf);
        }

        /// <summary>Build ONE mesh from an EnvCell CellStruct with one primitive per variant-aware
        /// slot CLASS (see EnvCells.ExportRegion): each polygon's PosSurface index is looked up in
        /// the class containing it and accumulated into that class's bucket. Buckets live in a List
        /// indexed by class ordinal (NOT a dictionary), so primitives are emitted in deterministic
        /// class order; each primitive's material is the class's representative surface id. Returns
        /// the mesh index, or -1 if empty.</summary>
        public int AddCellStructByClass(DatCellStruct cs,
                                        IReadOnlyList<(uint repId, int[] memberIndices)> slots, string name)
        {
            if (slots.Count == 0) return -1;
            var byClass = AccumulateCellStruct(cs, slots, name);
            return BuildMesh(byClass.Select((sm, ord) => (slots[ord].repId, sm)), name);
        }

        private static List<SurfaceMesh> AccumulateCellStruct(DatCellStruct cs,
            IReadOnlyList<(uint repId, int[] memberIndices)> slots, string name)
        {
            var indexToClass = new Dictionary<int, int>();
            var byClass = new List<SurfaceMesh>(slots.Count);
            for (var ord = 0; ord < slots.Count; ord++)
            {
                foreach (var m in slots[ord].memberIndices) indexToClass[m] = ord;
                byClass.Add(new SurfaceMesh());
            }
            foreach (var poly in cs.Polygons.Values)
            {
                // Poly filter must stay in lockstep with EnvCells' used-index predicate -- see the
                // INVARIANT note there; a divergence silently shifts every later slot index.
                // Keep both authored sides and their material slots; a NoPos portal with no
                // negative stream still has no drawable side and must disappear.
                if (poly.VertexIds.Count < 3) continue;
                foreach (var face in CellDrawFaces(poly))
                {
                    var surfaceIndex = DrawSurfaceIndex(poly, face);
                    if (!indexToClass.TryGetValue(surfaceIndex, out var ord))
                    {
                        // Shouldn't happen: the classes cover every index used by a >=3-vertex polygon.
                        Console.Error.WriteLine($"  warn: {name}: polygon surface {surfaceIndex} " +
                                                "not in any slot class; bucketing into class 0");
                        ord = 0;
                    }
                    AccumulatePoly(byClass[ord], poly, cs.VertexArray, partKey: 0, xf: null,
                                   negative: face == PolygonDrawFace.Negative);
                }
            }
            return byClass;
        }

        /// <summary>Shared triangle accumulation for any AC geometry that is (polygons + vertex array +
        /// a surface list), grouped by RESOLVED surface id: GfxObj (its own Surfaces) and Setup parts.
        /// partKey dedups per source part.</summary>
        private void AccumulateGeom(Dictionary<uint, SurfaceMesh> bySurface,
                                    IEnumerable<KeyValuePair<ushort, DatPolygon>> polygons,
                                    IReadOnlySet<ushort> drawingPortals,
                                    DatVertexArray vertexArray, IReadOnlyList<uint> surfaces, int partKey,
                                    (Quaternion rot, Vector3 scale, Vector3 trans)? xf)
        {
            foreach (var (polygonId, poly) in polygons)
            {
                if (poly.VertexIds.Count < 3) continue;
                foreach (var face in ObjectDrawFaces(poly, surfaces, drawingPortals.Contains(polygonId)))
                {
                    var surfaceIndex = DrawSurfaceIndex(poly, face);
                    uint surfaceId = surfaceIndex >= 0 && surfaceIndex < surfaces.Count
                        ? surfaces[surfaceIndex] : 0u;
                    AccumulatePoly(GetOrAdd(bySurface, surfaceId), poly, vertexArray, partKey, xf,
                                   negative: face == PolygonDrawFace.Negative);
                }
            }
        }

        /// <summary>Fan-triangulate one polygon ((0,k,k+1)) into a SurfaceMesh accumulator,
        /// optionally transforming each vertex. Caller has already picked the bucket.</summary>
        private static void AccumulatePoly(SurfaceMesh sm, DatPolygon poly, DatVertexArray vertexArray,
                                           int partKey, (Quaternion rot, Vector3 scale, Vector3 trans)? xf,
                                           bool negative = false)
        {
            var n = poly.VertexIds.Count;
            Span<int> corner = stackalloc int[3];
            for (var k = 1; k < n - 1; k++)
            {
                (corner[0], corner[1], corner[2]) = TriangleCorners(k, negative);
                foreach (var c in corner)
                {
                    short vId = poly.VertexIds[c];
                    byte uvIdx = DrawUvIndex(poly.PosUVIndices, poly.NegUVIndices, c, negative);
                    sm.Indices.Add(sm.Vertex(vertexArray.Vertices[(ushort)vId], partKey, vId, uvIdx, xf,
                                             reverseNormal: negative));
                }
            }
        }

        /// <summary>Emit a mesh (one primitive per surface) from a per-surface accumulator.
        /// Returns mesh index, or -1 if empty.</summary>
        private int BuildMesh(Dictionary<uint, SurfaceMesh> bySurface, string name)
            => BuildMesh(bySurface.Select(kv => (kv.Key, kv.Value)), name);

        /// <summary>Emit a mesh (one primitive per (surfaceId, accumulator) part, in the given
        /// order). Returns mesh index, or -1 if empty.</summary>
        private int BuildMesh(IEnumerable<(uint surfaceId, SurfaceMesh sm)> parts, string name)
        {
            var primitives = new List<object>();
            foreach (var (surfaceId, sm) in parts)
            {
                if (sm.Indices.Count == 0) continue;
                primitives.Add(new Dictionary<string, object>
                {
                    ["attributes"] = new Dictionary<string, int>
                    {
                        ["POSITION"] = AddVec3(sm.Positions, position: true),
                        ["NORMAL"] = AddVec3(sm.Normals, position: false),
                        ["TEXCOORD_0"] = AddVec2(sm.UVs),
                    },
                    ["indices"] = AddIndices(sm.Indices),
                    ["material"] = Material(surfaceId),
                });
            }
            // glTF requires mesh.primitives to be non-empty; skip geometry-less meshes.
            if (primitives.Count == 0) return -1;
            _meshes.Add(new Dictionary<string, object> { ["name"] = name, ["primitives"] = primitives });
            return _meshes.Count - 1;
        }

        /// <summary>Harvest carrier: one primitive per surface id, all sharing a single throwaway
        /// triangle, each bound to that surface's material via Material() (which exports the surface's
        /// texture + defines its material JSON). Lets gen_shared_materials harvest a shared MIC for
        /// every listed surface -- used for envcell per-cell tileset surfaces never baked into a mesh.
        /// Returns the primitive (surface) count.</summary>
        public int AddSurfaceCarrier(IReadOnlyCollection<uint> surfaceIds, string name)
        {
            if (surfaceIds.Count == 0) return 0;
            // One shared throwaway triangle reused by every primitive (glTF permits shared accessors);
            // the carrier mesh is dropped at harvest -- only its material/texture defs are kept.
            var posAcc = AddVec3(new List<Vector3> { new(0, 0, 0), new(1, 0, 0), new(0, 1, 0) }, position: true);
            var nrmAcc = AddVec3(new List<Vector3> { new(0, 0, 1), new(0, 0, 1), new(0, 0, 1) }, position: false);
            var uvAcc = AddVec2(new List<Vector2> { new(0, 0), new(1, 0), new(0, 1) });
            var idxAcc = AddIndices(new List<uint> { 0, 1, 2 });
            var primitives = new List<object>(surfaceIds.Count);
            foreach (var sid in surfaceIds)
                primitives.Add(new Dictionary<string, object>
                {
                    ["attributes"] = new Dictionary<string, int>
                        { ["POSITION"] = posAcc, ["NORMAL"] = nrmAcc, ["TEXCOORD_0"] = uvAcc },
                    ["indices"] = idxAcc,
                    ["material"] = Material(sid),
                });
            _meshes.Add(new Dictionary<string, object> { ["name"] = name, ["primitives"] = primitives });
            AddNode(_meshes.Count - 1, null);
            return primitives.Count;
        }

        public void AddNode(int mesh, DatFrame? frame, Vector3? scale = null)
        {
            var node = new Dictionary<string, object> { ["mesh"] = mesh };
            if (frame is not null)
            {
                node["translation"] = new[] { frame.Origin.X, frame.Origin.Y, frame.Origin.Z };
                var q = frame.Orientation;
                node["rotation"] = new[] { q.X, q.Y, q.Z, q.W };
            }
            if (scale is { } s && (s.X != 1 || s.Y != 1 || s.Z != 1))
                node["scale"] = new[] { s.X, s.Y, s.Z };
            _nodes.Add(node);
            _sceneNodes.Add(_nodes.Count - 1);
        }

        /// <summary>Add a heightfield mesh (terrain) from AC Z-up positions+normals, 0..1 UVs (across the
        /// landblock -- used to sample the splat control map) and a triangle index list, with a plain
        /// double-sided material. The runtime overrides the material with a per-landblock splat instance
        /// that tiles real per-type textures by world position and blends them by the control map. Applies
        /// the same (x,y,z)->(x,z,-y) AC->glTF conversion as model geometry so terrain shares the runtime frame.</summary>
        public void AddHeightmeshUV(string name, List<Vector3> acPositions, List<Vector3> acNormals,
            List<Vector2> uvs, List<uint> indices)
        {
            var pos = new List<Vector3>(acPositions.Count);
            foreach (var p in acPositions) pos.Add(new Vector3(p.X, p.Z, -p.Y));
            var nrm = new List<Vector3>(acNormals.Count);
            foreach (var nv in acNormals) nrm.Add(new Vector3(nv.X, nv.Z, -nv.Y));
            var prim = new Dictionary<string, object>
            {
                ["attributes"] = new Dictionary<string, int>
                {
                    ["POSITION"] = AddVec3(pos, position: true),
                    ["NORMAL"] = AddVec3(nrm, position: false),
                    ["TEXCOORD_0"] = AddVec2(uvs),
                },
                ["indices"] = AddIndices(indices),
                ["material"] = TerrainMaterial(),
            };
            _meshes.Add(new Dictionary<string, object> { ["name"] = name, ["primitives"] = new List<object> { prim } });
            AddNode(_meshes.Count - 1, null);
        }

        // Plain double-sided matte material (one per landblock). The runtime swaps in a per-landblock
        // splat material instance; this is just a sensible default if imported without that override.
        private int TerrainMaterial()
        {
            _materials.Add(new Dictionary<string, object>
            {
                ["name"] = "terrain",
                ["doubleSided"] = true,
                ["pbrMetallicRoughness"] = new Dictionary<string, object>
                {
                    ["baseColorFactor"] = new[] { 0.30, 0.34, 0.22, 1.0 },
                    ["metallicFactor"] = 0.0, ["roughnessFactor"] = 1.0,
                },
                ["extensions"] = SpecularOff(),
            });
            return _materials.Count - 1;
        }

        public (string gltfPath, int tris, int verts) Write(string outDir, string name)
        {
            // Only emit arrays that are non-empty -- glTF 2.0 requires minItems 1 for
            // each, so a degenerate asset (no geometry) must omit them entirely.
            var binName = name + ".bin";
            var doc = new Dictionary<string, object>
            {
                ["asset"] = new Dictionary<string, object> { ["version"] = "2.0", ["generator"] = "datpipe" },
            };
            if (_nodes.Count > 0)
            {
                doc["scene"] = 0;
                doc["scenes"] = new[] { new Dictionary<string, object> { ["nodes"] = _sceneNodes.ToArray() } };
                doc["nodes"] = _nodes;
            }
            if (_meshes.Count > 0) doc["meshes"] = _meshes;
            if (_materials.Count > 0)
            {
                doc["materials"] = _materials;
                var extensions = new List<string> { "KHR_materials_specular" };
                if (_usesEmissiveStrength) extensions.Add("KHR_materials_emissive_strength");
                doc["extensionsUsed"] = extensions;
            }
            if (_accessors.Count > 0) doc["accessors"] = _accessors;
            if (_bufferViews.Count > 0) doc["bufferViews"] = _bufferViews;
            if (_bin.Count > 0)
                doc["buffers"] = new[] { new Dictionary<string, object> { ["uri"] = binName, ["byteLength"] = _bin.Count } };
            if (_textures.Count > 0)
            {
                doc["images"] = _images;
                doc["textures"] = _textures;
                doc["samplers"] = new[] { new Dictionary<string, object>() }; // default sampler (repeat/linear)
            }

            var gltfPath = Path.Combine(outDir, name + ".gltf");
            File.WriteAllText(gltfPath, JsonSerializer.Serialize(doc, JsonOpts));
            if (_bin.Count > 0) File.WriteAllBytes(Path.Combine(outDir, binName), _bin.ToArray());

            return (gltfPath, _triCount, _vertCount);
        }

        private static readonly JsonSerializerOptions JsonOpts = new() { WriteIndented = true };

        private int _vertCount, _triCount;

        // AC's high-res texture patch ships in client_highres.dat (Dats.HighRes). Most object
        // Texture (0x06) ids live ONLY there, so a portal-only lookup resolves them to nothing and
        // the surface falls back to ColorValue (0 = black). This checks both.
        private static bool DatHas(uint id) =>
            Dats.Portal.Contains(id) ||
            (Dats.HighRes?.Contains(id) ?? false);

        private int Material(uint surfaceId)
        {
            if (_materialBySurface.TryGetValue(surfaceId, out var idx)) return idx;

            var slotName = $"surface_0x{surfaceId:X8}";
            if (surfaceId != 0)
                _surfaceSlots[slotName] = (surfaceId,
                    _surfaceGfxContext.GetValueOrDefault(surfaceId));

            var pbr = new Dictionary<string, object> { ["metallicFactor"] = 0.0, ["roughnessFactor"] = 1.0 };
            var mat = new Dictionary<string, object>
            {
                ["name"] = slotName,
                ["doubleSided"] = false,
                ["pbrMetallicRoughness"] = pbr,
                ["extensions"] = SpecularOff(),
            };

            // Surface(0x08) -> SurfaceTexture(0x05) -> Texture(0x06); else a solid color.
            if (surfaceId != 0 && DatHas(surfaceId))
            {
                try
                {
                    var surface = ReadSurface(surfaceId);
                    // Record OrigTextureId -> slot for the runtime override sidecar (the
                    // bridge keys overrides by this 0x05 SurfaceTexture id).
                    if ((surface.OrigTextureId >> 24) == 0x05)
                        _origTexToSlot[surface.OrigTextureId] = $"surface_0x{surfaceId:X8}";
                    var type = surface.Type;
                    var isClip = type.HasFlag(SurfaceFlags.Base1ClipMap);
                    var texIndex = -1;
                    var drawn = Retexture.TryGetValue(surface.OrigTextureId, out var changed) ? changed : surface.OrigTextureId;
                    if (ResolveTextureId(drawn) is { } texId && GetTexture(texId, isClip) is var t && t >= 0)
                    {
                        texIndex = t;
                        pbr["baseColorTexture"] = new Dictionary<string, object> { ["index"] = t };
                        // Palette-indexed surface? Record slot -> (texture, default palette) so the
                        // tinting runtime can swap this slot to the LUT material on a palette shift.
                        try
                        {
                            var texRec = ReadImage(texId);
                            if (texRec.Format is PixelFormatId.PFID_INDEX16 or PixelFormatId.PFID_P8 &&
                                texRec.DefaultPaletteId is { } dpal)
                                _palSlots[$"surface_0x{surfaceId:X8}"] =
                                    (texId, dpal, (surface.OrigTextureId >> 24) == 0x05 ? surface.OrigTextureId : 0u);
                        }
                        catch { /* non-fatal: slot just won't be tintable */ }
                    }
                    else
                    {
                        var c = surface.ColorValue; // 0xAARRGGBB
                        pbr["baseColorFactor"] = new[]
                        {
                            ((c >> 16) & 0xFF) / 255f, ((c >> 8) & 0xFF) / 255f, (c & 0xFF) / 255f, ((c >> 24) & 0xFF) / 255f,
                        };
                    }

                    // Transparency (SurfaceFlags flags). Translucent/Alpha -> blended (lifestone, glass);
                    // ClipMap -> 1-bit alpha cutout (windows, fences, foliage). Both beat opaque, which
                    // renders the texture's transparent regions as solid black. AC Translucency is
                    // 0=opaque..1=invisible; alpha = 1-Translucency, multiplied into the texture's own
                    // alpha via baseColorFactor (which scales baseColorTexture).
                    // Precedence: Translucent/Alpha first -> BLEND; pure ClipMap -> MASK. ClipMap+Translucent
                    // co-occurs on only 7 surfaces (datpipe probe-highres), all translucent effects, so BLEND
                    // is right for them. The Alpha/InvAlpha flag asserts the texture carries a real alpha
                    // channel, so BLEND honours it (even at Translucency 0). For a TEXTURED surface the tint is
                    // always white: Surface.Unpack reads ColorValue ONLY for solid surfaces (image surfaces
                    // leave it 0), so {1,1,1,a} loses no tint -- it just scales the texture's own alpha.
                    if (type.HasFlag(SurfaceFlags.Translucent) || type.HasFlag(SurfaceFlags.Alpha) ||
                        type.HasFlag(SurfaceFlags.InvAlpha) || surface.Translucency > 0f)
                    {
                        mat["alphaMode"] = "BLEND";
                        var a = Math.Clamp(1f - surface.Translucency, 0f, 1f);
                        if (texIndex >= 0)
                            pbr["baseColorFactor"] = new[] { 1f, 1f, 1f, a };
                        else if (pbr.TryGetValue("baseColorFactor", out var bo) && bo is float[] bcf)
                            bcf[3] = Math.Min(bcf[3], a);
                    }
                    else if (type.HasFlag(SurfaceFlags.Base1ClipMap))
                    {
                        mat["alphaMode"] = "MASK";
                        mat["alphaCutoff"] = 0.5; // AC clipmaps are 1-bit alpha
                    }

                    // Luminous: self-illuminated (lifestone glow, lamps, signs). Drive glTF emissive from
                    // the same texture/colour, scaled by Luminosity (clamped to the core glTF 0..1 range).
                    if (type.HasFlag(SurfaceFlags.Luminous) || surface.Luminosity > 0f)
                    {
                        var l = Math.Clamp(surface.Luminosity > 0f ? surface.Luminosity : 1f, 0f, 1f);
                        mat["emissiveFactor"] = new[] { l, l, l };
                        if (texIndex >= 0)
                            mat["emissiveTexture"] = new Dictionary<string, object> { ["index"] = texIndex };
                        var extensions = (Dictionary<string, object>)mat["extensions"];
                        extensions["KHR_materials_emissive_strength"] = new Dictionary<string, object>
                        {
                            ["emissiveStrength"] = AcEmissiveExposureCompensation,
                        };
                        _usesEmissiveStrength = true;
                    }
                }
                catch { /* fall back to the plain default material */ }
            }

            _materials.Add(mat);
            idx = _materials.Count - 1;
            _materialBySurface[surfaceId] = idx;
            return idx;
        }

        // AC's renderer was Gouraud diffuse -- world geometry has NO specular response.
        // glTF dielectrics default to F0=0.04 (UE Specular 0.5), which reads as a white
        // sheen the original client never had; kill it at the source on every material.
        private static Dictionary<string, object> SpecularOff() => new()
        {
            ["KHR_materials_specular"] = new Dictionary<string, object> { ["specularFactor"] = 0.0 },
        };

        private static uint? ResolveTextureId(uint t)
        {
            if (t == 0) return null;
            var hi = (byte)(t >> 24);
            if (hi == 0x05 && DatHas(t))
            {
                var st = ReadImgTex(t);
                return st.Textures.Count > 0 ? st.Textures[0] : null;
            }
            return hi == 0x06 ? t : null;
        }

        /// <summary>glTF texture index for an AC Texture id (exports the PNG once), or -1 on failure.
        /// clip applies AC's ClipMap 1-bit cutout for paletted textures (see ExportPng).</summary>
        private int GetTexture(uint texId, bool clip)
        {
            if (_textureByTexId.TryGetValue((texId, clip), out var idx)) return idx;
            var uri = ExportPng(texId, clip);
            if (uri is null) return -1;
            _images.Add(new Dictionary<string, object> { ["uri"] = uri });
            _textures.Add(new Dictionary<string, object> { ["source"] = _images.Count - 1, ["sampler"] = 0 });
            idx = _textures.Count - 1;
            _textureByTexId[(texId, clip)] = idx;
            return idx;
        }

        /// <summary>Decode an AC Texture to PNG/JPG under &lt;out&gt;/textures/ (deduped on disk). Returns the relative uri or null.</summary>
        private string? ExportPng(uint texId, bool clip)
        {
            if (!DatHas(texId)) return null;
            try
            {
                var tex = ReadImage(texId);

                // ClipMap + paletted (INDEX16/P8): the generic ImageDecode.Export reads alpha straight from the
                // palette (opaque for foliage palettes), so the leaf billboard exports with NO cutout and the
                // MASK alpha-test has nothing to bite -> a solid rectangle. AC's renderer instead keys palette
                // indices < 8 to fully transparent for clipmaps (ACViewer TextureCache.IndexToColor). Bake that
                // cutout ourselves so the cutout matches the client. (DXT clipmaps already carry real alpha.)
                if (clip && tex.DefaultPaletteId is { } palId &&
                    tex.Format is PixelFormatId.PFID_INDEX16 or PixelFormatId.PFID_P8)
                {
                    var rel = $"textures/{texId:X8}_clip.png";
                    var dir = Path.Combine(_outDir, "textures");
                    var full = Path.Combine(dir, $"{texId:X8}_clip.png");
                    if (!File.Exists(full))
                    {
                        Directory.CreateDirectory(dir);
                        ExportClipmapPaletted(tex, palId, full);
                    }
                    return File.Exists(full) ? rel : null;
                }

                var ext = tex.Format == PixelFormatId.PFID_CUSTOM_RAW_JPEG ? "jpg" : "png";
                var relPath = $"textures/{texId:X8}.{ext}";
                var d = Path.Combine(_outDir, "textures");
                var f = Path.Combine(d, $"{texId:X8}.{ext}");
                if (!File.Exists(f))
                {
                    Directory.CreateDirectory(d);
                    // ImageDecode reads a paletted image's palette from PortalDat, so a
                    // highres paletted texture needs its palette in portal. Verified safe: client_highres.dat
                    // holds ONLY 0x06 textures (0 palettes), and all 2,078 paletted textures across every
                    // setup have their palette in portal (datpipe probe-highres) -- so this never throws here.
                    // If a future dataset broke that, the catch below logs a distinct "decode failed" warning.
                    ImageDecode.Export(tex, d); // writes <Id:X8>.png (or .jpg for raw jpeg)
                }
                return File.Exists(f) ? relPath : null;
            }
            catch (Exception ex)
            {
                Console.Error.WriteLine($"  warn: texture 0x{texId:X8} decode failed: {ex.Message}");
                return null;
            }
        }

        // Decode a paletted (INDEX16/P8) texture to RGBA PNG, keying palette indices < 8 to fully transparent
        // (AC's ClipMap cutout, retail ImgTex_CopyIntoData 0x53F9C0). Index read order is the image's own
        // (INDEX16 = Int16/pixel, P8 = byte/pixel); the palette is read from PortalDat, as ImageDecode does.
        private static void ExportClipmapPaletted(RenderSurface tex, uint palId, string outPath)
        {
            var pal = Dats.Portal.Get<DatPalette>(palId).Colors; // ARGB per index
            using var br = new BinaryReader(new MemoryStream(tex.SourceData));
            using var bmp = new Bitmap(tex.Width, tex.Height, PixelFormat.Format32bppArgb);
            for (var y = 0; y < tex.Height; y++)
                for (var x = 0; x < tex.Width; x++)
                {
                    int index = tex.Format == PixelFormatId.PFID_INDEX16 ? br.ReadInt16() : br.ReadByte();
                    // index < 8 are AC's clipmap key colors -> transparent. A bad/out-of-range index (the
                    // reference indexes unguarded and would throw) is treated the same -> transparent, so a
                    // malformed texel degrades to a hole rather than aborting the whole texture decode.
                    if ((uint)index < RuntimeContentArchive.ClipMapKeyIndexLimit || index >= pal.Count) { bmp.SetPixel(x, y, Color.Transparent); continue; }
                    var c = pal[index];
                    bmp.SetPixel(x, y, Color.FromArgb(
                        (int)((c >> 24) & 0xFF), (int)((c >> 16) & 0xFF), (int)((c >> 8) & 0xFF), (int)(c & 0xFF)));
                }
            bmp.Save(outPath, ImageFormat.Png);
        }

        // Export a paletted (INDEX16/P8) texture's raw palette INDICES as an RG-encoded PNG
        // (R = index low byte, G = index high byte, B = 0, A = 255) under <out>/palidx/.
        // AC palette indices go to 2047, so one 8-bit channel can't hold them; the LUT
        // material reconstructs idx = R*255 + G*255*256. The importer must keep this
        // texture uncompressed (block compression would corrupt indices), sRGB off,
        // no mips, nearest-filtered. Returns the relative uri, or null.
        // Read a 0x06 Texture (portal or highres), or null if absent/unreadable.
        public static RenderSurface? ReadTex(uint texId)
        {
            try { return DatHas(texId) ? ReadImage(texId) : null; }
            catch { return null; }
        }

        public static string? ExportPalIndexMap(string outDir, uint texId)
        {
            if (!DatHas(texId)) return null;
            var tex = ReadImage(texId);
            if (tex.Format is not (PixelFormatId.PFID_INDEX16 or PixelFormatId.PFID_P8)) return null;
            var rel = $"palidx/{texId:X8}_idx.png";
            var full = Path.Combine(outDir, "palidx", $"{texId:X8}_idx.png");
            if (File.Exists(full)) return rel;
            Directory.CreateDirectory(Path.Combine(outDir, "palidx"));
            using var br = new BinaryReader(new MemoryStream(tex.SourceData));
            using var bmp = new Bitmap(tex.Width, tex.Height, PixelFormat.Format32bppArgb);
            for (var y = 0; y < tex.Height; y++)
                for (var x = 0; x < tex.Width; x++)
                {
                    int index = tex.Format == PixelFormatId.PFID_INDEX16 ? br.ReadUInt16() : br.ReadByte();
                    bmp.SetPixel(x, y, Color.FromArgb(255, index & 0xFF, (index >> 8) & 0xFF, 0));
                }
            bmp.Save(full, ImageFormat.Png);
            return rel;
        }

        private SurfaceMesh GetOrAdd(Dictionary<uint, SurfaceMesh> map, uint key)
        {
            if (!map.TryGetValue(key, out var sm)) { sm = new SurfaceMesh(); map[key] = sm; }
            return sm;
        }

        private int AddVec3(List<Vector3> data, bool position)
        {
            var bvOffset = Align();
            Vector3 min = new(float.MaxValue), max = new(float.MinValue);
            foreach (var v in data)
            {
                Write(v.X); Write(v.Y); Write(v.Z);
                min = Vector3.Min(min, v); max = Vector3.Max(max, v);
            }
            if (position) _vertCount += data.Count;
            var bv = AddBufferView(bvOffset, _bin.Count - bvOffset, 34962);
            var acc = new Dictionary<string, object>
            {
                ["bufferView"] = bv, ["componentType"] = 5126, ["count"] = data.Count, ["type"] = "VEC3",
            };
            if (position)
            {
                acc["min"] = new[] { min.X, min.Y, min.Z };
                acc["max"] = new[] { max.X, max.Y, max.Z };
            }
            _accessors.Add(acc);
            return _accessors.Count - 1;
        }

        private int AddVec2(List<Vector2> data)
        {
            var bvOffset = Align();
            foreach (var v in data) { Write(v.X); Write(v.Y); }
            var bv = AddBufferView(bvOffset, _bin.Count - bvOffset, 34962);
            _accessors.Add(new Dictionary<string, object>
            {
                ["bufferView"] = bv, ["componentType"] = 5126, ["count"] = data.Count, ["type"] = "VEC2",
            });
            return _accessors.Count - 1;
        }

        private int AddIndices(List<uint> data)
        {
            var bvOffset = Align();
            foreach (var i in data) Write(i);
            _triCount += data.Count / 3;
            var bv = AddBufferView(bvOffset, _bin.Count - bvOffset, 34963);
            _accessors.Add(new Dictionary<string, object>
            {
                ["bufferView"] = bv, ["componentType"] = 5125, ["count"] = data.Count, ["type"] = "SCALAR",
            });
            return _accessors.Count - 1;
        }

        private int AddBufferView(int offset, int length, int target)
        {
            _bufferViews.Add(new Dictionary<string, object>
            {
                ["buffer"] = 0, ["byteOffset"] = offset, ["byteLength"] = length, ["target"] = target,
            });
            return _bufferViews.Count - 1;
        }

        private int Align()
        {
            while (_bin.Count % 4 != 0) _bin.Add(0);
            return _bin.Count;
        }

        private void Write(float f) => _bin.AddRange(BitConverter.GetBytes(f));
        private void Write(uint u) => _bin.AddRange(BitConverter.GetBytes(u));
        private void Write(ushort u) => _bin.AddRange(BitConverter.GetBytes(u));
    }

    /// <summary>Per-surface vertex/index accumulator with (vertexId, uvIndex) de-duplication.</summary>
    private sealed class SurfaceMesh
    {
        public readonly List<Vector3> Positions = new();
        public readonly List<Vector3> Normals = new();
        public readonly List<Vector2> UVs = new();
        public readonly List<uint> Indices = new();
        // Source part index per unique vertex (parallels Positions). Used only by the
        // skinned path to bind each vertex rigidly to its part's bone; the static merged
        // path ignores it. partKey == the Setup part index passed to Vertex().
        public readonly List<int> PartOfVertex = new();
        private readonly Dictionary<(int, short, byte, bool), uint> _map = new();

        public uint Vertex(DatVertex v, int partKey, short vId, byte uvIdx,
                           (Quaternion rot, Vector3 scale, Vector3 trans)? xf,
                           bool reverseNormal = false)
        {
            var key = (partKey, vId, uvIdx, reverseNormal);
            if (_map.TryGetValue(key, out var idx)) return idx;
            idx = (uint)Positions.Count;
            PartOfVertex.Add(partKey);
            var pos = v.Origin;
            var nrm = reverseNormal ? -v.Normal : v.Normal;
            if (xf is { } t)
            {
                pos = Vector3.Transform(pos * t.scale, t.rot) + t.trans; // scale, rotate, translate
                nrm = Vector3.Transform(nrm, t.rot);                     // rotation preserves length
            }
            // AC is right-handed Z-up; glTF is right-handed Y-up. Convert
            // (x, y, z) -> (x, z, -y) so UE imports the model upright.
            pos = new Vector3(pos.X, pos.Z, -pos.Y);
            nrm = new Vector3(nrm.X, nrm.Z, -nrm.Y);
            Positions.Add(pos);
            Normals.Add(nrm);
            var uv = uvIdx < v.UVs.Count ? v.UVs[uvIdx] : null;
            // AC UVs are raw (U,V) in a top-left-origin renderer (ACViewer SWVertexExtensions uses
            // them directly, no flip). glTF + UE are also top-left, so pass them through unmodified.
            // The earlier 1-V flip (assuming an AC bottom-left origin) V-mirrored every texture --
            // invisible on isotropic surfaces but obvious on directional ones (tree bark, leaf alpha).
            UVs.Add(uv is null ? Vector2.Zero : new Vector2(uv.U, uv.V));
            _map[key] = idx;
            return idx;
        }
    }
}
