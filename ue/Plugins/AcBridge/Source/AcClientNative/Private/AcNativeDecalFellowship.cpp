#include "AcNativeSessionWorker.h"

#include "AcCore/AcCommunicationEvents.h"
#include "AcCore/AcSocialActions.h"
#include "Misc/ScopeLock.h"
#include "AcNativeDecalChannel.h"

AcDecal::EResult FAcNativeSessionWorker::SendDecalFellowship(const AcDecal::FRequest& Request)
{
	using AcDecal::EAction;
	using AcDecal::EResult;
	using AcCore::ESocialActionType;
	if (Request.Second || Request.Third || Request.ConfirmationRecord || Request.Quantity || Request.AutoStack)
	{
		return EResult::InvalidArgument;
	}
	AcCore::FSocialAction Action{};
	switch (Request.Action)
	{
	case EAction::FellowshipRecruit:
	{
		FScopeLock Lock(&UpdateMutex);
		if (!WorldState.GetObjects().count(Request.First))
		{
			return EResult::Refused; // Retail's IsValidObject guard sends nothing for an unknown IID.
		}
		Action = {ESocialActionType::RecruitFellow, Request.First};
		break;
	}
	case EAction::FellowshipSetOpen:
		if (Request.First > 1)
		{
			return EResult::InvalidArgument;
		}
		Action = {ESocialActionType::SetFellowshipOpen, Request.First};
		break;
	case EAction::FellowshipCreate:
	{
		// VTank's direct create sends the name as given, as the stock event does; the server judges it.
		const FString& Name = Decal->GetRequestText();
		// FindChar would also match the terminator, so look for an embedded NUL in the characters only.
		bool bEmbeddedNul = false;
		for (int32 Index = 0; Index < Name.Len(); ++Index)
		{
			bEmbeddedNul = bEmbeddedNul || Name[Index] == TEXT('\0');
		}
		if (Request.First > 1 || Name.IsEmpty() || bEmbeddedNul)
		{
			return EResult::InvalidArgument;
		}
		const FTCHARToUTF8 NameBytes(*Name);
		Action = {ESocialActionType::CreateFellowship, Request.First, std::string(NameBytes.Get(), NameBytes.Length())};
		break;
	}
	case EAction::FellowshipDismiss:
	case EAction::FellowshipAssignLeader:
	case EAction::SwearAllegiance:
	case EAction::BreakAllegiance:
		// UBHelper checks its own rules first; the server judges the target.
		if (!Request.First)
		{
			return EResult::InvalidArgument;
		}
		Action.Type = Request.Action == EAction::FellowshipDismiss ? ESocialActionType::DismissFellow
			: Request.Action == EAction::FellowshipAssignLeader ? ESocialActionType::AssignFellowshipLeader
			: Request.Action == EAction::SwearAllegiance ? ESocialActionType::SwearAllegiance
			: ESocialActionType::BreakAllegiance;
		Action.Value = Request.First;
		break;
	case EAction::FellowshipQuit:
	case EAction::FellowshipDisband:
		if (Request.First)
		{
			return EResult::InvalidArgument;
		}
		Action = {ESocialActionType::QuitFellowship, Request.Action == EAction::FellowshipDisband ? 1u : 0u};
		break;
	default:
		return EResult::Unsupported;
	}
	// These raw SDK sends do not run the UI's eligibility or leader-handoff planner.
	// Only inbound social events change the roster, leader and openness.
	const uint32 Sequence = LastActionSequence.load() + 1u;
	return SendGameAction(Sequence, AcCore::EncodeSocialAction(Sequence, Action))
		? EResult::Succeeded : EResult::Unavailable;
}

AcDecal::EResult FAcNativeSessionWorker::HandleDecalPlayerOption(const AcDecal::FRequest& Request, double Now,
	uint32& OutValue)
{
	using AcDecal::EResult;
	const bool bSet = Request.Action == AcDecal::EAction::SetPlayerOption;
	if (Request.First >= AC_PLAYER_OPTION_COUNT || Request.Second > (bSet ? 1u : 0u) || Request.Third
		|| Request.ConfirmationRecord || Request.Quantity || Request.AutoStack)
	{
		return EResult::InvalidArgument;
	}
	{
		FScopeLock Lock(&UpdateMutex);
		if (!PlayerState)
		{
			return EResult::Unavailable;
		}
	}
	if (bSet)
	{
		// UBHelper follows its change with CPlayerModule::SaveToServer.
		ApplyPlayerState({FAcNativeOptionEdits{{{Request.First, static_cast<int32>(Request.Second)}}, true}}, Now);
	}
	FScopeLock Lock(&UpdateMutex);
	OutValue = IsPlayerOptionEnabled(Request.First) ? 1u : 0u;
	return EResult::Succeeded;
}

AcDecal::EResult FAcNativeSessionWorker::SendDecalTell(const AcDecal::FRequest& Request, const FString& Line)
{
	using AcDecal::EResult;
	if (!Request.First || Request.Second || Request.Third || Request.ConfirmationRecord || Request.Quantity
		|| Request.AutoStack || Line.IsEmpty())
	{
		return EResult::InvalidArgument;
	}
	const FTCHARToUTF8 Text(*Line);
	const uint32 Sequence = LastActionSequence.load() + 1u;
	return SendGameAction(Sequence, AcCore::EncodeTalkDirect(Sequence, {Text.Get(), static_cast<size_t>(Text.Length())},
		Request.First)) ? EResult::Succeeded : EResult::Unavailable;
}
