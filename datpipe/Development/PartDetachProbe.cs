using System.Numerics;
using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Diagnostic (#4491): which retail clips carry a part away from the part it joins. For every Setup with a
/// motion table (the tables world weenies pair it with, re/tools/data/setup_motiontable.world.json, and its
/// own default), each part is joined to its parent (the Setup's parent index, else the part whose rest origin
/// is nearest). A joint's separation in a frame is how far the child's pivot sits from where the parent part
/// carries it, as a share of the Setup's rest height. Read-only; needs only client_portal.dat.
///
///   datpipe probe-part-detach               # every Setup: histogram and the worst joints
///   datpipe probe-part-detach 0x02000197    # one Setup: every joint's worst frame per clip
/// </summary>
internal static class PartDetachProbe
{
    private sealed record Joint(int Child, int Parent, float Length);

    public static int Run(uint? only, string mapPath)
    {
        // Creature Setups store no motion table: the weenie pairs one (re/tools/data/setup_motiontable.world.json).
        var tablesOf = new Dictionary<uint, List<uint>>();
        if (!File.Exists(mapPath))
        {
            Console.Error.WriteLine($"{mapPath} not found (run from the repository root); using each Setup's own motion table only");
        }
        else
        {
            using var document = System.Text.Json.JsonDocument.Parse(File.ReadAllText(mapPath));
            foreach (var entry in document.RootElement.GetProperty("map").EnumerateObject())
            {
                tablesOf[Convert.ToUInt32(entry.Name, 16)] = [Convert.ToUInt32(entry.Value.GetString(), 16)];
            }
            if (document.RootElement.TryGetProperty("alternates", out var alternates))
            {
                foreach (var entry in alternates.EnumerateObject())
                {
                    var list = tablesOf.TryGetValue(Convert.ToUInt32(entry.Name, 16), out var found) ? found : tablesOf[Convert.ToUInt32(entry.Name, 16)] = [];
                    list.AddRange(entry.Value.EnumerateArray().Select(value => Convert.ToUInt32(value.GetString(), 16)));
                }
            }
        }
        var setups = only is { } id ? new[] { id } : Dats.Portal.Ids.Where(entry => entry >> 24 == 0x02).ToArray();
        var worst = new List<(uint Setup, int Child, int Parent, uint Anim, int Frame, float Share, float OfLength, int Parts)>();
        var histogram = new int[21];
        foreach (var setupId in setups)
        {
            DatSetup setup;
            try { setup = Dats.Portal.Get<DatSetup>(setupId); } catch (Exception) { continue; }
            var tables = tablesOf.TryGetValue(setupId, out var mapped) ? new List<uint>(mapped) : [];
            if (setup.DefaultMotionTable != 0) { tables.Add(setup.DefaultMotionTable); }
            tables = tables.Where(Dats.Portal.Contains).Distinct().ToList();
            if (setup.Parts.Count < 3 || tables.Count == 0) { continue; }
            var rest = setup.PlacementFrames.TryGetValue(0, out var frames) ? frames : setup.PlacementFrames.Values.FirstOrDefault();
            if (rest is null || rest.Count != setup.Parts.Count) { continue; }
            var low = rest.Min(frame => frame.Origin.Z);
            var high = rest.Max(frame => frame.Origin.Z);
            var height = Math.Max(high - low, setup.Height);
            if (height < 0.05f) { continue; }
            var joints = Joints(setup, rest);
            var anims = new HashSet<uint>();
            foreach (var table in tables.Select(Dats.Portal.Get<DatMotionTable>))
            {
                foreach (var motion in table.Cycles.Values.Concat(table.Modifiers.Values).Concat(table.Links.Values.SelectMany(map => map.Values)))
                {
                    foreach (var anim in motion.Anims) { anims.Add(anim.AnimId); }
                }
            }
            foreach (var joint in joints)
            {
                var best = (Anim: 0u, Frame: 0, Share: 0f);
                foreach (var animId in anims.OrderBy(value => value))
                {
                    if (!Dats.Portal.Contains(animId)) { continue; }
                    var anim = Dats.Portal.Get<DatAnimation>(animId);
                    if (anim.NumParts != setup.Parts.Count) { continue; }
                    var clipBest = (Frame: 0, Share: 0f);
                    for (var frame = 0; frame < anim.NumFrames; ++frame)
                    {
                        var pose = anim.PartFrames[frame].Frames;
                        var share = Separation(rest, pose, joint) / height;
                        if (share > clipBest.Share) { clipBest = (frame, share); }
                    }
                    if (only is not null && clipBest.Share > 0.02f)
                    {
                        Console.WriteLine($"  part {joint.Child,2} <- {joint.Parent,2} anim 0x{animId:X8} frame {clipBest.Frame,3}/{anim.NumFrames}: " +
                            $"{clipBest.Share * 100,6:F1}% of height ({clipBest.Share * height / Math.Max(joint.Length, 0.001f),5:F2} x joint length)");
                    }
                    if (clipBest.Share > best.Share) { best = (animId, clipBest.Frame, clipBest.Share); }
                }
                histogram[Math.Min((int)(best.Share * 20), 20)]++;
                worst.Add((setupId, joint.Child, joint.Parent, best.Anim, best.Frame, best.Share,
                    best.Share * height / Math.Max(joint.Length, 0.001f), setup.Parts.Count));
            }
        }
        Console.WriteLine("joint worst-separation histogram (share of rest height, 5% bins; last bin >= 100%):");
        for (var bin = 0; bin < histogram.Length; ++bin)
        {
            Console.WriteLine($"  {bin * 5,3}%: {histogram[bin]}");
        }
        Console.WriteLine("worst joints:");
        foreach (var entry in worst.OrderByDescending(entry => entry.Share).Take(only is null ? 200 : 40))
        {
            Console.WriteLine($"  setup 0x{entry.Setup:X8} ({entry.Parts} parts) part {entry.Child,2} <- {entry.Parent,2}: " +
                $"{entry.Share * 100,6:F1}% of height, {entry.OfLength,5:F2} x joint length, anim 0x{entry.Anim:X8} frame {entry.Frame}");
        }
        return 0;
    }

    private static List<Joint> Joints(DatSetup setup, IReadOnlyList<DatFrame> rest)
    {
        var joints = new List<Joint>();
        for (var child = 0; child < rest.Count; ++child)
        {
            var parent = -1;
            if (setup.ParentIndex.Count == rest.Count && setup.ParentIndex[child] < rest.Count) { parent = (int)setup.ParentIndex[child]; }
            if (parent < 0 || parent == child)
            {
                var nearest = float.MaxValue;
                for (var other = 0; other < rest.Count; ++other)
                {
                    var distance = Vector3.Distance(rest[other].Origin, rest[child].Origin);
                    if (other != child && distance < nearest) { nearest = distance; parent = other; }
                }
            }
            if (parent >= 0 && parent != child)
            {
                joints.Add(new Joint(child, parent, Vector3.Distance(rest[child].Origin, rest[parent].Origin)));
            }
        }
        return joints;
    }

    /// <summary>The child's pivot against where the parent part carries it from the rest pose.</summary>
    private static float Separation(IReadOnlyList<DatFrame> rest, IReadOnlyList<DatFrame> pose, Joint joint)
    {
        var parentRest = rest[joint.Parent];
        var local = Vector3.Transform(rest[joint.Child].Origin - parentRest.Origin, Quaternion.Conjugate(parentRest.Orientation));
        var carried = pose[joint.Parent].Origin + Vector3.Transform(local, pose[joint.Parent].Orientation);
        return Vector3.Distance(carried, pose[joint.Child].Origin);
    }
}
