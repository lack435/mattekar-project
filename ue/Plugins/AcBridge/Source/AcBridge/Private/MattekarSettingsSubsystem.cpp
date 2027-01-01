#include "MattekarSettingsSubsystem.h"
#include "AcFullScreenKey.h"
#include "AcGamepadControls.h"
#include "AcGamepadFocusGate.h"
#include "AcUiZBands.h"
#include "AcAudioAccessibilityEffect.h"

#include "AcAppFocus.h"
#include "AcBridgeLog.h"
#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcBiomeDressingDomain.h"
#include "AcEscapeDismissable.h"
#include "AcHudVisibility.h"
#include "AcLobbyDomain.h"
#include "AcOverlayComposite.h"
#include "AcPreWorldDomain.h"
#include "AcRynthPanelsDomain.h"
#include "AcScreenSleep.h"
#include "AcStatusOnlyDomain.h"
#include "AcWorldHibernateRenderer.h"
#include "AcPreWorldModel.h"
#include "AcTextStyle.h"
#include "AcPlayerOptionCatalog.h"
#include "AcSettingsDomain.h"
#include "AcSettingsModel.h"
#include "AcSettingsWidget.h"
#include "AcTargetHud.h"
#include "AcUiFocusPolicy.h"
#include "AcLayoutProfileStore.h"
#include "AcLocalSettingsScope.h"
#include "AcUiWindowManager.h"
#include "AcWaterDomain.h"
#include "AudioDeviceManager.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/UserInterfaceSettings.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/IInputProcessor.h"
#include "GameFramework/PlayerController.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "InputCoreTypes.h"
#include "InputKeyEventArgs.h"
#include "MattekarGameUserSettings.h"
#include "MattekarQuietGpuCheck.h"
#include "MattekarCursorSubsystem.h"
#include "MattekarPlayerSettings.h"
#include "MattekarRenditionSubsystem.h"
#include "MattekarSettingsRenditionCause.h"
#include "MattekarSettingsSubsystemInternal.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "DynamicRHI.h"
#include "RHIGlobals.h"
#include "Sound/SoundClass.h"
#include "Sound/SoundMix.h"
#include "Sound/SoundSubmix.h"
#include "Util/AcAudioDeviceBinding.h"

#if PLATFORM_WINDOWS
#include "GenericPlatform/GenericWindow.h"
#include "Widgets/SWindow.h"
#include "Windows/WindowsHWrapper.h"
#endif

#if WITH_EDITOR
#include "Editor.h"
#endif

class FAcSettingsInputPreprocessor final : public IInputProcessor
{
public:
	explicit FAcSettingsInputPreprocessor(UMattekarSettingsSubsystem* InOwner)
		: Owner(InOwner)
	{
	}

	virtual void Tick(const float, FSlateApplication&, TSharedRef<ICursor>) override {}

	virtual bool HandleKeyDownEvent(FSlateApplication&, const FKeyEvent& Event) override
	{
		const FModifierKeysState& Modifiers = Event.GetModifierKeys();
		if (!AcInputActionCatalog::MatchesReservedAction(
			TEXT("shell.system_menu"), Event.GetKey(), Modifiers))
		{
			return false;
		}
		if (UMattekarSettingsSubsystem* Subsystem = Owner.Get())
		{
			if (Subsystem->HandleEscape(true, Event.GetKey() == EKeys::Gamepad_Special_Right))
			{
				bEscapePressOwned = true;
				OwnedKey = Event.GetKey();
				return true;
			}
		}
		return false;
	}

	virtual bool HandleKeyUpEvent(FSlateApplication&, const FKeyEvent& Event) override
	{
		if (Event.GetKey() == OwnedKey && bEscapePressOwned)
		{
			bEscapePressOwned = false;
			OwnedKey = EKeys::Invalid;
			return true;
		}
		return false;
	}

private:
	TWeakObjectPtr<UMattekarSettingsSubsystem> Owner;
	FKey OwnedKey;
	bool bEscapePressOwned = false;
};

namespace
{
	EMattekarRenditionChoiceV1 ToResolverChoice(EMattekarRendition Choice)
	{
		return static_cast<EMattekarRenditionChoiceV1>(static_cast<uint8>(Choice));
	}

	FText LocalizedBindingWarning(const FString& Warning)
	{
		if (Warning == TEXT("MattekarUser config branch unavailable; input defaults are active"))
		{
			return NSLOCTEXT("MattekarSettings", "BindingsConfigUnavailable",
				"MattekarUser config branch unavailable; input defaults are active");
		}
		if (Warning == TEXT("Unknown account binding schema; per-action defaults are active"))
		{
			return NSLOCTEXT("MattekarSettings", "BindingsSchemaUnknown",
				"Unknown account binding schema; per-action defaults are active");
		}
		if (Warning == TEXT("Some invalid bindings were replaced by per-action defaults"))
		{
			return NSLOCTEXT("MattekarSettings", "BindingsInvalidRepaired",
				"Some invalid bindings were replaced by per-action defaults");
		}
		if (Warning == TEXT("Some conflicting or malformed bindings were repaired safely"))
		{
			return NSLOCTEXT("MattekarSettings", "BindingsConflictRepaired",
				"Some conflicting or malformed bindings were repaired safely");
		}
		return FText::Format(NSLOCTEXT("MattekarSettings", "InputBindingWarning",
			"Input binding warning: {0}"), FText::FromString(Warning));
	}
}

namespace MattekarSettingsPrivate
{
	FMattekarRenditionRequestVector ToResolverRequest(
		const FMattekarRenditionSelection& Selection)
	{
		FMattekarRenditionRequestVector Request;
		Request.Set(EMattekarRenditionFamily::WorldArt, ToResolverChoice(Selection.WorldArt));
		Request.Set(EMattekarRenditionFamily::Characters, ToResolverChoice(Selection.Characters));
		Request.Set(EMattekarRenditionFamily::Animation, ToResolverChoice(Selection.Animation));
		Request.Set(EMattekarRenditionFamily::Effects, ToResolverChoice(Selection.Effects));
		Request.Set(EMattekarRenditionFamily::InterfaceArt, ToResolverChoice(Selection.InterfaceArt));
		Request.Set(EMattekarRenditionFamily::AudioSources, ToResolverChoice(Selection.AudioSources));
		Request.Set(EMattekarRenditionFamily::Environment, ToResolverChoice(Selection.Environment));
		Request.Set(EMattekarRenditionFamily::Water, ToResolverChoice(Selection.Water));
		return Request;
	}
}

void UMattekarSettingsSubsystem::MigrateLegacyHudLayout()
{
	// ADR 0046 section 5: the machine-wide [Mattekar.HudLayout] becomes the layout-profile
	// seed once; each account's default is written from it at that account's first activation.
	FConfigFile* UserConfig = GConfig != nullptr
		? GConfig->Find(UMattekarPlayerSettings::GetUserConfigFilename()) : nullptr;
	if (UserConfig == nullptr)
	{
		return;
	}
	FString Log;
	if (!AcLayoutProfileMigration::MigrateUserConfig(*UserConfig,
		FAcLayoutProfileStore::SeedPath(FAcLayoutProfileStore::DefaultRoot()), Log))
	{
		UE_CLOG(!Log.StartsWith(TEXT("no ")), LogAcUi, Warning, TEXT("HUD layout migration: %s"), *Log);
		return;
	}
	FString FlushError;
	if (!UMattekarPlayerSettings::FlushUserConfig(FlushError))
	{
		UE_LOG(LogAcUi, Warning, TEXT("HUD layout migration: %s; the emptied section was not saved: %s"),
			*Log, *FlushError);
		return;
	}
	UE_LOG(LogAcUi, Log, TEXT("HUD layout migration: %s; [Mattekar.HudLayout] emptied"), *Log);
}

UMattekarSettingsSubsystem::UMattekarSettingsSubsystem()
{
	SettingsWidgetClass = TSoftClassPtr<UAcSettingsWidget>(FSoftObjectPath(
		TEXT("/AcBridge/UI/WBP_AcSettings.WBP_AcSettings_C")));
}

void UMattekarSettingsSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Collection.InitializeDependency<UMattekarRenditionSubsystem>();
	SettingsModel = NewObject<UAcSettingsModel>(this);

	FString LoadError;
	FString LoadWarning;
	const bool bLoaded = UMattekarPlayerSettings::LoadAndMigrate(
		LoadError, LoadWarning);
	UMattekarPlayerSettings* PlayerSettings = UMattekarPlayerSettings::Get();
	SettingsModel->SetCommitted(
		FMattekarLocalSettingsValues::FromSettings(*PlayerSettings));
	if (bLoaded)
	{
		MigrateLegacyHudLayout();
		if (UGameInstance* GameInstance = GetGameInstance())
		{
			if (UMattekarRenditionSubsystem* Rendition =
				GameInstance->GetSubsystem<UMattekarRenditionSubsystem>())
			{
				Rendition->InitializeRequest(
					MattekarSettingsPrivate::ToResolverRequest(SettingsModel->GetCommitted().Renditions));
			}
		}
	}
	FString CatalogError;
	if (!AcInputActionCatalog::ValidateCatalog(CatalogError))
	{
		UE_LOG(LogAcUi, Error, TEXT("Input action catalog invalid: %s"), *CatalogError);
	}
	FAcInputBindingProfiles LoadedBindings;
	FString BindingWarning;
	InputBindingStore.Load(LoadedBindings, BindingWarning);
	SettingsModel->SetBindingProfilesCommitted(MoveTemp(LoadedBindings));
	InitializeEngineModel();
	if (!bLoaded)
	{
		SettingsModel->SetStatus(FText::Format(
			NSLOCTEXT("MattekarSettings", "LocalSettingsSafeDefaults",
				"Local settings loaded with safe defaults: {0}"),
			FText::FromString(LoadError)));
	}
	else if (!LoadWarning.IsEmpty() || !BindingWarning.IsEmpty())
	{
		FText WarningText = LoadWarning.IsEmpty()
			? FText::GetEmpty() : FText::FromString(LoadWarning);
		if (!BindingWarning.IsEmpty())
		{
			const FText BindingText = LocalizedBindingWarning(BindingWarning);
			WarningText = WarningText.IsEmpty() ? BindingText : FText::Format(
				NSLOCTEXT("MattekarSettings", "CombinedLocalSettingsWarning", "{0} {1}"),
				WarningText, BindingText);
		}
		SettingsModel->SetStatus(WarningText);
	}

	ObservedWorld = GetWorld();
	ApplyRuntimeValues();
	if (FSlateApplication::IsInitialized())
	{
		GamepadFocusGate = MakeShared<FAcGamepadFocusGate>([this] { return HasGamepadFocus(); },
			[] { return UMattekarPlayerSettings::Get()->GetGamepad().StickDeadZone; });
		FSlateApplication::Get().RegisterInputPreProcessor(GamepadFocusGate, EInputPreProcessorType::PreEngine);
		ShellInputPreprocessor = MakeShared<FAcSettingsInputPreprocessor>(this);
		FSlateApplication::Get().RegisterInputPreProcessor(ShellInputPreprocessor, 2);
		FullScreenKey = MakeShared<FAcFullScreenKey>([this] { return SendFullScreenKey(); });
		FSlateApplication::Get().RegisterInputPreProcessor(FullScreenKey, 2);
		FocusGuard = AcUiFocusPolicy::Install(*this);
		ActivationChangedHandle = FSlateApplication::Get().
			OnApplicationActivationStateChanged().AddUObject(
				this, &UMattekarSettingsSubsystem::HandleApplicationActivationChanged);
	}
	CoreTicker = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateUObject(this, &UMattekarSettingsSubsystem::TickCore));
	WorldCleanupHandle = FWorldDelegates::OnWorldCleanup.AddUObject(
		this, &UMattekarSettingsSubsystem::HandleWorldCleanup);
	AccountScopeChangedHandle = AcLocalSettingsScope::OnAccountScopeChanged().AddUObject(
		this, &UMattekarSettingsSubsystem::HandleAccountScopeChanged);
}

void UMattekarSettingsSubsystem::HandleAccountScopeChanged()
{
	// The startup load read the scope a launcher would have passed; the lobby's login names it later (ADR 0054).
	FAcInputBindingProfiles LoadedBindings;
	FString BindingWarning;
	InputBindingStore.Load(LoadedBindings, BindingWarning);
	if (SettingsModel != nullptr)
	{
		SettingsModel->SetBindingProfilesCommitted(MoveTemp(LoadedBindings));
	}
	if (!BindingWarning.IsEmpty())
	{
		UE_LOG(LogAcUi, Warning, TEXT("Input bindings for the new account: %s"), *BindingWarning);
	}
	UE_LOG(LogAcUi, Log, TEXT("Input bindings reloaded for the account scope: %s"),
		*InputBindingStore.GetScope().Diagnostic);
	if (UAcBridgeInput* Input = AppliedInputSource.Get())
	{
		ApplyInputRuntimeValues(Input);
	}
}

void UMattekarSettingsSubsystem::Deinitialize()
{
	AcGamepadControls::EndSession(GetGameInstance() ? GetGameInstance()->GetGameViewportClient() : nullptr);
	if (AccountScopeChangedHandle.IsValid())
	{
		AcLocalSettingsScope::OnAccountScopeChanged().Remove(AccountScopeChangedHandle);
		AccountScopeChangedHandle.Reset();
	}
	if (WorldCleanupHandle.IsValid())
	{
		FWorldDelegates::OnWorldCleanup.Remove(WorldCleanupHandle);
		WorldCleanupHandle.Reset();
	}
	if (EngineInitHandle.IsValid())
	{
		FCoreDelegates::OnFEngineLoopInitComplete.Remove(EngineInitHandle);
		EngineInitHandle.Reset();
	}
	if (bDisplayConfirmationPending)
	{
		RollbackDisplayTransaction(NSLOCTEXT("MattekarSettings",
			"DisplayRevertedDuringTeardown",
			"Display changes reverted during settings teardown."));
	}
	// After the rollback, whose apply publishes the limit for the current focus.
	if (UMattekarGameUserSettings* EngineSettings = GetEngineSettings())
	{
		EngineSettings->EndRuntimeFrameRateLimit();
	}
	// Back to the engine's own inhibitor before the session goes.
	FAcScreenSleep::ApplyToProcess(false);
	CloseSystemMenu();
	ClosedSettingsWidget = nullptr;
	ClosedSettingsWorld.Reset();
	FocusGuard.Reset();
	if (FSlateApplication::IsInitialized())
	{
		if (GamepadFocusGate)
		{
			FSlateApplication::Get().UnregisterInputPreProcessor(GamepadFocusGate);
		}
		if (FullScreenKey)
		{
			FSlateApplication::Get().UnregisterInputPreProcessor(FullScreenKey);
		}
		if (ShellInputPreprocessor.IsValid())
		{
			FSlateApplication::Get().UnregisterInputPreProcessor(ShellInputPreprocessor);
		}
		if (ActivationChangedHandle.IsValid())
		{
			FSlateApplication::Get().OnApplicationActivationStateChanged().Remove(
				ActivationChangedHandle);
		}
	}
	GamepadFocusGate.Reset();
	ShellInputPreprocessor.Reset();
	FullScreenKey.Reset();
	ActivationChangedHandle.Reset();
	if (UGameViewportClient* Viewport = WindowCloseViewport.Get())
	{
		if (Viewport->OnWindowCloseRequested().IsBoundToObject(this))
		{
			Viewport->OnWindowCloseRequested().Unbind();
		}
	}
	WindowCloseViewport.Reset();
	StartupGpuCheck.Reset();
	if (CoreTicker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(CoreTicker);
		CoreTicker.Reset();
	}
	ReleaseAudioBindings();
	bAudioRoutingAssetsResolved = false;
	bAudioAccessibilitySettingsApplied = false;
	bAppliedMonoDownmix = false;
	bAppliedReducedDynamics = false;
	ObservedWorld.Reset();
	AppliedInputSource.Reset();
	EffectsSoundMix = nullptr;
	EffectsSoundClass = nullptr;
	AudioBusSoundClasses.Reset();
	AccessibilitySubmixes.Reset();
	AudioAccessibilityPreset = nullptr;
	SettingsModel = nullptr;
	Super::Deinitialize();
}

// Unset without a game window; 0 when the window's display does not say its rate.
static TOptional<float> ReadViewportRefreshRate(const UGameViewportClient* Viewport)
{
#if PLATFORM_WINDOWS
	const TSharedPtr<SWindow> Window = Viewport && FSlateApplication::IsInitialized() ? Viewport->GetWindow() : nullptr;
	const TSharedPtr<FGenericWindow> NativeWindow = Window ? Window->GetNativeWindow() : nullptr;
	const HWND WindowHandle = NativeWindow ? static_cast<HWND>(NativeWindow->GetOSWindowHandle()) : nullptr;
	if (WindowHandle)
	{
		const HMONITOR Monitor = ::MonitorFromWindow(WindowHandle, MONITOR_DEFAULTTONEAREST);
		MONITORINFOEXW MonitorInfo{};
		MonitorInfo.cbSize = sizeof(MonitorInfo);
		DEVMODEW Mode{};
		Mode.dmSize = sizeof(Mode);
		if (Monitor && ::GetMonitorInfoW(Monitor, &MonitorInfo) &&
			::EnumDisplaySettingsW(MonitorInfo.szDevice, ENUM_CURRENT_SETTINGS, &Mode) &&
			Mode.dmDisplayFrequency > 1)
		{
			return static_cast<float>(Mode.dmDisplayFrequency);
		}
		return 0.0f;
	}
#endif
	return {};
}

bool UMattekarSettingsSubsystem::IsPreWorldScreenPresent() const
{
	const UWorld* World = GetWorld();
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcLobbyDomain* Lobby = Bridge ? Bridge->GetDomain<UAcLobbyDomain>() : nullptr;
	const UAcPreWorldDomain* PreWorld = Bridge ? Bridge->GetPreWorldDomain() : nullptr;
	return (Lobby && Lobby->IsScreenPresent()) || (PreWorld && PreWorld->IsScreenPresent());
}

float UMattekarSettingsSubsystem::GetMatchDisplayFrameRate() const
{
	return MattekarFrameRate::MatchDisplayLimit(CachedDisplayRefreshRate.Get(0.0f));
}

TOptional<float> UMattekarSettingsSubsystem::PollDisplayRefreshRate()
{
	if (GUsingNullRHI || IsRunningCommandlet())
	{
		return {};
	}
	// Pick up display mode changes and windows moving to another monitor without a query every frame.
	const double Now = FPlatformTime::Seconds();
	if (Now >= NextDisplayRefreshRateCheck)
	{
		NextDisplayRefreshRateCheck = Now + 1.0;
		const UWorld* World = GetWorld();
		const TOptional<float> RefreshRate = ReadViewportRefreshRate(World ? World->GetGameViewport() : nullptr);
		if (RefreshRate != CachedDisplayRefreshRate)
		{
			CachedDisplayRefreshRate = RefreshRate;
			// An open Frame Rate Limit row names the rate.
			if (SettingsModel && IsSystemMenuOpen())
			{
				SettingsModel->OnSettingsChanged.Broadcast();
			}
		}
	}
	return CachedDisplayRefreshRate;
}

TOptional<float> UMattekarSettingsSubsystem::GetUnfocusedFrameRateLimit(bool bHasFocus) const
{
	if (GUsingNullRHI || IsRunningCommandlet())
	{
		return {};
	}
	const UWorld* World = GetWorld();
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	if (Bridge && Bridge->GetWorldHibernateRendererPhase() == EAcWorldHibernateRendererPhase::Hibernated)
	{
		return UAcStatusOnlyDomain::GetMaxFps();
	}
	if (!bHasFocus && SettingsModel && SettingsModel->GetCommitted().UnfocusedMode == EAcUnfocusedMode::Reduced)
	{
		return MattekarFrameRate::ReducedUnfocusedLimit;
	}
	return {};
}

bool UMattekarSettingsSubsystem::TickCore(float)
{
	ReconcileWorldBindings();
	BindWindowCloseDelegate();
	if (!bEngineClassChecked && GEngine != nullptr && GEngine->GetGameUserSettings() != nullptr)
	{
		bEngineClassChecked = true;
		if (!GEngine->GetGameUserSettings()->IsA<UMattekarGameUserSettings>())
		{
			const FString Actual = GEngine->GetGameUserSettings()->GetClass()->GetPathName();
			UE_LOG(LogAcUi, Error,
				TEXT("ADR 0021 settings disabled: GameUserSettingsClassName resolved to %s"),
				*Actual);
			if (SettingsModel != nullptr)
			{
				SettingsModel->SetStatus(NSLOCTEXT("MattekarSettings",
					"EngineSettingsClassInvalid",
					"Engine settings class is invalid; local video settings are unavailable."));
			}
		}
		else
		{
			InitializeEngineModel();
		}
	}
	else if (!bEngineModelInitialized)
	{
		InitializeEngineModel();
	}
	// Wait for the engine loop: the vendor upscalers finish initialising in PostEngineInit,
	// and the tier's resolution scale depends on whether one will run (see
	// ApplyUpscalerPolicy, whose handle stays bound until then).
	if (StartupGpuCheck && GIsRunning && !EngineInitHandle.IsValid())
	{
		TickStartupBenchmark();
	}
	// The core ticker runs before Slate paints, so the frame the button was clicked in and
	// the next one both need to draw before the benchmark blocks the game thread.
	if (DetectBenchmarkFrame != 0 && GFrameCounter > DetectBenchmarkFrame + 1)
	{
		RunDetectBenchmark();
	}
	if (SettingsModel != nullptr)
	{
		if (UMattekarGameUserSettings* EngineSettings = GetEngineSettings())
		{
			const bool bHasFocus = AcAppFocus::HasInputFocus();
			const TOptional<float> DisplayRefreshRate = PollDisplayRefreshRate();
			if (bEngineModelInitialized && !bDisplayConfirmationPending && FPlatformTime::Seconds() >= NextDisplayReadSeconds)
			{
				NextDisplayReadSeconds = FPlatformTime::Seconds() + 0.25;
				// The player resized the window, moved it to another display or changed the desktop (#9822).
				FMattekarEngineSettingsValues Display;
				Display.ReadDisplay(*EngineSettings);
				SettingsModel->AdoptEngineDisplay(Display);
			}
			EngineSettings->UpdateRuntimeFrameRateLimit(bHasFocus,
				IsPreWorldScreenPresent() ? DisplayRefreshRate : TOptional<float>(),
				GetUnfocusedFrameRateLimit(bHasFocus), DisplayRefreshRate);
			FString PersistenceError;
			if (EngineSettings->ConsumeMattekarPersistenceError(PersistenceError))
			{
				SettingsModel->SetStatus(FText::Format(
					NSLOCTEXT("MattekarSettings", "VirtualSaveFailed",
						"Settings could not be saved: {0}"),
					FText::FromString(PersistenceError)));
			}
		}
	}
	if (bDisplayConfirmationPending &&
		FPlatformTime::Seconds() >= DisplayConfirmationDeadlineSeconds)
	{
		RollbackDisplayTransaction(NSLOCTEXT("MattekarSettings",
			"DisplayTimedOut", "Display changes timed out and were reverted."));
	}
	if (bQuitWaitingForPreWorld)
	{
		const double Now = FPlatformTime::Seconds();
		UWorld* World = GetWorld();
		UAcBridgeSubsystem* Bridge = World != nullptr
			? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		UAcPreWorldModel* PreWorld = Bridge != nullptr ? Bridge->GetPreWorldModel() : nullptr;
		const bool bAtPreWorld = PreWorld != nullptr && PreWorld->IsConnected() &&
			(PreWorld->GetMode() == EAcPreWorldPresentationMode::CharacterList ||
			 PreWorld->GetMode() == EAcPreWorldPresentationMode::Creating);
		if (bAtPreWorld && !bShutdownRequestPublished)
		{
			UAcPreWorldDomain* Domain = Bridge->GetPreWorldDomain();
			if (Domain != nullptr && Domain->RequestShutdown())
			{
				bShutdownRequestPublished = true;
				QuitStatusText = NSLOCTEXT("MattekarSettings", "QuitCharacterSelectConfirmed",
					"Character Select confirmed. Closing the game client safely...");
				if (SettingsModel != nullptr) { SettingsModel->SetStatus(QuitStatusText); }
			}
			else
			{
				EnterQuitRecovery(NSLOCTEXT("MattekarSettings", "QuitShutdownRefusedAfterSelect",
					"Character Select was reached, but the client refused the shutdown request."));
			}
		}
		else if (Bridge == nullptr || !Bridge->IsBridgeConnected())
		{
			if (bShutdownRequestPublished)
			{
				bQuitWaitingForPreWorld = false;
				bAllowWindowClose = true;
				UE_LOG(LogAcUi, Display,
					TEXT("Graceful Quit completed after the accepted client shutdown request"));
				RequestApplicationExit();
			}
			else
			{
				EnterQuitRecovery(NSLOCTEXT("MattekarSettings", "QuitDisconnectedBeforeSelect",
					"The game client disconnected before Character Select was confirmed."));
			}
		}
		else if (Now >= QuitDeadlineSeconds)
		{
			EnterQuitRecovery(NSLOCTEXT("MattekarSettings", "QuitCharacterSelectTimedOut",
				"Timed out after 30 seconds waiting for Character Select."));
		}
	}
	EnsureAudioRouting();
	return true;
}

void UMattekarSettingsSubsystem::BindWindowCloseDelegate()
{
	UWorld* World = GetWorld();
	if (World == nullptr || World->WorldType != EWorldType::Game)
	{
		return;
	}
	UGameViewportClient* Viewport = World->GetGameViewport();
	if (Viewport == nullptr || WindowCloseViewport.Get() == Viewport)
	{
		return;
	}
	if (UGameViewportClient* Previous = WindowCloseViewport.Get())
	{
		if (Previous->OnWindowCloseRequested().IsBoundToObject(this))
		{
			Previous->OnWindowCloseRequested().Unbind();
		}
	}
	if (Viewport->OnWindowCloseRequested().IsBound())
	{
		UE_LOG(LogAcUi, Warning,
			TEXT("Settings shell could not bind graceful window close: delegate already owned"));
		return;
	}
	Viewport->OnWindowCloseRequested().BindUObject(
		this, &UMattekarSettingsSubsystem::HandleWindowCloseRequested);
	WindowCloseViewport = Viewport;
	bWindowCloseBound = true;
}

bool UMattekarSettingsSubsystem::HandleWindowCloseRequested()
{
	if (bAllowWindowClose)
	{
		return true;
	}
	UWorld* World = GetWorld();
	UAcBridgeSubsystem* Bridge = World != nullptr
		? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	if (Bridge == nullptr || !Bridge->IsBridgeConnected())
	{
		UE_LOG(LogAcUi, Warning,
			TEXT("Top-level close proceeding without a readable game client; host cleanup remains advisory"));
		bAllowWindowClose = true;
		return true;
	}
	BeginQuit(true);
	return false;
}

bool UMattekarSettingsSubsystem::SendFullScreenKey() const
{
	UGameViewportClient* Client = GetGameInstance()->GetGameViewportClient();
	if (!Client || !Client->Viewport)
	{
		return false;
	}
#if WITH_EDITOR
	// The editor's own windows and every other game in it hear the same filter.
	if (GIsEditor && !AcUiFocusPolicy::IsFocusInGame(*this))
	{
		return false;
	}
#endif
	Client->InputKey(FInputKeyEventArgs(Client->Viewport, IPlatformInputDeviceMapper::Get().GetDefaultInputDevice(),
		EKeys::Enter, IE_Pressed, FPlatformTime::Cycles64()));
	return true;
}

bool UMattekarSettingsSubsystem::HasGamepadFocus() const
{
#if WITH_EDITOR
	// ac.Gamepad.Sim plays a pad in an editor that is not in front. It passes the gates of all the editor's games.
	for (const FWorldContext& Context : GEngine->GetWorldContexts())
	{
		const UWorld* World = Context.World();
		const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		const UAcBridgeInput* Input = Bridge ? Bridge->GetInputSource() : nullptr;
		if (Input && Input->HasDiagnosticPlatformFocusOverride())
		{
			return true;
		}
	}
#endif
	return AcAppFocus::HasInputFocus();
}

void UMattekarSettingsSubsystem::HandleApplicationActivationChanged(bool bActive)
{
	// The input source owns application focus (it also polls platform focus each tick). The shell's
	// modal flags belong to the System Menu alone: blocking them on deactivation stranded gameplay
	// behind a modal with no menu whenever the matching activation never reached them (#3381).
	if (UWorld* World = GetWorld())
	{
		if (UAcBridgeSubsystem* Bridge = World->GetSubsystem<UAcBridgeSubsystem>())
		{
			if (UAcBridgeInput* Input = Bridge->GetInputSource())
			{
				Input->NotifyApplicationActivationChanged(bActive);
			}
		}
	}
}

void UMattekarSettingsSubsystem::HandleWorldCleanup(
	UWorld* World, bool bSessionEnded, bool bCleanupResources)
{
	(void)bSessionEnded;
	(void)bCleanupResources;
	if (World == nullptr)
	{
		return;
	}
	if (ShellWorld.Get() == World)
	{
		CloseSystemMenu();
	}
	// #2425: a menu kept for this world goes with it (CloseSystemMenu above just kept it).
	if (ClosedSettingsWidget != nullptr && (ClosedSettingsWorld.Get() == World || !ClosedSettingsWorld.IsValid()))
	{
		ClosedSettingsWidget = nullptr;
		ClosedSettingsWorld.Reset();
	}
	if (AudioWorld.Get() == World)
	{
		ReleaseAudioBindings();
	}
	if (ObservedWorld.Get() == World)
	{
		ObservedWorld.Reset();
	}
}

bool UMattekarSettingsSubsystem::ValidateDeepLink(
	FName& CategoryId, FName& SettingId) const
{
	static const TSet<FName> Categories = {
		TEXT("Presentation"), TEXT("Graphics"), TEXT("Controls"), TEXT("Interface"),
		TEXT("Accessibility"), TEXT("Audio"), TEXT("Gameplay"), TEXT("Gamepad")};
	const auto IsShown = [](FName Category)
	{
		// #9506: the Gamepad page is there only while ac.Gamepad is on.
		return Categories.Contains(Category) && (Category != TEXT("Gamepad") || AcGamepad::IsEnabled());
	};
	if (CategoryId.IsNone())
	{
		// #2974: a general open (no category named) returns to the page last shown this session, which the model
		// tracks across every rail switch and deep link; Interface the first time, or for a page no longer known.
		const FName Remembered = SettingsModel != nullptr ? SettingsModel->GetSelectedCategory() : NAME_None;
		CategoryId = IsShown(Remembered) ? Remembered : FName(TEXT("Interface"));
	}
	if (!IsShown(CategoryId))
	{
		return false;
	}
	if (CategoryId == TEXT("Presentation"))
	{
		static const TSet<FName> Settings = {
			NAME_None, TEXT("presentation.profile"), TEXT("Season"), TEXT("presentation.world_art"),
			TEXT("presentation.characters"), TEXT("presentation.animation"),
			TEXT("presentation.effects"), TEXT("presentation.interface_art"),
			TEXT("presentation.audio_sources"), TEXT("presentation.environment"),
			TEXT("presentation.water")};
		return Settings.Contains(SettingId);
	}
	if (CategoryId == TEXT("Graphics"))
	{
		static const TSet<FName> Settings = {
			NAME_None, TEXT("DisplayMode"), TEXT("Resolution"), TEXT("VSync"),
			TEXT("FrameRateLimit"), TEXT("BackgroundFrameRateLimit"), TEXT("UnfocusedMode"), TEXT("LetScreenTurnOff"), TEXT("ResolutionScale"), TEXT("Upscaler"),
			TEXT("FrameGeneration"), TEXT("LowLatency"), TEXT("OverallQuality"),
			TEXT("DetectRecommendedGraphics"), TEXT("WeatherQuality"), TEXT("SurfaceDetail"), TEXT("BiomeDressingQuality"),
			TEXT("CharacterDetail"), TEXT("AutoExposure"), TEXT("DepthOfField"), TEXT("Brightness"), TEXT("NightMode"), TEXT("DungeonMode"), TEXT("ViewDistanceQuality"),
			TEXT("AntiAliasingQuality"), TEXT("ShadowQuality"),
			TEXT("GlobalIlluminationQuality"), TEXT("ReflectionQuality"),
			TEXT("PostProcessQuality"), TEXT("TextureQuality"),
			TEXT("EffectsQuality"), TEXT("FoliageQuality"),
			TEXT("ShadingQuality"), TEXT("LandscapeQuality")};
		return Settings.Contains(SettingId);
	}
	if (CategoryId == TEXT("Interface"))
	{
		static const TSet<FName> Settings = {
			NAME_None, TEXT("UiScale"), TEXT("RynthWindowSize"), TEXT("UiStyle"), TEXT("AcuiGround"), TEXT("WorldTooltipAnchor"), TEXT("ItemTooltipComparison"),
			TEXT("ExaminePreview"), TEXT("ExamineSpellDescriptions"), TEXT("DungeonMapRevealAll"), TEXT("RotateCompassWithCharacter"),
			TEXT("EnableFindTarget"),
			TEXT("CompassImpassableTerrain"), TEXT("CompassContourLines"),
			TEXT("WindowDocking"),
			TEXT("OpenInventoryWhenLooting"),
			TEXT("AllowModsProtectedItems"),
			TEXT("OriginalViewChatFontSize"), TEXT("FloatingCombatText"),
			TEXT("FloatingCombatTextMisses"), TEXT("FloatingCombatTextHideSelfEvades"),
			TEXT("FloatingCombatTextHideNoDamageTaken"), TEXT("FloatingCombatTextHideSelfResists"),
			TEXT("FloatingCombatTextHideTargetEvades"), TEXT("FloatingCombatTextHideNoDamageDealt"),
			TEXT("FloatingCombatTextHideTargetResists"), TEXT("NameplateHostiles"), TEXT("NameplatePlayers"),
			TEXT("NameplateNpcs"), TEXT("NameplateVisibility"), TEXT("NameplateDistance"), TEXT("LowHealthWarning"),
			TEXT("LowHealthWarningThreshold"), TEXT("ResetHudLayout"), TEXT("NameplateEstimatedEffects"),
			TEXT("NameplateEffectIconSize"), TEXT("ColorItemsByCantrip"),
			TEXT("RecklessnessOnMissile")};
		return Settings.Contains(SettingId);
	}
	if (CategoryId == TEXT("Controls"))
	{
		if (SettingId.IsNone() || SettingId == TEXT("LookHorizontal") ||
			SettingId == TEXT("LookVertical") || SettingId == TEXT("InvertVerticalLook") ||
			SettingId == TEXT("DefaultCameraDistance"))
		{
			return true;
		}
		return AcInputActionCatalog::Find(SettingId) != nullptr;
	}
	if (CategoryId == TEXT("Gamepad"))
	{
		static const TSet<FName> Settings = {NAME_None, TEXT("GamepadLook"), TEXT("GamepadInvertVertical"),
			TEXT("GamepadDeadZone"), TEXT("GamepadVibration"), TEXT("GamepadLockOn"),
			TEXT("GamepadLightPushWalks"), TEXT("GamepadShowUse"), TEXT("ResetGamepad")};
		return Settings.Contains(SettingId) || AcInputActionCatalog::Find(SettingId) != nullptr;
	}
	if (CategoryId == TEXT("Accessibility"))
	{
		static const TSet<FName> Settings = {NAME_None, TEXT("ReduceLightningFlashes"),
			TEXT("ReduceEnvironmentalMotion"), TEXT("TextScale"), TEXT("CursorSize"),
			TEXT("accessibility.reduce_environmental_motion"), TEXT("HighContrastUi"),
			TEXT("MonoDownmix"), TEXT("ReducedDynamics"), TEXT("HighlightUnclimbableSlopes"),
			TEXT("HighlightImpassableWater"), TEXT("TerrainHighlightDistance"),
			TEXT("SlopeHighlightColor"), TEXT("WaterHighlightColor"), TEXT("TerrainHighlightOpacity")};
		return Settings.Contains(SettingId);
	}
	if (CategoryId == TEXT("Audio"))
	{
		static const TSet<FName> Settings = {NAME_None, TEXT("MattekarEffectsVolume"),
			TEXT("WorldVolume"), TEXT("AmbienceVolume"), TEXT("WeatherVolume"),
			TEXT("InterfaceVolume"), TEXT("MusicVolume"), TEXT("AudioFidelity"), TEXT("Headphones3D"),
			TEXT("NormalizeEffects")};
		return Settings.Contains(SettingId);
	}
	if (CategoryId == TEXT("Gameplay"))
	{
		return SettingId.IsNone() ||
			AcPlayerOptionCatalog::Find(SettingId) != nullptr;
	}
	return false;
}

bool UMattekarSettingsSubsystem::OpenSettings(
	FName CategoryId, FName SettingId, bool bDirectEntry)
{
	if (SettingsModel == nullptr || !ValidateDeepLink(CategoryId, SettingId))
	{
		if (SettingsModel != nullptr)
		{
			SettingsModel->SetStatus(NSLOCTEXT("MattekarSettings",
				"UnknownDeepLink", "Unknown settings deep link."));
		}
		return false;
	}
	SettingsModel->RestoreDraft();
	const FName PreviousCategory = SettingsModel->GetSelectedCategory();
	const FName PreviousSetting = SettingsModel->GetSelectedSetting();
	SettingsModel->SetDeepLink(CategoryId, SettingId);
	if (!OpenSystemMenu())
	{
		// #2974: a page that never showed is not the page the next general open returns to.
		SettingsModel->SetDeepLink(PreviousCategory, PreviousSetting);
		return false;
	}
	SettingsWidget->ShowSettings(bDirectEntry, CategoryId);
	return true;
}

bool UMattekarSettingsSubsystem::OpenCredits()
{
	if (!OpenSystemMenu())
	{
		return false;
	}
	SettingsWidget->ShowCredits();
	return true;
}

bool UMattekarSettingsSubsystem::OpenSystemMenu()
{
	UWorld* World = GetWorld();
	if (AcHudVisibility::IsOriginalViewPresented(World))
	{
		return false;
	}
	if (const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr)
	{
		const UAcStatusOnlyDomain* StatusOnly = Bridge->GetDomain<UAcStatusOnlyDomain>();
		if (StatusOnly && StatusOnly->IsStatusWindowActive())
		{
			return false;
		}
	}
	if (SettingsWidget != nullptr)
	{
		UGameViewportClient* CurrentViewport = World != nullptr
			? World->GetGameViewport() : nullptr;
		if (ShellWorld.Get() == World && CapturedViewport.Get() == CurrentViewport &&
			SettingsWidget->GetWorld() == World)
		{
			SettingsWidget->ShowSystemRoot();
			SettingsWidget->FocusInitialControl();
			return true;
		}
		CloseSystemMenu();
	}
	APlayerController* PlayerController = World != nullptr
		? World->GetFirstPlayerController() : nullptr;
	if (World == nullptr || PlayerController == nullptr)
	{
		if (SettingsModel != nullptr)
		{
			SettingsModel->SetStatus(NSLOCTEXT("MattekarSettings",
				"LocalViewportRequired", "The system menu needs a local player viewport."));
		}
		return false;
	}

	UClass* ResolvedClass = SettingsWidgetClass.LoadSynchronous();
	if (ResolvedClass == nullptr || !ResolvedClass->IsChildOf(UAcSettingsWidget::StaticClass()))
	{
		UE_LOG(LogAcUi, Warning,
			TEXT("Settings widget class '%s' is unavailable; using the native fallback"),
			*SettingsWidgetClass.ToString());
		ResolvedClass = UAcSettingsWidget::StaticClass();
	}
	// #2425: a menu closed in this world for this player opens again as it was built; only its pages refresh.
	if (ClosedSettingsWidget != nullptr && ClosedSettingsWorld.Get() == World &&
		ClosedSettingsWidget->GetClass() == ResolvedClass &&
		ClosedSettingsWidget->GetOwningPlayer() == PlayerController)
	{
		SettingsWidget = ClosedSettingsWidget;
	}
	else
	{
		SettingsWidget = CreateWidget<UAcSettingsWidget>(World, ResolvedClass);
	}
	ClosedSettingsWidget = nullptr;
	ClosedSettingsWorld.Reset();
	if (SettingsWidget == nullptr)
	{
		return false;
	}
	if (FSlateApplication::IsInitialized())
	{
		CapturedKeyboardFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
	}
	SettingsWidget->SetSettingsSubsystem(this);
	SettingsWidget->SetAnchorsInViewport(FAnchors(0.0f, 0.0f, 1.0f, 1.0f));
	SettingsWidget->SetAlignmentInViewport(FVector2D::ZeroVector);
	SettingsWidget->AddToViewport(AcUiZBands::SystemMenu);
	SettingsWidget->ShowSystemRoot();

	CapturedPlayerController = PlayerController;
	CapturedViewport = World->GetGameViewport();
	ShellWorld = World;
	SetShellInputBlocked(true);
	FInputModeUIOnly InputMode;
	InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	InputMode.SetWidgetToFocus(SettingsWidget->TakeWidget());
	PlayerController->SetInputMode(InputMode);
	if (UGameViewportClient* Viewport = World->GetGameViewport())
	{
		Viewport->SetMouseCaptureMode(EMouseCaptureMode::NoCapture);
		Viewport->SetHideCursorDuringCapture(false);
	}
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().ReleaseMouseCapture();
	}
	SettingsWidget->FocusInitialControl();
	if (UMattekarCursorSubsystem* Cursor =
		GetGameInstance()->GetSubsystem<UMattekarCursorSubsystem>())
	{
		Cursor->SetRoleLease(TEXT("settings.shell"), AC_CURSOR_ROLE_ARROW, 1000, true);
		Cursor->SetVisibilityLease(TEXT("settings.shell"), true, 1000, true);
	}
	return true;
}

void UMattekarSettingsSubsystem::CloseSystemMenu()
{
	if (UMattekarCursorSubsystem* Cursor = GetGameInstance() != nullptr
		? GetGameInstance()->GetSubsystem<UMattekarCursorSubsystem>() : nullptr)
	{
		Cursor->ClearVisibilityLease(TEXT("settings.shell"));
		Cursor->ClearRoleLease(TEXT("settings.shell"));
	}
	UWorld* OwnerWorld = ShellWorld.Get();
	const TSharedPtr<SWidget> FocusToRestore = CapturedKeyboardFocus.Pin();
	if (SettingsWidget != nullptr)
	{
		CancelDraft();
		SettingsWidget->SetSettingsSubsystem(nullptr);
		SettingsWidget->RemoveFromParent();
		ClosedSettingsWidget = SettingsWidget;
		ClosedSettingsWorld = OwnerWorld != nullptr ? OwnerWorld : SettingsWidget->GetWorld();
		SettingsWidget = nullptr;
	}
	APlayerController* PlayerController = CapturedPlayerController.Get();
	UWorld* World = GetWorld();
	UGameViewportClient* CurrentViewport = World != nullptr ? World->GetGameViewport() : nullptr;
	const bool bSameViewport = PlayerController != nullptr &&
		World != nullptr && PlayerController->GetWorld() == World &&
		CapturedViewport.Get() == CurrentViewport;
	if (bSameViewport)
	{
		UAcBridgeSubsystem* Bridge = World->GetSubsystem<UAcBridgeSubsystem>();
		const bool bInWorld = Bridge != nullptr && Bridge->WasLastFrameInWorld();
		if (bInWorld)
		{
			bool bCanRestoreFocus = false;
			if (FocusToRestore.IsValid() && FocusToRestore->SupportsKeyboardFocus() &&
				FSlateApplication::IsInitialized())
			{
				FWidgetPath FocusPath;
				bCanRestoreFocus = FSlateApplication::Get().FindPathToWidget(
					FocusToRestore.ToSharedRef(), FocusPath, EVisibility::Visible);
			}
			FInputModeGameAndUI InputMode;
			InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
			InputMode.SetHideCursorDuringCapture(false);
			if (bCanRestoreFocus)
			{
				InputMode.SetWidgetToFocus(FocusToRestore);
			}
			PlayerController->SetInputMode(InputMode);
			UAcBridgeInput::RestoreGameplayMouseCapture(*CurrentViewport);
			CurrentViewport->SetHideCursorDuringCapture(false);
			if (bCanRestoreFocus)
			{
				FSlateApplication::Get().SetKeyboardFocus(
					FocusToRestore, EFocusCause::SetDirectly);
			}
		}
		else
		{
			FInputModeUIOnly InputMode;
			InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
			if (FocusToRestore.IsValid())
			{
				InputMode.SetWidgetToFocus(FocusToRestore);
			}
			PlayerController->SetInputMode(InputMode);
			if (FocusToRestore.IsValid() && FSlateApplication::IsInitialized())
			{
				FSlateApplication::Get().SetKeyboardFocus(
					FocusToRestore, EFocusCause::SetDirectly);
			}
			else if (UAcBridgeSubsystem* FocusBridge = World->GetSubsystem<UAcBridgeSubsystem>())
			{
				if (UAcPreWorldDomain* PreWorld = FocusBridge->GetPreWorldDomain())
				{
					PreWorld->RestoreScreenFocusAfterModal();
				}
			}
		}
	}
	SetShellInputBlockedForWorld(OwnerWorld != nullptr ? OwnerWorld : World, false);
	CapturedPlayerController.Reset();
	CapturedViewport.Reset();
	ShellWorld.Reset();
	CapturedKeyboardFocus.Reset();
}

void UMattekarSettingsSubsystem::SetShellInputBlocked(bool bBlocked)
{
	SetShellInputBlockedForWorld(GetWorld(), bBlocked);
}

void UMattekarSettingsSubsystem::SetShellInputBlockedForWorld(
	UWorld* World, bool bBlocked)
{
	if (World != nullptr)
	{
		if (UAcBridgeSubsystem* Bridge = World->GetSubsystem<UAcBridgeSubsystem>())
		{
			if (UAcOverlayComposite* Overlay = Bridge->GetDomain<UAcOverlayComposite>())
			{
				Overlay->SetShellModalActive(bBlocked);
			}
			if (UAcRynthPanelsDomain* RynthPanels = Bridge->GetDomain<UAcRynthPanelsDomain>())
			{
				RynthPanels->SetShellModalActive(bBlocked);
			}
			if (UAcBridgeInput* Input = Bridge->GetInputSource())
			{
				Input->SetModalInputBlocked(bBlocked);
			}
		}
	}
}

void UMattekarSettingsSubsystem::ReconcileShellInputOwnership(UWorld* World)
{
	// Derived every tick, not trusted to edges: whatever left the flags behind (a world or tool
	// handoff, a missed close), they follow the menu's ownership again within a frame.
	UAcBridgeSubsystem* Bridge = World != nullptr ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	if (Bridge == nullptr)
	{
		return;
	}
	const bool bOwned = SettingsWidget != nullptr && ShellWorld.Get() == World;
	const UAcOverlayComposite* Overlay = Bridge->GetDomain<UAcOverlayComposite>();
	const UAcRynthPanelsDomain* RynthPanels = Bridge->GetDomain<UAcRynthPanelsDomain>();
	const UAcBridgeInput* Input = Bridge->GetInputSource();
	if ((Overlay != nullptr && Overlay->IsShellModalActive() != bOwned) ||
		(RynthPanels != nullptr && RynthPanels->IsShellModalActive() != bOwned) ||
		(Input != nullptr && Input->IsModalInputBlocked() != bOwned))
	{
		SetShellInputBlockedForWorld(World, bOwned);
	}
}

void UMattekarSettingsSubsystem::RegisterEscapeDismissable(UObject* Surface)
{
	if (Surface == nullptr || Cast<IAcEscapeDismissable>(Surface) == nullptr)
	{
		return;
	}
	EscapeDismissables.RemoveAll(
		[Surface](const TWeakObjectPtr<UObject>& Entry)
		{
			return !Entry.IsValid() || Entry.Get() == Surface;
		});
	EscapeDismissables.Add(Surface);
}

void UMattekarSettingsSubsystem::UnregisterEscapeDismissable(UObject* Surface)
{
	EscapeDismissables.RemoveAll(
		[Surface](const TWeakObjectPtr<UObject>& Entry)
		{
			return !Entry.IsValid() || Entry.Get() == Surface;
		});
}

void UMattekarSettingsSubsystem::GetEscapeConsumersTopFirst(TArray<UObject*>& OutConsumers) const
{
	OutConsumers.Reset();
	// The same newest-first walk TryDismissRegisteredSurface makes, without pruning.
	for (int32 Index = EscapeDismissables.Num() - 1; Index >= 0; --Index)
	{
		if (UObject* Surface = EscapeDismissables[Index].Get())
		{
			OutConsumers.Add(Surface);
		}
	}
}

bool UMattekarSettingsSubsystem::TryDismissRegisteredSurface(UObject* Surface)
{
	IAcEscapeDismissable* Dismissable = Cast<IAcEscapeDismissable>(Surface);
	return Dismissable != nullptr && Dismissable->DismissForEscape();
}

EAcEscapeOutcome UMattekarSettingsSubsystem::GetLastEscapeOutcome(UObject*& OutSurface) const
{
	OutSurface = LastEscapeOutcome == EAcEscapeOutcome::Surface ? LastEscapeSurface.Get() : nullptr;
	return LastEscapeOutcome;
}

UAcUiWindowManager* UMattekarSettingsSubsystem::FindEscapeWindowManager() const
{
	const UGameInstance* GameInstance = GetGameInstance();
	return UAcUiWindowManager::Get(GameInstance != nullptr ? GameInstance->GetWorld() : nullptr);
}

void UMattekarSettingsSubsystem::BuildEscapePlan(TArray<FAcUiEscapeStep>& OutSteps,
	TArray<UObject*>& OutSurfaces) const
{
	FAcUiEscapeInputs Inputs;
	Inputs.bSystemMenuOpen = SettingsWidget != nullptr;
	if (FSlateApplication::IsInitialized())
	{
		Inputs.bDragDropping = FSlateApplication::Get().IsDragDropping();
		Inputs.bMenusVisible = FSlateApplication::Get().AnyMenusVisible();
	}
	GetEscapeConsumersTopFirst(OutSurfaces);
	for (const UObject* Surface : OutSurfaces)
	{
		// Named by panel id where it has one (Chat, PreWorld), else by its object name.
		const FName Id = AcUiPanels::IdForSurface(Surface);
		Inputs.SurfacesTopFirst.Add(Id.IsNone() ? Surface->GetFName() : Id);
	}
	if (const UAcUiWindowManager* WindowManager = FindEscapeWindowManager())
	{
		WindowManager->DescribeEscapeWindows(Inputs.WindowsBottomFirst);
		WindowManager->DescribeEscapeFocus(Inputs);
	}
	AcUiEscape::BuildEscapePlan(Inputs, OutSteps);
}

bool UMattekarSettingsSubsystem::HandleEscape(bool bMayOpenSystemMenu, bool bFromStart,
	const TFunction<bool(const FAcUiEscapeStep&)>& TakeWindowStep)
{
	LastEscapeSurface.Reset();
	EscapeDismissables.RemoveAll([](const TWeakObjectPtr<UObject>& Entry) { return !Entry.IsValid(); });
	TArray<FAcUiEscapeStep> Steps;
	TArray<UObject*> Surfaces;
	BuildEscapePlan(Steps, Surfaces);
	UAcUiWindowManager* WindowManager = FindEscapeWindowManager();
	for (const FAcUiEscapeStep& Step : Steps)
	{
		// The consumer is logged by its panel id (or what took the key): a surface that
		// swallows Escape otherwise leaves no trace of why the System Menu never opened.
		const FString Label = AcUiEscape::DescribeStep(Step);
		switch (Step.Kind)
		{
		case EAcUiEscapeStepKind::SystemMenu:
			UE_LOG(LogAcUi, Log, TEXT("Escape handled by the System Menu"));
			LastEscapeOutcome = EAcEscapeOutcome::SystemMenuHandled;
			return SettingsWidget->HandleShellEscape(bFromStart);
		case EAcUiEscapeStepKind::PassToDragDrop:
			UE_LOG(LogAcUi, Log, TEXT("Escape left to Slate to cancel the drag-drop"));
			LastEscapeOutcome = EAcEscapeOutcome::DragDropPassed;
			return false;
		case EAcUiEscapeStepKind::DismissMenus:
			// Slate's menus and a window's open kit menu (UAcUiContextMenu).
			UAcUiWindowManager::DismissAllMenus();
			UE_LOG(LogAcUi, Log, TEXT("Escape dismissed the open menus"));
			LastEscapeOutcome = EAcEscapeOutcome::MenusDismissed;
			return true;
		case EAcUiEscapeStepKind::Surface:
		{
			UObject* Surface = Surfaces.IsValidIndex(Step.SurfaceIndex) ? Surfaces[Step.SurfaceIndex] : nullptr;
			const IAcEscapeDismissable* Dismissable = Cast<IAcEscapeDismissable>(Surface);
			if (bFromStart && Dismissable && Dismissable->LeavesStartToSystemMenu())
			{
				break;
			}
			if (TryDismissRegisteredSurface(Surface))
			{
				UE_LOG(LogAcUi, Log, TEXT("Escape consumed by %s"), *Label);
				LastEscapeOutcome = EAcEscapeOutcome::Surface;
				LastEscapeSurface = Surface;
				return true;
			}
			break;
		}
		case EAcUiEscapeStepKind::ClaimDismiss:
		case EAcUiEscapeStepKind::TextEntry:
		case EAcUiEscapeStepKind::WindowDismiss:
		case EAcUiEscapeStepKind::WindowClose:
		{
			if (TakeWindowStep && TakeWindowStep(Step))
			{
				LastEscapeOutcome = EAcEscapeOutcome::Surface;
				return true;
			}
			UObject* Consumer = nullptr;
			bool bOpenSystemMenu = false;
			if (WindowManager != nullptr && WindowManager->RunEscapeWindowStep(Step, Consumer, &bOpenSystemMenu))
			{
				if (bOpenSystemMenu)
				{
					if (!bMayOpenSystemMenu)
					{
						return true;
					}
					// A second Escape on an operation that still blocks the window's close.
					const bool bOpened = OpenSystemMenu();
					UE_LOG(LogAcUi, Log, TEXT("Escape on %s (its close is blocked) %s the System Menu"), *Label,
						bOpened ? TEXT("opened") : TEXT("could not open"));
					LastEscapeOutcome = bOpened
						? EAcEscapeOutcome::SystemMenuOpened : EAcEscapeOutcome::SystemMenuNotOpened;
					return bOpened;
				}
				UE_LOG(LogAcUi, Log, TEXT("Escape consumed by %s"), *Label);
				LastEscapeOutcome = EAcEscapeOutcome::Surface;
				LastEscapeSurface = Consumer;
				return true;
			}
			break;
		}
		case EAcUiEscapeStepKind::OpenSystemMenu:
		{
			if (!bMayOpenSystemMenu)
			{
				return false;
			}
			const bool bOpened = OpenSystemMenu();
			UE_LOG(LogAcUi, Log, TEXT("Escape %s the System Menu"),
				bOpened ? TEXT("opened") : TEXT("could not open"));
			LastEscapeOutcome = bOpened
				? EAcEscapeOutcome::SystemMenuOpened : EAcEscapeOutcome::SystemMenuNotOpened;
			return bOpened;
		}
		}
	}
	return false;
}

bool UMattekarSettingsSubsystem::IsSettingsPageOpen() const
{
	return SettingsWidget != nullptr && SettingsWidget->IsShowingSettings();
}

FString UMattekarSettingsSubsystem::GetResolvedWidgetClassPath() const
{
	return SettingsWidget != nullptr ? SettingsWidget->GetClass()->GetPathName() : FString();
}

bool UMattekarSettingsSubsystem::IsUsingNativeFallback() const
{
	return SettingsWidget != nullptr && SettingsWidget->GetClass() == UAcSettingsWidget::StaticClass();
}

bool UMattekarSettingsSubsystem::HasSettingsCertificationLayout() const
{
	return SettingsWidget != nullptr && SettingsWidget->HasCertificationLayout();
}

bool UMattekarSettingsSubsystem::IsSettingsCertificationLayoutContainedInSafeZone() const
{
	return SettingsWidget != nullptr &&
		SettingsWidget->IsCertificationLayoutContainedInSafeZone();
}

bool UMattekarSettingsSubsystem::AreSettingsCertificationActionsVisible() const
{
	return SettingsWidget != nullptr &&
		SettingsWidget->AreCertificationActionsVisible();
}

FVector2D UMattekarSettingsSubsystem::GetSettingsCertificationLocalSize() const
{
	return SettingsWidget != nullptr
		? SettingsWidget->GetCertificationLocalSize() : FVector2D::ZeroVector;
}

int32 UMattekarSettingsSubsystem::GetSettingsCertificationFocusableControlCount() const
{
	return SettingsWidget != nullptr
		? SettingsWidget->GetCertificationFocusableControlCount() : 0;
}

int32 UMattekarSettingsSubsystem::GetSettingsCertificationAccessibleControlCount() const
{
	return SettingsWidget != nullptr
		? SettingsWidget->GetCertificationAccessibleControlCount() : 0;
}

FString UMattekarSettingsSubsystem::GetSettingsCertificationFocusedControl() const
{
	return SettingsWidget != nullptr
		? SettingsWidget->GetCertificationFocusedControl() : FString();
}

uint32 UMattekarSettingsSubsystem::GetSettingsAccessibilityAnnouncementSerial() const
{
	return SettingsWidget != nullptr
		? SettingsWidget->GetAccessibilityAnnouncementSerial() : 0u;
}

FText UMattekarSettingsSubsystem::GetLastSettingsAccessibilityAnnouncement() const
{
	return SettingsWidget != nullptr
		? SettingsWidget->GetLastAccessibilityAnnouncement() : FText::GetEmpty();
}

bool UMattekarSettingsSubsystem::IsShellBoundToCurrentWorld() const
{
	UWorld* World = GetWorld();
	return SettingsWidget == nullptr ||
		(World != nullptr && ShellWorld.Get() == World &&
		 CapturedViewport.Get() == World->GetGameViewport() &&
		 SettingsWidget->GetWorld() == World);
}

bool UMattekarSettingsSubsystem::IsAudioRoutingBoundToCurrentWorld() const
{
	UWorld* World = GetWorld();
	// Bound to the world is not enough: the mix must be on the device the world plays through (#1956).
	return World == nullptr
		? !bAudioMixPushed
		: bAudioMixPushed && AudioWorld.Get() == World &&
			AudioDeviceId == AcUtil::AcGetWorldAudioDeviceId(World);
}
