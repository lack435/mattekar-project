#include "AcUiClassicArt.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"

#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// #7636: in Classic the kit's controls draw retail's own control art from the player's DATs; every other theme, and
// Classic without the DATs, keeps the kit's drawing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiClassicControlArtTest,
	"Mattekar.UI.Theme.ClassicControlArt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiClassicControlArtTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcUiClassicArt::EControlState;
	IConsoleVariable* Forced = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Style"));
	const int32 ForcedBefore = Forced ? Forced->GetInt() : -1;
	if (Forced)
	{
		Forced->Set(-1, ECVF_SetByConsole);
	}
	const TOptional<EAcUiStyle> OverrideBefore = AcUiPresentation::GetUiStyleOverride();
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetUiStyleOverride(OverrideBefore);
		if (Forced)
		{
			Forced->Set(ForcedBefore, ECVF_SetByConsole);
		}
	};
	const auto IsRetail = [](const FSlateBrush& Brush) { return Brush.GetResourceObject() != nullptr; };

	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Mattekar);
	TestNull(TEXT("outside Classic there is no retail button"), AcUiClassicArt::FindBarButton(EControlState::Normal, false));
	const FButtonStyle Kit = AcUiKitStyle::MakeButtonStyle(
		AcUiKitStyle::ResolveButton(EAcUiButtonRole::Secondary, false), EAcUiButtonRole::Secondary);
	TestFalse(TEXT("so a button keeps the kit's plate"), IsRetail(Kit.Normal));
	TestEqual(TEXT("and a scroll bar the kit's width"), AcUiKitStyle::ScrollBarThickness(),
		AcUiKitMetrics::ListScrollBarThickness);

	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Classic);
	if (!AcUiClassicArt::FindBarButton(EControlState::Normal, false))
	{
		AddWarning(TEXT("No retail DATs here: the Classic control art is skipped"));
		TestEqual(TEXT("without them a scroll bar keeps the kit's width"), AcUiKitStyle::ScrollBarThickness(),
			AcUiKitMetrics::ListScrollBarThickness);
		return true;
	}
	const FButtonStyle Bar = AcUiKitStyle::MakeButtonStyle(
		AcUiKitStyle::ResolveButton(EAcUiButtonRole::Secondary, false), EAcUiButtonRole::Secondary);
	TestTrue(TEXT("Classic draws a button on retail's bar"), IsRetail(Bar.Normal) && IsRetail(Bar.Pressed));
	TestNotEqual(TEXT("pressed is its own image"), Bar.Pressed.GetResourceObject(), Bar.Normal.GetResourceObject());
	const FButtonStyle Toggled = AcUiKitStyle::MakeButtonStyle(
		AcUiKitStyle::ResolveButton(EAcUiButtonRole::Compact, false, true), EAcUiButtonRole::Compact);
	TestEqual(TEXT("an active toggle rests pressed"), Toggled.Normal.GetResourceObject(),
		Toggled.Pressed.GetResourceObject());
	const FButtonStyle Destructive = AcUiKitStyle::MakeButtonStyle(
		AcUiKitStyle::ResolveButton(EAcUiButtonRole::Destructive, false), EAcUiButtonRole::Destructive);
	TestNotEqual(TEXT("a destructive button is the red bar"), Destructive.Normal.GetResourceObject(),
		Bar.Normal.GetResourceObject());
	const FButtonStyle Ghost = AcUiKitStyle::MakeButtonStyle(
		AcUiKitStyle::ResolveButton(EAcUiButtonRole::Ghost, false), EAcUiButtonRole::Ghost);
	TestFalse(TEXT("a plateless role stays plateless"), IsRetail(Ghost.Normal));

	TestNotEqual(TEXT("the open tab differs from a closed one"),
		AcUiKitStyle::MakeSegmentStyle(AcUiKitStyle::ResolveSegments(false), true).Normal.GetResourceObject(),
		AcUiKitStyle::MakeSegmentStyle(AcUiKitStyle::ResolveSegments(false), false).Normal.GetResourceObject());

	const FScrollBarStyle Scroll = AcUiKitStyle::MakeScrollBarStyle(false);
	TestTrue(TEXT("the scroll bar is retail's"), IsRetail(Scroll.NormalThumbImage) &&
		IsRetail(Scroll.VerticalBackgroundImage));
	TestTrue(TEXT("at its own width"), AcUiKitStyle::ScrollBarThickness() > AcUiKitMetrics::ListScrollBarThickness);
	TestEqual(TEXT("a document's bar keeps the kit's"), AcUiKitStyle::ScrollBarThickness(EAcUiSurface::Vellum),
		AcUiKitMetrics::ListScrollBarThickness);

	FButtonStyle Selected;
	AcUiKitStyle::ApplyListRowPlates(AcUiKitStyle::ResolveListRow(true, false), Selected);
	TestTrue(TEXT("a selected row lies on retail's selection"), IsRetail(Selected.Normal));
	FButtonStyle Idle;
	AcUiKitStyle::ApplyListRowPlates(AcUiKitStyle::ResolveListRow(false, false), Idle);
	TestEqual(TEXT("an idle row has no plate"), Idle.Normal.DrawAs, ESlateBrushDrawType::NoDrawType);

	const FCheckBoxStyle Check = AcUiKitStyle::MakeCheckBoxStyle(AcUiKitStyle::ResolveCheckBox(false));
	TestTrue(TEXT("a check box is retail's, checked and not"), IsRetail(Check.CheckedImage) &&
		IsRetail(Check.UncheckedImage) && Check.CheckedImage.GetResourceObject() != Check.UncheckedImage.GetResourceObject());
	return true;
}

// #7636: the radar takes the theme's art in Classic only: the authored disc, ring and blank plaques, and with
// ac.Ui.ClassicArt 0 retail's radar (its disc carrying the ring, its tokens their letters).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiClassicRadarArtTest,
	"Mattekar.UI.Theme.ClassicRadarArt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiClassicRadarArtTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	IConsoleVariable* Forced = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Style"));
	IConsoleVariable* ClassicArt = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.ClassicArt"));
	const int32 ForcedBefore = Forced ? Forced->GetInt() : -1;
	const int32 ClassicArtBefore = ClassicArt ? ClassicArt->GetInt() : 1;
	if (Forced)
	{
		Forced->Set(-1, ECVF_SetByConsole);
	}
	const TOptional<EAcUiStyle> OverrideBefore = AcUiPresentation::GetUiStyleOverride();
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetUiStyleOverride(OverrideBefore);
		if (ClassicArt)
		{
			ClassicArt->Set(ClassicArtBefore, ECVF_SetByConsole);
		}
		if (Forced)
		{
			Forced->Set(ForcedBefore, ECVF_SetByConsole);
		}
	};

	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Mattekar);
	TestNull(TEXT("outside Classic the radar keeps its own drawing"), AcUiClassicArt::FindRadarArt());

	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Classic);
	if (ClassicArt)
	{
		ClassicArt->Set(1, ECVF_SetByConsole);
	}
	const AcUiClassicArt::FRadarArt* Authored = AcUiClassicArt::FindRadarArt();
	if (TestNotNull(TEXT("Classic draws the radar in the authored kit"), Authored))
	{
		TestNotNull(TEXT("its ring is drawn over the disc"), Authored->Ring);
		TestFalse(TEXT("its plaques are blank, for the radar to letter"), Authored->bLetteredPlaques);
		TestNotNull(TEXT("its coordinates stand on a plate"), Authored->CoordinatesPlate);
	}

	if (ClassicArt)
	{
		ClassicArt->Set(0, ECVF_SetByConsole);
	}
	const AcUiClassicArt::FRadarArt* Retail = AcUiClassicArt::FindRadarArt();
	if (!Retail)
	{
		AddWarning(TEXT("No retail DATs here: the retail radar art is skipped"));
		return true;
	}
	TestNull(TEXT("retail's disc carries its own ring"), Retail->Ring);
	TestTrue(TEXT("retail's tokens carry their letters"), Retail->bLetteredPlaques);
	TestNotEqual(TEXT("each token is its own image"), Retail->Plaques[0], Retail->Plaques[1]);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
