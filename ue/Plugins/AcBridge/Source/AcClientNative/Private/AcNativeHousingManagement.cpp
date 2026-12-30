#include "AcNativeHousing.h"

#include "AcCore/AcObjectUpdate.h"
#include "AcCore/AcShadowState.h"
#include "Misc/CString.h"
#include "ac_bridge_protocol.h"

#include <algorithm>

using AcCore::EHousingActionType;

static constexpr double HousingManagementSeconds = 15.0;
static constexpr uint32 HousingAccessRetries = 3;
static constexpr double HousingHookScanSeconds = 0.125;

static bool ChangesHouseAccess(EHousingActionType Action)
{
	switch (Action)
	{
	case EHousingActionType::SetOpenHouseStatus:
	case EHousingActionType::AddGuest:
	case EHousingActionType::RemoveGuest:
	case EHousingActionType::SetGuestStorage:
	case EHousingActionType::SetAllegianceGuest:
	case EHousingActionType::SetAllegianceStorage:
	case EHousingActionType::RemoveAllGuests:
	case EHousingActionType::RemoveAllStorage:
		return true;
	default:
		return false;
	}
}

static bool IsHouseDispatchOnly(EHousingActionType Action)
{
	return Action == EHousingActionType::RecallHouse || Action == EHousingActionType::RecallMansion ||
		Action == EHousingActionType::BootGuest || Action == EHousingActionType::BootAll;
}

static bool HasHousingTargetName(EHousingActionType Action)
{
	return Action == EHousingActionType::AddGuest || Action == EHousingActionType::RemoveGuest ||
		Action == EHousingActionType::SetGuestStorage || Action == EHousingActionType::BootGuest;
}

static bool DoesHouseAccessMatch(const AcCore::FHouseAccessRestrictions& Access,
	const FAcNativeHousingManagement& Request)
{
	switch (Request.Action)
	{
	case EHousingActionType::SetOpenHouseStatus:
		return ((Access.Bitmask & AC_HOUSING_HAR_OPEN) != 0) == Request.bValue;
	case EHousingActionType::SetAllegianceGuest:
		return ((Access.Bitmask & AC_HOUSING_HAR_ALLEGIANCE_GUEST) != 0) == Request.bValue;
	case EHousingActionType::SetAllegianceStorage:
		return ((Access.Bitmask & AC_HOUSING_HAR_ALLEGIANCE_STORAGE) != 0) == Request.bValue;
	case EHousingActionType::RemoveAllGuests:
		return Access.Guests.empty();
	case EHousingActionType::RemoveAllStorage:
		return std::none_of(Access.Guests.begin(), Access.Guests.end(), [](const AcCore::FHouseGuest& Guest)
		{
			return Guest.StoragePermission != 0;
		});
	case EHousingActionType::AddGuest:
	case EHousingActionType::RemoveGuest:
	case EHousingActionType::SetGuestStorage:
	{
		const std::vector<AcCore::FHouseGuest>::const_iterator Guest = std::find_if(
			Access.Guests.begin(), Access.Guests.end(), [&Request](const AcCore::FHouseGuest& Row)
			{
				return FCStringAnsi::Stricmp(Row.Name.c_str(), Request.Name.c_str()) == 0;
			});
		if (Request.Action == EHousingActionType::SetGuestStorage)
		{
			return Guest != Access.Guests.end() && (Guest->StoragePermission != 0) == Request.bValue;
		}
		return (Guest != Access.Guests.end()) == (Request.Action == EHousingActionType::AddGuest);
	}
	default:
		return false;
	}
}

bool FAcNativeHousing::BeginManagement(const FAcNativeHousingManagement& Request, uint32 PlayerId)
{
	bQueued = false;
	Management = Request;
	const bool bAccessAction = ChangesHouseAccess(Request.Action);
	const bool bHooks = Request.Action == EHousingActionType::SetHooksVisible;
	if (!Request.PlayerId || Request.PlayerId != PlayerId)
	{
		FinishManagement(AC_HOUSING_ACTION_STATE_FAILED, AC_HOUSING_ACTION_ERROR_STALE_EPOCH);
		return false;
	}
	if (!HouseGeneration || Request.HouseGeneration != HouseGeneration ||
		(bAccessAction && (!Access || Request.AccessGeneration != AccessGeneration)) ||
		(bHooks && Request.HookGeneration != HookGeneration))
	{
		FinishManagement(AC_HOUSING_ACTION_STATE_FAILED, AC_HOUSING_ACTION_ERROR_STALE_PROFILE);
		return false;
	}
	if (!HousePosition && Request.Action != EHousingActionType::RecallMansion)
	{
		FinishManagement(AC_HOUSING_ACTION_STATE_FAILED, AC_HOUSING_ACTION_ERROR_PROFILE_UNAVAILABLE);
		return false;
	}
	if ((!bAccessAction && !bHooks && !IsHouseDispatchOnly(Request.Action) &&
			Request.Action != EHousingActionType::AbandonHouse) ||
		HasHousingTargetName(Request.Action) == Request.Name.empty() ||
		Request.Name.size() >= AC_HOUSING_GUEST_NAME_MAX || Request.Name.find('\0') != std::string::npos)
	{
		FinishManagement(AC_HOUSING_ACTION_STATE_FAILED, AC_HOUSING_ACTION_ERROR_INVALID_REQUEST);
		return false;
	}
	return true;
}

bool FAcNativeHousing::HasManagementRequest(uint64 RequestId) const
{
	return Management && Management->RequestId == RequestId;
}

void FAcNativeHousing::MarkManagementDispatched(double Now)
{
	if (!Management)
	{
		return;
	}
	const EHousingActionType Action = Management->Action;
	if (IsHouseDispatchOnly(Action))
	{
		FinishManagement(AC_HOUSING_ACTION_STATE_SUCCEEDED, AC_HOUSING_ACTION_ERROR_NONE);
		return;
	}
	ManagementDeadline = Now + HousingManagementSeconds;
	if (ChangesHouseAccess(Action))
	{
		AccessRetries = 0;
		AccessRefreshAt = Now;
	}
}

void FAcNativeHousing::FinishManagement(uint32 State, uint32 Error)
{
	if (Management)
	{
		if (ChangesHouseAccess(Management->Action))
		{
			AccessRefreshAt.reset();
		}
		Result = FAcNativeHousingResult{Management->RequestId, State, Error};
		Management.reset();
		ManagementDeadline = 0.0;
	}
}

TArray<FAcNativeHousingManagement> FAcNativeHousing::GetManagementSteps() const
{
	TArray<FAcNativeHousingManagement> Steps;
	if (!Management)
	{
		return Steps;
	}
	const EHousingActionType Action = Management->Action;
	const bool bRemovesGuests = Action == EHousingActionType::RemoveGuest || Action == EHousingActionType::RemoveAllGuests;
	if (!bAccessFromChat || !Access || (!bRemovesGuests && Action != EHousingActionType::RemoveAllStorage))
	{
		Steps.Add(*Management);
		return Steps;
	}
	// Classic GDL keeps storage guests on a list of their own, and its clear-all actions leave the names on either list.
	for (const AcCore::FHouseGuest& Guest : Access->Guests)
	{
		if (Action == EHousingActionType::RemoveGuest &&
			FCStringAnsi::Stricmp(Guest.Name.c_str(), Management->Name.c_str()) != 0)
		{
			continue;
		}
		FAcNativeHousingManagement Step = *Management;
		Step.Name = Guest.Name;
		Step.bValue = false;
		if (bRemovesGuests)
		{
			Step.Action = EHousingActionType::RemoveGuest;
			Steps.Add(Step);
		}
		if (Guest.StoragePermission)
		{
			Step.Action = EHousingActionType::SetGuestStorage;
			Steps.Add(Step);
		}
	}
	if (Steps.IsEmpty())
	{
		Steps.Add(*Management);
	}
	return Steps;
}

bool FAcNativeHousing::ObserveChatLine(const std::string& Line, double Now)
{
	const bool bReply = HousePosition && ChatReply.Read(Line, Now);
	const bool bOwnRead = AccessQueryHouseGeneration && Now >= TypedAccessReadDeadline;
	TakeChatReply(Now);
	return bReply && bOwnRead;
}

void FAcNativeHousing::TakeChatReply(double Now)
{
	if (const std::optional<AcCore::FHouseAccessRestrictions> Reply = ChatReply.Take(Now))
	{
		TypedAccessReadDeadline = 0.0;
		bAccessFromChat = true;
		ObserveAccess(*Reply, Now);
	}
}

void FAcNativeHousing::ObserveAccess(const AcCore::FHouseAccessRestrictions& Restrictions, double Now)
{
	if (ExpireAccessQuery(Now))
	{
		return;
	}
	const uint32 QueryHouseGeneration = AccessQueryHouseGeneration;
	const uint64 QueryRequestId = AccessQueryRequestId;
	AccessQueryHouseGeneration = 0;
	AccessQueryRequestId = 0;
	if (!HousePosition || (QueryHouseGeneration && QueryHouseGeneration != HouseGeneration) ||
		(Now < AccessRepliesUntrustedUntil && ExpiredAccessQueryHouseGeneration != HouseGeneration))
	{
		return;
	}
	Access = Restrictions;
	++AccessGeneration;
	if (!Management || QueryRequestId != Management->RequestId)
	{
		return;
	}
	if (DoesHouseAccessMatch(Restrictions, *Management))
	{
		FinishManagement(AC_HOUSING_ACTION_STATE_SUCCEEDED, AC_HOUSING_ACTION_ERROR_NONE);
	}
	else if (AccessRetries < HousingAccessRetries)
	{
		AccessRefreshAt = Now + 0.5 * (1u << AccessRetries);
		++AccessRetries;
	}
	else
	{
		FinishManagement(AC_HOUSING_ACTION_STATE_INDETERMINATE, AC_HOUSING_ACTION_ERROR_TIMEOUT);
	}
}

void FAcNativeHousing::UpdateHooks(const AcCore::FShadowState& World, double Now)
{
	if (!HousePosition || Now < NextHookScan)
	{
		return;
	}
	NextHookScan = Now + HousingHookScanSeconds;
	constexpr uint32 HookNoDrawState = 0x20;
	bool bVisible = false;
	bool bHidden = false;
	for (const auto& [ObjectId, Object] : World.GetObjects())
	{
		const AcCore::FCreateObject& Record = Object.Description;
		if (Record.Weenie.HookType && Record.Weenie.HookItemTypes && Record.Weenie.HouseOwnerId == World.GetPlayerId() &&
			(Record.Physics.Flags & AcCore::PhysicsDescFlags::HasPosition) &&
			(Record.Physics.State & AcCore::ObjectPhysics::Ethereal))
		{
			bVisible |= (Record.Physics.State & HookNoDrawState) == 0;
			bHidden |= (Record.Physics.State & HookNoDrawState) != 0;
		}
	}
	// GDLE hides empty hooks by removing them, where ACE keeps them undrawn. No hook in sight then means
	// hidden once a request to hide them is out, and stays so until one is seen again.
	const bool bHideRequested = Management && ManagementDeadline &&
		Management->Action == EHousingActionType::SetHooksVisible && !Management->bValue;
	const bool bRemoved = bHideRequested || HookVisibility == AC_HOUSING_HOOK_VISIBILITY_HIDDEN;
	const uint32 Visibility = bVisible && bHidden ? AC_HOUSING_HOOK_VISIBILITY_MIXED : bVisible
		? AC_HOUSING_HOOK_VISIBILITY_VISIBLE : bHidden || bRemoved ? AC_HOUSING_HOOK_VISIBILITY_HIDDEN
		: AC_HOUSING_HOOK_VISIBILITY_UNKNOWN;
	if (HookVisibility != Visibility)
	{
		HookVisibility = Visibility;
		++HookGeneration;
		++StateRevision;
	}
	if (Management && ManagementDeadline && Management->Action == EHousingActionType::SetHooksVisible &&
		HookGeneration != Management->HookGeneration && Visibility == (Management->bValue
			? AC_HOUSING_HOOK_VISIBILITY_VISIBLE : AC_HOUSING_HOOK_VISIBILITY_HIDDEN))
	{
		FinishManagement(AC_HOUSING_ACTION_STATE_SUCCEEDED, AC_HOUSING_ACTION_ERROR_NONE);
	}
}
