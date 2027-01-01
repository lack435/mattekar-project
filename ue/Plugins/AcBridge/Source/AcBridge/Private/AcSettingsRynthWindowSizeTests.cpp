#include "AcSettingsWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcHudLayoutTestViewport.h"
#include "AcSettingsModel.h"
#include "AcSettingsWidgetTestAccess.h"
#include "AcUiPresentation.h"
#include "AcUiSlateTestHost.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Slider.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Engine/GameInstance.h"
#include "Engine/UserInterfaceSettings.h"
#include "HAL/IConsoleManager.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiSlider.h"
#include "MattekarPlayerSettings.h"
#include "MattekarSettingsSubsystem.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include <limits>

// #10611: Rynth Window Size sits directly under UI Scale in Interface > General, shows only while Rynth plugins
// are enabled or connected, steps 50%-300% in 5% increments, previews live, and reverts on Cancel.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsRynthWindowSizeTest,
	"Mattekar.UI.Settings.RynthWindowSize",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsRynthWindowSizeTest::RunTest(const FString&)
{
	// 1. Model defaults, validation and player-settings round-trip.
	{
		const FMattekarLocalSettingsValues Defaults;
		TestEqual(TEXT("default RynthWindowSize is 1.0"), Defaults.RynthWindowSize, 1.0f, 0.0001f);

		FMattekarLocalSettingsValues Values;
		Values.RynthWindowSize = 0.1f;
		Values.Validate();
		TestEqual(TEXT("below 50% validates to 50%"), Values.RynthWindowSize, 0.50f, 0.0001f);

		Values.RynthWindowSize = 4.5f;
		Values.Validate();
		TestEqual(TEXT("above 300% validates to 300%"), Values.RynthWindowSize, 3.00f, 0.0001f);

		Values.RynthWindowSize = std::numeric_limits<float>::quiet_NaN();
		Values.Validate();
		TestEqual(TEXT("NaN validates to 100%"), Values.RynthWindowSize, 1.00f, 0.0001f);

		Values.RynthWindowSize = 2.0f;
		TestFalse(TEXT("Equals detects RynthWindowSize difference"), Values.Equals(Defaults));
	}

	IConsoleVariable* RynthLinkVar = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Native.RynthLink"));
	const int32 PriorRynthLink = RynthLinkVar ? RynthLinkVar->GetInt() : 0;
	UMattekarPlayerSettings* PlayerSettings = UMattekarPlayerSettings::Get();
	const FMattekarLocalSettingsValues PriorSettings =
		PlayerSettings ? FMattekarLocalSettingsValues::FromSettings(*PlayerSettings) : FMattekarLocalSettingsValues{};
	const float PriorApplicationScale = GetDefault<UUserInterfaceSettings>()->ApplicationScale;

	FHudLayoutTestViewport Viewport;
	UGameInstance* GameInstance = NewObject<UGameInstance>();
	UMattekarSettingsSubsystem* Settings = NewObject<UMattekarSettingsSubsystem>(GameInstance);
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>(Settings);
	FMattekarLocalSettingsValues Committed = PriorSettings;
	Committed.RynthWindowSize = 1.0f;
	Model->SetCommitted(Committed);
	FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, Model);

	UAcSettingsWidget* Widget = CreateWidget<UAcSettingsWidget>(Viewport.World);
	if (!TestNotNull(TEXT("Settings widget created"), Widget))
	{
		return false;
	}
	FAcSettingsWidgetTestAccess::Initialize(*Widget);
	Widget->SetSettingsSubsystem(Settings);

	ON_SCOPE_EXIT
	{
		if (RynthLinkVar)
		{
			RynthLinkVar->Set(PriorRynthLink, ECVF_SetByCode);
		}
		if (PlayerSettings)
		{
			PriorSettings.ApplyTo(*PlayerSettings);
		}
		GetMutableDefault<UUserInterfaceSettings>()->ApplicationScale = PriorApplicationScale;
		FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, nullptr);
		Widget->SetSettingsSubsystem(nullptr);
		static_cast<UWidget*>(Widget)->ReleaseSlateResources(true);
	};

	// 2. Hidden while Rynth plugins are off, and absent from search results.
	if (RynthLinkVar)
	{
		RynthLinkVar->Set(0, ECVF_SetByCode);
	}
	Widget->ShowSettings(false, TEXT("Interface"));
	UWidget* Row = FAcSettingsWidgetTestAccess::RynthWindowSizeRow(*Widget);
	UAcUiSlider* Slider = Cast<UAcUiSlider>(FAcSettingsWidgetTestAccess::RynthWindowSizeSlider(*Widget));
	if (!TestNotNull(TEXT("RynthWindowSize row built"), Row)
		|| !TestNotNull(TEXT("RynthWindowSize slider built"), Slider))
	{
		return false;
	}
	TestEqual(TEXT("row is collapsed when Rynth is off"), Row->GetVisibility(), ESlateVisibility::Collapsed);
	FAcSettingsWidgetTestAccess::Search(*Widget, TEXT("rynth"));
	TestFalse(TEXT("hidden row is omitted from search"),
		FAcSettingsWidgetTestAccess::ShownRows(*Widget).Contains(TEXT("RynthWindowSize")));
	FAcSettingsWidgetTestAccess::Search(*Widget, TEXT(""));

	// 3. Shown when Rynth plugins are enabled, directly under UI Scale.
	if (!TestNotNull(TEXT("ac.Native.RynthLink CVar exists"), RynthLinkVar))
	{
		return false;
	}
	RynthLinkVar->Set(1, ECVF_SetByCode);
	FAcSettingsWidgetTestAccess::FollowRynthAvailability(*Widget);
	TestEqual(TEXT("row becomes visible when Rynth turns on"), Row->GetVisibility(), ESlateVisibility::Visible);

	const TArray<FString> ShownInterfaceRows = FAcSettingsWidgetTestAccess::ShownRows(*Widget);
	const int32 UiScaleIdx = ShownInterfaceRows.IndexOfByKey(TEXT("UiScale"));
	const int32 RynthSizeIdx = ShownInterfaceRows.IndexOfByKey(TEXT("RynthWindowSize"));
	TestTrue(TEXT("RynthWindowSize sits directly under UiScale"), UiScaleIdx >= 0 && RynthSizeIdx == UiScaleIdx + 1);

	TestEqual(TEXT("slider min is 50%"), Slider->GetMinValue(), 0.50f, 0.0001f);
	TestEqual(TEXT("slider max is 300%"), Slider->GetMaxValue(), 3.00f, 0.0001f);
	TestEqual(TEXT("slider step is 5%"), Slider->GetStepSize(), 0.05f, 0.0001f);

	// 4. Live preview, 5% step snapping, clamping, NaN rejection, and Cancel restore.
	Settings->SetDraftRynthWindowSize(1.37f);
	TestEqual(TEXT("draft snaps to 5% step (135%)"), Model->GetDraft().RynthWindowSize, 1.35f, 0.0001f);
	TestEqual(TEXT("preview writes live to player settings"), PlayerSettings->GetRynthWindowSize(), 1.35f, 0.0001f);

	Settings->SetDraftRynthWindowSize(5.0f);
	TestEqual(TEXT("draft clamps to 300%"), Model->GetDraft().RynthWindowSize, 3.00f, 0.0001f);

	Settings->SetDraftRynthWindowSize(0.1f);
	TestEqual(TEXT("draft clamps to 50%"), Model->GetDraft().RynthWindowSize, 0.50f, 0.0001f);

	Settings->SetDraftRynthWindowSize(std::numeric_limits<float>::quiet_NaN());
	TestEqual(TEXT("NaN leaves draft unchanged"), Model->GetDraft().RynthWindowSize, 0.50f, 0.0001f);

	UAcUiButton* UpButton = Cast<UAcUiButton>(Widget->WidgetTree->FindWidget(TEXT("RynthWindowSizeUp")));
	UAcUiButton* DownButton = Cast<UAcUiButton>(Widget->WidgetTree->FindWidget(TEXT("RynthWindowSizeDown")));
	if (TestNotNull(TEXT("+ step button exists"), UpButton) && TestNotNull(TEXT("- step button exists"), DownButton))
	{
		UpButton->OnClicked.Broadcast();
		TestEqual(TEXT("+ steps up 5% to 55%"), Model->GetDraft().RynthWindowSize, 0.55f, 0.0001f);
		DownButton->OnClicked.Broadcast();
		TestEqual(TEXT("- steps down 5% to 50%"), Model->GetDraft().RynthWindowSize, 0.50f, 0.0001f);
	}

	Settings->SetDraftRynthWindowSize(2.0f);
	FAcSettingsWidgetTestAccess::RefreshFromModel(*Widget);
	UTextBlock* ValueText = Cast<UTextBlock>(Widget->WidgetTree->FindWidget(TEXT("RynthWindowSizeValue")));
	if (TestNotNull(TEXT("value text block exists"), ValueText))
	{
		TestTrue(TEXT("value text shows 200%"), ValueText->GetText().ToString().Contains(TEXT("200%")));
	}

	FAcSettingsWidgetTestAccess::Search(*Widget, TEXT("rynth"));
	TestTrue(TEXT("search finds RynthWindowSize when Rynth is enabled"),
		FAcSettingsWidgetTestAccess::ShownRows(*Widget).Contains(TEXT("RynthWindowSize")));
	FAcSettingsWidgetTestAccess::Search(*Widget, TEXT(""));

	TestEqual(TEXT("deep link resolves Interface/RynthWindowSize"),
		FAcSettingsWidgetTestAccess::ResolveOpenCategory(*Settings, TEXT("Interface"), TEXT("RynthWindowSize")),
		FName(TEXT("Interface")));

	Settings->CancelDraft();
	TestEqual(TEXT("Cancel restores draft to 100%"), Model->GetDraft().RynthWindowSize, 1.0f, 0.0001f);
	TestEqual(TEXT("Cancel restores live preview to 100%"), PlayerSettings->GetRynthWindowSize(), 1.0f, 0.0001f);

	// 5. Renderer geometry check (runs under --offscreen / editor; skipped headless).
	if (FApp::CanEverRender())
	{
		FAcUiSlateTestHost Host(Widget->TakeWidget(), FVector2D(1920.0, 1080.0));
		Host.Paint(FVector2D(1920.0, 1080.0));
		UWidget* UiScaleRow = Widget->WidgetTree->FindWidget(TEXT("UiScale"));
		if (TestNotNull(TEXT("UiScale row exists"), UiScaleRow))
		{
			const FSlateRect UiRect = UiScaleRow->GetPaintSpaceGeometry().GetLayoutBoundingRect();
			const FSlateRect RynthRect = Row->GetPaintSpaceGeometry().GetLayoutBoundingRect();
			TestTrue(TEXT("painted RynthWindowSize row sits directly below UiScale"),
				UiRect.IsValid() && RynthRect.IsValid() && RynthRect.Top >= UiRect.Bottom - 1.0f
				&& RynthRect.Top - UiRect.Bottom < 40.0f);
		}
	}
	else
	{
		AddWarning(TEXT("No renderer: painted geometry check skipped"));
	}

	return true;
}

#endif
