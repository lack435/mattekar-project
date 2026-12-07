#pragma once

#include "AcDomain.h"
#include "AcMusicParameters.h"
#include "AcMusicLabState.h"
#include "AcPresentationFrame.h"
#include "AcUiModel.h"
#include "Templates/SharedPointer.h"
#include "AcMusicDomain.generated.h"

namespace Audio
{
	class FSoundWavePCMWriter;
}

class AActor;
class UAcAssetLibrary;
class UAcAudioDomain;
class UAcLegacyViewDomain;
class UAcMusicSynthComponent;
class UAcUiModel;
class UAcWorldStreamer;
class UAcMusicLabWidget;
class UAcUiWindowManager;
class USoundSubmix;
class FAcMusicCreatureTable;
class FAcMusicInteriorTable;
class FAcMusicNamedRegionTable;
class FAcMusicResidentTable;
struct FAcMusicTownCatalog;

/** Presentation-only conductor. Reads the already-published world and never writes gameplay. */
UCLASS()
class ACBRIDGE_API UAcMusicDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Context, float DeltaSeconds) override;
	void OnBridgeLost() override;
	// The subsystem calls this on a tick with no bridge frame, when no domain is dispatched: the retail
	// lobby shows before its client maps the section, and its main theme still plays (#7208).
	void TickWithoutFrame(UWorld* World, float DeltaSeconds);
	FString DescribeState() const;
	FAcMusicLabState GetLabState() const;
	void ApplyLabControls(const FAcMusicLabControls& Controls);
	void ResetLabControls();
	// LimitSeconds (1..60) stops the capture on its own, so a caller can wait on the recorder.
	bool SetRecording(bool bRecord, float LimitSeconds = 60.0f);

private:
#if WITH_DEV_AUTOMATION_TESTS
	friend class FAcUiWindowManagerHooksTest;
#endif
	bool EnsureSynth(UWorld& World);
	void DestroySynth();
	bool IsLobbyScreenUp() const;
	// The score's biome, and which interior score plays when that is Interior.
	EAcMusicBiome ResolveBiome(const FAcFrameContextV2& Context, EAcMusicInterior& OutInterior) const;
	// The smallest shore ring (AcMusicShoreRings) with water on it, or a larger value when none has.
	float FindNearestWaterMeters(uint32 Landblock, const FVector& AcLocalOrigin) const;
	void RegisterWindowHooks(UAcUiWindowManager& WindowManager);
	bool OpenLab();
	void CloseLab();
	bool ToggleLab();
	void TickLab(float DeltaSeconds);
	void FinishRecordingExport();
	// An attack on the character (a hit, an evade, a spell's damage or a resisted spell): the
	// combat record the next sample turns into tension.
	UFUNCTION()
	void HandleCombatHit(const FAcUiCombatHit& Hit);

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcMusicLabWidget> LabWidget = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<USoundSubmix> RecordingBus = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UAcAudioDomain> Audio = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcLegacyViewDomain> LegacyView = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiModel> UiModel = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcWorldStreamer> Streamer = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcAssetLibrary> Assets = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<AActor> MusicActor = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcMusicSynthComponent> Synth = nullptr;

	FAcMusicParameters Parameters{};
	// The presentation epoch Parameters.Biome was resolved in; the coast holds only within it.
	FPresentationSourceEpochV1 BiomeEpoch{};
	float SmoothedDanger = 0.0f;
	float SmoothedTownActivity = 0.0f;
	// Whether the last sample stood at an open-air wedding venue (its edge holds a little longer).
	bool bAtOpenAirWedding = false;
	// The biome the last sample resolved, before an open-air venue's override: the coast's hold
	// follows where the player stands, not the venue.
	EAcMusicBiome ResolvedBiome = EAcMusicBiome::Grassland;
	TSharedPtr<const FAcMusicTownCatalog> TownCatalog = nullptr;
	TSharedPtr<const FAcMusicCreatureTable> CreatureTable = nullptr;
	TSharedPtr<const FAcMusicInteriorTable> InteriorTable = nullptr;
	TSharedPtr<const FAcMusicResidentTable> ResidentTable = nullptr;
	TSharedPtr<const FAcMusicNamedRegionTable> NamedRegionTable = nullptr;
	float SampleCountdown = 0.0f;
	int32 NearbyCreatures = 0;
	// The last sampled health (-1 when unknown), whether a combat record shows an attack on the
	// character since that sample, and the fading tension from being attacked.
	int32 LastHealth = -1;
	bool bAttackedSinceSample = false;
	float DamageDanger = 0.0f;
	uint32 PlayerId = 0;
	bool bLoggedRouteFailure = false;
	bool bRecording = false;
	bool bSavingRecording = false;
	float RecordingSeconds = 0.0f;
	float RecordingLimitSeconds = 60.0f;
	uint64 RecordingMissingSamplesAtStart = 0;
	int32 RecordingMaxVoices = 0;
	float LabRefreshCountdown = 0.0f;
	double RecordingExportStarted = 0.0;
	double RecordingStarted = 0.0;
	int64 RecordingMinimumFileBytes = 0;
	TSharedPtr<Audio::FSoundWavePCMWriter> RecordingWriter = nullptr;
	FString RecordingName{};
	FString RecordingDirectory{};
	// The audition report for the take being saved, written beside its WAV once it lands.
	FString PendingRecordingReport{};
	FString LastRecordingPath{};
	FText LabStatus{};
};
