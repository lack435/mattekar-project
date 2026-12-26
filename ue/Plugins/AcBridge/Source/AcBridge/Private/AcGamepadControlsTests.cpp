#include "AcGamepadControls.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcGamepad.h"
#include "AcGamepadControlsDomain.h"
#include "AcGamepadTestSwitch.h"
#include "AcInputActionCatalog.h"
#include "AcUiSlateTestHost.h"
#include "Kit/SAcGamepadControls.h"

#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformProcess.h"
#include "Input/HittestGrid.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Rendering/DrawElements.h"

// #9506: the controls picture. The page that opens it is AcSettingsBindingCaptureTests.cpp.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadControlsWordsTest, "Mattekar.UI.GamepadControls.NamesWhatEachButtonDoes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadControlsWordsTest::RunTest(const FString&)
{
	const FScopedGamepadSwitch Switch(true);
	const auto Describe = [](const FAcInputBindingSet& Player, const FKey& Button)
	{
		FAcInputBindingSet Live = Player;
		AcGamepad::LayDefaultButtons(Live);
		return AcGamepadControls::Describe(Live, Button).ToString();
	};
	const auto Name = [](const TCHAR* Action) { return AcInputActionCatalog::Find(Action)->DisplayName.ToString(); };
	FAcInputBindingSet Player;
	Player.ResetToDefaults();
	TestEqual(TEXT("Y jumps"), Describe(Player, EKeys::Gamepad_FaceButton_Top), Name(TEXT("move.jump")));
	TestEqual(TEXT("X does one thing in a fight, one in magic and one in peace, all in plain words"),
		Describe(Player, EKeys::Gamepad_FaceButton_Left), FString(TEXT("Attack / Cast Spell / Inspect")));
	Player.FindMutable(TEXT("move.jump"), EAcInputBindingDevice::Gamepad, EAcInputBindingSlot::Primary)->Key =
		EKeys::Gamepad_Special_Left;
	TestEqual(TEXT("a rebound button says so"), Describe(Player, EKeys::Gamepad_Special_Left), Name(TEXT("move.jump")));
	TestTrue(TEXT("and the one it left says nothing"), Describe(Player, EKeys::Gamepad_FaceButton_Top).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadControlsPressTest, "Mattekar.UI.GamepadControls.AnyButtonCloses",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadControlsPressTest::RunTest(const FString&)
{
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: skipped"));
		return true;
	}
	FScopedGamepadSwitch Switch(false);
	ON_SCOPE_EXIT { AcGamepadControls::Close(); };
	FAcInputBindingSet Player;
	Player.ResetToDefaults();
	AcGamepadControls::Open(nullptr, Player, true);
	TestFalse(TEXT("off, there is no picture"), AcGamepadControls::IsOpen());
	TestFalse(TEXT("and no press is taken"), AcGamepadControls::HandlePress(EKeys::Gamepad_FaceButton_Bottom, false));

	Switch.Set(true);
	AcGamepadControls::Open(nullptr, Player, true);
	TestTrue(TEXT("over a menu a held key is held back"), AcGamepadControls::HandlePress(EKeys::Gamepad_DPad_Down, true));
	TestTrue(TEXT("and leaves the picture open"), AcGamepadControls::IsOpen());
	TestTrue(TEXT("a key of the keyboard ends there"), AcGamepadControls::HandlePress(EKeys::Escape, false));
	TestFalse(TEXT("having closed it"), AcGamepadControls::IsOpen());

	AcGamepadControls::Open(nullptr, Player, false);
	TestFalse(TEXT("over play, a press already on its way is the game's"),
		AcGamepadControls::HandlePress(EKeys::Gamepad_FaceButton_Bottom, false));
	TestTrue(TEXT("and does not close it"), AcGamepadControls::IsOpen());
	FPlatformProcess::Sleep(0.65f);
	TestFalse(TEXT("the stick goes on moving the character"), AcGamepadControls::HandlePress(EKeys::Gamepad_LeftStick_Up, false));
	TestTrue(TEXT("with the picture up"), AcGamepadControls::IsOpen());
	TestTrue(TEXT("a button closes it and does nothing else"),
		AcGamepadControls::HandlePress(EKeys::Gamepad_FaceButton_Bottom, false));
	TestFalse(TEXT("closed"), AcGamepadControls::IsOpen());
	TestTrue(TEXT("and it was seen"), AcGamepadControls::IsSeen());
	AcGamepadControls::Open(nullptr, Player, false);
	FPlatformProcess::Sleep(0.65f);
	TestFalse(TEXT("a key of the keyboard still does its own thing"), AcGamepadControls::HandlePress(EKeys::W, false));
	TestFalse(TEXT("and closes it"), AcGamepadControls::IsOpen());
	AcGamepadControls::Open(nullptr, Player, true);
	AcGamepadControls::EndSession(nullptr);
	TestFalse(TEXT("a game that ends takes its picture along"), AcGamepadControls::IsOpen());
	TestFalse(TEXT("and the next has not seen it"), AcGamepadControls::IsSeen());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadControlsPaintTest, "Mattekar.UI.GamepadControls.Paints",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/** A panel drawn by hand: it paints, and the pad's fill keeps to its outline. */
bool FAcGamepadControlsPaintTest::RunTest(const FString&)
{
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: skipped"));
		return true;
	}
	const SAcGamepadControls::FPadBody Body = SAcGamepadControls::MakePadBody();
	const auto Cross = [](const FVector2f& A, const FVector2f& B) { return A.X * B.Y - A.Y * B.X; };
	float Inside = 0.0f;
	for (int32 Index = 0; Index < Body.Outline.Num(); ++Index)
	{
		Inside += 0.5f * Cross(Body.Outline[Index], Body.Outline[(Index + 1) % Body.Outline.Num()]);
	}
	float Filled = 0.0f;
	for (int32 Index = 0; Index + 2 < Body.Triangles.Num(); Index += 3)
	{
		const FVector2f& From = Body.Outline[Body.Triangles[Index]];
		Filled += 0.5f * FMath::Abs(Cross(Body.Outline[Body.Triangles[Index + 1]] - From,
			Body.Outline[Body.Triangles[Index + 2]] - From));
	}
	// Triangles that cover the shape have its area only when none leaves it or lies over another.
	TestEqual(TEXT("the fill is the outline's inside, no more"), Filled, FMath::Abs(Inside), 1.0f);

	FAcInputBindingSet Live;
	Live.ResetToDefaults();
	AcGamepad::LayDefaultButtons(Live);
	for (const FIntPoint& Size : {FIntPoint(1920, 1080), FIntPoint(1280, 720)})
	{
		const TSharedRef<SAcGamepadControls> Panel = SNew(SAcGamepadControls).Bindings(&Live).OverMenu(true);
		const FVector2D Room(Size);
		FAcUiSlateTestHost Host(Panel, Room);
		FHittestGrid Grid;
		Grid.SetHittestArea(FVector2f::ZeroVector, FVector2f(Room));
		FSlateWindowElementList Elements(Host.Window);
		Host.Window->Paint(FPaintArgs(nullptr, Grid, FVector2D::ZeroVector, 0.0, 0.0f),
			FGeometry::MakeRoot(Room, FSlateLayoutTransform()), FSlateRect(FVector2D::ZeroVector, Room), Elements, 0,
			FWidgetStyle(), true);
		TestFalse(FString::Printf(TEXT("the pad is painted at %d x %d"), Size.X, Size.Y),
			Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_CustomVerts)>().IsEmpty());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadControlsNoticeTest, "Mattekar.UI.GamepadControls.FirstUseWaitsForCalm",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadControlsNoticeTest::RunTest(const FString&)
{
	FAcGamepadControlsNotice Notice;
	FAcGamepadControlsNotice::FInputs Now;
	Now.Health = 100.0f;
	const auto Run = [&Notice, &Now](float Seconds)
	{
		bool bShown = false;
		for (float Time = 0.0f; Time < Seconds; Time += 0.1f)
		{
			bShown = Notice.Update(Now, 0.1f);
		}
		return bShown;
	};
	Now.bAtPeace = true;
	TestFalse(TEXT("a keyboard player never sees it"), Run(10.0f));
	Now.bPadPlays = true;
	TestFalse(TEXT("not at the first push of a stick"), Run(1.0f));
	Now.Health = 80.0f;
	TestFalse(TEXT("a hit starts the wait again"), Run(2.0f));
	TestTrue(TEXT("a calm moment later it shows"), Run(1.0f));
	Now.bAtPeace = false;
	TestFalse(TEXT("never in a fight"), Run(10.0f));
	Now.bAtPeace = true;
	Now.bSeen = true;
	TestFalse(TEXT("and only once"), Run(10.0f));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
