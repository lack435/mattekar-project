using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;
using System.Text.Encodings.Web;
using System.Text.Json;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Emits the direct-DAT source inventory for ADR 0032 P0. The report binds the
/// exact Setup, DatAnimation, DatMotionTable, and PhysicsScript record bytes while
/// keeping live object classes, equipment semantics, and runtime rate evidence
/// explicitly outside this source-only denominator.
/// </summary>
internal static class CharacterPresentationInventory
{
    public const string ReportSchema = "mattekar.character-presentation-inventory.v1";
    public const string SourceSchema = "mattekar.character-presentation-source.v1";

    private const string SourceDomain = "MATTEKAR-CHARACTER-PRESENTATION-SOURCE-V1";

    private sealed class MetricSet
    {
        private readonly SortedDictionary<string, long> Values = new(StringComparer.Ordinal);

        public void Add(string name, long value = 1)
        {
            Values.TryGetValue(name, out long current);
            Values[name] = checked(current + value);
        }

        public void Maximum(string name, long value)
        {
            if (!Values.TryGetValue(name, out long current) || value > current)
            {
                Values[name] = value;
            }
        }

        public SortedDictionary<string, long> Snapshot() => new(Values, StringComparer.Ordinal);
    }

    private sealed record RecordSetResult(
        string Domain,
        int RecordCount,
        long PayloadBytes,
        string Sha256,
        long UnconsumedBytes);

    public static int Export(string outDir)
    {
        SortedDictionary<string, object> report = Compute();
        Directory.CreateDirectory(outDir);
        string path = Path.Combine(outDir, "source_inventory_v1.json");
        WriteJsonAtomic(path, report);
        Console.WriteLine(
            $"export-character-presentation-inventory: source={report["source_identity_sha256"]} -> {path}");
        return 0;
    }

    public static SortedDictionary<string, object> Compute()
    {
        uint[] setupIds = RecordIds(0x02);
        uint[] animationIds = RecordIds(0x03);
        uint[] motionTableIds = RecordIds(0x09);
        uint[] physicsScriptIds = RecordIds(0x33);

        var setupMetrics = new MetricSet();
        var animationMetrics = new MetricSet();
        var motionMetrics = new MetricSet();
        var scriptMetrics = new MetricSet();
        var animationHookKinds = new MetricSet();
        var animationHookDirections = new MetricSet();
        var scriptHookKinds = new MetricSet();
        var scriptHookDirections = new MetricSet();
        var referencedAnimations = new HashSet<uint>();

        RecordSetResult setups = ScanOwnRecords<DatSetup>(
            "setup", setupIds, (id, setup) => AnalyzeSetup(
                id, setup, setupMetrics, referencedAnimations));
        RecordSetResult animations = ScanOwnRecords<DatAnimation>(
            "animation", animationIds, (id, animation) => AnalyzeAnimation(
                id, animation, animationMetrics, animationHookKinds,
                animationHookDirections));
        RecordSetResult motionTables = ScanOwnRecords<DatMotionTable>(
            "motion-table", motionTableIds, (id, table) => AnalyzeMotionTable(
                id, table, motionMetrics, referencedAnimations));
        RecordSetResult physicsScripts = ScanOwnRecords<DatPhysicsScript>(
            "physics-script", physicsScriptIds, (id, script) => AnalyzePhysicsScript(
                id, script, scriptMetrics, scriptHookKinds, scriptHookDirections));

        var availableAnimations = new HashSet<uint>(animationIds);
        int missingAnimationReferences = referencedAnimations.Count(
            id => !availableAnimations.Contains(id));
        int unreferencedAnimations = animationIds.Count(
            id => !referencedAnimations.Contains(id));

        RecordSetResult[] recordSets = new[]
        {
            setups,
            animations,
            motionTables,
            physicsScripts,
        }.OrderBy(row => row.Domain, StringComparer.Ordinal).ToArray();
        string sourceIdentity = SourceIdentity(recordSets);

        var report = new SortedDictionary<string, object>(StringComparer.Ordinal)
        {
            ["animations"] = animationMetrics.Snapshot(),
            ["hook_kinds"] = new SortedDictionary<string, object>(StringComparer.Ordinal)
            {
                ["animation"] = animationHookKinds.Snapshot(),
                ["physics_script"] = scriptHookKinds.Snapshot(),
            },
            ["hook_playback_directions"] = new SortedDictionary<string, object>(StringComparer.Ordinal)
            {
                ["animation"] = animationHookDirections.Snapshot(),
                ["physics_script"] = scriptHookDirections.Snapshot(),
            },
            ["motion_tables"] = motionMetrics.Snapshot(),
            ["physics_scripts"] = scriptMetrics.Snapshot(),
            ["reference_closure"] = new SortedDictionary<string, object>(StringComparer.Ordinal)
            {
                ["available_animation_count"] = animationIds.Length,
                ["missing_animation_reference_count"] = missingAnimationReferences,
                ["referenced_animation_count"] = referencedAnimations.Count,
                ["unreferenced_animation_count"] = unreferencedAnimations,
            },
            ["schema"] = ReportSchema,
            ["setups"] = setupMetrics.Snapshot(),
            ["source_basis"] = new SortedDictionary<string, object>(StringComparer.Ordinal)
            {
                ["normalization"] = "ascending uint32 record id, uint32 payload length, exact decompressed DAT record bytes",
                ["record_sets"] = recordSets.Select(RecordSetJson).ToArray(),
                ["schema"] = SourceSchema,
            },
            ["source_identity_sha256"] = sourceIdentity,
            ["unresolved_evidence"] = new[]
            {
                "live object class and creature-class denominators",
                "live composed equipment, customization, palette, texture-override, and source-item provenance denominators",
                "representative live pose and event traces",
                "source-to-setup_skeletal animation-hook transport coverage and disposition",
                "script-ring rate, drop, overrun, and discontinuity bounds",
                "movement-speed, haste, slow, and ordinary effective playback-rate bounds",
                "runtime cache, component, render, async, commit, and retirement budgets",
            },
        };
        report["report_identity_sha256"] = ReportIdentity(report);
        return report;
    }

    public static int SelfTest()
    {
        var rows = new[]
        {
            new RecordSetResult("animation", 2, 20, new string('a', 64), 0),
            new RecordSetResult("setup", 1, 10, new string('b', 64), 0),
        };
        string first = SourceIdentity(rows);
        string second = SourceIdentity(rows.Reverse());
        const string Expected = "3609b990b1520bc22ead654cad1cabf79fe188576513ddf8906c190c36958d6a";
        if (first != Expected || first != second || first.Length != 64 || first.Any(character =>
                character is >= 'A' and <= 'F'))
        {
            throw new InvalidDataException("character presentation source identity is not canonical");
        }

        string changedBytes = SourceIdentity(new[]
        {
            rows[0] with { PayloadBytes = 21 },
            rows[1],
        });
        string changedDomain = SourceIdentity(new[]
        {
            rows[0] with { Domain = "animation-other" },
            rows[1],
        });
        string changedDigest = SourceIdentity(new[]
        {
            rows[0] with { Sha256 = new string('c', 64) },
            rows[1],
        });
        string changedUnconsumed = SourceIdentity(new[]
        {
            rows[0] with { UnconsumedBytes = 1 },
            rows[1],
        });
        if (new[] { changedBytes, changedDomain, changedDigest, changedUnconsumed }
            .Any(identity => identity == first))
        {
            throw new InvalidDataException("character presentation source identity omits record-set fields");
        }

        Console.WriteLine("character-presentation-inventory-self-test: PASS");
        return 0;
    }

    internal static uint[] RecordIds(byte type) => Dats.Portal.Ids
        .Where(id => (id >> 24) == type)
        .OrderBy(id => id)
        .ToArray();

    // The domain hash over every record's raw bytes, the bytes its layout leaves unread, and the
    // embedded leading id.
    private static RecordSetResult ScanOwnRecords<ObjectType>(
        string domain,
        IReadOnlyList<uint> ids,
        Action<uint, ObjectType> analyze)
        where ObjectType : class, IDatObject<ObjectType>
    {
        using IncrementalHash hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        hash.AppendData(Encoding.ASCII.GetBytes(SourceDomain + "/" + domain + "\0"));
        long payloadBytes = 0;
        long unconsumedBytes = 0;
        foreach (uint id in ids)
        {
            byte[] payload = Dats.Portal.ReadBytes(id);
            payloadBytes = checked(payloadBytes + payload.Length);
            AppendUInt32(hash, id);
            AppendUInt32(hash, checked((uint)payload.Length));
            hash.AppendData(payload);

            var cursor = new DatCursor(payload);
            ObjectType value;
            try
            {
                value = ObjectType.Unpack(id, ref cursor);
            }
            catch (Exception exception)
            {
                throw new InvalidDataException(
                    $"cannot parse {domain} record 0x{id:X8}: {exception.Message}", exception);
            }
            unconsumedBytes = checked(unconsumedBytes + cursor.Remaining);
            uint embedded = payload.Length >= 4 ? BinaryPrimitives.ReadUInt32LittleEndian(payload) : 0;
            if (embedded != id)
            {
                throw new InvalidDataException(
                    $"{domain} record 0x{id:X8} decoded embedded id 0x{embedded:X8}");
            }
            analyze(id, value);
        }
        return new RecordSetResult(
            domain,
            ids.Count,
            payloadBytes,
            Convert.ToHexString(hash.GetHashAndReset()).ToLowerInvariant(),
            unconsumedBytes);
    }

    private static void AnalyzeSetup(
        uint id,
        DatSetup setup,
        MetricSet metrics,
        HashSet<uint> referencedAnimations)
    {
        metrics.Add("record_count");
        metrics.Add("part_slot_count", setup.Parts.Count);
        metrics.Maximum("maximum_parts_per_setup", setup.Parts.Count);
        metrics.Add("placement_count", setup.PlacementFrames.Count);
        metrics.Maximum("maximum_placements_per_setup", setup.PlacementFrames.Count);
        metrics.Add("holding_location_count", setup.HoldingLocations.Count);
        metrics.Add("connection_point_count", setup.ConnectionPoints.Count);
        metrics.Add("default_scale_count", setup.DefaultScale.Count);
        metrics.Add("setup_light_count", setup.Lights.Count);
        if (setup.DefaultAnimation != 0)
        {
            metrics.Add("default_animation_setup_count");
            referencedAnimations.Add(setup.DefaultAnimation);
        }
        if (setup.DefaultMotionTable != 0)
        {
            metrics.Add("default_motion_table_setup_count");
        }
        if (setup.DefaultScript != 0)
        {
            metrics.Add("default_script_setup_count");
        }
        if (setup.Parts.Count == 0)
        {
            metrics.Add("zero_part_setup_count");
        }
        foreach (uint part in setup.Parts)
        {
            if ((part >> 24) == 0x01)
            {
                metrics.Add("gfx_part_slot_count");
            }
            else
            {
                metrics.Add("non_gfx_part_slot_count");
            }
        }
        foreach ((int placementId, IReadOnlyList<DatFrame> placement) in setup.PlacementFrames)
        {
            if (placement.Count != setup.Parts.Count)
            {
                throw new InvalidDataException(
                    $"setup 0x{id:X8} placement {placementId} has {placement.Count} " +
                    $"part frames for {setup.Parts.Count} parts");
            }
            metrics.Add("placement_part_frame_count", placement.Count);
            // DatSetup rejects a placement frame with hooks; no DAT has one.
            metrics.Add("placement_hook_count", 0);
        }
    }

    private static void AnalyzeAnimation(
        uint id,
        DatAnimation animation,
        MetricSet metrics,
        MetricSet hookKinds,
        MetricSet hookDirections)
    {
        metrics.Add("record_count");
        metrics.Add("frame_count", animation.NumFrames);
        metrics.Add("part_pose_count", checked((long)animation.NumFrames * animation.NumParts));
        metrics.Add("position_frame_count", animation.PosFrames.Count);
        metrics.Maximum("maximum_frames_per_animation", animation.NumFrames);
        metrics.Maximum("maximum_parts_per_animation", animation.NumParts);
        long animationHookCount = 0;
        long maximumHooksPerFrame = 0;
        foreach (DatAnimFrame frame in animation.PartFrames)
        {
            if (frame.Hooks.Any(hook => hook is null))
            {
                throw new InvalidDataException(
                    $"animation 0x{id:X8} contains an undecoded hook kind");
            }
            animationHookCount = checked(animationHookCount + frame.Hooks.Count);
            maximumHooksPerFrame = Math.Max(maximumHooksPerFrame, frame.Hooks.Count);
            foreach (DatAnimHook hook in frame.Hooks)
            {
                hookKinds.Add(hook.HookType.ToString());
                hookDirections.Add(hook.Direction.ToString());
            }
        }
        metrics.Add("hook_count", animationHookCount);
        metrics.Maximum("maximum_hooks_per_animation", animationHookCount);
        metrics.Maximum("maximum_hooks_per_frame", maximumHooksPerFrame);
    }

    private static void AnalyzeMotionTable(
        uint id,
        DatMotionTable table,
        MetricSet metrics,
        HashSet<uint> referencedAnimations)
    {
        metrics.Add("record_count");
        metrics.Add("style_default_count", table.StyleDefaults.Count);
        metrics.Add("cycle_count", table.Cycles.Count);
        metrics.Add("modifier_count", table.Modifiers.Count);
        metrics.Add("link_source_count", table.Links.Count);
        metrics.Add("link_count", table.Links.Values.Sum(targets => targets.Count));
        metrics.Maximum("maximum_cycles_per_table", table.Cycles.Count);
        metrics.Maximum("maximum_modifiers_per_table", table.Modifiers.Count);
        metrics.Maximum("maximum_link_sources_per_table", table.Links.Count);
        metrics.Maximum("maximum_links_per_source", table.Links.Values
            .Select(targets => (long)targets.Count).DefaultIfEmpty(0).Max());

        foreach (DatMotionData motion in table.Cycles.Values)
        {
            AnalyzeMotionData(id, motion, metrics, referencedAnimations);
        }
        foreach (DatMotionData motion in table.Modifiers.Values)
        {
            AnalyzeMotionData(id, motion, metrics, referencedAnimations);
        }
        foreach (Dictionary<uint, DatMotionData> targets in table.Links.Values)
        {
            foreach (DatMotionData motion in targets.Values)
            {
                AnalyzeMotionData(id, motion, metrics, referencedAnimations);
            }
        }
    }

    private static void AnalyzeMotionData(
        uint tableId,
        DatMotionData motion,
        MetricSet metrics,
        HashSet<uint> referencedAnimations)
    {
        metrics.Add("motion_data_count");
        metrics.Add("animation_segment_count", motion.Anims.Count);
        metrics.Maximum("maximum_segments_per_motion", motion.Anims.Count);
        if (motion.Anims.Count > 1)
        {
            metrics.Add("multi_segment_motion_count");
        }
        foreach (DatAnimData animation in motion.Anims)
        {
            if (!float.IsFinite(animation.Framerate))
            {
                throw new InvalidDataException(
                    $"motion table 0x{tableId:X8} has non-finite animation rate");
            }
            if (animation.LowFrame < 0)
            {
                throw new InvalidDataException(
                    $"motion table 0x{tableId:X8} has a negative low frame");
            }
            metrics.Maximum(
                "maximum_absolute_authored_rate_milliframes_per_second_ceiling",
                checked((long)Math.Ceiling(Math.Abs(animation.Framerate) * 1000.0)));
            if (animation.Framerate < 0)
            {
                metrics.Add("reverse_segment_count");
            }
            else if (animation.Framerate == 0)
            {
                metrics.Add("zero_rate_segment_count");
            }
            if (animation.HighFrame == -1)
            {
                metrics.Add("to_end_segment_count");
            }
            metrics.Maximum("maximum_low_frame", animation.LowFrame);
            metrics.Maximum("maximum_explicit_high_frame", Math.Max(animation.HighFrame, 0));
            referencedAnimations.Add(animation.AnimId);
        }
    }

    private static void AnalyzePhysicsScript(
        uint id,
        DatPhysicsScript script,
        MetricSet metrics,
        MetricSet hookKinds,
        MetricSet hookDirections)
    {
        metrics.Add("record_count");
        metrics.Add("entry_count", script.ScriptData.Count);
        metrics.Maximum("maximum_entries_per_script", script.ScriptData.Count);
        double previousStartTime = double.NegativeInfinity;
        foreach (DatScriptEntry entry in script.ScriptData)
        {
            if (!double.IsFinite(entry.StartTime) || entry.StartTime < previousStartTime)
            {
                throw new InvalidDataException(
                    $"physics script 0x{id:X8} has non-finite or unsorted start time");
            }
            previousStartTime = entry.StartTime;
            DatAnimHook hook = entry.Hook
                ?? throw new InvalidDataException(
                    $"physics script 0x{id:X8} contains an undecoded hook kind");
            hookKinds.Add(hook.HookType.ToString());
            hookDirections.Add(hook.Direction.ToString());
        }
    }

    private static SortedDictionary<string, object> RecordSetJson(RecordSetResult row) =>
        new(StringComparer.Ordinal)
        {
            ["domain"] = row.Domain,
            ["payload_bytes"] = row.PayloadBytes,
            ["record_count"] = row.RecordCount,
            ["sha256"] = row.Sha256,
            ["unconsumed_bytes"] = row.UnconsumedBytes,
        };

    private static string SourceIdentity(IEnumerable<RecordSetResult> rows)
    {
        using IncrementalHash hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        hash.AppendData(Encoding.ASCII.GetBytes(SourceDomain + "\0"));
        foreach (RecordSetResult row in rows.OrderBy(row => row.Domain, StringComparer.Ordinal))
        {
            byte[] domain = Encoding.ASCII.GetBytes(row.Domain);
            AppendUInt32(hash, checked((uint)domain.Length));
            hash.AppendData(domain);
            AppendUInt32(hash, checked((uint)row.RecordCount));
            AppendUInt64(hash, checked((ulong)row.PayloadBytes));
            hash.AppendData(Convert.FromHexString(row.Sha256));
            AppendUInt64(hash, checked((ulong)row.UnconsumedBytes));
        }
        return Convert.ToHexString(hash.GetHashAndReset()).ToLowerInvariant();
    }

    private static string ReportIdentity(object value) =>
        Convert.ToHexString(SHA256.HashData(CanonicalJsonBytes(value))).ToLowerInvariant();

    private static void AppendUInt32(IncrementalHash hash, uint value)
    {
        Span<byte> bytes = stackalloc byte[sizeof(uint)];
        BinaryPrimitives.WriteUInt32LittleEndian(bytes, value);
        hash.AppendData(bytes);
    }

    private static void AppendUInt64(IncrementalHash hash, ulong value)
    {
        Span<byte> bytes = stackalloc byte[sizeof(ulong)];
        BinaryPrimitives.WriteUInt64LittleEndian(bytes, value);
        hash.AppendData(bytes);
    }

    internal static void WriteJsonAtomic(
        string path,
        object value,
        string label = "character presentation report")
    {
        string temporary = path + ".tmp";
        File.WriteAllBytes(temporary, CanonicalJsonBytes(value, label));
        File.Move(temporary, path, overwrite: true);
    }

    internal static byte[] CanonicalJsonBytes(
        object value,
        string label = "character presentation report")
    {
        var options = new JsonSerializerOptions
        {
            // Every report string is ASCII. Relaxed ASCII escaping matches
            // Python json.dumps for punctuation such as '<', '>', '&', and '+'.
            Encoder = JavaScriptEncoder.UnsafeRelaxedJsonEscaping,
            WriteIndented = true,
        };
        string json = JsonSerializer.Serialize(value, options).Replace("\r\n", "\n");
        if (json.Any(character => character > 0x7F))
        {
            throw new InvalidDataException($"{label} contains non-ASCII text");
        }
        return Encoding.ASCII.GetBytes(json + "\n");
    }
}
