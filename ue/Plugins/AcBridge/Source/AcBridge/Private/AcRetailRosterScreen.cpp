#include "AcRetailRosterScreen.h"

#include "AcCore/AcUiDialog.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcPreWorldDomain.h"
#include "AcRetailWindowSurface.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ScaleBox.h"
#include "Input/Reply.h"
#include "InputCoreTypes.h"

// Installed language DAT (re/wire/original-view-character-roster.md).
static constexpr uint32 RosterLayout = 0x21000004u;
static constexpr uint32 RosterRoot = 0x1000039Au;
static constexpr uint32 RosterWorldName = 0x1000039Bu;
static constexpr uint32 RosterList = 0x1000039Du;
static constexpr uint32 RosterRestore = 0x1000039Eu;
static constexpr uint32 RosterDelete = 0x1000039Fu;
static constexpr uint32 RosterCreate = 0x100003A0u;
static constexpr uint32 RosterEnter = 0x100003A2u;
static constexpr uint32 RosterCredits = 0x100003A3u;
static constexpr uint32 RosterExit = 0x100003A4u;
static constexpr uint32 RosterSlot = 0x100003A5u;
static constexpr uint32 DeleteDialogRoot = 0x2Cu;
static constexpr uint32 DeleteDialogDone = 0x2Eu;
static constexpr uint32 DeleteDialogEntryFrame = 0x1000047Eu;
static constexpr TCHAR DeleteToken[] = TEXT("DELETE");

bool UAcRetailRosterScreen::Prepare(UAcPreWorldDomain& InDomain, const FString& WorldName)
{
	RosterWindow = IAcOriginalViewUiAppearance::GetRetail()->CreateRetailWindow(RosterLayout, RosterRoot);
	if (!RosterWindow)
	{
		return false;
	}
	Domain = &InDomain;
	SetIsFocusable(true);
	TakeWidget();
	RosterSurface->TakeWidget();
	RosterSurface->Bind(RosterWindow);
	const TWeakObjectPtr<UAcRetailRosterScreen> Weak(this);
	RosterSurface->OnSlotPressed = [Weak](uint32 ListId, int32 Index)
	{
		if (UAcRetailRosterScreen* Screen = Weak.Get(); Screen && ListId == RosterList)
		{
			Screen->SelectRow(Index);
		}
	};
	RosterSurface->OnSlotDoubleClicked = [Weak](uint32 ListId, int32 Index)
	{
		if (UAcRetailRosterScreen* Screen = Weak.Get(); Screen && ListId == RosterList && Screen->SelectRow(Index))
		{
			Screen->Activate(RosterEnter);
		}
	};
	RosterSurface->OnButtonClicked = [Weak](uint32 ElementId)
	{
		if (UAcRetailRosterScreen* Screen = Weak.Get())
		{
			Screen->Activate(ElementId);
		}
	};
	PresentRoster(&WorldName);
	return true;
}

TSharedRef<SWidget> UAcRetailRosterScreen::RebuildWidget()
{
	if (!WidgetTree->RootWidget)
	{
		UBorder* Backdrop = WidgetTree->ConstructWidget<UBorder>();
		Backdrop->SetPadding(FMargin(0));
		Backdrop->SetBrushColor(FLinearColor::Black);
		WidgetTree->RootWidget = Backdrop;
		UScaleBox* Fit = WidgetTree->ConstructWidget<UScaleBox>();
		Fit->SetStretch(EStretch::ScaleToFit);
		Backdrop->SetContent(Fit);
		Content = WidgetTree->ConstructWidget<UOverlay>();
		Fit->SetContent(Content);
		RosterSurface = WidgetTree->ConstructWidget<UAcRetailWindowSurface>();
		UOverlaySlot* RosterSlotWidget = Content->AddChildToOverlay(RosterSurface);
		RosterSlotWidget->SetHorizontalAlignment(HAlign_Fill);
		RosterSlotWidget->SetVerticalAlignment(VAlign_Fill);
	}
	return Super::RebuildWidget();
}

void UAcRetailRosterScreen::PresentRoster(const FString* WorldName)
{
	if (WorldName)
	{
		RosterWindow->SetText(RosterWorldName, *WorldName);
	}
	const UAcPreWorldModel& Model = *Domain->GetModel();
	TArray<FAcRetailListRow> Rows;
	RowIds.Reset();
	int32 Selected = INDEX_NONE;
	for (const FAcPreWorldIdentityValue& Identity : Model.GetIdentities())
	{
		if (Identity.Gid == Model.GetSelectedGid())
		{
			Selected = RowIds.Num();
		}
		RowIds.Add(static_cast<uint32>(Identity.Gid));
		FAcRetailListRow& Row = Rows.AddDefaulted_GetRef();
		Row.TemplateKey = RosterSlot;
		FAcRetailListField& Name = Row.Fields.AddDefaulted_GetRef();
		Name.ElementId = RosterSlot;
		Name.Text = Identity.DisplayName;
		Name.bHighlighted = Identity.Gid == Model.GetSelectedGid();
	}
	RosterWindow->SetLayoutList(RosterList, RosterLayout, Rows, Selected);
	const EAcPreWorldOperationStatus Status = Model.GetOperationStatus();
	const bool bBusy = Status == EAcPreWorldOperationStatus::Pending || Status == EAcPreWorldOperationStatus::Indeterminate;
	FAcPreWorldIdentityValue Identity;
	Model.FindIdentity(Model.GetSelectedGid(), Identity);
	const bool bRestore = Identity.bRestoreEligible;
	RosterWindow->SetGhosted(RosterEnter, bBusy || !Identity.bEnterEligible);
	RosterWindow->SetGhosted(RosterCreate, bBusy || !Model.CanCreate());
	RosterWindow->SetVisible(RosterRestore, bRestore);
	RosterWindow->SetGhosted(RosterRestore, !Domain->CanRestoreSelectedCharacter());
	RosterWindow->SetVisible(RosterDelete, !bRestore);
	RosterWindow->SetGhosted(RosterDelete, bBusy || !Model.CanDelete() || !Identity.bDeleteEligible);
	RosterWindow->SetGhosted(RosterCredits, true);
	RosterSurface->Present();

	const FString Notice =
		(Status == EAcPreWorldOperationStatus::Rejected || Status == EAcPreWorldOperationStatus::Indeterminate)
		? Model.GetStatusMessage() : FString();
	if (!DialogSurface && !Notice.IsEmpty() && Notice != LastNotice && ShowDialog(AcCore::UiMessageDialogRoot, Notice))
	{
		LastNotice = Notice;
	}
	else if (Notice.IsEmpty())
	{
		LastNotice.Reset();
	}
	if (DialogSurface)
	{
		DialogSurface->Present();
	}
}

FReply UAcRetailRosterScreen::NativeOnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event)
{
	if (DialogSurface)
	{
		if (Event.GetKey() == EKeys::Escape)
		{
			CloseDialog();
			return FReply::Handled();
		}
		if (DeleteId && Event.GetKey() == EKeys::BackSpace)
		{
			DeleteConfirmation.LeftChopInline(1);
			RefreshDeleteConfirmation();
			return FReply::Handled();
		}
		if (!Event.IsRepeat() && Event.GetKey() == EKeys::Enter)
		{
			AnswerDialog(DeleteId ? DeleteDialogDone : AcCore::UiDialogOk);
			return FReply::Handled();
		}
	}
	else if (Domain->HandleNativeRosterViewKey(Event))
	{
		return FReply::Handled();
	}
	else if (!Event.IsRepeat() && Event.GetKey() == EKeys::Enter)
	{
		Activate(RosterEnter);
		return FReply::Handled();
	}
	return Super::NativeOnPreviewKeyDown(Geometry, Event);
}

bool UAcRetailRosterScreen::SelectRow(int32 Index)
{
	if (!DialogSurface && RowIds.IsValidIndex(Index) && Domain->RequestSelect(RowIds[Index]))
	{
		PresentRoster();
		return true;
	}
	return false;
}

void UAcRetailRosterScreen::Activate(uint32 ElementId)
{
	if (DialogSurface)
	{
		return;
	}
	if (ElementId == RosterExit)
	{
		Domain->RequestShutdown();
		return;
	}
	const UAcPreWorldModel& Model = *Domain->GetModel();
	const EAcPreWorldOperationStatus Status = Model.GetOperationStatus();
	if (Status == EAcPreWorldOperationStatus::Pending || Status == EAcPreWorldOperationStatus::Indeterminate)
	{
		return;
	}
	switch (ElementId)
	{
	case RosterEnter:
		Domain->RequestEnter();
		break;
	case RosterCreate:
		Domain->RequestBeginCreation();
		break;
	case RosterRestore:
		Domain->RequestRestoreSelectedCharacter();
		break;
	case RosterDelete:
	{
		FAcPreWorldIdentityValue Identity;
		if (Model.CanDelete() && Model.FindIdentity(Model.GetSelectedGid(), Identity) && Identity.bDeleteEligible
			&& ShowDialog(DeleteDialogRoot, FString::Printf(
				TEXT("Delete %s? Restoration is only available for a limited time. ")
				TEXT("Allegiance and housing information may be permanently lost. Type DELETE to confirm."),
				*Identity.DisplayName)))
		{
			DeleteId = static_cast<uint32>(Identity.Gid);
			DeleteName = Identity.DisplayName;
			DeleteEpoch = Model.GetBridgeEpoch();
			DeleteGeneration = static_cast<uint64>(Model.GetGeneration());
			RefreshDeleteConfirmation();
			DialogSurface->BeginKeyboardEdit();
		}
		break;
	}
	default:
		break;
	}
}

bool UAcRetailRosterScreen::ShowDialog(uint32 Root, const FString& Text)
{
	DialogWindow = IAcOriginalViewUiAppearance::GetRetail()->CreateRetailWindow(AcCore::UiDialogLayoutId, Root);
	if (!DialogWindow || !DialogWindow->SetDialogText(Text))
	{
		DialogWindow.Reset();
		return false;
	}
	DialogSurface = WidgetTree->ConstructWidget<UAcRetailWindowSurface>();
	DialogSurface->TakeWidget();
	DialogSurface->Bind(DialogWindow);
	DialogSurface->Present();
	UOverlaySlot* DialogSlot = Content->AddChildToOverlay(DialogSurface);
	DialogSlot->SetHorizontalAlignment(HAlign_Fill);
	DialogSlot->SetVerticalAlignment(VAlign_Fill);
	const TWeakObjectPtr<UAcRetailRosterScreen> Weak(this);
	DialogSurface->OnButtonClicked = [Weak](uint32 ElementId)
	{
		if (UAcRetailRosterScreen* Screen = Weak.Get())
		{
			Screen->AnswerDialog(ElementId);
		}
	};
	DialogSurface->OnEditCharacter = [Weak](TCHAR Character)
	{
		UAcRetailRosterScreen* Screen = Weak.Get();
		return Screen && Screen->TypeDeleteConfirmation(Character);
	};
	DialogSurface->OnEditKey = [Weak](const FKeyEvent& Event)
	{
		if (UAcRetailRosterScreen* Screen = Weak.Get(); Screen && Event.GetKey() == EKeys::Escape)
		{
			Screen->CloseDialog();
			return true;
		}
		return false;
	};
	return true;
}

void UAcRetailRosterScreen::CloseDialog()
{
	DialogSurface->RemoveFromParent();
	DialogSurface = nullptr;
	DialogWindow.Reset();
	DeleteId = 0;
	DeleteName.Reset();
	DeleteConfirmation.Reset();
	SetKeyboardFocus();
}

void UAcRetailRosterScreen::AnswerDialog(uint32 ElementId)
{
	if (ElementId == DeleteDialogDone)
	{
		if (DeleteId && DeleteConfirmation.Equals(DeleteToken, ESearchCase::CaseSensitive))
		{
			Domain->RequestDelete(DeleteId, DeleteName, DeleteEpoch, DeleteGeneration);
			CloseDialog();
		}
		return;
	}
	CloseDialog();
}

bool UAcRetailRosterScreen::TypeDeleteConfirmation(TCHAR Character)
{
	if (!DeleteId)
	{
		return false;
	}
	if (Character >= TEXT(' ') && DeleteConfirmation.Len() < 32)
	{
		DeleteConfirmation.AppendChar(Character);
		RefreshDeleteConfirmation();
	}
	return true;
}

void UAcRetailRosterScreen::RefreshDeleteConfirmation()
{
	DialogWindow->SetChildText(DeleteDialogEntryFrame, DeleteDialogRoot, DeleteConfirmation);
	DialogWindow->SetGhosted(DeleteDialogDone, !DeleteConfirmation.Equals(DeleteToken, ESearchCase::CaseSensitive));
	DialogSurface->Present();
}
