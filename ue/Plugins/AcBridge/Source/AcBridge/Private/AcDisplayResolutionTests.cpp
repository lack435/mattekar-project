#include "MattekarGameUserSettings.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcHudLayoutTestViewport.h"
#include "AcSettingsModel.h"
#include "AcSettingsWidget.h"
#include "AcSettingsWidgetTestAccess.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiStepper.h"
#include "MattekarSettingsSubsystem.h"

#include "Blueprint/WidgetTree.h"
#include "Components/TextBlock.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

static const FIntPoint TestDesktop(3840, 2160);
/** What the Status Only tile left in a settings file (#9822). */
static const FIntPoint TestTile(500, 380);

/** The settings as a file with this mode and size gives them, on the test's desktop. */
static FMattekarEngineSettingsValues ReadStored(
	UMattekarGameUserSettings& Settings, EWindowMode::Type Mode, FIntPoint Size)
{
	Settings.SetFullscreenMode(Mode);
	Settings.SetScreenResolution(Size);
	FMattekarEngineSettingsValues Values = FMattekarEngineSettingsValues::FromSettings(Settings);
	Values.DesktopResolution = TestDesktop;
	Values.SetDisplayMode(Values.DisplayMode);
	return Values;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDisplayResolutionPerModeTest,
	"Mattekar.Settings.DisplayResolution.PerMode",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDisplayResolutionPerModeTest::RunTest(const FString&)
{
	using namespace MattekarDisplaySize;
	const FIntPoint None(0, 0);
	TestEqual(TEXT("Borderless is the desktop's, whatever was stored"),
		ForMode(EWindowMode::WindowedFullscreen, FIntPoint(1280, 720), TestDesktop), TestDesktop);
	TestEqual(TEXT("Fullscreen starts at the desktop's"), ForMode(EWindowMode::Fullscreen, None, TestDesktop), TestDesktop);
	TestEqual(TEXT("a window starts at a common size that fits"),
		ForMode(EWindowMode::Windowed, None, TestDesktop), FIntPoint(2560, 1440));
	TestEqual(TEXT("and a smaller one on a smaller desktop"),
		ForMode(EWindowMode::Windowed, None, FIntPoint(1920, 1080)), FIntPoint(1280, 720));
	TestEqual(TEXT("and three quarters of one with no room for those"),
		ForMode(EWindowMode::Windowed, None, FIntPoint(1366, 768)), FIntPoint(1024, 576));
	TestEqual(TEXT("the tile's size is nobody's choice"),
		ForMode(EWindowMode::Windowed, TestTile, TestDesktop), FIntPoint(2560, 1440));
	TestEqual(TEXT("an unlisted size the player had is kept"),
		ForMode(EWindowMode::Windowed, FIntPoint(1717, 933), TestDesktop), FIntPoint(1717, 933));
	TestTrue(TEXT("an unknown desktop still gives a usable size"),
		IsUsable(ForMode(EWindowMode::WindowedFullscreen, None, None)));

	UMattekarGameUserSettings* Settings = NewObject<UMattekarGameUserSettings>();
	Settings->SetToDefaults();
	FMattekarEngineSettingsValues Values = ReadStored(*Settings, EWindowMode::WindowedFullscreen, TestTile);
	const FMattekarEngineSettingsValues Stored = Values;
	TestEqual(TEXT("a Borderless file with the tile's size reads as the desktop's"), Values.Resolution, TestDesktop);
	TestFalse(TEXT("Borderless takes no other size"), Values.SetResolution(FIntPoint(1920, 1080)));
	TestEqual(TEXT("so it stays the desktop's"), Values.Resolution, TestDesktop);
	Values.SetDisplayMode(2);
	TestEqual(TEXT("Windowed from there is a sensible window"), Values.Resolution, FIntPoint(2560, 1440));
	TestTrue(TEXT("a window's size can be picked"), Values.SetResolution(FIntPoint(1600, 900)));
	Values.SetDisplayMode(0);
	TestEqual(TEXT("Fullscreen has its own size"), Values.Resolution, TestDesktop);
	Values.SetResolution(FIntPoint(1920, 1080));
	Values.SetDisplayMode(1);
	TestTrue(TEXT("back in Borderless nothing differs"), Values.DisplayEquals(Stored));
	Values.SetDisplayMode(2);
	TestEqual(TEXT("Windowed remembers its pick"), Values.Resolution, FIntPoint(1600, 900));
	Values.SetDisplayMode(0);
	TestEqual(TEXT("and Fullscreen its own"), Values.Resolution, FIntPoint(1920, 1080));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDisplayResolutionKeptTest,
	"Mattekar.Settings.DisplayResolution.Kept",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDisplayResolutionKeptTest::RunTest(const FString&)
{
	// The engine's resize callback: it stores the window's size, then confirms it.
	const auto Resize = [](UMattekarGameUserSettings& Settings, FIntPoint Size)
	{
		Settings.SetScreenResolution(Size);
		Settings.ConfirmVideoMode();
	};
	UMattekarGameUserSettings* Settings = NewObject<UMattekarGameUserSettings>();
	Settings->SetToDefaults();
	Settings->SetFullscreenMode(EWindowMode::Windowed);
	Resize(*Settings, FIntPoint(1600, 900));
	Settings->BeginTemporaryWindow();
	Resize(*Settings, TestTile);
	TestEqual(TEXT("the Status Only tile does not become a window's size"),
		Settings->GetScreenResolution(), FIntPoint(1600, 900));
	TestEqual(TEXT("nor its confirmed one"), Settings->GetLastConfirmedScreenResolution(), FIntPoint(1600, 900));
	Settings->EndTemporaryWindow();
	Resize(*Settings, FIntPoint(1700, 950));
	TestEqual(TEXT("the restored window's own resize counts again"),
		Settings->GetLastResolution(EWindowMode::Windowed), FIntPoint(1700, 950));

	Settings->SetFullscreenMode(EWindowMode::WindowedFullscreen);
	Resize(*Settings, TestDesktop);
	Settings->BeginTemporaryWindow();
	Resize(*Settings, TestTile);
	TestEqual(TEXT("nor Borderless's"), Settings->GetScreenResolution(), TestDesktop);
	Settings->EndTemporaryWindow();
	TestEqual(TEXT("leaving Windowed keeps its size"),
		Settings->GetLastResolution(EWindowMode::Windowed), FIntPoint(1700, 950));
	TestEqual(TEXT("which the settings go back to"),
		ReadStored(*Settings, EWindowMode::WindowedFullscreen, TestTile).WindowedResolution, FIntPoint(1700, 950));

	// Unlike a new object, the engine's own settings carry a valid version, so validating a copy resets nothing.
	UMattekarGameUserSettings* Owner = GEngine ? Cast<UMattekarGameUserSettings>(GEngine->GetGameUserSettings()) : nullptr;
	UMattekarGameUserSettings* Copy = Owner && Owner->HasValidVersionForProof()
		? DuplicateObject<UMattekarGameUserSettings>(Owner, GetTransientPackage()) : nullptr;
	if (!TestNotNull(TEXT("a copy of the engine's settings"), Copy))
	{
		return false;
	}
	Copy->SetFullscreenMode(EWindowMode::Windowed);
	Resize(*Copy, FIntPoint(1700, 950));
	Copy->SetScreenResolution(TestTile);
	Copy->ValidateSettings();
	TestEqual(TEXT("a windowed file left with the tile's size starts at the window's last one"),
		Copy->GetScreenResolution(), FIntPoint(1700, 950));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDisplayResolutionToggleTest,
	"Mattekar.Settings.DisplayResolution.AltEnter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDisplayResolutionToggleTest::RunTest(const FString&)
{
	using namespace MattekarDisplaySize;
	const FIntPoint None(0, 0);
	const FIntPoint Monitor(2560, 1440);
	// What Virtual Super Resolution adds to the driver's list, and Alt+Enter used to pick (#10489).
	const FIntPoint Largest(7680, 4320);
	TestEqual(TEXT("full screen starts at the desktop's"), ForToggle(EWindowMode::Fullscreen, None, Monitor, None), Monitor);
	TestEqual(TEXT("and goes back to the last size"),
		ForToggle(EWindowMode::Fullscreen, FIntPoint(1920, 1080), Monitor, None), FIntPoint(1920, 1080));
	TestEqual(TEXT("but not to one larger than the monitor"),
		ForToggle(EWindowMode::Fullscreen, Largest, Monitor, None), Monitor);
	TestEqual(TEXT("unless the player picked it"), ForToggle(EWindowMode::Fullscreen, Largest, Monitor, Largest), Largest);
	TestEqual(TEXT("Borderless is the desktop's"), ForToggle(EWindowMode::WindowedFullscreen, Largest, Monitor, Largest), Monitor);
	TestEqual(TEXT("a window goes back to its last size"),
		ForToggle(EWindowMode::Windowed, FIntPoint(1717, 933), Monitor, None), FIntPoint(1717, 933));
	TestEqual(TEXT("and never one larger than the monitor"),
		ForToggle(EWindowMode::Windowed, Largest, Monitor, Largest), FIntPoint(1920, 1080));

	// Valid settings, as a file gives them; a new object's have no version.
	UMattekarGameUserSettings* Owner = GEngine ? Cast<UMattekarGameUserSettings>(GEngine->GetGameUserSettings()) : nullptr;
	UMattekarGameUserSettings* Settings = Owner && Owner->HasValidVersionForProof()
		? DuplicateObject<UMattekarGameUserSettings>(Owner, GetTransientPackage()) : nullptr;
	if (!TestNotNull(TEXT("a copy of the engine's settings"), Settings))
	{
		return false;
	}
	const auto Save = [Settings](EWindowMode::Type Mode, FIntPoint Size)
	{
		Settings->SetFullscreenMode(Mode);
		Settings->SetScreenResolution(Size);
		Settings->ConfirmVideoMode();
	};
	Save(EWindowMode::Fullscreen, Largest);
	TestTrue(TEXT("a file with the size Alt+Enter saved is repaired"), Settings->RepairLargeFullscreenResolution(Monitor));
	TestEqual(TEXT("to the desktop's"), Settings->GetScreenResolution(), Monitor);
	TestEqual(TEXT("as the last full screen size too"), Settings->GetLastResolution(EWindowMode::Fullscreen), Monitor);
	TestEqual(TEXT("and the one a revert goes to"), Settings->GetLastConfirmedScreenResolution(), Monitor);
	TestFalse(TEXT("once"), Settings->RepairLargeFullscreenResolution(Monitor));
	TestTrue(TEXT("an unknown desktop repairs nothing"),
		(Save(EWindowMode::Fullscreen, Largest), !Settings->RepairLargeFullscreenResolution(None)));

	Save(EWindowMode::Windowed, FIntPoint(1600, 900));
	TestFalse(TEXT("a window keeps its size"), Settings->RepairLargeFullscreenResolution(Monitor));
	TestEqual(TEXT("which is still the window's"), Settings->GetScreenResolution(), FIntPoint(1600, 900));
	TestEqual(TEXT("while the full screen size is forgotten"), Settings->GetLastResolution(EWindowMode::Fullscreen), None);

	// Larger than any desktop, so the pick stands whatever monitor the test runs on.
	const FIntPoint Picked(15360, 8640);
	Settings->BeginMattekarDisplayPreview();
	Settings->SetFullscreenMode(EWindowMode::Fullscreen);
	Settings->SetScreenResolution(Picked);
	Settings->KeepMattekarDisplayPreview();
	TestFalse(TEXT("a size kept in Settings is the player's"), Settings->RepairLargeFullscreenResolution(Monitor));
	TestEqual(TEXT("and stays"), Settings->GetScreenResolution(), Picked);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDisplayResolutionScalingTest,
	"Mattekar.Settings.DisplayResolution.CarriedOverScaling",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDisplayResolutionScalingTest::RunTest(const FString&)
{
	using namespace MattekarDisplaySize;
	// A 3840x2160 monitor at 175% looked 2194x1234 to the game (#10487).
	const FIntPoint Monitor(3840, 2160);
	const FIntPoint Small(1280, 720);
	TestEqual(TEXT("a window keeps its size on the screen"), FromScaledDesktop(EWindowMode::Windowed, Small, 1.75f, Monitor), FIntPoint(2240, 1260));
	TestEqual(TEXT("as far as the monitor has room"),
		FromScaledDesktop(EWindowMode::Windowed, FIntPoint(2194, 1234), 1.75f, Monitor), FIntPoint(3456, 1944));
	TestEqual(TEXT("and is never made smaller"),
		FromScaledDesktop(EWindowMode::Windowed, FIntPoint(3800, 2100), 1.75f, Monitor), FIntPoint(3800, 2100));
	TestEqual(TEXT("the scaled desktop becomes the real one"),
		FromScaledDesktop(EWindowMode::Fullscreen, FIntPoint(2194, 1234), 1.75f, Monitor), Monitor);
	TestEqual(TEXT("another full screen size was real already"),
		FromScaledDesktop(EWindowMode::Fullscreen, FIntPoint(1920, 1080), 1.75f, Monitor), FIntPoint(1920, 1080));
	TestEqual(TEXT("nothing changes at 100%"), FromScaledDesktop(EWindowMode::Windowed, Small, 1.0f, Monitor), Small);
	TestEqual(TEXT("a size never used stays unset"), FromScaledDesktop(EWindowMode::Windowed, FIntPoint(0, 0), 1.75f, Monitor), FIntPoint(0, 0));

	// Isolate from the machine's GameUserSettings.ini: bSizesInRealPixels is a Config property, so NewObject
	// inherits True from the CDO after one editor run (#10620). Load each test object from an in-memory pre-scaling file.
	const FString File = TEXT("MattekarDisplayResolutionScalingTest.ini");
	const FString Section = UMattekarGameUserSettings::StaticClass()->GetPathName();
	const TGuardValue<FString> UseFile(GGameUserSettingsIni, File);
	ON_SCOPE_EXIT { GConfig->Remove(File); };
	FConfigFile Contents;
	Contents.ProcessInputFileContents(FString::Printf(TEXT("[%s]\nVersion=5\n"), *Section), File);
	Contents.NoSave = true;
	GConfig->SetFile(File, &Contents);
	const auto MakePreScaling = []()
	{
		UMattekarGameUserSettings* Instance = NewObject<UMattekarGameUserSettings>();
		Instance->SetToDefaults();
		Instance->LoadSettings();
		return Instance;
	};

	UMattekarGameUserSettings* Settings = MakePreScaling();
	Settings->SetFullscreenMode(EWindowMode::Windowed);
	Settings->SetScreenResolution(Small);
	Settings->ConfirmVideoMode();
	TestTrue(TEXT("a file from before is carried over"), Settings->CarrySizesOverScaling(1.75f, Monitor, {}));
	TestEqual(TEXT("its window size too"), Settings->GetLastResolution(EWindowMode::Windowed), FIntPoint(2240, 1260));
	TestFalse(TEXT("once"), Settings->CarrySizesOverScaling(1.75f, Monitor, {}));
	TestEqual(TEXT("and stays"), Settings->GetScreenResolution(), FIntPoint(2240, 1260));

	const FIntPoint Picked(2560, 1440);
	for (const bool bOffered : {true, false})
	{
		UMattekarGameUserSettings* Full = MakePreScaling();
		Full->SetFullscreenMode(EWindowMode::Fullscreen);
		Full->SetScreenResolution(Picked);
		Full->CarrySizesOverScaling(1.5f, Monitor, bOffered ? TArray<FIntPoint>{Picked, Monitor} : TArray<FIntPoint>{Monitor});
		TestEqual(TEXT("a full screen size stays when the monitor offers it"), Full->GetScreenResolution(), bOffered ? Picked : Monitor);
	}

	const auto ScaleAfter = [Monitor, &MakePreScaling](EWindowMode::Type Mode, float RenderScale, float DisplayScale)
	{
		UMattekarGameUserSettings* Before = MakePreScaling();
		Before->SetFullscreenMode(Mode);
		Before->SetScreenResolution(Mode == EWindowMode::Windowed ? FIntPoint(1280, 720) : Monitor);
		Before->SetResolutionScaleValueEx(RenderScale);
		Before->CarrySizesOverScaling(DisplayScale, Monitor, {});
		Before->CarrySizesOverScaling(DisplayScale, Monitor, {});
		float Normalized = 0.0f;
		float Value = 0.0f;
		float Min = 0.0f;
		float Max = 0.0f;
		Before->GetResolutionScaleInformationEx(Normalized, Value, Min, Max);
		return Value;
	};
	constexpr float Close = 0.01f;
	TestEqual(TEXT("a borderless game draws as many pixels as before"), ScaleAfter(EWindowMode::WindowedFullscreen, 70.0f, 1.75f), 40.0f, Close);
	TestEqual(TEXT("a window too"), ScaleAfter(EWindowMode::Windowed, 100.0f, 1.25f), 80.0f, Close);
	TestEqual(TEXT("never below a third"), ScaleAfter(EWindowMode::WindowedFullscreen, 50.0f, 2.25f), 33.0f, Close);
	TestEqual(TEXT("never raised"), ScaleAfter(EWindowMode::WindowedFullscreen, 30.0f, 1.75f), 30.0f, Close);
	TestEqual(TEXT("full screen was in real pixels already"), ScaleAfter(EWindowMode::Fullscreen, 70.0f, 1.75f), 70.0f, Close);
	TestEqual(TEXT("nothing changes at 100%"), ScaleAfter(EWindowMode::WindowedFullscreen, 70.0f, 1.0f), 70.0f, Close);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDisplayResolutionStartsTest,
	"Mattekar.Settings.DisplayResolution.CarriedOnceOverStarts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDisplayResolutionStartsTest::RunTest(const FString&)
{
	// Starts and saves on a settings file that is only in memory.
	const FString File = TEXT("MattekarDisplayResolutionStartsTest.ini");
	const FString Section = UMattekarGameUserSettings::StaticClass()->GetPathName();
	const TGuardValue<FString> UseFile(GGameUserSettingsIni, File);
	ON_SCOPE_EXIT { GConfig->Remove(File); };
	const auto Store = [&File](const FString& Text)
	{
		FConfigFile Contents;
		Contents.ProcessInputFileContents(Text, File);
		Contents.NoSave = true;
		GConfig->SetFile(File, &Contents);
	};
	const auto Start = [&](float Played)
	{
		// As the engine starts: the defaults, then the file. Its validation, which also reads the real file, stamps the version.
		UMattekarGameUserSettings* Settings = NewObject<UMattekarGameUserSettings>();
		Settings->SetToDefaults();
		Settings->LoadSettings();
		Settings->SetFullscreenMode(EWindowMode::WindowedFullscreen);
		Settings->SetResolutionScaleValueEx(Played);
		Settings->CarrySizesOverScaling(1.75f, FIntPoint(3840, 2160), {});
		float Normalized = 0.0f;
		float Value = 0.0f;
		float Min = 0.0f;
		float Max = 0.0f;
		Settings->GetResolutionScaleInformationEx(Normalized, Value, Min, Max);
		Settings->SaveConfig(CPF_Config, *File, GConfig, false);
		GConfig->SetInt(*Section, TEXT("Version"), 5, File);
		return Value;
	};
	constexpr float Close = 0.01f;
	const FString Header = FString::Printf(TEXT("[%s]\nResolutionSizeX=3840\nResolutionSizeY=2160\nFullscreenMode=1\n"), *Section);

	Store(FString());
	TestEqual(TEXT("a new player keeps the render scale on the first start"), Start(70.0f), 70.0f, Close);
	TestEqual(TEXT("and on the second"), Start(70.0f), 70.0f, Close);

	Store(Header + TEXT("Version=5\n"));
	TestEqual(TEXT("a file from before display scaling is carried over"), Start(70.0f), 40.0f, Close);
	TestEqual(TEXT("once"), Start(40.0f), 40.0f, Close);

	Store(Header + TEXT("Version=5\nbSizesInRealPixels=False\n"));
	TestEqual(TEXT("one 2026.12.31.1 saved for a new player is not"), Start(70.0f), 70.0f, Close);

	Store(Header);
	TestEqual(TEXT("nor one without a version, which the engine drops"), Start(70.0f), 70.0f, Close);
	TestEqual(TEXT("on the next start either"), Start(70.0f), 70.0f, Close);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDisplayResolutionRowTest,
	"Mattekar.UI.Settings.ResolutionFollowsDisplayMode",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDisplayResolutionRowTest::RunTest(const FString&)
{
	AddExpectedMessage(TEXT("is not a valid local player"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains,
		-1, false);
	FHudLayoutTestViewport Viewport;
	UAcSettingsWidget* Widget = CreateWidget<UAcSettingsWidget>(Viewport.World, UAcSettingsWidget::StaticClass());
	if (!TestNotNull(TEXT("the Settings shell is built"), Widget))
	{
		return false;
	}
	ON_SCOPE_EXIT { Widget->RemoveFromParent(); };
	FAcSettingsWidgetTestAccess::Initialize(*Widget);
	UMattekarSettingsSubsystem* Settings = NewObject<UMattekarSettingsSubsystem>(NewObject<UGameInstance>());
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>(Settings);
	FMattekarEngineSettingsValues Values;
	Values.DesktopResolution = TestDesktop;
	Values.SetDisplayMode(1);
	Model->SetEngineCommitted(Values);
	FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, Model);
	Settings->SetPreviewSuspended(true);
	Widget->SetSettingsSubsystem(Settings);
	ON_SCOPE_EXIT
	{
		Widget->SetSettingsSubsystem(nullptr);
		FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, nullptr);
		Settings->SetPreviewSuspended(false);
	};
	Widget->ShowSettings(true, TEXT("Graphics"));

	const auto Check = [this, Widget](const TCHAR* Mode, const TCHAR* Value, bool bCanChange)
	{
		UAcUiStepper* Row = Cast<UAcUiStepper>(Widget->WidgetTree->FindWidget(TEXT("ResolutionChoice")));
		const UTextBlock* Caption = Cast<UTextBlock>(Widget->WidgetTree->FindWidget(TEXT("ResolutionDescription")));
		if (!TestNotNull(TEXT("the Resolution row"), Row) || !TestNotNull(TEXT("its description"), Caption))
		{
			return;
		}
		TestEqual(FString::Printf(TEXT("%s shows"), Mode), Row->GetChoiceBlock()->GetText().ToString(), FString(Value));
		TestEqual(FString::Printf(TEXT("%s's Previous arrow"), Mode), Row->GetDecreaseButton()->GetIsEnabled(), bCanChange);
		TestEqual(FString::Printf(TEXT("%s's Next arrow"), Mode), Row->GetIncreaseButton()->GetIsEnabled(), bCanChange);
		TestEqual(FString::Printf(TEXT("%s's description names Borderless"), Mode),
			Caption->GetText().ToString().StartsWith(TEXT("Borderless always uses the desktop resolution")), !bCanChange);
	};
	Check(TEXT("Borderless"), TEXT("3840 x 2160 (desktop)"), false);
	Settings->AdjustDraftChoice(TEXT("Resolution"), -1);
	Settings->SetDraftResolution(FIntPoint(1280, 720));
	TestFalse(TEXT("the locked row changes nothing"), Model->IsDirty());
	Check(TEXT("Borderless, asked to change"), TEXT("3840 x 2160 (desktop)"), false);

	Settings->AdjustDraftChoice(TEXT("DisplayMode"), 1);
	Check(TEXT("Windowed"), TEXT("2560 x 1440 *"), true);
	Settings->AdjustDraftChoice(TEXT("Resolution"), -1);
	TestTrue(TEXT("Previous goes to a smaller window"), Model->GetDraftEngine().Resolution.X < 2560);
	const FIntPoint Picked = Model->GetDraftEngine().Resolution;
	Settings->AdjustDraftChoice(TEXT("DisplayMode"), -1);
	Check(TEXT("Borderless again"), TEXT("3840 x 2160 (desktop)"), false);
	TestFalse(TEXT("which is where the settings started"), Model->IsDirty());
	Settings->AdjustDraftChoice(TEXT("DisplayMode"), -1);
	Check(TEXT("Fullscreen"), TEXT("3840 x 2160"), true);
	Settings->SetDraftDisplayMode(2);
	TestEqual(TEXT("Windowed is back at the size picked for it"), Model->GetDraftEngine().Resolution, Picked);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
