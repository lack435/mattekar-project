#include "AcWorldPick.h"

namespace AcWorldPick
{
	bool IntersectRayTriangle(const FVector& Origin, const FVector& Direction,
		const FVector& A, const FVector& B, const FVector& C, double& OutT)
	{
		const FVector Edge1 = B - A;
		const FVector Edge2 = C - A;
		const FVector P = FVector::CrossProduct(Direction, Edge2);
		const double Determinant = FVector::DotProduct(Edge1, P);
		if (FMath::Abs(Determinant) < UE_DOUBLE_SMALL_NUMBER)
		{
			return false; // the ray runs along the triangle's plane
		}
		const double InverseDeterminant = 1.0 / Determinant;
		const FVector S = Origin - A;
		const double U = FVector::DotProduct(S, P) * InverseDeterminant;
		if (U < 0.0 || U > 1.0)
		{
			return false;
		}
		const FVector Q = FVector::CrossProduct(S, Edge1);
		const double V = FVector::DotProduct(Direction, Q) * InverseDeterminant;
		if (V < 0.0 || U + V > 1.0)
		{
			return false;
		}
		const double T = FVector::DotProduct(Edge2, Q) * InverseDeterminant;
		if (T < 0.0)
		{
			return false;
		}
		OutT = T;
		return true;
	}

	bool IntersectRayBox(const FVector& Origin, const FVector& Direction, const FPickBox& Box,
		double& OutT)
	{
		const FVector LocalOrigin = Box.Rotation.UnrotateVector(Origin - Box.Center);
		const FVector LocalDirection = Box.Rotation.UnrotateVector(Direction);
		double Enter = 0.0;
		double Exit = UE_DOUBLE_BIG_NUMBER;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const double O = LocalOrigin[Axis];
			const double D = LocalDirection[Axis];
			const double E = Box.Extent[Axis];
			if (FMath::Abs(D) < UE_DOUBLE_SMALL_NUMBER)
			{
				if (O < -E || O > E)
				{
					return false;
				}
				continue;
			}
			double Near = (-E - O) / D;
			double Far = (E - O) / D;
			if (Near > Far)
			{
				Swap(Near, Far);
			}
			Enter = FMath::Max(Enter, Near);
			Exit = FMath::Min(Exit, Far);
			if (Enter > Exit)
			{
				return false;
			}
		}
		OutT = Enter;
		return true;
	}

	double RayBoxGap(const FVector& Origin, const FVector& Direction, const FPickBox& Box,
		double& OutRayT, FVector& OutBoxPoint)
	{
		double EnterT = 0.0;
		if (IntersectRayBox(Origin, Direction, Box, EnterT))
		{
			OutRayT = EnterT;
			OutBoxPoint = Origin + Direction * EnterT;
			return 0.0;
		}
		const FVector LocalOrigin = Box.Rotation.UnrotateVector(Origin - Box.Center);
		const FVector LocalDirection = Box.Rotation.UnrotateVector(Direction);
		const auto ClampToBox = [&Box](const FVector& Point)
		{
			return FVector(
				FMath::Clamp(Point.X, -Box.Extent.X, Box.Extent.X),
				FMath::Clamp(Point.Y, -Box.Extent.Y, Box.Extent.Y),
				FMath::Clamp(Point.Z, -Box.Extent.Z, Box.Extent.Z));
		};
		// Alternating projection between two convex sets (the ray and the box) converges on their
		// closest pair; start level with the box center.
		double T = FMath::Max(0.0, FVector::DotProduct(-LocalOrigin, LocalDirection));
		FVector BoxPoint = ClampToBox(LocalOrigin + LocalDirection * T);
		for (int32 Iteration = 0; Iteration < 32; ++Iteration)
		{
			const double NextT = FMath::Max(0.0, FVector::DotProduct(BoxPoint - LocalOrigin, LocalDirection));
			BoxPoint = ClampToBox(LocalOrigin + LocalDirection * NextT);
			const bool bSettled = FMath::Abs(NextT - T) < 0.01;
			T = NextT;
			if (bSettled)
			{
				break;
			}
		}
		OutRayT = T;
		OutBoxPoint = Box.Center + Box.Rotation.RotateVector(BoxPoint);
		return FVector::Dist(LocalOrigin + LocalDirection * T, BoxPoint);
	}

	FChoice Choose(TConstArrayView<FCandidate> Candidates, double TolerancePixels, bool bSelfFirst)
	{
		FChoice Exact;
		FChoice Self;
		FChoice Near;
		for (int32 Index = 0; Index < Candidates.Num(); ++Index)
		{
			const FCandidate& C = Candidates[Index];
			if (C.bExactHit && C.bExactVisible)
			{
				FChoice& Slot = C.bSelf ? Self : Exact;
				if (Slot.Index == INDEX_NONE || C.HitDistance < Candidates[Slot.Index].HitDistance)
				{
					Slot.Index = Index;
				}
			}
			if (!C.bSelf && C.bNearMiss && C.bNearVisible && C.MissPixels <= TolerancePixels)
			{
				if (Near.Index == INDEX_NONE)
				{
					Near.Index = Index;
					continue;
				}
				const FCandidate& Best = Candidates[Near.Index];
				const bool bCloserOnScreen = C.MissPixels < Best.MissPixels - 1.0;
				const bool bTiedButNearer = FMath::Abs(C.MissPixels - Best.MissPixels) <= 1.0 &&
					C.NearDistance < Best.NearDistance;
				if (bCloserOnScreen || bTiedButNearer)
				{
					Near.Index = Index;
				}
			}
		}
		// Mirrored objects carry no occluding collision, so only a nearer exact hit says one stands in front.
		if (bSelfFirst && Self.Index != INDEX_NONE &&
			(Exact.Index == INDEX_NONE || Candidates[Self.Index].HitDistance <= Candidates[Exact.Index].HitDistance))
		{
			Self.Rule = ERule::SelfHit;
			return Self;
		}
		if (Exact.Index != INDEX_NONE)
		{
			Exact.Rule = ERule::ExactHit;
			return Exact;
		}
		if (Near.Index != INDEX_NONE)
		{
			Near.Rule = ERule::NearMiss;
			return Near;
		}
		if (Self.Index != INDEX_NONE)
		{
			Self.Rule = ERule::SelfHit;
			return Self;
		}
		return FChoice();
	}

	const TCHAR* RuleName(ERule Rule)
	{
		switch (Rule)
		{
		case ERule::ExactHit: return TEXT("exact-hit");
		case ERule::SelfHit: return TEXT("self");
		case ERule::NearMiss: return TEXT("near-miss");
		default: return TEXT("none");
		}
	}

	const TCHAR* ShapeSourceName(EShapeSource Source)
	{
		switch (Source)
		{
		case EShapeSource::Triangles: return TEXT("triangles");
		case EShapeSource::Collision: return TEXT("collision");
		case EShapeSource::BoneBoxes: return TEXT("bone-boxes");
		case EShapeSource::BoundsBox: return TEXT("bounds-box");
		default: return TEXT("none");
		}
	}

	const TCHAR* VerdictName(EVerdict Verdict)
	{
		switch (Verdict)
		{
		case EVerdict::Chosen: return TEXT("CHOSEN");
		case EVerdict::Behind: return TEXT("behind");
		case EVerdict::Occluded: return TEXT("occluded");
		case EVerdict::NearMissLost: return TEXT("near-miss-lost");
		case EVerdict::NearMissOccluded: return TEXT("near-miss-occluded");
		case EVerdict::Missed: return TEXT("missed");
		case EVerdict::SelfDeferred: return TEXT("self-deferred");
		case EVerdict::NoGeometry: return TEXT("no-geometry");
		default: return TEXT("?");
		}
	}
}

void FAcWorldPickReport::Describe(TArray<FString>& OutLines) const
{
	using namespace AcWorldPick;
	OutLines.Add(FString::Printf(
		TEXT("AC_PICK chosen=0x%08X rule=%s ray=%s origin=(%.0f,%.0f,%.0f) dir=(%.3f,%.3f,%.3f) tolPx=%.1f ")
		TEXT("blocker=%s blockerCm=%.0f considered=%d reported=%d ms=%.2f"),
		ChosenId, RuleName(Rule), bCursorRay ? TEXT("cursor") : TEXT("center"),
		RayOrigin.X, RayOrigin.Y, RayOrigin.Z, RayDirection.X, RayDirection.Y, RayDirection.Z,
		TolerancePixels, bHaveBlocker ? *BlockerName : TEXT("-"), bHaveBlocker ? BlockerDistance : -1.0,
		ConsideredCount, Candidates.Num(), PickMilliseconds));
	for (const FAcWorldPickCandidateReport& C : Candidates)
	{
		OutLines.Add(FString::Printf(
			TEXT("AC_PICK   0x%08X verdict=%s src=%s actor=%s mesh=%s self=%d character=%d ")
			TEXT("exact=%d exactCm=%.0f nearPx=%.1f nearCm=%.0f occluder=%s occluderCm=%.0f"),
			C.Id, VerdictName(C.Verdict), ShapeSourceName(C.Source), *C.ActorName, *C.MeshName,
			C.bSelf ? 1 : 0, C.bCharacter ? 1 : 0,
			C.Result.bExactHit ? 1 : 0, C.Result.bExactHit ? C.Result.HitDistance : -1.0,
			C.Result.bNearMiss ? C.Result.MissPixels : -1.0, C.Result.bNearMiss ? C.Result.NearDistance : -1.0,
			C.OccluderName.IsEmpty() ? TEXT("-") : *C.OccluderName,
			C.OccluderName.IsEmpty() ? -1.0 : C.OccluderDistance));
	}
}
