#include "Kit/AcUiCurrency.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcUiPresentation.h"
#include "Kit/AcUiKitMetrics.h"

#include "Engine/Texture2D.h"
#include "Layout/Children.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

// ADR 0046 P3 kit: UAcUiCurrency, an amount of money with its currency's icon.

// An amount reads grouped, its sign kept; the icon follows it at 16 units whatever the Text Scale, and
// with no icon a muted unit label reads instead. The tone colours the number and survives a repaint.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitCurrencyGroupsAndIconTest,
	"Mattekar.UI.Kit.Currency.GroupsAndIcon",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitCurrencyGroupsAndIconTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorScale); };
	AcUiPresentation::SetTextScaleOverride(1.0f);
	TestEqual(TEXT("a large amount is grouped"), UAcUiCurrency::FormatAmount(1234567).ToString(), FString(TEXT("1,234,567")));
	TestEqual(TEXT("a debt keeps its sign"), UAcUiCurrency::FormatAmount(-2500).ToString(), FString(TEXT("-2,500")));
	UAcUiCurrency* Currency = NewObject<UAcUiCurrency>(GetTransientPackage(),
		MakeUniqueObjectName(GetTransientPackage(), UAcUiCurrency::StaticClass(), TEXT("KitTestCurrency")));
	Currency->SetAmount(1234567);
	Currency->SetUnitLabel(FText::FromString(TEXT("pyreals")));
	Currency->SetCurrencyName(FText::FromString(TEXT("Pyreals")));
	const TSharedRef<SWidget> Slate = Currency->TakeWidget();
	ON_SCOPE_EXIT { Currency->ReleaseSlateResources(true); };
	TestEqual(TEXT("it shows the grouped amount"), Currency->GetAmountText().ToString(), FString(TEXT("1,234,567")));
	TestTrue(TEXT("with no icon, its unit label"), Currency->GetIcon() == nullptr && Currency->IsShowingUnitLabel());
	TestTrue(TEXT("it takes no clicks"), Currency->GetVisibility() == ESlateVisibility::HitTestInvisible);

	UTexture2D* Icon = NewObject<UTexture2D>(GetTransientPackage());
	Currency->SetIcon(Icon);
	TestTrue(TEXT("with an icon, the icon instead"), Currency->GetIcon() == Icon && !Currency->IsShowingUnitLabel());
	FChildren* Children = Slate->GetChildren();
	if (!TestTrue(TEXT("amount, icon, unit"), Children != nullptr && Children->Num() == 3))
	{
		return false;
	}
	const TSharedRef<SWidget> IconBox = Children->GetChildAt(1);
	const TSharedRef<SWidget> Amount = Children->GetChildAt(0);
	Slate->SlatePrepass(1.0f);
	const float AmountHeight = static_cast<float>(Amount->GetDesiredSize().Y);
	const float Side = AcUiKitMetrics::CurrencyIconSize;
	TestTrue(TEXT("the icon is 16 units"), FVector2D(IconBox->GetDesiredSize()).Equals(FVector2D(Side, Side), 0.01) &&
		IconBox->GetVisibility() != EVisibility::Collapsed);
	TestEqual(TEXT("and the unit label is gone"), Children->GetChildAt(2)->GetVisibility(), EVisibility::Collapsed);

	Currency->SetTone(EAcUiTone::Warning);
	AcUiPresentation::SetTextScaleOverride(1.5f);
	Slate->SlatePrepass(1.0f);
	TestTrue(FString::Printf(TEXT("at Text Scale 1.5 the number grows (%.1f -> %.1f)"), AmountHeight,
		Amount->GetDesiredSize().Y), Amount->GetDesiredSize().Y > AmountHeight + 1.0);
	TestTrue(TEXT("the icon does not"), FVector2D(IconBox->GetDesiredSize()).Equals(FVector2D(Side, Side), 0.01));
	TestTrue(TEXT("and the repaint keeps the tone and the amount"), Currency->GetTone() == EAcUiTone::Warning &&
		Currency->GetAmountText().ToString() == TEXT("1,234,567"));
	Currency->SetIcon(nullptr);
	TestTrue(TEXT("an icon taken away brings the unit back"), Currency->IsShowingUnitLabel() &&
		IconBox->GetVisibility() == EVisibility::Collapsed);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
