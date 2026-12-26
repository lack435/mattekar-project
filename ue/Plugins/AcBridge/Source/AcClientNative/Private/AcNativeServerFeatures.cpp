#include "AcNativeGameplay.h"

#include "Algo/AnyOf.h"

using AcCore::EServerFeature;

/** /friends has forms the parsers answer with a usage line, so it is told by its verb. */
static bool IsFriendsCommand(const FString& Command)
{
	const FString Line = Command.TrimStartAndEnd();
	int32 VerbEnd = INDEX_NONE;
	const FStringView Verb = Line.FindChar(TEXT(' '), VerbEnd) ? FStringView(*Line, VerbEnd) : FStringView(Line);
	return Verb.Len() > 1 && (Verb[0] == TEXT('/') || Verb[0] == TEXT('@')) &&
		Algo::AnyOf(std::initializer_list<const TCHAR*>{TEXT("friends"), TEXT("friends_add"), TEXT("friends_remove")},
			[Verb](const TCHAR* Name) { return Verb.RightChop(1).Equals(Name, ESearchCase::IgnoreCase); });
}

static EServerFeature FindSocialFeature(const FAcNativeSocialCommand& Command)
{
	using AcCore::ESocialActionType;
	if (Command.Kind == EAcNativeSocialCommandKind::Squelch)
	{
		return EServerFeature::Squelch;
	}
	if (Command.Kind != EAcNativeSocialCommandKind::Action)
	{
		return EServerFeature::None;
	}
	switch (Command.Action.Type)
	{
	case ESocialActionType::QueryAllegianceName:
	case ESocialActionType::ClearAllegianceName:
	case ESocialActionType::SetAllegianceName:
	case ESocialActionType::SetAllegianceOfficer:
	case ESocialActionType::SetAllegianceOfficerTitle:
	case ESocialActionType::ListAllegianceOfficerTitles:
	case ESocialActionType::ClearAllegianceOfficerTitles:
	case ESocialActionType::AllegianceLock:
	case ESocialActionType::SetApprovedAllegianceVassal:
	case ESocialActionType::SetAllegianceChatGag:
	case ESocialActionType::AllegianceHouseAction:
	case ESocialActionType::SetAllegianceMotd:
	case ESocialActionType::ClearAllegianceMotd:
	case ESocialActionType::BreakAllegianceByName:
	case ESocialActionType::KickAllegianceChat:
	case ESocialActionType::AddAllegianceBan:
	case ESocialActionType::RemoveAllegianceBan:
	case ESocialActionType::ListAllegianceBans:
	case ESocialActionType::RemoveAllegianceOfficer:
	case ESocialActionType::ListAllegianceOfficers:
	case ESocialActionType::ClearAllegianceOfficers:
		return EServerFeature::AllegianceManagement;
	default:
		return EServerFeature::None;
	}
}

static EServerFeature FindChatFeature(const FAcNativeChatCommand& Command)
{
	if (Command.Room == EAcNativeChatRoom::Society || Command.Room == EAcNativeChatRoom::Olthoi)
	{
		return EServerFeature::SocietyChat;
	}
	if (Command.PlayerKiller)
	{
		return EServerFeature::PlayerKillerArenas;
	}
	if (Command.CorpsePermission)
	{
		return EServerFeature::CorpsePermits;
	}
	if (Command.Afk)
	{
		return EServerFeature::Afk;
	}
	if (Command.TimeQuery)
	{
		return EServerFeature::CharacterTimes;
	}
	if (Command.AvailableHouseType || Command.Usage == EAcNativeChatUsage::HouseList)
	{
		return EServerFeature::HouseListings;
	}
	if (Command.House && (Command.House->Type == AcCore::EHousingActionType::BootGuest ||
		Command.House->Type == AcCore::EHousingActionType::BootAll))
	{
		return EServerFeature::HouseBooting;
	}
	if (Command.ChannelDirectory != EAcNativeChannelDirectory::None)
	{
		return EServerFeature::Channels;
	}
	switch (Command.GroupChannel)
	{
	case EAcNativeGroupChatChannel::None:
	case EAcNativeGroupChatChannel::Fellowship:
	case EAcNativeGroupChatChannel::Patron:
	case EAcNativeGroupChatChannel::Vassals:
	case EAcNativeGroupChatChannel::Monarch:
	case EAcNativeGroupChatChannel::CoVassals:
		return EServerFeature::None;
	default:
		return EServerFeature::Channels;
	}
}

EServerFeature AcFindNativeCommandFeature(const FString& Command)
{
	if (IsFriendsCommand(Command))
	{
		return EServerFeature::Friends;
	}
	FAcNativeSocialCommand Social;
	if (AcParseNativeSocialCommand(Command, Social))
	{
		return FindSocialFeature(Social);
	}
	FAcNativeChatCommand Chat;
	return AcParseNativeChatCommand(Command, Chat) == EAcNativeGameplayResult::Queued ? FindChatFeature(Chat)
		: EServerFeature::None;
}

FString AcNativeMissingFeatureNotice(EServerFeature Feature)
{
	const TCHAR* Name = TEXT("this command");
	switch (Feature)
	{
	case EServerFeature::Friends: Name = TEXT("friends lists"); break;
	case EServerFeature::Squelch: Name = TEXT("squelching"); break;
	case EServerFeature::Afk: Name = TEXT("away from keyboard messages"); break;
	case EServerFeature::Channels: Name = TEXT("this chat channel command"); break;
	case EServerFeature::CorpsePermits: Name = TEXT("corpse looting permissions"); break;
	case EServerFeature::AllegianceManagement: Name = TEXT("this allegiance command"); break;
	case EServerFeature::PlayerKillerArenas: Name = TEXT("PK Lite or the arenas"); break;
	case EServerFeature::HouseBooting: Name = TEXT("booting guests from a house"); break;
	case EServerFeature::HouseListings: Name = TEXT("listing available houses"); break;
	case EServerFeature::SocietyChat: Name = TEXT("society or Olthoi chat"); break;
	case EServerFeature::CharacterTimes: Name = TEXT("asking for a character's age or birth"); break;
	default: break;
	}
	return FString::Printf(TEXT("This server does not support %s."), Name);
}
