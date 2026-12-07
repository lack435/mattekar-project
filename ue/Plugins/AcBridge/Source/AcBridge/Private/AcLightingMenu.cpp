// AcLightingMenu.cpp -- in-UE developer menu for lighting calibration. Long-term
// replacement for the Frida stopgap re/tools/frida/ac_lighting_drive.py.
//
// Console command `ac.LightingMenu` toggles a floating Slate window. Its collapsible sections go
// by task: the client clock first, then the UE calibration cvars, then the client override. Above
// them sit a name filter, a changed-only view and the presets (#1965, AcLightingPresets): Save
// writes every console-changed cvar as a pasteable console line to Saved/LightingTuning/<name>.txt,
// Load resets the look and applies one, Copy puts the lines on the clipboard, and each changed row
// (bold) resets to what set it before the console.
//
//   Client override (writes AcDebugControl in bridge shared memory; the bridge holds
//   the client's inline LightParms global to these values each frame while enabled,
//   and restores the client's own state when disabled/closed/stale):
//     * enable toggle
//     * sun azimuth / elevation / intensity (composed into the client's to-sun
//       vector, whose LENGTH is the intensity factor -- client convention)
//     * sun color RGB, ambient color RGB
//     * day-cycle sweep: animates a full dawn->noon->dusk->night arc over N seconds
//       (port of the Frida tool's arc) so the whole pipeline can be exercised
//
//   Client clock (native: holds the session's day phase, ac.Native.CaptureDayPhase; retail:
//   publishes the ADR 0043 SET_LIGHTING_PHASE action, the same one the MCP
//   set_client_lighting_phase tool sends): drives the client's REAL GameTime through its
//   own CRegionDesc::GetLighting / LScape::SetDayLight, so the sun, ambient and the
//   published moon arcs all move together -- the only way to walk the moon-driven night
//   lights (#1468/#1476/#1477) through the day cycle from inside the editor:
//     * phase spin box + apply, named presets, a paced clock sweep, and restore
//
//   Client weather: pins the active backend's weather day group, so its storm sky and its
//   rain/thunder scripts run, unlike the UE-only ac.weather.ForceState. Retail publishes the v137
//   SET_WEATHER_DAY_GROUP action, as the MCP set_client_weather tool does; native sets the
//   session's ac.Native.CaptureDayGroup pin (#7210, AcLightingMenuWeather):
//     * Clear / Cloudy / Rain (one representative Dereth group each) and restore
//
//   UE calibration CVars (live controls over every persisted lighting knob, so both
//   views can be matched side by side; the table is AcLightingPresets::Sections).
//
// Heartbeat: while the window is open a core ticker publishes AcDebugControl every
// frame (the bridge treats a stalled seq as "revert"). Closing the window publishes
// one final disabled state; the stale timeout is the backstop if UE dies.

#include "AcBridgeInputWriter.h"
#include "AcLightingMenuWeather.h"
#include "AcLightingPresets.h"
#include "CoreMinimal.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Containers/Ticker.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Styling/CoreStyle.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

DEFINE_LOG_CATEGORY_STATIC(LogAcLightingMenu, Log, All);

namespace
{

// All menu state lives in one file-static singleton: the window is a developer tool,
// one instance, torn down with the Slate window itself.
class FAcLightingMenu
{
public:
	static FAcLightingMenu& Get()
	{
		static FAcLightingMenu Instance;
		return Instance;
	}

	void Toggle()
	{
		if (Window.IsValid())
		{
			Window.Pin()->RequestDestroyWindow(); // OnClosed does the cleanup
			return;
		}
		Open();
	}

private:
	// -- override state (defaults approximate the live mid-day snapshot:
	// dir (0.24,0,0.59) -> az ~0, elev ~67 deg, len 0.635) --
	bool  bOverrideEnabled = false;
	float AzimuthDeg = 0.0f;      // 0 = +X ("east", the Frida arc's dawn azimuth)
	float ElevationDeg = 67.0f;   // above horizon
	float Intensity = 0.635f;     // to-sun vector length (client's intensity factor)
	FVector3f SunColor = FVector3f(1.0f, 0.945f, 0.706f);
	FVector3f AmbientColor = FVector3f(0.355f, 0.355f, 0.393f);
	// -- day-cycle sweep --
	bool  bCycle = false;
	float CycleSeconds = 120.0f;
	double CyclePhase = 0.0;      // [0,1): 0 dawn, 0.25 noon, 0.5 dusk, 0.75 midnight

	// -- client clock (ADR 0043 SET_LIGHTING_PHASE through the action mailbox) --
	// AC's own time-of-day fraction: the canonical baselines are 0.5625 midday, 0.88 dusk,
	// 0.0625 authored night; on Dereth's arcs Alb'arel is up ~0.022-0.22 and Rez'arel
	// ~0.056-0.20 (the #1476/#1477 sweep), so the moon transitions live in 0.0-0.25.
	float  ClockPhase = 0.0625f;
	bool   bClockSweep = false;
	float  ClockSweepSeconds = 600.0f;   // one full AC day per sweep
	bool   bClockApplied = false;        // a phase was applied this session -> restore on close
	uint32 ClockPendingSeq = 0;          // action published, result not yet echoed
	bool   bClockPendingRestore = false; // the IN-FLIGHT action is a restore
	float  ClockPendingPhase = 0.0f;     // the in-flight action's phase
	double ClockPendingSince = 0.0;      // when it was published (missing-result recovery)
	bool   bClockDirty = false;          // a newer request is waiting for the pending one to land
	bool   bClockQueuedRestore = false;  // the QUEUED request is a restore (else ClockPhase)
	double ClockNextPublishTime = 0.0;   // pacing: the client rebuilds terrain lighting per apply
	FString ClockStatus = TEXT("idle");
	bool   bNativeClockApplied = false;  // the native day-phase hold was set this session -> release on close
	// -- client weather (v137 SET_WEATHER_DAY_GROUP through the same action mailbox) --
	int32  WeatherQueuedGroup = INDEX_NONE;   // the QUEUED request's day group; INDEX_NONE restores
	bool   bWeatherDirty = false;             // a request is waiting to publish
	bool   bWeatherApplied = false;           // a pin was published this session -> restore on close
	uint32 WeatherPendingSeq = 0;             // action published, result not yet echoed
	int32  WeatherPendingGroup = INDEX_NONE;  // the in-flight action's group (INDEX_NONE: a restore)
	double WeatherPendingSince = 0.0;
	FString WeatherStatus = TEXT("idle");
	bool   bNativeWeatherApplied = false;    // the native pin was set this session -> release on close
	// -- cloud sweep (drives the ac.weather.ForceSky* test cvars) --
	bool   bCloudSweep = false;
	float  CloudSweepSeconds = 60.0f;
	double CloudSweepPhase = 0.0;
	// A published action whose result never arrives: the bridge latches past whatever is in
	// the mailbox on its first observation after a (re)attach, so an action that raced a
	// rebuild_bridge is acknowledged but never dispatched. Re-issue rather than wait forever.
	static constexpr double ClockResultTimeoutSeconds = 5.0;

	// -- the cvar rows (AcLightingPresets): filter, changed-only view and presets --
	TArray<FString> RowNames;
	AcLightingPresets::FBaselines Baselines;
	FString Filter;
	bool bChangedOnly = false;
	bool bIncludeTestOverrides = false;
	FString PresetName;
	FString PresetStatus;
	TArray<TSharedPtr<FString>> PresetOptions;
	TSharedPtr<FString> SelectedPreset;
	TSharedPtr<SComboBox<TSharedPtr<FString>>> PresetCombo;
	/** Each cvar section's area and its rows, to open the sections a filter shows. */
	TArray<TPair<TSharedRef<SExpandableArea>, TArray<TPair<FString, IConsoleVariable*>>>> SectionAreas;

	TWeakPtr<SWindow> Window;
	FTSTicker::FDelegateHandle TickerHandle;
	FAcBridgeInputWriter Writer; // own instance; input has its own (separate fields+seq)

	// The composed to-sun vector under the client's convention (length = intensity).
	FVector3f ComposeSunDir() const
	{
		const float Az = FMath::DegreesToRadians(AzimuthDeg);
		const float El = FMath::DegreesToRadians(ElevationDeg);
		return FVector3f(FMath::Cos(El) * FMath::Cos(Az),
		                 FMath::Cos(El) * FMath::Sin(Az),
		                 FMath::Sin(El)) * FMath::Max(Intensity, 0.001f);
	}

	// Port of the Frida driver's synthetic day arc (ac_lighting_drive.py day_state):
	// same shapes so sweeps look identical whichever tool drives them.
	void ApplyCyclePhase(double Frac)
	{
		const double Theta = Frac * 2.0 * PI;
		const double Elev = FMath::Sin(Theta);
		const double Azim = FMath::Cos(Theta);
		FVector3f Dir;
		if (Elev >= 0.0) // daytime: warm sun, arc east -> west
		{
			const double Warm = FMath::Min(1.0, 0.3 + Elev);
			SunColor = FVector3f(1.0f, (float)(0.6 + 0.35 * Warm), (float)(0.3 + 0.4 * Warm));
			const double Scale = 0.15 + 0.5 * Elev;
			Dir = FVector3f((float)(Azim * (1.0 - Elev * 0.6)), 0.15f, (float)FMath::Max(Elev, 0.03));
			const double AmbL = 0.15 + 0.25 * Elev;
			AmbientColor = FVector3f((float)(0.9 * AmbL), (float)(0.9 * AmbL), (float)AmbL);
			Dir = Dir.GetSafeNormal() * (float)Scale;
		}
		else // night: dim cool "moon" from the mirrored azimuth
		{
			SunColor = FVector3f(0.4f, 0.45f, 0.7f);
			Dir = FVector3f((float)(-Azim * 0.7), 0.15f, (float)FMath::Max(-Elev, 0.05));
			AmbientColor = FVector3f(0.02f, 0.02f, 0.04f);
			Dir = Dir.GetSafeNormal() * 0.06f;
		}
		// Reflect the swept direction back into the manual sliders so pausing the
		// cycle freezes at the current sky state instead of snapping back.
		Intensity = Dir.Length();
		const FVector3f N = Dir.GetSafeNormal();
		ElevationDeg = FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(N.Z, -1.0f, 1.0f)));
		AzimuthDeg = FMath::RadiansToDegrees(FMath::Atan2(N.Y, N.X));
	}

	// Jump to a named time of day: enable the override, stop any sweep, and hold at the
	// given cycle phase (0 dawn, 0.25 noon, 0.5 dusk, 0.75 midnight). The heartbeat Tick
	// then publishes this state to the bridge every frame.
	void ApplyPreset(double Frac)
	{
		bOverrideEnabled = true; // a preset means "show me this time" -> drive the client
		bCycle = false;          // hold at the preset instead of sweeping
		CyclePhase = Frac;
		ApplyCyclePhase(Frac);
	}

	// Ask for the client clock to move to ClockPhase (or back to its own time). One action
	// is outstanding at a time: while the bridge has not echoed the last one, the request is
	// held (bClockDirty) and re-issued once it lands, so a dragged slider or the sweep never
	// floods the mailbox. Each apply rebuilds the client's terrain lighting, so publishes are
	// also paced to a few per second.
	void RequestClock(bool bRestore)
	{
		// The LightParms override and the real clock fight over the same client state; the
		// clock wins by construction when asked for.
		bOverrideEnabled = false;
		bCycle = false;
		// Native holds the session's day phase at once (#7305); retail queues the bridge action.
		if (AcLightingMenuWeather::RequestNativeClock(ClockPhase, bRestore, ClockStatus))
		{
			bNativeClockApplied = !bRestore;
			bClockDirty = false;
			return;
		}
		bClockQueuedRestore = bRestore;
		bClockDirty = true;
	}

	// Settle the in-flight action: true once nothing is pending (result read, superseded,
	// or timed out and re-queued).
	bool SettlePendingClock()
	{
		if (ClockPendingSeq == 0)
		{
			return true;
		}
		uint32 Terminal = 0, Error = 0;
		if (Writer.ReadActionResult(ClockPendingSeq, Terminal, Error))
		{
			ClockPendingSeq = 0;
			if (Terminal == AC_ACTION_TERMINAL_SUCCEEDED)
			{
				ClockStatus = bClockPendingRestore
					? TEXT("client clock restored")
					: FString::Printf(TEXT("client clock at phase %.4f"), ClockPendingPhase);
				// A confirmed restore clears the need; an apply set it at publish time.
				if (bClockPendingRestore)
				{
					bClockApplied = false;
				}
			}
			else if (Terminal == AC_ACTION_TERMINAL_NONE)
			{
				// Another writer (the MCP server) took the mailbox past us; our result is gone.
				// Re-issue so the menu ends up where it was asked to be.
				ClockStatus = TEXT("superseded by another mailbox writer -- re-issuing");
				RequeuePending();
			}
			else
			{
				ClockStatus = FString::Printf(TEXT("client refused (terminal %u, error %u)"), Terminal, Error);
			}
			return true;
		}
		if (FPlatformTime::Seconds() - ClockPendingSince > ClockResultTimeoutSeconds)
		{
			ClockPendingSeq = 0;
			ClockStatus = TEXT("no answer from the bridge (re-attached?) -- re-issuing");
			RequeuePending();
			return true;
		}
		return false; // still in flight
	}

	// Recovery re-issue: only when no newer request is already queued, so an Apply that
	// was lost never overwrites a Restore the user clicked while it was in flight.
	void RequeuePending()
	{
		if (!bClockDirty)
		{
			bClockQueuedRestore = bClockPendingRestore;
			bClockDirty = true;
		}
	}

	// Ask for the client's weather day group to be pinned (or released with INDEX_NONE): native pins at once,
	// retail queues the bridge action.
	void RequestWeather(int32 DayGroup)
	{
		if (AcLightingMenuWeather::RequestNative(DayGroup, WeatherStatus))
		{
			bNativeWeatherApplied = DayGroup != INDEX_NONE;
			return;
		}
		WeatherQueuedGroup = DayGroup;
		bWeatherDirty = true;
	}

	bool SettlePendingWeather()
	{
		if (WeatherPendingSeq == 0)
		{
			return true;
		}
		uint32 Terminal = 0, Error = 0;
		if (Writer.ReadActionResult(WeatherPendingSeq, Terminal, Error))
		{
			WeatherPendingSeq = 0;
			const bool bRestore = WeatherPendingGroup == INDEX_NONE;
			if (Terminal == AC_ACTION_TERMINAL_SUCCEEDED)
			{
				WeatherStatus = bRestore
					? TEXT("client weather restored")
					: FString::Printf(TEXT("client pinned to day group %d"), WeatherPendingGroup);
				if (bRestore)
				{
					bWeatherApplied = false;
				}
			}
			else if (Terminal == AC_ACTION_TERMINAL_NONE)
			{
				WeatherStatus = TEXT("superseded by another mailbox writer -- re-issuing");
				RequeuePendingWeather();
			}
			else
			{
				WeatherStatus = FString::Printf(TEXT("client refused (terminal %u, error %u)"), Terminal, Error);
			}
			return true;
		}
		if (FPlatformTime::Seconds() - WeatherPendingSince > ClockResultTimeoutSeconds)
		{
			WeatherPendingSeq = 0;
			WeatherStatus = TEXT("no answer from the bridge (re-attached?) -- re-issuing");
			RequeuePendingWeather();
			return true;
		}
		return false;
	}

	void RequeuePendingWeather()
	{
		if (!bWeatherDirty)
		{
			WeatherQueuedGroup = WeatherPendingGroup;
			bWeatherDirty = true;
		}
	}

	// The clock and the weather share the one-slot action mailbox: settle both, then publish at
	// most one. A weather click goes ahead of the clock, whose sweep would otherwise starve it.
	void PumpActions()
	{
		if (!Writer.IsConnected())
		{
			return;
		}
		const bool bClockIdle = SettlePendingClock();
		const bool bWeatherIdle = SettlePendingWeather();
		if (!bClockIdle || !bWeatherIdle)
		{
			return;
		}
		if (!PumpWeather())
		{
			PumpClock();
		}
	}

	// True when it published (or tried to publish) a weather request this tick.
	bool PumpWeather()
	{
		if (!bWeatherDirty)
		{
			return false;
		}
		const int32 DayGroup = WeatherQueuedGroup;
		const bool bRestore = DayGroup == INDEX_NONE;
		uint32 Seq = 0;
		if (Writer.SubmitWeatherDayGroup(bRestore ? 0u : static_cast<uint32>(DayGroup), bRestore, Seq))
		{
			// Restore-needed from publish, as for the clock: an unanswered pin may still hold.
			if (!bRestore)
			{
				bWeatherApplied = true;
			}
			WeatherPendingSeq = Seq;
			WeatherPendingGroup = DayGroup;
			WeatherPendingSince = FPlatformTime::Seconds();
			bWeatherDirty = false;
			WeatherStatus = bRestore ? TEXT("restoring...") : FString::Printf(TEXT("pinning day group %d..."), DayGroup);
		}
		else
		{
			WeatherStatus = TEXT("mailbox busy (another action in flight?) -- retrying");
		}
		return true;
	}

	void PumpClock()
	{
		if (!bClockDirty)
		{
			return;
		}
		const double Now = FPlatformTime::Seconds();
		if (Now < ClockNextPublishTime)
		{
			return;
		}
		const bool bRestore = bClockQueuedRestore;
		const float Phase = FMath::Clamp(ClockPhase, 0.0f, 0.9999f);
		uint32 Seq = 0;
		if (Writer.SubmitLightingPhase(Phase, bRestore, Seq))
		{
			// Restore-needed from the moment a phase is PUBLISHED, not when its result lands: a
			// superseded or unanswered apply may still have moved the client clock, and the
			// close-time restore must not skip it.
			if (!bRestore)
			{
				bClockApplied = true;
			}
			ClockPendingSeq = Seq;
			bClockPendingRestore = bRestore;
			ClockPendingPhase = Phase;
			ClockPendingSince = Now;
			bClockDirty = false;
			ClockNextPublishTime = Now + 0.25;
			ClockStatus = bRestore ? TEXT("restoring...") : FString::Printf(TEXT("applying %.4f..."), Phase);
		}
		else
		{
			ClockStatus = TEXT("mailbox busy (another action in flight?) -- retrying");
			ClockNextPublishTime = Now + 0.5;
		}
	}

	static void SetCVarFloat(const TCHAR* Name, float Value)
	{
		if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(Name))
		{
			Var->Set(Value, ECVF_SetByConsole);
		}
	}

	// Hand the sky character back to the game clock: drop the console's value, which leaves the
	// forces' "authored" sentinel defaults (and no changed marker in the menu).
	static void ReleaseCloudForces()
	{
		for (const TCHAR* Name : {TEXT("ac.weather.ForceSkyDrift"), TEXT("ac.weather.ForceSkyCharacter")})
		{
			if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(Name))
			{
				AcLightingPresets::Reset(*Var);
			}
		}
	}

	bool Tick(float DeltaTime)
	{
		if (!Window.IsValid())
		{
			// Window died without OnClosed (shutdown): stop ticking, and do not leave the sky
			// character pinned to the test forces.
			bCloudSweep = false;
			ReleaseCloudForces();
			return false;
		}
		// A value no console set is what a reset returns to (a project setting or code may move it).
		Baselines.Observe(RowNames);
		if (bCycle && bOverrideEnabled)
		{
			CyclePhase = FMath::Fmod(CyclePhase + DeltaTime / FMath::Max(CycleSeconds, 1.0f), 1.0);
			ApplyCyclePhase(CyclePhase);
		}
		if (bClockSweep)
		{
			ClockPhase = FMath::Fmod(ClockPhase + DeltaTime / FMath::Max(ClockSweepSeconds, 1.0f), 1.0f);
			RequestClock(false);
		}
		if (bCloudSweep)
		{
			// One period walks the drift -1 -> 1 -> -1 while the type goes 0 -> 1 -> 0 at a
			// different rate, so every drift/type pairing is visited over a few periods.
			CloudSweepPhase = FMath::Fmod(CloudSweepPhase + DeltaTime / FMath::Max(CloudSweepSeconds, 1.0f), 1.0);
			const float Drift = static_cast<float>(FMath::Sin(CloudSweepPhase * 2.0 * PI));
			const float Type = static_cast<float>(0.5 + 0.5 * FMath::Sin(CloudSweepPhase * 2.0 * PI * 0.618 + 1.0));
			SetCVarFloat(TEXT("ac.weather.ForceSkyDrift"), Drift);
			SetCVarFloat(TEXT("ac.weather.ForceSkyCharacter"), Type);
		}
		if (Writer.IsConnected() || Writer.EnsureOpen())
		{
			const uint32 Flags = bOverrideEnabled ? AC_DBG_LIGHT_OVERRIDE : AC_DBG_NONE;
			Writer.WriteDebug(Flags, ComposeSunDir(), SunColor, AmbientColor);
			PumpActions();
		}
		return true;
	}

	// Wait (bounded) for a published action's result, clearing InOutSeq once it lands or is superseded.
	void WaitForActionResult(uint32& InOutSeq, double Deadline)
	{
		while (InOutSeq != 0 && FPlatformTime::Seconds() < Deadline)
		{
			uint32 Terminal = 0, Error = 0;
			if (Writer.ReadActionResult(InOutSeq, Terminal, Error))
			{
				InOutSeq = 0;
				break;
			}
			FPlatformProcess::Sleep(0.01f);
		}
	}

	// Publish one restore, retrying a busy mailbox briefly; returns its publish seq (0 if it never published).
	uint32 PublishRestoreOnClose(TFunctionRef<bool(uint32&)> Submit, const TCHAR* What, const TCHAR* McpBackstop)
	{
		uint32 Seq = 0;
		for (int32 Attempt = 0; Attempt < 3; ++Attempt)
		{
			if (Submit(Seq))
			{
				return Seq;
			}
			FPlatformProcess::Sleep(0.05f);
		}
		UE_LOG(LogAcLightingMenu, Warning,
			TEXT("lighting menu: could not publish the %s restore on close (mailbox busy); restore it with the MCP %s tool"),
			What, McpBackstop);
		return 0u;
	}

	void OnClosed(const TSharedRef<SWindow>&)
	{
		if (bNativeWeatherApplied)
		{
			AcLightingMenuWeather::PinNative(INDEX_NONE);
			bNativeWeatherApplied = false;
		}
		if (bNativeClockApplied)
		{
			AcLightingMenuWeather::HoldNativePhase(-1.0f);
			bNativeClockApplied = false;
		}
		// Publish one explicit "disabled" so the bridge restores immediately rather
		// than waiting out the stale timeout.
		if (Writer.IsConnected())
		{
			Writer.WriteDebug(AC_DBG_NONE, ComposeSunDir(), SunColor, AmbientColor);
			// Hand the client its own weather and clock back. The mailbox holds one action, so
			// anything still in flight would make a restore refuse: wait (bounded -- the bridge
			// answers within a frame or two; a dev-tool close can afford it) for the pending
			// results, then publish each restore, letting the weather one land before the clock
			// one publishes. The clock result is not awaited; the MCP restore tools remain the
			// backstop, and the log says when one is needed.
			const bool bRestoreWeather = bWeatherApplied || WeatherPendingSeq != 0;
			const bool bRestoreClock = bClockApplied || ClockPendingSeq != 0;
			const double Deadline = FPlatformTime::Seconds() + 1.5;
			WaitForActionResult(ClockPendingSeq, Deadline);
			WaitForActionResult(WeatherPendingSeq, Deadline);
			if (bRestoreWeather)
			{
				uint32 Seq = PublishRestoreOnClose(
					[this](uint32& OutSeq) { return Writer.SubmitWeatherDayGroup(0u, true, OutSeq); },
					TEXT("client weather"), TEXT("set_client_weather(restore=true)"));
				WaitForActionResult(Seq, FPlatformTime::Seconds() + 1.0);
			}
			if (bRestoreClock)
			{
				PublishRestoreOnClose(
					[this](uint32& OutSeq) { return Writer.SubmitLightingPhase(0.0f, true, OutSeq); },
					TEXT("client clock"), TEXT("set_client_lighting_phase(restore=true)"));
			}
		}
		bClockSweep = false;
		bClockApplied = false;
		bClockDirty = false;
		ClockPendingSeq = 0;
		ClockStatus = TEXT("idle");
		bWeatherApplied = false;
		bWeatherDirty = false;
		WeatherPendingSeq = 0;
		WeatherStatus = TEXT("idle");
		// Unconditional: a force dragged by hand with the sweep off must not outlive the menu.
		bCloudSweep = false;
		ReleaseCloudForces();
		// Drop the mapping so reopening the menu after a bridge re-inject (new
		// section) attaches to the LIVE section instead of a stale view.
		Writer.Close();
		if (TickerHandle.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);
			TickerHandle.Reset();
		}
		SectionAreas.Reset();
		PresetCombo.Reset();
		Window.Reset();
	}

	// -- small widget builders ------------------------------------------------

	// One labeled SSpinBox row bound to a float via getter/setter lambdas.
	TSharedRef<SWidget> FloatRow(const FString& Label, float Min, float Max, float Delta,
	                             TFunction<float()> Getter, TFunction<void(float)> Setter)
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(0.45f).VAlign(VAlign_Center)
			[
				SNew(STextBlock).Text(FText::FromString(Label))
			]
			+ SHorizontalBox::Slot().FillWidth(0.55f).Padding(4.0f, 1.0f)
			[
				SNew(SSpinBox<float>)
					// No hard MinValue/MaxValue clamp: typed entry is UNBOUNDED so
					// calibration can explore values outside the nominal range (e.g. a
					// negative exposure EV below the old -5 floor). [Min,Max] is only the
					// slider drag range, and it auto-expands when dragged past either end.
					.MinSliderValue(Min).MaxSliderValue(Max)
					.SupportDynamicSliderMaxValue(true)
					.SupportDynamicSliderMinValue(true)
					.Delta(Delta)
					.Value_Lambda([Getter]() { return Getter(); })
					.OnValueChanged_Lambda([Setter](float V) { Setter(V); })
			];
	}

	// -- the calibration cvars (AcLightingPresets): filtering, change markers and presets --

	bool MatchesFilter(const FString& Name) const
	{
		return Filter.IsEmpty() || Name.Contains(Filter, ESearchCase::IgnoreCase);
	}

	bool IsRowShown(const FString& Name, const IConsoleVariable& Var) const
	{
		return MatchesFilter(Name) && (!bChangedOnly || AcLightingPresets::IsChanged(Var));
	}

	/** The menu's own controls (the client clock and override) show only while nothing filters. */
	bool IsFiltering() const
	{
		return !Filter.IsEmpty() || bChangedOnly;
	}

	// One cvar row: its name (bold once the console changed it, the help text as its tooltip), its
	// control (same effect as typing `<name> <value>` in the console), and a reset to what set it
	// before the console, which names that value.
	TSharedRef<SWidget> CVarRow(const AcLightingPresets::FRow& Row)
	{
		IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(Row.Name);
		if (Var == nullptr)
		{
			return SNew(STextBlock).Text(FText::FromString(FString::Printf(TEXT("%s: not found"), Row.Name)));
		}
		const FString Name = Row.Name;
		TSharedRef<SWidget> Control = Row.Kind == AcLightingPresets::ERowKind::Check
			? StaticCastSharedRef<SWidget>(SNew(SCheckBox)
				.IsChecked_Lambda([Var]() { return Var->GetInt() != 0 ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([Var](ECheckBoxState State) { Var->Set(State == ECheckBoxState::Checked ? 1 : 0, ECVF_SetByConsole); }))
			: StaticCastSharedRef<SWidget>(SNew(SSpinBox<float>)
				// No hard MinValue/MaxValue clamp: typed entry is unbounded; [Min,Max] is only the
				// drag span, and it expands when dragged past either end.
				.MinSliderValue(Row.Min).MaxSliderValue(Row.Max)
				.SupportDynamicSliderMaxValue(true)
				.SupportDynamicSliderMinValue(true)
				.Delta(Row.Delta)
				.Value_Lambda([Var]() { return Var->GetFloat(); })
				.OnValueChanged_Lambda([Var](float Value) { Var->Set(Value, ECVF_SetByConsole); }));
		return SNew(SHorizontalBox)
			.Visibility_Lambda([this, Name, Var]() { return IsRowShown(Name, *Var) ? EVisibility::Visible : EVisibility::Collapsed; })
			+ SHorizontalBox::Slot().FillWidth(0.55f).VAlign(VAlign_Center)
			[
				SNew(STextBlock)
					.Text_Lambda([this, Name, Var]()
					{
						return FText::FromString(AcLightingPresets::IsChanged(*Var)
							? FString::Printf(TEXT("%s (default %s)"), *Name, *Baselines.Get(Name)) : Name);
					})
					.ToolTipText(FText::FromString(Var->GetHelp()))
					.Font_Lambda([Var]()
					{
						return FCoreStyle::GetDefaultFontStyle(AcLightingPresets::IsChanged(*Var) ? "Bold" : "Regular", 9);
					})
			]
			+ SHorizontalBox::Slot().FillWidth(0.45f).Padding(4.0f, 1.0f).VAlign(VAlign_Center)
			[
				Control
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SButton)
					.Text(FText::FromString(TEXT("Reset")))
					.ToolTipText_Lambda([this, Name]()
					{
						return FText::FromString(TEXT("Back to ") + Baselines.Get(Name) + TEXT(", what it held before the console changed it"));
					})
					.Visibility_Lambda([Var]() { return AcLightingPresets::IsChanged(*Var) ? EVisibility::Visible : EVisibility::Hidden; })
					.OnClicked_Lambda([this, Name, Var]()
					{
						// The cloud sweep writes both force rows every tick: resetting one stops it and,
						// as unticking the sweep does, hands both back to the clock.
						if (bCloudSweep && AcLightingPresets::IsTestOverride(Name))
						{
							bCloudSweep = false;
							ReleaseCloudForces();
						}
						AcLightingPresets::Reset(*Var);
						return FReply::Handled();
					})
			];
	}

	/** A collapsible section of cvar rows, hidden while none of its rows is shown. */
	TSharedRef<SWidget> CVarSection(const AcLightingPresets::FSection& Section)
	{
		TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);
		TArray<TPair<FString, IConsoleVariable*>> Vars;
		for (const AcLightingPresets::FRow& Row : Section.Rows)
		{
			Rows->AddSlot().AutoHeight().Padding(0.0f, 1.0f)[CVarRow(Row)];
			if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(Row.Name))
			{
				Vars.Emplace(Row.Name, Var);
			}
		}
		if (Section.Extra == AcLightingPresets::ESectionExtra::MeteorButtons)
		{
			// ac.SkyMeteorNow consumes any nonzero value and resets, so a slider would fire every
			// value it passed through; one button per action writes exactly one.
			Rows->AddSlot().AutoHeight().Padding(0.0f, 2.0f)
			[
				SNew(SBox).Visibility_Lambda([this]() { return IsFiltering() ? EVisibility::Collapsed : EVisibility::Visible; })
				[
					MeteorRow()
				]
			];
		}
		else if (Section.Extra == AcLightingPresets::ESectionExtra::CloudSweep)
		{
			TSharedRef<SVerticalBox> Sweep = SNew(SVerticalBox)
				.Visibility_Lambda([this]() { return IsFiltering() ? EVisibility::Collapsed : EVisibility::Visible; });
			Sweep->AddSlot().AutoHeight()[CheckRow(TEXT("Sweep clouds (drift and type over their whole range)"),
				[this]() { return bCloudSweep; },
				[this](bool B) { bCloudSweep = B; if (B) { CloudSweepPhase = 0.0; } else { ReleaseCloudForces(); } })];
			Sweep->AddSlot().AutoHeight()[FloatRow(TEXT("Cloud sweep duration (s)"), 10.0f, 600.0f, 5.0f,
				[this]() { return CloudSweepSeconds; }, [this](float V) { CloudSweepSeconds = V; })];
			Rows->AddSlot().AutoHeight().Padding(0.0f, 2.0f)[Sweep];
		}
		const FString Title = Section.Title;
		TSharedRef<SExpandableArea> Area = SNew(SExpandableArea)
			.InitiallyCollapsed(Section.Extra == AcLightingPresets::ESectionExtra::CloudSweep)
			.AreaTitle_Lambda([Title, Vars]()
			{
				int32 Changed = 0;
				for (const TPair<FString, IConsoleVariable*>& Entry : Vars)
				{
					Changed += AcLightingPresets::IsChanged(*Entry.Value) ? 1 : 0;
				}
				return FText::FromString(Changed > 0 ? FString::Printf(TEXT("%s (%d changed)"), *Title, Changed) : Title);
			})
			.AreaTitleFont(FCoreStyle::GetDefaultFontStyle("Bold", 10))
			.Visibility_Lambda([this, Vars]()
			{
				for (const TPair<FString, IConsoleVariable*>& Entry : Vars)
				{
					if (IsRowShown(Entry.Key, *Entry.Value))
					{
						return EVisibility::Visible;
					}
				}
				return EVisibility::Collapsed;
			})
			.BodyContent()[Rows];
		SectionAreas.Emplace(Area, Vars);
		return Area;
	}

	/** A section of the menu's own controls (not cvars), shown only while nothing filters. */
	TSharedRef<SWidget> ControlSection(const FString& Title, bool bInitiallyCollapsed, const TSharedRef<SWidget>& Body)
	{
		return SNew(SExpandableArea)
			.InitiallyCollapsed(bInitiallyCollapsed)
			.AreaTitle(FText::FromString(Title))
			.AreaTitleFont(FCoreStyle::GetDefaultFontStyle("Bold", 10))
			.Visibility_Lambda([this]() { return IsFiltering() ? EVisibility::Collapsed : EVisibility::Visible; })
			.BodyContent()[Body];
	}

	/** While filtering, open every section that has a row to show. */
	void ExpandMatchingSections()
	{
		if (!IsFiltering())
		{
			return;
		}
		for (const TPair<TSharedRef<SExpandableArea>, TArray<TPair<FString, IConsoleVariable*>>>& Entry : SectionAreas)
		{
			for (const TPair<FString, IConsoleVariable*>& Var : Entry.Value)
			{
				if (IsRowShown(Var.Key, *Var.Value))
				{
					Entry.Key->SetExpanded(true);
					break;
				}
			}
		}
	}

	void RefreshPresetOptions(const FString& Select)
	{
		PresetOptions.Reset();
		SelectedPreset.Reset();
		for (const FString& Name : AcLightingPresets::ListPresets(AcLightingPresets::PresetDirectory()))
		{
			PresetOptions.Add(MakeShared<FString>(Name));
			if (Name == Select)
			{
				SelectedPreset = PresetOptions.Last();
			}
		}
		if (PresetCombo.IsValid())
		{
			PresetCombo->RefreshOptions();
			PresetCombo->SetSelectedItem(SelectedPreset);
		}
	}

	void SavePreset()
	{
		const FString Text = AcLightingPresets::Format(RowNames, Baselines, bIncludeTestOverrides);
		const FString Safe = AcLightingPresets::SafePresetName(PresetName);
		if (Safe.IsEmpty())
		{
			PresetStatus = TEXT("Name the preset first (letters, digits, spaces, - and _).");
			return;
		}
		if (Text.IsEmpty())
		{
			PresetStatus = TEXT("Nothing is changed, so there is nothing to save.");
			return;
		}
		const FString Directory = AcLightingPresets::PresetDirectory();
		if (!AcLightingPresets::SavePreset(Directory, Safe, Text))
		{
			PresetStatus = FString::Printf(TEXT("Could not write %s.txt in %s."), *Safe, *Directory);
			return;
		}
		int32 Lines = 0;
		for (const TCHAR Character : Text)
		{
			Lines += Character == TEXT('\n') ? 1 : 0;
		}
		PresetStatus = FString::Printf(TEXT("Saved %d value(s) to %s.txt."), Lines, *Safe);
		RefreshPresetOptions(Safe);
	}

	void LoadPreset()
	{
		if (!SelectedPreset.IsValid())
		{
			PresetStatus = TEXT("Choose a saved preset to load.");
			return;
		}
		FString Text;
		if (!AcLightingPresets::LoadPreset(AcLightingPresets::PresetDirectory(), *SelectedPreset, Text))
		{
			PresetStatus = FString::Printf(TEXT("Could not read %s.txt."), **SelectedPreset);
			return;
		}
		const AcLightingPresets::FParsed Parsed = AcLightingPresets::Parse(Text, RowNames);
		const int32 Set = AcLightingPresets::Apply(Parsed, RowNames);
		PresetName = *SelectedPreset;
		PresetStatus = FString::Printf(TEXT("Loaded %s: %d value(s)"), **SelectedPreset, Set);
		if (!Parsed.Unknown.IsEmpty())
		{
			PresetStatus += FString::Printf(TEXT("; skipped %d name(s) the menu does not list (%s)"),
				Parsed.Unknown.Num(), *FString::Join(Parsed.Unknown, TEXT(", ")));
		}
		if (Parsed.Malformed > 0)
		{
			PresetStatus += FString::Printf(TEXT("; %d line(s) had no value"), Parsed.Malformed);
		}
		PresetStatus += TEXT(".");
	}

	void CopyPreset()
	{
		const FString Text = AcLightingPresets::Format(RowNames, Baselines, bIncludeTestOverrides);
		if (Text.IsEmpty())
		{
			PresetStatus = TEXT("Nothing is changed, so there is nothing to copy.");
			return;
		}
		FPlatformApplicationMisc::ClipboardCopy(*Text);
		PresetStatus = TEXT("Copied the changed values as console lines.");
	}

	void ResetAllCVars()
	{
		bCloudSweep = false;
		const int32 Count = AcLightingPresets::ResetAll(RowNames, true);
		PresetStatus = FString::Printf(TEXT("Reset %d value(s)."), Count);
	}

	TSharedRef<SWidget> PresetBar()
	{
		TSharedRef<SVerticalBox> Bar = SNew(SVerticalBox);
		Bar->AddSlot().AutoHeight().Padding(0.0f, 1.0f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f)
			[
				SNew(SSearchBox)
					.HintText(FText::FromString(TEXT("Filter by cvar name")))
					.OnTextChanged_Lambda([this](const FText& Text) { Filter = Text.ToString().TrimStartAndEnd(); ExpandMatchingSections(); })
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(6.0f, 0.0f, 0.0f, 0.0f)
			[
				CheckRow(TEXT("Changed only"), [this]() { return bChangedOnly; },
					[this](bool B) { bChangedOnly = B; ExpandMatchingSections(); })
			]
		];
		Bar->AddSlot().AutoHeight().Padding(0.0f, 2.0f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f)
			[
				SNew(SEditableTextBox)
					.HintText(FText::FromString(TEXT("Preset name")))
					.Text_Lambda([this]() { return FText::FromString(PresetName); })
					.OnTextChanged_Lambda([this](const FText& Text) { PresetName = Text.ToString(); })
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
			[
				SNew(SButton).Text(FText::FromString(TEXT("Save")))
					.ToolTipText(FText::FromString(TEXT("Write every changed value to Saved/LightingTuning/<name>.txt")))
					.OnClicked_Lambda([this]() { SavePreset(); return FReply::Handled(); })
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
			[
				SNew(SButton).Text(FText::FromString(TEXT("Copy")))
					.ToolTipText(FText::FromString(TEXT("Put the changed values on the clipboard as console lines")))
					.OnClicked_Lambda([this]() { CopyPreset(); return FReply::Handled(); })
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
			[
				SNew(SButton).Text(FText::FromString(TEXT("Reset all")))
					.ToolTipText(FText::FromString(TEXT("Hand every value back to what set it before the console")))
					.OnClicked_Lambda([this]() { ResetAllCVars(); return FReply::Handled(); })
			]
		];
		Bar->AddSlot().AutoHeight().Padding(0.0f, 2.0f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f)
			[
				SAssignNew(PresetCombo, SComboBox<TSharedPtr<FString>>)
					.OptionsSource(&PresetOptions)
					.OnGenerateWidget_Lambda([](TSharedPtr<FString> Item) { return SNew(STextBlock).Text(FText::FromString(*Item)); })
					.OnSelectionChanged_Lambda([this](TSharedPtr<FString> Item, ESelectInfo::Type) { SelectedPreset = Item; })
					[
						SNew(STextBlock).Text_Lambda([this]()
						{
							return FText::FromString(SelectedPreset.IsValid() ? *SelectedPreset
								: PresetOptions.IsEmpty() ? TEXT("No saved presets") : TEXT("Choose a preset"));
						})
					]
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
			[
				SNew(SButton).Text(FText::FromString(TEXT("Load")))
					.ToolTipText(FText::FromString(TEXT("Reset the look, then apply the preset (test overrides are left alone)")))
					.OnClicked_Lambda([this]() { LoadPreset(); return FReply::Handled(); })
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
			[
				SNew(SButton).Text(FText::FromString(TEXT("Refresh")))
					.OnClicked_Lambda([this]()
					{
						RefreshPresetOptions(SelectedPreset.IsValid() ? *SelectedPreset : FString());
						return FReply::Handled();
					})
			]
		];
		Bar->AddSlot().AutoHeight().Padding(0.0f, 1.0f)
		[
			CheckRow(TEXT("Include test overrides (ac.weather.Force*) in Save and Copy"),
				[this]() { return bIncludeTestOverrides; }, [this](bool B) { bIncludeTestOverrides = B; })
		];
		Bar->AddSlot().AutoHeight().Padding(0.0f, 1.0f)
		[
			SNew(STextBlock)
				.AutoWrapText(true)
				.Text_Lambda([this]() { return FText::FromString(PresetStatus); })
				.Font(FCoreStyle::GetDefaultFontStyle("Italic", 8))
		];
		return Bar;
	}

	TSharedRef<SWidget> CheckRow(const FString& Label, TFunction<bool()> Getter, TFunction<void(bool)> Setter)
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SCheckBox)
					.IsChecked_Lambda([Getter]() { return Getter() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
					.OnCheckStateChanged_Lambda([Setter](ECheckBoxState S) { Setter(S == ECheckBoxState::Checked); })
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.0f, 0.0f)
			[
				SNew(STextBlock).Text(FText::FromString(Label))
			];
	}

	// One preset button that jumps the client to a named time of day (ApplyPreset).
	TSharedRef<SWidget> PresetButton(const FString& Label, double Frac)
	{
		return SNew(SButton)
			.Text(FText::FromString(Label))
			.HAlign(HAlign_Center)
			.OnClicked_Lambda([this, Frac]() { ApplyPreset(Frac); return FReply::Handled(); });
	}

	// ac.SkyMeteorNow triggers: 1 meteor, 2 fireball, 3 / 4 the same aimed into the view.
	TSharedRef<SWidget> MeteorRow()
	{
		TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);
		const TPair<const TCHAR*, int32> Actions[] = {
			{ TEXT("Meteor"), 1 }, { TEXT("Fireball"), 2 }, { TEXT("Meteor in view"), 3 }, { TEXT("Fireball in view"), 4 },
		};
		for (const TPair<const TCHAR*, int32>& Action : Actions)
		{
			const int32 Value = Action.Value;
			Row->AddSlot().FillWidth(1.0f).Padding(1.0f, 0.0f)
			[
				SNew(SButton)
					.Text(FText::FromString(Action.Key))
					.HAlign(HAlign_Center)
					.OnClicked_Lambda([Value]()
					{
						if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.SkyMeteorNow")))
						{
							Var->Set(Value, ECVF_SetByConsole);
						}
						return FReply::Handled();
					})
			];
		}
		return Row;
	}

	// A row of time-of-day preset buttons, evenly spaced.
	TSharedRef<SWidget> PresetRow()
	{
		TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);
		const TPair<const TCHAR*, double> Presets[] = {
			{ TEXT("Dawn"),      0.00 },
			{ TEXT("Morning"),   0.125 },
			{ TEXT("Noon"),      0.25 },
			{ TEXT("Afternoon"), 0.375 },
			{ TEXT("Dusk"),      0.50 },
			{ TEXT("Night"),     0.75 },
		};
		for (const TPair<const TCHAR*, double>& P : Presets)
		{
			Row->AddSlot().FillWidth(1.0f).Padding(1.0f, 0.0f)
				[ PresetButton(P.Key, P.Value) ];
		}
		return Row;
	}

	void Open()
	{
		if (!FSlateApplication::IsInitialized())
		{
			UE_LOG(LogAcLightingMenu, Warning, TEXT("Slate not initialized -- cannot open the lighting menu"));
			return;
		}

		RowNames = AcLightingPresets::RowNames();
		Baselines.Observe(RowNames);
		SectionAreas.Reset();
		PresetStatus = FString::Printf(TEXT("Presets live in %s."), *AcLightingPresets::PresetDirectory());

		TSharedRef<SVerticalBox> Content = SNew(SVerticalBox);
		auto AddRow = [](const TSharedRef<SVerticalBox>& Box, const TSharedRef<SWidget>& W, float TopPad = 2.0f)
		{
			Box->AddSlot().AutoHeight().Padding(6.0f, TopPad, 6.0f, 0.0f)[W];
		};

		// --- time of day: the client clock ---
		TSharedRef<SVerticalBox> Clock = SNew(SVerticalBox);
		AddRow(Clock, SNew(STextBlock)
			.AutoWrapText(true)
			.Text(FText::FromString(TEXT("Real GameTime: sun, ambient and moons move. Native holds the session's day phase (ac.Native.CaptureDayPhase); retail publishes the bridge SET_LIGHTING_PHASE action (as the MCP tool does). Disables the client override.")))
			.Font(FCoreStyle::GetDefaultFontStyle("Italic", 8)));
		AddRow(Clock, FloatRow(TEXT("Phase [0,1) (0.0625 night, 0.5625 midday, 0.88 dusk)"), 0.0f, 0.999f, 0.001f,
			[this]() { return ClockPhase; },
			[this](float V) { ClockPhase = FMath::Clamp(V, 0.0f, 0.9999f); }));
		{
			TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);
			Row->AddSlot().FillWidth(1.0f).Padding(1.0f, 0.0f)
			[
				SNew(SButton).Text(FText::FromString(TEXT("Apply phase"))).HAlign(HAlign_Center)
					.OnClicked_Lambda([this]() { bClockSweep = false; RequestClock(false); return FReply::Handled(); })
			];
			Row->AddSlot().FillWidth(1.0f).Padding(1.0f, 0.0f)
			[
				SNew(SButton).Text(FText::FromString(TEXT("Restore clock"))).HAlign(HAlign_Center)
					.OnClicked_Lambda([this]() { bClockSweep = false; RequestClock(true); return FReply::Handled(); })
			];
			AddRow(Clock, Row);
		}
		{
			// Named phases of the real cycle (measured in the #1476/#1477 sweep).
			TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);
			const TPair<const TCHAR*, float> Presets[] = {
				{ TEXT("No moon"),   0.015f },
				{ TEXT("Moonrise"),  0.03f },
				{ TEXT("Night"),     0.0625f },
				{ TEXT("Moonset"),   0.215f },
				{ TEXT("Dawn"),      0.27f },
				{ TEXT("Midday"),    0.5625f },
				{ TEXT("Dusk"),      0.88f },
			};
			for (const TPair<const TCHAR*, float>& P : Presets)
			{
				const float Frac = P.Value;
				Row->AddSlot().FillWidth(1.0f).Padding(1.0f, 0.0f)
				[
					SNew(SButton).Text(FText::FromString(P.Key)).HAlign(HAlign_Center)
						.OnClicked_Lambda([this, Frac]() { bClockSweep = false; ClockPhase = Frac; RequestClock(false); return FReply::Handled(); })
				];
			}
			AddRow(Clock, Row);
		}
		AddRow(Clock, CheckRow(TEXT("Sweep the client clock (full day, paced ~4 applies/s)"),
			[this]() { return bClockSweep; },
			[this](bool B) { bClockSweep = B; }));
		AddRow(Clock, FloatRow(TEXT("Sweep duration (s per day)"), 30.0f, 3600.0f, 10.0f,
			[this]() { return ClockSweepSeconds; }, [this](float V) { ClockSweepSeconds = V; }));
		AddRow(Clock, SNew(STextBlock)
			.Text_Lambda([this]() { return FText::FromString(FString::Printf(TEXT("Clock: %s"), *ClockStatus)); })
			.Font(FCoreStyle::GetDefaultFontStyle("Italic", 8)));
		AddRow(Clock, SNew(STextBlock)
			.AutoWrapText(true)
			.Text(FText::FromString(TEXT("Closing this window restores the client's clock. On retail the phase does not survive a teleport (re-apply); the native hold does.")))
			.Font(FCoreStyle::GetDefaultFontStyle("Italic", 8)));

		// --- weather: the client's own day group ---
		TSharedRef<SVerticalBox> Weather = SNew(SVerticalBox);
		AddRow(Weather, SNew(STextBlock)
			.AutoWrapText(true)
			.Text(FText::FromString(TEXT("Pins the client's weather day group: the sky changes, its rain and thunder scripts run, and Mattekar's weather follows. Retail takes the bridge SET_WEATHER_DAY_GROUP action (as the MCP set_client_weather tool does); native pins the session's day group (ac.Native.CaptureDayGroup). A rain group rains only at the times of day its sky authors rain.")))
			.Font(FCoreStyle::GetDefaultFontStyle("Italic", 8)));
		AddRow(Weather, SNew(STextBlock)
			.Text_Lambda([]()
			{
				return FText::FromString(AcLightingMenuWeather::IsNativeActive()
					? TEXT("Backend: native (session day-group pin)") : TEXT("Backend: retail (bridge action)"));
			})
			.Font(FCoreStyle::GetDefaultFontStyle("Bold", 8)));
		{
			TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);
			const TPair<const TCHAR*, int32> Kinds[] = {
				{ TEXT("Clear"),   static_cast<int32>(AC_WEATHER_DAY_GROUP_CLEAR) },
				{ TEXT("Cloudy"),  static_cast<int32>(AC_WEATHER_DAY_GROUP_CLOUDY) },
				{ TEXT("Rain"),    static_cast<int32>(AC_WEATHER_DAY_GROUP_RAIN) },
				{ TEXT("Restore"), INDEX_NONE },
			};
			for (const TPair<const TCHAR*, int32>& Kind : Kinds)
			{
				const int32 DayGroup = Kind.Value;
				Row->AddSlot().FillWidth(1.0f).Padding(1.0f, 0.0f)
				[
					SNew(SButton).Text(FText::FromString(Kind.Key)).HAlign(HAlign_Center)
						.OnClicked_Lambda([this, DayGroup]() { RequestWeather(DayGroup); return FReply::Handled(); })
				];
			}
			AddRow(Weather, Row);
		}
		AddRow(Weather, SNew(STextBlock)
			.Text_Lambda([this]() { return FText::FromString(FString::Printf(TEXT("Weather: %s"), *WeatherStatus)); })
			.Font(FCoreStyle::GetDefaultFontStyle("Italic", 8)));
		AddRow(Weather, SNew(STextBlock)
			.AutoWrapText(true)
			.Text(FText::FromString(TEXT("Closing this window restores the client's weather. The pin survives teleports until restored (on retail, or until the bridge is ejected).")))
			.Font(FCoreStyle::GetDefaultFontStyle("Italic", 8)));

		// --- the client override (debug, at the bottom) ---
		TSharedRef<SVerticalBox> Override = SNew(SVerticalBox);
		AddRow(Override, CheckRow(TEXT("Enable override (client LightParms)"),
			[this]() { return bOverrideEnabled; },
			[this](bool B) { bOverrideEnabled = B; }));
		AddRow(Override, FloatRow(TEXT("Sun azimuth (deg)"), -180.0f, 360.0f, 1.0f,
			[this]() { return AzimuthDeg; }, [this](float V) { AzimuthDeg = V; }));
		AddRow(Override, FloatRow(TEXT("Sun elevation (deg)"), -89.0f, 89.0f, 1.0f,
			[this]() { return ElevationDeg; }, [this](float V) { ElevationDeg = V; }));
		AddRow(Override, FloatRow(TEXT("Sun intensity (dir length)"), 0.001f, 1.5f, 0.005f,
			[this]() { return Intensity; }, [this](float V) { Intensity = V; }));
		AddRow(Override, FloatRow(TEXT("Sun color R"), 0.0f, 1.0f, 0.01f,
			[this]() { return SunColor.X; }, [this](float V) { SunColor.X = V; }));
		AddRow(Override, FloatRow(TEXT("Sun color G"), 0.0f, 1.0f, 0.01f,
			[this]() { return SunColor.Y; }, [this](float V) { SunColor.Y = V; }));
		AddRow(Override, FloatRow(TEXT("Sun color B"), 0.0f, 1.0f, 0.01f,
			[this]() { return SunColor.Z; }, [this](float V) { SunColor.Z = V; }));
		AddRow(Override, FloatRow(TEXT("Ambient R"), 0.0f, 1.0f, 0.01f,
			[this]() { return AmbientColor.X; }, [this](float V) { AmbientColor.X = V; }));
		AddRow(Override, FloatRow(TEXT("Ambient G"), 0.0f, 1.0f, 0.01f,
			[this]() { return AmbientColor.Y; }, [this](float V) { AmbientColor.Y = V; }));
		AddRow(Override, FloatRow(TEXT("Ambient B"), 0.0f, 1.0f, 0.01f,
			[this]() { return AmbientColor.Z; }, [this](float V) { AmbientColor.Z = V; }));
		AddRow(Override, SNew(STextBlock)
			.Text(FText::FromString(TEXT("Time of day (enables override, holds):")))
			.Font(FCoreStyle::GetDefaultFontStyle("Italic", 8)), 6.0f);
		AddRow(Override, PresetRow());
		AddRow(Override, CheckRow(TEXT("Day-cycle sweep (dawn->noon->dusk->night)"),
			[this]() { return bCycle; },
			[this](bool B) { bCycle = B; if (B) { CyclePhase = 0.0; } }));
		AddRow(Override, FloatRow(TEXT("Cycle duration (s)"), 10.0f, 3600.0f, 5.0f,
			[this]() { return CycleSeconds; }, [this](float V) { CycleSeconds = V; }));
		AddRow(Override, SNew(STextBlock)
			.AutoWrapText(true)
			.Text(FText::FromString(TEXT("Heartbeats while open; closing restores the client's own lighting.")))
			.Font(FCoreStyle::GetDefaultFontStyle("Italic", 8)));

		// By task: the clock and weather, then the cvar sections (AcLightingPresets), then the client override.
		AddRow(Content, ControlSection(TEXT("Time of day: client clock"), false, Clock), 4.0f);
		AddRow(Content, ControlSection(TEXT("Client weather override"), false, Weather), 4.0f);
		for (const AcLightingPresets::FSection& Section : AcLightingPresets::Sections())
		{
			AddRow(Content, CVarSection(Section), 4.0f);
		}
		AddRow(Content, ControlSection(TEXT("Client lighting override (via bridge)"), true, Override), 4.0f);
		RefreshPresetOptions(FString());

		TSharedRef<SWindow> NewWindow = SNew(SWindow)
			.Title(FText::FromString(TEXT("AC Lighting Calibration")))
			.ClientSize(FVector2D(560.0f, 900.0f))
			.SupportsMaximize(false)
			.SupportsMinimize(true)
			[
				SNew(SBorder)
					.Padding(4.0f)
				[
					SNew(SVerticalBox)
					// Presets, search and the changed-only view stay in view above the rows.
					+ SVerticalBox::Slot().AutoHeight().Padding(6.0f, 2.0f)
					[
						PresetBar()
					]
					+ SVerticalBox::Slot().FillHeight(1.0f)
					[
						// The row list has outgrown a 1600 px display; scroll rather than clip.
						SNew(SScrollBox)
						+ SScrollBox::Slot()
						[
							Content
						]
					]
				]
			];
		NewWindow->SetOnWindowClosed(FOnWindowClosed::CreateRaw(this, &FAcLightingMenu::OnClosed));
		FSlateApplication::Get().AddWindow(NewWindow);
		Window = NewWindow;

		TickerHandle = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateRaw(this, &FAcLightingMenu::Tick));
		UE_LOG(LogAcLightingMenu, Log, TEXT("lighting menu opened"));
	}
};

FAutoConsoleCommand GAcLightingMenuCmd(
	TEXT("ac.LightingMenu"),
	TEXT("Toggle the AC lighting calibration menu (client override sliders + UE calibration CVars)."),
	FConsoleCommandDelegate::CreateLambda([]() { FAcLightingMenu::Get().Toggle(); }));

} // namespace
