#include "AcChat.h"
#include "AcHudLayoutTestViewport.h"
#include "AcServerDialogWidget.h"
#include "AcSettingsModel.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "AcUiThemeFonts.h"
#include "AcUiThemeLegibility.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiRichTooltip.h"
#include "Kit/AcUiSkinBorder.h"
#include "Kit/AcUiSkinPanel.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextField.h"
#include "MattekarPlayerSettings.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/ScrollBox.h"
#include "Components/TextBlock.h"
#include "Dom/JsonObject.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"
#include "Widgets/SWidget.h"
#include "Widgets/Text/STextBlock.h"

#if WITH_DEV_AUTOMATION_TESTS

// Themes are available to every player; the saved choice applies without a feature switch.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemePlayerChoiceTest,
	"Mattekar.UI.Theme.PlayerChoice",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemePlayerChoiceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	IConsoleVariable* Forced = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.Style"));
	if (!TestNotNull(TEXT("the developer capture override exists"), Forced))
	{
		return false;
	}
	UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	const int32 SavedForced = Forced->GetInt();
	const EAcUiStyle SavedStyle = Settings->GetUiStyle();
	const TOptional<EAcUiStyle> SavedOverride = AcUiPresentation::GetUiStyleOverride();
	ON_SCOPE_EXIT
	{
		const AcUiPresentation::FSnapshot Previous = AcUiPresentation::Capture();
		Settings->SetUiStyle(SavedStyle);
		AcUiPresentation::SetUiStyleOverride(SavedOverride);
		Forced->Set(SavedForced, ECVF_SetByConsole);
		AcUiPresentation::RefreshIfChanged(Previous);
	};
	Forced->Set(-1, ECVF_SetByConsole);
	AcUiPresentation::SetUiStyleOverride(TOptional<EAcUiStyle>());
	// In memory only: the saved settings file is never written.
	Settings->SetUiStyle(EAcUiStyle::Classic);
	TestEqual(TEXT("the player's Classic choice is available"), AcUiTheme::GetStyle(), EAcUiStyle::Classic);
	Settings->SetUiStyle(EAcUiStyle::Mattekar);
	TestEqual(TEXT("the player's Mattekar choice is available"), AcUiTheme::GetStyle(), EAcUiStyle::Mattekar);
	// #8689: a saved ACUI (3), from any build, applies on every channel; Settings reads and validates it unchanged.
	Settings->SetUiStyle(EAcUiStyle::Acui);
	TestEqual(TEXT("the player's ACUI choice is available"), AcUiTheme::GetStyle(), EAcUiStyle::Acui);
	FMattekarLocalSettingsValues Values = FMattekarLocalSettingsValues::FromSettings(*Settings);
	Values.Validate();
	TestEqual(TEXT("Settings reads and validates a saved ACUI unchanged"), Values.UiStyle, EAcUiStyle::Acui);
	Settings->SetUiStyle(EAcUiStyle::Mattekar);
	Forced->Set(3, ECVF_SetByConsole);
	TestEqual(TEXT("the capture switch forces ACUI"), AcUiTheme::GetStyle(), EAcUiStyle::Acui);
	return true;
}

// The hold every automation test runs under: a run of tests repaints once at its start and once after it, a test that
// leaves another theme hands the default on, and the developer's theme comes back.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeTestHoldTest,
	"Mattekar.UI.Theme.TestHold",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeTestHoldTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	// This test's own hold ends here, and starts again with the developer's theme under it.
	AcUiPresentation::ReleaseTestThemeHold();
	const EAcUiStyle Developers = Settings->GetUiStyle();
	ON_SCOPE_EXIT
	{
		AcUiPresentation::ReleaseTestThemeHold();
		const AcUiPresentation::FSnapshot Previous = AcUiPresentation::Capture();
		Settings->SetUiStyle(Developers);
		AcUiPresentation::RefreshIfChanged(Previous);
		AcUiPresentation::HoldThemeForTest();
	};
	// In memory only: the saved settings file is never written.
	AcUiPresentation::ApplyPlayerSettings([Settings]() { Settings->SetUiStyle(EAcUiStyle::Classic); });

	AcUiPresentation::HoldThemeForTest();
	TestEqual(TEXT("the first test starts on the default theme"), AcUiTheme::GetStyle(), EAcUiStyle::Mattekar);
	const TSharedRef<const FAcUiResolvedTheme> Held = AcUiTheme::GetShared();
	AcUiPresentation::HoldThemeForTest();
	TestTrue(TEXT("the next one loads and repaints nothing"), Held == AcUiTheme::GetShared());

	AcUiPresentation::ApplyPlayerSettings([Settings]() { Settings->SetUiStyle(EAcUiStyle::Acui); });
	AcUiPresentation::HoldThemeForTest();
	TestEqual(TEXT("a test that leaves its own theme hands the default on"), AcUiTheme::GetStyle(), EAcUiStyle::Mattekar);

	AcUiPresentation::ReleaseTestThemeHold();
	TestEqual(TEXT("the developer's theme is back after the run"), Settings->GetUiStyle(), EAcUiStyle::Classic);
	TestTrue(TEXT("and painted"), AcUiTheme::Get().Get(TEXT("color.accent"), false) !=
		Held->Get(TEXT("color.accent"), false));
	return true;
}

// #8689: theme.acui.json loads whole (no rejected value, its face Quattrocento in every slot, its `skin` and `grounds`
// keys read as no colour), each Background Color changes the ground, and every ground passes the legibility rules in
// both variants.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeAcuiLoadTest,
	"Mattekar.UI.Theme.Acui.Load",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeAcuiLoadTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	const EAcUiGround SavedGround = Settings->GetAcuiGround();
	ON_SCOPE_EXIT { Settings->SetAcuiGround(SavedGround); };
	const TSharedRef<const FAcUiResolvedTheme> Mattekar = AcUiTheme::LoadFromDisk(EAcUiStyle::Mattekar);
	TArray<FLinearColor> Panels;
	for (int32 Index = 0; Index < AcUiTheme::GroundCount; ++Index)
	{
		const EAcUiGround Ground = static_cast<EAcUiGround>(Index);
		// In memory only: the saved settings file is never written.
		Settings->SetAcuiGround(Ground);
		const TSharedRef<const FAcUiResolvedTheme> Acui = AcUiTheme::LoadFromDisk(EAcUiStyle::Acui);
		const FString Label = AcUiTheme::GroundKey(Ground);
		TestEqual(FString::Printf(TEXT("%s: no rejected value"), *Label), Acui->Rejected.Num(), 0);
		TestEqual(FString::Printf(TEXT("%s: the display face"), *Label), Acui->Refs.Face.Display, FString(TEXT("quattrocento")));
		TestEqual(FString::Printf(TEXT("%s: the prose face"), *Label), Acui->Refs.Face.Prose, FString(TEXT("quattrocento")));
		TestEqual(FString::Printf(TEXT("%s: the functional face"), *Label), Acui->Refs.Face.Functional,
			FString(TEXT("quattrocento")));
		TestNotEqual(FString::Printf(TEXT("%s: its own gold"), *Label), Acui->Get(TEXT("color.accent"), false),
			Mattekar->Get(TEXT("color.accent"), false));
		Panels.AddUnique(Acui->Get(TEXT("color.panel"), false));
		for (const AcUiThemeLegibility::FShortfall& Shortfall : AcUiThemeLegibility::Find(*Acui))
		{
			AddError(FString::Printf(TEXT("%s: %s"), *Label, *AcUiThemeLegibility::Describe(Shortfall)));
		}
	}
	TestEqual(TEXT("each Background Color is its own ground"), Panels.Num(), AcUiTheme::GroundCount);
	return true;
}

// #8689: picking a ground lays its partial theme over the document's groups and drops `grounds`; a ground the document
// lacks leaves the rest unchanged.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeApplyGroundTest,
	"Mattekar.UI.Theme.Acui.ApplyGround",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeApplyGroundTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Document = TEXT("{\"schema\":\"mattekar.ui.theme\",\"version\":13,\"skin\":\"acui\","
		"\"color\":{\"panel\":\"#111111\",\"text\":\"#eeeeee\"},"
		"\"grounds\":{\"moss\":{\"color\":{\"panel\":\"#101610\"},\"control\":{\"trackFill\":\"#0b0f0b\"}}}}");
	const auto Parse = [](const FString& Json)
	{
		TSharedPtr<FJsonObject> Root;
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root);
		return Root;
	};
	const TSharedPtr<FJsonObject> Moss = Parse(AcUiTheme::ApplyGround(Document, TEXT("moss")));
	if (!TestTrue(TEXT("still a JSON object"), Moss.IsValid()))
	{
		return false;
	}
	TestFalse(TEXT("grounds is dropped"), Moss->HasField(TEXT("grounds")));
	TestEqual(TEXT("the skin key is kept"), Moss->GetStringField(TEXT("skin")), FString(TEXT("acui")));
	const TSharedPtr<FJsonObject> Color = Moss->GetObjectField(TEXT("color"));
	TestEqual(TEXT("the ground's panel wins"), Color->GetStringField(TEXT("panel")), FString(TEXT("#101610")));
	TestEqual(TEXT("the document's other fields stay"), Color->GetStringField(TEXT("text")), FString(TEXT("#eeeeee")));
	TestEqual(TEXT("a group only the ground has is added"),
		Moss->GetObjectField(TEXT("control"))->GetStringField(TEXT("trackFill")), FString(TEXT("#0b0f0b")));

	AddExpectedError(TEXT("no ground 'violetDusk'"), EAutomationExpectedErrorFlags::Contains, 1);
	const TSharedPtr<FJsonObject> Missing = Parse(AcUiTheme::ApplyGround(Document, TEXT("violetDusk")));
	TestTrue(TEXT("an unknown ground still parses"), Missing.IsValid());
	if (Missing.IsValid())
	{
		TestFalse(TEXT("without grounds"), Missing->HasField(TEXT("grounds")));
		TestEqual(TEXT("and its own panel"), Missing->GetObjectField(TEXT("color"))->GetStringField(TEXT("panel")),
			FString(TEXT("#111111")));
	}
	return true;
}

// #8689: ACUI's `text` and `size` tokens drive its type scale, drop shadows and control sizes under ACUI only;
// Shell keeps its full-screen scale, and Mattekar and Classic leave every override unset.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemeAcuiTypeScaleAndSizesTest,
	"Mattekar.UI.Theme.Acui.TypeScaleAndSizes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemeAcuiTypeScaleAndSizesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<const FAcUiResolvedTheme> Mattekar = AcUiTheme::LoadFromDisk(EAcUiStyle::Mattekar);
	const TSharedRef<const FAcUiResolvedTheme> Classic = AcUiTheme::LoadFromDisk(EAcUiStyle::Classic);
	const TSharedRef<const FAcUiResolvedTheme> Acui = AcUiTheme::LoadFromDisk(EAcUiStyle::Acui);

	TestEqual(TEXT("Mattekar leaves text.body unset"), Mattekar->Refs.Text.Body.Size, 0.0f);
	TestEqual(TEXT("Mattekar leaves size.buttonHeight unset"), Mattekar->Refs.Size.ButtonHeight, 0.0f);
	TestEqual(TEXT("Classic leaves text.body unset"), Classic->Refs.Text.Body.Size, 0.0f);
	TestEqual(TEXT("Classic leaves size.buttonHeight unset"), Classic->Refs.Size.ButtonHeight, 0.0f);

	TestEqual(TEXT("ACUI rejects nothing"), Acui->Rejected.Num(), 0);
	TestEqual(TEXT("ACUI body size (15 px)"), Acui->Refs.Text.Body.Size, 11.25f, 0.001f);
	TestEqual(TEXT("ACUI caption size (13 px)"), Acui->Refs.Text.Caption.Size, 9.75f, 0.001f);
	TestEqual(TEXT("ACUI heading size (18 px)"), Acui->Refs.Text.Heading.Size, 13.5f, 0.001f);
	TestEqual(TEXT("ACUI windowTitle size (17 px)"), Acui->Refs.Text.WindowTitle.Size, 12.75f, 0.001f);
	TestEqual(TEXT("ACUI tab size (18 px)"), Acui->Refs.Text.Tab.Size, 13.5f, 0.001f);
	TestEqual(TEXT("ACUI button size (15 px)"), Acui->Refs.Text.Button.Size, 11.25f, 0.001f);
	TestEqual(TEXT("ACUI badge size (12 px)"), Acui->Refs.Text.Badge.Size, 9.0f, 0.001f);
	TestEqual(TEXT("ACUI buttonHeight"), Acui->Refs.Size.ButtonHeight, 32.0f, 0.001f);
	TestEqual(TEXT("ACUI buttonMinWidth"), Acui->Refs.Size.ButtonMinWidth, 96.0f, 0.001f);
	TestEqual(TEXT("ACUI buttonPaddingX"), Acui->Refs.Size.ButtonPaddingX, 16.0f, 0.001f);
	TestEqual(TEXT("ACUI buttonGap"), Acui->Refs.Size.ButtonGap, 12.0f, 0.001f);
	TestEqual(TEXT("ACUI buttonLowHeight"), Acui->Refs.Size.ButtonLowHeight, 24.0f, 0.001f);
	TestEqual(TEXT("ACUI tabHeight"), Acui->Refs.Size.TabHeight, 34.0f, 0.001f);
	TestEqual(TEXT("ACUI titleBarHeight"), Acui->Refs.Size.TitleBarHeight, 40.0f, 0.001f);

	const TSharedRef<const FAcUiResolvedTheme> SavedTheme = AcUiTheme::GetShared();
	const TOptional<float> SavedTextScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetTextScaleOverride(SavedTextScale);
		AcUiTheme::Apply(SavedTheme);
	};
	AcUiPresentation::SetTextScaleOverride(1.0f);
	AcUiTheme::Apply(Acui);

	const FSlateFontInfo HudBody = AcTextStyle::Font(AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Hud);
	const FSlateFontInfo SettingsBody = AcTextStyle::Font(AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Settings);
	const FSlateFontInfo ShellBody = AcTextStyle::Font(AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Shell);
	const FSlateFontInfo WindowTitle = AcTextStyle::Font(AcTextStyle::EAcTextRole::WindowTitle, AcTextStyle::EAcTextSurface::Hud);
	const FSlateFontInfo TabFont = AcTextStyle::Font(AcTextStyle::EAcTextRole::Tab, AcTextStyle::EAcTextSurface::Hud);
	TestEqual(TEXT("ACUI HUD body font points"), HudBody.Size, 11.25f, 0.01f);
	TestEqual(TEXT("ACUI HUD body letter spacing"), HudBody.LetterSpacing, 15);
	TestEqual(TEXT("ACUI Settings body matches HUD"), SettingsBody.Size, 11.25f, 0.01f);
	TestEqual(TEXT("Shell keeps its 16 pt body"), ShellBody.Size, 16.0f, 0.01f);
	TestEqual(TEXT("ACUI windowTitle points"), WindowTitle.Size, 12.75f, 0.01f);
	TestEqual(TEXT("ACUI windowTitle Bold"), WindowTitle.TypefaceFontName, FName(TEXT("Bold")));
	TestEqual(TEXT("ACUI tab Bold"), TabFont.TypefaceFontName, FName(TEXT("Bold")));
	TestEqual(TEXT("ACUI buttonGap helper"), AcUiKitStyle::ButtonGap(), 12.0f, 0.01f);
	TestEqual(TEXT("ACUI buttonTextGap helper"), AcUiKitStyle::ButtonTextGap(), 16.0f, 0.01f);

	UAcUiButton* PrimaryButton = NewObject<UAcUiButton>(GetTransientPackage());
	PrimaryButton->SetRole(EAcUiButtonRole::Primary);
	PrimaryButton->SetLabel(FText::FromString(TEXT("OK")));
	const TSharedRef<SWidget> PrimarySlate = PrimaryButton->TakeWidget();
	PrimarySlate->SlatePrepass(1.0f);
	const FVector2D PrimarySize = PrimarySlate->GetDesiredSize();
	TestTrue(FString::Printf(TEXT("ACUI primary button min width >= 96 (got %.1f)"), PrimarySize.X), PrimarySize.X >= 96.0);
	TestTrue(FString::Printf(TEXT("ACUI primary button height >= 32 (got %.1f)"), PrimarySize.Y), PrimarySize.Y >= 32.0);
	if (UTextBlock* ButtonLabel = PrimaryButton->GetLabelText())
	{
		TestEqual(TEXT("ACUI button label shadow offset"), ButtonLabel->GetShadowOffset(), FVector2D(1.0, 1.0));
		TestTrue(TEXT("ACUI button label carries visible drop shadow"), ButtonLabel->GetShadowColorAndOpacity().A > 0.5f);
	}

	UAcUiButton* LowButton = NewObject<UAcUiButton>(GetTransientPackage());
	LowButton->SetRole(EAcUiButtonRole::Secondary);
	LowButton->SetLow(true);
	LowButton->SetLabel(FText::FromString(TEXT("W")));
	const TSharedRef<SWidget> LowSlate = LowButton->TakeWidget();
	LowSlate->SlatePrepass(1.0f);
	const FVector2D LowSize = LowSlate->GetDesiredSize();
	TestTrue(FString::Printf(TEXT("ACUI low button has no 96 floor (got %.1f)"), LowSize.X), LowSize.X < 96.0);
	TestTrue(FString::Printf(TEXT("ACUI low button height >= 24 (got %.1f)"), LowSize.Y), LowSize.Y >= 24.0);

	UAcUiTabStrip* TabStrip = NewObject<UAcUiTabStrip>(GetTransientPackage());
	TabStrip->SetLabels({FText::FromString(TEXT("Attributes")), FText::FromString(TEXT("Skills"))});
	const TSharedRef<SWidget> TabSlate = TabStrip->TakeWidget();
	TabSlate->SlatePrepass(1.0f);
	TestTrue(FString::Printf(TEXT("ACUI page tab height >= 34 (got %.1f)"), TabSlate->GetDesiredSize().Y),
		TabSlate->GetDesiredSize().Y >= 34.0);

	UAcUiTextField* TextField = NewObject<UAcUiTextField>(GetTransientPackage());
	TextField->SetPlaceholder(FText::FromString(TEXT("Search")));
	const TSharedRef<SWidget> FieldSlate = TextField->TakeWidget();
	FieldSlate->SlatePrepass(1.0f);
	TestTrue(FString::Printf(TEXT("ACUI text field height >= 32 (got %.1f)"), FieldSlate->GetDesiredSize().Y),
		FieldSlate->GetDesiredSize().Y >= 32.0);

	// Titlebar glyph control stays 24x24 when titleBarHeight is set even if no skin draws it.
	const TSharedRef<const FAcUiResolvedTheme> SkinlessSized = AcUiTheme::Resolve(
		TEXT("{\"schema\":\"mattekar.ui.theme\",\"version\":14,\"size\":{\"titleBarHeight\":40}}"),
		FString(), TEXT("skinless-sized.json"));
	AcUiTheme::Apply(SkinlessSized);
	UAcUiButton* TitleBarGlyph = NewObject<UAcUiButton>(GetTransientPackage());
	TitleBarGlyph->SetRole(EAcUiButtonRole::Icon);
	TitleBarGlyph->SetTitleBarControl(true);
	TitleBarGlyph->SetLabel(FText::FromString(TEXT("x")));
	const TSharedRef<SWidget> GlyphSlate = TitleBarGlyph->TakeWidget();
	GlyphSlate->SlatePrepass(1.0f);
	TestFalse(TEXT("skinless theme does not skin-draw titlebar glyph"), TitleBarGlyph->IsSkinDrawn());
	TestEqual(TEXT("themed titlebar glyph stays 24 wide without skin"), static_cast<float>(GlyphSlate->GetDesiredSize().X), 24.0f, 0.5f);
	TestEqual(TEXT("themed titlebar glyph stays 24 high without skin"), static_cast<float>(GlyphSlate->GetDesiredSize().Y), 24.0f, 0.5f);
	AcUiTheme::Apply(Acui);

	// Dropdown closed box and row sizing follow live theme changes.
	UAcUiDropdown* Dropdown = NewObject<UAcUiDropdown>(GetTransientPackage());
	Dropdown->SetOptions({{FName(TEXT("all")), FText::FromString(TEXT("All"))},
		{FName(TEXT("weapons")), FText::FromString(TEXT("Weapons"))}});
	const TSharedRef<SWidget> DropdownSlate = Dropdown->TakeWidget();
	DropdownSlate->SlatePrepass(1.0f);
	const double AcuiDropdownHeight = DropdownSlate->GetDesiredSize().Y;
	TestTrue(FString::Printf(TEXT("ACUI dropdown height >= 32 (got %.1f)"), AcuiDropdownHeight),
		AcuiDropdownHeight >= 32.0);

	// Switching back to Mattekar restores built-in gap, clears shadow colour, preserves UTextBlock's (1,1) offset,
	// and updates dropdown sizing live.
	AcUiTheme::Apply(Mattekar);
	TestEqual(TEXT("Mattekar restores 8 px buttonGap"), AcUiKitStyle::ButtonGap(), 8.0f, 0.01f);
	if (UTextBlock* ButtonLabel = PrimaryButton->GetLabelText())
	{
		TestEqual(TEXT("Mattekar clears shadow alpha"), ButtonLabel->GetShadowColorAndOpacity().A, 0.0f, 0.001f);
		TestEqual(TEXT("Mattekar preserves UTextBlock default shadow offset"), ButtonLabel->GetShadowOffset(), FVector2D(1.0, 1.0));
	}
	DropdownSlate->SlatePrepass(1.0f);
	TestTrue(FString::Printf(TEXT("Mattekar dropdown height drops below ACUI (%.1f < %.1f)"),
		DropdownSlate->GetDesiredSize().Y, AcuiDropdownHeight),
		DropdownSlate->GetDesiredSize().Y < AcuiDropdownHeight);

	PrimaryButton->ReleaseSlateResources(true);
	LowButton->ReleaseSlateResources(true);
	TabStrip->ReleaseSlateResources(true);
	TextField->ReleaseSlateResources(true);
	TitleBarGlyph->ReleaseSlateResources(true);
	Dropdown->ReleaseSlateResources(true);
	return true;
}

// #8689: PR B fixes under ACUI (plain & rich tooltips, disabled ink contrast, ServerDialog skin panel,
// and green dropdown skin family) with Mattekar behaviour preserved.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiAcuiPolishFixesTest,
	"Mattekar.UI.Theme.Acui.TooltipDisabledDialogAndGreenDropdown",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiAcuiPolishFixesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<const FAcUiResolvedTheme> Mattekar = AcUiTheme::LoadFromDisk(EAcUiStyle::Mattekar);
	const TSharedRef<const FAcUiResolvedTheme> Acui = AcUiTheme::LoadFromDisk(EAcUiStyle::Acui);
	const TSharedRef<const FAcUiResolvedTheme> SavedTheme = AcUiTheme::GetShared();
	const TOptional<float> SavedTextScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetTextScaleOverride(SavedTextScale);
		AcUiTheme::Apply(SavedTheme);
	};
	AcUiPresentation::SetTextScaleOverride(1.0f);
	AcUiTheme::Apply(Acui);

	// #7: ACUI disabled label uses ink_disabled (#7D7A73) in normal contrast, TextMuted in high contrast.
	const AcUiKitStyle::FButtonPaint AcuiButton = AcUiKitStyle::ResolveButton(EAcUiButtonRole::Primary, false);
	TestEqual(TEXT("ACUI normal disabled label is ink_disabled #7D7A73"),
		AcuiButton.LabelDisabled.ToFColor(true), FColor(0x7D, 0x7A, 0x73, 0xFF));
	const AcUiKitStyle::FButtonPaint AcuiHcButton = AcUiKitStyle::ResolveButton(EAcUiButtonRole::Primary, true);
	TestEqual(TEXT("ACUI high-contrast disabled label keeps TextMuted"),
		AcuiHcButton.LabelDisabled.ToFColor(true),
		AcTextStyle::PaletteColor(AcTextStyle::EAcPaletteRole::TextMuted, true).ToFColor(true));

	// #8: ServerDialog plate is a UAcUiSkinPanel so ACUI draws frame_thin + stone ground.
	FHudLayoutTestViewport Viewport;
	UAcServerDialogWidget* Dialog = CreateWidget<UAcServerDialogWidget>(Viewport.World,
		UAcServerDialogWidget::StaticClass());
	TestNotNull(TEXT("ServerDialog created"), Dialog);
	if (Dialog)
	{
		Dialog->TakeWidget();
		UBorder* DialogPlate = Dialog->WidgetTree
			? Cast<UBorder>(Dialog->WidgetTree->FindWidget(TEXT("ServerDialogPlate"))) : nullptr;
		TestNotNull(TEXT("ServerDialogPlate exists"), DialogPlate);
		TestTrue(TEXT("ServerDialogPlate is UAcUiSkinPanel"), DialogPlate != nullptr && DialogPlate->IsA<UAcUiSkinPanel>());
		Dialog->ReleaseSlateResources(true);
	}

	// #9: Green dropdown family uses drop_green / drop_green_list / drop_green_row under ACUI.
	UAcUiDropdown* GreenDrop = NewObject<UAcUiDropdown>(GetTransientPackage());
	GreenDrop->SetSkinFamilies(FName(TEXT("drop_green")), FName(TEXT("drop_green_list")), FName(TEXT("drop_green_row")));
	GreenDrop->SetOptions({{FName(TEXT("all")), FText::FromString(TEXT("All"))},
		{FName(TEXT("weapons")), FText::FromString(TEXT("Weapons"))}});
	GreenDrop->TakeWidget();
	TestEqual(TEXT("green dropdown face family"), GreenDrop->GetSkinFaceFamily(), FName(TEXT("drop_green")));
	TestEqual(TEXT("green dropdown list family"), GreenDrop->GetSkinListFamily(), FName(TEXT("drop_green_list")));
	TestEqual(TEXT("green dropdown row family"), GreenDrop->GetSkinRowFamily(), FName(TEXT("drop_green_row")));
	TestTrue(TEXT("ACUI green dropdown list frame is skin-painted"), GreenDrop->IsListFrameSkinPainted());
	TestEqual(TEXT("ACUI green dropdown hides engine arrow"),
		GreenDrop->GetWidgetStyle().ComboButtonStyle.DownArrowImage.DrawAs, ESlateBrushDrawType::NoDrawType);

	// #6: Rich tooltip uses ACUI Title (12.75 pt Bold gold + shadow) and Body (11.25 pt) rows.
	UAcUiRichTooltip* Rich = NewObject<UAcUiRichTooltip>(GetTransientPackage());
	FAcUiRichTooltipContent RichContent;
	RichContent.AddTitle(FText::FromString(TEXT("Olthoi Helm")));
	RichContent.AddRow(FText::FromString(TEXT("Value")), FText::FromString(TEXT("1,250")));
	RichContent.AddNote(FText::FromString(TEXT("Right-click to examine.")));
	Rich->SetContent(RichContent);
	const TSharedRef<SWidget> RichSlate = Rich->TakeWidget();
	TArray<TSharedPtr<STextBlock>> Texts;
	TArray<TSharedRef<SWidget>> Queue{RichSlate};
	while (!Queue.IsEmpty())
	{
		const TSharedRef<SWidget> Node = Queue.Pop();
		if (Node->GetType() == TEXT("STextBlock"))
		{
			Texts.Add(StaticCastSharedRef<STextBlock>(Node));
		}
		if (FChildren* Children = Node->GetChildren())
		{
			for (int32 Index = Children->Num() - 1; Index >= 0; --Index)
			{
				Queue.Add(Children->GetChildAt(Index));
			}
		}
	}
	TestTrue(TEXT("rich tooltip built title, row, and note text blocks"), Texts.Num() >= 4);
	if (Texts.Num() >= 4)
	{
		TestEqual(TEXT("ACUI rich title is 12.75 pt"), Texts[0]->GetFont().Size, 12.75f, 0.01f);
		TestEqual(TEXT("ACUI rich title is Bold"), Texts[0]->GetFont().TypefaceFontName, FName(TEXT("Bold")));
		TestEqual(TEXT("ACUI rich title uses gold accent"),
			Texts[0]->GetColorAndOpacity().GetSpecifiedColor().ToFColor(true),
			AcTextStyle::PaletteColor(AcTextStyle::EAcPaletteRole::Accent, false).ToFColor(true));
		TestEqual(TEXT("ACUI rich title has 1,1 shadow"), Texts[0]->GetShadowOffset(), FVector2f(1.0f, 1.0f));
		TestEqual(TEXT("ACUI rich row label is 11.25 pt"), Texts[1]->GetFont().Size, 11.25f, 0.01f);
		TestEqual(TEXT("ACUI rich row value is 11.25 pt"), Texts[2]->GetFont().Size, 11.25f, 0.01f);
		TestEqual(TEXT("ACUI rich note is 9.75 pt"), Texts[3]->GetFont().Size, 9.75f, 0.01f);
	}

	// #6: Plain tooltip under ACUI uses full ink, compact 9x5 padding, and no 220 px min-width floor.
	UAcTooltipWidget* Tooltip = CreateWidget<UAcTooltipWidget>(Viewport.World, UAcTooltipWidget::StaticClass());
	TestNotNull(TEXT("Tooltip widget created"), Tooltip);
	if (Tooltip)
	{
		Tooltip->TakeWidget();
		UBorder* TooltipPanel = Tooltip->WidgetTree
			? Cast<UBorder>(Tooltip->WidgetTree->FindWidget(TEXT("TooltipPanel"))) : nullptr;
		UTextBlock* TooltipText = Tooltip->WidgetTree
			? Cast<UTextBlock>(Tooltip->WidgetTree->FindWidget(TEXT("TooltipText"))) : nullptr;
		TestNotNull(TEXT("TooltipPanel exists"), TooltipPanel);
		TestNotNull(TEXT("TooltipText exists"), TooltipText);
		if (TooltipPanel && TooltipText)
		{
			TestEqual(TEXT("ACUI plain tooltip text uses color.text"),
				TooltipText->GetColorAndOpacity().GetSpecifiedColor().ToFColor(true),
				AcTextStyle::PaletteColor(AcTextStyle::EAcPaletteRole::Text, false).ToFColor(true));
			TestEqual(TEXT("ACUI plain tooltip padding is 9x(7/3)"), TooltipPanel->GetPadding(),
				FMargin(9.0f, 7.0f, 9.0f, 3.0f));
			TooltipText->SetText(FText::FromString(TEXT("Close")));
			const TSharedRef<SWidget> TipSlate = TooltipPanel->TakeWidget();
			TipSlate->SlatePrepass(1.0f);
			TestTrue(FString::Printf(TEXT("ACUI short plain tooltip has no 220 px floor (got %.1f)"),
				TipSlate->GetDesiredSize().X), TipSlate->GetDesiredSize().X < 150.0);
		}
		Tooltip->ReleaseSlateResources(true);
	}

	// Switching back to Mattekar restores Mattekar defaults cleanly.
	AcUiTheme::Apply(Mattekar);
	const AcUiKitStyle::FButtonPaint MattekarButton = AcUiKitStyle::ResolveButton(EAcUiButtonRole::Primary, false);
	TestEqual(TEXT("Mattekar disabled label restores TextMuted"),
		MattekarButton.LabelDisabled.ToFColor(true),
		AcTextStyle::PaletteColor(AcTextStyle::EAcPaletteRole::TextMuted, false).ToFColor(true));
	TestFalse(TEXT("Mattekar green dropdown is not skin-painted"), GreenDrop->IsListFrameSkinPainted());
	TestEqual(TEXT("Mattekar green dropdown restores engine arrow"),
		GreenDrop->GetWidgetStyle().ComboButtonStyle.DownArrowImage.DrawAs, ESlateBrushDrawType::Image);

	Rich->ReleaseSlateResources(true);
	GreenDrop->ReleaseSlateResources(true);
	return true;
}

// #8689 (fix4: C19, C20, C21, A25, A30): rich hover cards wear thin_border while plain tooltips keep the tooltip
// frame with 19-unit lines (29 high for 1 line, 48 for 2); ACUI dropdowns leave a 3-unit popup gap below and above;
// chat rows stay on the sans-serif chat face with clean scroll clipping; default ACUI ground is Oxblood while an
// explicitly saved Umber is preserved.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiAcuiFix4RegressionTest,
	"Mattekar.UI.Theme.Acui.Fix4Regressions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiAcuiFix4RegressionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<const FAcUiResolvedTheme> SavedTheme = AcUiTheme::GetShared();
	const TOptional<float> SavedScale = AcUiPresentation::GetTextScaleOverride();
	UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	const EAcUiGround SavedGround = Settings->GetAcuiGround();
	ON_SCOPE_EXIT
	{
		Settings->SetAcuiGround(SavedGround);
		AcUiPresentation::SetTextScaleOverride(SavedScale);
		AcUiTheme::Apply(SavedTheme);
	};

	// A30: default ground is Oxblood everywhere, and an explicitly saved Umber (0) is preserved.
	// Note: the CDO loads the local machine's GameUserSettings.ini, so test fresh defaults via
	// FMattekarLocalSettingsValues, ResetPlayerFacingDefaults, invalid-value fallback, and theme.acui.json.
	FMattekarLocalSettingsValues FreshDraft;
	TestEqual(TEXT("FMattekarLocalSettingsValues defaults AcuiGround to Oxblood"),
		FreshDraft.AcuiGround, EAcUiGround::Oxblood);
	FreshDraft.AcuiGround = static_cast<EAcUiGround>(99);
	FreshDraft.Validate();
	TestEqual(TEXT("invalid AcuiGround validates to Oxblood"), FreshDraft.AcuiGround, EAcUiGround::Oxblood);
	FreshDraft.AcuiGround = EAcUiGround::Umber;
	FreshDraft.Validate();
	TestEqual(TEXT("explicitly saved Umber survives Validate"), FreshDraft.AcuiGround, EAcUiGround::Umber);
	TestEqual(TEXT("unknown GroundKey falls back to oxblood"),
		FString(AcUiTheme::GroundKey(static_cast<EAcUiGround>(99))), FString(TEXT("oxblood")));
	UMattekarPlayerSettings* ScratchSettings = NewObject<UMattekarPlayerSettings>(GetTransientPackage());
	ScratchSettings->SetAcuiGround(static_cast<EAcUiGround>(99));
	TestEqual(TEXT("invalid AcuiGround on UMattekarPlayerSettings reads back as Oxblood"),
		ScratchSettings->GetAcuiGround(), EAcUiGround::Oxblood);
	ScratchSettings->SetAcuiGround(EAcUiGround::Umber);
	TestEqual(TEXT("explicit Umber is preserved on UMattekarPlayerSettings"),
		ScratchSettings->GetAcuiGround(), EAcUiGround::Umber);
	ScratchSettings->ResetPlayerFacingDefaults();
	TestEqual(TEXT("ResetPlayerFacingDefaults restores Oxblood"),
		ScratchSettings->GetAcuiGround(), EAcUiGround::Oxblood);

	// Load ACUI with default Oxblood ground and check root color + chat face.
	Settings->SetAcuiGround(EAcUiGround::Oxblood);
	const TSharedRef<const FAcUiResolvedTheme> Acui = AcUiTheme::LoadFromDisk(EAcUiStyle::Acui);
	const TSharedRef<const FAcUiResolvedTheme> Mattekar = AcUiTheme::LoadFromDisk(EAcUiStyle::Mattekar);
	TestEqual(TEXT("ACUI default backdrop is Oxblood #1A0F0E"),
		Acui->Get(TEXT("color.backdrop"), false).ToFColor(true), FColor(0x1A, 0x0F, 0x0E, 0xFF));
	TestEqual(TEXT("ACUI face.chat is sans-serif firaSans"), Acui->Refs.Face.Chat, FString(TEXT("firaSans")));
	TestFalse(TEXT("quattrocento is not allowed in the chat slot"),
		AcUiThemeFonts::IsFaceAllowed(AcUiThemeFonts::ESlot::Chat, TEXT("quattrocento")));
	TestTrue(TEXT("firaSans is allowed in the chat slot"),
		AcUiThemeFonts::IsFaceAllowed(AcUiThemeFonts::ESlot::Chat, TEXT("firaSans")));

	AcUiPresentation::SetTextScaleOverride(1.0f);
	AcUiTheme::Apply(Acui);

	// A25: chat font stays sans-serif while body text uses Quattrocento.
	const FSlateFontInfo ChatFont = AcTextStyle::Font(AcTextStyle::EAcTextRole::Chat, AcTextStyle::EAcTextSurface::Hud, 12);
	const FSlateFontInfo BodyFont = AcTextStyle::Font(AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Hud, 12);
	const TSharedPtr<const FCompositeFont> Fira = AcUiThemeFonts::GetComposite(TEXT("firaSans"), AcUiThemeFonts::FontDirectory());
	const TSharedPtr<const FCompositeFont> Quattro = AcUiThemeFonts::GetComposite(TEXT("quattrocento"), AcUiThemeFonts::FontDirectory());
	TestEqual(TEXT("ACUI chat role resolves to firaSans"), ChatFont.CompositeFont, Fira);
	TestEqual(TEXT("ACUI body role resolves to quattrocento"), BodyFont.CompositeFont, Quattro);

	FHudLayoutTestViewport Viewport;

	// A25 & C19 & C20: ChatScroll clips cleanly, rich tooltip uses thin border, plain tooltip uses tooltip frame + 19-unit lines.
	UAcChatWidget* Chat = CreateWidget<UAcChatWidget>(Viewport.World, UAcChatWidget::StaticClass());
	if (TestNotNull(TEXT("Chat widget built"), Chat))
	{
		Chat->TakeWidget();
		UScrollBox* ChatScroll = Chat->WidgetTree ? Cast<UScrollBox>(Chat->WidgetTree->FindWidget(TEXT("ChatScroll"))) : nullptr;
		if (TestNotNull(TEXT("ChatScroll exists"), ChatScroll))
		{
			TestEqual(TEXT("ChatScroll clips to bounds"), ChatScroll->GetClipping(), EWidgetClipping::ClipToBounds);
			TestEqual(TEXT("ACUI ChatScroll clears TopShadowBrush"),
				ChatScroll->GetWidgetStyle().TopShadowBrush.DrawAs, ESlateBrushDrawType::NoDrawType);
		}

		// C19 & C20 via UAcTooltipWidget's public Apply / ApplyRich / CreatePreview / MeasurePreview API.
		ON_SCOPE_EXIT { UAcTooltipWidget::Apply(Chat, FText::GetEmpty()); };
		UAcTooltipWidget::Apply(Chat, FText::FromString(TEXT("Sort Items")));
		if (UAcTooltipWidget* Plain1 = UAcTooltipWidget::CreatePreview(*Chat))
		{
			const TSharedRef<SWidget> Held = Plain1->TakeWidget();
			const FVector2D Size = Plain1->MeasurePreview();
			UAcUiSkinBorder* SkinPanel = Plain1->WidgetTree
				? Cast<UAcUiSkinBorder>(Plain1->WidgetTree->FindWidget(TEXT("TooltipPanel"))) : nullptr;
			TestTrue(TEXT("ACUI plain tooltip does not use thin border"), SkinPanel && !SkinPanel->HasThinBorder());
			TestEqual(TEXT("ACUI plain tooltip keeps tooltip skin family"),
				SkinPanel ? SkinPanel->GetSkinFamily() : NAME_None, FName(TEXT("tooltip")));
			TestEqual(TEXT("ACUI 1-line plain tooltip is 29 high"), static_cast<float>(Size.Y), 29.0f, 0.6f);
			TestTrue(FString::Printf(TEXT("ACUI plain tooltip keeps shrink-to-text width (got %.1f)"), Size.X),
				Size.X < 150.0);
			Plain1->ReleaseSlateResources(true);
		}

		UAcTooltipWidget::Apply(Chat, FText::FromString(TEXT("Pack 1\n24 / 24 slots")));
		if (UAcTooltipWidget* Plain2 = UAcTooltipWidget::CreatePreview(*Chat))
		{
			const TSharedRef<SWidget> Held = Plain2->TakeWidget();
			const FVector2D Size = Plain2->MeasurePreview();
			TestEqual(TEXT("ACUI 2-line plain tooltip is 48 high"), static_cast<float>(Size.Y), 48.0f, 0.6f);
			Plain2->ReleaseSlateResources(true);
		}

		UAcTooltipWidget::ApplyRich(Chat, FAcUiRichTooltipProvider::CreateLambda([]()
		{
			FAcUiRichTooltipContent RichContent;
			RichContent.AddTitle(FText::FromString(TEXT("Gallery Orb")));
			RichContent.AddRow(FText::FromString(TEXT("Value")), FText::FromString(TEXT("100")));
			return RichContent;
		}));
		if (UAcTooltipWidget* RichPreview = UAcTooltipWidget::CreatePreview(*Chat))
		{
			const TSharedRef<SWidget> Held = RichPreview->TakeWidget();
			RichPreview->MeasurePreview();
			UAcUiSkinBorder* SkinPanel = RichPreview->WidgetTree
				? Cast<UAcUiSkinBorder>(RichPreview->WidgetTree->FindWidget(TEXT("TooltipPanel"))) : nullptr;
			TestTrue(TEXT("ACUI rich tooltip switches to thin border"), SkinPanel && SkinPanel->HasThinBorder());
			TestTrue(TEXT("ACUI rich tooltip skin is still drawn"), SkinPanel && SkinPanel->IsSkinDrawn());
			RichPreview->ReleaseSlateResources(true);
		}
		Chat->ReleaseSlateResources(true);
	}

	// C21: ACUI dropdown popup gap is 3 units in opening direction (below and flipped above), 0 in Mattekar.
	UAcUiDropdown* Drop = NewObject<UAcUiDropdown>(GetTransientPackage());
	Drop->SetSkinFamilies(TEXT("drop_green"), TEXT("drop_green_list"), TEXT("drop_green_row"));
	Drop->TakeWidget();
	TestEqual(TEXT("ACUI dropdown popup gap is 3 units"), Drop->GetPopupGapForTesting(), 3.0f);
	const FSlateRect Anchor(0.0f, 0.0f, 150.0f, 32.0f);
	const FVector2D PopupSize(150.0, 88.0);
	const FVector2D BelowPos = UAcUiDropdown::ComputeGappedPopupPosition(
		Anchor, FVector2D(0.0, 32.0), PopupSize, Orient_Vertical, 3.0f, true, FSlateRect(0.0f, -100.0f, 1000.0f, 800.0f));
	TestEqual(TEXT("popup opening below sits 3 units below face"), BelowPos.Y, 35.0, 0.01);
	const FVector2D AbovePos = UAcUiDropdown::ComputeGappedPopupPosition(
		Anchor, FVector2D(0.0, 32.0), PopupSize, Orient_Vertical, 3.0f, true, FSlateRect(0.0f, -500.0f, 1000.0f, 40.0f));
	TestEqual(TEXT("popup flipping above sits 3 units above face"), AbovePos.Y + PopupSize.Y, -3.0, 0.01);
	// Created-window placement is computed from unshifted coordinates each tick so repeated ticks never drift.
	const FVector2D WinBelowTick1 = UAcUiDropdown::ComputeGappedCreatedWindowPosition(100.0, 132.0, FVector2D(20.0, 132.0), PopupSize, 3.0f);
	const FVector2D WinBelowTick2 = UAcUiDropdown::ComputeGappedCreatedWindowPosition(100.0, 132.0, FVector2D(20.0, 132.0), PopupSize, 3.0f);
	TestEqual(TEXT("created window below shifts by +3 once"), WinBelowTick1.Y, 135.0, 0.01);
	TestEqual(TEXT("created window below does not accumulate on repeated ticks"), WinBelowTick2.Y, 135.0, 0.01);
	const FVector2D WinAboveTick1 = UAcUiDropdown::ComputeGappedCreatedWindowPosition(500.0, 532.0, FVector2D(20.0, 412.0), PopupSize, 3.0f);
	TestEqual(TEXT("created window above shifts by -3 once"), WinAboveTick1.Y + PopupSize.Y, 497.0, 0.01);

	AcUiTheme::Apply(Mattekar);
	TestEqual(TEXT("Mattekar dropdown popup gap is 0"), Drop->GetPopupGapForTesting(), 0.0f);
	Drop->ReleaseSlateResources(true);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
