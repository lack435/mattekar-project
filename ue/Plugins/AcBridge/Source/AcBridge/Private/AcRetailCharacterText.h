#pragma once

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
	TArray<FString> BuildInformation(const AcCore::FPlayerDescriptionQualities& Qualities,
		const IAcOriginalViewUiAppearance& Appearance, int32 Weight, int32 Capacity);
}
