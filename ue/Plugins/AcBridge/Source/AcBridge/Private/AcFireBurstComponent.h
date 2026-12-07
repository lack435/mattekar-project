#pragma once

#include "Components/ActorComponent.h"
#include "Misc/Optional.h"
#include "AcFireBurstComponent.generated.h"

/**
 * The fire geyser's burst (setup 0x020006A7, #3708) round its puffs. Retail's burst lights
 * nothing. Under Remastered Effects its puffs burn as fire (UAcParticleComponent::FireBurstRole),
 * and a warm light flares in the column with the puffs alight and dies back with them. A cool
 * retail glow card standing by it (0x020005B8: the cottage at C68C has one by its oven) washed
 * that firelight blue, so it gives way.
 */
UCLASS()
class UAcFireBurstComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UAcFireBurstComponent();
	/** Retail's fire geysers: six setups (0x020006A4, A5, A7, A8, A9, AA), each the same burst emitter
	 *  (0x32000417) on its own timing, set in vents across some eighty dungeons and a few outdoor sites. */
	static bool IsFireGeyser(uint32 SetupId)
	{
		return SetupId == 0x020006A4 || SetupId == 0x020006A5 || SetupId == 0x020006A7 || SetupId == 0x020006A8 ||
			SetupId == 0x020006A9 || SetupId == 0x020006AA;
	}
	static void Attach(class UAcStaticParticleComponent& Program, uint32 SetupId);
	/**
	 * A server fire geyser (the 11- and 30-second Firespurts, #4660) at rest under Remastered Effects runs its setup's
	 * DefaultScript on its mirror as a placed geyser does, so it bursts in the same Remastered look and light; its native
	 * rows give way meanwhile (AcRetailFlame). Retail's burst is that client-side script on its own clock either way,
	 * so only its phase differs. Under Classic, or once the object is no geyser at rest, the program goes and the
	 * native rows come back.
	 */
	static void ReconcileMirror(AActor& Actor, const struct AcObject& Object, bool bResting, class UAcEffectsDomain* Effects,
		const class UAcAssetLibrary* Assets);
	/** The tag on a program ReconcileMirror attached to a server geyser's mirror. */
	static const FName ServerGeyserProgramTag;
	/**
	 * The floor of a dungeon cell under Point (world cm): retail stands its vents' geysers and fires up to a
	 * metre over the rock, so they hang in the air. False where the cell's shell is not built or has no floor
	 * within reach under Point.
	 */
	static bool FindVentFloor(const UWorld& World, uint32 CellId, const FVector& Point, double& OutFloorZ);
	/** The game's sheet of magma laid over a dungeon floor (setup 0x0200068F, "Mag-Ma!"), which has no collision. */
	static constexpr uint32 MagmaFloorSetup = 0x0200068F;
	/** The object mirror marks a magma floor's mesh so FindVentFloor sees its surface. */
	static void TagMagmaFloor(class UStaticMeshComponent& Mesh, uint32 SetupId);
	static const FName MagmaFloorTag;
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	friend class FAcFireBurstTest;
	/** How hard the burst burns where it can be seen (0..1), from its puffs alight. */
	float BurstStrength() const;
	/** The light at Strength (0..1), made the first time the burst burns. */
	void UpdateLight(float Strength);
	UPROPERTY(Transient) TObjectPtr<class UAcStaticParticleComponent> Source = nullptr;
	UPROPERTY(Transient) TObjectPtr<class UPointLightComponent> Light = nullptr;
	/** The light's strength, flaring quickly toward the burst's and dying back slowly. */
	float Glow = 0.f;
	/** Seat a dungeon vent's burst on the floor under Remastered Effects, and put it back where retail had it otherwise. */
	void UpdateSeat(bool bRemastered, float DeltaTime);
	/** How far the burst stands over the floor, once the cell's shell has been found (0: on it, or not a vent). */
	TOptional<double> FloorDropCm;
	/** Where retail put the program, while the burst stands lowered. */
	TOptional<FVector> RetailLocation;
	float SeatSearchCooldown = 0.f;
};
