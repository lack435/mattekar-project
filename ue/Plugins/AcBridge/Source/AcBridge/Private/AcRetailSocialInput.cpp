#include "AcRetailSocialDomain.h"

#include "AcBookCodePage.h"
#include "AcBridgeSubsystem.h"
#include "AcCore/AcSocialActions.h"
#include "AcCore/AcUiDialog.h"
#include "AcCore/AcUiStrings.h"
#include "AcLegacyViewDomain.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailDialogSurface.h"
#include "AcRetailUiDomain.h"
#include "AcRetailWindowSurface.h"
#include "AcSocialDomain.h"
#include "AcSocialRetailLayout.h"
#include "AcUiModel.h"
#include "Blueprint/UserWidget.h"
#include "Engine/World.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"

bool UAcRetailSocialDomain::TryEditName(const FIntPoint& Pixel)
{
	const UAcSocialModel* Model = Subsystem ? Subsystem->GetSocialModel() : nullptr;
	ENameField Field = ENameField::None;
	uint32 Element = 0;
	if (Model && ActiveTab == 1 && !Model->IsInFellowship() && Model->CanCreateFellowship())
	{
		Field = ENameField::Fellowship;
		Element = AcSocialRetail::Fellowship::NameInput;
	}
	else if (Model && ActiveTab == 2 && Model->AreFriendsValid())
	{
		Field = ENameField::Friend;
		Element = AcSocialRetail::Friends::NameInput;
	}
	else if (Model && ActiveTab == 3 && Model->IsSquelchValid())
	{
		Field = ENameField::Squelch;
		Element = AcSocialRetail::Squelch::NameInput;
	}
	FIntRect Rect{0, 0, 0, 0};
	if (!Window || !Surface || !Element || !Window->FindElementRect(Element, Rect) || !Rect.Contains(Pixel))
	{
		FinishNameEdit(true);
		return false;
	}
	if (Field != NameField)
	{
		FinishNameEdit(true);
		NameField = Field;
		NameDraft = NameFor(Field);
		bReplaceName = true;
	}
	Surface->BeginKeyboardEdit();
	return true;
}

bool UAcRetailSocialDomain::EditNameCharacter(TCHAR Character)
{
	if (NameField == ENameField::None)
	{
		return false;
	}
	if (Character >= TEXT(' ') && Character != TEXT('\x7f'))
	{
		if (bReplaceName)
		{
			NameDraft.Reset();
			bReplaceName = false;
		}
		// The DAT text boxes declare a 34-code-unit limit.
		if (NameDraft.Len() < 34)
		{
			NameDraft.AppendChar(Character);
			bFriendNameEdited |= NameField == ENameField::Friend;
		}
	}
	return true;
}

bool UAcRetailSocialDomain::EditNameKey(const FKeyEvent& Event)
{
	if (NameField == ENameField::None)
	{
		return false;
	}
	const FKey Key = Event.GetKey();
	if (Key == EKeys::Enter || Key == EKeys::Tab || Key == EKeys::Escape)
	{
		FinishNameEdit(Key != EKeys::Escape);
	}
	else if (Key == EKeys::BackSpace || Key == EKeys::Delete)
	{
		const int32 PreviousLength = NameDraft.Len();
		if (bReplaceName)
		{
			NameDraft.Reset();
		}
		else if (Key == EKeys::BackSpace && !NameDraft.IsEmpty())
		{
			NameDraft.LeftChopInline(1, EAllowShrinking::No);
		}
		bFriendNameEdited |= NameField == ENameField::Friend && NameDraft.Len() != PreviousLength;
		bReplaceName = false;
	}
	else if (Key == EKeys::A && Event.IsControlDown())
	{
		bReplaceName = true;
	}
	return true;
}

void UAcRetailSocialDomain::FinishNameEdit(bool bCommit)
{
	if (NameField == ENameField::None)
	{
		return;
	}
	if (bCommit)
	{
		NameFor(NameField) = MoveTemp(NameDraft);
	}
	// Returning focus can call this again.
	NameField = ENameField::None;
	NameDraft.Reset();
	bReplaceName = false;
	if (Surface)
	{
		Surface->EndKeyboardEdit();
	}
}

FString& UAcRetailSocialDomain::NameFor(ENameField Field)
{
	switch (Field)
	{
	case ENameField::Fellowship:
		return FellowshipName;
	case ENameField::Squelch:
		return SquelchName;
	default:
		return FriendName;
	}
}

void UAcRetailSocialDomain::HandleAllegianceButton(uint32 ElementId, UAcSocialDomain& Social, UAcSocialModel& Model)
{
	namespace Retail = AcSocialRetail::Allegiance;
	const uint32 Target = Social.GetWorldSelectionIid();
	const bool bNative = Social.UsesNativeSocial();
	if (ElementId == Retail::Swear && Target == SelectedPlayerTarget && Model.CanSwearAllegianceTo(Target))
	{
		if (bNative)
		{
			Model.SwearAllegiance(Target);
			return;
		}
		const UAcUiModel* Selection = Social.GetUiModel();
		const FString Name = Selection ? Selection->GetSelection().Name : FString();
		ShowQuestion(EQuestion::Swear, Target, Name);
	}
	else if (ElementId == Retail::Break && Model.CanBreakAllegiance())
	{
		if (bNative)
		{
			Model.BreakAllegiance();
			return;
		}
		ShowQuestion(EQuestion::Break, Model.GetPatronObjectId(), Model.GetPatron().Name);
	}
	else if (ElementId == Retail::Kick && Model.CanKickVassal(SelectedVassal))
	{
		if (bNative)
		{
			Model.KickVassal(SelectedVassal);
			return;
		}
		const TArray<FAcAllegianceMemberValue> Vassals = Model.GetVassals();
		if (const FAcAllegianceMemberValue* Vassal = Vassals.FindByPredicate(
			[this](const FAcAllegianceMemberValue& Member) { return Member.ObjectId == SelectedVassal; }))
		{
			ShowQuestion(EQuestion::Kick, SelectedVassal, Vassal->Name);
		}
	}
}

void UAcRetailSocialDomain::ShowNativeQuestion(const AcCore::FSocialActionPrompt& Prompt, uint32 Generation)
{
	const FString Name = AcBookCodePage::Decode(Prompt.Name);
	switch (Prompt.Type)
	{
	case AcCore::ESocialConfirmation::Swear:
		ShowQuestion(EQuestion::Swear, 0, Name, Generation);
		break;
	case AcCore::ESocialConfirmation::BreakWithPatron:
		ShowQuestion(EQuestion::Break, 0, Name, Generation);
		break;
	case AcCore::ESocialConfirmation::KickVassal:
		ShowQuestion(EQuestion::Kick, 0, Name, Generation);
		break;
	}
}

void UAcRetailSocialDomain::ShowQuestion(EQuestion Kind, int64 Target, const FString& Name, uint32 Generation)
{
	const char* Label = nullptr;
	const TCHAR* Fallback = nullptr;
	switch (Kind)
	{
	case EQuestion::Swear:
		Label = "ID_Allegiance_SwearConfirmation";
		Fallback = TEXT("Swear allegiance to the selected player?");
		break;
	case EQuestion::Break:
		Label = "ID_Allegiance_BreakConfirmation";
		Fallback = TEXT("Break your allegiance to your patron?");
		break;
	case EQuestion::Kick:
		Label = "ID_Allegiance_KickConfirmation";
		Fallback = TEXT("Kick the selected vassal from your allegiance?");
		break;
	default:
		return;
	}
	Question = Kind;
	QuestionTarget = Target;
	QuestionGeneration = Generation;
	const UAcLegacyViewDomain* Legacy = Subsystem ? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
	const TSharedPtr<const IAcOriginalViewUiAppearance> Appearance = Legacy ? Legacy->GetNativeUiPreviewAppearance() : nullptr;
	QuestionText = Appearance ? Appearance->FormatRetailText(0x10000001u, Label,
		{{AcCore::HashUiStringToken("PLAYER"), Name}}) : FString();
	if (QuestionText.IsEmpty())
	{
		QuestionText = Fallback;
	}
}

void UAcRetailSocialDomain::SyncQuestion(const IAcOriginalViewUiAppearance& Appearance)
{
	if (Question == EQuestion::None)
	{
		return;
	}
	if (!QuestionSurface && Subsystem->GetWorld())
	{
		QuestionSurface = CreateWidget<UAcRetailDialogSurface>(Subsystem->GetWorld(), UAcRetailDialogSurface::StaticClass());
		if (QuestionSurface)
		{
			const TWeakObjectPtr<UAcRetailSocialDomain> Weak(this);
			QuestionSurface->OnClicked = [Weak](uint32 Button)
			{
				if (UAcRetailSocialDomain* Domain = Weak.Get())
				{
					if (Button == AcCore::UiDialogYes || Button == AcCore::UiDialogNo)
					{
						Domain->AnswerQuestion(Button == AcCore::UiDialogYes);
					}
				}
			};
		}
	}
	if (QuestionSurface)
	{
		QuestionSurface->Sync(Subsystem->GetDomain<UAcRetailUiDomain>(), &Appearance, true,
			AcCore::UiConfirmationDialogRoot, QuestionText);
	}
}

void UAcRetailSocialDomain::AnswerQuestion(bool bAccepted)
{
	const EQuestion Answered = Question;
	const int64 Target = QuestionTarget;
	const uint32 Generation = QuestionGeneration;
	ClearQuestion();
	UAcSocialDomain* Social = Subsystem ? Subsystem->GetSocialDomain() : nullptr;
	if (Generation != 0 && Social)
	{
		Social->AnswerNativeAllegiance(Generation, bAccepted && bOpen);
		return;
	}
	UAcSocialModel* Model = Social ? Social->GetModel() : nullptr;
	if (!bAccepted || !bOpen || !Model || Social->UsesNativeSocial())
	{
		return;
	}
	switch (Answered)
	{
	case EQuestion::Swear:
		Model->SwearAllegiance(Target);
		break;
	case EQuestion::Break:
		if (Target == Model->GetPatronObjectId())
		{
			Model->BreakAllegiance();
		}
		break;
	case EQuestion::Kick:
		Model->KickVassal(Target);
		break;
	default:
		break;
	}
}

void UAcRetailSocialDomain::CancelQuestion()
{
	AnswerQuestion(false);
}

void UAcRetailSocialDomain::ClearQuestion()
{
	Question = EQuestion::None;
	QuestionTarget = 0;
	QuestionGeneration = 0;
	QuestionText.Reset();
	if (QuestionSurface)
	{
		QuestionSurface->HideDialog();
	}
}
