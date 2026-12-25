#include "AcPlankDock.h"

#include "AcAuthoredPropPolicy.h"
#include "AcPrimitiveDataSlots.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"

using AcAuthoredProp::ERole;

// Local X limits of the four authored decks, in AC metres.
static FVector2D DeckEnds(ERole Role)
{
	if (Role == ERole::DockLanding) { return FVector2D(-1.25, 1.15); }
	if (Role == ERole::DockRamp) { return FVector2D(-0.85, 1.15); }
	return FVector2D(-0.83, 0.87);
}

// The audition orders by absolute UE position; converting AC negates Y.
static bool Before(const FVector& A, const FVector& B)
{
	if (A.X != B.X) { return A.X < B.X; }
	if (A.Y != B.Y) { return A.Y > B.Y; }
	return A.Z < B.Z;
}

const FAcScenePlacement* AcPlankDock::Bind(UStaticMeshComponent& Source, const FAcScenePlacement& Piece,
	TConstArrayView<FAcScenePlacement> Block)
{
	const ERole Role = AcAuthoredProp::Role(Piece.ModelId);
	if (!AcAuthoredProp::IsPlankDock(Role)) { return nullptr; }
	const FAcScenePlacement* FirstRamp = nullptr;
	const FAcScenePlacement* ShoreRamp = nullptr;
	const FAcScenePlacement* FirstPiece = &Piece;
	const FVector Axis = Piece.AcRot.GetForwardVector();
	const FVector2D Ends = DeckEnds(Role);
	double NearestRampSquared = 2.25 * 2.25;
	float ShoreEdge = 0.f;
	double Trim = 0.;
	for (const FAcScenePlacement& Other : Block)
	{
		const ERole Neighbor = AcAuthoredProp::Role(Other.ModelId);
		if (!AcAuthoredProp::IsPlankDock(Neighbor)) { continue; }
		if (Before(Other.AcPos, FirstPiece->AcPos)) { FirstPiece = &Other; }
		const FVector Delta = Other.AcPos - Piece.AcPos;
		const double Along = FVector::DotProduct(Delta, Axis);
		if (Neighbor == ERole::DockRamp)
		{
			if (!FirstRamp || Before(Other.AcPos, FirstRamp->AcPos)) { FirstRamp = &Other; }
			// A crossing can have a ramp on each bank. Bay order stays anchored
			// to the first, but foot traffic and snow follow the nearer shore.
			if (!ShoreRamp || Delta.SizeSquared() < FVector::DistSquared(Piece.AcPos, ShoreRamp->AcPos))
			{
				ShoreRamp = &Other;
			}
			if (Role == ERole::DockLanding && Delta.SizeSquared() < NearestRampSquared && FMath::Abs(Along) > 1.85)
			{
				NearestRampSquared = Delta.SizeSquared();
				ShoreEdge = Along > 0. ? 1.f : -1.f;
			}
		}
		const bool bTerminalJoint = Role == ERole::DockEnd && (Neighbor == ERole::DockSection || Neighbor == ERole::DockLanding);
		if (!bTerminalJoint && !(Role == ERole::DockLanding && Neighbor == ERole::DockRamp)) { continue; }
		const double Alignment = FVector::DotProduct(Axis, Other.AcRot.GetForwardVector());
		if (FMath::Abs(Alignment) < .999 || FMath::Abs(Delta.Y * Axis.X - Delta.X * Axis.Y) > .15 ||
			FMath::Abs(Delta.Z) > .01) { continue; }
		const FVector2D OtherEnds = DeckEnds(Neighbor) * Alignment;
		const double Overlap = Along > 0. ? Ends.Y - Along - FMath::Min(OtherEnds.X, OtherEnds.Y)
			: Along + FMath::Max(OtherEnds.X, OtherEnds.Y) - Ends.X;
		if (Overlap > .01 && Overlap < .08) { Trim = FMath::Sign(Along) * Overlap; }
	}
	const FVector Anchor = FirstRamp ? FirstRamp->AcPos : FirstPiece->AcPos;
	const double DistanceSquared = FVector::DistSquared(Piece.AcPos, Anchor);
	int32 Bay = 0;
	for (const FAcScenePlacement& Other : Block)
	{
		if (!AcAuthoredProp::IsPlankDock(AcAuthoredProp::Role(Other.ModelId))) { continue; }
		const double OtherDistance = FVector::DistSquared(Other.AcPos, Anchor);
		if (OtherDistance < DistanceSquared || (OtherDistance == DistanceSquared && Before(Other.AcPos, Piece.AcPos))) { ++Bay; }
	}
	// Copied to the saved replacement by the authored-prop renderer. Slots match import_plank_dock.py.
	Source.SetCustomPrimitiveDataVector4(AcPrimitiveDataSlots::DockBay, FVector4(Bay, ShoreEdge, Trim * 100., (Trim > 0. ? Ends.Y : Ends.X) * 100.));
	return ShoreRamp;
}
