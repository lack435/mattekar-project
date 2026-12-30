#pragma once

#include "AcDomain.h"
#include "AcSeasonSchedule.h"
#include "AcSeasonTypes.h"
#include "Delegates/Delegate.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Util/AcPresentationAssetLoad.h"
#include "AcSeasonDomain.generated.h"

class IConsoleVariable;
class UAcAssetLibrary;
class UAcBridgeSubsystem;
class UAcLegacyViewDomain;
class UMaterialParameterCollection;
class UWorld;


/** What the effective season resolves from. Each is cheap to read, so the domain compares them every tick. */
struct FAcSeasonInputs
{
	/** The season the applied setting asks for now: the schedule's presented season (ADR 0062 section 11). */
	EAcSeason Setting = EAcSeason::Default;
	/** ac.Seasons.Available: the test-channel switch. */
	bool bAvailable = false;
	/** Original View is presenting (or entering): it always reads Default. */
	bool bOriginalView = false;
	/** The requested World Art terrain rendition is Remastered. */
	bool bRemasteredWorldArt = false;
	/** ac.Seasons.ForceWinter: -1 authored, 0 off, 1 on (lookdev; the switch and Original View still win). */
	int32 ForceWinter = -1;
	/** ac.Seasons.ForceSpring: the same for Spring; 1 takes precedence over ForceWinter. */
	int32 ForceSpring = -1;
	/** ac.Seasons.ForceAutumn: the same for Autumn; 1 takes precedence over ForceSpring and ForceWinter. */
	int32 ForceAutumn = -1;
	/** Entirely tropical islands always show Default, including during look development. */
	bool bTropicalIsland = false;

	bool HasSameOverrides(const FAcSeasonInputs& Other) const
	{
		return ForceWinter == Other.ForceWinter && ForceSpring == Other.ForceSpring &&
			ForceAutumn == Other.ForceAutumn;
	}

	bool operator==(const FAcSeasonInputs& Other) const
	{
		return Setting == Other.Setting && bAvailable == Other.bAvailable &&
			bOriginalView == Other.bOriginalView && bRemasteredWorldArt == Other.bRemasteredWorldArt &&
			bTropicalIsland == Other.bTropicalIsland && HasSameOverrides(Other);
	}
	bool operator!=(const FAcSeasonInputs& Other) const { return !(*this == Other); }
};

DECLARE_MULTICAST_DELEGATE_OneParam(FAcSeasonChanged, EAcSeason /*EffectiveSeason*/);

/**
 * The season's light (ADR 0062 section 9, #7939): what the effective season asks of the world's light, published by
 * UAcSeasonDomain and applied by the lighting domain, which stays the one writer of the sky light and the grade
 * volumes (as it applies the weather's overlay). The default is the identity: Default (and Original View) changes
 * nothing.
 */
struct FAcSeasonLightingOverlay
{
	/** The winter grade's strength, 0..1 (M_AcWinterGrade): cooler shadows, muted greens, a paler cool horizon. */
	float GradeStrength = 0.0f;
	/** Day and night colours of outdoor sky fill. Spring leaves moonlight alone. */
	FLinearColor AmbientTint = FLinearColor::White;
	FLinearColor AmbientTintNight = FLinearColor::White;
	/** Multiplies the outdoor sky ambient's intensity by day: the lift of light thrown back by sunlit snow. */
	float AmbientScale = 1.0f;
	/** The same lift at night (the lighting controller's night blend): moonlit snow throws back far less. */
	float AmbientScaleNight = 1.0f;

	bool IsIdentity() const
	{
		return GradeStrength <= 0.0f && AmbientTint == FLinearColor::White && AmbientTintNight == FLinearColor::White &&
			AmbientScale == 1.0f && AmbientScaleNight == 1.0f;
	}

	/** Blend this overlay toward the identity by Weight (0 = Default, 1 = full; values outside [0,1] clamp). */
	FAcSeasonLightingOverlay Scaled(float Weight) const
	{
		const float Clamped = FMath::Clamp(Weight, 0.0f, 1.0f);
		if (Clamped <= 0.0f)
		{
			return FAcSeasonLightingOverlay{};
		}
		if (Clamped >= 1.0f)
		{
			return *this;
		}
		FAcSeasonLightingOverlay Result;
		Result.GradeStrength = GradeStrength * Clamped;
		Result.AmbientTint = FMath::Lerp(FLinearColor::White, AmbientTint, Clamped);
		Result.AmbientTintNight = FMath::Lerp(FLinearColor::White, AmbientTintNight, Clamped);
		Result.AmbientScale = FMath::Lerp(1.0f, AmbientScale, Clamped);
		Result.AmbientScaleNight = FMath::Lerp(1.0f, AmbientScaleNight, Clamped);
		return Result;
	}
};

namespace AcSeason
{
	/** Whether seasons are offered at all (ac.Seasons.Available): off hides the Season rows and reads Default. */
	bool IsAvailable();
	/** The effective season for Inputs. */
	EAcSeason Resolve(const FAcSeasonInputs& Inputs);
	/**
	 * Whether seasonal assets (AcSeasonAssets::PreloadPaths) are worth preloading under Inputs, now or after a
	 * Settings change (#8076): seasons are offered and the world is Remastered (or Winter or Autumn is forced). False
	 * keeps a player who cannot see a season paying nothing.
	 */
	bool ShouldPreloadAssets(const FAcSeasonInputs& Inputs);
	/**
	 * ac.Seasons.Available's startup default: on for the test and beta channels and in the editor, unless something (the
	 * player's ini, command line or console) has already set it; their setting also wins when read later. Returns
	 * whether it turned Variable on.
	 */
	bool ApplyAvailabilityDefault(IConsoleVariable& Variable, const FString& Channel, bool bIsEditor);
	/** Applies ApplyAvailabilityDefault to ac.Seasons.Available for this process (AcBridge module startup). */
	void ApplyAvailabilityStartupDefault();
	/** The season schedule's real clock: UTC now, moved by ac.Seasons.ScheduleClockOffsetHours (development). */
	FDateTime ScheduleNow();
	const TCHAR* LexToString(EAcSeason Season);
}

/**
 * The seasonal presentation layer's one owner (ADR 0062, #7911): resolves the effective season from the season
 * setting through its schedule (section 11), the test-channel switch, Original View and the World Art rendition, and
 * publishes it through a C++ API, a change delegate and one zero-default MPC_AcWorld scalar per season.
 * Default writes 0 to every season weight. The changes are cosmetic and local. Nothing reaches the
 * client. It reads only settings and presentation state, so it registers before every reader (the streamer, far
 * terrain, weather, surface response, biome dressing). The settings owner pushes the applied setting
 * (SetSeasonSetting); the other inputs are polled each tick and a change is published only when the result moves.
 */
UCLASS()
class ACBRIDGE_API UAcSeasonDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	//~ UAcDomain
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	bool DrawsCharacterScene() const override { return true; }

	/**
	 * The season whose content stands in the world (ADR 0062 section 8): a season from the frame it starts easing in
	 * until it has fully eased out, so a consumer that can only be on or off (a placement, a climate gate, a history
	 * fence) stands up before its material fades in and comes down after it has faded out. One season at a time:
	 * the outgoing weight reaches exactly 0 before the incoming season stands up.
	 */
	EAcSeason GetEffectiveSeason() const { return EffectiveSeason; }
	/** The season the inputs ask for; the effective season and the weights follow it through the ease. */
	EAcSeason GetTargetSeason() const { return TargetSeason; }
	/** Winter's weight in the presented world, 0..1: eased over ac.Seasons.EaseSeconds after a live toggle, else 0 or 1. */
	float GetWinterWeight() const { return EffectiveSeason == EAcSeason::Winter ? EffectiveWeight : 0.0f; }
	/** Spring's weight, the same way; 0 whenever Winter's is not. */
	float GetSpringWeight() const { return EffectiveSeason == EAcSeason::Spring ? EffectiveWeight : 0.0f; }
	/** Autumn's weight, zero until the outgoing season has finished fading. */
	float GetAutumnWeight() const { return EffectiveSeason == EAcSeason::Autumn ? EffectiveWeight : 0.0f; }
	/**
	 * The season the weather's snow climate and the snow history classify under: Winter while Winter's content
	 * stands, else Default. Spring and Autumn share Default's climate, shelter and snow history.
	 */
	EAcSeason GetSnowClimateSeason() const
	{
		return EffectiveSeason == EAcSeason::Winter ? EAcSeason::Winter : EAcSeason::Default;
	}
	/** Increments on every change of the effective season. */
	uint32 GetSeasonRevision() const { return SeasonRevision; }
	/** How much seasonal cover TerrainType takes in the effective season, 0..1; 0 everywhere for Default. */
	float GetTerrainCoverAffinity(uint8 TerrainType) const;
	/**
	 * Whether the season makes TerrainType in LandblockWord Snow climate for the weather paths (#7913): the weather's
	 * precipitation family, the surface snow gates and spatial samples. False outside Winter, for terrain the season
	 * leaves bare, and in a landblock that keeps its own climate (IsClimateProtectedLandblock) or that the Winter shelter
	 * protects (#8155: UAcWorldStreamer::IsWinterClimateProtected). The caller keeps the terrain's exported climate;
	 * this only adds Snow over None.
	 */
	bool IsSeasonalSnowClimate(uint8 TerrainType, uint32 LandblockWord) const;
	/** The desert basin, volcanic study and tropical islands keep their own climate in every season. */
	static bool IsClimateProtectedLandblock(uint32 LandblockWord);
	/** Rain and low sun soften Spring's fill. VerticalSun is the client's unnormalised sunlight Z. */
	FAcSeasonLightingOverlay GetLightingOverlay(float RainIntensity = 0.0f, float VerticalSun = 1.0f) const;
	/** The light of the places behind character select (#9476): Winter's, which they were lit in, whatever the season. */
	FAcSeasonLightingOverlay GetCharacterSceneLighting() const;
	/** Broadcast after every change of the effective season. */
	FAcSeasonChanged& OnSeasonChanged() { return SeasonChanged; }

	/** The applied season setting, pushed by the settings owner on Apply: a change it makes takes the quick ease. */
	void SetSeasonSetting(const FAcSeasonSetting& Setting);
	/**
	 * What the schedule asks for now (ADR 0062 section 11): the calendar season, why, and when it next turns, for the
	 * settings status line and the map.
	 */
	const AcSeasonSchedule::FResult& GetSchedule() const { return Schedule; }
	/** The inputs the effective season was last resolved from (character select's Seasons notice reads them, #8196). */
	const FAcSeasonInputs& GetInputs() const { return LastInputs; }
	/**
	 * What the schedule would ask for under Setting at UtcNow, with this world's Dereth clock and pin: Settings' status
	 * line describes the draft with it before it is applied.
	 */
	AcSeasonSchedule::FResult PreviewSchedule(const FAcSeasonSetting& Setting, const FDateTime& UtcNow) const;
	/**
	 * Re-reads the polled inputs now. Original View ticks after this domain, so it calls this once its presentation
	 * mode has settled for the frame; leaving Original View then restores Winter (and the MPC) on that same frame.
	 */
	void RefreshInputs();
	/** The ac.Seasons.Status line. */
	FString DescribeStatus() const;

#if WITH_DEV_AUTOMATION_TESTS
	/**
	 * Publish Inputs as though they had been gathered, without a world: as the player's change, or with bScheduled as
	 * the schedule turning (the slow ease).
	 */
	void PublishInputsForTesting(const FAcSeasonInputs& Gathered, bool bScheduled = false)
	{
		bPlayerChangePending = !bScheduled;
		ApplyInputs(Gathered);
		bPlayerChangePending = false;
	}
	/** Let a published change ease, as it does once the player is in a world. */
	void ArmEaseForTesting() { bEaseArmed = true; }
	/** Advance the ease by DeltaSeconds, as a tick does. */
	void AdvanceEaseForTesting(float DeltaSeconds) { AdvanceEase(DeltaSeconds); }
	/** Write the season's material driver to World's instance of Collection, as a tick does with MPC_AcWorld. */
	void WriteMaterialDriverForTesting(UWorld& World, UMaterialParameterCollection& Collection)
	{
		WriteMaterialDriverTo(World, Collection);
	}
	/** Read Ctx's Dereth clock, as a tick does. */
	void UpdateDerethClockForTesting(const FAcFrameContextV2& Ctx) { UpdateDerethClock(Ctx); }
	/** Run the preload state sync without a full frame tick. */
	void UpdatePreloadsForTesting() { UpdatePreloads(); }
	bool IsSpringPreloadRequestedForTesting() const { return SpringPreload.IsRequested(); }
#endif

private:
	FAcSeasonInputs GatherInputs() const;
	/** Evaluate the schedule for the current setting, clock and world. */
	AcSeasonSchedule::FResult EvaluateSchedule() const;
	/** Resolve Gathered into the target season: a live toggle eases toward it, anything else snaps (ADR 0062 section 8). */
	void Publish(const FAcSeasonInputs& Gathered);
	/** Publish Gathered when it differs from the last inputs; a pending player change first takes the quick pace. */
	void ApplyInputs(const FAcSeasonInputs& Gathered);
	/**
	 * Move the weight toward the target season: a season leaves the world when its weight reaches 0, and only then
	 * does the next stand up.
	 */
	void AdvanceEase(float DeltaSeconds);
	/** Make Season the effective season, publishing the change when it moved. */
	void SetEffectiveSeason(EAcSeason Season);
	/** Keep seasonal preload handles in sync with what is active or easing in. */
	void UpdatePreloads();
	/** Write the seasonal weights to this world's MPC_AcWorld instance. */
	void WriteMaterialDriver();
	/** Winter's light at Weight, less of it where the player's place is sheltered. */
	FAcSeasonLightingOverlay GetWinterLighting(float Weight) const;
	/** Read the session's calendar at this frame's game time. */
	void UpdateDerethClock(const FAcFrameContextV2& Ctx);
	/** Ease PlayerWinterShelter toward the shelter at the player's position. */
	void UpdatePlayerWinterShelter(const FAcFrameContextV2& Ctx, float Dt);
	/** Write the season weights to World's instance of Collection wherever the value it holds differs. */
	void WriteMaterialDriverTo(UWorld& World, UMaterialParameterCollection& Collection);
	/** Write one weight; false when the collection lacks Parameter. */
	bool WriteMaterialScalar(class UMaterialParameterCollectionInstance& Instance, FName Parameter, float Weight);

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcAssetLibrary> AssetLibrary = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcLegacyViewDomain> LegacyView = nullptr;

	FAcSeasonInputs LastInputs;
	FAcSeasonSetting SeasonSetting;
	/** The schedule at the last gather. */
	AcSeasonSchedule::FResult Schedule;
	/** The server's calendar at its last known game time, for the Dereth pace; unset before both are known. */
	TOptional<AcSeasonSchedule::FDerethClock> DerethClock;
	/** The session DerethClock was read in (FAcFrameContextV2::BridgeEpoch). */
	uint32 DerethClockEpoch = 0;
	/** Set by SetSeasonSetting until the next publish: the player asked for that change, so it takes the quick ease. */
	bool bPlayerChangePending = false;
	/** Set while an ease the player did not ask for runs: it takes ac.Seasons.ScheduleEaseSeconds. */
	bool bSchedulePace = false;
	EAcSeason EffectiveSeason = EAcSeason::Default;
	EAcSeason TargetSeason = EAcSeason::Default;
	/** The ease's linear progress of the effective season, 0..1; its weight is the smoothstep. */
	float EaseProgress = 0.0f;
	float EffectiveWeight = 0.0f;
	/**
	 * Set during a handoff between seasons. Each half (out, then in) takes half the ease time, so the
	 * whole handoff takes as long as a single toggle.
	 */
	bool bHandoffPace = false;
	/** Set while the player is in a world: only then does a toggle ease rather than snap. */
	bool bEaseArmed = false;
	/** The Winter shelter at the player (#8155), eased: a sheltered region keeps only a gentle cool grade. */
	float PlayerWinterShelter = 0.0f;
	bool bPlayerOnTropicalIsland = false;
	uint32 SeasonRevision = 0;
	FAcSeasonChanged SeasonChanged;

	TWeakObjectPtr<UMaterialParameterCollection> WrittenCollection;
	float WrittenWeight = 0.0f;
	bool bDriverWritten = false;
	bool bDriverParameterFound = false;
	/** Fixed seasonal assets (AcSeasonAssets::PreloadPaths), requested once AcSeason::ShouldPreloadAssets holds. */
	FAcPresentationAssetLoad SeasonPreload;
	/** Spring's flower and festive meshes, streamed while Spring is targeted or active and released once it leaves. */
	FAcPresentationAssetLoad SpringPreload;
};
