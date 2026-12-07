#include "AcUpscalerPolicy.h"
#include "MattekarSwapchainProviderArbiter.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "DynamicRHI.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcUpscalerPolicyResolveTest,
	"Mattekar.Upscaler.Resolve",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUpscalerPolicyResolveTest::RunTest(const FString&)
{
	using namespace AcUpscalerPolicy;
	FAvailability None;
	FAvailability Both;
	Both.bDlssSupported = Both.bFsrSupported = true;
	FAvailability FsrOnly;
	FsrOnly.bFsrSupported = true;
	FAvailability DlssOnly;
	DlssOnly.bDlssSupported = true;

	// Auto walks DLSS -> FSR -> TSR by support.
	TestEqual(TEXT("Auto, both"), Resolve(EAcUpscaler::Auto, Both), EAcUpscaler::DLSS);
	TestEqual(TEXT("Auto, FSR only"), Resolve(EAcUpscaler::Auto, FsrOnly), EAcUpscaler::FSR);
	TestEqual(TEXT("Auto, none"), Resolve(EAcUpscaler::Auto, None), EAcUpscaler::TSR);
	// An explicit vendor the machine lacks falls back the same way.
	TestEqual(TEXT("DLSS on FSR-only"), Resolve(EAcUpscaler::DLSS, FsrOnly), EAcUpscaler::FSR);
	TestEqual(TEXT("DLSS on none"), Resolve(EAcUpscaler::DLSS, None), EAcUpscaler::TSR);
	// ...through the WHOLE chain: an unavailable FSR still lands on a supported DLSS.
	TestEqual(TEXT("FSR on DLSS-only"), Resolve(EAcUpscaler::FSR, DlssOnly), EAcUpscaler::DLSS);
	TestEqual(TEXT("FSR on none"), Resolve(EAcUpscaler::FSR, None), EAcUpscaler::TSR);
	TestEqual(TEXT("FSR on both"), Resolve(EAcUpscaler::FSR, Both), EAcUpscaler::FSR);
	// An explicit TSR is honoured whatever is installed; a loaded-but-unsupported plugin is
	// treated as absent (support, not presence, decides).
	TestEqual(TEXT("TSR on both"), Resolve(EAcUpscaler::TSR, Both), EAcUpscaler::TSR);
	FAvailability LoadedUnsupported;
	LoadedUnsupported.bDlssPluginLoaded = LoadedUnsupported.bFsrPluginLoaded = true;
	TestEqual(TEXT("loaded but unsupported"),
		Resolve(EAcUpscaler::Auto, LoadedUnsupported), EAcUpscaler::TSR);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcUpscalerPolicyFsrModeTest,
	"Mattekar.Upscaler.NearestFsrQualityMode",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUpscalerPolicyFsrModeTest::RunTest(const FString&)
{
	using namespace AcUpscalerPolicy;
	// The project tier fractions (50 58 67) land on Performance / Balanced / Quality, the
	// slider's 100 on Native AA, and the engine's TSR fractions (50 71 87 100) snap sensibly too.
	TestEqual(TEXT("50 -> Performance"), NearestFsrQualityMode(50.0f), EFsrQualityMode::Performance);
	TestEqual(TEXT("58 -> Balanced"), NearestFsrQualityMode(58.0f), EFsrQualityMode::Balanced);
	TestEqual(TEXT("67 -> Quality"), NearestFsrQualityMode(67.0f), EFsrQualityMode::Quality);
	TestEqual(TEXT("100 -> NativeAA"), NearestFsrQualityMode(100.0f), EFsrQualityMode::NativeAA);
	TestEqual(TEXT("71 -> Quality"), NearestFsrQualityMode(71.0f), EFsrQualityMode::Quality);
	TestEqual(TEXT("87 -> NativeAA"), NearestFsrQualityMode(87.0f), EFsrQualityMode::NativeAA);
	TestEqual(TEXT("33 -> UltraPerformance"), NearestFsrQualityMode(33.0f), EFsrQualityMode::UltraPerformance);
	// The slider floor (25) and garbage both resolve without asserting.
	TestEqual(TEXT("25 -> UltraPerformance"), NearestFsrQualityMode(25.0f), EFsrQualityMode::UltraPerformance);
	TestEqual(TEXT("NaN -> NativeAA"), NearestFsrQualityMode(NAN), EFsrQualityMode::NativeAA);
	TestEqual(TEXT("mode 0 is 100%"), FsrQualityModePercent(EFsrQualityMode::NativeAA), 100.0f);
	TestEqual(TEXT("mode 3 is 50%"), FsrQualityModePercent(EFsrQualityMode::Performance), 50.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcUpscalerPolicyTierTableTest,
	"Mattekar.Upscaler.TierTable",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUpscalerPolicyTierTableTest::RunTest(const FString&)
{
	using namespace AcUpscalerPolicy;
	TArray<float> Values;
	TestTrue(TEXT("quoted row parses"), ParsePerfIndexValues(TEXT("\"50 58 67 100\""), Values));
	TestEqual(TEXT("four values"), Values.Num(), 4);
	TestEqual(TEXT("first"), Values[0], 50.0f);
	TestEqual(TEXT("last"), Values[3], 100.0f);
	TestTrue(TEXT("engine five-value row parses"),
		ParsePerfIndexValues(TEXT("50 71 87 100 100"), Values));
	TestEqual(TEXT("five values"), Values.Num(), 5);
	TArray<float> Untouched = {1.0f};
	TestFalse(TEXT("three values rejected"), ParsePerfIndexValues(TEXT("50 71 87"), Untouched));
	TestFalse(TEXT("non-numeric rejected"), ParsePerfIndexValues(TEXT("50 x 87 100"), Untouched));
	TestFalse(TEXT("zero rejected"), ParsePerfIndexValues(TEXT("0 71 87 100"), Untouched));
	TestFalse(TEXT("over 100 rejected"), ParsePerfIndexValues(TEXT("50 71 87 150"), Untouched));
	TestFalse(TEXT("empty rejected"), ParsePerfIndexValues(TEXT(""), Untouched));
	TestEqual(TEXT("rejection leaves the output alone"), Untouched.Num(), 1);

	// The fallback tables are the documented ones (ADR 0042 / ADR 0041 s7).
	TestEqual(TEXT("vendor defaults"), DefaultVendorTierPercents(), TArray<float>({58.0f, 58.0f, 67.0f, 67.0f}));
	TestEqual(TEXT("TSR defaults"), DefaultTsrTierPercents(), TArray<float>({50.0f, 71.0f, 87.0f, 100.0f}));
	// Live read through GScalabilityIni: the project row is committed in
	// DefaultScalability.ini and the engine row in BaseScalability.ini, so both resolve;
	// out-of-range tiers clamp.
	TestEqual(TEXT("vendor High = Quality"), TierResolutionPercent(2, true), 67.0f);
	TestEqual(TEXT("vendor Low = Balanced"), TierResolutionPercent(0, true), 58.0f);
	TestEqual(TEXT("vendor Epic = Quality"), TierResolutionPercent(3, true), 67.0f);
	TestEqual(TEXT("TSR Low = engine 50"), TierResolutionPercent(0, false), 50.0f);
	TestEqual(TEXT("TSR Epic = native"), TierResolutionPercent(3, false), 100.0f);
	TestEqual(TEXT("TSR High = engine 87"), TierResolutionPercent(2, false), 87.0f);
	TestEqual(TEXT("tier clamps low"), TierResolutionPercent(-4, true), 58.0f);
	TestEqual(TEXT("tier clamps high"), TierResolutionPercent(9, false), 100.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcUpscalerPolicyFrameGenerationTest,
	"Mattekar.Upscaler.FrameGenerationResolve",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUpscalerPolicyFrameGenerationTest::RunTest(const FString&)
{
	using namespace AcUpscalerPolicy;
	// A 40-series style machine: DLSS, Reflex and DLSS-FG with one generated frame, no VSync
	// under frame generation. FSR is also present but its interpolation cannot run here.
	FAvailability Ada;
	Ada.bDlssSupported = Ada.bReflexSupported = Ada.bFsrSupported = true;
	Ada.bDlssFrameGenerationSupported = true;
	Ada.DlssMaxGeneratedFrames = 1;
	Ada.bDlssFrameGenerationVSyncSupported = false;
	// A 50-series style machine generates three frames and can present with VSync.
	FAvailability Blackwell = Ada;
	Blackwell.DlssMaxGeneratedFrames = 3;
	Blackwell.bDlssFrameGenerationVSyncSupported = true;
	// An AMD-style machine in a game process: FSR and its interpolation only.
	FAvailability Radeon;
	Radeon.bFsrSupported = Radeon.bFsrFrameGenerationSupported = true;
	FAvailability None;

	// The highest level is what the driver offers; a stored level above it resolves down,
	// never off (a 4x profile moved to a 40-series machine still generates frames).
	TestEqual(TEXT("Ada highest"), HighestDlssFrameGeneration(Ada), EAcDlssFrameGeneration::X2);
	TestEqual(TEXT("Blackwell highest"), HighestDlssFrameGeneration(Blackwell), EAcDlssFrameGeneration::X4);
	TestEqual(TEXT("none highest"), HighestDlssFrameGeneration(None), EAcDlssFrameGeneration::Off);
	TestEqual(TEXT("4x on Ada -> 2x"),
		ResolveDlssFrameGeneration(EAcDlssFrameGeneration::X4, Ada), EAcDlssFrameGeneration::X2);
	TestEqual(TEXT("3x on Blackwell stays"),
		ResolveDlssFrameGeneration(EAcDlssFrameGeneration::X3, Blackwell), EAcDlssFrameGeneration::X3);
	TestEqual(TEXT("Off stays Off"),
		ResolveDlssFrameGeneration(EAcDlssFrameGeneration::Off, Blackwell), EAcDlssFrameGeneration::Off);
	TestEqual(TEXT("generated frames 4x"), DlssGeneratedFrames(EAcDlssFrameGeneration::X4), 3);
	TestEqual(TEXT("generated frames Off"), DlssGeneratedFrames(EAcDlssFrameGeneration::Off), 0);

	// The generator follows the upscaler that runs. Each vendor's level is kept, so the
	// request carries both and only the matching one is active.
	FRequest Request;
	Request.Upscaler = EAcUpscaler::Auto;
	Request.LowLatency = EAcLowLatencyMode::Off;
	Request.DlssFrameGeneration = EAcDlssFrameGeneration::X4;
	Request.FsrFrameGeneration = EAcFsrFrameGeneration::On;
	Request.bVSync = true;
	FResolved R = ResolveRequest(Request, Ada);
	TestEqual(TEXT("Ada upscaler"), R.Upscaler, EAcUpscaler::DLSS);
	TestEqual(TEXT("Ada DLSS-FG clamped"), R.DlssFrameGeneration, EAcDlssFrameGeneration::X2);
	TestEqual(TEXT("Ada FSR-FG idle"), R.FsrFrameGeneration, EAcFsrFrameGeneration::Off);
	TestTrue(TEXT("Ada FG active"), R.IsFrameGenerationActive());
	// Streamline forces Reflex under DLSS-FG; the player's Off is reported as forced On. A
	// driver without VSync support under DLSS-FG has the player's VSync held off.
	TestEqual(TEXT("Ada Reflex forced"), R.LowLatency, EAcLowLatencyMode::On);
	TestTrue(TEXT("Ada Reflex forced flag"), R.bLowLatencyForcedOn);
	TestTrue(TEXT("Ada VSync forced off"), R.bVSyncForcedOff);
	R = ResolveRequest(Request, Blackwell);
	TestEqual(TEXT("Blackwell 4x"), R.DlssFrameGeneration, EAcDlssFrameGeneration::X4);
	TestFalse(TEXT("Blackwell VSync kept"), R.bVSyncForcedOff);
	// Boost is the player's to keep under frame generation; only Off is overridden.
	Request.LowLatency = EAcLowLatencyMode::Boost;
	R = ResolveRequest(Request, Blackwell);
	TestEqual(TEXT("Boost kept"), R.LowLatency, EAcLowLatencyMode::Boost);
	TestFalse(TEXT("Boost not forced"), R.bLowLatencyForcedOn);
	// Switching the same profile to FSR: the DLSS level goes idle, the FSR level runs, and
	// nothing is forced because Reflex and the VSync limit are DLSS-FG's.
	Request.Upscaler = EAcUpscaler::FSR;
	Request.LowLatency = EAcLowLatencyMode::Off;
	R = ResolveRequest(Request, Radeon);
	TestEqual(TEXT("Radeon upscaler"), R.Upscaler, EAcUpscaler::FSR);
	TestEqual(TEXT("Radeon DLSS-FG idle"), R.DlssFrameGeneration, EAcDlssFrameGeneration::Off);
	TestEqual(TEXT("Radeon FSR-FG on"), R.FsrFrameGeneration, EAcFsrFrameGeneration::On);
	TestFalse(TEXT("Radeon nothing forced"), R.bLowLatencyForcedOn || R.bVSyncForcedOff);
	// FSR on a machine whose interpolation cannot run (the editor process, or no D3D12)
	// resolves to Off, and TSR never generates.
	R = ResolveRequest(Request, Ada);
	TestEqual(TEXT("FSR on Ada, no interpolation"), R.FsrFrameGeneration, EAcFsrFrameGeneration::Off);
	Request.Upscaler = EAcUpscaler::TSR;
	R = ResolveRequest(Request, Blackwell);
	TestFalse(TEXT("TSR never generates"), R.IsFrameGenerationActive());
	// Frame generation Off forces nothing, whatever the machine.
	Request.Upscaler = EAcUpscaler::Auto;
	Request.DlssFrameGeneration = EAcDlssFrameGeneration::Off;
	R = ResolveRequest(Request, Ada);
	TestFalse(TEXT("Off forces nothing"), R.bLowLatencyForcedOn || R.bVSyncForcedOff);
	TestEqual(TEXT("Off keeps latency"), R.LowLatency, EAcLowLatencyMode::Off);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcSwapchainProviderArbiterTest,
	"Mattekar.Upscaler.SwapchainProviderArbiter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSwapchainProviderArbiterTest::RunTest(const FString&)
{
	// ADR 0042 stage 4: the RHI keeps one D3D12 swapchain provider and each vendor's frame
	// generator needs its own, so when both register the player's saved Upscaler decides: FSR
	// keeps FSR's provider, everything else (DLSS, TSR, Auto, garbage) keeps Streamline's, and a
	// developer's FSR swapchain override request wins outright.
	using EOwner = EMattekarSwapchainProviderOwner;
	TestEqual(TEXT("FSR name is the plugin's"),
		FString(FMattekarSwapchainProviderArbiter::FsrProviderName()), FString(TEXT("FSRSwapchainProvider")));
	TestEqual(TEXT("Streamline name is the plugin's"),
		FString(FMattekarSwapchainProviderArbiter::StreamlineProviderName()),
		FString(TEXT("FStreamlineD3D12DXGISwapchainProvider")));
	TestEqual(TEXT("saved FSR -> FSR"),
		FMattekarSwapchainProviderArbiter::ChooseOwner(TEXT("FSR"), false), EOwner::Fsr);
	TestEqual(TEXT("saved fsr, any case"),
		FMattekarSwapchainProviderArbiter::ChooseOwner(TEXT("fsr"), false), EOwner::Fsr);
	TestEqual(TEXT("saved DLSS -> Streamline"),
		FMattekarSwapchainProviderArbiter::ChooseOwner(TEXT("DLSS"), false), EOwner::Streamline);
	TestEqual(TEXT("saved Auto -> Streamline"),
		FMattekarSwapchainProviderArbiter::ChooseOwner(TEXT("Auto"), false), EOwner::Streamline);
	TestEqual(TEXT("saved TSR -> Streamline"),
		FMattekarSwapchainProviderArbiter::ChooseOwner(TEXT("TSR"), false), EOwner::Streamline);
	TestEqual(TEXT("unknown value -> Streamline"),
		FMattekarSwapchainProviderArbiter::ChooseOwner(TEXT("Nonsense"), false), EOwner::Streamline);
	TestEqual(TEXT("override wins over DLSS"),
		FMattekarSwapchainProviderArbiter::ChooseOwner(TEXT("DLSS"), true), EOwner::Fsr);
	TestEqual(TEXT("override wins over Auto"),
		FMattekarSwapchainProviderArbiter::ChooseOwner(TEXT("Auto"), true), EOwner::Fsr);
	// In the editor process only Streamline registers a provider, so nothing is retired there
	// and the session owner is whichever single vendor showed up.
	TestFalse(TEXT("nothing retired in this editor session"),
		FMattekarSwapchainProviderArbiter::IsFsrProviderRetired() &&
		FMattekarSwapchainProviderArbiter::IsStreamlineProviderRetired());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcUpscalerPolicyApplyTest,
	"Mattekar.Upscaler.ApplyIsExclusive",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
	/** Snapshot the cvars the policy writes and put them back when the test ends, so a run
	 *  cannot leave the editor's renderer in a different state than it found it. */
	struct FScopedUpscalerCVars
	{
		struct FSaved { IConsoleVariable* Var; FString Value; EConsoleVariableFlags SetBy; };
		TArray<FSaved> Saved;

		FScopedUpscalerCVars()
		{
			for (const TCHAR* Name : {TEXT("r.NGX.DLSS.Enable"), TEXT("r.FidelityFX.FSR.Enabled"),
				TEXT("r.FidelityFX.FSR.QualityMode"), TEXT("r.Streamline.DLSSG.Enable"),
				TEXT("r.Streamline.DLSSG.FramesToGenerate"), TEXT("r.FidelityFX.FI.Enabled"),
				TEXT("r.VSync"), TEXT("r.ScreenPercentage")})
			{
				if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(Name))
				{
					Saved.Add({Var, Var->GetString(),
						static_cast<EConsoleVariableFlags>(Var->GetFlags() & ECVF_SetByMask)});
				}
			}
		}

		~FScopedUpscalerCVars()
		{
			// Restore in the saved order -- the upscaler enables first, r.ScreenPercentage
			// LAST, because the FSR plugin's synchronous change sink rewrites the screen
			// percentage on every Set of its enable cvar. Skip a cvar whose value AND owner
			// are already back (a same-value Set is not a no-op to that sink). A Set at a
			// LOWER priority than the current one is ignored by the console manager, so write
			// at the current (elevated) priority and then put the original set-by flags
			// back, the way the FSR plugin restores r.ScreenPercentage -- so later
			// scalability/ini writes are not locked out.
			for (const FSaved& Entry : Saved)
			{
				IConsoleVariable* Var = Entry.Var;
				const EConsoleVariableFlags Current =
					static_cast<EConsoleVariableFlags>(Var->GetFlags() & ECVF_SetByMask);
				if (Var->GetString() == Entry.Value && Current == Entry.SetBy)
				{
					continue;
				}
				if (Var->GetString() != Entry.Value)
				{
					Var->Set(*Entry.Value, static_cast<EConsoleVariableFlags>(
						FMath::Max<uint32>(Entry.SetBy, Current)));
				}
				Var->SetFlags(static_cast<EConsoleVariableFlags>(
					(Var->GetFlags() & ECVF_FlagMask) | Entry.SetBy));
			}
		}
	};
}

bool FAcUpscalerPolicyApplyTest::RunTest(const FString&)
{
	using namespace AcUpscalerPolicy;
	FScopedUpscalerCVars RestoreOnExit;
	// Apply must never leave two temporal upscalers enabled, whatever the machine has. With
	// neither vendor supported it must resolve to TSR and switch both plugin cvars off (when
	// the plugins are present at all -- a clone without them has no cvars to check). Both
	// are off at start-up (DefaultEngine.ini pins FSR; DLSS defaults off), so this writes
	// the values the cvars already hold and flips no plugin state.
	FAvailability None;
	FRequest Request;
	Request.Upscaler = EAcUpscaler::Auto;
	Request.LowLatency = EAcLowLatencyMode::Off;
	Request.ScreenPercentage = 100.0f;
	TestEqual(TEXT("no vendor -> TSR"), Apply(Request, None).Upscaler, EAcUpscaler::TSR);
	IConsoleVariable* Dlss = IConsoleManager::Get().FindConsoleVariable(TEXT("r.NGX.DLSS.Enable"));
	IConsoleVariable* Fsr = IConsoleManager::Get().FindConsoleVariable(TEXT("r.FidelityFX.FSR.Enabled"));
	IConsoleVariable* Dlssg = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Streamline.DLSSG.Enable"));
	IConsoleVariable* Fi = IConsoleManager::Get().FindConsoleVariable(TEXT("r.FidelityFX.FI.Enabled"));
	if (Dlssg != nullptr)
	{
		TestEqual(TEXT("DLSS-FG off under TSR"), Dlssg->GetInt(), 0);
	}
	if (Fi != nullptr)
	{
		TestEqual(TEXT("FSR-FG off under TSR"), Fi->GetInt(), 0);
	}
	if (Dlss != nullptr)
	{
		TestEqual(TEXT("DLSS off under TSR"), Dlss->GetInt(), 0);
	}
	if (Fsr != nullptr)
	{
		TestEqual(TEXT("FSR off under TSR"), Fsr->GetInt(), 0);
		// The value was already 0 (the start-up pin), so the policy must NOT have written it:
		// a same-value Set at a higher priority still fires the FSR plugin's change sink,
		// which then restores an r.ScreenPercentage it never captured (0) over the tier's
		// scale. The set-by owner therefore stays whatever it was before the apply.
		TestNotEqual(TEXT("no same-value write to the FSR cvar"),
			static_cast<uint32>(Fsr->GetFlags() & ECVF_SetByMask),
			static_cast<uint32>(ECVF_SetByGameOverride));
	}
	if (Dlss != nullptr)
	{
		// With DLSS marked supported the policy enables DLSS and leaves FSR off; TSR again
		// restores the quiet state. The exclusivity is exercised on DLSS rather than FSR on
		// purpose: the FSR plugin saves r.ScreenPercentage on the frame it sees itself enabled
		// and restores it on the frame it sees itself disabled, so an on-then-off within one
		// tick (which a test is, and a settings apply never is) makes it restore a value it
		// never captured. The FSR mode selection is covered by NearestFsrQualityMode above;
		// the live FSR path is verified in PIE (see the PR).
		FAvailability DlssOnly;
		DlssOnly.bDlssPluginLoaded = DlssOnly.bDlssSupported = true;
		Request.ScreenPercentage = 67.0f;
		TestEqual(TEXT("DLSS resolves"), Apply(Request, DlssOnly).Upscaler, EAcUpscaler::DLSS);
		TestEqual(TEXT("DLSS on"), Dlss->GetInt(), 1);
		TestEqual(TEXT("DLSS write is at the policy priority"),
			static_cast<uint32>(Dlss->GetFlags() & ECVF_SetByMask),
			static_cast<uint32>(ECVF_SetByGameOverride));
		if (Fsr != nullptr)
		{
			TestEqual(TEXT("FSR still off"), Fsr->GetInt(), 0);
		}
		if (Dlssg != nullptr)
		{
			// DLSS-FG under DLSS with a driver that generates one frame and cannot present
			// with VSync: the generator cvars follow the level, and r.VSync is held off at the
			// policy priority while the player's setting says on...
			IConsoleVariable* Frames = IConsoleManager::Get().FindConsoleVariable(
				TEXT("r.Streamline.DLSSG.FramesToGenerate"));
			IConsoleVariable* VSync = IConsoleManager::Get().FindConsoleVariable(TEXT("r.VSync"));
			FAvailability DlssFg = DlssOnly;
			DlssFg.bDlssFrameGenerationPluginLoaded = DlssFg.bDlssFrameGenerationSupported = true;
			DlssFg.DlssMaxGeneratedFrames = 1;
			Request.DlssFrameGeneration = EAcDlssFrameGeneration::X4;
			Request.bVSync = true;
			// Who owned r.VSync before the hold: the hand-back returns to it or to the game
			// setting, whichever is higher (the editor pins r.VSync=0 at SystemSettingsIni via
			// [SystemSettingsEditor], which outranks the game setting; a packaged game does not).
			const uint32 PreHoldSetBy = VSync != nullptr ? static_cast<uint32>(VSync->GetFlags() & ECVF_SetByMask) : 0;
			const int32 PreHoldValue = VSync != nullptr ? VSync->GetInt() : 0;
			const FResolved WithFg = Apply(Request, DlssFg);
			TestEqual(TEXT("DLSS-FG level clamped"), WithFg.DlssFrameGeneration, EAcDlssFrameGeneration::X2);
			TestEqual(TEXT("DLSS-FG on"), Dlssg->GetInt(), 1);
			if (Frames != nullptr)
			{
				TestEqual(TEXT("one generated frame"), Frames->GetInt(), 1);
			}
			if (VSync != nullptr)
			{
				TestTrue(TEXT("VSync forced off"), WithFg.bVSyncForcedOff);
				TestEqual(TEXT("r.VSync held off"), VSync->GetInt(), 0);
				TestEqual(TEXT("r.VSync owned by the policy"),
					static_cast<uint32>(VSync->GetFlags() & ECVF_SetByMask),
					static_cast<uint32>(ECVF_SetByGameOverride));
			}
			// ...and handed back as soon as frame generation stops, with the player's value at
			// the engine's game-setting priority -- otherwise the VSync row would be locked out
			// for the rest of the session. Whatever outranked the game setting before the hold
			// outranks it again.
			Request.DlssFrameGeneration = EAcDlssFrameGeneration::Off;
			Apply(Request, DlssFg);
			TestEqual(TEXT("DLSS-FG off again"), Dlssg->GetInt(), 0);
			if (VSync != nullptr)
			{
				const bool bGameSettingOwns = PreHoldSetBy <= static_cast<uint32>(ECVF_SetByGameSetting);
				TestEqual(TEXT("r.VSync restored"), VSync->GetInt(), bGameSettingOwns ? 1 : PreHoldValue);
				TestEqual(TEXT("r.VSync owner handed back"),
					static_cast<uint32>(VSync->GetFlags() & ECVF_SetByMask),
					FMath::Max(PreHoldSetBy, static_cast<uint32>(ECVF_SetByGameSetting)));
				// The hand-back leaves no policy entry in the history: unsetting the game
				// setting falls below it rather than bringing the GameOverride owner back.
				VSync->Unset(ECVF_SetByGameSetting);
				TestTrue(TEXT("no stale GameOverride entry after the hand-back"),
					static_cast<uint32>(VSync->GetFlags() & ECVF_SetByMask) <
						static_cast<uint32>(ECVF_SetByGameOverride));
			}
		}
		Request.Upscaler = EAcUpscaler::TSR;
		Request.ScreenPercentage = 100.0f;
		Request.bVSync = false;
		Apply(Request, DlssOnly);
		TestEqual(TEXT("DLSS off again"), Dlss->GetInt(), 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcUpscalerPolicyEditorFrameGenerationTest,
	"Mattekar.Upscaler.EditorHasNoFrameGeneration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUpscalerPolicyEditorFrameGenerationTest::RunTest(const FString&)
{
	// Frame generation is a game-process feature for both vendors: switching DLSS-FG on under
	// an in-viewport PIE session crashed the editor (ADR 0042 stage 3), and FSR gates its
	// interpolation on !GIsEditor itself. The editor's availability therefore offers neither,
	// whatever the GPU, so the Frame Generation row reads "Not available in the editor".
	TestTrue(TEXT("running in the editor process"), GIsEditor);
	const AcUpscalerPolicy::FAvailability Availability = AcUpscalerPolicy::Query();
	TestFalse(TEXT("no DLSS-FG in the editor"), Availability.bDlssFrameGenerationSupported);
	TestEqual(TEXT("no generated frames in the editor"), Availability.DlssMaxGeneratedFrames, 0);
	TestFalse(TEXT("no FSR-FG in the editor"), Availability.bFsrFrameGenerationSupported);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcUpscalerPolicyStartupStateTest,
	"Mattekar.Upscaler.StartupState",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUpscalerPolicyStartupStateTest::RunTest(const FString&)
{
	// The start-up state the vendor plugins actually read, before the policy runs (ADR 0042
	// stages 1-4). Read through the engine's merged config and the plugins' own settings
	// objects, not the ini text, so a renamed plugin property -- which would silently void
	// the pin -- fails here instead of passing.
	//
	// The FSR plugin ships its upscaler and frame interpolation ON, and its settings-class
	// mirror does not reach the cvar in the editor, so [SystemSettings] pins both off until
	// the policy owns them (without the pin FSR owned r.ScreenPercentage in the editor). Its
	// swapchain override stays off: a start-up-only choice the arbiter's provider slot owns.
	for (const TCHAR* Key : {TEXT("r.FidelityFX.FSR.Enabled"), TEXT("r.FidelityFX.FI.Enabled"),
		TEXT("r.FidelityFX.FI.OverrideSwapChainDX12")})
	{
		FString Value;
		TestTrue(FString::Printf(TEXT("%s pinned at start-up"), Key),
			GConfig->GetString(TEXT("SystemSettings"), Key, Value, GEngineIni));
		TestEqual(FString::Printf(TEXT("%s start-up value"), Key), Value, FString(TEXT("0")));
	}
	// Streamline's settings class can resolve on Null RHI. The enabled D3D12 path registers
	// the DLSS-FG feature cvar, which must stay enabled so support can be queried after startup.
	if (GDynamicRHI && RHIGetInterfaceType() == ERHIInterfaceType::D3D12 &&
		FindObject<UClass>(nullptr, TEXT("/Script/StreamlineRHI.StreamlineSettings")))
	{
		const IConsoleVariable* LoadDlssg =
			IConsoleManager::Get().FindConsoleVariable(TEXT("r.Streamline.Load.DLSSG"));
		if (TestNotNull(TEXT("r.Streamline.Load.DLSSG exists"), LoadDlssg))
		{
			TestNotEqual(TEXT("DLSS-FG feature loads"), LoadDlssg->GetInt(), 0);
		}
	}

	struct FPin { const TCHAR* ClassPath; const TCHAR* Property; bool bExpected; };
	const FPin Pins[] = {
		// NGX and Streamline initialise on D3D12 so support can be queried and Reflex set;
		// the D3D11 and Vulkan RHIs the client never uses stay off.
		{TEXT("/Script/DLSS.DLSSSettings"), TEXT("bEnableDLSSD3D12"), true},
		{TEXT("/Script/DLSS.DLSSSettings"), TEXT("bEnableDLSSD3D11"), false},
		{TEXT("/Script/DLSS.DLSSSettings"), TEXT("bEnableDLSSVulkan"), false},
		{TEXT("/Script/DLSS.DLSSSettings"), TEXT("bEnableDLSSInEditorViewports"), false},
		{TEXT("/Script/DLSS.DLSSSettings"), TEXT("bEnableDLSSInPlayInEditorViewports"), true},
		{TEXT("/Script/DLSS.DLSSSettings"), TEXT("bShowDLSSSDebugOnScreenMessages"), false},
		{TEXT("/Script/StreamlineRHI.StreamlineSettings"), TEXT("bEnableStreamlineD3D12"), true},
		{TEXT("/Script/StreamlineRHI.StreamlineSettings"), TEXT("bEnableStreamlineD3D11"), false},
		{TEXT("/Script/StreamlineRHI.StreamlineSettings"), TEXT("bLoadDebugOverlay"), false},
		// DLSS-FG under an in-viewport PIE session crashed the editor.
		{TEXT("/Script/StreamlineRHI.StreamlineSettings"),
			TEXT("bEnableDLSSFGInPlayInEditorViewports"), false},
		// A shipped client does not contact NVIDIA for model updates on its own.
		{TEXT("/Script/DLSS.DLSSSettings"), TEXT("bAllowOTAUpdate"), false},
		{TEXT("/Script/StreamlineRHI.StreamlineSettings"), TEXT("bAllowOTAUpdate"), false},
		// The settings-class mirrors of the FSR cvar pins, so Project Settings agrees.
		{TEXT("/Script/FFXFSRSettings.FFXFSRSettings"), TEXT("bFrameGenEnabled"), false},
		{TEXT("/Script/FFXFSRSettings.FFXFSRSettings"), TEXT("bD3D12AsyncPresent"), false},
		{TEXT("/Script/FFXFSRSettings.FFXFSRSettings"), TEXT("bEnabledInEditorViewport"), false},
	};
	for (const FPin& Pin : Pins)
	{
		const UClass* Class = FindObject<UClass>(nullptr, Pin.ClassPath);
		if (Class == nullptr)
		{
			// The NVIDIA plugins are Optional (a clone without the package still runs); FSR is
			// vendored and always present, so its settings class must resolve.
			TestFalse(FString::Printf(TEXT("%s resolves"), Pin.ClassPath),
				FString(Pin.ClassPath).StartsWith(TEXT("/Script/FFX")));
			continue;
		}
		const FBoolProperty* Property =
			CastField<FBoolProperty>(Class->FindPropertyByName(Pin.Property));
		if (!TestNotNull(FString::Printf(TEXT("%s.%s exists"), Pin.ClassPath, Pin.Property),
			Property))
		{
			continue;
		}
		TestEqual(FString::Printf(TEXT("%s.%s"), Pin.ClassPath, Pin.Property),
			Property->GetPropertyValue_InContainer(Class->GetDefaultObject()), Pin.bExpected);
	}

	// #1643: DLSS Performance mode runs Preset K, not the runtime's heavier Preset M default.
	if (const UClass* Dlss = FindObject<UClass>(nullptr, TEXT("/Script/DLSS.DLSSSettings")))
	{
		const FEnumProperty* Preset =
			CastField<FEnumProperty>(Dlss->FindPropertyByName(TEXT("DLSSPerformancePreset")));
		if (TestNotNull(TEXT("DLSSPerformancePreset exists"), Preset))
		{
			const int64 Value = Preset->GetUnderlyingProperty()->GetSignedIntPropertyValue(
				Preset->ContainerPtrToValuePtr<void>(Dlss->GetDefaultObject()));
			TestEqual(TEXT("DLSS Performance preset"),
				Preset->GetEnum()->GetNameStringByValue(Value), FString(TEXT("K")));
		}
	}
	return true;
}

#endif
