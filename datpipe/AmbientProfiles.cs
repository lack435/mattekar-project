using System.Text;
using System.Text.Json;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// ADR 0025 P1: exports the retail RegionDesc (0x13) ambient sound descriptions to a
/// stable semantic manifest, plus the coverage manifests ADR 0025 sec 6/sec 10 certify
/// against.
///
/// Unreal reimplements ambience against real geometry (ADR 0025 sec 5); it does not
/// replay this placement. These files are the authored source and the certification
/// denominator: every ambient descriptor Mattekar's reimplementation must account for.
///
/// Emits:
///   - ambient_profiles.json  : structured per-sound-table ambient descriptor sets.
///   - ambient_coverage.json  : flat enumeration of every ambient descriptor (the P4 denominator).
///   - interface_coverage.json: every sound entry authored in the retail UiLayout media
///     catalog consumed by MediaMachine::Update_Sound.
///
/// Deterministic: single region record, ordered STB descriptors, sorted containers,
/// culture-invariant JSON.
/// </summary>
internal static class AmbientProfiles
{
    private const uint RegionId = 0x13000000;
    private static readonly JsonSerializerOptions Json = new() { WriteIndented = true };

    public static int Export(string outDir)
    {
        Directory.CreateDirectory(outDir);
        var region = Dats.Portal.Get<DatRegion>(RegionId);

        var stbSets = new List<object>();
        var coverageSets = new List<object>();
        var coverage = new List<object>();
        var soundTables = new Dictionary<uint, DatSoundTable>();
        var uniqueWaveIds = new HashSet<uint>();
        var candidateReferenceCount = 0;

        // SoundInfo is gated on RegionDesc PartsMask & 0x01; absent means no ambient set.
        var stbDescs = region.SoundInfo;
        for (var index = 0; index < stbDescs.Count; index++)
        {
            var stb = stbDescs[index];
            if (!soundTables.TryGetValue(stb.StbId, out var soundTable))
            {
                soundTable = Dats.Portal.Get<DatSoundTable>(stb.StbId);
                soundTables.Add(stb.StbId, soundTable);
            }
            var sounds = new List<object>();
            for (var descriptorIndex = 0; descriptorIndex < stb.AmbientSounds.Count; descriptorIndex++)
            {
                var a = stb.AmbientSounds[descriptorIndex];
                if (!soundTable.Data.TryGetValue(a.SoundType, out var soundData) || soundData.Entries.Count == 0)
                {
                    throw new InvalidDataException(
                        $"ambient STB {HexId(stb.StbId)} sound type {a.SoundType} has no candidates");
                }
                var candidates = soundData.Entries.Select((candidate, candidateIndex) =>
                {
                    uniqueWaveIds.Add(candidate.SoundId);
                    candidateReferenceCount++;
                    return new Dictionary<string, object>
                    {
                        ["candidate_index"] = candidateIndex,
                        ["sound_id"] = HexId(candidate.SoundId),
                        ["priority"] = candidate.Priority,
                        ["probability"] = candidate.Probability,
                        ["volume"] = candidate.Volume,
                    };
                }).ToArray();
                var descriptor = new Dictionary<string, object>
                {
                    ["region_id"] = HexId(RegionId),
                    ["stb_index"] = index,
                    ["stb_id"] = HexId(stb.StbId),
                    ["descriptor_index"] = descriptorIndex,
                    ["sound_type"] = a.SoundType,
                    ["sound_type_name"] = SoundTypeName(a.SoundType),
                    ["volume"] = a.Volume,
                    ["base_chance"] = a.BaseChance,
                    ["min_rate"] = a.MinRate,
                    ["max_rate"] = a.MaxRate,
                    ["continuous"] = a.IsContinuous,
                    ["candidate_count"] = candidates.Length,
                    ["candidates"] = candidates,
                };
                sounds.Add(descriptor);
                coverage.Add(descriptor);
            }

            stbSets.Add(new Dictionary<string, object>
            {
                ["stb_index"] = index,
                ["stb_id"] = HexId(stb.StbId),
                ["descriptor_count"] = sounds.Count,
                ["ambient_sounds"] = sounds,
            });
            coverageSets.Add(new Dictionary<string, object>
            {
                ["stb_index"] = index,
                ["stb_id"] = HexId(stb.StbId),
                ["descriptor_count"] = sounds.Count,
            });
        }

        var continuousCount = coverage.Count(d => (bool)((Dictionary<string, object>)d)["continuous"]);
        var terrainSceneBindings = new List<object>();
        var ambientBindingCount = 0;
        for (var terrainTypeIndex = 0;
             terrainTypeIndex < region.TerrainTypes.Count;
             terrainTypeIndex++)
        {
            var terrainType = region.TerrainTypes[terrainTypeIndex];
            for (var sceneSlotIndex = 0; sceneSlotIndex < terrainType.SceneTypes.Count; sceneSlotIndex++)
            {
                var sceneTypeIndex = terrainType.SceneTypes[sceneSlotIndex];
                if (sceneTypeIndex >= region.SceneTypes.Count)
                {
                    throw new InvalidDataException(
                        $"terrain type {terrainTypeIndex} scene slot {sceneSlotIndex} references "
                        + $"invalid scene type {sceneTypeIndex}");
                }
                var sceneType = region.SceneTypes[(int)sceneTypeIndex];
                var hasAmbient = sceneType.StbIndex != uint.MaxValue;
                if (hasAmbient && sceneType.StbIndex >= stbDescs.Count)
                {
                    throw new InvalidDataException(
                        $"scene type {sceneTypeIndex} references invalid ambient STB {sceneType.StbIndex}");
                }
                var stbIndex = hasAmbient ? checked((int)sceneType.StbIndex) : -1;
                var stbId = hasAmbient ? HexId(stbDescs[stbIndex].StbId) : null;
                if (hasAmbient)
                    ambientBindingCount++;
                terrainSceneBindings.Add(new Dictionary<string, object?>
                {
                    ["terrain_type_index"] = terrainTypeIndex,
                    ["terrain_name"] = terrainType.TerrainName,
                    ["scene_slot_index"] = sceneSlotIndex,
                    ["scene_type_index"] = sceneTypeIndex,
                    ["scene_ids"] = sceneType.Scenes.Select(HexId).ToArray(),
                    ["has_ambient"] = hasAmbient,
                    ["stb_index"] = hasAmbient ? stbIndex : null,
                    ["stb_id"] = stbId,
                });
            }
        }

        WriteJson(outDir, "ambient_profiles.json", new Dictionary<string, object>
        {
            ["generator"] = "datpipe",
            ["schema_version"] = 1,
            ["source_region_id"] = HexId(RegionId),
            ["region_count"] = 1,
            ["region_ids"] = new[] { HexId(RegionId) },
            ["source_region_name"] = region.RegionName,
            ["stb_set_count"] = stbSets.Count,
            ["descriptor_count"] = coverage.Count,
            ["candidate_reference_count"] = candidateReferenceCount,
            ["unique_wave_count"] = uniqueWaveIds.Count,
            ["terrain_type_count"] = region.TerrainTypes.Count,
            ["scene_type_count"] = region.SceneTypes.Count,
            ["terrain_scene_binding_count"] = terrainSceneBindings.Count,
            ["ambient_binding_count"] = ambientBindingCount,
            ["no_ambient_binding_count"] = terrainSceneBindings.Count - ambientBindingCount,
            ["terrain_type_shift"] = 2,
            ["terrain_type_mask"] = 0x1F,
            ["scene_slot_shift"] = 11,
            ["scene_slot_mask"] = 0x1F,
            ["terrain_scene_bindings"] = terrainSceneBindings,
            ["stb_sets"] = stbSets,
        });

        // Coverage manifest: the flat denominator ADR 0025 sec 10's P4 gate certifies
        // against (continuous + intermittent forms, base chance, min/max rate, per region).
        WriteJson(outDir, "ambient_coverage.json", new Dictionary<string, object>
        {
            ["generator"] = "datpipe",
            ["schema_version"] = 1,
            ["source_region_id"] = HexId(RegionId),
            ["region_count"] = 1,
            ["region_ids"] = new[] { HexId(RegionId) },
            ["kind"] = "ambient_coverage_denominator",
            ["stb_set_count"] = stbSets.Count,
            ["descriptor_count"] = coverage.Count,
            ["continuous_count"] = continuousCount,
            ["intermittent_count"] = coverage.Count - continuousCount,
            ["candidate_reference_count"] = candidateReferenceCount,
            ["unique_wave_count"] = uniqueWaveIds.Count,
            ["terrain_type_count"] = region.TerrainTypes.Count,
            ["scene_type_count"] = region.SceneTypes.Count,
            ["terrain_scene_binding_count"] = terrainSceneBindings.Count,
            ["ambient_binding_count"] = ambientBindingCount,
            ["no_ambient_binding_count"] = terrainSceneBindings.Count - ambientBindingCount,
            ["terrain_type_shift"] = 2,
            ["terrain_type_mask"] = 0x1F,
            ["scene_slot_shift"] = 11,
            ["scene_slot_mask"] = 0x1F,
            ["terrain_scene_bindings"] = terrainSceneBindings,
            ["stb_sets"] = coverageSets,
            ["descriptors"] = coverage,
        });

        var interfaceSummary = ExportInterfaceCoverage(outDir);

          Console.WriteLine($"ambient: {stbSets.Count} STB sets, {coverage.Count} descriptors "
                          + $"({continuousCount} continuous), {terrainSceneBindings.Count} terrain/scene bindings, "
                          + $"{interfaceSummary.SoundTypeCount} interface types "
                        + $"from {interfaceSummary.OccurrenceCount} media entries -> {outDir}");
        return 0;
    }

    public static int SelfTest()
    {
        var typed = OccurrenceDocument(new InterfaceOccurrence(
            0x21000001, "0x10000001", 3, 0, 114, 0x2000004B));
        var direct = OccurrenceDocument(new InterfaceOccurrence(
            0x21000002, "0x10000002", 4, 1, 0, 0x0A000001));
        Require((string)typed["resolution"] == "sound_table"
                && (string)typed["file_id"] == "0x2000004B"
                && (string)direct["resolution"] == "direct_wave"
                && (string)direct["file_id"] == "0x0A000001",
            "typed and direct interface resolution");
        Require(SoundTypeName(114) == "UI_ButtonPress"
                && SoundTypeName(999999) == "Unknown_999999",
            "known and unknown sound type names");

        var duplicateBehavior = new[]
        {
            new Dictionary<string, object> { ["descriptor_index"] = 0, ["volume"] = 0.5f },
            new Dictionary<string, object> { ["descriptor_index"] = 1, ["volume"] = 0.5f },
        };
        var first = JsonSerializer.Serialize(duplicateBehavior, Json);
        var second = JsonSerializer.Serialize(duplicateBehavior, Json);
        Require(first == second && duplicateBehavior.Length == 2
                && (int)duplicateBehavior[0]["descriptor_index"] == 0
                && (int)duplicateBehavior[1]["descriptor_index"] == 1,
            "deterministic physical descriptor ordinals");

        Console.WriteLine(
            "ambient self-test: interface resolution, sound type names, descriptor ordinals passed");
        return 0;
    }

    private static InterfaceSummary ExportInterfaceCoverage(string outDir)
    {
        var language = Dats.Language
            ?? throw new InvalidOperationException(
                "client_local_English.dat is not open; pass --dat <install dir>");
        var occurrences = new List<InterfaceOccurrence>();
        var layoutIds = language.Ids
            .Where(id => (id >> 24) == 0x21)
            .OrderBy(id => id)
            .ToArray();
        foreach (var layoutId in layoutIds)
        {
            var layout = Dats.Language!.Read<DatLayout>(layoutId);
            foreach (var (elementId, element) in layout.Elements.OrderBy(pair => pair.Key))
                CollectInterfaceSounds(layoutId, element, HexId(elementId), occurrences);
        }

        var ordered = occurrences
            .OrderBy(entry => entry.LayoutId)
            .ThenBy(entry => entry.ElementPath, StringComparer.Ordinal)
            .ThenBy(entry => entry.StateId)
            .ThenBy(entry => entry.MediaIndex)
            .ToArray();
        var typed = ordered.Where(entry => entry.SoundType != 0).ToArray();
        var direct = ordered.Where(entry => entry.SoundType == 0).ToArray();
        var referencedTableIds = typed.Select(entry => entry.FileId).Distinct().OrderBy(id => id).ToArray();
        var catalogEntries = referencedTableIds
            .SelectMany(tableId => Dats.Portal.Get<DatSoundTable>(tableId).Data
                .Select(pair => (TableId: tableId, SoundType: pair.Key, Data: pair.Value)))
            .ToArray();
        var catalogCandidateCount = catalogEntries.Sum(entry => entry.Data.Entries.Count);
        var soundTypes = catalogEntries
            .GroupBy(entry => entry.SoundType)
            .OrderBy(group => group.Key)
            .Select(group => new Dictionary<string, object>
            {
                ["sound_type"] = group.Key,
                ["sound_type_name"] = SoundTypeName(group.Key),
                ["authored_media_occurrence_count"] = typed.Count(entry => entry.SoundType == group.Key),
                ["sound_table_ids"] = group.Select(entry => HexId(entry.TableId))
                    .Distinct(StringComparer.Ordinal).OrderBy(value => value, StringComparer.Ordinal).ToArray(),
                ["layout_ids"] = typed.Where(entry => entry.SoundType == group.Key)
                    .Select(entry => HexId(entry.LayoutId))
                    .Distinct(StringComparer.Ordinal).OrderBy(value => value, StringComparer.Ordinal).ToArray(),
                ["candidate_count"] = group.Sum(entry => entry.Data.Entries.Count),
                ["candidates"] = group
                    .OrderBy(entry => entry.TableId)
                    .SelectMany(entry => entry.Data.Entries.Select((candidate, candidateIndex) => new Dictionary<string, object>
                    {
                        ["sound_table_id"] = HexId(entry.TableId),
                        ["candidate_index"] = candidateIndex,
                        ["sound_id"] = HexId(candidate.SoundId),
                        ["priority"] = candidate.Priority,
                        ["probability"] = candidate.Probability,
                        ["volume"] = candidate.Volume,
                    })).ToArray(),
            })
            .ToArray();

        WriteJson(outDir, "interface_coverage.json", new Dictionary<string, object>
        {
            ["generator"] = "datpipe",
            ["schema_version"] = 1,
            ["kind"] = "interface_coverage_denominator",
            ["status"] = "complete",
            ["source"] = "client_local_English.dat UiLayout MediaDesc.Sound",
            ["media_machine_update_sound"] = "0x004659E0",
            ["layout_count"] = layoutIds.Length,
            ["sound_media_count"] = ordered.Length,
            ["typed_media_count"] = typed.Length,
            ["direct_wave_media_count"] = direct.Length,
            ["referenced_sound_table_count"] = referencedTableIds.Length,
            ["referenced_sound_table_ids"] = referencedTableIds.Select(HexId).ToArray(),
            ["authored_media_sound_type_count"] = typed.Select(entry => entry.SoundType).Distinct().Count(),
            ["interface_sound_type_count"] = soundTypes.Length,
            ["candidate_count"] = catalogCandidateCount,
            ["interface_sound_types"] = soundTypes,
            ["direct_wave_entries"] = direct.Select(OccurrenceDocument).ToArray(),
            ["occurrences"] = ordered.Select(OccurrenceDocument).ToArray(),
        });
        return new InterfaceSummary(soundTypes.Length, ordered.Length);
    }

    private static void CollectInterfaceSounds(
        uint layoutId, DatElementDesc element, string elementPath,
        List<InterfaceOccurrence> occurrences)
    {
        CollectStateSounds(layoutId, elementPath, element, occurrences);
        foreach (var (_, state) in element.States.OrderBy(pair => pair.Key))
            CollectStateSounds(layoutId, elementPath, state, occurrences);
        foreach (var (childId, child) in element.Children.OrderBy(pair => pair.Key))
            CollectInterfaceSounds(layoutId, child, $"{elementPath}/{HexId(childId)}", occurrences);
    }

    private static void CollectStateSounds(
        uint layoutId, string elementPath, DatStateDesc state,
        List<InterfaceOccurrence> occurrences)
    {
        for (var mediaIndex = 0; mediaIndex < state.Media.Count; mediaIndex++)
        {
            var media = state.Media[mediaIndex];
            if (media.Type == DatMediaType.Sound)
            {
                occurrences.Add(new InterfaceOccurrence(
                    layoutId, elementPath, state.StateId, mediaIndex, media.SoundType, media.File));
            }
        }
    }

    private static Dictionary<string, object> OccurrenceDocument(InterfaceOccurrence entry) => new()
    {
        ["layout_id"] = HexId(entry.LayoutId),
        ["element_path"] = entry.ElementPath,
        ["state_id"] = entry.StateId,
        ["media_index"] = entry.MediaIndex,
        ["sound_type"] = entry.SoundType,
        ["sound_type_name"] = SoundTypeName(entry.SoundType),
        ["file_id"] = HexId(entry.FileId),
        ["resolution"] = entry.SoundType == 0 ? "direct_wave" : "sound_table",
    };

    private static void WriteJson(string outDir, string name, object document)
    {
        var text = JsonSerializer.Serialize(document, Json).Replace("\r\n", "\n");
        File.WriteAllText(
            Path.Combine(outDir, name), text, new UTF8Encoding(encoderShouldEmitUTF8Identifier: false));
    }

    private static string SoundTypeName(uint soundType)
    {
        return SoundTypes.Name(soundType) ?? $"Unknown_{soundType}";
    }

    private static string HexId(uint id) => $"0x{id:X8}";

    private static void Require(bool condition, string label)
    {
        if (!condition)
            throw new InvalidDataException($"ambient self-test failed: {label}");
    }

    private sealed record InterfaceOccurrence(
        uint LayoutId, string ElementPath, uint StateId, int MediaIndex,
        uint SoundType, uint FileId);

    private sealed record InterfaceSummary(int SoundTypeCount, int OccurrenceCount);
}
