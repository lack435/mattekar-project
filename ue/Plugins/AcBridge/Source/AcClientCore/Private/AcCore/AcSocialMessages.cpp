#include "AcCore/AcSocialMessages.h"
#include "AcCore/AcByteReader.h"
#include "AcPackedText.h"

#include <utility>

namespace AcCore
{
	static bool ReadAllegianceOfficers(FByteReader& Reader, FAllegianceProfile& OutProfile)
	{
		uint32_t Header = 0;
		if (!Reader.ReadU32(Header))
		{
			return false;
		}
		OutProfile.OfficerBucketSizeIndex = static_cast<uint8_t>(Header >> 24u);
		const uint32_t Count = Header & 0xFFFFFFu;
		if (Count > Reader.GetRemaining() / 8u)
		{
			return false;
		}
		OutProfile.Officers.resize(Count);
		for (FAllegianceOfficer& Officer : OutProfile.Officers)
		{
			Reader.ReadU32(Officer.CharacterId);
			Reader.ReadU32(Officer.Level);
		}
		return !Reader.HasFailed();
	}

	static bool ReadOfficerTitles(FByteReader& Reader, std::vector<std::string>& OutTitles)
	{
		uint32_t Count = 0;
		if (!Reader.ReadU32(Count) || Count > Reader.GetRemaining() / 4u)
		{
			return false;
		}
		OutTitles.reserve(Count);
		for (uint32_t Index = 0; Index < Count; ++Index)
		{
			if (!ReadPackedText(Reader, OutTitles.emplace_back()))
			{
				return false;
			}
		}
		return true;
	}

	static void ReadBindPosition(FByteReader& Reader, FAllegianceBindPosition& OutPosition)
	{
		Reader.ReadU32(OutPosition.CellId);
		Reader.ReadF32(OutPosition.Origin.X);
		Reader.ReadF32(OutPosition.Origin.Y);
		Reader.ReadF32(OutPosition.Origin.Z);
		Reader.ReadF32(OutPosition.Rotation.W);
		Reader.ReadF32(OutPosition.Rotation.X);
		Reader.ReadF32(OutPosition.Rotation.Y);
		Reader.ReadF32(OutPosition.Rotation.Z);
	}

	static bool ReadAllegianceNode(FByteReader& Reader, FAllegianceNode& OutNode)
	{
		Reader.ReadU32(OutNode.CharacterId);
		Reader.ReadU32(OutNode.CachedExperience);
		Reader.ReadU32(OutNode.TithedExperience);
		Reader.ReadU32(OutNode.Flags);
		Reader.ReadU8(OutNode.Gender);
		Reader.ReadU8(OutNode.Heritage);
		Reader.ReadU16(OutNode.Rank);
		constexpr uint32_t HasLevel = 0x08u;
		if (OutNode.Flags & HasLevel)
		{
			Reader.ReadU32(OutNode.Level.emplace());
		}
		Reader.ReadU16(OutNode.Loyalty);
		Reader.ReadU16(OutNode.Leadership);
		constexpr uint32_t HasIntegerTimeAndAge = 0x04u;
		if (OutNode.Flags & HasIntegerTimeAndAge)
		{
			Reader.ReadI32(OutNode.OnlineTime);
			Reader.ReadI32(OutNode.AllegianceAge);
		}
		else
		{
			Reader.ReadF64(OutNode.LegacyOnlineTime.emplace());
		}
		return ReadPackedText(Reader, OutNode.Name);
	}

	static bool ReadAllegianceProfile(FByteReader& Reader, FAllegianceProfile& OutProfile)
	{
		uint16_t NodeCount = 0;
		Reader.ReadU32(OutProfile.TotalMembers);
		Reader.ReadU32(OutProfile.TotalVassals);
		Reader.ReadU16(NodeCount);
		if (!Reader.ReadU16(OutProfile.Version))
		{
			return false;
		}

		const uint16_t Version = OutProfile.Version;
		if (Version >= 6)
		{
			if (!ReadAllegianceOfficers(Reader, OutProfile))
			{
				return false;
			}
		}
		else if (Version >= 1)
		{
			Reader.ReadU32(OutProfile.ObsoleteSpokespersonId);
		}
		if (Version >= 9 && !ReadOfficerTitles(Reader, OutProfile.OfficerTitles))
		{
			return false;
		}
		if (Version >= 2)
		{
			Reader.ReadI32(OutProfile.MonarchBroadcastTime);
			Reader.ReadU32(OutProfile.MonarchBroadcastCount);
			Reader.ReadI32(OutProfile.SpokespersonBroadcastTime);
			Reader.ReadU32(OutProfile.SpokespersonBroadcastCount);
		}
		if (Version >= 3 && (!ReadPackedText(Reader, OutProfile.MessageOfTheDay)
			|| !ReadPackedText(Reader, OutProfile.MessageOfTheDaySetter)))
		{
			return false;
		}
		if (Version >= 4)
		{
			Reader.ReadU32(OutProfile.ChatRoomId);
		}
		if (Version >= 7)
		{
			ReadBindPosition(Reader, OutProfile.BindPosition);
		}
		if (Version >= 8)
		{
			if (!ReadPackedText(Reader, OutProfile.Name))
			{
				return false;
			}
			Reader.ReadI32(OutProfile.NameLastSetTime);
		}
		if (Version >= 10)
		{
			Reader.ReadI32(OutProfile.Locked);
		}
		if (Version >= 11)
		{
			Reader.ReadU32(OutProfile.ApprovedVassalId);
		}

		constexpr size_t MinimumNodeSize = 36;
		if (Reader.HasFailed() || NodeCount > Reader.GetRemaining() / MinimumNodeSize)
		{
			return false;
		}
		OutProfile.Nodes.reserve(NodeCount);
		for (uint16_t Index = 0; Index < NodeCount; ++Index)
		{
			FAllegianceNode& Node = OutProfile.Nodes.emplace_back();
			if (Index != 0)
			{
				Reader.ReadU32(Node.ParentId);
			}
			if (!ReadAllegianceNode(Reader, Node))
			{
				return false;
			}
		}
		return true;
	}

	static bool ReadFellowshipTableHeader(
		FByteReader& Reader, size_t MinimumEntrySize, uint16_t& OutBucketCount, uint16_t& OutEntryCount)
	{
		Reader.ReadU16(OutEntryCount);
		return Reader.ReadU16(OutBucketCount)
			&& (OutBucketCount != 0 || OutEntryCount == 0)
			&& OutEntryCount <= Reader.GetRemaining() / MinimumEntrySize;
	}

	static bool ReadFellowshipMember(FByteReader& Reader, FFellowshipMember& OutMember)
	{
		Reader.ReadU32(OutMember.CharacterId);
		Reader.ReadU32(OutMember.CachedExperience);
		Reader.ReadU32(OutMember.CachedLuminance);
		Reader.ReadU32(OutMember.Level);
		Reader.ReadU32(OutMember.MaximumHealth);
		Reader.ReadU32(OutMember.MaximumStamina);
		Reader.ReadU32(OutMember.MaximumMana);
		Reader.ReadU32(OutMember.CurrentHealth);
		Reader.ReadU32(OutMember.CurrentStamina);
		Reader.ReadU32(OutMember.CurrentMana);
		Reader.ReadI32(OutMember.ShareLoot);
		return ReadPackedText(Reader, OutMember.Name);
	}

	static bool ReadFellowshipFullUpdate(FByteReader& Reader, FFellowshipFullUpdate& OutFellowship)
	{
		uint16_t MemberCount = 0;
		constexpr size_t MinimumMemberSize = 48;
		if (!ReadFellowshipTableHeader(Reader, MinimumMemberSize, OutFellowship.MemberBucketCount, MemberCount))
		{
			return false;
		}
		OutFellowship.Members.reserve(MemberCount);
		for (uint16_t Index = 0; Index < MemberCount; ++Index)
		{
			if (!ReadFellowshipMember(Reader, OutFellowship.Members.emplace_back()))
			{
				return false;
			}
		}
		if (!ReadPackedText(Reader, OutFellowship.Name))
		{
			return false;
		}
		Reader.ReadU32(OutFellowship.LeaderId);
		Reader.ReadI32(OutFellowship.ShareExperience);
		Reader.ReadI32(OutFellowship.EvenExperienceSplit);
		Reader.ReadI32(OutFellowship.Open);
		Reader.ReadI32(OutFellowship.Locked);
		uint16_t DepartedCount = 0;
		if (!ReadFellowshipTableHeader(Reader, 8, OutFellowship.DepartedBucketCount, DepartedCount))
		{
			return false;
		}
		OutFellowship.DepartedMembers.resize(DepartedCount);
		for (FFellowshipDepartedMember& Member : OutFellowship.DepartedMembers)
		{
			Reader.ReadU32(Member.CharacterId);
			Reader.ReadI32(Member.Value);
		}
		return !Reader.HasFailed();
	}

	static bool ReadSocialPayload(FByteReader& Reader, FSocialEvent& OutEvent)
	{
		switch (OutEvent.Envelope.EventType)
		{
		case AllegianceUpdateEventType:
		{
			FAllegianceUpdate& Update = OutEvent.Payload.emplace<FAllegianceUpdate>();
			return Reader.ReadU32(Update.Context) && ReadAllegianceProfile(Reader, Update.Profile);
		}
		case AllegianceInfoResponseEventType:
		{
			FAllegianceInfoResponse& Response = OutEvent.Payload.emplace<FAllegianceInfoResponse>();
			return Reader.ReadU32(Response.CharacterId) && ReadAllegianceProfile(Reader, Response.Profile);
		}
		case AllegianceUpdateAbortedEventType:
			return Reader.ReadU32(OutEvent.Payload.emplace<FAllegianceUpdateAborted>().Context);
		case AllegianceLoginNotificationEventType:
		{
			FAllegianceLoginNotification& Login = OutEvent.Payload.emplace<FAllegianceLoginNotification>();
			return Reader.ReadU32(Login.CharacterId) && Reader.ReadI32(Login.LoginFlag);
		}
		case FellowshipFullUpdateEventType:
			return ReadFellowshipFullUpdate(Reader, OutEvent.Payload.emplace<FFellowshipFullUpdate>());
		case FellowshipUpdateFellowEventType:
		{
			FFellowshipMemberUpdate& Update = OutEvent.Payload.emplace<FFellowshipMemberUpdate>();
			return ReadFellowshipMember(Reader, Update.Member) && Reader.ReadU32(Update.UpdateKind);
		}
		case FellowshipFellowUpdateDoneEventType:
			if (Reader.GetRemaining() == 0)
			{
				return true;
			}
			[[fallthrough]];
		case FellowshipQuitEventType:
		case FellowshipDismissEventType:
		case FellowshipFellowStatsDoneEventType:
			return Reader.ReadU32(OutEvent.Payload.emplace<FFellowshipCharacterNotice>().CharacterId);
		case FellowshipDisbandEventType:
			return true;
		default:
			return false;
		}
	}

	bool DecodeSocialEvent(const uint8_t* Message, size_t Size, FSocialEvent& OutEvent)
	{
		OutEvent = {};
		FSocialEvent Event;
		if (!DecodeGameEventEnvelope(Message, Size, Event.Envelope))
		{
			return false;
		}
		constexpr size_t PayloadOffset = 16;
		FByteReader Reader(Message + PayloadOffset, Size - PayloadOffset);
		if (!ReadSocialPayload(Reader, Event))
		{
			return false;
		}
		OutEvent = std::move(Event);
		return true;
	}
}
