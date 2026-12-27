#include "MattekarGameUserSettings.h"

#include "AcAppFocus.h"
#include "AcBridgeLog.h"
#include "MattekarPlayerSettings.h"
#include "MattekarSettingsBootstrap.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "GenericPlatform/GenericWindow.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Scalability.h"
#include "Widgets/SWindow.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif

// t.MaxFPS 0 alone does not last: every change of cap (entering the world, focus, another display) publishes
// t.MaxFPS again at whatever priority it was last set with.
static TAutoConsoleVariable<int32> CVarFrameRateUncapped(TEXT("ac.FrameRateUncapped"), 0,
	TEXT("1 lifts every frame rate cap Mattekar applies (the player's limits, the pre-world cap and the unfocused cap) ")
	TEXT("while it is set, for performance runs. Never saved; 0 puts the caps back."));

bool MattekarResolutionScale::IsUnset(float RawValue)
{
	return !FMath::IsFinite(RawValue) || RawValue <= 0.0f;
}

float MattekarResolutionScale::Normalize(
	float RawValue, float EngineMin, float EngineMax)
{
	const float SafeMin = FMath::Max(Min, EngineMin);
	const float SafeMax = FMath::Max(SafeMin, FMath::Min(Max, EngineMax));
	return FMath::Clamp(IsUnset(RawValue) ? Default : RawValue, SafeMin, SafeMax);
}

bool MattekarDisplaySize::IsUsable(FIntPoint Size)
{
	return Size.X >= MinWidth && Size.Y >= MinHeight;
}

FIntPoint MattekarDisplaySize::ForMode(EWindowMode::Type Mode, FIntPoint LastUsed, FIntPoint Desktop)
{
	if (Mode != EWindowMode::WindowedFullscreen && IsUsable(LastUsed))
	{
		return LastUsed;
	}
	const FIntPoint Fallback(1280, 720);
	if (!IsUsable(Desktop))
	{
		return Fallback;
	}
	if (Mode != EWindowMode::Windowed)
	{
		return Desktop;
	}
	// The largest common size that leaves room for the title bar and the rest of the desktop.
	const FIntPoint Room(Desktop.X * 3 / 4, Desktop.Y * 3 / 4);
	for (const FIntPoint Size : {FIntPoint(2560, 1440), FIntPoint(1920, 1080), FIntPoint(1600, 900), Fallback})
	{
		if (Size.X <= Room.X && Size.Y <= Room.Y)
		{
			return Size;
		}
	}
	return FIntPoint(FMath::Max(Room.X, MinWidth), FMath::Max(Room.Y, MinHeight));
}

bool MattekarFrameRate::IsValid(float Limit)
{
	return FMath::IsFinite(Limit) &&
		(Limit == 0.0f || (Limit >= Min && Limit <= Max));
}

float MattekarFrameRate::Normalize(float Limit)
{
	return !FMath::IsFinite(Limit) || Limit <= 0.0f ? 0.0f : FMath::Clamp(FMath::RoundToFloat(Limit), Min, Max);
}

float MattekarFrameRate::NormalizeForeground(float Limit)
{
	return Limit == MatchDisplay ? MatchDisplay : Normalize(Limit);
}

float MattekarFrameRate::FromRefreshRate(float RefreshRate)
{
	return FMath::IsFinite(RefreshRate) && RefreshRate > 0.0f ? RefreshRate : FallbackRefreshRate;
}

float MattekarFrameRate::MatchDisplayLimit(float RefreshRate)
{
	return FMath::Max(FromRefreshRate(RefreshRate), MatchDisplayMin);
}

float MattekarFrameRate::ResolveEffective(float Limit, float BackgroundLimit, bool bHasFocus,
	TOptional<float> PreWorldRefreshRate, TOptional<float> UnfocusedOverrideLimit, TOptional<float> DisplayRefreshRate)
{
	if (Limit == MatchDisplay)
	{
		Limit = DisplayRefreshRate.IsSet() ? MatchDisplayLimit(DisplayRefreshRate.GetValue()) : 0.0f;
	}
	if (PreWorldRefreshRate.IsSet())
	{
		const float PreWorldLimit = FromRefreshRate(PreWorldRefreshRate.GetValue());
		Limit = Limit > 0.0f ? FMath::Min(Limit, PreWorldLimit) : PreWorldLimit;
	}
	if (!bHasFocus && BackgroundLimit > 0.0f)
	{
		Limit = Limit > 0.0f ? FMath::Min(Limit, BackgroundLimit) : BackgroundLimit;
	}
	if (UnfocusedOverrideLimit.IsSet())
	{
		const float Override = UnfocusedOverrideLimit.GetValue();
		if (FMath::IsFinite(Override) && Override > 0.0f)
		{
			Limit = Limit > 0.0f ? FMath::Min(Limit, Override) : Override;
		}
	}
	return Limit;
}

void UMattekarGameUserSettings::SetToDefaults()
{
	Super::SetToDefaults();
	bFrameRateUnlimited = false;
	BackgroundFrameRateLimit = 0.0f;
	LastFullscreenResolution = FIntPoint(0, 0);
	LastWindowedResolution = FIntPoint(0, 0);
}

float UMattekarGameUserSettings::GetEffectiveFrameRateLimit()
{
	return ResolvePublishedFrameRateLimit(AcAppFocus::HasInputFocus());
}

float UMattekarGameUserSettings::ResolvePublishedFrameRateLimit(bool bHasFocus) const
{
	return CVarFrameRateUncapped.GetValueOnGameThread() != 0 ? 0.0f
		: MattekarFrameRate::ResolveEffective(GetForegroundFrameRateLimit(), BackgroundFrameRateLimit, bHasFocus,
			PreWorldRefreshRate, UnfocusedOverrideLimit, DisplayRefreshRate);
}

float UMattekarGameUserSettings::GetForegroundFrameRateLimit() const
{
	const float Limit = GetFrameRateLimit();
	return Limit == 0.0f && !bFrameRateUnlimited ? MattekarFrameRate::MatchDisplay : Limit;
}

void UMattekarGameUserSettings::SetForegroundFrameRateLimit(float Value)
{
	const float Limit = MattekarFrameRate::NormalizeForeground(Value);
	bFrameRateUnlimited = Limit == 0.0f;
	SetFrameRateLimit(FMath::Max(Limit, 0.0f));
}

void UMattekarGameUserSettings::UpdateRuntimeFrameRateLimit(bool bHasFocus,
	TOptional<float> InPreWorldRefreshRate, TOptional<float> InUnfocusedOverrideLimit,
	TOptional<float> InDisplayRefreshRate)
{
	const bool bBackgroundActive = BackgroundFrameRateLimit > 0.0f && !bHasFocus;
	const bool bUncapped = CVarFrameRateUncapped.GetValueOnGameThread() != 0;
	const bool bMatchedRateChanged = InDisplayRefreshRate != DisplayRefreshRate
		&& GetForegroundFrameRateLimit() == MattekarFrameRate::MatchDisplay;
	// Kept whatever the limit is, so an apply that switches to MatchDisplay publishes the right rate.
	DisplayRefreshRate = InDisplayRefreshRate;
	if (bBackgroundActive != bBackgroundFrameRateLimitActive || InPreWorldRefreshRate != PreWorldRefreshRate
		|| InUnfocusedOverrideLimit != UnfocusedOverrideLimit || bMatchedRateChanged
		|| bUncapped != bFrameRateUncappedActive)
	{
		bFrameRateUncappedActive = bUncapped;
		bBackgroundFrameRateLimitActive = bBackgroundActive;
		PreWorldRefreshRate = InPreWorldRefreshRate;
		UnfocusedOverrideLimit = InUnfocusedOverrideLimit;
		SetFrameRateLimitCVar(ResolvePublishedFrameRateLimit(bHasFocus));
	}
}

void UMattekarGameUserSettings::EndRuntimeFrameRateLimit()
{
	const bool bHadRuntimeLimit = PreWorldRefreshRate.IsSet() || UnfocusedOverrideLimit.IsSet()
		|| bBackgroundFrameRateLimitActive || BackgroundFrameRateLimit > 0.0f || bFrameRateUncappedActive
		|| (DisplayRefreshRate.IsSet() && GetForegroundFrameRateLimit() == MattekarFrameRate::MatchDisplay);
	bFrameRateUncappedActive = false;
	DisplayRefreshRate.Reset();
	bBackgroundFrameRateLimitActive = false;
	PreWorldRefreshRate.Reset();
	UnfocusedOverrideLimit.Reset();
	if (bHadRuntimeLimit)
	{
		SetFrameRateLimitCVar(Super::GetEffectiveFrameRateLimit());
	}
}

bool UMattekarGameUserSettings::BeginMattekarDisplayPreview()
{
	if (bDisplayPreviewPending)
	{
		return false;
	}
	// The currently running mode is the only honest recovery baseline. Recording it here
	// also repairs a stale last-confirmed pair before the engine's resize callback begins.
	ConfirmAndRememberVideoMode();
	bDisplayPreviewPending = true;
	return true;
}

bool UMattekarGameUserSettings::KeepMattekarDisplayPreview()
{
	if (!bDisplayPreviewPending)
	{
		return false;
	}
	bDisplayPreviewPending = false;
	ConfirmAndRememberVideoMode();
	return true;
}

bool UMattekarGameUserSettings::RevertMattekarDisplayPreview()
{
	if (!bDisplayPreviewPending)
	{
		return false;
	}
	bDisplayPreviewPending = false;
	RevertVideoMode();
	return true;
}

void UMattekarGameUserSettings::ConfirmVideoMode()
{
	if (HeldResolution.IsSet())
	{
		// The engine has just stored the temporary window's size.
		SetScreenResolution(HeldResolution.GetValue());
		return;
	}
	if (!bDisplayPreviewPending)
	{
		ConfirmAndRememberVideoMode();
	}
}

void UMattekarGameUserSettings::ConfirmAndRememberVideoMode()
{
	Super::ConfirmVideoMode();
	const FIntPoint Size = GetScreenResolution();
	if (!MattekarDisplaySize::IsUsable(Size))
	{
		return;
	}
	if (GetFullscreenMode() == EWindowMode::Fullscreen)
	{
		LastFullscreenResolution = Size;
	}
	else if (GetFullscreenMode() == EWindowMode::Windowed)
	{
		LastWindowedResolution = Size;
	}
}

void UMattekarGameUserSettings::BeginTemporaryWindow()
{
	if (!HeldResolution.IsSet())
	{
		HeldResolution = GetScreenResolution();
	}
}

void UMattekarGameUserSettings::EndTemporaryWindow()
{
	if (HeldResolution.IsSet())
	{
		SetScreenResolution(HeldResolution.GetValue());
		HeldResolution.Reset();
	}
}

FIntPoint UMattekarGameUserSettings::GetLastResolution(EWindowMode::Type Mode) const
{
	return Mode == EWindowMode::Fullscreen ? LastFullscreenResolution
		: Mode == EWindowMode::Windowed ? LastWindowedResolution : FIntPoint(0, 0);
}

FIntPoint UMattekarGameUserSettings::GetGameDesktopResolution() const
{
#if PLATFORM_WINDOWS
	const TSharedPtr<SWindow> Window = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWindow() : nullptr;
	const TSharedPtr<FGenericWindow> NativeWindow = Window ? Window->GetNativeWindow() : nullptr;
	if (NativeWindow)
	{
		const HMONITOR Monitor = ::MonitorFromWindow(
			static_cast<HWND>(NativeWindow->GetOSWindowHandle()), MONITOR_DEFAULTTONEAREST);
		MONITORINFOEXW Info{};
		Info.cbSize = sizeof(Info);
		if (Monitor && ::GetMonitorInfoW(Monitor, &Info))
		{
			// Exclusive fullscreen changes the display's mode; the desktop's own is the one Windows goes back to.
			DEVMODEW Mode{};
			Mode.dmSize = sizeof(Mode);
			if (Window->GetWindowMode() == EWindowMode::Fullscreen
				&& ::EnumDisplaySettingsW(Info.szDevice, ENUM_REGISTRY_SETTINGS, &Mode)
				&& Mode.dmPelsWidth > 0 && Mode.dmPelsHeight > 0)
			{
				return FIntPoint(static_cast<int32>(Mode.dmPelsWidth), static_cast<int32>(Mode.dmPelsHeight));
			}
			return FIntPoint(Info.rcMonitor.right - Info.rcMonitor.left, Info.rcMonitor.bottom - Info.rcMonitor.top);
		}
	}
#endif
	return GetDesktopResolution();
}

bool UMattekarGameUserSettings::SaveMattekarPair(FString& OutError)
{
	return UMattekarPlayerSettings::CommitCurrentPair(*this, OutError);
}

void UMattekarGameUserSettings::LoadSettings(bool bForceReload)
{
	// #8707: the base loader writes a converted deprecated window position with SaveConfig, which flushes
	// GameUserSettings.ini behind the settings journal before the owner has loaded it. Reload first (the
	// cloud-file hook the base would run first is unused), then keep the branch out of engine flushes.
	if (bForceReload)
	{
		LoadConfigIni(true);
	}
	if (GConfig)
	{
		if (FConfigFile* File = GConfig->Find(GGameUserSettingsIni))
		{
			File->NoSave = true;
		}
	}
	Super::LoadSettings(false);
}

void UMattekarGameUserSettings::SaveSettings()
{
	if (!UMattekarPlayerSettings::IsMigrationCompleted())
	{
		// Engine startup can request a virtual save before MattekarUser migration owns a
		// real candidate. The migration commit that follows is authoritative; publishing
		// the player-settings CDO here would manufacture a false generation.
		const FMattekarSettingsBootstrapStatus& Bootstrap =
			FMattekarSettingsBootstrap::GetStatus();
		if (Bootstrap.bRecoveryAttempted && !Bootstrap.bAvailable)
		{
			PendingPersistenceError = Bootstrap.Error.IsEmpty()
				? TEXT("settings bootstrap is unavailable before migration")
				: Bootstrap.Error;
			UE_LOG(LogAcUi, Warning,
				TEXT("Discarding GameUserSettings virtual save because settings bootstrap failed: %s"),
				*PendingPersistenceError);
		}
		else
		{
			UE_LOG(LogAcUi, Verbose,
				TEXT("Deferring GameUserSettings virtual save until Mattekar migration completes"));
		}
		return;
	}
	FString Error;
	if (!SaveMattekarPair(Error))
	{
		PendingPersistenceError = Error;
		UE_LOG(LogAcUi, Error, TEXT("GameUserSettings pair save failed: %s"), *Error);
	}
	else
	{
		PendingPersistenceError.Reset();
	}
}

bool UMattekarGameUserSettings::ConsumeMattekarPersistenceError(FString& OutError)
{
	if (PendingPersistenceError.IsEmpty())
	{
		OutError.Reset();
		return false;
	}
	OutError = MoveTemp(PendingPersistenceError);
	PendingPersistenceError.Reset();
	return true;
}

bool UMattekarGameUserSettings::ConsumeFreshProfile()
{
	const bool bWasFresh = bFreshProfile;
	bFreshProfile = false;
	return bWasFresh;
}

void UMattekarGameUserSettings::AdoptPairScalabilityInEditor()
{
	// FEngineLoop::PreInit loads the startup groups from GEditorSettingsIni whenever the
	// editor token is present, and UGameUserSettings::LoadSettings copies those live levels,
	// so the pair's [ScalabilityGroups] (which CommitCurrentPair writes) is never read in the
	// editor. A packaged game starts from GGameUserSettingsIni and needs nothing here.
	if (!GIsEditor || GConfig == nullptr ||
		!GConfig->DoesSectionExist(TEXT("ScalabilityGroups"), GGameUserSettingsIni))
	{
		return;
	}
	// Keys the pair lacks keep their current levels.
	Scalability::LoadState(GGameUserSettingsIni);
	ScalabilityQuality = Scalability::GetQualityLevels();
	// A scalability repair found before this point judged the editor's groups, which are gone.
	// Committing it would republish an untouched pair on the first PIE of every session (#4556);
	// the ValidateSettings that follows judges the adopted groups instead.
	bScalabilityRepairsPending = false;
	bRecoveredScalabilitySafeMode = false;
}

void UMattekarGameUserSettings::ValidateSettings()
{
	const bool bVersionWasInvalid = !IsVersionValid();
	// Sticky until consumed: the engine's own apply paths may validate (and so stamp the
	// version) before the settings subsystem gets to look.
	bFreshProfile |= bVersionWasInvalid;
	const bool bResolutionWasInvalid = GetScreenResolution().X <= 0 ||
		GetScreenResolution().Y <= 0;
	const int32 RawMode = FullscreenMode;
	const float RawFrameLimit = GetFrameRateLimit();
	float RawScaleNormalized = 0.0f;
	float RawScaleValue = MattekarResolutionScale::Default;
	float RawScaleMin = MattekarResolutionScale::Min;
	float RawScaleMax = MattekarResolutionScale::Max;
	GetResolutionScaleInformationEx(
		RawScaleNormalized, RawScaleValue, RawScaleMin, RawScaleMax);
	auto RawQualityIsInvalid = [](int32 Value) { return Value < 0 || Value > 3; };
	const bool bRawQualityWasInvalid =
		RawQualityIsInvalid(GetViewDistanceQuality()) ||
		RawQualityIsInvalid(GetAntiAliasingQuality()) ||
		RawQualityIsInvalid(GetShadowQuality()) ||
		RawQualityIsInvalid(GetGlobalIlluminationQuality()) ||
		RawQualityIsInvalid(GetReflectionQuality()) ||
		RawQualityIsInvalid(GetPostProcessingQuality()) ||
		RawQualityIsInvalid(GetTextureQuality()) ||
		RawQualityIsInvalid(GetVisualEffectQuality()) ||
		RawQualityIsInvalid(GetFoliageQuality()) ||
		RawQualityIsInvalid(GetShadingQuality()) ||
		RawQualityIsInvalid(GetLandscapeQuality());
	const bool bRawFrameWasInvalid = !MattekarFrameRate::IsValid(RawFrameLimit) ||
		!MattekarFrameRate::IsValid(BackgroundFrameRateLimit);
	// Zero is Unreal's "no player choice yet, use the project default" sentinel: it is the
	// sg.ResolutionQuality cvar default, and Scalability treats it as a no-op rather than a
	// scale. It is the normal state of a profile that has never written the group, so it is
	// never evidence of corruption. Only a real out-of-range scale is a malformed value.
	const bool bScaleSentinel = FMath::IsFinite(RawScaleValue) &&
		FMath::IsNearlyZero(RawScaleValue);
	const bool bRawScaleWasInvalid = !bScaleSentinel &&
		(!FMath::IsFinite(RawScaleValue) ||
		 RawScaleValue < FMath::Max(MattekarResolutionScale::Min, RawScaleMin) ||
		 RawScaleValue > FMath::Min(MattekarResolutionScale::Max, RawScaleMax));
	// A missing or old-version file is a normal engine migration. Report safe-mode
	// recovery only for independently malformed player values, not version reset alone.
	const bool bMalformedPlayerValues = RawMode < 0 || RawMode > 2 || bRawFrameWasInvalid ||
		(bResolutionWasInvalid && !bVersionWasInvalid);
	const bool bMalformedScalability = bRawScaleWasInvalid || bRawQualityWasInvalid;
	Super::ValidateSettings();

	bool bRepaired = bVersionWasInvalid || bResolutionWasInvalid ||
		RawMode < 0 || RawMode > 2;
	// #9822: a game that closed as the Status Only tile left the tile's size as the player's.
	if (!HeldResolution.IsSet() && GetFullscreenMode() != EWindowMode::WindowedFullscreen &&
		!MattekarDisplaySize::IsUsable(GetScreenResolution()))
	{
		SetScreenResolution(MattekarDisplaySize::ForMode(
			GetFullscreenMode(), GetLastResolution(GetFullscreenMode()), GetGameDesktopResolution()));
		bRepaired = true;
	}
	if (RawMode < 0 || RawMode > 2)
	{
		SetFullscreenMode(EWindowMode::WindowedFullscreen);
	}

	if (!MattekarFrameRate::IsValid(GetFrameRateLimit()))
	{
		SetForegroundFrameRateLimit(MattekarFrameRate::MatchDisplay);
		bRepaired = true;
	}
	if (!MattekarFrameRate::IsValid(BackgroundFrameRateLimit))
	{
		BackgroundFrameRateLimit = 0.0f;
		bRepaired = true;
	}

	float ScaleNormalized = 0.0f;
	float ScaleValue = MattekarResolutionScale::Default;
	float ScaleMin = MattekarResolutionScale::Min;
	float ScaleMax = MattekarResolutionScale::Max;
	GetResolutionScaleInformationEx(ScaleNormalized, ScaleValue, ScaleMin, ScaleMax);
	// The sentinel resolves to the default rather than the floor: a profile that never
	// chose a scale is a full-resolution player, not a 25% one.
	const float SafeScale = MattekarResolutionScale::Normalize(
		ScaleValue, ScaleMin, ScaleMax);
	bool bScalabilityRepaired = false;
	if (!FMath::IsFinite(ScaleValue) || !FMath::IsNearlyEqual(ScaleValue, SafeScale))
	{
		SetResolutionScaleValueEx(SafeScale);
		bScalabilityRepaired = true;
	}

	auto ClampQuality = [&bScalabilityRepaired](int32 Value, auto Setter)
	{
		const int32 Safe = FMath::Clamp(Value, 0, 3);
		if (Safe != Value)
		{
			Setter(Safe);
			bScalabilityRepaired = true;
		}
	};
	ClampQuality(GetViewDistanceQuality(), [this](int32 V) { SetViewDistanceQuality(V); });
	ClampQuality(GetAntiAliasingQuality(), [this](int32 V) { SetAntiAliasingQuality(V); });
	ClampQuality(GetShadowQuality(), [this](int32 V) { SetShadowQuality(V); });
	ClampQuality(GetGlobalIlluminationQuality(), [this](int32 V) { SetGlobalIlluminationQuality(V); });
	ClampQuality(GetReflectionQuality(), [this](int32 V) { SetReflectionQuality(V); });
	ClampQuality(GetPostProcessingQuality(), [this](int32 V) { SetPostProcessingQuality(V); });
	ClampQuality(GetTextureQuality(), [this](int32 V) { SetTextureQuality(V); });
	ClampQuality(GetVisualEffectQuality(), [this](int32 V) { SetVisualEffectQuality(V); });
	ClampQuality(GetFoliageQuality(), [this](int32 V) { SetFoliageQuality(V); });
	ClampQuality(GetShadingQuality(), [this](int32 V) { SetShadingQuality(V); });
	ClampQuality(GetLandscapeQuality(), [this](int32 V) { SetLandscapeQuality(V); });

	if (bRepaired || bScalabilityRepaired)
	{
		bRecoveredSafeMode |= bMalformedPlayerValues;
		bRecoveredScalabilitySafeMode |= bMalformedScalability;
	}
	bValidationRepairsPending |= bRepaired;
	bScalabilityRepairsPending |= bScalabilityRepaired;
}

bool UMattekarGameUserSettings::CommitMattekarValidationRepairs(FString& OutError)
{
	if (!bValidationRepairsPending && !bScalabilityRepairsPending)
	{
		OutError.Reset();
		return true;
	}
	// Publish repaired 0-3 tiers before serializing the pair so a later shutdown
	// commit cannot reintroduce a malformed Cine (tier 4) value.
	Scalability::SetQualityLevels(ScalabilityQuality, true);
	if (!SaveMattekarPair(OutError))
	{
		return false;
	}
	bValidationRepairsPending = false;
	bScalabilityRepairsPending = false;
	return true;
}
