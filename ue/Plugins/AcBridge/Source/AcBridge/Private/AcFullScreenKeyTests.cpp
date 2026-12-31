#include "AcFullScreenKey.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Framework/Application/SlateApplication.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace
{
/** What stands behind the filter, as a focused button or character row does: counts the Enters that reach it. */
struct FEnterCounter final : IInputProcessor
{
	void Tick(const float, FSlateApplication&, TSharedRef<ICursor>) override {}
	bool HandleKeyDownEvent(FSlateApplication&, const FKeyEvent&) override
	{
		++Presses;
		return true;
	}
	bool HandleKeyUpEvent(FSlateApplication&, const FKeyEvent&) override
	{
		++Releases;
		return true;
	}
	int32 Presses = 0;
	int32 Releases = 0;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFullScreenKeyTest, "Mattekar.UI.FullScreenKey",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFullScreenKeyTest::RunTest(const FString& Parameters)
{
	int32 Switches = 0;
	bool bGameHasFocus = true;
	FSlateApplication& Slate = FSlateApplication::Get();
	const TSharedRef<FAcFullScreenKey> FullScreenKey = MakeShared<FAcFullScreenKey>([&]
	{
		Switches += bGameHasFocus ? 1 : 0;
		return bGameHasFocus;
	});
	const TSharedRef<FEnterCounter> Behind = MakeShared<FEnterCounter>();
	Slate.RegisterInputPreProcessor(FullScreenKey, 0);
	Slate.RegisterInputPreProcessor(Behind, 1);
	ON_SCOPE_EXIT
	{
		Slate.UnregisterInputPreProcessor(Behind);
		Slate.UnregisterInputPreProcessor(FullScreenKey);
	};

	const uint32 User = Slate.GetUserIndexForKeyboard();
	const FModifierKeysState None;
	const FModifierKeysState Alt(false, false, false, false, true, false, false, false, false);
	const FModifierKeysState AltGr(false, false, true, false, false, true, false, false, false);
	const auto Enter = [&Slate, User](const FModifierKeysState& Down, const FModifierKeysState& Up)
	{
		Slate.ProcessKeyDownEvent(FKeyEvent(EKeys::Enter, Down, User, false, 0, 0));
		Slate.ProcessKeyDownEvent(FKeyEvent(EKeys::Enter, Up, User, true, 0, 0));
		Slate.ProcessKeyUpEvent(FKeyEvent(EKeys::Enter, Up, User, false, 0, 0));
	};

	Enter(Alt, Alt);
	TestEqual(TEXT("Alt+Enter switches full screen once"), Switches, 1);
	Enter(Alt, None);
	TestEqual(TEXT("Alt let go first: once again"), Switches, 2);
	TestEqual(TEXT("no press, held or not, reaches what has the focus"), Behind->Presses, 0);
	TestEqual(TEXT("nor a release"), Behind->Releases, 0);

	Enter(None, None);
	TestEqual(TEXT("Enter alone goes on, with its repeat"), Behind->Presses, 2);
	TestEqual(TEXT("and its release"), Behind->Releases, 1);
	Enter(AltGr, AltGr);
	TestEqual(TEXT("AltGr+Enter goes on too"), Behind->Presses, 4);

	bGameHasFocus = false;
	Enter(Alt, Alt);
	TestEqual(TEXT("so does Alt+Enter in an editor window"), Behind->Presses, 6);
	TestEqual(TEXT("none of these switches"), Switches, 2);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
