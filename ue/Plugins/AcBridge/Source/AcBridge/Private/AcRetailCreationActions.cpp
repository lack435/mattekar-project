#include "AcRetailCreationScreen.h"

#include "AcCore/AcUiDialog.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcPreWorldDomain.h"
#include "AcRetailWindowSurface.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"

void UAcRetailCreationScreen::Activate(uint32 ElementId)
{
	if (DialogSurface || !CanEdit()) { return; }
	bPresentationDirty = true;
	if (ElementId >= 0x100003EF && ElementId <= 0x100003F4)
	{
		SetPage(ElementId - 0x100003EF);
		return;
	}
	if (ElementId == 0x100003C6)
	{
		const uint32 Heritage = Domain->GetPresentedCreation().heritage_key;
		if (Domain->NativeCreationPage > 0)
		{
			const bool bOlthoi = Heritage == 12 || Heritage == 13;
			SetPage(bOlthoi ? (Domain->NativeCreationPage == 5 ? 3 : 0) : Domain->NativeCreationPage - 1);
		}
		else { ShowQuestion(EQuestion::Exit, TEXT("Warning!\n\nYou are about to return to the Main Menu.\nAll character information will be lost.\nDo you wish to continue?")); }
		return;
	}
	if (ElementId == 0x100003C7)
	{
		const uint32 Heritage = Domain->GetPresentedCreation().heritage_key;
		const bool bOlthoi = Heritage == 12 || Heritage == 13;
		SetPage(bOlthoi ? (Domain->NativeCreationPage == 0 ? 3 : 5) : Domain->NativeCreationPage + 1);
		return;
	}
	if (ElementId == 0x100003C8) { Finish(); return; }
	if (ElementId == 0x100003CA)
	{
		ShowQuestion(EQuestion::Exit, TEXT("Warning!\n\nYou are about to return to the Main Menu.\nAll character information will be lost.\nDo you wish to continue?"));
		return;
	}
	if (ElementId == 0x100003CB)
	{
		if (Domain->NativeCreationPage == 5)
		{
			ShowQuestion(EQuestion::Randomize, TEXT("Warning!\n\nRandomizing your character will reset all customizations you have made to appearance and abilities. Do you wish to continue?"));
		}
		else
		{
			// Each page's Random changes only that page's choices (re/wire/original-view-character-creation.md).
			static constexpr EAcPreWorldCreationRandomScope Scopes[] = {EAcPreWorldCreationRandomScope::Heritage,
				EAcPreWorldCreationRandomScope::Profession, EAcPreWorldCreationRandomScope::Skills,
				EAcPreWorldCreationRandomScope::Face, EAcPreWorldCreationRandomScope::Town};
			const int32 Page = FMath::Clamp(Domain->NativeCreationPage, 0, static_cast<int32>(UE_ARRAY_COUNT(Scopes)) - 1);
			Domain->RequestRandomizeCreation(
				Page == 3 && bClothes ? EAcPreWorldCreationRandomScope::Clothing : Scopes[Page]);
		}
		PresentCreation();
		return;
	}
	if (ElementId == 0x100003C9)
	{
		// Help: stock hands it to a help browser this install does not have, so it opens nothing.
		return;
	}
	if (Domain->NativeCreationPage == 0)
	{
		static constexpr uint32 Buttons[] = {0x100003BF, 0x100003C1, 0x100003C2, 0x100003C3, 0x10000590,
			0x10000591, 0x100005A9, 0x100005BF, 0x100005C4, 0x100005C7, 0x100005C8, 0x100005E8, 0x100005F1};
		static constexpr int32 Keys[] = {1, 2, 3, 4, 5, 10, 6, 11, 9, 12, 13, 7, 8};
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(Buttons); ++Index)
		{
			if (ElementId == Buttons[Index]) { Domain->ChooseCreation(EAcPreWorldCreationField::Heritage, Keys[Index]); }
		}
	}
	if (Domain->NativeCreationPage == 1 && ElementId >= 0x100003D9 && ElementId <= 0x100003DF)
	{
		static constexpr int32 Templates[] = {0, 1, 3, 4, 5, 6, 2};
		// A profession chosen (again) applies its attributes, which frees every lock.
		Domain->ClearCreationAttributeLocks();
		Domain->ChooseCreation(EAcPreWorldCreationField::Template, Templates[ElementId - 0x100003D9]);
	}
	if (Domain->NativeCreationPage == 1 && ElementId == 0x100002EC)
	{
		// The lock buttons share one id across the slider rows: the press says which row's.
		for (int32 Index = 0; Index < 6; ++Index)
		{
			FIntRect Rect;
			if (Window->FindElementRect(0x100003E6u + Index, Rect) && Rect.Contains(LastPress))
			{
				Domain->ToggleCreationAttributeLock(Index);
				break;
			}
		}
	}
	if (Domain->NativeCreationPage == 4)
	{
		static constexpr uint32 Buttons[] = {0x1000040B, 0x1000040D, 0x1000040E, 0x1000040F};
		static constexpr int32 Towns[] = {3, 0, 2, 1};
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(Buttons); ++Index)
		{
			if (ElementId == Buttons[Index]) { Domain->ChooseCreation(EAcPreWorldCreationField::StartArea, Towns[Index]); }
		}
	}
	if (Domain->NativeCreationPage == 3)
	{
		if (ElementId == 0x100003A7 || ElementId == 0x100003A8)
		{
			Domain->ChooseCreation(EAcPreWorldCreationField::Gender, ElementId == 0x100003A7 ? 2 : 1);
		}
		else if (ElementId == 0x100003A9 || ElementId == 0x100003AA)
		{
			bClothes = ElementId == 0x100003AA;
			AppearanceField = bClothes ? EAcPreWorldCreationField::HeadgearStyle : EAcPreWorldCreationField::HairStyle;
			SetPage(3);
		}
		else if (ElementId >= 0x1000030F && ElementId < 0x10000318 && bHasColor &&
			Swatches.IsValidIndex(ElementId - 0x1000030F))
		{
			Domain->ChooseCreation(ColorField, ElementId - 0x1000030F);
		}
		else if (ElementId == 0x10000323 || ElementId == 0x10000324)
		{
			const int32 Wanted = ElementId == 0x10000323 ? -1 : 1;
			RotationDirection = RotationDirection == Wanted ? 0 : Wanted;
		}
		else if (ElementId == 0x10000325 || ElementId == 0x10000326)
		{
			Domain->ZoomPreview(ElementId == 0x10000325 ? 1.0f : -1.0f);
		}
		else
		{
			static constexpr EAcPreWorldCreationField Face[] = {EAcPreWorldCreationField::HairStyle,
				EAcPreWorldCreationField::Eyes, EAcPreWorldCreationField::Nose, EAcPreWorldCreationField::Mouth,
				EAcPreWorldCreationField::SkinShade};
			static constexpr EAcPreWorldCreationField Clothes[] = {EAcPreWorldCreationField::HeadgearStyle,
				EAcPreWorldCreationField::ShirtStyle, EAcPreWorldCreationField::TrousersStyle, EAcPreWorldCreationField::FootwearStyle};
			for (int32 Index = 0; Index < (bClothes ? 4 : 5); ++Index)
			{
				const uint32 Row = (bClothes ? 0x100003B5u : 0x100003AFu) + Index;
				FIntRect Rect;
				if (Window->FindElementRect(Row, Rect) && Rect.Contains(LastPress))
				{
					AppearanceField = bClothes ? Clothes[Index] : Face[Index];
					if (ElementId == 0x1000030A || ElementId == 0x1000030B)
					{
						Domain->StepCreation(AppearanceField, 0, ElementId == 0x1000030A ? -1 : 1);
					}
					break;
				}
			}
		}
	}
	PresentCreation();
}

void UAcRetailCreationScreen::Finish()
{
	if (!CanEdit()) { return; }
	if (Name().TrimStartAndEnd().IsEmpty())
	{
		ShowQuestion(EQuestion::Message, TEXT("You must enter a name for this character!"));
	}
	else if (Domain->GetPresentedRemainingAttributeCredits() > 0)
	{
		ShowQuestion(EQuestion::UnusedAttributes, Window->ResolveTableText(0x23000002, 0x0BB50507));
	}
	else { Domain->RequestSubmitCreation(Name()); }
}

void UAcRetailCreationScreen::ShowQuestion(EQuestion Kind, const FString& Text)
{
	if (DialogSurface) { return; }
	DialogWindow = IAcOriginalViewUiAppearance::GetRetail()->CreateRetailWindow(AcCore::UiDialogLayoutId,
		Kind == EQuestion::Message ? AcCore::UiMessageDialogRoot : AcCore::UiConfirmationDialogRoot);
	if (!DialogWindow || !DialogWindow->SetDialogText(Text)) { DialogWindow.Reset(); return; }
	Question = Kind;
	Surface->EndKeyboardEdit();
	bEditingName = false;
	DialogSurface = WidgetTree->ConstructWidget<UAcRetailWindowSurface>();
	DialogSurface->SetIsFocusable(true);
	DialogSurface->TakeWidget();
	DialogSurface->Bind(DialogWindow);
	UOverlaySlot* DialogSlot = Content->AddChildToOverlay(DialogSurface);
	DialogSlot->SetHorizontalAlignment(HAlign_Fill);
	DialogSlot->SetVerticalAlignment(VAlign_Fill);
	// Attach first so the nested surface resolves this viewport's DPI scale.
	DialogSurface->Present();
	const TWeakObjectPtr<UAcRetailCreationScreen> Weak(this);
	DialogSurface->OnButtonClicked = [Weak](uint32 Id)
	{
		if (UAcRetailCreationScreen* Screen = Weak.Get()) { Screen->AnswerQuestion(Id); }
	};
	DialogSurface->SetKeyboardFocus();
}

void UAcRetailCreationScreen::CloseQuestion()
{
	if (DialogSurface) { DialogSurface->RemoveFromParent(); }
	DialogSurface = nullptr;
	DialogWindow.Reset();
	Question = EQuestion::None;
	SetKeyboardFocus();
}

void UAcRetailCreationScreen::AnswerQuestion(uint32 ElementId)
{
	const EQuestion Answered = Question;
	CloseQuestion();
	if (ElementId == AcCore::UiDialogYes && CanEdit())
	{
		if (Answered == EQuestion::Exit) { Domain->RequestCancelCreation(); }
		else if (Answered == EQuestion::Randomize)
		{
			Domain->RequestRandomizeCreation(EAcPreWorldCreationRandomScope::Character);
		}
		else if (Answered == EQuestion::UnusedAttributes) { Domain->RequestConfirmUnusedAttributes(Name()); }
	}
}

bool UAcRetailCreationScreen::BeginHold(const FIntPoint& Pixel)
{
	LastPress = Pixel;
	if (DialogSurface || !CanEdit()) { return false; }
	FIntRect Rect;
	if (Domain->NativeCreationPage == 1)
	{
		for (int32 Index = 0; Index < 6; ++Index)
		{
			if (Window->FindElementRect(0x100003E6u + Index, Rect) &&
				FIntRect(Rect.Min.X + 148, Rect.Min.Y, Rect.Min.X + 439, Rect.Max.Y).Contains(Pixel))
			{
				DraggedAttribute = Index;
				MoveHeld(Pixel);
				return true;
			}
		}
	}
	if (Domain->NativeCreationPage == 3 && bHasShade && Window->FindElementRect(0x10000321, Rect) && Rect.Contains(Pixel))
	{
		DraggedAttribute = -2;
		MoveHeld(Pixel);
		return true;
	}
	return false;
}

void UAcRetailCreationScreen::MoveHeld(const FIntPoint& Pixel)
{
	if (!CanEdit()) { return; }
	bPresentationDirty = true;
	FIntRect Rect;
	if (DraggedAttribute >= 0 && Window->FindElementRect(0x100003E6u + DraggedAttribute, Rect))
	{
		const int32 Wanted = FMath::Clamp(10 + FMath::RoundToInt32((Pixel.X - Rect.Min.X - 166.5f) / 254.0f * 90.0f), 10, 100);
		Domain->DragCreationAttribute(DraggedAttribute, Wanted);
	}
	else if (DraggedAttribute == -2 && Window->FindElementRect(0x10000321, Rect))
	{
		Domain->ChooseCreationShade(ShadeField, FMath::Clamp((Pixel.Y - Rect.Min.Y - 10.5f) / 64.0f, 0.0f, 1.0f));
	}
	PresentCreation();
}
