#include "AcUiCommandPointer.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "AcPreWorldScreenTestFixture.h"
#include "AcUiPointerTestWindow.h"
#include "Kit/AcUiStepper.h"

#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"

// #2295: ac_ui presses the pre-world screen's controls (a shell, addressed as PreWorld) through the same
// planning, hit test and pointer events as a panel's: a creator stepper arrow, a page tab and a Skills row
// button each land and act. A control that deletes or creates a character or quits is refused unless the
// request allows it, and a tooltip on the shell renders.

namespace AcUiPointerPreWorldTests
{
	using AcUiPointerTests::FUiPointerTestWindow;

	/** Plan a left click on the screen, check the press lands on the target, and send it along Window. */
	bool PressPreWorld(FAutomationTestBase& Test, UAcPreWorldScreen& Screen, const FUiPointerTestWindow& Window,
		const TCHAR* WidgetName)
	{
		for (int32 Frame = 0; Frame < 3; ++Frame)
		{
			Window.Paint();
		}
		AcUiPointer::FRequest Request;
		Request.WidgetName = WidgetName;
		AcUiPointer::FPlan Plan;
		const TCHAR* Refusal = AcUiPointer::PlanPreWorldRequest(Screen, Request, Plan);
		if (!Test.TestNull(FString::Printf(TEXT("%s plans (%s)"), WidgetName, Refusal ? Refusal : TEXT("")), Refusal))
		{
			return false;
		}
		const FWidgetPath Path = Window.PathAt(Plan.Points[0]);
		AcUiPointer::FPreconditions Preconditions;
		AcUiPointer::ReadPressPreconditions(Plan, Path, &Window.Window.Get(), Preconditions);
		Test.TestFalse(FString::Printf(TEXT("%s: the hit test reaches it"), WidgetName), Preconditions.bPathMissesTarget);
		Test.TestFalse(FString::Printf(TEXT("%s: the screen counts as HUD there"), WidgetName), Preconditions.bNotOverHud);
		const AcUiPointer::FDelivery Delivery = AcUiPointer::Inject(Plan, Path, Window.Locate());
		// A rebuild a click asks for while Slate routes it waits for the next core tick (FAcUiDeferredRebuild).
		FTSTicker::GetCoreTicker().Tick(0.0f);
		return Test.TestTrue(FString::Printf(TEXT("%s took the press and let go on the release"), WidgetName),
			Delivery.bCapturedAfterPress && Delivery.bReleaseHandled && Delivery.bCaptorReleased &&
			Delivery.bHoveredAtRelease);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPointerPreWorldShellTest,
	"Mattekar.UI.Pointer.PreWorldShell",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPointerPreWorldShellTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldScreenTests;
	using AcUiPointerPreWorldTests::PressPreWorld;
	using AcUiPointerTests::ExecuteUiPointerTestLine;
	using AcUiPointerTests::FUiPointerTestWindow;
	using AcUiPointerTests::ReadUiPointerTestField;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted pointer checks are skipped"));
		return true;
	}
	const FOldScreens Old;
	ExpectNoPlayerFocus(*this);
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = MakeScreen(*this, Viewport);
	if (Screen == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Screen->RemoveFromParent(); };
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	PublishRoster(*Domain->GetModel());
	Screen->SetPreWorldDomain(Domain);
	PublishSkillDefinitions(*Domain);
	OpenCreation(*Domain->GetModel());
	const FUiPointerTestWindow Window(Viewport.Layer, FIntPoint(1920, 1080));
	UWorld& World = *Viewport.World;
	FString Error;

	// A page tab, then a Skills row's raise: Axe trains for 6 of the 12 credits left.
	if (!PressPreWorld(*this, *Screen, Window, PageButtons[2]))
	{
		return false;
	}
	TestEqual(TEXT("the tab showed the Skills page"), Screen->GetCreationPage(), 2);
	if (!PressPreWorld(*this, *Screen, Window, TEXT("CreationSkill0Raise")))
	{
		return false;
	}
	TestTrue(FString::Printf(TEXT("the raise spent Axe's credits (%s)"), *TextOf(*Screen, TEXT("PreWorldCapacity"))),
		TextOf(*Screen, TEXT("PreWorldCapacity")).Contains(TEXT("Skills: 6 remaining of 50")));

	// Back on the first page, a stepper arrow: the draft shows the next heritage at once.
	if (!PressPreWorld(*this, *Screen, Window, PageButtons[0]))
	{
		return false;
	}
	const UAcUiStepper* Heritage = Find<UAcUiStepper>(*Screen, TEXT("CreationHeritage"));
	if (!TestNotNull(TEXT("the heritage stepper"), Heritage) ||
		!PressPreWorld(*this, *Screen, Window, TEXT("CreationHeritage/Increase")))
	{
		return false;
	}
	TestEqual(TEXT("the arrow stepped the heritage"), Heritage->GetChoiceText().ToString(), FString(TEXT("Gharu'ndim")));

	// Through the dispatcher the shell is no longer unsupported_panel: the click plans, and only the missing
	// game viewport of this overlay refuses it, after planning.
	TestEqual(TEXT("a stepper click on PreWorld plans"), ReadUiPointerTestField(
		ExecuteUiPointerTestLine(World, TEXT("click PreWorld CreationGender/Increase"), Error), TEXT("reason")),
		FString(TEXT("no_game_viewport")));
	TestEqual(TEXT("a drag on the shell is still unsupported"), ReadUiPointerTestField(
		ExecuteUiPointerTestLine(World, TEXT("drag PreWorld title 10 0"), Error), TEXT("reason")),
		FString(TEXT("unsupported_panel")));

	// Create (and the confirmation that deletes) are refused without the flag, before anything else is read,
	// so a hidden or disabled one is refused the same way; with it, the click plans as any other.
	for (const TCHAR* Line : {TEXT("click PreWorld CreationSubmit"), TEXT("click PreWorld PreWorldConfirmDelete"),
		TEXT("click PreWorld CreationConfirmAttributes")})
	{
		const TSharedPtr<FJsonObject> Refused = ExecuteUiPointerTestLine(World, Line, Error);
		TestEqual(FString::Printf(TEXT("%s is refused"), Line), ReadUiPointerTestField(Refused, TEXT("reason")),
			FString(TEXT("destructive_control")));
		bool bAllowed = true;
		TestTrue(FString::Printf(TEXT("%s reports the choice"), Line), Refused.IsValid() &&
			Refused->TryGetBoolField(TEXT("allow_destructive"), bAllowed) && !bAllowed);
	}
	const FString Allowed = ReadUiPointerTestField(
		ExecuteUiPointerTestLine(World, TEXT("click PreWorld CreationSubmit allow_destructive=true"), Error),
		TEXT("reason"));
	TestTrue(FString::Printf(TEXT("allowed, Create is planned as any control (%s)"), *Allowed),
		Allowed != TEXT("destructive_control") && !Allowed.IsEmpty());
	const UWidget* Randomize = Find<UWidget>(*Screen, TEXT("CreationRandomize"));
	TestTrue(TEXT("Randomize is not destructive"), Randomize != nullptr && !Screen->IsDestructiveControl(*Randomize));

	// The disabled Create's tooltip renders on the shell (it presses nothing).
	const TSharedPtr<FJsonObject> Tooltip = ExecuteUiPointerTestLine(World, TEXT("tooltip PreWorld CreationSubmit"), Error);
	TestEqual(TEXT("Create's tooltip is rendered"), ReadUiPointerTestField(Tooltip, TEXT("result")), FString(TEXT("rendered")));
	TestFalse(TEXT("with its text"), ReadUiPointerTestField(Tooltip, TEXT("text")).IsEmpty());

	// A scroll on the shell finds its creator page's scroll box.
	TestEqual(TEXT("a scroll on the shell resolves its widget"), ReadUiPointerTestField(
		ExecuteUiPointerTestLine(World, TEXT("scroll PreWorld CreationHeritage"), Error), TEXT("result")),
		FString(TEXT("scrolled")));

	// focus id=PreWorld puts the keyboard where the screen would itself, or keeps a control that has it.
	if (FParse::Param(FCommandLine::Get(), TEXT("RenderOffScreen")))
	{
		AddWarning(TEXT("SKIPPED: offscreen run uses NullApplication; focus PreWorld needs real desktop pointer isolation"));
		return true;
	}
	const TSharedPtr<FJsonObject> Focus = ExecuteUiPointerTestLine(World, TEXT("focus PreWorld"), Error);
	TestEqual(TEXT("focus PreWorld focuses the screen"), ReadUiPointerTestField(Focus, TEXT("result")),
		FString(TEXT("focused")));
	TestEqual(TEXT("naming the control"), ReadUiPointerTestField(Focus, TEXT("control")), Screen->GetFocusedControlName());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
