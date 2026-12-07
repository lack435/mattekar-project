#pragma once

#include "Async/Future.h"
#include "Templates/SharedPointer.h"
#include "Templates/Tuple.h"
#include "UObject/Object.h"
#include "AcWeatherAudioRenderer.generated.h"

struct FAcFrameContextV2;
class UAcWeatherDomain;
class USoundClass;
class UAudioComponent;
class UAcRuntimeSoundWave;
class FAcWeatherSoundBank;

// Renders Mattekar's own weather soundscape on the Weather bus (ADR 0025): a looping rain bed (volume from
// the rain seam, low-pass from shelter) and thunder one-shots drained from the weather domain's trigger
// queue and played at their DUE time. Independent of the client-sound REPLAY ownership: it plays whenever
// weather is active, gated only by the audible-owner flag the domain passes in.
//
// The sounds are prepared recordings (FAcWeatherSoundBank, #2851) loaded off the game thread when the
// renderer is created. Until that load lands -- or if it fails -- the rig still runs every gate, drains and
// schedules thunder, and stops cleanly; it just has nothing to play, and audio readiness never waits on it.
//
// UAcAudioDomain OWNS a single instance (NewObject in Initialize) and drives it each tick through thin
// null-safe delegators. The persistent rain component is held as a UPROPERTY TObjectPtr so it stays GC-rooted.
UCLASS()
class UAcWeatherAudioRenderer : public UObject
{
	GENERATED_BODY()

public:
	// Start loading the weather recordings on the thread pool. UAcAudioDomain calls this once at Initialize.
	void BeginLoadSounds();

	// Drive the rain bed + drain/schedule/render thunder for one tick.
	// bMattekarAudible gates whether Mattekar renders weather audio (REPLAY Active or DirectPending);
	// WeatherBus is the authored Weather sound class (may be null -> fail closed: drain + stop). Weather
	// may be null (guarded). All producer-queue draining happens through Weather's public seam.
	void Update(const FAcFrameContextV2& Ctx, UAcWeatherDomain* Weather, USoundClass* WeatherBus,
		bool bMattekarAudible);

	// Stop the rain bed (component kept, reusable) + clear scheduled thunder + stop/destroy in-progress
	// thunder. Epoch-neutral; called on out-of-world / reset guard paths.
	void Stop();

	// Full teardown for UAcAudioDomain::Deinitialize: Stop() + destroy the persistent rain component.
	void Reset();

	// Drop the last-seen weather epoch so a reconnect re-baselines the rig (UAcAudioDomain::OnBridgeLost).
	void ResetEpoch() { WeatherAudioEpoch = 0; }

	// Diagnostics (no external readers today; retained for parity + future MCP cross-check).
	uint64 GetThundersRendered() const { return ThundersRendered; }
	uint64 GetThunderInFlightOverflow() const { return ThunderInFlightOverflow; }
	int32  GetPendingThunderCount() const { return PendingThunder.Num(); }
	bool   IsRainPlaying() const { return bWeatherRainPlaying; }

private:
	// Stop() + DestroyComponent() every tracked thunder one-shot, then clear the list.
	void StopActiveThunder();

	// Turn a finished bank load into runtime waves (game thread). No-op until the load completes.
	void ConsumeLoadedSounds();

	using FBankPtr = TSharedPtr<const FAcWeatherSoundBank, ESPMode::ThreadSafe>;
	TFuture<TPair<FBankPtr, FString>> PendingBank;
	UPROPERTY(Transient) TObjectPtr<UAcRuntimeSoundWave> RainLoopSound = nullptr;      // looping rain bed
	UPROPERTY(Transient) TArray<TObjectPtr<UAcRuntimeSoundWave>> ThunderNearSounds;   // sharp cracks
	UPROPERTY(Transient) TArray<TObjectPtr<UAcRuntimeSoundWave>> ThunderFarSounds;    // rolling rumbles
	UPROPERTY(Transient) TObjectPtr<UAudioComponent> WeatherRainAudio = nullptr; // the rain voice on the Weather bus

	// Audio's own scalar mirror of a scheduled thunder (drained from the weather trigger queue), rendered
	// at DueSeconds (weather clock) on the Weather bus.
	struct FAcScheduledThunder
	{
		float  DueSeconds = 0.0f; // weather clock at which to sound it (strike + distance delay)
		float  DistanceMeters = 0.0f; // bolt distance: picks the near/far take and the air low-pass
		float  Exposure = 1.0f;   // exterior exposure sampled at strike
		bool   bReduced = false;  // reduced-flashes state at strike (quieter)
		uint32 Seq = 0;           // producer trigger sequence (diagnostics / exactly-once)
		uint32 Epoch = 0;         // weather epoch the strike belongs to
	};
	static constexpr int32 kThunderInFlightCap = 8; // max scheduled thunders (ADR sec/plan bound; overflow = anomaly)
	TArray<FAcScheduledThunder> PendingThunder;
	// Currently-sounding thunder one-shots, so Stop() can silence them on a reset / when weather becomes
	// ineligible (they set bAutoDestroy=true, so finished ones self-reap -- we prune stale refs).
	TArray<TWeakObjectPtr<UAudioComponent>> ActiveThunder;
	uint32 WeatherAudioEpoch = 0;      // last weather epoch seen; a change clears the rig + pending
	uint64 ThundersRendered = 0;       // thunders actually sounded (diagnostics)
	uint64 ThunderInFlightOverflow = 0;// scheduled-list overflow (counted anomaly, never in-spec)
	bool   bWeatherRainPlaying = false;
};
