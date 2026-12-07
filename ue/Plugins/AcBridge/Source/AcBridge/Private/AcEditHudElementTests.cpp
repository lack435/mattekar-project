#include "AcEditHudDomain.h"
#include "AcEditHudWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcHudPanel.h"
#include "AcJumpBar.h"
#include "AcLayoutProfileStore.h"
#include "AcLocalSettingsScope.h"
#include "AcPresentationFrame.h"
#include "AcRadar.h"
#include "AcTargetHud.h"
#include "AcUiLayoutCheck.h"
#include "AcUiPanelRegistry.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiStepper.h"

#include "HAL/FileManager.h"
#include "Blueprint/WidgetTree.h"
#include "Components/TextBlock.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#include <limits>

#include "AcHudLayoutTestViewport.h"
#include "AcUiPointerTestWindow.h"

// ADR 0046 P5-3 (#2304): a HUD element's look in Edit HUD -- shown or hidden, its scale and opacity -- and Reset
// element. The store's typed fields (round trip, copy-on-write, clamping, the reset's two defaults), and live
// panels: a hidden element blocks no pointer and is a faint placeholder in Edit HUD; a scaled one stays on screen
// and the layout check measures it scaled; Chat, the notifications and the world tooltip can't be hidden; and
// #2308: a fresh layout in Edit HUD has no overlap warning between the radar and the target frame. Profiles live
// under the automation transient folder.

namespace AcEditHudElementTests
{
	constexpr uint32 Gid = 0x50000021u;
	const TCHAR* const Token = TEXT("v1-00000000000000ef");

	FAcLocalAccountScope Writable()
	{
		FAcLocalAccountScope Scope;
		Scope.Token = Token;
		Scope.bWritable = true;
		return Scope;
	}

	struct FRoot
	{
		FString Path = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("EditHudElements"),
			FGuid::NewGuid().ToString(EGuidFormats::Digits));
		~FRoot() { IFileManager::Get().DeleteDirectory(*Path, false, true); }

		FString LayoutFile(const TCHAR* Name) const
		{
			return FPaths::Combine(Path, TEXT("Accounts"), Token, TEXT("Layout"), Name);
		}
		FString CharacterFile() const { return LayoutFile(*FString::Printf(TEXT("%08X.json"), Gid)); }
		FString DefaultFile() const { return LayoutFile(TEXT("default.json")); }
	};

	FString Doc(const FString& Panels, bool bInherits = true)
	{
		return FString::Printf(TEXT("{\"schema\":\"mattekar.ui.layout\",\"version\":1,\"inherits\":%s,\"panels\":{%s}}"),
			bInherits ? TEXT("true") : TEXT("false"), *Panels);
	}

	void WriteText(const FString& Path, const FString& Text)
	{
		FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}

	FString ReadText(const FString& Path)
	{
		FString Text;
		FFileHelper::LoadFileToString(Text, *Path);
		return Text;
	}

	bool ParseText(const FString& Text, FAcLayoutDocument& OutDocument, FString& OutError)
	{
		const FTCHARToUTF8 Utf8(*Text);
		return AcLayoutProfileFormat::Parse(TArrayView<const uint8>(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length()),
			OutDocument, OutError);
	}

	FString Describe(const FBox2D& Rect)
	{
		return FString::Printf(TEXT("(%.1f, %.1f)-(%.1f, %.1f)"), Rect.Min.X, Rect.Min.Y, Rect.Max.X, Rect.Max.Y);
	}

	FBox2D FrameOf(const UAcHudPanel& Panel)
	{
		FBox2D Rect(ForceInit);
		Panel.GetFrameCanvasRect(Rect);
		return Rect;
	}

	/**
	 * Kept on the canvas: inside it on each axis it fits; wider than it, centred across (a saved place's rule,
	 * #1921: the middle of the frame stays in reach); taller, its top on the canvas's top.
	 */
	bool IsKeptOnCanvas(const FBox2D& Rect, const FVector2D& Canvas)
	{
		const FVector2D Size = Rect.GetSize();
		const bool bX = Size.X >= Canvas.X ? FMath::IsNearlyEqual(Rect.Min.X, (Canvas.X - Size.X) * 0.5, 0.5)
			: Rect.Min.X >= -0.5 && Rect.Max.X <= Canvas.X + 0.5;
		const bool bY = Size.Y >= Canvas.Y ? FMath::IsNearlyEqual(Rect.Min.Y, 0.0, 0.5)
			: Rect.Min.Y >= -0.5 && Rect.Max.Y <= Canvas.Y + 0.5;
		return bX && bY;
	}

	/** A window manager with Gid's profile active under its own root, an Edit HUD domain on it, and a painted window. */
	struct FElementMode
	{
		FHudLayoutTestViewport Viewport;
		FRoot Root;
		UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
		UAcEditHudDomain* Domain = NewObject<UAcEditHudDomain>();

		FElementMode()
		{
			WindowManager->GetLayoutProfiles().SetRoot(Root.Path);
			WindowManager->ActivateLayoutProfile(Writable(), Gid);
			Domain->ConnectForTesting(*WindowManager, Viewport.World, nullptr, Gid, []() { return false; });
		}

		~FElementMode()
		{
			Domain->Deinitialize();
			WindowManager->GetLayoutProfiles().Deactivate();
		}

		FAcLayoutProfileStore& Store() { return WindowManager->GetLayoutProfiles(); }

		void Tick()
		{
			FAcFrameContextV2 Ctx;
			Ctx.bInWorld = true;
			Ctx.PlayerGuid = Gid;
			Ctx.World = Viewport.World;
			Domain->TickDomain(Ctx, 0.016f);
		}
	};

	/** The jump meter, charging so it shows, presented on Mode's window manager. */
	UAcJumpBarWidget* PresentJumpBar(FAutomationTestBase& Test, FElementMode& Mode)
	{
		UAcJumpBarWidget* JumpBar = CreateWidget<UAcJumpBarWidget>(Mode.Viewport.World, UAcJumpBarWidget::StaticClass());
		if (Test.TestNotNull(TEXT("the jump meter is created"), JumpBar))
		{
			Mode.WindowManager->Present(JumpBar);
			JumpBar->SetChargeState(true, 0.5f);
		}
		return JumpBar;
	}

	/** The frame's centre in absolute (Slate) space, where a press on it lands. */
	FVector2D FrameCentre(const UAcHudPanel& Panel)
	{
		const FAcHudPanelDiagnostics Diagnostics = Panel.GetHudPanelDiagnostics();
		return Diagnostics.FrameAbsolutePosition + Diagnostics.FrameAbsoluteSize * 0.5;
	}
}

// The three fields are typed and round-trip as written (an out-of-range one included: the file keeps 3, the panel
// applies 1.5); a setter copies the entry the element followed (its place and unknown fields too), clamps and steps
// its value, and drops a field set back to its default, keeping the rest.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEditHudElementStoreTest,
	"Mattekar.UI.LayoutProfile.ElementLook.RoundTripAndCopyOnWrite",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEditHudElementStoreTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEditHudElementTests;
	FAcLayoutDocument First;
	FString Error;
	const FString Source = Doc(TEXT(R"("Vitals":{"anchor":[0.1,0.1],"visible":false,"scale":3,"opacity":0.35,"glow":"amber"},"Radar":{"scale":1.234567,"opacity":0.000001})"));
	if (!TestTrue(TEXT("the document parses"), ParseText(Source, First, Error)))
	{
		AddError(Error);
		return false;
	}
	TArray<uint8> Bytes;
	TestTrue(TEXT("it serializes"), AcLayoutProfileFormat::Serialize(First, TSet<FString>(), Bytes, Error));
	FAcLayoutDocument Second;
	TestTrue(TEXT("and parses again"), AcLayoutProfileFormat::Parse(Bytes, Second, Error));
	const FAcLayoutEntry* Vitals = Second.Panels.Find(TEXT("Vitals"));
	if (!TestNotNull(TEXT("Vitals survives"), Vitals))
	{
		return false;
	}
	TestTrue(TEXT("hidden, as written"), Vitals->bHasVisible && !Vitals->bVisible);
	TestTrue(TEXT("the out-of-range scale is kept as written"), Vitals->bHasScale && FMath::IsNearlyEqual(Vitals->Scale, 3.0));
	TestTrue(TEXT("the opacity too"), Vitals->bHasOpacity && FMath::IsNearlyEqual(Vitals->Opacity, 0.35));
	TestTrue(TEXT("and the unknown field"), Vitals->Extra->HasField(TEXT("glow")));
	const FAcLayoutEntry* Precise = Second.Panels.Find(TEXT("Radar"));
	TestTrue(TEXT("a value v1 accepted goes back exactly, however many places it has"), Precise && Precise->Scale == 1.234567 &&
		Precise->Opacity == 0.000001);

	// Clamped and stepped as applied.
	TestEqual(TEXT("a scale over the top is 1.5"), AcLayoutProfileFormat::ClampElementScale(3.0), 1.5);
	TestEqual(TEXT("one under the bottom is 0.75"), AcLayoutProfileFormat::ClampElementScale(0.1), 0.75);
	TestEqual(TEXT("one between steps takes the nearest"), AcLayoutProfileFormat::ClampElementScale(1.23), 1.25);
	TestEqual(TEXT("a non-finite one is 1"), AcLayoutProfileFormat::ClampElementScale(std::numeric_limits<double>::quiet_NaN()), 1.0);
	TestEqual(TEXT("an opacity of 0 is 0.25"), AcLayoutProfileFormat::ClampElementOpacity(0.0), 0.25);
	TestEqual(TEXT("an opacity of 0.52 is 0.5"), AcLayoutProfileFormat::ClampElementOpacity(0.52), 0.5);

	// Copy-on-write from the account default.
	FRoot Root;
	WriteText(Root.DefaultFile(), Doc(TEXT(R"("Radar":{"anchor":[0.9,0.1],"glow":"amber"})")));
	FAcLayoutProfileStore Store;
	Store.SetRoot(Root.Path);
	Store.Activate(Writable(), Gid);
	TestTrue(TEXT("a scale over the top is set"), Store.SetPanelScale(TEXT("Radar"), 5.0, 1.0));
	TestTrue(TEXT("an opacity is set"), Store.SetPanelOpacity(TEXT("Radar"), 0.5, 1.0));
	TestTrue(TEXT("a hide is set"), Store.SetPanelVisible(TEXT("Radar"), false, 1.0));
	const FAcLayoutEntry* Radar = Store.Find(TEXT("Radar"));
	TestEqual(TEXT("the character has its own Radar entry"), Store.FindSource(TEXT("Radar")), EAcLayoutSource::Character);
	TestTrue(TEXT("stored clamped"), Radar && Radar->bHasScale && FMath::IsNearlyEqual(Radar->Scale, 1.5));
	TestTrue(TEXT("with the place and unknown field it followed"), Radar && Radar->bHasAnchor &&
		Radar->Anchor.Equals(FVector2D(0.9, 0.1)) && Radar->Extra->HasField(TEXT("glow")));
	Store.Flush();
	const FString Written = ReadText(Root.CharacterFile());
	TestTrue(TEXT("the file says hidden, 1.5 and 0.5"), Written.Contains(TEXT("\"visible\": false")) &&
		Written.Contains(TEXT("\"scale\": 1.5")) && Written.Contains(TEXT("\"opacity\": 0.5")));
	TestTrue(TEXT("a stepped scale"), Store.SetPanelScale(TEXT("Radar"), 1.1, 1.5));
	Store.Flush();
	TestTrue(TEXT("is written as its step"), ReadText(Root.CharacterFile()).Contains(TEXT("\"scale\": 1.1")) &&
		!ReadText(Root.CharacterFile()).Contains(TEXT("1.1000")));
	TestTrue(TEXT("shown again"), Store.SetPanelVisible(TEXT("Radar"), true, 2.0));
	TestTrue(TEXT("scale 1 again"), Store.SetPanelScale(TEXT("Radar"), 1.0, 2.0));
	Radar = Store.Find(TEXT("Radar"));
	TestTrue(TEXT("a default drops its field, the rest stay"), Radar && !Radar->bHasVisible && !Radar->bHasScale &&
		Radar->bHasOpacity && Radar->bHasAnchor);
	Store.Flush();
	TestFalse(TEXT("and the file no longer says them"), ReadText(Root.CharacterFile()).Contains(TEXT("\"visible\"")) ||
		ReadText(Root.CharacterFile()).Contains(TEXT("\"scale\"")));
	TestFalse(TEXT("not a panel key: refused"), Store.SetPanelScale(TEXT("1Radar"), 1.25, 3.0));
	FAcLayoutDocument Default;
	ParseText(ReadText(Root.DefaultFile()), Default, Error);
	TestTrue(TEXT("the account default is untouched"), Default.Panels.Contains(TEXT("Radar")) &&
		!Default.Panels.FindChecked(TEXT("Radar")).bHasOpacity);
	Store.Deactivate();
	return true;
}

// Reset element drops the character's entry, so the element follows the account default when the character
// inherits and the default places it, else the game default; Chat keeps its tabs. The toolbar's Reset puts the look
// back too.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEditHudElementResetTest,
	"Mattekar.UI.LayoutProfile.ElementLook.ResetFollowsTheDefault",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEditHudElementResetTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEditHudElementTests;
	FRoot Root;
	WriteText(Root.DefaultFile(), Doc(TEXT(R"("Radar":{"anchor":[0.9,0.1],"scale":1.25})")));
	FAcLayoutProfileStore Store;
	Store.SetRoot(Root.Path);
	Store.Activate(Writable(), Gid);
	TestEqual(TEXT("the Radar would reset to the account default"), Store.FindResetSource(TEXT("Radar")), EAcLayoutSource::Account);
	TestEqual(TEXT("the Vitals, which it does not place, to the game's"), Store.FindResetSource(TEXT("Vitals")), EAcLayoutSource::Game);
	TestFalse(TEXT("nothing of its own to reset"), Store.ResetPanelElement(TEXT("Radar"), 1.0));
	Store.SetPanelOpacity(TEXT("Radar"), 0.5, 1.0);
	Store.SetPanelPlacement(TEXT("Radar"), FVector2D(0.5, 0.5), nullptr, 1.0);
	TestTrue(TEXT("now it has"), Store.HasCharacterEntry(TEXT("Radar")));
	TestTrue(TEXT("Reset element"), Store.ResetPanelElement(TEXT("Radar"), 2.0));
	const FAcLayoutEntry* Radar = Store.Find(TEXT("Radar"));
	TestEqual(TEXT("it follows the account default"), Store.FindSource(TEXT("Radar")), EAcLayoutSource::Account);
	TestTrue(TEXT("its place and look"), Radar && Radar->Anchor.Equals(FVector2D(0.9, 0.1)) && !Radar->bHasOpacity &&
		Radar->bHasScale && FMath::IsNearlyEqual(Radar->Scale, 1.25));

	// Chat's tabs are not its place or look: they stay.
	FAcLayoutChatTab Main;
	Main.Id = TEXT("Main");
	Main.Name = TEXT("Chat");
	Main.Filters = {TEXT("chat")};
	Store.SetChatTabs({Main}, 3.0);
	Store.SetPanelOpacity(TEXT("Chat"), 0.5, 3.0);
	TestTrue(TEXT("Chat resets"), Store.ResetPanelElement(TEXT("Chat"), 3.0));
	const FAcLayoutEntry* Chat = Store.Find(TEXT("Chat"));
	TestTrue(TEXT("keeping its tabs, losing its look"), Chat && Chat->bHasChatTabs && !Chat->bHasOpacity);
	TestFalse(TEXT("then nothing is left to reset"), Store.CanResetPanelElement(TEXT("Chat")));
	TestFalse(TEXT("and a second reset changes nothing"), Store.ResetPanelElement(TEXT("Chat"), 3.5));

	// Not inheriting: the game default.
	FString Error;
	Store.ResetToGameDefault(Error);
	Store.SetPanelScale(TEXT("Radar"), 1.5, 4.0);
	TestEqual(TEXT("a character that does not inherit resets to the game default"), Store.FindResetSource(TEXT("Radar")),
		EAcLayoutSource::Game);
	TestTrue(TEXT("Reset element"), Store.ResetPanelElement(TEXT("Radar"), 4.0));
	TestNull(TEXT("no entry at all: the authored place and look"), Store.Find(TEXT("Radar")));

	// The toolbar's Reset (ResetPlacements) puts the look back with the place.
	Store.SetPanelVisible(TEXT("Vitals"), false, 5.0);
	TestTrue(TEXT("Reset changes the hidden Vitals"), Store.ResetPlacements({TEXT("Vitals")}, 5.0));
	const FAcLayoutEntry* Vitals = Store.Find(TEXT("Vitals"));
	TestTrue(TEXT("shown again"), !Vitals || !Vitals->bHasVisible);
	Store.Deactivate();
	return true;
}

// Q8(a): every HUD element but Chat can be hidden; the notifications and the world tooltip keep their own
// settings, and the toolbar is Edit HUD itself. The domain refuses a hide for an element it can't hide.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEditHudElementNotHideableTest,
	"Mattekar.UI.EditHud.Elements.ChatNotificationsTooltipNotHideable",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEditHudElementNotHideableTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEditHudElementTests;
	for (const TCHAR* Id : {TEXT("Chat"), TEXT("Chat.Combat"), TEXT("Chat.t3f9a0c21"), TEXT("Notifications"),
		TEXT("WorldTooltip"), TEXT("EditHud")})
	{
		TestFalse(FString::Printf(TEXT("%s can't be hidden"), Id), UAcEditHudDomain::CanHideElementId(Id));
	}
	for (const TCHAR* Id : {TEXT("Vitals"), TEXT("Effects"), TEXT("Radar"), TEXT("Target"), TEXT("MenuBar"),
		TEXT("ActionBar"), TEXT("ItemShortcuts"), TEXT("JumpBar"), TEXT("LinkStatus")})
	{
		TestTrue(FString::Printf(TEXT("%s can"), Id), UAcEditHudDomain::CanHideElementId(Id));
	}
	FElementMode Mode;
	Mode.Tick();
	TestTrue(TEXT("Edit HUD opens"), Mode.Domain->Begin());
	TestFalse(TEXT("the domain refuses to hide Chat"), Mode.Domain->SetElementVisible(TEXT("Chat"), false));
	TestFalse(TEXT("and the notifications"), Mode.Domain->SetElementVisible(TEXT("Notifications"), false));
	TestNull(TEXT("nothing was recorded"), Mode.Store().Find(TEXT("Chat")));
	return true;
}

// A hidden element's frame collapses and blocks no pointer; in Edit HUD it is a faint, named placeholder that still
// takes the pointer (so it can be shown again), and Done keeps it hidden and writes it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEditHudElementHiddenTest,
	"Mattekar.UI.EditHud.Elements.HiddenIsNoPointerBlocker",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEditHudElementHiddenTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEditHudElementTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted element is skipped"));
		return true;
	}
	FElementMode Mode;
	UAcJumpBarWidget* JumpBar = PresentJumpBar(*this, Mode);
	if (!JumpBar)
	{
		return false;
	}
	ON_SCOPE_EXIT { JumpBar->RemoveFromParent(); };
	const AcUiPointerTests::FUiPointerTestWindow Window(Mode.Viewport.Layer, FIntPoint(1920, 1080));
	Window.Paint();
	Window.Paint();
	const FVector2D Centre = FrameCentre(*JumpBar);
	TestTrue(TEXT("shown, the meter blocks the pointer over it"), UAcHudPanel::IsPointerOverHud(Centre));
	if (!TestTrue(TEXT("Edit HUD opens"), Mode.Domain->Begin()))
	{
		return false;
	}
	TestTrue(TEXT("the meter can be hidden"), JumpBar->CanHideElement());
	TestTrue(TEXT("hide it"), Mode.Domain->SetElementVisible(TEXT("JumpBar"), false));
	Window.Paint();
	Window.Paint();
	TestTrue(TEXT("hidden"), JumpBar->IsElementHidden());
	TestFalse(TEXT("but in Edit HUD not collapsed: a placeholder"), JumpBar->IsElementCollapsed());
	TestTrue(TEXT("which still takes the pointer"), UAcHudPanel::IsPointerOverHud(Centre));
	TestTrue(TEXT("and is no HUD element others snap to or overlap"), [&JumpBar]()
	{
		FBox2D Frame;
		return !JumpBar->GetEditHudFrame(Frame);
	}());
	TestTrue(TEXT("Done"), Mode.Domain->Done());
	Window.Paint();
	Window.Paint();
	TestTrue(TEXT("out of Edit HUD it collapses"), JumpBar->IsElementCollapsed());
	TestFalse(TEXT("and blocks no pointer"), UAcHudPanel::IsPointerOverHud(Centre));
	TArray<UWidget*> Blockers;
	UAcHudPanel::FindPointerBlockersAt(Centre, Blockers);
	TestEqual(TEXT("no blocker of it is under the pointer"), Blockers.Num(), 0);
	TestTrue(TEXT("the panel itself is not hidden by it (its domain's own visibility is untouched)"), JumpBar->IsVisible());
	TestTrue(TEXT("Done wrote it"), ReadText(Mode.Root.CharacterFile()).Contains(TEXT("\"visible\": false")));
	const FAcHudPanelLayoutFacts Facts = JumpBar->MeasureLayoutFacts();
	TestEqual(TEXT("the layout check leaves it out"), FString(AcUiLayoutCheck::FindUnmeasuredReason(Facts,
		AcUiLayoutCheck::ESource::Current)), FString(TEXT("hidden_by_player")));
	return true;
}

// A scaled element stays on screen: at 1.5, saved in the viewport's bottom-right corner or in its zone, at 1080p and
// at 1280x720 with UI Scale 1.25, its painted frame is 1.5 times its size and kept on the canvas (inside it, or centred
// across where the 1080-unit meter is wider than the 1024-unit canvas); and the layout
// check's Current model is that painted frame (the scaled rect).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEditHudElementScaledTest,
	"Mattekar.UI.EditHud.Elements.ScaledStaysOnScreenAndLayoutCheckScales",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEditHudElementScaledTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEditHudElementTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted element is skipped"));
		return true;
	}
	struct FCase
	{
		FIntPoint Pixels;
		float Scale = 1.0f;
		bool bSavedInCorner = false;
	};
	for (const FCase& Case : {FCase{FIntPoint(1920, 1080), 1.0f, true}, FCase{FIntPoint(1280, 720), 1.25f, true},
		FCase{FIntPoint(1280, 720), 1.25f, false}})
	{
		const FString At = FString::Printf(TEXT("%dx%d at UI Scale %.2f, %s"), Case.Pixels.X, Case.Pixels.Y, Case.Scale,
			Case.bSavedInCorner ? TEXT("saved in the corner") : TEXT("in its zone"));
		const FVector2D Canvas = FVector2D(Case.Pixels) / Case.Scale;
		FElementMode Mode;
		UAcJumpBarWidget* JumpBar = PresentJumpBar(*this, Mode);
		if (!JumpBar)
		{
			return false;
		}
		ON_SCOPE_EXIT { JumpBar->RemoveFromParent(); };
		const AcUiPointerTests::FUiPointerTestWindow Window(Mode.Viewport.Layer, Case.Pixels, Case.Scale);
		Window.Paint();
		Window.Paint();
		const FVector2D Unscaled = FrameOf(*JumpBar).GetSize();
		if (!TestTrue(At + TEXT(": Edit HUD opens"), Mode.Domain->Begin()))
		{
			return false;
		}
		if (Case.bSavedInCorner)
		{
			Mode.Store().SetPanelPlacement(TEXT("JumpBar"), FVector2D(1.0, 1.0), nullptr, 1.0);
			Mode.WindowManager->PushLayoutProfile();
		}
		TestTrue(At + TEXT(": scaled past the top"), Mode.Domain->SetElementScale(TEXT("JumpBar"), 2.0));
		Window.Paint();
		Window.Paint();
		TestEqual(At + TEXT(": applied at 1.5"), JumpBar->GetElementScale(), 1.5);
		const FBox2D Painted = FrameOf(*JumpBar);
		TestTrue(FString::Printf(TEXT("%s: painted 1.5 times %s, %s"), *At, *Unscaled.ToString(), *Describe(Painted)),
			Painted.GetSize().Equals(Unscaled * 1.5, 0.5));
		TestTrue(FString::Printf(TEXT("%s: kept on the canvas %s"), *At, *Canvas.ToString()), IsKeptOnCanvas(Painted, Canvas));
		AcUiLayoutCheck::FPanelInput Input;
		Input.Id = TEXT("JumpBar");
		Input.Facts = JumpBar->MeasureLayoutFacts();
		FBox2D Modelled;
		TestTrue(At + TEXT(": the layout check places it"), AcUiLayoutCheck::PlaceLive(Input, Modelled));
		TestTrue(FString::Printf(TEXT("%s: as painted, scaled: %s"), *At, *Describe(Modelled)),
			Modelled.Min.Equals(Painted.Min, 0.5) && Modelled.Max.Equals(Painted.Max, 0.5));
		TestTrue(At + TEXT(": the live rect it reports is the painted one"),
			Input.Facts.LiveRectLocal.Min.Equals(Painted.Min, 0.5) && Input.Facts.LiveRectLocal.Max.Equals(Painted.Max, 0.5));
		TestTrue(At + TEXT(": Cancel"), Mode.Domain->Cancel());
		Window.Paint();
		Window.Paint();
		TestEqual(At + TEXT(": Cancel puts its scale back"), JumpBar->GetElementScale(), 1.0);
		TestTrue(At + TEXT(": and its size"), FrameOf(*JumpBar).GetSize().Equals(Unscaled, 0.5));
	}
	return true;
}

// The element menu: the settings button beside a HUD element's name bar opens it for that element (its name, a check
// box that hides it, Size and Opacity steppers, Reset to game default); its controls change the session; Reset element
// asks first (#2316: a no changes nothing); Cancel undoes them all.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEditHudElementMenuTest,
	"Mattekar.UI.EditHud.Elements.MenuControlsTheElement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEditHudElementMenuTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEditHudElementTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted element is skipped"));
		return true;
	}
	FElementMode Mode;
	UAcJumpBarWidget* JumpBar = PresentJumpBar(*this, Mode);
	if (!JumpBar)
	{
		return false;
	}
	ON_SCOPE_EXIT { JumpBar->RemoveFromParent(); };
	const AcUiPointerTests::FUiPointerTestWindow Window(Mode.Viewport.Layer, FIntPoint(1920, 1080));
	Window.Paint();
	if (!TestTrue(TEXT("Edit HUD opens"), Mode.Domain->Begin()))
	{
		return false;
	}
	Window.Paint();
	Window.Paint();
	// The settings button beside its name bar.
	UAcUiButton* Settings = JumpBar->GetElementSettingsButton();
	if (!TestTrue(TEXT("the meter has a settings button"), Settings != nullptr))
	{
		return false;
	}
	Settings->OnClicked.Broadcast();
	UAcEditHudWidget* Toolbar = Mode.Domain->GetWidget();
	if (!TestTrue(TEXT("the settings button opened the element menu"), Toolbar && Toolbar->IsElementMenuOpen()))
	{
		return false;
	}
	ON_SCOPE_EXIT { UAcUiContextMenu::CloseOpenMenu(); };
	TestEqual(TEXT("for the meter"), Mode.Domain->GetMenuElement(), FName(TEXT("JumpBar")));
	TestTrue(TEXT("shown"), Toolbar->GetElementShownCheck()->IsChecked());
	TestEqual(TEXT("at 100%"), Toolbar->GetElementScaleStepper()->GetChoiceText().ToString(), FString(TEXT("100%")));
	TestEqual(TEXT("its Reset says where it goes"), Toolbar->GetElementResetButton()->GetLabel().ToString(),
		FString(TEXT("Reset to game default")));
	TestFalse(TEXT("with nothing to reset yet"), Toolbar->GetElementResetButton()->GetIsEnabled());
	Toolbar->GetElementScaleStepper()->Step(1);
	Toolbar->GetElementScaleStepper()->Step(1);
	Toolbar->GetElementOpacityStepper()->Step(-1);
	TestEqual(TEXT("two steps up: 110%"), Toolbar->GetElementScaleStepper()->GetChoiceText().ToString(), FString(TEXT("110%")));
	TestEqual(TEXT("one step down: 95%"), Toolbar->GetElementOpacityStepper()->GetChoiceText().ToString(), FString(TEXT("95%")));
	TestEqual(TEXT("the meter is at 1.1"), JumpBar->GetElementScale(), 1.1, 1e-6);
	TestEqual(TEXT("and 0.95"), JumpBar->GetElementOpacity(), 0.95, 1e-6);
	TestTrue(TEXT("now it has something to reset"), Toolbar->GetElementResetButton()->GetIsEnabled());
	UAcUiConfirmation* ResetPrompt = Toolbar->GetElementResetPrompt();
	Toolbar->GetElementResetButton()->OnClicked.Broadcast();
	if (!TestTrue(TEXT("Reset element asks first"), ResetPrompt && ResetPrompt->IsPending()))
	{
		return false;
	}
	TestEqual(TEXT("naming the element and where it goes"), ResetPrompt->GetQuestion().ToString(),
		FString(TEXT("Reset Jump meter to the game default?")));
	TestTrue(TEXT("a no"), ResetPrompt->Dismiss());
	TestEqual(TEXT("changes nothing: still 1.1"), JumpBar->GetElementScale(), 1.1, 1e-6);
	TestNotNull(TEXT("and its entry stays"), Mode.Store().Find(TEXT("JumpBar")));
	Toolbar->GetElementResetButton()->OnClicked.Broadcast();
	TestTrue(TEXT("asked again, a yes"), ResetPrompt->Confirm());
	TestEqual(TEXT("Reset element puts it back"), JumpBar->GetElementScale(), 1.0);
	TestNull(TEXT("its entry is gone"), Mode.Store().Find(TEXT("JumpBar")));
	{
		// A tooling op (ac_ui without persist) changes the element for this session only, never the profile.
		const FAcUiToolingLayoutScope Tooling;
		TestTrue(TEXT("a tooling op fades it"), Mode.Domain->SetElementOpacity(TEXT("JumpBar"), 0.5));
		TestEqual(TEXT("the meter shows it"), JumpBar->GetElementOpacity(), 0.5, 1e-6);
		TestNull(TEXT("but nothing is recorded"), Mode.Store().Find(TEXT("JumpBar")));
		// #2401: a second tooling op builds on the first (the fellowship's two options were each other's loss).
		TestTrue(TEXT("a second tooling op scales it"), Mode.Domain->SetElementScale(TEXT("JumpBar"), 1.2));
		TestTrue(TEXT("keeping the first one's fade"), FMath::IsNearlyEqual(JumpBar->GetElementScale(), 1.2, 1e-6) &&
			FMath::IsNearlyEqual(JumpBar->GetElementOpacity(), 0.5, 1e-6));
		TestNull(TEXT("still nothing recorded"), Mode.Store().Find(TEXT("JumpBar")));
		TestFalse(TEXT("and a tooling op can't reset it"), Mode.Domain->ResetElement(TEXT("JumpBar")));
	}
	TestTrue(TEXT("hide it again"), Mode.Domain->SetMenuElementVisible(false));
	TestFalse(TEXT("the check box follows"), Toolbar->GetElementShownCheck()->IsChecked());
	TestTrue(TEXT("Cancel"), Mode.Domain->Cancel());
	TestFalse(TEXT("undoes the hide"), JumpBar->IsElementHidden());
	TestNull(TEXT("and leaves no entry"), Mode.Store().Find(TEXT("JumpBar")));
	return true;
}

// #2316 (review 23: "the drag handle and settings should be two buttons"): in Edit HUD an element's name bar is its
// drag handle, named for it and showing the move cross; a press and move on it drags (the cross for the whole drag), a
// click on it opens nothing, and its settings button beside it, shown only while editing, opens the element menu.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEditHudNameBarTest,
	"Mattekar.UI.EditHud.Elements.NameBarDragsAndSettingsOpensMenu",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEditHudNameBarTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEditHudElementTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted element is skipped"));
		return true;
	}
	FElementMode Mode;
	UAcJumpBarWidget* JumpBar = PresentJumpBar(*this, Mode);
	if (!JumpBar)
	{
		return false;
	}
	ON_SCOPE_EXIT { JumpBar->RemoveFromParent(); };
	ON_SCOPE_EXIT { UAcUiContextMenu::CloseOpenMenu(); };
	const AcUiPointerTests::FUiPointerTestWindow Window(Mode.Viewport.Layer, FIntPoint(1920, 1080));
	Window.Paint();
	UAcUiButton* Settings = JumpBar->GetElementSettingsButton();
	UWidget* Handle = JumpBar->WidgetTree->FindWidget(TEXT("HudDragHandle"));
	UTextBlock* Name = Cast<UTextBlock>(JumpBar->WidgetTree->FindWidget(TEXT("HudDragHandleText")));
	if (!TestTrue(TEXT("the meter has a name bar and a settings button"), Settings && Handle && Name))
	{
		return false;
	}
	TestFalse(TEXT("locked, the settings button is hidden"), Settings->GetParent()->IsVisible());
	if (!TestTrue(TEXT("Edit HUD opens"), Mode.Domain->Begin()))
	{
		return false;
	}
	Window.Paint();
	Window.Paint();
	TestEqual(TEXT("the name bar names the element"), Name->GetText().ToString(), FString(TEXT("Jump meter")));
	TestTrue(TEXT("editing, the settings button shows"), Settings->GetParent()->IsVisible());
	TestEqual(TEXT("the name bar shows the move cross"), static_cast<int32>(Handle->GetCursor()),
		static_cast<int32>(EMouseCursor::CardinalCross));
	const TSharedPtr<SWidget> HandleSlate = Handle->GetCachedWidget();
	TestTrue(TEXT("on its Slate widget, where the pointer reads it"), HandleSlate.IsValid() &&
		HandleSlate->OnCursorQuery(Handle->GetCachedGeometry(), FPointerEvent()).GetCursorType() == EMouseCursor::CardinalCross);
	FVector2D Press;
	TSharedPtr<SWidget> Target;
	float LayoutScale = 0.0f;
	if (!TestTrue(TEXT("the press point is on the name bar"), JumpBar->FindLayoutDragPoint(Press, Target, LayoutScale) &&
		Handle->GetCachedGeometry().IsUnderLocation(Press) && JumpBar->IsLayoutDragHandleHit(Press)))
	{
		return false;
	}
	FBox2D SettingsRect(Settings->GetCachedGeometry().GetAbsolutePosition(),
		Settings->GetCachedGeometry().GetAbsolutePosition() + Settings->GetCachedGeometry().GetAbsoluteSize());
	TestFalse(TEXT("the settings button is not the drag handle"), JumpBar->IsLayoutDragHandleHit(SettingsRect.GetCenter()));
	const auto Event = [](const FVector2D& Position, bool bHeld)
	{
		TSet<FKey> Pressed;
		if (bHeld)
		{
			Pressed.Add(EKeys::LeftMouseButton);
		}
		return FPointerEvent(0, 0, Position, Position, Pressed, EKeys::LeftMouseButton, 0.0f, FModifierKeysState());
	};
	UAcHudPanel& Panel = *JumpBar;
	UAcEditHudWidget* Toolbar = Mode.Domain->GetWidget();
	// A click in place: nothing opens.
	Panel.NativeOnPreviewMouseButtonDown(Panel.GetCachedGeometry(), Event(Press, true));
	Panel.NativeOnMouseButtonUp(Panel.GetCachedGeometry(), Event(Press, false));
	TestFalse(TEXT("a click on the name bar opens no menu"), Toolbar && Toolbar->IsElementMenuOpen());
	// A press and move: a drag, with the move cross throughout.
	const FBox2D Before = FrameOf(*JumpBar);
	const FReply Down = Panel.NativeOnPreviewMouseButtonDown(Panel.GetCachedGeometry(), Event(Press, true));
	TestTrue(TEXT("a press on the name bar is the drag's"), Down.IsEventHandled());
	const FVector2D Moved = Press + FVector2D(-160.0, -120.0) * LayoutScale;
	Panel.NativeOnMouseMove(Panel.GetCachedGeometry(), Event(Moved, true));
	const FCursorReply Cursor = Panel.NativeOnCursorQuery(Panel.GetCachedGeometry(), Event(Moved, true));
	TestTrue(TEXT("dragging shows the move cross"), Cursor.IsEventHandled() && Cursor.GetCursorType() == EMouseCursor::CardinalCross);
	Panel.NativeOnMouseButtonUp(Panel.GetCachedGeometry(), Event(Moved, false));
	Window.Paint();
	const FBox2D After = FrameOf(*JumpBar);
	TestTrue(FString::Printf(TEXT("the drag moved the meter, %s to %s"), *Describe(Before), *Describe(After)),
		FVector2D::Distance(Before.Min, After.Min) > 50.0);
	TestFalse(TEXT("and opened no menu"), Toolbar && Toolbar->IsElementMenuOpen());
	TestFalse(TEXT("after the drag the panel shows no cursor of its own"),
		Panel.NativeOnCursorQuery(Panel.GetCachedGeometry(), Event(Moved, false)).GetCursorType() == EMouseCursor::CardinalCross);
	// The settings button opens the element's menu.
	Settings->OnClicked.Broadcast();
	TestTrue(TEXT("the settings button opens the element menu"), Toolbar && Toolbar->IsElementMenuOpen());
	TestEqual(TEXT("for the meter"), Mode.Domain->GetMenuElement(), FName(TEXT("JumpBar")));
	UAcUiContextMenu::CloseOpenMenu();
	// At the top edge and scaled up, the bar and its button rise no higher than the screen's top.
	Mode.Store().SetPanelPlacement(TEXT("JumpBar"), FVector2D(0.5, 0.0), nullptr, 5.0);
	Mode.WindowManager->PushLayoutProfile();
	TestTrue(TEXT("scale the meter up"), Mode.Domain->SetElementScale(TEXT("JumpBar"), 1.5));
	for (int32 Frame = 0; Frame < 4; ++Frame)
	{
		Window.Paint();
	}
	const double ScreenTop = JumpBar->GetCachedGeometry().GetAbsolutePosition().Y;
	const double LayoutToScreen = JumpBar->GetCachedGeometry().GetAccumulatedLayoutTransform().GetScale();
	TestTrue(FString::Printf(TEXT("the meter is at the top (%s)"), *Describe(FrameOf(*JumpBar))), FrameOf(*JumpBar).Min.Y < 20.0);
	TestTrue(FString::Printf(TEXT("its name bar is on screen (top %.1f, screen %.1f)"), Handle->GetCachedGeometry().GetAbsolutePosition().Y,
		ScreenTop), Handle->GetCachedGeometry().GetAbsolutePosition().Y >= ScreenTop - 0.5 * LayoutToScreen);
	TestTrue(TEXT("and so is its settings button"), Settings->GetCachedGeometry().GetAbsolutePosition().Y >= ScreenTop - 0.5 * LayoutToScreen);
	TestTrue(TEXT("Cancel"), Mode.Domain->Cancel());
	Window.Paint();
	TestFalse(TEXT("out of Edit HUD the settings button hides again"), Settings->GetParent()->IsVisible());
	return true;
}

// #2308: in Edit HUD a fresh layout's radar is as tall as locked (its name bar sits above it, #2316) and does not
// reach the target frame's zone: neither is flagged, at 1080p and at 1280x720.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEditHudRadarTargetNoOverlapTest,
	"Mattekar.UI.EditHud.Elements.FreshLayoutRadarClearsTarget",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEditHudRadarTargetNoOverlapTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEditHudElementTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted layout is skipped"));
		return true;
	}
	for (const FIntPoint& Pixels : {FIntPoint(1920, 1080), FIntPoint(1280, 720)})
	{
		const FString At = FString::Printf(TEXT("%dx%d"), Pixels.X, Pixels.Y);
		FElementMode Mode;
		UAcRadarWidget* Radar = CreateWidget<UAcRadarWidget>(Mode.Viewport.World, UAcRadarWidget::StaticClass());
		UAcTargetHudWidget* Target = CreateWidget<UAcTargetHudWidget>(Mode.Viewport.World, UAcTargetHudWidget::StaticClass());
		if (!TestTrue(At + TEXT(": the radar and target frame are created"), Radar && Target))
		{
			return false;
		}
		ON_SCOPE_EXIT
		{
			Radar->RemoveFromParent();
			Target->RemoveFromParent();
		};
		Mode.WindowManager->Present(Radar);
		Mode.WindowManager->Present(Target);
		Radar->SetRadarVisible(true);
		const AcUiPointerTests::FUiPointerTestWindow Window(Mode.Viewport.Layer, Pixels);
		Window.Paint();
		Window.Paint();
		const FBox2D Locked = FrameOf(*Radar);
		if (!TestTrue(At + TEXT(": Edit HUD opens"), Mode.Domain->Begin()))
		{
			return false;
		}
		Window.Paint();
		Window.Paint();
		Mode.Tick();
		FBox2D RadarFrame;
		FBox2D TargetFrame;
		if (!TestTrue(At + TEXT(": both show in Edit HUD"), Radar->GetEditHudFrame(RadarFrame) && Target->GetEditHudFrame(TargetFrame)))
		{
			return false;
		}
		TestTrue(FString::Printf(TEXT("%s: the radar is as tall unlocked as locked, %s against %s"), *At, *Describe(RadarFrame),
			*Describe(Locked)), FMath::IsNearlyEqual(RadarFrame.GetSize().Y, Locked.GetSize().Y, 0.5));
		TestTrue(FString::Printf(TEXT("%s: the radar ends above the target frame, %s over %s"), *At, *Describe(RadarFrame),
			*Describe(TargetFrame)), RadarFrame.Max.Y <= TargetFrame.Min.Y + 1.0);
		TestFalse(At + TEXT(": the radar is not flagged"), Radar->IsEditHudOverlapping());
		TestFalse(At + TEXT(": nor the target frame"), Target->IsEditHudOverlapping());
		FVector2D Press;
		TSharedPtr<SWidget> Handle;
		float LayoutScale = 0.0f;
		TestTrue(At + TEXT(": the radar drags by its name bar, above its frame"), Radar->FindLayoutDragPoint(Press, Handle, LayoutScale) &&
			Radar->IsLayoutDragHandleHit(Press) && Press.Y < FrameCentre(*Radar).Y);
		TestTrue(At + TEXT(": Cancel"), Mode.Domain->Cancel());
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
