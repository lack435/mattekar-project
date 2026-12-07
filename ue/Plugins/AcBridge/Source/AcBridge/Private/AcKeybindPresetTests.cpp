#include "AcKeybindPresetPrompt.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcInputActionCatalog.h"
#include "AcSettingsModel.h"
#include "InputCoreTypes.h"
#include "MattekarPlayerSettings.h"
#include "Misc/AutomationTest.h"

// #3699: the Modern and Classic binding presets and the first-run keybind prompt's rules. Every settings object here
// is a NewObject: nothing touches the class defaults or a MattekarUser.ini on disk.

namespace AcKeybindPresetTests
{
	const FAcInputChord* KeyboardSlot(const FAcInputBindingSet& Bindings, const TCHAR* ActionId,
		EAcInputBindingSlot Slot = EAcInputBindingSlot::Primary)
	{
		return Bindings.Find(ActionId, EAcInputBindingDevice::KeyboardMouse, Slot);
	}

	bool IsBoundTo(const FAcInputBindingSet& Bindings, const TCHAR* ActionId, const FKey& Key,
		EAcInputBindingSlot Slot = EAcInputBindingSlot::Primary, bool bAlt = false, bool bControl = false)
	{
		const FAcInputChord* Chord = KeyboardSlot(Bindings, ActionId, Slot);
		return Chord && Chord->Key == Key && Chord->bAlt == bAlt && Chord->bControl == bControl && !Chord->bShift;
	}

	bool IsUnbound(const FAcInputBindingSet& Bindings, const TCHAR* ActionId,
		EAcInputBindingSlot Slot = EAcInputBindingSlot::Primary)
	{
		const FAcInputChord* Chord = KeyboardSlot(Bindings, ActionId, Slot);
		return Chord && !Chord->IsValid();
	}

	UMattekarPlayerSettings* MakeSettings()
	{
		UMattekarPlayerSettings* Settings = NewObject<UMattekarPlayerSettings>();
		// A new object copies the class defaults, which hold the editor's own profile: start clean.
		Settings->ResetPlayerFacingDefaults();
		Settings->SetKeybindPresetChosen(false);
		Settings->SetDefaultKeybindPreset(EAcInputPreset::Modern);
		return Settings;
	}

	UAcSettingsModel* MakeModel(const UMattekarPlayerSettings& Settings, EAcInputPreset Preset)
	{
		UAcSettingsModel* Model = NewObject<UAcSettingsModel>();
		Model->SetCommitted(FMattekarLocalSettingsValues::FromSettings(Settings));
		FAcInputBindingSet Bindings;
		Bindings.ResetToPreset(Preset);
		Model->SetBindingsCommitted(Bindings);
		return Model;
	}
}

// Classic is retail's factory keymap on the catalog's actions: retail's movement, selection, emote, posture and panel
// keys, Mouse Look on the middle button, and the keys Modern already shares with retail. An action without a retail
// key keeps its Modern key where Classic left it free and is unbound where Classic took it. Nothing in it conflicts,
// so a saved Classic profile loads unrepaired.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInputPresetClassicTest,
	"Mattekar.Input.Presets.Classic",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInputPresetClassicTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcKeybindPresetTests;
	FAcInputBindingSet Modern;
	Modern.ResetToDefaults();
	FAcInputBindingSet ModernPreset;
	ModernPreset.ResetToPreset(EAcInputPreset::Modern);
	TestTrue(TEXT("Modern is the catalog's defaults"), ModernPreset.Equals(Modern));

	FAcInputBindingSet Classic;
	Classic.ResetToPreset(EAcInputPreset::Classic);
	TestTrue(TEXT("forward on W and Up"), IsBoundTo(Classic, TEXT("move.forward"), EKeys::W) &&
		IsBoundTo(Classic, TEXT("move.forward"), EKeys::Up, EAcInputBindingSlot::Secondary));
	TestTrue(TEXT("back on X"), IsBoundTo(Classic, TEXT("move.backward"), EKeys::X));
	TestTrue(TEXT("strafe on Z and Alt+A"), IsBoundTo(Classic, TEXT("move.strafe_left"), EKeys::Z) &&
		IsBoundTo(Classic, TEXT("move.strafe_left"), EKeys::A, EAcInputBindingSlot::Secondary, true));
	TestTrue(TEXT("stop on S, autorun on Q"), IsBoundTo(Classic, TEXT("move.stop"), EKeys::S) &&
		IsBoundTo(Classic, TEXT("move.autorun"), EKeys::Q) &&
		IsUnbound(Classic, TEXT("move.autorun"), EAcInputBindingSlot::Secondary));
	TestTrue(TEXT("sit on G"), IsBoundTo(Classic, TEXT("combat.sit"), EKeys::G));
	TestTrue(TEXT("examine on E, pick up on F"), IsBoundTo(Classic, TEXT("selected.examine"), EKeys::E) &&
		IsBoundTo(Classic, TEXT("selected.pick_up"), EKeys::F));
	TestTrue(TEXT("the selected stack split uses T in Classic"),
		IsBoundTo(Classic, TEXT("selected.split_stack"), EKeys::T));
	TestTrue(TEXT("the selected stack split has no Modern default"), IsUnbound(Modern, TEXT("selected.split_stack")));
	TestTrue(TEXT("next monster on the semicolon only"), IsBoundTo(Classic, TEXT("select.next_monster"), EKeys::Semicolon) &&
		IsUnbound(Classic, TEXT("select.next_monster"), EAcInputBindingSlot::Secondary));
	TestTrue(TEXT("Mouse Look on the middle button"), IsBoundTo(Classic, TEXT("camera.look"), EKeys::MiddleMouseButton));
	TestTrue(TEXT("the inventory on F12"), IsBoundTo(Classic, TEXT("ui.inventory"), EKeys::F12));
	// Shared with retail: unchanged.
	TestTrue(TEXT("combat toggle on the backtick"), IsBoundTo(Classic, TEXT("combat.toggle"), EKeys::Tilde));
	TestTrue(TEXT("the melee keys"), IsBoundTo(Classic, TEXT("combat.attack_low"), EKeys::Delete));
	TestTrue(TEXT("1 is an item shortcut and, in magic mode, a spell"),
		IsBoundTo(Classic, TEXT("item_shortcut.1"), EKeys::One, EAcInputBindingSlot::Secondary) &&
		IsBoundTo(Classic, TEXT("action_bar.1"), EKeys::One));
	TestTrue(TEXT("Ctrl+1 the shortcut in every mode"),
		IsBoundTo(Classic, TEXT("item_shortcut.1"), EKeys::One, EAcInputBindingSlot::Primary, false, true));
	// Mattekar's own actions: their Modern key where it is free, else unbound.
	TestTrue(TEXT("the shoulder swap keeps V"), IsBoundTo(Classic, TEXT("camera.shoulder"), EKeys::V));
	TestTrue(TEXT("Edit HUD keeps Ctrl+H"), IsBoundTo(Classic, TEXT("ui.edit_hud"), EKeys::H,
		EAcInputBindingSlot::Primary, false, true));
	// #5940: F7 switches views in every set; Modern keeps G too, which Classic gives to sitting.
	TestTrue(TEXT("the original view toggle is F7 alone"), IsBoundTo(Classic, TEXT("original_view.toggle"), EKeys::F7) &&
		IsUnbound(Classic, TEXT("original_view.toggle"), EAcInputBindingSlot::Secondary));
	TestTrue(TEXT("Modern's is G and F7"), IsBoundTo(Modern, TEXT("original_view.toggle"), EKeys::G) &&
		IsBoundTo(Modern, TEXT("original_view.toggle"), EKeys::F7, EAcInputBindingSlot::Secondary));
	TestTrue(TEXT("the journal loses L to the previous monster"), IsUnbound(Classic, TEXT("ui.journal")));
	TestTrue(TEXT("use-under-cursor loses F to pick up"), IsUnbound(Classic, TEXT("world.use")));
	TestTrue(TEXT("combat toggle loses X to moving back"),
		IsUnbound(Classic, TEXT("combat.toggle"), EAcInputBindingSlot::Secondary));

	FAcInputBindingSet Repaired = Classic;
	TestFalse(TEXT("nothing in Classic conflicts"), Repaired.ValidateAndRepair());
	TestTrue(TEXT("so it loads as it is"), Repaired.Equals(Classic));
	const FAcInputChord* PadJump = Classic.Find(TEXT("move.jump"), EAcInputBindingDevice::Gamepad,
		EAcInputBindingSlot::Primary);
	const FAcInputChord* ModernPadJump = Modern.Find(TEXT("move.jump"), EAcInputBindingDevice::Gamepad,
		EAcInputBindingSlot::Primary);
	TestTrue(TEXT("the gamepad keeps Modern's"), PadJump && ModernPadJump && PadJump->Equals(*ModernPadJump));
	return true;
}

// The prompt opens at a settled character list once the brightness calibration is behind it, and never again once
// answered; Keep is offered (and is the default) only for bindings that are neither preset's.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcKeybindPromptGateTest,
	"Mattekar.Settings.KeybindPrompt.Gate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcKeybindPromptGateTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcKeybindPresetPrompt::FGate;
	FGate Due;
	Due.Mode = EAcPreWorldPresentationMode::CharacterList;
	Due.bRosterReady = true;
	Due.bSettingsIdle = true;
	Due.bAutoOpenAllowed = true;
	Due.bBrightnessCalibrationDone = true;
	TestTrue(TEXT("a settled character list offers it"), AcKeybindPresetPrompt::ShouldOffer(Due));
	struct FCase
	{
		const TCHAR* What;
		TFunction<void(FGate&)> Change;
	};
	const FCase Cases[] = {
		{TEXT("already answered"), [](FGate& Gate) { Gate.bChosen = true; }},
		{TEXT("the calibration first"), [](FGate& Gate) { Gate.bBrightnessCalibrationDone = false; }},
		{TEXT("character creation"), [](FGate& Gate) { Gate.Mode = EAcPreWorldPresentationMode::Creating; }},
		{TEXT("a roster still loading"), [](FGate& Gate) { Gate.bRosterReady = false; }},
		{TEXT("unapplied settings"), [](FGate& Gate) { Gate.bSettingsIdle = false; }},
		{TEXT("the editor or an unattended run"), [](FGate& Gate) { Gate.bAutoOpenAllowed = false; }},
	};
	for (const FCase& Case : Cases)
	{
		FGate Gate = Due;
		Case.Change(Gate);
		TestFalse(FString::Printf(TEXT("%s: not offered"), Case.What), AcKeybindPresetPrompt::ShouldOffer(Gate));
	}

	FAcInputBindingSet Bindings;
	Bindings.ResetToPreset(EAcInputPreset::Modern);
	TestFalse(TEXT("Modern's bindings are not the player's own"), AcKeybindPresetPrompt::IsCustomized(Bindings));
	Bindings.ResetToPreset(EAcInputPreset::Classic);
	TestFalse(TEXT("nor are Classic's"), AcKeybindPresetPrompt::IsCustomized(Bindings));
	*Bindings.FindMutable(TEXT("ui.map"), EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary) =
		FAcInputChord();
	TestTrue(TEXT("one change makes them the player's"), AcKeybindPresetPrompt::IsCustomized(Bindings));
	TestTrue(TEXT("then Keep is the default"),
		AcKeybindPresetPrompt::DefaultAnswer(true) == AcKeybindPresetPrompt::EAnswer::Keep);
	TestTrue(TEXT("else Modern, today's keys"),
		AcKeybindPresetPrompt::DefaultAnswer(false) == AcKeybindPresetPrompt::EAnswer::Modern);
	return true;
}

// An answer marks the prompt answered; Modern or Classic also becomes the machine's preset and the draft's bindings,
// and Keep changes neither. Nothing is staged over unapplied edits.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcKeybindPromptAnswerTest,
	"Mattekar.Settings.KeybindPrompt.Answer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcKeybindPromptAnswerTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcKeybindPresetTests;
	FAcInputBindingSet Classic;
	Classic.ResetToPreset(EAcInputPreset::Classic);

	UMattekarPlayerSettings* Settings = MakeSettings();
	UAcSettingsModel* Model = MakeModel(*Settings, EAcInputPreset::Modern);
	TestTrue(TEXT("Classic is staged"),
		AcKeybindPresetPrompt::StageAnswer(*Model, *Settings, AcKeybindPresetPrompt::EAnswer::Classic, {}));
	TestTrue(TEXT("answered"), Settings->IsKeybindPresetChosen());
	TestTrue(TEXT("Classic is the machine's preset"), Settings->GetDefaultKeybindPreset() == EAcInputPreset::Classic);
	TestTrue(TEXT("and the draft's bindings"), Model->GetDraftBindings().Equals(Classic));
	TestTrue(TEXT("for Apply to save"), Model->IsDirty());

	UMattekarPlayerSettings* Kept = MakeSettings();
	Kept->SetDefaultKeybindPreset(EAcInputPreset::Classic);
	UAcSettingsModel* KeptModel = MakeModel(*Kept, EAcInputPreset::Modern);
	KeptModel->EditDraftBindings([](FAcInputBindingSet& Bindings)
	{
		*Bindings.FindMutable(TEXT("ui.map"), EAcInputBindingDevice::KeyboardMouse,
			EAcInputBindingSlot::Primary) = FAcInputChord();
	});
	KeptModel->SetBindingsCommitted(KeptModel->GetDraftBindings());
	const FAcInputBindingSet Own = KeptModel->GetCommittedBindings();
	TestTrue(TEXT("Keep is staged"),
		AcKeybindPresetPrompt::StageAnswer(*KeptModel, *Kept, AcKeybindPresetPrompt::EAnswer::Keep, {}));
	TestTrue(TEXT("answered"), Kept->IsKeybindPresetChosen());
	TestTrue(TEXT("the machine's preset is left"), Kept->GetDefaultKeybindPreset() == EAcInputPreset::Classic);
	TestTrue(TEXT("and the player's bindings"), KeptModel->GetDraftBindings().Equals(Own) && !KeptModel->IsDirty());

	UMattekarPlayerSettings* Busy = MakeSettings();
	UAcSettingsModel* BusyModel = MakeModel(*Busy, EAcInputPreset::Modern);
	BusyModel->EditDraft().BrightnessEV = 0.5f;
	BusyModel->RefreshDirty();
	TestFalse(TEXT("unapplied edits refuse an answer"),
		AcKeybindPresetPrompt::StageAnswer(*BusyModel, *Busy, AcKeybindPresetPrompt::EAnswer::Classic, {}));
	TestFalse(TEXT("leaving it unanswered"), Busy->IsKeybindPresetChosen());
	TestTrue(TEXT("and the preset as it was"), Busy->GetDefaultKeybindPreset() == EAcInputPreset::Modern);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
