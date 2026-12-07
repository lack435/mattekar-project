using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Every Setup whose own scripts or animations scroll a texture: the retail TextureVelocity and
/// TextureVelocityPart hooks (CPhysicsObj::SetTextureVelocity 0x5106F0, which registers each part's
/// GfxObj with a UV rate that CPhysics::UpdateTexVelocity 0x50A2F0 advances every tick). Read-only:
///
///   datpipe texture-velocity-census          # one line per (setup, source, part, rate)
/// </summary>
internal static class TextureVelocityCensus
{
    private sealed record Rate(uint Setup, string Source, int Part, float USpeed, float VSpeed);

    public static int Run()
    {
        var rates = new List<Rate>();
        foreach (var id in Dats.Portal.Ids.Where(k => k >> 24 == 0x02).OrderBy(k => k))
        {
            DatSetup setup;
            try { setup = Dats.Portal.Get<DatSetup>(id); }
            catch (Exception) { continue; }
            if (setup.DefaultScript != 0)
            {
                WalkScript(id, setup.DefaultScript, $"script 0x{setup.DefaultScript:X8}", rates, new HashSet<uint>());
            }
            if (setup.DefaultAnimation != 0)
            {
                WalkAnimation(id, setup.DefaultAnimation, $"anim 0x{setup.DefaultAnimation:X8}", rates);
            }
            if (setup.DefaultMotionTable != 0 && Dats.Portal.Contains(setup.DefaultMotionTable))
            {
                var table = Dats.Portal.Get<DatMotionTable>(setup.DefaultMotionTable);
                var seen = new HashSet<uint>();
                foreach (var (key, data) in table.Cycles.OrderBy(pair => pair.Key))
                {
                    foreach (var anim in data.Anims.Where(anim => seen.Add(anim.AnimId)))
                    {
                        WalkAnimation(id, anim.AnimId, $"cycle 0x{key:X8} anim 0x{anim.AnimId:X8}", rates);
                    }
                }
            }
        }
        foreach (var rate in rates)
        {
            var setup = Dats.Portal.Get<DatSetup>(rate.Setup);
            var parts = rate.Part < 0
                ? string.Join(",", setup.Parts.Select(part => $"0x{part:X8}"))
                : rate.Part < setup.Parts.Count ? $"0x{setup.Parts[rate.Part]:X8}" : "?";
            Console.WriteLine($"0x{rate.Setup:X8}\t{rate.Source}\tpart={(rate.Part < 0 ? "all" : rate.Part.ToString())}\t" +
                $"u={rate.USpeed}\tv={rate.VSpeed}\tgfx={parts}");
        }
        Console.Error.WriteLine($"{rates.Select(rate => rate.Setup).Distinct().Count()} setups, {rates.Count} rates");
        return 0;
    }

    private static void WalkScript(uint setup, uint scriptId, string source, List<Rate> rates, HashSet<uint> visited)
    {
        if (scriptId >> 24 != 0x33 || !visited.Add(scriptId) || !Dats.Portal.Contains(scriptId)) { return; }
        foreach (var entry in Dats.Portal.Get<DatPhysicsScript>(scriptId).ScriptData)
        {
            switch (entry.Hook)
            {
                case DatTextureVelocityHook all:
                    rates.Add(new Rate(setup, source, -1, all.USpeed, all.VSpeed));
                    break;
                case DatTextureVelocityPartHook part:
                    rates.Add(new Rate(setup, source, (int)part.PartIndex, part.USpeed, part.VSpeed));
                    break;
                case DatCallPesHook pes:
                    WalkScript(setup, pes.PES, $"{source} > 0x{pes.PES:X8}", rates, visited);
                    break;
            }
        }
    }

    private static void WalkAnimation(uint setup, uint animId, string source, List<Rate> rates)
    {
        if (!Dats.Portal.Contains(animId)) { return; }
        foreach (var frame in Dats.Portal.Get<DatAnimation>(animId).PartFrames)
        {
            foreach (var hook in frame.Hooks)
            {
                switch (hook)
                {
                    case DatTextureVelocityHook all:
                        rates.Add(new Rate(setup, source, -1, all.USpeed, all.VSpeed));
                        break;
                    case DatTextureVelocityPartHook part:
                        rates.Add(new Rate(setup, source, (int)part.PartIndex, part.USpeed, part.VSpeed));
                        break;
                    case DatCallPesHook pes:
                        WalkScript(setup, pes.PES, $"{source} > 0x{pes.PES:X8}", rates, new HashSet<uint>());
                        break;
                }
            }
        }
    }
}
