// The pre-world screens by gamepad (#9506): the right stick turns the figure and brings the camera nearer, the bumpers
// change character or step, left and right set what the pad is on, and the triggers cross from panel to panel. Everything
// here waits for ac.Gamepad (AcShellGamepad.h).

#include "AcPreWorldScreen.h"

#include "AcCharacterCreateStage.h"
#include "AcCharacterSceneDomain.h"
#include "AcCharacterSelectStage.h"
#include "AcPreWorldDomain.h"
#include "AcPreWorldModel.h"
#include "AcPreWorldPresentationPolicy.h"
#include "AcProjectLinks.h"
#include "AcShellGamepad.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiStepper.h"
#include "Kit/AcUiTabStrip.h"

#include "Components/EditableTextBox.h"
#include "Components/ScrollBox.h"
#include "Framework/Application/SlateApplication.h"

#define LOCTEXT_NAMESPACE "MattekarPreWorld"

class FAcPreWorldPadShell final : public IAcGamepadShell
{
public:
	explicit FAcPreWorldPadShell(UAcPreWorldScreen& InScreen) : Screen(InScreen) {}

	UUserWidget& GetShellWidget() override { return Screen; }
	bool TurnsFigure() const override { return !IsLayerOpen() && !Screen.bDeleteConfirmationOpen; }

	void RestoreGamepadFocus() override
	{
		Screen.bPointerLeads = false;
		Screen.RestoreFocusAfterModal();
	}

	bool TakesName(const SWidget& Field) const override
	{
		return true;
	}

	void FinishGamepadTyping() override
	{
		if (Screen.bDeleteConfirmationOpen)
		{
			if (Screen.ConfirmDeleteButton->GetIsEnabled())
			{
				Screen.FocusControl(Screen.ConfirmDeleteButton);
			}
			return;
		}
		if (IsCreating() && Screen.CreateStage)
		{
			// As Enter in the name does.
			Screen.HandleCreateSceneKey(FKeyEvent(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0));
		}
	}

	TArray<FAcGamepadHint> GetGamepadHints() const override
	{
		TArray<FAcGamepadHint> Hints;
		const auto Add = [&Hints](const FKey& Key, const FText& Label, const FKey& Other = FKey())
		{
			Hints.Add({Key, Label, Other});
		};
		if (IsLayerOpen())
		{
			Add(EKeys::Gamepad_FaceButton_Bottom, LOCTEXT("PadSelect", "Select"));
			if (Screen.IsLeaveQuestionOpen())
			{
				Add(EKeys::Gamepad_FaceButton_Right, LOCTEXT("PadBack", "Back"));
			}
			return Hints;
		}
		if (!Screen.SelectStage && !Screen.CreateStage)
		{
			// The plain layout's own buttons lie along the foot.
			return Hints;
		}
		if (Screen.bDeleteConfirmationOpen)
		{
			Add(EKeys::Gamepad_FaceButton_Bottom, Screen.DeleteNameBox->HasFocusedDescendants() ||
				Screen.DeleteNameBox->HasKeyboardFocus() ? LOCTEXT("PadType", "Type") : LOCTEXT("PadSelect", "Select"));
			Add(EKeys::Gamepad_FaceButton_Right, LOCTEXT("PadCancel", "Cancel"));
			return Hints;
		}
		if (IsCreating())
		{
			const bool bNaming = Screen.NameBox->HasFocusedDescendants() || Screen.NameBox->HasKeyboardFocus();
			Add(EKeys::Gamepad_FaceButton_Bottom, bNaming ? LOCTEXT("PadType", "Type") : LOCTEXT("PadSelect", "Select"));
			Add(EKeys::Gamepad_FaceButton_Right, LOCTEXT("PadBack", "Back"));
			Add(EKeys::Gamepad_LeftShoulder, LOCTEXT("PadStep", "Step"), EKeys::Gamepad_RightShoulder);
			int32 Direction = 0;
			if (Screen.FindFocusedCreationStepper(Direction) || Screen.FindFocusedCreationSkill(Direction) != INDEX_NONE)
			{
				Add(EKeys::Gamepad_DPad_Left, LOCTEXT("PadChange", "Change"), EKeys::Gamepad_DPad_Right);
			}
			if (Screen.CreateStage)
			{
				Add(EKeys::Gamepad_LeftTrigger, LOCTEXT("PadSide", "Side"), EKeys::Gamepad_RightTrigger);
			}
			Add(EKeys::Gamepad_Right2D, LOCTEXT("PadTurn", "Turn and Zoom"));
			if (Screen.CreateStage)
			{
				Add(EKeys::Gamepad_Special_Right, LOCTEXT("PadMenu", "Menu"));
			}
			return Hints;
		}
		if (Screen.AreRosterControlsHidden())
		{
			return Hints;
		}
		Add(EKeys::Gamepad_FaceButton_Bottom, LOCTEXT("PadSelect", "Select"));
		if (Screen.ServerListButton && Screen.ServerListButton->IsVisible())
		{
			Add(EKeys::Gamepad_FaceButton_Right, LOCTEXT("PadServers", "Servers"));
		}
		if (Screen.SelectStage)
		{
			Add(EKeys::Gamepad_LeftShoulder, LOCTEXT("PadCharacter", "Character"), EKeys::Gamepad_RightShoulder);
			Add(EKeys::Gamepad_Right2D, LOCTEXT("PadTurn", "Turn and Zoom"));
		}
		Add(EKeys::Gamepad_Special_Right, LOCTEXT("PadMenu", "Menu"));
		return Hints;
	}

	/** One of the first-run questions lies over the screen, with keys of its own. */
	bool IsLayerOpen() const
	{
		return Screen.IsBrightnessCalibrationOpen() || Screen.IsKeybindPresetOpen() || Screen.IsThemePickerOpen() ||
			Screen.IsLeaveQuestionOpen();
	}

	bool IsCreating() const
	{
		const UAcPreWorldModel* Model = Screen.Domain ? Screen.Domain->GetModel() : nullptr;
		return Model && Model->GetMode() == EAcPreWorldPresentationMode::Creating;
	}

	/** Character select's camera, which the stick or the wheel brings nearer, and whose character it is for. */
	float CloseUp = AcCharacterSceneFraming::Usual;
	uint64 CloseUpGid = 0;
	/** Steps one held press has made. */
	int32 HeldSteps = 0;
	bool bWasCreating = false;
	/** How much longer the step's first control is waited for: a step just shown may not have its rows yet. */
	float EntryWait = 0.0f;
	bool bWasDeleting = false;
	/** How much longer the character's row is waited for, off while its deletion is in flight. */
	float RowWait = 0.0f;

private:
	UAcPreWorldScreen& Screen;
};

void UAcPreWorldScreen::StartPad()
{
	PadShell = MakeShared<FAcPreWorldPadShell>(*this);
	AcShellGamepad::Register(*PadShell);
}

void UAcPreWorldScreen::StopPad()
{
	if (PadShell)
	{
		AcShellGamepad::Unregister(*PadShell);
		PadShell.Reset();
	}
}

void UAcPreWorldScreen::TickPad(float DeltaSeconds)
{
	if (!PadShell || !Domain || AreStagesUnready())
	{
		return;
	}
	FAcPreWorldPadShell& Pad = static_cast<FAcPreWorldPadShell&>(*PadShell);
	const bool bCreating = Pad.IsCreating();
	UAcCharacterSceneDomain* const Scene = FindScene();
	const uint64 Gid = bCreating ? 0 : Domain->GetPresentedSelectedGid();
	if (Pad.CloseUp != AcCharacterSceneFraming::Usual && Gid != Pad.CloseUpGid)
	{
		// Each character is met in the usual frame. The creator has its own.
		Pad.CloseUp = AcCharacterSceneFraming::Usual;
		if (Scene && !bCreating)
		{
			Scene->SetCloseUp(Pad.CloseUp);
		}
	}
	if (AcShellGamepad::IsLeading())
	{
		if (bCreating && !Pad.bWasCreating)
		{
			FocusPadStep();
		}
		if (Pad.EntryWait > 0.0f)
		{
			Pad.EntryWait -= DeltaSeconds;
			UWidget* const Entry = bCreating && CreateStage ? FindCreateEntry() : nullptr;
			// Moved on meanwhile: the focus is the player's.
			if (Entry && CreationNav->HasFocusedDescendants())
			{
				FocusCreateControl(*Entry);
			}
			if (Entry || !CreationNav->HasFocusedDescendants())
			{
				Pad.EntryWait = 0.0f;
			}
		}
		static constexpr float RowSeconds = 4.0f;
		Pad.RowWait = Pad.bWasDeleting && !bDeleteConfirmationOpen ? RowSeconds : Pad.RowWait - DeltaSeconds;
		if (Pad.RowWait > 0.0f && !bCreating && !bDeleteConfirmationOpen && SelectStage && FocusSelectedRow())
		{
			Pad.RowWait = 0.0f;
		}
		int32 Direction = 0;
		const UAcUiStepper* const Stepper = bCreating ? FindFocusedCreationStepper(Direction) : nullptr;
		UAcUiButton* const Held = !Stepper ? nullptr : Direction < 0 ? Stepper->GetDecreaseButton() : Stepper->GetIncreaseButton();
		UAcUiButton* const Other = !Stepper ? nullptr : Direction < 0 ? Stepper->GetIncreaseButton() : Stepper->GetDecreaseButton();
		if (Held && Other && !Held->GetIsEnabled() && Other->GetIsEnabled())
		{
			// At its end an arrow goes off; the other one keeps the pad on the row.
			FocusCreateControl(*Other);
		}
	}
	Pad.bWasCreating = bCreating;
	Pad.bWasDeleting = bDeleteConfirmationOpen;
	const FVector2D Stick = Pad.TurnsFigure() ? AcShellGamepad::GetFigureStick() : FVector2D::ZeroVector;
	if (Stick.IsNearlyZero())
	{
		return;
	}
	/** At full tilt: from the whole figure to the face in a second. */
	static constexpr float NotchesPerSecond = 5.0f;
	const float Degrees = FAcCharacterFigureTurn::FindStickDegrees(static_cast<float>(Stick.X), DeltaSeconds);
	const float Nearer = static_cast<float>(Stick.Y) * DeltaSeconds;
	if (Scene && SelectStage)
	{
		Scene->TurnFigure(Degrees);
	}
	else if (bCreating)
	{
		Domain->RotatePreview(Degrees);
	}
	if (bCreating)
	{
		Domain->ZoomPreview(Nearer * NotchesPerSecond);
	}
	else if (Scene && SelectStage && !AreRosterControlsHidden())
	{
		ZoomSelected(Nearer);
	}
}

void UAcPreWorldScreen::ZoomSelected(float Nearer)
{
	UAcCharacterSceneDomain* const Scene = FindScene();
	if (!PadShell || !Domain || !Scene)
	{
		return;
	}
	FAcPreWorldPadShell& Pad = static_cast<FAcPreWorldPadShell&>(*PadShell);
	Pad.CloseUp = FMath::Clamp(Pad.CloseUp + Nearer, AcCharacterSceneFraming::FullFigure, AcCharacterSceneFraming::Face);
	Pad.CloseUpGid = Domain->GetPresentedSelectedGid();
	Scene->SetCloseUp(Pad.CloseUp);
}

void UAcPreWorldScreen::FocusPadStep()
{
	const bool bSummary = CreationPage == AC_PREWORLD_CREATION_PAGE_COUNT - 1;
	if (UWidget* const Entry = !CreateStage ? nullptr : bSummary ? FindSummaryStart() : FindCreateEntry())
	{
		FocusCreateControl(*Entry);
		return;
	}
	static constexpr float EntrySeconds = 0.6f;
	FocusCreationPage();
	static_cast<FAcPreWorldPadShell&>(*PadShell).EntryWait = EntrySeconds;
}

void UAcPreWorldScreen::FocusPadPanel(bool bRight)
{
	const auto FindCenter = [](const UWidget& Widget)
	{
		const FGeometry& Geometry = Widget.GetCachedGeometry();
		return FVector2D(Geometry.LocalToAbsolute(Geometry.GetLocalSize() * 0.5));
	};
	const TArray<UWidget*> Controls = GatherCreateControls();
	UWidget* const* const Held = Controls.FindByPredicate([](const UWidget* Widget) { return Widget->HasKeyboardFocus(); });
	const FVector2D From = FindCenter(Held ? **Held : *static_cast<UWidget*>(this));
	const double Middle = FindCenter(*this).X;
	UWidget* Best = nullptr;
	FVector2D BestCenter{FVector2D::ZeroVector};
	for (UWidget* Control : Controls)
	{
		const FVector2D Center = FindCenter(*Control);
		if ((Center.X > Middle) != bRight || !CreateStage->IsOverPanels(Center))
		{
			continue;
		}
		const double Off = FMath::Abs(Center.Y - From.Y);
		const double BestOff = FMath::Abs(BestCenter.Y - From.Y);
		if (!Best || Off < BestOff - 1.0 || (Off < BestOff + 1.0 && Center.X < BestCenter.X))
		{
			Best = Control;
			BestCenter = Center;
		}
	}
	if (Best && (!Held || !CreateStage->IsOverPanels(From) || (From.X > Middle) != bRight))
	{
		FocusCreateControl(*Best);
	}
}

bool UAcPreWorldScreen::StepPadValue(int32 Direction, bool bRepeat)
{
	int32 Side = 0;
	if (UAcUiStepper* const Stepper = FindFocusedCreationStepper(Side))
	{
		int32& HeldSteps = static_cast<FAcPreWorldPadShell&>(*PadShell).HeldSteps;
		HeldSteps = bRepeat ? HeldSteps + 1 : 0;
		/** A held press on an attribute goes from points to fives, over 10 to 100. */
		static constexpr int32 SlowSteps = 6;
		static constexpr int32 FastStep = 5;
		Stepper->Step(Direction * (Stepper->GetMode() == EAcUiStepperMode::Numeric && HeldSteps > SlowSteps ? FastStep : 1));
		return true;
	}
	const int32 Skill = FindFocusedCreationSkill(Side);
	if (Skill == INDEX_NONE)
	{
		return false;
	}
	UAcUiButton* const Button = Direction < 0 ? CreationSkillLowerButtons.FindRef(Skill) : CreationSkillRaiseButtons.FindRef(Skill);
	if (Button && Button->GetIsEnabled() && !bRepeat)
	{
		// The button takes the pad first, so the row that moves to another section takes it along.
		FocusCreateControl(*Button);
		Button->OnClicked.Broadcast();
	}
	return true;
}

bool UAcPreWorldScreen::HandlePadKey(const FKeyEvent& KeyEvent)
{
	const FKey Key = KeyEvent.GetKey();
	if (!AcShellGamepad::IsPadKey(Key) || !PadShell || bDeleteConfirmationOpen)
	{
		return false;
	}
	FAcPreWorldPadShell& Pad = static_cast<FAcPreWorldPadShell&>(*PadShell);
	// From here on the focus goes where the player puts it.
	Pad.RowWait = 0.0f;
	if (Pad.IsLayerOpen())
	{
		return false;
	}
	if (!Pad.IsCreating())
	{
		if (Key == EKeys::Gamepad_FaceButton_Right && !AreRosterControlsHidden() && ServerListButton &&
			ServerListButton->IsVisible() && ServerListButton->GetIsEnabled())
		{
			if (!KeyEvent.IsRepeat())
			{
				HandleServerList();
			}
			return true;
		}
		const int32 Way = KeyEvent.IsRepeat() ? 0 : AcShellGamepad::FindDirection(Key).Y;
		if (Way == 0 || !SelectStage || AreRosterControlsHidden())
		{
			return false;
		}
		// The characters, the buttons under them and Mattekar's links are one column, which goes round. As between two rows,
		// the character moved to is chosen.
		const UAcProjectLinks& Links = SelectStage->GetLinks();
		UAcUiButton& Foot = Links.GetWebsite();
		const TObjectPtr<UAcPreWorldRosterButton>* const First = RosterButtons.FindByPredicate(
			[](const UAcPreWorldRosterButton* Row) { return Row && Row->GetIsEnabled(); });
		if (!First)
		{
			return false;
		}
		if (Way > 0 && (Foot.HasKeyboardFocus() || Links.GetDiscord().HasKeyboardFocus()))
		{
			FocusControl(*First);
			RosterListScroll->ScrollWidgetIntoView(*First);
			ActivateRosterIdentity((*First)->GetCharacterGid());
			return true;
		}
		if (Way < 0 && (*First)->HasKeyboardFocus())
		{
			FocusControl(&Foot);
			return true;
		}
		return false;
	}
	const int32 PageStep = Key == EKeys::Gamepad_LeftShoulder ? -1 : Key == EKeys::Gamepad_RightShoulder ? 1
		: Key == EKeys::Gamepad_FaceButton_Right && CreationPage > 0 ? -1 : 0;
	if (PageStep != 0)
	{
		// The steps end at the first and the last: round from one to the other is no step back.
		const int32 To = FMath::Clamp(CreationPage + PageStep, 0, AC_PREWORLD_CREATION_PAGE_COUNT - 1);
		if (To != CreationPage && (Key != EKeys::Gamepad_FaceButton_Right || !KeyEvent.IsRepeat()))
		{
			SetCreationPage(To);
			FocusPadStep();
		}
		return true;
	}
	const FIntPoint Direction = AcShellGamepad::FindDirection(Key);
	if (Direction.X != 0 && StepPadValue(Direction.X, KeyEvent.IsRepeat()))
	{
		return true;
	}
	if (Direction.X != 0 && !CreateStage)
	{
		// The right stick turns the preview, so these move.
		MoveCreationSideFocus(Direction.X);
		return true;
	}
	if (CreateStage && (Key == EKeys::Gamepad_LeftTrigger || Key == EKeys::Gamepad_RightTrigger))
	{
		FocusPadPanel(Key == EKeys::Gamepad_RightTrigger);
		return true;
	}
	return false;
}

#undef LOCTEXT_NAMESPACE
