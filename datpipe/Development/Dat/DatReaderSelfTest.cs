using System.Buffers.Binary;
using System.IO.Compression;

namespace DatPipe.Dat;

/// <summary>
/// <c>datpipe dat-reader-self-test</c> (issue #3982): the own DAT reader against a synthetic DAT
/// file and synthetic images, so it runs in CI with no player DATs. It covers what the real DATs on
/// the developer machine do not: a compressed entry, a free block inside a chain and a bad entry
/// count.
/// </summary>
internal static partial class DatReaderSelfTest
{
    private const int BlockSize = 64;
    private const int NodeBytes = 62 * 4 + 4 + 61 * 24;

    internal static int Run()
    {
        var failures = 0;
        void Check(bool condition, string what)
        {
            Console.WriteLine($"  {(condition ? "ok  " : "FAIL")} {what}");
            failures += condition ? 0 : 1;
        }

        var directory = Path.Combine(Path.GetTempPath(), $"datpipe-dat-self-test-{Guid.NewGuid():N}");
        Directory.CreateDirectory(directory);
        try
        {
            var path = Path.Combine(directory, "synthetic.dat");
            var large = Enumerable.Range(0, 500).Select(value => (byte)(value * 7)).ToArray();
            var plain = Enumerable.Range(0, 300).Select(value => (byte)value).ToArray();
            var builder = new SyntheticDat();
            // A root with one entry and two leaf children exercises the ordered branch walk.
            var lowLeaf = builder.Node(entries: new[] { builder.Entry(0x01000001, new byte[] { 1, 2, 3 }) });
            var highLeaf = builder.Node(entries: new[]
            {
                builder.Entry(0x06000010, large),
                builder.Entry(0x06000011, Compress(plain), compressed: true),
            });
            var root = builder.Node(children: new[] { lowLeaf, highLeaf },
                entries: new[] { builder.Entry(0x04000001, new byte[] { 9 }) });
            File.WriteAllBytes(path, builder.Build(root));

            using (var dat = DatContainer.Open(path))
            {
                Check(dat.Ids.SequenceEqual(new uint[] { 0x01000001, 0x04000001, 0x06000010, 0x06000011 }),
                    "every directory entry is listed in id order");
                Check(dat.ReadBytes(0x01000001).SequenceEqual(new byte[] { 1, 2, 3 }), "a one-block object reads");
                Check(dat.ReadBytes(0x06000010).SequenceEqual(large), "a nine-block chain reads in order");
                Check(dat.ReadBytes(0x06000011).SequenceEqual(plain), "a compressed entry inflates (u32 length + zlib)");
                Check(dat.TryGetEntry(0x06000011, out var entry) && entry.IsCompressed, "the compressed flag is bit 0");
                Check(!dat.Contains(0x06000012) && Throws(() => dat.ReadBytes(0x06000012)), "a missing id is reported");
            }

            // A chain whose blocks lie in another order in the file reads the same: here all but the first are
            // stored back to front, then only the last two are swapped.
            foreach (var order in new[] { new[] { 0, 8, 7, 6, 5, 4, 3, 2, 1 }, new[] { 0, 1, 2, 3, 4, 5, 6, 8, 7 } })
            {
                var scattered = new SyntheticDat();
                var entry = scattered.Entry(0x06000030, large);
                var original = scattered.Build(scattered.Node(entries: new[] { entry }));
                var moved = original.ToArray();
                for (var block = 0; block < order.Length; ++block)
                {
                    var target = moved.AsSpan((int)entry.Offset + order[block] * BlockSize, BlockSize);
                    original.AsSpan((int)entry.Offset + block * BlockSize, BlockSize).CopyTo(target);
                    BinaryPrimitives.WriteUInt32LittleEndian(target,
                        block + 1 < order.Length ? entry.Offset + (uint)(order[block + 1] * BlockSize) : 0u);
                }
                File.WriteAllBytes(path, moved);
                using var dat = DatContainer.Open(path);
                Check(dat.ReadBytes(0x06000030).SequenceEqual(large), "a chain scattered over the file reads in order");
            }

            // A free block (bit 31) inside a chain is corruption, as in retail CLBlockAllocator_Load_Data.
            var corrupt = new SyntheticDat();
            var bad = corrupt.Entry(0x06000020, large);
            var corruptBytes = corrupt.Build(corrupt.Node(entries: new[] { bad }));
            BinaryPrimitives.WriteUInt32LittleEndian(corruptBytes.AsSpan((int)bad.Offset), 0x80000000);
            File.WriteAllBytes(path, corruptBytes);
            using (var dat = DatContainer.Open(path))
            {
                Check(Throws(() => dat.ReadBytes(0x06000020)), "a chain that runs into a free block fails");
            }

            var overfull = new SyntheticDat();
            var overfullBytes = overfull.Build(overfull.Node(entries: Array.Empty<SyntheticEntry>()));
            // The entry count sits at node byte 248, in the chain's fifth block (60 payload bytes each).
            const int countAt = 62 * 4;
            var countOffset = overfull.RootOffset + countAt / (BlockSize - 4) * BlockSize + 4 + countAt % (BlockSize - 4);
            BinaryPrimitives.WriteInt32LittleEndian(overfullBytes.AsSpan(countOffset), 62);
            File.WriteAllBytes(path, overfullBytes);
            Check(Throws(() => DatContainer.Open(path).Dispose()), "a node claiming more than 61 entries fails");

            // #7538: a leaf some DAT tools write with 0xCDCDCDCD in its child slots instead of zero.
            var filled = new SyntheticDat();
            var garbage = Enumerable.Repeat(0xCDCDCDCDu, 3).ToArray();
            var filledLeaf = filled.Node(children: garbage, entries: new[]
            {
                filled.Entry(0x01000002, new byte[] { 4 }),
                filled.Entry(0x01000003, new byte[] { 5 }),
            });
            var filledRoot = filled.Node(children: new[] { filledLeaf, filled.Node(entries: new[]
                { filled.Entry(0x06000001, new byte[] { 6 }) }) },
                entries: new[] { filled.Entry(0x04000001, new byte[] { 7 }) });
            File.WriteAllBytes(path, filled.Build(filledRoot));
            using (var dat = DatContainer.Open(path))
            {
                Check(dat.Ids.SequenceEqual(new uint[] { 0x01000002, 0x01000003, 0x04000001, 0x06000001 }) &&
                    dat.ReadBytes(0x01000003).SequenceEqual(new byte[] { 5 }),
                    "a leaf whose child slots point outside the file still lists its entries");
            }

            Overlay(Check, directory, path, plain);
            RoomsOfDeletedInfo(Check, directory);
            BiomeSourceMissing(Check, directory);
            OriginalViewSceneryMissingDegradeTable(Check, directory);
            SurfaceTextureFallback(Check, directory);
        }
        finally
        {
            Directory.Delete(directory, recursive: true);
        }

        Images(Check);
        Geometry(Check);
        Tables(Check);
        Console.WriteLine(failures == 0 ? "dat-reader-self-test: OK" : $"dat-reader-self-test: {failures} failure(s)");
        return failures == 0 ? 0 : 1;
    }

    private static void SurfaceTextureFallback(Action<bool, string> check, string directory)
    {
        const uint EmptyTexture = 0x05000001;
        const uint DanglingTexture = 0x05000002;
        const uint UsableTexture = 0x05000003;
        const uint PresentImage = 0x06000001;
        const uint MissingImage = 0x06000002;
        const uint EmptySurface = 0x08000001;
        const uint DanglingSurface = 0x08000002;
        const uint UsableSurface = 0x08000003;
        const uint AbsentSurface = 0x08000004;
        var portal = new SyntheticDat();

        SyntheticEntry SurfaceTexture(uint id, params uint[] images)
        {
            var bytes = new byte[13 + images.Length * sizeof(uint)];
            BinaryPrimitives.WriteUInt32LittleEndian(bytes, id);
            BinaryPrimitives.WriteInt32LittleEndian(bytes.AsSpan(9), images.Length);
            for (int index = 0; index < images.Length; ++index)
                BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(13 + index * sizeof(uint)), images[index]);
            return portal.Entry(id, bytes);
        }

        SyntheticEntry Surface(uint id, uint textureId)
        {
            var bytes = new byte[24];
            BinaryPrimitives.WriteUInt32LittleEndian(bytes, (uint)(SurfaceFlags.Base1ClipMap | SurfaceFlags.InvAlpha));
            BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(4), textureId);
            BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(8), 0x04000001);
            BinaryPrimitives.WriteSingleLittleEndian(bytes.AsSpan(20), 1.0f);
            return portal.Entry(id, bytes);
        }

        var image = new byte[28];
        BinaryPrimitives.WriteUInt32LittleEndian(image, PresentImage);
        BinaryPrimitives.WriteInt32LittleEndian(image.AsSpan(8), 1);
        BinaryPrimitives.WriteInt32LittleEndian(image.AsSpan(12), 1);
        BinaryPrimitives.WriteUInt32LittleEndian(image.AsSpan(16), (uint)PixelFormatId.PFID_A8R8G8B8);
        BinaryPrimitives.WriteInt32LittleEndian(image.AsSpan(20), 4);
        image.AsSpan(24).Fill(0xFF);
        var entries = new[]
        {
            SurfaceTexture(EmptyTexture),
            SurfaceTexture(DanglingTexture, MissingImage),
            SurfaceTexture(UsableTexture, MissingImage, PresentImage),
            portal.Entry(PresentImage, image),
            Surface(EmptySurface, EmptyTexture),
            Surface(DanglingSurface, DanglingTexture),
            Surface(UsableSurface, UsableTexture),
        };
        File.WriteAllBytes(Path.Combine(directory, "client_portal.dat"), portal.Build(portal.Node(entries: entries)));
        Dats.Open(directory, loadCell: false);
        using var openedPortal = Dats.Portal;
        TextWriter originalError = Console.Error;
        using var warnings = new StringWriter();
        try
        {
            Console.SetError(warnings);
            foreach (uint surfaceId in new[] { EmptySurface, DanglingSurface, AbsentSurface })
            {
                var binding = RuntimeMaterialBindingCodec.Build(surfaceId);
                check(binding.SurfaceId == surfaceId && binding.SurfaceFlags == SurfaceFlags.Base1Solid &&
                      binding.BlendMode == RuntimeMaterialBlendMode.Opaque && binding.ColorArgb == 0xFFFFFFFF &&
                      binding.TextureSourceId == 0 && binding.PaletteId == 0 && binding.TextureFlags == 0,
                      $"surface 0x{surfaceId:X8} keeps a solid binding when the surface or its image is absent");
            }
            var usable = RuntimeMaterialBindingCodec.Build(UsableSurface);
            check(usable.TextureSourceId == UsableTexture && usable.SurfaceFlags.HasFlag(SurfaceFlags.Base1ClipMap),
                  "a later usable image keeps the original textured binding");
            string[] lines = warnings.ToString().Split(Environment.NewLine, StringSplitOptions.RemoveEmptyEntries);
            check(lines.Length == 3 && lines[0].Contains($"0x{EmptyTexture:X8}") &&
                  lines[1].Contains($"0x{DanglingTexture:X8}") && lines[2].Contains($"0x{AbsentSurface:X8}"),
                  "the two unusable surface textures and the absent surface are reported");
        }
        finally
        {
            Console.SetError(originalError);
        }
    }

    private static byte[] EmptyRegion(uint regionId)
    {
        using var region = new MemoryStream();
        using (var writer = new BinaryWriter(region, System.Text.Encoding.ASCII, leaveOpen: true))
        {
            writer.Write(regionId);
            writer.Write(0u); // Region number.
            writer.Write(3u); // Region version.
            writer.Write(0u); // Empty region name and alignment.
            writer.Write(new byte[8 * sizeof(uint) + 256 * sizeof(float)]); // Land definitions and heights.
            writer.Write(new byte[sizeof(double) + 7 * sizeof(uint)]); // Game time and empty lists.
            writer.Write(new byte[8 * sizeof(uint)]); // Parts mask, terrain types, land surface and TexMerge.
        }
        return region.ToArray();
    }

    private static void BiomeSourceMissing(Action<bool, string> check, string directory)
    {
        const uint Center = 0xB8F0;
        const uint Missing = 0xB8F1;
        const uint RegionId = 0x13000000;
        var portal = new SyntheticDat();
        File.WriteAllBytes(Path.Combine(directory, "client_portal.dat"),
            portal.Build(portal.Node(entries: new[] { portal.Entry(RegionId, EmptyRegion(RegionId)) })));

        var cell = new SyntheticDat();
        var entries = new List<SyntheticEntry>();
        foreach (uint word in BiomeProductionSource.RegionalTargets(0xB7EF, 3))
        {
            if (word == Missing)
            {
                continue;
            }
            uint id = (word << 16) | 0xFFFF;
            var terrain = new byte[252]; // ID, objects flag, 81 terrain words, 81 heights and alignment.
            BinaryPrimitives.WriteUInt32LittleEndian(terrain, id);
            entries.Add(cell.Entry(id, terrain));
        }
        File.WriteAllBytes(Path.Combine(directory, "client_cell_1.dat"),
            cell.Build(cell.Node(entries: entries.ToArray())));
        Dats.Open(directory, loadCell: true);
        TextWriter originalError = Console.Error;
        using var warning = new StringWriter();
        try
        {
            Console.SetError(warning);
            var (missing, examples) = SetupDatCheck.CountMissingLandblocks(Dats.Cell!);
            check(missing == 65025 - entries.Count && examples[0] == "0x0000",
                  "setup counts missing outdoor records in a readable sparse cell DAT");
            var output = Path.Combine(directory, "biome");
            check(BiomeProductionSource.Export(output, new[] { Center }) == 0 &&
                  File.Exists(Path.Combine(output, "biome_production_source_v1.acbs")),
                  "biome proof export writes its source when a neighbor is absent");
            using var lines = new StringReader(warning.ToString());
            string? line = lines.ReadLine();
            check(line is not null && line.Contains("client_cell_1.dat") && line.Contains("0xB8F1") &&
                  lines.ReadLine() is null, "biome proof export reports the missing landblock once");
        }
        finally
        {
            Console.SetError(originalError);
            Dats.Cell?.Dispose();
            Dats.Portal.Dispose();
        }
    }

    // #7539: the native client's per-server overlay of records a DAT-patching server sent.
    private static void Overlay(Action<bool, string> check, string directory, string path, byte[] plain)
    {
        var builder = new SyntheticDat();
        File.WriteAllBytes(path, builder.Build(builder.Node(entries: new[]
        {
            builder.Entry(0x01000001, new byte[] { 1, 2, 3 }),
            builder.Entry(0x04000001, new byte[] { 9 }),
            builder.Entry(0x06000010, new byte[] { 4 }),
        })));
        var overlay = Path.Combine(directory, "overlay");
        Directory.CreateDirectory(overlay);
        using (var bytes = new MemoryStream())
        using (var writer = new BinaryWriter(bytes))
        {
            void Record(byte kind, uint id, uint iteration, bool compressed, byte[] payload)
            {
                writer.Write(kind);
                writer.Write(id);
                writer.Write(iteration);
                writer.Write((byte)(compressed ? 1 : 0));
                writer.Write((uint)payload.Length);
                writer.Write(payload);
            }
            writer.Write(0x4F444B4Du);
            writer.Write(1u);
            Record(1, 0x01000001, 5, false, new byte[] { 6 });
            Record(1, 0x01000001, 6, false, new byte[] { 7, 7 });
            Record(1, 0x06000011, 6, true, Compress(plain));
            Record(2, 0x04000001, 6, false, Array.Empty<byte>());
            Record(3, 0, 6, false, Array.Empty<byte>());
            // A record a crash cut short: its header claims more bytes than the file holds.
            writer.Write((byte)1);
            writer.Write(0x06000012u);
            writer.Write(6u);
            writer.Write((byte)0);
            writer.Write(100u);
            writer.Write(new byte[] { 1, 2, 3 });
            writer.Flush();
            File.WriteAllBytes(Path.Combine(overlay, "synthetic.ovl"), bytes.ToArray());
        }
        using (var dat = DatContainer.Open(path, overlay))
        {
            check(dat.ReadBytes(0x01000001).SequenceEqual(new byte[] { 7, 7 }) &&
                  dat.TryGetEntry(0x01000001, out var replaced) && replaced.Iteration == 6,
                "an overlay's last record for an id replaces the DAT's");
            check(dat.ReadBytes(0x06000011).SequenceEqual(plain), "an overlay adds a compressed record");
            check(!dat.Contains(0x04000001) && !dat.DirectoryOrderIds.Contains(0x04000001u), "an overlay purge removes a record");
            check(dat.Ids.SequenceEqual(new uint[] { 0x01000001, 0x06000010, 0x06000011 }) &&
                  dat.DirectoryOrderIds.SequenceEqual(new uint[] { 0x01000001, 0x06000010, 0x06000011 }),
                "an overlay's torn tail is ignored and added ids follow the walk order");
        }
        using (var dat = DatContainer.Open(path))
        {
            check(dat.ReadBytes(0x01000001).SequenceEqual(new byte[] { 1, 2, 3 }) && dat.Contains(0x04000001),
                "without an overlay the DAT reads as installed");
        }
    }

    // #10038: the rooms a block keeps when it has an info record, when a DAT never had one, and when an overlay deleted it.
    private static void RoomsOfDeletedInfo(Action<bool, string> check, string directory)
    {
        const uint Emptied = 0x1111;
        const uint NoInfo = 0x2222;
        var info = new byte[16]; // ID, room count, then no objects and no buildings.
        BinaryPrimitives.WriteUInt32LittleEndian(info, (Emptied << 16) | 0xFFFE);
        BinaryPrimitives.WriteUInt32LittleEndian(info.AsSpan(4), 2);
        var cell = new SyntheticDat();
        File.WriteAllBytes(Path.Combine(directory, "client_cell_1.dat"), cell.Build(cell.Node(entries: new[]
        {
            cell.Entry((Emptied << 16) | 0x0100, new byte[] { 1 }),
            cell.Entry((Emptied << 16) | 0xFFFE, info),
            cell.Entry((NoInfo << 16) | 0x0100, new byte[] { 1 }),
        })));
        var overlay = Path.Combine(directory, "deleted-info");
        Directory.CreateDirectory(overlay);
        using (var writer = new BinaryWriter(File.Create(Path.Combine(overlay, "client_cell_1.ovl"))))
        {
            writer.Write(0x4F444B4Du);
            writer.Write(1u);
            writer.Write((byte)2); // purged
            writer.Write((Emptied << 16) | 0xFFFE);
            writer.Write(1204u);
            writer.Write((byte)0);
            writer.Write(0u);
        }
        Dats.Open(directory, loadCell: true);
        check(EnvCells.RealCellCutoff(Emptied) == 0x0102 && EnvCells.RealCellCutoff(NoInfo) is null,
            "a block keeps the rooms its info record counts, and all of them when the DAT has no such record");
        Dats.Cell!.Dispose();
        Dats.Open(directory, loadCell: true, overlay);
        check(EnvCells.RealCellCutoff(Emptied) == 0x0100 && EnvCells.RealCellCutoff(NoInfo) is null,
            "a block whose info record an overlay deleted keeps no rooms");
        Dats.Cell!.Dispose();
    }

    private static void Geometry(Action<bool, string> check)
    {
        static uint Packed(params byte[] bytes)
        {
            var cursor = new DatCursor(bytes);
            return cursor.PackedUInt32();
        }
        check(Packed(0x7F) == 0x7F && Packed(0x80, 0x80) == 0x80 && Packed(0xC0, 0x01, 0x34, 0x12) == 0x11234,
            "packed counts: one, two and four bytes");

        // A two-sided (Double) polygon draws its negative side with the positive surface and UVs.
        using (var bytes = new MemoryStream())
        using (var writer = new BinaryWriter(bytes))
        {
            writer.Write((ushort)5);
            writer.Write((byte)3);
            writer.Write((byte)0);
            writer.Write((uint)PolygonSides.Double);
            writer.Write((short)2);
            writer.Write((short)9);
            foreach (short vertex in new short[] { 0, 1, 2 })
            {
                writer.Write(vertex);
            }
            writer.Write(new byte[] { 4, 5, 6 });
            var cursor = new DatCursor(bytes.ToArray());
            var polygon = DatPolygon.Unpack(ref cursor);
            check(polygon.Id == 5 && polygon.NegSurface == 2 && polygon.NegUVIndices.SequenceEqual(new byte[] { 4, 5, 6 }) &&
                  cursor.Remaining == 0, "a Double polygon repeats its positive side");
        }

        // A 'BpIN' node carries only a negative child; a drawing node then has a sphere and polygon ids.
        using (var bytes = new MemoryStream())
        using (var writer = new BinaryWriter(bytes))
        {
            void Tag(string tag) => writer.Write(System.Text.Encoding.ASCII.GetBytes(new string(tag.Reverse().ToArray())));
            Tag("BpIN");
            writer.Write(1f); writer.Write(0f); writer.Write(0f); writer.Write(-2f);
            Tag("LEAF");
            writer.Write(7);
            writer.Write(0f); writer.Write(0f); writer.Write(0f); writer.Write(3f);
            writer.Write(2);
            writer.Write((ushort)4);
            writer.Write((ushort)8);
            var cursor = new DatCursor(bytes.ToArray());
            var node = DatBspNode.Unpack(ref cursor, BspTreeType.Drawing);
            check(node.PosNode is null && node.NegNode is { IsLeaf: true, LeafIndex: 7 } &&
                  node.InPolys.SequenceEqual(new ushort[] { 4, 8 }) && node.Sphere?.Radius == 3f &&
                  cursor.Remaining == 0, "a BSP tag picks the children; drawing nodes list polygons");
        }
        var rejected = false;
        try
        {
            var unknown = new DatCursor(System.Text.Encoding.ASCII.GetBytes("ZZPB"));
            DatBspNode.Unpack(ref unknown, BspTreeType.Drawing);
        }
        catch (InvalidDataException)
        {
            rejected = true;
        }
        check(rejected, "an unknown BSP tag is rejected");

        // A count the record cannot hold is invalid data, rejected before anything is allocated.
        var oversized = false;
        try
        {
            var huge = new DatCursor(new byte[] { 1, 0, 0, 0, 0xFF, 0xFF, 0xFF, 0x7F });
            DatVertexArray.Unpack(ref huge);
        }
        catch (InvalidDataException)
        {
            oversized = true;
        }
        check(oversized, "a count larger than the record is rejected before allocation");

        // ReplaceObject's packed part id: a u16, or with bit 15 a u16 pair (Unpack_AsDataIDOfKnownType).
        var shortHook = new DatCursor(new byte[] { 5, 0, 0, 0, 0, 0, 0, 0, 1, 0xB4, 0x0B, 0 });
        var longHook = new DatCursor(new byte[] { 5, 0, 0, 0, 1, 0, 0, 0, 2, 0x01, 0x80, 0x34, 0x12, 0, 0, 0 });
        var shortId = (DatReplaceObjectHook)DatAnimHook.Unpack(ref shortHook);
        var longId = (DatReplaceObjectHook)DatAnimHook.Unpack(ref longHook);
        check(shortId.PartIndex == 1 && shortId.PartId == 0x01000BB4 && shortHook.Remaining == 0 &&
              longId.PartIndex == 2 && longId.PartId == 0x01000000 + (0x0001u << 16 | 0x1234) && longHook.Remaining == 0,
            "packed part ids, two- and four-byte, then hook alignment");

        // Archive strings carry a compressed length and no padding; wide strings count UTF-16 units.
        var archive = new DatCursor(new byte[] { 2, (byte)'h', (byte)'i', 2, (byte)'o', 0, (byte)'k', 0, 7 });
        check(archive.ArchiveString() == "hi" && archive.ArchiveWideString() == "ok" && archive.Byte() == 7,
            "archive strings are unpadded with compressed lengths");

        // Terrain word: road 0-1, type 2-6, scene slot 11-15.
        const ushort terrainWord = (ushort)((13 << 11) | (0x10 << 2) | 2);
        check(DatLandblock.Road(terrainWord) == 2 && DatLandblock.TerrainType(terrainWord) == 0x10 &&
              DatLandblock.Scenery(terrainWord) == 13, "terrain word bit fields");

        // A cell portal with flag 0x2 is on side 0; one without it is on side 1.
        var sides = new DatCursor(new byte[] { 2, 0, 5, 0, 0x34, 0x01, 1, 0, 0, 0, 5, 0, 0x34, 0x01, 1, 0 });
        var side0 = DatCellPortal.Unpack(ref sides);
        var side1 = DatCellPortal.Unpack(ref sides);
        check(!side0.PortalSide && side1.PortalSide && side0.PolygonId == 5 && side0.OtherCellId == 0x134,
            "cell portal side flag and fields");

        // PString: u16 length, Windows-1252 bytes, then alignment from the record start.
        var text = new DatCursor(new byte[] { 3, 0, (byte)'a', (byte)'b', (byte)'c', 0, 0, 0, 0xEF, 0xBE, 0xAD, 0xDE });
        check(text.PString() == "abc" && text.UInt32() == 0xDEADBEEF, "PString pads to four bytes");
    }

    private static void Images(Action<bool, string> check)
    {
        // DXT1, four-colour mode: white and black endpoints, selectors 0,1,2,3 along the first row,
        // the second row black and the rest white.
        var dxt1 = Image(PixelFormatId.PFID_DXT1, 4, 4, new byte[] { 0xFF, 0xFF, 0x00, 0x00, 0xE4, 0x55, 0, 0 });
        var colors = ImageDecode.ToArgb(dxt1);
        check(colors[0] == 0xFFFFFFFF && colors[1] == 0xFF000000 && colors[2] == 0xFFAAAAAA && colors[3] == 0xFF555555,
            "DXT1 four-colour block interpolates at thirds");
        // Three-colour mode (c0 <= c1): selector 3 is transparent black.
        var punch = Image(PixelFormatId.PFID_DXT1, 4, 4, new byte[] { 0x00, 0x00, 0xFF, 0xFF, 0xE4, 0, 0, 0 });
        var punched = ImageDecode.ToArgb(punch);
        check(punched[2] == 0xFF7F7F7F && punched[3] == 0, "DXT1 three-colour block halves and punches through");
        // A mid 5-bit channel (20 of 31) widens to 164, as the exported textures always have.
        var mid = Image(PixelFormatId.PFID_DXT1, 4, 4, new byte[] { 0x00, 0xA0, 0x00, 0x00, 0, 0, 0, 0 });
        check((ImageDecode.ToArgb(mid)[0] >> 16 & 0xFF) == 164, "5-bit channel expansion");
        using (var bitmap = ImageDecode.ToBitmap(dxt1))
        {
            check(bitmap.PixelFormat == System.Drawing.Imaging.PixelFormat.Format32bppArgb &&
                  (uint)bitmap.GetPixel(0, 0).ToArgb() == 0xFFFFFFFF &&
                  (uint)bitmap.GetPixel(2, 0).ToArgb() == 0xFFAAAAAA &&
                  (uint)bitmap.GetPixel(1, 1).ToArgb() == 0xFF000000 &&
                  (uint)bitmap.GetPixel(3, 3).ToArgb() == 0xFFFFFFFF,
                "a decoded image becomes a 32-bit ARGB bitmap, row by row");
        }
        var landscape = Image(PixelFormatId.PFID_CUSTOM_LSCAPE_R8G8B8, 1, 1, new byte[] { 0x11, 0x22, 0x33 });
        check(ImageDecode.ToArgb(landscape)[0] == 0xFF112233, "landscape RGB stores red first");
        var rgb = Image(PixelFormatId.PFID_R8G8B8, 1, 1, new byte[] { 0x11, 0x22, 0x33 });
        check(ImageDecode.ToArgb(rgb)[0] == 0xFF332211, "R8G8B8 stores blue first");

        var set = PalSetOf(0x04000001, 0x04000002, 0x04000003);
        check(set.GetPaletteId(0) == 0x04000001 && set.GetPaletteId(0.5) == 0x04000002 &&
              set.GetPaletteId(1) == 0x04000003 && set.GetPaletteId(1.5) == 0,
            "PalSet shade bands, 1.0 picks the last");
    }

    private static RenderSurface Image(PixelFormatId format, int width, int height, byte[] pixels)
    {
        var bytes = new byte[24 + pixels.Length];
        BinaryPrimitives.WriteUInt32LittleEndian(bytes, 0x06000001);
        BinaryPrimitives.WriteInt32LittleEndian(bytes.AsSpan(8), width);
        BinaryPrimitives.WriteInt32LittleEndian(bytes.AsSpan(12), height);
        BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(16), (uint)format);
        BinaryPrimitives.WriteInt32LittleEndian(bytes.AsSpan(20), pixels.Length);
        pixels.CopyTo(bytes, 24);
        var cursor = new DatCursor(bytes);
        return RenderSurface.Unpack(0x06000001, ref cursor);
    }

    private static PalSet PalSetOf(params uint[] ids)
    {
        var bytes = new byte[8 + ids.Length * 4];
        BinaryPrimitives.WriteUInt32LittleEndian(bytes, 0x0F000001);
        BinaryPrimitives.WriteInt32LittleEndian(bytes.AsSpan(4), ids.Length);
        for (var index = 0; index < ids.Length; ++index)
        {
            BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(8 + index * 4), ids[index]);
        }
        var cursor = new DatCursor(bytes);
        return PalSet.Unpack(0x0F000001, ref cursor);
    }

    private static byte[] Compress(byte[] data)
    {
        using var output = new MemoryStream();
        output.Write(BitConverter.GetBytes((uint)data.Length));
        using (var zlib = new ZLibStream(output, CompressionLevel.SmallestSize, leaveOpen: true))
        {
            zlib.Write(data);
        }
        return output.ToArray();
    }

    private static bool Throws(Action action)
    {
        try
        {
            action();
            return false;
        }
        catch (InvalidDataException)
        {
            return true;
        }
    }

    private readonly record struct SyntheticEntry(uint Id, uint Offset, uint Size, bool Compressed);

    /// <summary>Lays objects out as block chains after a 0x400-byte header area.</summary>
    private sealed class SyntheticDat
    {
        private readonly MemoryStream Body = new();

        public int RootOffset { get; private set; }

        public SyntheticEntry Entry(uint id, byte[] data, bool compressed = false) =>
            new(id, Store(data), (uint)data.Length, compressed);

        public uint Node(uint[]? children = null, SyntheticEntry[]? entries = null)
        {
            entries ??= Array.Empty<SyntheticEntry>();
            var node = new byte[NodeBytes];
            for (var index = 0; index < (children?.Length ?? 0); ++index)
            {
                BinaryPrimitives.WriteUInt32LittleEndian(node.AsSpan(index * 4), children![index]);
            }
            BinaryPrimitives.WriteInt32LittleEndian(node.AsSpan(62 * 4), entries.Length);
            for (var index = 0; index < entries.Length; ++index)
            {
                var at = node.AsSpan(62 * 4 + 4 + index * 24);
                BinaryPrimitives.WriteUInt32LittleEndian(at, entries[index].Compressed ? 1u : 0u);
                BinaryPrimitives.WriteUInt32LittleEndian(at[4..], entries[index].Id);
                BinaryPrimitives.WriteUInt32LittleEndian(at[8..], entries[index].Offset);
                BinaryPrimitives.WriteUInt32LittleEndian(at[12..], entries[index].Size);
            }
            var offset = Store(node);
            RootOffset = (int)offset;
            return offset;
        }

        public byte[] Build(uint root)
        {
            var bytes = new byte[0x400 + Body.Length];
            BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(0x140), 0x5442);
            BinaryPrimitives.WriteInt32LittleEndian(bytes.AsSpan(0x144), BlockSize);
            BinaryPrimitives.WriteInt32LittleEndian(bytes.AsSpan(0x148), bytes.Length);
            BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(0x160), root);
            Body.ToArray().CopyTo(bytes, 0x400);
            return bytes;
        }

        private uint Store(byte[] data)
        {
            var payload = BlockSize - 4;
            var blocks = Math.Max(1, (data.Length + payload - 1) / payload);
            var first = (uint)(0x400 + Body.Length);
            for (var block = 0; block < blocks; ++block)
            {
                var next = block + 1 < blocks ? (uint)(0x400 + Body.Length + BlockSize) : 0u;
                var buffer = new byte[BlockSize];
                BinaryPrimitives.WriteUInt32LittleEndian(buffer, next);
                var start = block * payload;
                data.AsSpan(start, Math.Min(payload, data.Length - start)).CopyTo(buffer.AsSpan(4));
                Body.Write(buffer);
            }
            return first;
        }
    }
}
