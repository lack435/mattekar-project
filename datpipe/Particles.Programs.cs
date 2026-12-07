using System.Buffers.Binary;
using System.Text.Json;

using DatPipe.Dat;

namespace DatPipe;

internal static partial class Particles
{
    internal const string ProgramFileName = "particle_programs_v1.json";
    internal const string ProgramSchema = "mattekar.particle-programs.v1";

    // This is a source program, not a schedule. Never walk CallPES here: a call can repeat,
    // recurse, or queue behind another script; Pause is a random-delay bound, not elapsed time.
    public static int ExportPrograms(string outDir)
    {
        var portal = Dats.Portal;
        uint[] Ids(uint kind) => portal.Ids.Where(id => id >> 24 == kind).Order().ToArray();
        var infos = new SortedDictionary<string, object>();
        var scripts = new SortedDictionary<string, object>();
        var scriptTables = new SortedDictionary<string, object>();
        var animations = new SortedDictionary<string, object>();
        var setups = new SortedDictionary<string, object>();
        var meshes = new SortedDictionary<string, object>();

        // No legacy lifetime repair, reachability test, or hardware-only admission here.
        foreach (uint id in Ids(0x32))
        {
            var buffer = portal.ReadBytes(id);
            var info = Dats.Portal.Get<DatParticleEmitterInfo>(id);
            infos.Add(ParticleDid(id), RawEmitterRecord(info,
                BinaryPrimitives.ReadUInt32LittleEndian(buffer.AsSpan(4, 4))));
        }
        foreach (uint id in Ids(0x33))
            scripts.Add(ParticleDid(id), ScriptProgram(Dats.Portal.Get<DatPhysicsScript>(id)));
        foreach (uint id in Ids(0x34))
            scriptTables.Add(ParticleDid(id), ScriptTableProgram(Dats.Portal.Get<DatPhysicsScriptTable>(id)));
        foreach (uint id in Ids(0x03))
        {
            var animation = AnimationProgram(Dats.Portal.Get<DatAnimation>(id));
            if (((List<Dictionary<string, object>>)animation["operations"]).Count != 0)
                animations.Add(ParticleDid(id), animation);
        }
        foreach (uint id in Ids(0x02))
        {
            var setup = Dats.Portal.Get<DatSetup>(id);
            // A default-script table is a separate dynamic lookup, not the setup DefaultScript.
            if (setup.DefaultScript == 0 && setup.DefaultScriptTable == 0) continue;
            setups.Add(ParticleDid(id), SetupProgram(setup, Exporter.CanonicalFrames(setup)));
        }
        foreach (uint id in CollectParticleGfxIds())
            meshes.Add(ParticleDid(id), MeshRecord(id, strict: true));

        var model = new Dictionary<string, object>
        {
            ["schema"] = ProgramSchema,
            ["emitter_infos"] = infos,
            ["setups"] = setups,
            ["scripts"] = scripts,
            ["script_tables"] = scriptTables,
            ["animations"] = animations,
            ["meshes"] = meshes,
        };
        // Serialize before replacing the destination: non-finite source numbers must fail the
        // export, not leave a truncated valid-looking catalog. No retail data is checked in.
        string json = JsonSerializer.Serialize(model, new JsonSerializerOptions { WriteIndented = true });
        Directory.CreateDirectory(outDir);
        string destination = Path.Combine(outDir, ProgramFileName);
        string temporary = destination + ".tmp";
        File.WriteAllText(temporary, json);
        File.Move(temporary, destination, overwrite: true);
        Console.WriteLine($"particle programs: {infos.Count} infos, {setups.Count} setups, " +
            $"{scripts.Count} scripts, {scriptTables.Count} tables, {animations.Count} animations, " +
            $"{meshes.Count} meshes -> {destination}");
        return 0;
    }

    private static string ParticleDid(uint id) => $"0x{id:X8}";

    private static float[] RawFrame(DatFrame frame) =>
        [frame.Origin.X, frame.Origin.Y, frame.Origin.Z,
         frame.Orientation.W, frame.Orientation.X, frame.Orientation.Y, frame.Orientation.Z];

    private static Dictionary<string, object> SetupProgram(DatSetup setup, IReadOnlyList<DatFrame>? frames) => new()
    {
        ["default_script"] = ParticleDid(setup.DefaultScript),
        ["default_script_table"] = ParticleDid(setup.DefaultScriptTable),
        ["default_animation"] = ParticleDid(setup.DefaultAnimation),
        ["part_count"] = setup.Parts.Count,
        ["part_frames"] = frames?.Select(RawFrame).ToArray() ?? [],
        ["part_frames_present"] = frames != null,
    };

    private static Dictionary<string, object> RawEmitterRecord(DatParticleEmitterInfo info, uint headerWord) => new()
    {
        ["header_word"] = headerWord, // A DAT word with no known meaning; no invented interpretation.
        ["gfx_id"] = ParticleDid(info.GfxObjId),
        ["hw_gfx_id"] = ParticleDid(info.HwGfxObjId),
        ["emitter_type"] = (int)info.EmitterType,
        ["particle_type"] = (int)info.ParticleType,
        ["birthrate"] = info.Birthrate,
        ["max_particles"] = info.MaxParticles,
        ["initial_particles"] = info.InitialParticles,
        ["total_particles"] = info.TotalParticles,
        ["total_seconds"] = info.TotalSeconds,
        ["lifespan"] = info.Lifespan,
        ["lifespan_rand"] = info.LifespanRand,
        ["offset_dir"] = new[] { info.OffsetDir.X, info.OffsetDir.Y, info.OffsetDir.Z },
        ["min_offset"] = info.MinOffset,
        ["max_offset"] = info.MaxOffset,
        ["a"] = new[] { info.A.X, info.A.Y, info.A.Z },
        ["min_a"] = info.MinA,
        ["max_a"] = info.MaxA,
        ["b"] = new[] { info.B.X, info.B.Y, info.B.Z },
        ["min_b"] = info.MinB,
        ["max_b"] = info.MaxB,
        ["c"] = new[] { info.C.X, info.C.Y, info.C.Z },
        ["min_c"] = info.MinC,
        ["max_c"] = info.MaxC,
        ["start_scale"] = info.StartScale,
        ["final_scale"] = info.FinalScale,
        ["scale_rand"] = info.ScaleRand,
        ["start_trans"] = info.StartTrans,
        ["final_trans"] = info.FinalTrans,
        ["trans_rand"] = info.TransRand,
        ["is_parent_local"] = info.IsParentLocal, // Preserve raw int, not a normalized bool.
    };

    private static Dictionary<string, object>? ParticleOperation(DatAnimHook hook, int sourceIndex)
    {
        if (hook == null) throw new InvalidDataException("Unknown animation hook cannot be exported losslessly.");
        var operation = new Dictionary<string, object>
        {
            ["source_index"] = sourceIndex,
            ["hook_type"] = (int)hook.HookType,
            ["direction"] = (int)hook.Direction,
        };
        switch (hook)
        {
            case DatCreateParticleHook create:
                operation["op"] = create is DatCreateBlockingParticleHook ? "create_blocking" : "create";
                operation["emitter_info"] = ParticleDid(create.EmitterInfoId);
                operation["emitter_id"] = create.EmitterId; // 0 is an automatic-ID request.
                operation["part_index"] = create.PartIndex;
                operation["part_offset"] = RawFrame(create.Offset);
                break;
            case DatStopParticleHook stop:
                operation["op"] = "stop";
                operation["emitter_id"] = stop.EmitterId;
                break;
            case DatDestroyParticleHook destroy:
                operation["op"] = "destroy";
                operation["emitter_id"] = destroy.EmitterId;
                break;
            case DatCallPesHook call:
                operation["op"] = "call_pes";
                operation["script"] = ParticleDid(call.PES);
                operation["pause"] = call.Pause;
                break;
            case DatDefaultScriptPartHook defaultPart:
                operation["op"] = "default_script_part";
                operation["part_index"] = defaultPart.PartIndex;
                break;
            case { HookType: AnimHookType.DefaultScript }:
                operation["op"] = "default_script";
                break;
            default:
                return null;
        }
        return operation;
    }

    private static Dictionary<string, object> ScriptProgram(DatPhysicsScript script)
    {
        var operations = new List<Dictionary<string, object>>();
        for (int index = 0; index < script.ScriptData.Count; ++index)
        {
            var data = script.ScriptData[index];
            if (!double.IsFinite(data.StartTime)) throw new InvalidDataException("Non-finite script time.");
            var operation = ParticleOperation(data.Hook, index);
            if (operation == null) continue;
            operation["start_time"] = data.StartTime;
            operations.Add(operation);
        }
        return new()
        {
            ["source_count"] = script.ScriptData.Count,
            // Retail sorts every hook, then uses the last timestamp. Unsupported particle
            // operations (e.g. sound) still contribute. Do not impose a stable tie order here.
            ["duration"] = script.ScriptData.Count == 0 ? 0d : script.ScriptData.Max(data => data.StartTime),
            ["operations"] = operations,
        };
    }

    private static Dictionary<string, object> ScriptTableProgram(DatPhysicsScriptTable table) => new()
    {
        ["source_count"] = table.ScriptTable.Count,
        ["entries"] = table.ScriptTable.Select((entry, index) => new Dictionary<string, object>
        {
            ["source_index"] = index,
            ["script_type"] = entry.Key, // PScriptType enum key, NOT a PhysicsScript DID.
            // Retail selects the first stored candidate whose mod >= the owner's intensity.
            // Do not sort, interpolate, deduplicate, or flatten the selected script here.
            ["candidates"] = entry.Value.Select((candidate, candidateIndex) => new Dictionary<string, object>
            {
                ["source_index"] = candidateIndex,
                ["mod"] = candidate.Mod,
                ["script"] = ParticleDid(candidate.ScriptId),
            }).ToArray(),
        }).ToArray(),
    };

    /// <summary>Whether the animation's frames carry any particle hook (an entry in the programs' animations).</summary>
    internal static bool AnimationCarriesParticles(DatAnimation animation) =>
        ((List<Dictionary<string, object>>)AnimationProgram(animation)["operations"]).Count != 0;

    private static Dictionary<string, object> AnimationProgram(DatAnimation animation)
    {
        var operations = new List<Dictionary<string, object>>();
        int sourceCount = 0;
        for (int frameIndex = 0; frameIndex < animation.PartFrames.Count; ++frameIndex)
        {
            var hooks = animation.PartFrames[frameIndex].Hooks;
            sourceCount += hooks.Count;
            for (int index = 0; index < hooks.Count; ++index)
            {
                var operation = ParticleOperation(hooks[index], index);
                if (operation == null) continue;
                operation["frame_index"] = frameIndex;
                operations.Add(operation);
            }
        }
        // Animation DATs have frame coordinates, not seconds. Rate/range/direction belong to
        // the motion playing the clip; fabricating a 30 Hz start_time would lose that distinction.
        return new()
        {
            ["flags"] = (uint)animation.Flags,
            ["part_count"] = animation.NumParts,
            ["frame_count"] = animation.NumFrames,
            ["source_count"] = sourceCount,
            ["operations"] = operations,
        };
    }

    private static SortedSet<uint> DeclaredParticleMeshClosure(
        IEnumerable<(uint Software, uint Hardware)> definitions, Func<uint, IEnumerable<uint>> alternates) =>
        ParticleMeshClosure(definitions.SelectMany(ids => new[] { ids.Software, ids.Hardware }), alternates);

    private static SortedSet<uint> ParticleMeshClosure(IEnumerable<uint> roots, Func<uint, IEnumerable<uint>> alternates)
    {
        var found = new SortedSet<uint>();
        var pending = new Stack<uint>(roots);
        while (pending.TryPop(out uint id))
        {
            if (id == 0 || !found.Add(id)) continue;
            foreach (uint alternate in alternates(id)) pending.Push(alternate);
        }
        return found;
    }
}
