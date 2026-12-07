namespace DatPipe.Dat;

internal static partial class DatReaderSelfTest
{
    /// <summary>The table family's fitted rules on synthetic records: spell text and components, a
    /// CharGen ObjDesc inside the archive, and a layout element whose placement follows its flags.</summary>
    private static void Tables(Action<bool, string> check)
    {
        // The retail string hash adds bytes as signed chars; Windows-1252 0xE9 is -23.
        var highByte = ((char)0xE9).ToString();
        check(DatSpellTable.Hash("Strength Other I") == 0x0AE5C599 && DatSpellTable.Hash(highByte) == 0x0FFFFF19 &&
              DatSpellTable.Hash("") == 0, "spell string hash, signed bytes included");

        using (var bytes = new MemoryStream())
        using (var writer = new BinaryWriter(bytes))
        {
            void SwappedPString(string text)
            {
                writer.Write((ushort)text.Length);
                foreach (var value in System.Text.Encoding.ASCII.GetBytes(text))
                {
                    writer.Write((byte)((value >> 4) | (value << 4)));
                }
                while (bytes.Position % 4 != 0)
                {
                    writer.Write((byte)0);
                }
            }
            writer.Write(DatSpellTable.FileId);
            writer.Write(1u | (1u << 16)); // one spell, a one-slot table
            writer.Write(7u);
            SwappedPString("Ab");
            SwappedPString("");
            foreach (var word in new uint[] { 4, 0x06001234, 1, 6, 10 })
            {
                writer.Write(word); // school, icon, category, bitfield, base mana
            }
            writer.Write(5f); writer.Write(1f); writer.Write(1u); writer.Write(1f); writer.Write(1u); writer.Write(0f);
            writer.Write(1u); // an enchantment
            writer.Write(7u);
            writer.Write(30.0);
            writer.Write(0.5f);
            writer.Write(-666f);
            var key = DatSpellTable.FormulaKey("Ab", "");
            foreach (var component in new uint[] { key + 5, 0, key + 9, 0, 0, 0, 0, 0 })
            {
                writer.Write(component);
            }
            writer.Write(0u); writer.Write(6u); writer.Write(0u); writer.Write(0.0); writer.Write(0f);
            writer.Write(100u); writer.Write(16u); writer.Write(0u);
            writer.Write((1u << 24) | 1u); // spell sets: bucket-prime index 1, one entry
            writer.Write(3u);
            writer.Write(1u);
            writer.Write(2u);
            writer.Write(1u);
            writer.Write(7u);
            var cursor = new DatCursor(bytes.ToArray());
            var table = DatSpellTable.Unpack(DatSpellTable.FileId, ref cursor);
            var spell = table.Spells[7];
            check(spell.Name == "Ab" && spell.Desc == "" && spell.Formula.SequenceEqual(new uint[] { 5, 9 }) &&
                  spell.Duration == 30.0 && spell.DegradeLimit == -666f && spell.TargetEffect == 6 &&
                  spell.DisplayOrder == 100 && table.SpellSets[3].Single() is { PieceCount: 2, Spells: [7] } &&
                  cursor.Remaining == 0, "a spell's swapped text, offset components and set tiers decode");
        }

        // An ObjDesc starts at the next four-byte boundary, uses two- and four-byte known-type ids, widens
        // a zero palette count to 256 and pads its end.
        var objDesc = new DatCursor(new byte[]
        {
            0xAA, 0, 0, 0, 0x11, 1, 1, 1, 0x10, 0x00, 0x01, 0x80, 0x02, 0x00, 2, 0,
            3, 5, 0, 6, 0, 4, 7, 0,
        });
        objDesc.Byte();
        var desc = DatObjDesc.Unpack(ref objDesc);
        check(desc.PaletteId == 0x04000010 && desc.SubPalettes.Single() == new DatSubPalette(0x04010002, 16, 2048) &&
              desc.TextureChanges.Single() == new DatTextureMapChange(3, 0x05000005, 0x05000006) &&
              desc.AnimPartChanges.Single() == new DatAnimPartChange(4, 0x01000007) && objDesc.Remaining == 0,
            "an archived ObjDesc aligns, decodes known-type ids and pads");

        var master = MasterProperty();
        using (var bytes = new MemoryStream())
        using (var writer = new BinaryWriter(bytes))
        {
            writer.Write(0x21000001u);
            writer.Write(800);
            writer.Write(600);
            writer.Write((byte)0); // elements: bucket-prime index, one entry
            writer.Write((byte)1);
            writer.Write(0x10000001u);
            writer.Write(0u); // state id
            writer.Write((byte)0); // pass to children
            writer.Write(0x0Au); // x and width only
            writer.Write((byte)0);
            writer.Write((byte)1);
            writer.Write(5u); // key, property name, enum value
            writer.Write(5u);
            writer.Write(3u);
            writer.Write((byte)1); // one image
            writer.Write(5u);
            writer.Write(5u);
            writer.Write(0x06000001u);
            writer.Write(1u);
            foreach (var word in new uint[] { 2, 0x10000001, 3, 0, 0, 0, 10, 20, 1, 2, 3, 4 })
            {
                writer.Write(word); // read order, id, type, base element/layout, default state, x, width, edges
            }
            writer.Write((byte)0); writer.Write((byte)0); // no states
            writer.Write((byte)0); writer.Write((byte)0); // no children
            var cursor = new DatCursor(bytes.ToArray());
            var layout = DatLayout.Unpack(0x21000001, ref cursor, master);
            var element = layout.Elements[0x10000001];
            check(element is { X: 10, Y: 0, Width: 20, Height: 0, LeftEdge: 1, BottomEdge: 4, ReadOrder: 2 } &&
                  element.Properties[5] is { Type: DatPropertyType.Enum, Value: 3 } &&
                  element.Media.Single() is { Type: DatMediaType.Image, File: 0x06000001, DrawMode: 1 } &&
                  master.Properties[5].DefaultValue?.Value == 2 && cursor.Remaining == 0,
                "a layout element reads only the placement its flags set; properties take the master type");
        }
    }

    /// <summary>A master property table naming one enum property (5, "Kind", default 2).</summary>
    private static DatMasterProperty MasterProperty()
    {
        using var bytes = new MemoryStream();
        using var writer = new BinaryWriter(bytes);
        writer.Write(DatMasterProperty.FileId);
        writer.Write(0u); // the embedded enum mapper's id and base
        writer.Write(0u);
        writer.Write((byte)0);
        writer.Write((byte)1);
        writer.Write(5u);
        writer.Write((byte)4);
        writer.Write(System.Text.Encoding.ASCII.GetBytes("Kind"));
        writer.Write((byte)0);
        writer.Write((byte)1);
        writer.Write(5u);
        foreach (var word in new uint[] { 5, (uint)DatPropertyType.Enum, 0, 0, 0, 0 })
        {
            writer.Write(word); // name, type, group, provider, data, patch flags
        }
        writer.Write((byte)1); // a default value
        writer.Write(2u);
        writer.Write((byte)0); // no minimum
        writer.Write((byte)0); // no maximum
        writer.Write(1.5f);
        writer.Write(new byte[4 + 8]); // inheritance, file type, propagation, caching; eight flags
        writer.Write((byte)0); // no available properties
        writer.Write((byte)0);
        var cursor = new DatCursor(bytes.ToArray());
        return DatMasterProperty.Unpack(DatMasterProperty.FileId, ref cursor);
    }
}
