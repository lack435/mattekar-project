#pragma once

#include "AcNativeHousingChatReply.h"
#include "AcNativeHousingState.h"
#include "Containers/Map.h"

namespace AcCore
{
	class FShadowState;
	struct FInboundMessage;
	struct FPlayerMovementSnapshot;
	class FPlayerMovement;
}

// Bound to one native login. The session holds UpdateMutex for these operations.
class FAcNativeHousing final
{
public:
	bool CopyProfile(const AcCore::FShadowState& World, uint32& InOutRevision, FAcNativeHousingProfile& Out) const;
	bool CopyState(const AcCore::FShadowState& World, uint32& InOutRevision, FAcNativeHousingState& Out) const;
	bool CopyAccess(uint32 PlayerId, uint32& InOutRevision, FAcNativeHousingAccess& Out) const;
	bool TakeInitialOwnershipQuery();
	bool TakeAccessRefresh(double Now);
	/** Read the guest list again no later than At, while a property is known (a typed `@house` action, #5904). */
	void ScheduleAccessRead(double At);
	/** The player asked for the guest list (`@house guest list`): a chat reply is theirs to read. */
	void NoteTypedAccessRead(double Now);
	/** Reads a server line in the default chat color. True when it answers only our own read, so chat leaves it out. */
	bool ObserveChatLine(const std::string& Line, double Now);
	void ExpectUse(uint32 ObjectId, double Deadline);
	void Dismiss(uint32 MarkerId);
	void Observe(const AcCore::FShadowState& World, const AcCore::FInboundMessage& Message, double Now);
	uint32 Tick(const AcCore::FShadowState& World, AcCore::FPlayerMovement& Player,
		const AcCore::FPlayerMovementSnapshot& Movement, double Now);
	bool IsBusy() const { return bQueued || Pending.has_value() || Management.has_value() || Result.has_value(); }
	void SetQueued(bool bInQueued) { bQueued = bInQueued; }
	bool BeginPayment(const AcCore::FShadowState& World, const FAcNativeHousingPayment& Payment, double Now);
	void FinishPayment(uint32 State, uint32 Error);
	bool BeginManagement(const FAcNativeHousingManagement& Request, uint32 PlayerId);
	/** What the pending change sends: itself, and on a server that lists guests in chat the entries it leaves behind. */
	TArray<FAcNativeHousingManagement> GetManagementSteps() const;
	bool HasManagementRequest(uint64 RequestId) const;
	void MarkManagementDispatched(double Now);
	void FinishManagement(uint32 State, uint32 Error);
	bool TakeResult(uint64 RequestId, FAcNativeHousingResult& Out);

private:
	void ObserveProfile(const AcCore::FHouseProfile& Profile, uint32 PlayerId, double Now);
	void ObserveOwnership(const std::optional<AcCore::FHouseData>& House, double Now);
	void ObserveAccess(const AcCore::FHouseAccessRestrictions& Restrictions, double Now);
	void TakeChatReply(double Now);
	bool ExpireAccessQuery(double Now);
	void UpdateHooks(const AcCore::FShadowState& World, double Now);

	std::optional<FAcNativeHousingPayment> Pending;
	std::optional<FAcNativeHousingManagement> Management;
	std::optional<FAcNativeHousingResult> Result;
	std::optional<AcCore::FHouseProfile> PresentedProfile;
	std::optional<AcCore::FObjectPosition> HousePosition;
	std::optional<AcCore::FHouseAccessRestrictions> Access;
	FAcNativeHousingChatReply ChatReply;
	std::optional<double> AccessRefreshAt;
	// The guest-list read after a typed `@house` action, apart from the Property tab's mutation reads.
	std::optional<double> TypedActionReadAt;
	TMap<uint32, int32> InitialRent;
	double PaymentDeadline = 0.0;
	double ManagementDeadline = 0.0;
	double AccessQueryDeadline = 0.0;
	double AccessRepliesUntrustedUntil = 0.0;
	double TypedAccessReadDeadline = 0.0;
	double NextHookScan = 0.0;
	double MarkerUseDeadline = 0.0;
	uint32 MarkerId = 0;
	uint32 ExpectedUseId = 0;
	uint32 PendingPropertyId = 0;
	uint32 PendingOwnerId = 0;
	uint32 ProfileRevision = 0;
	uint32 StateRevision = 0;
	uint32 HouseGeneration = 0;
	uint32 AccessGeneration = 0;
	uint32 AccessQueryHouseGeneration = 0;
	uint32 ExpiredAccessQueryHouseGeneration = 0;
	uint32 AccessRetries = 0;
	uint64 AccessQueryRequestId = 0;
	uint32 HookVisibility = 0;
	uint32 HookGeneration = 0;
	uint32 RefreshMarkerId = 0;
	uint64 ProfileGeneration = 0;
	int32 HousePurchaseTime = 0;
	bool bActive = false;
	bool bQueued = false;
	bool bInitialOwnershipQuerySent = false;
	bool bAccessFromChat = false;
};
