#include "AcCharacterModel.h"
#include "AcBridgeReaderTypes.h"
#include "AcCharacterDomain.h"

namespace
{
	template <typename ValueType>
	bool AcAttachBuffSplit(TArray<ValueType>& Values, const TArray<FAcCharacterBuffSplitRecordState>& Records,
		bool bMatches)
	{
		bool bChanged = false;
		for (ValueType& Value : Values)
		{
			const FAcCharacterBuffSplitRecordState* Record = bMatches
				? Records.FindByPredicate([&Value](const FAcCharacterBuffSplitRecordState& Candidate)
					{
						return Candidate.bValid && static_cast<int32>(Candidate.Id) == Value.Id;
					})
				: nullptr;
			const bool bKnown = Record != nullptr;
			const int32 Unbuffed = bKnown ? Record->NeutralValue : 0;
			const int32 Helpful = bKnown ? Record->HelpfulDelta : 0;
			const int32 Harmful = bKnown ? Record->HarmfulDelta : 0;
			if (Value.bBuffSplitKnown != bKnown || Value.UnbuffedValue != Unbuffed ||
				Value.HelpfulBuff != Helpful || Value.HarmfulBuff != Harmful)
			{
				Value.bBuffSplitKnown = bKnown;
				Value.UnbuffedValue = Unbuffed;
				Value.HelpfulBuff = Helpful;
				Value.HarmfulBuff = Harmful;
				bChanged = true;
			}
		}
		return bChanged;
	}

	template <typename T, typename Predicate>
	bool AcFindCharacterValue(const TArray<T>& Values, Predicate&& Matches, T& Out)
	{
		const T* Found = Values.FindByPredicate(Forward<Predicate>(Matches));
		if (Found == nullptr)
		{
			return false;
		}
		Out = *Found;
		return true;
	}
}

bool UAcCharacterModel::FindPrimary(int32 Id, FAcCharacterStatValue& OutValue) const
{
	return AcFindCharacterValue(
		Primaries, [Id](const FAcCharacterStatValue& Value) { return Value.Id == Id; },
		OutValue);
}

bool UAcCharacterModel::FindVital(int32 Id, FAcCharacterStatValue& OutValue) const
{
	return AcFindCharacterValue(
		Vitals, [Id](const FAcCharacterStatValue& Value) { return Value.Id == Id; },
		OutValue);
}

bool UAcCharacterModel::FindSkill(int32 Id, FAcCharacterSkillValue& OutValue) const
{
	return AcFindCharacterValue(
		Skills, [Id](const FAcCharacterSkillValue& Value) { return Value.Id == Id; },
		OutValue);
}

bool UAcCharacterModel::FindAugmentation(
	int32 CatalogId, FAcCharacterAugmentationValue& OutValue) const
{
	return AcFindCharacterValue(
		Augmentations,
		[CatalogId](const FAcCharacterAugmentationValue& Value)
		{
			return Value.CatalogId == CatalogId;
		},
		OutValue);
}

bool UAcCharacterModel::CanRequestRaise1(
	EAcCharacterAdvancementTarget Target, int32 TargetId,
	FString& OutReason) const
{
	if (!OwnerDomain.IsValid())
	{
		OutReason = TEXT("Waiting for the game.");
		return false;
	}
	return OwnerDomain->CanRequestRaise(
		Target, TargetId, false, OutReason);
}

bool UAcCharacterModel::CanRequestRaise10(
	EAcCharacterAdvancementTarget Target, int32 TargetId,
	FString& OutReason) const
{
	if (!OwnerDomain.IsValid())
	{
		OutReason = TEXT("Waiting for the game.");
		return false;
	}
	return OwnerDomain->CanRequestRaise(
		Target, TargetId, true, OutReason);
}

bool UAcCharacterModel::RequestRaise1(
	EAcCharacterAdvancementTarget Target, int32 TargetId)
{
	return OwnerDomain.IsValid() &&
		OwnerDomain->RequestRaise(Target, TargetId, false);
}

bool UAcCharacterModel::RequestRaise10(
	EAcCharacterAdvancementTarget Target, int32 TargetId)
{
	return OwnerDomain.IsValid() &&
		OwnerDomain->RequestRaise(Target, TargetId, true);
}

bool UAcCharacterModel::CanRequestTrain(
	int32 SkillId, FString& OutReason) const
{
	if (!OwnerDomain.IsValid())
	{
		OutReason = TEXT("Waiting for the game.");
		return false;
	}
	return OwnerDomain->CanRequestTrain(SkillId, OutReason);
}

bool UAcCharacterModel::RequestTrain(int32 SkillId)
{
	return OwnerDomain.IsValid() &&
		OwnerDomain->RequestTrain(SkillId);
}

void UAcCharacterModel::SetOperationState(
	EAcCharacterOperationStatus InStatus, const FString& InMessage,
	bool bInQuarantined)
{
	if (OperationStatus == InStatus && OperationMessage == InMessage &&
		bAdvancementQuarantined == bInQuarantined)
	{
		return;
	}
	OperationStatus = InStatus;
	OperationMessage = InMessage;
	bAdvancementQuarantined = bInQuarantined;
	OnCharacterChanged.Broadcast();
}

void UAcCharacterModel::ReplaceSnapshot(
	bool bInStaticCatalogValid,
	uint32 InBridgeEpoch,
	uint32 InPlayerEpoch,
	uint32 InPlayerIid,
	uint64 InGeneration,
	uint64 InTotalXp,
	uint64 InAvailableXp,
	uint32 InLevel,
	uint32 InAvailableSkillCredits,
	TArray<FAcCharacterStatValue>&& InPrimaries,
	TArray<FAcCharacterStatValue>&& InVitals,
	TArray<FAcCharacterSkillValue>&& InSkills,
	TArray<FAcCharacterAugmentationValue>&& InAugmentations,
	const TArray<int64>& InLevelThresholds,
	const FAcCharacterVitae& InVitae)
{
	auto ToInt64 = [](uint64 Value)
	{
		return Value <= static_cast<uint64>(MAX_int64)
			? static_cast<int64>(Value) : MAX_int64;
	};
	bValid = true;
	bComplete = true;
	bStaticCatalogValid = bInStaticCatalogValid;
	BridgeEpoch = InBridgeEpoch;
	PlayerEpoch = InPlayerEpoch;
	PlayerIid = InPlayerIid;
	Generation = ToInt64(InGeneration);
	TotalXp = ToInt64(InTotalXp);
	AvailableXp = ToInt64(InAvailableXp);
	Level = static_cast<int32>(InLevel);
	AvailableSkillCredits = static_cast<int32>(InAvailableSkillCredits);
	Primaries = MoveTemp(InPrimaries);
	Vitals = MoveTemp(InVitals);
	Skills = MoveTemp(InSkills);
	Augmentations = MoveTemp(InAugmentations);
	LevelThresholds = InLevelThresholds;
	Vitae = InVitae;
	OnCharacterChanged.Broadcast();
}

void UAcCharacterModel::ApplyBuffSplit(const FAcCharacterBuffSplitState& Split)
{
	const bool bMatches = bValid && Split.bValid && Split.PlayerIid == PlayerIid && Split.PlayerIid != 0u &&
		static_cast<int64>(Split.Generation) == Generation && Generation != 0;
	bool bChanged = AcAttachBuffSplit(Primaries, Split.Primaries, bMatches);
	bChanged |= AcAttachBuffSplit(Vitals, Split.Vitals, bMatches);
	bChanged |= AcAttachBuffSplit(Skills, Split.Skills, bMatches);
	if (bChanged)
	{
		OnCharacterChanged.Broadcast();
	}
}

void UAcCharacterModel::SetUnavailable(
	bool bInStaticCatalogValid, const TArray<int64>& InLevelThresholds)
{
	const bool bChanged = bValid || bComplete || Generation != 0 ||
		Primaries.Num() != 0 || Vitals.Num() != 0 || Skills.Num() != 0 ||
		Augmentations.Num() != 0 || Vitae.bPresent ||
		bStaticCatalogValid != bInStaticCatalogValid;
	bValid = false;
	bComplete = false;
	bStaticCatalogValid = bInStaticCatalogValid;
	BridgeEpoch = 0;
	PlayerEpoch = 0;
	PlayerIid = 0;
	Generation = 0;
	TotalXp = 0;
	AvailableXp = 0;
	Level = 0;
	AvailableSkillCredits = 0;
	Primaries.Reset();
	Vitals.Reset();
	Skills.Reset();
	Augmentations.Reset();
	LevelThresholds = InLevelThresholds;
	Vitae = FAcCharacterVitae();
	if (bChanged)
	{
		OnCharacterChanged.Broadcast();
	}
}
