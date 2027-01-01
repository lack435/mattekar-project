#pragma once

#include "Components/ActorComponent.h"
#include "AcAuthoredSurfaceTier.h"
#include "AcPlacedSleep.h"
#include "Containers/Map.h"
#include "Templates/Function.h"
#include "Util/AcPresentationAssetLoad.h"
#include "AcHoltburgPresentationComponent.generated.h"

class UStaticMeshComponent;
struct FAcEnvCell;
class UMeshComponent;
class UStaticMesh;
class UMaterialInterface;
class UAcTavernPresentation;
class UAcAssetLibrary;

/** No default: mesh callers must decide who supplies the source's lighting geometry. */
enum class EAcPresentationLighting : uint8
{
	/** The source keeps its lighting role; the addition takes the engine's default GI participation. */
	RetainSource,
	/** Shallow dressing over a source that stays drawn and in Lumen as its GI proxy: the addition
	 *  draws and casts shadows but adds no surface-cache cards or distance field (#4054). */
	SourceProxy,
	/** A replaced source whose own lighting geometry is wrong (an inward-facing room, whose distance field
	 *  reads solid outside it): it leaves Lumen while replaced and Classic restores it. */
	ReleaseSource,
	AuthoredArchitecture
};

/** Authored Holtburg presentation follows the lifetime of its streamed source. */
UCLASS()
class UAcHoltburgPresentationComponent final : public UActorComponent, public FAcPlacedSleeper
{
	GENERATED_BODY()
public:
	UAcHoltburgPresentationComponent();
	static void Attach(UStaticMeshComponent& Source, uint32 ModelOrShapeId, bool bExterior, uint32 FullCellId = 0);
	// Tavern-specific slots take precedence over the shared town interior treatment.
	static void AddSurface(UMeshComponent& Source, int32 Slot, UMaterialInterface* Material);
	static void ReconcileAcidPool(UStaticMeshComponent& Source, uint32 SetupId,
		bool bPlacedMesh, TWeakObjectPtr<UAcHoltburgPresentationComponent>& InOutOwner);
	/** A dungeon static that draws retail's acid sheet takes the shared pool, as a server hotspot does (#4977). */
	static void AttachPlacedAcidPool(UStaticMeshComponent& Source, uint32 SetupId);
	/** FirstSlotFinish belongs to this placement and follows surface quality independently of the shared mesh. */
	static UStaticMeshComponent* AddMesh(UMeshComponent& Source, UMeshComponent& Visual, UStaticMesh* Mesh,
		EAcPresentationLighting Lighting, FName Socket = NAME_None, const FTransform& Transform = FTransform::Identity,
		UMaterialInterface* FirstSlotFinish = nullptr);
	static void AddWallTorch(UStaticMeshComponent& Source, const FTransform& Transform,
		bool bStoneMount = false, float RangeMeters = 7.5f);
	/** Whether AddWallTorch's meshes are prepared: without them it mounts nothing. */
	static bool HasWallTorch(bool bStoneMount = false);
	/** Remove the wall torch AddWallTorch placed at Transform on Source: its meshes and flame light. */
	static void RemoveWallTorch(UStaticMeshComponent& Source, const FTransform& Transform);
	/** Whether a room is a cottage room (0x03480000) with no lamp of its own, and no retail lantern of the next
	 *  room already hangs by its beam (#10209). FindCell finds a cell of the room's landblock by its index. */
	static bool NeedsCottageLantern(const FAcEnvCell& Room, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
	/** Hang the lantern from the beam of a cottage room that needs one. */
	static void AddCottageLantern(UStaticMeshComponent& Source);
	static void ReplaceSource(UMeshComponent& Source, UStaticMesh* Mesh, EAcPresentationLighting Lighting);
	/**
	 * A doorway another owner can take over (#4252: a kit door brings its own fitted surround). Its
	 * open dressing (bClosedVariant false: an earth mouth's collar and the body seated behind it)
	 * draws until the doorway is claimed; its closed variant (a body that meets the retained wall cut)
	 * draws only while it is claimed. One doorway per source.
	 */
	static void MarkDoorway(UStaticMeshComponent& Addition, bool bClosedVariant);
	static bool IsDoorwayOpening(const UStaticMeshComponent& Addition);
	/** Claim (or hand back) the doorway that Opening, one of its open additions, belongs to. */
	static void SetDoorwayClaimed(UStaticMeshComponent& Opening, bool bClaimed);
	/** Whether Source is drawn: visible itself, or hidden by ReplaceSource while its replacement shows. */
	static bool IsDrawn(const UMeshComponent& Source);
	/** Whether Source's presentation is shown now: applied under Remastered World Art, additions drawn. */
	static bool IsPresented(const UMeshComponent& Source);
	/** Whether a town remaster draws its own model in Source's place (ReplaceSource), whatever World Art shows. */
	static bool ReplacesSource(const UMeshComponent& Source);
	/** Visit every addition World draws now. */
	static void ForEachDrawnAddition(const UWorld& World, TFunctionRef<void(UStaticMeshComponent&)> Visit);
	/** Remastered oak rig or round wall sign. Unsupported faces retain the retail sign. */
	static void AttachShopSign(UMeshComponent& Source, uint32 SetupId, uint32 FaceTexture,
		FName Socket = NAME_None);
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
	uint32 GetSleepSignature() const override;
private:
	friend class FAcPresentationSettleTest;
	friend class FAcPlacedSleepBuildingTest;
	friend class FAcMaskedSourceShadowTest;
	friend class FAcCourtyardPavingTest;
	friend class FAcInlandFortressTest;
	friend class FAcAscendingTowersTest;
	friend class FAcTornTowerTest;
	friend class FAcSummitTowerTest;
	friend class FAcCrownedShrineTest;
	friend class FAcEarthTunnelTest;
	friend class FAcOlthoiLightOrganTest;
	friend class FAcOlthoiWholeRoomLightTest;
	friend class FAcOlthoiHiveDripstoneTest;
	friend class FAcOlthoiGalleryTest;
	friend class FAcOlthoiCeilingTest;
	friend class FAcSandEntrancePresentationTest;
	friend class FAcEarthPlasterTest;
	friend class FAcEarthAlcoveTest;
	friend class FAcEarthDoorReducerTest;
	friend class FAcEarthCrossingTest;
	friend class FAcArchitectureLightingTest;
	friend class FAcArcanumTest;
	friend class FAcGharundimBazaarTest;
	friend class FAcGharundimTerraceTest;
	friend class FAcGharundimBazaarInteriorTest;
	friend class FAcGharundimTerraceInteriorTest;
	friend class FAcGharundimSmithTest;
	friend class FAcGharundimF38Test;
	friend class FAcGharundimArcanumTest;
	friend class FAcGharundimTowerHouseTest;
	friend class FAcShoSmithTest;
	friend class FAcShoTraderTest;
	friend class FAcShoArchmageTest;
	friend class FAcShoInnTest;
	friend class FAcShoBlackSwanTest;
	friend class FAcShoTowerTest;
	friend class FAcShoJewelerTest;
	friend class FAcShoGrocerTest;
	friend class FAcShoArcanumTest;
	friend class FAcShoArcanumBTest;
	friend class FAcShoArcanumCTest;
	friend class FAcShoFletcherTest;
	friend class FAcShoScribeTest;
	friend class FAcShoGateTest;
	friend class FAcShoFencesTest;
	friend class FAcGharundimTentTest;
	friend class FAcGharundimCaveTest;
	friend class FAcFurnishedChamberTest;
	friend class FAcFurnishedChamberDoorTest;
	friend class FAcDungeonArchTest;
	friend class FAcDungeonRegionTest;
	friend class FAcSharedFortificationsTest;
	friend class FAcCastleFortificationsTest;
	friend class FAcRiverBridgeTest;
	friend class FAcTownWallTorchesTest;
	friend class FAcCottageLanternTest;
	friend class FAcGrocerSignAttachmentTest;
	friend class FAcGeneralStoreTest;
	friend class FAcSharedTownArtTest;
	friend class FAcBronzeMonumentTest;
	friend class FAcAdvocateMemorialTest;
	friend class FAcTraderShackTest;
	friend class FAcDryreachCottageTest;
	friend class FAcLogCottageTest;
	friend class FAcCanvasPavilionTest;
	friend class FAcTowerHouseTest;
	friend class FAcSmithUpperRoomTest;
	friend class FAcFletcherUpperRoomTest;
	friend class FAcTailorRoomsTest;
	friend class FAcMageRoomsTest;
	friend class FAcSmithExteriorTest;
	friend class FAcTavernPrefabTest;
	friend class FAcCottagePrefabTest;
	friend class FAcSharedBuildingTest;
	friend class FAcAluvianPlasterTest;
	friend class FAcHoltburgTradePropsTest;
	friend class FAcPresentationSurfaceTierTest;
	friend class FAcPresentationSurfaceSlotTest;
	friend class FAcAuthoredSurfaceTierTest;
	friend class FAcPresentationCameraCollisionTest;
	friend class FAcCragstoneAnimatedSurfaceTest;
	friend class FAcCragstoneHallCameraTest;
	friend class FAcCragstoneFortTrialSourceReleaseTest;
	friend class FAcSharedSanctuaryExteriorTest;
	friend class FAcEmpyreanShelterTest;
	friend class FAcSanctuaryLighthouseTest;
	friend class FAcSanctuaryFloatingDiscTest;
	friend class FAcSanctuaryFloatingBridgesTest;
	friend class FAcSanctuaryFloatingPostsTest;
	friend class FAcSanctuaryLowShrineTest;
	friend class FAcSanctuaryLowInteriorTest;
	friend class FAcSanctuaryGuardianTest;
	friend class FAcEmpyreanTowerTest;
	friend class FAcFloatingSanctuaryTowerTest;
	friend class FAcLeaningSanctuaryTowerTest;
	friend class FAcSanctuaryDropWatchtowerTest;
	friend class FAcCoastalFortressTest;
	friend class FAcSteppedFortressTest;
	friend class FAcSanctuaryWatchtowerTest;
	friend class FAcSanctuarySpireTest;
	friend class FAcSanctuaryFortTest;
	friend class FAcSanctuaryFortStairTest;
	friend class FAcSanctuaryEarthenTest;
	friend class FAcSanctuaryFEReuseTest;
	friend class FAcSanctuaryDungeonTest;
	friend class FAcDrudgeHallTest;
	friend class FAcMossDungeonTest;
	friend class FAcDrudgeCitadelTest;
	friend class FAcTombRoomTest;
	friend class FAcTownBannersTest;
	friend class FAcTownNetworkScrollsTest;
	friend class FAcBuildingPictureTest;
	friend class FAcPalisadeTest;
	/** Apply (Remastered World Art) or restore the presentation, then draw or hide the additions. The
	 *  tick decides bEnabled from the rendition; owner tests call it directly, as a preview world has none. */
	void Present(bool bEnabled);
	void UpdateAdditions(bool bVisible);
	void UpdateSourceOcclusion(bool bEnabled);
	bool AreSourceSurfacesReplaced() const;
	void UpdateDungeonAmbient(bool bEnabled);
	/** Rebind additions and surfaces to the asset library's current tier materials. */
	void RefreshSurfaceTier(UAcAssetLibrary& Assets);
	/** Material is surface Index's authored material or a tier material applied for it. */
	bool IsOwnSurface(int32 Index, const UMaterialInterface* Material) const;
	/** Material is the weather wrapper surface Index wears, or the streamer's wrapper around its own
	 *  material (#2770). Held strongly per slot, so a wrapper the streamer retires while a fade covers
	 *  it is still never taken for the native original. */
	bool IsOwnWeather(int32 Index, const UMaterialInterface* Material) const;
	/** Put surface Index's material on its slot and let the streamer wrap an exterior finish. */
	void InstallSurface(int32 Index);
	void KeepWeather(int32 Index, UMaterialInterface* Wrapper);
	class UAcWorldStreamer* GetWeatherStreamer() const;
	TWeakObjectPtr<class UAcWorldStreamer> Streamer;
	FAcPresentationAssetLoad FixtureLoad;
	bool bAcidPoolPending = false;
	static UAcHoltburgPresentationComponent* CreateAcidPool(UStaticMeshComponent& SourceMesh);
	void FinishAcidPool();
	void RegisterAcidBanks();
	void UnregisterAcidBanks();
	void RefreshAcidBanks();
	UPROPERTY(Transient) TObjectPtr<class UMaterialInstanceDynamic> AcidSurface = nullptr;
	UPROPERTY(Transient) TObjectPtr<class URectLightComponent> AcidPoolLight = nullptr;
	FName GrocerSignSocket = NAME_None;
	bool bGrocerSignPending = false;
	void FinishGrocerSign();
	UPROPERTY(Transient) TObjectPtr<UMeshComponent> Source = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcTavernPresentation> Presentation = nullptr;
	UPROPERTY(Transient) TObjectPtr<class UAcSetupLightService> TorchService = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<class UPointLightComponent>> Torches;
	UPROPERTY(Transient) TObjectPtr<class UPointLightComponent> LanternLight = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UStaticMeshComponent>> Additions;
	UPROPERTY(Transient) TMap<TObjectPtr<UStaticMeshComponent>, TObjectPtr<UMaterialInterface>> AdditionFinishes;
	UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInterface>> OriginalMaterials;
	/** What each surface slot wears: the authored material at the current surface shader tier. */
	UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInterface>> Materials;
	UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInterface>> AuthoredMaterials;
	/** The weather wrapper each surface slot wears, if any (index-aligned with Slots once used). */
	UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInterface>> InstalledWeather;
	FAcAuthoredSurfaceTier SurfaceTier;
	TArray<int32> Slots;
	bool bApplied = false;
	bool bAdditionsVisible = false;
	/** A door has taken over this source's doorway (MarkDoorway). */
	bool bDoorwayClaimed = false;
	bool bReplaceSource = false;
	bool bSourceWasVisible = true;
	bool bSourceCastShadow = true;
	bool bSourceIndirectWhileHidden = false;
	bool bUseAddedMeshOcclusion = false;
	bool bArchitectureLightingValid = true;
	bool bSourceOcclusionSuppressed = false;
	bool bSourceDistanceFieldLighting = true;
	bool bSourceDynamicIndirectLighting = true;
	bool bSourceShadowSuppressed = false;
	bool bSourceDynamicShadow = true;
	bool bSourceDungeonAmbient = false;
	bool bSourceLightingChannel0 = true;
	bool bSourceLightingChannel1 = false;
	/** The source took the prop receiver (an authored static) before it was marked architecture. */
	bool bSourcePropAmbient = false;
	/** The replaced source blocked the camera before it handed the camera to its replacement. */
	bool bSourceBlockedCamera = false;
	TArray<float> LastPrimitiveData;
	/** AreSourceSurfacesReplaced's last answer and the slot materials it read. It walks every slot and
	 *  the tick asks each frame, but the answer changes only with a slot's material or this owner's own
	 *  surfaces (RefreshSurfaceTier, KeepWeather), which clear bReplacedCheckValid (#4568). */
	mutable TArray<TWeakObjectPtr<UMaterialInterface>> ReplacedCheckMaterials;
	mutable bool bReplacedCheckValid = false;
	mutable bool bReplacedCheckResult = false;
	/** Every slot that check read wears a masked-away finish: the source draws nothing at all. */
	mutable bool bReplacedCheckMasked = false;
	uint32 ShopSignTexture = 0;
	UPointLightComponent* AddFixtureLight(UStaticMeshComponent& SourceMesh, const FVector& Location,
		const FLinearColor& Color, float RangeMeters = 7.5f);
	void Restore();
	/** Material is one of the masks (M_hidden, M_NativeHidden, ...): masked, with an opacity mask of 0. */
	static bool IsMaskedAway(const UMaterialInterface* Material);
	void UpdateSourceShadow(bool bEnabled);
	static void OnFieldShadowsChanged(class IConsoleVariable*);

	/** Settle and sleep (#4568): a town owns about a thousand of these, and most only reconcile state
	 *  that changes on discrete events (rendition, surface tier, a fade, late dressing, visibility).
	 *  An owner whose SettleSignature has not changed for SettleAfterSeconds ticks at SettledInterval;
	 *  any change it finds, or a Wake from a new mesh, surface or doorway claim, returns it to its
	 *  active interval. Owners that animate (torch flicker, the cottage lantern glow) or still finish a
	 *  load never settle. A settled owner with nothing to follow then sleeps (FAcPlacedSleeper). */
	uint32 SettleSignature() const;
	bool IsAnimating() const;
	void UpdateSettle(float DeltaTime);
	void Wake();
	/** The interval while active: every frame, or 0.25 s for a material-only owner (AddSurface). */
	float ActiveTickInterval = 0.0f;
	float QuietSeconds = 0.0f;
	uint32 LastSettleSignature = 0;
	bool bSettled = false;
};
