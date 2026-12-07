#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "AcCharacterVitae.h"
#include "AcCharacterModel.generated.h"

class UAcCharacterDomain;

UENUM(BlueprintType)
enum class EAcCharacterStatKind : uint8
{
	None = 0,
	Primary = 1,
	Vital = 2,
};

UENUM(BlueprintType)
enum class EAcCharacterAdvancementTarget : uint8
{
	None = 0,
	Primary = 1,
	Vital = 2,
	Skill = 3,
};

UENUM(BlueprintType)
enum class EAcCharacterOperationStatus : uint8
{
	Idle = 0,
	Pending = 1,
	Succeeded = 2,
	Rejected = 3,
	Unavailable = 4,
	Cancelled = 5,
	Indeterminate = 6,
	AwaitingConfirmation = 7,
};

UENUM(BlueprintType)
enum class EAcCharacterAdvancementClass : uint8
{
	Unavailable = 0,
	Untrained = 1,
	Trained = 2,
	Specialized = 3,
};

USTRUCT(BlueprintType)
struct FAcCharacterStatValue
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") int32 Id = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") EAcCharacterStatKind Kind = EAcCharacterStatKind::Primary;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") FString Description;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") int64 Flags = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") int32 BaseValue = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") int32 EffectiveValue = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") int32 CurrentValue = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") int64 InvestedXp = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") int64 CostToRaise1 = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") int64 CostToRaise10 = 0;
	/**
	 * v107 (#1926): the bridge split this snapshot's enchantments into helpful and harmful. When
	 * false, the three below are zero and only EffectiveValue - BaseValue is known.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") bool bBuffSplitKnown = false;
	/** The value with neither side's enchantments. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") int32 UnbuffedValue = 0;
	/** The helpful enchantments alone, as a change from UnbuffedValue (>= 0 in practice). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") int32 HelpfulBuff = 0;
	/** The harmful enchantments and vitae alone, as a change from UnbuffedValue (<= 0 in practice). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") int32 HarmfulBuff = 0;
};

USTRUCT(BlueprintType)
struct FAcCharacterSkillValue
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") int32 Id = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") FString Description;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") int32 Category = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") int32 GoverningAttribute1 = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") int32 GoverningAttribute2 = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") int32 FormulaDivisor = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") int64 Flags = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") EAcCharacterAdvancementClass AdvancementClass = EAcCharacterAdvancementClass::Unavailable;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") int32 DisplayOrder = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") int32 BaseValue = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") int32 EffectiveValue = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") int32 TrainCreditCost = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") int64 InvestedXp = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") int64 CostToRaise1 = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") int64 CostToRaise10 = 0;
	/** v107 (#1926): as FAcCharacterStatValue; a skill splits only skill enchantments. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") bool bBuffSplitKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") int32 UnbuffedValue = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") int32 HelpfulBuff = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") int32 HarmfulBuff = 0;
	/** #5697: retail's InqSkillLevel (trained start and ranks, no attribute part), when the source knows it. */
	int32 Level = 0;
	bool bLevelKnown = false;
};

USTRUCT(BlueprintType)
struct FAcCharacterAugmentationValue
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") int32 CatalogId = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") FString Description;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") FString Category;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") int32 Rank = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") int32 MaximumRank = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Character") bool bAcquired = false;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnAcCharacterChanged);

/**
 * Immutable Blueprint/mod-facing ADR 0018 character model. The domain replaces
 * complete process-owned arrays atomically; no shared-memory pointer escapes.
 */
UCLASS(BlueprintType)
class ACBRIDGE_API UAcCharacterModel : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintPure, Category = "Mattekar|Character") int32 GetCharacterModelVersion() const { return 3; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Character") bool IsValid() const { return bValid; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Character") bool IsComplete() const { return bComplete; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Character") bool HasStaticCatalog() const { return bStaticCatalogValid; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Character") int64 GetGeneration() const { return Generation; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Character") int32 GetLevel() const { return Level; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Character") int64 GetTotalXp() const { return TotalXp; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Character") int64 GetAvailableXp() const { return AvailableXp; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Character") int32 GetAvailableSkillCredits() const { return AvailableSkillCredits; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Character") TArray<FAcCharacterStatValue> GetPrimaries() const { return Primaries; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Character") TArray<FAcCharacterStatValue> GetVitals() const { return Vitals; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Character") TArray<FAcCharacterSkillValue> GetSkills() const { return Skills; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Character") TArray<FAcCharacterAugmentationValue> GetAugmentations() const { return Augmentations; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Character") TArray<int64> GetLevelThresholds() const { return LevelThresholds; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Character") bool FindPrimary(int32 Id, FAcCharacterStatValue& OutValue) const;
	UFUNCTION(BlueprintPure, Category = "Mattekar|Character") bool FindVital(int32 Id, FAcCharacterStatValue& OutValue) const;
	UFUNCTION(BlueprintPure, Category = "Mattekar|Character") bool FindSkill(int32 Id, FAcCharacterSkillValue& OutValue) const;
	UFUNCTION(BlueprintPure, Category = "Mattekar|Character") bool FindAugmentation(int32 CatalogId, FAcCharacterAugmentationValue& OutValue) const;
	UFUNCTION(BlueprintPure, Category = "Mattekar|Character") EAcCharacterOperationStatus GetOperationStatus() const { return OperationStatus; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Character") FString GetOperationMessage() const { return OperationMessage; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Character") bool IsOperationPending() const { return OperationStatus == EAcCharacterOperationStatus::Pending; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Character") bool IsAdvancementQuarantined() const { return bAdvancementQuarantined; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Character") bool CanRequestRaise1(
		EAcCharacterAdvancementTarget Target, int32 TargetId,
		FString& OutReason) const;
	UFUNCTION(BlueprintPure, Category = "Mattekar|Character") bool CanRequestRaise10(
		EAcCharacterAdvancementTarget Target, int32 TargetId,
		FString& OutReason) const;
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Character") bool RequestRaise1(
		EAcCharacterAdvancementTarget Target, int32 TargetId);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Character") bool RequestRaise10(
		EAcCharacterAdvancementTarget Target, int32 TargetId);
	UFUNCTION(BlueprintPure, Category = "Mattekar|Character") bool CanRequestTrain(
		int32 SkillId, FString& OutReason) const;
	/**
	 * Opens the domain-owned confirmation flow. This never submits Train
	 * directly, and no public confirmation token or callback is exposed.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Character") bool RequestTrain(
		int32 SkillId);

	/** The vitae penalty (bPresent false without one); changes broadcast OnCharacterChanged. */
	const FAcCharacterVitae& GetVitae() const { return Vitae; }

	UPROPERTY(BlueprintAssignable, Category = "Mattekar|Character")
	FOnAcCharacterChanged OnCharacterChanged;

private:
	friend class UAcCharacterDomain;
	friend class UAcCharacterOperationController;
	/** Automation tests populate the model without a bridge (Private/AcUiModelTestAccess.h). */
	friend struct FAcUiModelTestAccess;

	void ReplaceSnapshot(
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
		const FAcCharacterVitae& InVitae);
	void SetUnavailable(bool bInStaticCatalogValid, const TArray<int64>& InLevelThresholds);
	/**
	 * Attach (or clear) each stat's helpful/harmful split: it applies only when its player and
	 * generation match the snapshot this model holds; otherwise every stat's split is unknown.
	 * Broadcasts only on a change.
	 */
	void ApplyBuffSplit(const struct FAcCharacterBuffSplitState& Split);
	void SetOperationState(
		EAcCharacterOperationStatus InStatus, const FString& InMessage,
		bool bInQuarantined);

	UPROPERTY(Transient) bool bValid = false;
	UPROPERTY(Transient) bool bComplete = false;
	UPROPERTY(Transient) bool bStaticCatalogValid = false;
	UPROPERTY(Transient) int64 Generation = 0;
	UPROPERTY(Transient) int64 TotalXp = 0;
	UPROPERTY(Transient) int64 AvailableXp = 0;
	UPROPERTY(Transient) int32 Level = 0;
	UPROPERTY(Transient) int32 AvailableSkillCredits = 0;
	UPROPERTY(Transient) TArray<FAcCharacterStatValue> Primaries;
	UPROPERTY(Transient) TArray<FAcCharacterStatValue> Vitals;
	UPROPERTY(Transient) TArray<FAcCharacterSkillValue> Skills;
	UPROPERTY(Transient) TArray<FAcCharacterAugmentationValue> Augmentations;
	UPROPERTY(Transient) TArray<int64> LevelThresholds;
	UPROPERTY(Transient) EAcCharacterOperationStatus OperationStatus =
		EAcCharacterOperationStatus::Idle;
	UPROPERTY(Transient) FString OperationMessage;
	UPROPERTY(Transient) bool bAdvancementQuarantined = false;
	FAcCharacterVitae Vitae;
	TWeakObjectPtr<UAcCharacterDomain> OwnerDomain;
	uint32 BridgeEpoch = 0;
	uint32 PlayerEpoch = 0;
	uint32 PlayerIid = 0;
};
