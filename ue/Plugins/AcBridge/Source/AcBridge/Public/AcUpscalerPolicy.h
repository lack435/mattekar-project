#pragma once

#include "CoreMinimal.h"
#include "MattekarPlayerSettings.h"

/**
 * The runtime policy that turns the player's Upscaler, Low Latency and Frame Generation
 * settings into vendor plugin state (ADR 0042 stages 2 and 3, issue #1147).
 *
 * Project code links against NO vendor module: DLSS, Streamline and FSR are optional or
 * developer-supplied plugins, so a clone without them must compile and run. The policy drives
 * the plugins through console variables and reaches the Blueprint libraries it needs (DLSS
 * support query, DLSS-FG support and mode range, Reflex mode) through UObject reflection on
 * class paths that simply fail to resolve when the plugin is absent.
 *
 * The internal-resolution INTENT stays the engine's screen percentage (sg.ResolutionQuality,
 * the Resolution Scale slider): DLSS reconstructs from whatever fraction it is given and picks
 * the nearest quality mode itself; FSR takes a quality mode, which the policy chooses as the
 * nearest to the same fraction (the FSR plugin then owns r.ScreenPercentage while enabled);
 * TSR uses the fraction directly. The overall quality tiers pick the fraction from a table in
 * DefaultScalability.ini -- the engine's own PerfIndexValues_ResolutionQuality for TSR, and the
 * project's [Mattekar.Upscaler] row (Performance / Balanced / Quality / Quality) when a vendor
 * upscaler is active -- so the tiers stay defined in one file.
 *
 * Intel XeSS (#7892) reconstructs from the engine's screen percentage like DLSS, with the
 * nearest XeSS quality mode chosen for the fraction; Auto picks it on an Intel GPU only while the
 * XeSS test switch (ac.XeSS.TestFeatures) is on. XeLL is Intel's low latency, driven by the same
 * Low Latency row as Reflex where Reflex is absent.
 *
 * Frame generation follows the upscaler that runs: DLSS-FG (via Streamline) under DLSS, FSR
 * frame interpolation under FSR, XeFG under XeSS (it requires XeLL, which it forces on), none
 * under TSR. Each vendor keeps its own persisted level, and
 * a level the GPU cannot generate resolves to the highest it can. Two things the plugins force
 * are reported back rather than hidden: Streamline turns Reflex on whenever DLSS-FG is active,
 * and DLSS-FG may not support VSync on this driver, in which case the policy holds VSync off
 * while frame generation runs and hands it back afterwards.
 */
namespace AcUpscalerPolicy
{
	/** What the machine and the installed plugins can do. Queried once after plugin start-up. */
	struct FAvailability
	{
		bool bDlssPluginLoaded = false;
		bool bDlssSupported = false;
		bool bFsrPluginLoaded = false;
		bool bFsrSupported = false;
		bool bReflexPluginLoaded = false;
		bool bReflexSupported = false;
		/** The Streamline DLSS-FG plugin is present (its Blueprint library resolves). */
		bool bDlssFrameGenerationPluginLoaded = false;
		bool bDlssFrameGenerationSupported = false;
		/** Highest number of generated frames per rendered frame the driver offers (1..3); 0 when unsupported. */
		int32 DlssMaxGeneratedFrames = 0;
		/** Whether DLSS-FG can present with VSync on this driver. Meaningless when unsupported. */
		bool bDlssFrameGenerationVSyncSupported = false;
		/** The FSR plugin's frame interpolation module is present (its cvar resolves). */
		bool bFsrFrameGenerationPluginLoaded = false;
		/** FSR frame interpolation can run here: D3D12 and a game process (never the editor). */
		bool bFsrFrameGenerationSupported = false;
		/**
		 * The GPU and plugins support this vendor's generator, but the other vendor's swapchain
		 * provider owns this session (FMattekarSwapchainProviderArbiter, chosen from the Upscaler
		 * saved at start-up), so it can only run after a restart. Reported instead of supported.
		 */
		bool bDlssFrameGenerationNeedsRestart = false;
		bool bFsrFrameGenerationNeedsRestart = false;
		/**
		 * DLSS-FG is blocked for as long as the developer's FSR swapchain override (cvar or
		 * -fsrswapchain) holds the provider slot for FSR: a restart repeats the choice, so this is
		 * reported as blocked, never as needing a restart.
		 */
		bool bDlssFrameGenerationBlockedByFsrOverride = false;
		/** Intel XeSS Super Resolution: the plugin is present, and it initialised on this GPU and RHI. */
		bool bXessPluginLoaded = false;
		bool bXessSupported = false;
		/** Auto prefers XeSS here: an Intel adapter with the XeSS test switch on. */
		bool bXessPreferredByAuto = false;
		/** Intel XeLL low latency (game process, D3D12, initialised on this GPU). */
		bool bXellPluginLoaded = false;
		bool bXellSupported = false;
		/** Intel XeSS frame generation (XeFG; game process, D3D12, initialised on this GPU). */
		bool bXessFrameGenerationPluginLoaded = false;
		bool bXessFrameGenerationSupported = false;
		/** Highest interpolated frames per rendered frame XeFG reports (1..3); 0 when unsupported. */
		int32 XessMaxGeneratedFrames = 0;
		/**
		 * A restart with XeSS saved enables XeFG: it initialised but the arbiter kept another vendor's
		 * swapchain this session, or the start-up gate kept it unloaded because XeSS was not saved then.
		 */
		bool bXessFrameGenerationNeedsRestart = false;
	};

	/** XeSS quality modes as the plugin's r.XeSS.Quality encodes them. */
	enum class EXessQualityMode : int32
	{
		UltraPerformance = 0,
		Performance = 1,
		Balanced = 2,
		Quality = 3,
		UltraQuality = 4,
		UltraQualityPlus = 5,
		NativeAA = 6
	};

	/** FSR quality modes as the plugin's r.FidelityFX.FSR.QualityMode encodes them. */
	enum class EFsrQualityMode : int32
	{
		NativeAA = 0,
		Quality = 1,
		Balanced = 2,
		Performance = 3,
		UltraPerformance = 4
	};

	/** Everything the policy needs from the player's settings to drive the plugins. */
	struct FRequest
	{
		EAcUpscaler Upscaler = EAcUpscaler::Auto;
		EAcLowLatencyMode LowLatency = EAcLowLatencyMode::On;
		float ScreenPercentage = 100.0f;
		EAcDlssFrameGeneration DlssFrameGeneration = EAcDlssFrameGeneration::Off;
		EAcFsrFrameGeneration FsrFrameGeneration = EAcFsrFrameGeneration::Off;
		EAcXessFrameGeneration XessFrameGeneration = EAcXessFrameGeneration::Off;
		/** The engine VSync setting; the policy may hold it off while DLSS-FG runs. */
		bool bVSync = false;
	};

	/** What a request resolves to on this machine (never Auto, never an unavailable level). */
	struct FResolved
	{
		EAcUpscaler Upscaler = EAcUpscaler::TSR;
		/** The level that will run under DLSS; Off under any other upscaler. */
		EAcDlssFrameGeneration DlssFrameGeneration = EAcDlssFrameGeneration::Off;
		/** The level that will run under FSR; Off under any other upscaler. */
		EAcFsrFrameGeneration FsrFrameGeneration = EAcFsrFrameGeneration::Off;
		/** The level that will run under XeSS; Off under any other upscaler. */
		EAcXessFrameGeneration XessFrameGeneration = EAcXessFrameGeneration::Off;
		/** Reflex or XeLL mode as it will be set: the request, or On where a generator forces it. */
		EAcLowLatencyMode LowLatency = EAcLowLatencyMode::Off;
		/** True when the player asked for Low Latency Off but DLSS-FG (Reflex) or XeFG (XeLL) forces it on. */
		bool bLowLatencyForcedOn = false;
		/** True when the player asked for VSync but DLSS-FG cannot present with it here. */
		bool bVSyncForcedOff = false;

		bool IsFrameGenerationActive() const
		{
			return DlssFrameGeneration != EAcDlssFrameGeneration::Off ||
				FsrFrameGeneration != EAcFsrFrameGeneration::Off ||
				XessFrameGeneration != EAcXessFrameGeneration::Off;
		}
	};

	/**
	 * Ask the plugins what this machine supports. Only after engine-loop init completes
	 * (GIsRunning): NGX and Streamline initialise in PostEngineInit, and an earlier call reads
	 * DLSS, Reflex and DLSS-FG as absent (#1642).
	 */
	FAvailability Query();

	/**
	 * DLSS-FG's own account of what reached the display: the presented frame rate and the frames
	 * presented per rendered frame (1 when frame generation is off or unsupported). Through
	 * reflection on the Streamline plugin's library; false when the plugin is absent.
	 */
	bool QueryDlssFrameTiming(float& OutFrameRateHz, int32& OutFramesPresented);

	/** The upscaler that will actually run for a request on this machine (never Auto). */
	EAcUpscaler Resolve(EAcUpscaler Requested, const FAvailability& Availability);

	/** The highest DLSS-FG level this machine offers (Off when unsupported). */
	EAcDlssFrameGeneration HighestDlssFrameGeneration(const FAvailability& Availability);

	/** A DLSS-FG request clamped to what this machine offers. */
	EAcDlssFrameGeneration ResolveDlssFrameGeneration(
		EAcDlssFrameGeneration Requested, const FAvailability& Availability);

	/** An FSR frame interpolation request, Off where it cannot run. */
	EAcFsrFrameGeneration ResolveFsrFrameGeneration(
		EAcFsrFrameGeneration Requested, const FAvailability& Availability);

	/** The highest XeFG level this machine offers (Off when unsupported). */
	EAcXessFrameGeneration HighestXessFrameGeneration(const FAvailability& Availability);

	/** An XeFG request clamped to what this machine offers. */
	EAcXessFrameGeneration ResolveXessFrameGeneration(
		EAcXessFrameGeneration Requested, const FAvailability& Availability);

	/** Interpolated frames per rendered frame for an XeFG level (X2 -> 1 ... X4 -> 3; Off -> 0). */
	int32 XessGeneratedFrames(EAcXessFrameGeneration Level);

	/** The XeSS mode whose resolution fraction is nearest to the requested screen percentage. */
	EXessQualityMode NearestXessQualityMode(float ScreenPercentage);

	/** Resolution fraction of an XeSS mode, in percent (Intel's published ratios). */
	float XessQualityModePercent(EXessQualityMode Mode);

	/** Generated frames per rendered frame for a DLSS-FG level (X2 -> 1 ... X4 -> 3; Off -> 0). */
	int32 DlssGeneratedFrames(EAcDlssFrameGeneration Level);

	/**
	 * Resolve a whole request without touching any plugin: which upscaler and frame-generation
	 * level will run, and what the plugins will force in consequence. The menu uses this on the
	 * draft so the rows say what Apply will do.
	 */
	FResolved ResolveRequest(const FRequest& Request, const FAvailability& Availability);

	/** The FSR mode whose resolution fraction is nearest to the requested screen percentage. */
	EFsrQualityMode NearestFsrQualityMode(float ScreenPercentage);

	/** Resolution fraction of an FSR mode, in percent (the SDK's published ratios). */
	float FsrQualityModePercent(EFsrQualityMode Mode);

	/**
	 * Parse a scalability "PerfIndexValues_*" row ("50 58 67 100") into per-tier percentages.
	 * Returns false (and leaves OutValues untouched) unless at least four finite values parse.
	 */
	bool ParsePerfIndexValues(const FString& Row, TArray<float>& OutValues);

	/**
	 * Screen percentage the overall quality tier (0 Low .. 3 Epic) asks for. Vendor upscalers
	 * read the project's [Mattekar.Upscaler] row of DefaultScalability.ini; TSR reads the
	 * engine's [ScalabilitySettings] row. Falls back to the documented defaults when a row is
	 * missing or malformed, so the menu never lands on a nonsense fraction.
	 */
	float TierResolutionPercent(int32 Tier, bool bVendorUpscaler);

	/** The fallback tables TierResolutionPercent uses; exposed so tests can pin them. */
	const TArray<float>& DefaultVendorTierPercents();
	const TArray<float>& DefaultTsrTierPercents();

	/**
	 * Drive the plugins: exactly one temporal upscaler active (DLSS, FSR, or the engine's TSR),
	 * at most one frame generator active and matching that upscaler, the Reflex mode requested
	 * (or forced on by DLSS-FG) where Reflex is supported, and VSync held off while DLSS-FG
	 * cannot present with it. Idempotent; safe to call on every settings apply. Returns what is
	 * now active.
	 */
	FResolved Apply(const FRequest& Request, const FAvailability& Availability);

	/** Who can hold the frame generators off. */
	enum class EFrameGenerationHolder : uint8
	{
		PortalSpace = 1 << 0,
		CharacterScene = 1 << 1,
	};

	/**
	 * Hold every frame generator off without changing the player's choice, and give it back once no holder is left.
	 * Portal space renders its covered world only a few times a second; a running generator
	 * sees the frames between without depth or motion vectors and switches itself off and on
	 * each time, re-creating its resources (#8607). Apply honours the suspension and records
	 * the choice; resuming switches on what the last Apply chose. The character scene holds a
	 * picture over the frame after a generator has taken its copy of it, so the frames it would
	 * generate show what is under that picture (#10533).
	 */
	void SetFrameGenerationSuspended(EFrameGenerationHolder Holder, bool bHolds);
#if WITH_DEV_AUTOMATION_TESTS
	bool IsFrameGenerationSuspendedForTests();
#endif

	/** FSR frame generation is on, but the plugin reports that it generates no frames (#10107). */
	bool IsFsrFrameGenerationNotRunning();

	/** Player-facing name of a resolved (never Auto) upscaler. */
	FText UpscalerDisplayName(EAcUpscaler Upscaler);

	/** Player-facing name of a DLSS-FG level ("Off", "2x", "3x", "4x"). */
	FText DlssFrameGenerationDisplayName(EAcDlssFrameGeneration Level);

	/** Player-facing name of an FSR frame interpolation level ("Off", "On"). */
	FText FsrFrameGenerationDisplayName(EAcFsrFrameGeneration Level);

	/** Player-facing name of an XeFG level ("Off", "2x", "3x", "4x"). */
	FText XessFrameGenerationDisplayName(EAcXessFrameGeneration Level);

	/** The Upscaler row's values in the order the stepper walks them (Auto, DLSS, FSR, XeSS, TSR). */
	const TArray<EAcUpscaler>& UpscalerStepOrder();
}
