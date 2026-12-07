#include "AcDecalPluginInput.h"

#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS

#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"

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
	const uint32 KeyShift = 1u | (MapVirtualKeyW(VK_SHIFT, MAPVK_VK_TO_VSC) << 16);
	TestFalse(TEXT("Shift is the bindings'"), AcReplayPluginKey(SlateApp, WM_KEYDOWN, VK_SHIFT, KeyShift, State, true));
	TestTrue(TEXT("The plugin's Shift is held"), State.bShiftDown);
	TestEqual(TEXT("With it a letter types upper case"), AcPluginKeyCharacter('M', KeyM, State, false), TCHAR('M'));
	TestFalse(TEXT("A letter with no box typing is the bindings'"),
		AcReplayPluginKey(SlateApp, WM_KEYDOWN, 'M', KeyM, State, false));
	AcReplayPluginKey(SlateApp, WM_KEYUP, VK_SHIFT, KeyShift | 0xC0000000u, State, false);
	TestFalse(TEXT("Its release lets Shift go"), State.bShiftDown);
	// A press Slate took has its release go there too, even once no box types; a reset lets go of the rest. F24 types
	// nothing and is bound to nothing in the editor this runs in.
	const uint32 KeyF24 = 1u | (MapVirtualKeyW(VK_F24, MAPVK_VK_TO_VSC) << 16);
	TestTrue(TEXT("A press while a box types goes to Slate"),
		AcReplayPluginKey(SlateApp, WM_KEYDOWN, VK_F24, KeyF24, State, true) && State.SlateKeys.Contains(VK_F24));
	AcReplayPluginKey(SlateApp, WM_KEYUP, VK_F24, KeyF24 | 0xC0000000u, State, false);
	TestTrue(TEXT("Its release reaches Slate after the box let go"), State.SlateKeys.IsEmpty());
	AcReplayPluginKey(SlateApp, WM_KEYDOWN, VK_SHIFT, KeyShift, State, false);
	AcReplayPluginKey(SlateApp, WM_KEYDOWN, VK_F24, KeyF24, State, true);
	AcReleasePluginInput(SlateApp, State);
	TestTrue(TEXT("A reset lets go of the held key and Shift"), State.SlateKeys.IsEmpty() && !State.bShiftDown);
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
