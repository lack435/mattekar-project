#include "AcPreWorldScreen.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcPreWorldScreenTestFixture.h"
#include "AcCharacterScreenStyle.h"
#include "AcShellGamepadTestLayer.h"
#include "AcUiKitConformance.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiSoftLight.h"
#include "AcUiSettleTestHelpers.h"
#include "AcUiSlateTestHost.h"
#include "AcUiTextCheck.h"
#include "AcUiTheme.h"
#include "Util/AcConsoleVariableOverride.h"

#include "Components/ScrollBox.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// #9476: character select over the character's scene (ac.CharacterScreens 1), with no scene drawn: the same roster,
// guards and waits as the current screen, laid out by the stage.

namespace AcPreWorldSceneLayoutTests
{
	using namespace AcPreWorldScreenTests;

	/** The new screens on while it lives. */
	struct FScreensOn
	{
		FScreensOn() { Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("1")); }
		~FScreensOn() { Switch.Restore(); }
		FAcConsoleVariableOverride Switch;
	};

	/** Count characters who can be entered, the first (or Selected) selected; the last waits for deletion when bLastDeleted. */
	void PublishMany(UAcPreWorldModel& Model, int32 Count, bool bLastDeleted = false, int32 Selected = 0)
	{
		TArray<FAcPreWorldIdentityValue> Identities;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			Identities.Add(MakeIdentity(AldricGid + Index,
				Index == 1 ? TEXT("Bartholomew Everwinter of Eastham") : *FString::Printf(TEXT("Aldric %c"), TEXT('A') + Index),
				Index, bLastDeleted && Index == Count - 1));
		}
		FAcUiModelTestAccess::SetPreWorldRoster(Model, AC_PREWORLD_MODE_CHARACTER_LIST, Count > 0 ? AldricGid + Selected : 0u, 20u,
			MoveTemp(Identities), false);
	}

	FSlateRect RectOf(const UAcPreWorldScreen& Screen, const TCHAR* Name)
	{
		const UWidget* Widget = Find<UWidget>(Screen, Name);
		return Widget && Widget->GetCachedWidget().IsValid()
			? Widget->GetCachedWidget()->GetPaintSpaceGeometry().GetLayoutBoundingRect() : FSlateRect();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldSceneLayoutRosterTest,
	"Mattekar.UI.PreWorld.SceneLayout.Roster",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldSceneLayoutRosterTest::RunTest(const FString&)
{
	using namespace AcPreWorldSceneLayoutTests;
	ExpectNoPlayerFocus(*this);
	FHudLayoutTestViewport Viewport;
	{
		const FOldScreens Old;
		UAcPreWorldScreen* Current = MakeScreen(*this, Viewport);
		TestFalse(TEXT("switched off: the current layout"), !Current || Current->UsesSceneLayout());
		TestNull(TEXT("with none of the stage built"), Find<UWidget>(*Current, TEXT("PreWorldSelectStage")));
		Current->RemoveFromParent();
	}
	const FScreensOn On;
	UAcPreWorldScreen* Screen = MakeScreen(*this, Viewport);
	if (!TestTrue(TEXT("switched on: the scene layout"), Screen && Screen->UsesSceneLayout()))
	{
		return false;
	}
	ON_SCOPE_EXIT { Screen->RemoveFromParent(); };
	TestFalse(TEXT("no game yet: the wait, not the stage"), IsShown(*Screen, TEXT("PreWorldSelectStage")));
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	UAcPreWorldModel& Model = *Domain->GetModel();
	PublishRoster(Model);
	Screen->SetPreWorldDomain(Domain);
	TestTrue(TEXT("the roster: the stage"), IsShown(*Screen, TEXT("PreWorldSelectStage")));
	TestEqual(TEXT("a row for each character"), ChildCount(*Screen, TEXT("PreWorldRoster")), 2);
	TestEqual(TEXT("the slots used"), TextOf(*Screen, TEXT("PreWorldSelectListHeadingNote")), FString(TEXT("1 of 5")));
	TestEqual(TEXT("the selected character's name"), TextOf(*Screen, TEXT("PreWorldSelectName")), FString(TEXT("Aldric")));
	TestEqual(TEXT("one never seen here says so"), TextOf(*Screen, TEXT("PreWorldSelectDetail")),
		FString(TEXT("We'll show this character here once you've played them on this PC.")));
	TestEqual(TEXT("in the row too"), TextOf(*Screen, TEXT("PreWorldRosterRow0Status")), FString(TEXT("Not played on this PC yet")));
	TestEqual(TEXT("a deleted one's row"), TextOf(*Screen, TEXT("PreWorldRosterRow1Status")), FString(TEXT("Deleted")));
	TestFalse(TEXT("one to choose from: no arrows"), IsShown(*Screen, TEXT("PreWorldNext")));
	const UAcUiButton* Enter = Find<UAcUiButton>(*Screen, TEXT("PreWorldEnter"));
	TestTrue(TEXT("Enter World is the one that is lit"), Enter && Enter->IsLuminous());
	{
		const FColor Ground = AcUiSoftLight::PlateInk().ToFColor(true);
		FAcConsoleVariableOverride Style;
		Style.Apply(TEXT("ac.Ui.Style"), TEXT("0"));
		const auto InkNow = [Enter]() { return Enter->GetStyle().NormalForeground.GetSpecifiedColor().ToFColor(true); };
		TestEqual(TEXT("dark words on its gold"), InkNow(), Ground);
		const TOptional<bool> Prior = AcUiPresentation::GetHighContrastOverride();
		AcUiPresentation::SetHighContrastOverride(true);
		TestNotEqual(TEXT("High Contrast keeps the kit's plate and label"), InkNow(), Ground);
		AcUiPresentation::SetHighContrastOverride(Prior);
		Style.Restore();
	}
	TestFalse(TEXT("nothing to report"), IsShown(*Screen, TEXT("PreWorldSelectStatus")));

	Click(*Screen, TEXT("PreWorldDelete"));
	TestTrue(TEXT("Delete asks"), IsShown(*Screen, TEXT("PreWorldDeleteName")));
	TestFalse(TEXT("and wants the name first"), IsEnabled(*Screen, TEXT("PreWorldConfirmDelete")));
	TestTrue(TEXT("in place of the name and Enter World"), IsShown(*Screen, TEXT("PreWorldSelectQuestion")) &&
		!IsShown(*Screen, TEXT("PreWorldSelectNameRow")) && !IsShown(*Screen, TEXT("PreWorldSelectEnterSlot")));
	const auto ListTakesClicks = [Screen]()
	{
		return Find<UWidget>(*Screen, TEXT("PreWorldSelectList"))->GetVisibility() == ESlateVisibility::SelfHitTestInvisible;
	};
	TestFalse(TEXT("the list beside it cannot choose another meanwhile"), ListTakesClicks());
	Click(*Screen, TEXT("PreWorldCancelDelete"));
	TestTrue(TEXT("Cancel brings them back"), !IsShown(*Screen, TEXT("PreWorldSelectQuestion")) &&
		IsShown(*Screen, TEXT("PreWorldSelectNameRow")) && IsShown(*Screen, TEXT("PreWorldSelectEnterSlot")) &&
		ListTakesClicks());

	FAcUiModelTestAccess::SetPreWorldOperation(Model, EAcPreWorldOperationStatus::Rejected, TEXT("That name is taken."));
	PublishRoster(Model);
	TestEqual(TEXT("a refusal shows over Enter World"), TextOf(*Screen, TEXT("PreWorldSelectStatus")),
		FString(TEXT("That name is taken.")));
	TestTrue(TEXT("in sight"), IsShown(*Screen, TEXT("PreWorldSelectStatus")));
	FAcUiModelTestAccess::SetPreWorldOperation(Model, EAcPreWorldOperationStatus::Idle, FString());

	PublishMany(Model, 0);
	TestFalse(TEXT("an empty account: nobody to enter"), IsShown(*Screen, TEXT("PreWorldSelectEnterSlot")));
	const UAcUiButton* Create = Find<UAcUiButton>(*Screen, TEXT("PreWorldCreate"));
	TestTrue(TEXT("Create is offered, lit as Enter World is"), IsShown(*Screen, TEXT("PreWorldCreate")) && Create->IsLuminous());
	TestFalse(TEXT("with no list beside it"), IsShown(*Screen, TEXT("PreWorldSelectList")));
	FAcPreWorldScreenTestAccess::Tick(*Screen);
	TestEqual(TEXT("and the first steps for a tip"), TextOf(*Screen, TEXT("PreWorldTipLabel")), FString(TEXT("First Steps")));
	TestTrue(TEXT("each a line of its own"), !TextOf(*Screen, TEXT("PreWorldTipText")).Contains(TEXT("\n")) &&
		IsShown(*Screen, TEXT("PreWorldTipStep0")) && !TextOf(*Screen, TEXT("PreWorldTipStep0")).IsEmpty());
	OpenCreation(Model);
	TestFalse(TEXT("the creator covers the stage"), IsShown(*Screen, TEXT("PreWorldSelectStage")));
	PublishRoster(Model);
	TestTrue(TEXT("which comes back"), IsShown(*Screen, TEXT("PreWorldSelectStage")));
	TestTrue(TEXT("with somebody to list: the list, and Create quiet under it"),
		IsShown(*Screen, TEXT("PreWorldSelectList")) && !Create->IsLuminous());
	FAcUiModelTestAccess::SetPreWorldOperation(Model, EAcPreWorldOperationStatus::Pending, TEXT("Entering the world..."));
	PublishRoster(Model, AC_PREWORLD_MODE_ENTERING);
	TestTrue(TEXT("entering with no scene to look at: the wait"), !IsShown(*Screen, TEXT("PreWorldSelectStage")) &&
		IsShown(*Screen, TEXT("PreWorldBrandStatus")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldSceneLayoutKeyboardTest,
	"Mattekar.UI.PreWorld.SceneLayout.Keyboard",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldSceneLayoutKeyboardTest::RunTest(const FString&)
{
	using namespace AcPreWorldSceneLayoutTests;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the key checks are skipped"));
		return true;
	}
	ExpectNoPlayerFocus(*this);
	const FScreensOn On;
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = CreateWidget<UAcPreWorldScreen>(Viewport.World, UAcPreWorldScreen::StaticClass());
	if (!TestNotNull(TEXT("the pre-world screen is created"), Screen))
	{
		return false;
	}
	FAcPreWorldScreenTestAccess::Initialize(*Screen);
	FAcUiSlateTestHost Host(Screen->TakeWidget(), FVector2D(1920.0, 1080.0));
	ON_SCOPE_EXIT { static_cast<UWidget*>(Screen)->ReleaseSlateResources(true); };
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	UAcPreWorldModel& Model = *Domain->GetModel();
	PublishRoster(Model);
	Screen->SetPreWorldDomain(Domain);
	if (UWidget* Row = Find<UWidget>(*Screen, TEXT("PreWorldRosterRow0")))
	{
		Row->SetKeyboardFocus();
	}
	const auto Expect = [this, Screen](const TCHAR* What, const FKey& Key, const TCHAR* Focused)
	{
		FAcUiSlateTestHost::PressKey(Key, FModifierKeysState());
		TestEqual(What, Screen->GetFocusedControlName(), FString(Focused));
	};
	Expect(TEXT("Down past the usable rows: Create"), EKeys::Down, TEXT("PreWorldCreate"));
	Expect(TEXT("Down: Delete"), EKeys::Down, TEXT("PreWorldDelete"));
	Expect(TEXT("Down: Mattekar's website"), EKeys::Down, TEXT("PreWorldProjectWebsite"));
	Expect(TEXT("Right: its Discord"), EKeys::Right, TEXT("PreWorldProjectDiscord"));
	Expect(TEXT("the last of them"), EKeys::Down, TEXT("PreWorldProjectDiscord"));
	Expect(TEXT("Left"), EKeys::Left, TEXT("PreWorldProjectWebsite"));
	Expect(TEXT("Left: Enter World"), EKeys::Left, TEXT("PreWorldEnter"));
	Expect(TEXT("Right: the selected character"), EKeys::Right, TEXT("PreWorldRosterRow0"));
	Expect(TEXT("Down to the buttons again"), EKeys::Down, TEXT("PreWorldCreate"));
	Expect(TEXT("Down"), EKeys::Down, TEXT("PreWorldDelete"));
	Expect(TEXT("Up"), EKeys::Up, TEXT("PreWorldCreate"));
	Expect(TEXT("Up: the selected character"), EKeys::Up, TEXT("PreWorldRosterRow0"));
	Expect(TEXT("Left: Enter World"), EKeys::Left, TEXT("PreWorldEnter"));
	Expect(TEXT("Left: the nearest quiet action"), EKeys::Left, TEXT("PreWorldQuit"));
	Expect(TEXT("Right: back to Enter World"), EKeys::Right, TEXT("PreWorldEnter"));
	Expect(TEXT("a pad goes the same way"), EKeys::Gamepad_DPad_Right, TEXT("PreWorldRosterRow0"));
	Expect(TEXT("the keyboard's list ends at the first character"), EKeys::Up, TEXT("PreWorldRosterRow0"));

	// The focus edge follows the keyboard, not a click: also when a refresh gives a row its focus back.
	const UAcPreWorldRosterButton* Row = Find<UAcPreWorldRosterButton>(*Screen, TEXT("PreWorldRosterRow0"));
	const auto Refocus = [&]()
	{
		FSlateApplication::Get().ClearKeyboardFocus();
		FAcPreWorldScreenTestAccess::Refresh(*Screen);
	};
	Refocus();
	TestTrue(TEXT("after a key the row's focus shows"), Row && Row->HasKeyboardFocus() && Row->IsShowingFocusEdge());
	FAcPreWorldScreenTestAccess::PressScene(*Screen);
	Refocus();
	TestTrue(TEXT("after a click it does not"), Row && Row->HasKeyboardFocus() && !Row->IsShowingFocusEdge());
	// And on the row that already has the focus, which gets no focus event for either.
	FAcUiSlateTestHost::PressKey(EKeys::LeftShift);
	TestTrue(TEXT("a key on the focused row shows it"), Row && Row->HasKeyboardFocus() && Row->IsShowingFocusEdge());
	FAcPreWorldScreenTestAccess::PressScene(*Screen);
	TestTrue(TEXT("a click on it takes it away"), Row && Row->HasKeyboardFocus() && !Row->IsShowingFocusEdge());

	// With a pad the column goes round, on a new press only.
	const AcShellGamepadTests::FScopedPad Pad(true);
	PublishMany(Model, 3);
	const auto Hold = [this, Screen](const TCHAR* What, const FKey& Key, const TCHAR* Focused)
	{
		FSlateApplication& Slate = FSlateApplication::Get();
		Slate.ProcessKeyDownEvent(FKeyEvent(Key, FModifierKeysState(), Slate.GetUserIndexForKeyboard(), true, 0, 0));
		TestEqual(What, Screen->GetFocusedControlName(), FString(Focused));
	};
	Hold(TEXT("a held Up stops at the first character"), EKeys::Gamepad_DPad_Up, TEXT("PreWorldRosterRow0"));
	Expect(TEXT("a new press goes round to the foot of the column"), EKeys::Gamepad_DPad_Up, TEXT("PreWorldProjectWebsite"));
	Hold(TEXT("a held Down stops there"), EKeys::Gamepad_DPad_Down, TEXT("PreWorldProjectWebsite"));
	Expect(TEXT("Up from it: the buttons under the list"), EKeys::Gamepad_DPad_Up, TEXT("PreWorldDelete"));
	Expect(TEXT("and down again"), EKeys::Gamepad_DPad_Down, TEXT("PreWorldProjectWebsite"));
	Expect(TEXT("Right: Discord"), EKeys::Gamepad_DPad_Right, TEXT("PreWorldProjectDiscord"));
	Expect(TEXT("a new press goes round to the first character"), EKeys::Gamepad_DPad_Down, TEXT("PreWorldRosterRow0"));
	return true;
}

// #10350: a click on a character, then the pad: the same row, with the kit's edge and never Slate's box.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldPadAfterClickTest,
	"Mattekar.UI.PreWorld.SceneLayout.GamepadAfterClick",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldPadAfterClickTest::RunTest(const FString&)
{
	using namespace AcPreWorldSceneLayoutTests;
	using namespace AcShellGamepadTests;
	ExpectNoPlayerFocus(*this);
	const FScopedPad Pad(true);
	FAcConsoleVariableOverride Switch;
	const TOptional<EAcUiStyle> PriorStyle = AcUiPresentation::GetUiStyleOverride();
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetUiStyleOverride(PriorStyle);
		Switch.Restore();
	};
	FSlateApplication& Slate = FSlateApplication::Get();
	for (const TCHAR* Screens : {TEXT("1"), TEXT("0")})
	{
		Switch.Apply(TEXT("ac.CharacterScreens"), Screens);
		for (const EAcUiStyle Style : {EAcUiStyle::Mattekar, EAcUiStyle::Classic, EAcUiStyle::Acui})
		{
			AcUiPresentation::SetUiStyleOverride(Style);
			FHudLayoutTestViewport Viewport;
			UAcPreWorldScreen* Screen = MakeScreen(*this, Viewport);
			if (!Screen)
			{
				return false;
			}
			ON_SCOPE_EXIT { Screen->RemoveFromParent(); };
			UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
			PublishMany(*Domain->GetModel(), 3);
			Screen->SetPreWorldDomain(Domain);
			FAcUiSlateTestHost Host(Screen->TakeWidget(), FVector2D(1920.0, 1080.0));
			FTestLayer Layer;
			for (const TCHAR* Control : {TEXT("PreWorldRosterRow0"), TEXT("PreWorldRosterRow1"), TEXT("PreWorldCreate"), TEXT("PreWorldEnter")})
			{
				UWidget* const Widget = Find<UWidget>(*Screen, Control);
				const FString Name = FString::Printf(TEXT("ac.CharacterScreens %s, style %d, %s: "), Screens, static_cast<int32>(Style), Control);
				if (!TestNotNull(Name + TEXT("is there"), Widget))
				{
					continue;
				}
				const TSharedRef<SWidget> Shown = Widget->TakeWidget();
				Slate.ClearKeyboardFocus(EFocusCause::SetDirectly);
				FAcPreWorldScreenTestAccess::PressScene(*Screen);
				Slate.SetKeyboardFocus(Shown, EFocusCause::Mouse);
				Layer.NoteClick();
				TestFalse(Name + TEXT("Slate's box after the click"), FFocusMark::Has(*Shown));
				Layer.Press(EKeys::Gamepad_DPad_Down);
				Layer.NoteFocusChanging(EFocusCause::Navigation);
				Layer.Device = EAcInputDevice::Gamepad;
				Layer.Frame();
				TestTrue(Name + TEXT("the first press stays on it"), Widget->HasKeyboardFocus());
				TestFalse(Name + TEXT("Slate's box after the press"), FFocusMark::Has(*Shown));
				TestTrue(Name + TEXT("the kit's edge"), FFocusMark::DrawsEdge(*Shown, Host.Window));
			}
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldSceneLayoutFitTest,
	"Mattekar.UI.PreWorld.SceneLayout.Fit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldSceneLayoutFitTest::RunTest(const FString&)
{
	using namespace AcPreWorldSceneLayoutTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted checks are skipped"));
		return true;
	}
	ExpectNoPlayerFocus(*this);
	const FScreensOn On;
	const TOptional<float> PriorTextScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorTextScale); };
	struct FCase
	{
		const TCHAR* Name;
		FIntPoint Pixels;
		float Scale;
		float TextScale;
	};
	const FCase Cases[] = {
		{TEXT("1920x1080"), FIntPoint(1920, 1080), 1.0f, 1.0f},
		{TEXT("3440x1440"), FIntPoint(3440, 1440), 1.333f, 1.0f},
		{TEXT("1080p at UI Scale 1.5"), FIntPoint(1920, 1080), 1.5f, 1.0f},
		{TEXT("1280x720, UI Scale 1.25, Text Scale 1.5"), FIntPoint(1280, 720), 1.25f, 1.5f},
	};
	for (const FCase& Case : Cases)
	{
		AcUiPresentation::SetTextScaleOverride(Case.TextScale);
		FHudLayoutTestViewport Viewport;
		UAcPreWorldScreen* Screen = MakeScreen(*this, Viewport);
		if (!Screen)
		{
			return false;
		}
		ON_SCOPE_EXIT { Screen->RemoveFromParent(); };
		UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
		UAcPreWorldModel& Model = *Domain->GetModel();
		PublishMany(Model, 2);
		Screen->SetPreWorldDomain(Domain);
		FFramePainter Painter(Case.Pixels);
		Painter.Scale = Case.Scale;
		TArray<FColor> Pixels;
		const auto Paint = [&]()
		{
			Pixels.Reset();
			Painter.Paint(Viewport, Pixels);
		};
		const FString Prefix = FString(Case.Name) + TEXT(": ");
		// Centre: what stands under the figure, Enter World or the question in its place.
		const auto CheckPlaces = [&](const TCHAR* When, const TCHAR* Centre = TEXT("PreWorldEnter"))
		{
			const FSlateRect List = RectOf(*Screen, TEXT("PreWorldSelectList"));
			const FSlateRect Create = RectOf(*Screen, TEXT("PreWorldCreate"));
			const FSlateRect Under = RectOf(*Screen, Centre);
			const FSlateRect Quiet = RectOf(*Screen, TEXT("PreWorldSelectQuietActions"));
			const FSlateRect Links = RectOf(*Screen, TEXT("PreWorldProjectLinks"));
			const FSlateRect View(0.0f, 0.0f, Case.Pixels.X + 0.5f, Case.Pixels.Y + 0.5f);
			for (const TPair<const TCHAR*, FSlateRect>& Part : {TPair<const TCHAR*, FSlateRect>(TEXT("the list"), List),
				TPair<const TCHAR*, FSlateRect>(TEXT("Create"), Create), TPair<const TCHAR*, FSlateRect>(Centre, Under),
				TPair<const TCHAR*, FSlateRect>(TEXT("the quiet actions"), Quiet),
				TPair<const TCHAR*, FSlateRect>(TEXT("Mattekar's links"), Links)})
			{
				TestTrue(FString::Printf(TEXT("%s%s: %s is laid out within the view (%s)"), *Prefix, When, Part.Key,
					*Part.Value.ToString()), Part.Value.GetSize().X > 1.0f && FSlateRect::IsRectangleContained(View, Part.Value));
			}
			TestTrue(FString::Printf(TEXT("%s%s: %s is clear of the quiet actions"), *Prefix, When, Centre),
				!FSlateRect::DoRectanglesIntersect(Under, Quiet));
			TestTrue(FString::Printf(TEXT("%s%s: and of the list"), *Prefix, When),
				!FSlateRect::DoRectanglesIntersect(Under, List));
			for (const FSlateRect& Part : {List, Under, RectOf(*Screen, TEXT("PreWorldSelectUtilities"))})
			{
				TestFalse(FString::Printf(TEXT("%s%s: Mattekar's links (%s) are clear of the rest (%s)"), *Prefix, When,
					*Links.ToString(), *Part.ToString()), FSlateRect::DoRectanglesIntersect(Links, Part));
			}
			TestTrue(FString::Printf(TEXT("%s%s: Create is in the list's panel"), *Prefix, When),
				FSlateRect::IsRectangleContained(List, Create));
		};
		TArray<AcUiSettleTests::FStep> Steps;
		Steps.Add({Prefix + TEXT("two characters"), []() {}});
		Steps.Add({Prefix + TEXT("twenty, the last deleted"), [&]()
		{
			CheckPlaces(TEXT("two"));
			PublishMany(Model, 20, true);
		}});
		Steps.Add({Prefix + TEXT("the delete prompt"), [&]()
		{
			CheckPlaces(TEXT("twenty"));
			Click(*Screen, TEXT("PreWorldDelete"));
		}});
		Steps.Add({Prefix + TEXT("the prompt cancelled"), [&]()
		{
			CheckPlaces(TEXT("the delete prompt"), TEXT("PreWorldDeleteConfirmation"));
			const FSlateRect Name = RectOf(*Screen, TEXT("PreWorldDeleteName"));
			TestEqual(Prefix + TEXT("Delete starts where the name field does"),
				RectOf(*Screen, TEXT("PreWorldConfirmDelete")).Left, Name.Left, 1.0f);
			TestEqual(Prefix + TEXT("and Cancel ends where it does"),
				RectOf(*Screen, TEXT("PreWorldCancelDelete")).Right, Name.Right, 1.0f);
			Click(*Screen, TEXT("PreWorldCancelDelete"));
		}});
		Steps.Add({Prefix + TEXT("the creator"), [&]() { OpenCreation(Model); }});
		Steps.Add({Prefix + TEXT("back"), [&]()
		{
			TestEqual(Prefix + TEXT("Next is as tall as Cancel"), RectOf(*Screen, TEXT("CreationNext")).GetSize().Y,
				RectOf(*Screen, TEXT("CreationCancel")).GetSize().Y, 1.0f);
			PublishMany(Model, 2);
		}});
		Steps.Add({Prefix + TEXT("nobody yet"), [&]()
		{
			PublishMany(Model, 0);
			FAcPreWorldScreenTestAccess::Tick(*Screen);
		}});
		Steps.Add({Prefix + TEXT("the first one"), [&]()
		{
			const FSlateRect Create = RectOf(*Screen, TEXT("PreWorldCreate"));
			const FSlateRect Tip = RectOf(*Screen, TEXT("PreWorldTipCard"));
			const FSlateRect View(0.0f, 0.0f, Case.Pixels.X + 0.5f, Case.Pixels.Y + 0.5f);
			TestEqual(Prefix + TEXT("Create is in the middle"), (Create.Left + Create.Right) * 0.5f, Case.Pixels.X * 0.5f, 2.0f);
			TestTrue(Prefix + TEXT("within the view"), FSlateRect::IsRectangleContained(View, Create));
			TestFalse(Prefix + TEXT("clear of Mattekar's links"),
				FSlateRect::DoRectanglesIntersect(Create, RectOf(*Screen, TEXT("PreWorldProjectLinks"))));
			TestTrue(Prefix + TEXT("clear of the first steps, which are too"), !FSlateRect::DoRectanglesIntersect(Create, Tip) &&
				(Tip.GetSize().X <= 1.0f || FSlateRect::IsRectangleContained(View, Tip)));
			PublishMany(Model, 1);
		}});
		AcUiSettleTests::CheckSteps(*this, *Screen, Paint, Steps);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldSceneLayoutLoadingTest,
	"Mattekar.UI.PreWorld.SceneLayout.LoadingLine",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldSceneLayoutLoadingTest::RunTest(const FString&)
{
	using namespace AcPreWorldSceneLayoutTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted layout is not checked"));
		return true;
	}
	ExpectNoPlayerFocus(*this);
	const FScreensOn On;
	const TOptional<float> PriorTextScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorTextScale); };
	for (const float TextScale : {1.0f, 1.5f})
	{
		AcUiPresentation::SetTextScaleOverride(TextScale);
		FHudLayoutTestViewport Viewport;
		UAcPreWorldScreen* Screen = MakeScreen(*this, Viewport);
		if (!Screen)
		{
			return false;
		}
		ON_SCOPE_EXIT { Screen->RemoveFromParent(); };
		UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
		PublishMany(*Domain->GetModel(), 2);
		Screen->SetPreWorldDomain(Domain);
		const FIntPoint Pixels(1920, 1080);
		FFramePainter Painter(Pixels);
		TArray<FColor> Frame;
		const auto Run = [&](int32 Frames)
		{
			for (int32 Index = 0; Index < Frames; ++Index)
			{
				FAcPreWorldScreenTestAccess::Tick(*Screen);
			}
			for (int32 Paint = 0; Paint < 2; ++Paint)
			{
				Painter.Paint(Viewport, Frame);
				FAcPreWorldScreenTestAccess::Tick(*Screen);
			}
			Painter.Paint(Viewport, Frame);
		};
		// Under: the parts below the figure it must stand clear of.
		const auto Check = [&](const TCHAR* When, const TCHAR* Line, const TCHAR* Box, TConstArrayView<const TCHAR*> Under)
		{
			const FString Prefix = FString::Printf(TEXT("%s, Text Scale %.1f: "), When, TextScale);
			Run(60);
			const FSlateRect Before = RectOf(*Screen, Under[0]);
			FAcPreWorldScreenTestAccess::SayOnTheWay(*Screen, INVTEXT("Loading Somewhere Far"));
			Run(20);
			TestFalse(Prefix + TEXT("a place that takes a few tenths of a second says nothing"), IsShown(*Screen, Box));
			Run(60);
			TestTrue(Prefix + TEXT("a longer one does"), IsShown(*Screen, Box));
			const FSlateRect Words = RectOf(*Screen, Line);
			const FSlateRect View(0.0f, 0.0f, Pixels.X + 0.5f, Pixels.Y + 0.5f);
			TestTrue(FString::Printf(TEXT("%sin the view's lower part (%s)"), *Prefix, *Words.ToString()),
				Words.GetSize().X > 1.0f && FSlateRect::IsRectangleContained(View, Words) && Words.Top > Pixels.Y * 0.5f);
			for (const TCHAR* Name : Under)
			{
				const FSlateRect Part = RectOf(*Screen, Name);
				TestTrue(FString::Printf(TEXT("%sover %s (%s)"), *Prefix, Name, *Part.ToString()),
					Part.GetSize().X > 1.0f && Words.Bottom <= Part.Top);
			}
			const FSlateRect After = RectOf(*Screen, Under[0]);
			TestEqual(Prefix + TEXT("centred on them"), (Words.Left + Words.Right) * 0.5f, (After.Left + After.Right) * 0.5f, 2.0f);
			TestEqual(Prefix + TEXT("and it moves nothing"), After.Top, Before.Top, 0.5f);
			FAcPreWorldScreenTestAccess::SayOnTheWay(*Screen, FText::GetEmpty());
			Run(30);
			TestFalse(Prefix + TEXT("it leaves once the place stands"), IsShown(*Screen, Box));
		};
		Check(TEXT("select"), TEXT("PreWorldSelectLoading"), TEXT("PreWorldSelectLoadingBox"),
			{TEXT("PreWorldSelectNameRow"), TEXT("PreWorldEnter")});
		OpenCreation(*Domain->GetModel());
		Check(TEXT("the creator"), TEXT("PreWorldCreateLoading"), TEXT("PreWorldCreateLoadingBox"),
			{TEXT("PreWorldCreateViewBar"), TEXT("CreationName")});
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldSceneLayoutSelectedRowTest,
	"Mattekar.UI.PreWorld.SceneLayout.SelectedRowInView",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldSceneLayoutSelectedRowTest::RunTest(const FString&)
{
	using namespace AcPreWorldSceneLayoutTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted layout is not checked"));
		return true;
	}
	ExpectNoPlayerFocus(*this);
	const FScreensOn On;
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = MakeScreen(*this, Viewport);
	if (!Screen)
	{
		return false;
	}
	ON_SCOPE_EXIT { Screen->RemoveFromParent(); };
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	PublishMany(*Domain->GetModel(), 20, false, 11);
	Screen->SetPreWorldDomain(Domain);
	UScrollBox* List = Cast<UScrollBox>(Find<UWidget>(*Screen, TEXT("PreWorldRoster"))->GetParent());
	if (!TestNotNull(TEXT("the list scrolls"), List))
	{
		return false;
	}
	const auto Settle = [&](FIntPoint Pixels)
	{
		FFramePainter Painter(Pixels);
		TArray<FColor> Frame;
		for (int32 Paint = 0; Paint < 3; ++Paint)
		{
			Painter.Paint(Viewport, Frame);
			FAcPreWorldScreenTestAccess::Tick(*Screen);
		}
		Painter.Paint(Viewport, Frame);
	};
	const auto IsInView = [&]()
	{
		const FSlateRect Row = RectOf(*Screen, TEXT("PreWorldRosterRow11"));
		const FSlateRect View = List->GetCachedWidget()->GetPaintSpaceGeometry().GetLayoutBoundingRect();
		return Row.GetSize().Y > 1.0f && Row.Top >= View.Top - 0.5f && Row.Bottom <= View.Bottom + 0.5f;
	};
	Settle(FIntPoint(1920, 1080));
	TestTrue(TEXT("one selected far down the list is in view"), IsInView());
	Settle(FIntPoint(1280, 720));
	TestTrue(TEXT("and stays so in a shorter list"), IsInView());
	TestTrue(TEXT("scrolled to it"), List->GetScrollOffset() > 1.0f);
	List->SetScrollOffset(0.0f);
	Settle(FIntPoint(1280, 720));
	TestEqual(TEXT("but the player may scroll away from it"), List->GetScrollOffset(), 0.0f, 0.5f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldSceneLayoutCheckTest,
	"Mattekar.UI.PreWorld.SceneLayout.KitAndText",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldSceneLayoutCheckTest::RunTest(const FString&)
{
	using namespace AcPreWorldSceneLayoutTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the rendered text checks are skipped"));
		return true;
	}
	ExpectNoPlayerFocus(*this);
	const FScreensOn On;
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = MakeScreen(*this, Viewport);
	if (!Screen)
	{
		return false;
	}
	ON_SCOPE_EXIT { Screen->RemoveFromParent(); };
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	PublishMany(*Domain->GetModel(), 3, true);
	Screen->SetPreWorldDomain(Domain);
	FFramePainter Painter(FIntPoint(1920, 1080));
	const auto Check = [&](const TCHAR* When)
	{
		TArray<FColor> Pixels;
		for (int32 Paint = 0; Paint < 3; ++Paint)
		{
			Painter.Paint(Viewport, Pixels);
		}
		TArray<AcUiKitConformance::FFinding> Findings;
		AcUiKitConformance::Check(*Screen, Findings);
		for (const AcUiKitConformance::FFinding& Finding : Findings)
		{
			if (Finding.Rule != FName(TEXT("engine_class")))
			{
				AddError(FString::Printf(TEXT("%s: %s: %s"), When, *Finding.Widget, *Finding.Rule.ToString()));
			}
		}
		TArray<FAcUiTextRun> Runs;
		bool bTruncated = false;
		if (const TSharedPtr<SWidget> Slate = Screen->GetCachedWidget())
		{
			AcUiTextCheck::CollectSlateRuns(*Slate, FVector2D::ZeroVector, Runs, bTruncated);
		}
		bool bSawName = false;
		for (const FAcUiTextRun& Run : Runs)
		{
			bSawName |= Run.Text == TEXT("Aldric A");
			for (const FAcUiTextFinding& Finding : Run.Findings)
			{
				AddError(FString::Printf(TEXT("%s: '%s' is flagged %s ('%s')"), When, *Run.Text, *Finding.Rule.ToString(),
					*Finding.Match));
			}
			// A long name ends in an ellipsis in the list; the selected one is whole under the figure.
			if (!Run.Text.StartsWith(TEXT("Bartholomew")))
			{
				TestEqual(FString::Printf(TEXT("%s: '%s' is not cut off"), When, *Run.Text), Run.OverflowPx, 0);
			}
		}
		TestTrue(FString::Printf(TEXT("%s: the check read the roster (%d runs)"), When, Runs.Num()), bSawName);
	};
	Check(TEXT("select"));
	Click(*Screen, TEXT("PreWorldDelete"));
	Check(TEXT("the delete prompt"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldSceneLayoutSeasonsNoticeTest,
	"Mattekar.UI.PreWorld.SceneLayout.SeasonsNoticeStability",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldSceneLayoutSeasonsNoticeTest::RunTest(const FString&)
{
	using namespace AcPreWorldSceneLayoutTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted checks are skipped"));
		return true;
	}
	ExpectNoPlayerFocus(*this);
	const FScreensOn On;
	FAcConsoleVariableOverride SeasonsAvailable;
	FAcConsoleVariableOverride SeasonsNotice;
	SeasonsAvailable.Apply(TEXT("ac.Seasons.Available"), TEXT("1"));
	SeasonsNotice.Apply(TEXT("ac.Seasons.Notice"), TEXT("1"));
	const TOptional<float> PriorTextScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetTextScaleOverride(PriorTextScale);
		SeasonsNotice.Restore();
		SeasonsAvailable.Restore();
	};
	struct FCase
	{
		const TCHAR* Name;
		FIntPoint Pixels;
		float Scale;
		float TextScale;
	};
	const FCase Cases[] = {
		{TEXT("3840x2160 scale 2"), FIntPoint(3840, 2160), 2.0f, 1.0f},
		{TEXT("3840x2160 scale 1"), FIntPoint(3840, 2160), 1.0f, 1.0f},
		{TEXT("1920x1080"), FIntPoint(1920, 1080), 1.0f, 1.0f},
		{TEXT("1920x1080 largest text"), FIntPoint(1920, 1080), 1.0f, 1.5f},
		{TEXT("1280x720"), FIntPoint(1280, 720), 1.0f, 1.0f},
	};
	for (const FCase& Case : Cases)
	{
		AcUiPresentation::SetTextScaleOverride(Case.TextScale);
		FHudLayoutTestViewport Viewport;
		UAcPreWorldScreen* Screen = MakeScreen(*this, Viewport);
		if (!Screen)
		{
			return false;
		}
		ON_SCOPE_EXIT { Screen->RemoveFromParent(); };
		UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
		PublishMany(*Domain->GetModel(), 3);
		Screen->SetPreWorldDomain(Domain);
		FFramePainter Painter(Case.Pixels);
		Painter.Scale = Case.Scale;
		TArray<FColor> Frame;
		const auto Settle = [&]()
		{
			for (int32 Pass = 0; Pass < 4; ++Pass)
			{
				Painter.Paint(Viewport, Frame);
				FAcPreWorldScreenTestAccess::Tick(*Screen);
			}
			Painter.Paint(Viewport, Frame);
		};
		Settle();
		const FString Prefix = FString(Case.Name) + TEXT(": ");
		const FSlateRect Notice = RectOf(*Screen, TEXT("PreWorldSeasonsNotice"));
		const FSlateRect NameUp = RectOf(*Screen, TEXT("PreWorldSelectName"));
		const FSlateRect EnterUp = RectOf(*Screen, TEXT("PreWorldEnter"));
		const FSlateRect View(0.0f, 0.0f, Case.Pixels.X + 0.5f, Case.Pixels.Y + 0.5f);
		TestTrue(Prefix + TEXT("seasons notice is shown"), IsShown(*Screen, TEXT("PreWorldSeasonsNotice")));
		TestTrue(Prefix + TEXT("seasons notice fits within view"),
			Notice.GetSize().X > 1.0f && FSlateRect::IsRectangleContained(View, Notice));
		TestTrue(Prefix + TEXT("seasons notice stays within tip width"),
			Notice.GetSize().X <= (AcCharacterScreenStyle::TipWidth + 2.0f) * Case.Scale);
		TestFalse(Prefix + TEXT("seasons notice is clear of Enter World"),
			FSlateRect::DoRectanglesIntersect(Notice, EnterUp));

		Click(*Screen, TEXT("PreWorldSeasonsNoticeDismiss"));
		Settle();
		TestFalse(Prefix + TEXT("Got It dismisses seasons notice"), IsShown(*Screen, TEXT("PreWorldSeasonsNotice")));
		const FSlateRect NameDown = RectOf(*Screen, TEXT("PreWorldSelectName"));
		const FSlateRect EnterDown = RectOf(*Screen, TEXT("PreWorldEnter"));
		TestEqual(Prefix + TEXT("character name X stays put when notice is dismissed"),
			NameUp.GetCenter().X, NameDown.GetCenter().X, 1.0f);
		TestEqual(Prefix + TEXT("character name Y stays put when notice is dismissed"),
			NameUp.GetCenter().Y, NameDown.GetCenter().Y, 1.0f);
		TestEqual(Prefix + TEXT("Enter World X stays put when notice is dismissed"),
			EnterUp.GetCenter().X, EnterDown.GetCenter().X, 1.0f);
		TestEqual(Prefix + TEXT("Enter World Y stays put when notice is dismissed"),
			EnterUp.GetCenter().Y, EnterDown.GetCenter().Y, 1.0f);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
