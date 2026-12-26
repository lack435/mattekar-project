#pragma once

#include "AcCharacterSheetTypes.h"
#include "AcCore/AcClientRuleProfile.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Misc/Optional.h"

class IAcOriginalViewUiAppearance;
class IAcOriginalViewRetailWindow;

namespace AcCore
{
	struct FPlayerDescriptionQualities;
}

namespace AcRetailCharacter
{
	inline constexpr uint32 TextTable = 0x10000001;
	/** Retail's vitae on a raw value: the multiplier applied and rounded, as the client shows a penalized value. */
	int32 ApplyVitaeToRawValue(int32 Raw, float VitaeMultiplier);
	TOptional<uint32> StatValueColor(int32 Effective, int32 Raw, float VitaeMultiplier = 1.0f);
	uint32 SelectAdvancementFooter(IAcOriginalViewRetailWindow& Window, bool bHasSelection, bool bIsTrainedSkill);
	void UpdateRaiseTitle(IAcOriginalViewRetailWindow& Window, uint32 Footer, const FString& Name,
		int32 Effective, TOptional<int32> Raw, TOptional<int32> Current, float VitaeMultiplier);
	void UpdateTrainingFooter(IAcOriginalViewRetailWindow& Window, const IAcOriginalViewUiAppearance& Appearance,
		uint32 Footer, const FString& Name, int32 Cost, int32 AvailableCredits, bool bCanTrain);
	void UpdateIdentityHeader(IAcOriginalViewRetailWindow& Window, const IAcOriginalViewUiAppearance& Appearance,
		const FString& FallbackName, const AcCore::FPlayerDescriptionQualities* Qualities);
	void UpdateExperienceHeader(IAcOriginalViewRetailWindow& Window, const IAcOriginalViewUiAppearance& Appearance,
		int32 Level, int64 Experience, TConstArrayView<int64> Thresholds, const AcCore::FPlayerDescriptionQualities* Qualities);
	FString FormatBirthDate(int32 UnixTime);
	FString FormatTimePlayed(int32 Seconds);
	FString ResistanceRank(uint64 Strength, uint64 Endurance);
	FString RegenerationRank(uint64 Strength, uint64 Endurance);
	FString MasteryName(uint32 Property, int32 Mastery);
	/** Retail's society rank for a standing (ints 287-289): "Initiate" .. "Master", empty outside 1-1500. */
	FString SocietyRankName(int32 Standing);
	/** Int 281: the societies a character belongs to, one bit each. */
	inline constexpr uint32 SocietyMembershipProperty = 281;
	struct FAcSociety
	{
		/** Its bit in int 281. */
		int32 Bit = 0;
		/** The int holding the character's standing with it (287-289). */
		uint32 StandingProperty = 0;
		const TCHAR* Name = TEXT("");
	};
	/** The society retail names for a membership (int 281): the first bit set of Celestial Hand, Eldrytch Web, Radiant Blood. */
	bool FindSociety(int32 Membership, FAcSociety& OutSociety);
	FAcCharacterInformation ReadInformation(const AcCore::FPlayerDescriptionQualities& Qualities,
		int32 Weight, int32 Capacity);
	TArray<FString> BuildInformation(const AcCore::FPlayerDescriptionQualities& Qualities,
		const IAcOriginalViewUiAppearance& Appearance, int32 Weight, int32 Capacity,
		const AcCore::FClientRuleProfile& Rules = AcCore::RetailClientRules);
}
