using System.Buffers.Binary;
using System.Text;

namespace DatPipe.Dat;

internal static partial class DatReaderSelfTest
{
    private static void OriginalViewSceneryMissingDegradeTable(Action<bool, string> check, string directory)
    {
        const uint RegionId = 0x13000000;
        const uint Missing = 0x000000FA;
        const uint MissingTableOwner = 0x01000001;
        const uint DegradeOwner = 0x01000002;
        const uint SurvivingMesh = 0x01000003;
        const uint DegradeTable = 0x11000001;
        const uint Landblock = 0x1234;
        const uint InfoId = (Landblock << 16) | 0xFFFE;

        static byte[] Pack(Action<BinaryWriter> write)
        {
            using var bytes = new MemoryStream();
            using var writer = new BinaryWriter(bytes, Encoding.ASCII, leaveOpen: true);
            write(writer);
            return bytes.ToArray();
        }

        static byte[] Mesh(uint id, uint table) => Pack(writer =>
        {
            writer.Write(id);
            writer.Write(table == 0 ? 0u : 8u); // HasDegrade.
            writer.Write((byte)0); // No surfaces.
            writer.Write(1u); // Software vertices.
            writer.Write(0u); // No vertices.
            writer.Write(new byte[12]); // Sort center.
            if (table != 0)
                writer.Write(table);
        });

        var portal = new SyntheticDat();
        var table = Pack(writer =>
        {
            writer.Write(DegradeTable);
            writer.Write(2);
            foreach (uint mesh in new[] { SurvivingMesh, 0u })
            {
                writer.Write(mesh);
                writer.Write(0u); // Degrade mode.
                writer.Write(0f); // Minimum distance.
                writer.Write(1f); // Ideal distance.
                writer.Write(2f); // Maximum distance.
            }
        });
        File.WriteAllBytes(Path.Combine(directory, "client_portal.dat"), portal.Build(portal.Node(entries:
        [
            portal.Entry(MissingTableOwner, Mesh(MissingTableOwner, Missing)),
            portal.Entry(DegradeOwner, Mesh(DegradeOwner, DegradeTable)),
            portal.Entry(SurvivingMesh, Mesh(SurvivingMesh, 0)),
            portal.Entry(DegradeTable, table),
            portal.Entry(RegionId, EmptyRegion(RegionId)),
        ])));

        var cell = new SyntheticDat();
        var info = Pack(writer =>
        {
            writer.Write(InfoId);
            writer.Write(0u); // No EnvCells.
            writer.Write(1u); // One placed object whose GfxObj names the missing table.
            writer.Write(MissingTableOwner);
            writer.Write(new byte[28]); // Object frame.
            writer.Write(1u); // One building with a valid degrade table.
            writer.Write(DegradeOwner);
            writer.Write(new byte[28]); // Building frame.
            writer.Write(0u); // Number of leaves.
            writer.Write(0u); // Number of portals.
        });
        File.WriteAllBytes(Path.Combine(directory, "client_cell_1.dat"),
            cell.Build(cell.Node(entries: [cell.Entry(InfoId, info)])));

        Dats.Open(directory, loadCell: true);
        TextWriter originalError = Console.Error;
        using var warnings = new StringWriter();
        var records = new List<RuntimeContentRecord>();
        try
        {
            Console.SetError(warnings);
            int result = RuntimeContentArchive.ExportOriginalViewScenery(
                Path.Combine(directory, "scenery"), [Landblock], legacyBc1: null,
                keep: record => { records.Add(record); return true; });
            check(result == 0, "Original View scenery exports with a missing degrade table");
        }
        finally
        {
            Console.SetError(originalError);
            Dats.Cell?.Dispose();
            Dats.Portal.Dispose();
        }

        var degrade = records.SingleOrDefault(record => record.Kind == RuntimeContentKind.OriginalViewDegrade &&
                                                        record.SourceId == DegradeOwner);
        var payload = degrade is null ? ReadOnlySpan<byte>.Empty : degrade.Payload.Span;
        check(payload.Length == 56 && BinaryPrimitives.ReadUInt32LittleEndian(payload[12..]) == 2 &&
              BinaryPrimitives.ReadUInt32LittleEndian(payload[16..]) == SurvivingMesh &&
              BinaryPrimitives.ReadUInt32LittleEndian(payload[36..]) == 0,
              "Original View scenery keeps the valid degrade row and the no-draw row in order");
        string[] lines = warnings.ToString().Split('\n', StringSplitOptions.RemoveEmptyEntries);
        check(lines.Length == 1 && lines[0].Contains($"0x{Missing:X8}") &&
              lines[0].Contains($"0x{MissingTableOwner:X8}"),
              "Original View scenery warns once and names the GfxObj with the missing table");
    }
}
