using System.Text.Json;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Export the DAT particle emitters that give objects their runtime visuals -- the effects the
/// mesh pipeline cannot see. Motivating case: portals (Setup 0x020001B3) are an intentionally
/// invisible quad (fully transparent texture); the swirl the player sees is two particle
/// emitters spawned by the Setup's DefaultScript (PhysicsScript 0x3300067A). Campfires,
/// braziers, and similar "alive" objects work the same way.
///
/// `export-particles` scans every Setup (0x02):
///   - resolves its DefaultScript (0x33) and follows CallPES chains (cycle-guarded),
///     collecting every CreateParticle hook;
///   - writes setup_particles.json: setup id -> [emitter records with the FULL
///     ParticleEmitterInfo parameter set, the hook's part index + offset frame, and the
///     particle GfxObj to render];
///   - exports each distinct particle GfxObj (0x01) as gfxobj_0x........gltf via the shared
///     exporter so UE can import the little billboard/prop meshes the emitters spawn.
///
/// The UE runtime (AcParticles) replays these emitters with the same math the client uses
/// (ParticleEmitter::UpdateParticles 0x51DCB0, Particle::Update 0x51CDC0).
///
/// ANIMATION-hook particle meshes are also harvested here: the scan unions every
/// anim-hook emitter's gfx into `meshes`. Retail owns hook execution; the bridge's
/// native particle channel supplies realized emitter state to the runtime.
/// </summary>
internal static partial class Particles
{
    public static int ExportAll(string outDir)
    {
        Directory.CreateDirectory(outDir);
        var portal = Dats.Portal;
        var setups = portal.Ids.Where(k => (k >> 24) == 0x02).OrderBy(k => k).ToList();

        var manifest = new SortedDictionary<string, List<Dictionary<string, object>>>();
        var gfxIds = new SortedSet<uint>();
        int setupsWithScript = 0, emittersTotal = 0;

        foreach (var id in setups)
        {
            DatSetup setup;
            try { setup = Dats.Portal.Get<DatSetup>(id); }
            catch { continue; }
            if (setup.DefaultScript == 0) continue;
            setupsWithScript++;

            // The emitter's CreateParticle hook attaches to a PART (hook.PartIndex); its offset
            // is relative to that part's placement frame, not the object origin. Bake the part
            // frame into the published offset (compose partFrame o hookOffset) so the UE side --
            // which mounts the emitter at the actor root -- gets the emitter at the right spot.
            // Without this, portals sank ~half their height (part 0 frame origin (0,0,1.415) on
            // the 2.71m-tall portal setup 0x020001B3). Uses the SAME canonical frame the mesh
            // export bakes, so the swirl aligns with the (invisible) base quad.
            var frames = Exporter.CanonicalFrames(setup);

            var emitters = new List<Dictionary<string, object>>();
            foreach (var (hook, startTime) in WalkScript(setup.DefaultScript))
            {
                var info = ReadEmitterInfo(hook.EmitterInfoId);
                if (info is null) continue;
                // HARDWARE GfxObj ONLY: the client destroys emitters whose HwGfxObjId is 0
                // and builds every particle part from it (ParticleEmitter::SetInfo 0x51D9C0) -- the software
                // GfxObj is a relic of the pre-HW render path and is never drawn. Rendering
                // it anyway made portals visibly oversized (an extra scale-3 quad the real
                // client never shows).
                var gfx = info.HwGfxObjId;
                if (gfx == 0) continue;
                gfxIds.Add(gfx);
                emitters.Add(EmitterRecord(hook, startTime, info, gfx, frames));
            }
            if (emitters.Count == 0) continue;
            emittersTotal += emitters.Count;
            manifest[$"0x{id:X8}"] = emitters;
        }

        // Union the ANIM-hook emitters' meshes (0x03 Animation frame hooks; the timed hook
        // records themselves are exported by export-skel-all as .hooks.json sidecars). Walked
        // table-independently over every Animation so coverage can't depend on the setup map.
        int animHookEmitters = 0;
        foreach (var animId in portal.Ids.Where(k => (k >> 24) == 0x03))
        {
            DatAnimation anim;
            try { anim = Dats.Portal.Get<DatAnimation>(animId); }
            catch { continue; }
            foreach (var frame in anim.PartFrames)
            {
                foreach (var hook in frame.Hooks)
                {
                    if (hook is not DatCreateParticleHook cp) continue;
                    var info = ReadEmitterInfo(cp.EmitterInfoId);
                    if (info is null || info.HwGfxObjId == 0) continue;
                    animHookEmitters++;
                    gfxIds.Add(info.HwGfxObjId);
                }
            }
        }

        // Export each particle mesh once, via the shared single-model exporter (writes
        // gfxobj_0x........gltf + its textures under <out>/textures/), and record the
        // per-mesh material facts the UE particle master needs (texture id, luminosity).
        int meshOk = 0, meshFail = 0;
        var meshes = new SortedDictionary<string, Dictionary<string, object>>();
        foreach (var gfx in gfxIds)
        {
            try { if (Exporter.Export(gfx, outDir) == 0) meshOk++; else meshFail++; }
            catch (Exception e)
            {
                meshFail++;
                Console.Error.WriteLine($"particle gfxobj 0x{gfx:X8} export failed: {e.Message}");
            }
            meshes[$"0x{gfx:X8}"] = MeshRecord(gfx);
        }

        var manifestPath = Path.Combine(outDir, "setup_particles.json");
        File.WriteAllText(manifestPath,
            JsonSerializer.Serialize(new Dictionary<string, object>
            {
                ["setups"] = manifest,
                ["meshes"] = meshes,
            }, new JsonSerializerOptions { WriteIndented = true }));
        Console.WriteLine($"setups with DefaultScript: {setupsWithScript}; with particle emitters: {manifest.Count} " +
            $"({emittersTotal} emitters + {animHookEmitters} anim-hook emitter refs, " +
            $"{gfxIds.Count} distinct particle meshes: {meshOk} exported, {meshFail} failed)");
        Console.WriteLine($"  -> {manifestPath}");
        return meshFail == 0 ? 0 : 1;
    }

    /// <summary>Export EVERY PhysicsScript (0x33) as an event-playable emitter roster:
    /// script_particles.json maps script_id -> [emitter records]. This is the datpipe half
    /// of the protocol v20 play_script channel -- the bridge publishes (object_id,
    /// script_id) when the client fires a scripted effect (spell cast flash, projectile
    /// trail, impact burst, torch flicker), and UE resolves the script here and replays
    /// its emitters on the mirrored actor.
    ///
    /// Unlike the DefaultScript export above, a script can play on ANY object, so there is
    /// no setup whose part frames could be baked into the offsets; records carry the RAW
    /// hook offset + part_index and the UE side mounts at the actor root (the same
    /// approximation FAcEmitterSpec already documents for anim hooks).
    ///
    /// Bounding: an event-spawned emitter must FINISH (the UE component self-destroys when
    /// done; there is no per-emitter destroy event on the wire). Exported are (a) emitters
    /// bounded by their own ParticleEmitterInfo (total_seconds / total_particles), and (b)
    /// UNBOUNDED creates paired with a DestroyParticle of the same emitter_id later in the
    /// SAME script, published with a synthetic total_seconds of (destroy - create).
    /// MEASURED (retail end-of-life dat): case (b) never occurs -- 0 of 4248 scripts
    /// destroy-pair an unbounded create. The corpus has one DatPhysicsScript DestroyParticle,
    /// but its create is already bounded, so the destroy contributes no imported row or
    /// derived lifetime. The Animation corpus has zero DestroyParticle rows; its real
    /// teardown kind is StopParticle. The pairing code stays total for a future corpus.
    /// Unbounded creates with NO destroy pair are skipped (they could only leak) -- these
    /// are the persistent aura-style emitters a StopParticle elsewhere tears down, which
    /// the replay cannot bound.
    /// Particle meshes are unioned into the same record form as setup_particles.json's
    /// `meshes` so the importer reuses one loader.</summary>
    public static int ExportScriptsAll(string outDir)
    {
        Directory.CreateDirectory(outDir);
        var portal = Dats.Portal;
        var scripts = portal.Ids.Where(k => (k >> 24) == 0x33).OrderBy(k => k).ToList();

        // PASS 1 -- every emitter_id any DatStopParticleHook targets, across ALL scripts. The reform
        // half of a hide/unhide pair lives in a DIFFERENT script than the create (recall: 0x...332
        // creates the unbounded per-part dissolve emitters 1000-1013, 0x...32F stops them), so an
        // unbounded emitter is "endable" -- and worth exporting -- iff its id shows up in some stop.
        var globalStops = new HashSet<uint>();
        foreach (var sid in scripts)
        {
            var c = new List<(DatCreateParticleHook, double)>(); var d = new List<(uint, double)>();
            var tr = new List<(float, float, float, int)>(); var st = new List<uint>();
            WalkScriptHooks(sid, c, d, tr, st, new List<(float, float, int)>());
            foreach (var e in st) if (e != 0) globalStops.Add(e);
        }

        var manifest = new SortedDictionary<string, List<Dictionary<string, object>>>();
        // Transparent ramps (mesh hide/reform) and stop lists, keyed by script id. Independent of
        // whether the script emits: the REFORM script only stops emitters + restores the mesh.
        var transparentManifest = new SortedDictionary<string, List<Dictionary<string, object>>>();
        var stopManifest = new SortedDictionary<string, List<uint>>();
        // Texture scrolling (TextureVelocity / TextureVelocityPart hooks): the UV rate, in texture
        // repeats per second, the script sets on its object's parts (all parts: part = -1). Retail
        // (CPhysics::UpdateTexVelocity 0x50A2F0) advances each part's UV offset by it every tick.
        var velocityManifest = new SortedDictionary<string, List<Dictionary<string, object>>>();
        var gfxIds = new SortedSet<uint>();
        int emittersTotal = 0, skipped = 0, destroyPaired = 0, stopPaired = 0;
        foreach (var sid in scripts)
        {
            var creates = new List<(DatCreateParticleHook hook, double t)>();
            var destroys = new List<(uint emitterId, double t)>();
            var transparents = new List<(float start, float end, float time, int part)>();
            var stops = new List<uint>();
            var velocities = new List<(float u, float v, int part)>();
            WalkScriptHooks(sid, creates, destroys, transparents, stops, velocities);

            var key = $"0x{sid:X8}";
            if (transparents.Count > 0)
                transparentManifest[key] = transparents.Select(t => new Dictionary<string, object>
                    { ["start"] = t.start, ["end"] = t.end, ["time"] = t.time, ["part"] = t.part }).ToList();
            if (stops.Count > 0)
                stopManifest[key] = stops.Where(e => e != 0).Distinct().ToList();
            if (velocities.Count > 0)
                velocityManifest[key] = velocities.Select(v => new Dictionary<string, object>
                    { ["u"] = v.u, ["v"] = v.v, ["part"] = v.part }).ToList();

            var emitters = new List<Dictionary<string, object>>();
            foreach (var (hook, startTime) in creates)
            {
                var info = ReadEmitterInfo(hook.EmitterInfoId);
                if (info is null || info.HwGfxObjId == 0) continue; // HW gfx only (see ExportAll)
                double syntheticSeconds = 0;
                if (info.TotalSeconds <= 0 && info.TotalParticles <= 0)
                {
                    // Unbounded. Exportable only if it can be ENDED: (a) a same-script DestroyParticle
                    // bounds it -> synthetic seconds; or (b) its id is stopped by a StopParticleHook
                    // somewhere -> export PERSISTENT (total_seconds stays 0) and let the UE runtime end
                    // it when that stop event fires. Otherwise it could only leak, so skip (as before).
                    var pair = hook.EmitterId != 0
                        ? destroys.Where(d => d.emitterId == hook.EmitterId && d.t >= startTime)
                                  .OrderBy(d => d.t).Cast<(uint emitterId, double t)?>().FirstOrDefault()
                        : null;
                    if (pair is not null)
                    {
                        syntheticSeconds = Math.Max(pair.Value.t - startTime, 0.05); // same-tick pair: one brief puff
                        destroyPaired++;
                    }
                    else if (hook.EmitterId != 0 && globalStops.Contains(hook.EmitterId))
                    {
                        // Persistent: leave total_seconds/total_particles at 0 (the dat's unbounded
                        // value) -- the UE side reads that as "emit until a StopParticle for this
                        // emitter_id arrives."
                        stopPaired++;
                    }
                    else { skipped++; continue; }
                }
                gfxIds.Add(info.HwGfxObjId);
                var rec = EmitterRecord(hook, startTime, info, info.HwGfxObjId, frames: null);
                if (syntheticSeconds > 0) rec["total_seconds"] = syntheticSeconds;
                emitters.Add(rec);
            }
            if (emitters.Count == 0) continue;
            emittersTotal += emitters.Count;
            manifest[key] = emitters;
        }

        int meshOk = 0, meshFail = 0;
        var meshes = new SortedDictionary<string, Dictionary<string, object>>();
        foreach (var gfx in gfxIds)
        {
            try { if (Exporter.Export(gfx, outDir) == 0) meshOk++; else meshFail++; }
            catch (Exception e)
            {
                meshFail++;
                Console.Error.WriteLine($"particle gfxobj 0x{gfx:X8} export failed: {e.Message}");
            }
            meshes[$"0x{gfx:X8}"] = MeshRecord(gfx);
        }

        var manifestPath = Path.Combine(outDir, "script_particles.json");
        File.WriteAllText(manifestPath,
            JsonSerializer.Serialize(new Dictionary<string, object>
            {
                ["scripts"] = manifest,
                ["transparent"] = transparentManifest,
                ["stops"] = stopManifest,
                ["texture_velocity"] = velocityManifest,
                ["meshes"] = meshes,
            }, new JsonSerializerOptions { WriteIndented = true }));
        Console.WriteLine($"scripts scanned: {scripts.Count}; with playable particle emitters: {manifest.Count} " +
            $"({emittersTotal} emitters incl {destroyPaired} destroy-paired, {stopPaired} stop-paired persistent, " +
            $"{skipped} unpaired-unbounded skipped; {transparentManifest.Count} with transparent ramps, " +
            $"{stopManifest.Count} with stop lists; " +
            $"{gfxIds.Count} distinct particle meshes: {meshOk} exported, {meshFail} failed)");
        Console.WriteLine($"  -> {manifestPath}");
        return meshFail == 0 ? 0 : 1;
    }

    /// <summary>Diagnostic: print every hook in a PhysicsScript (type, time, ids) -- used to
    /// chase why a live-observed script exports no emitters.</summary>
    public static int DumpScript(uint sid)
    {
        if ((sid >> 24) != 0x33 || !Dats.Portal.Contains(sid))
        {
            Console.Error.WriteLine($"0x{sid:X8}: not a PhysicsScript in this dat");
            return 1;
        }
        var script = Dats.Portal.Get<DatPhysicsScript>(sid);
        Console.WriteLine($"script 0x{sid:X8}: {script.ScriptData.Count} hook(s)");
        foreach (var sd in script.ScriptData)
        {
            switch (sd.Hook)
            {
                case DatCreateParticleHook cp:
                    var info = ReadEmitterInfo(cp.EmitterInfoId);
                    Console.WriteLine($"  t={sd.StartTime,-8:0.###} CreateParticle emitter_info=0x{cp.EmitterInfoId:X8} " +
                        $"emitter_id={cp.EmitterId} part={cp.PartIndex} " +
                        $"hw_gfx=0x{info?.HwGfxObjId ?? 0:X8} total_s={info?.TotalSeconds ?? -1} total_p={info?.TotalParticles ?? -1}");
                    break;
                case DatDestroyParticleHook dp:
                    Console.WriteLine($"  t={sd.StartTime,-8:0.###} DestroyParticle emitter_id={dp.EmitterId}");
                    break;
                case DatCallPesHook pes:
                    Console.WriteLine($"  t={sd.StartTime,-8:0.###} CallPES 0x{pes.PES:X8} pause={pes.Pause}");
                    break;
                default:
                    Console.WriteLine($"  t={sd.StartTime,-8:0.###} {sd.Hook?.GetType().Name ?? "null"}");
                    break;
            }
        }
        return 0;
    }

    /// <summary>Like WalkScript, but collects BOTH CreateParticle and DestroyParticle hooks
    /// (with times) so a caller can pair unbounded creates with their in-script destroys.
    /// Destroy times are collected across the whole walked chain: a CallPES'd sub-script's
    /// create can be destroyed by the parent.</summary>
    /// <summary>A mesh-transparency ramp hook: Start-&gt;End opacity-complement over Time seconds.
    /// part = -1 for the whole object (DatTransparentHook), or a part index (DatTransparentPartHook).
    /// This is how hide/unhide fades the object MESH (NOT the object Translucency property) --
    /// the recall dissolve fades the player invisible with one, and restores it on reform.</summary>
    private static void WalkScriptHooks(uint scriptId,
        List<(DatCreateParticleHook hook, double t)> creates, List<(uint emitterId, double t)> destroys,
        List<(float start, float end, float time, int part)> transparents, List<uint> stops,
        List<(float u, float v, int part)> velocities)
    {
        var visited = new HashSet<uint>();
        var stack = new Stack<uint>();
        stack.Push(scriptId);
        while (stack.Count > 0)
        {
            var sid = stack.Pop();
            if (!visited.Add(sid)) continue;
            if ((sid >> 24) != 0x33 || !Dats.Portal.Contains(sid)) continue;
            DatPhysicsScript script;
            try { script = Dats.Portal.Get<DatPhysicsScript>(sid); }
            catch { continue; }
            foreach (var sd in script.ScriptData)
            {
                switch (sd.Hook)
                {
                    case DatCreateParticleHook cp: creates.Add((cp, sd.StartTime)); break;
                    case DatDestroyParticleHook dp: destroys.Add((dp.EmitterId, sd.StartTime)); break;
                    case DatStopParticleHook sp: stops.Add(sp.EmitterId); break;
                    // TransparentPartHook derives extra state but IS-A TransparentHook is NOT the
                    // dat relationship (separate DatAnimHook subclasses), so match both.
                    case DatTransparentPartHook tp: transparents.Add((tp.Start, tp.End, tp.Time, (int)tp.Part)); break;
                    case DatTransparentHook t: transparents.Add((t.Start, t.End, t.Time, -1)); break;
                    case DatTextureVelocityPartHook vp: velocities.Add((vp.USpeed, vp.VSpeed, (int)vp.PartIndex)); break;
                    case DatTextureVelocityHook v: velocities.Add((v.USpeed, v.VSpeed, -1)); break;
                    case DatCallPesHook pes: stack.Push(pes.PES); break;
                }
            }
        }
    }

    /// <summary>Canonical emitter roots and their alternate degrade meshes. Include both raw
    /// software/hardware choices; selecting one is a runtime policy, not an export admission rule.
    /// Null mesh IDs remain in metadata but never become asset requests.</summary>
    internal static SortedSet<uint> CollectParticleGfxIds()
    {
        var portal = Dats.Portal;
        var roots = portal.Ids.Where(k => (k >> 24) == 0x32)
            .Select(id =>
            {
                var info = Dats.Portal.Get<DatParticleEmitterInfo>(id);
                return (info.GfxObjId, info.HwGfxObjId);
            });
        return DeclaredParticleMeshClosure(roots, id =>
        {
            if ((id >> 24) != 0x01 || !portal.Contains(id))
                throw new InvalidDataException($"Particle GfxObj dependency is missing or invalid: 0x{id:X8}");
            var gfx = Dats.Portal.Get<DatGfxObj>(id);
            if (gfx.DidDegrade != 0 && !portal.Contains(gfx.DidDegrade))
                throw new InvalidDataException($"Particle degrade dependency is missing: 0x{gfx.DidDegrade:X8}");
            return gfx.DidDegrade == 0 ? Array.Empty<uint>() :
                Dats.Portal.Get<DatDegradeInfo>(gfx.DidDegrade).Degrades
                    .Select(level => level.GfxObjId);
        });
    }

    internal static IEnumerable<(DatCreateParticleHook hook, double startTime)> WalkScript(uint scriptId)
    {
        var visited = new HashSet<uint>();
        var stack = new Stack<uint>();
        stack.Push(scriptId);
        while (stack.Count > 0)
        {
            var sid = stack.Pop();
            if (!visited.Add(sid)) continue;
            if ((sid >> 24) != 0x33 || !Dats.Portal.Contains(sid)) continue;
            DatPhysicsScript script;
            try { script = Dats.Portal.Get<DatPhysicsScript>(sid); }
            catch { continue; }
            foreach (var sd in script.ScriptData)
            {
                switch (sd.Hook)
                {
                    case DatCreateParticleHook cp:
                        yield return (cp, sd.StartTime);
                        break;
                    case DatCallPesHook pes:
                        stack.Push(pes.PES);
                        break;
                }
            }
        }
    }

    /// <summary>Material facts for one particle GfxObj: the first surface's resolved texture
    /// (0x06, the name its PNG is exported under) plus the flags that pick the UE blend, and
    /// the authored facing mode, and ordered distance/degrade metadata.
    ///
    /// The blend discriminator is the surface's ADDITIVE SurfaceFlags flag -- NOT Luminous.
    /// Probed against the DAT (probe-materials): every portal swirl carries
    /// "Base1Image, Alpha, Additive" (the blue variant 0x010016C0 with lum=0, others lum=1),
    /// while the alpha-cut art (snowflake 0x010030AD, leaves) is Base1ClipMap [+Translucent]
    /// with NO Additive. Keying on Luminous mis-routed the blue portal to alpha-blend, which
    /// caps its stacked center at the texture color -- acclient's is clamp-to-white additive.
    /// "luminous" is still exported for older consumers.</summary>
    private static Dictionary<string, object> MeshRecord(uint gfxId, bool strict = false)
    {
        var rec = new Dictionary<string, object>
        {
            ["tex"] = null!,
            ["luminous"] = false,
            ["additive"] = false,
            ["translucency"] = 0f,
        };
        AddFacingFacts(rec, 0, null);
        try
        {
            var g = Dats.Portal.Get<DatGfxObj>(gfxId);
            var levels = g.DidDegrade != 0 && Dats.Portal.Contains(g.DidDegrade)
                ? Dats.Portal.Get<DatDegradeInfo>(g.DidDegrade).Degrades
                : null;
            AddFacingFacts(rec, g.DidDegrade, levels, g.SortCenter);
            if (g.Surfaces.Count == 0) return rec;
            var s = Dats.Portal.Get<SurfaceMaterial>(g.Surfaces[0]);
            rec["luminous"] = s.Type.HasFlag(SurfaceFlags.Luminous) || s.Luminosity > 0f;
            rec["additive"] = s.Type.HasFlag(SurfaceFlags.Additive);
            rec["translucency"] = s.Translucency;
            var stId = s.OrigTextureId;
            if (stId != 0 && Dats.Portal.Contains(stId))
            {
                var st = Dats.Portal.Get<ImgTex>(stId);
                if (st.Textures.Count > 0) rec["tex"] = $"0x{st.Textures[0]:X8}";
            }
        }
        catch when (!strict) { /* Legacy maps leave defaults; canonical export fails visibly. */ }
        return rec;
    }

    /// <summary>Facing belongs to the selected degrade level, not the mesh's shape or SortCenter.
    /// Until runtime distance selection is implemented, use the first (highest-detail) level:
    /// 1 = authored frame, 2 = full facing, 3/4/5 = local X/Y/Z axial facing. Preserve the
    /// complete ordered table, including null-mesh rows and all three AC-meter thresholds.</summary>
    private static void AddFacingFacts(Dictionary<string, object> rec, uint degradeId,
                                       IReadOnlyList<DatDegrade>? levels, System.Numerics.Vector3 sortCenter = default)
    {
        uint mode = levels is { Count: > 0 } ? levels[0].DegradeMode : 1;
        rec["facing_mode"] = mode is >= 1 and <= 5 ? mode : 1u;
        rec["billboard"] = mode == 2; // Compatibility with consumers that only support full facing.
        rec["sort_center"] = new[] { sortCenter.X, sortCenter.Y, sortCenter.Z }; // Raw AC coordinates.
        rec["degrade_id"] = degradeId;
        rec["degrade_levels"] = levels?.Select(level => new Dictionary<string, object>
        {
            ["gfx_id"] = level.GfxObjId,
            ["facing_mode"] = level.DegradeMode,
            ["min_distance"] = level.MinDist,
            ["ideal_distance"] = level.IdealDist,
            ["max_distance"] = level.MaxDist,
        }).ToArray() ?? Array.Empty<Dictionary<string, object>>();
    }

    /// <summary>DAT-independent fixtures for facing selection and lossless degrade metadata.</summary>
    public static int FacingSelfTest()
    {
        // Exercise the real 0x11 parser (DatDegradeInfo.Unpack). A different binary field order
        // fails the independently asserted values in the ordered JSON round trip below.
        // Synthetic parser inputs: no retail DAT or mesh geometry is needed to select facing.
        static DatDegrade Level(uint gfx, uint mode, float min = 5, float ideal = 7, float max = 9)
        {
            using var stream = new MemoryStream();
            using var writer = new BinaryWriter(stream);
            writer.Write(0x11000000u); // object id
            writer.Write(1u); // one degrade level
            writer.Write(gfx); writer.Write(mode);
            writer.Write(min); writer.Write(ideal); writer.Write(max);
            var cursor = new DatCursor(stream.ToArray());
            var info = DatDegradeInfo.Unpack(0x11000000, ref cursor);
            return cursor.Remaining == 0 && info.Degrades.Count == 1
                ? info.Degrades[0]
                : throw new InvalidOperationException("synthetic degrade record did not parse whole");
        }

        var rec = new Dictionary<string, object>();
        foreach (var levels in new IReadOnlyList<DatDegrade>?[] { null, Array.Empty<DatDegrade>() })
        {
            AddFacingFacts(rec, 0, levels);
            if ((uint)rec["facing_mode"] != 1 || (bool)rec["billboard"] ||
                ((Dictionary<string, object>[])rec["degrade_levels"]).Length != 0)
            {
                Console.Error.WriteLine("PARTICLE FACING SELF-TEST FAIL: absent/empty degrade must preserve the authored frame");
                return 1;
            }
        }
        foreach (uint mode in new uint[] { 1, 2, 3, 4, 5, 0, 9 })
        {
            AddFacingFacts(rec, 0x1100F001, new[] { Level(0x0100F001, mode) });
            uint expected = mode is >= 1 and <= 5 ? mode : 1u;
            if ((uint)rec["facing_mode"] != expected || (bool)rec["billboard"] != (mode == 2))
            {
                Console.Error.WriteLine($"PARTICLE FACING SELF-TEST FAIL: authored mode {mode}");
                return 1;
            }
        }

        AddFacingFacts(rec, 0x1100F001, new[]
        {
            Level(0x0100F001, 2),
            Level(0x0100F002, 5, 15, 17, 19),
            Level(0, 1, float.MaxValue, float.MaxValue, float.MaxValue),
        }, new System.Numerics.Vector3(0.1f, -0.2f, 3f));
        using var json = JsonDocument.Parse(JsonSerializer.Serialize(rec));
        var root = json.RootElement;
        var rows = root.GetProperty("degrade_levels");
        if (root.GetProperty("degrade_id").GetUInt32() != 0x1100F001 ||
            root.GetProperty("facing_mode").GetUInt32() != 2 ||
            root.GetProperty("sort_center")[0].GetSingle() != 0.1f ||
            root.GetProperty("sort_center")[1].GetSingle() != -0.2f ||
            root.GetProperty("sort_center")[2].GetSingle() != 3f ||
            rows.GetArrayLength() != 3 || rows[0].GetProperty("gfx_id").GetUInt32() != 0x0100F001 ||
            rows[0].GetProperty("min_distance").GetSingle() != 5 ||
            rows[0].GetProperty("ideal_distance").GetSingle() != 7 ||
            rows[0].GetProperty("max_distance").GetSingle() != 9 ||
            rows[1].GetProperty("gfx_id").GetUInt32() != 0x0100F002 ||
            rows[1].GetProperty("facing_mode").GetUInt32() != 5 ||
            rows[1].GetProperty("min_distance").GetSingle() != 15 ||
            rows[1].GetProperty("ideal_distance").GetSingle() != 17 ||
            rows[1].GetProperty("max_distance").GetSingle() != 19 ||
            rows[2].GetProperty("gfx_id").GetUInt32() != 0 ||
            rows[2].GetProperty("max_distance").GetSingle() != float.MaxValue)
        {
            Console.Error.WriteLine("PARTICLE FACING SELF-TEST FAIL: ordered degrade JSON round trip");
            return 1;
        }
        Console.WriteLine("PARTICLE FACING SELF-TEST PASS");
        return 0;
    }

    internal static DatParticleEmitterInfo? ReadEmitterInfo(uint emitterInfoId)
    {
        if ((emitterInfoId >> 24) != 0x32 || !Dats.Portal.Contains(emitterInfoId))
            return null;
        try { return Dats.Portal.Get<DatParticleEmitterInfo>(emitterInfoId); }
        catch { return null; }
    }

    /// <summary>One manifest record: the full emitter parameter set (AC units/axes, raw), plus
    /// the hook's attach info. The UE side does the unit/axis conversion, matching how it
    /// already converts object transforms.</summary>
    internal static Dictionary<string, object> EmitterRecord(
        DatCreateParticleHook hook, double startTime, DatParticleEmitterInfo e, uint gfx,
        IReadOnlyList<DatFrame>? frames)
    {
        // Compose the attach part's placement frame with the hook offset: worldish emitter
        // pose = partFrame o hookOffset (origin = partFrame.origin + partFrame.rot * hookOrigin;
        // rot = partFrame.rot * hookRot). Same math as the client's CPhysicsObj part attach.
        var ho = hook.Offset.Origin;
        var hq = hook.Offset.Orientation;
        System.Numerics.Vector3 origin = ho;
        System.Numerics.Quaternion rot = hq;
        var pi = (int)hook.PartIndex;
        if (frames is not null && pi >= 0 && pi < frames.Count && frames[pi] is { } pf)
        {
            origin = pf.Origin + System.Numerics.Vector3.Transform(ho, pf.Orientation);
            rot = pf.Orientation * hq;
        }
        return new()
        {
        ["emitter_info"] = $"0x{e.Id:X8}",
        ["gfx"] = $"0x{gfx:X8}",
        // Per-object emitter INSTANCE id (0 = "no instance / not stoppable"). A StopParticleHook
        // in a LATER script (the reform half of a hide/unhide pair -- see ExportScriptsAll) targets
        // this to end an unbounded emitter, so the UE side keys live components by (object,emitter_id).
        ["emitter_id"] = hook.EmitterId,
        ["start_time"] = startTime,
        ["part_index"] = hook.PartIndex,
        ["offset"] = new float[]
        {
            origin.X, origin.Y, origin.Z,
            rot.W, rot.X, rot.Y, rot.Z,
        },
        // Preserve the RAW hook offset as well as the root-baked fallback above. Animated
        // setups must mount DefaultScript emitters on the live part socket: the portal's part
        // frame carries a large animated tilt that is absent from the object root. Flattening
        // that frame here discarded both the quad yaw and part of its pitch. Static mirrors
        // still use "offset", while skeletal mirrors use this part-relative frame.
        ["part_offset"] = new float[]
        {
            ho.X, ho.Y, ho.Z,
            hq.W, hq.X, hq.Y, hq.Z,
        },
        ["emitter_type"] = (int)e.EmitterType,
        ["particle_type"] = (int)e.ParticleType,
        ["birthrate"] = e.Birthrate,
        ["max_particles"] = e.MaxParticles,
        ["initial_particles"] = e.InitialParticles,
        ["total_particles"] = e.TotalParticles,
        ["total_seconds"] = e.TotalSeconds,
        ["lifespan"] = e.Lifespan,
        ["lifespan_rand"] = e.LifespanRand,
        ["offset_dir"] = new[] { e.OffsetDir.X, e.OffsetDir.Y, e.OffsetDir.Z },
        ["min_offset"] = e.MinOffset,
        ["max_offset"] = e.MaxOffset,
        ["a"] = new[] { e.A.X, e.A.Y, e.A.Z },
        ["min_a"] = e.MinA,
        ["max_a"] = e.MaxA,
        ["b"] = new[] { e.B.X, e.B.Y, e.B.Z },
        ["min_b"] = e.MinB,
        ["max_b"] = e.MaxB,
        ["c"] = new[] { e.C.X, e.C.Y, e.C.Z },
        ["min_c"] = e.MinC,
        ["max_c"] = e.MaxC,
        ["start_scale"] = e.StartScale,
        ["final_scale"] = e.FinalScale,
        ["scale_rand"] = e.ScaleRand,
        ["start_trans"] = e.StartTrans,
        ["final_trans"] = e.FinalTrans,
        ["trans_rand"] = e.TransRand,
        ["is_parent_local"] = e.IsParentLocal != 0,
        };
    }
}
