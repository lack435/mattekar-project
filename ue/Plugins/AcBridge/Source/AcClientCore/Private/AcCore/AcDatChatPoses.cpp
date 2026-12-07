#include "AcCore/AcDatChatPoses.h"

#include "AcPackedText.h"
#include <utility>

namespace AcCore
{
	static std::string FoldPoseAlias(std::string_view Alias)
	{
		std::string Folded(Alias);
		for (char& Character : Folded)
		{
			if (Character >= 'A' && Character <= 'Z')
			{
				Character += 'a' - 'A';
			}
		}
		return Folded;
	}

	static bool ReadPoseTableHeader(FByteReader& Reader, uint16_t& OutEntries, size_t MinimumEntrySize)
	{
		uint16_t Buckets = 0;
		return Reader.ReadU16(OutEntries) && Reader.ReadU16(Buckets) &&
			(OutEntries == 0 || Buckets != 0) && OutEntries <= Reader.GetRemaining() / MinimumEntrySize;
	}

	bool FDatChatPoseTable::Decode(const uint8_t* Data, size_t Size)
	{
		*this = {};
		FByteReader Reader(Data, Size);
		uint32_t Id = 0;
		uint16_t Entries = 0;
		if (!Reader.ReadU32(Id) || Id != FileId || !ReadPoseTableHeader(Reader, Entries, 8))
		{
			return false;
		}
		FDatChatPoseTable Table;
		for (uint16_t Index = 0; Index < Entries; ++Index)
		{
			std::string Name;
			std::string Motion;
			if (!ReadPackedText(Reader, Name) || !ReadPackedText(Reader, Motion))
			{
				return false;
			}
			Table.Aliases.try_emplace(FoldPoseAlias(Name), std::move(Motion));
		}
		if (!ReadPoseTableHeader(Reader, Entries, 12))
		{
			return false;
		}
		for (uint16_t Index = 0; Index < Entries; ++Index)
		{
			std::string Motion;
			FDatChatPose Pose;
			if (!ReadPackedText(Reader, Motion) || !ReadPackedText(Reader, Pose.LocalText) ||
				!ReadPackedText(Reader, Pose.BroadcastText))
			{
				return false;
			}
			Table.Poses.try_emplace(std::move(Motion), std::move(Pose));
		}
		*this = std::move(Table);
		return true;
	}

	const FDatChatPose* FDatChatPoseTable::Find(std::string_view Alias, std::string_view& OutMotionName) const
	{
		OutMotionName = {};
		const auto Motion = Aliases.find(FoldPoseAlias(Alias));
		if (Motion == Aliases.end())
		{
			return nullptr;
		}
		const auto Pose = Poses.find(Motion->second);
		if (Pose == Poses.end())
		{
			return nullptr;
		}
		OutMotionName = Pose->first;
		return &Pose->second;
	}

	std::vector<std::string> FDatChatPoseTable::UsableAliases() const
	{
		std::vector<std::string> Usable;
		for (const auto& [Alias, Motion] : Aliases)
		{
			if (Poses.count(Motion))
			{
				Usable.push_back(Alias);
			}
		}
		return Usable;
	}
}
