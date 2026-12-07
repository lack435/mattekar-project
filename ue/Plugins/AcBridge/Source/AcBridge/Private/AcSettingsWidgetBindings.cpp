#include "AcSettingsWidget.h"

#include "AcAudioDomain.h"
#include "AcBridgeSubsystem.h"
#include "AcSettingsWidgetHelpers.h"
#include "AcPlayerOptionCatalog.h"
#include "AcSettingsModel.h"
#include "Blueprint/WidgetTree.h"
#include "Components/ScrollBox.h"
#include "Kit/AcUiSlider.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Framework/Application/SlateApplication.h"
#include "InputCoreTypes.h"
#include "MattekarSettingsSubsystem.h"

namespace
{
	void PlaySettingsCue(UAcSettingsWidget& Widget, EAcInterfaceSoundCue Cue)
	{
		if (UWorld* World = Widget.GetWorld())
		{
			if (UAcBridgeSubsystem* Bridge = World->GetSubsystem<UAcBridgeSubsystem>())
			{
				if (UAcAudioDomain* Audio = Bridge->GetDomain<UAcAudioDomain>())
				{
					Audio->PlayInterfaceSound(Cue);
				}
			}
		}
	}
}

using AcSettingsWidgetPrivate::BindingDeviceText;
using AcSettingsWidgetPrivate::BindingActionText;
using AcSettingsWidgetPrivate::BindingSlotText;

void UAcSettingsWidget::BeginBindingCapture(FName ActionId,
	EAcInputBindingDevice Device, EAcInputBindingSlot BindingSlotValue)
{
	UAcSettingsModel* Model = GetSettingsModel();
	if (SettingsSubsystem == nullptr || Model == nullptr)
	{
		return;
	}
	const FAcLocalAccountScope& Scope = SettingsSubsystem->GetAccountBindingScope();
	if (!Scope.bWritable)
	{
		Model->SetStatus(NSLOCTEXT("MattekarSettings", "BindingsReadOnly",
			"Bindings cannot be changed on this machine."));
		PlaySettingsCue(*this, EAcInterfaceSoundCue::GeneralError);
		return;
	}
	BindingCapture.ActionId = ActionId;
	BindingCapture.Device = Device;
	BindingCapture.Slot = BindingSlotValue;
	BindingCapture.bActive = true;
	BindingCapture.PendingModifierKey = FKey();
	BindingCapture.bBareModifierEligible = false;
	BindingCapture.bMultipleModifiers = false;
	BindingCapture.PendingConflictChord = FAcInputChord();
	if (BindingConflictPanel != nullptr) { BindingConflictPanel->SetVisibility(ESlateVisibility::Visible); }
	if (ReplaceBindingButton != nullptr) { ReplaceBindingButton->SetVisibility(ESlateVisibility::Collapsed); }
	if (ClearBindingButton != nullptr) { ClearBindingButton->SetVisibility(ESlateVisibility::Visible); }
	if (BindingConflictText != nullptr)
	{
		// #2637: every key binds (Delete and Backspace too), so clearing is the Clear button under this line.
		BindingConflictText->SetText(FText::Format(
			NSLOCTEXT("MattekarSettings", "BindingCapturePromptClear",
				"Press a {0} control for {1} {2}. Escape cancels; Clear removes the binding."),
			BindingDeviceText(BindingCapture.Device), BindingActionText(ActionId),
			BindingSlotText(BindingSlotValue)));
	}
	Model->SetStatus(NSLOCTEXT(
		"MattekarSettings", "WaitingBindingInput", "Waiting for a binding input..."));
}

bool UAcSettingsWidget::HandleCapturedChord(const FAcInputChord& Chord)
{
	UAcSettingsModel* Model = GetSettingsModel();
	if (!BindingCapture.bActive || SettingsSubsystem == nullptr || Model == nullptr)
	{
		return false;
	}
	if (Chord.IsValid() && Chord.IsGamepad() !=
		(BindingCapture.Device == EAcInputBindingDevice::Gamepad))
	{
		Model->SetStatus(BindingCapture.Device == EAcInputBindingDevice::Gamepad
			? NSLOCTEXT("MattekarSettings", "NeedGamepadControl",
				"Press a gamepad control for this column.")
			: NSLOCTEXT("MattekarSettings", "NeedKeyboardMouseControl",
				"Press a keyboard or mouse control for this column."));
		PlaySettingsCue(*this, EAcInterfaceSoundCue::GeneralError);
		return false;
	}
	if (const FAcInputActionDefinition* Definition =
		AcInputActionCatalog::Find(BindingCapture.ActionId);
		Definition != nullptr && Definition->ValueType == EAcInputValueType::Digital &&
		Chord.IsValid() && Chord.Key.IsAnalog())
	{
		Model->SetStatus(NSLOCTEXT("MattekarSettings", "DigitalActionNeedsButton",
			"This digital action requires a key or button, not an analog axis."));
		PlaySettingsCue(*this, EAcInterfaceSoundCue::GeneralError);
		return false;
	}
	if (!AcInputActionCatalog::IsChordAllowed(BindingCapture.ActionId, Chord))
	{
		// #3699: mouse-look takes a mouse-look button, and those buttons are mouse-look's alone.
		Model->SetStatus(BindingCapture.ActionId == TEXT("camera.look")
			? NSLOCTEXT("MattekarSettings", "MouseLookNeedsButton",
				"Mouse Look takes the right, middle or a side mouse button.")
			: NSLOCTEXT("MattekarSettings", "MouseLookButtonReserved",
				"That mouse button can only be Mouse Look."));
		PlaySettingsCue(*this, EAcInterfaceSoundCue::GeneralError);
		return false;
	}
	FName ConflictAction;
	EAcInputBindingDevice ConflictDevice = EAcInputBindingDevice::KeyboardMouse;
	EAcInputBindingSlot ConflictSlot = EAcInputBindingSlot::Primary;
	if (SettingsSubsystem->TrySetDraftBinding(BindingCapture.ActionId, BindingCapture.Device,
		BindingCapture.Slot, Chord, ConflictAction, ConflictDevice, ConflictSlot))
	{
		const FName ChangedActionId = BindingCapture.ActionId;
		const EAcInputBindingDevice ChangedDevice = BindingCapture.Device;
		const EAcInputBindingSlot ChangedSlot = BindingCapture.Slot;
		CancelBindingCapture(Chord.IsValid()
			? FText::Format(NSLOCTEXT("MattekarSettings", "BindingChanged",
				"{0} binding changed to {1}. Apply to commit."),
				BindingActionText(ChangedActionId), FText::FromString(Chord.ToDisplayString()))
			: FText::Format(NSLOCTEXT("MattekarSettings", "BindingCleared",
				"{0} binding cleared. Apply to commit."), BindingActionText(ChangedActionId)));
		RebuildSettingsRows();
		FocusBindingButton(ChangedActionId, ChangedDevice, ChangedSlot);
		return true;
	}
	const FAcInputActionDefinition* ConflictDefinition =
		AcInputActionCatalog::Find(ConflictAction);
	if (ConflictDefinition != nullptr && !ConflictDefinition->bRebindable)
	{
		CancelBindingCapture(FText::Format(
			NSLOCTEXT("MattekarSettings", "BindingReserved",
				"{0} is reserved by a fixed input contract and cannot be rebound."),
			FText::FromString(Chord.ToDisplayString())));
		PlaySettingsCue(*this, EAcInterfaceSoundCue::GeneralError);
		return false;
	}
	if (ConflictDefinition == nullptr)
	{
		CancelBindingCapture(NSLOCTEXT("MattekarSettings", "BindingDraftLocked",
			"Binding change is unavailable while the settings draft is locked."));
		PlaySettingsCue(*this, EAcInterfaceSoundCue::GeneralError);
		return false;
	}
	BindingCapture.bActive = false;
	BindingCapture.PendingConflictChord = Chord;
	if (BindingConflictPanel != nullptr) { BindingConflictPanel->SetVisibility(ESlateVisibility::Visible); }
	if (ReplaceBindingButton != nullptr) { ReplaceBindingButton->SetVisibility(ESlateVisibility::Visible); }
	if (ClearBindingButton != nullptr) { ClearBindingButton->SetVisibility(ESlateVisibility::Collapsed); }
	if (BindingConflictText != nullptr)
	{
		BindingConflictText->SetText(FText::Format(
			NSLOCTEXT("MattekarSettings", "BindingConflictPrompt",
				"{0} is already assigned to {1}. Replace that binding or Cancel?"),
			FText::FromString(Chord.ToDisplayString()), BindingActionText(ConflictAction)));
	}
	Model->SetStatus(NSLOCTEXT("MattekarSettings", "BindingConflictStatus",
		"Binding conflict requires Replace or Cancel."));
	PlaySettingsCue(*this, EAcInterfaceSoundCue::DialogQuery);
	return false;
}

bool UAcSettingsWidget::FocusBindingButton(FName ActionId,
	EAcInputBindingDevice Device, EAcInputBindingSlot BindingSlotValue)
{
	for (UAcSettingsBindingButton* Button : BindingButtons)
	{
		if (Button != nullptr && Button->GetActionId() == ActionId &&
			Button->GetDevice() == Device &&
			Button->GetBindingSlot() == BindingSlotValue)
		{
			Button->SetKeyboardFocus();
			if (SettingsScroll != nullptr)
			{
				SettingsScroll->ScrollWidgetIntoView(
					Button, true, EDescendantScrollDestination::Center);
			}
			return true;
		}
	}
	return false;
}

void UAcSettingsWidget::CancelBindingCapture(const FText& Status)
{
	BindingCapture.bActive = false;
	BindingCapture.ActionId = NAME_None;
	BindingCapture.PendingModifierKey = FKey();
	BindingCapture.bBareModifierEligible = false;
	BindingCapture.bMultipleModifiers = false;
	BindingCapture.PendingConflictChord = FAcInputChord();
	if (BindingConflictPanel != nullptr) { BindingConflictPanel->SetVisibility(ESlateVisibility::Collapsed); }
	if (!Status.IsEmpty() && SettingsSubsystem != nullptr &&
		SettingsSubsystem->GetSettingsModel() != nullptr)
	{
		SettingsSubsystem->GetSettingsModel()->SetStatus(Status);
	}
}

void UAcSettingsWidget::BuildBindingCapturePrompt(UVerticalBox& Panel)
{
	BindingConflictPanel = WidgetTree->ConstructWidget<UVerticalBox>(
		UVerticalBox::StaticClass(), TEXT("BindingConflictPanel"));
	BindingConflictText = AcSettingsWidgetPrivate::MakeBody(
		WidgetTree, TEXT("BindingConflictText"), FText::GetEmpty());
	AcSettingsWidgetPrivate::AddVertical(BindingConflictPanel, BindingConflictText, FMargin(0.0f, 3.0f));
	UHorizontalBox* Actions = WidgetTree->ConstructWidget<UHorizontalBox>(
		UHorizontalBox::StaticClass(), TEXT("BindingConflictActions"));
	ReplaceBindingButton = MakeActionButton(TEXT("ReplaceBinding"),
		NSLOCTEXT("MattekarSettings", "ReplaceBinding", "Replace"), true);
	// Every key binds while a capture waits (Delete too), so clearing is this button, shown only then.
	ClearBindingButton = MakeActionButton(TEXT("ClearBinding"),
		NSLOCTEXT("MattekarSettings", "ClearBinding", "Clear"));
	ClearBindingButton->SetTooltip(NSLOCTEXT("MattekarSettings", "ClearBindingTooltip",
		"Remove this binding (it shows None). Apply to commit."), false);
	CancelBindingConflictButton = MakeActionButton(TEXT("CancelBindingConflict"),
		NSLOCTEXT("MattekarSettings", "CancelBinding", "Cancel"));
	ReplaceBindingButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleReplaceBinding);
	ClearBindingButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleClearBinding);
	CancelBindingConflictButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleCancelBindingConflict);
	for (UButton* Button : {ReplaceBindingButton.Get(), ClearBindingButton.Get(), CancelBindingConflictButton.Get()})
	{
		if (UHorizontalBoxSlot* ActionSlot = Actions->AddChildToHorizontalBox(Button))
		{
			ActionSlot->SetPadding(FMargin(3.0f));
		}
	}
	AcSettingsWidgetPrivate::AddVertical(BindingConflictPanel, Actions);
	BindingConflictPanel->SetVisibility(ESlateVisibility::Collapsed);
	AcSettingsWidgetPrivate::AddVertical(&Panel, BindingConflictPanel, FMargin(0.0f, 4.0f, 0.0f, 0.0f));
}

void UAcSettingsWidget::HandleClearBinding()
{
	if (!BindingCapture.bActive)
	{
		return;
	}
	BindingCapture.PendingModifierKey = FKey();
	BindingCapture.bBareModifierEligible = false;
	BindingCapture.bMultipleModifiers = false;
	HandleCapturedChord(FAcInputChord());
}

bool UAcSettingsWidget::ClearFocusedBinding()
{
	if (BindingCapture.bActive || BindingCapture.PendingConflictChord.IsValid())
	{
		return false;
	}
	for (const UAcSettingsBindingButton* Button : BindingButtons)
	{
		if (Button != nullptr && Button->GetIsEnabled() && Button->HasAnyUserFocus())
		{
			BindingCapture.ActionId = Button->GetActionId();
			BindingCapture.Device = Button->GetDevice();
			BindingCapture.Slot = Button->GetBindingSlot();
			BindingCapture.bActive = true;
			HandleCapturedChord(FAcInputChord());
			return true;
		}
	}
	return false;
}

bool UAcSettingsWidget::IsCapturePromptButtonAt(const FVector2D& ScreenPosition) const
{
	for (const UAcUiButton* Button : {ClearBindingButton.Get(), CancelBindingConflictButton.Get()})
	{
		if (Button != nullptr && Button->IsVisible() && Button->GetCachedWidget().IsValid() &&
			Button->GetCachedGeometry().IsUnderLocation(ScreenPosition))
		{
			return true;
		}
	}
	return false;
}

static FText CombatModesText(EAcInputCombatModes Modes)
{
	if (Modes == EAcInputCombatModes::MeleeOrMissile)
	{
		return NSLOCTEXT("MattekarSettings", "CombatModesMeleeMissile", "melee and missile mode");
	}
	TArray<FText> Names;
	if (EnumHasAnyFlags(Modes, EAcInputCombatModes::Peace))
	{
		Names.Add(NSLOCTEXT("MattekarSettings", "CombatModePeace", "peace"));
	}
	if (EnumHasAnyFlags(Modes, EAcInputCombatModes::Melee))
	{
		Names.Add(NSLOCTEXT("MattekarSettings", "CombatModeMelee", "melee"));
	}
	if (EnumHasAnyFlags(Modes, EAcInputCombatModes::Missile))
	{
		Names.Add(NSLOCTEXT("MattekarSettings", "CombatModeMissile", "missile"));
	}
	if (EnumHasAnyFlags(Modes, EAcInputCombatModes::Magic))
	{
		Names.Add(NSLOCTEXT("MattekarSettings", "CombatModeMagic", "magic"));
	}
	return FText::Format(NSLOCTEXT("MattekarSettings", "CombatModesList", "{0} mode"),
		FText::Join(NSLOCTEXT("MattekarSettings", "CombatModesSeparator", ", "), Names));
}

static bool IsDefaultChord(FName ActionId, const FAcInputChord& Chord)
{
	const FAcInputActionDefinition* Definition = AcInputActionCatalog::Find(ActionId);
	return Definition != nullptr && Definition->Defaults.ContainsByPredicate(
		[&Chord](const FAcInputDefaultBinding& Default) { return Default.Chord.Equals(Chord); });
}

void UAcSettingsWidget::RefreshBindingLayerNote(FName ActionId, UTextBlock& Note, const UAcSettingsModel& Model) const
{
	TArray<FText> Lines;
	for (const AcInputActionCatalog::FAcInputLayeredBinding& Layered :
		AcInputActionCatalog::FindLayeredBindings(Model.GetDraftBindings(), ActionId))
	{
		// The default layout's own layering (1-9, the attack keys) is the category headings' to explain; a row says
		// only what a rebind made.
		if (IsDefaultChord(ActionId, Layered.Chord) && IsDefaultChord(Layered.OverridingAction, Layered.Chord))
		{
			continue;
		}
		Lines.Add(FText::Format(NSLOCTEXT("MattekarSettings", "BindingLayerNote", "In {0}, {1} is {2}."),
			CombatModesText(Layered.Modes), FText::FromString(Layered.Chord.ToDisplayString()),
			BindingActionText(Layered.OverridingAction)));
	}
	const FText Text = FText::Join(FText::FromString(TEXT("\n")), Lines);
	if (!Note.GetText().EqualTo(Text))
	{
		Note.SetText(Text);
	}
	Note.SetVisibility(Lines.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::SelfHitTestInvisible);
}

void UAcSettingsWidget::RefreshBindingButton(UAcSettingsBindingButton& Button, const UAcSettingsModel& Model)
{
	const FAcInputChord* DraftChord = Model.GetDraftBindings().Find(
		Button.GetActionId(), Button.GetDevice(), Button.GetBindingSlot());
	const FAcInputChord* CommittedChord = Model.GetCommittedBindings().Find(
		Button.GetActionId(), Button.GetDevice(), Button.GetBindingSlot());
	const bool bChanged = DraftChord != nullptr && CommittedChord != nullptr &&
		!DraftChord->Equals(*CommittedChord);
	const FString Chord = DraftChord != nullptr ? DraftChord->ToDisplayString() : FString();
	// #2511: a page shown again refreshes every button; one whose binding did not move keeps its words.
	if (!Button.SetShownBinding(DraftChord != nullptr, Chord, bChanged, Presentation.bChangedMarkersSuppressed))
	{
		return;
	}
	const FText Unbound = NSLOCTEXT("MattekarSettings", "Unbound", "None");
	// #3718: the label is the key cap's short words ("MMB", "Wheel"), so a long key name is not shrunk to fit the
	// column; the tooltip and accessible label below keep the full name.
	const FText ShortValue = DraftChord != nullptr ? FText::FromString(DraftChord->ToShortDisplayString()) : Unbound;
	const FText Value = DraftChord != nullptr ? FText::FromString(Chord) : Unbound;
	// A label set again restyles the button: only a changed one is set.
	const FText Label = AcSettingsWidgetPrivate::ValueWithChanged(
		ShortValue, bChanged, Presentation.bChangedMarkersSuppressed);
	if (!Button.GetLabel().EqualTo(Label))
	{
		Button.SetLabel(Label);
	}
	const FAcInputActionDefinition* Definition = AcInputActionCatalog::Find(Button.GetActionId());
	const FText ActionLabel = Definition != nullptr
		? Definition->DisplayName : FText::FromName(Button.GetActionId());
	const FText Accessible = FText::Format(
		NSLOCTEXT("MattekarSettings", "BindingAccessibleStateClear",
			"{0}, {1} {2}, current {3}{4}. Activate to capture a replacement; Delete clears it."),
		ActionLabel, BindingDeviceText(Button.GetDevice()),
		BindingSlotText(Button.GetBindingSlot()), Value,
		AcSettingsWidgetPrivate::ChangedText(bChanged, Presentation.bChangedMarkersSuppressed));
	// Its words say more than its label (the action, the column, how to change it), so they are its tooltip too.
	if (!Button.GetAccessibleLabel().EqualTo(Accessible))
	{
		Button.SetAccessibleLabel(Accessible);
	}
}
