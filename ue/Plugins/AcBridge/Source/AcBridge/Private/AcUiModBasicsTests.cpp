#include "AcUiModTestLogic.h"

void UAcUiModTestLogic::HandleHotkey(FString Hotkey, bool bPressed)
{
	HotkeyCalls.Add(Hotkey + (bPressed ? TEXT("+") : TEXT("-")));
	if (DuringHotkey)
	{
		DuringHotkey();
	}
}

void UAcUiModTestLogic::HandleEvent()
{
	++EventCalls;
}

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInput.h"
#include "AcBridgeInputTestAccess.h"
#include "AcInputActionCatalog.h"
#include "AcTestScratch.h"
#include "AcUiChat.h"
#include "AcUiModActions.h"
#include "AcUiModData.h"
#include "AcUiModDeclarations.h"
#include "AcUiModDomain.h"
#include "AcUiModHotkeys.h"
#include "AcUiModOwner.h"
#include "AcUiModStorage.h"
#include "AcUiModTestActions.h"
#include "AcUiModelTestAccess.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

using FAcModAccess = FAcUiModelTestAccess;
static constexpr EAutomationTestFlags AcModTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
static constexpr EAcInputBindingDevice AcModKeyboard = EAcInputBindingDevice::KeyboardMouse;
static constexpr EAcInputBindingSlot AcModPrimary = EAcInputBindingSlot::Primary;

static const FAcInputActionDefinition* FindAction(const TArray<FAcInputActionDefinition>& Actions, const TCHAR* Id)
{
	return Actions.FindByPredicate([Id](const FAcInputActionDefinition& Action) { return Action.Id == FName(Id); });
}

// #10577: what a mod's ini may declare, and what is left out of it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiModHotkeyDeclarationTest, "Mattekar.UI.Mods.Hotkeys.Declarations", AcModTestFlags)

bool FAcUiModHotkeyDeclarationTest::RunTest(const FString&)
{
	FConfigFile Config;
	Config.CombineFromBuffer(TEXT("[UiMod]\nMinUiModelVersion=23\n"
		"+LogicClasses=/Buffs/BP_Logic.BP_Logic_C\n"
		"+Hotkeys=(Id=\"Toggle\",Name=\"Start or Stop, Buffing\",Key=\"Ctrl+Shift+F8\")\n"
		"+Hotkeys=(Id=\"toggle\",Name=\"Again\")\n"
		"+Hotkeys=(Id=\"Bad.Id\",Name=\"Dots\")\n"
		"+Hotkeys=(Id=\"Pad\",Name=\"Pad\",Key=\"Gamepad_FaceButton_Top\")\n"
		"+Hotkeys=(Id=\"Plain\")\n"), TEXT("DefaultBuffs.ini"));
	AcUiModDeclarations::FDeclaration Buffs = AcUiModDeclarations::Read(TEXT("Buffs"), Config);
	Buffs.DisplayName = TEXT("Buff Bot");
	TestEqual(TEXT("the logic class is read"), Buffs.LogicClasses, {TEXT("/Buffs/BP_Logic.BP_Logic_C")});

	AddExpectedMessage(TEXT("is used twice"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	AddExpectedMessage(TEXT("is not a plain name"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	AddExpectedMessage(TEXT("which is not a key"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	const TArray<FAcInputActionDefinition> Actions = AcUiModActions::Build({Buffs}, 23);
	TestEqual(TEXT("three hotkeys are usable"), Actions.Num(), 3);
	const FAcInputActionDefinition* Toggle = FindAction(Actions, TEXT("mod.Buffs.Toggle"));
	if (TestNotNull(TEXT("Toggle is one"), Toggle))
	{
		TestEqual(TEXT("named for the mod"), Toggle->DisplayName.ToString(), FString(TEXT("Buff Bot: Start or Stop, Buffing")));
		TestTrue(TEXT("with its suggested key"), Toggle->Defaults.Num() == 1 &&
			Toggle->Defaults[0].Chord.ToConfigString() == TEXT("F8|S=1|C=1|A=0|M=0"));
	}
	const FAcInputActionDefinition* Pad = FindAction(Actions, TEXT("mod.Buffs.Pad"));
	TestTrue(TEXT("a pad button is no suggestion"), Pad && Pad->Defaults.IsEmpty());

	Buffs.MinUiModelVersion = 99;
	AddExpectedMessage(TEXT("its hotkeys are left out"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	TestEqual(TEXT("a mod for a later game declares none"), AcUiModActions::Build({Buffs}, 23).Num(), 0);
	return true;
}

// #10577: Settings' Defaults, for either preset, gives a mod its suggested key only where the preset leaves it free.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiModHotkeyDefaultsTest, "Mattekar.UI.Mods.Hotkeys.DefaultsGiveOnlyFreeKeys", AcModTestFlags)

bool FAcUiModHotkeyDefaultsTest::RunTest(const FString&)
{
	IConsoleVariable& Switch = *IConsoleManager::Get().FindConsoleVariable(TEXT("ac.UiMods"));
	const int32 Previous = Switch.GetInt();
	ON_SCOPE_EXIT { Switch.SetWithCurrentPriority(Previous); };
	Switch.SetWithCurrentPriority(1);
	// Ctrl+Shift+F8 is free in both; F12 only in Modern (Classic opens the Inventory with it).
	const FScopedAcModActions Installed({{TEXT("Free"), TEXT("Free"), TEXT("Ctrl+Shift+F8")}, {TEXT("Retail"), TEXT("Retail"), TEXT("F12")}});
	const FName Retail(TEXT("mod.TestMod.Retail"));
	FAcInputBindingSet Player;
	Player.ResetToPreset(EAcInputPreset::Modern);
	TestTrue(TEXT("Modern gives both"), Player.HasKeyboardBinding(TEXT("mod.TestMod.Free")) && Player.HasKeyboardBinding(Retail));
	Player.ResetToPreset(EAcInputPreset::Classic);
	TestTrue(TEXT("Classic gives the free one"), Player.HasKeyboardBinding(TEXT("mod.TestMod.Free")));
	TestFalse(TEXT("but not the one it uses itself"), Player.HasKeyboardBinding(Retail));
	TestFalse(TEXT("so nothing needs repair"), Player.ValidateAndRepair());
	return true;
}

// #10577: a mod's hotkey never takes a key something else has, whether by default or because the player set it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiModHotkeyYieldsTest, "Mattekar.UI.Mods.Hotkeys.YieldToThePlayer", AcModTestFlags)

bool FAcUiModHotkeyYieldsTest::RunTest(const FString&)
{
	IConsoleVariable& Switch = *IConsoleManager::Get().FindConsoleVariable(TEXT("ac.UiMods"));
	const int32 Previous = Switch.GetInt();
	ON_SCOPE_EXIT { Switch.SetWithCurrentPriority(Previous); };
	Switch.SetWithCurrentPriority(1);
	const FName Free(TEXT("mod.TestMod.Free"));
	const FScopedAcModActions Installed({{TEXT("Free"), TEXT("Free"), TEXT("Ctrl+Shift+F8")}, {TEXT("Taken"), TEXT("Taken"), TEXT("W")}});
	FString Error;
	TestTrue(TEXT("the catalog stays valid"), AcInputActionCatalog::ValidateCatalog(Error));

	FAcInputBindingSet Player;
	Player.ResetToDefaults();
	TestTrue(TEXT("a free key is suggested"), Player.HasKeyboardBinding(Free));
	TestFalse(TEXT("a key the game uses is not"), Player.HasKeyboardBinding(TEXT("mod.TestMod.Taken")));
	const FAcInputChord Chord = *Player.Find(Free, AcModKeyboard, AcModPrimary);

	// The player's saved keys, from before the mod was there: one always on, one for magic mode only.
	for (const TCHAR* Action : {TEXT("ui.magic"), TEXT("action_bar.1")})
	{
		FAcInputBindingSet Saved = Player;
		*Saved.FindMutable(Action, AcModKeyboard, AcModPrimary) = Chord;
		TestFalse(TEXT("giving way is no repair to report"), Saved.ValidateAndRepair());
		TestTrue(FString::Printf(TEXT("%s keeps the player's key"), Action),
			Saved.Find(Action, AcModKeyboard, AcModPrimary)->Equals(Chord));
		TestFalse(TEXT("and the mod's hotkey has none"), Saved.HasKeyboardBinding(Free));
	}

	FAcInputBindingSet Original;
	Original.ResetToOriginalView(Player);
	TestFalse(TEXT("Original View leaves it out"), Original.HasKeyboardBinding(Free));

	const FAcInputActionDefinition& Definition = *AcInputActionCatalog::Find(Free);
	TestTrue(TEXT("mods on: mapped and listed"), AcInputActionCatalog::IsMapped(Definition, false) &&
		AcInputActionCatalog::IsListedInSettings(Definition));
	Switch.SetWithCurrentPriority(0);
	TestFalse(TEXT("mods off: neither"), AcInputActionCatalog::IsMapped(Definition, false) ||
		AcInputActionCatalog::IsListedInSettings(Definition));
	FName Conflict;
	EAcInputBindingDevice Device = AcModKeyboard;
	EAcInputBindingSlot Slot = AcModPrimary;
	TestTrue(TEXT("and its key is free for the player"), Player.TryAssign(TEXT("ui.magic"), AcModKeyboard, AcModPrimary, Chord,
		Conflict, Device, Slot));
	Switch.SetWithCurrentPriority(1);
	Player.ValidateAndRepair();
	TestTrue(TEXT("mods on again: the player keeps it"), Player.Find(TEXT("ui.magic"), AcModKeyboard, AcModPrimary)->Equals(Chord) &&
		!Player.HasKeyboardBinding(Free));
	return true;
}

// #10577: a bound hotkey reaches every object of its mod that asked, press and release once each, and a stopped one no more.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiModHotkeyDispatchTest, "Mattekar.UI.Mods.Hotkeys.PressAndRelease", AcModTestFlags)

bool FAcUiModHotkeyDispatchTest::RunTest(const FString&)
{
	using FInput = FAcBridgeInputTestAccess;
	const FScopedAcModActions Installed({{TEXT("Toggle"), TEXT("Toggle"), TEXT("Ctrl+Shift+F8")}});
	FAcInputBindingSet Player;
	Player.ResetToDefaults();
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	Input->ApplyCommittedBindings(Player);
	const int32 Key = FInput::AddBinding(*Input, TEXT("mod.TestMod.Toggle"), EKeys::F8);
	UAcUiModHotkeys* Hotkeys = FAcModAccess::MakeUiModHotkeys(TEXT("TestMod"), Input);
	UAcUiModTestLogic* First = NewObject<UAcUiModTestLogic>(GetTransientPackage());
	UAcUiModTestLogic* Second = NewObject<UAcUiModTestLogic>(GetTransientPackage());
	const auto Bind = [Hotkeys](UAcUiModTestLogic* Logic, const TCHAR* Hotkey)
	{
		FAcUiModHotkeyDelegate Handler;
		Handler.BindDynamic(Logic, &UAcUiModTestLogic::HandleHotkey);
		return Hotkeys->BindHotkey(Logic, Hotkey, Handler);
	};
	TestTrue(TEXT("a declared hotkey binds, whatever its case"), Bind(First, TEXT("Toggle")) && Bind(Second, TEXT("toggle")));
	AddExpectedMessage(TEXT("declares no such hotkey"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	TestFalse(TEXT("another does not"), Bind(First, TEXT("Other")));
	TestEqual(TEXT("its key for the mod to show"), Hotkeys->GetHotkeyText(First, TEXT("Toggle")),
		Player.Find(TEXT("mod.TestMod.Toggle"), AcModKeyboard, AcModPrimary)->ToDisplayString());
	const TArray<FAcUiModHotkeyInfo> Listed = Hotkeys->GetHotkeys(First);
	TestTrue(TEXT("and in the list"), Listed.Num() == 1 && Listed[0].Hotkey == TEXT("Toggle") && !Listed[0].KeyText.IsEmpty());

	FInput::Press(*Input, Key);
	FAcModAccess::DispatchUiModHotkeys(*Hotkeys);
	FAcModAccess::DispatchUiModHotkeys(*Hotkeys);
	TestEqual(TEXT("one press while held"), First->HotkeyCalls, {TEXT("Toggle+")});
	FInput::Release(*Input, Key);
	FAcModAccess::DispatchUiModHotkeys(*Hotkeys);
	TestEqual(TEXT("then one release"), First->HotkeyCalls, {TEXT("Toggle+"), TEXT("Toggle-")});
	TestEqual(TEXT("the other object too, in the words it bound"), Second->HotkeyCalls, {TEXT("toggle+"), TEXT("toggle-")});

	// What one handler does counts for the calls after it in the same frame.
	IConsoleVariable& Switch = *IConsoleManager::Get().FindConsoleVariable(TEXT("ac.UiMods"));
	const int32 Previous = Switch.GetInt();
	ON_SCOPE_EXIT { Switch.SetWithCurrentPriority(Previous); };
	First->DuringHotkey = [&Switch]() { Switch.SetWithCurrentPriority(0); };
	FInput::Press(*Input, Key);
	FAcModAccess::DispatchUiModHotkeys(*Hotkeys);
	First->DuringHotkey = nullptr;
	FAcModAccess::DispatchUiModHotkeys(*Hotkeys);
	FInput::Release(*Input, Key);
	TestEqual(TEXT("the one that switched mods off is let go"), First->HotkeyCalls.Num(), 4);
	TestEqual(TEXT("the next one is not called"), Second->HotkeyCalls.Num(), 2);
	Switch.SetWithCurrentPriority(1);
	First->HotkeyCalls.SetNum(2);

	First->DuringHotkey = [&Bind, Second]() { Bind(Second, TEXT("Toggle")); };
	FInput::Press(*Input, Key);
	FAcModAccess::DispatchUiModHotkeys(*Hotkeys);
	First->DuringHotkey = nullptr;
	FInput::Release(*Input, Key);
	FAcModAccess::DispatchUiModHotkeys(*Hotkeys);
	TestEqual(TEXT("one bound again meanwhile starts over"), Second->HotkeyCalls.Num(), 2);
	First->HotkeyCalls.SetNum(2);

	First->DuringHotkey = [Hotkeys, Second]() { Hotkeys->UnbindObject(Second); };
	FInput::Press(*Input, Key);
	FAcModAccess::DispatchUiModHotkeys(*Hotkeys);
	FAcModAccess::DispatchUiModHotkeys(*Hotkeys, false);
	TestEqual(TEXT("leaving the world with it held is a release"), First->HotkeyCalls.Num(), 4);
	TestEqual(TEXT("an unbound object hears nothing"), Second->HotkeyCalls.Num(), 2);
	return true;
}

static FString ReadText(const FString& Path)
{
	FString Text;
	FFileHelper::LoadFileToString(Text, *Path);
	return Text;
}

// #10577: a mod's settings are kept per character and shared, bounded, and never lost to or broken by a bad file.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiModStorageTest, "Mattekar.UI.Mods.Storage.SaveAndLoad", AcModTestFlags)

bool FAcUiModStorageTest::RunTest(const FString&)
{
	constexpr EAcUiModStorageScope Shared = EAcUiModStorageScope::AllCharacters;
	const FString Root = FPaths::ConvertRelativePathToFull(
		FPaths::Combine(AcTestScratch::Dir(), TEXT("ModStorage"), FGuid::NewGuid().ToString()));
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root, false, true); };
	double Now = 100.0;
	const auto Make = [&Root, &Now](uint32 Character)
	{
		UAcUiModStorage* Storage = FAcModAccess::MakeUiModStorage(Root, [&Now]() { return Now; });
		FAcModAccess::SetUiModStorageCharacter(*Storage, Character);
		return Storage;
	};
	UObject* Mod = NewObject<UAcUiModTestLogic>(GetTransientPackage());
	const FString SharedFile = FPaths::Combine(Root, AcUiModOwner::MakeFolderName(Mod), TEXT("shared.json"));

	UAcUiModStorage* Storage = Make(0);
	TestFalse(TEXT("no character yet"), Storage->IsCharacterReady() || Storage->SetText(Mod, TEXT("Name"), TEXT("lost")));
	TestTrue(TEXT("a shared value needs none"), Storage->SetNumber(Mod, TEXT("Delay"), 1.5, Shared));
	FAcModAccess::TickUiModStorage(*Storage);
	TestFalse(TEXT("not written at once"), FPaths::FileExists(SharedFile));
	Now += 3.0;
	FAcModAccess::TickUiModStorage(*Storage);
	TestTrue(TEXT("written soon after"), FPaths::FileExists(SharedFile));

	FAcModAccess::SetUiModStorageCharacter(*Storage, 0x50000001u);
	Storage->SetText(Mod, TEXT("Name"), TEXT("quote \" and line\nend"));
	Storage->SetBool(Mod, TEXT("On"), true);
	Storage->LeaveWorld();
	TestFalse(TEXT("the character is gone"), Storage->IsCharacterReady());

	// Another start of the game.
	Storage = Make(0x50000001u);
	TestEqual(TEXT("text comes back"), Storage->GetText(Mod, TEXT("name"), TEXT("")), FString(TEXT("quote \" and line\nend")));
	TestTrue(TEXT("a yes comes back"), Storage->GetBool(Mod, TEXT("On"), false));
	TestEqual(TEXT("a number comes back"), Storage->GetNumber(Mod, TEXT("Delay"), 0.0, Shared), 1.5);
	TestEqual(TEXT("another kind reads as the default"), Storage->GetNumber(Mod, TEXT("Name"), 7.0), 7.0);
	TestEqual(TEXT("the names, sorted"), Storage->GetNames(Mod), {TEXT("Name"), TEXT("On")});
	TestTrue(TEXT("a value can be removed"), Storage->RemoveValue(Mod, TEXT("On")) && !Storage->HasValue(Mod, TEXT("On")));
	TestFalse(TEXT("another character has none of it"), Make(0x50000002u)->HasValue(Mod, TEXT("Name")));

	// Two clients on one PC: each saves only what it changed.
	UAcUiModStorage* Other = Make(0x50000002u);
	Other->SetNumber(Mod, TEXT("Theirs"), 2.0, Shared);
	Storage->SetNumber(Mod, TEXT("Mine"), 3.0, Shared);
	Other->LeaveWorld();
	Storage->LeaveWorld();
	TestEqual(TEXT("both clients' values are kept"), Make(1)->GetNames(Mod, Shared), {TEXT("Delay"), TEXT("Mine"), TEXT("Theirs")});

	Storage = Make(1);
	TestFalse(TEXT("a text over the limit is refused"),
		Storage->SetText(Mod, TEXT("Long"), FString::ChrN(FAcUiModData::MaxTextLength + 1, TEXT('x')), Shared));
	TestFalse(TEXT("a number that is none is refused"), Storage->SetNumber(Mod, TEXT("Bad"), NAN, Shared));
	TestFalse(TEXT("an empty name is refused"), Storage->SetBool(Mod, TEXT(" "), true, Shared));

	AddExpectedMessage(TEXT("are damaged"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	FFileHelper::SaveStringToFile(TEXT("{\"version\": 1, \"val"), *SharedFile);
	Storage = Make(1);
	TestEqual(TEXT("a damaged file gives defaults"), Storage->GetNumber(Mod, TEXT("Delay"), 9.0, Shared), 9.0);
	TestTrue(TEXT("and is kept aside"), FPaths::FileExists(SharedFile + TEXT(".bad")));
	Storage->SetNumber(Mod, TEXT("Delay"), 4.0, Shared);
	Storage->LeaveWorld();
	TestEqual(TEXT("the mod's settings go on"), Make(1)->GetNumber(Mod, TEXT("Delay"), 0.0, Shared), 4.0);

	AddExpectedMessage(TEXT("from a later version"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	const FString Later = TEXT("{\"version\": 2, \"values\": {}, \"new\": 1}");
	FFileHelper::SaveStringToFile(Later, *SharedFile);
	Storage = Make(1);
	TestTrue(TEXT("a later game's file: values work this session"), Storage->SetNumber(Mod, TEXT("Delay"), 5.0, Shared) &&
		Storage->GetNumber(Mod, TEXT("Delay"), 0.0, Shared) == 5.0);
	Storage->LeaveWorld();
	TestEqual(TEXT("and the file is left alone"), ReadText(SharedFile), Later);

	AddExpectedMessage(TEXT("2 values could not be used"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	FFileHelper::SaveStringToFile(TEXT("{\"version\": 1, \"values\": {\"Good\": 1, \"List\": [1], \"None\": null}}"), *SharedFile);
	TestEqual(TEXT("a value of no known kind is left out, the rest kept"), Make(1)->GetNames(Mod, Shared), {TEXT("Good")});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiModDataLimitsTest, "Mattekar.UI.Mods.Storage.Limits", AcModTestFlags)

bool FAcUiModDataLimitsTest::RunTest(const FString&)
{
	FAcUiModData Data;
	FAcUiModData::FValue Value;
	// The character JSON makes the most of: six bytes for one.
	Value.Text = FString::ChrN(FAcUiModData::MaxTextLength, TCHAR(1));
	int32 Kept = 0;
	while (Data.Set(FString::Printf(TEXT("key%d"), Kept), Value))
	{
		++Kept;
	}
	TestTrue(TEXT("the total size stops it"), Kept > 32 && Kept < FAcUiModData::MaxKeys);
	const FString Text = Data.Serialize();
	TestTrue(TEXT("a full file can be read again"), FTCHARToUTF8(*Text).Length() <= FAcUiModData::MaxFileBytes);
	FAcUiModData Again;
	int32 LeftOut = 0;
	TestTrue(TEXT("whole"), Again.Parse(Text, LeftOut) == FAcUiModData::EParse::Read && LeftOut == 0 &&
		Again.GetValues().Num() == Kept);
	TestTrue(TEXT("removing one makes room"), Data.Remove(TEXT("key0")) && Data.Set(TEXT("other"), Value));

	FAcUiModData Many;
	Value.Text = TEXT("x");
	for (int32 Index = 0; Index < FAcUiModData::MaxKeys; ++Index)
	{
		Many.Set(FString::Printf(TEXT("key%d"), Index), Value);
	}
	TestFalse(TEXT("the number of names is bounded"), Many.Set(TEXT("more"), Value));
	Value.Text = TEXT("y");
	TestTrue(TEXT("a name it has can still change"), Many.Set(TEXT("KEY1"), Value));
	return true;
}

// #10577: when a mod's logic runs, and that nothing reaches it once it stopped.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiModLogicLifetimeTest, "Mattekar.UI.Mods.Logic.Lifetime", AcModTestFlags)

bool FAcUiModLogicLifetimeTest::RunTest(const FString&)
{
	UAcUiModTestLogic* Defaults = GetMutableDefault<UAcUiModTestLogic>();
	ON_SCOPE_EXIT { FAcModAccess::SetUiModLogicLifetime(*Defaults, EAcUiModLifetime::InWorld); };
	const TSubclassOf<UAcUiModLogic> Class = UAcUiModTestLogic::StaticClass();
	UAcUiModDomain* Mods = FAcModAccess::MakeUiMods({Class});
	FAcModAccess::RunUiModLogic(*Mods, false);
	TestNull(TEXT("in-world logic waits for a character"), Mods->FindLogic(Class));
	FAcModAccess::RunUiModLogic(*Mods, true);
	UAcUiModTestLogic* Running = Cast<UAcUiModTestLogic>(Mods->FindLogic(Class));
	if (!TestNotNull(TEXT("and starts with them"), Running))
	{
		return false;
	}
	TestTrue(TEXT("in the world"), Running->IsInWorld());
	FAcModAccess::RunUiModLogic(*Mods, true);
	TestTrue(TEXT("one object, not one a tick"), Mods->FindLogic(Class) == Running);

	UAcUiChat* Events = NewObject<UAcUiChat>(GetTransientPackage());
	Events->OnCommandsChanged.AddDynamic(Running, &UAcUiModTestLogic::HandleEvent);
	Events->OnCommandsChanged.Broadcast();
	Mods->OnBridgeLost();
	Events->OnCommandsChanged.Broadcast();
	TestNull(TEXT("it stops when they leave"), Mods->FindLogic(Class));
	TestEqual(TEXT("and no event it bound reaches it after"), Running->EventCalls, 1);

	FAcModAccess::SetUiModLogicLifetime(*Defaults, EAcUiModLifetime::Session);
	FAcModAccess::RunUiModLogic(*Mods, false);
	UAcUiModLogic* Session = Mods->FindLogic(Class);
	if (!TestNotNull(TEXT("session logic starts before one"), Session))
	{
		return false;
	}
	// A native object does not copy the class default; a mod's Blueprint does.
	FAcModAccess::SetUiModLogicLifetime(*Session, EAcUiModLifetime::Session);
	TestFalse(TEXT("not in the world"), Session->IsInWorld());
	FAcModAccess::RunUiModLogic(*Mods, true);
	Mods->OnBridgeLost();
	TestTrue(TEXT("and outlives one"), Mods->FindLogic(Class) == Session && !Session->IsInWorld());
	Mods->Deinitialize();
	TestTrue(TEXT("it stops with the game"), !IsValid(Session));
	return true;
}

// #10577: whose settings and hotkeys a call is for.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiModOwnerTest, "Mattekar.UI.Mods.OwnerIsItsPlugin", AcModTestFlags)

bool FAcUiModOwnerTest::RunTest(const FString&)
{
	const UClass* Sample = LoadClass<UObject>(nullptr, TEXT("/AcSampleUiMod/UI/WBP_AcUiModelProof.WBP_AcUiModelProof_C"));
	if (TestNotNull(TEXT("the sample's panel loads"), Sample))
	{
		TestEqual(TEXT("a mod's class belongs to its plugin"), AcUiModOwner::FindModName(Sample->GetDefaultObject()),
			FString(TEXT("AcSampleUiMod")));
	}
	const UObject* Own = GetDefault<UAcUiModTestLogic>();
	TestTrue(TEXT("the game's own to none"), AcUiModOwner::FindModName(Own).IsEmpty());
	TestEqual(TEXT("which still has a folder"), AcUiModOwner::MakeFolderName(Own), FString(TEXT("AcUiModTestLogic")));
	return true;
}

#endif
