#pragma once

#include "AcDomain.h"
#include "AcSpellWakeDomain.generated.h"

class FAcSpellWakeFlights;
class FAcSpellWindupBursts;
class UAcAssetLibrary;
class UAcEffectsDomain;
class UAcObjectMirror;

/**
 * Spell wakes (#4951; docs/remastered-temperate-wind-and-storm.md "Wind"): a spell projectile flying past stirs the air
 * along its path, a short gust laid over the weather's wind that everything the wind moves answers in its own way. Each
 * frame this follows every missile whose weenie the spell wake table names (FAcSpellWakeTable: by element, Shock Wave
 * and Whirling Blade the strongest), whether or not a Remastered look draws it, lays its flight down as straight
 * stretches (FAcSpellWakeFlights) and writes the newest into MPC_AcWeather (AcWindWake.h), where the plants, fire and
 * water read them and the CPU readers of the wind sample them. A casting windup blows outward from its orb too: each
 * stage it charges (FAcSpellWindupBursts, from the particle census) sends a burst of air out as a ring, stronger and
 * wider the further the windup has charged. Owns MPC_AcWeather's WindWake parameters. Registered after the object mirror,
 * whose actors place the projectiles and casters, and the Effects domain, whose census carries the windups.
 * ac.SpellWakes 0 turns it off, ac.SpellWakeScale scales every wake. Presentation only.
 */
UCLASS()
class ACBRIDGE_API UAcSpellWakeDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;

private:
	/** Clear MPC_AcWeather's wakes, once, when it carries any. */
	void Clear(UWorld* World);
	/** Send a burst out from each casting windup's orb that charged a stage this frame. */
	void ObserveWindups(const FAcFrameContextV2& Ctx, double Now);

	UPROPERTY(Transient)
	TObjectPtr<UAcAssetLibrary> Assets = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcObjectMirror> Mirror = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcEffectsDomain> Effects = nullptr;
	TSharedPtr<FAcSpellWakeFlights> Flights;
	TSharedPtr<FAcSpellWindupBursts> WindupBursts;
	/** The census epoch WindupBursts tracks; a new one resets it. */
	uint32 WindupCensusBridgeEpoch = 0;
	uint32 WindupCensusParticleEpoch = 0;
	/** MPC_AcWeather carries a wake: the next frame without one clears it. */
	bool bPublished = false;
};
