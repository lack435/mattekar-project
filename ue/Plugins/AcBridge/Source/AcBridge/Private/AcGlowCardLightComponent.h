#pragma once

#include "AcParticleFacing.h"
#include "Components/ActorComponent.h"
#include "Templates/Function.h"
#include "AcGlowCardLightComponent.generated.h"

struct FAcVolcanicGroundEnvelope;

/**
 * A retail glow card's Remastered stand-in indoors (dungeons and building interiors): the card
 * faked a pool of light with a camera-facing sprite, which Restored and Remastered no longer draw
 * (AcParticleGlowCard.h). In its place a real light in the card's tint lights the room, raised off
 * the floor and stood clear of the walls, as strong as the card is large up to a 6 m card but faint
 * beside its air (a card's glow is in the air, not on the walls, and every tint as bright), and two glow spheres (M_AcGlowSphere, AcGlow.ush) are the glowing air: additive like
 * the card, so they wash the room without hiding it, but true volumes that meet the floor and walls
 * smoothly; they drift round the spot and breathe. A black card (retail's darkness cards) shades its
 * spot instead (a modulating volume, AcDarkVolume, counted only within its cell as retail drew the
 * card only where its cell shows, #4635), and lights nothing. A card standing on a fixture with its own
 * light (a candle, a torch) was that fixture's glow and gets nothing. Its tint is its own texture's, read
 * from the session's DATs where there are any. A lightless fixture's own halo
 * (a torch with a flame but no light, #3727) gets one too, while no remastered fixture lights it
 * (FAcFixtureOwnLight). Outdoors a card's stand-in is its air alone, with no light (retail set many
 * into crystals, which a light inside blows out, and a card's faint light adds nothing out there), drawn
 * as far as retail drew the card (#3724); a volcano's cards (the world streamer's volcanic ground
 * envelopes, outside the Aerlinthe island study) keep a light over
 * the crater and are scaled up into a broad haze round its rim. An outdoor fixture's halo gets none.
 * A card on a world portal's spot was the portal's halo: it gives way while the portal stands there
 * (UAcWorldPortalComponent::IsNear). While ac.GlowCards shows the retail cards (F6), this gives way.
 */
UCLASS()
class UAcGlowCardLightComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UAcGlowCardLightComponent();
	/** Stands in for Program's card, indoors or out, or for its lightless fixture's halo in an interior cell. */
	static void Attach(class UAcStaticParticleComponent& Program);
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	friend class FAcGlowCardLightTest;
	/** Attach, with each outdoor landblock's volcanic site (or null) from FindSite. */
	static void AttachWithSites(class UAcStaticParticleComponent& Program,
		TFunctionRef<const FAcVolcanicGroundEnvelope*(uint32 LandblockWord)> FindSite);
	/** The card's look, from its program's first glow sprite: tint (black for a darkness card) and size. */
	bool ReadCard();
	/** Make the light and the air (glow spheres, or a darkness card's fog), and show them while the card
	 *  draws no more (bShown); the air only while it has not faded out with distance (bAir). */
	void Present(bool bShown, bool bAir);
	/** How far over the card the light stands (cm): off the floor, under the ceiling. */
	float LightRaiseCm() const;
	/** Where a light at At stands WantedCm clear of the walls round it (moved across, never up or down),
	 *  and how clear of them it ends up (OutClearCm, at most WantedCm). */
	FVector ClearOfWalls(const FVector& At, float WantedCm, float& OutClearCm) const;
	/** The light's tuned strength (lumens) before the look-development multiplier and its breathing. */
	float TunedLumens() const;
	/** The box (world cm) a darkness card's volume at Card counts within: its cell's (Cell), or
	 *  unbounded when the cell is not known or the card stands outside it. */
	static FBox DarkClip(const FVector& Card, const FBox* Cell);
	/** This card's cell's box (world cm), from its streamed shell; false until the shell is placed. */
	bool FindDarkCell(FBox& OutCell) const;
	/** How far retail drew a card of this size (cm): its mesh's last drawn degrade level, whose distance
	 *  counts in the card's own scale (AcUtil::ParticleDegradeLevel); 0 when the mesh has no levels. */
	static float RetailReachCm(const FAcParticleDrawPolicy& Policy, float CardScale);
	/** What a card of this tint keeps of its light and air so it is as bright as a magenta card. */
	static float EvenTintShare(const FLinearColor& Tint);
	/** Drift and breathe the air at Seconds, faded by Fade (0..1, by distance), and breathe the light with it. */
	void Animate(double Seconds, float Fade);
	UPROPERTY(Transient) TObjectPtr<class UAcStaticParticleComponent> Source = nullptr;
	UPROPERTY(Transient) TObjectPtr<class UPointLightComponent> Light = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<class UStaticMeshComponent>> Glows;
	UPROPERTY(Transient) TObjectPtr<class UStaticMeshComponent> Dark = nullptr;
	FLinearColor Tint{FLinearColor::Black};
	/** The card's size across (cm) and where it stood, relative to the program (cm). */
	float SizeCm = 0.f;
	FVector OffsetCm{FVector::ZeroVector};
	/** How many times its card's size the stand-in is made (a volcano's), with its reach and draw distance. */
	float Scale = 1.f;
	/** Shares of the tuned air and light strength it keeps: a card's light far less and its air more,
	 *  evened across tints (EvenTintShare); a volcano's, so large, less of both; a fixture's halo all. */
	float GlowShare = 1.f;
	float LightShare = 1.f;
	/** An outdoor card off any volcano: its air alone, no light. */
	bool bAirOnly = false;
	/** Outdoors: drawn as far as retail drew the card (RetailReachCm), not only as far as indoors. */
	bool bOutdoor = false;
	/** How far from the camera the air is drawn (cm), fading out over its last quarter; read with the card. */
	float AirDrawCm = 0.f;
	/** A volcano card's light stands in toward its crater's middle (AC world metres). */
	bool bTowardCrater = false;
	FVector2D CraterAcM{FVector2D::ZeroVector};
	/** Each card drifts on its own clock. */
	double Seed = 0.;
	bool bDark = false;
	bool bRead = false;
	/** The box a darkness card's volume counts within (DarkClip), once read: relative to the program's
	 *  location (cm), so a world-origin rebase moves it with the card. */
	FBox DarkCell{ForceInit};
	bool bDarkCellRead = false;
	/** Standing in for a lightless fixture's own halo rather than a lone card. */
	bool bFixture = false;
	/** Whether the card has been checked for a lit fixture of its own (which leaves it no stand-in)
	 *  in view, and until when (world seconds) it keeps checking while its room is placed. */
	bool bFixtureChecked = false;
	double FixtureCheckUntilSeconds = -1.;
	/** Standing on a world portal's spot (the portal's halo, which its own effect stands in for), as of
	 *  the last ask, and when (world seconds) it asks again. */
	bool bOnPortal = false;
	double NextPortalCheckSeconds = 0.;
};
