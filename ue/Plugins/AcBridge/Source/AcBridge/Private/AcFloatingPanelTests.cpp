#include "AcTextStyle.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcEditHudWidget.h"
#include "AcHudLayoutTestViewport.h"
#include "AcServerDialogWidget.h"
#include "AcSocialRequestWidget.h"
#include "AcUiContrastTestHelpers.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// #9592: a box that stands over an open window has the window's own fill behind it, so its edge alone says where it
// ends. Each keeps an edge that reads on that fill in both contrasts, through a live switch of theme and contrast. Not
// ACUI: its skin paints a window frame over these panels in place of the brush read here.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFloatingPanelEdgeTest,
	"Mattekar.UI.FloatingPanel.EdgeReadsOverAWindow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFloatingPanelEdgeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiContrastTest;
	const TSharedRef<const FAcUiResolvedTheme> SavedTheme = AcUiTheme::GetShared();
	const TOptional<bool> SavedContrast = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetHighContrastOverride(SavedContrast);
		AcUiTheme::Apply(SavedTheme);
	};

	FHudLayoutTestViewport Viewport;
	UAcSocialRequestWidget* Allegiance =
		CreateWidget<UAcSocialRequestWidget>(Viewport.World, UAcSocialRequestWidget::StaticClass());
	Allegiance->SetKind(EAcSocialRequestKind::Allegiance);
	const TPair<UUserWidget*, const TCHAR*> Boxes[] = {
		{CreateWidget<UAcServerDialogWidget>(Viewport.World, UAcServerDialogWidget::StaticClass()),
			TEXT("ServerDialogPlate")},
		{CreateWidget<UAcSocialRequestWidget>(Viewport.World, UAcSocialRequestWidget::StaticClass()),
			TEXT("FellowshipInvitePlate")},
		{Allegiance, TEXT("AllegianceRequestPlate")},
		{CreateWidget<UAcEditHudWidget>(Viewport.World, UAcEditHudWidget::StaticClass()), TEXT("EditHudPlate")}};
	for (const TPair<UUserWidget*, const TCHAR*>& Box : Boxes)
	{
		Box.Key->TakeWidget();
	}

	for (const EAcUiStyle Style : {EAcUiStyle::Mattekar, EAcUiStyle::Classic})
	{
		AcUiTheme::Apply(AcUiTheme::LoadFromDisk(Style));
		for (const bool bHighContrast : {false, true})
		{
			AcUiPresentation::SetHighContrastOverride(bHighContrast);
			const FSrgb Window = Over(FSrgb{0.0, 0.0, 0.0}, AcTextStyle::Panel());
			for (const TPair<UUserWidget*, const TCHAR*>& Box : Boxes)
			{
				const UBorder* Plate = Cast<UBorder>(Box.Key->WidgetTree->FindWidget(Box.Value));
				if (!TestNotNull(FString::Printf(TEXT("%s is built"), Box.Value), Plate))
				{
					return false;
				}
				const FSlateBrushOutlineSettings& Edge = Plate->Background.OutlineSettings;
				const double Ratio = Contrast(Over(Window, Edge.Color.GetSpecifiedColor()), Window);
				TestTrue(FString::Printf(TEXT("%s's edge reads over a window (style %d, %s): %.2f:1"), Box.Value,
					static_cast<int32>(Style), VariantName(bHighContrast), Ratio), Edge.Width >= 1.0f && Ratio >= 3.0);
			}
		}
	}
	for (const TPair<UUserWidget*, const TCHAR*>& Box : Boxes)
	{
		Box.Key->ReleaseSlateResources(true);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
