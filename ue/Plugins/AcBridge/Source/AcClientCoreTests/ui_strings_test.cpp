#include "AcCore/AcDatContainer.h"
#include "AcCore/AcUiStrings.h"

#include <cassert>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

using AcCore::FUiEnumIdMap;
using AcCore::FUiStringRow;
using AcCore::FUiStringTable;
using AcCore::HashUiStringToken;
using AcCore::RenderUiString;

class FRecord final
{
public:
	void Byte(uint8_t Value) { Bytes.push_back(Value); }
	void Word(uint32_t Value)
	{
		for (unsigned Shift = 0; Shift < 32; Shift += 8)
		{
			Byte(static_cast<uint8_t>(Value >> Shift));
		}
	}
	void Wide(const std::u16string& Text)
	{
		Byte(static_cast<uint8_t>(Text.size()));
		for (char16_t Unit : Text)
		{
			Byte(static_cast<uint8_t>(Unit));
			Byte(static_cast<uint8_t>(Unit >> 8));
		}
	}
	void Narrow(const std::string& Text)
	{
		Byte(static_cast<uint8_t>(Text.size()));
		for (char Character : Text)
		{
			Byte(static_cast<uint8_t>(Character));
		}
	}

	std::vector<uint8_t> Bytes;
};

static void HashesTokensLikeRetail()
{
	assert(HashUiStringToken("CUR") == 0x48A2u);
	assert(HashUiStringToken("MAX") == 0x5168u);
	assert(HashUiStringToken("ID_Vitals_VitalBarLabel") == 0x059385ACu);
	assert(HashUiStringToken("") == 0);
}

static FRecord MakeTable(bool bNames)
{
	FRecord Record;
	Record.Word(0x23000001u);
	Record.Word(3); // Version.
	Record.Byte(0); // Bucket index.
	Record.Byte(2); // Rows.
	// "<cur>/<max>" with stored variable names when asked.
	Record.Word(0x059385ACu);
	Record.Word(0);
	Record.Word(3);
	Record.Wide(u"");
	Record.Wide(u"/");
	Record.Wide(u"");
	Record.Word(2);
	Record.Word(0x48A2u);
	Record.Word(0x5168u);
	Record.Byte(bNames ? 1 : 0);
	if (bNames)
	{
		Record.Word(2);
		Record.Wide(u"CUR");
		Record.Wide(u"MAX");
	}
	// A literal with an escaped bracket, then a meta-language tail that is cut.
	Record.Word(7);
	Record.Word(0);
	Record.Word(1);
	Record.Wide(u"Slots \\[x\\] [tail]");
	Record.Word(0);
	Record.Byte(0);
	return Record;
}

static void DecodesAndRendersStringTables()
{
	for (bool bNames : {false, true})
	{
		const FRecord Record = MakeTable(bNames);
		FUiStringTable Table;
		assert(FUiStringTable::Decode(Record.Bytes.data(), Record.Bytes.size(), Table));
		assert(Table.GetId() == 0x23000001u);
		const FUiStringRow* Vitals = Table.FindRow(0x059385ACu);
		assert(Vitals && Vitals->Pieces.size() == 3 && Vitals->Variables.size() == 2);
		assert(RenderUiString(*Vitals, {{0x48A2u, u"120"}, {0x5168u, u"150"}}) == u"120/150");
		// A missing value contributes nothing.
		assert(RenderUiString(*Vitals, {{0x48A2u, u"7"}}) == u"7/");
		const FUiStringRow* Slots = Table.FindRow(7);
		assert(Slots && RenderUiString(*Slots) == u"Slots [x] ");
		assert(!Table.FindRow(8));
	}
	FUiStringRow MultiLine;
	MultiLine.Pieces = {u"First\\nSecond\\\\n"};
	assert(RenderUiString(MultiLine) == u"First\nSecond\\n");
	FUiStringRow CountChoices;
	CountChoices.Pieces = {u"Found ", u" {gem[1]|gems} in ", u" {bag[1]|bags}.\\n"};
	CountChoices.Variables = {1, 2};
	assert(RenderUiString(CountChoices, {{1, u"1"}, {2, u"2"}}) == u"Found 1 gem in 2 bags.\n");
	assert(RenderUiString(CountChoices, {{1, u"3"}, {2, u"1"}}) == u"Found 3 gems in 1 bag.\n");
	FUiStringRow LiteralChoice;
	LiteralChoice.Pieces = {u"{gem\\[1]|gems} [tail]"};
	assert(RenderUiString(LiteralChoice) == u"{gem[1]|gems} ");
	// #7400: an empty value between two spaces leaves one, leading spaces go, and a run keeps its first character.
	FUiStringRow Rank;
	Rank.Pieces = {u"  Rank: ", u" \\[", u"\\]\t \t"};
	Rank.Variables = {1, 2};
	assert(RenderUiString(Rank, {{1, u""}, {2, u"0"}}) == u"Rank: [0]\t");
	assert(RenderUiString(Rank, {{1, u"Knight"}, {2, u"3"}}) == u"Rank: Knight [3]\t");
	FUiStringRow Kept;
	Kept.Pieces = {u"A  B{{keepspaces}}"};
	assert(RenderUiString(Kept) == u"A  B");
	const FRecord Record = MakeTable(false);
	FUiStringTable Table;
	for (size_t Size = 0; Size < Record.Bytes.size(); ++Size)
	{
		assert(!FUiStringTable::Decode(Record.Bytes.data(), Size, Table) && !Table.GetId());
	}
	FRecord Trailing = MakeTable(false);
	Trailing.Byte(0);
	assert(!FUiStringTable::Decode(Trailing.Bytes.data(), Trailing.Bytes.size(), Table));
	FRecord BadBucket = MakeTable(false);
	BadBucket.Bytes[8] = 23;
	assert(!FUiStringTable::Decode(BadBucket.Bytes.data(), BadBucket.Bytes.size(), Table));
}

static void DecodesEnumIdMaps()
{
	FRecord Record;
	Record.Word(0x25000004u);
	Record.Byte(0);
	Record.Byte(1);
	Record.Word(0x10000001u);
	Record.Word(0x23000001u);
	Record.Byte(0);
	Record.Byte(1);
	Record.Word(0x10000001u);
	Record.Narrow("UI");
	// The internal half: an id the client map must not answer with.
	Record.Byte(0);
	Record.Byte(1);
	Record.Word(0x10000002u);
	Record.Word(0x23000002u);
	Record.Byte(0);
	Record.Byte(0);
	FUiEnumIdMap Map;
	assert(FUiEnumIdMap::Decode(Record.Bytes.data(), Record.Bytes.size(), Map));
	assert(Map.FindId(0x10000001u) == 0x23000001u && Map.FindId(0x10000002u) == 0);
	assert(!FUiEnumIdMap::Decode(Record.Bytes.data(), Record.Bytes.size() - 1, Map) && !Map.FindId(0x10000001u));
}

int main(int ArgumentCount, char* Arguments[])
{
	HashesTokensLikeRetail();
	DecodesAndRendersStringTables();
	DecodesEnumIdMaps();
	if (ArgumentCount == 2)
	{
		// Optional local smoke check on the installed DATs. CI uses the fixtures above.
		const std::filesystem::path Directory(Arguments[1]);
		AcCore::FDatContainer Portal;
		AcCore::FDatContainer Language;
		assert(Portal.Open(Directory / "client_portal.dat") && Language.Open(Directory / "client_local_English.dat"));
		std::vector<uint8_t> Bytes;
		FUiEnumIdMap Master;
		FUiEnumIdMap Tables;
		assert(Portal.ReadBytes(0x25000000u, Bytes) && FUiEnumIdMap::Decode(Bytes.data(), Bytes.size(), Master));
		const uint32_t TableMap = Master.FindId(4);
		assert(TableMap && Portal.ReadBytes(TableMap, Bytes) && FUiEnumIdMap::Decode(Bytes.data(), Bytes.size(), Tables));
		const uint32_t UiTable = Tables.FindId(0x10000001u);
		FUiStringTable Table;
		assert(UiTable == 0x23000001u && Language.ReadBytes(UiTable, Bytes));
		assert(FUiStringTable::Decode(Bytes.data(), Bytes.size(), Table));
		const FUiStringRow* Vitals = Table.FindRow(HashUiStringToken("ID_Vitals_VitalBarLabel"));
		assert(Vitals && RenderUiString(*Vitals, {{0x48A2u, u"120"}, {0x5168u, u"150"}}) == u"120/150");
	}
	return 0;
}
