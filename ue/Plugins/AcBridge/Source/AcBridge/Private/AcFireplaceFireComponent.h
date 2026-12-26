#pragma once

#include "Components/ActorComponent.h"
#include "Math/Transform.h"
#include "Misc/Optional.h"
#include "Util/AcPresentationAssetLoad.h"
#include "AcFireplaceFireComponent.generated.h"

namespace AcFire { struct FProfile; }
class UAcAssetLibrary;
struct AcObject;

/** Things the game sets on fire: a wooden A-frame that burns with a fire program of its own, and
 *  the tent whose roof burns outdoors (UAcFireplaceFireComponent's loose fires). An outdoor fire
 *  nothing else holds is keyed by the fire's own setup. A stove carries its own coal pit: its kit
 *  holds a fire in one (#3665); where the kit is not drawn (Classic) the fire keeps retail's
 *  sprites, in an oven or outdoors. The dungeon braziers carry their own fire
 *  program too (#3723): the small brazier, a 48 cm bowl set on statues and plinths. (The pedestal
 *  brazier, 0x02000625, is the Academy stone brazier's model and its kit burns there.) */
namespace AcBurning
{
	inline constexpr uint32 FrameSetup = 0x020006FA;
	inline constexpr uint32 SmallBrazier = 0x02000624;
	/** A dish on a stone pedestal about 1.1 m tall (#3727), with no light of its own. */
	inline constexpr uint32 PedestalBrazier = 0x02001025;
	/** The lit dungeon rat stake (#3727): a rat on a spike 3.5 m up, with no light of its own. */
	inline constexpr uint32 RatStake = 0x02000AA0;
	/** The stepped scholar guardian on Sanctuary pillar tops; its setup owns the beacon. */
	inline constexpr uint32 PillarGuardian = 0x0200039C;
	inline constexpr uint32 BuildingSetup = 0x01002294;
	inline constexpr uint32 OutdoorFire = 0x02000485;
	/** Retail's flat fire: sprites and a light, no fuel. Placed on the meeting halls' pillar tops, in some
	 *  fire rings and huts, and as the server's camp bonfire (UAcCampfireComponent). */
	inline constexpr uint32 FlatFire = 0x020005AE;
	/** The key of the game's fire set at a fire geyser's foot in a dungeon: a vent burning between bursts. */
	inline constexpr uint32 VentFire = 0x020006A7;
	/** The burning dungeon (landblock 5860, #3668): 32 of the game's fires across eleven cells, set on rubble,
	 *  crates, barrels and the floor round a burning A-frame. Every fire there burns as a loose fire. */
	inline constexpr uint32 BurningDungeon = 0x5860;
	/** Retail's own fire setups in the burning dungeon, burnt like the game's fires there: a fire wall (0x020017DF),
	 *  a flame sheet (0x02001806), a large fire (0x020016F9) and the flat fire (0x020005AE). */
	bool IsBurningDungeonFire(uint32 SetupId);
	/** Those of them that carry a light of their own, which stays the fire's light. */
	bool HasOwnFireLight(uint32 SetupId);
	inline constexpr uint32 Stove = 0x02000351;
	/** Retail's other fire emitters with no model of their own, set as the game's fire is (#4566). 0x02001681 burns in
	 *  the Gharu'ndim smith furnaces (their kit holds it) and over the outdoor lava fields; indoors anywhere else it is
	 *  the chaos rooms' effect (room shapes 0x00D8 and 0x0094), a chaotic effect with retail's fire set in it by
	 *  mistake, which keeps retail's (reviewed 2026-11-21). 0x020006F9 is the impassable wall of fire
	 *  across a dungeon passage at an alcove (AcFire::FireWall): a loose fire wherever it stands, at its own size. */
	inline constexpr uint32 FurnaceFire = 0x02001681;
	inline constexpr uint32 AlcoveFire = 0x020006F9;
	/** The same wall of fire under another setup (the same emitter, 0x3200043B): 34 indoors across dungeons 0x000B,
	 *  0x02A9 and 0x02EC; its 11 outdoor copies stand in the 0x070F volcano beside the lava chamber's inferno, a set
	 *  piece that keeps retail's, and keep retail's with it. */
	inline constexpr uint32 FireWallFire = 0x02000BD9;
	inline bool IsFireWall(uint32 SetupId) { return SetupId == AlcoveFire || SetupId == FireWallFire; }
	/** A towering column of fire up a shaft (four emitters 5 m apart; 6 placements) and a plain fire standing half a metre
	 *  over a floor (6 placements), both model-less: each burns where it stands, at its own size (AcFire::FireColumn,
	 *  BurningWreckage). */
	inline constexpr uint32 ColumnFire = 0x020017EF;
	inline constexpr uint32 PlainFire = 0x02000B22;
	/** The bedless fires that burn where they stand in any room, keyed by their own setup. */
	inline bool BurnsInPlace(uint32 SetupId) { return IsFireWall(SetupId) || SetupId == ColumnFire || SetupId == PlainFire; }
	/** Retail's fire card set in a stone vat to light it (0x0200043C): it burns only in a vat's kit (AcFire::VatFire),
	 *  and keeps retail's anywhere else (the robed statues' hall). */
	inline constexpr uint32 VatCard = 0x02000899;
	inline bool IsLooseFireVariant(uint32 SetupId)
	{
		return SetupId == FurnaceFire || BurnsInPlace(SetupId) || SetupId == VatCard;
	}
}

/**
 * A fireplace's fire (setup 0x02000485, an emitter placed at the mouth of a Holtburg fireplace):
 * under Remastered World Art and Effects the kit's fire burns on the authored fireplace's bed in
 * place of the retail sprite, while that sprite is lit. A fireplace the game never lights keeps
 * its bare embers. The program keeps simulating and owns when the fire burns.
 *
 * The same emitter on the floor of a Dryreach cottage's oven (#3655), which is cell geometry and
 * no fireplace prop, burns the kit's fire on a bed in the oven cell's frame, with the warm hearth
 * lights the authored fireplace carries, on the authored coal bed retail's sprites draw there.
 * The coals glow while the fire burns. An oven holds one to three emitters; the first to find
 * it burns its fire, and the others give their sprites way while it does. A stove in the oven
 * carries its own coal pit, so there the stove's kit burns the fire (under Classic the game's
 * sprites keep burning under it); retail's other fire pieces in an oven give way to the kit's
 * fire while it burns.
 *
 * Elsewhere an authored kit may hold the emitter as its own fire (#3657): the kit's fire burns
 * across a forge's or furnace's coal bed and on a log stack, in the kit's own frame; a log fire
 * carries a warm light. The stone brazier burns its own kit fire, so there the
 * sprite only gives way. Where the game sets the emitter straight on what burns (the burning
 * tent, an anvil), each burns a small kit fire of its own where it stands; the burning A-frame's
 * own fire program does the same. The thirteen fires at the foot of the volcano's cave entrance
 * become one magma pool with a low fire over it.
 *
 * Outdoors (#3703), a fire no fireplace, kit or burning tent holds burns as a loose fire on what it
 * stands on: across a pedestal brazier's bowl, a pier's top or a cart, or where it stands on a roof,
 * a floor or the ground. The ground takes no char.
 *
 * The small dungeon brazier's own fire program (#3723) burns the kit's fire in its bowl, in its own
 * frame; its setup light takes the kit's brazier look (AcFire::FindLightLook) while it burns.
 *
 * In a dungeon (#3668), the game sets the fire on top of a retail fixture of its cell: a tall stone
 * column's bowl or square top, or a smoking pedestal's bowl. The kit's fire burns on that top
 * (AcFireplaceFireFixtures.cpp); the fixture's own sprites give way while it does, and the light
 * retail placed beside it stays the fire's. The meeting halls set retail's flat fire (0x020005AE, sprites and a
 * light of its own) on their square pillars' tops instead; it burns there the same way, its own light the fire's.
 *
 * The server spawns the same fire as an object too: the Flames HotSpot (wcid 5148, #4660), 306 placed, most in
 * dungeons, among them the campfires of 0147 and 00F1 in stone fire rings. Its mirror has no particle program, so
 * ReconcileMirror attaches this component to the mirror and it finds its host exactly as the placed fire does. It
 * burns while retail's flame would (the client's native rows, UAcEffectsDomain::DrawsNativeRows) and claims those
 * rows while the kit's fire shows (AcRetailFlame), as the server Torch does (#4615).
 *
 * The Drudge Bonfire (wcid 35464, #4777) is the burning A-frame as a server object, mirrored on a rig: it burns its own
 * fire as a placed A-frame's program does (bOwnFire), on the mirror's mesh where a placed copy burns on its program's
 * attach parent. So does the Keh Fire (wcid 36114), the same standing A-frame as a creature weenie.
 */
UCLASS()
class UAcFireplaceFireComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UAcFireplaceFireComponent();
	static void Attach(class UAcStaticParticleComponent& Program, uint32 SetupId);
	/** This component on a server object's mirror (static or rigged) while it is a fire at rest (IsServerFire), released
	 *  otherwise. */
	static void ReconcileMirror(class UMeshComponent& Mesh, const AcObject& Object, bool bResting,
		const UAcAssetLibrary* Assets);
	/** A server object that is a fire: the Flames HotSpot's or the Boiling Magma's weenie on the game's fire setup, or
	 *  the Drudge Bonfire's or the Keh Fire creature's on the burning A-frame; never another creature or a player wearing
	 *  a fire setup (a Fire Wisp). */
	static bool IsServerFire(const AcObject& Object);
	/** A remastered hearth that streamed in after the game's fires set in it takes them over: each lets go
	 *  of whatever host it found meanwhile and gives way to the hearth's own fire (#4088). */
	static void GiveWayToHearth(class UAcFurnishedChamberHearthComponent& Hearth);
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	friend class FAcFireplaceFireTest;
	friend class FAcLooseFireTest;
	friend class FAcLooseFireVariantTest;
	friend class FAcFarFirePacingTest;
	friend class FAcCookingStoveFireTest;
	friend class FAcFixtureFireTest;
	friend class FAcHearthHeldFireTest;
	friend class FAcHearthVatShadowTest;
	friend class FAcServerGameFireTest;
	friend class FAcServerBonfireTest;
	friend class FAcFloorHotSpotClusterTest;
	friend class FAcCoalBrazierGameFireTest;
	/** What the fire is placed by: the placed fire's particle program, or a server fire's mirror mesh; null once gone. */
	class USceneComponent* GetFireAnchor() const;
	/** The cell the fire stands in. */
	uint32 GetFireCellId() const;
	/** The fire's setup: the program's, or a server fire's own (the game's fire, or the A-frame). */
	uint32 GetFireSetupId() const;
	const UAcAssetLibrary* GetAssets() const;
	/** Whether retail's flame draws now and in reach: a placed fire's lit emitters, a server fire's native rows. */
	bool IsRetailFlameDrawn() const;
	/** Retail's flame gives way to the kit's while it shows, and comes back after. */
	void SetRetailFlameReplaced(bool bReplaced);
	/** Whether this fire stands so far past where its flame draws that nobody sees its presentation yet. */
	bool IsFarOutOfView() const;
	/** Whether this fire leaves LoadPresentation for a later tick: it is far out of view and another one that is has
	 *  already loaded in this frame. A fire in or near view never waits. */
	bool WaitsItsTurn() const;
	/** Find the fireplace, kit or oven this fire burns in and stand the kit's fire on its bed. */
	bool LoadPresentation();
	/** Whether the fire stands in a brazier kit (a stone brazier's bowl, a coal brazier's, #4898), which burns its own
	 *  fire while this one is lit. */
	bool IsBrazierKit() const;
	/** Whether the fire has found what it burns in and presents there (the brazier draws none). */
	bool HasPresentation() const;
	/** Whether what the fire burns in is drawn Remastered: a Classic one keeps the retail sprite. */
	bool IsHostDrawn(const class UMeshComponent& Shown) const;
	/** The oven this emitter stands in, as its cell's shell, with the bed's world frame; null elsewhere. */
	class UMeshComponent* FindOven(FTransform& OutBed) const;
	/** What this emitter's cell builds in where FrameOf (its id and shape) places a bed (the 0364 hearth, the 03F2 magma pool),
	 *  as the cell's shell, with the bed's world frame; null elsewhere. */
	class UMeshComponent* FindInCell(TOptional<FTransform> (*FrameOf)(uint32, uint32), FTransform& OutBed) const;
	/** The 0506 room's coal pit or a loose fire's cell (the burning tent, the anvil) this emitter burns in, as its cell's
	 *  shell, with the cell's shape and the bed (the emitter's own place); null elsewhere. */
	/** bOutVariantKey: OutShape is a bedless fire's own setup (AcBurning::IsLooseFireVariant), not a cell shape. */
	class UMeshComponent* FindFireInPlace(uint32& OutShape, FTransform& OutBed, bool& bOutVariantKey) const;
	/** The overlay a loose fire chars what it burns on with (RefreshChar). */
	static FSoftObjectPath CharMaterialPath();
	/** The retail dungeon fixture this emitter stands on (a column's or pedestal's top, #3668), with its setup and
	 *  the bed (the top's centre); null elsewhere. */
	class UMeshComponent* FindFixtureUnder(uint32& OutSetup, FTransform& OutBed) const;
	/** The fire a fixture holds on its top when the game's fire at Fire stands there, with the bed; null when the
	 *  setup holds none or the fire stands elsewhere. FixtureFrame is the fixture's world frame. */
	static const AcFire::FProfile* FitFixtureFire(uint32 Setup, const FTransform& FixtureFrame, const FVector& Fire,
		FTransform& OutBed);
	/** The fire a dungeon fixture's setup holds on its top; null for any other setup. */
	static const AcFire::FProfile* FixtureProfile(uint32 Setup);
	/** A fixture's own retail sprites (a pedestal's smoke) give way while the kit's fire burns on it. */
	void UpdateFixtureSprites(bool bBurning);
	/** The flat fire's own mesh gives way while the kit's fire burns on its fixture, and its own light stands in the
	 *  flames; both go back after. */
	void UpdateOwnMesh(bool bBurning);
	/** That mesh, while this fire hides it. */
	TWeakObjectPtr<class UMeshComponent> HiddenOwnMesh;
	/** Its own lights this fire moved into its flames, with where retail put them. */
	TMap<TWeakObjectPtr<class UPointLightComponent>, FVector> LiftedLights;
	/** The cell shell under a dungeon fire set at a fire geyser's foot, with the bed (the emitter's own place); null elsewhere. */
	class UMeshComponent* FindVent(FTransform& OutBed) const;
	/** The burning tent (0x01002294) an outdoor fire stands on, its roof, with the bed (the emitter's own place); null elsewhere. */
	class UMeshComponent* FindBurningBuilding(FTransform& OutBed) const;
	/** The ground under this fire if it stands outdoors in a landblock whose objects have all spawned
	 *  (a kit that holds it would have by then); null indoors, while they spawn, or on the 1554 lava run. */
	class UMeshComponent* FindOutdoorGround() const;
	/** The cell shell under a server fire nothing else holds in an env cell (a HotSpot on a dungeon floor), with the bed
	 *  (the object's own place); null for a placed fire, outdoors, or while the shell builds. */
	class UMeshComponent* FindServerFloor(FTransform& OutBed) const;
	/** A server HotSpot burning on a dungeon floor (FindServerFloor): its clusters share one light (ClusterFloorLights). */
	bool bFloorHotSpot = false;
	/** The floor HotSpot whose light lights this one's cluster (itself when it leads), and, on a leader, how many burn in
	 *  its cluster and their centre. */
	TWeakObjectPtr<UAcFireplaceFireComponent> ClusterLeader;
	int32 ClusterCount = 0;
	FVector ClusterCentre{FVector::ZeroVector};
	/** A floor HotSpot's light: the cluster's one light while this fire leads it and burns, none otherwise. */
	void UpdateClusterLight(bool bBurning);
	/** Group World's burning floor HotSpots into clusters (each within reach of its leader, the lowest object id first),
	 *  so a room carpeted with them carries a light per cluster, not per flame. */
	static void ClusterFloorLights(const UWorld& World);
	/** What an outdoor fire nothing else holds stands on (FindSupport), else Ground, with the bed
	 *  (the emitter's own place); null where neither is, or where it burns in a stove. */
	class UMeshComponent* FindOutdoorSupport(class UMeshComponent* Ground, FTransform& OutBed);
	/**
	 * A loose fire's fit (AcFireplaceFireLoose.cpp): find what it burns on, which it chars while it
	 * burns, and if that is an object (a bench, a crate, an anvil), not a floor or roof, burn across
	 * its whole top. Then InOutFound is the object, InOutBed its top's centre in its frame and
	 * OutProfile sized to it, and the result is true.
	 */
	/** bFloorOnly: seat it on the surface under it and fit nothing it stands on (a fire of its own size, the fire wall). */
	bool FitLooseFire(class UMeshComponent*& InOutFound, FTransform& InOutBed, AcFire::FProfile& OutProfile, bool bFloorOnly = false);
	/** Char what this loose fire burns on while it burns, and hand it back when it goes out. */
	void UpdateChar(bool bBurning);
	/** Lay every burning loose fire's char on Target's meshes as their overlay, or clear it. */
	static void RefreshChar(AActor& Target);
	void UpdatePresentation(bool bEnabled);
	/** Hand the sprite to the kit's fire (and its lights, bed and stand-ins) while it burns, and back. */
	void ApplyPresentation(bool bEnabled, bool bLit);
	/** The oven's, hearth's, a log fire's or a loose fire's lights, at the bed, flickering while its fire burns. */
	void UpdateHearthLights(bool bBurning);
	void UpdateArmoryForgeLight(bool bBurning);
	UPROPERTY(Transient) TObjectPtr<class UPointLightComponent> ArmoryForgeLight = nullptr;
	bool bArmoryForge = false;
	/** The oven's coal bed or the magma pool while it is shown, hot while the fire burns. */
	void UpdateCoalBed(bool bShown, bool bBurning);
	/** Retail's own fire pieces in the oven, the fire ring, the coal pit, the hearth or the pool (meshes, lights, sprites) give way while it burns. */
	void UpdateFireStandIns(bool bBurning);
	/** Let the hearth lights, coal bed and stand-ins go, as the host streams out or the fire ends. */
	void ReleaseHost();
	FAcPresentationAssetLoad PresentationLoad;
	UPROPERTY(Transient) TObjectPtr<class UAcStaticParticleComponent> Source = nullptr;
	/** A server fire's (ReconcileMirror): the mirrored object, its mesh, cell, setup and the mirror's asset library, since
	 *  it has no program to hold them. */
	uint32 ObjectId = 0;
	TWeakObjectPtr<class UMeshComponent> MirrorMesh;
	uint32 MirrorCellId = 0;
	uint32 MirrorSetupId = 0;
	TWeakObjectPtr<const UAcAssetLibrary> MirrorAssets;
	/** Draws nothing itself: in the fireplace's frame, the frame the fire's profile is in. */
	UPROPERTY(Transient) TObjectPtr<class UStaticMeshComponent> StandIn = nullptr;
	/** The fireplace prop, the kit's source, or the oven cell's shell, the fire burns in. */
	TWeakObjectPtr<class UMeshComponent> Fireplace;
	enum class EHost : uint8 { Fireplace, Oven, Kit, Pit, Hearth, Loose, Pool, Brazier, Fixture };
	EHost Host = EHost::Fireplace;
	/** A kit host's authored identity (a forge, the stone brazier or a log stack), the shape of a pit's or loose fire's
	 *  cell, or a dungeon fixture's setup. */
	uint32 HostIdentity = 0;
	/** The program is the burning thing's own (the A-frame, the small brazier), not the fire emitter set on it. */
	bool bOwnFire = false;
	/** That burning thing's setup. */
	uint32 OwnFireSetup = 0;
	/** The program is a retail fire setup with a light of its own (the burning dungeon's): the kit's fire adds none. */
	bool bKeepsOwnLight = false;
	/** The flat fire outside the burning dungeon: it burns the kit's fire only on a dungeon fixture's top (the meeting
	 *  halls' pillars, #3668), and leaves its sprites alone anywhere else. */
	bool bFixtureOnly = false;
	/** That flat fire presented on its fixture on the last update, so losing it hands the sprites back once. */
	bool bFixturePresented = false;
	/** The burning dungeon's retail fire setup this program is (0 for the game's fire): its big ones blaze. */
	uint32 DungeonFireSetup = 0;
	/** The fire blazes over the whole pile it stands in (FitBlaze), with a strong light where retail gave none. */
	bool bBlaze = false;
	/** The blazing pile's size (cm): its face lights stand round it. */
	FVector BlazeExtent{FVector::ZeroVector};
	/**
	 * A burning-dungeon blaze (AcFireplaceFireLoose.cpp): one of retail's big fire setups there (a flame
	 * sheet, a fire wall, the large fire) engulfs the pile of crates, barrels or furniture round it from the
	 * floor up, or, with none round it, a stretch of floor its own size. InOutFound becomes what it chars.
	 */
	bool FitBlaze(class UMeshComponent*& InOutFound, FTransform& InOutBed, AcFire::FProfile& OutProfile);
	/** The furniture-sized pieces a blaze takes in round its setup (OutPieces, their bounds), and the nearest. */
	class UStaticMeshComponent* GatherPile(TArray<TWeakObjectPtr<AActor>>& OutPieces, FBox& OutFurniture) const;
	/** Whether a blaze's pile is still the one it was fitted to (no piece streamed out or back in since). */
	bool IsPileCurrent() const;
	/** When a burning blaze next checks its pile. */
	float PileCheckCooldown = 0.f;
	/** A loose fire burns across the object it stands on (FitLooseFire), shared by its emitters. */
	bool bFitted = false;
	/** An outdoor fire stands on the ground, which it neither fits nor chars (FindOutdoorSupport). */
	bool bOnGround = false;
	/** What a loose fire chars, round where on it (world, cm) and how far, and whether it does now. */
	TWeakObjectPtr<AActor> CharActor;
	/** A blaze chars every piece of its pile, not only the nearest. */
	TArray<TWeakObjectPtr<AActor>> PileActors;
	/** Whether this fire chars Target now (its CharActor, or a piece of its blaze's pile). */
	bool Chars(const AActor& Target) const;
	FVector CharCentre{FVector::ZeroVector};
	double CharRadiusCm = 0.;
	bool bCharring = false;
	/** Another emitter of the same oven or kit that burns its fire; this one's sprite gives way to it. */
	TWeakObjectPtr<UAcFireplaceFireComponent> SharedFire;
	/** The remastered hearth (0x0200034D) this fire stands in (#4088): it burns its own kit fire, and this
	 *  one's sprite gives way to it while it does. */
	TWeakObjectPtr<class UAcFurnishedChamberHearthComponent> HoldingHearth;
	/** Give way to the holding hearth's fire while it burns; false (nothing done) when no hearth holds this fire. */
	bool YieldToHearth(bool bEnabled);
	/** Let go of the host LoadPresentation found (its fire, lights, bed and stand-ins), as if it streamed out. */
	void DropHost();
	UPROPERTY(Transient) TArray<TObjectPtr<class UPointLightComponent>> HearthLights;
	/** A fire ring's own lights, set down in the coals under a hung pot, with their retail relative location. */
	TMap<TWeakObjectPtr<class UPointLightComponent>, FVector> LoweredLights;
	/** The fire burns under a cooking kettle hung over its ring (FireRingUnderPot). */
	bool bUnderPot = false;
	/** A fire that circles as retail's swarm did (the plain fire 0x02000B22, #4566): its stand-in holds a ring of fires and
	 *  turns every frame (AcFire::OrbitingFire). */
	bool bOrbit = false;
	/** Set the ring's lights down in its coals, under the kettle. */
	void SettleUnderPot();
	/** Under its kettle, keep the ring's lights down; otherwise look now and then for a kettle hung
	 *  since the fire lit, and let the fire go to be built again under it. */
	void RecheckUnderPot(float DeltaTime);
	/** The stone vat standing in a 0364 hearth's bed (#4779), while this fire holds the hearth: the fire's lights
	 *  stand inside its stone, so it casts no shadow (UAcAuthoredPropComponent::SetHoldsFireLights). */
	TWeakObjectPtr<class UMeshComponent> HearthVat;
	/** While this fire holds a 0364 hearth, look now and then for a vat standing in its bed and keep it shadowless. */
	void RecheckHearthVat(float DeltaTime);
	UPROPERTY(Transient) TObjectPtr<class UStaticMeshComponent> CoalBed = nullptr;
	/** The coal bed's crust and live coal materials, or the pool's magma, whose heat follows the fire. */
	UPROPERTY(Transient) TArray<TObjectPtr<class UMaterialInstanceDynamic>> CoalHeat;
	/** Retail fire pieces in the oven, the fire ring or the coal pit giving way, and the parts of them this fire hid. */
	TArray<TWeakObjectPtr<AActor>> FireStandIns;
	TArray<TWeakObjectPtr<class USceneComponent>> HiddenStandInParts;
	/** When a coal pit's fire next looks round itself for retail's smoke (UpdateFireStandIns). */
	double NextPitSearchSeconds = 0.;
	float SearchCooldown = 0.f;
};
