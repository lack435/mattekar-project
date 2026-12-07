#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"
#include "Async/Future.h"
#include "Containers/Ticker.h"
#include "Templates/UniquePtr.h"
#include "Types/SlateEnums.h"

#include "AcBridgeEditorModuleInternal.h"

template <typename OptionType> class SComboBox;

class FSpawnTabArgs;
class FReply;
class FText;
class SDockTab;
class SMultiLineEditableTextBox;
class SWidget;
class UAcMapModel;
class UMattekarMapSubsystem;
struct FAcMapPlayerState;
struct FAcMirrorStatus;
struct FSlateColor;
struct EVisibility;
enum class ECheckBoxState : uint8;

// Editor-only module: registers the AcBridge MCP toolset with Unreal's Toolset
// Registry (the ModelContextProtocol plugin), so an AI agent can inspect what the
// mirror actually spawned in the live editor/PIE world. The implementation is split
// across cohesive TUs (this header, AcBridgeEditorModule.cpp lifecycle/menus, and the
// Toolbar / Harness / AutoMirror units).
class FAcPieCompileThrottleGuard;

class FAcBridgeEditorModule : public IModuleInterface
{
	// Keeps PIE ticking while the editor compiles assets (#4069; AcPieCompileThrottleGuard.h).
	TUniquePtr<FAcPieCompileThrottleGuard> PieCompileThrottleGuard;
	TWeakPtr<SMultiLineEditableTextBox> HarnessOutput;
	bool bHarnessRunning = false;
	TSharedPtr<AcBridgeEditorModulePrivate::FHarnessRunResult, ESPMode::ThreadSafe> HarnessRunResult;
	TFuture<void> HarnessTask;
	FTSTicker::FDelegateHandle HarnessTickerHandle;
	FString AutoMirrorAssertMode;
	double AutoMirrorAssertDeadline = 0.0;
	double AutoMirrorAssertNextCheck = 0.0;
	double AutoMirrorPlayRetry = 0.0;
	double AutoMirrorPieDeadline = 0.0;    // absolute limit for PIE to come up at all
	bool bAutoMirrorDeadlineArmed = false; // assert deadline set once, when the PIE world appears
	bool bAutoCursorProbeSubmitted = false;
	bool bAutoCursorProbePassed = false;
	bool bAutoMapPointerProbeSubmitted = false;
	bool bAutoMapPointerProbePassed = false;
	bool bAutoMapMarkerProbeSubmitted = false;
	bool bAutoMapMarkerProbePassed = false;
	bool bAutoMapMarkerProbeNotReadyLogged = false;
	bool bAutoInventoryProbeSubmitted = false;
	bool bAutoInventoryComparisonSelected = false;
	bool bAutoCharacterSheetDefaultObserved = false;
	bool bAutoCharacterSheetProbeSubmitted = false;
	bool bAutoCharacterSheetScreenshotRequested = false;
	bool bAutoCharacterIdleBaselineCaptured = false;
	bool bAutoSettingsProbeSubmitted = false;
	bool bAutoSettingsScalePreviewed = false;
	bool bAutoSettingsResolvedObserved = false;
	bool bAutoSettingsScreenshotRequested = false;
	bool bAutoSettingsClosed = false;
	double AutoSettingsScreenshotDeadline = 0.0;
	bool bAutoPreWorldRosterScreenshotRequested = false;
	double AutoPreWorldRosterScreenshotDeadline = 0.0;
	bool bAutoPreWorldSettingsOpened = false;
	bool bAutoPreWorldSettingsPreviewed = false;
	bool bAutoPreWorldSettingsScreenshotRequested = false;
	double AutoPreWorldSettingsScreenshotDeadline = 0.0;
	bool bAutoPreWorldSettingsClosed = false;
	bool bAutoPreWorldCreationSubmitted = false;
	bool bAutoPreWorldCreationScreenshotRequested = false;
	double AutoPreWorldCreationScreenshotDeadline = 0.0;
	bool bAutoPreWorldCreationCancelled = false;
	double AutoCharacterIdleDeadline = 0.0;
	int64 AutoCharacterIdleSnapshotApplies = 0;
	int64 AutoCharacterIdleContentRebuilds = 0;
	bool bAutoInventoryIdleBaselineCaptured = false;
	double AutoInventoryIdleDeadline = 0.0;
	int64 AutoInventoryIdleContentApplies = 0;
	int64 AutoInventoryIdleContentRebuilds = 0;
	bool bSyntheticMirrorRunActive = false;
	TSharedPtr<AcBridgeEditorModulePrivate::FStackRunResult, ESPMode::ThreadSafe> StackRunResult;
	TFuture<void> StackTask;
	bool bStackTaskRunning = false;
	bool bStackOperationRunning = false;
	bool bStackStatusKnown = false;
	bool bAceReachable = false;
	bool bClientRunning = false;
	bool bMultipleClients = false;
	bool bBridgeInjected = false;
	bool bDecalInjected = false;
	bool bBridgeConnected = false;
	bool bClientInWorld = false;
	int32 ClientCount = 0;
	bool bLaunchWithDecal = false;
	bool bSavedNativeLoadDecal = false;
	bool bNativeDecalInstalled = false;
	bool bNativeDecalHostInstalled = false;
	bool bNativeDecalSaveFailed = false;
	// ADR 0044 render policy (visible-render / visible-sim-only / hidden-sim-only). The
	// selection is the launch preference (persisted) AND, while a bridged client is up,
	// the live policy: choosing one flips the client through the action mailbox, and the
	// status poll writes the observed policy back so the dropdown never lies.
	TArray<TSharedPtr<FString>> RenderPolicyOptions;
	TSharedPtr<FString> SelectedRenderPolicy;
	TSharedPtr<SComboBox<TSharedPtr<FString>>> RenderPolicyComboBox;
	FString ObservedRenderPolicy;
	bool bToolsetRegistered = false;
	// The Niagara edit batch toolset (#4851; AcNiagaraEditBatchToolset.h), when the Niagara toolsets are available.
	bool bNiagaraEditBatchRegistered = false;
	double NextStackStatusPoll = 0.0;
	FString StackOperationLabel;
	FString LastStackResult;

	// Lifecycle + menu registration (AcBridgeEditorModule.cpp).
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	void RegisterMenus();

	// Play-toolbar stack controls (AcBridgeEditorModuleToolbar.cpp).
	void InitializeStackBackend();
	TSharedRef<SWidget> MakeStackToolbarWidget();
	TSharedRef<SWidget> MakeStackBackendMenu();
	void SelectStackBackend(bool bNative);
	TSharedRef<SWidget> MakeOriginalViewSourceMenu();
	void RefreshNativeDecalAvailability();
	EVisibility GetRetailControlVisibility() const;
	EVisibility GetClientControlVisibility() const;
	bool CanBuildBridge() const;
	bool CanToggleInjection() const;
	bool CanToggleClient() const;
	FText GetInjectionButtonText() const;
	FText GetInjectionButtonTooltip() const;
	FText GetClientButtonText() const;
	FText GetClientButtonTooltip() const;
	bool CanChangeDecal() const;
	FText GetDecalLabel() const;
	FText GetDecalTooltip() const;
	ECheckBoxState GetDecalCheckState() const;
	void SetDecalCheckState(ECheckBoxState State);
	bool CanChangeRenderPolicy() const;
	FText GetRenderPolicyLabel() const;
	FText GetRenderPolicyTooltip() const;
	TSharedRef<SWidget> MakeRenderPolicyOption(TSharedPtr<FString> Option) const;
	void OnRenderPolicySelected(TSharedPtr<FString> Option, ESelectInfo::Type SelectInfo);
	void SyncRenderPolicyFromStatus();
	FText GetStackStatusText() const;
	FSlateColor GetStackStatusColor() const;
	FText GetStackStatusTooltip() const;
	FReply BuildBridge();
	FReply ToggleInjection();
	FReply ToggleClient();
	void RunStackCommand(
		const FString& Label,
		const FString& Command,
		bool bWithDecal = false,
		const FString& ExtraArguments = FString());
	void TickStackToolbar();

	// Harness panel (AcBridgeEditorModuleHarness.cpp).
	void OpenHarnessTab();
	TSharedRef<SDockTab> SpawnHarnessTab(const FSpawnTabArgs&);
	FReply RunLiveSmoke();
	FReply RunCombatOne();
	FReply RunCombatThree();
	FReply RunCombatMissile();
	FReply RunFixtureReplay();
	FReply RunSyntheticMirror();
	FReply ShowMirrorStatus();
	void SetHarnessOutput(const FString& Text);
	bool TickHarness(float);
	void RunHarness(const FString& Label, const FString& Script, const FString& Args);

	// Unattended AC_HARNESS_AUTO_ASSERT drive/observe loop (AcBridgeEditorModuleAutoMirror.cpp).
	// TickAutoMirrorAssertion is the orchestrator; the rest are its extracted per-concern
	// steps (map/cursor probes, per-mode pass evaluation, PASS/FAIL logging).
	void TickAutoMirrorAssertion();
	void RunAutoMirrorMapPointerProbe(UMattekarMapSubsystem& MapSubsystem);
	bool RunAutoMirrorMapMarkerProbe(UMattekarMapSubsystem& MapSubsystem);
	void RunAutoMirrorCursorProbe();
	bool EvaluateAutoMirrorSyntheticAssert(
		const FAcMirrorStatus& Status, double Now, bool bBaseReady, bool bMapReady);
	bool EvaluateAutoMirrorLiveAssert(
		const FAcMirrorStatus& Status, double Now, bool bBaseReady);
	void LogAutoMirrorAssertPass(
		const FAcMirrorStatus& Status, double Now,
		UMattekarMapSubsystem* MapSubsystem, UAcMapModel* MapModel);
	void LogAutoMirrorAssertFail(
		const FAcMirrorStatus& Status, double Now,
		UMattekarMapSubsystem* MapSubsystem, UAcMapModel* MapModel,
		const FAcMapPlayerState& RawMapState, uint32 RawBridgeEpoch, bool bRawMapRead);
};
