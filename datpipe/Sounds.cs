using System.Security.Cryptography;
using System.Text.Json;
using NLayer;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// ADR 0025 P1: exports the retail 0x0A Wave records to PCM .wav plus sound_manifest.json.
///
/// A Wave record is a WAVEFORMATEX header (<see cref="Wave.Header"/>, the first 16 bytes
/// are the WAV fmt body) followed by the coded payload (<see cref="Wave.Data"/>). PCM records
/// are wrapped into a proper RIFF/WAVE file here. MP3-coded records (format tag 0x0055) are
/// decoded deterministically to signed 16-bit PCM with the pinned managed NLayer decoder.
///
/// Deterministic: sorted DID enumeration, SortedDictionary manifest, culture-invariant JSON,
/// SHA-256 content hash per record.
/// </summary>
internal static class Sounds
{
    private const byte WaveType = 0x0A;
    private const int WaveFormatPcm = 0x0001;
    private const int WaveFormatMp3 = 0x0055;
    private static readonly JsonSerializerOptions Json = new() { WriteIndented = true };

    public static int Export(string outDir)
    {
        Directory.CreateDirectory(outDir);
        var soundsDir = Path.Combine(outDir, "sounds");
        Directory.CreateDirectory(soundsDir);

        var manifest = new SortedDictionary<string, object>(StringComparer.Ordinal);
        var ids = Dats.Portal.Ids
            .Where(k => (k >> 24) == WaveType)
            .OrderBy(k => k)
            .ToArray();

        int pcmCount = 0, mp3Count = 0, otherCount = 0, malformed = 0;
        foreach (var id in ids)
        {
            var wave = Dats.Portal.Get<DatWave>(id);
            manifest[HexId(id)] = Describe(id, wave, soundsDir,
                ref pcmCount, ref mp3Count, ref otherCount, ref malformed);
        }

        var document = new Dictionary<string, object>
        {
            ["generator"] = "datpipe",
            ["schema_version"] = 1,
            ["source"] = "client_portal.dat 0x0A Wave records",
            ["wave_count"] = manifest.Count,
            ["pcm_count"] = pcmCount,
            ["pcm_exported_count"] = pcmCount + mp3Count,
            ["source_pcm_count"] = pcmCount,
            ["mp3_count"] = mp3Count,
            ["mp3_decoded_count"] = mp3Count,
            ["other_codec_count"] = otherCount,
            ["malformed_header_count"] = malformed,
            ["sounds_dir"] = "sounds",
            ["waves"] = manifest,
        };

        var path = Path.Combine(outDir, "sound_manifest.json");
        File.WriteAllText(path, JsonSerializer.Serialize(document, Json));
        Console.WriteLine($"sounds: {manifest.Count} waves ({pcmCount + mp3Count} PCM-ready; "
                        + $"{pcmCount} source PCM, {mp3Count} MP3-decoded, "
                        + $"{otherCount} other-codec, {malformed} malformed) -> {path}");
        if (otherCount > 0)
            Console.WriteLine($"  note: {otherCount} unknown-codec records preserved raw; PCM decode unavailable.");
        return 0;
    }

    private static Dictionary<string, object> Describe(
        uint id, DatWave wave, string soundsDir,
        ref int pcmCount, ref int mp3Count, ref int otherCount, ref int malformed)
    {
        var fmt = ParseFormat(wave.Header);
        var dataLen = wave.Data?.Length ?? 0;
        var hash = Convert.ToHexString(SHA256.HashData(wave.Data ?? Array.Empty<byte>())).ToLowerInvariant();
        var isPcm = fmt.Valid && fmt.FormatTag == WaveFormatPcm;

        var record = new Dictionary<string, object>
        {
            ["did"] = HexId(id),
            ["format_tag"] = fmt.FormatTag,
            ["channels"] = fmt.Channels,
            ["sample_rate"] = fmt.SamplesPerSec,
            ["bits_per_sample"] = fmt.BitsPerSample,
            ["block_align"] = fmt.BlockAlign,
            ["avg_bytes_per_sec"] = fmt.AvgBytesPerSec,
            ["header_bytes"] = wave.Header?.Length ?? 0,
            ["data_bytes"] = dataLen,
            // data/avg is exact for PCM; for a compressed codec it is a nominal estimate
            // (avg_bytes_per_sec is the header's nominal rate; VBR/padding make it approximate).
            ["duration_s"] = fmt.AvgBytesPerSec > 0
                ? RoundDuration(dataLen, fmt.AvgBytesPerSec)
                : 0.0m,
            ["duration_exact"] = isPcm,
            ["sha256"] = hash,
        };

        if (!fmt.Valid)
        {
            malformed++;
            record["codec"] = "unknown";
            record["pcm_exported"] = false;
            record["file"] = null!;
            record["note"] = $"header too short ({wave.Header?.Length ?? 0} bytes) to parse WAVEFORMATEX";
            return record;
        }

        if (fmt.FormatTag == WaveFormatPcm)
        {
            pcmCount++;
            if (fmt.BlockAlign == 0 || fmt.SamplesPerSec == 0 || dataLen % fmt.BlockAlign != 0)
                throw new InvalidDataException($"invalid PCM duration metadata for {HexId(id)}");
            record["duration_s"] = RoundDuration(
                dataLen, checked((long)fmt.BlockAlign * fmt.SamplesPerSec));
            // Wrap the fmt header + payload into a standard RIFF/WAVE file (the 16-byte WAV fmt
            // body, matching what UE imports).
            var file = $"sounds/{id:X8}.wav";
            using (var fs = File.Create(Path.Combine(soundsDir, $"{id:X8}.wav")))
                wave.WriteRiff(fs);
            record["codec"] = "pcm";
            record["pcm_exported"] = true;
            record["file"] = file;
            record["exported_sha256"] = Sha256File(Path.Combine(soundsDir, $"{id:X8}.wav"));
        }
        else if (fmt.FormatTag == WaveFormatMp3)
        {
            mp3Count++;
            var file = $"sounds/{id:X8}.wav";
            var decoded = DecodeMp3(wave.Data ?? Array.Empty<byte>());
            var outputPath = Path.Combine(soundsDir, $"{id:X8}.wav");
            WritePcm16Wave(outputPath, decoded.Samples, decoded.Channels, decoded.SampleRate);
            record["codec"] = "mp3-decoded";
            record["pcm_exported"] = true;
            record["file"] = file;
            record["decoded_channels"] = decoded.Channels;
            record["decoded_sample_rate"] = decoded.SampleRate;
            record["decoded_bits_per_sample"] = 16;
            record["decoded_frames"] = decoded.Samples.Length / decoded.Channels;
            record["duration_s"] = RoundDuration(
                decoded.Samples.Length, checked((long)decoded.Channels * decoded.SampleRate));
            record["duration_exact"] = true;
            record["exported_sha256"] = Sha256File(outputPath);
            record["decoded_sha256"] = record["exported_sha256"];
        }
        else
        {
            // Not PCM, not MP3 -- an unexpected codec. Do NOT mislabel it as PCM or wrap
            // it as RIFF/PCM; preserve the raw payload and record the tag for follow-up.
            otherCount++;
            var file = $"sounds/{id:X8}.bin";
            File.WriteAllBytes(Path.Combine(soundsDir, $"{id:X8}.bin"), wave.Data ?? Array.Empty<byte>());
            record["codec"] = $"tag_0x{fmt.FormatTag:X4}";
            record["pcm_exported"] = false;
            record["file"] = file;
            record["note"] = "unexpected WAVEFORMATEX format tag; raw payload preserved, not decoded";
        }

        return record;
    }

    internal readonly record struct WaveFormat(
        bool Valid, int FormatTag, int Channels, uint SamplesPerSec,
        uint AvgBytesPerSec, int BlockAlign, int BitsPerSample);

    internal readonly record struct DecodedPcm(float[] Samples, int Channels, int SampleRate);

    internal static DecodedPcm DecodeMp3(byte[] payload)
    {
        if (payload.Length == 0)
            throw new InvalidDataException("MP3 payload is empty");

        using var stream = new MemoryStream(payload, writable: false);
        using var decoder = new MpegFile(stream);
        if (decoder.Channels is < 1 or > 2 || decoder.SampleRate <= 0)
            throw new InvalidDataException(
                $"unsupported decoded MP3 format: {decoder.Channels} channels at {decoder.SampleRate} Hz");

        var samples = new List<float>();
        var buffer = new float[8192];
        int read;
        while ((read = decoder.ReadSamples(buffer, 0, buffer.Length)) > 0)
            samples.AddRange(buffer.AsSpan(0, read).ToArray());
        if (samples.Count == 0 || samples.Count % decoder.Channels != 0)
            throw new InvalidDataException("MP3 decoder produced no complete PCM frames");
        return new DecodedPcm(samples.ToArray(), decoder.Channels, decoder.SampleRate);
    }

    internal static void WritePcm16Wave(
        string path, ReadOnlySpan<float> samples, int channels, int sampleRate)
    {
        if (channels is < 1 or > 2 || sampleRate <= 0 || samples.Length % channels != 0)
            throw new InvalidDataException("invalid decoded PCM format");

        const int BitsPerSample = 16;
        var dataBytes = checked(samples.Length * sizeof(short));
        using var stream = File.Create(path);
        using var writer = new BinaryWriter(stream);
        writer.Write("RIFF"u8);
        writer.Write(checked(36 + dataBytes));
        writer.Write("WAVE"u8);
        writer.Write("fmt "u8);
        writer.Write(16);
        writer.Write((ushort)WaveFormatPcm);
        writer.Write((ushort)channels);
        writer.Write(sampleRate);
        var blockAlign = checked((ushort)(channels * BitsPerSample / 8));
        writer.Write(checked(sampleRate * blockAlign));
        writer.Write(blockAlign);
        writer.Write((ushort)BitsPerSample);
        writer.Write("data"u8);
        writer.Write(dataBytes);
        foreach (var sample in samples)
            writer.Write(FloatToPcm16(sample));
    }

    internal static short FloatToPcm16(float sample)
    {
        if (!float.IsFinite(sample))
            throw new InvalidDataException("MP3 decoder produced a non-finite sample");
        if (sample >= 1.0f)
            return short.MaxValue;
        if (sample <= -1.0f)
            return short.MinValue;
        var scaled = (int)Math.Round(sample * 32768.0f, MidpointRounding.AwayFromZero);
        return (short)Math.Clamp(scaled, short.MinValue, short.MaxValue);
    }

    private static string Sha256File(string path)
    {
        using var stream = File.OpenRead(path);
        return Convert.ToHexString(SHA256.HashData(stream)).ToLowerInvariant();
    }

    private static decimal RoundDuration(long numerator, long denominator)
    {
        if (numerator < 0 || denominator <= 0)
            throw new InvalidDataException("invalid duration ratio");
        return Math.Round((decimal)numerator / denominator, 4, MidpointRounding.ToEven);
    }

    // The retail Wave header IS a WAVEFORMATEX; the first 16 bytes are the WAV fmt body:
    // wFormatTag u16@0, nChannels u16@2, nSamplesPerSec u32@4, nAvgBytesPerSec u32@8,
    // nBlockAlign u16@12, wBitsPerSample u16@14 (little-endian, x86 origin).
    internal static WaveFormat ParseFormat(byte[]? header)
    {
        if (header is null || header.Length < 16)
            return new WaveFormat(false, 0, 0, 0, 0, 0, 0);

        return new WaveFormat(
            Valid: true,
            FormatTag: BitConverter.ToUInt16(header, 0),
            Channels: BitConverter.ToUInt16(header, 2),
            SamplesPerSec: BitConverter.ToUInt32(header, 4),
            AvgBytesPerSec: BitConverter.ToUInt32(header, 8),
            BlockAlign: BitConverter.ToUInt16(header, 12),
            BitsPerSample: BitConverter.ToUInt16(header, 14));
    }

    /// <summary>
    /// DAT-independent self-test: WAVEFORMATEX parsing, PCM conversion, and duration/hash
    /// derivation against synthetic data. Returns 0 pass / throws.
    /// </summary>
    public static int SelfTest()
    {
        // 16-bit stereo PCM @ 22050 Hz: tag 1, ch 2, rate 22050, avg 88200, align 4, bits 16.
        var pcm = MakeHeader(0x0001, 2, 22050, 88200, 4, 16);
        var p = ParseFormat(pcm);
        Require(p.Valid && p.FormatTag == 1 && p.Channels == 2 && p.SamplesPerSec == 22050
                && p.AvgBytesPerSec == 88200 && p.BlockAlign == 4 && p.BitsPerSample == 16,
            "PCM header parse");

        // MP3-coded: tag 0x0055, Header[0] == 0x55.
        var mp3 = MakeHeader(WaveFormatMp3, 1, 44100, 16000, 1, 0);
        var m = ParseFormat(mp3);
        Require(m.Valid && m.FormatTag == WaveFormatMp3 && mp3[0] == 0x55, "MP3 header classification");

        Require(FloatToPcm16(-1.0f) == short.MinValue
                && FloatToPcm16(0.0f) == 0
                && FloatToPcm16(1.0f) == short.MaxValue
                && FloatToPcm16(MathF.BitDecrement(1.0f)) == short.MaxValue,
            "float to PCM16 boundaries");

        // Short header -> malformed (not valid), never a false PCM.
        Require(!ParseFormat(new byte[] { 1, 0, 2, 0 }).Valid && !ParseFormat(null).Valid,
            "short/null header rejected");

        // Exact decimal half-even rounding is shared with the strict Python validator.
        Require(RoundDuration(88200, p.AvgBytesPerSec) == 1.0m
                && RoundDuration(3662, 8000) == 0.4578m
                && RoundDuration(65802, 8000) == 8.2252m,
            "duration derivation");

        // SHA-256 is deterministic across calls (manifest reproducibility precedent).
        var payload = new byte[] { 1, 2, 3, 4, 5 };
        var h1 = Convert.ToHexString(SHA256.HashData(payload));
        var h2 = Convert.ToHexString(SHA256.HashData(payload));
        Require(h1 == h2 && h1.Length == 64, "sha-256 determinism");

        Console.WriteLine("sound self-test: WAVEFORMATEX parse, PCM conversion, duration, hash passed");
        return 0;
    }

    private static byte[] MakeHeader(int tag, int channels, uint rate, uint avg, int align, int bits)
    {
        var h = new byte[16];
        BitConverter.GetBytes((ushort)tag).CopyTo(h, 0);
        BitConverter.GetBytes((ushort)channels).CopyTo(h, 2);
        BitConverter.GetBytes(rate).CopyTo(h, 4);
        BitConverter.GetBytes(avg).CopyTo(h, 8);
        BitConverter.GetBytes((ushort)align).CopyTo(h, 12);
        BitConverter.GetBytes((ushort)bits).CopyTo(h, 14);
        return h;
    }

    private static void Require(bool condition, string label)
    {
        if (!condition) throw new InvalidDataException($"sound self-test failed: {label}");
    }

    private static string HexId(uint id) => $"0x{id:X8}";
}
