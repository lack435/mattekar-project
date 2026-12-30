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
static double JunctionClearance(const FVector& P, bool bFourWay, double Corner)
{
	const double X = FMath::Abs(P.X);
	const double Y = bFourWay ? FMath::Abs(P.Y) : P.Y;
	const double Diagonal = BankClearance(X + Y - Corner, P.Z, true);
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
	uint32 CrownVariant = 0;
	double Corner = 433.5;

	bool IsReducer() const { return LowerFit == AcExcavatedPassageMesh::ELowerFit::Reducer; }
	bool IsAxial() const { return LowerFit == AcExcavatedPassageMesh::ELowerFit::Straight || IsReducer(); }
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
	FVector BrokenLintel(const FVector& Point) const;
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
	if (IsReducer())
	{
		// The broad mouth, the taper and its two triangular side cells
		// all sample this field at the same station in the tile.
		const double Across = FMath::Abs(Point.X);
		const double T = FMath::Clamp(.5 + Point.Y * .003, 0., 1.);
		const double Bank = FMath::Lerp(BankClearance(Across, Point.Z, false), 500. / 3. - Across, T);
		const double Vault = RoundedMinimum(Bank, 375. - 75. * T - Point.Z, 52. + 27. * T);
		return RoundedMinimum(Vault, Point.Z, 39. - 15. * T);
	}
	const bool bStraight = LowerFit == AcExcavatedPassageMesh::ELowerFit::Straight;
	if (bStraight || IsGrayElbow())
	{
		// The 302 cm radius continues tangentially into the two straight mouths.
		const FVector2D Radial(FMath::Max(0., Point.X + 302.), FMath::Max(0., 302. - Point.Y));
		const double Across = bStraight ? FMath::Abs(Point.X) : FMath::Abs(Radial.Size() - 302.);
		const double Bank = BankClearance(Across, Point.Z, false);
		return RoundedMinimum(RoundedMinimum(Bank, 375. - Point.Z, 48.), Point.Z, 43.);
	}
	const double Native = JunctionClearance(Point, IsFourWay(), Corner);
	const double Blend = SocketWeight(Point);
	if (Blend == 0.) { return Native; }
	const double Across = FMath::Abs(Downhill.X * Point.Y - Downhill.Y * Point.X);
	const double Bank = RoundedMinimum(BankClearance(Across, Point.Z, false), 375. - Point.Z, 48.);
	return FMath::Lerp(Native, RoundedMinimum(Bank, Point.Z, 46.), Blend);
}

double FPassageField::CrownHeight(const FVector& Point) const
{
	const double Across = Downhill.X * Point.Y - Downhill.Y * Point.X;
	const double Bed = BedHeight(Point.Y, -Point.X);
	if (IsReducer()) { return FMath::Lerp(Bed, 150., Ease(-166.67, 166.67, Point.Y)); }
	return FMath::Lerp(Bed, 211. + 9. * FMath::Sin(Across / 88.), SocketWeight(Point));
}

double FPassageField::Reach(const FVector& Point, double Fade) const
{
	const double Along = FMath::Max(FMath::Abs(Point.X), FMath::Abs(Point.Y));
	const double Native = Ease(0., Fade, 500. - Along);
	if (IsReducer())
	{
		// Keep the full rectangle for a native door or a change of finish.
		return FMath::Min(Native, Ease(0., Fade, 166.65 - Point.Y));
	}
	if (LowerFit == AcExcavatedPassageMesh::ELowerFit::ElbowToConnector)
	{
		return FMath::Min(Native, Ease(0., Fade, Point.X + 302.));
	}
	const double Socket = SocketWeight(Point);
	if (!bExtended) { return FMath::Max(Native, Socket); }
	// Match the unextended centre at its rim. Carry full relief through the
	// old 500 cm boundary, then feather it out at the connector's retail end.
	return FMath::Max(Socket, FMath::Lerp(Native, 1., Ease(Corner, 500., Along)) * Ease(0., Fade, OuterEnd - Along));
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
	FVector Projection = Gradient;
	if (IsReducer()) { Projection.Y = 0.; }
	Point -= Rounding * Reach(Point, 80.) * Clearance(Point) * Projection / FMath::Max(.1, Projection.SizeSquared());
	Normal = Gradient.GetSafeNormal(UE_SMALL_NUMBER, Normal);
}

void AcExcavatedPassageMesh::BlendBendNormals(FProcMeshSection& Section, uint8 MixedEnds)
{
	// A diagonal panel follows X+Y through the turn. At each end sample
	// the adjoining bank at that same course, without moving the silhouette.
	FPassageField Junction;
	Junction.LowerFit = ELowerFit::Crossing;
	for (FProcMeshVertex& Vertex : Section.ProcVertexBuffer)
	{
		const FVector& P = Vertex.Position;
		const bool bWest = P.X < P.Y;
		if (!(MixedEnds & (bWest ? 2 : 8))) { continue; }
		const double Distance = 500. + (bWest ? P.X : P.Y);
		if (Distance >= 112.) { continue; }
		const double Across = P.X + P.Y + 500.;
		FVector Rim = bWest ? FVector(-500., Across, P.Z) : FVector(Across, -500., P.Z);
		FVector Normal = Vertex.Normal;
		Junction.RoundJunction(Rim, Normal);
		Vertex.Normal = FMath::Lerp(Vertex.Normal, Normal, Ease(112., 0., Distance)).GetSafeNormal();
		Vertex.Tangent.TangentX = FVector::VectorPlaneProject(Vertex.Tangent.TangentX, Vertex.Normal).GetSafeNormal();
	}
}

// Both sides shade the same section without moving a single rim or tread
// vertex. Keep the full pitch between grades and bisect it at a landing.
void AcExcavatedPassageMesh::BlendGradeEnds(FProcMeshSection& Section, TConstArrayView<FGradeEnd> Ends,
	bool bGrade, int32 FlightIndex)
{
	FPassageField Profile;
	Profile.LowerFit = ELowerFit::Straight;
	int32 Continuing = 0;
	for (const FGradeEnd& End : Ends)
	{
		if (End.bContinuous) { Continuing |= End.bLower ? 2 : 1; }
	}
	for (FProcMeshVertex& Vertex : Section.ProcVertexBuffer)
	{
		if (Vertex.UV0.X > 20.) { continue; }
		if (bGrade && Continuing)
		{
			// The shader carries the shale chart down the entire flight.
			Vertex.UV1 = FVector2D(FlightIndex, Continuing);
		}
		for (const FGradeEnd& End : Ends)
		{
			const FVector Down = End.Rim.GetSafeNormal2D() * (End.bLower == bGrade ? 1. : -1.);
			const FVector Delta = Vertex.Position - End.Rim;
			const double Run = FVector::DotProduct(Down, Delta);
			const double Fade = Ease(106., 0., FMath::Abs(Run));
			if (Fade <= 0.) { continue; }
			const FVector Side(Down.Y, -Down.X, 0.);
			const double Across = FVector::DotProduct(Side, Delta);
			const double Height = Delta.Z + (bGrade ? .6 * Run : 0.);
			FVector Point(Across, 0., Height);
			FVector Normal = FVector::UpVector;
			Profile.RoundJunction(Point, Normal);
			const FVector Level = Side * Normal.X + FVector::UpVector * Normal.Z;
			const FVector Sloped = (Level + Down * (.6 * Normal.Z)).GetSafeNormal();
			const FVector Target = End.bContinuous ? Sloped : (Level + Sloped).GetSafeNormal();
			Vertex.Normal = FMath::Lerp(Vertex.Normal, Target, Fade).GetSafeNormal();
			Vertex.Tangent.TangentX = FVector::VectorPlaneProject(Vertex.Tangent.TangentX, Vertex.Normal).GetSafeNormal();
			const double Crown = Ease(-14., 15., Height - 211. - 9. * FMath::Sin(Across / 88.));
			Vertex.Color.A = FMath::RoundToInt(FMath::Lerp(double(Vertex.Color.A), 255. * Crown, Fade));
			// The bend mask warms the vault but also steers wear on the
			// walking lane. Match the grade's stone only on the banks and roof.
			if (Vertex.Color.R && !Vertex.Color.G)
			{
				Vertex.Color.R = FMath::RoundToInt(Vertex.Color.R * (1. - Fade));
			}
			if (Height < 64.)
			{
				Vertex.Color.G = FMath::RoundToInt(FMath::Lerp(double(Vertex.Color.G), 255. * Ease(.28, .92, Normal.Z), Fade));
			}
		}
	}
}

// Broad pockets open into the rock, with a broken lip above each cut.
// Use one continuous field through both walls and the arch. The floor and
// outer rings stay pinned and the dressed walkable width never shrinks.
static FVector PassageRelief(const FVector& P, double Bed, const FVector& Out, bool bStraight)
{
	const double Run = P.Y + .57 * P.X;
	const double Fold = FMath::PerlinNoise2D(FVector2D(Run / 165., (P.Z + .6 * P.X) / 122.));
	const double Break = FMath::PerlinNoise2D(FVector2D((P.X + .44 * P.Y) / 81., (P.Z - .63 * P.Y) / 68.));
	const double Course = P.Z - 33. * Fold - 14. * Break;
	const double Shelf = Bell((Course - 84. - 22. * FMath::Sin(Run / 98.)) / 37.) +
		.82 * Bell((Course - Bed + 19.) / 22.);
	const double Cut = FMath::Clamp(7. + 13. * Fold + 8. * Break + Shelf * (11. - 8. * Break), 0., 27.);
	const double Wall = Ease(4., 51., P.Z) * Ease(375., 245., P.Z);
	const double Ridge = Ease(-.24, .23, Fold + .55 * Break);
	const double Vault = 9. + 25. * Ridge + 13. * Break + 10. * Fold;
	// The junction and elbow vaults carry ceiling crystals at a surveyed
	// height. Keep their roof near the mounts as it breaks into shelves.
	const double Lift = bStraight ? Vault : 24. + .49 * Vault;
	return Out * (Cut * Wall) + FVector::UpVector * (Lift * Ease(240., 375., P.Z));
}

// A bed of rock breaks across the mouth just inside its fixed outer ring.
// Stay clear of the elbow's 302 cm join, the central crystal mounts and
// the diagonal corners where the two arms would choose different axes.
FVector FPassageField::BrokenLintel(const FVector& Point) const
{
	if (Point.Z <= 265.) { return FVector::ZeroVector; }
	const bool bAlongX = FMath::Abs(Point.X) > FMath::Abs(Point.Y);
	const double Station = bAlongX ? Point.X : Point.Y;
	const double Along = FMath::Abs(Station);
	const double Across = bAlongX ? Point.Y : Point.X;
	if (Along <= 306. || Along >= 496. || FMath::Abs(Across) >= 280.) { return FVector::ZeroVector; }

	const uint32 Arm = (CrownVariant + (bAlongX ? 0u : 1u) + (Station < 0. ? 2u : 0u)) & 3u;
	// Stagger the breaks even where the opposite bay also has a ledge.
	struct FCut
	{
		double Side;
		double Tilt;
		double BreakAt;
		double Drop;
	};
	static constexpr FCut Cuts[] = {
		{ 1.,  .14, -47., 63.},
		{-1., -.23,  93., 51.},
		{-1.,  .08, -90., 36.},
		{ 1.,  .25,  26., 61.},
	};
	const FCut& Cut = Cuts[Arm];
	const double Width = Cut.Side * Across;
	const double Depth = Along - 405.;
	// Tilt the leading edge and stagger the adjacent slab at a short fault.
	const double Fault = Width + .38 * Depth - Cut.BreakAt;
	const double Step = Ease(-17., 14., Fault);
	const double Front = Depth + Cut.Tilt * Width - 27. * Step;
	const double Band = Ease(-82., -13., Front) * Ease(64., 23., Front) *
		Ease(306., 355., Along) * Ease(496., 465., Along) * Ease(280., 205., FMath::Abs(Across));
	const double Face = Ease(-145., 92., Width) * (1. - .37 * Bell((Fault + 14.) / 22.));
	const double Weight = Band * Face * Ease(265., 375., Point.Z);
	const double Drop = Cut.Drop + 15. * Step;
	const double Shoulder = 34. * Ease(60., 190., Width);
	const FVector Lateral = bAlongX ? FVector::YAxisVector : FVector::XAxisVector;
	return -Weight * (FVector::UpVector * Drop + Lateral * (Cut.Side * Shoulder));
}

// A continuous deformation, including across the original wall-course and roof boundaries.
FVector FPassageField::ExcavatedPoint(const FVector& P) const
{
	if (IsAxial())
	{
		const FVector Out = FVector::XAxisVector * FMath::Sign(P.X);
		return P + Reach(P, 137.) * PassageRelief(P, CrownHeight(P), Out, true) + BrokenLintel(P);
	}
	const double Bed = CrownHeight(P);
	// The running floor and the original outer socket stay pinned.
	FVector Out = bBend ? FVector(1., 1., 0.).GetSafeNormal() * FMath::Sign(P.X + P.Y + 500.)
	                          : FVector(P.X * Ease(-140., 220., P.Y), P.Y < 0. ? -300. : P.Y, 0.).GetSafeNormal();
	if (IsGrayElbow())
	{
		const FVector Radial(FMath::Max(0., P.X + 302.), FMath::Min(0., P.Y - 302.), 0.);
		Out = .62 * Radial.GetSafeNormal() * FMath::Sign(Radial.Size() - 302.);
	}
	FVector Relief = PassageRelief(P, Bed, Out, false);
	const double Blend = SocketWeight(P);
	if (Blend > 0.)
	{
		const double Relative = P.Z - Bed;
		const double Wall = Ease(0., 39., P.Z) * Ease(375., 200., P.Z);
		const double Ceiling = Ease(210., 375., P.Z);
		const FVector Side(-Downhill.Y, Downhill.X, 0.);
		const double Across = FVector::DotProduct(P, Side);
		const double Ledge = 8. + 15. * Bell((Relative + 16.) / 22.);
		const double Arch = 30. + 9. * FMath::Sin(Across / 105.);
		Relief = FMath::Lerp(Relief, Side * FMath::Sign(Across) * (Ledge * Wall) + FVector::UpVector * (Arch * Ceiling), Blend);
	}
	return P + Reach(P, 112.) * Relief + BrokenLintel(P);
}

static FVector SamplePassageCrown(FVector Point, AcExcavatedPassageMesh::ELowerFit Fit)
{
	FVector Normal = -FVector::UpVector;
	FPassageField Field;
	Field.LowerFit = Fit;
	Field.RoundJunction(Point, Normal);
	return Field.ExcavatedPoint(Point);
}

FVector AcExcavatedPassageMesh::JunctionCrown(FVector2D Station, bool bFourWay)
{
	return SamplePassageCrown(FVector(Station, 375.), bFourWay ? ELowerFit::Crossing : ELowerFit::None);
}

FVector AcExcavatedPassageMesh::ElbowCrown(double TurnDegrees)
{
	// The connector blend starts sooner on the negative X arm. Leave
	// room for the ends of a short vein before the lintel on positive Y.
	const double Angle = FMath::DegreesToRadians(FMath::Clamp(TurnDegrees, 20., 78.));
	return SamplePassageCrown(FVector(302. * (FMath::Sin(Angle) - 1.), 302. * (1. - FMath::Cos(Angle)), 375.), ELowerFit::Elbow);
}

FVector AcExcavatedPassageMesh::ElbowApproachCrown(bool bWest)
{
	// A broad web extends about 70 cm past the inner join. The short
	// crosswise pocket still fits between its edge and the outer socket.
	const FVector Point = bWest ? FVector(-436., 0., 375.) : FVector(0., 372., 375.);
	return SamplePassageCrown(Point, ELowerFit::Elbow);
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
		if (Field.IsReducer())
		{
			// Match the narrow run's wear track at the sill.
			const double Scale = FMath::Lerp(1., 218. / (500. / 3.), Ease(-166.67, 166.67, Base.Y));
			V.UV0 = FVector2D(FMath::Abs(Base.X) * Scale / 100., -32.);
		}
		V.Color = FColor(Field.bBend ? 255 : 0, FMath::RoundToInt(255. * Floor), Field.IsAxial() ? 192 : Field.IsFourWay() ? 128 : Field.IsGrayElbow() ? 64 : 0, FMath::RoundToInt(255. * Crown));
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
// Sweep the actual rim edges across the join. The two backs bury into the
// neighbouring banks. Keep the walking surface within 1.5 cm of the tread.
void AcExcavatedPassageMesh::JoinFittedEnd(FProcMeshSection& Section, const FVector& End)
{
	const FVector Axis = End.GetSafeNormal2D();
	const int32 Indices = Section.ProcIndexBuffer.Num();
	const auto OnRim = [&](const FProcMeshVertex& Vertex)
	{
		return Vertex.UV0.X < 20. && FMath::Abs(FVector::DotProduct(Vertex.Position - End, Axis)) < .02;
	};
	const auto Sample = [&](FProcMeshVertex Vertex, double Along, double Inset, double Tilt)
	{
		const FVector Offset = Vertex.Position - End;
		const double Weight = Ease(0., 95., Offset.Z);
		const double Scale = Inset * (1. + .09 * FMath::Sin((Offset.X + Offset.Y + Offset.Z) * .047));
		const FVector Across(Offset.X / 245., Offset.Y / 245., 0.);
		Vertex.Position += Axis * Along - Across * Scale * (.42 + .58 * Weight);
		Vertex.Position.Z += FMath::Lerp(Inset * .045, -Scale * Ease(145., 310., Offset.Z), Weight);
		Vertex.Normal = (Vertex.Normal + Axis * Tilt * Weight).GetSafeNormal();
		Vertex.Tangent = FProcMeshTangent(FVector::VectorPlaneProject(Vertex.Tangent.TangentX, Vertex.Normal).GetSafeNormal(), false);
		Section.SectionLocalBox += Vertex.Position;
		return static_cast<uint32>(Section.ProcVertexBuffer.Add(Vertex));
	};
	for (int32 Triangle = 0; Triangle < Indices; Triangle += 3)
	{
		for (int32 Edge = 0; Edge < 3; ++Edge)
		{
			const FProcMeshVertex& First = Section.ProcVertexBuffer[Section.ProcIndexBuffer[Triangle + Edge]];
			if (!OnRim(First)) { continue; }
			const FProcMeshVertex A = First;
			const FProcMeshVertex B = Section.ProcVertexBuffer[Section.ProcIndexBuffer[Triangle + (Edge + 1) % 3]];
			if (!OnRim(B)) { continue; }
			uint32 Left = Sample(A, -55., -12., -.7);
			uint32 Right = Sample(B, -55., -12., -.7);
			for (const FVector& Row : {FVector(-27., 12., -.62), FVector(-4., 29., -.1),
				FVector(12., 26., .56), FVector(42., -22., .85)})
			{
				const uint32 NextLeft = Sample(A, Row.X, Row.Y, Row.Z);
				const uint32 NextRight = Sample(B, Row.X, Row.Y, Row.Z);
				Section.ProcIndexBuffer.Append({Right, Left, NextLeft, Right, NextLeft, NextRight});
				Left = NextLeft;
				Right = NextRight;
			}
		}
	}
}

void AcExcavatedPassageMesh::CloseFittedEnd(FProcMeshSection& Section, const FVector& End)
{
	const FVector Axis = End.GetSafeNormal2D();
	const int32 Indices = Section.ProcIndexBuffer.Num();
	double Roof = End.Z;
	const auto OnRim = [&](const FProcMeshVertex& Vertex)
	{
		return Vertex.UV0.X < 20. && FMath::Abs(FVector::DotProduct(Vertex.Position - End, Axis)) < .02;
	};
	for (const FProcMeshVertex& Vertex : Section.ProcVertexBuffer)
	{
		if (OnRim(Vertex)) { Roof = FMath::Max(Roof, Vertex.Position.Z); }
	}
	const FVector Center(End.X, End.Y, (End.Z + Roof) * .5);
	// The neighbour's wall stands up to 12 cm outside this rim, and its tread
	// 8 mm above it. Turn the wall out behind the first; ramp over the second.
	const auto Sample = [&](FProcMeshVertex Vertex, double Along, double Rise, double Outset)
	{
		const FVector Outward = FVector::VectorPlaneProject(Vertex.Position - Center, Axis).GetSafeNormal();
		const double Wall = Ease(0., 40., Vertex.Position.Z - End.Z);
		Vertex.Position += Axis * FMath::Lerp(Along, Outset * .27, Wall) + Outward * FVector(Outset, Outset, 0.);
		Vertex.Position.Z += FMath::Lerp(Rise, Outward.Z * Outset, Wall);
		if (Outset > 0.) { Vertex.Normal = (Vertex.Normal + Axis * Wall).GetSafeNormal(); }
		Vertex.Tangent = FProcMeshTangent(FVector::VectorPlaneProject(Vertex.Tangent.TangentX, Vertex.Normal).GetSafeNormal(), false);
		Section.SectionLocalBox += Vertex.Position;
		return static_cast<uint32>(Section.ProcVertexBuffer.Add(Vertex));
	};
	for (int32 Triangle = 0; Triangle < Indices; Triangle += 3)
	{
		for (int32 Edge = 0; Edge < 3; ++Edge)
		{
			const FProcMeshVertex A = Section.ProcVertexBuffer[Section.ProcIndexBuffer[Triangle + Edge]];
			const FProcMeshVertex B = Section.ProcVertexBuffer[Section.ProcIndexBuffer[Triangle + (Edge + 1) % 3]];
			if (!OnRim(A) || !OnRim(B)) { continue; }
			uint32 Left = Sample(A, -25., -.4, 0.);
			uint32 Right = Sample(B, -25., -.4, 0.);
			for (const FVector& Row : {FVector(-1., 1., 0.), FVector(25., -.5, 22.)})
			{
				const uint32 NextLeft = Sample(A, Row.X, Row.Y, Row.Z);
				const uint32 NextRight = Sample(B, Row.X, Row.Y, Row.Z);
				Section.ProcIndexBuffer.Append({Right, Left, NextLeft, Right, NextLeft, NextRight});
				Left = NextLeft;
				Right = NextRight;
			}
		}
	}
}

// How far the saved arch's front edge stands inside the native 333 x 300 cm
// opening, measured at its join (cm). Negative is outside. The table runs
// along the opening from its left or its floor, seen from the passage.
static double DoorwayInset(TConstArrayView<FVector2D> Edge, double At)
{
	for (int32 Index = 1; Index < Edge.Num(); ++Index)
	{
		if (At <= Edge[Index].X)
		{
			return FMath::GetMappedRangeValueClamped(FVector2D(Edge[Index - 1].X, Edge[Index].X),
				FVector2D(Edge[Index - 1].Y, Edge[Index].Y), At);
		}
	}
	return Edge.Last().Y;
}

void AcExcavatedPassageMesh::MeetDoorway(FProcMeshSection& Section, const FVector& End)
{
	static const FVector2D Left[] = {{0., 0.}, {40., .1}, {90., 1.5}, {150., .6}, {176., 3.}, {202., 3.4}, {231., -1.7}, {258., -3.}, {300., -1.}};
	static const FVector2D Right[] = {{0., .3}, {40., 1.}, {67., 1.6}, {92., 3.4}, {123., 4.6}, {151., 6.3}, {176., 6.2}, {202., 3.}, {231., -1.4}, {300., -1.}};
	static const FVector2D Roof[] = {{-167., -1.}, {-132., 1.4}, {-90., 2.4}, {-43., 2.4}, {0., .6}, {43., -2.}, {90., 0.}, {132., 2.9}, {167., 0.}};
	static const FVector2D Floor[] = {{-167., 1.8}, {-145., 3.3}, {-120., 1.4}, {-90., .8}, {90., .8}, {120., 1.4}, {145., 3.3}, {167., 1.8}};
	// The throat keeps the door's origin, which lies beyond this end.
	const FVector Outward = End.GetSafeNormal2D();
	const FVector Axis = FVector::DotProduct(Section.SectionLocalBox.GetCenter() - End, Outward) > 0. ? -Outward : Outward;
	const FVector Across = FVector::CrossProduct(FVector::UpVector, Axis);
	// Bend the passage's own surface: a second one would leave an edge under
	// the vault, which already rises here. Where the arch stands outside,
	// stay on the opening.
	// The bend is level again at the rim, so the normals stay: the shading runs
	// on into the arch, and the slope between (13 deg at most) shows no band.
	const auto Fit = [&](const FVector& Offset, double Clearance, double Least)
	{
		const double Side = FVector::DotProduct(Offset, Across);
		const auto Inset = [&](TConstArrayView<FVector2D> Edge, double At) { return FMath::Max(DoorwayInset(Edge, At) + Clearance, Least); };
		const double Wall = Ease(120., 160., FMath::Abs(Side)) * Inset(Side < 0. ? MakeArrayView(Left) : MakeArrayView(Right), Offset.Z);
		const double Rise = (1. - Ease(1., 15., Offset.Z)) * Inset(Floor, Side) - Ease(275., 299., Offset.Z) * Inset(Roof, Side);
		return FVector::UpVector * Rise - Across * FMath::Sign(Side) * Wall;
	};
	const auto Along = [&](const FProcMeshVertex& Vertex) { return FVector::DotProduct(Vertex.Position - End, Axis); };
	const auto OnRim = [&](const FProcMeshVertex& Vertex) { return Vertex.UV0.X < 20. && FMath::Abs(Along(Vertex)) < .1; };
	// Past the join, sink into the arch's face from its front edge.
	TMap<uint32, uint32> Returns;
	const int32 Vertices = Section.ProcVertexBuffer.Num();
	for (int32 Index = 0; Index < Vertices; ++Index)
	{
		FProcMeshVertex Vertex = Section.ProcVertexBuffer[Index];
		if (Along(Vertex) < -45.) { continue; }
		const FVector Offset = Vertex.Position - End;
		Section.ProcVertexBuffer[Index].Position += (1. - Ease(0., 45., -Along(Vertex))) * Fit(Offset, .5, .2);
		if (!OnRim(Vertex)) { continue; }
		Vertex.Position += Axis * 10. + Fit(Offset, -1.5, -10.);
		Section.SectionLocalBox += Vertex.Position;
		Returns.Add(Index, Section.ProcVertexBuffer.Add(Vertex));
	}
	const int32 Indices = Section.ProcIndexBuffer.Num();
	for (int32 Triangle = 0; Triangle < Indices; Triangle += 3)
	{
		for (int32 Edge = 0; Edge < 3; ++Edge)
		{
			const uint32 A = Section.ProcIndexBuffer[Triangle + Edge];
			const uint32 B = Section.ProcIndexBuffer[Triangle + (Edge + 1) % 3];
			const uint32* NextA = Returns.Find(A);
			const uint32* NextB = Returns.Find(B);
			if (NextA && NextB) { Section.ProcIndexBuffer.Append({B, A, *NextA, B, *NextA, *NextB}); }
		}
	}
}

void AcExcavatedPassageMesh::AddStone(FProcMeshSection& Section, const FVector& Center, double Radius, uint32 Seed, bool bShale)
{
	FRandomStream Random(Seed);
	const int32 Sides = Random.RandRange(5, 7);
	const double Yaw = Random.FRandRange(0.f, 2.f * PI);
	const double Breadth = Random.FRandRange(.43f, .86f);
	const double Height = Radius * (bShale ? Random.FRandRange(.17f, .52f) : Random.FRandRange(.42f, .90f));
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
		// The chamber's cross-track distance can exceed 24 m. Reserve its
		// negative range for shale and carry the fragment's height in metres.
		Vertex.UV0 = bShale ? FVector2D(-1., Offset.Z / 100.) : FVector2D(24., 0.);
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

// Ring order runs counterclockwise around the growing axis. Keep the rock
// and its smaller inclusions in the bank's existing draw at every distance.
static void AddBankVertex(FProcMeshSection& Section, const FVector& Point, const FVector& Normal, double Finish, double Exposure)
{
	FProcMeshVertex& Vertex = Section.ProcVertexBuffer.AddDefaulted_GetRef();
	Vertex.Position = Point;
	Vertex.Normal = Normal.GetSafeNormal();
	const FVector Axis = FMath::Abs(Vertex.Normal.Z) < .9 ? FVector::UpVector : FVector::XAxisVector;
	Vertex.Tangent = FProcMeshTangent(FVector::CrossProduct(Axis, Vertex.Normal).GetSafeNormal(), false);
	Vertex.Color = FColor(0, 0, 0, 0);
	Vertex.UV0 = FVector2D(Finish, Exposure);
	Section.SectionLocalBox += Point;
}

static void JoinBankRings(FProcMeshSection& Section, uint32 Sides)
{
	const uint32 Start = Section.ProcVertexBuffer.Num() - 2 * Sides;
	for (uint32 Side = 0; Side < Sides; ++Side)
	{
		const uint32 A = Start + Side;
		const uint32 B = Start + (Side + 1) % Sides;
		Section.ProcIndexBuffer.Append({A, A + Sides, B, B, A + Sides, B + Sides});
	}
}

// A split bed dipping out of the bank. The skirt goes below the floor and
// the back half disappears into the cut. Chip the upper rim along the dip.
static void AddShelf(FProcMeshSection& Section, const FVector& Base, const FVector& Inward,
	double Span, double Depth, double Height, uint32 Seed)
{
	FRandomStream Random(Seed);
	const FVector Along = FVector::CrossProduct(Inward, FVector::UpVector);
	const double Tilt = Random.FRandRange(-.57f, .57f);
	const double Dip = Random.FRandRange(.42f, .81f);
	const FVector Top = (FVector::UpVector + Inward * (Dip * Height / Depth) - Along * (Tilt * Height / Span)).GetSafeNormal();
	constexpr uint32 Sides = 12;
	FVector Rim[Sides];
	for (uint32 Side = 0; Side < Sides; ++Side)
	{
		const double Angle = 2. * PI * (Side + Random.FRandRange(-.24f, .24f)) / Sides;
		const double X = FMath::Cos(Angle) * Random.FRandRange(.72f, 1.f);
		const double Y = FMath::Sin(Angle) * Random.FRandRange(.55f, 1.f);
		Rim[Side] = Along * (Span * X) + Inward * (Depth * Y) +
			FVector::UpVector * FMath::Max(4., Height * (1. + Tilt * X - Dip * Y + Random.FRandRange(-.22f, .13f)));
	}
	for (int32 Row = 0; Row < 4; ++Row)
	{
		for (uint32 Side = 0; Side < Sides; ++Side)
		{
			const FVector Radial = Rim[Side].GetSafeNormal2D();
			const FVector Edge = Rim[(Side + 1) % Sides] - Rim[Side];
			const FVector Face = FVector::CrossProduct(Edge, FVector::UpVector).GetSafeNormal();
			const FVector Lip = Base + Rim[Side];
			if (Row == 0)
			{
				AddBankVertex(Section, Base + FVector(Rim[Side].X, Rim[Side].Y, -5.) + Radial * 4., Face, 26., 0.);
			}
			else if (Row == 1)
			{
				AddBankVertex(Section, Lip - FVector::UpVector * (.51 * Rim[Side].Z) - Radial * Random.FRandRange(-3.f, 2.f), Face, 26., .4);
			}
			else if (Row == 2)
			{
				AddBankVertex(Section, Lip - FVector::UpVector * 1.4, Face + Top * .19, 26., .77);
			}
			else
			{
				AddBankVertex(Section, Lip - Radial * Random.FRandRange(.6f, 3.f), Top + Face * .45, 26., 1.);
			}
		}
		if (Row > 0) { JoinBankRings(Section, Sides); }
	}
	const uint32 Center = Section.ProcVertexBuffer.Num();
	AddBankVertex(Section, Base + FVector::UpVector * Height, Top, 26., 1.);
	for (uint32 Side = 0; Side < Sides; ++Side)
	{
		Section.ProcIndexBuffer.Append({Center, Center - Sides + (Side + 1) % Sides, Center - Sides + Side});
	}
}

static void AddScree(TArray<FProcMeshSection>& Levels, const FPassageField& Field, FVector Center, double Radius, uint32 Seed)
{
	if (Center.GetAbsMax() + Radius >= Field.OuterEnd - 1.) { return; }
	FVector Normal = FVector::UpVector;
	Field.RoundJunction(Center, Normal);
	Center = Field.ExcavatedPoint(Center);
	for (int32 Level = 0; Level < Levels.Num(); ++Level)
	{
		if (Level == 0 || Radius >= 2. + Level)
		{
			AcExcavatedPassageMesh::AddStone(Levels[Level], Center, Radius, Seed, false);
		}
	}
}

// Trace a tapered root from beneath the lip into the sediment. Both ends
// are buried. Match the same rounded ground used to seat the rock chips.
static void AddBankRoot(FProcMeshSection& Section, const FPassageField& Field, const FVector& Base,
	const FVector& Lateral, const FVector& Inward, double Span, double Depth, uint32 Seed)
{
	FRandomStream Random(Seed);
	constexpr int32 Steps = 11;
	constexpr uint32 Sides = 5;
	FVector Path[Steps];
	for (int32 Index = 0; Index < Steps; ++Index)
	{
		const double T = static_cast<double>(Index) / (Steps - 1);
		const double Run = Span * (.28 + .62 * T);
		const double Across = FMath::Lerp(Depth * .42, 47., T) + 4. * FMath::Sin(T * 9.) + Random.FRandRange(-1.7f, 1.7f);
		FVector Point = Base + Lateral * Run + Inward * Across;
		FVector Normal = FVector::UpVector;
		Field.RoundJunction(Point, Normal);
		Path[Index] = Field.ExcavatedPoint(Point) + FVector::UpVector *
			(5. * Ease(.6, .13, T) + 1.2 * FMath::Sin(T * 16.) - 4. * Ease(.78, 1., T));
	}
	for (int32 Index = 0; Index < Steps; ++Index)
	{
		const FVector Axis = (Path[FMath::Min(Index + 1, Steps - 1)] - Path[FMath::Max(Index - 1, 0)]).GetSafeNormal();
		const FVector Side = FVector::CrossProduct(Axis, FVector::UpVector).GetSafeNormal();
		const FVector Up = FVector::CrossProduct(Axis, Side);
		const double Radius = FMath::Lerp(2.2, .34, static_cast<double>(Index) / (Steps - 1));
		for (uint32 Point = 0; Point < Sides; ++Point)
		{
			const double Angle = 2. * PI * Point / Sides;
			const FVector Normal = Side * FMath::Cos(Angle) + Up * FMath::Sin(Angle);
			AddBankVertex(Section, Path[Index] + Normal * Radius, Normal, 27., .5 + .5 * Normal.Z);
		}
		if (Index > 0) { JoinBankRings(Section, Sides); }
	}
}

static void AddRockfall(TArray<FProcMeshSection>& Levels, const FPassageField& Field, const FVector& A,
	const FVector& Along, const FVector& Inward, double Length, FRandomStream& Random)
{
	for (double Run = Random.FRandRange(63.f, 129.f); Run < Length - 48.; Run += Random.FRandRange(146.f, 397.f))
	{
		const FVector Base = A + Along * Run;
		const double Span = FMath::Min3<double>(Run - 6., Length - Run - 6., Random.FRandRange(27.f, 85.f));
		const double Depth = Random.FRandRange(21.f, 37.f);
		const double Height = Random.FRandRange(15.f, 31.f);
		if (Base.GetAbsMax() + Span + Depth >= Field.OuterEnd) { continue; }
		const uint32 Seed = Random.GetUnsignedInt();
		const double Break = Random.FRand() < .5f ? -1. : 1.;
		FRandomStream Fracture(Seed);
		const FVector Split = Base + Inward * (Depth * .52) + Along * (Span * Break * .52);
		const FVector Tilted = (Inward + Along * Fracture.FRandRange(-.76f, .76f)).GetSafeNormal();
		const double SplitHeight = Height * Fracture.FRandRange(.41f, 1.04f);
		if (Height > 22. && Span > 42. && Seed % 3 == 0 && Base.GetAbsMax() + Span + 54. < Field.OuterEnd)
		{
			AddBankRoot(Levels[0], Field, Base, Along * -Break, Inward, Span, Depth, Seed);
		}
		for (FProcMeshSection& Section : Levels)
		{
			AddShelf(Section, Base, Inward, Span, Depth, Height, Seed);
			if (Span > 39. && Seed % 4 != 1)
			{
				AddShelf(Section, Split, Tilted, Span * .34, Depth * .51, SplitHeight, Seed ^ 0x715u);
			}
		}
		for (int32 Index = 0; Index < 14; ++Index)
		{
			const double Station = Run + Break * Span * Random.FRandRange(-.39f, 1.26f);
			const double Radius = Index < 4 ? Random.FRandRange(7.f, 13.f) : Random.FRandRange(1.8f, 5.5f);
			if (Station < Radius || Station + Radius > Length) { continue; }
			const double Offset = FMath::Min(51., Depth + Random.FRandRange(-4.f, 22.f));
			AddScree(Levels, Field, A + Along * Station + Inward * Offset, Radius, Random.GetUnsignedInt());
		}
	}
}

static void AddWallFall(TArray<FProcMeshSection>& Levels, const FPanel& Panel, const FPassageField& Field, uint32 Variant)
{
	// Only real wall toes own rubble. A portal edge on a floor patch owns none.
	const FVector Inward = Panel.Normal.GetSafeNormal2D();
	for (int32 Edge = 0; Edge < Panel.Corners.Num(); ++Edge)
	{
		const FVector A = Panel.Corners[Edge], B = Panel.Corners[(Edge + 1) % Panel.Corners.Num()];
		if (FMath::Abs(A.Z) > .1 || FMath::Abs(B.Z) > .1) { continue; }
		const FVector Along = (B - A).GetSafeNormal();
		const double Length = (B - A).Size();
		FRandomStream Random(HashCombineFast(HashCombineFast(GetTypeHash(A), GetTypeHash(B)), Variant));
		if (!Field.IsReducer() || FMath::Max(A.Y, B.Y) < 0.)
		{
			AddRockfall(Levels, Field, A, Along, Inward, Length, Random);
		}
		for (double Run = Random.FRandRange(9.f, 23.f); Run < Length - 4.; Run += Random.FRandRange(40.f, 92.f))
		{
			const FVector Pocket = A + Along * Run;
			const bool bLowerBank = Field.OuterEnd > 1000. && Pocket.GetAbsMax() > 1200.;
			const bool bStraight = Field.IsAxial();
			// Leave quiet stretches between rock falls, retaining a scatter
			// on short returns at a junction.
			if ((bStraight || Length > 275.) && Random.FRand() < .36f)
			{
				continue;
			}
			const int32 Count = Random.RandRange(4, bLowerBank || bStraight ? 16 : 10);
			for (int32 Index = 0; Index < Count; ++Index)
			{
				const double Radius = Index == 0 ? Random.FRandRange(7.f, 13.f) : Random.FRandRange(2.3f, 6.8f);
				const double Station = Run + Random.FRandRange(-21.f, 21.f);
				if (Station < Radius || Station + Radius > Length) { continue; }
				const double Offset = Index == 0 ? Random.FRandRange(2.f, 15.f) : Random.FRandRange(4.f, bStraight ? 58.f : 40.f);
				AddScree(Levels, Field, A + Along * Station + Inward * Offset, Radius, Random.GetUnsignedInt());
			}
		}
	}
}

TArray<FProcMeshSection> AcExcavatedPassageMesh::Build(const FAcEnvCell& Cell, bool bBend, const FTransform* BayFrame, bool bDescent,
	ELowerFit LowerFit, uint32 RockfallVariant, uint32 CrownVariant)
{
	const FVector Downhill = LowerFit == ELowerFit::Ramp && BayFrame ? BayFrame->TransformVectorNoScale(FVector::YAxisVector) : -FVector::XAxisVector;
	FPassageField Field{bBend, BayFrame != nullptr, bDescent ? 1500. : (BayFrame ? 698. : 500.), LowerFit, Downhill, CrownVariant};
	// Each member of a three-way sees the same inner rim. The compact
	// variant has longer arms and much less space to cut behind the turn.
	if (LowerFit == ELowerFit::None && !bBend && !bDescent)
	{
		for (const FAcEnvCellPortal& Portal : Cell.Portals)
		{
			if (!Portal.bHasBounds) { continue; }
			const double Radius = ((Portal.Min + Portal.Max) * .5).Size2D();
			if (FMath::IsNearlyEqual(Radius, 8. / 3., .002)) { Field.Corner = 800. / 3.; }
		}
	}
	constexpr double Grade = .6;
	// A freestanding grade uses the straight passage in its own level frame.
	// Only grades extending a junction carry its relief over the top rim.
	const FTransform& Frame = BayFrame ? *BayFrame : FTransform::Identity;
	const bool bConnector = bDescent || !Frame.Equals(FTransform::Identity);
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
		if (bConnector) { Panel.Normal = Frame.TransformVectorNoScale(Panel.Normal); }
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
				P = Frame.TransformPosition(P);
			}
			FVector Snapped = P.GridSnap(.05);
			if (Field.IsReducer() && FMath::IsNearlyEqual(P.Y, 166.67, .02))
			{
				Snapped.Y = 166.67;
				if (FMath::IsNearlyEqual(FMath::Abs(P.X), 166.667, .02)) { Snapped.X = FMath::Sign(P.X) * 166.667; }
			}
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
		if (!bBend && FMath::Abs(Panel.Normal.Z) < .4) { AddWallFall(Levels, Panel, Field, RockfallVariant); }
	}
	if (bConnector)
	{
		for (FProcMeshSection& Level : Levels)
		{
			Level.SectionLocalBox.Init();
			for (FProcMeshVertex& Vertex : Level.ProcVertexBuffer)
			{
				Vertex.Position = Frame.InverseTransformPosition(Vertex.Position);
				Vertex.Normal = Frame.InverseTransformVectorNoScale(Vertex.Normal);
				Vertex.Tangent.TangentX = Frame.InverseTransformVectorNoScale(Vertex.Tangent.TangentX);
				if (bDescent)
				{
					// Use the original panel station so displaced socket vertices still meet
					// the level mouth. Loose fragments follow the grade at their own positions.
					const FVector Base(-100. * Vertex.UV0.Y, 100. * Vertex.UV0.X, 0.);
					const double Run = 500. + (Vertex.UV0.X > 20. ? Vertex.Position.Y : Frame.InverseTransformPosition(Base).Y);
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
