#include "AcBridgeToolset.h"
#include "AcBridgeToolsetInternal.h"

#include "AcBridgeSubsystem.h"
#include "AcPreWorldDomain.h"
#include "AcPreWorldModel.h"
#include "AcCharacterDomain.h"
#include "AcCharacterModel.h"
#include "AcHousingDomain.h"
#include "AcHousingModel.h"
#include "ac_bridge_protocol.h"

#include "Engine/World.h"

using AcBridgeToolsetPrivate::RaiseError;
using AcBridgeToolsetPrivate::GetMirrorSubsystem;

FString UAcBridgeToolset::ControlPreWorld(
	const FString& Action, const FString& CharacterGid,
	bool bConfirm)
{
	UAcBridgeSubsystem* Subsystem = GetMirrorSubsystem();
	UAcPreWorldDomain* Domain = Subsystem != nullptr
		? Subsystem->GetPreWorldDomain() : nullptr;
	UAcPreWorldModel* Model = Domain != nullptr
		? Domain->GetModel() : nullptr;
	if (Domain == nullptr || Model == nullptr)
	{
		RaiseError(TEXT("pre-world domain is not available."));
		return TEXT("ERROR: pre-world domain unavailable");
	}

	bool bAccepted = Action == TEXT("status");
	if (Action == TEXT("select"))
	{
		const uint64 Parsed = CharacterGid.StartsWith(
			TEXT("0x"), ESearchCase::IgnoreCase)
			? static_cast<uint64>(
				FParse::HexNumber(*CharacterGid.Mid(2)))
			: static_cast<uint64>(FCString::Atoi64(*CharacterGid));
		bAccepted = Parsed > 0u && Parsed <= MAX_uint32 &&
			Model->SelectCharacter(static_cast<int64>(Parsed));
	}
	else if (Action == TEXT("enter"))
	{
		bAccepted = Model->EnterSelectedCharacter();
	}
	else if (Action == TEXT("quit"))
	{
		if (!bConfirm)
		{
			RaiseError(TEXT("pre-world quit requires bConfirm=true."));
			return TEXT("ERROR: quit requires confirmation");
		}
		bAccepted = Model->QuitFromRoster();
	}
	else if (Action == TEXT("begin_create"))
	{
		bAccepted = Model->BeginCharacterCreation();
	}
	else if (Action == TEXT("randomize_create"))
	{
		bAccepted = Model->RandomizeCharacterCreation();
	}
	else if (Action == TEXT("cancel_create"))
	{
		bAccepted = Model->CancelCharacterCreation();
	}
	else if (Action == TEXT("decrease_skill"))
	{
		// The given skill (else the first that can go lower) steps down one level, as its lower button does.
		const AcPreWorldCreationProposal& Proposal = Domain->GetPresentedCreation();
		int32 Index = FCString::Atoi(*CharacterGid);
		if (!Domain->CanStepCreation(EAcPreWorldCreationField::Skill, Index, -1))
		{
			Index = INDEX_NONE;
			for (uint32 Candidate = 0u; Candidate < Proposal.skill_count && Index == INDEX_NONE; ++Candidate)
			{
				if (Domain->CanStepCreation(EAcPreWorldCreationField::Skill, static_cast<int32>(Candidate), -1))
				{
					Index = static_cast<int32>(Candidate);
				}
			}
		}
		bAccepted = Model->HasCreationState() && Index != INDEX_NONE &&
			Domain->StepCreation(EAcPreWorldCreationField::Skill, Index, -1);
	}
	else if (Action == TEXT("decrease_attribute"))
	{
		AcPreWorldCreationProposal Proposal =
			Domain->GetPresentedCreation();
		const int32 Index = FCString::Atoi(*CharacterGid);
		bAccepted =
			Model->HasCreationState() &&
			Index >= 0 && Index < 6 &&
			Proposal.attributes[Index] > 10u;
		if (bAccepted)
		{
			Proposal.attributes[Index] -= 10u;
			bAccepted = Domain->RequestApplyCreation(Proposal);
		}
	}
	else if (Action == TEXT("probe_invalid_proposal"))
	{
		AcPreWorldCreationProposal Proposal =
			Domain->GetPresentedCreation();
		Proposal.flags = 1u;
		bAccepted = Model->HasCreationState() &&
			Domain->RequestApplyCreation(Proposal);
	}
	else if (Action == TEXT("submit_create") ||
			 Action == TEXT("confirm_unused_attributes"))
	{
		if (!bConfirm)
		{
			RaiseError(TEXT(
				"pre-world creation submission requires bConfirm=true."));
			return TEXT("ERROR: creation submission requires confirmation");
		}
		bAccepted = Action == TEXT("submit_create")
			? Domain->RequestSubmitCreation(CharacterGid)
			: Domain->RequestConfirmUnusedAttributes(CharacterGid);
	}
	else if (Action == TEXT("creation_page"))
	{
		bAccepted = Domain->ShowScreenCreationPage(FCString::Atoi(*CharacterGid));
	}
	else if (Action == TEXT("preview_drag") || Action == TEXT("preview_pan"))
	{
		// CharacterGid carries "dx,dy" in the preview's own layout units, as a pointer drag would move.
		FString Horizontal;
		FString Vertical;
		if (!CharacterGid.Split(TEXT(","), &Horizontal, &Vertical))
		{
			Horizontal = CharacterGid;
		}
		bAccepted = Domain->DragScreenPreview(
			FVector2D(FCString::Atof(*Horizontal), FCString::Atof(*Vertical)), Action == TEXT("preview_pan"));
	}
	else if (Action == TEXT("creation_step"))
	{
		// CharacterGid carries "field,direction": the field's EAcPreWorldCreationField ordinal (0 heritage).
		FString Field;
		FString Direction;
		bAccepted = CharacterGid.Split(TEXT(","), &Field, &Direction) &&
			Domain->StepScreenCreationField(FCString::Atoi(*Field), FCString::Atoi(*Direction));
	}
	else if (Action == TEXT("start_area"))
	{
		bAccepted = Domain->ActivateScreenStartArea(FCString::Atoi(*CharacterGid));
	}
	else if (Action == TEXT("click"))
	{
		// CharacterGid carries a creator control's widget name (CreationSkill14Raise, CreationSkill14,
		// CreationSectionTrained/Header): it is clicked as the pointer clicks it.
		bAccepted = Domain->ClickScreenCreationControl(CharacterGid);
	}
	else if (Action == TEXT("skills"))
	{
		return Domain->DescribeScreenCreationSkills();
	}
	else if (Action == TEXT("preview_wheel"))
	{
		bAccepted = Domain->WheelScreenPreview(FCString::Atof(*CharacterGid));
	}
	else if (Action != TEXT("status"))
	{
		RaiseError(
			TEXT("pre-world action must be status, select, enter, quit, ")
			TEXT("begin_create, randomize_create, cancel_create, ")
			TEXT("decrease_skill, decrease_attribute, ")
			TEXT("probe_invalid_proposal, submit_create, ")
			TEXT("confirm_unused_attributes, creation_page, creation_step, ")
			TEXT("start_area, click, skills, preview_drag, preview_pan, or preview_wheel."));
		return TEXT("ERROR: invalid pre-world action");
	}

	const FAcPreWorldCreationCatalogState& Catalog =
		Model->GetCreationCatalog();
	const FAcPreWorldCreationStateState& Creation =
		Model->GetCreationState();
	const FVector2D FrameSize =
		Domain->GetScreenResponsiveFrameSize();
	return FString::Printf(
		TEXT("accepted=%d mode=%d valid=%d stale=%d screen=%d ")
		TEXT("generation=%lld selected=0x%08X roster=%d ")
		TEXT("creation_catalog=%d creation_options=%d ")
		TEXT("creation_state=%d creation_generation=%llu ")
		TEXT("preview_valid=%d preview_actor=%d preview_generation=%llu ")
		TEXT("preview_setup=0x%08X preview_parts=%u attributes=%u/%u ")
		TEXT("skills=%u/%u status=\"%s\" ")
		TEXT("responsive_updates=%llu frame=%.0fx%.0f ")
		TEXT("narration=%llu page=%d focus=\"%s\" preview_camera=%s ")
		TEXT("draft_settled=%d identity_pending=%d"),
		bAccepted ? 1 : 0,
		static_cast<int32>(Model->GetMode()),
		Model->IsValid() ? 1 : 0,
		Model->IsStale() ? 1 : 0,
		Domain->IsScreenPresent() ? 1 : 0,
		static_cast<long long>(Model->GetGeneration()),
		static_cast<uint32>(Model->GetSelectedGid()),
		Model->GetIdentities().Num(),
		Model->HasCreationCatalog() ? 1 : 0,
		Catalog.Options.Num(),
		Model->HasCreationState() ? 1 : 0,
		static_cast<unsigned long long>(Creation.StateGeneration),
		Creation.bPreviewValid ? 1 : 0,
		Domain->IsPreviewPresent() ? 1 : 0,
		static_cast<unsigned long long>(
			Domain->GetAppliedPreviewGeneration()),
		Creation.PreviewSetupId,
		Creation.PreviewPartCount,
		Creation.RemainingAttributeCredits,
		Creation.TotalAttributeCredits,
		Creation.RemainingSkillCredits,
		Creation.TotalSkillCredits,
		*Model->GetStatusMessage(),
		static_cast<unsigned long long>(
			Domain->GetScreenResponsiveUpdateCount()),
		FrameSize.X, FrameSize.Y,
		static_cast<unsigned long long>(
			Domain->GetScreenNarrationCount()),
		Domain->GetScreenCreationPage(),
		*Domain->GetScreenFocusedControlName(),
		*Domain->DescribePreviewCamera(),
		Domain->IsCreationSettled() ? 1 : 0,
		Domain->IsCreationIdentityPending() ? 1 : 0);
}

FString UAcBridgeToolset::ConfigureCharacterSheetPresentation(
	bool bVisible, int32 Tab, const FString& SearchText)
{
	UAcBridgeSubsystem* Subsystem = GetMirrorSubsystem();
	UAcCharacterDomain* Domain = Subsystem != nullptr
		? Subsystem->GetDomain<UAcCharacterDomain>() : nullptr;
	if (Domain == nullptr)
	{
		RaiseError(TEXT("character domain is not available."));
		return TEXT("ERROR: character domain unavailable");
	}
	if (!Domain->ConfigureCharacterSheetDiagnostic(
		bVisible, Tab, SearchText))
	{
		RaiseError(TEXT("character sheet is not ready or tab is invalid."));
		return TEXT("ERROR: character sheet not ready");
	}
	return FString::Printf(
		TEXT("OK: visible=%d tab=%d search=\"%s\""),
		bVisible ? 1 : 0, Tab, *SearchText);
}

FString UAcBridgeToolset::ControlHousing(
	const FString& Action, const FString& PlayerName, bool bValue)
{
	UAcBridgeSubsystem* Subsystem = GetMirrorSubsystem();
	UAcHousingDomain* Domain = Subsystem != nullptr
		? Subsystem->GetHousingDomain() : nullptr;
	UAcHousingModel* Model = Domain != nullptr ? Domain->GetModel() : nullptr;
	if (Domain == nullptr || Model == nullptr)
	{
		RaiseError(TEXT("housing domain is not available."));
		return TEXT("ERROR: housing domain unavailable");
	}

	uint32 NativeAction = AC_HOUSING_ACTION_NONE;
	bool Value = bValue;
	if (Action == TEXT("recall_house")) NativeAction = AC_HOUSING_ACTION_RECALL_HOUSE;
	else if (Action == TEXT("recall_mansion")) NativeAction = AC_HOUSING_ACTION_RECALL_MANSION;
	else if (Action == TEXT("open")) { NativeAction = AC_HOUSING_ACTION_SET_OPEN; Value = true; }
	else if (Action == TEXT("close")) { NativeAction = AC_HOUSING_ACTION_SET_OPEN; Value = false; }
	else if (Action == TEXT("add_guest")) NativeAction = AC_HOUSING_ACTION_ADD_GUEST;
	else if (Action == TEXT("remove_guest")) NativeAction = AC_HOUSING_ACTION_REMOVE_GUEST;
	else if (Action == TEXT("guest_storage")) NativeAction = AC_HOUSING_ACTION_SET_GUEST_STORAGE;
	else if (Action == TEXT("allegiance_guest")) NativeAction = AC_HOUSING_ACTION_SET_ALLEGIANCE_GUEST;
	else if (Action == TEXT("allegiance_storage")) NativeAction = AC_HOUSING_ACTION_SET_ALLEGIANCE_STORAGE;
	else if (Action == TEXT("show_hooks")) { NativeAction = AC_HOUSING_ACTION_SET_HOOKS_VISIBLE; Value = true; }
	else if (Action == TEXT("hide_hooks")) { NativeAction = AC_HOUSING_ACTION_SET_HOOKS_VISIBLE; Value = false; }
	else if (Action == TEXT("boot")) NativeAction = AC_HOUSING_ACTION_BOOT_PLAYER;
	else if (Action == TEXT("boot_all")) NativeAction = AC_HOUSING_ACTION_BOOT_ALL;
	else if (Action != TEXT("status"))
	{
		RaiseError(TEXT("invalid housing action."));
		return TEXT("ERROR: invalid housing action");
	}

	bool bAccepted = Action == TEXT("status");
	FString Reason;
	if (NativeAction != AC_HOUSING_ACTION_NONE)
		bAccepted = Domain->SubmitManagement(NativeAction, Value, PlayerName, Reason);
	return FString::Printf(
		TEXT("accepted=%d valid=%d house=%d access=%d generation=%lld ")
		TEXT("access_generation=%lld open=%d allegiance_guest=%d ")
		TEXT("allegiance_storage=%d guests=%d hook_visibility=%d hook_generation=%lld ")
		TEXT("pending=%d message=\"%s\" reason=\"%s\""),
		bAccepted ? 1 : 0, Model->IsValid() ? 1 : 0,
		Model->HasHouse() ? 1 : 0, Model->IsAccessValid() ? 1 : 0,
		static_cast<long long>(Model->GetGeneration()),
		static_cast<long long>(Model->GetAccessGeneration()),
		Model->IsOpenHouse() ? 1 : 0,
		Model->HasAllegianceGuestAccess() ? 1 : 0,
		Model->HasAllegianceStorageAccess() ? 1 : 0, Model->GetGuests().Num(),
		Model->GetHookVisibility(), static_cast<long long>(Model->GetHookGeneration()),
		Model->IsOperationPending() ? 1 : 0,
		*Model->GetOperationMessage(), *Reason);
}
