#include "AcRetailKeymap.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcInputActionCatalog.h"
#include "HAL/FileManager.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

// #3700: the retail keymap import. Every keymap here is the test's own text in retail's format (re/offsets/
// retail-keymap.md): a player's file is never committed.

namespace AcRetailKeymapTests
{
	/** A keymap with retail's header: Devices (keyboard 0, mouse 1, a joystick 3), MetaKeys (Shift, Ctrl, Alt, mouse 4). */
	FString Keymap(const TCHAR* Bindings)
	{
		return FString::Printf(TEXT("# Asheron's Call keymap\n")
			TEXT("\"User Defined Keymap\" [ 00000077-0500-0000-0004-000016000000 ]\n")
			TEXT("Devices\n[\n  Keyboard [ GUID_SysKeyboard ]\n  Mouse [ GUID_SysMouse ]\n  Virtual [ GUID_Virtual ]\n")
			TEXT("  Joystick [ 329F4880-5545-11F1-8002-444553540000 ]\n]\n")
			TEXT("MetaKeys\n[\n  1 [ 0 DIK_LSHIFT ]\n  2 [ 0 DIK_LCONTROL ]\n  2 [ 0 DIK_RCONTROL ]\n  3 [ 0 DIK_LMENU ]\n")
			TEXT("  5 [ 1 DIMOFS_BUTTON3 ]\n]\n")
			TEXT("Bindings\n[\n%s\n]\n"), Bindings);
	}

	bool IsBoundTo(const FAcInputBindingSet& Bindings, const TCHAR* ActionId, EAcInputBindingSlot Slot, const FKey& Key,
		bool bAlt = false, bool bControl = false)
	{
		const FAcInputChord* Chord = Bindings.Find(ActionId, EAcInputBindingDevice::KeyboardMouse, Slot);
		return Chord && Chord->Key == Key && Chord->bAlt == bAlt && Chord->bControl == bControl && !Chord->bShift;
	}

	bool IsUnbound(const FAcInputBindingSet& Bindings, const TCHAR* ActionId, EAcInputBindingSlot Slot)
	{
		const FAcInputChord* Chord = Bindings.Find(ActionId, EAcInputBindingDevice::KeyboardMouse, Slot);
		return Chord && !Chord->IsValid();
	}

	int32 SkippedFor(const AcRetailKeymap::FImportResult& Result, AcRetailKeymap::ESkipReason Reason)
	{
		return Result.Skipped.FilterByPredicate([Reason](const AcRetailKeymap::FSkipped& Skipped)
			{
				return Skipped.Reason == Reason;
			}).Num();
	}
}

// The parse reads devices by type, modifiers through the metakeys and each binding's mask and flags; anything that is
// not a keymap is refused whole.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailKeymapParseTest,
	"Mattekar.Input.Keymap.Parse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailKeymapParseTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcRetailKeymapTests;
	AcRetailKeymap::FKeymap Parsed;
	FString Error;
	TestTrue(TEXT("a keymap parses"), AcRetailKeymap::Parse(Keymap(TEXT(
		"MovementCommands [\n"
		"  MovementStrafeLeft [ \"\" [ 0 DIK_A ] 0x00000004 ]\n"
		"]\n"
		"MouseCommands [\n"
		"  PointerX [ \"\" [ 1 DIMOFS_X AxisPositive ] Analog ]\n"
		"  SelectDblLeft [ \"\" [ 1 DIMOFS_BUTTON0 ] MouseDblClick ]\n"
		"]")), Parsed, Error));
	TestEqual(TEXT("five metakeys"), Parsed.MetaKeys.Num(), 5);
	TestEqual(TEXT("three bindings"), Parsed.Bindings.Num(), 3);
	if (Parsed.Bindings.Num() == 3)
	{
		const AcRetailKeymap::FBinding& Strafe = Parsed.Bindings[0];
		TestTrue(TEXT("its section, action, device by type, control and mask"), Strafe.Section == TEXT("MovementCommands") &&
			Strafe.Action == TEXT("MovementStrafeLeft") && Strafe.Device == TEXT("Keyboard") &&
			Strafe.Control == TEXT("DIK_A") && Strafe.Mask == 4u && Strafe.Flag.IsEmpty());
		TestTrue(TEXT("an axis and its flag"), Parsed.Bindings[1].bAxis && Parsed.Bindings[1].Flag == TEXT("Analog") &&
			Parsed.Bindings[1].Device == TEXT("Mouse"));
		TestEqual(TEXT("a double click"), Parsed.Bindings[2].Flag, FString(TEXT("MouseDblClick")));
	}

	const TCHAR* const Malformed[] = {
		TEXT("Devices [ Keyboard [ GUID_SysKeyboard ] ] MetaKeys [ ] Bindings [ ]"),
		TEXT("\"Name\" [ 1 ] Devices [ Keyboard [ x ] ] MetaKeys [ ] Bindings [ MovementCommands [ MovementJump [ \"\" [ 0 DIK_SPACE ] ] ]"),
		TEXT("\"Name\" [ 1 ] Devices [ Keyboard [ x ] ] MetaKeys [ ] Bindings [ MovementCommands [ MovementJump [ \"\" [ 5 DIK_SPACE ] ] ] ]"),
		TEXT("\"Name\" [ 1 ] Devices [ Keyboard [ x ] ] MetaKeys [ 1 [ 0 ] ] Bindings [ ]"),
		TEXT("not a keymap at all"),
		// A binding's fields out of shape: two masks, a flag before the mask, an unknown flag, no "".
		TEXT("\"Name\" [ 1 ] Devices [ Keyboard [ x ] ] MetaKeys [ ] Bindings [ MovementCommands [ MovementJump [ \"\" [ 0 DIK_SPACE ] 0x1 0x2 ] ] ]"),
		TEXT("\"Name\" [ 1 ] Devices [ Keyboard [ x ] ] MetaKeys [ ] Bindings [ MovementCommands [ MovementJump [ \"\" [ 0 DIK_SPACE ] Analog 0x1 ] ] ]"),
		TEXT("\"Name\" [ 1 ] Devices [ Keyboard [ x ] ] MetaKeys [ ] Bindings [ MovementCommands [ MovementJump [ \"\" [ 0 DIK_SPACE ] Sometimes ] ] ]"),
		TEXT("\"Name\" [ 1 ] Devices [ Keyboard [ x ] ] MetaKeys [ ] Bindings [ MovementCommands [ MovementJump [ [ 0 DIK_SPACE ] ] ] ]"),
	};
	for (const TCHAR* Text : Malformed)
	{
		AcRetailKeymap::FKeymap Refused;
		FString Reason;
		TestFalse(FString::Printf(TEXT("refused: %s"), Text), AcRetailKeymap::Parse(Text, Refused, Reason));
		TestTrue(TEXT("with a reason, and nothing parsed"), !Reason.IsEmpty() && Refused.Bindings.IsEmpty());
	}
	// Brackets nested far deeper than a keymap's are refused, not followed down the stack.
	AcRetailKeymap::FKeymap Deep;
	FString DeepReason;
	TestFalse(TEXT("deep nesting is refused"), AcRetailKeymap::Parse(
		FString::ChrN(100000, TEXT('[')) + FString::ChrN(100000, TEXT(']')), Deep, DeepReason));
	return true;
}

// The import is retail's merge: the Classic preset (retail's factory map), each action the keymap binds on its keys
// instead, its DoNothing keys freed. What Mattekar cannot take is skipped and counted, and the result needs no repair.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailKeymapImportTest,
	"Mattekar.Input.Keymap.Import",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailKeymapImportTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcRetailKeymapTests;
	using AcRetailKeymap::ESkipReason;
	AcRetailKeymap::FKeymap Parsed;
	FString Error;
	const bool bParsed = AcRetailKeymap::Parse(Keymap(TEXT(
		"MovementCommands [\n"
		// A player who moved backing up from X to S (Stop's key) and freed X.
		"  MovementForward [ \"\" [ 0 DIK_W ] ]\n"
		"  MovementForward [ \"\" [ 0 DIK_UPARROW ] ]\n"
		"  DoNothing [ \"\" [ 0 DIK_X ] ]\n"
		"  MovementBackup [ \"\" [ 0 DIK_DOWNARROW ] ]\n"
		"  MovementBackup [ \"\" [ 0 DIK_S ] ]\n"
		"  MovementStrafeLeft [ \"\" [ 0 DIK_Z ] ]\n"
		"  MovementStrafeLeft [ \"\" [ 0 DIK_A ] 0x00000004 ]\n"
		"  MovementStrafeLeft [ \"\" [ 0 DIK_LEFT ] 0x00000004 ]\n"
		"  MovementJump [ \"\" [ 3 DIK_SPACE ] ]\n"
		"]\n"
		"ItemSelectionCommands [ SelectionSplitStack [ \"\" [ 0 DIK_T ] 0x00000002 ] ]\n"
		"MeleeCombat [ CombatLowAttack [ \"\" [ 0 DIK_DELETE ] ] ]\n"
		"MissileCombat [ CombatAimLow [ \"\" [ 0 DIK_DELETE ] ] ]\n"
		"MagicCombat [ UseSpellSlot_1 [ \"\" [ 0 DIK_1 ] ] ]\n"
		"QuickslotCommands [\n"
		"  UseQuickSlot_1 [ \"\" [ 0 DIK_1 ] ]\n"
		"  UseQuickSlot_1 [ \"\" [ 0 DIK_1 ] 0x00000002 ]\n"
		"  UseQuickSlot_2 [ \"\" [ 0 DIK_2 ] 0x00000010 ]\n"
		"  CreateShortcut [ \"\" [ 0 DIK_0 ] ]\n"
		"  CreateShortcut [ \"\" [ 0 DIK_0 ] 0x00000002 ]\n"
		"]\n"
		"CameraControls [ CameraInstantMouseLook [ \"\" [ 1 DIMOFS_BUTTON2 ] ] CameraViewFirstPerson [ \"\" [ 0 DIK_DECIMAL ] ]\n"
		"  CameraViewMapMode [ \"\" [ 0 DIK_NUMPADENTER ] ] ]\n"
		"UICommands [\n"
		"  USE [ \"\" [ 1 DIMOFS_BUTTON0 ] MouseDblClick ]\n"
		"  ToggleOptionsPanel [ \"\" [ 0 DIK_ESCAPE ] ]\n"
		"  TogglePluginManager [ \"\" [ 0 DIK_F1 ] 0x00000003 ]\n"
		"  EscapeKey [ \"\" [ 0 DIK_ESCAPE ] ]\n"
		"]\n"
		"Emotes [ Wave [ \"\" [ 0 DIK_J ] ] Laugh [ \"\" [ 0 DIK_J ] ] ]\n"
		"EditControls [ CursorCharLeft [ \"\" [ 0 DIK_LEFT ] ] ]\n"
		"SomeAddOn [ DoSomething [ \"\" [ 0 DIK_F9 ] ] ]")), Parsed, Error);
	TestTrue(FString::Printf(TEXT("the keymap parses (%s)"), *Error), bParsed);
	FAcInputBindingSet Bindings;
	AcRetailKeymap::FImportResult Result;
	AcRetailKeymap::Import(Parsed, Bindings, Result);

	TestTrue(TEXT("forward on W and Up, in the keymap's order"),
		IsBoundTo(Bindings, TEXT("move.forward"), EAcInputBindingSlot::Primary, EKeys::W) &&
		IsBoundTo(Bindings, TEXT("move.forward"), EAcInputBindingSlot::Secondary, EKeys::Up));
	TestTrue(TEXT("back on Down and S"),
		IsBoundTo(Bindings, TEXT("move.backward"), EAcInputBindingSlot::Primary, EKeys::Down) &&
		IsBoundTo(Bindings, TEXT("move.backward"), EAcInputBindingSlot::Secondary, EKeys::S));
	TestTrue(TEXT("Stop loses its Classic S to it"), IsUnbound(Bindings, TEXT("move.stop"), EAcInputBindingSlot::Primary));
	TestFalse(TEXT("and X, freed, is no one's"), Bindings.Entries.ContainsByPredicate([](const FAcInputBindingEntry& Entry)
		{
			return Entry.Chord.Key == EKeys::X;
		}));
	TestTrue(TEXT("Alt through the metakeys"),
		IsBoundTo(Bindings, TEXT("move.strafe_left"), EAcInputBindingSlot::Secondary, EKeys::A, true));
	TestEqual(TEXT("a third key for an action is skipped"), SkippedFor(Result, ESkipReason::ExtraKey), 1);
	TestTrue(TEXT("an action the keymap leaves out keeps its Classic keys"),
		IsBoundTo(Bindings, TEXT("selected.examine"), EAcInputBindingSlot::Primary, EKeys::E));
	TestTrue(TEXT("a custom split-stack key imports"),
		IsBoundTo(Bindings, TEXT("selected.split_stack"), EAcInputBindingSlot::Primary, EKeys::T, false, true));
	TestEqual(TEXT("a joystick's binding is skipped"), SkippedFor(Result, ESkipReason::OtherDevice), 1);
	TestTrue(TEXT("melee's and missile's low attack are one action, once"),
		IsBoundTo(Bindings, TEXT("combat.attack_low"), EAcInputBindingSlot::Primary, EKeys::Delete) &&
		IsUnbound(Bindings, TEXT("combat.attack_low"), EAcInputBindingSlot::Secondary));
	TestTrue(TEXT("1 casts in magic mode and uses the shortcut outside it"),
		IsBoundTo(Bindings, TEXT("action_bar.1"), EAcInputBindingSlot::Primary, EKeys::One) &&
		IsBoundTo(Bindings, TEXT("item_shortcut.1"), EAcInputBindingSlot::Primary, EKeys::One) &&
		IsBoundTo(Bindings, TEXT("item_shortcut.1"), EAcInputBindingSlot::Secondary, EKeys::One, false, true));
	TestTrue(TEXT("0 and Ctrl+0 import as create shortcut"),
		IsBoundTo(Bindings, TEXT("item_shortcut.create"), EAcInputBindingSlot::Primary, EKeys::Zero) &&
		IsBoundTo(Bindings, TEXT("item_shortcut.create"), EAcInputBindingSlot::Secondary, EKeys::Zero, false, true));
	TestEqual(TEXT("a key held with a mouse button is skipped"), SkippedFor(Result, ESkipReason::MouseModifier), 1);
	TestTrue(TEXT("Mouse Look on the middle button"),
		IsBoundTo(Bindings, TEXT("camera.look"), EAcInputBindingSlot::Primary, EKeys::MiddleMouseButton));
	TestEqual(TEXT("a double click is the pointer's own"), SkippedFor(Result, ESkipReason::PointerGesture), 1);
	TestEqual(TEXT("Escape stays Mattekar's"), SkippedFor(Result, ESkipReason::NotAllowed), 1);
	TestTrue(TEXT("first person on Num ., the map view on Num Enter"),
		IsBoundTo(Bindings, TEXT("camera.first_person"), EAcInputBindingSlot::Primary, EKeys::Decimal) &&
		IsBoundTo(Bindings, TEXT("camera.map_view"), EAcInputBindingSlot::Primary, AcInputKeys::NumPadEnter));
	TestEqual(TEXT("Decal's manager has no Mattekar action"), SkippedFor(Result, ESkipReason::NoMattekarAction), 1);
	TestEqual(TEXT("an add-on's action is unknown"), SkippedFor(Result, ESkipReason::UnknownAction), 1);
	TestEqual(TEXT("two emotes on J: the first keeps it"), SkippedFor(Result, ESkipReason::Conflict), 1);
	TestTrue(TEXT("Wave has J"), IsBoundTo(Bindings, TEXT("emote.wave"), EAcInputBindingSlot::Primary, EKeys::J));
	TestEqual(TEXT("text editing and EscapeKey are neither imported nor reported"), Result.Skipped.Num(), 8);

	FAcInputBindingSet Repaired = Bindings;
	TestFalse(TEXT("the import needs no repair"), Repaired.ValidateAndRepair());
	const FString Summary = AcRetailKeymap::DescribeResult(Result, TEXT("test.keymap")).ToString();
	TestTrue(FString::Printf(TEXT("the summary says what came in and what did not: %s"), *Summary),
		Summary.StartsWith(FString::Printf(TEXT("Imported %d keys from test.keymap. Skipped 8: "), Result.Imported)));
	return true;
}

// The keymaps in the client's folder, the one its preferences name first.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailKeymapFilesTest,
	"Mattekar.Input.Keymap.Files",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailKeymapFilesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Directory = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Automation"), TEXT("KeymapFiles"),
		FGuid::NewGuid().ToString());
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Directory, false, true); };
	TestTrue(TEXT("none in an empty folder"), AcRetailKeymap::FindKeymapsIn(Directory).IsEmpty());
	for (const TCHAR* Name : {TEXT("acclient.keymap"), TEXT("acclient-HTPC.keymap"), TEXT("notes.txt")})
	{
		FFileHelper::SaveStringToFile(AcRetailKeymapTests::Keymap(TEXT("")), *FPaths::Combine(Directory, Name));
	}
	TArray<AcRetailKeymap::FKeymapFile> Files = AcRetailKeymap::FindKeymapsIn(Directory);
	TestEqual(TEXT("the two keymaps"), Files.Num(), 2);
	TestTrue(TEXT("by name, none active without preferences"), Files.Num() == 2 &&
		Files[0].Name == TEXT("acclient-HTPC.keymap") && !Files[0].bActive && !Files[1].bActive);
	FFileHelper::SaveStringToFile(FString(TEXT("[Render]\r\nFieldOfView=90\r\n[Input]\r\nKeymapFile=acclient.keymap\r\n")),
		*FPaths::Combine(Directory, TEXT("UserPreferences.ini")));
	Files = AcRetailKeymap::FindKeymapsIn(Directory);
	TestTrue(TEXT("the one the client uses first"), Files.Num() == 2 && Files[0].Name == TEXT("acclient.keymap") &&
		Files[0].bActive && !Files[1].bActive);
	AcRetailKeymap::FKeymap Parsed;
	FString Error;
	TestTrue(TEXT("and it loads"), Files.Num() == 2 && AcRetailKeymap::LoadFile(Files[0].Path, Parsed, Error));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
