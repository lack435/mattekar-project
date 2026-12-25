#pragma once

#include "AcDomain.h"
#include "Util/AcWinterFestive.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "AcWinterFestiveDomain.generated.h"

struct FAcPlacedContentCount;
struct FStreamableHandle;

class AActor;
class UAcAssetLibrary;
class UAcEffectsDomain;
class UAcObjectMirror;
struct AcBridgeFrame;
class UAcSeasonDomain;
class UAcWorldStreamer;
class UMaterialInterface;
class UPointLightComponent;
class USceneComponent;
class UStaticMeshComponent;

/**
 * Winter's festive layer (ADR 0062 section 7, #7916). While Winter is effective it stands the curated festive
 * placements (Resources/Seasons/winter_festive_v1.json) in every built landblock that has some: existing
 * remastered props with their own lights, cosmetic and local, with no collision, so they never block the camera
 * and nothing can pick them. And it lights the towns' windows: each surface building room carries a dark winter
 * lamp (UAcWinterWindowLightComponent), which this brings up from late afternoon through the night, and holds
 * dark while the player is indoors. Original View and Classic/Restored World Art
 * stand nothing and light nothing. Registered after the streamer, whose built landblocks it reads.
 *
 * A hosted row (#7982) dresses a live retail placement in place: its piece hangs at a mount point in the host's
 * frame, stands only while that host is streamed and drawn (and the named remastered part of it, where the row
 * names one), and comes down with it, so a missing or unloaded host leaves nothing floating. Its light follows the
 * eased Winter weight. The same mounts serve unlit Spring, Autumn and Default dressing. Default fades out
 * before the seasonal meshes appear at the midpoint of the ease. It never collides and nothing picks it.
 */
UCLASS()
class UAcWinterFestiveDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	//~ UAcDomain
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	bool DrawsCharacterScene() const override { return true; }
	void OnBridgeLost() override;
	bool IsWorldPresentationDomain() const override { return true; }

	/** Only outdoor placements offer panes. Room shells using the same glass keep their own finish. */
	void RegisterExteriorGlass(UStaticMeshComponent& Mesh);
	/** Rebase standing festive actors onto the active surface shader tier. */
	void RefreshSurfaceShaderMaterials(UAcWorldStreamer& InStreamer);
	float GetWindowWeight() const { return WindowWeight; }

	/** Reads the festive data again; what stood is taken down and stands anew on the next tick. */
	void LoadPlacements();
	/** Authoring (ac.Seasons.FestiveMount): on the next tick, log the mount point in the frame of the host of
	 *  HostModelId nearest the landblock-local AC point At, for a hosted row's mount. */
	void RequestMount(uint32 Landblock, uint32 HostModelId, FName Part, const FVector& At);
	/** The ac.Seasons.Festive line: placements loaded and standing, window lamps and their weight. */
	FString DescribeStatus() const;
	/** Adds Landblock's rows to OutCount (#9563): a hosted row counts where its host is drawn. Frame names the mirrored
	 *  hosts. */
	void CountPlaced(uint32 Landblock, const AcBridgeFrame* Frame, FAcPlacedContentCount& OutCount);

private:
	/** Whether a hosted row belongs to the season as the last tick had it. */
	static bool IsRowInSeason(const AcWinterFestive::FPlacement& Row, EAcSeason Active, float Weight, bool bAllowDefault);
	/** Why a hosted row whose host is drawn has no piece. */
	FString DescribeMissing(const AcWinterFestive::FPlacement& Row, const USceneComponent& HostRoot) const;
	void TickPlacements(EAcSeason Active, float Weight, bool bAllowDefault);
	void TickWindows(const FAcFrameContextV2& Ctx, bool bWinter, float Dt);
	void ApplyWindows(float Weight);
	AActor* Spawn(const AcWinterFestive::FPlacement& Placement);
	void Reconcile(TFunctionRef<bool(uint32)> IsWanted,
		TFunctionRef<AActor*(const AcWinterFestive::FPlacement&)> SpawnActor);
	void ReconcileHosted(EAcSeason Active, float Weight, bool bAllowDefault, TFunctionRef<bool(uint32)> IsWanted,
		TFunctionRef<USceneComponent*(const AcWinterFestive::FPlacement&)> FindAnchor,
		TFunctionRef<AActor*(const AcWinterFestive::FPlacement&, USceneComponent&)> SpawnActor);
	/** The live host component a hosted row hangs on (its named part; the root only for an authoring probe that
	 *  names none), or null. A host is a
	 *  server object the mirror draws (the Holtburg well) or a static placement the streamer built. */
	USceneComponent* FindHostAnchor(const AcWinterFestive::FPlacement& Placement) const;
	AActor* SpawnHosted(const AcWinterFestive::FPlacement& Placement, USceneComponent& Anchor);
	FString DescribeMount(const AcWinterFestive::FPlacement& Probe) const;
	/** What a hosted row calls this component (FHost::Part), the same in the editor and a packaged game; none for a
	 *  component with nothing but generated names. */
	static FName HostPartName(const USceneComponent& Component);
	static USceneComponent* FindHostPart(const AActor& Host, FName Part);
	static bool IsAnchorShown(const USceneComponent& Anchor);
	struct FHostedPieceState
	{
		bool bInitialized = false;
		bool bShownApplied = false;
		bool bShown = false;
		bool bLitApplied = false;
		float BaseIntensityCd = 0.0f;
		float DuskFraction = 0.0f;
		float FlickerPhase = 0.0f;
		uint32 FlickerSlot = 0;
		float LastEffective = -1.0f;
		float LastFlickerStrength = -1.0f;
		float LastGlowComp = -1.0f;
		TWeakObjectPtr<UPointLightComponent> Light;
		TArray<TWeakObjectPtr<UStaticMeshComponent>, TInlineAllocator<2>> GlowMeshes;
		TArray<TWeakObjectPtr<USceneComponent>, TInlineAllocator<4>> Meshes;
	};
	void InitHostedPieceState(AActor& Piece, const AcWinterFestive::FPlacement& Placement,
		const USceneComponent* Anchor, FHostedPieceState& OutState);
	static void ApplyHostedWeight(AActor& Piece, FHostedPieceState& State, float Weight, float LitFraction,
		float FlickerStrength, uint32 FlickerStride, uint32 CurrentFlickerSlot, float GlowExposureComp);
	void DestroyAll();
	friend class FAcPlacedContentFestiveTest;
	friend class FAcWinterFestiveHostPartTest;
	friend class FAcWinterFestiveHostedTest;
	friend class FAcWinterFestiveLanternLightTest;
	friend class FAcWinterFestiveLifecycleTest;

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcSeasonDomain> Season = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcWorldStreamer> Streamer = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcAssetLibrary> Assets = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcEffectsDomain> Effects = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcObjectMirror> Mirror = nullptr;
	/** This tick's bridge frame, whose objects name the mirrored hosts; null outside TickDomain. */
	const struct AcBridgeFrame* TickFrame = nullptr;
	TOptional<AcWinterFestive::FPlacement> MountRequest;

	TArray<AcWinterFestive::FPlacement> Placements;
	/** Each placement's actor while it stands (parallel to Placements). */
	TArray<TWeakObjectPtr<AActor>> Standing;
	/** Each hosted placement's host component while its piece stands (parallel to Placements). */
	TArray<TWeakObjectPtr<USceneComponent>> Anchors;
	/** Each hosted placement's cached light, glow meshes, schedule and flicker state (parallel to Placements). */
	TArray<FHostedPieceState> HostedPieces;
	/** The season the last tick placed for. */
	EAcSeason PlacedSeason = EAcSeason::Default;
	float PlacedWeight = 0.0f;
	bool bPlacedDefault = false;
	uint32 FlickerTick = 0;
	/** Counts ticks, for spreading the pieces that go up as a season starts (AcWinterFestive::SpawnSpreadTicks). */
	uint32 SpawnTick = 0;
	uint32 NextFlickerSlot = 0;
	/** Async mesh loads for hosted festive pieces so world entry never stalls on LoadObject (#8357). */
	TMap<FSoftObjectPath, TSharedPtr<FStreamableHandle>> HostedMeshLoads;
	struct FPane
	{
		TWeakObjectPtr<UStaticMeshComponent> Mesh;
		int32 Slot = 0;
		bool bPaper = false;
		bool bApplied = false;
	};
	TArray<FPane> Panes;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> GlassGlow = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> ScreenGlow = nullptr;

	float WindowWeight = 0.0f;
	int32 LitWindows = 0;
};
