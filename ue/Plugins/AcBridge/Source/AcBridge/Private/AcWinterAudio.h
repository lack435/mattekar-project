#pragma once

#include "AcFootfallClock.h"
#include "AcPreparedSounds.h"
#include "Async/Future.h"
#include "Math/Vector.h"
#include "Templates/Function.h"
#include "UObject/Object.h"
#include "AcWinterAudio.generated.h"

class UAcSpringPetalDomain;
class UAudioComponent;
class USoundClass;
class UWorld;
struct FAcMoundBodyContact;

namespace AcWindGust
{
	struct FState;
}

struct FAcWinterWindMix
{
	float AirSpeedCmPerSecond = 0.0f;
	float Night = 0.0f;
	float Precipitation = 0.0f;
	float Shelter = 0.0f;

	float Level() const;
};

// Seasonal footfalls land when the drawn animation puts a foot down (#8649); without one they follow ground speed.
// Keep the cadence between leaf patches so crossing several small clumps in one stride can never trigger several
// sounds, and never step in the air.
class FAcSeasonStride final
{
public:
	bool Advance(const FVector& BodyAbsoluteCm, bool bEnabled, float DeltaSeconds, const FAcFootfall& Footfall = {});
	float GetGain() const { return Gain; }

	// The speed a stride starts at and the speed it stops below (cm/s): small pose shifts stay quiet.
	static constexpr float StartSpeedCmPerSecond = 60.0f;
	static constexpr float StopSpeedCmPerSecond = 30.0f;

private:
	FVector LastBody = FVector::ZeroVector;
	float Speed = 0.0f;
	float Phase = 0.0f;
	float Gain = 0.0f;
	bool bHaveBody = false;
	bool bMoving = false;
};

// Whether steps come too fast for a full crunch, by the time between them and nothing else. The average and the gap
// between the two limits keep a pace near them from flipping back and forth.
class FAcStepPace final
{
public:
	/** Takes the time since the step before; 0 when none is known. Returns whether this step wants a quick take. */
	bool Advance(float StepSeconds);
	/** The level of a quick take at this pace: closer steps are softer, so the fastest run is no constant hiss. */
	float GetQuickGain() const;

	static constexpr float EnterSeconds = 0.15f;
	static constexpr float LeaveSeconds = 0.172f;

private:
	float AverageSeconds = 0.0f;
	bool bQuick = false;
};

// Seasonal steps on the World bus, Autumn calls, crowns and the Winter bed on Ambience.
UCLASS()
class UAcWinterAudio final : public UObject
{
	GENERATED_BODY()

public:
	using FSpawn = TFunctionRef<UAudioComponent*(USoundWave&, float)>;

	void BeginLoad();
	void UpdateSteps(const FVector& BodyAbsoluteCm, bool bOnSnow, bool bAutumn, float DeltaSeconds,
		const FAcFootfall& Footfall, TFunctionRef<float()> SampleLitter, FSpawn Spawn);
	void UpdateRustle(UWorld& World, UAcSpringPetalDomain* Trees, const AcWindGust::FState& Wind,
		const FVector& Listener, float Weight, TFunctionRef<UAudioComponent*(USoundWave&, const FVector&, float)> Spawn);
	void UpdateMoundRustle(UWorld& World, USoundClass* Bus, TConstArrayView<FAcMoundBodyContact> Contacts,
		const FVector& Listener);
	void UpdateGeese(float Weight, float DayFraction, float DeltaSeconds,
		TFunctionRef<bool(bool)> CanPass, FSpawn Spawn);
	// Fades the bed in on Winter ground and out off it; true while the bed owns the ambience.
	bool UpdateBed(UWorld& World, USoundClass& Bus, bool bWinterGround, const FAcWinterWindMix& Mix);
	bool IsBedActive() const { return bBedActive; }
	/** This frame's footfall for the player's steps (#8649): call once a frame, before UpdateSteps. */
	FAcFootfall AdvanceFootfall(const FAcBridgeReader* Reader, const FAcAnimationCursorSampler::FSample& Cursor,
		uint32 AnimState, double NowSeconds)
	{
		return Footfalls.Advance(Reader, Cursor, AnimState, NowSeconds);
	}
	void Stop();

private:
#if WITH_DEV_AUTOMATION_TESTS
	friend class FAcWinterAudioTest;
	friend class FAcLeafScuffTest;
	friend class FAcAutumnGeeseTest;
#endif
	struct FBank
	{
		TArray<AcPreparedSounds::FSound> Sounds;
		FString Error;
	};

	void ConsumeBank();
	void StopBed();
	void StopRustle();
	void StopMoundRustle();
	void DestroyMoundAudioPool();
	void StopGeese();

	TFuture<FBank> Pending;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcRuntimeSoundWave>> Crunches;
	// Short crunches for steps closer together than a full one lasts, least recently played first.
	UPROPERTY(Transient) TArray<TObjectPtr<UAcRuntimeSoundWave>> QuickCrunches;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcRuntimeSoundWave>> Scuffs;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcRuntimeSoundWave>> Rustles;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcRuntimeSoundWave>> StrongRustles;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcRuntimeSoundWave>> BushSwishes;
	TWeakObjectPtr<UAudioComponent> RustleVoice;
	double NextRustleSearch = 0.0;
	int32 LastRustle = INDEX_NONE;
	int32 LastStrongRustle = INDEX_NONE;
	int32 LastBushSwish = INDEX_NONE;
	static constexpr int32 MoundSwishPoolSize = 2;
	UPROPERTY(Transient) TArray<TObjectPtr<UAudioComponent>> MoundSwishComponents;
	bool MoundSwishIsPlayer[MoundSwishPoolSize] = {};
	double MoundSwishStarted[MoundSwishPoolSize] = {};
	double MoundSwishEnds[MoundSwishPoolSize] = {};
	double NextCreatureSwishSeconds = 0.0;
	UPROPERTY(Transient) TObjectPtr<UAudioComponent> MoundBedVoice = nullptr;
	bool bMoundBedPlaying = false;
	double NextMoundBedUpdate = 0.0;
	UPROPERTY(Transient) TObjectPtr<UAcRuntimeSoundWave> Geese = nullptr;
	TWeakObjectPtr<UAudioComponent> GeeseVoice;
	float SecondsUntilGeese = -1.0f;
	UPROPERTY(Transient) TObjectPtr<UAcRuntimeSoundWave> Bed = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAudioComponent> BedVoice = nullptr;
	TArray<TWeakObjectPtr<UAudioComponent>> Voices;
	FAcSeasonStride Stride;
	FAcStepPace Pace;
	bool bOtherFoot = false;
	FAcFootfallClock Footfalls;
	int32 LastCrunch = INDEX_NONE;
	int32 LastScuff = INDEX_NONE;
	bool bBedActive = false;
	float WindLevel = 0.0f;
};
