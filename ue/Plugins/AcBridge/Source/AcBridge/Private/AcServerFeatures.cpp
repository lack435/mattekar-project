#include "AcServerFeatures.h"

#include "AcBridgeSubsystem.h"
#include "AcLobbyDomain.h"
#include "AcNativeForcedRules.h"
#include "Engine/World.h"
#include "ac_bridge_protocol.h"

const AcCore::FClientRuleProfile& AcServerFeatures::GetRules(const UAcBridgeSubsystem* Subsystem)
{
	if (const AcCore::FClientRuleProfile* Forced = AcFindForcedClientRules())
	{
		return *Forced;
	}
	const UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	return Lobby ? Lobby->GetNativeClientRules() : AcCore::RetailClientRules;
}

bool AcServerFeatures::IsSupported(const UAcBridgeSubsystem* Subsystem, AcCore::EServerFeature Feature)
{
	return GetRules(Subsystem).Supports(Feature);
}

bool AcServerFeatures::IsSupportedIn(const UObject& Context, AcCore::EServerFeature Feature)
{
	const UWorld* World = Context.GetWorld();
	return IsSupported(World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr, Feature);
}

bool AcServerFeatures::IsChatKindOffered(const UObject& Context, EAcChatKind Kind)
{
	if (Kind == EAcChatKind::Society)
	{
		return IsSupportedIn(Context, AcCore::EServerFeature::SocietyChat);
	}
	if (Kind == EAcChatKind::Channel)
	{
		return IsSupportedIn(Context, AcCore::EServerFeature::Channels);
	}
	return true;
}

bool AcServerFeatures::IsEquipLocationSupported(const UObject& Context, uint32 Location)
{
	constexpr uint32 LaterLocations = 0x04000000u | 0x08000000u; // Trinket, cloak.
	return (Location & LaterLocations) == 0u || IsSupportedIn(Context, AcCore::EServerFeature::LaterEquipment);
}

uint64 AcServerFeatures::GetUnsupportedPlayerOptions(const UAcBridgeSubsystem* Subsystem)
{
	// Retail's option ids; the ones without a protocol name are the Original View page's.
	static constexpr uint32 AcceptLootPermits = 16u;
	static constexpr uint32 DragItemOnPlayerOpensTrade = 23u;
	static constexpr uint32 DisplayAllegianceLogons = 24u;
	static constexpr uint32 DisplayChessRank = 30u;
	static constexpr uint32 DisplayNumberOfTitles = 40u;
	static constexpr uint32 ConfirmVolatileRareUse = 45u;
	static constexpr uint32 HearSocietyChat = 46u;
	static constexpr uint32 ShowCloak = 50u;
	struct FFeatureOption
	{
		AcCore::EServerFeature Feature;
		uint32 Option;
	};
	static constexpr FFeatureOption Options[] = {
		{AcCore::EServerFeature::Trade, AC_PLAYER_OPTION_IGNORE_TRADE_REQUESTS},
		{AcCore::EServerFeature::Trade, DragItemOnPlayerOpensTrade},
		{AcCore::EServerFeature::Friends, AC_PLAYER_OPTION_APPEAR_OFFLINE},
		{AcCore::EServerFeature::CorpsePermits, AcceptLootPermits},
		{AcCore::EServerFeature::Chess, DisplayChessRank},
		{AcCore::EServerFeature::Titles, DisplayNumberOfTitles},
		{AcCore::EServerFeature::AllegianceLogins, DisplayAllegianceLogons},
		{AcCore::EServerFeature::VolatileRares, ConfirmVolatileRareUse},
		{AcCore::EServerFeature::SocietyChat, HearSocietyChat},
		{AcCore::EServerFeature::LaterEquipment, ShowCloak},
	};
	uint64 Bits = 0u;
	for (const FFeatureOption& Entry : Options)
	{
		if (!IsSupported(Subsystem, Entry.Feature))
		{
			Bits |= uint64{1} << Entry.Option;
		}
	}
	return Bits;
}

bool AcServerFeatures::IsSpellSchoolSupported(const UAcBridgeSubsystem* Subsystem, int32 School)
{
	constexpr int32 VoidSchool = 5;
	return School != VoidSchool || IsSupported(Subsystem, AcCore::EServerFeature::VoidMagic);
}

bool AcServerFeatures::IsSpellLevelSupported(const UAcBridgeSubsystem* Subsystem, int32 Level)
{
	return Level != 8 || IsSupported(Subsystem, AcCore::EServerFeature::LevelEightSpells);
}

FString AcServerFeatures::GetProfessionText(const UObject& Context, const FString& Lore)
{
	const int32 SkillList = Lore.Find(TEXT("\n\n"), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
	return SkillList == INDEX_NONE || IsSupportedIn(Context, AcCore::EServerFeature::LaterSkills) ? Lore : Lore.Left(SkillList);
}
