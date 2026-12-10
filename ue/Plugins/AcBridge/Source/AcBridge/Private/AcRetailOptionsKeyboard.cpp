#include "AcRetailOptionsDomain.h"

#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcCore/AcUiDialog.h"
#include "AcLegacyViewDomain.h"
#include "AcLegacyViewUtilities.h"
#include "AcOptionsRetailLayout.h"
#include "AcOriginalViewKeymap.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailDialogSurface.h"
#include "AcRetailKeyboardLayout.h"
#include "AcRetailUiDomain.h"
#include "AcRetailWindowSurface.h"
#include "Containers/ArrayView.h"
#include "Input/Events.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

struct FAcRetailKeyboardDraft
{
	FAcOriginalViewKeymap Keymap;
	TArray<FName> RowActions;
	FKey HeldModifier;
	TOptional<FAcInputChord> Replacement;
	int32 Tab = 0;
	int32 CapturedRow = INDEX_NONE;
	int32 CapturedSlot = INDEX_NONE;
	bool bMultipleModifiers = false;

	void EndCapture()
	{
		HeldModifier = FKey();
		Replacement.Reset();
		CapturedRow = INDEX_NONE;
		CapturedSlot = INDEX_NONE;
		bMultipleModifiers = false;
	}
};

namespace
{
	struct FKeyboardCommand
	{
		uint32 Action = 0;
		uint32 Label = 0;
	};

	struct FKeyboardCommandGroup
	{
		int32 Tab = 0;
		uint32 InputMap = 0;
		uint32 Header = 0;
		TConstArrayView<FKeyboardCommand> Commands;
	};

	struct FNativeKeyboardAction
	{
		uint32 InputMap = 0;
		uint32 Action = 0;
		const TCHAR* Name = nullptr;
	};
}

#include "AcRetailKeyboardCommands.inl"

// The actions the native client implements directly. Client-dispatched actions use their catalog map and action.
static constexpr FNativeKeyboardAction NativeKeyboardActions[] = {
	{4, 0x29, TEXT("move.forward")},
	{4, 0x32, TEXT("move.run")},
	{4, 0x2A, TEXT("move.backward")},
	{4, 0x2C, TEXT("move.strafe_right")},
	{4, 0x2D, TEXT("move.strafe_left")},
	{4, 0x2E, TEXT("move.turn_right")},
	{4, 0x2F, TEXT("move.turn_left")},
	{4, 0x31, TEXT("move.jump")},
	{4, 0x10000096, TEXT("combat.sit")},
	{5, 0x33, TEXT("camera.move_toward")},
	{5, 0x34, TEXT("camera.move_away")},
	{5, 0x35, TEXT("camera.rotate_left")},
	{5, 0x36, TEXT("camera.rotate_right")},
	{5, 0x37, TEXT("camera.rotate_up")},
	{5, 0x38, TEXT("camera.rotate_down")},
	{5, 0x39, TEXT("camera.view_default")},
	{5, 0x3A, TEXT("camera.first_person")},
	{5, 0x3B, TEXT("camera.look_down")},
	{5, 0x3C, TEXT("camera.map_view")},
	{5, 0x3D, TEXT("camera.look")},
	{5, 0x3E, TEXT("camera.alternate_mode")},
	{0x10000002, 0x1000005A, TEXT("combat.toggle")},
	{0x10000003, 0x1000005B, TEXT("combat.power_decrease")},
	{0x10000003, 0x1000005C, TEXT("combat.power_increase")},
	{0x10000003, 0x1000005D, TEXT("combat.attack_low")},
	{0x10000003, 0x1000005E, TEXT("combat.attack_medium")},
	{0x10000003, 0x1000005F, TEXT("combat.attack_high")},
	{0x10000004, 0x100000EF, TEXT("combat.power_decrease")},
	{0x10000004, 0x100000F0, TEXT("combat.power_increase")},
	{0x10000004, 0x100000F1, TEXT("combat.attack_low")},
	{0x10000004, 0x100000F2, TEXT("combat.attack_medium")},
	{0x10000004, 0x100000F3, TEXT("combat.attack_high")},
	{0x10000005, 0x10000060, TEXT("spell.cast_selected")},
	{0x10000005, 0x10000061, TEXT("spell.select_previous")},
	{0x10000005, 0x10000062, TEXT("spell.select_next")},
	{0x10000005, 0x10000063, TEXT("spell_tab.previous")},
	{0x10000005, 0x10000064, TEXT("spell_tab.next")},
	{0x10000005, 0x10000102, TEXT("spell.select_first")},
	{0x10000005, 0x10000103, TEXT("spell.select_last")},
	{0x10000005, 0x10000104, TEXT("spell_tab.first")},
	{0x10000005, 0x10000105, TEXT("spell_tab.last")},
	{0x10000007, 0x1000002D, TEXT("selected.split_stack")},
	{0x10000009, 0x55, TEXT("ui.screenshot")},
	{0x10000009, 0x1000000D, TEXT("ui.social")},
	{0x10000009, 0x1000000E, TEXT("ui.allegiance")},
	{0x10000009, 0x1000000F, TEXT("ui.fellowship")},
	{0x10000009, 0x10000011, TEXT("ui.magic")},
	{0x10000009, 0x10000012, TEXT("ui.spell_components")},
	{0x10000009, 0x10000014, TEXT("ui.attributes")},
	{0x10000009, 0x10000015, TEXT("ui.skills")},
	{0x10000009, 0x10000016, TEXT("ui.map")},
	{0x10000009, 0x10000019, TEXT("ui.inventory")},
	{0x10000009, 0x1000001A, TEXT("ui.options")},
	{0x1000000A, 0x10000023, TEXT("ui.chat_focus")},
	{0x1000000C, 0x1000010D, TEXT("item_shortcut.create")},
	{0x1000000D, 0x10000024, TEXT("ui.chat_entry_toggle")},
};

static FName FindKeyboardAction(uint32 InputMap, uint32 Action)
{
	for (const FNativeKeyboardAction& Native : NativeKeyboardActions)
	{
		if (Native.InputMap == InputMap && Native.Action == Action)
		{
			return FName(Native.Name);
		}
	}
	if (InputMap == 0x10000005 && Action >= 0x10000065 && Action <= 0x1000006D)
	{
		return FName(*FString::Printf(TEXT("action_bar.%u"), Action - 0x10000064));
	}
	if (InputMap == 0x1000000C && Action >= 0x10000042 && Action <= 0x1000004D)
	{
		return FName(*FString::Printf(TEXT("item_shortcut.%u"), Action - 0x10000041));
	}
	if (InputMap == 0x1000000C && Action >= 0x10000132 && Action <= 0x10000137)
	{
		return FName(*FString::Printf(TEXT("item_shortcut.%u"), Action - 0x10000132 + 13));
	}
	if (InputMap == 0x10000009 && Action >= 0x10000114 && Action <= 0x10000117)
	{
		return FName(*FString::Printf(TEXT("ui.floating_chat.%u"), Action - 0x10000113));
	}
	const FAcInputActionDefinition* Definition = AcInputActionCatalog::Definitions().FindByPredicate(
		[InputMap, Action](const FAcInputActionDefinition& Candidate)
		{
			return Candidate.RetailInputMap == InputMap && Candidate.RetailAction == Action;
		});
	return Definition ? Definition->Id : NAME_None;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailKeyboardWorldBindingTest,
	"Mattekar.UI.OriginalView.RetailUiHost.Options.WorldBinding",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailKeyboardWorldBindingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FAcOriginalViewKeymap Factory;
	const FName World = FindKeyboardAction(AcRetailInputMap::UiCommands, 0x10000016);
	TestEqual(TEXT("the World panel row edits the routed binding"), World, FName(TEXT("ui.map")));
	TestTrue(TEXT("the World panel row can be rebound"), FAcOriginalViewKeymap::IsEditable(World, 0));
	const FAcInputChord* Chord = Factory.Find(World, 0);
	TestTrue(TEXT("the World panel row displays F10"), Chord && Chord->Key == EKeys::F10);
	TestEqual(TEXT("the separate Map page row does not alias the World shortcut"),
		FindKeyboardAction(AcRetailInputMap::UiCommands, 0x10000017), NAME_None);
	return true;
}
#endif

static FAcInputChord FixedAlternateCameraChord(uint32 InputMap, uint32 Action)
{
	// The held alternate camera mode reads the four physical arrows directly.
	if (InputMap == 6 && Action >= 0x35 && Action <= 0x38)
	{
		const FKey Arrows[] = {EKeys::Left, EKeys::Right, EKeys::Up, EKeys::Down};
		FAcInputChord Chord;
		Chord.Key = Arrows[Action - 0x35];
		return Chord;
	}
	return {};
}

static void AddKeyboardLabel(FAcRetailListRow& Row, uint32 ElementId, FString Label, bool bGhosted)
{
	FAcRetailListField& Field = Row.Fields.AddDefaulted_GetRef();
	Field.ElementId = ElementId;
	Field.Text = MoveTemp(Label);
	if (bGhosted)
	{
		Field.bGhosted = true;
	}
}

static void AddKeyboardCommand(TArray<FAcRetailListRow>& Rows, const IAcOriginalViewRetailWindow& RetailWindow,
	FAcRetailKeyboardDraft& Draft, uint32 InputMap, const FKeyboardCommand& Command)
{
	FAcRetailListRow& Row = Rows.AddDefaulted_GetRef();
	Row.TemplateKey = AcRetailKeyboard::Command;
	AddKeyboardLabel(Row, Row.TemplateKey, RetailWindow.ResolveTableText(AcRetailKeyboard::CommandStrings, Command.Label), false);
	const FName Action = FindKeyboardAction(InputMap, Command.Action);
	const int32 RowIndex = Draft.RowActions.Add(Action);
	const FAcInputChord FixedChord = FixedAlternateCameraChord(InputMap, Command.Action);
	static_assert(UE_ARRAY_COUNT(AcRetailKeyboard::MappingSlots) == FAcOriginalViewKeymap::SlotCount);
	for (int32 Index = 0; Index < FAcOriginalViewKeymap::SlotCount; ++Index)
	{
		const FAcInputChord* Chord = Draft.Keymap.Find(Action, Index);
		if (!Chord && Index == 0)
		{
			Chord = &FixedChord;
		}
		const bool bCapturing = Draft.CapturedRow == RowIndex && Draft.CapturedSlot == Index;
		FString Label = Chord && Chord->IsValid() ? Chord->ToShortDisplayString() : FString();
		if (bCapturing)
		{
			Label = TEXT("Press a key or button");
		}
		AddKeyboardLabel(Row, AcRetailKeyboard::MappingSlots[Index], MoveTemp(Label),
			!FAcOriginalViewKeymap::IsEditable(Action, Index));
	}
}

static TArray<FAcRetailListRow> BuildKeyboardRows(const IAcOriginalViewRetailWindow& RetailWindow,
	FAcRetailKeyboardDraft& Draft)
{
	TArray<FAcRetailListRow> Rows;
	Draft.RowActions.Reset();
	for (const FKeyboardCommandGroup& Group : KeyboardGroups)
	{
		if (Group.Tab != Draft.Tab)
		{
			continue;
		}
		if (Group.Header)
		{
			FAcRetailListRow& Header = Rows.AddDefaulted_GetRef();
			Draft.RowActions.Add(NAME_None);
			Header.TemplateKey = AcRetailKeyboard::Heading;
			AddKeyboardLabel(Header, Header.TemplateKey,
				RetailWindow.ResolveTableText(AcRetailKeyboard::CommandStrings, Group.Header), false);
		}
		for (const FKeyboardCommand& Command : Group.Commands)
		{
			AddKeyboardCommand(Rows, RetailWindow, Draft, Group.InputMap, Command);
		}
	}
	return Rows;
}

void UAcRetailOptionsDomain::OpenKeyboard()
{
	UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	const UAcLegacyViewDomain* Legacy = Subsystem ? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
	UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	const TSharedPtr<const IAcOriginalViewUiAppearance> Appearance =
		Host && Host->IsHosting() && Legacy && Input && Input->AreOriginalViewBindingsActive()
			? Legacy->GetNativeUiPreviewAppearance() : nullptr;
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (!Appearance || !World || KeyboardSurface)
	{
		return;
	}
	const TSharedRef<FAcRetailKeyboardDraft> Draft = MakeShared<FAcRetailKeyboardDraft>();
	if (!Input->CopyOriginalViewKeymap(Draft->Keymap))
	{
		return;
	}
	KeyboardWindow = Appearance->CreateRetailWindow(AcRetailKeyboard::Layout, AcRetailKeyboard::Root);
	if (!KeyboardWindow)
	{
		return;
	}
	KeyboardSurface = CreateWidget<UAcRetailWindowSurface>(World, UAcRetailWindowSurface::StaticClass());
	if (!KeyboardSurface)
	{
		KeyboardWindow.Reset();
		return;
	}
	KeyboardDraft = Draft;
	KeyboardWindow->SetVisible(AcRetailKeyboard::Root, true);
	for (const AcRetailKeyboard::FTab& Tab : AcRetailKeyboard::Tabs)
	{
		KeyboardWindow->RegisterTabButton(Tab.Button);
	}
	KeyboardWindow->SetChildVisible(AcRetailKeyboard::Contents, AcRetailKeyboard::ListTemplate, false);
	KeyboardWindow->AddTemplateChild(AcRetailKeyboard::Contents, AcRetailKeyboard::Layout,
		AcRetailKeyboard::ListTemplate, AcRetailKeyboard::HostedList, FIntRect(0, 18, 570, 363));
	KeyboardWindow->SetText(AcRetailKeyboard::FileName, TEXT("Original View"));
	for (const uint32 Button : {AcRetailKeyboard::Load, AcRetailKeyboard::SaveAs})
	{
		KeyboardWindow->SetGhosted(Button, true);
	}
	const TWeakObjectPtr<UAcRetailOptionsDomain> Weak(this);
	KeyboardSurface->OnButtonClicked = [Weak](uint32 ElementId)
	{
		if (UAcRetailOptionsDomain* Domain = Weak.Get())
		{
			Domain->HandleKeyboardButton(ElementId);
		}
	};
	KeyboardSurface->OnEditKey = [Weak](const FKeyEvent& Event)
	{
		if (UAcRetailOptionsDomain* Domain = Weak.Get())
		{
			Domain->HandleKeyboardKey(Event);
		}
		return true;
	};
	KeyboardSurface->OnEditCharacter = [](TCHAR) { return true; };
	KeyboardSurface->SetBindingCaptureQuery([Weak]
	{
		const UAcRetailOptionsDomain* Domain = Weak.Get();
		return Domain && Domain->KeyboardDraft && Domain->KeyboardDraft->CapturedSlot != INDEX_NONE &&
			!Domain->KeyboardDraft->Replacement;
	});
	KeyboardSurface->OnEditKeyUp = [Weak](const FKeyEvent& Event)
	{
		if (UAcRetailOptionsDomain* Domain = Weak.Get())
		{
			Domain->HandleKeyboardKeyRelease(Event);
		}
		return true;
	};
	KeyboardSurface->OnEditPressed = [Weak](const FIntPoint& Pixel)
	{
		UAcRetailOptionsDomain* Domain = Weak.Get();
		return Domain && Domain->HandleKeyboardPress(Pixel, false);
	};
	KeyboardSurface->OnRightPressed = [Weak](const FIntPoint& Pixel)
	{
		// The keyboard dialog keeps every press, as its left presses.
		if (UAcRetailOptionsDomain* Domain = Weak.Get())
		{
			Domain->HandleKeyboardPress(Pixel, true);
		}
		return true;
	};
	// The keyboard dialog keeps every press: it stands over the game alone.
	KeyboardSurface->OnPressed = [](const FIntPoint&) { return true; };
	KeyboardSurface->Bind(KeyboardWindow);
	SetOpen(false);
	if (Surface)
	{
		Host->ReleasePanelPage(*Surface);
	}
	Host->HostDialog(*KeyboardSurface, AcRetailKeyboard::RootSize);
	ShowKeyboardTab(0);
	Input->SetRetailKeyboardInputBlocked(true);
	KeyboardSurface->BeginKeyboardEdit();
}

void UAcRetailOptionsDomain::CloseKeyboard()
{
	if (KeyboardPrompt)
	{
		KeyboardPrompt->HideDialog();
		KeyboardPrompt = nullptr;
	}
	if (KeyboardSurface)
	{
		KeyboardSurface->EndKeyboardEdit();
		if (UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr)
		{
			Input->SetRetailKeyboardInputBlocked(false);
		}
		if (UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr)
		{
			Host->ReleaseWindow(*KeyboardSurface);
		}
		KeyboardSurface->Bind(nullptr);
		KeyboardSurface = nullptr;
	}
	KeyboardWindow.Reset();
	KeyboardDraft.Reset();
}

void UAcRetailOptionsDomain::HandleKeyboardKey(const FKeyEvent& Event)
{
	if (!KeyboardDraft || !Subsystem || Event.IsRepeat())
	{
		return;
	}
	const UAcBridgeInput* Input = Subsystem->GetInputSource();
	if (Input && Input->MatchesCommittedAction(AcLegacyViewPrivate::OriginalViewToggleAction, Event))
	{
		if (UAcLegacyViewDomain* Legacy = Subsystem->GetDomain<UAcLegacyViewDomain>())
		{
			Legacy->RequestToggle();
		}
		return;
	}
	const FKey Key = Event.GetKey();
	if (KeyboardPrompt && KeyboardPrompt->IsShowingDialog())
	{
		if (Key == EKeys::Enter || Key == EKeys::Escape)
		{
			AnswerKeyboardPrompt(Key == EKeys::Enter);
		}
		return;
	}
	if (KeyboardDraft->CapturedSlot == INDEX_NONE)
	{
		if (Key == EKeys::Escape || (Input && Input->MatchesCommittedAction(TEXT("ui.options"), Event)))
		{
			CloseKeyboard();
		}
		return;
	}
	if (Key == EKeys::Escape)
	{
		KeyboardDraft->EndCapture();
		RefreshKeyboardRows(false);
		return;
	}
	if (AcInputActionCatalog::IsModifierKey(Key))
	{
		if (KeyboardDraft->HeldModifier.IsValid() && KeyboardDraft->HeldModifier != Key)
		{
			KeyboardDraft->bMultipleModifiers = true;
		}
		KeyboardDraft->HeldModifier = Key;
		return;
	}
	FAcInputChord Chord;
	if (AcInputActionCatalog::TryBuildCaptureChord(Event, Chord))
	{
		KeyboardDraft->HeldModifier = FKey();
		KeyboardDraft->bMultipleModifiers = false;
		CaptureKeyboardChord(Chord);
	}
}

void UAcRetailOptionsDomain::HandleKeyboardKeyRelease(const FKeyEvent& Event)
{
	if (KeyboardDraft && KeyboardDraft->CapturedSlot != INDEX_NONE && !KeyboardDraft->Replacement &&
		!KeyboardDraft->bMultipleModifiers && KeyboardDraft->HeldModifier == Event.GetKey())
	{
		FAcInputChord Chord;
		Chord.Key = Event.GetKey();
		KeyboardDraft->HeldModifier = FKey();
		CaptureKeyboardChord(Chord);
	}
}

bool UAcRetailOptionsDomain::HandleKeyboardPress(const FIntPoint& Pixel, bool bClear)
{
	if (!KeyboardWindow || !KeyboardDraft)
	{
		return false;
	}
	if (KeyboardPrompt && KeyboardPrompt->IsShowingDialog())
	{
		return true;
	}
	uint32 List = 0;
	int32 Row = INDEX_NONE;
	if (KeyboardWindow->FindItemSlotAt(Pixel, List, Row) && List == AcRetailKeyboard::HostedList &&
		KeyboardDraft->RowActions.IsValidIndex(Row) && !KeyboardDraft->RowActions[Row].IsNone())
	{
		for (int32 Slot = 0; Slot < FAcOriginalViewKeymap::SlotCount; ++Slot)
		{
			FIntRect Rect{0, 0, 0, 0};
			if (!FAcOriginalViewKeymap::IsEditable(KeyboardDraft->RowActions[Row], Slot) ||
				!KeyboardWindow->FindListRowFieldRect(List, Row, AcRetailKeyboard::MappingSlots[Slot], Rect) ||
				!Rect.Contains(Pixel))
			{
				continue;
			}
			KeyboardDraft->EndCapture();
			if (bClear)
			{
				FName Conflict;
				KeyboardDraft->Keymap.TryAssign(KeyboardDraft->RowActions[Row], Slot, {}, false, Conflict);
			}
			else
			{
				KeyboardDraft->CapturedRow = Row;
				KeyboardDraft->CapturedSlot = Slot;
				KeyboardSurface->BeginKeyboardEdit();
			}
			RefreshKeyboardRows(false);
			return true;
		}
	}
	if (KeyboardDraft->CapturedSlot != INDEX_NONE)
	{
		KeyboardDraft->EndCapture();
		RefreshKeyboardRows(false);
	}
	return false;
}

void UAcRetailOptionsDomain::CaptureKeyboardChord(const FAcInputChord& Chord)
{
	FAcRetailKeyboardDraft& Draft = *KeyboardDraft;
	FName Conflict;
	const FAcOriginalViewKeymap::EAssignment Result = Draft.Keymap.TryAssign(
		Draft.RowActions[Draft.CapturedRow], Draft.CapturedSlot, Chord, false, Conflict);
	if (Result == FAcOriginalViewKeymap::EAssignment::Conflict)
	{
		const FAcInputActionDefinition* Definition = AcInputActionCatalog::Find(Conflict);
		if (Definition && ShowKeyboardPrompt(AcCore::UiConfirmationDialogRoot,
			FString::Printf(TEXT("%s is assigned to %s. Replace that mapping?"),
				*Chord.ToShortDisplayString(), *Definition->DisplayName.ToString())))
		{
			Draft.Replacement = Chord;
		}
		return;
	}
	if (Result == FAcOriginalViewKeymap::EAssignment::Applied)
	{
		Draft.EndCapture();
		RefreshKeyboardRows(false);
	}
}

bool UAcRetailOptionsDomain::ShowKeyboardPrompt(uint32 Root, const FString& Message)
{
	UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	const UAcLegacyViewDomain* Legacy = Subsystem ? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	const TSharedPtr<const IAcOriginalViewUiAppearance> Appearance = Legacy ? Legacy->GetNativeUiPreviewAppearance() : nullptr;
	if (!Host || !Appearance || !World)
	{
		return false;
	}
	if (!KeyboardPrompt)
	{
		KeyboardPrompt = CreateWidget<UAcRetailDialogSurface>(World, UAcRetailDialogSurface::StaticClass());
		if (!KeyboardPrompt)
		{
			return false;
		}
		const TWeakObjectPtr<UAcRetailOptionsDomain> Weak(this);
		KeyboardPrompt->OnClicked = [Weak](uint32 Button)
		{
			if (UAcRetailOptionsDomain* Domain = Weak.Get())
			{
				Domain->AnswerKeyboardPrompt(Button == AcCore::UiDialogYes);
			}
		};
	}
	return KeyboardPrompt->ShowDialog(*Host, *Appearance, Root, Message);
}

void UAcRetailOptionsDomain::AnswerKeyboardPrompt(bool bReplace)
{
	KeyboardPrompt->HideDialog();
	FAcRetailKeyboardDraft& Draft = *KeyboardDraft;
	if (bReplace && Draft.Replacement)
	{
		FName Conflict;
		Draft.Keymap.TryAssign(Draft.RowActions[Draft.CapturedRow], Draft.CapturedSlot,
			*Draft.Replacement, true, Conflict);
	}
	Draft.EndCapture();
	KeyboardSurface->BeginKeyboardEdit();
	RefreshKeyboardRows(false);
}

void UAcRetailOptionsDomain::ShowKeyboardTab(int32 Index)
{
	if (!KeyboardWindow || !KeyboardDraft)
	{
		return;
	}
	KeyboardDraft->EndCapture();
	KeyboardDraft->Tab = Index;
	for (int32 TabIndex = 0; TabIndex < UE_ARRAY_COUNT(AcRetailKeyboard::Tabs); ++TabIndex)
	{
		const AcRetailKeyboard::FTab& Tab = AcRetailKeyboard::Tabs[TabIndex];
		const bool bActive = TabIndex == Index;
		KeyboardWindow->SetState(Tab.Button, bActive ? AcOptionsRetail::OpenTab : AcOptionsRetail::ClosedTab);
		KeyboardWindow->SetVisible(Tab.Page, Tab.Page == AcRetailKeyboard::Contents);
	}
	RefreshKeyboardRows(true);
}

void UAcRetailOptionsDomain::RefreshKeyboardRows(bool bResetScroll)
{
	const TArray<FAcRetailListRow> Rows = BuildKeyboardRows(*KeyboardWindow, *KeyboardDraft);
	KeyboardWindow->SetLayoutList(AcRetailKeyboard::HostedList, AcRetailKeyboard::Layout, Rows, INDEX_NONE);
	// As in stock, Revert stays ghosted while the draft holds the live keymap: there is nothing to revert.
	const UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	FAcOriginalViewKeymap Live;
	KeyboardWindow->SetGhosted(AcRetailKeyboard::Revert,
		!Input || !Input->CopyOriginalViewKeymap(Live) || KeyboardDraft->Keymap.Equals(Live));
	if (bResetScroll)
	{
		KeyboardWindow->RevealItemListRow(AcRetailKeyboard::HostedList, 0);
	}
	KeyboardSurface->Present();
}

void UAcRetailOptionsDomain::HandleKeyboardButton(uint32 ElementId)
{
	if (!KeyboardDraft || (KeyboardPrompt && KeyboardPrompt->IsShowingDialog()))
	{
		return;
	}
	UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	if (ElementId == AcRetailKeyboard::Ok)
	{
		FString Error;
		if (!Input || !Input->ApplyOriginalViewKeymap(KeyboardDraft->Keymap, Error))
		{
			ShowKeyboardPrompt(AcCore::UiMessageDialogRoot, TEXT("Could not save the Original View keymap."));
			return;
		}
		CloseKeyboard();
		return;
	}
	if (ElementId == AcRetailKeyboard::Cancel)
	{
		CloseKeyboard();
		return;
	}
	if (ElementId == AcRetailKeyboard::Defaults || ElementId == AcRetailKeyboard::Revert)
	{
		if (ElementId == AcRetailKeyboard::Defaults)
		{
			KeyboardDraft->Keymap = FAcOriginalViewKeymap{};
		}
		else if (Input)
		{
			Input->CopyOriginalViewKeymap(KeyboardDraft->Keymap);
		}
		RefreshKeyboardRows(false);
		return;
	}
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(AcRetailKeyboard::Tabs); ++Index)
	{
		if (AcRetailKeyboard::Tabs[Index].Button == ElementId)
		{
			ShowKeyboardTab(Index);
			return;
		}
	}
}
