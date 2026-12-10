using System.Numerics;
using System.Text.Json;

using DatPipe.Dat;

namespace DatPipe;

internal static partial class Particles
{
    // The real DAT parsers on synthetic retail-layout bytes. No DAT install or reflection required.
    public static int ProgramSelfTest()
    {
        int checks = 0;
        void Check(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException("particle program fixture: " + message);
            ++checks;
        }
        using var scriptJson = JsonDocument.Parse(JsonSerializer.Serialize(ScriptProgram(
            ReadParticleFixture<DatPhysicsScript>(writer =>
            {
                writer.Write(0x33000001u);
                writer.Write(10u);
                WriteTimedParticleHook(writer, 2d, AnimHookType.CreateParticle, 1, 0u);
                WriteTimedParticleHook(writer, 2d, AnimHookType.CreateBlockingParticle, -1, 17u);
                WriteTimedParticleHook(writer, 3d, AnimHookType.StopParticle, 0, 17u);
                WriteTimedParticleHook(writer, 4d, AnimHookType.DestroyParticle, -1, 0u);
                WriteTimedParticleHook(writer, 5d, AnimHookType.CallPES, 0, 0x33000002u, 0.0001f);
                WriteTimedParticleHook(writer, 6d, AnimHookType.CallPES, 1, 0x33000002u, 2.5f);
                WriteTimedParticleHook(writer, 7d, AnimHookType.CallPES, 0, 0x33000001u, 10f);
                WriteTimedParticleHook(writer, 8d, AnimHookType.DefaultScript, -1, 0u);
                WriteTimedParticleHook(writer, 9d, AnimHookType.DefaultScriptPart, 1, 9u);
                // The unsupported sound hook still determines the full script duration.
                WriteTimedParticleHook(writer, 123.0000000001d, AnimHookType.Sound, 0, 0x20000001u);
            }))));
        var script = scriptJson.RootElement;
        var ops = script.GetProperty("operations");
        Check(script.GetProperty("source_count").GetInt32() == 10 && ops.GetArrayLength() == 9,
            "source count includes non-particle hooks");
        Check(script.GetProperty("duration").GetDouble() == 123.0000000001d,
            "full duration retains double precision and unsupported timestamps");
        Check(ops[0].GetProperty("op").GetString() == "create" &&
            ops[1].GetProperty("op").GetString() == "create_blocking", "blocking create survives base-class decoding");
        Check(ops[0].GetProperty("emitter_id").GetUInt32() == 0 &&
            ops[3].GetProperty("emitter_id").GetUInt32() == 0, "zero request IDs are not discarded");
        Check(ops[2].GetProperty("op").GetString() == "stop" &&
            ops[3].GetProperty("op").GetString() == "destroy", "stop and destroy stay distinct");
        Check(ops[0].GetProperty("source_index").GetInt32() == 0 &&
            ops[1].GetProperty("source_index").GetInt32() == 1 &&
            ops[0].GetProperty("start_time").GetDouble() == ops[1].GetProperty("start_time").GetDouble(),
            "equal timestamps retain their authored indices without deduplication");
        Check(ops[1].GetProperty("direction").GetInt32() == -1 &&
            ops[2].GetProperty("direction").GetInt32() == 0, "raw direction survives");
        Check(ops[4].GetProperty("script").GetString() == ops[5].GetProperty("script").GetString() &&
            ops[6].GetProperty("script").GetString() == "0x33000001", "repeated and self CallPES remain calls");
        Check(ops[4].GetProperty("pause").GetSingle() == 0.0001f &&
            ops[5].GetProperty("pause").GetSingle() == 2.5f, "pause is a raw float, not a delay schedule");
        Check(ops[0].GetProperty("part_index").GetUInt32() == 3 &&
            ops[0].GetProperty("part_offset")[0].GetSingle() == 11f &&
            ops[0].GetProperty("part_offset")[3].GetSingle() == 0.5f, "raw hook part/frame is not baked");
        Check(ops[7].GetProperty("op").GetString() == "default_script" &&
            ops[8].GetProperty("op").GetString() == "default_script_part" &&
            ops[8].GetProperty("part_index").GetUInt32() == 9 &&
            !ops[7].TryGetProperty("script", out _), "default-table hooks remain unresolved, not setup-script aliases");

        var empty = ReadParticleFixture<DatPhysicsScript>(writer => { writer.Write(0x33000000u); writer.Write(0u); });
        Check((double)ScriptProgram(empty)["duration"] == 0d, "empty script duration");
        var unsorted = ReadParticleFixture<DatPhysicsScript>(writer =>
        {
            writer.Write(0x33000002u); writer.Write(2u);
            WriteTimedParticleHook(writer, 50d, AnimHookType.Sound, 0, 0x20000001u);
            WriteTimedParticleHook(writer, 1d, AnimHookType.StopParticle, 0, 3u);
        });
        Check((double)ScriptProgram(unsorted)["duration"] == 50d, "duration is max, not last authored record");
        bool rejectedNonFinite = false;
        try
        {
            ScriptProgram(ReadParticleFixture<DatPhysicsScript>(writer =>
            {
                writer.Write(0x33000003u); writer.Write(1u);
                WriteTimedParticleHook(writer, double.NaN, AnimHookType.Sound, 0, 0x20000001u);
            }));
        }
        catch (InvalidDataException) { rejectedNonFinite = true; }
        Check(rejectedNonFinite, "even a non-particle hook with invalid time fails instead of shortening the program");

        var table = ReadParticleFixture<DatPhysicsScriptTable>(writer =>
        {
            writer.Write(0x34000001u); writer.Write(2u);
            writer.Write(4u); writer.Write(3u);
            writer.Write(0.75f); writer.Write(0x33000001u);
            writer.Write(0.25f); writer.Write(0u);
            writer.Write(0.75f); writer.Write(0x33000002u);
            writer.Write(0u); writer.Write(0u); // Empty row for an explicit zero enum key.
        });
        using var tableJson = JsonDocument.Parse(JsonSerializer.Serialize(ScriptTableProgram(table)));
        var tableRoot = tableJson.RootElement;
        var tableEntries = tableRoot.GetProperty("entries");
        var candidates = tableEntries[0].GetProperty("candidates");
        Check(tableRoot.GetProperty("source_count").GetInt32() == 2 &&
            tableEntries[0].GetProperty("script_type").GetUInt32() == 4 &&
            tableEntries[1].GetProperty("script_type").GetUInt32() == 0 &&
            tableEntries[1].GetProperty("candidates").GetArrayLength() == 0,
            "table enum keys, empty rows, and source count survive");
        Check(candidates.GetArrayLength() == 3 && candidates[0].GetProperty("mod").GetSingle() == 0.75f &&
            candidates[1].GetProperty("mod").GetSingle() == 0.25f &&
            candidates[2].GetProperty("mod").GetSingle() == 0.75f &&
            candidates[2].GetProperty("source_index").GetInt32() == 2,
            "table thresholds retain stored order and duplicates");
        Check(candidates[0].GetProperty("script").GetString() == "0x33000001" &&
            candidates[1].GetProperty("script").GetString() == "0x00000000" &&
            candidates[2].GetProperty("script").GetString() == "0x33000002",
            "table script identities include zero without selecting or expanding a candidate");

        var info = ReadParticleFixture<DatParticleEmitterInfo>(writer =>
        {
            writer.Write(0x32000001u); writer.Write(0x87654321u);
            writer.Write(2); writer.Write(6); writer.Write(0x01000001u); writer.Write(0u);
            writer.Write(0.123456789123d); writer.Write(9); writer.Write(3); writer.Write(0);
            writer.Write(0d); writer.Write(2d); writer.Write(0.25d);
            for (int i = 0; i < 26; ++i) writer.Write(i + 0.125f);
            writer.Write(7); // Raw nonzero parent-local value must not become bool or 1.
        });
        var raw = RawEmitterRecord(info, 0x87654321u);
        Check((double)raw["total_seconds"] == 0d && (int)raw["total_particles"] == 0,
            "unbounded raw limits are preserved");
        Check((string)raw["gfx_id"] == "0x01000001" && (string)raw["hw_gfx_id"] == "0x00000000",
            "software-only and null hardware selection survive");
        Check((uint)raw["header_word"] == 0x87654321u && (int)raw["is_parent_local"] == 7 &&
            (double)raw["birthrate"] == 0.123456789123d && (float)raw["trans_rand"] == 25.125f,
            "canonical raw fields and precision survive");

        var animation = ReadParticleFixture<DatAnimation>(writer =>
        {
            writer.Write(0x03000001u); writer.Write(0u); writer.Write(0u); writer.Write(3u);
            writer.Write(1u); WriteParticleHook(writer, AnimHookType.StopParticle, -1, 5u);
            writer.Write(1u); WriteParticleHook(writer, AnimHookType.Sound, 0, 0x20000001u);
            writer.Write(1u); WriteParticleHook(writer, AnimHookType.CreateBlockingParticle, 1, 5u);
        });
        using var animationJson = JsonDocument.Parse(JsonSerializer.Serialize(AnimationProgram(animation)));
        var animationRoot = animationJson.RootElement;
        var animOps = animationRoot.GetProperty("operations");
        Check(animationRoot.GetProperty("frame_count").GetUInt32() == 3 &&
            animationRoot.GetProperty("source_count").GetInt32() == 3 && animOps.GetArrayLength() == 2,
            "animation has full frame/hook counts");
        Check(animOps[0].GetProperty("frame_index").GetInt32() == 0 &&
            animOps[1].GetProperty("frame_index").GetInt32() == 2 &&
            animOps[1].GetProperty("source_index").GetInt32() == 0 &&
            !animOps[1].TryGetProperty("start_time", out _), "first/last-frame operations use frames, not invented seconds");

        // Motion table: a stance default, one cycle, no modifiers, one link source with two links (#4742).
        var motionTable = ReadParticleFixture<DatMotionTable>(writer =>
        {
            writer.Write(0x09000001u); writer.Write(0x8000003Du);
            writer.Write(1); writer.Write(0x8000003Du); writer.Write(0x41000003u);
            writer.Write(1); WriteMotion(writer, 0x003D0003u, (0x03000002u, 0, -1, 30f));
            writer.Write(0);
            writer.Write(1); writer.Write(0x00490003u);
            writer.Write(2);
            WriteMotion(writer, 0x1000006Fu, (0x03000002u, 0, 12, 30f), (0x03000001u, 0, -1, 30f));
            WriteMotion(writer, 0x10000070u, (0x03000001u, 0, 24, 30f));
        });
        var motions = MotionParticles.Motions(motionTable, animation => animation == 0x03000001u);
        Check(motions.Count == 2 && (string)motions[0]["kind"] == "link" &&
            (string)motions[0]["from"] == "0x00490003" && (string)motions[0]["to"] == "0x1000006F" &&
            (string)motions[1]["to"] == "0x10000070", "only motions playing a particle-carrying animation are kept");
        var linkAnims = (List<Dictionary<string, object>>)motions[0]["anims"];
        Check(linkAnims.Count == 2 && (string)linkAnims[0]["anim"] == "0x03000002" &&
            (int)linkAnims[0]["high_frame"] == 12 && (int)linkAnims[1]["high_frame"] == -1,
            "a kept motion lists every animation it plays with its raw frame range");
        Check(MotionParticles.Motions(motionTable, _ => false).Count == 0, "no carrier, no rows");

        var setup = DatTestRecords.Setup(new uint[] { 0x01000001u });
        var frame = new DatFrame(new Vector3(21, 22, 23), new Quaternion(0.1f, 0.2f, 0.3f, 0.4f));
        var setupRecord = SetupProgram(setup, [frame]);
        Check((string)setupRecord["default_script"] == "0x00000000" &&
            (string)setupRecord["default_script_table"] == "0x00000000", "separate default identities retain zero");
        Check(((float[][])setupRecord["part_frames"])[0].SequenceEqual(new[] { 21f, 22f, 23f, 0.4f, 0.1f, 0.2f, 0.3f }),
            "static canonical part frame stays separate and in AC coordinates");
        Check(!(bool)SetupProgram(setup, null)["part_frames_present"], "missing part frames are explicit, not synthesized identity");
        int lookups = 0;
        var closure = ParticleMeshClosure([0u, 1u, 2u], id =>
        {
            ++lookups;
            return id == 1 ? [0u, 3u] : new uint[] { 1u };
        });
        Check(closure.SetEquals([1u, 2u, 3u]) && lookups == 3, "root/alternate closure preserves both choices and terminates cycles");
        var declared = DeclaredParticleMeshClosure(
            [(0x01000001u, 0u), (0x01000002u, 0x01000003u), (0u, 0u)],
            id => id == 0x01000003u ? [0x01000004u] : [0u]);
        Check(declared.SetEquals([0x01000001u, 0x01000002u, 0x01000003u, 0x01000004u]),
            "shared runtime corpus includes software-only, both declared roots and alternates without script admission");
        Console.WriteLine($"particle program self-test: PASS ({checks} checks)");
        return 0;
    }

    private static ObjectType ReadParticleFixture<ObjectType>(Action<BinaryWriter> write)
        where ObjectType : class, IDatObject<ObjectType>
    {
        using var stream = new MemoryStream();
        using (var writer = new BinaryWriter(stream, System.Text.Encoding.UTF8, leaveOpen: true)) write(writer);
        var bytes = stream.ToArray();
        var cursor = new DatCursor(bytes);
        var value = ObjectType.Unpack(BitConverter.ToUInt32(bytes, 0), ref cursor);
        if (cursor.Remaining != 0) throw new InvalidDataException("Particle fixture has unread bytes.");
        return value;
    }

    private static void WriteMotion(BinaryWriter writer, uint key,
        params (uint Animation, int LowFrame, int HighFrame, float Framerate)[] animations)
    {
        writer.Write(key);
        writer.Write((byte)animations.Length); writer.Write((byte)0); writer.Write((byte)0); writer.Write((byte)0);
        foreach (var (animation, lowFrame, highFrame, framerate) in animations)
        {
            writer.Write(animation); writer.Write(lowFrame); writer.Write(highFrame); writer.Write(framerate);
        }
    }

    private static void WriteTimedParticleHook(BinaryWriter writer, double time, AnimHookType type,
        int direction, uint id, float pause = 0)
    {
        writer.Write(time);
        WriteParticleHook(writer, type, direction, id, pause);
    }

    private static void WriteParticleHook(BinaryWriter writer, AnimHookType type, int direction, uint id, float pause = 0)
    {
        writer.Write((uint)type); writer.Write(direction);
        if (type == AnimHookType.DefaultScript) return;
        if (type is AnimHookType.CreateParticle or AnimHookType.CreateBlockingParticle)
        {
            writer.Write(0x32000001u); writer.Write(3u);
            foreach (float value in new[] { 11f, 12f, 13f, 0.5f, 0.1f, 0.2f, 0.3f }) writer.Write(value);
        }
        writer.Write(id);
        if (type == AnimHookType.CallPES) writer.Write(pause);
    }
}
