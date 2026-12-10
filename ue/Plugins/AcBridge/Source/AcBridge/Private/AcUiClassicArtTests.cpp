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

#endif // WITH_DEV_AUTOMATION_TESTS
