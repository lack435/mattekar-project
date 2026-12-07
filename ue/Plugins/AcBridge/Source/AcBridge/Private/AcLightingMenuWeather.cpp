#include "AcLightingMenuWeather.h"

#include "AcBridgeSubsystem.h"
#include "AcLobbyDomain.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"

static IConsoleVariable* FindNativeDayGroupPin()
{
	// Defined by the native session (AcNativeSessionPublication.cpp) outside shipping builds.
	return IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Native.CaptureDayGroup"));
}

bool AcLightingMenuWeather::IsNativeActive()
{
	// The play session the developer is looking at decides: a PIE world before any other Game world (each subsystem
	// picked its backend when its world initialised, so two contexts can differ), then the next PIE's backend.
	if (GEngine)
	{
		for (const EWorldType::Type WorldType : { EWorldType::PIE, EWorldType::Game })
		{
			for (const FWorldContext& Context : GEngine->GetWorldContexts())
			{
				const UWorld* World = Context.World();
				if (!World || Context.WorldType != WorldType)
				{
					continue;
				}
				if (UAcBridgeSubsystem* Bridge = World->GetSubsystem<UAcBridgeSubsystem>())
				{
					const UAcLobbyDomain* Lobby = Bridge->GetDomain<UAcLobbyDomain>();
					return Lobby && Lobby->IsNativeBackend();
				}
			}
		}
	}
	return UAcLobbyDomain::IsNativeBackendRequested();
}

bool AcLightingMenuWeather::PinNative(int32 DayGroup)
{
	IConsoleVariable* Pin = FindNativeDayGroupPin();
	if (!Pin)
	{
		return false;
	}
	// Console priority, as typing the command would: the menu speaks for the developer at the console.
	Pin->Set(DayGroup == INDEX_NONE ? -1 : DayGroup, ECVF_SetByConsole);
	return true;
}

int32 AcLightingMenuWeather::GetNativePin()
{
	const IConsoleVariable* Pin = FindNativeDayGroupPin();
	const int32 DayGroup = Pin ? Pin->GetInt() : -1;
	return DayGroup < 0 ? INDEX_NONE : DayGroup;
}

bool AcLightingMenuWeather::RequestNative(int32 DayGroup, FString& OutStatus)
{
	if (!IsNativeActive())
	{
		return false;
	}
	if (!PinNative(DayGroup))
	{
		OutStatus = TEXT("this build has no native weather pin");
	}
	else
	{
		OutStatus = DayGroup == INDEX_NONE ? TEXT("native weather follows the server calendar")
			: FString::Printf(TEXT("native session pinned to day group %d"), DayGroup);
	}
	return true;
}

static IConsoleVariable* FindNativeDayPhaseHold()
{
	// Defined beside the day-group pin, outside shipping builds.
	return IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Native.CaptureDayPhase"));
}

bool AcLightingMenuWeather::HoldNativePhase(float Phase)
{
	IConsoleVariable* Hold = FindNativeDayPhaseHold();
	if (!Hold)
	{
		return false;
	}
	Hold->Set(Phase < 0.0f ? -1.0f : FMath::Clamp(Phase, 0.0f, 0.9999f), ECVF_SetByConsole);
	return true;
}

float AcLightingMenuWeather::GetNativePhase()
{
	const IConsoleVariable* Hold = FindNativeDayPhaseHold();
	return Hold ? Hold->GetFloat() : -1.0f;
}

bool AcLightingMenuWeather::RequestNativeClock(float Phase, bool bRestore, FString& OutStatus)
{
	if (!IsNativeActive())
	{
		return false;
	}
	if (!HoldNativePhase(bRestore ? -1.0f : Phase))
	{
		OutStatus = TEXT("this build has no native day-phase hold");
	}
	else
	{
		OutStatus = bRestore ? TEXT("native session follows the server clock")
			: FString::Printf(TEXT("native session held at phase %.4f"), GetNativePhase());
	}
	return true;
}
