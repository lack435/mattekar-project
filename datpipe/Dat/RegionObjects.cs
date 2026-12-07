namespace DatPipe.Dat;

// The region (0x13) and scene (0x12) DAT objects (issue #3982), read from the retail layouts:
// CRegionDesc_UnPack 0x4FFEC0, GameTime_UnPack 0x5A7FD0 (TimeOfDay 0x5A7EE0, WeekDay 0x5A7E70,
// Season 0x5A7DF0), SkyDesc_UnPack 0x502820 (DayGroup 0x5025C0, SkyObject 0x501B20, SkyTimeOfDay
// 0x502100, SkyObjectReplace 0x501CD0), CSoundDesc_UnPack 0x503380 (AmbientSTBDesc 0x552510), the
// scene and terrain tables read inline by CRegionDesc_UnPack, LandSurf_UnPack 0x5036D0, TexMerge_UnPack
// 0x505010 (TMTerrainDesc 0x504CC0, TerrainTex 0x5045A0), RegionMisc_UnPack 0x4FF640, Scene_UnPack
// 0x5A7410 and ObjectDesc_UnPack 0x5A7220.

/// <summary>The eight land-definition values a region stores (retail reads and ignores them; the
/// engine's own constants apply). Kept in file order.</summary>
internal sealed record DatLandDefs(int NumBlockLength, int NumBlockWidth, float SquareLength, int LBlockLength,
    int VertexPerCell, float MaxObjHeight, float SkyHeight, float RoadWidth);

internal sealed record DatTimeOfDay(float Begin, bool IsNight, string Name);

internal sealed record DatSeason(int Begin, string Name);

internal sealed class DatGameTime
{
    public double ZeroTimeOfYear { get; init; }
    public int ZeroYear { get; init; }
    public float DayLength { get; init; }
    public int DaysPerYear { get; init; }
    public string YearSpec { get; init; } = "";
    public IReadOnlyList<DatTimeOfDay> TimesOfDay { get; init; } = Array.Empty<DatTimeOfDay>();
    public IReadOnlyList<string> DaysOfWeek { get; init; } = Array.Empty<string>();
    public IReadOnlyList<DatSeason> Seasons { get; init; } = Array.Empty<DatSeason>();

    public static DatGameTime Unpack(ref DatCursor cursor)
    {
        var zero = cursor.Double();
        var zeroYear = cursor.Int32();
        var dayLength = cursor.Single();
        var daysPerYear = cursor.Int32();
        var yearSpec = cursor.PString();
        var times = new DatTimeOfDay[cursor.Count(cursor.Int32(), 4)];
        for (var index = 0; index < times.Length; ++index)
        {
            times[index] = new DatTimeOfDay(cursor.Single(), cursor.Int32() != 0, cursor.PString());
        }
        var days = new string[cursor.Count(cursor.Int32(), 4)];
        for (var index = 0; index < days.Length; ++index)
        {
            days[index] = cursor.PString();
        }
        var seasons = new DatSeason[cursor.Count(cursor.Int32(), 4)];
        for (var index = 0; index < seasons.Length; ++index)
        {
            seasons[index] = new DatSeason(cursor.Int32(), cursor.PString());
        }
        return new DatGameTime
        {
            ZeroTimeOfYear = zero, ZeroYear = zeroYear, DayLength = dayLength, DaysPerYear = daysPerYear,
            YearSpec = yearSpec, TimesOfDay = times, DaysOfWeek = days, Seasons = seasons,
        };
    }
}

/// <summary>A sky object's appearance for one part of the day (retail SkyObject).</summary>
internal sealed record DatSkyObject(float BeginTime, float EndTime, float BeginAngle, float EndAngle,
    float TexVelocityX, float TexVelocityY, uint DefaultGfxObjectId, uint DefaultPesObjectId, uint Properties);

/// <summary>A sky object swapped for another at a time of day (retail SkyObjectReplace).</summary>
internal sealed record DatSkyObjectReplace(uint ObjectIndex, uint GfxObjId, float Rotate, float Transparent,
    float Luminosity, float MaxBright);

/// <summary>Lighting and fog at one time of day (retail SkyTimeOfDay). Colours are packed dwords.</summary>
internal sealed record DatSkyTime(float Begin, float DirBright, float DirHeading, float DirPitch, uint DirColor,
    float AmbBright, uint AmbColor, float MinWorldFog, float MaxWorldFog, uint WorldFogColor, int WorldFog,
    IReadOnlyList<DatSkyObjectReplace> SkyObjReplace);

/// <summary>One kind of day the sky can have (retail DayGroup).</summary>
internal sealed record DatDayGroup(float ChanceOfOccur, string DayName, IReadOnlyList<DatSkyObject> SkyObjects,
    IReadOnlyList<DatSkyTime> SkyTime);

internal sealed record DatSkyDesc(double TickSize, double LightTickSize, IReadOnlyList<DatDayGroup> DayGroups);

/// <summary>One ambient sound of an ambient table (retail AmbientSoundDesc).</summary>
internal sealed record DatAmbientSound(uint SoundType, float Volume, float BaseChance, float MinRate, float MaxRate)
{
    /// <summary>A continuous (looping) sound: retail derives it from a zero base chance.</summary>
    public bool IsContinuous => BaseChance == 0;
}

/// <summary>An ambient sound table entry (retail AmbientSTBDesc).</summary>
internal sealed record DatAmbientTable(uint StbId, IReadOnlyList<DatAmbientSound> AmbientSounds);

/// <summary>A scene type: its ambient table index (0xFFFFFFFF none) and candidate 0x12 scenes.</summary>
internal sealed record DatSceneType(uint StbIndex, IReadOnlyList<uint> Scenes);

/// <summary>A terrain type: name, colour and the scene types it can draw (indices into SceneTypes).</summary>
internal sealed record DatTerrainType(string TerrainName, uint TerrainColor, IReadOnlyList<uint> SceneTypes);

/// <summary>A terrain texture and its tiling and vertex-colour ranges (retail TerrainTex).</summary>
internal sealed record DatTerrainTex(uint TexGid, uint TexTiling, uint MaxVertBright, uint MinVertBright,
    uint MaxVertSaturate, uint MinVertSaturate, uint MaxVertHue, uint MinVertHue, uint DetailTexTiling,
    uint DetailTexGid);

internal sealed record DatTerrainDesc(uint TerrainType, DatTerrainTex TerrainTex);

/// <summary>A blend mask by terrain or road code (retail TerrainAlphaMap / RoadAlphaMap).</summary>
internal sealed record DatAlphaMap(uint Code, uint TexGid);

/// <summary>The terrain blend tables (retail TexMerge).</summary>
internal sealed record DatTexMerge(uint BaseTexSize, IReadOnlyList<DatAlphaMap> CornerTerrainMaps,
    IReadOnlyList<DatAlphaMap> SideTerrainMaps, IReadOnlyList<DatAlphaMap> RoadMaps,
    IReadOnlyList<DatTerrainDesc> TerrainDesc);

internal sealed record DatRegionMisc(uint Version, uint GameMap, uint AutotestMap, uint AutotestMapSize,
    uint ClearCell, uint ClearMonster);

/// <summary>The world region (0x13000000, retail CRegionDesc).</summary>
internal sealed class DatRegion : IDatObject<DatRegion>
{
    private const uint HasSoundFlag = 0x01;
    private const uint HasSceneFlag = 0x02;
    private const uint HasSkyFlag = 0x10;
    private const uint HasMiscFlag = 0x200;

    private DatRegion(uint id)
    {
        Id = id;
    }

    public uint Id { get; }
    public uint RegionNumber { get; private set; }
    public uint Version { get; private set; }
    public string RegionName { get; private set; } = "";
    public DatLandDefs LandDefs { get; private set; } = null!;

    /// <summary>Terrain height by a landblock vertex's height byte.</summary>
    public IReadOnlyList<float> LandHeightTable { get; private set; } = Array.Empty<float>();
    public DatGameTime GameTime { get; private set; } = null!;
    public uint PartsMask { get; private set; }
    /// <summary>The sky (parts-mask 0x10); empty when the region has none.</summary>
    public DatSkyDesc SkyInfo { get; private set; } = new(0, 0, Array.Empty<DatDayGroup>());

    /// <summary>Ambient sound tables (parts-mask 0x01); empty when the region has none.</summary>
    public IReadOnlyList<DatAmbientTable> SoundInfo { get; private set; } = Array.Empty<DatAmbientTable>();

    /// <summary>Scene types (parts-mask 0x02); empty when the region has none.</summary>
    public IReadOnlyList<DatSceneType> SceneTypes { get; private set; } = Array.Empty<DatSceneType>();
    public IReadOnlyList<DatTerrainType> TerrainTypes { get; private set; } = Array.Empty<DatTerrainType>();
    public DatTexMerge TexMerge { get; private set; } = null!;
    public DatRegionMisc? RegionMisc { get; private set; }

    public static DatRegion Unpack(uint id, ref DatCursor cursor)
    {
        cursor.UInt32(); // object id
        var region = new DatRegion(id) { RegionNumber = cursor.UInt32(), Version = cursor.UInt32() };
        if (region.Version != 3)
        {
            throw new InvalidDataException($"region version {region.Version} (retail reads only 3)");
        }
        region.RegionName = cursor.PString();
        region.LandDefs = new DatLandDefs(cursor.Int32(), cursor.Int32(), cursor.Single(), cursor.Int32(),
            cursor.Int32(), cursor.Single(), cursor.Single(), cursor.Single());
        var heights = new float[256];
        for (var index = 0; index < heights.Length; ++index)
        {
            heights[index] = cursor.Single();
        }
        region.LandHeightTable = heights;
        region.GameTime = DatGameTime.Unpack(ref cursor);
        region.PartsMask = cursor.UInt32();
        if ((region.PartsMask & HasSkyFlag) != 0)
        {
            region.SkyInfo = Sky(ref cursor);
        }
        if ((region.PartsMask & HasSoundFlag) != 0)
        {
            region.SoundInfo = Sound(ref cursor);
        }
        if ((region.PartsMask & HasSceneFlag) != 0)
        {
            var sceneTypes = new DatSceneType[cursor.Count(cursor.Int32(), 4)];
            for (var index = 0; index < sceneTypes.Length; ++index)
            {
                sceneTypes[index] = new DatSceneType(cursor.UInt32(), UInt32List(ref cursor));
            }
            region.SceneTypes = sceneTypes;
        }
        var terrainTypes = new DatTerrainType[cursor.Count(cursor.Int32(), 4)];
        for (var index = 0; index < terrainTypes.Length; ++index)
        {
            terrainTypes[index] = new DatTerrainType(cursor.PString(), cursor.UInt32(), UInt32List(ref cursor));
        }
        region.TerrainTypes = terrainTypes;
        if (cursor.UInt32() != 0)
        {
            throw new InvalidDataException("region land surface is a palette shift; no DAT has one");
        }
        region.TexMerge = UnpackTexMerge(ref cursor);
        if ((region.PartsMask & HasMiscFlag) != 0)
        {
            region.RegionMisc = new DatRegionMisc(cursor.UInt32(), cursor.UInt32(), cursor.UInt32(),
                cursor.UInt32(), cursor.UInt32(), cursor.UInt32());
        }
        return region;
    }

    private static DatSkyDesc Sky(ref DatCursor cursor)
    {
        var tick = cursor.Double();
        var lightTick = cursor.Double();
        cursor.Align4();
        var groups = new DatDayGroup[cursor.Count(cursor.Int32(), 4)];
        for (var group = 0; group < groups.Length; ++group)
        {
            var chance = cursor.Single();
            var name = cursor.PString();
            var objects = new DatSkyObject[cursor.Count(cursor.Int32(), 4)];
            for (var index = 0; index < objects.Length; ++index)
            {
                objects[index] = new DatSkyObject(cursor.Single(), cursor.Single(), cursor.Single(), cursor.Single(),
                    cursor.Single(), cursor.Single(), cursor.UInt32(), cursor.UInt32(), cursor.UInt32());
                cursor.Align4();
            }
            var times = new DatSkyTime[cursor.Count(cursor.Int32(), 4)];
            for (var index = 0; index < times.Length; ++index)
            {
                var begin = cursor.Single();
                var dirBright = cursor.Single();
                var dirHeading = cursor.Single();
                var dirPitch = cursor.Single();
                var dirColor = cursor.UInt32();
                var ambBright = cursor.Single();
                var ambColor = cursor.UInt32();
                var minFog = cursor.Single();
                var maxFog = cursor.Single();
                var fogColor = cursor.UInt32();
                var fog = cursor.Int32();
                cursor.Align4();
                var replaces = new DatSkyObjectReplace[cursor.Count(cursor.Int32(), 4)];
                for (var replace = 0; replace < replaces.Length; ++replace)
                {
                    replaces[replace] = new DatSkyObjectReplace(cursor.UInt32(), cursor.UInt32(), cursor.Single(),
                        cursor.Single(), cursor.Single(), cursor.Single());
                    cursor.Align4();
                }
                times[index] = new DatSkyTime(begin, dirBright, dirHeading, dirPitch, dirColor, ambBright, ambColor,
                    minFog, maxFog, fogColor, fog, replaces);
            }
            groups[group] = new DatDayGroup(chance, name, objects, times);
        }
        return new DatSkyDesc(tick, lightTick, groups);
    }

    private static DatAmbientTable[] Sound(ref DatCursor cursor)
    {
        var tables = new DatAmbientTable[cursor.Count(cursor.Int32(), 4)];
        for (var table = 0; table < tables.Length; ++table)
        {
            var stb = cursor.UInt32();
            var sounds = new DatAmbientSound[cursor.Count(cursor.Int32(), 4)];
            for (var index = 0; index < sounds.Length; ++index)
            {
                sounds[index] = new DatAmbientSound(cursor.UInt32(), cursor.Single(), cursor.Single(), cursor.Single(),
                    cursor.Single());
            }
            tables[table] = new DatAmbientTable(stb, sounds);
        }
        return tables;
    }

    private static DatTexMerge UnpackTexMerge(ref DatCursor cursor)
    {
        var baseSize = cursor.UInt32();
        var corners = AlphaMaps(ref cursor);
        var sides = AlphaMaps(ref cursor);
        var roads = AlphaMaps(ref cursor);
        var descs = new DatTerrainDesc[cursor.Count(cursor.Int32(), 4)];
        for (var index = 0; index < descs.Length; ++index)
        {
            descs[index] = new DatTerrainDesc(cursor.UInt32(), new DatTerrainTex(cursor.UInt32(), cursor.UInt32(),
                cursor.UInt32(), cursor.UInt32(), cursor.UInt32(), cursor.UInt32(), cursor.UInt32(), cursor.UInt32(),
                cursor.UInt32(), cursor.UInt32()));
        }
        return new DatTexMerge(baseSize, corners, sides, roads, descs);
    }

    private static DatAlphaMap[] AlphaMaps(ref DatCursor cursor)
    {
        var maps = new DatAlphaMap[cursor.Count(cursor.Int32(), 4)];
        for (var index = 0; index < maps.Length; ++index)
        {
            maps[index] = new DatAlphaMap(cursor.UInt32(), cursor.UInt32());
        }
        return maps;
    }

    private static uint[] UInt32List(ref DatCursor cursor)
    {
        var values = new uint[cursor.Count(cursor.Int32(), 4)];
        for (var index = 0; index < values.Length; ++index)
        {
            values[index] = cursor.UInt32();
        }
        return values;
    }
}

/// <summary>One object a scene can place (retail ObjectDesc).</summary>
internal sealed record DatSceneObject(uint ObjectId, DatFrame BaseLoc, float Freq, float DisplaceX, float DisplaceY,
    float MinScale, float MaxScale, float MaxRotation, float MinSlope, float MaxSlope, uint Align, uint Orient,
    uint WeenieObj);

/// <summary>A 0x12 scene: the objects landscape scenery picks from.</summary>
internal sealed class DatScene : IDatObject<DatScene>
{
    private DatScene(uint id, DatSceneObject[] objects)
    {
        Id = id;
        Objects = objects;
    }

    public uint Id { get; }
    public IReadOnlyList<DatSceneObject> Objects { get; }

    public static DatScene Unpack(uint id, ref DatCursor cursor)
    {
        cursor.UInt32(); // object id
        var objects = new DatSceneObject[cursor.Count(cursor.Int32(), 4)];
        for (var index = 0; index < objects.Length; ++index)
        {
            objects[index] = new DatSceneObject(cursor.UInt32(), DatFrame.Unpack(ref cursor), cursor.Single(),
                cursor.Single(), cursor.Single(), cursor.Single(), cursor.Single(), cursor.Single(), cursor.Single(),
                cursor.Single(), cursor.UInt32(), cursor.UInt32(), cursor.UInt32());
        }
        return new DatScene(id, objects);
    }
}
