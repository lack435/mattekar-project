#pragma once

#include "Components/ActorComponent.h"
#include "AcParticleHazeCard.h"
#include "AcHazeCardComponent.generated.h"

/**
 * A retail haze card's Remastered stand-in (AcParticleHazeCard.h). Retail's sprites bloom
 * from specks to several metres and vanish within seconds; with a body that reads as popping. In
 * their place a handful of lenses of glowing air (M_AcRemasteredHaze on the engine sphere, squashed)
 * hold the air where retail scatters its sprites, kept out of the rock round it, always there,
 * faintly, each wandering, swelling and shrinking, thickening and thinning on its own clock, so the
 * haze breathes rather than pops. A layer's lenses lie flat round the spot; a column's rise through
 * the column at retail's pace, swelling as they climb, faded in at its foot and out at its head, so
 * it keeps rising without a lens ever appearing; a bank's rest in a dome over the spot, as wide as
 * retail's grown sprites, about halfway up their climb; a whirl's circle the spot slowly, as wide as
 * retail's widest sprites circle, climbing the room under its ceiling and short of its walls, swelling
 * as they rise and faded in at the foot and out at the head. While ac.HazeCards shows the retail cards
 * (Shift+F1), and under Classic and Restored, this gives way.
 */
UCLASS()
class UAcHazeCardComponent final : public UActorComponent
{
	GENERATED_BODY()
public:
	UAcHazeCardComponent();
	/** Stands in for Program's haze card when it is one (bHazeCard). */
	static void Attach(class UAcStaticParticleComponent& Program);
	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;
private:
	friend class FAcHazeCardStandInTest;
	/** The haze from its program's first haze emitter: its material (in the quads' tint), where it
	 *  scatters from, how far, and how large its lenses are. False if it has no Remastered tint. */
	bool ReadCard();
	/** Whether SetupId, placed in CellId, is one of the red and magenta layers that fill a dungeon's air (#8609). */
	static bool FillsRoom(EAcHazeKind HazeKind, uint32 SetupId, uint32 CellId);
	/** Make the lenses, each at its own home in the scatter, short of any wall between it and the
	 *  spot; show them while the card draws no more (bShown). */
	void Present(bool bShown);
	/** Wander, swell and thicken each lens at Seconds, faded by Fade (0..1, by distance); a column's
	 *  lenses also climb, and a whirl's circle the spot as they climb. */
	void Animate(double Seconds, float Fade);
	/** Another stand-in for the same setup on the same spot, already standing: its lenses would lie
	 *  exactly on these (they share a seed), so this one gives way to it while it lasts. */
	UAcHazeCardComponent* FindTwin() const;
	TWeakObjectPtr<UAcHazeCardComponent> Twin;
	UPROPERTY(Transient) TObjectPtr<class UAcStaticParticleComponent> Source = nullptr;
	UPROPERTY(Transient) TObjectPtr<class UMaterialInstanceDynamic> Material = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<class UStaticMeshComponent>> Lenses;
	/** Each lens's resting place relative to the program (cm). */
	TArray<FVector> Homes;
	/** A whirl's lenses: each one's starting angle round the spot (radians), how far out it circles
	 *  (cm) and where up the climb it starts (0..1). */
	TArray<FVector> Orbits;
	/** How far a whirl's lenses may circle in each of WallDirections directions round the spot before
	 *  they meet a wall (cm), measured once its lenses are made. */
	static constexpr int32 WallDirections = 16;
	TArray<float> WallCm;
	/** Which kind of haze, where its sprites scatter from relative to the program, how far (cm), and
	 *  a lens's radius (cm); for a column or a bank, how high its sprites climb (cm), and for a
	 *  column how fast (cm/s). */
	EAcHazeKind Kind = EAcHazeKind::None;
	FVector OriginCm{FVector::ZeroVector};
	float SpreadCm = 0.f;
	float RadiusCm = 0.f;
	float ClimbCm = 0.f;
	float ClimbCmPerSecond = 0.f;
	/** How fast a whirl's lenses circle the spot at each end of retail's per-sprite B scale (radians per
	 *  second about world up, signed by the way retail turns; AcHazeCard::WhirlSpin). */
	float SpinAtMinB = 0.f;
	float SpinAtMaxB = 0.f;
	/** Each haze breathes on its own clock. */
	double Seed = 0.;
	/** How bright its glow is for its tint: a whirl's sprite's measured WhirlBrightness, else 1. */
	float Brightness = 1.f;
	/** A whirl whose sprites gather out of clear air: its lenses narrow and shrink as they climb. */
	bool bGathering = false;
	/** One of the dungeon layers that fill their room's air (#8609). */
	bool bFillsRoom = false;
	/** How far such a layer lies flat as a level sheet, for how high its marker hangs over the floor (0..1). */
	float Hang = 0.f;
	bool bRead = false;
	bool bTinted = false;
};
