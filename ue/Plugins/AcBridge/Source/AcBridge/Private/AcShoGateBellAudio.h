#pragma once

#include "AcRuntimeSound.h"
#include "AcShoGateBells.h"
#include "Async/Future.h"
#include "Templates/Function.h"
#include "UObject/Object.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "AcShoGateBellAudio.generated.h"

class UAudioComponent;
class UMaterialInterface;
class UMaterialParameterCollection;
class UStaticMeshComponent;
class USoundWave;
class UWorld;

/**
 * Rings the Sho gate's bronze bells (#3452): each nearby bell's clapper is followed through the same wind swing
 * the material draws (AcShoGateBells), and every strike plays one prepared bronze-bell take at the clapper. The
 * owning UAcAudioDomain decides when Mattekar's world audio is audible and spawns the voices, so they take the
 * World bus, distance falloff, occlusion, reverb and the voice caps like any other placed world sound.
 *
 * A bell is silent while it is hidden (Classic), still (calm, reduced motion, a finish without bell motion) or
 * out of range; hiding or unloading it stops its ringing. The takes load off the game thread and nothing waits
 * on them.
 */
UCLASS()
class UAcShoGateBellAudio final : public UObject
{
	GENERATED_BODY()

public:
	/** Spawns one strike voice and returns it while it plays (null when declined or culled). */
	using FSpawnStrike = TFunctionRef<UAudioComponent*(USoundWave& Wave, const FVector& Location, float Volume)>;

	/** Start loading the bell takes on the thread pool. */
	void BeginLoadSounds();
	bool HasSounds() const;

	/** The bells' wind from MPC_AcWeather in World; calm when the collection is missing. */
	static AcShoGateBells::FWind ReadWind(const UWorld& World, const UMaterialParameterCollection* Collection);

	/** Follow the bells near Listener at Time (the world's seconds, the material clock) and ring their strikes.
	 *  Call Stop instead while Mattekar's world audio is not audible. */
	void Update(const UWorld& World, const AcShoGateBells::FWind& Wind, float Time, const FVector& Listener,
		FSpawnStrike Spawn);

	/** Silence every bell and forget their motion. */
	void Stop();

	uint64 GetStrikesRendered() const { return StrikesRendered; }

private:
	struct FBell
	{
		TWeakObjectPtr<UStaticMeshComponent> Mesh;
		int32 Index = 0;
		TWeakObjectPtr<UMaterialInterface> Material; // the finish the pivots below were read from
		bool bMoves = false;
		FVector Pivot = FVector::ZeroVector;        // mesh space, from the finish's BellPivot
		FVector ClapperPivot = FVector::ZeroVector; // and ClapperPivot
		AcShoGateBells::FStrikeDetector Detector;
		TArray<TWeakObjectPtr<UAudioComponent>> Voices;
		int32 LastTake = INDEX_NONE;
		bool bSeen = false;
	};

	/** Both bells' takes, or why none loaded. */
	struct FLoadedTakes
	{
		TArray<FAcRuntimeSoundData> Lower;
		TArray<FAcRuntimeSoundData> Upper;
		FString Error;
	};

	void ConsumeLoadedSounds();
	static void Silence(FBell& Bell);
	static void ReadFinish(FBell& Bell);

	TFuture<FLoadedTakes> PendingSounds;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcRuntimeSoundWave>> LowerBellTakes;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcRuntimeSoundWave>> UpperBellTakes;
	TArray<FBell> Bells;
	int32 NextSeed = 1;
	uint64 StrikesRendered = 0;
};
