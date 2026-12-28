#include "AcBridgeToolset.h"
#include "AcBridgeToolsetInternal.h"

#include "AcBridgeSubsystem.h"
#include "AcBridgeInput.h"
#include "AcBridgeInputWriter.h"
#include "AcAudioDomain.h"
#include "AcSettingsDomain.h"
#include "AcSeasonSchedule.h"
#include "AcSettingsModel.h"
#include "AcPlayerOptionCatalog.h"
#include "AcPreWorldDomain.h"
#include "MattekarModernBehaviours.h"
#include "MattekarPlayerSettings.h"
#include "MattekarSettingsSubsystem.h"
#include "MattekarGameViewportClient.h"

#include "Editor.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "InputKeyEventArgs.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/DateTime.h"
#include "Misc/ScopeExit.h"
#include "Widgets/SViewport.h"

using AcBridgeToolsetPrivate::RaiseError;
using AcBridgeToolsetPrivate::GetActiveWorld;
using AcBridgeToolsetPrivate::GetMirrorSubsystem;

/** A season setting as mode:pace:chosen (ADR 0062 section 11). */
static FString AcToolsetSeasonText(const FAcSeasonSetting& Season)
{
	return FString::Printf(TEXT("%s:%s:%s"), AcSeasonSchedule::LexToString(Season.Mode),
		AcSeasonSchedule::LexToString(Season.Pace), AcSeasonSchedule::LexToString(Season.Chosen));
}

/** ControlSettings graphics_status: the Graphics draft, with draft/committed pairs where a row
 *  previews or waits for Apply. */
static FString AcToolsetGraphicsStatus(UMattekarSettingsSubsystem& Settings)
{
	UAcSettingsModel* Model = Settings.GetSettingsModel();
	const FMattekarEngineSettingsValues& Engine = Model->GetDraftEngine();
	const FMattekarLocalSettingsValues& Draft = Model->GetDraft();
	const FMattekarLocalSettingsValues& Committed = Model->GetCommitted();
	return FString::Printf(
		TEXT("pending=%d seconds=%d dirty=%d mode=%d resolution=%dx%d vsync=%d "
			 "frame_limit=%.0f background_frame_limit=%.0f resolution_scale=%.0f preset=%d weather=%d season=%s/%s auto_exposure=%d/%d depth_of_field=%d/%d "
			 "quality=%d/%d/%d/%d/%d/%d/%d/%d/%d/%d/%d brightness=%.2f/%.2f night_mode=%d/%d dungeon_mode=%d/%d"),
		Settings.IsDisplayConfirmationPending() ? 1 : 0,
		Settings.GetDisplayConfirmationSecondsRemaining(), Model->IsDirty() ? 1 : 0,
		Engine.DisplayMode, Engine.Resolution.X, Engine.Resolution.Y,
		Engine.bVSync ? 1 : 0, Engine.FrameRateLimit, Engine.BackgroundFrameRateLimit, Engine.ResolutionScale,
		Model->GetDraftOverallPreset(), static_cast<int32>(Draft.WeatherQuality),
		*AcToolsetSeasonText(Draft.Season), *AcToolsetSeasonText(Committed.Season),
		Draft.bAutoExposureEnabled ? 1 : 0, Committed.bAutoExposureEnabled ? 1 : 0,
		Draft.bDepthOfFieldEnabled ? 1 : 0, Committed.bDepthOfFieldEnabled ? 1 : 0,
		Engine.ViewDistanceQuality, Engine.AntiAliasingQuality, Engine.ShadowQuality,
		Engine.GlobalIlluminationQuality, Engine.ReflectionQuality,
		Engine.PostProcessQuality, Engine.TextureQuality, Engine.EffectsQuality,
		Engine.FoliageQuality, Engine.ShadingQuality, Engine.LandscapeQuality,
		Draft.BrightnessEV, Committed.BrightnessEV,
		static_cast<int32>(Draft.NightMode), static_cast<int32>(Committed.NightMode),
		static_cast<int32>(Draft.DungeonMode), static_cast<int32>(Committed.DungeonMode));
}

/**
 * input_press/input_release take a key name or a chord ("Ctrl+F", "Shift+Alt+X"): the modifiers
 * before the last '+' and the key after it. False for an unknown modifier.
 */
static bool AcToolsetParseInputChord(const FString& Category, FString& OutKeyName,
	FModifierKeysState& OutModifiers, bool& bOutHasModifiers)
{
	TArray<FString> Parts;
	Category.ParseIntoArray(Parts, TEXT("+"), true);
	if (Parts.IsEmpty())
	{
		return false;
	}
	OutKeyName = Parts.Pop();
	bool bShift = false;
	bool bControl = false;
	bool bAlt = false;
	for (const FString& Part : Parts)
	{
		const FString Modifier = Part.TrimStartAndEnd().ToLower();
		if (Modifier == TEXT("ctrl") || Modifier == TEXT("control"))
		{
			bControl = true;
		}
		else if (Modifier == TEXT("shift"))
		{
			bShift = true;
		}
		else if (Modifier == TEXT("alt"))
		{
			bAlt = true;
		}
		else
		{
			return false;
		}
	}
	bOutHasModifiers = !Parts.IsEmpty();
	OutModifiers = FModifierKeysState(bShift, false, bControl, false, bAlt, false, false, false, false);
	return true;
}

/** ControlSettings: the reply for a settings action that ran (its typed result, else OK). */
static FString AcToolsetSettingsActionReply(bool bResult)
{
	return bResult ? TEXT("OK") : TEXT("ERROR: typed settings action was rejected");
}

/** ControlSettings: the system menu, settings pages and the draft lifecycle.
 *  bOutHandled is false for an action outside this family. */
static FString AcToolsetSettingsMenuAction(UMattekarSettingsSubsystem& Settings,
	const FString& Normalized, const FString& Category, const FString& Setting, float Value,
	bool& bOutHandled)
{
	bOutHandled = true;
	bool bResult = true;
	if (Normalized == TEXT("open"))
	{
		bResult = Settings.OpenSettings(FName(Category), FName(Setting));
	}
	else if (Normalized == TEXT("root"))
	{
		bResult = Settings.OpenSystemMenu();
	}
	else if (Normalized == TEXT("credits"))
	{
		bResult = Settings.OpenCredits();
	}
	else if (Normalized == TEXT("close"))
	{
		Settings.CloseSystemMenu();
	}
	else if (Normalized == TEXT("apply"))
	{
		bResult = Settings.ApplyDraft();
	}
	else if (Normalized == TEXT("cancel"))
	{
		Settings.CancelDraft();
	}
	else if (Normalized == TEXT("defaults"))
	{
		Settings.ResetDraftToDefaults();
	}
	else if (Normalized == TEXT("detect_graphics"))
	{
		bResult = Settings.DetectRecommendedGraphics();
	}
	else
	{
		bOutHandled = false;
		return FString();
	}
	return AcToolsetSettingsActionReply(bResult);
}

/** ControlSettings: a typed draft value (interface, audio, display, look, gameplay option).
 *  bOutHandled is false for an action outside this family. */
static FString AcToolsetSettingsDraftValueAction(UMattekarSettingsSubsystem& Settings,
	const FString& Normalized, const FString& Category, const FString& Setting, float Value,
	bool& bOutHandled)
{
	bOutHandled = true;
	bool bResult = true;
	if (Normalized == TEXT("ui_scale"))
	{
		Settings.SetDraftUiScale(Value);
	}
	else if (Normalized == TEXT("auto_exposure"))
	{
		Settings.SetDraftAutoExposureEnabled(Value >= 0.5f);
	}
	else if (Normalized == TEXT("depth_of_field"))
	{
		Settings.SetDraftDepthOfFieldEnabled(Value >= 0.5f);
	}
	else if (Normalized == TEXT("season"))
	{
		// 0 Off, 1 Automatic, 2 Winter, 3 Spring, 4 Summer, 5 Autumn (the settings row's steps from Off).
		FAcSeasonSetting Off = Settings.GetSettingsModel()->GetDraft().Season;
		Off.Mode = EAcSeasonMode::Off;
		Settings.SetDraftSeason(AcSeasonSchedule::StepSettingRow(Off, FMath::RoundToInt32(Value)));
	}
	else if (Normalized == TEXT("season_pace"))
	{
		// Automatic's pace: 0 Real seasons, 1 Dereth calendar, 2 every month, 3 every day, 4 every 6 hours.
		FAcSeasonSetting Season = Settings.GetSettingsModel()->GetDraft().Season;
		Season.Pace = static_cast<EAcSeasonPace>(FMath::Clamp(FMath::RoundToInt32(Value), 0, 4));
		Settings.SetDraftSeason(Season);
	}
	else if (Normalized == TEXT("brightness"))
	{
		Settings.SetDraftBrightnessEV(Value);
	}
	else if (Normalized == TEXT("text_scale"))
	{
		Settings.SetDraftTextScale(Value);
	}
	else if (Normalized == TEXT("high_contrast"))
	{
		Settings.SetDraftHighContrastUi(Value >= 0.5f);
	}
	else if (Normalized == TEXT("effects_volume"))
	{
		Settings.SetDraftMattekarEffectsVolume(Value);
	}
	else if (Normalized == TEXT("world_volume"))
	{
		Settings.SetDraftWorldVolume(Value);
	}
	else if (Normalized == TEXT("ambience_volume"))
	{
		Settings.SetDraftAmbienceVolume(Value);
	}
	else if (Normalized == TEXT("weather_volume"))
	{
		Settings.SetDraftWeatherVolume(Value);
	}
	else if (Normalized == TEXT("interface_volume"))
	{
		Settings.SetDraftInterfaceVolume(Value);
	}
	else if (Normalized == TEXT("music_volume"))
	{
		Settings.SetDraftMusicVolume(Value);
	}
	else if (Normalized == TEXT("audio_fidelity"))
	{
		Settings.SetDraftAudioFidelity(Value >= 0.5f
			? EAcAudioFidelity::Faithful : EAcAudioFidelity::Modern);
	}
	else if (Normalized == TEXT("headphones_3d"))
	{
		Settings.SetDraftHeadphones3D(Value >= 0.5f);
	}
	else if (Normalized == TEXT("normalize_effects"))
	{
		Settings.SetDraftNormalizeEffects(Value >= 0.5f);
	}
	else if (Normalized == TEXT("mono_downmix"))
	{
		Settings.SetDraftMonoDownmix(Value >= 0.5f);
	}
	else if (Normalized == TEXT("reduced_dynamics"))
	{
		Settings.SetDraftReducedDynamics(Value >= 0.5f);
	}
	else if (Normalized == TEXT("reduce_environmental_motion"))
	{
		Settings.SetDraftReduceEnvironmentalMotion(Value >= 0.5f);
	}
	else if (Normalized == TEXT("vsync"))
	{
		Settings.SetDraftVSync(Value >= 0.5f);
	}
	else if (Normalized == TEXT("frame_limit"))
	{
		Settings.SetDraftFrameRateLimit(Value);
	}
	else if (Normalized == TEXT("background_frame_limit"))
	{
		Settings.SetDraftBackgroundFrameRateLimit(Value);
	}
	else if (Normalized == TEXT("resolution_scale"))
	{
		Settings.SetDraftResolutionScale(Value);
	}
	else if (Normalized == TEXT("look_horizontal"))
	{
		Settings.SetDraftLookHorizontalSensitivity(Value);
	}
	else if (Normalized == TEXT("look_vertical"))
	{
		Settings.SetDraftLookVerticalSensitivity(Value);
	}
	else if (Normalized == TEXT("invert_vertical"))
	{
		Settings.SetDraftInvertVerticalLook(Value >= 0.5f);
	}
	else if (Normalized == TEXT("gameplay"))
	{
		// The Gameplay page's Apply submits only its own sections; an option the Original View pages edit (the
		// combat panel's, the Character page's) would be staged and never sent.
		const FAcPlayerOptionDefinition* Definition = AcPlayerOptionCatalog::Find(FName(Setting));
		bResult = Definition && Definition->Section != EAcPlayerOptionSection::CombatPanel &&
			Definition->Section != EAcPlayerOptionSection::OriginalViewCharacter &&
			Settings.SetDraftGameplayOption(FName(Setting), Value >= 0.5f);
	}
	else
	{
		bOutHandled = false;
		return FString();
	}
	return AcToolsetSettingsActionReply(bResult);
}

/** ControlSettings: the gameplay option status and the input binding status / edits.
 *  bOutHandled is false for an action outside this family. */
static FString AcToolsetSettingsGameplayBindingAction(UMattekarSettingsSubsystem& Settings,
	const FString& Normalized, const FString& Category, const FString& Setting, float Value,
	bool& bOutHandled)
{
	bOutHandled = true;
	bool bResult = true;
	if (Normalized == TEXT("gameplay_status"))
	{
		UAcSettingsModel* Model = Settings.GetSettingsModel();
		if (Model == nullptr)
		{
			return TEXT("ERROR: settings model unavailable");
		}
		TArray<FString> Values;
		for (const FAcPlayerOptionDefinition& Definition :
			AcPlayerOptionCatalog::Entries())
		{
			bool bDraft = false;
			bool bCommitted = false;
			if (Model->GetGameplayDraftValue(Definition.Id, bDraft) &&
				Model->GetGameplayCommittedValue(Definition.Id, bCommitted))
			{
				Values.Add(FString::Printf(TEXT("%s=%d/%d"),
					*Definition.Id.ToString(), bDraft ? 1 : 0,
					bCommitted ? 1 : 0));
			}
		}
		return FString::Printf(
			TEXT("available=%d pending=%d generation=%llu %s status=%s"),
			Model->IsGameplayAvailable() ? 1 : 0,
			Model->IsGameplayApplyPending() ? 1 : 0,
			static_cast<unsigned long long>(Model->GetGameplayGeneration()),
			*FString::Join(Values, TEXT(",")),
			*Model->GetStatusText().ToString());
	}
	else if (Normalized == TEXT("bindings_status"))
	{
		return Settings.DescribeResolvedBindings();
	}
	else if (Normalized.StartsWith(TEXT("binding_set_")))
	{
		const FString Target = Normalized.Mid(12);
		EAcInputBindingDevice Device = Target.StartsWith(TEXT("gamepad"))
			? EAcInputBindingDevice::Gamepad : EAcInputBindingDevice::KeyboardMouse;
		EAcInputBindingSlot BindingSlot = Target.EndsWith(TEXT("secondary"))
			? EAcInputBindingSlot::Secondary : EAcInputBindingSlot::Primary;
		if (Target != TEXT("keyboard_primary") && Target != TEXT("keyboard_secondary") &&
			Target != TEXT("gamepad_primary") && Target != TEXT("gamepad_secondary"))
		{
			return TEXT("ERROR: binding target must be keyboard/gamepad primary/secondary");
		}
		FAcInputChord Chord;
		if (!FAcInputChord::FromConfigString(Setting, Chord))
		{
			return TEXT("ERROR: chord must use Key|S=0|C=0|A=0|M=0 format");
		}
		FName ConflictAction;
		EAcInputBindingDevice ConflictDevice = EAcInputBindingDevice::KeyboardMouse;
		EAcInputBindingSlot ConflictSlot = EAcInputBindingSlot::Primary;
		bResult = Settings.TrySetDraftBinding(FName(Category), Device, BindingSlot,
			Chord, ConflictAction, ConflictDevice, ConflictSlot);
		if (!bResult && Value >= 0.5f && !ConflictAction.IsNone())
		{
			bResult = Settings.ReplaceDraftBinding(
				FName(Category), Device, BindingSlot, Chord);
		}
		if (!bResult)
		{
			return FString::Printf(TEXT("ERROR: binding rejected conflict=%s"),
				*ConflictAction.ToString());
		}
	}
	else
	{
		bOutHandled = false;
		return FString();
	}
	return AcToolsetSettingsActionReply(bResult);
}

/** ControlSettings: graphics choices, the display confirmation and the graphics status.
 *  bOutHandled is false for an action outside this family. */
static FString AcToolsetSettingsGraphicsAction(UMattekarSettingsSubsystem& Settings,
	const FString& Normalized, const FString& Category, const FString& Setting, float Value,
	bool& bOutHandled)
{
	bOutHandled = true;
	bool bResult = true;
	if (Normalized == TEXT("choice"))
	{
		Settings.AdjustDraftChoice(FName(Setting), FMath::RoundToInt(Value));
	}
	else if (Normalized == TEXT("overall_quality"))
	{
		Settings.GetSettingsModel()->SetDraftOverallPreset(FMath::RoundToInt(Value));
	}
	else if (Normalized == TEXT("display_keep"))
	{
		bResult = Settings.ConfirmDisplayChanges();
	}
	else if (Normalized == TEXT("display_revert"))
	{
		bResult = Settings.RevertDisplayChanges();
	}
	else if (Normalized == TEXT("graphics_status"))
	{
		return AcToolsetGraphicsStatus(Settings);
	}
	else
	{
		bOutHandled = false;
		return FString();
	}
	return AcToolsetSettingsActionReply(bResult);
}

/** ControlSettings: held-attack / click probes across the modal and focus changes.
 *  bOutHandled is false for an action outside this family. */
static FString AcToolsetSettingsModalInputAction(UMattekarSettingsSubsystem& Settings,
	const FString& Normalized, const FString& Category, const FString& Setting, float Value,
	bool& bOutHandled)
{
	bOutHandled = true;
	bool bResult = true;
	if (Normalized == TEXT("hold_attack"))
	{
		UAcBridgeSubsystem* Bridge = GetMirrorSubsystem();
		UAcBridgeInput* Input = Bridge != nullptr ? Bridge->GetInputSource() : nullptr;
		if (Input == nullptr) { return TEXT("ERROR: input source unavailable"); }
		Input->SetCombatAttackHeld(2, true);
	}
	else if (Normalized == TEXT("release_attack"))
	{
		UAcBridgeSubsystem* Bridge = GetMirrorSubsystem();
		UAcBridgeInput* Input = Bridge != nullptr ? Bridge->GetInputSource() : nullptr;
		if (Input == nullptr) { return TEXT("ERROR: input source unavailable"); }
		Input->SetCombatAttackHeld(2, false);
	}
	else if (Normalized == TEXT("hold_attack_then_open"))
	{
		UAcBridgeSubsystem* Bridge = GetMirrorSubsystem();
		UAcBridgeInput* Input = Bridge != nullptr ? Bridge->GetInputSource() : nullptr;
		if (Input == nullptr) { return TEXT("ERROR: input source unavailable"); }
		Input->SetCombatAttackHeld(2, true);
		const uint32 HeldBeforeOpen = Input->GetHeldButtonMaskForDiagnostics();
		bResult = Settings.OpenSettings(FName(Category), FName(Setting));
		const uint32 HeldAfterOpen = Input->GetHeldButtonMaskForDiagnostics();
		return FString::Printf(
			TEXT("%s held_before=%u held_after=%u modal=%d suppressed=%d"),
			bResult ? TEXT("OK") : TEXT("ERROR"), HeldBeforeOpen, HeldAfterOpen,
			Input->IsModalInputBlocked() ? 1 : 0,
			Input->IsGameplayInputSuppressed() ? 1 : 0);
	}
	else if (Normalized == TEXT("click_then_open_close_click"))
	{
		UAcBridgeSubsystem* Bridge = GetMirrorSubsystem();
		UAcBridgeInput* Input = Bridge != nullptr ? Bridge->GetInputSource() : nullptr;
		if (Input == nullptr) { return TEXT("ERROR: input source unavailable"); }
		Input->ConsumeUsePressed();
		const FVector2D Position = FSlateApplication::Get().GetCursorPos();
		const TSet<FKey> HeldButtons{EKeys::LeftMouseButton};
		const TSet<FKey> ReleasedButtons;
		const FPointerEvent Press(0, 0, Position, Position, FVector2D::ZeroVector,
			HeldButtons, FModifierKeysState());
		const FPointerEvent Release(0, 0, Position, Position, FVector2D::ZeroVector,
			ReleasedButtons, FModifierKeysState());
		Input->NotifyViewportPointerDown(Press);
		Input->NotifyViewportPointerUp(Release);
		bResult = Settings.OpenSystemMenu();
		Settings.CloseSystemMenu();
		Input->NotifyViewportPointerDown(Press);
		Input->NotifyViewportPointerUp(Release);
		const bool bUseAfterModal = Input->ConsumeUsePressed();
		return FString::Printf(
			TEXT("%s use_after_modal=%d modal=%d suppressed=%d"),
			bResult && !bUseAfterModal ? TEXT("OK") : TEXT("ERROR"),
			bUseAfterModal ? 1 : 0,
			Input->IsModalInputBlocked() ? 1 : 0,
			Input->IsGameplayInputSuppressed() ? 1 : 0);
	}
	else if (Normalized == TEXT("focus_lost") || Normalized == TEXT("focus_gained"))
	{
		if (!FSlateApplication::IsInitialized()) { return TEXT("ERROR: Slate unavailable"); }
		FSlateApplication::Get().OnApplicationActivationStateChanged().Broadcast(
			Normalized == TEXT("focus_gained"));
	}
	else if (Normalized == TEXT("platform_focus_override"))
	{
		UAcBridgeSubsystem* Bridge = GetMirrorSubsystem();
		UAcBridgeInput* Input = Bridge != nullptr ? Bridge->GetInputSource() : nullptr;
		if (Input == nullptr) { return TEXT("ERROR: input source unavailable"); }
		Input->SetDiagnosticPlatformFocusOverride(Value >= 0.5f);
	}
	else
	{
		bOutHandled = false;
		return FString();
	}
	return AcToolsetSettingsActionReply(bResult);
}

/** ControlSettings: synthetic key, chord, analog and controller input and action consumption.
 *  bOutHandled is false for an action outside this family. */
static FString AcToolsetSettingsSyntheticInputAction(UMattekarSettingsSubsystem& Settings,
	const FString& Normalized, const FString& Category, const FString& Setting, float Value,
	bool& bOutHandled)
{
	bOutHandled = true;
	bool bResult = true;
	if (Normalized == TEXT("input_press") || Normalized == TEXT("input_release") ||
		Normalized == TEXT("input_analog"))
	{
		UWorld* ActiveWorld = GetActiveWorld();
		APlayerController* Controller = ActiveWorld != nullptr
			? ActiveWorld->GetFirstPlayerController() : nullptr;
		FString KeyName;
		FModifierKeysState Modifiers;
		bool bChord = false;
		if (!AcToolsetParseInputChord(Category, KeyName, Modifiers, bChord))
		{
			return TEXT("ERROR: key or chord not understood (a key name, or Ctrl/Shift/Alt+<key>)");
		}
		const FKey Key{FName(*KeyName)};
		if (Controller == nullptr || !Key.IsValid())
		{
			return TEXT("ERROR: player controller or key unavailable");
		}
		// A chord's modifiers reach the bindings the way a Slate key event's do (the controller
		// path carries none): held for the press, let go after the release.
		UAcBridgeSubsystem* ChordBridge = bChord ? GetMirrorSubsystem() : nullptr;
		UAcBridgeInput* ChordInput = ChordBridge != nullptr ? ChordBridge->GetInputSource() : nullptr;
		if (bChord && ChordInput == nullptr)
		{
			return TEXT("ERROR: input source unavailable for a chord");
		}
		if (ChordInput != nullptr && Normalized == TEXT("input_press"))
		{
			ChordInput->NotifyModifierKeysChanged(Modifiers);
		}
		const bool bReportTimestamp = Setting == TEXT("timestamp");
		const FDateTime DispatchTime = bReportTimestamp ? FDateTime::UtcNow() : FDateTime{};
		if (Normalized == TEXT("input_analog"))
		{
			Controller->InputKey(FInputKeyEventArgs(nullptr,
				FInputDeviceId::CreateFromInternalId(0), Key, Value,
				FApp::GetDeltaTime(), 1, FPlatformTime::Cycles64()));
		}
		else
		{
			Controller->InputKey(FInputKeyEventArgs(nullptr,
				FInputDeviceId::CreateFromInternalId(0), Key,
				Normalized == TEXT("input_press") ? IE_Pressed : IE_Released,
				FPlatformTime::Cycles64()));
		}
		if (ChordInput != nullptr && Normalized == TEXT("input_release"))
		{
			ChordInput->NotifyModifierKeysChanged(FModifierKeysState());
		}
		if (bReportTimestamp)
		{
			return FString::Printf(TEXT("time_ms=%lld"),
				DispatchTime.ToUnixTimestamp() * 1000 + DispatchTime.GetMillisecond());
		}
	}
	else if (Normalized == TEXT("controller_disconnected") ||
		Normalized == TEXT("controller_connected"))
	{
		IPlatformInputDeviceMapper::Get().GetOnInputDeviceConnectionChange().Broadcast(
			Normalized == TEXT("controller_connected")
				? EInputDeviceConnectionState::Connected
				: EInputDeviceConnectionState::Disconnected,
			FPlatformUserId::CreateFromInternalId(0),
			FInputDeviceId::CreateFromInternalId(0));
	}
	else if (Normalized == TEXT("consume_action"))
	{
		UAcBridgeSubsystem* Bridge = GetMirrorSubsystem();
		UAcBridgeInput* Input = Bridge != nullptr ? Bridge->GetInputSource() : nullptr;
		if (Input == nullptr) { return TEXT("ERROR: input source unavailable"); }
		return Input->ConsumeActionPressed(FName(Category))
			? TEXT("consumed=1") : TEXT("consumed=0");
	}
	else if (Normalized == TEXT("original_view_mouse_replay"))
	{
		UAcBridgeSubsystem* Bridge = GetMirrorSubsystem();
		UAcBridgeInput* Input = Bridge ? Bridge->GetInputSource() : nullptr;
		if (!Input)
		{
			return TEXT("ERROR: input source unavailable");
		}
		if (Category == TEXT("begin") || Category == TEXT("release"))
		{
			bResult = Input->SetDiagnosticOriginalViewMouseLook(Category == TEXT("begin"));
		}
		else
		{
			bResult = Category == TEXT("sample") && Setting.IsNumeric() &&
				Input->QueueDiagnosticOriginalViewMouse(FVector2f(Value, FCString::Atof(*Setting)));
		}
	}
	else if (Normalized == TEXT("viewport_mouse_button"))
	{
		UWorld* ActiveWorld = GetActiveWorld();
		UAcBridgeSubsystem* Bridge = GetMirrorSubsystem();
		UAcBridgeInput* Input = Bridge ? Bridge->GetInputSource() : nullptr;
		UGameViewportClient* Viewport = ActiveWorld ? ActiveWorld->GetGameViewport() : nullptr;
		const TSharedPtr<SViewport> Widget = Viewport ? Viewport->GetGameViewportWidget() : nullptr;
		if (!Input || !Widget.IsValid() || !FSlateApplication::IsInitialized())
		{
			return TEXT("ERROR: viewport or input source unavailable");
		}
		const FKey Button{FName(*Category)};
		if (!Button.IsMouseButton())
		{
			return TEXT("ERROR: expected a mouse button key");
		}
		const bool bDown = Setting == TEXT("down") || Setting == TEXT("double_click");
		const bool bDoubleClick = Setting == TEXT("double_click");
		const FGeometry Geometry = Widget->GetCachedGeometry();
		const FVector2D Center = Geometry.LocalToAbsolute(FVector2D(Geometry.GetLocalSize()) * 0.5);
		FSlateApplication& Slate = FSlateApplication::Get();
		const bool bPriorInactive = Slate.GetHandleDeviceInputWhenApplicationNotActive();
		Slate.SetHandleDeviceInputWhenApplicationNotActive(true);
		ON_SCOPE_EXIT { Slate.SetHandleDeviceInputWhenApplicationNotActive(bPriorInactive); };
		TSet<FKey> Pressed = Slate.GetPressedMouseButtons();
		if (bDown) { Pressed.Add(Button); }
		else { Pressed.Remove(Button); }
		const FPointerEvent Event(Slate.GetUserIndexForMouse(), FSlateApplication::CursorPointerIndex,
			Center, Center, Pressed, Button, 0.0f, FModifierKeysState());
		bool bHandled = false;
		if (bDoubleClick) { bHandled = Slate.ProcessMouseButtonDoubleClickEvent(nullptr, Event); }
		else if (bDown) { bHandled = Slate.ProcessMouseButtonDownEvent(nullptr, Event); }
		else { bHandled = Slate.ProcessMouseButtonUpEvent(Event); }
		return FString::Printf(TEXT("handled=%d mouse_look=%d mouse_run=%d"),
			bHandled ? 1 : 0, Input->IsMouseLook() ? 1 : 0, Input->IsMouseRunActive() ? 1 : 0);
	}
	else
	{
		bOutHandled = false;
		return FString();
	}
	return AcToolsetSettingsActionReply(bResult);
}

/** ControlSettings: the quit flow and its failure recovery.
 *  bOutHandled is false for an action outside this family. */
static FString AcToolsetSettingsQuitAction(UMattekarSettingsSubsystem& Settings,
	const FString& Normalized, const FString& Category, const FString& Setting, float Value,
	bool& bOutHandled)
{
	bOutHandled = true;
	bool bResult = true;
	if (Normalized == TEXT("quit"))
	{
		Settings.RequestQuitDesktop();
	}
	else if (Normalized == TEXT("quit_recovery"))
	{
		Settings.SimulateQuitFailureForVerification();
	}
	else if (Normalized == TEXT("quit_resume"))
	{
		Settings.ResumeAfterQuitFailure();
	}
	else if (Normalized == TEXT("quit_retry"))
	{
		Settings.RetryQuitDesktop();
	}
	else
	{
		bOutHandled = false;
		return FString();
	}
	return AcToolsetSettingsActionReply(bResult);
}

/** ControlSettings brightness_calibration (#1961 part 2): the first-run calibration at character
 *  select. Category open | set (Value = EV) | continue | skip | status; continue and skip press its
 *  buttons, so they save as a player's would. bOutHandled is false for an action outside this family. */
static FString AcToolsetSettingsCalibrationAction(UMattekarSettingsSubsystem& Settings,
	const FString& Normalized, const FString& Category, const FString& Setting, float Value,
	bool& bOutHandled)
{
	(void)Settings;
	(void)Setting;
	bOutHandled = Normalized == TEXT("brightness_calibration");
	if (!bOutHandled)
	{
		return FString();
	}
	UAcBridgeSubsystem* Subsystem = GetMirrorSubsystem();
	UAcPreWorldDomain* Domain = Subsystem ? Subsystem->GetPreWorldDomain() : nullptr;
	if (!Domain || !Domain->IsScreenPresent())
	{
		return TEXT("ERROR: no pre-world screen");
	}
	const FString Op = Category.ToLower();
	bool bResult = true;
	if (Op == TEXT("open"))
	{
		bResult = Domain->OpenScreenBrightnessCalibration();
	}
	else if (Op == TEXT("set"))
	{
		bResult = Domain->SetScreenBrightnessCalibrationValue(Value);
	}
	else if (Op == TEXT("continue") || Op == TEXT("skip"))
	{
		bResult = Domain->AnswerScreenBrightnessCalibration(Op == TEXT("continue"));
	}
	else if (Op != TEXT("status"))
	{
		return TEXT("ERROR: brightness_calibration takes open, set, continue, skip or status");
	}
	if (!bResult)
	{
		return FString::Printf(TEXT("ERROR: the calibration is not open; %s"),
			*Domain->DescribeScreenBrightnessCalibration());
	}
	return Domain->DescribeScreenBrightnessCalibration();
}

/** ControlSettings keybind_preset (#3699): the first-run keybind prompt at character select. Category open | modern |
 *  classic | keep | import | status; the answers press its buttons, so they save as a player's would. bOutHandled is false for
 *  an action outside this family. */
static FString AcToolsetSettingsKeybindPresetAction(UMattekarSettingsSubsystem& Settings,
	const FString& Normalized, const FString& Category, const FString& Setting, float Value,
	bool& bOutHandled)
{
	(void)Settings;
	(void)Setting;
	(void)Value;
	bOutHandled = Normalized == TEXT("keybind_preset");
	if (!bOutHandled)
	{
		return FString();
	}
	UAcBridgeSubsystem* Subsystem = GetMirrorSubsystem();
	UAcPreWorldDomain* Domain = Subsystem ? Subsystem->GetPreWorldDomain() : nullptr;
	if (!Domain || !Domain->IsScreenPresent())
	{
		return TEXT("ERROR: no pre-world screen");
	}
	const FString Op = Category.ToLower();
	bool bResult = true;
	if (Op == TEXT("open"))
	{
		bResult = Domain->OpenScreenKeybindPreset();
	}
	else if (Op == TEXT("modern") || Op == TEXT("classic"))
	{
		bResult = Domain->AnswerScreenKeybindPreset(
			Op == TEXT("classic") ? EAcInputPreset::Classic : EAcInputPreset::Modern);
	}
	else if (Op == TEXT("keep"))
	{
		bResult = Domain->AnswerScreenKeybindPreset(TOptional<EAcInputPreset>());
	}
	else if (Op == TEXT("import"))
	{
		bResult = Domain->ImportScreenKeybindPreset();
	}
	else if (Op != TEXT("status"))
	{
		return TEXT("ERROR: keybind_preset takes open, modern, classic, keep, import or status");
	}
	if (!bResult)
	{
		return FString::Printf(TEXT("ERROR: the keybind prompt is not open (or Keep is not offered); %s"),
			*Domain->DescribeScreenKeybindPreset());
	}
	return Domain->DescribeScreenKeybindPreset();
}

/** Exercise the production per-family rendition transaction without editing config files. */
static FString AcToolsetSettingsRenditionAction(UMattekarSettingsSubsystem& Settings,
	const FString& Normalized, const FString& Category, const FString& Setting, float Value,
	bool& bOutHandled)
{
	bOutHandled = Normalized == TEXT("rendition");
	if (!bOutHandled) { return FString(); }
	const bool bValid = FMath::IsFinite(Value) && Value >= 0 && Value <= 2 && Value == FMath::RoundToFloat(Value);
	return AcToolsetSettingsActionReply(bValid && Settings.SetDraftRendition(FName(Setting),
		static_cast<EMattekarRendition>(static_cast<int32>(Value))));
}

/** ControlSettings modern (ADR 0060): Setting is a switch's id; Category on | off sets it and applies
 *  through the production draft and Apply, as the Settings row would; status (or empty) only reports. The reply names
 *  the stored value and what it resolves to in the current view. */
static FString AcToolsetSettingsModernAction(UMattekarSettingsSubsystem& Settings,
	const FString& Normalized, const FString& Category, const FString& Setting, float Value,
	bool& bOutHandled)
{
	(void)Value;
	bOutHandled = Normalized == TEXT("modern");
	if (!bOutHandled)
	{
		return FString();
	}
	const FName Id(*Setting);
	if (!MattekarModernBehaviours::Find(Id))
	{
		TArray<FString> Ids;
		for (const FMattekarModernBehaviour& Behaviour : MattekarModernBehaviours::Registered())
		{
			Ids.Add(Behaviour.Id.ToString());
		}
		return FString::Printf(TEXT("ERROR: unknown modern switch '%s'; registered: %s"), *Setting,
			Ids.IsEmpty() ? TEXT("none") : *FString::Join(Ids, TEXT(", ")));
	}
	if (!Category.IsEmpty() && !Category.Equals(TEXT("status"), ESearchCase::IgnoreCase))
	{
		const bool bOn = Category.Equals(TEXT("on"), ESearchCase::IgnoreCase);
		UAcSettingsModel* Model = Settings.GetSettingsModel();
		if (!bOn && !Category.Equals(TEXT("off"), ESearchCase::IgnoreCase))
		{
			return TEXT("ERROR: modern takes on, off or status");
		}
		if (!Model)
		{
			return TEXT("ERROR: settings model not available");
		}
		if (Model->IsDirty())
		{
			// Apply commits the whole draft: never let this action save edits it did not make.
			return TEXT("ERROR: Settings has unapplied changes; apply or cancel them first (action apply or cancel)");
		}
		Model->EditDraft().ModernSettings.Add(Id, bOn);
		Model->RefreshDirty();
		if (!Settings.ApplyDraft())
		{
			return FString::Printf(TEXT("ERROR: Apply failed: %s"), *Model->GetStatusText().ToString());
		}
	}
	const bool bTicked = MattekarModernBehaviours::IsTicked(UMattekarPlayerSettings::Get()->GetModernSettings(), Id);
	const bool bModern = MattekarModernBehaviours::IsModern(Id, GetActiveWorld());
	return FString::Printf(TEXT("%s stored=%s resolved=%s"), *Setting, bTicked ? TEXT("on") : TEXT("off"),
		bModern ? TEXT("Modern") : TEXT("Faithful"));
}

FString UAcBridgeToolset::ControlSettings(
	const FString& Action, const FString& Category,
	const FString& Setting, float Value)
{
	UWorld* World = GetActiveWorld();
	UGameInstance* GameInstance = World != nullptr ? World->GetGameInstance() : nullptr;
	UMattekarSettingsSubsystem* Settings = GameInstance != nullptr
		? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr;
	if (Settings == nullptr)
	{
		RaiseError(TEXT("settings subsystem not available."));
		return TEXT("ERROR: settings subsystem not available");
	}
	const FString Normalized = Action.ToLower();
	using FAcToolsetSettingsActionHandler = FString (*)(UMattekarSettingsSubsystem&,
		const FString&, const FString&, const FString&, float, bool&);
	static const FAcToolsetSettingsActionHandler Handlers[] = {
		&AcToolsetSettingsMenuAction,
		&AcToolsetSettingsRenditionAction,
		&AcToolsetSettingsDraftValueAction,
		&AcToolsetSettingsGameplayBindingAction,
		&AcToolsetSettingsGraphicsAction,
		&AcToolsetSettingsModalInputAction,
		&AcToolsetSettingsSyntheticInputAction,
		&AcToolsetSettingsQuitAction,
		&AcToolsetSettingsCalibrationAction,
		&AcToolsetSettingsKeybindPresetAction,
		&AcToolsetSettingsModernAction,
	};
	for (const FAcToolsetSettingsActionHandler Handler : Handlers)
	{
		bool bHandled = false;
		FString Reply = Handler(*Settings, Normalized, Category, Setting, Value, bHandled);
		if (bHandled)
		{
			return Reply;
		}
	}
	return TEXT("ERROR: unsupported settings verification action");
}
