#include "AcVideoMemory.h"
#include "AcBridgeLog.h"
#include "Containers/Ticker.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeLock.h"
#include "RHIGlobals.h"
#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <dxgi1_4.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

#if PLATFORM_WINDOWS
/** The DXGI adapter of the GPU the renderer chose (matched by vendor and device id), found once it has chosen. */
static IDXGIAdapter3* AcVideoMemoryAdapter()
{
	static FCriticalSection Lock;
	static IDXGIAdapter3* Adapter = nullptr;
	static bool bSearched = false;
	FScopeLock Scope(&Lock);
	if (bSearched || GRHIVendorId == 0) { return Adapter; }
	bSearched = true;
	IDXGIFactory1* Factory = nullptr;
	if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&Factory)))) { return nullptr; }
	IDXGIAdapter1* Candidate = nullptr;
	for (UINT Index = 0; Factory->EnumAdapters1(Index, &Candidate) != DXGI_ERROR_NOT_FOUND; ++Index)
	{
		DXGI_ADAPTER_DESC1 Description = {};
		const bool bMatch = SUCCEEDED(Candidate->GetDesc1(&Description)) && Description.VendorId == GRHIVendorId &&
			Description.DeviceId == GRHIDeviceId && (Description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) == 0;
		const bool bFound = bMatch && SUCCEEDED(Candidate->QueryInterface(__uuidof(IDXGIAdapter3), reinterpret_cast<void**>(&Adapter)));
		Candidate->Release();
		if (bFound) { break; }
	}
	Factory->Release();
	return Adapter;
}
#endif

FAcVideoMemoryReading AcVideoMemory::Read()
{
	FAcVideoMemoryReading Reading;
#if PLATFORM_WINDOWS
	if (IDXGIAdapter3* Adapter = AcVideoMemoryAdapter())
	{
		DXGI_QUERY_VIDEO_MEMORY_INFO Info = {};
		if (SUCCEEDED(Adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &Info)))
		{
			Reading.BudgetBytes = Info.Budget;
			Reading.UsageBytes = Info.CurrentUsage;
		}
	}
#endif
	return Reading;
}

static void AcLogVideoMemory(const TCHAR* Label)
{
	const FAcVideoMemoryReading Reading = AcVideoMemory::Read();
	UE_LOG(LogAcBridge, Display, TEXT("AC_VIDEO_MEMORY %s: usage %.0f MB of a %.0f MB budget"), Label,
		Reading.UsageBytes / (1024.0 * 1024.0), Reading.BudgetBytes / (1024.0 * 1024.0));
}

static FAutoConsoleCommand GAcVideoMemoryCommand(TEXT("ac.VideoMemory"),
	TEXT("Log the video memory Windows grants the game and what it uses now (#4679)."),
	FConsoleCommandDelegate::CreateStatic([]() { AcLogVideoMemory(TEXT("now")); }));

/**
 * ac.VideoMemory.Calibrate [SettleSeconds] [StartDelaySeconds]: the measurements the meter's model is fitted to (#4679). From the settings
 * in force, steps each scalability group through its four levels and the screen percentage through 50, 75 and 100,
 * logging the usage once each step has settled, then puts every value back. Run it standing still in the world, in a
 * packaged build (the editor carries a second Lumen scene); a start delay lets a -ExecCmds run reach the world first.
 */
class FAcVideoMemoryCalibration
{
public:
	void Start(double InSettleSeconds, double StartDelaySeconds)
	{
		if (Ticker.IsValid()) { UE_LOG(LogAcBridge, Warning, TEXT("AC_VIDEO_MEMORY calibration already running")); return; }
		SettleSeconds = InSettleSeconds;
		Steps.Reset();
		Steps.Add({TEXT("baseline"), TEXT(""), TEXT("")});
		static const TCHAR* Groups[] = {TEXT("ViewDistance"), TEXT("AntiAliasing"), TEXT("Shadow"), TEXT("GlobalIllumination"),
			TEXT("Reflection"), TEXT("PostProcess"), TEXT("Texture"), TEXT("Effects"), TEXT("Foliage"), TEXT("Shading"),
			TEXT("Landscape")};
		for (const TCHAR* Group : Groups)
		{
			const FString Variable = FString::Printf(TEXT("sg.%sQuality"), Group);
			const IConsoleVariable* Console = IConsoleManager::Get().FindConsoleVariable(*Variable);
			if (!Console) { continue; }
			for (int32 Level = 0; Level <= 3; ++Level)
			{
				Steps.Add({FString::Printf(TEXT("%s=%d"), Group, Level), Variable, FString::FromInt(Level)});
			}
			Steps.Add({FString::Printf(TEXT("%s restored"), Group), Variable, Console->GetString(), SetByOf(*Console), true});
		}
		if (const IConsoleVariable* Percentage = IConsoleManager::Get().FindConsoleVariable(TEXT("r.ScreenPercentage")))
		{
			for (const TCHAR* Value : {TEXT("50"), TEXT("75"), TEXT("100")})
			{
				Steps.Add({FString::Printf(TEXT("ScreenPercentage=%s"), Value), TEXT("r.ScreenPercentage"), Value});
			}
			Steps.Add({TEXT("ScreenPercentage restored"), TEXT("r.ScreenPercentage"), Percentage->GetString(), SetByOf(*Percentage), true});
		}
		Step = 0;
		// The baseline step lasts the start delay and its own settle.
		StepStartSeconds = FPlatformTime::Seconds() + StartDelaySeconds;
		Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FAcVideoMemoryCalibration::Tick), 0.5f);
		UE_LOG(LogAcBridge, Display, TEXT("AC_VIDEO_MEMORY calibration: %d steps, %.0f s each"), Steps.Num(), SettleSeconds);
	}

private:
	struct FStep
	{
		FString Label;
		FString Variable;
		FString Value;
		/** A restoring step's original priority (ECVF_SetByMask bits; 0 is SetByConstructor). */
		uint32 RestoreSetBy = 0;
		bool bRestore = false;
	};

	static uint32 SetByOf(const IConsoleVariable& Variable)
	{
		return static_cast<uint32>(Variable.GetFlags()) & static_cast<uint32>(ECVF_SetByMask);
	}

	/** Puts Value back at its original priority, so later quality changes (set by scalability, below the console) still
	 *  reach the variable: for one set below the console, the console's level comes off its history where the build keeps
	 *  one, and its priority bits go back where it does not. One already at the console keeps the value just set there. */
	static void Restore(IConsoleVariable& Variable, const FStep& Original)
	{
		Variable.Set(*Original.Value, ECVF_SetByConsole);
		if (Original.RestoreSetBy < static_cast<uint32>(ECVF_SetByConsole)) { Variable.Unset(ECVF_SetByConsole); }
		const uint32 Flags = static_cast<uint32>(Variable.GetFlags());
		Variable.SetFlags(static_cast<EConsoleVariableFlags>((Flags & ~static_cast<uint32>(ECVF_SetByMask)) | Original.RestoreSetBy));
	}

	bool Tick(float)
	{
		if (FPlatformTime::Seconds() - StepStartSeconds < SettleSeconds) { return true; }
		AcLogVideoMemory(*FString::Printf(TEXT("calibrate %s"), *Steps[Step].Label));
		if (++Step >= Steps.Num())
		{
			UE_LOG(LogAcBridge, Display, TEXT("AC_VIDEO_MEMORY calibration done"));
			Ticker.Reset();
			return false;
		}
		if (IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(*Steps[Step].Variable))
		{
			if (Steps[Step].bRestore) { Restore(*Variable, Steps[Step]); }
			else { Variable->Set(*Steps[Step].Value, ECVF_SetByConsole); }
		}
		StepStartSeconds = FPlatformTime::Seconds();
		return true;
	}

	TArray<FStep> Steps;
	int32 Step = 0;
	double StepStartSeconds = 0.0;
	double SettleSeconds = 12.0;
	FTSTicker::FDelegateHandle Ticker;
};

static FAcVideoMemoryCalibration GAcVideoMemoryCalibration;

static FAutoConsoleCommand GAcVideoMemoryCalibrateCommand(TEXT("ac.VideoMemory.Calibrate"),
	TEXT("Step each scalability group and the screen percentage, logging video memory once each settles (#4679). Args: seconds a step, seconds before the first."),
	FConsoleCommandWithArgsDelegate::CreateStatic([](const TArray<FString>& Args)
	{
		GAcVideoMemoryCalibration.Start(Args.IsEmpty() ? 12.0 : FMath::Max(2.0, FCString::Atod(*Args[0])),
			Args.Num() < 2 ? 0.0 : FMath::Max(0.0, FCString::Atod(*Args[1])));
	}));
