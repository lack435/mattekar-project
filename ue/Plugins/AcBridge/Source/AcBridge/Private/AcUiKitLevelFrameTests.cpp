#include "Kit/AcUiLevelFrame.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcUiPresentation.h"
#include "Kit/AcUiKitMetrics.h"

#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

// ADR 0046 kit: UAcUiLevelFrame, a level in retail's framed box.

// Unknown (0) collapses the frame and a level shows it, grouped; Regular is wider than Compact, neither
// narrower than its minimum, so a one-digit level frames as a three-digit one does; Text Scale grows the
// number and a repaint keeps the level.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitLevelFrameShowsLevelTest,
	"Mattekar.UI.Kit.LevelFrame.ShowsLevel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitLevelFrameShowsLevelTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorScale); };
	AcUiPresentation::SetTextScaleOverride(1.0f);
	TestEqual(TEXT("a high level is grouped"), UAcUiLevelFrame::FormatLevel(1250).ToString(), FString(TEXT("1,250")));
	UAcUiLevelFrame* Frame = NewObject<UAcUiLevelFrame>(GetTransientPackage(),
		MakeUniqueObjectName(GetTransientPackage(), UAcUiLevelFrame::StaticClass(), TEXT("KitTestLevelFrame")));
	const TSharedRef<SWidget> Slate = Frame->TakeWidget();
	ON_SCOPE_EXIT { Frame->ReleaseSlateResources(true); };
	TestFalse(TEXT("an unknown level shows nothing"), Frame->IsShowingLevel());
	TestEqual(TEXT("and collapses the frame"), Slate->GetVisibility(), EVisibility::Collapsed);

	Frame->SetLevel(7);
	TestTrue(TEXT("a level shows"), Frame->IsShowingLevel() && Slate->GetVisibility() != EVisibility::Collapsed);
	TestTrue(TEXT("and takes no clicks"), Frame->GetVisibility() == ESlateVisibility::HitTestInvisible);
	Slate->SlatePrepass(1.0f);
	const FVector2D Regular = FVector2D(Slate->GetDesiredSize());
	TestTrue(FString::Printf(TEXT("a one-digit level keeps the regular minimum width (%.1f)"), Regular.X),
		Regular.X >= AcUiKitMetrics::LevelFrameMinWidth - 0.01);

	Frame->SetFrameSize(EAcUiLevelFrameSize::Compact);
	Slate->SlatePrepass(1.0f);
	const FVector2D Compact = FVector2D(Slate->GetDesiredSize());
	TestTrue(FString::Printf(TEXT("Compact is smaller (%.1f x %.1f under %.1f x %.1f)"), Compact.X, Compact.Y, Regular.X,
		Regular.Y), Compact.X < Regular.X && Compact.Y < Regular.Y);
	TestTrue(TEXT("and keeps its own minimum"), Compact.X >= AcUiKitMetrics::LevelFrameCompactMinWidth - 0.01);

	// Large, a page's header, is bigger than Regular, and a longer caption still fits whole.
	Frame->SetFrameSize(EAcUiLevelFrameSize::Large);
	Frame->SetCaption(FText::FromString(TEXT("Character level")));
	Slate->SlatePrepass(1.0f);
	const FVector2D Large = FVector2D(Slate->GetDesiredSize());
	TestTrue(FString::Printf(TEXT("Large is bigger (%.1f x %.1f over %.1f x %.1f)"), Large.X, Large.Y, Regular.X,
		Regular.Y), Large.X > Regular.X && Large.Y > Regular.Y);
	TestTrue(TEXT("and keeps its own minimum"), Large.X >= AcUiKitMetrics::LevelFrameLargeMinWidth - 0.01);
	// Its number shrinks as its digits grow, in a line kept at the tallest's height: a level-up never resizes it.
	for (const int32 Level : {275, 1250, 7})
	{
		Frame->SetLevel(Level);
		Slate->SlatePrepass(1.0f);
		TestTrue(FString::Printf(TEXT("Large at level %d keeps its height (%.1f, %.1f at 7)"), Level,
			Slate->GetDesiredSize().Y, Large.Y), FMath::IsNearlyEqual(Slate->GetDesiredSize().Y, Large.Y, 0.5));
	}
	Frame->SetCaption(FText::GetEmpty());
	Frame->SetFrameSize(EAcUiLevelFrameSize::Compact);

	Frame->SetLevel(275);
	AcUiPresentation::SetTextScaleOverride(1.5f);
	Slate->SlatePrepass(1.0f);
	TestTrue(FString::Printf(TEXT("at Text Scale 1.5 it grows (%.1f -> %.1f tall)"), Compact.Y, Slate->GetDesiredSize().Y),
		Slate->GetDesiredSize().Y > Compact.Y + 1.0);
	TestEqual(TEXT("and the repaint keeps the level"), Frame->GetLevel(), 275);

	const float KnownWidth = static_cast<float>(Slate->GetDesiredSize().X);
	Frame->SetUnknown();
	Slate->SlatePrepass(1.0f);
	TestTrue(TEXT("unknown, it shows ???"), Frame->IsUnknown() && Frame->IsShowingLevel() &&
		Slate->GetVisibility() != EVisibility::Collapsed && Frame->GetLevel() == 0);
	TestTrue(FString::Printf(TEXT("at its minimum width or near the known one's (%.1f, %.1f)"), Slate->GetDesiredSize().X,
		KnownWidth), FMath::Abs(Slate->GetDesiredSize().X - KnownWidth) < 12.0);
	Frame->SetLevel(12);
	TestTrue(TEXT("a level replaces it"), !Frame->IsUnknown() && Frame->GetLevel() == 12);
	Frame->SetUnknown();
	Frame->SetLevel(0);
	TestEqual(TEXT("cleared, it collapses again"), Slate->GetVisibility(), EVisibility::Collapsed);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
