using System.Buffers.Binary;
using System.Drawing;
using System.Drawing.Imaging;
using System.Numerics;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

using DatPipe.Dat;

namespace DatPipe;

internal static partial class RuntimeContentArchive
{
    internal const int SoundHeaderBytes = 64;
    internal const uint MaxSoundSampleRate = 384_000;
    // Must match runtime_content_archive.py MAX_SOUND_FRAME_COUNT: the producer never emits an ACWV
    // record the bundled validator would reject. Retail waves are orders of magnitude smaller; this
    // is a defensive symmetry bound, not a real limit.
    internal const int MaxSoundFrameCount = 200_000_000;

    internal static int ExportSound(uint waveId, string outDir)
    {
        if ((waveId >> 24) != 0x0A || !Dats.Portal.Contains(waveId))
            throw new ArgumentException("runtime sound source id must be a valid 0x0A Wave id");
        var payload = BuildSoundPayload(waveId, out var sampleRate, out var channels, out var frameCount);
        using var identity = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        identity.AppendData("AC-RUNTIME-SOUND-SOURCE-V1\0"u8);
        Span<byte> number = stackalloc byte[sizeof(uint)];
        BinaryPrimitives.WriteUInt32LittleEndian(number, waveId);
        identity.AppendData(number);
        identity.AppendData(payload);
        var archivePath = Path.Combine(outDir, $"runtime-sound-0x{waveId:X8}.accontent");
        Write(archivePath, new[]
        {
            new RuntimeContentRecord(RuntimeContentKind.Sound, waveId, 0, payload),
        }, identity.GetHashAndReset());
        Console.WriteLine($"export-runtime-sound: 0x{waveId:X8} {sampleRate} Hz " +
                          $"ch={channels} frames={frameCount} " +
                          $"data={payload.Length - SoundHeaderBytes:N0} -> {archivePath}");
        return 0;
    }

    internal static int ExportSoundCorpus(string outDir, int limit)
    {
        IEnumerable<uint> ids = Dats.Portal.Ids
            .Where(id => (id >> 24) == 0x0A)
            .OrderBy(id => id);
        if (limit > 0)
            ids = ids.Take(limit);

        var records = new List<RuntimeContentRecord>();
        var skipped = new List<string>();
        long pcmBytes = 0;
        foreach (var waveId in ids)
        {
            try
            {
                var payload = BuildSoundPayload(waveId, out _, out _, out _);
                pcmBytes += payload.Length - SoundHeaderBytes;
                records.Add(new RuntimeContentRecord(RuntimeContentKind.Sound, waveId, 0, payload));
            }
            catch (Exception error) when (error is InvalidDataException or NotSupportedException)
            {
                // A codec/format the runtime sound record does not carry (unknown WAVEFORMATEX tag,
                // non-16/8-bit depth, malformed payload). Dropped exactly as the loose export skips
                // unexpected codecs, counted rather than silently omitted.
                skipped.Add($"0x{waveId:X8}: {error.Message}");
            }
        }
        if (records.Count == 0)
            throw new InvalidDataException("no eligible 0x0A Wave record produced a runtime sound payload");

        using var identity = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        identity.AppendData("AC-RUNTIME-SOUND-CORPUS-V1\0"u8);
        Span<byte> number = stackalloc byte[sizeof(uint)];
        foreach (var record in records.OrderBy(record => record.SourceId))
        {
            BinaryPrimitives.WriteUInt32LittleEndian(number, record.SourceId);
            identity.AppendData(number);
            identity.AppendData(record.Payload.Span);
        }
        var archivePath = Path.Combine(outDir, "runtime-sounds.accontent");
        Write(archivePath, records, identity.GetHashAndReset());
        Console.WriteLine($"export-runtime-sound-corpus: waves={records.Count} " +
                          $"skipped={skipped.Count} pcm_bytes={pcmBytes:N0} -> {archivePath}");
        foreach (var note in skipped)
            Console.WriteLine($"  skipped {note}");
        return 0;
    }

    private static byte[] BuildSoundPayload(
        uint waveId, out int sampleRate, out int channels, out int frameCount)
    {
        var wave = Dats.Portal.Get<DatWave>(waveId);
        var pcm = NormalizeWaveToPcm16(waveId, wave, out sampleRate, out channels);
        return SerializeAcwv(waveId, sampleRate, channels, pcm, out frameCount);
    }

    // WAVEFORMATEX payload -> interleaved signed-16-bit little-endian PCM. Throws
    // InvalidDataException for a malformed payload and NotSupportedException for a codec/bit-depth
    // the runtime sound record does not carry (both are the corpus skip set).
    private static byte[] NormalizeWaveToPcm16(
        uint waveId, DatWave wave, out int sampleRate, out int channels)
    {
        var fmt = Sounds.ParseFormat(wave.Header);
        if (!fmt.Valid)
            throw new InvalidDataException($"wave 0x{waveId:X8} has a malformed WAVEFORMATEX header");
        var data = wave.Data ?? Array.Empty<byte>();

        if (fmt.FormatTag == 0x0055) // MP3 -> decode with the pinned NLayer path (export-sounds parity)
        {
            var decoded = Sounds.DecodeMp3(data);
            sampleRate = decoded.SampleRate;
            channels = decoded.Channels;
            var pcm = new byte[checked(decoded.Samples.Length * sizeof(short))];
            for (var i = 0; i < decoded.Samples.Length; ++i)
                BinaryPrimitives.WriteInt16LittleEndian(
                    pcm.AsSpan(i * sizeof(short), sizeof(short)), Sounds.FloatToPcm16(decoded.Samples[i]));
            return pcm;
        }

        if (fmt.FormatTag != 0x0001)
            throw new NotSupportedException(
                $"wave 0x{waveId:X8} uses unsupported WAVEFORMATEX tag 0x{fmt.FormatTag:X4}");
        if (fmt.Channels is < 1 or > 2)
            throw new InvalidDataException($"wave 0x{waveId:X8} has unsupported channel count {fmt.Channels}");
        if (fmt.SamplesPerSec == 0 || fmt.SamplesPerSec > MaxSoundSampleRate)
            throw new InvalidDataException($"wave 0x{waveId:X8} has unsupported sample rate {fmt.SamplesPerSec}");
        sampleRate = (int)fmt.SamplesPerSec;
        channels = fmt.Channels;

        if (fmt.BitsPerSample == 16)
        {
            if (data.Length == 0 || data.Length % (sizeof(short) * channels) != 0)
                throw new InvalidDataException($"wave 0x{waveId:X8} PCM16 payload is not frame-aligned");
            return (byte[])data.Clone();
        }
        if (fmt.BitsPerSample == 8)
        {
            // WAVEFORMATEX 8-bit PCM is UNSIGNED (silence = 0x80); promote to signed 16-bit.
            if (data.Length == 0 || data.Length % channels != 0)
                throw new InvalidDataException($"wave 0x{waveId:X8} PCM8 payload is not frame-aligned");
            var pcm = new byte[checked(data.Length * sizeof(short))];
            for (var i = 0; i < data.Length; ++i)
                BinaryPrimitives.WriteInt16LittleEndian(
                    pcm.AsSpan(i * sizeof(short), sizeof(short)), (short)((data[i] - 128) << 8));
            return pcm;
        }
        throw new NotSupportedException(
            $"wave 0x{waveId:X8} uses unsupported PCM bit depth {fmt.BitsPerSample}");
    }

    // Interleaved signed-16-bit little-endian PCM -> canonical ACWV record. Pure (no DAT); shared
    // by the producer and the self-test. 64-byte header:
    //   [0..4]"ACWV" [4]u16 major=1 [6]u16 minor=0 [8]u32 headerBytes=64 [12]u32 sampleRate
    //   [16]u16 channels [18]u16 bitsPerSample=16 [20]u32 frameCount [24]u32 waveId
    //   [28]u32 dataOffset=64 [32]u32 dataBytes [36..64] reserved 0
    internal static byte[] SerializeAcwv(
        uint sourceId, int sampleRate, int channels, ReadOnlySpan<byte> pcm16le, out int frameCount)
    {
        if (channels is < 1 or > 2)
            throw new InvalidDataException("ACWV channel count must be 1 or 2");
        if (sampleRate < 1 || sampleRate > MaxSoundSampleRate)
            throw new InvalidDataException("ACWV sample rate is outside the supported range");
        var frameBytes = checked(channels * sizeof(short));
        if (pcm16le.Length == 0 || pcm16le.Length % frameBytes != 0)
            throw new InvalidDataException("ACWV PCM byte length is not a whole number of frames");
        frameCount = pcm16le.Length / frameBytes;
        if (frameCount > MaxSoundFrameCount)
            throw new InvalidDataException("ACWV frame count exceeds the supported maximum");
        var payload = new byte[checked(SoundHeaderBytes + pcm16le.Length)];
        "ACWV"u8.CopyTo(payload);
        BinaryPrimitives.WriteUInt16LittleEndian(payload.AsSpan(4, 2), 1);
        BinaryPrimitives.WriteUInt16LittleEndian(payload.AsSpan(6, 2), 0);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(8, 4), SoundHeaderBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(12, 4), (uint)sampleRate);
        BinaryPrimitives.WriteUInt16LittleEndian(payload.AsSpan(16, 2), (ushort)channels);
        BinaryPrimitives.WriteUInt16LittleEndian(payload.AsSpan(18, 2), 16);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(20, 4), (uint)frameCount);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(24, 4), sourceId);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(28, 4), SoundHeaderBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(32, 4), (uint)pcm16le.Length);
        pcm16le.CopyTo(payload.AsSpan(SoundHeaderBytes));
        return payload;
    }

}
