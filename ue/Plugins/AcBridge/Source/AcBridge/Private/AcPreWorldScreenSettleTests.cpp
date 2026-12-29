#include "AcPreWorldScreen.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcPreWorldDomain.h"
#include "AcPreWorldScreenTestFixture.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiButton.h"

#include "Blueprint/WidgetTree.h"
#include "Components/HorizontalBox.h"
#include "Components/ScaleBox.h"
#include "Components/TextBlock.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"
#include "AcUiModelTestAccess.h"
#include "AcUiSettleTestHelpers.h"

// #2475 S3: the pre-world screen lays out on its first paint: character select, the delete prompt, and each of the
// creator's pages (the Skills page with a skill's detail, the Summary with its note, a lore page), on a large screen
// and on the creator's short frame (#2192: 1280x720, UI Scale 1.25, Text Scale 1.5). The frame is the viewport's from
// the first paint, and the creator's pictures fit the column the same paint gives them (#2078).

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSettlePreWorldTest,
	"Mattekar.UI.Settle.PreWorld",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSettlePreWorldTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldScreenTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted settle checks are skipped"));
		return true;
	}
	const FOldScreens Old;
	ExpectNoPlayerFocus(*this);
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
		{TEXT("1280x720, UI Scale 1.25, Text Scale 1.5"), FIntPoint(1280, 720), 1.25f, 1.5f},
	};
	for (const FCase& Case : Cases)
	{
		AcUiPresentation::SetTextScaleOverride(Case.TextScale);
		FHudLayoutTestViewport Viewport;
		UAcPreWorldScreen* Screen = MakeScreen(*this, Viewport);
		if (Screen == nullptr)
		{
			return false;
		}
		ON_SCOPE_EXIT { Screen->RemoveFromParent(); };
		UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
		UAcPreWorldModel& Model = *Domain->GetModel();
		// The roster published with no paint between: the first step's paint is the screen's first.
		PublishRoster(Model);
		Screen->SetPreWorldDomain(Domain);
		PublishSkillDefinitions(*Domain);
		FFramePainter Painter(Case.Pixels);
		Painter.Scale = Case.Scale;
		TArray<FColor> Pixels;
		const FString Prefix = FString(Case.Name) + TEXT(": ");
		TArray<AcUiSettleTests::FStep> Steps;
		// The wordmark shrinks to fit its column at the small size (#2074), at the scale the settle pass gives it
		// from this paint's room (#2495), so it too lays out on the first paint.
		Steps.Add({Prefix + TEXT("character select"), []() {}});
		Steps.Add({Prefix + TEXT("the delete prompt"), [&]()
		{
			// Character select as it settled: the wordmark within its column, shrunk at the small size only.
			const UWidget* Brand = Screen->WidgetTree->FindWidget(TEXT("PreWorldRosterBrand"));
			const UWidget* Column = Screen->WidgetTree->FindWidget(TEXT("PreWorldRosterBrandColumn"));
			const UScaleBox* Fit = Cast<UScaleBox>(Screen->WidgetTree->FindWidget(TEXT("PreWorldRosterBrandFit")));
			if (TestTrue(Prefix + TEXT("the wordmark is laid out"), Brand && Column && Fit &&
				Brand->GetCachedWidget().IsValid() && Column->GetCachedWidget().IsValid()))
			{
				const double BrandWidth = Brand->GetCachedWidget()->GetPaintSpaceGeometry().GetAbsoluteSize().X;
				const double ColumnWidth = Column->GetCachedWidget()->GetPaintSpaceGeometry().GetAbsoluteSize().X;
				TestTrue(FString::Printf(TEXT("%sthe wordmark (%.1f) fits its column (%.1f)"), *Prefix, BrandWidth,
					ColumnWidth), BrandWidth <= ColumnWidth + 0.5);
				TestEqual(Prefix + TEXT("the wordmark shrinks only where it would not fit"),
					Fit->GetUserSpecifiedScale() < 0.999f, Case.Scale > 1.0f);
				// The PROJECT kicker is fitted with the wordmark: over it, and no wider.
				const UWidget* Kicker = Screen->WidgetTree->FindWidget(TEXT("PreWorldRosterBrandKicker"));
				if (TestTrue(Prefix + TEXT("the kicker is laid out"), Kicker && Kicker->GetCachedWidget().IsValid()))
				{
					const FGeometry KickerGeometry = Kicker->GetCachedWidget()->GetPaintSpaceGeometry();
					const FGeometry BrandGeometry = Brand->GetCachedWidget()->GetPaintSpaceGeometry();
					TestTrue(Prefix + TEXT("the kicker is no wider than the wordmark"),
						KickerGeometry.GetAbsoluteSize().X <= BrandWidth + 0.5);
					TestTrue(Prefix + TEXT("the kicker sits over the wordmark"),
						KickerGeometry.GetAbsolutePosition().Y + KickerGeometry.GetAbsoluteSize().Y <=
							BrandGeometry.GetAbsolutePosition().Y + 0.5);
				}
			}
			// The narrow case must shrink the action row as a unit. A button fitting its own
			// label again would make a long action smaller than its neighbours.
			const UHorizontalBox* Actions = Find<UHorizontalBox>(*Screen, TEXT("PreWorldActionButtons"));
			if (TestNotNull(Prefix + TEXT("the roster action row exists"), Actions))
			{
				const FGeometry& Row = Actions->GetCachedWidget()->GetPaintSpaceGeometry();
				for (const UWidget* Child : Actions->GetAllChildren())
				{
					const UAcUiButton* Button = Cast<UAcUiButton>(Child);
					if (Button && Button->IsVisible())
					{
						const UTextBlock* Label = Button->GetLabelText();
						if (TestTrue(Prefix + Button->GetName() + TEXT(" has a rendered label"),
							Label && Label->GetCachedWidget().IsValid()))
						{
							TestEqual(Prefix + Button->GetName() + TEXT(" uses the row scale"),
								Label->GetCachedWidget()->GetPaintSpaceGeometry().Scale, Row.Scale, 0.001f);
						}
					}
				}
			}
			Click(*Screen, TEXT("PreWorldDelete"));
		}});
		Steps.Add({Prefix + TEXT("the prompt cancelled"), [&]() { Click(*Screen, TEXT("PreWorldCancelDelete")); }});
		Steps.Add({Prefix + TEXT("the creator opens on Heritage"), [&]() { OpenCreation(Model); }});
		Steps.Add({Prefix + TEXT("Profession"), [&]() { Click(*Screen, PageButtons[1]); }});
		Steps.Add({Prefix + TEXT("Skills"), [&]() { Click(*Screen, PageButtons[2]); }});
		Steps.Add({Prefix + TEXT("a skill's detail"), [&]() { Click(*Screen, TEXT("CreationSkill3")); }});
		Steps.Add({Prefix + TEXT("another skill's detail"), [&]() { Click(*Screen, TEXT("CreationSkill2")); }});
		Steps.Add({Prefix + TEXT("Appearance"), [&]() { Click(*Screen, PageButtons[3]); }});
		Steps.Add({Prefix + TEXT("Town"), [&]() { Click(*Screen, PageButtons[4]); }});
		Steps.Add({Prefix + TEXT("Summary, with its note"), [&]() { Click(*Screen, PageButtons[5]); }});
		Steps.Add({Prefix + TEXT("Heritage with its lore"), [&]()
		{
			Click(*Screen, PageButtons[0]);
			FAcPreWorldScreenTestAccess::ShowLore(*Screen, TEXT("Gharu'ndim"), ReferenceLore, {ReferenceLore});
		}});
		Steps.Add({Prefix + TEXT("back to character select"), [&]() { PublishRoster(Model); }});
		AcUiSettleTests::CheckSteps(*this, *Screen, [&]()
		{
			Pixels.Reset();
			Painter.Paint(Viewport, Pixels);
		}, Steps);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
