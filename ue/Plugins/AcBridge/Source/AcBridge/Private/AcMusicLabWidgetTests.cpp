#include "AcMusicLabWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcHudLayoutTestViewport.h"
#include "AcMusicDomain.h"
#include "AcSettingsWidgetTestAccess.h"
#include "AcUiKitConformance.h"
#include "AcUiPanelRegistry.h"
#include "AcUiSlateTestHost.h"
#include "AcUiSettleTestHelpers.h"
#include "AcUiTextCheck.h"
#include "AcUiWindowManager.h"
#include "Blueprint/WidgetTree.h"
#include "Components/TextBlock.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiStepper.h"
#include "Kit/AcUiTextField.h"
#include "Kit/AcUiWindowFrame.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "HAL/IConsoleManager.h"
#include "Widgets/Input/SComboBox.h"

namespace
{
	struct FMusicLabFixture
	{
		FAcUiToolingLayoutScope Tooling;
		FHudLayoutTestViewport Viewport;
		UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
		UAcMusicLabWidget* Window = CreateWidget<UAcMusicLabWidget>(Viewport.World, UAcMusicLabWidget::StaticClass());

		FMusicLabFixture()
		{
			Manager->Present(Window);
			Window->SetLabOpen(true);
		}

		~FMusicLabFixture()
		{
			Window->RemoveFromParent();
		}

		void Paint() const
		{
			PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
		}

		template <typename WidgetType>
		WidgetType* Find(FName Name) const
		{
			return Cast<WidgetType>(AcUiKitChrome::Resolve(*Window->WidgetTree, Window->GetWindowFrame(), Name.ToString()));
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicLabControlsTest,
	"Mattekar.UI.MusicLab.ControlsAndGalleryIsolation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicLabControlsTest::RunTest(const FString& Parameters)
{
	FMusicLabFixture Fixture;
	UAcUiDropdown* Instrument = Fixture.Find<UAcUiDropdown>(TEXT("MusicLabInstrument"));
	UAcUiStepper* Melody = Fixture.Find<UAcUiStepper>(TEXT("MusicLabMelody"));
	UAcUiDropdown* Biome = Fixture.Find<UAcUiDropdown>(TEXT("MusicLabBiome"));
	UAcUiButton* Record = Fixture.Find<UAcUiButton>(TEXT("MusicLabRecord"));
	UAcUiButton* Restore = Fixture.Find<UAcUiButton>(TEXT("MusicLabRestore"));
	if (!TestNotNull(TEXT("instrument"), Instrument) || !TestNotNull(TEXT("melody"), Melody)
		|| !TestNotNull(TEXT("environment"), Biome) || !TestNotNull(TEXT("record"), Record) || !TestNotNull(TEXT("restore"), Restore))
	{
		return false;
	}
	TestFalse(TEXT("a melody needs an instrument"), Melody->GetIsEnabled());
	TestFalse(TEXT("stopped music cannot be recorded"), Record->GetIsEnabled());
	Instrument->SelectKey(TEXT("1"));
	TestTrue(TEXT("choosing lute enables its melody"), Melody->GetIsEnabled());
	Melody->Step(20);
	TestEqual(TEXT("melodies stop at ten"), Melody->GetValue(), 10);
	Biome->SelectKey(TEXT("1"));
	TestTrue(TEXT("audition gallery pose accepted"), Fixture.Window->ShowGalleryPose(TEXT("audition")));
	TestEqual(TEXT("gallery shows desert"), Biome->GetSelectedKey(), FName(TEXT("2")));
	Biome->SelectKey(TEXT("3"));
	TestEqual(TEXT("gallery input cannot alter its view or live controls"), Biome->GetSelectedKey(), FName(TEXT("2")));
	Fixture.Window->ShowGalleryPose(TEXT("clear"));
	TestEqual(TEXT("clearing pose restores selected forest"), Biome->GetSelectedKey(), FName(TEXT("1")));
	TestEqual(TEXT("clearing pose restores selected melody"), Melody->GetValue(), 10);
	Restore->OnClicked.Broadcast();
	TestEqual(TEXT("restore returns biome to automatic"), Biome->GetSelectedKey(), FName(TEXT("-1")));
	TestFalse(TEXT("restore turns local instrument off"), Melody->GetIsEnabled());
	FAcMusicLabState State;
	State.bActive = true;
	State.bRecording = true;
	Fixture.Window->ShowState(State);
	TestTrue(TEXT("a recording can be stopped"), Record->GetIsEnabled());
	State.bRecording = false;
	State.bSavingRecording = true;
	Fixture.Window->ShowState(State);
	TestFalse(TEXT("saving prevents a second recording"), Record->GetIsEnabled());
	Fixture.Window->ShowGalleryPose(TEXT("quiet"));
	Fixture.Window->SetLabOpen(false);
	Fixture.Window->SetLabOpen(true);
	TestFalse(TEXT("closing clears the synthetic pose"), Record->GetIsEnabled());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicLabConformanceTest,
	"Mattekar.UI.Kit.Conformance.MusicLab",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicLabConformanceTest::RunTest(const FString& Parameters)
{
	FMusicLabFixture Fixture;
	Fixture.Window->ShowGalleryPose(TEXT("audition"));
	TArray<AcUiKitConformance::FFinding> Findings;
	AcUiKitConformance::Check(*Fixture.Window, Findings);
	for (const AcUiKitConformance::FFinding& Finding : Findings)
	{
		AddError(FString::Printf(TEXT("%s: %s"), *Finding.Widget, *Finding.Rule.ToString()));
	}
	TestEqual(TEXT("no kit findings"), Findings.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicLabMelodyDraftTest,
	"Mattekar.UI.MusicLab.LiveRefreshPreservesMelodyDraft",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicLabMelodyDraftTest::RunTest(const FString& Parameters)
{
	FMusicLabFixture Fixture;
	UAcMusicDomain* Domain = NewObject<UAcMusicDomain>();
	const FAcMusicLabControls Original = Domain->GetLabState().Controls;
	ON_SCOPE_EXIT { Domain->ApplyLabControls(Original); };
	FAcMusicLabControls Controls;
	Controls.Instrument = EAcMusicInstrument::Lute;
	Domain->ApplyLabControls(Controls);
	Fixture.Window->BindDomain(*Domain);
	UAcUiStepper* Melody = Fixture.Find<UAcUiStepper>(TEXT("MusicLabMelody"));
	UAcUiTextField* Field = Melody ? Melody->GetField() : nullptr;
	if (!TestNotNull(TEXT("melody text field"), Field))
	{
		return false;
	}
	Field->SetText(FText::FromString(TEXT("10")));
	for (int32 Index = 0; Index < 5; ++Index)
	{
		Fixture.Window->ShowState(Domain->GetLabState());
	}
	TestEqual(TEXT("periodic refresh preserves uncommitted digits"), Field->GetText().ToString(), FString(TEXT("10")));
	TestEqual(TEXT("typing alone does not select a melody"), Domain->GetLabState().Controls.Melody, 0);
	Field->OnTextCommitted.Broadcast(Field->GetText(), ETextCommit::OnEnter);
	TestEqual(TEXT("committing selects the tenth melody"), Domain->GetLabState().Controls.Melody, 9);
	Fixture.Window->ShowState(Domain->GetLabState());
	TestEqual(TEXT("the committed selection stays visible"), Field->GetText().ToString(), FString(TEXT("10")));
	Controls.Melody = 2;
	Domain->ApplyLabControls(Controls);
	Fixture.Window->ShowState(Domain->GetLabState());
	TestEqual(TEXT("a changed selection still refreshes the field"), Field->GetText().ToString(), FString(TEXT("3")));
	Controls.Melody = 0;
	Domain->ApplyLabControls(Controls);
	Fixture.Window->ShowState(Domain->GetLabState());
	Field->SetText(FText::FromString(TEXT("10")));
	UAcUiButton* Restore = Fixture.Find<UAcUiButton>(TEXT("MusicLabRestore"));
	if (!TestNotNull(TEXT("restore action"), Restore))
	{
		return false;
	}
	Restore->OnClicked.Broadcast();
	TestEqual(TEXT("explicit restore discards a draft even when the model melody is unchanged"), Field->GetText().ToString(), FString(TEXT("1")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicLabDeveloperEntryTest,
	"Mattekar.UI.MusicLab.DeveloperConsoleOnly",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicLabDeveloperEntryTest::RunTest(const FString& Parameters)
{
	FHudLayoutTestViewport Viewport;
	UAcSettingsWidget* Shell = CreateWidget<UAcSettingsWidget>(Viewport.World, UAcSettingsWidget::StaticClass());
	if (!TestNotNull(TEXT("system menu"), Shell))
	{
		return false;
	}
	FAcSettingsWidgetTestAccess::Initialize(*Shell);
	Shell->ShowSystemRoot();
	TestNull(TEXT("the player menu has no developer music entry"), Shell->GetWidgetFromName(TEXT("SystemMusicLab")));
	TestNotNull(TEXT("developers can open Music lab from the console"),
		IConsoleManager::Get().FindConsoleObject(TEXT("ac.MusicMenu")));
	Shell->ReleaseSlateResources(true);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicLabDropdownRefreshTest,
	"Mattekar.UI.MusicLab.LiveRefreshPreservesOpenDropdown",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicLabDropdownRefreshTest::RunTest(const FString& Parameters)
{
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: popup checks skipped"));
		return true;
	}
	FMusicLabFixture Fixture;
	// A registered virtual window gives menus an actual Slate parent, without an OS window.
	FAcUiSlateTestHost Host(Fixture.Viewport.Layer, FVector2D(1920.0, 1080.0));
	FAcMusicLabState State;
	State.bActive = true;
	State.Controls.DangerOverride = 0.37f;
	Fixture.Window->ShowState(State);
	Host.Prepass();
	for (const TCHAR* Name : {TEXT("MusicLabBiome"), TEXT("MusicLabDanger"), TEXT("MusicLabCreature"), TEXT("MusicLabInstrument")})
	{
		UAcUiDropdown* Dropdown = Fixture.Find<UAcUiDropdown>(Name);
		if (!TestNotNull(FString::Printf(TEXT("%s exists"), Name), Dropdown))
		{
			return false;
		}
		const TSharedRef<SComboBox<TSharedPtr<FString>>> Combo = StaticCastSharedRef<SComboBox<TSharedPtr<FString>>>(Dropdown->TakeWidget());
		ON_SCOPE_EXIT { Combo->SetIsOpen(false, false); };
		Combo->SetIsOpen(true, false);
		if (!TestTrue(FString::Printf(TEXT("%s really opens its popup"), Name), Dropdown->IsOpen()))
		{
			return false;
		}
		const FName SelectedBefore = Dropdown->GetSelectedKey();
		for (int32 Refresh = 0; Refresh < 5; ++Refresh)
		{
			// The domain sends this snapshot every 0.2 seconds, including changing diagnostics.
			State.Diagnostics.PhraseBar = Refresh;
			Fixture.Window->ShowState(State);
			Host.Prepass();
			TestTrue(FString::Printf(TEXT("%s stays open across live refresh %d"), Name, Refresh), Dropdown->IsOpen());
		}
		TestEqual(TEXT("refresh preserves the selected key, including custom tension"), Dropdown->GetSelectedKey(), SelectedBefore);
	}
	UAcUiDropdown* Biome = Fixture.Find<UAcUiDropdown>(TEXT("MusicLabBiome"));
	int32 Changes = 0;
	Biome->OnDropdownKeyChanged().AddLambda([&Changes](UAcUiDropdown&, FName) { ++Changes; });
	const TSharedRef<SComboBox<TSharedPtr<FString>>> Combo = StaticCastSharedRef<SComboBox<TSharedPtr<FString>>>(Biome->TakeWidget());
	ON_SCOPE_EXIT { Combo->SetIsOpen(false, false); Biome->OnDropdownKeyChanged().Clear(); };
	Combo->SetIsOpen(true, false);
	TestTrue(TEXT("the player can select forest after refreshes"), Biome->SelectKey(TEXT("1")));
	TestEqual(TEXT("the selection notifies once"), Changes, 1);
	TestEqual(TEXT("the selected environment is visible"), Biome->GetSelectedKey(), FName(TEXT("1")));
	TestFalse(TEXT("selecting a choice closes the popup"), Biome->IsOpen());
	State.Controls.BiomeOverride = static_cast<int32>(EAcMusicBiome::Snow);
	Fixture.Window->ShowState(State);
	TestEqual(TEXT("a changed model selection still synchronizes"), Biome->GetSelectedKey(), FName(TEXT("3")));
	TestEqual(TEXT("model synchronization does not notify a user selection"), Changes, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicLabTextCheckTest,
	"Mattekar.UI.MusicLab.TextCheckClean",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicLabTextCheckTest::RunTest(const FString& Parameters)
{
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: rendered text checks skipped"));
		return true;
	}
	FMusicLabFixture Fixture;
	for (const TCHAR* Pose : {TEXT("audition"), TEXT("quiet"), TEXT("recording"), TEXT("saving"), TEXT("unavailable")})
	{
		Fixture.Window->ShowGalleryPose(Pose);
		Fixture.Paint();
		TArray<FAcUiTextRun> Runs;
		bool bTruncated = false;
		if (const TSharedPtr<SWidget> Slate = Fixture.Window->GetCachedWidget())
		{
			AcUiTextCheck::CollectSlateRuns(*Slate, FVector2D::ZeroVector, Runs, bTruncated);
		}
		for (const FAcUiTextRun& Run : Runs)
		{
			for (const FAcUiTextFinding& Finding : Run.Findings)
			{
				AddError(FString::Printf(TEXT("%s: '%s' flagged %s"), Pose, *Run.Text, *Finding.Rule.ToString()));
			}
		}
		TestTrue(TEXT("the window supplied readable text"), Runs.Num() >= 8);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicLabResizeTest,
	"Mattekar.UI.MusicLab.ResizableAtRegistryMinimum",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicLabResizeTest::RunTest(const FString& Parameters)
{
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: painted resize checks skipped"));
		return true;
	}
	FMusicLabFixture Fixture;
	Fixture.Paint();
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("MusicLab"));
	if (!TestNotNull(TEXT("panel registry entry"), Descriptor))
	{
		return false;
	}
	FVector2D Size = FVector2D::ZeroVector;
	TestTrue(TEXT("uses registry default size"), Fixture.Window->GetResizableSize(Size) && Size.Equals(Descriptor->DefaultSize, 0.5));
	FAcHudPanelResizeFacts Facts;
	TSharedPtr<SWidget> Target;
	if (TestTrue(TEXT("a visible resize grip"), Fixture.Window->FindLayoutResizePoint(Facts, Target)))
	{
		TestTrue(TEXT("resize respects registry minimum"), Facts.MinimumSize.Equals(Descriptor->MinSize, 0.5));
	}
	return true;
}

// #2495 (#2475's sweep): the Music lab lays out on its first paint, and on the paint that shows a new state (the
// gallery's poses, every layer playing, the music stopping).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSettleMusicLabTest,
	"Mattekar.UI.Settle.MusicLab",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSettleMusicLabTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted settle checks are skipped"));
		return true;
	}
	// Opened with no paint between: the first step's paint is the window's first.
	FMusicLabFixture Fixture;
	FAcMusicLabState Playing;
	Playing.bActive = true;
	Playing.Danger = 0.6f;
	Playing.Diagnostics.AmbientVoices = 2;
	Playing.Diagnostics.CreatureVoices = 1;
	Playing.Diagnostics.DangerVoices = 1;
	Playing.Diagnostics.InstrumentVoices = 1;
	TArray<AcUiSettleTests::FStep> Steps;
	Steps.Add({TEXT("open, the music stopped"), []() {}});
	Steps.Add({TEXT("the audition pose"), [&]() { Fixture.Window->ShowGalleryPose(TEXT("audition")); }});
	Steps.Add({TEXT("the unavailable pose"), [&]() { Fixture.Window->ShowGalleryPose(TEXT("unavailable")); }});
	Steps.Add({TEXT("every layer playing"), [&]()
	{
		Fixture.Window->ShowGalleryPose(TEXT("clear"));
		Fixture.Window->ShowState(Playing);
	}});
	Steps.Add({TEXT("the music stops"), [&]() { Fixture.Window->ShowState(FAcMusicLabState()); }});
	AcUiSettleTests::CheckSteps(*this, *Fixture.Window, [&Fixture]() { Fixture.Paint(); }, Steps);
	return true;
}

#endif
