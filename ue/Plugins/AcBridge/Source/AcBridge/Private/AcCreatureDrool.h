#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/RandomStream.h"
#include "Math/Vector.h"

/**
 * Saliva hanging from a creature's mouth (fx.json drool), simulated in world space. Each strand is a
 * short chain pinned to its point on the lip: it swings and trails as the head moves and stretches
 * under its own weight until a drop lets go. A released drop falls on its own, whatever the head does
 * next. Every strand draws its own length, speed and pause, so no two hang alike. Lengths are the
 * mesh's centimetres times the creature's drawn scale.
 */
class FAcCreatureDroolSim final
{
public:
	static constexpr int32 Segments = 6;
	static constexpr int32 MaxDrops = 16;

	/** An ellipsoid to draw: its centre, long axis (unit), full length and radius, world cm. */
	struct FBlob
	{
		FVector Center = FVector::ZeroVector;
		FVector Axis = FVector::UpVector;
		double Length = 0.0;
		double Radius = 0.0;
	};

	/** One strand per drool point; every strand starts at its anchor, after its own pause. */
	void Reset(TConstArrayView<FVector> Anchors, double Scale, int32 Seed);
	/** Advance with the anchors' current world positions and a world-space wind acceleration (cm/s^2). */
	void Step(TConstArrayView<FVector> Anchors, const FVector& Wind, double Scale, double DeltaSeconds);
	/** The strands as chains of ellipsoids, each with a bead at its tip, and the falling drops. */
	void GetBlobs(double Scale, TArray<FBlob>& OutBlobs) const;
	int32 NumStrands() const { return Strands.Num(); }
	int32 NumDrops() const { return Drops.Num(); }

private:
	friend class FAcCreatureDroolTest;
	struct FStrand
	{
		FVector Points[Segments + 1];
		FVector Previous[Segments + 1];
		double Length = 0.0;
		double MaxLength = 0.0;
		double GrowSpeed = 0.0;
		double Pause = 0.0;
	};
	struct FDrop
	{
		FVector Position = FVector::ZeroVector;
		FVector Velocity = FVector::ZeroVector;
		double Radius = 0.0;
		double Age = 0.0;
	};
	void Restart(FStrand& Strand, const FVector& Anchor, double Scale);
	void Advance(const FVector& Anchor, FStrand& Strand, const FVector& Force, double Scale, double DeltaSeconds);
	TArray<FStrand> Strands;
	TArray<FDrop> Drops;
	FRandomStream Random;
};
