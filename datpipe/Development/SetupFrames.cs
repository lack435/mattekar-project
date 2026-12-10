using System.Text.Json;
using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// A Setup's part skeleton as the runtime rig binds it, for the garment fit report (tools/garments/fit_report.py, #4912):
/// each part's GfxObj and the origin of its canonical placement frame (Exporter.CanonicalFrames: Resting, else Default),
/// in Unreal centimetres (RuntimeContentArchive.ToUnrealPosition), as the ACRG rig record writes each part bone's bind
/// (RuntimeContentArchive.BuildRigidRigPayload). A part's origin is its joint: the worn-garment fit places a garment by
/// these (UAcWornGarments::FindFit reads the part bones' reference poses).
///
///   datpipe setup-frames <setup 0x02>
///
/// prints one JSON object. Generated from the player's DATs; never committed.
/// </summary>
internal static class SetupFrames
{
    public static int Print(IReadOnlyList<string> args)
    {
        if (args.Count != 1)
        {
            Console.Error.WriteLine("usage: datpipe setup-frames <setup 0x02>");
            return 1;
        }
        var setupId = Program.ParseId(args[0]);
        if ((setupId >> 24) != 0x02 || !Dats.Portal.Contains(setupId))
        {
            Console.Error.WriteLine($"setup-frames takes a Setup (0x02) in client_portal.dat; got 0x{setupId:X8}");
            return 1;
        }
        var setup = Dats.Portal.Get<DatSetup>(setupId);
        var frames = Exporter.CanonicalFrames(setup);
        var parts = new List<Dictionary<string, object>>();
        for (var index = 0; index < setup.Parts.Count; ++index)
        {
            var frame = frames is not null && index < frames.Count ? frames[index] : null;
            var origin = RuntimeContentArchive.ToUnrealPosition(frame?.Origin ?? System.Numerics.Vector3.Zero);
            parts.Add(new Dictionary<string, object>
            {
                ["part"] = index,
                ["gfxobj"] = setup.Parts[index],
                ["origin"] = new[] { origin.X, origin.Y, origin.Z },
            });
        }
        Console.WriteLine(JsonSerializer.Serialize(new Dictionary<string, object>
        {
            ["setup"] = setupId,
            ["parts"] = parts,
        }));
        return 0;
    }
}
