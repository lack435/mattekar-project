#include "AcBridgeEditorModule.h"
#include "AcBridgeEditorModuleInternal.h"

#include "AcBridgeToolset.h"
#include "AcEditorConsole.h"
#include "AcEditorWindowPlacement.h"
#include "AcFrameRecorder.h"
#include "AcFreeCameraCommand.h"
#include "AcImportPathScrub.h"
#include "AcDungeonAtlasPanel.h"
#include "AcItemStudioPanel.h"
#include "AcLightSlotEdit.h"
#include "AcNiagaraEditBatchToolset.h"
#include "AcPieCompileThrottleGuard.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "Misc/ConfigCacheIni.h"
#include "Modules/ModuleManager.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "ToolMenus.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "AcBridgeEditor"

using AcBridgeEditorModulePrivate::AcBridgeHarnessTabName;
using AcBridgeEditorModulePrivate::FHarnessRunResult;
using AcBridgeEditorModulePrivate::FStackRunResult;

/** Tools > AcBridge > Light Slot Editor: open the slot editor (#2928) in the running play session, and
 *  say why when it will not open (the world not streamed yet). */
static void AcOpenLightSlotEditor()
{
	UWorld* World = GEditor ? GEditor->PlayWorld.Get() : nullptr;
	if (!World) { return; }
	TSharedPtr<FJsonObject> Status;
	const FString Reply = AcControlLightSlotEdit(*World, TEXT("open"), FString());
	bool bOpen = false;
	FString Why;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Reply), Status) || !Status.IsValid() ||
		(Status->TryGetBoolField(TEXT("open"), bOpen) && bOpen))
	{
		return;
	}
	if (!Status->TryGetStringField(TEXT("message"), Why)) { Status->TryGetStringField(TEXT("error"), Why); }
	FNotificationInfo Info(FText::FromString(FString::Printf(TEXT("Light Slot Editor: %s"), *Why)));
	Info.ExpireDuration = 6.0f;
	FSlateNotificationManager::Get().AddNotification(Info);
}

void FAcBridgeEditorModule::StartupModule()
{
	AcEditorConsole::Initialize();
	HarnessRunResult = MakeShared<FHarnessRunResult, ESPMode::ThreadSafe>();
	StackRunResult = MakeShared<FStackRunResult, ESPMode::ThreadSafe>();
	GConfig->GetBool(
		TEXT("AcBridge.StackToolbar"), TEXT("LaunchWithDecal"),
		bLaunchWithDecal, GEditorPerProjectIni);
	InitializeStackBackend();
	// ADR 0044: the option keys are the names stack/editor_stack_control.py accepts.
	RenderPolicyOptions.Add(MakeShared<FString>(TEXT("visible-render")));
	RenderPolicyOptions.Add(MakeShared<FString>(TEXT("visible-sim-only")));
	RenderPolicyOptions.Add(MakeShared<FString>(TEXT("hidden-sim-only")));
	FString SavedRenderPolicy;
	GConfig->GetString(
		TEXT("AcBridge.StackToolbar"), TEXT("RenderPolicy"),
		SavedRenderPolicy, GEditorPerProjectIni);
	SelectedRenderPolicy = RenderPolicyOptions[0];
	for (const TSharedPtr<FString>& Option : RenderPolicyOptions)
	{
		if (*Option == SavedRenderPolicy)
		{
			SelectedRenderPolicy = Option;
		}
	}
	AutoMirrorAssertMode = FPlatformMisc::GetEnvironmentVariable(TEXT("AC_HARNESS_AUTO_ASSERT"));
	if (!AutoMirrorAssertMode.IsEmpty())
	{
		const double Now = FPlatformTime::Seconds();
		AutoMirrorAssertNextCheck = Now + 2.0;
		// Absolute cap for the PIE world to appear (editor first-boot asset/shader
		// work can be slow); the assert window (60 s, 90 s live) arms once PIE exists.
		AutoMirrorPieDeadline = Now + 300.0;
	}
	HarnessTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateRaw(this, &FAcBridgeEditorModule::TickHarness));
	// Imports into committed content drop their machine-specific source paths before the
	// importer saves, so the public-export guard never sees them (#1700).
	UAcImportPathScrub::RegisterAutoScrub();
	if (!IsRunningCommandlet())
	{
		PieCompileThrottleGuard = MakeUnique<FAcPieCompileThrottleGuard>();
		WindowPlacement = MakeUnique<FAcEditorWindowPlacement>();
		AcFreeCameraCommand::Register();
	}
	if (!IsRunningCommandlet() && UToolsetRegistry::IsAvailable())
	{
		UToolsetRegistry::RegisterToolsetClass(UAcBridgeToolset::StaticClass());
		bToolsetRegistered = true;
		bNiagaraEditBatchRegistered = UAcNiagaraEditBatchToolset::Register();
	}
	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(
		AcBridgeHarnessTabName,
		FOnSpawnTab::CreateRaw(this, &FAcBridgeEditorModule::SpawnHarnessTab))
		.SetDisplayName(LOCTEXT("AcBridgeHarnessTab", "AcBridge Harness"))
		.SetTooltipText(LOCTEXT("AcBridgeHarnessTooltip", "Run Mattekar bridge regression harness checks."))
		.SetMenuType(ETabSpawnerMenuType::Hidden);
	AcItemStudioPanel::Register();
	AcDungeonAtlasPanel::Register();
	UToolMenus::RegisterStartupCallback(
		FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FAcBridgeEditorModule::RegisterMenus));
}

void FAcBridgeEditorModule::ShutdownModule()
{
	PieCompileThrottleGuard.Reset();
	WindowPlacement.Reset();
	AcFreeCameraCommand::Unregister();
	AcFrameRecorder::Shutdown();
	AcEditorConsole::Shutdown();
	UAcImportPathScrub::UnregisterAutoScrub();
	UToolMenus::UnRegisterStartupCallback(this);
	UToolMenus::UnregisterOwner(this);
	if (HarnessTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(HarnessTickerHandle);
		HarnessTickerHandle.Reset();
	}
	if (TSharedPtr<SDockTab> Tab =
		FGlobalTabmanager::Get()->FindExistingLiveTab(FTabId(AcBridgeHarnessTabName)))
	{
		Tab->RequestCloseTab();
	}
	HarnessOutput.Reset();
	bHarnessRunning = false;
	if (HarnessTask.IsValid())
	{
		HarnessTask.Wait();
	}
	HarnessRunResult.Reset();
	if (StackTask.IsValid())
	{
		StackTask.Wait();
	}
	StackRunResult.Reset();
	FPlatformMisc::SetEnvironmentVar(TEXT("AC_BRIDGE_TEST_SECTION"), TEXT(""));
	FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(AcBridgeHarnessTabName);
	AcItemStudioPanel::Unregister();
	AcDungeonAtlasPanel::Unregister();
	// Whether or not the toolset registered: ac.Niagara.LiftFrameRate exists either way.
	UAcNiagaraEditBatchToolset::RestoreFrameRate();
	if (bNiagaraEditBatchRegistered)
	{
		UAcNiagaraEditBatchToolset::Unregister();
		bNiagaraEditBatchRegistered = false;
	}
	if (bToolsetRegistered)
	{
		UToolsetRegistry::UnregisterToolsetClass(UAcBridgeToolset::StaticClass());
		bToolsetRegistered = false;
	}
}

void FAcBridgeEditorModule::RegisterMenus()
{
	FToolMenuOwnerScoped OwnerScoped(this);
	UToolMenu* Menu = UToolMenus::Get()->ExtendMenu(TEXT("LevelEditor.MainMenu.Tools"));
	FToolMenuSection& Section = Menu->FindOrAddSection(TEXT("AcBridge"));
	Section.Label = LOCTEXT("AcBridgeMenuSection", "AcBridge");
	Section.AddEntry(FToolMenuEntry::InitMenuEntry(
		TEXT("AcBridgeHarness"),
		LOCTEXT("OpenAcBridgeHarness", "AcBridge Harness"),
		LOCTEXT("OpenAcBridgeHarnessTooltip", "Open the live bridge regression harness panel."),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateRaw(this, &FAcBridgeEditorModule::OpenHarnessTab))));
	Section.AddEntry(FToolMenuEntry::InitMenuEntry(
		TEXT("AcItemStudio"),
		LOCTEXT("OpenAcItemStudio", "Item Studio"),
		LOCTEXT("OpenAcItemStudioTooltip", "Inspect Remastered items under studio lights during PIE."),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateStatic(&AcItemStudioPanel::Open))));
	Section.AddEntry(FToolMenuEntry::InitMenuEntry(
		TEXT("AcDungeonAtlas"),
		LOCTEXT("OpenAcDungeonAtlas", "Dungeon Atlas"),
		LOCTEXT("OpenAcDungeonAtlasTooltip", "Audit a dungeon finish set and walk its open families in Play in Editor."),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateStatic(&AcDungeonAtlasPanel::Open))));
	Section.AddEntry(FToolMenuEntry::InitMenuEntry(
		TEXT("AcLightSlotEditor"),
		LOCTEXT("OpenAcLightSlotEditor", "Light Slot Editor"),
		LOCTEXT("OpenAcLightSlotEditorTooltip",
			"Place and tune the authored rooms' light slots in the running play session (ac.LightSlotEdit)."),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateStatic(&AcOpenLightSlotEditor),
			FCanExecuteAction::CreateLambda([] { return GEditor && GEditor->PlayWorld; }))));

	UToolMenu* PlayToolbar = UToolMenus::Get()->ExtendMenu(
		TEXT("LevelEditor.LevelEditorToolBar.PlayToolBar"));
	FToolMenuSection& StackSection = PlayToolbar->AddSection(
		TEXT("AcBridgeStack"), TAttribute<FText>(),
		FToolMenuInsert(TEXT("Play"), EToolMenuInsertType::After));
	StackSection.AddEntry(FToolMenuEntry::InitWidget(
		TEXT("AcBridgeStackControls"), MakeStackToolbarWidget(), FText::GetEmpty(), true));
}

IMPLEMENT_MODULE(FAcBridgeEditorModule, AcBridgeEditor)

#undef LOCTEXT_NAMESPACE
