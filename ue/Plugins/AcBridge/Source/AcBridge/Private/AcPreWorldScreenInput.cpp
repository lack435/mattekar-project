// Pre-world screen input surface. UAcPreWorldScreen is declared once in the public header and
// implemented across several translation units; this file carries the keyboard preview key handling,
// the escape dismissal, and the pointer (drag/pan/zoom) interaction with the character preview. Pure
// code motion split out of AcPreWorldScreen.cpp -- behavior is unchanged.

#include "AcPreWorldScreen.h"
#include "Kit/AcUiButton.h"
#include "AcTooltipWidget.h"

#include "AcPreWorldArt.h"
#include "AcAudioDomain.h"
#include "AcBridgeSubsystem.h"
#include "AcPreWorldDomain.h"
#include "AcPreWorldModel.h"
#include "AcPreWorldPresentationPolicy.h"
#include "AcTextStyle.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/EditableTextBox.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ScrollBox.h"
#include "Components/SafeZone.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Input/Reply.h"
#include "Kismet/GameplayStatics.h"
#include "Engine/TextureRenderTarget2D.h"
#include "MattekarSettingsSubsystem.h"
#include "AcBrightnessCalibrationLayer.h"
#include "AcCharacterLeaveQuestion.h"
#include "AcCharacterSceneDomain.h"
#include "AcKeybindPresetLayer.h"
#include "AcUiThemePickerLayer.h"

FReply UAcPreWorldScreen::NativeOnPreviewKeyDown(
	const FGeometry& InGeometry, const FKeyEvent& InKeyEvent)
{
	(void)InGeometry;
	bPointerLeads = false;
	if (AreStagesUnready() || HandlePadKey(InKeyEvent))
	{
		return FReply::Handled();
	}
	const FKey Key = InKeyEvent.GetKey();
	const bool bBack =
		Key == EKeys::Escape ||
		Key == EKeys::Gamepad_FaceButton_Right;
	// Over its scene the creator's pad goes back a step, as its Back button does; from the first step it leaves.
	const bool bStepsBack = Key == EKeys::Gamepad_FaceButton_Right && CreateStage && CreationPage > 0 &&
		Domain && Domain->GetModel() && Domain->GetModel()->GetMode() == EAcPreWorldPresentationMode::Creating &&
		!IsBrightnessCalibrationOpen() && !IsKeybindPresetOpen() && !IsThemePickerOpen() && !IsLeaveQuestionOpen();
	if (bStepsBack)
	{
		if (!InKeyEvent.IsRepeat())
		{
			HandleCreationBack();
		}
		return FReply::Handled();
	}
	if (bBack)
	{
		if (UGameInstance* GameInstance = GetGameInstance())
		{
			if (UMattekarSettingsSubsystem* Settings =
				GameInstance->GetSubsystem<UMattekarSettingsSubsystem>())
			{
				return Settings->HandleEscape()
					? FReply::Handled() : FReply::Unhandled();
			}
		}
		if (DismissForEscape())
		{
			return FReply::Handled();
		}
	}
	// The brightness calibration owns the keys while it is open: Left and Right step it, Up, Down and
	// Tab move between its buttons, and Enter and Space reach the focused button.
	if (IsBrightnessCalibrationOpen())
	{
		return BrightnessCalibration->HandleKey(InKeyEvent)
			? FReply::Handled() : Super::NativeOnPreviewKeyDown(InGeometry, InKeyEvent);
	}
	// The keybind prompt the same way (#3699): the arrows and Tab move between its buttons.
	if (IsKeybindPresetOpen())
	{
		return KeybindPreset->HandleKey(InKeyEvent)
			? FReply::Handled() : Super::NativeOnPreviewKeyDown(InGeometry, InKeyEvent);
	}
	// The theme picker the same way (#7636): the arrows and Tab move between its cards and buttons.
	if (IsThemePickerOpen())
	{
		return ThemePicker->HandleKey(InKeyEvent)
			? FReply::Handled() : Super::NativeOnPreviewKeyDown(InGeometry, InKeyEvent);
	}
	if (IsLeaveQuestionOpen())
	{
		return LeaveQuestion->HandleKey(InKeyEvent)
			? FReply::Handled() : Super::NativeOnPreviewKeyDown(InGeometry, InKeyEvent);
	}
	if (bDeleteConfirmationOpen)
	{
		const bool bDeleteBackward =
			(Key == EKeys::Tab && InKeyEvent.IsShiftDown()) ||
			Key == EKeys::Up ||
			Key == EKeys::Gamepad_DPad_Left ||
			Key == EKeys::Gamepad_DPad_Up;
		const bool bDeleteForward =
			(Key == EKeys::Tab && !InKeyEvent.IsShiftDown()) ||
			Key == EKeys::Down ||
			Key == EKeys::Gamepad_DPad_Right ||
			Key == EKeys::Gamepad_DPad_Down;
		if (bDeleteBackward || bDeleteForward)
		{
			const TArray<UWidget*> DeleteControls = {
				DeleteNameBox, ConfirmDeleteButton, CancelDeleteButton};
			int32 FocusedIndex = INDEX_NONE;
			for (int32 Index = 0; Index < DeleteControls.Num(); ++Index)
			{
				if (DeleteControls[Index] != nullptr &&
					DeleteControls[Index]->HasKeyboardFocus())
				{
					FocusedIndex = Index;
					break;
				}
			}
			const int32 Direction = bDeleteBackward ? -1 : 1;
			for (int32 Offset = 1; Offset <= DeleteControls.Num(); ++Offset)
			{
				const int32 CandidateIndex =
					(FocusedIndex + Direction * Offset +
					 DeleteControls.Num()) % DeleteControls.Num();
				UWidget* Candidate = DeleteControls[CandidateIndex];
				if (Candidate != nullptr && Candidate->IsVisible() &&
					Candidate->GetIsEnabled())
				{
					FocusControl(Candidate);
					break;
				}
			}
			return FReply::Handled();
		}
	}

	UAcPreWorldModel* Model =
		Domain != nullptr ? Domain->GetModel() : nullptr;
	const bool bTypingCreationName = NameBox && (NameBox->HasKeyboardFocus() ||
		NameBox->HasUserFocusedDescendants(GetOwningPlayer()));
	// A key that types a character goes to the name being typed, whatever the player bound the toggle to.
	if (!bDeleteConfirmationOpen && (!bTypingCreationName || InKeyEvent.GetCharacter() == 0) && Domain &&
		Domain->HandleNativeRosterViewKey(InKeyEvent))
	{
		return FReply::Handled();
	}
	if (Model != nullptr &&
		Model->GetMode() == EAcPreWorldPresentationMode::Creating)
	{
		if (CreateStage && HandleCreateSceneKey(InKeyEvent))
		{
			return FReply::Handled();
		}
		const bool bPreviewShortcutAllowed =
			NameBox == nullptr ||
			(!NameBox->HasKeyboardFocus() &&
			 !NameBox->HasUserFocusedDescendants(GetOwningPlayer()));
		const int32 PageDirection =
			Key == EKeys::Gamepad_LeftShoulder ||
			Key == EKeys::PageUp
				? -1
				: Key == EKeys::Gamepad_RightShoulder ||
				  Key == EKeys::PageDown
					? 1 : 0;
		if (PageDirection != 0)
		{
			SetCreationPage(AcPreWorldCycleCreationPage(
				CreationPage, PageDirection));
			FocusCreationPage();
			return FReply::Handled();
		}
		if (bPreviewShortcutAllowed &&
			(Key == EKeys::Q ||
			 Key == EKeys::Gamepad_DPad_Left))
		{
			HandlePreviewLeft();
			return FReply::Handled();
		}
		if (bPreviewShortcutAllowed &&
			(Key == EKeys::E ||
			 Key == EKeys::Gamepad_DPad_Right))
		{
			HandlePreviewRight();
			return FReply::Handled();
		}
		if (bPreviewShortcutAllowed &&
			(Key == EKeys::Add || Key == EKeys::Equals ||
			 Key == EKeys::Gamepad_FaceButton_Top))
		{
			HandlePreviewZoomIn();
			return FReply::Handled();
		}
		if (bPreviewShortcutAllowed &&
			(Key == EKeys::Subtract || Key == EKeys::Hyphen ||
			 Key == EKeys::Gamepad_FaceButton_Left))
		{
			HandlePreviewZoomOut();
			return FReply::Handled();
		}
		if (bPreviewShortcutAllowed && Key == EKeys::Home)
		{
			HandlePreviewReset();
			return FReply::Handled();
		}
		// Left and Right move among the arrows, tabs and actions (the name field keeps its caret keys;
		// the D-pad's left and right turn the preview, above).
		if (Key == EKeys::Left && MoveCreationSideFocus(-1))
		{
			return FReply::Handled();
		}
		if (Key == EKeys::Right && MoveCreationSideFocus(1))
		{
			return FReply::Handled();
		}
		if ((Key == EKeys::Up ||
			 Key == EKeys::Gamepad_DPad_Up) &&
			MoveCreationFocus(-1))
		{
			return FReply::Handled();
		}
		if ((Key == EKeys::Down ||
			 Key == EKeys::Gamepad_DPad_Down) &&
			MoveCreationFocus(1))
		{
			return FReply::Handled();
		}
	}
	else if (SelectStage)
	{
		if (HandleSceneKey(InKeyEvent))
		{
			return FReply::Handled();
		}
	}
	else
	{
		if ((Key == EKeys::Left ||
			 Key == EKeys::Gamepad_DPad_Left) &&
			MoveRosterActionFocus(-1))
		{
			return FReply::Handled();
		}
		if ((Key == EKeys::Right ||
			 Key == EKeys::Gamepad_DPad_Right) &&
			MoveRosterActionFocus(1))
		{
			return FReply::Handled();
		}
		if ((Key == EKeys::Up ||
			 Key == EKeys::Gamepad_DPad_Up) &&
			MoveRosterFocus(-1))
		{
			return FReply::Handled();
		}
		if ((Key == EKeys::Down ||
			 Key == EKeys::Gamepad_DPad_Down) &&
			MoveRosterFocus(1))
		{
			return FReply::Handled();
		}
	}
	return Super::NativeOnPreviewKeyDown(InGeometry, InKeyEvent);
}

bool UAcPreWorldScreen::DismissForEscape()
{
	// Escape on the brightness calibration is Skip: it keeps the brightness and is not offered again.
	if (IsBrightnessCalibrationOpen())
	{
		BrightnessCalibration->Answer(false);
		return true;
	}
	// Escape on the keybind prompt is its default: Modern, or Keep for an account's own bindings (#3699).
	if (IsKeybindPresetOpen())
	{
		KeybindPreset->AnswerDefault();
		return true;
	}
	// Escape on the theme picker is Skip: the theme it opened on, kept, and not offered again (#7636).
	if (IsThemePickerOpen())
	{
		ThemePicker->Answer(false);
		return true;
	}
	if (IsLeaveQuestionOpen())
	{
		LeaveQuestion->Answer(false);
		return true;
	}
	if (bDeleteConfirmationOpen)
	{
		HandleCancelDelete();
		return true;
	}
	UAcPreWorldModel* Model = Domain != nullptr ? Domain->GetModel() : nullptr;
	if (Model != nullptr && Model->GetMode() == EAcPreWorldPresentationMode::Creating)
	{
		HandleCancelCreate();
		return true;
	}
	return false;
}

FReply UAcPreWorldScreen::NativeOnPreviewMouseButtonDown(
	const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	bPointerLeads = true;
	return Super::NativeOnPreviewMouseButtonDown(InGeometry, InMouseEvent);
}

FReply UAcPreWorldScreen::NativeOnMouseButtonDown(
	const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (IsPreviewInteractive() &&
		(InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton ||
		 InMouseEvent.GetEffectingButton() == EKeys::RightMouseButton) &&
		PreviewFrame->GetCachedGeometry().IsUnderLocation(
			InMouseEvent.GetScreenSpacePosition()))
	{
		bPreviewDragging =
			InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton;
		bPreviewPanning =
			InMouseEvent.GetEffectingButton() == EKeys::RightMouseButton;
		LastPreviewPointerPosition =
			InMouseEvent.GetScreenSpacePosition();
		return FReply::Handled().CaptureMouse(TakeWidget());
	}
	if (MayTurnFigureFrom(InMouseEvent.GetScreenSpacePosition()) && FAcCharacterFigureTurn::IsPossible(FindScene()) &&
		FigureTurn.Start(InGeometry, InMouseEvent))
	{
		return FReply::Handled().CaptureMouse(TakeWidget());
	}
	return Super::NativeOnMouseButtonDown(InGeometry, InMouseEvent);
}

FReply UAcPreWorldScreen::NativeOnMouseButtonUp(
	const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if ((bPreviewDragging &&
		 InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton) ||
		(bPreviewPanning &&
		 InMouseEvent.GetEffectingButton() == EKeys::RightMouseButton))
	{
		bPreviewDragging = false;
		bPreviewPanning = false;
		return FReply::Handled().ReleaseMouseCapture();
	}
	if (FigureTurn.Finish(InMouseEvent))
	{
		return FReply::Handled().ReleaseMouseCapture();
	}
	return Super::NativeOnMouseButtonUp(InGeometry, InMouseEvent);
}

FReply UAcPreWorldScreen::NativeOnMouseMove(
	const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if ((bPreviewDragging || bPreviewPanning) &&
		IsPreviewInteractive() &&
		Domain != nullptr)
	{
		const FVector2D Position =
			InMouseEvent.GetScreenSpacePosition();
		// The gestures are in the preview's own layout units, so they follow UI Scale and DPI.
		const FGeometry& PreviewGeometry = PreviewImage->GetCachedGeometry();
		const FVector2D Delta = PreviewGeometry.AbsoluteToLocal(Position) -
			PreviewGeometry.AbsoluteToLocal(LastPreviewPointerPosition);
		DragPreview(Delta, bPreviewPanning);
		LastPreviewPointerPosition = Position;
		return FReply::Handled();
	}
	if (FigureTurn.IsDragging())
	{
		const float Degrees = FigureTurn.Step(InGeometry, InMouseEvent);
		if (UAcCharacterSceneDomain* Scene = FindScene())
		{
			Scene->TurnFigure(Degrees);
		}
		return FReply::Handled();
	}
	return Super::NativeOnMouseMove(InGeometry, InMouseEvent);
}

bool UAcPreWorldScreen::DragPreview(const FVector2D& LocalDelta, bool bPan)
{
	if (!IsPreviewInteractive() || Domain == nullptr)
	{
		return false;
	}
	FVector2D Presented = PreviewImage->GetCachedGeometry().GetLocalSize();
	if (Presented.X <= 1.0 || Presented.Y <= 1.0)
	{
		// Not laid out yet (tooling right after a page change): the size it is being given.
		Presented = FVector2D(PreviewFrame->GetWidthOverride(), PreviewFrame->GetHeightOverride());
	}
	if (bPan)
	{
		// The grabbed point stays under the pointer: the view moves against it by what one unit spans at
		// the camera's distance.
		const float PerUnit = AcPreWorldPreviewPanPerUnit(
			Domain->GetPreviewDistance(), static_cast<float>(Presented.X));
		Domain->PanPreview(-LocalDelta.X * PerUnit, LocalDelta.Y * PerUnit);
	}
	else
	{
		// A drag across the preview's width is a full turn.
		Domain->RotatePreview(-LocalDelta.X * AcPreWorldPreviewDegreesPerUnit(static_cast<float>(Presented.X)));
	}
	return true;
}

bool UAcPreWorldScreen::WheelPreview(float Notches)
{
	if (!IsPreviewInteractive() || Domain == nullptr)
	{
		return false;
	}
	Domain->ZoomPreview(Notches);
	return true;
}

FReply UAcPreWorldScreen::NativeOnMouseWheel(
	const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (IsPreviewInteractive() &&
		PreviewFrame->GetCachedGeometry().IsUnderLocation(
			InMouseEvent.GetScreenSpacePosition()) &&
		Domain != nullptr)
	{
		WheelPreview(InMouseEvent.GetWheelDelta());
		return FReply::Handled();
	}
	if (WheelFigure(InMouseEvent))
	{
		return FReply::Handled();
	}
	return Super::NativeOnMouseWheel(InGeometry, InMouseEvent);
}

void UAcPreWorldScreen::NativeOnMouseCaptureLost(
	const FCaptureLostEvent& CaptureLostEvent)
{
	bPreviewDragging = false;
	bPreviewPanning = false;
	FigureTurn.Cancel();
	Super::NativeOnMouseCaptureLost(CaptureLostEvent);
}

bool UAcPreWorldScreen::IsPreviewInteractive() const
{
	const UAcPreWorldModel* Model =
		Domain != nullptr ? Domain->GetModel() : nullptr;
	return Model != nullptr &&
		Model->GetMode() == EAcPreWorldPresentationMode::Creating && !CreateStage &&
		CreationPreviewColumn != nullptr &&
		CreationPreviewColumn->IsVisible() &&
		PreviewFrame != nullptr && PreviewFrame->IsVisible();
}
