#include "AcWorldStreamerTurfDials.h"
#include "AcWorldStreamer.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/UObjectIterator.h"

namespace
{
	// A dial change re-applies to every resident terrain instance of every live streamer (PIE
	// and the editor world can both hold one); blocks streamed later read the values at spawn.
	void OnTurfDialChanged(IConsoleVariable*)
	{
		for (TObjectIterator<UAcWorldStreamer> It; It; ++It)
		{
			if (IsValid(*It))
			{
				It->RefreshTurfDials();
			}
		}
	}

	TAutoConsoleVariable<float> CVarTurfStrength(TEXT("ac.turf.Strength"), 1.0f,
		TEXT("Holtburg town turf: 0..1 fades the whole authored turf treatment (1 = as promoted)."),
		FConsoleVariableDelegate::CreateStatic(&OnTurfDialChanged), ECVF_Default);
	TAutoConsoleVariable<float> CVarTurfWornEarth(TEXT("ac.turf.WornEarth"), 1.0f,
		TEXT("Holtburg town turf: scales the macro wear mask into worn packed earth (1 = as authored)."),
		FConsoleVariableDelegate::CreateStatic(&OnTurfDialChanged), ECVF_Default);
	TAutoConsoleVariable<float> CVarTurfWarmth(TEXT("ac.turf.Warmth"), 0.0f,
		TEXT("Holtburg town turf: -1..1 tints the turf tone cool (negative) or straw-warm (positive)."),
		FConsoleVariableDelegate::CreateStatic(&OnTurfDialChanged), ECVF_Default);
	TAutoConsoleVariable<float> CVarTrafficWear(TEXT("ac.turf.TrafficWear"), 1.0f,
		TEXT("Holtburg ground: 0..1 scales the generated traffic wear painted as trodden earth (1 = as generated)."),
		FConsoleVariableDelegate::CreateStatic(&OnTurfDialChanged), ECVF_Default);
}

namespace
{
	// The shader clamps the ranges itself, but a NaN or infinity typed at the console would
	// pass through saturate/clamp/abs and corrupt the turf on every resident block; such a
	// value falls back to the dial's neutral default.
	float FiniteOr(float Value, float Fallback)
	{
		return FMath::IsFinite(Value) ? Value : Fallback;
	}
}

void AcWorldStreamerTurf::ApplyTurfDials(UMaterialInstanceDynamic* MID)
{
	if (!MID) { return; }
	MID->SetScalarParameterValue(TEXT("HoltburgTurfStrength"), FiniteOr(CVarTurfStrength.GetValueOnGameThread(), 1.0f));
	MID->SetScalarParameterValue(TEXT("HoltburgTurfEarth"), FiniteOr(CVarTurfWornEarth.GetValueOnGameThread(), 1.0f));
	MID->SetScalarParameterValue(TEXT("HoltburgTurfWarmth"), FiniteOr(CVarTurfWarmth.GetValueOnGameThread(), 0.0f));
	MID->SetScalarParameterValue(TEXT("TownWearStrength"), TrafficWear());
}

float AcWorldStreamerTurf::TrafficWear()
{
	return FMath::Clamp(FiniteOr(CVarTrafficWear.GetValueOnGameThread(), 1.0f), 0.0f, 1.0f);
}
