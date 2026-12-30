#include "AcNativeHousing.h"

#include "AcCore/AcPlayerMovement.h"
#include "AcCore/AcShadowState.h"
#include "Containers/Set.h"
#include "Math/UnrealMathUtility.h"
#include "ac_bridge_protocol.h"

static constexpr double HousingRangeMeters = 9.0;
static constexpr double HousingResponseSeconds = 15.0;
static constexpr double HousingAccessResponseSeconds = 10.0;
static constexpr double HousingAccessReplyGraceSeconds = 60.0;
static constexpr uint32 HouseMinimumLevelError = 1160;

bool FAcNativeHousing::CopyProfile(const AcCore::FShadowState& World, uint32& InOutRevision,
	FAcNativeHousingProfile& Out) const
{
	if (ProfileRevision == InOutRevision || !PresentedProfile)
	{
		return false;
	}
	Out = {*PresentedProfile, World.GetPlayerId(), ProfileGeneration, bActive};
	InOutRevision = ProfileRevision;
	return true;
}

bool FAcNativeHousing::CopyState(const AcCore::FShadowState& World, uint32& InOutRevision,
	FAcNativeHousingState& Out) const
{
	const AcCore::FShadowHousing& Housing = World.GetHousing();
	if (StateRevision == InOutRevision || !Housing.OwnershipSource.Opcode)
	{
		return false;
	}
	Out = {Housing.Data, World.GetPlayerId(), HouseGeneration, HookVisibility, HookGeneration};
	InOutRevision = StateRevision;
	return true;
}

bool FAcNativeHousing::CopyAccess(uint32 PlayerId, uint32& InOutRevision, FAcNativeHousingAccess& Out) const
{
	if (AccessGeneration == InOutRevision)
	{
		return false;
	}
	Out = {Access, PlayerId, AccessGeneration};
	InOutRevision = AccessGeneration;
	return true;
}

bool FAcNativeHousing::TakeInitialOwnershipQuery()
{
	if (HouseGeneration || bInitialOwnershipQuerySent)
	{
		return false;
	}
	bInitialOwnershipQuerySent = true;
	return true;
}

bool FAcNativeHousing::TakeAccessRefresh(double Now)
{
	ExpireAccessQuery(Now);
	const bool bRepliesUntrusted = Now < AccessRepliesUntrustedUntil;
	// A typed action's read keeps its own time: finishing a Property-tab change clears AccessRefreshAt, and an
	// earlier Property-tab read must not take a later typed read with it (#5904). A read clears what was due.
	const bool bRefreshDue = AccessRefreshAt && Now >= *AccessRefreshAt;
	const bool bTypedDue = TypedActionReadAt && Now >= *TypedActionReadAt;
	if (!HousePosition || !(bRefreshDue || bTypedDue) || AccessQueryHouseGeneration ||
		(bRepliesUntrusted && ExpiredAccessQueryHouseGeneration != HouseGeneration))
	{
		return false;
	}
	if (bRefreshDue)
	{
		AccessRefreshAt.reset();
	}
	if (bTypedDue)
	{
		TypedActionReadAt.reset();
	}
	AccessQueryHouseGeneration = HouseGeneration;
	AccessQueryDeadline = Now + HousingAccessResponseSeconds;
	AccessQueryRequestId = !bRepliesUntrusted && Management && ManagementDeadline ? Management->RequestId : 0;
	return true;
}

void FAcNativeHousing::ScheduleAccessRead(double At)
{
	if (HousePosition && (!TypedActionReadAt || *TypedActionReadAt > At))
	{
		TypedActionReadAt = At;
	}
}

void FAcNativeHousing::NoteTypedAccessRead(double Now)
{
	TypedAccessReadDeadline = Now + HousingAccessResponseSeconds;
}

bool FAcNativeHousing::ExpireAccessQuery(double Now)
{
	if (!AccessQueryHouseGeneration || Now < AccessQueryDeadline)
	{
		return false;
	}
	// HAR carries no request or property ID. Allow same-house reads during recovery,
	// but keep potentially late replies out of mutation reconciliation.
	AccessRepliesUntrustedUntil = Now + HousingAccessReplyGraceSeconds;
	ExpiredAccessQueryHouseGeneration = AccessQueryHouseGeneration;
	AccessQueryHouseGeneration = 0;
	AccessQueryRequestId = 0;
	// A server that has never answered with this house's list is not asked again.
	if (HousePosition && Access)
	{
		AccessRefreshAt = Now;
	}
	return true;
}

void FAcNativeHousing::ObserveOwnership(const std::optional<AcCore::FHouseData>& House, double Now)
{
	const bool bSameHouse = House && HousePosition && House->PurchaseTime == HousePurchaseTime &&
		House->Position.CellId == HousePosition->CellId &&
		House->Position.Origin.X == HousePosition->Origin.X &&
		House->Position.Origin.Y == HousePosition->Origin.Y &&
		House->Position.Origin.Z == HousePosition->Origin.Z;
	if (HouseGeneration && (bSameHouse || (!House && !HousePosition)))
	{
		return;
	}
	if (Management)
	{
		const bool bAbandoned = ManagementDeadline && Management->Action == AcCore::EHousingActionType::AbandonHouse &&
			HousePosition && !House;
		FinishManagement(bAbandoned ? AC_HOUSING_ACTION_STATE_SUCCEEDED : AC_HOUSING_ACTION_STATE_FAILED,
			bAbandoned ? AC_HOUSING_ACTION_ERROR_NONE : AC_HOUSING_ACTION_ERROR_STALE_PROFILE);
	}
	++HouseGeneration;
	Access.reset();
	ChatReply.Reset();
	TypedAccessReadDeadline = 0.0;
	++AccessGeneration;
	HookVisibility = AC_HOUSING_HOOK_VISIBILITY_UNKNOWN;
	++HookGeneration;
	NextHookScan = 0.0;
	if (House)
	{
		HousePurchaseTime = House->PurchaseTime;
		HousePosition = House->Position;
		AccessRefreshAt = Now;
	}
	else
	{
		HousePosition.reset();
		AccessRefreshAt.reset();
	}
}

void FAcNativeHousing::ExpectUse(uint32 ObjectId, double Deadline)
{
	ExpectedUseId = ObjectId;
	MarkerUseDeadline = Deadline;
}

void FAcNativeHousing::Dismiss(uint32 InMarkerId)
{
	if (bActive && MarkerId == InMarkerId)
	{
		bActive = false;
		if (ExpectedUseId == MarkerId)
		{
			ExpectedUseId = 0;
		}
		++ProfileRevision;
	}
}

uint32 FAcNativeHousing::Tick(const AcCore::FShadowState& World, AcCore::FPlayerMovement& Player,
	const AcCore::FPlayerMovementSnapshot& Movement, double Now)
{
	if (bActive && !Player.IsWithinObjectRange(World, Movement, MarkerId, HousingRangeMeters))
	{
		Dismiss(MarkerId);
	}
	if (Pending && Now >= PaymentDeadline)
	{
		FinishPayment(AC_HOUSING_ACTION_STATE_INDETERMINATE, AC_HOUSING_ACTION_ERROR_TIMEOUT);
	}
	if (ManagementDeadline && Now >= ManagementDeadline)
	{
		FinishManagement(AC_HOUSING_ACTION_STATE_INDETERMINATE, AC_HOUSING_ACTION_ERROR_TIMEOUT);
	}
	TakeChatReply(Now);
	UpdateHooks(World, Now);
	const uint32 Refresh = RefreshMarkerId;
	RefreshMarkerId = 0;
	return bActive && MarkerId == Refresh ? Refresh : 0;
}

void FAcNativeHousing::ObserveProfile(const AcCore::FHouseProfile& Profile, uint32 PlayerId, double Now)
{
	if (!Profile.MarkerId || !Profile.PropertyId)
	{
		return;
	}
	const bool bFromUse = Profile.MarkerId == ExpectedUseId && Now <= MarkerUseDeadline;
	if (bFromUse || Profile.MarkerId == MarkerId)
	{
		bActive |= bFromUse;
		MarkerId = Profile.MarkerId;
		PresentedProfile = Profile;
		++ProfileRevision;
		++ProfileGeneration;
		if (bFromUse)
		{
			ExpectedUseId = 0;
		}
	}
	// A delayed payment response can settle its request after the viewer closed or changed markers.
	if (!Pending || Pending->MarkerId != Profile.MarkerId || PendingPropertyId != Profile.PropertyId)
	{
		return;
	}
	bool bReconciled = Pending->Action == AC_HOUSING_ACTION_BUY && Profile.OwnerId == PlayerId;
	if (Pending->Action == AC_HOUSING_ACTION_MAINTENANCE && Profile.OwnerId == PendingOwnerId)
	{
		for (const AcCore::FHousePayment& After : Profile.Rent)
		{
			const int32* Before = InitialRent.Find(After.WeenieClassId);
			bReconciled |= Before && After.Paid > *Before;
		}
	}
	if (bReconciled)
	{
		FinishPayment(AC_HOUSING_ACTION_STATE_SUCCEEDED, AC_HOUSING_ACTION_ERROR_NONE);
	}
}

void FAcNativeHousing::Observe(const AcCore::FShadowState& World, const AcCore::FInboundMessage& Message, double Now)
{
	const uint32 PlayerId = World.GetPlayerId();
	if (!PlayerId || Message.ObjectId != PlayerId)
	{
		return;
	}
	const AcCore::FShadowHousing& Housing = World.GetHousing();
	bool bRefused = false;
	if (const AcCore::FHousingEvent* Event = std::get_if<AcCore::FHousingEvent>(&Message.Payload))
	{
		using AcCore::EHousingEventType;
		switch (Event->Type)
		{
		case EHousingEventType::HouseProfile:
			if (Housing.Profile)
			{
				ObserveProfile(*Housing.Profile, PlayerId, Now);
			}
			break;
		case EHousingEventType::HouseData:
		case EHousingEventType::HouseStatus:
			ObserveOwnership(Housing.Data, Now);
			++StateRevision;
			break;
		case EHousingEventType::UpdateRentTime:
		case EHousingEventType::UpdateRentPayment:
			++StateRevision;
			break;
		case EHousingEventType::UpdateHouseAccessRestrictions:
			if (Housing.Access)
			{
				bAccessFromChat = false;
				ObserveAccess(*Housing.Access, Now);
			}
			break;
		case EHousingEventType::HouseTransaction:
			bRefused = true;
			break;
		default:
			break;
		}
	}
	if (const AcCore::FCommunicationEvent* Event = std::get_if<AcCore::FCommunicationEvent>(&Message.Payload))
	{
		const AcCore::FCommunicationError* Error = std::get_if<AcCore::FCommunicationError>(&Event->Payload);
		bRefused = Error && Error->ErrorCode == HouseMinimumLevelError;
		constexpr uint32 NotInAllegiance = 0x0414;
		if (Error && Error->ErrorCode == NotInAllegiance && Management && ManagementDeadline &&
			(Management->Action == AcCore::EHousingActionType::SetAllegianceGuest ||
				Management->Action == AcCore::EHousingActionType::SetAllegianceStorage))
		{
			FinishManagement(AC_HOUSING_ACTION_STATE_FAILED, AC_HOUSING_ACTION_ERROR_NATIVE_FAILED);
		}
	}
	if (Pending && bRefused)
	{
		RefreshMarkerId = Pending->MarkerId;
		FinishPayment(AC_HOUSING_ACTION_STATE_FAILED, AC_HOUSING_ACTION_ERROR_NATIVE_FAILED);
	}
}

bool FAcNativeHousing::BeginPayment(const AcCore::FShadowState& World, const FAcNativeHousingPayment& Payment,
	double Now)
{
	bQueued = false;
	Pending = Payment;
	const std::optional<AcCore::FHouseProfile>& Profile = PresentedProfile;
	if (Payment.PlayerId != World.GetPlayerId() || Payment.ProfileGeneration != ProfileGeneration)
	{
		FinishPayment(AC_HOUSING_ACTION_STATE_FAILED, AC_HOUSING_ACTION_ERROR_STALE_PROFILE);
		return false;
	}
	if (!bActive || !Profile || Profile->MarkerId != Payment.MarkerId)
	{
		FinishPayment(AC_HOUSING_ACTION_STATE_FAILED, AC_HOUSING_ACTION_ERROR_PROFILE_UNAVAILABLE);
		return false;
	}
	const bool bBuy = Payment.Action == AC_HOUSING_ACTION_BUY && !Profile->OwnerId &&
		(Profile->HouseType == 4 || Payment.bConfirmed);
	const bool bRent = Payment.Action == AC_HOUSING_ACTION_MAINTENANCE && Profile->OwnerId &&
		(Profile->OwnerId == Payment.PlayerId || Payment.bConfirmed);
	if ((!bBuy && !bRent) || Payment.Items.IsEmpty())
	{
		FinishPayment(AC_HOUSING_ACTION_STATE_FAILED, AC_HOUSING_ACTION_ERROR_INVALID_REQUEST);
		return false;
	}
	TSet<uint32> Seen;
	for (uint32 Id : Payment.Items)
	{
		const auto Item = World.GetItems().find(Id);
		if (Item == World.GetItems().end() || Item->second.bWielded || !World.IsItemOwned(Id) || Seen.Contains(Id))
		{
			FinishPayment(AC_HOUSING_ACTION_STATE_FAILED, AC_HOUSING_ACTION_ERROR_ITEM_NOT_FOUND);
			return false;
		}
		Seen.Add(Id);
	}
	PendingPropertyId = Profile->PropertyId;
	PendingOwnerId = Profile->OwnerId;
	if (bRent)
	{
		for (const AcCore::FHousePayment& Row : Profile->Rent)
		{
			int32& Paid = InitialRent.FindOrAdd(Row.WeenieClassId);
			Paid = FMath::Max(Paid, Row.Paid);
		}
	}
	PaymentDeadline = Now + HousingResponseSeconds;
	return true;
}

void FAcNativeHousing::FinishPayment(uint32 State, uint32 Error)
{
	if (Pending)
	{
		Result = FAcNativeHousingResult{Pending->RequestId, State, Error};
		Pending.reset();
		InitialRent.Reset();
	}
}

bool FAcNativeHousing::TakeResult(uint64 RequestId, FAcNativeHousingResult& Out)
{
	if (!Result || Result->RequestId != RequestId)
	{
		return false;
	}
	Out = *Result;
	Result.reset();
	return true;
}
