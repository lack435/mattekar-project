#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "AcSocialModel.generated.h"

class UAcSocialDomain;

UENUM(BlueprintType)
enum class EAcSocialOperationStatus : uint8
{
	Idle = 0,
	Pending = 1,
	Succeeded = 2,
	Rejected = 3,
	Unavailable = 4,
	Indeterminate = 5,
};

USTRUCT(BlueprintType)
struct FAcFellowshipMemberValue
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Social")
	int64 ObjectId = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Social")
	FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Social")
	int32 Level = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Social")
	int32 XpSharePercent = 0;
	uint32 XpShareWeight = 0;
	uint32 XpShareTotalWeight = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Social")
	int32 CurrentHealth = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Social")
	int32 MaxHealth = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Social")
	int32 CurrentStamina = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Social")
	int32 MaxStamina = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Social")
	int32 CurrentMana = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Social")
	int32 MaxMana = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Social")
	bool bLeader = false;
};

USTRUCT(BlueprintType)
struct FAcAllegianceMemberValue
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Social") int64 ObjectId = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Social") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Social") FString Title;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Social") int32 Rank = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Social") int32 Level = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Social") int32 XpProduced = 0;
	uint32 Gender = 0;
	uint32 Heritage = 0;
	bool bOnline = false;
};

USTRUCT(BlueprintType)
struct FAcFriendValue
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Social") int64 ObjectId = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Social") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Social") bool bOnline = false;
};

USTRUCT(BlueprintType)
struct FAcSquelchValue
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Social") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Social") bool bAccount = false;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnAcSocialChanged);

/** Immutable Blueprint-facing projection of ADR 0034 Social state. */
UCLASS(BlueprintType)
class ACBRIDGE_API UAcSocialModel : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	int32 GetSocialModelVersion() const { return 6; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	bool IsConnected() const { return bConnected; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	bool IsValid() const { return bValid; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	bool IsInFellowship() const { return bFellowshipPresent; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	FString GetFellowshipName() const { return FellowshipName; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	int64 GetGeneration() const { return Generation; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	int64 GetPlayerObjectId() const { return PlayerObjectId; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	int64 GetLeaderObjectId() const { return LeaderObjectId; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	bool IsLeader() const { return bIsLeader; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	bool IsFellowshipOpen() const { return bFellowshipOpen; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	bool IsSharingExperience() const { return bShareXp; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	TArray<FAcFellowshipMemberValue> GetFellowshipMembers() const
	{
		return FellowshipMembers;
	}
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	bool HasPendingFellowshipInvite() const { return bInvitePending; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	FString GetPendingFellowshipInviter() const { return PendingInviterName; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	bool IsAllegianceValid() const { return bAllegianceValid; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	bool IsInAllegiance() const { return bAllegiancePresent; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	FString GetAllegianceName() const { return AllegianceName; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	FString GetAllegianceTitle() const { return AllegianceTitle; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	int32 GetAllegianceRank() const { return AllegianceRank; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	int64 GetAllegianceGeneration() const { return AllegianceGeneration; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	int32 GetTotalFollowers() const { return TotalFollowers; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	int64 GetPatronObjectId() const { return PatronObjectId; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	FAcAllegianceMemberValue GetPatron() const { return Patron; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	int64 GetMonarchObjectId() const { return MonarchObjectId; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	FAcAllegianceMemberValue GetMonarch() const { return Monarch; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	int32 GetMonarchFollowers() const { return MonarchFollowers; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	int32 GetPlayerXpProduced() const { return PlayerXpProduced; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	TArray<FAcAllegianceMemberValue> GetVassals() const { return Vassals; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	bool HasPendingAllegianceInvite() const { return bAllegianceInvitePending; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	FString GetPendingAllegianceSwearer() const { return PendingSwearerName; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	bool CanSwearAllegiance() const;
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	bool CanSwearAllegianceTo(int64 ObjectId) const;
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	bool CanBreakAllegiance() const;
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	bool CanKickVassal(int64 ObjectId) const;
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	bool AreFriendsValid() const { return bFriendsValid; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	int64 GetFriendsGeneration() const { return FriendsGeneration; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	TArray<FAcFriendValue> GetFriends() const { return Friends; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	bool CanAddFriend(const FString& Name) const;
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	bool CanRemoveFriend(int64 ObjectId) const;
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	bool CanSendTellToFriend(int64 ObjectId) const;
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	bool IsSquelchValid() const { return bSquelchValid; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	int64 GetSquelchGeneration() const { return SquelchGeneration; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	TArray<FAcSquelchValue> GetSquelches() const { return Squelches; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	bool CanSquelchName(const FString& Name) const;
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	bool CanRemoveSquelch(const FString& Name) const;
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	FString GetStatusMessage() const { return StatusMessage; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	bool CanCreateFellowship() const { return bCanCreate; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	bool CanRecruit() const { return bCanRecruit; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	bool CanQuit() const { return bCanQuit; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	bool CanDisband() const { return bCanDisband; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	bool CanChangeOpenness() const { return bCanChangeOpenness; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	bool CanDismissFellow(int64 ObjectId) const;
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	bool CanAssignLeader(int64 ObjectId) const;
	bool IsFellowshipLocked() const { return bFellowshipLocked; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	EAcSocialOperationStatus GetOperationStatus() const { return OperationStatus; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Social")
	bool IsOperationPending() const { return OperationStatus == EAcSocialOperationStatus::Pending; }

	UFUNCTION(BlueprintCallable, Category = "Mattekar|Social")
	bool CreateFellowship(const FString& Name, bool bShareExperience);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Social")
	bool RecruitFellow(int64 ObjectId);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Social")
	bool DismissFellow(int64 ObjectId);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Social")
	bool AssignLeader(int64 ObjectId);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Social")
	bool SetFellowshipOpen(bool bOpen);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Social")
	bool QuitFellowship();
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Social")
	bool DisbandFellowship();
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Social")
	bool RespondToFellowshipInvite(bool bAccept);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Social")
	bool SwearAllegiance(int64 ObjectId);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Social")
	bool BreakAllegiance();
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Social")
	bool KickVassal(int64 ObjectId);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Social")
	bool RespondToAllegianceInvite(bool bAccept);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Social")
	bool AddFriend(const FString& Name, int64 SelectedObjectId = 0);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Social")
	bool RemoveFriend(int64 ObjectId);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Social")
	bool SendTellToFriend(int64 ObjectId);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Social")
	bool SquelchCharacter(const FString& Name);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Social")
	bool SquelchAccount(const FString& Name);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Social")
	bool RemoveSquelch(const FString& Name);

	UPROPERTY(BlueprintAssignable, Category = "Mattekar|Social")
	FOnAcSocialChanged OnSocialChanged;

private:
	friend class UAcSocialDomain;
	friend struct FAcUiModelTestAccess;

	void ReplaceSnapshot(
		uint32 InBridgeEpoch, uint32 InPlayerEpoch,
		uint64 InGeneration, uint32 InPlayerIid,
		uint32 InLeaderIid, uint32 InFellowshipFlags,
		bool bInFellowshipPresent, const FString& InFellowshipName,
		bool bInInvitePending, uint32 InInviteContext,
		const FString& InInviterName,
		TArray<FAcFellowshipMemberValue>&& InMembers);
	void SetTransportState(
		bool bInConnected, const FString& InMessage);
	void SetFellowshipUnavailable(const FString& InMessage);
	void SetAllegianceUnavailable(const FString& InMessage);
	void SetFriendsUnavailable(const FString& InMessage);
	void SetSquelchUnavailable(const FString& InMessage);
	void SetFamilyStatus(const FString& InMessage);
	void RefreshEligibility();
	void ReplaceAllegianceSnapshot(
		uint32 InBridgeEpoch, uint32 InPlayerEpoch, uint64 InGeneration,
		uint32 InPlayerIid, uint32 InRank, uint32 InTotalMembers,
		uint32 InTotalFollowers, uint32 InMonarchIid, uint32 InPatronIid,
		bool bInPresent, const FString& InName,
		const FAcAllegianceMemberValue& InSelf,
		const FAcAllegianceMemberValue& InMonarch,
		const FAcAllegianceMemberValue& InPatron,
		bool bInInvitePending, uint32 InInviteContext,
		const FString& InSwearerName,
		TArray<FAcAllegianceMemberValue>&& InVassals);
	void ReplaceFriendsSnapshot(
		uint32 InBridgeEpoch, uint32 InPlayerEpoch, uint64 InGeneration,
		uint32 InPlayerIid, TArray<FAcFriendValue>&& InFriends);
	void ReplaceSquelchSnapshot(
		uint32 InBridgeEpoch, uint32 InPlayerEpoch, uint64 InGeneration,
		uint32 InPlayerIid, TArray<FAcSquelchValue>&& InEntries);
	void SetOperationState(
		EAcSocialOperationStatus InStatus, const FString& InMessage);

	UPROPERTY(Transient) bool bConnected = false;
	UPROPERTY(Transient) bool bValid = false;
	UPROPERTY(Transient) bool bFellowshipPresent = false;
	UPROPERTY(Transient) bool bFellowshipOpen = false;
	UPROPERTY(Transient) bool bFellowshipLocked = false;
	UPROPERTY(Transient) bool bShareXp = false;
	UPROPERTY(Transient) bool bIsLeader = false;
	UPROPERTY(Transient) bool bInvitePending = false;
	UPROPERTY(Transient) bool bAllegianceValid = false;
	UPROPERTY(Transient) bool bAllegiancePresent = false;
	UPROPERTY(Transient) bool bAllegianceInvitePending = false;
	UPROPERTY(Transient) bool bFriendsValid = false;
	UPROPERTY(Transient) bool bSquelchValid = false;
	UPROPERTY(Transient) bool bCanCreate = false;
	UPROPERTY(Transient) bool bCanRecruit = false;
	UPROPERTY(Transient) bool bCanQuit = false;
	UPROPERTY(Transient) bool bCanDisband = false;
	UPROPERTY(Transient) bool bCanChangeOpenness = false;
	UPROPERTY(Transient) int64 Generation = 0;
	UPROPERTY(Transient) int64 PlayerObjectId = 0;
	UPROPERTY(Transient) int64 LeaderObjectId = 0;
	UPROPERTY(Transient) int64 AllegianceGeneration = 0;
	UPROPERTY(Transient) int64 FriendsGeneration = 0;
	UPROPERTY(Transient) int64 SquelchGeneration = 0;
	UPROPERTY(Transient) int64 MonarchObjectId = 0;
	UPROPERTY(Transient) int64 PatronObjectId = 0;
	UPROPERTY(Transient) int32 AllegianceRank = 0;
	UPROPERTY(Transient) int32 TotalFollowers = 0;
	UPROPERTY(Transient) int32 MonarchFollowers = 0;
	UPROPERTY(Transient) int32 PlayerXpProduced = 0;
	UPROPERTY(Transient) FString FellowshipName;
	UPROPERTY(Transient) FString AllegianceName;
	UPROPERTY(Transient) FString AllegianceTitle;
	UPROPERTY(Transient) FString PendingSwearerName;
	UPROPERTY(Transient) FString PendingInviterName;
	UPROPERTY(Transient) FString StatusMessage;
	UPROPERTY(Transient) TArray<FAcFellowshipMemberValue> FellowshipMembers;
	UPROPERTY(Transient) FAcAllegianceMemberValue Monarch;
	UPROPERTY(Transient) FAcAllegianceMemberValue Patron;
	UPROPERTY(Transient) TArray<FAcAllegianceMemberValue> Vassals;
	UPROPERTY(Transient) TArray<FAcFriendValue> Friends;
	UPROPERTY(Transient) TArray<FAcSquelchValue> Squelches;
	UPROPERTY(Transient) EAcSocialOperationStatus OperationStatus =
		EAcSocialOperationStatus::Idle;
	TWeakObjectPtr<UAcSocialDomain> OwnerDomain;
	uint32 BridgeEpoch = 0u;
	uint32 PlayerEpoch = 0u;
	uint32 PendingInviteContext = 0u;
	uint32 PendingAllegianceInviteContext = 0u;
};
