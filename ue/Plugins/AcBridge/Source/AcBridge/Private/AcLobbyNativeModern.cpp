#include "AcLobbyDomain.h"

#include "AcCore/AcCreatureSeparationTuning.h"
#include "AcNativeSession.h"
#include "HAL/IConsoleManager.h"
#include "MattekarModernBehaviours.h"

// --- Separation: crowding (gameplay.modern.creature_separation) ---
static TAutoConsoleVariable<int32> CVarSeparationVariant(TEXT("ac.Crowd.Separation.Variant"), 4,
	TEXT("Which Modern separation runs: 1 pass through, 2 soft, 3 server-guided, 4 server-guided and soft."));
static TAutoConsoleVariable<float> CVarSeparationGain(TEXT("ac.Crowd.Separation.Gain"), 3.0f,
	TEXT("Soft separation: overlapping creatures are pushed apart at this many m/s per metre of overlap."));
static TAutoConsoleVariable<float> CVarSeparationMaxMPerS(TEXT("ac.Crowd.Separation.MaxMPerS"), 1.5f,
	TEXT("Soft separation: the push never exceeds this (m/s)."));
static TAutoConsoleVariable<float> CVarSeparationToleranceM(TEXT("ac.Crowd.Separation.ToleranceM"), 0.15f,
	TEXT("Soft separation: this much overlap (m) is left alone, so a resting pack settles."));

void UAcLobbyDomain::ApplyNativeModernBehaviours(const UWorld* World)
{
	static const FName CreatureSeparation(TEXT("gameplay.modern.creature_separation"));
	static const FName FirmMeleeStops(TEXT("gameplay.modern.firm_melee_stops"));
	FAcNativeSession* Session = FindNativeInWorldSession();
	if (!Session)
	{
		return;
	}
	const int32 Variant = FMath::Clamp(CVarSeparationVariant.GetValueOnGameThread(), 1, 4);
	AcCore::FCreatureSeparationTuning Tuning;
	Tuning.Gain = FMath::Max(0.0f, CVarSeparationGain.GetValueOnGameThread());
	Tuning.MaxSpeed = FMath::Max(0.0f, CVarSeparationMaxMPerS.GetValueOnGameThread());
	Tuning.Tolerance = FMath::Max(0.0f, CVarSeparationToleranceM.GetValueOnGameThread());
	Session->SetCreatureSeparation(
		MattekarModernBehaviours::IsModern(CreatureSeparation, World) ? static_cast<uint8>(Variant) : 0, Tuning);
	// ADR 0060 Firm Melee Stops (#7283): ticked, the player stops dead where a run-in reaches its target.
	Session->SetArrivalSlideScale(MattekarModernBehaviours::IsModern(FirmMeleeStops, World) ? 0.0f : 1.0f);
}
