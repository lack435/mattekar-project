#include "AcBridgeEditorModule.h"
#include "AcBridgeEditorModuleInternal.h"

#include "AcBridgeReaderTypes.h"
#include "AcBridgeToolset.h"

#include "Async/Async.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "AcBridgeEditor"

using AcBridgeEditorModulePrivate::AcBridgeHarnessTabName;
using AcBridgeEditorModulePrivate::FHarnessRunResult;
using AcBridgeEditorModulePrivate::RepoRoot;
using AcBridgeEditorModulePrivate::IsProductionBridgePresent;

void FAcBridgeEditorModule::OpenHarnessTab()
{
	FGlobalTabmanager::Get()->TryInvokeTab(AcBridgeHarnessTabName);
}

TSharedRef<SDockTab> FAcBridgeEditorModule::SpawnHarnessTab(const FSpawnTabArgs&)
{
	TSharedPtr<SMultiLineEditableTextBox> Output;
	TSharedRef<SDockTab> Tab = SNew(SDockTab)
		.TabRole(ETabRole::NomadTab)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(8.0f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("HarnessIntro", "Runs against the existing acclient + acbridge shared-memory section. These tools never launch or close the client."))
				.AutoWrapText(true)
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(8.0f, 0.0f, 8.0f, 8.0f)
			[
				SNew(SUniformGridPanel)
				.SlotPadding(4.0f)
				+ SUniformGridPanel::Slot(0, 0)
				[
					SNew(SButton)
					.Text(LOCTEXT("RunLiveSmoke", "Live Smoke"))
					.ToolTipText(LOCTEXT("RunLiveSmokeTooltip", "Check bridge protocol, liveness, player, and input release."))
					.IsEnabled_Lambda([this]() { return !bHarnessRunning; })
					.OnClicked_Raw(this, &FAcBridgeEditorModule::RunLiveSmoke)
				]
				+ SUniformGridPanel::Slot(1, 0)
				[
					SNew(SButton)
					.Text(LOCTEXT("RunCombatOne", "Combat x1"))
					.ToolTipText(LOCTEXT("RunCombatOneTooltip", "Run one live combat regression attempt in a safe training area."))
					.IsEnabled_Lambda([this]() { return !bHarnessRunning; })
					.OnClicked_Raw(this, &FAcBridgeEditorModule::RunCombatOne)
				]
				+ SUniformGridPanel::Slot(2, 0)
				[
					SNew(SButton)
					.Text(LOCTEXT("RunCombatThree", "Combat x3"))
					.ToolTipText(LOCTEXT("RunCombatThreeTooltip", "Run three live combat regression attempts in a safe training area."))
					.IsEnabled_Lambda([this]() { return !bHarnessRunning; })
					.OnClicked_Raw(this, &FAcBridgeEditorModule::RunCombatThree)
				]
				+ SUniformGridPanel::Slot(3, 0)
				[
					SNew(SButton)
					.Text(LOCTEXT("RunFixtureReplay", "Replay Fixture"))
					.ToolTipText(LOCTEXT("RunFixtureReplayTooltip", "Validate the committed synthetic combat fixture offline."))
					.IsEnabled_Lambda([this]() { return !bHarnessRunning; })
					.OnClicked_Raw(this, &FAcBridgeEditorModule::RunFixtureReplay)
				]
				+ SUniformGridPanel::Slot(0, 1)
				[
					SNew(SButton)
					.Text(LOCTEXT("RunSyntheticMirror", "Synthetic Mirror"))
					.ToolTipText(LOCTEXT("RunSyntheticMirrorTooltip", "Publish the committed fixture into the editor-only test section."))
					.IsEnabled_Lambda([this]() { return !bHarnessRunning; })
					.OnClicked_Raw(this, &FAcBridgeEditorModule::RunSyntheticMirror)
				]
				+ SUniformGridPanel::Slot(1, 1)
				[
					SNew(SButton)
					.Text(LOCTEXT("RunCombatMissile", "Combat x1 (Missile)"))
					.ToolTipText(LOCTEXT("RunCombatMissileTooltip", "Run one live combat attempt asserting the player enters a missile stance (equip a bow/crossbow first)."))
					.IsEnabled_Lambda([this]() { return !bHarnessRunning; })
					.OnClicked_Raw(this, &FAcBridgeEditorModule::RunCombatMissile)
				]
				+ SUniformGridPanel::Slot(2, 1)
				[
					SNew(SButton)
					.Text(LOCTEXT("ShowMirrorStatus", "Mirror Status"))
					.ToolTipText(LOCTEXT("ShowMirrorStatusTooltip", "Show current UE mirror, streaming, overlay, marker, and native HUD assertion state."))
					.IsEnabled_Lambda([this]() { return !bHarnessRunning; })
					.OnClicked_Raw(this, &FAcBridgeEditorModule::ShowMirrorStatus)
				]
			]
			+ SVerticalBox::Slot()
			.FillHeight(1.0f)
			.Padding(8.0f)
			[
				SAssignNew(Output, SMultiLineEditableTextBox)
				.IsReadOnly(true)
				.Text(LOCTEXT("HarnessOutputInitial", "Choose a harness check to run."))
			]
		];
	HarnessOutput = Output;
	return Tab;
}

FReply FAcBridgeEditorModule::RunLiveSmoke()
{
	RunHarness(TEXT("Live Smoke"), TEXT("tools/harness/live_smoke.py"), TEXT("--duration 1"));
	return FReply::Handled();
}

FReply FAcBridgeEditorModule::RunCombatOne()
{
	RunHarness(TEXT("Combat x1"), TEXT("tools/harness/combat_harness.py"), TEXT("--attempts 1 --hold 5 --post-wait 2"));
	return FReply::Handled();
}

FReply FAcBridgeEditorModule::RunCombatThree()
{
	RunHarness(TEXT("Combat x3"), TEXT("tools/harness/combat_harness.py"), TEXT("--attempts 3 --hold 5 --post-wait 2 --between 1"));
	return FReply::Handled();
}

FReply FAcBridgeEditorModule::RunCombatMissile()
{
	RunHarness(
		TEXT("Combat x1 (Missile)"),
		TEXT("tools/harness/combat_harness.py"),
		TEXT("--attempts 1 --hold 5 --post-wait 2 --expect-stance missile"));
	return FReply::Handled();
}

FReply FAcBridgeEditorModule::RunFixtureReplay()
{
	RunHarness(
		TEXT("Replay Fixture"),
		TEXT("tools/harness/replay_fixture.py"),
			TEXT("tools/harness/fixtures/synthetic-original-view.json --require-in-world --min-frames 2 --combat-target --require-channels --require-mirror-transitions"));
	return FReply::Handled();
}

FReply FAcBridgeEditorModule::RunSyntheticMirror()
{
	const FAcMirrorStatus Status = UAcBridgeToolset::GetMirrorStatus();
	if (Status.bConnected || IsProductionBridgePresent())
	{
		SetHarnessOutput(TEXT("Synthetic Mirror\n\nRefusing to replace an active bridge connection."));
		return FReply::Handled();
	}
	// The section name comes from the protocol header so it can never drift from
	// the version-namespaced name the publisher derives; pass it explicitly so the
	// reader override and the publisher agree even across a protocol bump.
	const FString HarnessSection = ANSI_TO_TCHAR(AC_BRIDGE_SHMEM_NAME_HARNESS);
	FPlatformMisc::SetEnvironmentVar(TEXT("AC_BRIDGE_TEST_SECTION"), *HarnessSection);
	bSyntheticMirrorRunActive = true;
	RunHarness(
		TEXT("Synthetic Mirror"),
		TEXT("tools/harness/synthetic_shmem.py"),
		FString::Printf(
			TEXT("tools/harness/fixtures/synthetic-original-view.json --duration 30 --frame-interval 1 --ui-events-delay 5 --ui-events-interval 4 --section \"%s\""),
			*HarnessSection));
	return FReply::Handled();
}

FReply FAcBridgeEditorModule::ShowMirrorStatus()
{
	const FAcMirrorStatus Status = UAcBridgeToolset::GetMirrorStatus();
	SetHarnessOutput(FString::Printf(
		TEXT("Mirror Status\n\nconnected: %s\nsection: %s\nin_world: %s\n")
		TEXT("frame: %lld\npublished_objects: %d\nmirrored_actors: %d\n")
		TEXT("real_meshes: %d\nskeletal: %d\nplaceholders: %d\n")
		TEXT("terrain: %d\nscene: %d\nscenery: %d\nenvcells: %d\n")
		TEXT("overlay: %dx%d\nmarkers: %d\n")
		TEXT("radar: %s (%s), contacts: %d/%d, range: %.1f, heading: %.1f, ")
		TEXT("coordinates: %s/%s %.1f EW %.1f NS\n")
		TEXT("target_hud: %s"),
		Status.bConnected ? TEXT("yes") : TEXT("no"),
		*Status.SectionName,
		Status.bInWorld ? TEXT("yes") : TEXT("no"),
		Status.FrameIndex,
		Status.PublishedObjects,
		Status.MirroredActors,
		Status.RealMeshActors,
		Status.SkeletalActors,
		Status.PlaceholderActors,
		Status.TerrainActors,
		Status.SceneActors,
		Status.SceneryActors,
		Status.EnvCellActors,
		Status.OverlayWidth,
		Status.OverlayHeight,
		Status.MarkerActors,
		Status.bRadarVisible ? TEXT("visible") : (Status.bRadarPresent ? TEXT("hidden") : TEXT("absent")),
		*Status.RadarClass,
		Status.RadarContacts,
		Status.RadarSourceCount,
		Status.RadarRange,
		Status.RadarHeadingDegrees,
		Status.bRadarCoordinatesEnabled ? TEXT("enabled") : TEXT("disabled"),
		Status.bRadarCoordinatesValid ? TEXT("valid") : TEXT("invalid"),
		Status.RadarCoordinateEastWest,
		Status.RadarCoordinateNorthSouth,
		Status.bTargetHudPresent ? TEXT("yes") : TEXT("no")));
	return FReply::Handled();
}

void FAcBridgeEditorModule::SetHarnessOutput(const FString& Text)
{
	if (TSharedPtr<SMultiLineEditableTextBox> Output = HarnessOutput.Pin())
	{
		Output->SetText(FText::FromString(Text));
	}
}

bool FAcBridgeEditorModule::TickHarness(float)
{
	TickStackToolbar();
	TickAutoMirrorAssertion();
	if (!bHarnessRunning || !HarnessRunResult.IsValid())
	{
		return true;
	}

	bool bComplete = false;
	bool bStarted = false;
	int32 ReturnCode = -1;
	FString Label;
	FString StdOut;
	FString StdErr;
	{
		FScopeLock Lock(&HarnessRunResult->Mutex);
		bComplete = HarnessRunResult->bComplete;
		if (bComplete)
		{
			HarnessRunResult->bComplete = false;
			bStarted = HarnessRunResult->bStarted;
			ReturnCode = HarnessRunResult->ReturnCode;
			Label = HarnessRunResult->Label;
			StdOut = HarnessRunResult->StdOut;
			StdErr = HarnessRunResult->StdErr;
		}
	}
	if (!bComplete)
	{
		return true;
	}

	bHarnessRunning = false;
	FString Text;
	Text += FString::Printf(TEXT("%s\n"), *Label);
	Text += FString::Printf(TEXT("started: %s\n"), bStarted ? TEXT("yes") : TEXT("no"));
	Text += FString::Printf(TEXT("exit_code: %d\n\n"), ReturnCode);
	if (!StdOut.IsEmpty())
	{
		Text += TEXT("[stdout]\n");
		Text += StdOut;
		if (!Text.EndsWith(TEXT("\n")))
		{
			Text += TEXT("\n");
		}
	}
	if (!StdErr.IsEmpty())
	{
		Text += TEXT("\n[stderr]\n");
		Text += StdErr;
		if (!Text.EndsWith(TEXT("\n")))
		{
			Text += TEXT("\n");
		}
	}
	SetHarnessOutput(Text);
	if (bSyntheticMirrorRunActive)
	{
		bSyntheticMirrorRunActive = false;
		FPlatformMisc::SetEnvironmentVar(TEXT("AC_BRIDGE_TEST_SECTION"), TEXT(""));
		UE_LOG(LogAcBridgeHarness, Display,
			TEXT("Synthetic Mirror finished: cleared AC_BRIDGE_TEST_SECTION; ")
			TEXT("the next bridge reconnect targets the production sections again"));
	}
	return true;
}

void FAcBridgeEditorModule::RunHarness(const FString& Label, const FString& Script, const FString& Args)
{
	if (bHarnessRunning || !HarnessRunResult.IsValid())
	{
		return;
	}
	bHarnessRunning = true;
	const FString Root = RepoRoot();
	const FString Params = FString::Printf(TEXT("-B \"%s\" %s"), *Script, *Args);
	SetHarnessOutput(FString::Printf(TEXT("Running %s...\n\npython %s\ncwd: %s"), *Label, *Params, *Root));
	{
		FScopeLock Lock(&HarnessRunResult->Mutex);
		HarnessRunResult->bComplete = false;
		HarnessRunResult->Label = Label;
		HarnessRunResult->StdOut.Reset();
		HarnessRunResult->StdErr.Reset();
	}

	const TSharedRef<FHarnessRunResult, ESPMode::ThreadSafe> Result = HarnessRunResult.ToSharedRef();
	HarnessTask = Async(EAsyncExecution::ThreadPool, [Result, Label, Root, Params]()
	{
		int32 ReturnCode = -1;
		FString StdOut;
		FString StdErr;
		const bool bStarted = FPlatformProcess::ExecProcess(
			TEXT("python"),
			*Params,
			&ReturnCode,
			&StdOut,
			&StdErr,
			*Root);

		FScopeLock Lock(&Result->Mutex);
		Result->bStarted = bStarted;
		Result->ReturnCode = ReturnCode;
		Result->Label = Label;
		Result->StdOut = MoveTemp(StdOut);
		Result->StdErr = MoveTemp(StdErr);
		Result->bComplete = true;
	});
}

#undef LOCTEXT_NAMESPACE
