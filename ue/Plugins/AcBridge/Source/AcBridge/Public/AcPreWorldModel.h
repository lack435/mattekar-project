#pragma once

#include "CoreMinimal.h"
#include "AcBridgeReaderTypes.h"
#include "UObject/Object.h"
#include "AcPreWorldModel.generated.h"

class UAcPreWorldDomain;

UENUM(BlueprintType)
enum class EAcPreWorldPresentationMode : uint8
{
	Disconnected = 0,
	CharacterList = 1,
	Creating = 2,
	Entering = 3,
	InWorld = 4,
	Unavailable = 5,
};

UENUM(BlueprintType)
enum class EAcPreWorldOperationStatus : uint8
{
	Idle = 0,
	Pending = 1,
	Succeeded = 2,
	Rejected = 3,
	Unavailable = 4,
	Cancelled = 5,
	Indeterminate = 6,
};

USTRUCT(BlueprintType)
struct FAcPreWorldIdentityValue
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|PreWorld")
	int64 Gid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|PreWorld")
	FString RawName;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|PreWorld")
	FString DisplayName;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|PreWorld")
	int32 RosterOrder = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|PreWorld")
	int32 NativeSlot = -1;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|PreWorld")
	int32 GreyedSeconds = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|PreWorld")
	bool bEnterEligible = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|PreWorld")
	bool bDeleteEligible = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|PreWorld")
	bool bSoftDeleted = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|PreWorld")
	bool bDeletedSet = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|PreWorld")
	bool bRestoreEligible = false;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnAcPreWorldChanged);

/** Immutable Blueprint-facing projection of the authoritative pre-world roster. */
UCLASS(BlueprintType)
class ACBRIDGE_API UAcPreWorldModel : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintPure, Category = "Mattekar|PreWorld")
	int32 GetPreWorldModelVersion() const { return 3; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|PreWorld")
	bool IsConnected() const { return bConnected; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|PreWorld")
	bool IsValid() const { return bValid; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|PreWorld")
	bool IsStale() const { return bStale; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|PreWorld")
	EAcPreWorldPresentationMode GetMode() const { return Mode; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|PreWorld")
	int64 GetGeneration() const { return Generation; }
	uint32 GetBridgeEpoch() const { return BridgeEpoch; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|PreWorld")
	int64 GetSelectedGid() const { return SelectedGid; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|PreWorld")
	int32 GetAllowedCharacters() const { return AllowedCharacters; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|PreWorld")
	TArray<FAcPreWorldIdentityValue> GetIdentities() const
	{
		return Identities;
	}
	UFUNCTION(BlueprintPure, Category = "Mattekar|PreWorld")
	EAcPreWorldOperationStatus GetOperationStatus() const
	{
		return OperationStatus;
	}
	/** The request to create the character was refused. A request that got lost or no clear answer is no refusal. */
	bool IsCreationRefusal() const
	{
		return bCreationAnswer && OperationStatus == EAcPreWorldOperationStatus::Rejected;
	}
	UFUNCTION(BlueprintPure, Category = "Mattekar|PreWorld")
	FString GetStatusMessage() const
	{
		return !TransportStatusMessage.IsEmpty()
			? TransportStatusMessage : OperationStatusMessage;
	}
	UFUNCTION(BlueprintPure, Category = "Mattekar|PreWorld")
	bool CanCreate() const { return bCanCreate; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|PreWorld")
	bool CanDelete() const { return bCanDelete; }
	UFUNCTION(BlueprintCallable, Category = "Mattekar|PreWorld")
	bool SelectCharacter(int64 Gid);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|PreWorld")
	bool EnterSelectedCharacter();
	UFUNCTION(BlueprintCallable, Category = "Mattekar|PreWorld")
	bool DeleteCharacterWithExactName(
		int64 Gid, const FString& ConfirmedName);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|PreWorld")
	bool QuitFromRoster();
	UFUNCTION(BlueprintCallable, Category = "Mattekar|PreWorld")
	bool BeginCharacterCreation();
	UFUNCTION(BlueprintCallable, Category = "Mattekar|PreWorld")
	bool RandomizeCharacterCreation();
	UFUNCTION(BlueprintCallable, Category = "Mattekar|PreWorld")
	bool CancelCharacterCreation();
	UFUNCTION(BlueprintPure, Category = "Mattekar|PreWorld")
	bool FindIdentity(int64 Gid, FAcPreWorldIdentityValue& Out) const;
	const FAcPreWorldCreationCatalogState& GetCreationCatalog() const
	{
		return CreationCatalog;
	}
	const FAcPreWorldCreationStateState& GetCreationState() const
	{
		return CreationState;
	}
	bool HasCreationCatalog() const
	{
		return CreationCatalog.bValid && CreationCatalog.bComplete;
	}
	bool HasCreationState() const
	{
		return CreationState.bValid && CreationState.bComplete;
	}

	UPROPERTY(BlueprintAssignable, Category = "Mattekar|PreWorld")
	FOnAcPreWorldChanged OnPreWorldChanged;

private:
	friend class UAcPreWorldDomain;
	/** Automation tests populate the model without a bridge (Private/AcUiModelTestAccess.h). */
	friend struct FAcUiModelTestAccess;

	void ReplaceSnapshot(
		uint32 InBridgeEpoch, uint64 InGeneration, uint32 InMode,
		uint32 InAvailability, uint32 InSelectedGid,
		uint32 InAllowedCharacters, bool bInStale,
		TArray<FAcPreWorldIdentityValue>&& InIdentities);
	void SetTransportState(
		bool bInConnected, EAcPreWorldPresentationMode InMode,
		const FString& InMessage, bool bPreserveRoster);
	void SetOperationState(
		EAcPreWorldOperationStatus InStatus,
		const FString& InMessage, bool bInCreationAnswer = false);
	void ReplaceCreationCatalog(
		FAcPreWorldCreationCatalogState&& InCatalog);
	void ReplaceCreationState(
		FAcPreWorldCreationStateState&& InState);
	void ClearCreationDraft();

	UPROPERTY(Transient) bool bConnected = false;
	UPROPERTY(Transient) bool bValid = false;
	UPROPERTY(Transient) bool bStale = false;
	UPROPERTY(Transient) EAcPreWorldPresentationMode Mode =
		EAcPreWorldPresentationMode::Disconnected;
	UPROPERTY(Transient) int64 Generation = 0;
	UPROPERTY(Transient) int64 SelectedGid = 0;
	UPROPERTY(Transient) int32 AllowedCharacters = 0;
	UPROPERTY(Transient) TArray<FAcPreWorldIdentityValue> Identities;
	UPROPERTY(Transient) EAcPreWorldOperationStatus OperationStatus =
		EAcPreWorldOperationStatus::Idle;
	UPROPERTY(Transient) bool bCreationAnswer = false;
	UPROPERTY(Transient) FString TransportStatusMessage;
	UPROPERTY(Transient) FString OperationStatusMessage;
	UPROPERTY(Transient) bool bCanCreate = false;
	UPROPERTY(Transient) bool bCanDelete = false;
	FAcPreWorldCreationCatalogState CreationCatalog;
	FAcPreWorldCreationStateState CreationState;
	TWeakObjectPtr<UAcPreWorldDomain> OwnerDomain;
	uint32 BridgeEpoch = 0;
	uint32 Availability = 0;
};
