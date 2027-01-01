#include "AcSettingsWidget.h"

#include "AcAudioDomain.h"
#include "AcBridgeSubsystem.h"
#include "AcGamepad.h"
#include "AcSettingsPadPane.h"
#include "AcSettingsWidgetHelpers.h"
#include "AcPlayerOptionCatalog.h"
#include "AcSettingsModel.h"
#include "Blueprint/WidgetTree.h"
#include "Components/ScrollBox.h"
#include "Kit/AcUiButtonPrompt.h"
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
using AcSettingsWidgetPrivate::ChordText;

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
		BindingConflictText->SetText(FText::Format(IsGamepadCapture()
			? NSLOCTEXT("MattekarSettings", "BindingCapturePromptGamepad", "Press a button for {1}. Start cancels.")
			: NSLOCTEXT("MattekarSettings", "BindingCapturePromptClear",
				"Press a {0} control for {1} {2}. Escape cancels; Clear removes the binding."),
			BindingDeviceText(BindingCapture.Device), BindingActionText(ActionId),
			BindingSlotText(BindingSlotValue)));
	}
	Model->SetStatus(NSLOCTEXT(
		"MattekarSettings", "WaitingBindingInput", "Waiting for a binding input..."));
}

bool UAcSettingsWidget::HandleCapturedChord(const FAcInputChord& CapturedChord)
{
	UAcSettingsModel* Model = GetSettingsModel();
	FAcInputChord Chord = CapturedChord;
	const FAcInputActionDefinition* CapturedDefinition = AcInputActionCatalog::Find(BindingCapture.ActionId);
	const bool bStickAction = CapturedDefinition && CapturedDefinition->ValueType == EAcInputValueType::Axis2D;
	if (bStickAction && Chord.IsGamepad())
	{
		// #9506: a stick reports one axis or direction at a time; the action takes all of it.
		Chord.Key = AcGamepad::WholeStick(Chord.Key);
	}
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
	if (IsGamepadCapture() && !bStickAction && AcGamepad::IsWholeStick(AcGamepad::WholeStick(Chord.Key)))
	{
		// A push would take the whole stick from Move or Look. It comes again every frame, so it is refused without a sound.
		Model->SetStatus(NSLOCTEXT("MattekarSettings", "ButtonActionTakesNoStick", "This action takes a button, not a stick."));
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
	if (bStickAction && !AcInputActionCatalog::IsChordAllowed(BindingCapture.ActionId, Chord))
	{
		Model->SetStatus(NSLOCTEXT("MattekarSettings", "StickActionNeedsStick", "This action takes a gamepad stick."));
		PlaySettingsCue(*this, EAcInterfaceSoundCue::GeneralError);
		return false;
	}
	if (!AcInputActionCatalog::IsChordAllowed(BindingCapture.ActionId, Chord))
	{
		Model->SetStatus(BindingCapture.ActionId == TEXT("camera.look")
			? NSLOCTEXT("MattekarSettings", "MouseLookNeedsButton",
				"Mouse Look takes the right, middle or a side mouse button.")
			: NSLOCTEXT("MattekarSettings", "MouseLookButtonReserved",
				"The right mouse button can only be assigned to Mouse Look."));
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
		const FText GamepadChange = IsGamepadCapture() ? DescribeGamepadChange(ChangedActionId, Chord) : FText::GetEmpty();
		CancelBindingCapture(!GamepadChange.IsEmpty() ? GamepadChange : Chord.IsValid()
			? FText::Format(NSLOCTEXT("MattekarSettings", "BindingChanged",
				"{0} binding changed to {1}. Apply to commit."),
				BindingActionText(ChangedActionId), ChordText(Chord, IsGamepadCapture()))
			: FText::Format(NSLOCTEXT("MattekarSettings", "BindingCleared",
				"{0} binding cleared. Apply to commit."), BindingActionText(ChangedActionId)));
		ShowBindingChange();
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
			ChordText(Chord, IsGamepadCapture())));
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
	if (ReplaceBindingButton != nullptr)
	{
		ReplaceBindingButton->SetVisibility(ESlateVisibility::Visible);
		if (IsGamepadCapture())
		{
			ReplaceBindingButton->SetKeyboardFocus();
		}
	}
	if (ClearBindingButton != nullptr) { ClearBindingButton->SetVisibility(ESlateVisibility::Collapsed); }
	if (BindingConflictText != nullptr)
	{
		BindingConflictText->SetText(FText::Format(
			NSLOCTEXT("MattekarSettings", "BindingConflictPrompt",
				"{0} is already assigned to {1}. Replace that binding or Cancel?"),
			ChordText(Chord, IsGamepadCapture()), BindingActionText(ConflictAction)));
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
		if (Button != nullptr && Button->GetIsEnabled() &&
			(Button->HasAnyUserFocus() || (PadPane && PadPane->IsEntered() && PadPane->GetControl() == Button)))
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

FText AcSettingsWidgetPrivate::CombatModesText(EAcInputCombatModes Modes)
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

using AcSettingsWidgetPrivate::AddSectionHeading;
using AcSettingsWidgetPrivate::AddVertical;
using AcSettingsWidgetPrivate::MakeBody;

/**
 * A page's binding rows, as catalog indices, by category (#3698, PresentationOrder). The Gamepad page (#9506) puts the
 * actions that come with a button first, in the button table's order; OutLeading is how many. While that page is there,
 * Controls leaves the pad's own actions to it.
 */
static TArray<int32> ListBindingRows(bool bGamepadPage, bool bHasGamepadPage, int32& OutLeading)
{
	const TArray<FAcInputActionDefinition>& Definitions = AcInputActionCatalog::Definitions();
	TArray<int32> Rows;
	if (bGamepadPage)
	{
		for (const AcGamepad::FDefaultButton& Button : AcGamepad::DefaultButtons())
		{
			const int32 Index = Definitions.IndexOfByPredicate(
				[&Button](const FAcInputActionDefinition& Definition) { return Definition.Id == Button.ActionId; });
			if (Index != INDEX_NONE && AcInputActionCatalog::IsListedInSettings(Definitions[Index]))
			{
				Rows.Add(Index);
			}
		}
	}
	OutLeading = Rows.Num();
	for (const int32 Index : AcInputActionCatalog::PresentationOrder())
	{
		const bool bElsewhere = bGamepadPage
			? !AcGamepad::TakesButton(Definitions[Index]) || MakeArrayView(Rows.GetData(), OutLeading).Contains(Index)
			: bHasGamepadPage && Definitions[Index].bGamepadPlay;
		if (!bElsewhere && AcInputActionCatalog::IsListedInSettings(Definitions[Index]))
		{
			Rows.Add(Index);
		}
	}
	return Rows;
}

bool UAcSettingsWidget::AddBindingRows(FName Category, int32 MaxRows)
{
	const TArray<FAcInputActionDefinition>& Definitions = AcInputActionCatalog::Definitions();
	const bool bGamepadPage = Category == TEXT("Gamepad");
	int32 Leading = 0;
	const TArray<int32> Order = ListBindingRows(bGamepadPage, bHasGamepadPage, Leading);
	FAcSettingsPrebuildBehavior::FBindingRows* const Rows = Prebuild.BindingRows.Find(Category);
	for (int32 Added = 0; Rows && Added < MaxRows && Order.IsValidIndex(Rows->Next); ++Added)
	{
		const FAcInputActionDefinition& Definition = Definitions[Order[Rows->Next]];
		if (Rows->Next >= Leading && Rows->LastCategory != static_cast<int32>(Definition.Category))
		{
			Rows->LastCategory = static_cast<int32>(Definition.Category);
			AddBindingCategoryHeading(Definition.Category, bGamepadPage);
		}
		// #2590 PR6: the spell bar's 96 slot keys under a plain heading per tab (#2562's style), the first with a note.
		int32 SlotKeyTab = INDEX_NONE;
		int32 SlotKeySlot = INDEX_NONE;
		if (AcInputActionCatalog::ParseSpellBarSlotKey(Definition.Id, SlotKeyTab, SlotKeySlot) &&
			SlotKeySlot == 0)
		{
			AddSectionHeading(WidgetTree, SettingsRows, *FString::Printf(TEXT("%sSpellBarKeysHeading%d"),
				bGamepadPage ? TEXT("Gamepad") : TEXT(""), SlotKeyTab + 1),
				FText::Format(NSLOCTEXT("MattekarSettings", "SpellBarKeysHeading", "SPELL TAB {0} KEYS"),
					FText::AsNumber(SlotKeyTab + 1)));
			if (SlotKeyTab == 0 && !bGamepadPage)
			{
				AddVertical(SettingsRows, MakeBody(WidgetTree, TEXT("SpellBarKeysNote"),
					NSLOCTEXT("MattekarSettings", "SpellBarKeysNote",
						"Each key casts the spell in that slot of its tab, opening the tab first. None are bound until you set them."),
					true), FMargin(0.0f, 0.0f, 0.0f, 4.0f));
			}
		}
		AddVertical(SettingsRows, MakeBindingRow(Definition, bGamepadPage), FMargin(0.0f, 5.0f));
		++Rows->Next;
	}
	if (Rows && !Order.IsValidIndex(Rows->Next))
	{
		Prebuild.BindingRows.Remove(Category);
	}
	return !HasBindingRowsLeft(Category);
}

void UAcSettingsWidget::AddBindingCategoryHeading(EAcInputCategory Category, bool bGamepadPage)
{
	// #3698: the spell tab keys have a heading per tab instead.
	FText Title;
	FText Note;
	switch (Category)
	{
	case EAcInputCategory::Movement:
		Title = NSLOCTEXT("MattekarSettings", "BindingsMovementHeading", "Movement");
		break;
	case EAcInputCategory::Interaction:
		Title = NSLOCTEXT("MattekarSettings", "BindingsInteractionHeading", "Interaction");
		break;
	case EAcInputCategory::Selection:
		Title = NSLOCTEXT("MattekarSettings", "BindingsSelectionHeading", "Selection");
		break;
	case EAcInputCategory::Emotes:
		Title = NSLOCTEXT("MattekarSettings", "BindingsEmotesHeading", "Emotes");
		break;
	case EAcInputCategory::Camera:
		Title = NSLOCTEXT("MattekarSettings", "BindingsCameraHeading", "Camera");
		break;
	case EAcInputCategory::Interface:
		Title = NSLOCTEXT("MattekarSettings", "BindingsInterfaceHeading", "Interface");
		break;
	case EAcInputCategory::Combat:
		Title = NSLOCTEXT("MattekarSettings", "BindingsCombatHeading", "Combat");
		Note = NSLOCTEXT("MattekarSettings", "BindingsCombatNote",
			"The attack and power keys work in melee and missile mode, where they take the place of any other binding on the same key.");
		break;
	case EAcInputCategory::ItemShortcuts:
		Title = NSLOCTEXT("MattekarSettings", "BindingsItemShortcutsHeading", "Item Shortcuts");
		Note = NSLOCTEXT("MattekarSettings", "BindingsItemShortcutsNote",
			"In magic mode, 1 to 9 cast from the spell bar instead; Ctrl+1 to Ctrl+9 still use the shortcuts.");
		break;
	case EAcInputCategory::Magic:
		Title = NSLOCTEXT("MattekarSettings", "BindingsMagicHeading", "Magic");
		Note = NSLOCTEXT("MattekarSettings", "BindingsMagicNote",
			"These keys work in magic mode, where they take the place of any other binding on the same key.");
		break;
	case EAcInputCategory::SpellTabKeys:
		return;
	case EAcInputCategory::Mods:
		Title = NSLOCTEXT("MattekarSettings", "BindingsModsHeading", "Mods");
		Note = NSLOCTEXT("MattekarSettings", "BindingsModsNote",
			"Keys your mods use. A mod never takes a key that already does something: its row stays empty until you set one.");
		break;
	}
	const FString Name = FString::Printf(TEXT("%sBindingsCategoryHeading%d"), bGamepadPage ? TEXT("Gamepad") : TEXT(""),
		static_cast<int32>(Category));
	AddSectionHeading(WidgetTree, SettingsRows, *Name, Title);
	// The notes are about keys.
	if (!Note.IsEmpty() && !bGamepadPage)
	{
		AddVertical(SettingsRows, MakeBody(WidgetTree, *FString::Printf(TEXT("BindingsCategoryNote%d"),
			static_cast<int32>(Category)), Note, true), FMargin(0.0f, 0.0f, 0.0f, 4.0f));
	}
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
			AcSettingsWidgetPrivate::CombatModesText(Layered.Modes), FText::FromString(Layered.Chord.ToDisplayString()),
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
	// #9506: an action no pad button is bound to shows the default one it has, which a binding here replaces.
	FAcInputChord DefaultButton;
	if (AcGamepad::IsEnabled() && Button.GetDevice() == EAcInputBindingDevice::Gamepad &&
		Button.GetBindingSlot() == EAcInputBindingSlot::Primary && !(DraftChord && DraftChord->IsValid()))
	{
		DefaultButton.Key = AcGamepad::FindDefaultButton(Model.GetDraftBindings(), Button.GetActionId());
		DraftChord = DefaultButton.IsValid() ? &DefaultButton : DraftChord;
	}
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
	const bool bPicture = Button.GetPicture() && DraftChord && DraftChord->IsValid();
	if (Button.GetPicture())
	{
		Button.GetPicture()->SetKeys(bPicture ? DraftChord->Key : FKey(), FText::GetEmpty());
	}
	// Under a picture a blank line, which keeps the button as tall as the rest.
	const FText Label = bPicture ? INVTEXT(" ") : ShortValue;
	const FText Value = DraftChord != nullptr ? FText::FromString(Chord) : Unbound;
	// A label set again restyles the button: only a changed one is set.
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
		bChanged && !Presentation.bChangedMarkersSuppressed
			? NSLOCTEXT("MattekarSettings", "BindingPendingApply", " (pending Apply)") : FText::GetEmpty());
	// Its words say more than its label (the action, the column, how to change it), so they are its tooltip too.
	if (!Button.GetAccessibleLabel().EqualTo(Accessible))
	{
		Button.SetAccessibleLabel(Accessible);
	}
}
