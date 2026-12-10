using System.Text.Json;
using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Which motions play animations that carry particle hooks, per motion table (0x09), for the spell effect survey
/// (tools/spell_effect_survey.py, #4742). The cast windups are the case that needs it: MagicPowerUp01..10 are links
/// from the Magic stance's Ready into one long animation, each playing a longer frame range of it, so a higher level
/// reaches more of its particle stages. The hooks themselves are in particle_programs_v1.json's animations; this
/// adds only the motion -> animation (and frame range) map. Keys are raw: a cycle's or modifier's key is the stance's
/// low word over the motion's low word; a link runs from such a key to a full motion command. Generated locally from
/// the player's DATs; never committed or shipped.
/// </summary>
internal static class MotionParticles
{
    internal const string FileName = "motion_particles_v1.json";
    internal const string Schema = "mattekar.motion-particles.v1";

    public static int Export(string outDir)
    {
        var portal = Dats.Portal;
        var carries = new Dictionary<uint, bool>();
        bool CarriesParticles(uint animation)
        {
            if (!carries.TryGetValue(animation, out var carriesParticles))
            {
                carriesParticles = portal.Contains(animation) &&
                    Particles.AnimationCarriesParticles(portal.Get<DatAnimation>(animation));
                carries[animation] = carriesParticles;
            }
            return carriesParticles;
        }

        var tables = new SortedDictionary<string, object>();
        foreach (uint id in portal.Ids.Where(id => id >> 24 == 0x09).Order())
        {
            var motions = Motions(portal.Get<DatMotionTable>(id), CarriesParticles);
            if (motions.Count != 0)
                tables.Add(Did(id), motions);
        }

        string json = JsonSerializer.Serialize(new Dictionary<string, object>
        {
            ["schema"] = Schema,
            ["generator"] = "datpipe",
            ["source"] = "client_portal.dat MotionTables (0x09)",
            ["motion_tables"] = tables,
        }, new JsonSerializerOptions { WriteIndented = true });
        Directory.CreateDirectory(outDir);
        string destination = Path.Combine(outDir, FileName);
        string temporary = destination + ".tmp";
        File.WriteAllText(temporary, json);
        File.Move(temporary, destination, overwrite: true);
        Console.WriteLine($"motion particles: {tables.Count} motion tables, {carries.Count(pair => pair.Value)} " +
            $"animations with particle hooks -> {destination}");
        return 0;
    }

    /// <summary>
    /// The table's motions that play at least one animation carrying particle hooks, cycles then modifiers then
    /// links, each in key order, with every animation it plays (a range of frames, or -1 for the animation's end).
    /// </summary>
    internal static List<Dictionary<string, object>> Motions(DatMotionTable table, Func<uint, bool> carriesParticles)
    {
        var rows = new List<Dictionary<string, object>>();
        void Add(DatMotionData motion, Dictionary<string, object> row)
        {
            if (!motion.Anims.Any(animation => carriesParticles(animation.AnimId)))
                return;
            row["anims"] = motion.Anims.Select(animation => new Dictionary<string, object>
            {
                ["anim"] = Did(animation.AnimId),
                ["low_frame"] = animation.LowFrame,
                ["high_frame"] = animation.HighFrame,
                ["framerate"] = animation.Framerate,
            }).ToList();
            rows.Add(row);
        }

        foreach (var (key, motion) in table.Cycles.OrderBy(pair => pair.Key))
            Add(motion, new Dictionary<string, object> { ["kind"] = "cycle", ["key"] = Did(key) });
        foreach (var (key, motion) in table.Modifiers.OrderBy(pair => pair.Key))
            Add(motion, new Dictionary<string, object> { ["kind"] = "modifier", ["key"] = Did(key) });
        foreach (var (from, links) in table.Links.OrderBy(pair => pair.Key))
        {
            foreach (var (to, motion) in links.OrderBy(pair => pair.Key))
                Add(motion, new Dictionary<string, object> { ["kind"] = "link", ["from"] = Did(from), ["to"] = Did(to) });
        }
        return rows;
    }

    private static string Did(uint id) => $"0x{id:X8}";
}
