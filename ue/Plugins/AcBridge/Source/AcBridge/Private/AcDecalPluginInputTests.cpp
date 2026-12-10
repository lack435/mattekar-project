#include "AcDecalPluginInput.h"

#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS

#include "AcBridgeInputTestAccess.h"
#include "AcOriginalViewKeymap.h"
#include "AcUiSlateTestHost.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Widgets/Input/SEditableText.h"

#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDecalPluginKeyTest, "Mattekar.Decal.PluginPostedKeys",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDecalPluginKeyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// #7045: a plugin types a name as posted key presses; each types its letter with the plugin's own Shift.
	const uint32 KeyM = 1u | (MapVirtualKeyW('M', MAPVK_VK_TO_VSC) << 16);
	FAcPluginInputState State;
	TestEqual(TEXT("A bare letter types lower case"), AcPluginKeyCharacter('M', KeyM, State, false), TCHAR('m'));
	TestEqual(TEXT("Caps Lock types upper case"), AcPluginKeyCharacter('M', KeyM, State, true), TCHAR('M'));
	TestEqual(TEXT("A function key types nothing"),
		AcPluginKeyCharacter(VK_F1, 1u | (MapVirtualKeyW(VK_F1, MAPVK_VK_TO_VSC) << 16), State, false), TCHAR(0));
	if (!FSlateApplication::IsInitialized())
	{
		return true;
	}
	// Outside a retail box the keys stay the bindings', and the posted Shift still counts for the next typed key.
	FSlateApplication& SlateApp = FSlateApplication::Get();
	const TSharedRef<SEditableText> Edit = SNew(SEditableText);
	FAcUiSlateTestHost Host(Edit);
	SlateApp.SetKeyboardFocus(Edit, EFocusCause::SetDirectly);
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>();
	FAcBridgeInputTestAccess::SetDecalKeymap(*Input, FAcOriginalViewKeymap{});
	const auto Replay = [&SlateApp, &State, Input](uint32 Message, uint32 VirtualKey, uint32 LParam, bool bTyping)
	{
		return AcReplayPluginKey(SlateApp, Message, VirtualKey, LParam, State, bTyping, *Input);
	};
	const uint32 KeyShift = 1u | (MapVirtualKeyW(VK_SHIFT, MAPVK_VK_TO_VSC) << 16);
	TestFalse(TEXT("Shift is never typed"), Replay(WM_KEYDOWN, VK_SHIFT, KeyShift, true));
	TestEqual(TEXT("With it a letter types upper case"), AcPluginKeyCharacter('M', KeyM, State, false), TCHAR('M'));
	TestFalse(TEXT("A letter with no box typing is the bindings'"),
		Replay(WM_KEYDOWN, 'M', KeyM, false));
	Replay(WM_KEYUP, VK_SHIFT, KeyShift | 0xC0000000u, false);
	TestEqual(TEXT("Its release lets Shift go"), AcPluginKeyCharacter('M', KeyM, State, false), TCHAR('m'));
	// A text press Slate took has its release go there too, even once no box types.
	const uint32 KeyF24 = 1u | (MapVirtualKeyW(VK_F24, MAPVK_VK_TO_VSC) << 16);
	TestTrue(TEXT("An unbound non-character key reaches the edit"), Replay(WM_KEYDOWN, VK_F24, KeyF24, true));
	Replay(WM_KEYUP, VK_F24, KeyF24 | 0xC0000000u, true);
	TestTrue(TEXT("A character press while a box types goes to Slate"),
		Replay(WM_KEYDOWN, 'M', KeyM, true) && State.SlateKeys.Contains('M'));
	TestTrue(TEXT("The text key keeps its route after the box lost focus"),
		Replay(WM_KEYDOWN, 'M', KeyM | 0x40000000u, false));
	TestTrue(TEXT("The release goes to Slate too"), Replay(WM_KEYUP, 'M', KeyM | 0xC0000000u, false));
	TestTrue(TEXT("Its release reaches Slate after the box let go"), State.SlateKeys.IsEmpty());
	Replay(WM_KEYDOWN, VK_SHIFT, KeyShift, false);
	Replay(WM_KEYDOWN, 'M', KeyM, true);
	AcReleasePluginInput(SlateApp, State);
	TestTrue(TEXT("A reset lets go of the held key"), State.SlateKeys.IsEmpty());
	TestEqual(TEXT("A reset also releases Shift"), AcPluginKeyCharacter('M', KeyM, State, false), TCHAR('m'));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDecalBoundKeyFocusTest, "Mattekar.Decal.BoundKeyFocus",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDecalBoundKeyFocusTest::RunTest(const FString&)
{
	using Access = FAcBridgeInputTestAccess;
	const TSharedRef<SEditableText> Edit = SNew(SEditableText);
	FAcUiSlateTestHost Host(Edit);
	FSlateApplication& Slate = FSlateApplication::Get();
	Slate.SetKeyboardFocus(Edit, EFocusCause::SetDirectly);
	if (!TestTrue(TEXT("the edit received keyboard focus"), Edit->HasKeyboardFocus()))
	{
		return false;
	}
	for (const EAcInputPreset Preset : {EAcInputPreset::Modern, EAcInputPreset::Classic})
	{
		for (const bool bOriginalView : {false, true})
		{
			UAcBridgeInput* Input = NewObject<UAcBridgeInput>();
			UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
			Access::SetNativeLobby(*Input, *Lobby);
			FAcInputBindingSet Bindings;
			Bindings.ResetToPreset(Preset);
			Input->ApplyCommittedBindings(Bindings);
			Input->SetOriginalViewBindingsActive(bOriginalView, bOriginalView);
			Access::SetDecalKeymap(*Input, FAcOriginalViewKeymap{});
			Input->SetCombatMode(EAcInputCombatModes::Melee);
			Access::SetApplicationActive(*Input, false);
			FAcPluginInputState State;
			const auto Post = [&](uint32 Message, uint32 VirtualKey, uint32 Extra = 0u)
			{
				const uint32 LParam = 1u | (MapVirtualKeyW(VirtualKey, MAPVK_VK_TO_VSC) << 16) | Extra;
				const bool bText = AcReplayPluginKey(Slate, Message, VirtualKey, LParam, State, Edit->HasKeyboardFocus(), *Input);
				if (!bText)
				{
					Input->ApplyDecalKey(Message, VirtualKey, LParam);
				}
				return bText;
			};

			Edit->SetText(FText::FromString(TEXT("draft")));
			FAcUiSlateTestHost::PressKey(EKeys::Home);
			for (const uint32 VirtualKey : {VK_DELETE, VK_END, VK_NEXT})
			{
				TestFalse(TEXT("a bound attack never enters the edit"), Post(WM_KEYDOWN, VirtualKey));
				TestTrue(TEXT("a bound attack is held with the application inactive"), Access::DecalAttack(*Input));
				TestFalse(TEXT("a bound repeat stays out of the edit"), Post(WM_KEYDOWN, VirtualKey, 1u << 30));
				Post(WM_KEYUP, VirtualKey, 0xC0000000u);
				TestFalse(TEXT("the posted release clears the attack"), Access::DecalAttack(*Input));
			}
			TestEqual(TEXT("posted attack keys leave the draft intact"), Edit->GetText().ToString(), FString(TEXT("draft")));
			FAcUiSlateTestHost::PressKey(EKeys::End);
			FAcUiSlateTestHost::Type(TEXT("x"));
			TestEqual(TEXT("the player's own character still types"), Edit->GetText().ToString(), FString(TEXT("draftx")));
			TestTrue(TEXT("a printable key still types when it also has a gameplay binding"), Post(WM_KEYDOWN, 'M'));
			Post(WM_KEYUP, 'M', 0xC0000000u);
			TestTrue(TEXT("the posted letter reached the edit"),
				Edit->GetText().ToString().Equals(TEXT("draftxm"), ESearchCase::IgnoreCase));
			TestFalse(TEXT("a numpad key is never typed"), Post(WM_KEYDOWN, VK_NUMPAD8));
			Post(WM_KEYUP, VK_NUMPAD8, 0xC0000000u);
			Post(WM_KEYDOWN, VK_CONTROL);
			TestFalse(TEXT("a Ctrl chord stays on the gameplay route"), Post(WM_KEYDOWN, '1'));
			Post(WM_KEYUP, '1', 0xC0000000u);
			Post(WM_KEYUP, VK_CONTROL, 0xC0000000u);
			for (const uint32 Modifier : {VK_CONTROL, VK_MENU})
			{
				constexpr uint32 Extended = 1u << 24;
				Post(WM_KEYDOWN, Modifier);
				Post(WM_KEYDOWN, Modifier, Extended);
				Post(WM_KEYUP, Modifier, 0xC0000000u);
				TestFalse(TEXT("a bound chord still goes to gameplay with the opposite modifier held"),
					Post(WM_KEYDOWN, 'M'));
				Post(WM_KEYUP, 'M', 0xC0000000u);
				Post(WM_KEYUP, Modifier, Extended | 0xC0000000u);
			}
			TestTrue(TEXT("Backspace is still a text key"), Post(WM_KEYDOWN, VK_BACK));
			Post(WM_KEYUP, VK_BACK, 0xC0000000u);
			TestEqual(TEXT("Backspace edited the draft"), Edit->GetText().ToString(), FString(TEXT("draftx")));
			Slate.ClearKeyboardFocus(EFocusCause::SetDirectly);
			TestFalse(TEXT("the same letter goes to the game without an edit"), Post(WM_KEYDOWN, 'M'));
			TestTrue(TEXT("the letter activated its gameplay binding"), Input->IsDecalKeyHeld('M', 1));
			Slate.SetKeyboardFocus(Edit, EFocusCause::SetDirectly);
			TestFalse(TEXT("the held gameplay letter does not reroute to text on a repeat"),
				Post(WM_KEYDOWN, 'M', 0x40000000u));
			Post(WM_KEYUP, 'M', 0xC0000000u);
			TestEqual(TEXT("the gameplay repeat kept the draft"), Edit->GetText().ToString(), FString(TEXT("draftx")));
			TestTrue(TEXT("main Enter stays with the edit"), Post(WM_KEYDOWN, VK_RETURN));
			TestFalse(TEXT("numpad Enter keeps its gameplay route even when main Enter is held"),
				Post(WM_KEYDOWN, VK_RETURN, 1u << 24));
			Post(WM_KEYUP, VK_RETURN, 0xC1000000u);
			Post(WM_KEYUP, VK_RETURN, 0xC0000000u);
			Slate.SetKeyboardFocus(Edit, EFocusCause::SetDirectly);
			Input->ReleaseDecalKeys();
			AcReleasePluginInput(Slate, State);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDecalPluginInputOrderTest, "Mattekar.Decal.PluginInputOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDecalPluginInputOrderTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// #7090: Mag-Tools posts F12, F4, a click on the page F4 opens and more, in one go.
	auto Posted = [](uint32 Message, uint32 VirtualKey)
	{
		AcDecal::FPostedKey Key{};
		Key.Message = Message;
		Key.VirtualKey = VirtualKey;
		return Key;
	};
	FAcPluginInputQueue Queue;
	Queue.Append({Posted(WM_KEYDOWN, VK_F12), Posted(WM_KEYDOWN, VK_F4), Posted(WM_LBUTTONDOWN, 0), Posted(WM_KEYDOWN, 'M')});
	TArray<uint32> Seen;
	auto Handle = [&Seen](const AcDecal::FPostedKey& Key)
	{
		Seen.Add(Key.VirtualKey);
		return Key.VirtualKey == VK_F12 || Key.VirtualKey == VK_F4;
	};
	Queue.Drain(100, Handle);
	TestEqual(TEXT("A panel key holds what follows it"), Seen, TArray<uint32>{VK_F12});
	Queue.Drain(101, Handle);
	TestEqual(TEXT("until its page is laid out"), Seen.Num(), 1);
	Queue.Append({Posted(WM_KEYDOWN, 'X')});
	Queue.Drain(102, Handle);
	TestEqual(TEXT("then the next panel key acts and holds the rest again"), Seen, TArray<uint32>({VK_F12, VK_F4}));
	Queue.Drain(104, Handle);
	TestEqual(TEXT("The rest follows in the order it was posted"), Seen,
		TArray<uint32>({VK_F12, VK_F4, 0u, uint32('M'), uint32('X')}));
	TestEqual(TEXT("and nothing waits"), Queue.Num(), 0);
	Queue.Append({Posted(WM_KEYDOWN, VK_F12), Posted(WM_KEYDOWN, 'M')});
	Queue.Drain(105, Handle);
	Queue.Reset();
	Queue.Append({Posted(WM_KEYDOWN, 'Y')});
	Queue.Drain(105, Handle);
	TestEqual(TEXT("A reset drops what waits and its hold"), Seen.Last(), uint32('Y'));
	// A plugin that posts faster than its input settles: the backlog is bounded, and what passes it is dropped.
	TArray<AcDecal::FPostedKey> Burst;
	Burst.Init(Posted(WM_KEYDOWN, VK_F12), FAcPluginInputQueue::Capacity);
	TestTrue(TEXT("A full backlog is kept"), Queue.Append(Burst));
	TestFalse(TEXT("One more batch overflows it"), Queue.Append({Posted(WM_KEYDOWN, 'Z')}));
	TestEqual(TEXT("and nothing waits after"), Queue.Num(), 0);
	return true;
}

#endif
