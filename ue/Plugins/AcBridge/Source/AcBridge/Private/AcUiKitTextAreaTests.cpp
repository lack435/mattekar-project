#include "Kit/AcUiTextArea.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcUiFocusPolicy.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"

#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"

#include "AcUiSlateTestHost.h"

// ADR 0046 P3 kit: UAcUiTextArea, hosted in a registered virtual window (no OS window) and typed
// into through Slate's own routing, as the text field tests do.

// Focus in the area is text entry for the game's input rules, and Enter inserts a new line there
// instead of handing the keyboard back. It paints from the theme, and a contrast change while it
// holds the keyboard repaints it from the widget's own style.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitTextAreaTextEntryTest,
	"Mattekar.UI.Kit.TextArea.IsTextEntryAndEnterIsNewline",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitTextAreaTextEntryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the text entry checks are skipped"));
		return true;
	}
	const TOptional<bool> PriorOverride = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetHighContrastOverride(PriorOverride); };
	UAcUiTextArea* Area = NewObject<UAcUiTextArea>(GetTransientPackage(),
		MakeUniqueObjectName(GetTransientPackage(), UAcUiTextArea::StaticClass(), FName(TEXT("KitTestNotes"))));
	const TSharedRef<SWidget> Built = Area->TakeWidget();
	ON_SCOPE_EXIT { Area->ReleaseSlateResources(true); };
	TestTrue(TEXT("the area's widget is still the engine's multi-line box"),
		Built->GetType() == FName(TEXT("SMultiLineEditableTextBox")));
	TestTrue(TEXT("it wraps by default"), Area->GetAutoWrapText());
	FAcUiSlateTestHost Host(Built, FVector2D(400.0, 200.0));

	Area->SetKeyboardFocus();
	FAcUiSlateTestHost::Type(TEXT("Drudges"));
	const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetKeyboardFocusedWidget();
	TestTrue(TEXT("focus in the area is text entry"), Focused.IsValid() && AcUiFocusPolicy::IsTextEntryWidget(*Focused));
	FAcUiSlateTestHost::PressEnter();
	FAcUiSlateTestHost::Type(TEXT("north"));
	const FString Text = Area->GetText().ToString();
	TestTrue(FString::Printf(TEXT("Enter inserts a new line (%s)"), *Text.ReplaceCharWithEscapedChar()),
		Text.StartsWith(TEXT("Drudges")) && Text.EndsWith(TEXT("north")) && Text.Contains(TEXT("\n")));
	TestTrue(TEXT("and leaves the keyboard in the area"), Area->HasKeyboardFocus());

	const TSharedRef<const FAcUiResolvedTheme> Theme = AcUiTheme::GetShared();
	const TSharedRef<SMultiLineEditableTextBox> Box = StaticCastSharedRef<SMultiLineEditableTextBox>(Built);
	const bool bStart = AcUiPresentation::IsHighContrast();
	for (const bool bHighContrast : {!bStart, bStart})
	{
		AcUiPresentation::SetHighContrastOverride(bHighContrast);
		if (const TSharedPtr<SWidget> FocusedNow = FSlateApplication::Get().GetKeyboardFocusedWidget())
		{
			// The focused text ticks (it syncs its text style from the box's style) and lays out.
			FocusedNow->Tick(FocusedNow->GetCachedGeometry(), FSlateApplication::Get().GetCurrentTime(), 0.016f);
		}
		Host.Prepass();
		const FString Variant = bHighContrast ? TEXT("high contrast") : TEXT("normal");
		TestEqual(Variant + TEXT(": the area is control.fieldFill"),
			Area->WidgetStyle.BackgroundImageNormal.TintColor.GetSpecifiedColor(),
			Theme->Get(TEXT("control.fieldFill"), bHighContrast));
		TestEqual(Variant + TEXT(": its focused edge is color.accent"),
			Area->WidgetStyle.BackgroundImageFocused.OutlineSettings.Color.GetSpecifiedColor(),
			Theme->Get(TEXT("color.accent"), bHighContrast));
		TestTrue(Variant + TEXT(": the box draws the widget's own focused brush"),
			Box->GetBorderImage() == &Area->WidgetStyle.BackgroundImageFocused);
		TestTrue(Variant + TEXT(": the typed text is untouched"), Area->GetText().ToString() == Text);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
