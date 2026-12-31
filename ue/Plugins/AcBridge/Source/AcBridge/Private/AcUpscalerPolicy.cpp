#include "AcUpscalerPolicy.h"

#include "AcBridgeLog.h"
#include "MattekarIntelXe.h"
#include "MattekarSwapchainProviderArbiter.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ConfigCacheIni.h"
#include "RHI.h"
#include "UObject/Class.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"

namespace
{
	// Console variables the policy drives. Names are the plugins' own (DLSS, Streamline, FSR --
	// pinned versions in tools/vendored-binaries.json); FindConsoleVariable returning null
	// means that plugin is not present.
	const TCHAR* const CVarDlssEnable = TEXT("r.NGX.DLSS.Enable");
	const TCHAR* const CVarFsrEnabled = TEXT("r.FidelityFX.FSR.Enabled");
	const TCHAR* const CVarFsrQualityMode = TEXT("r.FidelityFX.FSR.QualityMode");
	// DLSS-FG: 0 off, 1 always on (the Auto and Dynamic modes are not offered -- the player
	// picks a level and gets it), plus the generated-frame count the level names.
	const TCHAR* const CVarDlssgEnable = TEXT("r.Streamline.DLSSG.Enable");
	const TCHAR* const CVarDlssgFramesToGenerate = TEXT("r.Streamline.DLSSG.FramesToGenerate");
	// FSR frame interpolation's runtime switch (its swapchain override is a start-up decision
	// left pinned off in DefaultEngine.ini; interpolation runs through the RHI present path).
	const TCHAR* const CVarFsrFiEnabled = TEXT("r.FidelityFX.FI.Enabled");
	const TCHAR* const CVarFsrFiNotRunning = TEXT("r.FidelityFX.FI.NotRunning");
	const TCHAR* const CVarVSync = TEXT("r.VSync");
	// Intel XeSS plugin (#7892). Each feature's read-only "Supported" cvar says whether its module
	// initialised on this GPU and RHI; "Enabled" is its runtime switch.
	const TCHAR* const CVarXessEnabled = TEXT("r.XeSS.Enabled");
	const TCHAR* const CVarXessSupported = TEXT("r.XeSS.Supported");
	const TCHAR* const CVarXessQuality = TEXT("r.XeSS.Quality");
	const TCHAR* const CVarXellEnabled = TEXT("r.XeLL.Enabled");
	const TCHAR* const CVarXellSupported = TEXT("r.XeLL.Supported");
	const TCHAR* const CVarXefgEnabled = TEXT("r.XeFG.Enabled");
	const TCHAR* const CVarXefgSupported = TEXT("r.XeFG.Supported");
	const TCHAR* const CVarXefgMaxFrames = TEXT("r.XeFG.MaxInterpolatedFrames");
	const TCHAR* const CVarXefgMaxFramesSupported = TEXT("r.XeFG.MaxInterpolatedFramesSupported");

	// Blueprint libraries reached by reflection. Absent plugin -> class does not resolve.
	const TCHAR* const DlssLibraryPath = TEXT("/Script/DLSSBlueprint.DLSSLibrary");
	const TCHAR* const ReflexLibraryPath =
		TEXT("/Script/StreamlineReflexBlueprint.StreamlineLibraryReflex");
	const TCHAR* const DlssgLibraryPath =
		TEXT("/Script/StreamlineDLSSGBlueprint.StreamlineLibraryDLSSG");
	// Their functions, by the name each library declares (<Library>Function<Name> belongs to
	// <Library>LibraryPath). A renamed function resolves to null and reads as unsupported.
	const TCHAR* const DlssFunctionIsSupported = TEXT("IsDLSSSupported");
	const TCHAR* const ReflexFunctionIsSupported = TEXT("IsReflexSupported");
	const TCHAR* const ReflexFunctionSetMode = TEXT("SetReflexMode");
	const TCHAR* const DlssgFunctionIsSupported = TEXT("IsDLSSGSupported");
	const TCHAR* const DlssgFunctionIsModeSupported = TEXT("IsDLSSGModeSupported");
	const TCHAR* const DlssgFunctionIsVSyncSupported = TEXT("GetDLSSGIsVsyncSupportAvailable");
	const TCHAR* const DlssgFunctionFrameTiming = TEXT("GetDLSSGFrameTiming");

	// EStreamlineDLSSGMode as the Streamline plugin declares it (the values are not ordinal).
	constexpr uint8 StreamlineDlssgMode2X = 17;
	constexpr uint8 StreamlineDlssgMode3X = 23;
	constexpr uint8 StreamlineDlssgMode4X = 31;

	// Project row in DefaultScalability.ini (ADR 0042): the fraction per overall tier when a
	// vendor upscaler reconstructs. Low and Medium = Balanced, High and Epic = Quality (native
	// AA is the Resolution Scale slider at 100). The engine's own row serves TSR.
	const TCHAR* const VendorTierSection = TEXT("Mattekar.Upscaler");
	const TCHAR* const EngineTierSection = TEXT("ScalabilitySettings");
	const TCHAR* const TierKey = TEXT("PerfIndexValues_ResolutionQuality");

	// EStreamlineReflexMode as the Streamline plugin declares it (Boost is 3, not 2).
	constexpr uint8 StreamlineReflexModeOff = 0;
	constexpr uint8 StreamlineReflexModeEnabled = 1;
	constexpr uint8 StreamlineReflexModeBoost = 3;

	uint8 ToReflexMode(EAcLowLatencyMode Latency)
	{
		switch (Latency)
		{
		case EAcLowLatencyMode::On: return StreamlineReflexModeEnabled;
		case EAcLowLatencyMode::Boost: return StreamlineReflexModeBoost;
		default: return StreamlineReflexModeOff;
		}
	}

	/** A plugin's read-only boolean or integer cvar; false (or 0) when the plugin is absent. */
	int32 ReadCVarInt(const TCHAR* Name)
	{
		const IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(Name);
		return Var ? Var->GetInt() : 0;
	}

	bool HasCVar(const TCHAR* Name)
	{
		return IConsoleManager::Get().FindConsoleVariable(Name) != nullptr;
	}

	UClass* FindLibraryClass(const TCHAR* Path)
	{
		return FindObject<UClass>(nullptr, Path);
	}

	/** Write the single non-return parameter of a reflected function when it is an enum or byte. */
	bool SetByteArgument(UFunction* Function, void* Params, uint8 Value)
	{
		for (TFieldIterator<FProperty> It(Function); It; ++It)
		{
			if (!It->HasAnyPropertyFlags(CPF_Parm) || It->HasAnyPropertyFlags(CPF_ReturnParm))
			{
				continue;
			}
			void* Address = It->ContainerPtrToValuePtr<void>(Params);
			if (const FEnumProperty* Enum = CastField<FEnumProperty>(*It))
			{
				Enum->GetUnderlyingProperty()->SetIntPropertyValue(Address, static_cast<int64>(Value));
				return true;
			}
			if (const FByteProperty* Byte = CastField<FByteProperty>(*It))
			{
				Byte->SetPropertyValue(Address, Value);
				return true;
			}
			return false;
		}
		return false;
	}

	/**
	 * Invoke a static BlueprintCallable `bool F()` or `bool F(EnumOrByte)` on a library class
	 * through reflection. Pass an argument only for the one-parameter form.
	 */
	bool CallStaticBool(UClass* Class, const TCHAR* FunctionName, bool& bOut,
		TOptional<uint8> Argument = TOptional<uint8>())
	{
		if (Class == nullptr)
		{
			return false;
		}
		UFunction* Function = Class->FindFunctionByName(FunctionName);
		if (Function == nullptr || Function->GetReturnProperty() == nullptr)
		{
			return false;
		}
		const FBoolProperty* Return = CastField<FBoolProperty>(Function->GetReturnProperty());
		if (Return == nullptr)
		{
			return false;
		}
		FStructOnScope Params(Function);
		if (Argument.IsSet() &&
			!SetByteArgument(Function, Params.GetStructMemory(), Argument.GetValue()))
		{
			return false;
		}
		Class->GetDefaultObject()->ProcessEvent(Function, Params.GetStructMemory());
		bOut = Return->GetPropertyValue_InContainer(Params.GetStructMemory());
		return true;
	}

	/** Invoke a static BlueprintCallable `void F(EnumOrByte)` through reflection. */
	bool CallStaticWithByteArgument(UClass* Class, const TCHAR* FunctionName, uint8 Value)
	{
		if (Class == nullptr)
		{
			return false;
		}
		UFunction* Function = Class->FindFunctionByName(FunctionName);
		if (Function == nullptr)
		{
			return false;
		}
		FStructOnScope Params(Function);
		if (!SetByteArgument(Function, Params.GetStructMemory(), Value))
		{
			return false;
		}
		Class->GetDefaultObject()->ProcessEvent(Function, Params.GetStructMemory());
		return true;
	}

	// The policy is the runtime owner of these cvars. It writes at SetByGameOverride: above
	// the SetBySystemSettingsIni priority of DefaultEngine.ini, which pins both vendor
	// upscalers and FSR frame interpolation off as the START-UP state (the console manager
	// silently drops any Set at a lower priority than the current one, so a SetByGameSetting
	// write would lose to that pin), and EXACTLY the priority the FSR plugin uses to switch
	// itself off when it cannot initialise (FFXFSRViewExtension) -- an equal-priority Set is
	// honoured, so the plugin's own failure path still works under this policy.
	// ConsoleVariables.ini, the command line, SetByCode and the console all still outrank it
	// for developer overrides.
	constexpr EConsoleVariableFlags PolicyPriority = ECVF_SetByGameOverride;

	// Write ONLY when the value actually changes. A same-value Set at a higher priority is
	// not a no-op to the plugins: the FSR plugin's change sink treats any Set of
	// r.FidelityFX.FSR.Enabled as an enable/disable edge, and on a "disable" it restores an
	// r.ScreenPercentage it captured on the "enable" frame -- which never happened, so it
	// writes 0 (engine default) over the tier's scale at SetByCode. Observed live: the
	// start-up pin (0, SystemSettingsIni) re-set to 0 at GameOverride wiped a Scalability 100.
	void SetCVarInt(const TCHAR* Name, int32 Value)
	{
		if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(Name))
		{
			if (Var->GetInt() != Value)
			{
				Var->Set(Value, PolicyPriority);
			}
		}
	}

	// r.VSync is normally the engine's: UGameUserSettings writes it at SetByGameSetting on
	// every apply. While DLSS-FG runs on a driver that cannot present with VSync the policy
	// takes the cvar over at its own priority (so the engine's lower-priority writes are
	// dropped and cannot turn VSync back on underneath frame generation), and when frame
	// generation stops it HANDS THE OWNER BACK: the policy's GameOverride entry is unset (so
	// the cvar falls back to whoever owned it before the hold) and the player's value goes in
	// at SetByGameSetting, so later engine applies are honoured again.
	// Without that hand-back the GameOverride owner would lock the VSync row out for the rest
	// of the session. (Lowering only the set-by bits would leave the GameOverride history
	// entry behind, and any later Unset would bring the policy's value back.)
	bool bPolicyHoldsVSync = false;

	void HoldVSyncOff()
	{
		if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(CVarVSync))
		{
			if (Var->GetInt() != 0 || !bPolicyHoldsVSync)
			{
				Var->Set(0, PolicyPriority);
			}
			bPolicyHoldsVSync = true;
		}
	}

	void ReleaseVSync(bool bPlayerValue)
	{
		if (!bPolicyHoldsVSync)
		{
			return;
		}
		bPolicyHoldsVSync = false;
		if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(CVarVSync))
		{
			Var->Unset(PolicyPriority);
			Var->Set(bPlayerValue ? 1 : 0, ECVF_SetByGameSetting);
		}
	}

	bool ReadTierRow(const TCHAR* Section, TArray<float>& OutValues)
	{
		FString Row;
		if (GConfig == nullptr || !GConfig->GetString(Section, TierKey, Row, GScalabilityIni))
		{
			return false;
		}
		return AcUpscalerPolicy::ParsePerfIndexValues(Row, OutValues);
	}

	/** Highest DLSS-FG generated-frame count the driver reports, through the plugin's mode query. */
	int32 QueryDlssMaxGeneratedFrames(UClass* Dlssg)
	{
		const TPair<uint8, int32> Modes[] = {
			{StreamlineDlssgMode4X, 3}, {StreamlineDlssgMode3X, 2}, {StreamlineDlssgMode2X, 1}};
		for (const TPair<uint8, int32>& Mode : Modes)
		{
			bool bSupported = false;
			if (CallStaticBool(Dlssg, DlssgFunctionIsModeSupported, bSupported, Mode.Key) &&
				bSupported)
			{
				return Mode.Value;
			}
		}
		return 0;
	}
}

// The frame generators the last Apply chose, and the callers that hold them off for now
// (AcUpscalerPolicy::SetFrameGenerationSuspended). Zero frames means that generator is off.
namespace
{
struct FFrameGenerators
{
	int32 DlssFrames = 0;
	bool bFsr = false;
	int32 XessFrames = 0;
};
}
static FFrameGenerators ChosenFrameGenerators;
static uint8 FrameGenerationHolders = 0;

static void DisableFrameGenerators(const FFrameGenerators& Keep)
{
	if (Keep.DlssFrames == 0)
	{
		SetCVarInt(CVarDlssgEnable, 0);
	}
	if (!Keep.bFsr)
	{
		SetCVarInt(CVarFsrFiEnabled, 0);
	}
	if (Keep.XessFrames == 0)
	{
		SetCVarInt(CVarXefgEnabled, 0);
	}
}

static void EnableFrameGenerators(const FFrameGenerators& Generators)
{
	if (Generators.DlssFrames > 0)
	{
		SetCVarInt(CVarDlssgFramesToGenerate, Generators.DlssFrames);
		SetCVarInt(CVarDlssgEnable, 1);
	}
	if (Generators.bFsr)
	{
		SetCVarInt(CVarFsrFiEnabled, 1);
	}
	if (Generators.XessFrames > 0)
	{
		SetCVarInt(CVarXefgMaxFrames, Generators.XessFrames);
		SetCVarInt(CVarXefgEnabled, 1);
	}
}

namespace AcUpscalerPolicy
{
	FAvailability Query()
	{
		ensureMsgf(GIsRunning,
			TEXT("AcUpscalerPolicy::Query before engine-loop init: the NVIDIA plugins are not up yet"));
		FAvailability A;
		A.bDlssPluginLoaded = IConsoleManager::Get().FindConsoleVariable(CVarDlssEnable) != nullptr;
		if (A.bDlssPluginLoaded)
		{
			bool bSupported = false;
			A.bDlssSupported = CallStaticBool(FindLibraryClass(DlssLibraryPath),
				DlssFunctionIsSupported, bSupported) && bSupported;
		}
		A.bFsrPluginLoaded = IConsoleManager::Get().FindConsoleVariable(CVarFsrEnabled) != nullptr;
		// The FSR plugin's only backend is D3D12; FSR 3 runs on any D3D12 GPU, FSR 4 on RDNA 3/4.
		const bool bD3D12 = GDynamicRHI != nullptr &&
			RHIGetInterfaceType() == ERHIInterfaceType::D3D12;
		A.bFsrSupported = A.bFsrPluginLoaded && bD3D12;
		UClass* Reflex = FindLibraryClass(ReflexLibraryPath);
		A.bReflexPluginLoaded = Reflex != nullptr;
		if (A.bReflexPluginLoaded)
		{
			bool bSupported = false;
			A.bReflexSupported = CallStaticBool(Reflex, ReflexFunctionIsSupported, bSupported)
				&& bSupported;
		}
		// Frame generation is a GAME-PROCESS feature for both vendors. Streamline can hook a
		// swapchain in the editor only for the floating-window PIE mode and warns for every
		// other mode; enabling DLSS-FG under an in-viewport PIE session crashed the editor
		// (a dangling scene view extension in the editor viewport's GatherActiveExtensions,
		// observed live on 8.7.2, the package pinned at the time). The FSR plugin gates its interpolation on !GIsEditor
		// itself. So the editor reports neither generator as supported and the row reads
		// "Not available in the editor"; a -game or packaged client runs both.
		UClass* Dlssg = FindLibraryClass(DlssgLibraryPath);
		A.bDlssFrameGenerationPluginLoaded = Dlssg != nullptr;
		if (A.bDlssFrameGenerationPluginLoaded && !GIsEditor)
		{
			bool bSupported = false;
			A.bDlssFrameGenerationSupported =
				CallStaticBool(Dlssg, DlssgFunctionIsSupported, bSupported) && bSupported;
			if (A.bDlssFrameGenerationSupported)
			{
				A.DlssMaxGeneratedFrames = QueryDlssMaxGeneratedFrames(Dlssg);
				A.bDlssFrameGenerationSupported = A.DlssMaxGeneratedFrames > 0;
				bool bVSync = false;
				A.bDlssFrameGenerationVSyncSupported = CallStaticBool(Dlssg,
					DlssgFunctionIsVSyncSupported, bVSync) && bVSync;
			}
		}
		A.bFsrFrameGenerationPluginLoaded =
			IConsoleManager::Get().FindConsoleVariable(CVarFsrFiEnabled) != nullptr;
		A.bFsrFrameGenerationSupported = A.bFsrFrameGenerationPluginLoaded && bD3D12 && !GIsEditor;
		// One vendor swapchain provider per session (ADR 0042 stage 4): DLSS-FG presents through
		// Streamline's proxy and FSR interpolation through the presenter FSR's provider creates, so
		// the generator whose provider the arbiter retired at start-up cannot run until a restart.
		if (FMattekarSwapchainProviderArbiter::IsStreamlineProviderRetired() &&
			A.bDlssFrameGenerationSupported)
		{
			A.bDlssFrameGenerationSupported = false;
			A.DlssMaxGeneratedFrames = 0;
			// A developer's FSR swapchain override keeps FSR's provider whatever is saved, so a
			// restart would not help; the saved Upscaler being FSR is one restart away.
			if (FMattekarSwapchainProviderArbiter::IsStreamlineRetiredByFsrOverride())
			{
				A.bDlssFrameGenerationBlockedByFsrOverride = true;
			}
			else
			{
				A.bDlssFrameGenerationNeedsRestart = true;
			}
		}
		if (FMattekarSwapchainProviderArbiter::IsFsrProviderRetired() && A.bFsrFrameGenerationSupported)
		{
			A.bFsrFrameGenerationSupported = false;
			A.bFsrFrameGenerationNeedsRestart = true;
		}
		// Intel XeSS (#7892). Super Resolution initialises on any GPU with DP4a in D3D11/12 and runs
		// in PIE; XeLL and XeFG are D3D12 game-process features the plugin itself never initialises in
		// the editor, and the start-up gate (MattekarIntelXe) keeps them unloaded unless the test
		// switch is on and the GPU is Intel or the player saved XeSS.
		A.bXessPluginLoaded = HasCVar(CVarXessEnabled);
		A.bXessSupported = A.bXessPluginLoaded && ReadCVarInt(CVarXessSupported) != 0;
		const bool bIntel = GDynamicRHI && !GUsingNullRHI && IsRHIDeviceIntel();
		A.bXessPreferredByAuto = A.bXessSupported && bIntel && MattekarIntelXe::AreTestFeaturesEnabled();
		A.bXellPluginLoaded = HasCVar(CVarXellEnabled);
		A.bXellSupported = A.bXellPluginLoaded && !GIsEditor && ReadCVarInt(CVarXellSupported) != 0;
		A.bXessFrameGenerationPluginLoaded = HasCVar(CVarXefgEnabled);
		if (A.bXessFrameGenerationPluginLoaded && !GIsEditor && ReadCVarInt(CVarXefgSupported) != 0)
		{
			A.XessMaxGeneratedFrames = FMath::Clamp(ReadCVarInt(CVarXefgMaxFramesSupported), 0, 3);
			A.bXessFrameGenerationSupported = A.XessMaxGeneratedFrames > 0;
			if (A.bXessFrameGenerationSupported && FMattekarSwapchainProviderArbiter::IsXeFGProviderRetired())
			{
				A.bXessFrameGenerationSupported = false;
				A.XessMaxGeneratedFrames = 0;
				A.bXessFrameGenerationNeedsRestart = true;
			}
		}
		else if (A.bXessFrameGenerationPluginLoaded && bD3D12 && !GIsEditor &&
			MattekarIntelXe::IsFrameGenerationDeferredToRestart())
		{
			// The start-up gate kept XeFG unloaded because XeSS was not the saved upscaler then; it loads
			// once the game restarts with XeSS saved (on D3D12, the only RHI XeFG supports), so this is not
			// the GPU refusing it.
			A.bXessFrameGenerationNeedsRestart = true;
		}
		return A;
	}

	bool QueryDlssFrameTiming(float& OutFrameRateHz, int32& OutFramesPresented)
	{
		UClass* Dlssg = FindLibraryClass(DlssgLibraryPath);
		UFunction* Function = Dlssg != nullptr
			? Dlssg->FindFunctionByName(DlssgFunctionFrameTiming) : nullptr;
		if (Function == nullptr)
		{
			return false;
		}
		const FFloatProperty* Rate =
			CastField<FFloatProperty>(Function->FindPropertyByName(TEXT("FrameRateInHertz")));
		const FIntProperty* Frames =
			CastField<FIntProperty>(Function->FindPropertyByName(TEXT("FramesPresented")));
		if (Rate == nullptr || Frames == nullptr)
		{
			return false;
		}
		FStructOnScope Params(Function);
		Dlssg->GetDefaultObject()->ProcessEvent(Function, Params.GetStructMemory());
		OutFrameRateHz = Rate->GetPropertyValue_InContainer(Params.GetStructMemory());
		OutFramesPresented = Frames->GetPropertyValue_InContainer(Params.GetStructMemory());
		return true;
	}

	EAcUpscaler Resolve(EAcUpscaler Requested, const FAvailability& Availability)
	{
		// An explicit choice the machine supports is honoured as is (TSR always is).
		if (Requested == EAcUpscaler::TSR ||
			(Requested == EAcUpscaler::DLSS && Availability.bDlssSupported) ||
			(Requested == EAcUpscaler::FSR && Availability.bFsrSupported) ||
			(Requested == EAcUpscaler::XeSS && Availability.bXessSupported))
		{
			return Requested;
		}
		// Auto and an unavailable explicit choice both walk the same chain: the best vendor
		// reconstructor this machine supports, else the engine's TSR. XeSS joins the chain only on
		// an Intel GPU with the test switch on; elsewhere it is an explicit choice.
		if (Availability.bDlssSupported)
		{
			return EAcUpscaler::DLSS;
		}
		if (Availability.bXessPreferredByAuto)
		{
			return EAcUpscaler::XeSS;
		}
		if (Availability.bFsrSupported)
		{
			return EAcUpscaler::FSR;
		}
		return EAcUpscaler::TSR;
	}

	EAcDlssFrameGeneration HighestDlssFrameGeneration(const FAvailability& Availability)
	{
		if (!Availability.bDlssFrameGenerationSupported)
		{
			return EAcDlssFrameGeneration::Off;
		}
		switch (FMath::Clamp(Availability.DlssMaxGeneratedFrames, 0, 3))
		{
		case 3: return EAcDlssFrameGeneration::X4;
		case 2: return EAcDlssFrameGeneration::X3;
		case 1: return EAcDlssFrameGeneration::X2;
		default: return EAcDlssFrameGeneration::Off;
		}
	}

	EAcDlssFrameGeneration ResolveDlssFrameGeneration(
		EAcDlssFrameGeneration Requested, const FAvailability& Availability)
	{
		const EAcDlssFrameGeneration Highest = HighestDlssFrameGeneration(Availability);
		return static_cast<uint8>(Requested) <= static_cast<uint8>(Highest) ? Requested : Highest;
	}

	EAcFsrFrameGeneration ResolveFsrFrameGeneration(
		EAcFsrFrameGeneration Requested, const FAvailability& Availability)
	{
		return Availability.bFsrFrameGenerationSupported ? Requested : EAcFsrFrameGeneration::Off;
	}

	EAcXessFrameGeneration HighestXessFrameGeneration(const FAvailability& Availability)
	{
		if (!Availability.bXessFrameGenerationSupported)
		{
			return EAcXessFrameGeneration::Off;
		}
		switch (FMath::Clamp(Availability.XessMaxGeneratedFrames, 0, 3))
		{
		case 3: return EAcXessFrameGeneration::X4;
		case 2: return EAcXessFrameGeneration::X3;
		case 1: return EAcXessFrameGeneration::X2;
		default: return EAcXessFrameGeneration::Off;
		}
	}

	EAcXessFrameGeneration ResolveXessFrameGeneration(
		EAcXessFrameGeneration Requested, const FAvailability& Availability)
	{
		const EAcXessFrameGeneration Highest = HighestXessFrameGeneration(Availability);
		return static_cast<uint8>(Requested) <= static_cast<uint8>(Highest) ? Requested : Highest;
	}

	int32 XessGeneratedFrames(EAcXessFrameGeneration Level)
	{
		switch (Level)
		{
		case EAcXessFrameGeneration::X2: return 1;
		case EAcXessFrameGeneration::X3: return 2;
		case EAcXessFrameGeneration::X4: return 3;
		default: return 0;
		}
	}

	float XessQualityModePercent(EXessQualityMode Mode)
	{
		// Intel's published upscale ratios (XeSS 1.3 and later).
		switch (Mode)
		{
		case EXessQualityMode::UltraPerformance: return 100.0f / 3.0f;
		case EXessQualityMode::Performance: return 100.0f / 2.3f;
		case EXessQualityMode::Balanced: return 50.0f;
		case EXessQualityMode::Quality: return 100.0f / 1.7f;
		case EXessQualityMode::UltraQuality: return 100.0f / 1.5f;
		case EXessQualityMode::UltraQualityPlus: return 100.0f / 1.3f;
		default: return 100.0f;
		}
	}

	EXessQualityMode NearestXessQualityMode(float ScreenPercentage)
	{
		const EXessQualityMode Modes[] = {
			EXessQualityMode::NativeAA, EXessQualityMode::UltraQualityPlus, EXessQualityMode::UltraQuality,
			EXessQualityMode::Quality, EXessQualityMode::Balanced, EXessQualityMode::Performance,
			EXessQualityMode::UltraPerformance};
		EXessQualityMode Best = EXessQualityMode::NativeAA;
		float BestDistance = TNumericLimits<float>::Max();
		const float Wanted = FMath::IsFinite(ScreenPercentage)
			? FMath::Clamp(ScreenPercentage, 0.0f, 100.0f) : 100.0f;
		for (EXessQualityMode Mode : Modes)
		{
			const float Distance = FMath::Abs(XessQualityModePercent(Mode) - Wanted);
			if (Distance < BestDistance)
			{
				BestDistance = Distance;
				Best = Mode;
			}
		}
		return Best;
	}

	int32 DlssGeneratedFrames(EAcDlssFrameGeneration Level)
	{
		switch (Level)
		{
		case EAcDlssFrameGeneration::X2: return 1;
		case EAcDlssFrameGeneration::X3: return 2;
		case EAcDlssFrameGeneration::X4: return 3;
		default: return 0;
		}
	}

	FResolved ResolveRequest(const FRequest& Request, const FAvailability& Availability)
	{
		FResolved R;
		R.Upscaler = Resolve(Request.Upscaler, Availability);
		// Frame generation follows the reconstructor: a vendor's generator runs only under
		// that vendor's upscaler, and the engine's TSR has none.
		if (R.Upscaler == EAcUpscaler::DLSS)
		{
			R.DlssFrameGeneration =
				ResolveDlssFrameGeneration(Request.DlssFrameGeneration, Availability);
		}
		else if (R.Upscaler == EAcUpscaler::FSR)
		{
			R.FsrFrameGeneration =
				ResolveFsrFrameGeneration(Request.FsrFrameGeneration, Availability);
		}
		else if (R.Upscaler == EAcUpscaler::XeSS)
		{
			R.XessFrameGeneration =
				ResolveXessFrameGeneration(Request.XessFrameGeneration, Availability);
		}
		const bool bDlssFgActive = R.DlssFrameGeneration != EAcDlssFrameGeneration::Off;
		const bool bXessFgActive = R.XessFrameGeneration != EAcXessFrameGeneration::Off;
		// Streamline requires Reflex under DLSS-FG and turns it on itself when the mode is
		// Off (t.Streamline.Reflex.Auto); the policy says so instead of pretending otherwise.
		// Boost stays the player's to choose.
		R.LowLatency = Request.LowLatency;
		if (bDlssFgActive && Request.LowLatency == EAcLowLatencyMode::Off &&
			Availability.bReflexSupported)
		{
			R.LowLatency = EAcLowLatencyMode::On;
			R.bLowLatencyForcedOn = true;
		}
		// XeFG requires XeLL: the plugin hands XeFG the XeLL context, so XeLL runs under it.
		if (bXessFgActive && Request.LowLatency == EAcLowLatencyMode::Off && Availability.bXellSupported)
		{
			R.LowLatency = EAcLowLatencyMode::On;
			R.bLowLatencyForcedOn = true;
		}
		R.bVSyncForcedOff = bDlssFgActive && Request.bVSync &&
			!Availability.bDlssFrameGenerationVSyncSupported;
		return R;
	}

	float FsrQualityModePercent(EFsrQualityMode Mode)
	{
		switch (Mode)
		{
		case EFsrQualityMode::NativeAA: return 100.0f;
		case EFsrQualityMode::Quality: return 100.0f / 1.5f;
		case EFsrQualityMode::Balanced: return 100.0f / 1.7f;
		case EFsrQualityMode::Performance: return 50.0f;
		case EFsrQualityMode::UltraPerformance: return 100.0f / 3.0f;
		default: return 100.0f;
		}
	}

	EFsrQualityMode NearestFsrQualityMode(float ScreenPercentage)
	{
		const EFsrQualityMode Modes[] = {
			EFsrQualityMode::NativeAA, EFsrQualityMode::Quality, EFsrQualityMode::Balanced,
			EFsrQualityMode::Performance, EFsrQualityMode::UltraPerformance};
		EFsrQualityMode Best = EFsrQualityMode::NativeAA;
		float BestDistance = TNumericLimits<float>::Max();
		const float Wanted = FMath::IsFinite(ScreenPercentage)
			? FMath::Clamp(ScreenPercentage, 0.0f, 100.0f) : 100.0f;
		for (EFsrQualityMode Mode : Modes)
		{
			const float Distance = FMath::Abs(FsrQualityModePercent(Mode) - Wanted);
			if (Distance < BestDistance)
			{
				BestDistance = Distance;
				Best = Mode;
			}
		}
		return Best;
	}

	bool ParsePerfIndexValues(const FString& Row, TArray<float>& OutValues)
	{
		TArray<FString> Tokens;
		Row.TrimQuotes().ParseIntoArrayWS(Tokens);
		TArray<float> Parsed;
		for (const FString& Token : Tokens)
		{
			if (!Token.IsNumeric())
			{
				return false;
			}
			const float Value = FCString::Atof(*Token);
			if (!FMath::IsFinite(Value) || Value <= 0.0f || Value > 100.0f)
			{
				return false;
			}
			Parsed.Add(Value);
		}
		if (Parsed.Num() < 4)
		{
			return false;
		}
		OutValues = MoveTemp(Parsed);
		return true;
	}

	const TArray<float>& DefaultVendorTierPercents()
	{
		// Balanced / Balanced / Quality / Quality -- DLSS's published fractions, which FSR's
		// Balanced / Quality modes match to within a percent. Epic stays at Quality: native AA
		// roughly halves the frame rate for no visible gain; Low stays off Performance, where
		// thin grass flickers worst and DLSS runs its heavier Preset M (ADR 0042, #1643).
		static const TArray<float> Values = {58.0f, 58.0f, 67.0f, 67.0f};
		return Values;
	}

	const TArray<float>& DefaultTsrTierPercents()
	{
		// The engine's BaseScalability.ini PerfIndexValues_ResolutionQuality (ADR 0041 s7).
		static const TArray<float> Values = {50.0f, 71.0f, 87.0f, 100.0f};
		return Values;
	}

	float TierResolutionPercent(int32 Tier, bool bVendorUpscaler)
	{
		TArray<float> Values;
		if (!ReadTierRow(bVendorUpscaler ? VendorTierSection : EngineTierSection, Values))
		{
			Values = bVendorUpscaler ? DefaultVendorTierPercents() : DefaultTsrTierPercents();
		}
		return Values[FMath::Clamp(Tier, 0, Values.Num() - 1)];
	}

	FResolved Apply(const FRequest& Request, const FAvailability& Availability)
	{
		const FResolved R = ResolveRequest(Request, Availability);
		const bool bDlssFgActive = R.DlssFrameGeneration != EAcDlssFrameGeneration::Off;
		const bool bFsrFgActive = R.FsrFrameGeneration != EAcFsrFrameGeneration::Off;
		const bool bXessFgActive = R.XessFrameGeneration != EAcXessFrameGeneration::Off;
		ChosenFrameGenerators.DlssFrames = bDlssFgActive ? DlssGeneratedFrames(R.DlssFrameGeneration) : 0;
		ChosenFrameGenerators.bFsr = bFsrFgActive;
		ChosenFrameGenerators.XessFrames = bXessFgActive ? XessGeneratedFrames(R.XessFrameGeneration) : 0;
		// While suspended every generator stays off; the choice above comes back on resume.
		const FFrameGenerators Running = FrameGenerationHolders ? FFrameGenerators{} : ChosenFrameGenerators;
		// Frame generators off BEFORE the upscalers move, so no frame runs a generator whose
		// reconstructor has just been switched away; the winner comes back on at the end.
		DisableFrameGenerators(Running);
		// Exactly one temporal upscaler may be active: turn the others off before the winner
		// on (the FSR plugin documents that two enabled third-party upscalers are unsafe).
		if (R.Upscaler != EAcUpscaler::DLSS)
		{
			SetCVarInt(CVarDlssEnable, 0);
		}
		if (R.Upscaler != EAcUpscaler::FSR)
		{
			SetCVarInt(CVarFsrEnabled, 0);
		}
		if (R.Upscaler != EAcUpscaler::XeSS)
		{
			SetCVarInt(CVarXessEnabled, 0);
		}
		if (R.Upscaler == EAcUpscaler::DLSS)
		{
			// DLSS reads the engine's screen percentage and selects its own quality mode.
			SetCVarInt(CVarDlssEnable, 1);
		}
		else if (R.Upscaler == EAcUpscaler::FSR)
		{
			// FSR takes a mode and then owns r.ScreenPercentage itself while enabled.
			SetCVarInt(CVarFsrQualityMode,
				static_cast<int32>(NearestFsrQualityMode(Request.ScreenPercentage)));
			SetCVarInt(CVarFsrEnabled, 1);
		}
		else if (R.Upscaler == EAcUpscaler::XeSS)
		{
			// XeSS, like DLSS, reconstructs from the engine's screen percentage; the quality mode
			// tunes its model for the nearest published ratio.
			SetCVarInt(CVarXessQuality, static_cast<int32>(NearestXessQualityMode(Request.ScreenPercentage)));
			SetCVarInt(CVarXessEnabled, 1);
		}
		if (Availability.bReflexSupported)
		{
			CallStaticWithByteArgument(FindLibraryClass(ReflexLibraryPath),
				ReflexFunctionSetMode, ToReflexMode(R.LowLatency));
		}
		if (Availability.bXellSupported)
		{
			// XeLL has no boost mode: On and On + Boost both turn it on.
			SetCVarInt(CVarXellEnabled, R.LowLatency != EAcLowLatencyMode::Off ? 1 : 0);
		}
		EnableFrameGenerators(Running);
		if (R.bVSyncForcedOff)
		{
			HoldVSyncOff();
		}
		else
		{
			ReleaseVSync(Request.bVSync);
		}
		UE_LOG(LogAcCamera, Log,
			TEXT("Upscaler policy: requested %d -> %s at %.0f%% (DLSS %s, FSR %s); low latency %d -> %d (%s%s); frame generation DLSS %d -> %s, FSR %d -> %s%s [DLSS-FG %s, max %d generated, VSync %s; FSR-FG %s; VSync requested %d]"),
			static_cast<int32>(Request.Upscaler), *UpscalerDisplayName(R.Upscaler).ToString(),
			Request.ScreenPercentage,
			Availability.bDlssSupported ? TEXT("supported") : Availability.bDlssPluginLoaded
				? TEXT("unsupported here") : TEXT("not installed"),
			Availability.bFsrSupported ? TEXT("supported") : Availability.bFsrPluginLoaded
				? TEXT("unsupported here") : TEXT("not installed"),
			static_cast<int32>(Request.LowLatency), static_cast<int32>(R.LowLatency),
			Availability.bReflexSupported ? TEXT("Reflex applied") : Availability.bReflexPluginLoaded
				? TEXT("Reflex unsupported here") : TEXT("Reflex not installed"),
			R.bLowLatencyForcedOn ? TEXT(", forced on by DLSS-FG") : TEXT(""),
			static_cast<int32>(Request.DlssFrameGeneration),
			*DlssFrameGenerationDisplayName(R.DlssFrameGeneration).ToString(),
			static_cast<int32>(Request.FsrFrameGeneration),
			*FsrFrameGenerationDisplayName(R.FsrFrameGeneration).ToString(),
			R.bVSyncForcedOff ? TEXT("; VSync held off by DLSS-FG") : TEXT(""),
			Availability.bDlssFrameGenerationSupported ? TEXT("supported")
				: Availability.bDlssFrameGenerationNeedsRestart ? TEXT("needs restart")
				: Availability.bDlssFrameGenerationBlockedByFsrOverride ? TEXT("blocked by the FSR swapchain override")
				: Availability.bDlssFrameGenerationPluginLoaded ? TEXT("unsupported here") : TEXT("not installed"),
			Availability.DlssMaxGeneratedFrames,
			Availability.bDlssFrameGenerationVSyncSupported ? TEXT("supported") : TEXT("unsupported"),
			Availability.bFsrFrameGenerationSupported ? TEXT("supported")
				: Availability.bFsrFrameGenerationNeedsRestart ? TEXT("needs restart")
				: Availability.bFsrFrameGenerationPluginLoaded ? TEXT("unsupported here") : TEXT("not installed"),
			Request.bVSync ? 1 : 0);
		// The Intel half, on its own line so a feedback report's xess-diagnostics.txt carries it (#7892).
		const FString IntelLine = FString::Printf(
			TEXT("Upscaler policy (Intel): requested %s -> %s; XeSS %s%s, quality mode %d; XeLL %s -> %s%s; XeFG %s, max %d interpolated, requested %s -> %s; test features %s, module gate %d"),
			*UpscalerDisplayName(Request.Upscaler).ToString(), *UpscalerDisplayName(R.Upscaler).ToString(),
			Availability.bXessSupported ? TEXT("supported") : Availability.bXessPluginLoaded
				? TEXT("unsupported here") : TEXT("not installed"),
			Availability.bXessPreferredByAuto ? TEXT(" (Auto prefers it)") : TEXT(""),
			R.Upscaler == EAcUpscaler::XeSS ? static_cast<int32>(NearestXessQualityMode(Request.ScreenPercentage)) : -1,
			Availability.bXellSupported ? TEXT("supported") : Availability.bXellPluginLoaded
				? TEXT("unsupported here") : TEXT("not installed"),
			Availability.bXellSupported ? (R.LowLatency != EAcLowLatencyMode::Off ? TEXT("on") : TEXT("off")) : TEXT("n/a"),
			R.bLowLatencyForcedOn && bXessFgActive ? TEXT(" (forced on by XeFG)") : TEXT(""),
			Availability.bXessFrameGenerationSupported ? TEXT("supported")
				: Availability.bXessFrameGenerationNeedsRestart ? TEXT("needs restart")
				: Availability.bXessFrameGenerationPluginLoaded ? TEXT("unsupported here") : TEXT("not installed"),
			Availability.XessMaxGeneratedFrames,
			*XessFrameGenerationDisplayName(Request.XessFrameGeneration).ToString(),
			*XessFrameGenerationDisplayName(R.XessFrameGeneration).ToString(),
			MattekarIntelXe::AreTestFeaturesEnabled() ? TEXT("on") : TEXT("off"),
			static_cast<int32>(MattekarIntelXe::GetModuleGate()));
		UE_LOG(LogAcCamera, Log, TEXT("%s"), *IntelLine);
		MattekarIntelXe::RecordPolicyLine(IntelLine);
		return R;
	}

	FText UpscalerDisplayName(EAcUpscaler Upscaler)
	{
		switch (Upscaler)
		{
		case EAcUpscaler::DLSS: return NSLOCTEXT("MattekarSettings", "UpscalerDLSS", "DLSS");
		case EAcUpscaler::FSR: return NSLOCTEXT("MattekarSettings", "UpscalerFSR", "FSR");
		case EAcUpscaler::TSR: return NSLOCTEXT("MattekarSettings", "UpscalerTSR", "TSR");
		case EAcUpscaler::XeSS: return NSLOCTEXT("MattekarSettings", "UpscalerXeSS", "XeSS");
		default: return NSLOCTEXT("MattekarSettings", "UpscalerAuto", "Auto");
		}
	}

	FText DlssFrameGenerationDisplayName(EAcDlssFrameGeneration Level)
	{
		switch (Level)
		{
		case EAcDlssFrameGeneration::X2: return NSLOCTEXT("MattekarSettings", "FrameGen2x", "2x");
		case EAcDlssFrameGeneration::X3: return NSLOCTEXT("MattekarSettings", "FrameGen3x", "3x");
		case EAcDlssFrameGeneration::X4: return NSLOCTEXT("MattekarSettings", "FrameGen4x", "4x");
		default: return NSLOCTEXT("MattekarSettings", "FrameGenOff", "Off");
		}
	}

	FText FsrFrameGenerationDisplayName(EAcFsrFrameGeneration Level)
	{
		return Level == EAcFsrFrameGeneration::On
			? NSLOCTEXT("MattekarSettings", "FrameGenOn", "On")
			: NSLOCTEXT("MattekarSettings", "FrameGenOff", "Off");
	}

	FText XessFrameGenerationDisplayName(EAcXessFrameGeneration Level)
	{
		// The levels read like DLSS-FG's: frames presented per rendered frame.
		return DlssFrameGenerationDisplayName(static_cast<EAcDlssFrameGeneration>(static_cast<uint8>(Level)));
	}

	const TArray<EAcUpscaler>& UpscalerStepOrder()
	{
		// XeSS was appended to the serialized enum; the row lists it with the other vendors.
		static const TArray<EAcUpscaler> Order = {
			EAcUpscaler::Auto, EAcUpscaler::DLSS, EAcUpscaler::FSR, EAcUpscaler::XeSS, EAcUpscaler::TSR};
		return Order;
	}

	bool IsFsrFrameGenerationNotRunning()
	{
		const IConsoleVariable* NotRunning = IConsoleManager::Get().FindConsoleVariable(CVarFsrFiNotRunning);
		return NotRunning && NotRunning->GetInt() != 0;
	}

#if WITH_DEV_AUTOMATION_TESTS
	bool IsFrameGenerationSuspendedForTests()
	{
		return FrameGenerationHolders != 0;
	}
#endif

	void SetFrameGenerationSuspended(EFrameGenerationHolder Holder, bool bHolds)
	{
		const uint8 Bit = static_cast<uint8>(Holder);
		const uint8 Holders = bHolds ? FrameGenerationHolders | Bit : FrameGenerationHolders & ~Bit;
		const bool bSuspended = Holders != 0;
		const bool bChanged = bSuspended != (FrameGenerationHolders != 0);
		FrameGenerationHolders = Holders;
		if (!bChanged)
		{
			return;
		}
		if (bSuspended)
		{
			DisableFrameGenerators(FFrameGenerators{});
		}
		else
		{
			EnableFrameGenerators(ChosenFrameGenerators);
		}
		UE_LOG(LogAcCamera, Log, TEXT("Frame generation %s (DLSS %d, FSR %d, XeFG %d generated)"),
			bSuspended ? TEXT("suspended") : TEXT("resumed"), ChosenFrameGenerators.DlssFrames,
			ChosenFrameGenerators.bFsr ? 1 : 0, ChosenFrameGenerators.XessFrames);
	}
}
