#pragma once

#include "AcAuthoredPropPolicy.h"
#include "AcPlacedSleep.h"
#include "Components/ActorComponent.h"
#include "Containers/ArrayView.h"
#include "Util/AcPresentationAssetLoad.h"
#include "UObject/StrongObjectPtr.h"
#include "Math/Color.h"
#include "AcAuthoredPropComponent.generated.h"

class UStaticMeshComponent;
class UPrimitiveComponent;
class UMeshComponent;
class UPointLightComponent;
class UMaterialInstanceDynamic;
class UAcParticlePrimitive;
class UInstancedStaticMeshComponent;
class UAcSetupLightService;
struct FAcPlacedContentCount;
enum class EAcLanternFixing : uint8;
namespace AcFire { struct FProfile; struct FPropFireLight; }

/** Global, identity-selected presentation overlay. The source retains all collision. */
UCLASS(Transient)
class UAcAuthoredPropComponent : public UActorComponent, public FAcPlacedSleeper
{
	GENERATED_BODY()
public:
	UAcAuthoredPropComponent();
	/** RoomShell is the env cell's shell holding Mesh: a fixture drawn only in a shown whole-room Olthoi
	 *  remaster (AcAuthoredProp::IsOlthoiRoomFixture) keeps its native visuals without one. MirrorObjectId is the
	 *  server object Mesh mirrors (0 for a placement): its flames are the client's native rows once its census owns
	 *  them, and the kit's fire follows those (#4615). */
	static void Attach(UMeshComponent& Mesh, uint32 ModelId, bool bResting = true, bool bNoDraw = false, uint32 WeenieClassId = 0,
		const UMeshComponent* RoomShell = nullptr, FName ChestFinish = NAME_None, uint32 MirrorObjectId = 0);
	static bool HasVisibleReplacement(const AActor& Owner, uint32 ModelId, const FVector& Location);
	/** The same test over an owner's replacements already gathered (one owner scan shared by its lights). */
	static bool HasVisibleReplacement(TConstArrayView<const UAcAuthoredPropComponent*> Replacements, uint32 ModelId,
		const FVector& Location);
	/** True while an authored prop holds this source at rest: a placed prop owns a resting object, and a
	 *  Remastered item (the same model, AcItemReplacementComponent) draws it only once it is held. */
	static bool ClaimsRestingSource(const UMeshComponent& Source);
	/** True while an applied authored prop on Owner settled its own parts onto a support (SettleOnTable),
	 *  so UAcRestingPropSettleComponent leaves it to that owner instead of double-moving (#8444). */
	static bool HasSettledSupport(const AActor& Owner);
	/** True when Owner carries a WallLantern prop (0x020001BC/0x020001BD) that is NOT held by wall/ceiling
	 *  ironwork, so UAcRestingPropSettleComponent may settle a barrel/table copy onto its support (#10305). */
	static bool IsUnheldStandingLantern(const AActor& Owner);
	/** True when Owner carries a lantern held by wall or ceiling ironwork (HoldLantern): must never drop (#10305). */
	static bool IsHeldLantern(const AActor& Owner);
	/** Whether this is a replacement part of furniture or another surface that carries props. */
	static bool IsSupportPart(const UPrimitiveComponent& Part);
	/** Recompute authored support settling on Owner after a nearby surface changed, clearing stale
	 *  table offsets and HasSettledSupport if the previous table hid or streamed out (#8444). */
	static void RefreshSettledSupport(AActor& Owner);
	/** Lights Owner's great standards again for where it stands now (UAcSetupLightService::SetOutdoorPlacement). */
	static void RefreshPlacementAmbient(const AActor& Owner);
	/** Hands a source back to a room-scoped remaster that draws its own model for it (the Gharu'ndim rooms' bench
	 *  and amphora): the global placed prop restores the source and leaves, so the two never draw together. */
	static void Release(UMeshComponent& Source);
	/** Raise the placed prop drawn for a flat floor decoration (a rug) by Cm, onto a furnished chamber's kit floor,
	 *  where a retail copy would otherwise be lifted over it (AcFurnishedChamber::AttachFloorDecoration). True when a
	 *  placed prop holds Source at rest. */
	static bool LiftResting(const UMeshComponent& Source, double Cm);
	/** The placed authored fireplace whose mouth holds this fire, if it has streamed in. */
	static UMeshComponent* FindFireplaceNear(const USceneComponent& Fire);
	/** The nearest placed kit that holds this fire as its own (a forge, the stone brazier, a log
	 *  stack; AcAuthoredProp::FireHostReachCm), with its identity; null where none has streamed in. OnlyRole: only a
	 *  kit of that role (a fire only it may hold, #4566), whatever other kit stands nearer. */
	static UMeshComponent* FindFireHostNear(const USceneComponent& Fire, uint32& OutIdentity,
		AcAuthoredProp::ERole OnlyRole = AcAuthoredProp::ERole::None);
	/** A placed kit of this role standing within ReachCm (across the ground) of Near, if one has streamed in. */
	static UMeshComponent* FindKitNear(const USceneComponent& Near, AcAuthoredProp::ERole Role, double ReachCm);
	/** One game fire held by a fireplace or brazier kit burns (or goes out): a fireplace's smoulder gives way while any
	 *  burns, and a brazier kit's own fire burns with them. Each fire speaks for itself (a coal brazier holds three). */
	static void SetFireplaceBurning(const UMeshComponent& Fireplace, const UObject& Fire, bool bBurning);
	/** A kit standing in another fixture's fire, whose lights stand inside it (the stone vat in a 0364 hearth's bed,
	 *  #4779): while bHolds its drawn parts cast no shadow, parts drawn since included; after, it gets back the shadows
	 *  this took. */
	static void SetHoldsFireLights(const UMeshComponent& Source, bool bHolds);
	/** Hang the chandelier drawn for Source this many sections of drop chain below its ceiling plate (#4281;
	 *  AcChandelierChain). Call after Attach; 0, the default, is retail's short chain. */
	static void SetChainSections(const UMeshComponent& Source, int32 Sections);
	/** Draw the lantern standing in for Source at Held (its world transform) on this ironwork, instead of loose in the
	 *  air where retail places it (#10209). Source, and so Original View, keeps retail's place. Call right after Attach. */
	static void HoldLantern(const UMeshComponent& Source, EAcLanternFixing Fixing, const FTransform& Held);
	/** Drive live AC palette hue rotation (CustomPrimitiveData 19 = cos*sat - 1, 20 = sin*sat) on a
	 *  palette-tinted baked prop (AcAuthoredProp::PaletteTintBase). */
	static void SetPaletteTint(const UMeshComponent& Source, float CosDelta, float SinFactor);
	/** Where the fitted setup's origin stands on a placement of Identity (its fitted Setup's bake against this
	 *  placement's own, from the corpus's part tables, or AcAuthoredProp::RestingPartFrameOverride's inverse), in UE
	 *  space: identity for a setup placed in its fitted frame. A kit mounts through it, and a bare
	 *  part lit as its setup (AcAuthoredProp::EffectsSetup) sets that setup's lights and program there. */
	static FTransform RestingMount(uint32 Identity);
	/** A newly ready Sho shell refits lamps that streamed before its authored geometry. */
	static void RefreshShoLanternMounts(UWorld& World);
	/** The mesh this overlay presents (a composite's part mesh, for a part with a kit of its own: #4467). */
	const UMeshComponent* GetSource() const { return Source; }
	/** Adds this prop to OutCount (#9563). */
	void CountPlaced(FAcPlacedContentCount& OutCount) const;
	uint32 GetSleepSignature() const override;
	void PostInitProperties() override;
	void TickComponent(float Dt, ELevelTick Type, FActorComponentTickFunction* Tick) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
	void ApplyWorldOffset(const FVector& InOffset, bool bWorldShift) override;

private:
	friend class FAcPlacedSleepPropTest;
	friend class FAcLanternSettleTest;
	friend class FAcStandingLanternTest;
	friend class FAcDungeonTimberTest;
	friend class FAcBareFixturesTest;
	friend class FAcStoneBrazierTest;
	friend class FAcCoalBrazierTest;
	friend class FAcCoalBrazierGameFireTest;
	friend class FAcSquareCoalPitLightTest;
	friend class FAcPropFireTest;
	friend class FAcFireplaceTwinLightTest;
	friend class FAcSharedFortificationsTest;
	friend class FAcEstateSignTest;
	friend class FAcRoadArrowSignTest;
	friend class FAcHelpMarkerTest;
	friend class FAcGreatStandardTest;
	friend class FAcAuthoredUndeadSlabTest;
	friend class FAcAuthoredEmpyreanTableBrokenTest;
	friend class FAcFishingPropsTest;
	friend class FAcAuthoredPropVisibilityTest;
	friend class FAcCookingForgeVisibilityTest;
	friend class FAcCrucibleForgePresentationTest;
	friend class FAcFixtureGlowEffectsOriginalTest;
	friend class FAcFletchingForgePresentationTest;
	friend class FAcAuthoredStoreSupportTest;
	friend class FAcAuthoredFloorDecorationLiftTest;
	friend class FAcAuthoredBareGfxMountTest;
	friend class FAcBareFixtureLightTest;
	friend class FAcWallLanternLightTest;
	friend class FAcGharundimLampTest;
	friend class FAcViamontianStreetLampTest;
	friend class FAcGharundimHangingLanternTest;
	friend class FAcGharundimSmithFurnaceTest;
	friend class FAcGharundimSmithStepsTest;
	friend class FAcShoFixtureTest;
	friend class FAcShoTraderLightTest;
	friend class FAcShoScribeLightTest;
	friend class FAcShoArchmageLightTest;
	friend class FAcShoInnLightTest;
	friend class FAcShoTowerLightTest;
	friend class FAcShoGrocerLightTest;
	friend class FAcSwampHearthFallbackTest;
	friend class FAcDefaultAnimatedPlacementTest;
	friend class FAcSettlementMarkerPropTest;
	friend class FAcFlamePillarPropTest;
	friend class FAcOlthoiAcidBasinTest;
	friend class FAcOlthoiAcidGeyserTest;
	friend class FAcOlthoiHiveDripstoneTest;
	friend class FAcChandelierFireTest;
	friend class FAcChandelierChainTest;
	friend class FAcFireplaceFireTest;
	friend class FAcHearthVatShadowTest;
	friend class FAcContainedWaterVesselTest;
	friend class FAcRestingPropSettleTest;
	friend struct FAcFireKitTestFixture;
	/**
	 * A part named like a source socket follows it. On a default-animated source the runtime rig's
	 * bones are PartNN (retail part order), so an authored windmill blade named Part02 turns with
	 * retail part 2, in that part's frame (the rig bakes part scale into its vertices, not the
	 * bone). Any other part rides the source's origin.
	 */
	static FName PartSocket(const UMeshComponent& Source, const FString& Part);
	UPROPERTY(Transient) TObjectPtr<UMeshComponent> Source = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UStaticMeshComponent>> Parts;
	UPROPERTY(Transient) TArray<TObjectPtr<UPointLightComponent>> Lights;
	UPROPERTY(Transient) TObjectPtr<UAcSetupLightService> HangingLanternService = nullptr;
	UPROPERTY(Transient) TObjectPtr<class UAcSettlementMarkerMotionComponent> MarkerMotion = nullptr;
	UPROPERTY(Transient) TObjectPtr<class UAcOlthoiAcidBasinMotion> AcidMotion = nullptr;
	UPROPERTY(Transient) TObjectPtr<class UAcOlthoiAcidGeyserMotion> GeyserMotion = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInstanceDynamic>> HeatMaterials;
	UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInstanceDynamic>> FlameMaterials;
	/** Fixture lights moved into an authored lantern's flame, with their retail relative location. */
	TMap<TWeakObjectPtr<UPointLightComponent>, FVector> NativeLightLocations;
	/** How the lamp's own housing shades its light (AcAuthoredPropCatalog::LightProfilePath), or null. */
	UPROPERTY(Transient) TObjectPtr<class UTextureLightProfile> LightProfile = nullptr;
	/** The lights wearing LightProfile, with their own relative rotation. */
	TMap<TWeakObjectPtr<UPointLightComponent>, FRotator> ProfiledLights;
	/** The parts SetHoldsFireLights took the shadow from, while another fixture's fire lights stand inside this kit. */
	TArray<TWeakObjectPtr<UStaticMeshComponent>> UnshadowedParts;
	TArray<TWeakObjectPtr<UAcParticlePrimitive>> FlamePrimitives;
	/** The chandelier's cups, each burning a kit fire in place of its retail flame: shown by
	 *  UpdateFlames while those flames are lit. Not a part: it draws nothing itself. */
	UPROPERTY(Transient) TObjectPtr<UInstancedStaticMeshComponent> FlameCups = nullptr;
	/** A chandelier's drop chain (#4281): ChainSections instances of the repeat unit between its ceiling eye and
	 *  its raised plate, swinging with the parts below the plate. Null on retail's short chain. */
	UPROPERTY(Transient) TObjectPtr<UInstancedStaticMeshComponent> DropChain = nullptr;
	int32 ChainSections = 0;
	/** What holds a retail lantern, and where, relative to Source (HoldLantern). */
	EAcLanternFixing LanternFixing{};
	TOptional<FTransform> LanternHeld;
	UPROPERTY(Transient) TArray<TObjectPtr<UStaticMeshComponent>> LanternIronwork;
	void LoadLanternIronwork();
	void ShowLanternIronwork(bool bShown);
	/** The chandelier hangs off its straight hang (UpdateChandelierSway). */
	bool bChandelierSwaying = false;
	UPROPERTY(Transient) TObjectPtr<class UMaterialParameterCollection> WindCollection = nullptr;
	/** The kit's fire a hearth burns itself, drawing nothing itself: a fireplace's low flames
	 *  while the game lights no fire in it, the swamp hearth's coal fire while its own is lit. */
	UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> HearthFire = nullptr;
	/** The held game fires burning now (SetFireplaceBurning); one destroyed without saying so drops out with its pointer. */
	TSet<TWeakObjectPtr<const UObject>> BurningGameFires;
	/** Whether any held game fire burns (IsFireplaceBurning prunes the ones that are gone). */
	bool IsFireplaceBurning();
	struct FStandingLight
	{
		TStrongObjectPtr<UMaterialInterface> Filter;
	};
	TMap<TWeakObjectPtr<UPointLightComponent>, FStandingLight> StandingLights;
	TArray<TWeakObjectPtr<UAcParticlePrimitive>> StandingFlames;
	TMap<TWeakObjectPtr<UPointLightComponent>, FVector> BrazierLightLocations;
	TArray<TWeakObjectPtr<UAcParticlePrimitive>> BrazierParticles;
	/** Retail emitters ReplaceRetailFlames hid, handed back when it stops. */
	TArray<TWeakObjectPtr<class UAcParticleComponent>> ReplacedEmitters;
	/** The server object the source mirrors, 0 for a placement (Attach). */
	uint32 MirrorObjectId = 0;
	/** The effects domain while the client's census owns the mirrored object's emitters, else null: then its flames are
	 *  native rows only, and the owner's emitters are gone. */
	const class UAcEffectsDomain* FindNativeFlames() const;
	/** Native lights the server left dark that ShowDarkLights shows while the kit's flame burns. */
	TArray<TWeakObjectPtr<UPointLightComponent>> ShownDarkLights;
	/** The fire kit's fires on this fixture: one (three for the coal brazier's bowls), or that many per instance
	 *  of instanced scenery. */
	UPROPERTY(Transient) TArray<TObjectPtr<class UAcFireComponent>> Fires;
	/** The firelight a lit prop with no native light casts (AcFire::FPropFire::OwnLight): one per placement. */
	UPROPERTY(Transient) TArray<TObjectPtr<UPointLightComponent>> FireLights;
	/** The contained-water kit's water in a vessel (the tub, the well): one, or one per instance of instanced scenery. */
	UPROPERTY(Transient) TArray<TObjectPtr<class UAcContainedWaterComponent>> Waters;
	UPROPERTY(Transient) TObjectPtr<class UMaterialInterface> FlowerFrost = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<class UNiagaraComponent>> FlowerSnow;
	/** The soft haze round a street lamp's lantern (UpdateLampHaze). */
	UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> LampHaze = nullptr;
	uint32 Identity = 0;
	uint32 SignWeenieClassId = 0;
	FName ChestFinish = NAME_None;
	bool bHasPaletteTint = false;
	float PaletteCosDelta = 0.0f;
	float PaletteSinFactor = 0.0f;
	/** The env cell shell holding a room fixture or placed structural timber. */
	TWeakObjectPtr<const UMeshComponent> RoomShell;
	UPROPERTY(Transient) TObjectPtr<class UMaterialInterface> FrameFinish = nullptr;
	bool IsRoomAllowed() const;
	void RefreshFrameFinish();
	bool bRestingPose = true;
	bool bSourceNoDraw = false;
	/** World centimetres every part rises above its mount (LiftResting). */
	double FloorLiftCm = 0.0;
	bool bSourceVisible = true;
	bool bSourceHidden = false;
	bool bSourceBlockedCamera = false;
	TWeakObjectPtr<UStaticMeshComponent> ReleasedSilkProxy;
	bool bSupportSettled = false;
	bool bHideShoLanternHousing = false;
	bool bApplied = false;
	/** The cooking tripod's kettle is off its straight hang (UpdateHangingKettle). */
	bool bKettleSwaying = false;
	bool bLoadAttempted = false;
	/** Remastered World Art was in effect at the last tick. */
	bool bArtInEffect = false;
	/** Why LoadParts leaves this source as it is on purpose; null when it does not. */
	const TCHAR* KeepsSourceReason = nullptr;
	FAcPresentationAssetLoad PresentationLoad;
	bool PrepareAssets();
	float SupportRetrySeconds = 5.f;
	float SupportCountdown = 0.f;
	float Phase = 0.f;
	FTransform LastSupportTransform = FTransform::Identity;
	TArray<float> LastPrimitiveData;
	/** Each part's frame relative to the source: identity, except for a fort torch's fitted mount
	 *  and for a bare GfxObj source, whose kit was fitted to its setup's Resting bake. */
	FTransform PartMount() const;
	/** Squared distance (cm^2) from Where to what FireHostReachCm runs from: the source's origin, or for a kit with
	 *  several bowls (FireHostReachesSeats) the nearest of its fire seats. Needs a Source. */
	double FireHostDistanceSquared(const FVector& Where) const;
	bool LoadParts();
	void Present(float DeltaSeconds, bool bArt, bool bEffects);
	void ClearParts();
	/** The last tick left nothing to finish (AcAuthoredPropSleep.cpp). */
	bool IsSettled() const;
	/** Settled, and nothing here animates or follows a light. */
	bool IsIdle() const;
	/** Ends a tick: an idle prop sleeps, and a settled wall lantern then only follows its light. */
	void Settle();
	/** Does the whole tick of a settled wall lantern (75 in Holtburg, every frame); false asks for a full one. */
	bool FollowLampAlone();
	void Restore();
	void SettleOnTable();
	/** Set the authored model's own emissive glow scalar across HeatMaterials (#10587). */
	void SetAuthoredGlow(FName Parameter, float Value);
	void UpdateHeat(bool bEnabled, bool bEffects = true);
	void UpdateSmithHeat(bool bEnabled);
	void UpdateFlames(bool bEnabled);
	void AddChandelierFlames(UStaticMeshComponent& Fuel);
	/** Fills a vessel's opening with the kit's water, drawn while its first part is. */
	void AddContainedWater();
	static void AppendFlowerFrostAssets(TArray<FSoftObjectPath>& OutPaths);
	void AddFlowerFrost();
	void UpdateFlowerFrost(bool bShow);
	void ClearFlowerFrost();
	void UpdateStandingLantern(bool bEnabled, bool bEffects);
	void UpdateStoneBrazier(bool bEnabled, bool bEffects);
	/** The kit's fire a prop burns from AcFire::FindPropFire (the coal braziers' bowls, the tribal torches, the lit
	 *  candelabra, #4423): lit while its native light is and bEnabled (Effects Remastered, the prop shown); retail's own
	 *  flame gives way to it meanwhile. */
	void UpdatePropFire(bool bEnabled);
	/** Kit fires at each seat (in the source's frame) on every instance of the source, once: none while some burn. */
	void AttachFires(TConstArrayView<FTransform> Seats, const AcFire::FProfile& Profile);
	/** The prop's own firelight at Mount * Light.Location on every instance of the source, once. */
	void AttachFireLights(const AcFire::FPropFireLight& Light, const FTransform& Mount);
	/** The firelights shine while bBurning, flickering about their lumens. */
	void UpdateFireLights(bool bBurning, const AcFire::FPropFireLight& Light);
	/** Show the owner's native lights the server left dark (bShow), or hide again the ones this showed. */
	void ShowDarkLights(bool bShow, TConstArrayView<UPointLightComponent*> SourceLights);
	/** Every kit fire burns while bBurning, pulsing with PulseLight. */
	void LightFires(bool bBurning, UPointLightComponent* PulseLight);
	/** The owner's retail emitters draw nothing while bReplaced (UAcParticleComponent::SetPresentationReplaced), nor a
	 *  server object's native rows (AcRetailFlame); their programs keep simulating. */
	void ReplaceRetailFlames(bool bReplaced);
	/** bOnlyGlow: nothing wrote the parts since the last call, so an unchanged glow needs no write. */
	void UpdateLamp(bool bOnlyGlow = false);
	float LastLampGlow = 0.f;
	/** The glow a retail street lamp drew round its lantern as a sprite, while its light burns. */
	void UpdateLampHaze(bool bEnabled);
	void UpdateShoLantern();
	/** Mount the lantern where its Sho building's authored wall wants it, from a fresh search for the buildings. */
	void FitShoLantern();
	/** The same among Buildings, the bound Sho shells of this world. */
	void FitShoLantern(TConstArrayView<UStaticMeshComponent*> Buildings);
	/** The same on a streamed lantern's retry ticks, whose search every lantern shares for the frame. */
	void RetryShoLantern();
	void UpdateHangingLantern(bool bEnabled);
	/** Give the lamp's lights its housing's light profile, or (false) hand them back round. */
	void ApplyLightProfile(bool bEnabled);
	void UpdateFortFixture(bool bEnabled, bool bEffects);
	void UpdateFlamePillar(bool bEnabled);
	/** The cooking tripod's kettle, on its rope and sling, sways a little about the hang point. */
	void UpdateHangingKettle(bool bEnabled);
	/** The chandelier's drop chain and raised plate for ChainSections (LoadParts, SetChainSections). */
	void PlaceChandelierChain();
	/** Everything below the chandelier's ceiling plate swings in the wind about it; shown with the parts. */
	void UpdateChandelierSway(bool bEnabled, bool bEffects);
};
