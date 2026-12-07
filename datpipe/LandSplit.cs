namespace DatPipe;

/// <summary>
/// Which diagonal a land cell's two terrain triangles share. The client decides it per cell in
/// CLandBlockStruct::ConstructPolygons (0x532A50) from a 32-bit wrapping hash of the cell's global
/// coordinates (landblock x/y * 8 + cell x/y): a hash whose top bit is set (a draw of at least 0.5) sets
/// the cell's SWtoNEcut flag, so its triangles are (SW, SE, NE) and (SW, NE, NW); otherwise the cut runs
/// from NW to SE and the triangles are (SW, SE, NW) and (NE, NW, SE).
/// </summary>
internal static class LandSplit
{
    /// <summary>True when the cell's diagonal runs from its south-west corner (x, y) to its north-east
    /// corner (x+1, y+1); false when it runs from north-west (x, y+1) to south-east (x+1, y).</summary>
    internal static bool CutsSouthWestToNorthEast(int lbX, int lbY, int cellX, int cellY)
    {
        // Global cell (x, y): hash = (x * 0x0CCAC033 + 0x6C1AC587) * y - x * 0x421BE3BD - 0x519B8F25, all
        // wrapping. Retail scales it by the exact 2^-32 and compares with 0.5, which is its top bit.
        uint x = unchecked((uint)(lbX * 8 + cellX));
        uint y = unchecked((uint)(lbY * 8 + cellY));
        uint hash = unchecked((x * 0x0CCAC033u + 0x6C1AC587u) * y - x * 0x421BE3BDu - 0x519B8F25u);
        return hash >= 0x80000000u;
    }

    internal static int SelfTest()
    {
        int failures = 0;
        void Expect(int lbX, int lbY, int cellX, int cellY, bool expected)
        {
            if (CutsSouthWestToNorthEast(lbX, lbY, cellX, cellY) != expected)
            {
                Console.Error.WriteLine($"land split ({lbX},{lbY}) cell ({cellX},{cellY}): expected {expected}");
                failures++;
            }
        }
        // Hand-evaluated hashes: global (0,0) is -0x519B8F25 = 0xAE6470DB (top bit set); (1,0) is
        // 0x6C488D1E (clear); (0,1) is 0x1A7F3662 (clear); (1,1) is 0xE52E12D8 (set).
        Expect(0, 0, 0, 0, true);
        Expect(0, 0, 1, 0, false);
        Expect(0, 0, 0, 1, false);
        Expect(0, 0, 1, 1, true);
        // The cell coordinate is global: landblock (1, 0) cell (0, 0) is global (8, 0).
        if (CutsSouthWestToNorthEast(1, 0, 0, 0) != CutsSouthWestToNorthEast(0, 0, 8, 0))
        {
            Console.Error.WriteLine("land split: landblock and cell offsets do not combine globally");
            failures++;
        }
        return failures == 0 ? 0 : 1;
    }
}
