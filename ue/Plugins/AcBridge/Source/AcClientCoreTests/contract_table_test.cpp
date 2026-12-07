// The portal's contract table as retail's Contracts tab reads it (re/wire/ui-journal.md, "The Contracts tab"): a
// synthetic record decodes, a short one does not, the progress text never reaches a printf, and Abandon's game action.
#include "DatTestFile.h"

#include "AcCore/AcContractTable.h"
#include "AcCore/AcDatContainer.h"
#include "AcCore/AcGameEnvelopes.h"

#include <cassert>
#include <cstring>
#include <filesystem>
#include <map>
#include <random>
#include <string>
#include <vector>

using AcCore::DecodeContractTable;
using AcCore::FContract;
using AcCore::FormatContractProgress;

template <typename ValueType>
static void Append(std::vector<uint8_t>& Bytes, ValueType Value)
{
	const size_t Offset = Bytes.size();
	Bytes.resize(Offset + sizeof(Value));
	std::memcpy(Bytes.data() + Offset, &Value, sizeof(Value));
}

// An AC1Legacy string: a 16-bit length, the bytes, then padding to four.
static void AppendText(std::vector<uint8_t>& Bytes, const std::string& Text)
{
	Append(Bytes, static_cast<uint16_t>(Text.size()));
	Bytes.insert(Bytes.end(), Text.begin(), Text.end());
	Bytes.resize(Bytes.size() + (4u - Bytes.size() % 4u) % 4u, 0u);
}

static void AppendPosition(std::vector<uint8_t>& Bytes, uint32_t Cell)
{
	Append(Bytes, Cell);
	for (const float Value : {10.0f, 20.0f, 30.0f, 1.0f, 0.0f, 0.0f, 0.0f})
	{
		Append(Bytes, Value);
	}
}

struct FFixtureContract
{
	uint32_t Id = 0;
	std::string Name;
	std::string Progress;
	std::string Timer;
	std::string RepeatTime;
	uint32_t QuestCell = 0;
};

static void AppendContract(std::vector<uint8_t>& Bytes, const FFixtureContract& Contract)
{
	Append(Bytes, Contract.Id);
	Append(Bytes, uint32_t{0});
	Append(Bytes, Contract.Id);
	for (const std::string& Text : {Contract.Name, std::string("Go and see."), Contract.Progress, std::string("Worcer"),
		std::string(), std::string("Stamp"), std::string("Started"), std::string(), std::string(), Contract.Timer,
		Contract.RepeatTime})
	{
		AppendText(Bytes, Text);
	}
	AppendPosition(Bytes, 0xA9B40019u);
	AppendPosition(Bytes, 0u);
	AppendPosition(Bytes, Contract.QuestCell);
}

static std::vector<uint8_t> Table(const std::vector<FFixtureContract>& Contracts)
{
	std::vector<uint8_t> Bytes;
	Append(Bytes, AcCore::ContractTableDatId);
	Append(Bytes, static_cast<uint16_t>(Contracts.size()));
	Append(Bytes, uint16_t{4096});
	for (const FFixtureContract& Contract : Contracts)
	{
		AppendContract(Bytes, Contract);
	}
	return Bytes;
}

static void TestDecode()
{
	const std::vector<uint8_t> Bytes = Table({{192, "Holtburg Redoubt", "", "Timer", "RepeatFlag", 0x01250109u},
		{9, "Frozen Fury", "%d/20 Tuskers", "", "", 0u}});
	std::map<uint32_t, FContract> Contracts;
	assert(DecodeContractTable(Bytes.data(), Bytes.size(), Contracts));
	assert(Contracts.size() == 2);
	const FContract& Redoubt = Contracts.at(192);
	assert(Redoubt.ContractId == 192 && Redoubt.Name == "Holtburg Redoubt");
	assert(Redoubt.Description == "Go and see." && Redoubt.NpcStartName == "Worcer" && Redoubt.NpcEndName.empty());
	assert(Redoubt.bTimed && Redoubt.bRepeatable);
	assert(Redoubt.NpcStartCell == 0xA9B40019u && Redoubt.NpcEndCell == 0u && Redoubt.QuestAreaCell == 0x01250109u);
	const FContract& Fury = Contracts.at(9);
	assert(Fury.DescriptionProgress == "%d/20 Tuskers" && !Fury.bTimed && !Fury.bRepeatable);

	// A record cut short, another record's id, or a repeated key decodes nothing.
	std::vector<uint8_t> Short = Bytes;
	Short.resize(Short.size() - 4);
	assert(!DecodeContractTable(Short.data(), Short.size(), Contracts) && Contracts.empty());
	std::vector<uint8_t> Other = Bytes;
	Other[0] = 0x1E;
	assert(!DecodeContractTable(Other.data(), Other.size(), Contracts));
	const std::vector<uint8_t> Repeated = Table({{5, "One"}, {5, "Two"}});
	assert(!DecodeContractTable(Repeated.data(), Repeated.size(), Contracts));
	const std::vector<uint8_t> Empty = Table({});
	assert(DecodeContractTable(Empty.data(), Empty.size(), Contracts) && Contracts.empty());
}

// A record whose one contract's name declares Length bytes (the long form) and carries them.
static std::vector<uint8_t> LongNameTable(uint32_t Length)
{
	std::vector<uint8_t> Bytes;
	Append(Bytes, AcCore::ContractTableDatId);
	Append(Bytes, uint16_t{1});
	Append(Bytes, uint16_t{4096});
	Append(Bytes, uint32_t{5});
	Append(Bytes, uint32_t{0});
	Append(Bytes, uint32_t{5});
	Append(Bytes, uint16_t{0xFFFF});
	Append(Bytes, Length);
	Bytes.resize(Bytes.size() + Length, 'x');
	Bytes.resize(Bytes.size() + (4u - Bytes.size() % 4u) % 4u, 0u);
	for (int Index = 0; Index < 10; ++Index)
	{
		AppendText(Bytes, std::string());
	}
	for (int Index = 0; Index < 3; ++Index)
	{
		AppendPosition(Bytes, 0u);
	}
	return Bytes;
}

static void TestLimits()
{
	// A string up to the cap reads; one past it is refused before it is copied.
	std::map<uint32_t, FContract> Contracts;
	const std::vector<uint8_t> AtCap = LongNameTable(static_cast<uint32_t>(AcCore::MaxContractTextBytes));
	assert(DecodeContractTable(AtCap.data(), AtCap.size(), Contracts) &&
		Contracts.at(5).Name.size() == AcCore::MaxContractTextBytes);
	const std::vector<uint8_t> Long = LongNameTable(static_cast<uint32_t>(AcCore::MaxContractTextBytes + 1));
	assert(!DecodeContractTable(Long.data(), Long.size(), Contracts) && Contracts.empty());

	// In a DAT: the table reads; a compressed record declaring more than the cap is refused before it is inflated, and
	// ReadBytes' limit refuses a record larger than it asks for.
	using namespace AcCoreTest;
	const std::filesystem::path Folder = std::filesystem::temp_directory_path() /
		("mattekar-contract-test-" + std::to_string(std::random_device{}()));
	assert(std::filesystem::create_directory(Folder));
	const std::filesystem::path Path = Folder / "client_portal.dat";
	const std::vector<uint8_t> Valid = Table({{192, "Holtburg Redoubt"}});
	for (const bool bOversized : {false, true})
	{
		std::vector<uint8_t> File(BlockSize);
		PutWord(File, 0x140, 0x5442);
		PutWord(File, 0x144, BlockSize);
		std::vector<uint8_t> Directory(DirectorySize);
		PutWord(Directory, 248, 2);
		// A zlib stream of 150 bytes ("ABC" repeated) in 14, declaring 150.
		std::vector<uint8_t> Small(4);
		PutWord(Small, 0, 150);
		Small.insert(Small.end(), {0x78, 0x9C, 0x73, 0x74, 0x72, 0x76, 0x1C, 0x7C, 0x08, 0x00, 0x68, 0x91, 0x26, 0xAD});
		AddEntry(Directory, 0, 1, AcCore::ContractTableDatId - 1, AppendChain(File, Small),
			static_cast<uint32_t>(Small.size()));
		if (bOversized)
		{
			std::vector<uint8_t> Bomb = Small;
			PutWord(Bomb, 0, static_cast<uint32_t>(AcCore::MaxContractTableBytes + 1));
			AddEntry(Directory, 1, 1, AcCore::ContractTableDatId, AppendChain(File, Bomb),
				static_cast<uint32_t>(Bomb.size()));
		}
		else
		{
			AddEntry(Directory, 1, 0, AcCore::ContractTableDatId, AppendChain(File, Valid),
				static_cast<uint32_t>(Valid.size()));
		}
		PutWord(File, 0x160, AppendChain(File, Directory));
		WriteFile(Path, File);

		AcCore::FDatContainer Portal;
		assert(Portal.Open(Path));
		assert(AcCore::ReadContractTable(Portal, Contracts) == !bOversized);
		assert(bOversized ? Contracts.empty() : Contracts.at(192).Name == "Holtburg Redoubt");
		std::vector<uint8_t> Bytes;
		// Stored in 18 bytes, it declares 150: a limit of 149 refuses it before it is inflated.
		assert(!Portal.ReadBytes(AcCore::ContractTableDatId - 1, Bytes, 149) && Bytes.empty());
		assert(Portal.ReadBytes(AcCore::ContractTableDatId - 1, Bytes, 150) && Bytes.size() == 150);
	}
	assert(std::filesystem::remove(Path));
	assert(std::filesystem::remove(Folder));
}

static void TestProgress()
{
	assert(FormatContractProgress("%d/20 Tuskers", 7) == "7/20 Tuskers");
	assert(FormatContractProgress("Kill %d of 15 (100%%)", 0) == "Kill 0 of 15 (100%)");
	assert(FormatContractProgress("%d and %d", 3) == "3 and 3");
	// Anything but %d and %% stays as it is: no argument is ever read for it.
	assert(FormatContractProgress("%s %n %x %5d %", 2) == "%s %n %x %5d %");
	assert(FormatContractProgress("", 4).empty());
	assert(FormatContractProgress("%d", -1) == "-1");
}

static void TestAbandon()
{
	const std::array<uint8_t, 16> Message = AcCore::EncodeAbandonContract(7, 192);
	uint32_t Words[4] = {};
	std::memcpy(Words, Message.data(), sizeof(Words));
	assert(Words[0] == AcCore::GameActionMessageType && Words[1] == 7 && Words[2] == 0x0316 && Words[3] == 192);
}

int main()
{
	TestDecode();
	TestProgress();
	TestAbandon();
	TestLimits();
	return 0;
}
