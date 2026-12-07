using System.Numerics;

namespace DatPipe.Dat;

// The animation family (issue #3982), read from the retail layouts: CAnimation_UnPack 0x520660,
// AnimFrame_UnPack 0x5203F0, MotionData_UnPack 0x527170, AnimData_UnPack 0x526A50,
// PhysicsScript_UnPack 0x5223D0, the hook unpackers (CAnimHook_PackHook 0x5275A0 writes the frame:
// type, direction, payload, then 4-byte alignment) and AttackCone_UnPack 0x527C60. The motion table
// and physics script table framing, the hook dispatch and the particle emitter field order have no
// unpacker among the client routines identified; they are read from the DAT bytes, where every
// record then parses to its exact end, and checked field by field against the previous reader.

internal enum AnimHookType : uint
{
    Noop = 0,
    Sound = 1,
    SoundTable = 2,
    Attack = 3,
    AnimDone = 4,
    ReplaceObject = 5,
    Ethereal = 6,
    TransparentPart = 7,
    Luminous = 8,
    LuminousPart = 9,
    Diffuse = 10,
    DiffusePart = 11,
    Scale = 12,
    CreateParticle = 13,
    DestroyParticle = 14,
    StopParticle = 15,
    NoDraw = 16,
    DefaultScript = 17,
    DefaultScriptPart = 18,
    CallPES = 19,
    Transparent = 20,
    SoundTweaked = 21,
    SetOmega = 22,
    TextureVelocity = 23,
    TextureVelocityPart = 24,
    SetLight = 25,
    CreateBlockingParticle = 26,
}

/// <summary>Which playback direction fires a hook (retail BOTH = 0, FORWARD = 1).</summary>
internal enum AnimHookDirection
{
    Backward = -1,
    Both = 0,
    Forward = 1,
}

/// <summary>A hook an animation frame or physics script fires (retail CAnimHook).</summary>
internal abstract class DatAnimHook
{
    public AnimHookType HookType { get; private set; }
    public AnimHookDirection Direction { get; private set; }

    public static DatAnimHook Unpack(ref DatCursor cursor)
    {
        var type = (AnimHookType)cursor.UInt32();
        var direction = (AnimHookDirection)cursor.Int32();
        DatAnimHook hook = type switch
        {
            AnimHookType.Sound => new DatSoundHook(cursor.UInt32()),
            AnimHookType.SoundTable => new DatSoundTableHook(cursor.UInt32()),
            AnimHookType.Attack => new DatAttackHook(DatAttackCone.Unpack(ref cursor)),
            AnimHookType.ReplaceObject => DatReplaceObjectHook.Read(ref cursor),
            AnimHookType.Ethereal => new DatEtherealHook(cursor.Int32()),
            AnimHookType.NoDraw => new DatNoDrawHook(cursor.Int32()),
            AnimHookType.SetLight => new DatSetLightHook(cursor.Int32()),
            AnimHookType.TransparentPart => new DatTransparentPartHook(cursor.UInt32(), cursor.Single(), cursor.Single(), cursor.Single()),
            AnimHookType.LuminousPart => new DatLuminousPartHook(cursor.UInt32(), cursor.Single(), cursor.Single(), cursor.Single()),
            AnimHookType.DiffusePart => new DatDiffusePartHook(cursor.UInt32(), cursor.Single(), cursor.Single(), cursor.Single()),
            AnimHookType.Transparent => new DatTransparentHook(cursor.Single(), cursor.Single(), cursor.Single()),
            AnimHookType.Luminous => new DatLuminousHook(cursor.Single(), cursor.Single(), cursor.Single()),
            AnimHookType.Diffuse => new DatDiffuseHook(cursor.Single(), cursor.Single(), cursor.Single()),
            AnimHookType.Scale => new DatScaleHook(cursor.Single(), cursor.Single()),
            AnimHookType.CreateParticle =>
                new DatCreateParticleHook(cursor.UInt32(), cursor.UInt32(), DatFrame.Unpack(ref cursor), cursor.UInt32()),
            AnimHookType.CreateBlockingParticle =>
                new DatCreateBlockingParticleHook(cursor.UInt32(), cursor.UInt32(), DatFrame.Unpack(ref cursor), cursor.UInt32()),
            AnimHookType.DestroyParticle => new DatDestroyParticleHook(cursor.UInt32()),
            AnimHookType.StopParticle => new DatStopParticleHook(cursor.UInt32()),
            AnimHookType.DefaultScriptPart => new DatDefaultScriptPartHook(cursor.UInt32()),
            AnimHookType.CallPES => new DatCallPesHook(cursor.UInt32(), cursor.Single()),
            AnimHookType.SoundTweaked => new DatSoundTweakedHook(cursor.UInt32(), cursor.Single(), cursor.Single(), cursor.Single()),
            AnimHookType.SetOmega => new DatSetOmegaHook(cursor.Vector3()),
            AnimHookType.TextureVelocity => new DatTextureVelocityHook(cursor.Single(), cursor.Single()),
            AnimHookType.TextureVelocityPart => new DatTextureVelocityPartHook(cursor.UInt32(), cursor.Single(), cursor.Single()),
            AnimHookType.Noop or AnimHookType.AnimDone or AnimHookType.DefaultScript => new DatEmptyHook(),
            _ => throw new InvalidDataException($"unknown animation hook type {(uint)type}"),
        };
        hook.HookType = type;
        hook.Direction = direction;
        cursor.Align4();
        return hook;
    }
}

/// <summary>Noop, AnimDone and DefaultScript: no payload.</summary>
internal sealed class DatEmptyHook : DatAnimHook;

/// <summary>Sound: play a 0x0A wave.</summary>
internal sealed class DatSoundHook(uint id) : DatAnimHook
{
    public uint Id { get; } = id;
}

/// <summary>SoundTable: play the sound table's sound of a type.</summary>
internal sealed class DatSoundTableHook(uint soundType) : DatAnimHook
{
    public uint SoundType { get; } = soundType;
}

/// <summary>The volume an attack sweeps (retail AttackCone).</summary>
internal sealed record DatAttackCone(int PartIndex, Vector2 Left, Vector2 Right, float Radius, float Height)
{
    public static DatAttackCone Unpack(ref DatCursor cursor) => new(cursor.Int32(),
        new Vector2(cursor.Single(), cursor.Single()), new Vector2(cursor.Single(), cursor.Single()),
        cursor.Single(), cursor.Single());
}

internal sealed class DatAttackHook(DatAttackCone cone) : DatAnimHook
{
    public DatAttackCone AttackCone { get; } = cone;
}

/// <summary>ReplaceObject: swap a part's mesh (retail AnimPartChange, a byte part index and a
/// packed 0x01 id).</summary>
internal sealed class DatReplaceObjectHook(byte partIndex, uint partId) : DatAnimHook
{
    public byte PartIndex { get; } = partIndex;
    public uint PartId { get; } = partId;

    public static DatReplaceObjectHook Read(ref DatCursor cursor)
    {
        var part = cursor.Byte();
        // Unpack_AsDataIDOfKnownType 0x6854F0: a u16, or with bit 15 a u16 pair, added to the type base.
        uint head = cursor.UInt16();
        var id = (head & 0x8000) != 0 ? ((head & 0x3FFF) << 16) | cursor.UInt16() : head;
        return new DatReplaceObjectHook(part, 0x01000000 + id);
    }
}

internal sealed class DatEtherealHook(int ethereal) : DatAnimHook
{
    public int Ethereal { get; } = ethereal;
}

internal sealed class DatNoDrawHook(int noDraw) : DatAnimHook
{
    public int NoDraw { get; } = noDraw;
}

internal sealed class DatSetLightHook(int lightsOn) : DatAnimHook
{
    public int LightsOn { get; } = lightsOn;
}

/// <summary>A fade of one part from start to end over time (the *Part fade hooks).</summary>
internal abstract class DatPartFadeHook(uint part, float start, float end, float time) : DatAnimHook
{
    public uint Part { get; } = part;
    public float Start { get; } = start;
    public float End { get; } = end;
    public float Time { get; } = time;
}

internal sealed class DatTransparentPartHook(uint part, float start, float end, float time)
    : DatPartFadeHook(part, start, end, time);

internal sealed class DatLuminousPartHook(uint part, float start, float end, float time)
    : DatPartFadeHook(part, start, end, time);

internal sealed class DatDiffusePartHook(uint part, float start, float end, float time)
    : DatPartFadeHook(part, start, end, time);

/// <summary>A fade of the whole object from start to end over time.</summary>
internal abstract class DatFadeHook(float start, float end, float time) : DatAnimHook
{
    public float Start { get; } = start;
    public float End { get; } = end;
    public float Time { get; } = time;
}

internal sealed class DatTransparentHook(float start, float end, float time) : DatFadeHook(start, end, time);

internal sealed class DatLuminousHook(float start, float end, float time) : DatFadeHook(start, end, time);

internal sealed class DatDiffuseHook(float start, float end, float time) : DatFadeHook(start, end, time);

internal sealed class DatScaleHook(float end, float time) : DatAnimHook
{
    public float End { get; } = end;
    public float Time { get; } = time;
}

/// <summary>CreateParticle: start an emitter on a part at an offset.</summary>
internal class DatCreateParticleHook(uint emitterInfoId, uint partIndex, DatFrame offset, uint emitterId)
    : DatAnimHook
{
    public uint EmitterInfoId { get; } = emitterInfoId;
    public uint PartIndex { get; } = partIndex;
    public DatFrame Offset { get; } = offset;
    public uint EmitterId { get; } = emitterId;
}

/// <summary>CreateBlockingParticle: a CreateParticle the sequence waits on (retail subclass).</summary>
internal sealed class DatCreateBlockingParticleHook(uint emitterInfoId, uint partIndex, DatFrame offset, uint emitterId)
    : DatCreateParticleHook(emitterInfoId, partIndex, offset, emitterId);

internal sealed class DatDestroyParticleHook(uint emitterId) : DatAnimHook
{
    public uint EmitterId { get; } = emitterId;
}

internal sealed class DatStopParticleHook(uint emitterId) : DatAnimHook
{
    public uint EmitterId { get; } = emitterId;
}

internal sealed class DatDefaultScriptPartHook(uint partIndex) : DatAnimHook
{
    public uint PartIndex { get; } = partIndex;
}

/// <summary>CallPES: run a 0x33 physics script after a pause.</summary>
internal sealed class DatCallPesHook(uint pes, float pause) : DatAnimHook
{
    public uint PES { get; } = pes;
    public float Pause { get; } = pause;
}

/// <summary>SoundTweaked (retail SoundTweakedHook_UnPack 0x528380: gid, probability, priority, volume).</summary>
internal sealed class DatSoundTweakedHook(uint soundId, float probability, float priority, float volume) : DatAnimHook
{
    public uint SoundId { get; } = soundId;
    public float Probability { get; } = probability;
    public float Priority { get; } = priority;
    public float Volume { get; } = volume;
}

internal sealed class DatSetOmegaHook(Vector3 axis) : DatAnimHook
{
    public Vector3 Axis { get; } = axis;
}

internal sealed class DatTextureVelocityHook(float uSpeed, float vSpeed) : DatAnimHook
{
    public float USpeed { get; } = uSpeed;
    public float VSpeed { get; } = vSpeed;
}

internal sealed class DatTextureVelocityPartHook(uint partIndex, float uSpeed, float vSpeed) : DatAnimHook
{
    public uint PartIndex { get; } = partIndex;
    public float USpeed { get; } = uSpeed;
    public float VSpeed { get; } = vSpeed;
}
/// <summary>One frame of an animation: a frame per part and the hooks it fires.</summary>
internal sealed class DatAnimFrame(DatFrame[] frames, DatAnimHook[] hooks)
{
    public IReadOnlyList<DatFrame> Frames { get; } = frames;
    public IReadOnlyList<DatAnimHook> Hooks { get; } = hooks;

    public static DatAnimFrame Unpack(ref DatCursor cursor, int parts)
    {
        var frames = new DatFrame[cursor.Count(parts, 28)];
        for (var index = 0; index < parts; ++index)
        {
            frames[index] = DatFrame.Unpack(ref cursor);
        }
        var hooks = new DatAnimHook[cursor.Count(cursor.Int32(), 8)];
        for (var index = 0; index < hooks.Length; ++index)
        {
            hooks[index] = DatAnimHook.Unpack(ref cursor);
        }
        return new DatAnimFrame(frames, hooks);
    }
}

/// <summary>A 0x03 animation (retail CAnimation): per-frame part poses, optional root motion.</summary>
internal sealed class DatAnimation : IDatObject<DatAnimation>
{
    private DatAnimation(uint id, uint flags, uint numParts, DatFrame[] posFrames, DatAnimFrame[] partFrames)
    {
        Id = id;
        Flags = flags;
        NumParts = numParts;
        PosFrames = posFrames;
        PartFrames = partFrames;
    }

    public uint Id { get; }
    public uint Flags { get; }
    public uint NumParts { get; }
    public int NumFrames => PartFrames.Count;

    /// <summary>Root motion per frame; empty unless flag 0x1.</summary>
    public IReadOnlyList<DatFrame> PosFrames { get; }
    public IReadOnlyList<DatAnimFrame> PartFrames { get; }

    public static DatAnimation Unpack(uint id, ref DatCursor cursor)
    {
        cursor.UInt32(); // object id
        var flags = cursor.UInt32();
        var parts = cursor.Count(cursor.Int32(), 0);
        var count = cursor.Count(cursor.Int32(), 4);
        var positions = Array.Empty<DatFrame>();
        if ((flags & 1) != 0)
        {
            positions = new DatFrame[cursor.Count(count, 28)];
            for (var index = 0; index < count; ++index)
            {
                positions[index] = DatFrame.Unpack(ref cursor);
            }
        }
        var frames = new DatAnimFrame[count];
        for (var index = 0; index < count; ++index)
        {
            frames[index] = DatAnimFrame.Unpack(ref cursor, parts);
        }
        return new DatAnimation(id, flags, (uint)parts, positions, frames);
    }
}

/// <summary>A clip of an animation: frames low..high at a frame rate (retail AnimData).</summary>
internal sealed record DatAnimData(uint AnimId, int LowFrame, int HighFrame, float Framerate);

/// <summary>A motion: its animations and optional velocity and omega (retail MotionData).</summary>
internal sealed class DatMotionData
{
    private DatMotionData(uint key, byte bitfield, byte flags, DatAnimData[] anims, Vector3 velocity, Vector3 omega)
    {
        Key = key;
        Bitfield = bitfield;
        Flags = flags;
        Anims = anims;
        Velocity = velocity;
        Omega = omega;
    }

    /// <summary>The motion's own key, stored at its head.</summary>
    public uint Key { get; }
    public byte Bitfield { get; }
    public byte Flags { get; }
    public IReadOnlyList<DatAnimData> Anims { get; }
    public Vector3 Velocity { get; }
    public Vector3 Omega { get; }

    public static DatMotionData Unpack(ref DatCursor cursor)
    {
        var key = cursor.UInt32();
        var count = cursor.Byte();
        var bitfield = cursor.Byte();
        var flags = cursor.Byte();
        cursor.Align4();
        var anims = new DatAnimData[cursor.Count(count, 16)];
        for (var index = 0; index < anims.Length; ++index)
        {
            anims[index] = new DatAnimData(cursor.UInt32(), cursor.Int32(), cursor.Int32(), cursor.Single());
        }
        var velocity = (flags & 1) != 0 ? cursor.Vector3() : Vector3.Zero;
        var omega = (flags & 2) != 0 ? cursor.Vector3() : Vector3.Zero;
        return new DatMotionData(key, bitfield, flags, anims, velocity, omega);
    }

    /// <summary>A count, then that many motions keyed by their own key, in file order.</summary>
    public static Dictionary<uint, DatMotionData> UnpackTable(ref DatCursor cursor)
    {
        var count = cursor.Count(cursor.Int32(), 8);
        var table = new Dictionary<uint, DatMotionData>(count);
        for (var index = 0; index < count; ++index)
        {
            var motion = Unpack(ref cursor);
            table[motion.Key] = motion;
        }
        return table;
    }
}

/// <summary>A 0x09 motion table (retail CMotionTable): style defaults, cycles, modifiers, links.</summary>
internal sealed class DatMotionTable : IDatObject<DatMotionTable>
{
    private DatMotionTable(uint id)
    {
        Id = id;
    }

    public uint Id { get; }
    public uint DefaultStyle { get; private set; }
    public IReadOnlyDictionary<uint, uint> StyleDefaults { get; private set; } = null!;
    public IReadOnlyDictionary<uint, DatMotionData> Cycles { get; private set; } = null!;
    public IReadOnlyDictionary<uint, DatMotionData> Modifiers { get; private set; } = null!;
    public IReadOnlyDictionary<uint, IReadOnlyDictionary<uint, DatMotionData>> Links { get; private set; } = null!;

    public static DatMotionTable Unpack(uint id, ref DatCursor cursor)
    {
        cursor.UInt32(); // object id
        var table = new DatMotionTable(id) { DefaultStyle = cursor.UInt32() };
        var styleCount = cursor.Count(cursor.Int32(), 8);
        var styles = new Dictionary<uint, uint>(styleCount);
        for (var index = 0; index < styleCount; ++index)
        {
            var style = cursor.UInt32();
            styles[style] = cursor.UInt32();
        }
        table.StyleDefaults = styles;
        table.Cycles = DatMotionData.UnpackTable(ref cursor);
        table.Modifiers = DatMotionData.UnpackTable(ref cursor);
        var linkCount = cursor.Count(cursor.Int32(), 8);
        var links = new Dictionary<uint, IReadOnlyDictionary<uint, DatMotionData>>(linkCount);
        for (var index = 0; index < linkCount; ++index)
        {
            var key = cursor.UInt32();
            links[key] = DatMotionData.UnpackTable(ref cursor);
        }
        table.Links = links;
        return table;
    }
}

/// <summary>One timed hook of a physics script.</summary>
internal sealed record DatScriptEntry(double StartTime, DatAnimHook Hook);

/// <summary>A 0x33 physics script (retail PhysicsScript): hooks at start times, in file order.</summary>
internal sealed class DatPhysicsScript : IDatObject<DatPhysicsScript>
{
    private DatPhysicsScript(uint id, DatScriptEntry[] entries)
    {
        Id = id;
        ScriptData = entries;
    }

    public uint Id { get; }
    public IReadOnlyList<DatScriptEntry> ScriptData { get; }

    public static DatPhysicsScript Unpack(uint id, ref DatCursor cursor)
    {
        cursor.UInt32(); // object id
        var entries = new DatScriptEntry[cursor.Count(cursor.Int32(), 16)];
        for (var index = 0; index < entries.Length; ++index)
        {
            entries[index] = new DatScriptEntry(cursor.Double(), DatAnimHook.Unpack(ref cursor));
        }
        cursor.Align4();
        return new DatPhysicsScript(id, entries);
    }
}

/// <summary>A script choice: the first entry whose Mod is at least the caller's value wins.</summary>
internal sealed record DatScriptAndMod(float Mod, uint ScriptId);

/// <summary>A 0x34 physics script table: script type to its ordered script choices.</summary>
internal sealed class DatPhysicsScriptTable : IDatObject<DatPhysicsScriptTable>
{
    private DatPhysicsScriptTable(uint id, Dictionary<uint, IReadOnlyList<DatScriptAndMod>> scripts)
    {
        Id = id;
        ScriptTable = scripts;
    }

    public uint Id { get; }
    public IReadOnlyDictionary<uint, IReadOnlyList<DatScriptAndMod>> ScriptTable { get; }

    public static DatPhysicsScriptTable Unpack(uint id, ref DatCursor cursor)
    {
        cursor.UInt32(); // object id
        var count = cursor.Count(cursor.Int32(), 8);
        var scripts = new Dictionary<uint, IReadOnlyList<DatScriptAndMod>>(count);
        for (var index = 0; index < count; ++index)
        {
            var type = cursor.UInt32();
            var entries = new DatScriptAndMod[cursor.Count(cursor.Int32(), 8)];
            for (var entry = 0; entry < entries.Length; ++entry)
            {
                entries[entry] = new DatScriptAndMod(cursor.Single(), cursor.UInt32());
            }
            scripts[type] = entries;
        }
        return new DatPhysicsScriptTable(id, scripts);
    }
}

/// <summary>A 0x32 particle emitter (retail ParticleEmitterInfo).</summary>
internal sealed class DatParticleEmitterInfo : IDatObject<DatParticleEmitterInfo>
{
    private DatParticleEmitterInfo(uint id)
    {
        Id = id;
    }

    public uint Id { get; }
    public uint Unknown { get; private set; }
    public uint EmitterType { get; private set; }
    public uint ParticleType { get; private set; }
    public uint GfxObjId { get; private set; }
    public uint HwGfxObjId { get; private set; }
    public double Birthrate { get; private set; }
    public int MaxParticles { get; private set; }
    public int InitialParticles { get; private set; }
    public int TotalParticles { get; private set; }
    public double TotalSeconds { get; private set; }
    public double Lifespan { get; private set; }
    public double LifespanRand { get; private set; }
    public Vector3 OffsetDir { get; private set; }
    public float MinOffset { get; private set; }
    public float MaxOffset { get; private set; }
    public Vector3 A { get; private set; }
    public float MinA { get; private set; }
    public float MaxA { get; private set; }
    public Vector3 B { get; private set; }
    public float MinB { get; private set; }
    public float MaxB { get; private set; }
    public Vector3 C { get; private set; }
    public float MinC { get; private set; }
    public float MaxC { get; private set; }
    public float StartScale { get; private set; }
    public float FinalScale { get; private set; }
    public float ScaleRand { get; private set; }
    public float StartTrans { get; private set; }
    public float FinalTrans { get; private set; }
    public float TransRand { get; private set; }
    /// <summary>Nonzero when particles move with the parent; kept as stored.</summary>
    public int IsParentLocal { get; private set; }

    public static DatParticleEmitterInfo Unpack(uint id, ref DatCursor cursor)
    {
        cursor.UInt32(); // object id
        return new DatParticleEmitterInfo(id)
        {
            Unknown = cursor.UInt32(),
            EmitterType = cursor.UInt32(),
            ParticleType = cursor.UInt32(),
            GfxObjId = cursor.UInt32(),
            HwGfxObjId = cursor.UInt32(),
            Birthrate = cursor.Double(),
            MaxParticles = cursor.Int32(),
            InitialParticles = cursor.Int32(),
            TotalParticles = cursor.Int32(),
            TotalSeconds = cursor.Double(),
            Lifespan = cursor.Double(),
            LifespanRand = cursor.Double(),
            OffsetDir = cursor.Vector3(),
            MinOffset = cursor.Single(),
            MaxOffset = cursor.Single(),
            A = cursor.Vector3(),
            MinA = cursor.Single(),
            MaxA = cursor.Single(),
            B = cursor.Vector3(),
            MinB = cursor.Single(),
            MaxB = cursor.Single(),
            C = cursor.Vector3(),
            MinC = cursor.Single(),
            MaxC = cursor.Single(),
            StartScale = cursor.Single(),
            FinalScale = cursor.Single(),
            ScaleRand = cursor.Single(),
            StartTrans = cursor.Single(),
            FinalTrans = cursor.Single(),
            TransRand = cursor.Single(),
            IsParentLocal = cursor.Int32(),
        };
    }
}
