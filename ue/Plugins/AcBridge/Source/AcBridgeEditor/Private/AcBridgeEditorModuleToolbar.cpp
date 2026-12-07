#include "AcBridgeEditorModule.h"
#include "AcBridgeEditorModuleInternal.h"

#include "AcBridgeSubsystem.h"
#include "AcLobbyDomain.h"
#include "AcLobbyStore.h"

#include "Async/Async.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Optional.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"
#endif

#define LOCTEXT_NAMESPACE "AcBridgeEditor"

using AcBridgeEditorModulePrivate::FStackRunResult;
using AcBridgeEditorModulePrivate::RepoRoot;

static constexpr TCHAR StackToolbarSection[] = TEXT("AcBridge.StackToolbar");
static constexpr TCHAR StackBackendSetting[] = TEXT("UseNativeBackend");

static IConsoleVariable* FindStackBackendVariable()
{
	return IConsoleManager::Get().FindConsoleVariable(TEXT("ac.NativeBackend"));
}

static bool CanSelectStackBackend()
{
	return !UAcLobbyDomain::GetNativeBackendLaunchOverride().IsSet();
}

static void ApplySavedStackBackend(const FString& ConfigFile)
{
	bool bNative = false;
	if (CanSelectStackBackend() && GConfig->GetBool(StackToolbarSection, StackBackendSetting, bNative, ConfigFile))
	{
		if (IConsoleVariable* Variable = FindStackBackendVariable())
		{
			Variable->Set(bNative ? 1 : 0, ECVF_SetByGameSetting);
		}
	}
}

static bool SaveStackBackend(bool bNative, const FString& ConfigFile)
{
	IConsoleVariable* Variable = FindStackBackendVariable();
	if (!Variable || !CanSelectStackBackend())
	{
		return false;
	}
	Variable->Set(bNative ? 1 : 0, ECVF_SetByConsole);
	GConfig->SetBool(StackToolbarSection, StackBackendSetting, bNative, ConfigFile);
	GConfig->Flush(false, ConfigFile);
	return true;
}

// #7121: which Original View the G key shows, remembered per user. The value is ac.OriginalView.Emulation's:
// 0 the retail client's frame (retail backend only), 1 the emulation. The native backend's emulation is the
// third version, reached through the backend selector.
static constexpr TCHAR OriginalViewSourceSetting[] = TEXT("OriginalViewSource");
static constexpr int32 OriginalViewClientFrame = 0;
static constexpr int32 OriginalViewEmulationSource = 1;

static IConsoleVariable* FindOriginalViewSourceVariable()
{
	return IConsoleManager::Get().FindConsoleVariable(TEXT("ac.OriginalView.Emulation"));
}

static void ApplySavedOriginalViewSource(const FString& ConfigFile)
{
	int32 Source = OriginalViewEmulationSource;
	IConsoleVariable* Variable = FindOriginalViewSourceVariable();
	if (Variable && GConfig->GetInt(StackToolbarSection, OriginalViewSourceSetting, Source, ConfigFile) &&
		(Source == OriginalViewClientFrame || Source == OriginalViewEmulationSource))
	{
		Variable->Set(Source, ECVF_SetByGameSetting);
	}
}

static void SaveOriginalViewSource(int32 Source, const FString& ConfigFile)
{
	if (IConsoleVariable* Variable = FindOriginalViewSourceVariable())
	{
		// Read every tick, so a running retail session switches at once (#7121).
		Variable->Set(Source, ECVF_SetByConsole);
		GConfig->SetInt(StackToolbarSection, OriginalViewSourceSetting, Source, ConfigFile);
		GConfig->Flush(false, ConfigFile);
	}
}

static UAcLobbyDomain* FindPieLobby()
{
	UWorld* World = GEditor ? GEditor->PlayWorld.Get() : nullptr;
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	return Bridge ? Bridge->GetDomain<UAcLobbyDomain>() : nullptr;
}

static UAcLobbyDomain* FindNativePieLobby()
{
	UAcLobbyDomain* Lobby = FindPieLobby();
	return Lobby && Lobby->IsNativeBackend() ? Lobby : nullptr;
}

static TOptional<bool> GetActivePieBackend()
{
	if (const UAcLobbyDomain* Lobby = FindPieLobby())
	{
		return Lobby->IsNativeBackend();
	}
	return {};
}

static bool UsesNativeStackStatus(const TOptional<bool>& ActivePieBackend)
{
	return ActivePieBackend.IsSet() ? ActivePieBackend.GetValue() : UAcLobbyDomain::IsNativeBackendRequested();
}

static FText StackBackendLabel(bool bNative)
{
	return bNative ? LOCTEXT("NativeBackendLabel", "Native") : LOCTEXT("RetailBackendLabel", "Retail");
}

static FText GetStackBackendLabel()
{
	const FText Label = StackBackendLabel(UAcLobbyDomain::IsNativeBackendRequested());
	return CanSelectStackBackend() ? Label : FText::Format(LOCTEXT("StackBackendForcedLabel", "{0} (launch override)"), Label);
}

static bool IsOriginalViewSourceAvailable()
{
	return FindOriginalViewSourceVariable() != nullptr;
}

// The client frame needs the retail client: the running session's backend, else the next one's.
static bool CanShowOriginalViewClientFrame()
{
	return IsOriginalViewSourceAvailable() && !UsesNativeStackStatus(GetActivePieBackend());
}

static bool IsOriginalViewClientFrameChosen()
{
	const IConsoleVariable* Variable = FindOriginalViewSourceVariable();
	return Variable && Variable->GetInt() == OriginalViewClientFrame;
}

static FText GetOriginalViewSourceLabel()
{
	if (!IsOriginalViewSourceAvailable())
	{
		return LOCTEXT("OriginalViewSourceUnavailableLabel", "OV: Emulation");
	}
	if (!CanShowOriginalViewClientFrame())
	{
		return LOCTEXT("OriginalViewNativeLabel", "OV: Native emulation");
	}
	return IsOriginalViewClientFrameChosen() ? LOCTEXT("OriginalViewClientFrameLabel", "OV: Client frame")
		: LOCTEXT("OriginalViewRetailEmulationLabel", "OV: Emulation");
}

static FText GetOriginalViewSourceTooltip()
{
	return LOCTEXT("OriginalViewSourceTooltip",
		"Which Original View G shows. On Retail: the retail client's own frame, or Mattekar's emulation of it; "
		"a change applies at once, also while Original View is up. On Native the emulation is the only one: "
		"choose Native in the backend selector to compare it.");
}

static FText GetStackBackendTooltip()
{
	return CanSelectStackBackend()
		? LOCTEXT("StackBackendTooltip", "Choose the backend for the next Play In Editor session. Running sessions keep their backend.")
		: LOCTEXT("StackBackendForcedTooltip", "This editor's launch arguments fix the backend. Restart without the launch override to change it.");
}

void FAcBridgeEditorModule::InitializeStackBackend()
{
	ApplySavedStackBackend(GEditorPerProjectIni);
	ApplySavedOriginalViewSource(GEditorPerProjectIni);
	bSavedNativeLoadDecal = AcLobbyStore::ReadSavedLoadDecal();
	RefreshNativeDecalAvailability();
}

TSharedRef<SWidget> FAcBridgeEditorModule::MakeStackBackendMenu()
{
	FMenuBuilder Menu(true, nullptr);
	for (const bool bNative : {false, true})
	{
		Menu.AddMenuEntry(StackBackendLabel(bNative), FText::GetEmpty(), FSlateIcon(),
			FUIAction(FExecuteAction::CreateRaw(this, &FAcBridgeEditorModule::SelectStackBackend, bNative),
				FCanExecuteAction::CreateStatic(&CanSelectStackBackend),
				FIsActionChecked::CreateLambda([bNative] { return UAcLobbyDomain::IsNativeBackendRequested() == bNative; })),
			NAME_None, EUserInterfaceActionType::RadioButton);
	}
	return Menu.MakeWidget();
}

TSharedRef<SWidget> FAcBridgeEditorModule::MakeOriginalViewSourceMenu()
{
	FMenuBuilder Menu(true, nullptr);
	Menu.AddMenuEntry(LOCTEXT("OriginalViewClientFrameEntry", "Client frame (Retail)"),
		LOCTEXT("OriginalViewClientFrameEntryTooltip", "The retail client's own rendered frame. Retail backend only."),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateLambda([] { SaveOriginalViewSource(OriginalViewClientFrame, GEditorPerProjectIni); }),
			FCanExecuteAction::CreateStatic(&CanShowOriginalViewClientFrame),
			FIsActionChecked::CreateLambda([] { return CanShowOriginalViewClientFrame() && IsOriginalViewClientFrameChosen(); })),
		NAME_None, EUserInterfaceActionType::RadioButton);
	Menu.AddMenuEntry(LOCTEXT("OriginalViewEmulationEntry", "Emulation"),
		LOCTEXT("OriginalViewEmulationEntryTooltip", "Mattekar's emulation of the retail renderer, on either backend."),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateLambda([] { SaveOriginalViewSource(OriginalViewEmulationSource, GEditorPerProjectIni); }),
			FCanExecuteAction::CreateStatic(&IsOriginalViewSourceAvailable),
			FIsActionChecked::CreateLambda([] { return !CanShowOriginalViewClientFrame() || !IsOriginalViewClientFrameChosen(); })),
		NAME_None, EUserInterfaceActionType::RadioButton);
	return Menu.MakeWidget();
}

void FAcBridgeEditorModule::SelectStackBackend(bool bNative)
{
	if (SaveStackBackend(bNative, GEditorPerProjectIni) && bNative)
	{
		bSavedNativeLoadDecal = AcLobbyStore::ReadSavedLoadDecal();
		RefreshNativeDecalAvailability();
	}
}

void FAcBridgeEditorModule::RefreshNativeDecalAvailability()
{
	bNativeDecalInstalled = !AcLobbyStore::FindDecalInject().IsEmpty();
	bNativeDecalHostInstalled = UAcLobbyDomain::IsNativeDecalHostInstalled();
}

TSharedRef<SWidget> FAcBridgeEditorModule::MakeStackToolbarWidget()
{
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(3.0f, 0.0f)
		[
			SNew(SComboButton)
			.IsEnabled_Static(&CanSelectStackBackend)
			.ToolTipText_Static(&GetStackBackendTooltip)
			.OnGetMenuContent_Raw(this, &FAcBridgeEditorModule::MakeStackBackendMenu)
			.ButtonContent()
			[
				SNew(STextBlock).Text_Static(&GetStackBackendLabel)
			]
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(3.0f, 0.0f)
		[
			SNew(SComboButton)
			.IsEnabled_Static(&IsOriginalViewSourceAvailable)
			.ToolTipText_Static(&GetOriginalViewSourceTooltip)
			.OnGetMenuContent_Raw(this, &FAcBridgeEditorModule::MakeOriginalViewSourceMenu)
			.ButtonContent()
			[
				SNew(STextBlock).Text_Static(&GetOriginalViewSourceLabel)
			]
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(3.0f, 0.0f)
		[
			SNew(SButton)
			.Visibility_Raw(this, &FAcBridgeEditorModule::GetRetailControlVisibility)
			.Text(LOCTEXT("BuildBridgeButton", "Build Bridge"))
			.ToolTipText(LOCTEXT("BuildBridgeTooltip", "Build the Win32 Release bridge. Eject it first if the DLL is loaded."))
			.IsEnabled_Raw(this, &FAcBridgeEditorModule::CanBuildBridge)
			.OnClicked_Raw(this, &FAcBridgeEditorModule::BuildBridge)
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(3.0f, 0.0f)
		[
			SNew(SButton)
			.Visibility_Raw(this, &FAcBridgeEditorModule::GetRetailControlVisibility)
			.Text_Raw(this, &FAcBridgeEditorModule::GetInjectionButtonText)
			.ToolTipText_Raw(this, &FAcBridgeEditorModule::GetInjectionButtonTooltip)
			.IsEnabled_Raw(this, &FAcBridgeEditorModule::CanToggleInjection)
			.OnClicked_Raw(this, &FAcBridgeEditorModule::ToggleInjection)
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(3.0f, 0.0f)
		[
			SNew(SButton)
			.Visibility_Raw(this, &FAcBridgeEditorModule::GetClientControlVisibility)
			.Text_Raw(this, &FAcBridgeEditorModule::GetClientButtonText)
			.ToolTipText_Raw(this, &FAcBridgeEditorModule::GetClientButtonTooltip)
			.IsEnabled_Raw(this, &FAcBridgeEditorModule::CanToggleClient)
			.OnClicked_Raw(this, &FAcBridgeEditorModule::ToggleClient)
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(6.0f, 0.0f, 3.0f, 0.0f)
		[
			SNew(SCheckBox)
			.IsEnabled_Raw(this, &FAcBridgeEditorModule::CanChangeDecal)
			.IsChecked_Raw(this, &FAcBridgeEditorModule::GetDecalCheckState)
			.OnCheckStateChanged_Raw(this, &FAcBridgeEditorModule::SetDecalCheckState)
			.ToolTipText_Raw(this, &FAcBridgeEditorModule::GetDecalTooltip)
			[
				SNew(STextBlock)
				.Text_Raw(this, &FAcBridgeEditorModule::GetDecalLabel)
			]
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(6.0f, 0.0f, 3.0f, 0.0f)
		[
			SAssignNew(RenderPolicyComboBox, SComboBox<TSharedPtr<FString>>)
			.Visibility_Raw(this, &FAcBridgeEditorModule::GetRetailControlVisibility)
			.OptionsSource(&RenderPolicyOptions)
			.InitiallySelectedItem(SelectedRenderPolicy)
			.IsEnabled_Raw(this, &FAcBridgeEditorModule::CanChangeRenderPolicy)
			.ToolTipText_Raw(this, &FAcBridgeEditorModule::GetRenderPolicyTooltip)
			.OnGenerateWidget_Raw(this, &FAcBridgeEditorModule::MakeRenderPolicyOption)
			.OnSelectionChanged_Raw(this, &FAcBridgeEditorModule::OnRenderPolicySelected)
			[
				SNew(STextBlock)
				.Text_Raw(this, &FAcBridgeEditorModule::GetRenderPolicyLabel)
			]
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(8.0f, 0.0f, 3.0f, 0.0f)
		[
			SNew(STextBlock)
			.Text_Raw(this, &FAcBridgeEditorModule::GetStackStatusText)
			.ColorAndOpacity_Raw(this, &FAcBridgeEditorModule::GetStackStatusColor)
			.ToolTipText_Raw(this, &FAcBridgeEditorModule::GetStackStatusTooltip)
		];
}

EVisibility FAcBridgeEditorModule::GetRetailControlVisibility() const
{
	return UAcLobbyDomain::IsNativeBackendRequested() ? EVisibility::Collapsed : EVisibility::Visible;
}

EVisibility FAcBridgeEditorModule::GetClientControlVisibility() const
{
	return bClientRunning ? EVisibility::Visible : GetRetailControlVisibility();
}

bool FAcBridgeEditorModule::CanBuildBridge() const
{
	return !UAcLobbyDomain::IsNativeBackendRequested() && bStackStatusKnown && !bStackTaskRunning && !bBridgeInjected;
}

bool FAcBridgeEditorModule::CanToggleInjection() const
{
	return !UAcLobbyDomain::IsNativeBackendRequested() && bStackStatusKnown && !bStackTaskRunning && bClientRunning &&
		!bMultipleClients;
}

bool FAcBridgeEditorModule::CanToggleClient() const
{
	return bStackStatusKnown && !bStackTaskRunning && !bMultipleClients &&
		(bClientRunning || !UAcLobbyDomain::IsNativeBackendRequested());
}

FText FAcBridgeEditorModule::GetInjectionButtonText() const
{
	return bBridgeInjected
		? LOCTEXT("EjectBridgeButton", "Eject Bridge")
		: LOCTEXT("InjectBridgeButton", "Inject Bridge");
}

FText FAcBridgeEditorModule::GetInjectionButtonTooltip() const
{
	if (bMultipleClients)
	{
		return LOCTEXT("InjectionMultipleTooltip", "Multiple acclient processes are running; close the extra client before controlling injection here.");
	}
	return bBridgeInjected
		? LOCTEXT("EjectBridgeTooltip", "Cleanly unload acbridge.dll and restore the client window.")
		: LOCTEXT("InjectBridgeTooltip", "Inject the built acbridge.dll into the running client.");
}

FText FAcBridgeEditorModule::GetClientButtonText() const
{
	return bClientRunning
		? LOCTEXT("CloseClientButton", "Close AC")
		: LOCTEXT("StartClientButton", "Start AC");
}

FText FAcBridgeEditorModule::GetClientButtonTooltip() const
{
	return bClientRunning
		? LOCTEXT("CloseClientTooltip", "Gracefully close acclient with WM_CLOSE. The editor never task-kills a live client.")
		: LOCTEXT("StartClientTooltip", "Launch, log in, and enter world. Bridge injection remains a separate button.");
}

ECheckBoxState FAcBridgeEditorModule::GetDecalCheckState() const
{
	if (!UAcLobbyDomain::IsNativeBackendRequested())
	{
		return bLaunchWithDecal ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
	}
	const UAcLobbyDomain* Lobby = FindNativePieLobby();
	const bool bChosen = Lobby ? Lobby->IsLoadDecalChosen() : bSavedNativeLoadDecal;
	return bChosen ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void FAcBridgeEditorModule::SetDecalCheckState(ECheckBoxState State)
{
	const bool bLoad = State == ECheckBoxState::Checked;
	if (UAcLobbyDomain::IsNativeBackendRequested())
	{
		if (CanChangeDecal())
		{
			UAcLobbyDomain* Lobby = FindNativePieLobby();
			bNativeDecalSaveFailed = !(Lobby ? Lobby->SetLoadDecal(bLoad) : AcLobbyStore::WriteSavedLoadDecal(bLoad));
			if (!bNativeDecalSaveFailed)
			{
				bSavedNativeLoadDecal = bLoad;
			}
		}
		return;
	}
	bLaunchWithDecal = bLoad;
	GConfig->SetBool(
		StackToolbarSection, TEXT("LaunchWithDecal"),
		bLaunchWithDecal, GEditorPerProjectIni);
}

bool FAcBridgeEditorModule::CanChangeDecal() const
{
	if (!UAcLobbyDomain::IsNativeBackendRequested())
	{
		return true;
	}
	if (const UAcLobbyDomain* Lobby = FindNativePieLobby())
	{
		return Lobby->IsDecalInstalled();
	}
	return bNativeDecalInstalled && bNativeDecalHostInstalled;
}

FText FAcBridgeEditorModule::GetDecalLabel() const
{
	return UAcLobbyDomain::IsNativeBackendRequested()
		? LOCTEXT("NativeLoadDecalLabel", "Load Decal") : LOCTEXT("DecalLaunchLabel", "Decal");
}

FText FAcBridgeEditorModule::GetDecalTooltip() const
{
	if (!UAcLobbyDomain::IsNativeBackendRequested())
	{
		return LOCTEXT("DecalLaunchTooltip", "Inject Decal at acclient process creation on the next Start.");
	}
	if (!CanChangeDecal())
	{
		const UAcLobbyDomain* Lobby = FindNativePieLobby();
		const bool bHostMissing = Lobby ? Lobby->IsDecalHostMissing() : bNativeDecalInstalled && !bNativeDecalHostInstalled;
		return bHostMissing
			? LOCTEXT("NativeDecalHostMissing", "The Mattekar Decal plugin host is missing. Build MattekarPlugins.exe to load plugins in Native PIE.")
			: LOCTEXT("NativeDecalNotInstalled", "Install Decal to load plugins in Native PIE.");
	}
	return bNativeDecalSaveFailed
		? LOCTEXT("NativeDecalSaveFailed", "Mattekar could not save the lobby's Load Decal choice.")
		: LOCTEXT("NativeLoadDecalTooltip", "Use the same saved Load Decal choice as the native lobby and character list.");
}

static FText RenderPolicyDisplayName(const FString& Policy)
{
	if (Policy == TEXT("visible-sim-only"))
	{
		return LOCTEXT("RenderPolicyVisibleSimOnly", "AC: visible, sim only");
	}
	if (Policy == TEXT("hidden-sim-only"))
	{
		return LOCTEXT("RenderPolicyHiddenSimOnly", "AC: hidden, sim only");
	}
	if (Policy == TEXT("hidden-render"))
	{
		return LOCTEXT("RenderPolicyHiddenRender", "AC: hidden, rendering");
	}
	return LOCTEXT("RenderPolicyVisibleRender", "AC: visible, rendering");
}

bool FAcBridgeEditorModule::CanChangeRenderPolicy() const
{
	// Without a client the dropdown is the launch preference; with one the flip goes through
	// the action mailbox, so the bridge must be injected AND publishing. Injected alone is
	// not enough: during the bridge's own init the section is not up yet and the command
	// would fail on a mailbox nobody is reading.
	return !UAcLobbyDomain::IsNativeBackendRequested() && bStackStatusKnown && !bStackTaskRunning && !bMultipleClients &&
		(!bClientRunning || (bBridgeInjected && bBridgeConnected));
}

FText FAcBridgeEditorModule::GetRenderPolicyLabel() const
{
	return RenderPolicyDisplayName(SelectedRenderPolicy.IsValid() ? *SelectedRenderPolicy : FString());
}

FText FAcBridgeEditorModule::GetRenderPolicyTooltip() const
{
	FString Text = TEXT("Sim only stops the client rendering, so the mirror keeps up while the editor "
		"is busy. Hidden also hides the client window. Applies to the running client, or to the next "
		"Start when none is up.");
	if (bClientRunning && !ObservedRenderPolicy.IsEmpty())
	{
		Text += FString::Printf(TEXT("\nLive: %s"), *RenderPolicyDisplayName(ObservedRenderPolicy).ToString());
		if (ObservedRenderPolicy == TEXT("hidden-render"))
		{
			// Deliberately not a list of the consumers that force RENDER
			// (render_mode_policy.h owns that): the note only has to explain why the live
			// state disagrees with the selection.
			Text += TEXT(" -- something else needs the client rendering");
		}
	}
	return FText::FromString(Text);
}

TSharedRef<SWidget> FAcBridgeEditorModule::MakeRenderPolicyOption(TSharedPtr<FString> Option) const
{
	return SNew(STextBlock).Text(RenderPolicyDisplayName(Option.IsValid() ? *Option : FString()));
}

void FAcBridgeEditorModule::OnRenderPolicySelected(TSharedPtr<FString> Option, ESelectInfo::Type SelectInfo)
{
	if (!Option.IsValid() || (SelectInfo != ESelectInfo::Direct && UAcLobbyDomain::IsNativeBackendRequested()))
	{
		return;
	}
	SelectedRenderPolicy = Option;
	// Direct selections are our own status write-backs (SyncRenderPolicyFromStatus); only a
	// user pick persists the preference and drives the live client.
	if (SelectInfo == ESelectInfo::Direct)
	{
		return;
	}
	GConfig->SetString(
		TEXT("AcBridge.StackToolbar"), TEXT("RenderPolicy"),
		**Option, GEditorPerProjectIni);
	if (bClientRunning && bBridgeInjected && bBridgeConnected)
	{
		RunStackCommand(
			TEXT("Render Policy"), TEXT("render-policy"), false,
			FString::Printf(TEXT("--render-policy %s --requester-pid %u"),
				**Option, FPlatformProcess::GetCurrentProcessId()));
	}
}

void FAcBridgeEditorModule::SyncRenderPolicyFromStatus()
{
	// Only the three selectable policies are written back; "hidden-render" is a forced
	// transitional state the tooltip explains, not a choice.
	if (!bClientRunning || !bBridgeInjected || !bBridgeConnected)
	{
		return;
	}
	for (const TSharedPtr<FString>& Option : RenderPolicyOptions)
	{
		if (*Option == ObservedRenderPolicy && Option != SelectedRenderPolicy)
		{
			SelectedRenderPolicy = Option;
			if (RenderPolicyComboBox.IsValid())
			{
				RenderPolicyComboBox->SetSelectedItem(Option);
			}
		}
	}
}

FText FAcBridgeEditorModule::GetStackStatusText() const
{
	const TOptional<bool> ActivePieBackend = GetActivePieBackend();
	if (UsesNativeStackStatus(ActivePieBackend))
	{
		const FText Ace = !bStackStatusKnown ? LOCTEXT("NativeAceChecking", "ACE checking...")
			: bAceReachable ? LOCTEXT("NativeAceOk", "ACE ok") : LOCTEXT("NativeAceDown", "ACE down");
		const FText Pie = ActivePieBackend.IsSet() ? LOCTEXT("NativePieRunning", "Native PIE running")
			: LOCTEXT("NativePieStopped", "Native PIE stopped");
		return FText::Format(LOCTEXT("NativeStackStatus", "{0} | {1}"), Ace, Pie);
	}
	if (bStackOperationRunning)
	{
		return FText::FromString(FString::Printf(TEXT("Stack: %s..."), *StackOperationLabel));
	}
	if (!bStackStatusKnown)
	{
		return LOCTEXT("StackChecking", "Stack: checking...");
	}
	const FString Ace = bAceReachable ? TEXT("ACE ok") : TEXT("ACE down");
	const FString Client = bMultipleClients
		? FString::Printf(TEXT("AC x%d"), ClientCount)
		: (bClientRunning ? TEXT("AC running") : TEXT("AC stopped"));
	const FString Bridge = bClientRunning
		? (bBridgeInjected ? TEXT("bridge injected") : TEXT("bridge ejected"))
		: TEXT("bridge --");
	const FString World = bBridgeInjected
		? (bClientInWorld ? TEXT("world ready") : TEXT("world waiting"))
		: TEXT("world --");
	return FText::FromString(FString::Printf(
		TEXT("%s | %s | %s | %s"), *Ace, *Client, *Bridge, *World));
}

FSlateColor FAcBridgeEditorModule::GetStackStatusColor() const
{
	const TOptional<bool> ActivePieBackend = GetActivePieBackend();
	if (UsesNativeStackStatus(ActivePieBackend))
	{
		if (!bStackStatusKnown)
		{
			return FSlateColor(FLinearColor(0.8f, 0.8f, 0.8f));
		}
		if (!bAceReachable)
		{
			return FSlateColor(FLinearColor(1.0f, 0.35f, 0.25f));
		}
		return ActivePieBackend.IsSet() ? FSlateColor(FLinearColor(0.25f, 1.0f, 0.35f))
			: FSlateColor(FLinearColor(1.0f, 0.75f, 0.2f));
	}
	if (!bStackStatusKnown || bStackOperationRunning)
	{
		return FSlateColor(FLinearColor(0.8f, 0.8f, 0.8f));
	}
	if (!bAceReachable || bMultipleClients)
	{
		return FSlateColor(FLinearColor(1.0f, 0.35f, 0.25f));
	}
	if (bClientRunning && bBridgeInjected && bBridgeConnected && bClientInWorld)
	{
		return FSlateColor(FLinearColor(0.25f, 1.0f, 0.35f));
	}
	return FSlateColor(FLinearColor(1.0f, 0.75f, 0.2f));
}

FText FAcBridgeEditorModule::GetStackStatusTooltip() const
{
	if (UsesNativeStackStatus(GetActivePieBackend()))
	{
		return LOCTEXT("NativeStackStatusTooltip", "ACE reachability and the active Native Play In Editor session. Backend choices apply to the next session.");
	}
	FString Text = TEXT("Live stack preflight (the already-running editor is intentionally excluded). Status refreshes every 5 seconds.");
	if (bDecalInjected)
	{
		Text += TEXT("\nDecal: injected");
	}
	if (!LastStackResult.IsEmpty())
	{
		Text += FString::Printf(TEXT("\nLast action: %s"), *LastStackResult);
	}
	return FText::FromString(Text);
}

FReply FAcBridgeEditorModule::BuildBridge()
{
	RunStackCommand(TEXT("Build Bridge"), TEXT("build"));
	return FReply::Handled();
}

FReply FAcBridgeEditorModule::ToggleInjection()
{
	RunStackCommand(
		bBridgeInjected ? TEXT("Eject Bridge") : TEXT("Inject Bridge"),
		bBridgeInjected ? TEXT("eject") : TEXT("inject"));
	return FReply::Handled();
}

FReply FAcBridgeEditorModule::ToggleClient()
{
	if (!CanToggleClient())
	{
		return FReply::Handled();
	}
	if (bClientRunning)
	{
		RunStackCommand(TEXT("Close AC"), TEXT("close"));
	}
	else
	{
		const FString Policy = SelectedRenderPolicy.IsValid() ? *SelectedRenderPolicy : TEXT("visible-render");
		RunStackCommand(
			TEXT("Start AC"), TEXT("start"), bLaunchWithDecal,
			FString::Printf(TEXT("--render-policy %s --requester-pid %u"),
				*Policy, FPlatformProcess::GetCurrentProcessId()));
	}
	return FReply::Handled();
}

void FAcBridgeEditorModule::RunStackCommand(
	const FString& Label,
	const FString& Command,
	bool bWithDecal,
	const FString& ExtraArguments)
{
	if (bStackTaskRunning || !StackRunResult.IsValid())
	{
		return;
	}
	bStackTaskRunning = true;
	bStackOperationRunning = Command != TEXT("status");
	StackOperationLabel = Label;
	const FString Root = RepoRoot();
	const FString Script = FPaths::Combine(Root, TEXT("stack/editor_stack_control.py"));
	const FString Params = FString::Printf(
		TEXT("-B \"%s\" %s%s%s%s"), *Script, *Command,
		bWithDecal ? TEXT(" --decal") : TEXT(""),
		ExtraArguments.IsEmpty() ? TEXT("") : TEXT(" "), *ExtraArguments);
	{
		FScopeLock Lock(&StackRunResult->Mutex);
		StackRunResult->bComplete = false;
		StackRunResult->Command = Command;
		StackRunResult->Label = Label;
		StackRunResult->StdOut.Reset();
		StackRunResult->StdErr.Reset();
	}

	const TSharedRef<FStackRunResult, ESPMode::ThreadSafe> Result =
		StackRunResult.ToSharedRef();
	StackTask = Async(EAsyncExecution::ThreadPool, [Result, Label, Command, Root, Params]()
	{
		int32 ReturnCode = -1;
		FString StdOut;
		FString StdErr;
		const bool bStarted = FPlatformProcess::ExecProcess(
			TEXT("python"), *Params, &ReturnCode, &StdOut, &StdErr, *Root);
		FScopeLock Lock(&Result->Mutex);
		Result->bStarted = bStarted;
		Result->ReturnCode = ReturnCode;
		Result->Command = Command;
		Result->Label = Label;
		Result->StdOut = MoveTemp(StdOut);
		Result->StdErr = MoveTemp(StdErr);
		Result->bComplete = true;
	});
}

void FAcBridgeEditorModule::TickStackToolbar()
{
	if (const UAcLobbyDomain* Lobby = FindNativePieLobby())
	{
		bSavedNativeLoadDecal = Lobby->IsLoadDecalChosen();
	}
	if (bStackTaskRunning && StackRunResult.IsValid())
	{
		bool bComplete = false;
		bool bStarted = false;
		int32 ReturnCode = -1;
		FString Command;
		FString Label;
		FString StdOut;
		FString StdErr;
		{
			FScopeLock Lock(&StackRunResult->Mutex);
			bComplete = StackRunResult->bComplete;
			if (bComplete)
			{
				StackRunResult->bComplete = false;
				bStarted = StackRunResult->bStarted;
				ReturnCode = StackRunResult->ReturnCode;
				Command = StackRunResult->Command;
				Label = StackRunResult->Label;
				StdOut = StackRunResult->StdOut;
				StdErr = StackRunResult->StdErr;
			}
		}
		if (bComplete)
		{
			bStackTaskRunning = false;
			bStackOperationRunning = false;
			TSharedPtr<FJsonObject> Json;
			const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(StdOut);
			const bool bParsed = FJsonSerializer::Deserialize(Reader, Json) && Json.IsValid();
			if (Command == TEXT("status"))
			{
				if (bStarted && bParsed)
				{
					bool bStatusOk = false;
					Json->TryGetBoolField(TEXT("ok"), bStatusOk);
					bStackStatusKnown = bStatusOk;
					Json->TryGetBoolField(TEXT("ace_reachable"), bAceReachable);
					Json->TryGetBoolField(TEXT("client_running"), bClientRunning);
					Json->TryGetBoolField(TEXT("multiple_clients"), bMultipleClients);
					Json->TryGetBoolField(TEXT("bridge_injected"), bBridgeInjected);
					Json->TryGetBoolField(TEXT("decal_injected"), bDecalInjected);
					Json->TryGetBoolField(TEXT("bridge_connected"), bBridgeConnected);
					Json->TryGetBoolField(TEXT("in_world"), bClientInWorld);
					const TArray<TSharedPtr<FJsonValue>>* Pids = nullptr;
					ClientCount = Json->TryGetArrayField(TEXT("client_pids"), Pids)
						? Pids->Num() : 0;
					ObservedRenderPolicy.Reset();
					Json->TryGetStringField(TEXT("render_policy"), ObservedRenderPolicy);
					SyncRenderPolicyFromStatus();
					if (!bStatusOk)
					{
						LastStackResult = TEXT("process status unavailable; controls disabled");
					}
				}
				else if (!bStackStatusKnown)
				{
					LastStackResult = TEXT("status unavailable");
				}
				NextStackStatusPoll = FPlatformTime::Seconds() + 5.0;
			}
			else
			{
				bool bOk = bStarted && ReturnCode == 0;
				FString Error;
				if (bParsed)
				{
					Json->TryGetBoolField(TEXT("ok"), bOk);
					Json->TryGetStringField(TEXT("error"), Error);
				}
				if (!bStarted)
				{
					Error = TEXT("could not start python");
				}
				else if (!bParsed && Error.IsEmpty())
				{
					Error = FString::Printf(TEXT("exit code %d"), ReturnCode);
				}
				LastStackResult = bOk
					? FString::Printf(TEXT("%s: ok"), *Label)
					: FString::Printf(TEXT("%s: %s"), *Label, *Error);
				if (bOk)
				{
					UE_LOG(LogAcBridgeHarness, Display, TEXT("Stack toolbar %s succeeded"), *Label);
				}
				else
				{
					UE_LOG(LogAcBridgeHarness, Error,
						TEXT("Stack toolbar %s failed: %s\nstdout: %s\nstderr: %s"),
						*Label, *Error, *StdOut, *StdErr);
				}
				NextStackStatusPoll = 0.0;
			}
		}
	}

	if (!bStackTaskRunning && FPlatformTime::Seconds() >= NextStackStatusPoll)
	{
		if (UAcLobbyDomain::IsNativeBackendRequested())
		{
			RefreshNativeDecalAvailability();
		}
		RunStackCommand(TEXT("Check Stack"), TEXT("status"));
	}
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEditorStackBackendPreferenceTest, "Mattekar.Editor.Stack.BackendPreference",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEditorStackBackendPreferenceTest::RunTest(const FString&)
{
	IConsoleVariable* Variable = FindStackBackendVariable();
	if (!TestNotNull(TEXT("the runtime backend console variable is registered"), Variable))
	{
		return false;
	}
	const FString CommandLine = FCommandLine::Get();
	const FString ConfigFile = FPaths::CreateTempFilename(*FPaths::ProjectSavedDir(), TEXT("StackBackend"), TEXT(".ini"));
	const bool bHadConsoleValue = (Variable->GetFlags() & ECVF_SetByMask) == ECVF_SetByConsole;
	const int32 PreviousValue = Variable->GetInt();
	if (bHadConsoleValue)
	{
		Variable->Unset(ECVF_SetByConsole);
	}
	const bool bHadSavedValue = (Variable->GetFlags() & ECVF_SetByMask) == ECVF_SetByGameSetting;
	const int32 PreviousSavedValue = Variable->GetInt();
	ON_SCOPE_EXIT
	{
		FCommandLine::Set(*CommandLine);
		Variable->Unset(ECVF_SetByConsole);
		if (bHadSavedValue)
		{
			Variable->Set(PreviousSavedValue, ECVF_SetByGameSetting);
		}
		else
		{
			Variable->Unset(ECVF_SetByGameSetting);
		}
		if (bHadConsoleValue)
		{
			Variable->Set(PreviousValue, ECVF_SetByConsole);
		}
		GConfig->UnloadFile(ConfigFile);
		IFileManager::Get().Delete(*ConfigFile);
	};
	if (!TestTrue(TEXT("the temporary project ini exists before the toolbar writes it"),
		FFileHelper::SaveStringToFile(TEXT("[AcBridge.StackToolbar]\nLaunchWithDecal=False\n"), *ConfigFile)))
	{
		return false;
	}
	GConfig->LoadFile(ConfigFile);
	FCommandLine::Set(TEXT(""));
	// #7178: with no saved choice and no launch override, the editor's next PIE session is Native.
	if (bHadSavedValue)
	{
		Variable->Unset(ECVF_SetByGameSetting);
	}
	TestTrue(TEXT("an editor with no saved choice starts Native"), UAcLobbyDomain::IsNativeBackendRequested());
	TestTrue(TEXT("selecting Native saves the preference"), SaveStackBackend(true, ConfigFile));
	TestEqual(TEXT("Native drives the real next-session console variable"), Variable->GetInt(), 1);
	TestTrue(TEXT("the runtime will start Native"), UAcLobbyDomain::IsNativeBackendRequested());
	TestTrue(TEXT("idle status uses the selected Native backend"), UsesNativeStackStatus({}));
	TestFalse(TEXT("active Retail PIE keeps Retail status after selecting Native"), UsesNativeStackStatus(TOptional<bool>(false)));

	GConfig->UnloadFile(ConfigFile);
	GConfig->LoadFile(ConfigFile);
	Variable->Unset(ECVF_SetByConsole);
	Variable->Set(0, ECVF_SetByGameSetting);
	ApplySavedStackBackend(ConfigFile);
	TestEqual(TEXT("a new editor reads Native from its project ini"), Variable->GetInt(), 1);

	FCommandLine::Set(TEXT("-MattekarBackend=retail"));
	TestFalse(TEXT("the launch override prevents changing the toolbar selection"), CanSelectStackBackend());
	TestFalse(TEXT("the runtime honors Retail over the saved Native preference"), UAcLobbyDomain::IsNativeBackendRequested());
	TestFalse(TEXT("a forced selection cannot overwrite the saved backend"), SaveStackBackend(false, ConfigFile));
	bool bSavedNative = false;
	TestTrue(TEXT("the saved Native choice survives a forced Retail launch"),
		GConfig->GetBool(StackToolbarSection, StackBackendSetting, bSavedNative, ConfigFile) && bSavedNative);

	FCommandLine::Set(TEXT(""));
	TestTrue(TEXT("the user can switch back to Retail"), SaveStackBackend(false, ConfigFile));
	TestEqual(TEXT("Retail clears the next-session console variable"), Variable->GetInt(), 0);
	TestFalse(TEXT("the runtime will start Retail"), UAcLobbyDomain::IsNativeBackendRequested());
	TestFalse(TEXT("idle status uses the selected Retail backend"), UsesNativeStackStatus({}));
	TestTrue(TEXT("active Native PIE keeps Native status after selecting Retail"), UsesNativeStackStatus(TOptional<bool>(true)));
	return true;
}

// #7121: the toolbar's Original View source is ac.OriginalView.Emulation, remembered per user.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEditorOriginalViewSourcePreferenceTest, "Mattekar.Editor.Stack.OriginalViewSourcePreference",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEditorOriginalViewSourcePreferenceTest::RunTest(const FString&)
{
	IConsoleVariable* Variable = FindOriginalViewSourceVariable();
	if (!TestNotNull(TEXT("the Original View source console variable is registered"), Variable))
	{
		return false;
	}
	const FString ConfigFile = FPaths::CreateTempFilename(*FPaths::ProjectSavedDir(), TEXT("OriginalViewSource"), TEXT(".ini"));
	const EConsoleVariableFlags PreviousPriority = static_cast<EConsoleVariableFlags>(Variable->GetFlags() & ECVF_SetByMask);
	const int32 PreviousValue = Variable->GetInt();
	ON_SCOPE_EXIT
	{
		Variable->Unset(ECVF_SetByConsole);
		Variable->Unset(ECVF_SetByGameSetting);
		if (PreviousPriority == ECVF_SetByConsole || PreviousPriority == ECVF_SetByGameSetting)
		{
			Variable->Set(PreviousValue, PreviousPriority);
		}
		GConfig->UnloadFile(ConfigFile);
		IFileManager::Get().Delete(*ConfigFile);
	};
	if (!TestTrue(TEXT("the temporary project ini exists"),
		FFileHelper::SaveStringToFile(TEXT("[AcBridge.StackToolbar]\n"), *ConfigFile)))
	{
		return false;
	}
	SaveOriginalViewSource(OriginalViewClientFrame, ConfigFile);
	TestEqual(TEXT("choosing the client frame sets the switch at once"), Variable->GetInt(), OriginalViewClientFrame);
	Variable->Unset(ECVF_SetByConsole);
	ApplySavedOriginalViewSource(ConfigFile);
	TestEqual(TEXT("the next editor starts with the saved client frame"), Variable->GetInt(), OriginalViewClientFrame);
	GConfig->SetInt(StackToolbarSection, OriginalViewSourceSetting, 7, ConfigFile);
	Variable->Unset(ECVF_SetByGameSetting);
	ApplySavedOriginalViewSource(ConfigFile);
	TestEqual(TEXT("an unknown saved value leaves the emulation default"), Variable->GetInt(), OriginalViewEmulationSource);
	return true;
}
#endif

#undef LOCTEXT_NAMESPACE
