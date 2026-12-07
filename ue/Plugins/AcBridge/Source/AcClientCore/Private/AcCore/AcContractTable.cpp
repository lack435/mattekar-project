// Engine-free. See re/wire/ui-journal.md, "The Contracts tab".
#include "AcCore/AcContractTable.h"

#include "AcCore/AcByteReader.h"
#include "AcCore/AcDatContainer.h"
#include "AcCore/AcGameEnvelopes.h"
#include "AcPackableTableReader.h"

#include <cstring>
#include <utility>
#include <vector>

namespace AcCore
{
	// A Position: the cell, then the frame (origin and rotation, seven floats).
	static constexpr size_t PositionFrameSize = 28;
	// The version and id, eleven empty strings and three positions.
	static constexpr size_t MinimumContractSize = 8 + 11 * 4 + 3 * (4 + PositionFrameSize);

	static bool ReadPosition(FByteReader& Reader, uint32_t& OutCell)
	{
		const uint8_t* Frame = nullptr;
		return Reader.ReadU32(OutCell) && Reader.ReadBytes(PositionFrameSize, Frame);
	}

	/** An AC1Legacy string, as ReadPackedText, refused when longer than MaxContractTextBytes before it is copied. */
	static bool ReadContractText(FByteReader& Reader, std::string& OutText)
	{
		uint16_t ShortLength = 0;
		if (!Reader.ReadU16(ShortLength))
		{
			return false;
		}
		uint32_t Length = ShortLength;
		const uint8_t* Text = nullptr;
		if ((ShortLength == 0xFFFFu && !Reader.ReadU32(Length)) || Length > MaxContractTextBytes ||
			!Reader.ReadBytes(Length, Text) || !Reader.AlignToFour())
		{
			return false;
		}
		if (Length > 0 && Text[Length - 1u] == 0)
		{
			--Length;
		}
		OutText.assign(reinterpret_cast<const char*>(Text), Length);
		return true;
	}

	static bool ReadContract(FByteReader& Reader, FContract& OutContract)
	{
		// CContract::UnPack: the version, the id, eleven strings and three positions.
		std::string Stamped;
		std::string Started;
		std::string Finished;
		std::string Progress;
		std::string Timer;
		std::string RepeatTime;
		if (!Reader.ReadU32(OutContract.Version) || !Reader.ReadU32(OutContract.ContractId) ||
			!ReadContractText(Reader, OutContract.Name) || !ReadContractText(Reader, OutContract.Description) ||
			!ReadContractText(Reader, OutContract.DescriptionProgress) ||
			!ReadContractText(Reader, OutContract.NpcStartName) || !ReadContractText(Reader, OutContract.NpcEndName) ||
			!ReadContractText(Reader, Stamped) || !ReadContractText(Reader, Started) ||
			!ReadContractText(Reader, Finished) || !ReadContractText(Reader, Progress) ||
			!ReadContractText(Reader, Timer) || !ReadContractText(Reader, RepeatTime) ||
			!ReadPosition(Reader, OutContract.NpcStartCell) || !ReadPosition(Reader, OutContract.NpcEndCell) ||
			!ReadPosition(Reader, OutContract.QuestAreaCell))
		{
			return false;
		}
		OutContract.bTimed = !Timer.empty();
		OutContract.bRepeatable = !RepeatTime.empty();
		return true;
	}

	bool DecodeContractTable(const uint8_t* Bytes, size_t Size, std::map<uint32_t, FContract>& OutContracts)
	{
		OutContracts.clear();
		if (Size > MaxContractTableBytes)
		{
			return false;
		}
		FByteReader Reader(Bytes, Size);
		uint32_t RecordId = 0;
		FPackableTable<FContract> Table;
		if (!Reader.ReadU32(RecordId) || RecordId != ContractTableDatId ||
			!ReadPackableTable(Reader, MinimumContractSize, ReadContract, Table))
		{
			return false;
		}
		OutContracts = std::move(Table.Entries);
		return true;
	}

	bool ReadContractTable(const FDatContainer& Portal, std::map<uint32_t, FContract>& OutContracts)
	{
		OutContracts.clear();
		std::vector<uint8_t> Bytes;
		return Portal.ReadBytes(ContractTableDatId, Bytes, MaxContractTableBytes) &&
			DecodeContractTable(Bytes.data(), Bytes.size(), OutContracts);
	}

	std::string FormatContractProgress(std::string_view Format, int64_t Count)
	{
		std::string Text;
		Text.reserve(Format.size() + 8);
		for (size_t Index = 0; Index < Format.size(); ++Index)
		{
			const char Character = Format[Index];
			const char Next = Index + 1 < Format.size() ? Format[Index + 1] : '\0';
			if (Character == '%' && Next == 'd')
			{
				Text += std::to_string(Count);
				++Index;
			}
			else if (Character == '%' && Next == '%')
			{
				Text += '%';
				++Index;
			}
			else
			{
				Text += Character;
			}
		}
		return Text;
	}

	std::array<uint8_t, 16> EncodeAbandonContract(uint32_t Sequence, uint32_t ContractId)
	{
		const uint32_t Words[] = {GameActionMessageType, Sequence, AbandonContractActionType, ContractId};
		std::array<uint8_t, sizeof(Words)> Message{};
		std::memcpy(Message.data(), Words, sizeof(Words));
		return Message;
	}
}
