#include "AcCore/AcFellowshipXpShare.h"
#include "AcCore/AcShadowState.h"

#include <cassert>
#include <cstring>
#include <string_view>

using AcCore::AllegianceInfoResponseEventType;
using AcCore::AllegianceLoginNotificationEventType;
using AcCore::AllegianceUpdateAbortedEventType;
using AcCore::AllegianceUpdateEventType;
using AcCore::DecodeSocialEvent;
using AcCore::FAllegianceInfoResponse;
using AcCore::FAllegianceLoginNotification;
using AcCore::FAllegianceNode;
using AcCore::FAllegianceProfile;
using AcCore::FAllegianceUpdate;
using AcCore::FAllegianceUpdateAborted;
using AcCore::FellowshipDisbandEventType;
using AcCore::FellowshipDismissEventType;
using AcCore::FellowshipFellowStatsDoneEventType;
using AcCore::FellowshipFellowUpdateDoneEventType;
using AcCore::FellowshipFullUpdateEventType;
using AcCore::FellowshipQuitEventType;
using AcCore::FellowshipUpdateFellowEventType;
using AcCore::FFellowshipCharacterNotice;
using AcCore::FFellowshipFullUpdate;
using AcCore::FFellowshipMember;
using AcCore::FFellowshipMemberUpdate;
using AcCore::FQuaternion;
using AcCore::FSocialEvent;
using AcCore::GameEventMessageType;

using FBytes = std::vector<uint8_t>;

template <typename ValueType>
static void Append(FBytes& Bytes, ValueType Value)
{
	const size_t Offset = Bytes.size();
	Bytes.resize(Offset + sizeof(Value));
	std::memcpy(Bytes.data() + Offset, &Value, sizeof(Value));
}

static void AppendText(FBytes& Bytes, std::string_view Text)
{
	Append(Bytes, static_cast<uint16_t>(Text.size()));
	for (const char Character : Text)
	{
		Append(Bytes, static_cast<uint8_t>(Character));
	}
	while (Bytes.size() % 4u != 0)
	{
		Bytes.push_back(0xA5);
	}
}

static FBytes GameEvent(uint32_t EventType)
{
	FBytes Bytes;
	Append(Bytes, GameEventMessageType);
	Append(Bytes, 0x50000010u);
	Append(Bytes, 0x12345678u);
	Append(Bytes, EventType);
	return Bytes;
}

static FSocialEvent CheckEvent(const FBytes& Bytes, uint32_t Type, size_t EmptyCompletionSize = 0)
{
	FSocialEvent Event;
	assert(DecodeSocialEvent(Bytes.data(), Bytes.size(), Event));
	assert(Event.Envelope.ObjectId == 0x50000010u && Event.Envelope.Sequence == 0x12345678u);
	assert(Event.Envelope.EventType == Type);

	FSocialEvent Invalid = Event;
	for (size_t Size = 0; Size < Bytes.size(); ++Size)
	{
		if (EmptyCompletionSize != 0 && Size == EmptyCompletionSize)
		{
			assert(DecodeSocialEvent(Bytes.data(), Size, Invalid));
			assert(Invalid.Envelope.EventType == Type && std::holds_alternative<std::monostate>(Invalid.Payload));
			Invalid = Event;
			continue;
		}
		assert(!DecodeSocialEvent(Bytes.data(), Size, Invalid));
		assert(std::holds_alternative<std::monostate>(Invalid.Payload));
		assert(Invalid.Envelope.EventType == 0 && Invalid.Envelope.ObjectId == 0 && Invalid.Envelope.Sequence == 0);
		Invalid = Event;
	}

	FBytes Longer = Bytes;
	Longer.push_back(0xA5);
	assert(DecodeSocialEvent(Longer.data(), Longer.size(), Invalid));
	assert(Invalid.Envelope.EventType == Type && Invalid.Payload.index() == Event.Payload.index());
	return Event;
}

static void AppendAllegianceNode(FBytes& Bytes, uint32_t CharacterId, bool bModern)
{
	Append(Bytes, CharacterId);
	Append(Bytes, 100u);
	Append(Bytes, 101u);
	Append(Bytes, bModern ? 0x2Du : 0x20u);
	Append(Bytes, uint8_t{2});
	Append(Bytes, uint8_t{3});
	Append(Bytes, uint16_t{4});
	if (bModern)
	{
		Append(Bytes, 5u);
	}
	Append(Bytes, uint16_t{61});
	Append(Bytes, uint16_t{72});
	if (bModern)
	{
		Append(Bytes, int32_t{8});
		Append(Bytes, int32_t{9});
	}
	else
	{
		Append(Bytes, -19.75);
	}
	AppendText(Bytes, bModern ? "Root" : "Leaf");
}

static void CheckAllegiance()
{
	FBytes Bytes = GameEvent(AllegianceUpdateEventType);
	Append(Bytes, 123u); // update context
	Append(Bytes, 80u);
	Append(Bytes, 19u);
	Append(Bytes, 0x000B0002u);
	Append(Bytes, 0x0A000001u); // officer table
	Append(Bytes, 0x50000011u);
	Append(Bytes, 3u);
	Append(Bytes, 2u); // officer titles
	AppendText(Bytes, "One");
	AppendText(Bytes, "");
	Append(Bytes, int32_t{-12}); // broadcast state
	Append(Bytes, 13u);
	Append(Bytes, int32_t{-14});
	Append(Bytes, 15u);
	AppendText(Bytes, "Message");
	AppendText(Bytes, "Setter");
	Append(Bytes, 16u); // chat room
	Append(Bytes, 0x01020003u);
	for (const float Component : {1.f, 2.f, 3.f, 0.5f, 0.25f, 0.125f, 0.0625f})
	{
		Append(Bytes, Component);
	}
	AppendText(Bytes, "Allegiance");
	Append(Bytes, int32_t{-18});
	Append(Bytes, int32_t{-1});
	Append(Bytes, 0x50000022u);
	AppendAllegianceNode(Bytes, 0x50000011u, true);
	Append(Bytes, 0x50000011u); // leaf's parent
	AppendAllegianceNode(Bytes, 0x50000022u, false);

	const FSocialEvent Event = CheckEvent(Bytes, AllegianceUpdateEventType);
	const FAllegianceUpdate& Update = std::get<FAllegianceUpdate>(Event.Payload);
	const FAllegianceProfile& Profile = Update.Profile;
	assert(Update.Context == 123 && Profile.Version == 11);
	assert(Profile.TotalMembers == 80 && Profile.TotalVassals == 19);
	assert(Profile.OfficerBucketSizeIndex == 10 && Profile.Officers.size() == 1);
	assert(Profile.Officers[0].CharacterId == 0x50000011u && Profile.Officers[0].Level == 3);
	assert((Profile.OfficerTitles == std::vector<std::string>{"One", ""}));
	assert(Profile.MonarchBroadcastTime == -12 && Profile.MonarchBroadcastCount == 13);
	assert(Profile.SpokespersonBroadcastTime == -14 && Profile.SpokespersonBroadcastCount == 15);
	assert(Profile.MessageOfTheDay == "Message" && Profile.MessageOfTheDaySetter == "Setter");
	assert(Profile.ChatRoomId == 16 && Profile.BindPosition.CellId == 0x01020003u);
	assert(Profile.BindPosition.Origin.X == 1.f && Profile.BindPosition.Origin.Y == 2.f && Profile.BindPosition.Origin.Z == 3.f);
	const FQuaternion& Rotation = Profile.BindPosition.Rotation;
	assert(Rotation.W == 0.5f && Rotation.X == 0.25f && Rotation.Y == 0.125f && Rotation.Z == 0.0625f);
	assert(Profile.Name == "Allegiance" && Profile.NameLastSetTime == -18);
	assert(Profile.Locked == -1 && Profile.ApprovedVassalId == 0x50000022u);
	assert(Profile.Nodes.size() == 2);
	const FAllegianceNode& Root = Profile.Nodes[0];
	assert(Root.ParentId == 0 && Root.CharacterId == 0x50000011u && Root.Flags == 0x2D);
	assert(Root.CachedExperience == 100 && Root.TithedExperience == 101);
	assert(Root.Gender == 2 && Root.Heritage == 3 && Root.Rank == 4 && Root.Level == 5u);
	assert(Root.Loyalty == 61 && Root.Leadership == 72);
	assert(Root.OnlineTime == 8 && Root.AllegianceAge == 9 && !Root.LegacyOnlineTime && Root.Name == "Root");
	const FAllegianceNode& Leaf = Profile.Nodes[1];
	assert(Leaf.ParentId == Root.CharacterId && Leaf.CharacterId == 0x50000022u && Leaf.Flags == 0x20);
	assert(!Leaf.Level && Leaf.LegacyOnlineTime == -19.75 && Leaf.Name == "Leaf");

	FBytes Old = GameEvent(AllegianceInfoResponseEventType);
	Append(Old, 0x50000011u);
	Append(Old, 0u);
	Append(Old, 0u);
	Append(Old, 0x00010000u);
	Append(Old, 0x50000022u);
	const FSocialEvent InfoEvent = CheckEvent(Old, AllegianceInfoResponseEventType);
	const FAllegianceInfoResponse& Info = std::get<FAllegianceInfoResponse>(InfoEvent.Payload);
	assert(Info.CharacterId == 0x50000011u && Info.Profile.Version == 1);
	assert(Info.Profile.ObsoleteSpokespersonId == 0x50000022u && Info.Profile.Nodes.empty());

	FBytes Aborted = GameEvent(AllegianceUpdateAbortedEventType);
	Append(Aborted, 123u);
	assert(std::get<FAllegianceUpdateAborted>(CheckEvent(Aborted, AllegianceUpdateAbortedEventType).Payload).Context == 123);
	FBytes Login = GameEvent(AllegianceLoginNotificationEventType);
	Append(Login, 0x50000011u);
	Append(Login, int32_t{-1});
	const FSocialEvent LoginEvent = CheckEvent(Login, AllegianceLoginNotificationEventType);
	const FAllegianceLoginNotification& Notice = std::get<FAllegianceLoginNotification>(LoginEvent.Payload);
	assert(Notice.CharacterId == 0x50000011u && Notice.LoginFlag == -1);
}

static void AppendMember(FBytes& Bytes, uint32_t Id, uint32_t Level, std::string_view Name)
{
	Append(Bytes, Id);
	for (const uint32_t Field : {21u, 22u, Level, 30u, 31u, 32u, 25u, 26u, 27u})
	{
		Append(Bytes, Field);
	}
	Append(Bytes, int32_t{-23});
	AppendText(Bytes, Name);
}

static void CheckFellowship()
{
	FBytes Full = GameEvent(FellowshipFullUpdateEventType);
	Append(Full, 0x00200002u);
	AppendMember(Full, 0x50000022u, 42u, "Member");
	AppendMember(Full, 0x50000011u, 50u, "Leader");
	AppendText(Full, "Fellowship");
	Append(Full, 0x50000011u);
	Append(Full, int32_t{1});
	Append(Full, int32_t{0});
	Append(Full, int32_t{-1});
	Append(Full, int32_t{2});
	Append(Full, 0x00100001u);
	Append(Full, 0x50000033u);
	Append(Full, int32_t{-44});

	const FSocialEvent Event = CheckEvent(Full, FellowshipFullUpdateEventType);
	const FFellowshipFullUpdate& Profile = std::get<FFellowshipFullUpdate>(Event.Payload);
	assert(Profile.MemberBucketCount == 32 && Profile.DepartedBucketCount == 16);
	assert(Profile.Name == "Fellowship" && Profile.LeaderId == 0x50000011u);
	assert(Profile.ShareExperience == 1 && Profile.EvenExperienceSplit == 0 && Profile.Open == -1 && Profile.Locked == 2);
	assert(Profile.Members.size() == 2 && Profile.Members[1].CharacterId == Profile.LeaderId);
	const FFellowshipMember& Member = Profile.Members[0];
	assert(Member.CharacterId == 0x50000022u && Member.Name == "Member" && Member.Level == 42);
	assert(Member.CachedExperience == 21 && Member.CachedLuminance == 22 && Member.ShareLoot == -23);
	assert(Member.MaximumHealth == 30 && Member.MaximumStamina == 31 && Member.MaximumMana == 32);
	assert(Member.CurrentHealth == 25 && Member.CurrentStamina == 26 && Member.CurrentMana == 27);
	assert(Profile.DepartedMembers.size() == 1 && Profile.DepartedMembers[0].CharacterId == 0x50000033u);
	assert(Profile.DepartedMembers[0].Value == -44);

	FBytes Update = GameEvent(FellowshipUpdateFellowEventType);
	AppendMember(Update, 0x50000022u, 43u, "Member");
	Append(Update, 3u);
	const FSocialEvent UpdateEvent = CheckEvent(Update, FellowshipUpdateFellowEventType);
	const FFellowshipMemberUpdate& MemberUpdate = std::get<FFellowshipMemberUpdate>(UpdateEvent.Payload);
	assert(MemberUpdate.Member.CharacterId == Member.CharacterId && MemberUpdate.Member.Level == 43);
	assert(MemberUpdate.UpdateKind == 3);

	for (const uint32_t Type : {FellowshipQuitEventType, FellowshipDismissEventType, FellowshipFellowStatsDoneEventType})
	{
		FBytes Notice = GameEvent(Type);
		Append(Notice, 0x50000022u);
		assert(std::get<FFellowshipCharacterNotice>(CheckEvent(Notice, Type).Payload).CharacterId == 0x50000022u);
	}
	FBytes Done = GameEvent(FellowshipFellowUpdateDoneEventType);
	const size_t EmptyCompletionSize = Done.size();
	Append(Done, 0x50000022u);
	const FSocialEvent Completion = CheckEvent(Done, FellowshipFellowUpdateDoneEventType, EmptyCompletionSize);
	assert(std::get<FFellowshipCharacterNotice>(Completion.Payload).CharacterId == 0x50000022u);

	assert(std::holds_alternative<std::monostate>(
		CheckEvent(GameEvent(FellowshipDisbandEventType), FellowshipDisbandEventType).Payload));

	FSocialEvent Invalid = Event;
	Full[18] = 0; // nonempty table with zero buckets
	assert(!DecodeSocialEvent(Full.data(), Full.size(), Invalid));
	assert(std::holds_alternative<std::monostate>(Invalid.Payload));
}

static void CheckFellowshipSplit()
{
	constexpr uint32_t Leader = 0x50000010u;
	constexpr uint32_t Lower = 0x50000022u;
	constexpr uint32_t Higher = 0x50000033u;
	AcCore::FShadowState Shadow;
	const auto Consume = [&Shadow](const FBytes& Bytes)
	{
		AcCore::FInboundMessage Message;
		assert(Shadow.Consume(Bytes.data(), Bytes.size(), Message) == AcCore::EInboundDecode::Decoded);
	};
	const auto Full = [&Consume, Leader](uint32_t LeaderLevel, int32_t Share, int32_t Split)
	{
		FBytes Bytes = GameEvent(FellowshipFullUpdateEventType);
		Append(Bytes, 0x00200001u);
		AppendMember(Bytes, Leader, LeaderLevel, "Leader");
		AppendText(Bytes, "Fellowship");
		Append(Bytes, Leader);
		Append(Bytes, Share);
		Append(Bytes, Split);
		Append(Bytes, int32_t{1});
		Append(Bytes, int32_t{0});
		Append(Bytes, 0u);
		Consume(Bytes);
	};
	const auto Update = [&Consume](uint32_t Id, uint32_t Level, uint32_t Kind)
	{
		FBytes Bytes = GameEvent(FellowshipUpdateFellowEventType);
		AppendMember(Bytes, Id, Level, "Fellow");
		Append(Bytes, Kind);
		Consume(Bytes);
	};
	const auto Depart = [&Consume](uint32_t Id, uint32_t Type)
	{
		FBytes Bytes = GameEvent(Type);
		Append(Bytes, Id);
		Consume(Bytes);
	};
	const auto Expect = [&Shadow](int32_t Split, size_t Count)
	{
		const auto& Profile = Shadow.GetFellowship().Profile;
		assert(Profile && Profile->EvenExperienceSplit == Split && Profile->Members.size() == Count);
	};

	Full(2, 1, 0);
	Consume(GameEvent(FellowshipFellowUpdateDoneEventType));
	Depart(Lower, FellowshipQuitEventType);
	Expect(0, 1); // Full profile, completion and absent departure preserve the server's flag.
	Update(Leader, 5, 3);
	Expect(1, 1); // Solo level-up from the capture.

	Full(20, 1, 0);
	Update(Lower, 14, 1);
	Expect(0, 2);
	Update(Lower, 15, 2);
	Update(Higher, 25, 1);
	Expect(1, 3); // Ten levels between extremes, each only five from the leader.
	assert(Shadow.GetFellowship().InitialMemberCount == 1);
	Update(Higher, 26, 3);
	Expect(0, 3);
	Depart(Higher, FellowshipQuitEventType);
	Expect(1, 2);
	Update(Leader, 21, 3);
	Expect(0, 2);
	Depart(Lower, FellowshipDismissEventType);
	Expect(1, 1);

	Full(55, 1, 1);
	Update(Lower, 49, 1);
	Update(Higher, 100, 1);
	Expect(0, 3);
	Update(Lower, 50, 3);
	Expect(1, 3);

	Full(5, 1, 0);
	Update(Leader, 5, 2);
	Expect(1, 1); // Even an unchanged level refreshes the flag.
	Depart(Leader, FellowshipQuitEventType);
	assert(!Shadow.GetFellowship().Profile);
	assert(Shadow.GetFellowship().InitialMemberCount == 0);

	Full(5, 0, -1);
	Update(Lower, 50, 1);
	Depart(Lower, FellowshipDismissEventType);
	Expect(-1, 1);
}

static void CheckWeightedFellowship()
{
	AcCore::FFellowshipFullUpdate Fellowship;
	Fellowship.ShareExperience = 1;
	Fellowship.Members.resize(3);
	Fellowship.Members[0].Level = 1;
	Fellowship.Members[1].Level = 2;
	Fellowship.Members[2].Level = 3;
	const std::vector<uint64_t> Experience = {0, 10, 110, 410};
	const std::vector<AcCore::FFellowshipXpShare> Shares =
		AcCore::ComputeFellowshipXpShares(Fellowship, Experience);
	assert(Shares.size() == 3);
	assert(Shares[0].Weight == 100 && Shares[0].TotalWeight == 400);
	assert(Shares[1].Weight == 300 && Shares[1].TotalWeight == 400);
	assert(Shares[2].Weight == 0 && Shares[2].TotalWeight == 400);
	assert(AcCore::ComputeFellowshipXpShares(Fellowship, {}).empty());
	Fellowship.Members[1].Level = 0;
	assert(AcCore::ComputeFellowshipXpShares(Fellowship, Experience).empty());
	Fellowship.Members[1].Level = 2;
	Fellowship.EvenExperienceSplit = 1;
	assert(AcCore::ComputeFellowshipXpShares(Fellowship, Experience).empty());
}

int main()
{
	CheckAllegiance();
	CheckFellowship();
	CheckFellowshipSplit();
	CheckWeightedFellowship();
	FBytes Unrelated = GameEvent(0x123u);
	FSocialEvent Event;
	assert(!DecodeSocialEvent(Unrelated.data(), Unrelated.size(), Event));
	Unrelated[0] = 0xB1u;
	assert(!DecodeSocialEvent(Unrelated.data(), Unrelated.size(), Event));
	assert(!DecodeSocialEvent(nullptr, Unrelated.size(), Event));
}
