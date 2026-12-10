using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Diagnostic: dump the runtime-visual hooks a model's animations carry -- the client-side
/// effects the mesh pipeline can't see (particles via CallPES/CreateParticle, texture
/// scrolling via TextureVelocity, transparency/luminosity fades). Motivating case: the
/// portal Setup 0x020001B3 is a fully transparent quad; its visible swirl must come from
/// anim hooks / particle scripts. Read-only; needs only client_portal.dat.
///
///   datpipe probe-motion-hooks 0x09000003      # a MotionTable
///   datpipe probe-motion-hooks 0x020001B3      # a Setup (uses its DefaultMotionTable)
///   datpipe probe-motion-hooks 0x03000123      # a single Animation
/// </summary>
internal static class MotionHookProbe
{
    public static int Run(uint id)
    {
        switch (id >> 24)
        {
            case 0x02:
            {
                var setup = Dats.Portal.Get<DatSetup>(id);
                Console.WriteLine($"Setup 0x{id:X8}: DefaultAnim=0x{setup.DefaultAnimation:X8} " +
                    $"DefaultScript=0x{setup.DefaultScript:X8} DefaultMotionTable=0x{setup.DefaultMotionTable:X8}");
                if (setup.DefaultScript != 0) DumpScript(setup.DefaultScript);
                if (setup.DefaultAnimation != 0) DumpAnim(setup.DefaultAnimation, "DefaultAnimation");
                if (setup.DefaultMotionTable != 0) return DumpMotionTable(setup.DefaultMotionTable);
                if (setup.DefaultAnimation == 0 && setup.DefaultScript == 0)
                    Console.WriteLine("  (no default anim/script/motion table -- nothing to probe)");
                return 0;
            }
            case 0x09:
                return DumpMotionTable(id);
            case 0x03:
                DumpAnim(id, "explicit");
                return 0;
            case 0x33:
                DumpScript(id);
                return 0;
            default:
                Console.Error.WriteLine($"probe-motion-hooks expects Setup (0x02..), Animation (0x03..), MotionTable (0x09..) or PhysicsScript (0x33..); got 0x{id:X8}");
                return 1;
        }
    }

    private static int DumpMotionTable(uint mtId)
    {
        if (!Dats.Portal.Contains(mtId))
        {
            Console.Error.WriteLine($"MotionTable 0x{mtId:X8} not present in client_portal.dat");
            return 1;
        }
        var mt = Dats.Portal.Get<DatMotionTable>(mtId);
        Console.WriteLine($"MotionTable 0x{mtId:X8}: DefaultStyle=0x{mt.DefaultStyle:X8} cycles={mt.Cycles.Count} modifiers={mt.Modifiers.Count} links={mt.Links.Count}");

        var seen = new HashSet<uint>();
        foreach (var (key, md) in mt.Cycles.OrderBy(kv => kv.Key))
            DumpMotionData(md, $"cycle 0x{key:X8}", seen);
        foreach (var (key, md) in mt.Modifiers.OrderBy(kv => kv.Key))
            DumpMotionData(md, $"modifier 0x{key:X8}", seen);
        foreach (var (from, targets) in mt.Links.OrderBy(kv => kv.Key))
            foreach (var (to, md) in targets.OrderBy(kv => kv.Key))
                DumpMotionData(md, $"link 0x{from:X8}->0x{to:X8}", seen);
        return 0;
    }

    private static void DumpMotionData(DatMotionData md, string label, HashSet<uint> seen)
    {
        foreach (var anim in md.Anims)
        {
            if (!seen.Add(anim.AnimId)) continue; // each anim dumped once
            DumpAnim(anim.AnimId, label);
        }
    }

    private static void DumpAnim(uint animId, string label)
    {
        if (!Dats.Portal.Contains(animId))
        {
            Console.WriteLine($"  anim 0x{animId:X8} ({label}): NOT IN DAT");
            return;
        }
        var anim = Dats.Portal.Get<DatAnimation>(animId);
        int hookFrames = anim.PartFrames.Count(f => f.Hooks.Count > 0);
        Console.WriteLine($"  anim 0x{animId:X8} ({label}): frames={anim.NumFrames} parts={anim.NumParts} framesWithHooks={hookFrames}");
        for (var i = 0; i < anim.PartFrames.Count; i++)
        {
            foreach (var hook in anim.PartFrames[i].Hooks)
            {
                Console.Write($"    frame[{i}] {hook.HookType} dir={hook.Direction}");
                switch (hook)
                {
                    case DatCallPesHook pes:
                        Console.WriteLine($" PES=0x{pes.PES:X8} pause={pes.Pause}");
                        DumpScript(pes.PES);
                        break;
                    case DatCreateParticleHook cp:
                        Console.WriteLine($" emitterInfo=0x{cp.EmitterInfoId:X8} part={cp.PartIndex} emitterId={cp.EmitterId}");
                        DumpEmitter(cp.EmitterInfoId);
                        break;
                    case DatTextureVelocityHook tv:
                        Console.WriteLine($" uSpeed={tv.USpeed} vSpeed={tv.VSpeed}");
                        break;
                    case DatTextureVelocityPartHook tvp:
                        Console.WriteLine($" part={tvp.PartIndex} uSpeed={tvp.USpeed} vSpeed={tvp.VSpeed}");
                        break;
                    case DatTransparentHook t:
                        Console.WriteLine($" start={t.Start} end={t.End} time={t.Time}");
                        break;
                    case DatTransparentPartHook tp:
                        Console.WriteLine($" part={tp.Part} start={tp.Start} end={tp.End} time={tp.Time}");
                        break;
                    case DatLuminousHook l:
                        Console.WriteLine($" start={l.Start} end={l.End} time={l.Time}");
                        break;
                    case DatLuminousPartHook lp:
                        Console.WriteLine($" part={lp.Part} start={lp.Start} end={lp.End} time={lp.Time}");
                        break;
                    case DatScaleHook s:
                        Console.WriteLine($" end={s.End} time={s.Time}");
                        break;
                    case DatSetOmegaHook o:
                        Console.WriteLine($" axis=({o.Axis.X},{o.Axis.Y},{o.Axis.Z})");
                        break;
                    default:
                        Console.WriteLine();
                        break;
                }
            }
        }
    }

    private static void DumpScript(uint scriptId)
    {
        if ((scriptId >> 24) != 0x33 || !Dats.Portal.Contains(scriptId))
        {
            Console.WriteLine($"      script 0x{scriptId:X8}: not a PhysicsScript / not in dat");
            return;
        }
        var script = Dats.Portal.Get<DatPhysicsScript>(scriptId);
        Console.WriteLine($"      PhysicsScript 0x{scriptId:X8}: {script.ScriptData.Count} entries");
        foreach (var sd in script.ScriptData)
        {
            var hook = sd.Hook;
            Console.Write($"        t={sd.StartTime} {hook.HookType} dir={hook.Direction}");
            switch (hook)
            {
                case DatCallPesHook pes:
                    Console.WriteLine($" PES=0x{pes.PES:X8} pause={pes.Pause}");
                    break;
                case DatCreateParticleHook cp:
                    Console.WriteLine($" emitterInfo=0x{cp.EmitterInfoId:X8} part={cp.PartIndex} emitterId={cp.EmitterId}");
                    DumpEmitter(cp.EmitterInfoId);
                    break;
                case DatSoundTweakedHook st:
                    Console.WriteLine($" sound=0x{st.SoundId:X8} priority={st.Priority} probability={st.Probability} volume={st.Volume}");
                    break;
                default:
                    Console.WriteLine();
                    break;
            }
        }
    }

    private static void DumpEmitter(uint emitterInfoId)
    {
        if ((emitterInfoId >> 24) != 0x32 || !Dats.Portal.Contains(emitterInfoId))
        {
            Console.WriteLine($"      emitterInfo 0x{emitterInfoId:X8}: not in dat");
            return;
        }
        var e = Dats.Portal.Get<DatParticleEmitterInfo>(emitterInfoId);
        Console.WriteLine($"      ParticleEmitterInfo 0x{emitterInfoId:X8}: emitterType={e.EmitterType} particleType={e.ParticleType} " +
            $"gfxObj=0x{e.GfxObjId:X8} hwGfxObj=0x{e.HwGfxObjId:X8} maxParticles={e.MaxParticles} " +
            $"birthrate={e.Birthrate} lifespan={e.Lifespan} scaleRand={e.ScaleRand} startScale={e.StartScale} finalScale={e.FinalScale}");
    }
}
