#include "AcExcavatedPassageMesh.h"

#include "AcEnvCellPatch.h"
#include "Math/RandomStream.h"
#include "ProceduralMeshComponent.h"

static double Ease(double A, double B, double Value)
{
	const double T = FMath::Clamp((Value - A) / (B - A), 0., 1.);
	return T * T * (3. - 2. * T);
}

static double Bell(double Value)
{
	return FMath::Exp(-Value * Value);
}

static double BedHeight(double X, double Y)
{
	return 211. + 12. * FMath::Sin((X + Y) / 118.) + 7. * FMath::Cos((X - 2. * Y) / 104.) -
	       51. * Bell((X + 241.) / 97.) * Bell((Y - 31.) / 175.) + 38. * Bell((X + 248.) / 80.) * Bell((Y + 220.) / 81.);
}

// Positive inside the room. Round the three measured courses of a bank at their
// intersections. A diagonal return has the same setbacks in X+Y as a side in X.
static double RoundedMinimum(double A, double B, double Width)
{
	const double Overlap = FMath::Max(0., Width - FMath::Abs(A - B));
	return FMath::Min(A, B) - Overlap * Overlap / (4. * Width);
}

static double BankClearance(double Across, double Height, bool bDiagonal)
{
	const double Foot = (230. - Across + Height * (36.667 / 210.)) * (bDiagonal ? .70186 : .98532);
	const double Middle = (266.667 - Across - (Height - 210.) * .36377) * (bDiagonal ? .68481 : .93974);
	const double Shoulder = (230.29 - Across - (Height - 310.) * (85.29 / 65.)) * (bDiagonal ? .51835 : .60614);
	return RoundedMinimum(RoundedMinimum(Foot, Middle, 26.), Shoulder, 32.);
}

// All four parts of the gray junction share this frame, including their socket rings.
// The cross passage and the stem meet around two clipped corners, beneath one vault.
static double JunctionClearance(const FVector& P, bool bFourWay)
{
	const double X = FMath::Abs(P.X);
	const double Y = bFourWay ? FMath::Abs(P.Y) : P.Y;
	const double Diagonal = BankClearance(X + Y - 433.5, P.Z, true);
	const double Stem = BankClearance(X, P.Z, false);
	const double Cross = BankClearance(Y, P.Z, false);
	const double Turn = -RoundedMinimum(RoundedMinimum(-Cross, -Stem, 40.), -Diagonal, 46.);
	const double Banks = bFourWay ? Turn : FMath::Min(BankClearance(-P.Y, P.Z, false), Turn);
	const double Vault = RoundedMinimum(Banks, 375. - P.Z, 48.);
	if (P.Z - Vault < 64.)
	{
		// A shallow toe of fallen earth, wider in pockets. The floor and wall
		// sample the same surface, including across the junction's member cells.
		const double Width = 43. + 13. * FMath::Sin(P.X / 76. + P.Y / 69.) + 7. * FMath::Cos((P.Y - P.X) / 37.);
		return RoundedMinimum(Vault, P.Z, Width);
	}
	return Vault;
}

namespace
{
struct FPassageField
{
	bool bBend = false;
	bool bExtended = false;
	double OuterEnd = 500.;
	AcExcavatedPassageMesh::ELowerFit LowerFit = AcExcavatedPassageMesh::ELowerFit::None;
	FVector Downhill = FVector::ZeroVector;

	bool IsGrayElbow() const
	{
		using AcExcavatedPassageMesh::ELowerFit;
		return LowerFit == ELowerFit::Elbow || LowerFit == ELowerFit::ElbowToConnector;
	}
	bool IsFourWay() const
	{
		using AcExcavatedPassageMesh::ELowerFit;
		return LowerFit == ELowerFit::Landing || LowerFit == ELowerFit::Crossing;
	}
	double SocketWeight(const FVector& Point) const;
	double Clearance(const FVector& Point) const;
	double CrownHeight(const FVector& Point) const;

	double Reach(const FVector& Point, double Fade) const;
	void RoundJunction(FVector& Point, FVector& Normal) const;
	FVector ExcavatedPoint(const FVector& Point) const;
};
}

// In each cell frame, downhill and its perpendicular describe the same ring.
double FPassageField::SocketWeight(const FVector& Point) const
{
	using AcExcavatedPassageMesh::ELowerFit;
	if (LowerFit != ELowerFit::Ramp && LowerFit != ELowerFit::Landing) { return 0.; }
	const double Socket = LowerFit == ELowerFit::Ramp ? 1500. : -500.;
	return Ease(120., 0., FMath::Abs(FVector::DotProduct(Downhill, Point) - Socket));
}

double FPassageField::Clearance(const FVector& Point) const
{
	const bool bStraight = LowerFit == AcExcavatedPassageMesh::ELowerFit::Straight;
	if (bStraight || IsGrayElbow())
	{
		// The 302 cm radius continues tangentially into the two straight mouths.
		const FVector2D Radial(FMath::Max(0., Point.X + 302.), FMath::Max(0., 302. - Point.Y));
		const double Across = bStraight ? FMath::Abs(Point.X) : FMath::Abs(Radial.Size() - 302.);
		const double Bank = BankClearance(Across, Point.Z, false);
		return RoundedMinimum(RoundedMinimum(Bank, 375. - Point.Z, 48.), Point.Z, 43.);
	}
	const double Native = JunctionClearance(Point, IsFourWay());
	const double Blend = SocketWeight(Point);
	if (Blend == 0.) { return Native; }
	const double Across = FMath::Abs(Downhill.X * Point.Y - Downhill.Y * Point.X);
	const double Bank = RoundedMinimum(BankClearance(Across, Point.Z, false), 375. - Point.Z, 48.);
	return FMath::Lerp(Native, RoundedMinimum(Bank, Point.Z, 46.), Blend);
}

double FPassageField::CrownHeight(const FVector& Point) const
{
	const double Across = Downhill.X * Point.Y - Downhill.Y * Point.X;
	return FMath::Lerp(BedHeight(Point.Y, -Point.X), 211. + 9. * FMath::Sin(Across / 88.), SocketWeight(Point));
}

double FPassageField::Reach(const FVector& Point, double Fade) const
{
	const double Along = FMath::Max(FMath::Abs(Point.X), FMath::Abs(Point.Y));
	const double Native = Ease(0., Fade, 500. - Along);
	if (LowerFit == AcExcavatedPassageMesh::ELowerFit::ElbowToConnector)
	{
		return FMath::Min(Native, Ease(0., Fade, Point.X + 302.));
	}
	const double Socket = SocketWeight(Point);
	if (!bExtended) { return FMath::Max(Native, Socket); }
	// Match the unextended centre at 433.5 cm. Carry full relief through the
	// old 500 cm boundary, then feather it out at the connector's retail end.
	return FMath::Max(Socket, FMath::Lerp(Native, 1., Ease(433.5, 500., Along)) * Ease(0., Fade, OuterEnd - Along));
}

void FPassageField::RoundJunction(FVector& Point, FVector& Normal) const
{
	const FVector Slope(
		Clearance(Point + FVector::XAxisVector) - Clearance(Point - FVector::XAxisVector),
		Clearance(Point + FVector::YAxisVector) - Clearance(Point - FVector::YAxisVector),
		Clearance(Point + FVector::ZAxisVector) - Clearance(Point - FVector::ZAxisVector));
	const FVector Gradient = .5 * Slope;
	// Keep the native silhouette at the outer socket. On the walking lane the
	// clearance field already resolves to the unmodified floor plane.
	// A circular bank cuts behind the turn's flat outer facets. Keep some of their profile so the recess stays shallow.
	const double Rounding = IsGrayElbow() ? .48 : 1.;
	Point -= Rounding * Reach(Point, 80.) * Clearance(Point) * Gradient / FMath::Max(.1, Gradient.SizeSquared());
	Normal = Gradient.GetSafeNormal(UE_SMALL_NUMBER, Normal);
}

// A continuous deformation, including across the original wall-course and roof boundaries.
FVector FPassageField::ExcavatedPoint(const FVector& P) const
{
	const double X = P.Y, Y = -P.X, H = P.Z;
	const double Bed = CrownHeight(P);
	const double Relative = H - Bed;
	const double Along = X < 0. ? Y : X - FMath::Abs(Y) + 165.;
	const double Strike = (Along + 12. * FMath::Sin(H / 69.) + 17. * FMath::Sin(Along / 180.)) / 25.;
	const double Joints = FMath::Pow(.5 + .5 * FMath::Cos(Strike), 5.);
	const double Depth = 8. + (18. + 10. * FMath::Sin(Along / 136.)) * Joints * Ease(4., 48., H) * Ease(6., 54., -Relative) +
	                     15. * Bell((Relative + 16.) / 19.) - 6. * Bell((Relative - 8.) / 25.);
	// Offset into solid only. The running floor and the original outer socket stay pinned.
	FVector Out = bBend ? FVector(1., 1., 0.).GetSafeNormal() * FMath::Sign(P.X + P.Y + 500.)
	                          : FVector(P.X * Ease(-140., 220., X), P.Y < 0. ? -300. : P.Y, 0.).GetSafeNormal();
	if (LowerFit == AcExcavatedPassageMesh::ELowerFit::Straight)
	{
		Out = FVector::XAxisVector * FMath::Sign(P.X);
	}
	else if (IsGrayElbow())
	{
		const FVector Radial(FMath::Max(0., P.X + 302.), FMath::Min(0., P.Y - 302.), 0.);
		Out = .62 * Radial.GetSafeNormal() * FMath::Sign(Radial.Size() - 302.);
	}
	const double Roof = 24. + 8. * FMath::Sin((X - Y) / 153.) + 17. * Ease(-20., 27., Y - .52 * X + 16. * FMath::Sin(X / 92.));
	const double Wall = Ease(0., 39., H) * Ease(375., 200., H);
	const double Ceiling = Ease(210., 375., H);
	FVector Relief = Out * (Depth * Wall) + FVector::UpVector * (Roof * Ceiling);
	const double Blend = SocketWeight(P);
	if (Blend > 0.)
	{
		const FVector Side(-Downhill.Y, Downhill.X, 0.);
		const double Across = FVector::DotProduct(P, Side);
		const double Ledge = 8. + 15. * Bell((Relative + 16.) / 22.);
		const double Arch = 30. + 9. * FMath::Sin(Across / 105.);
		Relief = FMath::Lerp(Relief, Side * FMath::Sign(Across) * (Ledge * Wall) + FVector::UpVector * (Arch * Ceiling), Blend);
	}
	return P + Reach(P, 112.) * Relief;
}

namespace
{
struct FPanel
{
	TArray<FVector> Corners;
	FVector Center = FVector::ZeroVector;
	FVector Normal = FVector::ZeroVector;
};
} // namespace

// Break long edges at the corners of adjoining panels before subdividing, including the
// mid-wall T junction. Shared edge samples then agree, independent of polygon winding.
static TArray<FVector> Perimeter(const FPanel& Panel, const TArray<FVector>& Corners)
{
	TArray<FVector> Ring;
	for (int32 Edge = 0; Edge < Panel.Corners.Num(); ++Edge)
	{
		const FVector A = Panel.Corners[Edge], B = Panel.Corners[(Edge + 1) % Panel.Corners.Num()];
		const FVector Delta = B - A;
		TArray<double> Stops{0., 1.};
		for (const FVector& Point : Corners)
		{
			const double T = FVector::DotProduct(Point - A, Delta) / Delta.SizeSquared();
			if (T > .001 && T < .999 && (A + T * Delta).Equals(Point, .08))
			{
				Stops.AddUnique(T);
			}
		}
		Stops.Sort();
		for (int32 I = 1; I < Stops.Num(); ++I)
		{
			const int32 Spans = FMath::Max(1, FMath::RoundToInt(Delta.Size() * (Stops[I] - Stops[I - 1]) / 18.));
			for (int32 S = 0; S < Spans; ++S)
			{
				Ring.Add(A + Delta * FMath::Lerp(Stops[I - 1], Stops[I], static_cast<double>(S) / Spans));
			}
		}
	}
	return Ring;
}

static void AddPanel(FProcMeshSection& Section, const FPanel& Panel, const TArray<FVector>& Ring, int32 Rows, const FPassageField& Field)
{
	const auto Vertex = [&](const FVector& Base) {
		FProcMeshVertex V;
		FVector Surface = Base;
		FVector SurfaceNormal = Panel.Normal;
		if (!Field.bBend)
		{
			Field.RoundJunction(Surface, SurfaceNormal);
		}
		V.Position = Field.ExcavatedPoint(Surface);
		// Carry the rounded surface's tangent plane through the relief deformation.
		const FVector Across =
		    FVector::CrossProduct(SurfaceNormal, FMath::Abs(SurfaceNormal.Z) > .98 ? FVector::YAxisVector : FVector::UpVector).GetSafeNormal();
		const FVector Up = FVector::CrossProduct(SurfaceNormal, Across);
		const FVector Du = Field.ExcavatedPoint(Surface + Across) - Field.ExcavatedPoint(Surface - Across);
		const FVector Dv = Field.ExcavatedPoint(Surface + Up) - Field.ExcavatedPoint(Surface - Up);
		V.Normal = FVector::CrossProduct(Du, Dv).GetSafeNormal();
		if (Field.bBend && FMath::Abs(Panel.Normal.Z) < .99)
		{
			const double Pitch = FMath::Lerp(.16, -.81, Ease(177., 310., Base.Z));
			const FVector BankNormal(Panel.Normal.GetSafeNormal2D() * FMath::Sqrt(1. - Pitch * Pitch) + FVector(0, 0, Pitch));
			V.Normal = (V.Normal + BankNormal - Panel.Normal).GetSafeNormal();
		}
		V.Tangent = FProcMeshTangent(Du.GetSafeNormal(), false);
		V.UV0 = FVector2D(Base.Y, -Base.X) / 100.;
		const double Crown = Ease(-14., 15., V.Position.Z - Field.CrownHeight(V.Position));
		const double Floor = !Field.bBend && Base.Z < 64. ? Ease(.28, .92, SurfaceNormal.Z) : (Panel.Normal.Z > .99 ? 1. : 0.);
		V.Color = FColor(Field.bBend ? 255 : 0, FMath::RoundToInt(255. * Floor), Field.LowerFit == AcExcavatedPassageMesh::ELowerFit::Straight ? 192 : Field.IsFourWay() ? 128 : Field.IsGrayElbow() ? 64 : 0, FMath::RoundToInt(255. * Crown));
		Section.SectionLocalBox += V.Position;
		return Section.ProcVertexBuffer.Add(V);
	};
	const int32 Middle = Vertex(Panel.Center), Count = Ring.Num();
	for (int32 Row = 1; Row <= Rows; ++Row)
	{
		const int32 Start = Section.ProcVertexBuffer.Num();
		for (const FVector& Point : Ring)
		{
			Vertex(FMath::Lerp(Panel.Center, Point, static_cast<double>(Row) / Rows));
		}
		for (int32 I = 0; I < Count; ++I)
		{
			const int32 J = (I + 1) % Count;
			const uint32 A = Row == 1 ? Middle : Start - Count + I;
			Section.ProcIndexBuffer.Append({A, static_cast<uint32>(Start + I), static_cast<uint32>(Start + J)});
			if (Row > 1)
			{
				Section.ProcIndexBuffer.Append({A, static_cast<uint32>(Start + J), static_cast<uint32>(Start - Count + J)});
			}
		}
	}
}

// A broken flake with a blunt, off-centre crown and buried sides. All fragments
// share the room draw and the cut-earth graph's gravel finish (UV.x > 20).
static void AddStone(FProcMeshSection& Section, const FVector& Center, double Radius, FRandomStream Random)
{
	const int32 Sides = Random.RandRange(5, 7);
	const double Yaw = Random.FRandRange(0.f, 2.f * PI);
	const double Breadth = Random.FRandRange(.43f, .86f);
	const double Height = Radius * Random.FRandRange(.42f, .90f);
	const FVector Long(FMath::Cos(Yaw), FMath::Sin(Yaw), 0.);
	const FVector Short(-Long.Y, Long.X, 0.);
	const FVector CrownOffset = Long * Radius * Random.FRandRange(-.23f, .23f);
	const uint32 Start = Section.ProcVertexBuffer.Num();
	const auto Add = [&](const FVector& Offset, const FVector& Normal)
	{
		FProcMeshVertex& Vertex = Section.ProcVertexBuffer.AddDefaulted_GetRef();
		Vertex.Position = Center + Offset;
		Vertex.Normal = Normal.GetSafeNormal();
		Vertex.Tangent = FProcMeshTangent(FVector::VectorPlaneProject(Long, Vertex.Normal).GetSafeNormal(), false);
		Vertex.Color = FColor(0, 0, 0, 0);
		Vertex.UV0 = FVector2D(24., 0.);
		Section.SectionLocalBox += Vertex.Position;
	};
	for (int32 Side = 0; Side < Sides; ++Side)
	{
		const double Angle = 2. * PI * (Side + Random.FRandRange(-.15f, .15f)) / Sides;
		const FVector Face = Long * FMath::Cos(Angle) + Short * FMath::Sin(Angle) * Breadth;
		const FVector Rim = Face * Radius * Random.FRandRange(.79f, 1.16f);
		Add(Rim - FVector::UpVector * Height * .85, Face);
		Add(Rim * Random.FRandRange(.48f, .85f) + CrownOffset + FVector::UpVector * Height * Random.FRandRange(.46f, .89f),
			Face + FVector::UpVector * .85);
	}
	Add(CrownOffset + FVector::UpVector * Height, FVector::UpVector);
	for (int32 Side = 0; Side < Sides; ++Side)
	{
		const uint32 A = Start + 2 * Side, B = Start + 2 * ((Side + 1) % Sides);
		Section.ProcIndexBuffer.Append({A, A + 1, B, B, A + 1, B + 1, A + 1, Start + 2 * Sides, B + 1});
	}
}

static void AddWallFall(TArray<FProcMeshSection>& Levels, const FPanel& Panel, const FPassageField& Field)
{
	// Only real wall toes own rubble. A portal edge on a floor patch owns none.
	const FVector Inward = Panel.Normal.GetSafeNormal2D();
	for (int32 Edge = 0; Edge < Panel.Corners.Num(); ++Edge)
	{
		const FVector A = Panel.Corners[Edge], B = Panel.Corners[(Edge + 1) % Panel.Corners.Num()];
		if (FMath::Abs(A.Z) > .1 || FMath::Abs(B.Z) > .1) { continue; }
		const FVector Along = (B - A).GetSafeNormal();
		const double Length = (B - A).Size();
		FRandomStream Random(HashCombineFast(GetTypeHash(A), GetTypeHash(B)));
		for (double Run = Random.FRandRange(9.f, 23.f); Run < Length - 4.; Run += Random.FRandRange(40.f, 92.f))
		{
			const FVector Pocket = A + Along * Run;
			const bool bLowerBank = Field.OuterEnd > 1000. && Pocket.GetAbsMax() > 1200.;
			const int32 Count = Random.RandRange(4, bLowerBank ? 16 : 10);
			for (int32 Index = 0; Index < Count; ++Index)
			{
				const double Radius = Index == 0 ? Random.FRandRange(7.f, 13.f) : Random.FRandRange(2.3f, 6.8f);
				const double Station = Run + Random.FRandRange(-21.f, 21.f);
				if (Station < Radius || Station + Radius > Length) { continue; }
				const double Offset = Index == 0 ? Random.FRandRange(2.f, 15.f) : Random.FRandRange(4.f, 40.f);
				FVector Center = A + Along * Station + Inward * Offset;
				if (FMath::Max(FMath::Abs(Center.X), FMath::Abs(Center.Y)) + Radius >= Field.OuterEnd - 1.) { continue; }
				FVector Normal = FVector::UpVector;
				Field.RoundJunction(Center, Normal);
				Center = Field.ExcavatedPoint(Center);
				const FRandomStream Shape(Random.GetUnsignedInt());
				for (int32 Level = 0; Level < Levels.Num(); ++Level)
				{
					if (Level == 0 || Radius >= 2. + Level) { AddStone(Levels[Level], Center, Radius, Shape); }
				}
			}
		}
	}
}

TArray<FProcMeshSection> AcExcavatedPassageMesh::Build(const FAcEnvCell& Cell, bool bBend, const FTransform* BayFrame, bool bDescent, ELowerFit LowerFit)
{
	const FVector Downhill = LowerFit == ELowerFit::Ramp && BayFrame ? BayFrame->TransformVectorNoScale(FVector::YAxisVector) : -FVector::XAxisVector;
	const FPassageField Field{bBend, BayFrame != nullptr, bDescent ? 1500. : (BayFrame ? 698. : 500.), LowerFit, Downhill};
	constexpr double Grade = .6;
	const bool bConnector = BayFrame && !BayFrame->Equals(FTransform::Identity);
	TArray<FPanel> Panels;
	TArray<FVector> Corners;
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		FPanel& Panel = Panels.AddDefaulted_GetRef();
		const FVector Along = AcEnvCellPatch::Along(Patch.Normal), Up = FVector::CrossProduct(Patch.Normal, Along);
		Panel.Normal = Patch.Normal * FVector(1, -1, 1);
		if (bDescent)
		{
			Panel.Normal.Y -= Grade * Panel.Normal.Z;
			Panel.Normal.Normalize();
		}
		if (bConnector) { Panel.Normal = BayFrame->TransformVectorNoScale(Panel.Normal); }
		for (const FVector2D& UV : Patch.Outline)
		{
			FVector P = (Patch.Normal * Patch.Distance + Along * UV.X + Up * UV.Y) * FVector(100, -100, 100);
			if (bConnector)
			{
				if (bDescent)
				{
					P.Z += Grade * (P.Y + 500.);
					if (LowerFit == ELowerFit::Ramp && FMath::IsNearlyEqual(P.Y, 500., .02) && FMath::Abs(P.Z) < .02 &&
						FMath::IsNearlyEqual(FMath::Abs(P.X), 230.29, .02)) { P.X = FMath::Sign(P.X) * 230.; }
					if (FMath::IsNearlyEqual(P.Y, -500., .02) && FMath::Abs(P.Z) < .02 &&
						FMath::IsNearlyEqual(FMath::Abs(P.X), 230., .02)) { P.X = FMath::Sign(P.X) * 230.29; }
				}
				// The surveyed floor corners differ by 2.9 mm at the common ring.
				if (FMath::IsNearlyEqual(P.X, -500., .02) && FMath::Abs(P.Z) < .02 &&
					FMath::IsNearlyEqual(FMath::Abs(P.Y), 230., .02)) { P.Y = FMath::Sign(P.Y) * 230.29; }
				P = BayFrame->TransformPosition(P);
			}
			const FVector Snapped = P.GridSnap(.05);
			Panel.Corners.Add(Snapped);
			Panel.Center += Snapped;
			Corners.AddUnique(Snapped);
		}
		Panel.Center /= Panel.Corners.Num();
	}
	TArray<FProcMeshSection> Levels;
	Levels.SetNum(3);
	for (const FPanel& Panel : Panels)
	{
		const TArray<FVector> Ring = Perimeter(Panel, Corners);
		double Radius = 0.;
		for (const FVector& Point : Panel.Corners)
		{
			Radius = FMath::Max(Radius, (Point - Panel.Center).Size());
		}
		for (int32 Level = 0; Level < Levels.Num(); ++Level)
		{
			AddPanel(Levels[Level], Panel, Ring, FMath::Max(1, FMath::CeilToInt(Radius / (24. * (1 << Level)))), Field);
		}
		if (!bBend && FMath::Abs(Panel.Normal.Z) < .4) { AddWallFall(Levels, Panel, Field); }
	}
	if (bConnector)
	{
		for (FProcMeshSection& Level : Levels)
		{
			Level.SectionLocalBox.Init();
			for (FProcMeshVertex& Vertex : Level.ProcVertexBuffer)
			{
				Vertex.Position = BayFrame->InverseTransformPosition(Vertex.Position);
				Vertex.Normal = BayFrame->InverseTransformVectorNoScale(Vertex.Normal);
				Vertex.Tangent.TangentX = BayFrame->InverseTransformVectorNoScale(Vertex.Tangent.TangentX);
				if (bDescent)
				{
					// Use the original panel station so displaced socket vertices still meet
					// the level mouth. Loose fragments follow the grade at their own positions.
					const FVector Base(-100. * Vertex.UV0.Y, 100. * Vertex.UV0.X, 0.);
					const double Run = 500. + (Vertex.UV0.X > 20. ? Vertex.Position.Y : BayFrame->InverseTransformPosition(Base).Y);
					Vertex.Position.Z -= Grade * Run;
					const double Pitch = Grade * Ease(0., 50., Run) * Ease(0., 50., 1000. - Run);
					Vertex.Normal.Y += Pitch * Vertex.Normal.Z;
					Vertex.Normal.Normalize();
					Vertex.Tangent.TangentX.Z -= Pitch * Vertex.Tangent.TangentX.Y;
					Vertex.Tangent.TangentX.Normalize();
					Vertex.Color.B = 255;
				}
				Level.SectionLocalBox += Vertex.Position;
			}
		}
	}
	return Levels;
}
