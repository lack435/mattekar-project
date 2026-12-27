using System.Numerics;

namespace DatPipe;

internal static class EnvCellPatchesTests
{
    internal static int Run()
    {
        var failures = new List<string>();
        void Check(bool result, string reason) { if (!result) failures.Add(reason); }
        var builder = new CellStructBuilder();
        builder.Add(new[] { new Vector3(-4,-19,-20.8f), new Vector3(10,-19,-20.8f),
            new Vector3(10,1,-20.8f), new Vector3(-4,1,-20.8f) }, Vector3.UnitZ, surface: 14);
        // Two roof strips leave an actual stair aperture. Their union must never become a hull.
        builder.Add(new[] { new Vector3(-4,-19,-16.1f), new Vector3(10,-19,-16.1f),
            new Vector3(10,-6,-16.1f), new Vector3(-4,-6,-16.1f) }, -Vector3.UnitZ, surface: 4);
        builder.Add(new[] { new Vector3(-2,-6,-16.1f), new Vector3(10,-6,-16.1f),
            new Vector3(10,1,-16.1f), new Vector3(-2,1,-16.1f) }, -Vector3.UnitZ, surface: 4);
        var patches = EnvCellPatches.Analyze(builder.Build());
        Check(patches.Count == 3 && patches.Count(p => p.Normal.Z < -.999f) == 2, "large raised floor and separate roof strips survive");
        Check(patches.Any(p => p.Slot == 14 && MathF.Abs(p.Distance + 20.8f) < .001f), "actual slot and floor level survive");
        var tapered = new[] { new Vector3(6.4f,.8f,-20.8f), new Vector3(8.4f,.8f,-20.8f),
            new Vector3(8.71f,.8f,-17.6f), new Vector3(6.09f,.8f,-17.6f) };
        var patch = EnvCellPatches.AnalyzePolygon(7,tapered);
        Check(patch is not null && patch.Outline.Length == 4 && MathF.Abs(patch.Normal.Y + 1) < .001f,
            "tapered vertical profile retains its exact outline");
        Check(EnvCellPatches.AnalyzePolygon(7,new[] { Vector3.Zero,Vector3.UnitX,new Vector3(1,1,0),new Vector3(0,1,.1f) }) is null,
            "nonplanar face rejected");
        Check(EnvCellPatches.AnalyzePolygon(7,new[] { Vector3.Zero,Vector3.UnitX,new Vector3(1,1,0),new Vector3(0,1,.0004f) }) is not null,
            "submillimetre native corridor rounding retains the complete slot");
        // On a unit quad, lifting one corner by 1.2 mm places vertices 0.6 mm off the area-weighted plane (> 0.5 mm).
        Check(EnvCellPatches.AnalyzePolygon(7,new[] { Vector3.Zero,Vector3.UnitX,new Vector3(1,1,0),new Vector3(0,1,.0012f) }) is null,
            "faces beyond the bounded rounding tolerance remain native");
        // Royal Hall (0x31D6015F, 0x0D0005FB struct 2, poly 2): first three corners are nearly collinear with a 0.13 mm dip.
        var royalHallFloor = new[]
        {
            new Vector3(-10.5f, -10.5f, 0.10000000f),
            new Vector3(-4.75364f, -10.5f, 0.09987250f),
            new Vector3(6.77472f, -10.5f, 0.09987250f),
            new Vector3(6.78f, 12f, 0.1f),
            new Vector3(-10.5f, 12f, 0.1f),
        };
        var hallPatch = EnvCellPatches.AnalyzePolygon(6, royalHallFloor);
        Check(hallPatch is not null && hallPatch.Outline.Length == 4 && hallPatch.Normal.Z > .999f &&
            MathF.Abs(hallPatch.Distance - .1f) < .001f,
            "nearly collinear first three corners keep the whole polygon's floor normal");
        var tiltedNormal=Vector3.Normalize(new Vector3(.01f,.02f,1));
        var tiltedAlong=EnvCellPatches.Along(tiltedNormal);
        Check(MathF.Abs(Vector3.Dot(tiltedNormal,tiltedAlong))<1e-6f && MathF.Abs(tiltedAlong.LengthSquared()-1)<1e-6f,
            "near-horizontal frames remain orthonormal");
        Check(EnvCellPatches.AnalyzePolygon(7,new[] { Vector3.Zero,new Vector3(2,0,0),new Vector3(1,.5f,0),new Vector3(2,2,0),new Vector3(0,2,0) }) is null,
            "concave face cannot fill an opening by convex clipping");
        builder.Add(new[] { Vector3.Zero, Vector3.UnitX, new Vector3(1,1,0),new Vector3(0,1,.1f) },Vector3.UnitZ,surface:14);
        Check(EnvCellPatches.Analyze(builder.Build()).All(p => p.Slot != 14), "unsupported face prevents a partial slot mask");
        var warped = new[] { new Vector3(0,0,0), new Vector3(0,17,0),
            new Vector3(.006f,17,4.4f), new Vector3(0,0,4.4f) };
        var warpedBuilder = new CellStructBuilder();
        warpedBuilder.Add(warped, Vector3.UnitX, surface: 3, back: 8);
        warpedBuilder.Add(new[] { Vector3.Zero, Vector3.UnitX, new Vector3(1,1,0), Vector3.UnitY }, Vector3.UnitZ, surface: 3);
        var warpedPatches = EnvCellPatches.Analyze(warpedBuilder.Build());
        Check(warpedPatches.Count(p => p.Slot == 3) == 3 && warpedPatches.Count(p => p.Slot == 8) == 2,
            "six-millimetre wall warp retains the complete shared slot on both sides");
        var diagonal = Vector3.Lerp(warped[0], warped[2], .5f);
        Check(warpedPatches.Where(p => p.Outline.Length == 3).All(p =>
            MathF.Abs(Vector3.Dot(p.Normal, diagonal) - p.Distance) < 1e-6f),
            "both sides retain the original fan diagonal rather than flattening the wall");
        Check(warpedPatches.Where(p => p.Slot == 8).All(p => p.Normal.X < -.999f),
            "negative-side winding remains inward on the same fan");
        var excessiveWarp = warped.ToArray();
        excessiveWarp[2].X = .011f;
        var excessiveBuilder = new CellStructBuilder();
        excessiveBuilder.Add(excessiveWarp, Vector3.UnitX, surface: 3);
        Check(EnvCellPatches.Analyze(excessiveBuilder.Build()).Count == 0,
            "warps over one centimetre remain unsupported rather than relaxing planarity");
        var deepFloorBuilder = new CellStructBuilder();
        deepFloorBuilder.Add(new[] { new Vector3(-1,-1,-20.8f),new Vector3(1,-1,-20.8f),
            new Vector3(1,1,-20.8f),new Vector3(-1,1,-20.794f) },Vector3.UnitZ,surface:3);
        deepFloorBuilder.Add(new[] { Vector3.Zero,Vector3.UnitX,new Vector3(1,1,0),Vector3.UnitY },Vector3.UnitZ,surface:3);
        Check(EnvCellPatches.Analyze(deepFloorBuilder.Build()).Count == 0,
            "small deep-floor warp with a large tile-grid shift rejects the complete slot");
        var concaveBuilder = new CellStructBuilder();
        concaveBuilder.Add(new[] { Vector3.Zero,new Vector3(2,0,0),new Vector3(1,.5f,.001f),
            new Vector3(2,2,0),new Vector3(0,2,0) },Vector3.UnitZ,surface:3);
        Check(EnvCellPatches.Analyze(concaveBuilder.Build()).Count == 0,
            "triangulation does not fill a warped concave opening");
        foreach (string failure in failures) Console.Error.WriteLine("patch extraction: " + failure);
        Console.WriteLine($"patch extraction self-test: {(failures.Count == 0 ? "passed" : "FAILED")}");
        return failures.Count == 0 ? 0 : 1;
    }
}
