#include "AcExcavatedPassageMesh.h"

#include "AcEnvCellPatch.h"
#include "ProceduralMeshComponent.h"

// At the entry Y is the hall axis. A ten-metre radius turns the lane onto the far exit's X axis.
static double TrackDistance(const FVector& P)
{
	if (P.Y <= 0.) { return FMath::Abs(P.X); }
	if (P.X >= 1000.) { return FMath::Abs(P.Y - 1000.); }
	return FMath::Abs(FMath::Sqrt(FMath::Square(P.X - 1000.) + FMath::Square(P.Y)) - 1000.);
}

static double Fade(double Start, double End, double Value)
{
	return 1. - FMath::SmoothStep(Start, End, Value);
}

// The shallow offset is shared by all panels, including those in another cell.
// Leave the hallway end pinned, and fade onto the native chamber beyond the turn.
static FProcMeshVertex ApproachVertex(const FVector& Local, const FTransform& Frame)
{
	const FVector P = Frame.TransformPosition(Local);
	const double Across = TrackDistance(P);
	const double Variation = 15. * FMath::Sin(P.Y / 71. + P.X / 113.) + 8. * FMath::Cos(P.Y / 37.);
	const double Lane = Fade(125., 254., Across + Variation) * Fade(1050., 1480., P.X) * Fade(24., 98., P.Z);
	const double Pocket = Fade(445., 660., P.X + 500.) * Fade(415., 685., FMath::Abs(P.Y - 80.)) *
		Fade(372., 463., P.Z + Variation);
	const double Throat = Fade(-200., 72., P.Y) * Fade(270., 385., FMath::Abs(P.X)) * Fade(310., 400., P.Z);
	const double Coverage = FMath::Max3(Lane, Pocket, Throat);
	const double Bed = FMath::Sin((P.Z + 10. * FMath::Sin(P.Y / 135.)) / 18.);
	const double Relief = 10. + 4. * Bed + 3.5 * FMath::Sin(P.Y / 73. + P.Z / 41.) + 1.8 * FMath::Cos(P.X / 67. - P.Z / 23.);
	const double Inward = -FMath::Clamp(P.X / 225., -1., 1.);
	const double Side = FMath::SmoothStep(32., 160., P.Z);
	const FVector Offset(Inward * Side * Relief, 0., 1.6 + Side * 1.2);
	FProcMeshVertex V;
	V.Position = Local + Frame.InverseTransformVectorNoScale(Offset);
	// One bank normal field crosses the native triangle diagonals and cell boundaries.
	const double Mouth = Fade(-275., 45., P.Y) * Fade(265., 345., FMath::Abs(P.X));
	const double AlongWall = FMath::SmoothStep(145., 430., FMath::Abs(P.X)) + Mouth;
	const double BackWall = Fade(-450., -35., P.Y) * (1. - Mouth);
	const FVector Facing = FVector(Inward * AlongWall, BackWall, 0.).GetSafeNormal();
	const double Rise = FMath::SmoothStep(0., 74., P.Z) * FMath::Lerp(.55, .97, FMath::SmoothStep(235., 340., P.Z));
	const double Pitch = FMath::Clamp(Rise + .032 * Bed * Rise, 0., .996);
	const FVector Surface = (Facing * Pitch + FVector::UpVector * FMath::Sqrt(1. - Pitch * Pitch)).GetSafeNormal();
	V.Normal = Frame.InverseTransformVectorNoScale(Surface);
	V.Tangent = FProcMeshTangent(AcEnvCellPatch::Along(V.Normal), false);
	V.Color = FColor(0, FMath::RoundToInt(255. * Coverage), 0, FMath::RoundToInt(128. * Fade(2., 52., P.Z)));
	V.UV0 = FVector2D(FMath::Min(Across / 100., 15.), -64. + P.Y / 200.);
	return V;
}

static void AddApproachTriangle(FProcMeshSection& Level, const FVector& A, const FVector& B, const FVector& C,
	const FTransform& Frame, double Spacing)
{
	const int32 Steps = FMath::Max(1, FMath::CeilToInt(FMath::Max3(FVector::Dist(A, B), FVector::Dist(A, C), FVector::Dist(B, C)) / Spacing));
	const auto Triangle = [&](int32 I, int32 J, int32 K)
	{
		const auto& V = Level.ProcVertexBuffer;
		if (V[I].Color.G || V[J].Color.G || V[K].Color.G)
		{
			Level.ProcIndexBuffer.Append({static_cast<uint32>(I), static_cast<uint32>(J), static_cast<uint32>(K)});
		}
	};
	int32 Previous = 0;
	for (int32 Row = 0; Row <= Steps; ++Row)
	{
		const int32 Start = Level.ProcVertexBuffer.Num();
		for (int32 Col = 0; Col <= Row; ++Col)
		{
			const FVector Base = A + ((B - A) * (Row - Col) + (C - A) * Col) / Steps;
			const FProcMeshVertex V = ApproachVertex(Base, Frame);
			Level.ProcVertexBuffer.Add(V);
			Level.SectionLocalBox += V.Position;
			if (Col > 0) { Triangle(Previous + Col - 1, Start + Col - 1, Start + Col); }
			if (Col > 0 && Col < Row) { Triangle(Previous + Col - 1, Start + Col, Previous + Col); }
		}
		Previous = Start;
	}
}

TArray<FProcMeshSection> AcExcavatedPassageMesh::BuildApproach(const FAcEnvCell& Cell, const FTransform& EntranceFrame)
{
	TArray<FProcMeshSection> Levels;
	Levels.SetNum(3);
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		const FVector Along = AcEnvCellPatch::Along(Patch.Normal);
		const FVector Up = FVector::CrossProduct(Patch.Normal, Along);
		TArray<FVector> Points;
		for (const FVector2D& UV : Patch.Outline)
		{
			Points.Add((Patch.Normal * Patch.Distance + Along * UV.X + Up * UV.Y) * FVector(100., -100., 100.));
		}
		for (int32 I = 2; I < Points.Num(); ++I)
		{
			for (int32 Level = 0; Level < Levels.Num(); ++Level)
			{
				AddApproachTriangle(Levels[Level], Points[0], Points[I - 1], Points[I], EntranceFrame, 25. * (1 << Level));
			}
		}
	}
	return Levels;
}

FTransform AcExcavatedPassageMesh::ChamberMouthFrame()
{
	return FTransform(FRotator(0., 90., 0.), FVector(1000., -2500., 0.));
}

void AcExcavatedPassageMesh::ApplyMouthChart(TArray<FProcMeshSection>& Levels, const FTransform& CellToMouth)
{
	for (FProcMeshSection& Level : Levels)
	{
		for (FProcMeshVertex& Vertex : Level.ProcVertexBuffer)
		{
			const FVector P = CellToMouth.TransformPosition(Vertex.Position);
			Vertex.UV2 = FVector2D(P.X, P.Y) / 100.;
			Vertex.UV3 = FVector2D(P.Z / 100., 1.);
		}
	}
}

// A broken course has a steep eroded face below and a longer dusty surface above.
static double RockCourse(double Z, double Crest, double Width)
{
	const double T = (Z - Crest) / Width;
	return FMath::SmoothStep(-.82, -.12, T) * Fade(.06, 1.72, T);
}

struct FChamberFloor
{
	double Shale = 0.;
	double Blend = 0.;
};

// All cells share the same shale and silt mask on the native walking surface.
static double ChamberWear(const FVector& P)
{
	const FVector2D Relative(1000. - P.Y, P.X - 1000.);
	const double Feather = 18. * FMath::Sin(Relative.Y / 81. + Relative.X / 140.) +
		12. * FMath::Sin(Relative.Y / 159.);
	return Fade(116., 355., TrackDistance(P) + Feather) * Fade(2735., 2980., P.X);
}

static FChamberFloor FitTerraceFloor(const FVector& P)
{
	const double MouthDistance = FMath::Min(FVector2D(P.X, P.Y + 500.).Size(), FVector2D(P.X - 2500., P.Y - 1000.).Size());
	const double Blend = Fade(5., 54., P.Z) * FMath::SmoothStep(185., 475., MouthDistance);
	if (Blend <= 0.) { return {}; }
	const double X = FMath::Abs(P.X - 1000.);
	const double Y = FMath::Abs(P.Y - 1000.);
	const double Edge = FMath::Lerp(X, Y, FMath::SmoothStep(-200., 200., Y - X));
	const double Strike = P.X * .74 + P.Y * .67;
	const double Break = FMath::PerlinNoise2D(FVector2D(P.X, P.Y) / 170.);
	const double Shore = Edge - (558. + 109. * FMath::Sin(Strike / 275.) + 39. * FMath::Sin(Strike / 122. + .8) + 49. * Break);
	const double AlongRoute = FMath::SmoothStep(195., 345., TrackDistance(P) + 37. * Break);
	const double Gully = FMath::Abs(FMath::Sin((Strike + .25 * Edge + 62. * Break) / 174.));
	const double Outer = FMath::SmoothStep(70., 280., Shore);
	const double Crest = FMath::SmoothStep(-14., 25., Shore);
	const double Exposed = FMath::Lerp(Gully, 1., .26 * Outer);
	const double Shelf = Crest * AlongRoute * FMath::Lerp(.10, 1., FMath::SmoothStep(.12, .37, Exposed));
	return {Shelf, Blend * (1. - .56 * ChamberWear(P))};
}

struct FChamberMouth
{
	double Recess = 0.;
	double Shoulder = 0.;
};

// The exit reveal starts beyond the native aperture. Its dark inner bed
// recedes into the wall, leaving an outer shoulder for the existing crystal.
static FChamberMouth FitChamberMouth(const FVector& P)
{
	if (P.X <= 2335. || P.Z <= 257. || P.Z >= 563.) { return {}; }
	const double Face = FMath::SmoothStep(2335., 2495., P.X);
	const double Side = P.Y - 1000.;
	const double Across = FMath::Abs(Side);
	const double WeatheredEdge = 18. * FMath::Sin(Side / 112.) + 11. * FMath::Sin(Side / 53. + P.Z / 78.);
	const double Head = FMath::SmoothStep(375., 431., P.Z + WeatheredEdge * .72) *
		FMath::SmoothStep(375., 414., P.Z) * Fade(465., 555., P.Z + WeatheredEdge) * Fade(101., 340., Across);
	const double Jamb = FMath::SmoothStep(266., 312., Across) * Fade(336., 447., Across + WeatheredEdge) *
		FMath::SmoothStep(300., 362., P.Z) * Fade(427., 526., P.Z + WeatheredEdge);
	const double Mount = Fade(25., 135., FVector2D(Side - 245., P.Z - 416.).Size());
	const double Recess = Face * FMath::Max(Head, .48 * Jamb) * (1. - .87 * Mount);
	const double Shoulder = Face * FMath::SmoothStep(282., 369., Across) * Fade(437., 530., Across) *
		FMath::SmoothStep(257., 337., P.Z) * Fade(450., 563., P.Z);
	return {Recess, Shoulder};
}

// The Ingot profile recesses the steep cheeks into the solid. It fades out at
// both the walking plane and the measured socket so every adjacent ring still fits.
static FVector RoundExitBanks(const FVector& P)
{
	const double Depth = 2500. - P.X, Across = 1000. - P.Y;
	if (Depth <= 94. || Depth >= 500. || P.Z <= 2. || P.Z >= 458. || FMath::Abs(Across) >= 470.)
	{
		return FVector::ZeroVector;
	}
	const double Height = P.Z;
	const double Side = FMath::Sign(Across);
	const double Phase = 4.16 + 1.7 * Side;
	const double Width = 230. + 37. * FMath::Clamp(Height / 210., 0., 1.) -
		33. * FMath::Clamp((Height - 210.) / 90., 0., 1.);
	const double U = FMath::Abs(Across) - Width;
	const double V = Height - .60 * (500. - Depth);
	const double Reach = Fade(410., 500., Depth) * FMath::SmoothStep(2., 54., Height) *
		FMath::SmoothStep(94., 183., Depth);
	const double Radius = 78. + 12. * FMath::Sin(Depth / 82. + Phase);
	const double Separation = U + .8575 * V;
	const double Distance = FVector2D(U, .8575 * V).Size();
	const double Roll = .5 * (FMath::Sqrt(FMath::Square(Separation) + FMath::Square(Radius)) - FMath::Abs(Separation)) *
		Fade(63., 142., Distance);
	const double Spread = 95. + 19. * FMath::Sin(Depth / 86. + Phase) + 11. * FMath::Sin(Depth / 35. + Phase);
	const double Bevel = FMath::Square(FMath::Max(0., 1. - FMath::Abs(U / Spread + V / 30.))) *
		Fade(.90, 1.45, FMath::Max(FMath::Abs(U / Spread), FMath::Abs(V / 30.)));
	const double Weather = .62 + .21 * FMath::Sin(Depth / 68. + Phase) + .17 * FMath::Sin(Depth / 39. - Phase);
	const double Cheek = FMath::Exp(-FMath::Square(U / 79.)) * Fade(20., 84., V) * FMath::SmoothStep(-180., -48., V);
	const double Lateral = .25 * Spread * Bevel + 36. * Weather * Cheek;
	const double Drop = 7.5 * Bevel + 1.5 * Weather * Cheek;
	return Reach * FVector(.515 * Roll, -Side * (Lateral + Roll), -.52 * Drop - .8575 * Roll);
}

static FVector ChamberOffset(const FVector& P, double& OutCut, FChamberFloor& OutFloor)
{
	const double X = P.X - 1000., Y = P.Y - 1000.;
	const double WeightX = FMath::SmoothStep(-260., 260., FMath::Abs(X) - FMath::Abs(Y));
	const FVector Facing = FVector(-FMath::Sign(X) * WeightX, -FMath::Sign(Y) * (1. - WeightX), 0.).GetSafeNormal();
	const double Fold = FMath::Sin(P.X / 253. + P.Y / 387.) + .44 * FMath::Cos(P.Y / 174. - P.X / 413.);
	const double Break = FMath::PerlinNoise2D(FVector2D(P.X + .22 * P.Z, P.Y - .14 * P.Z) / 160.);
	const double Warp = 30. * Fold + 23. * Break;
	const double Run = P.X * .78 + P.Y * .66;
	const double Bank = FMath::SmoothStep(0., 30., P.Z);
	const double Crown = FMath::SmoothStep(548., 681., P.Z + 12. * Fold);
	const double Foot = RockCourse(P.Z, 25. + .38 * Warp, 21.);
	const double Low = RockCourse(P.Z, 96. + Warp, 43.);
	const double Middle = RockCourse(P.Z, 238. + 1.25 * Warp, 60.);
	const double High = RockCourse(P.Z, 518. + .78 * Warp, 60.);
	const double Island = FMath::SmoothStep(-.38, .44, Break + .35 * FMath::Sin(Run / 201.));
	const double Cut = Foot * .46 + Low * (.54 + .42 * Island) +
		Middle * (1. - .59 * Island) + High * (.25 + .59 * Island);
	// Broad rock spurs continue around the shoulders. Leave the quartz course seated in its host.
	const double Shoulder = FMath::SmoothStep(192., 326., P.Z) * (1. - .91 * RockCourse(P.Z, 417., 54.));
	const double Flank = FMath::Clamp(1.8 * Break + .6 * FMath::Sin(Run / 155. + .57 * Fold), -1., 1.);
	const double Depth = 5. + Bank * (Foot * 20. + Low * (37. + 26. * Island) +
		Middle * (95. - 52. * Island) + High * (27. + 49. * Island) + Shoulder * (32. * Flank - 22.));
	// Follow the chamber-to-exit diagonal with one continuous offset bed.
	const double AlongFault = .85 * (P.X - 2500.) + .53 * Y;
	const double AcrossFault = .53 * (P.X - 2500.) - .85 * Y + 163. +
		49. * FMath::Sin(AlongFault / 351.) + 29. * Fold + 15. * Break;
	const double FaultReach = FMath::SmoothStep(-2650., -1850., AlongFault) * Fade(-144., 88., AlongFault);
	const double OriginalFault = FMath::SmoothStep(-53., -11., AcrossFault);
	// Broad, interrupted beds replace the sharp quartz-lit step. The quartz
	// slot keeps its original rock seat in this shared chamber frame.
	const double RollWidth = 1. + .20 * FMath::Sin(AlongFault / 171.);
	const double Bedding = AcrossFault + 15. * FMath::Sin(AlongFault / 136.) +
		9. * FMath::Sin(AlongFault / 67. + .5);
	const double SoftFault = FMath::SmoothStep(-112. * RollWidth, 91. * RollWidth, Bedding);
	const double Seat = FMath::SmoothStep(20., 86., FVector2D(P.X - 1295., P.Y - 620.).Size());
	const double Plates = Fade(41., 102., Bedding) * FMath::SmoothStep(-66., -23., Bedding) *
		(8. * FMath::Sin(AlongFault / 69.) + 5. * FMath::Cos(AlongFault / 141.));
	const double Fault = FMath::Lerp(OriginalFault, SoftFault, Seat) * Fade(132., 592., AcrossFault) * FaultReach;
	const double Vault = 10. + (73. + 22. * Island) * Fault + 10. * Fold + 8. * Break + Plates * Seat * FaultReach;
	const double Entry = Fade(235., 355., FMath::Abs(P.X)) * Fade(-300., 50., P.Y);
	const double Exit = Fade(235., 355., FMath::Abs(P.Y - 1000.)) * FMath::SmoothStep(1950., 2310., P.X);
	const double Keep = 1. - FMath::Max(Entry * Fade(345., 418., P.Z), Exit * Fade(375., 443., P.Z));
	OutCut = FMath::Lerp(FMath::Clamp(Cut, 0., 1.) * Bank, Fault, Crown) * Keep;
	OutFloor = FitTerraceFloor(P);
	// Native banks can be walked right up to their 3 m crest. Recess the
	// wall above that crest until the rock is above a standing character.
	const double Wall = FMath::SmoothStep(300., 390., P.Z);
	const double AboveStanding = FMath::SmoothStep(560., 650., P.Z);
	const double Recess = FMath::Clamp(.45 * Depth, 0., 20.);
	const double WallRelief = Wall * (1. - Crown) * FMath::Lerp(-Recess, Depth, AboveStanding);
	const double Reveal = FitChamberMouth(P).Recess;
	return (Facing * WallRelief - FVector::UpVector * (Crown * AboveStanding * Vault)) * Keep +
		FVector::XAxisVector * (66. * Reveal) + RoundExitBanks(P);
}



double AcExcavatedPassageMesh::ChamberRoofHeight(const FVector& Native)
{
	double Cut = 0.;
	FChamberFloor Floor;
	return Native.Z + ChamberOffset(Native, Cut, Floor).Z;
}

static FProcMeshVertex ChamberVertex(const FVector& Local, const FVector& LocalNormal, const FTransform& Frame)
{
	const FVector P = Frame.TransformPosition(Local);
	const double X = P.X - 1000., Y = P.Y - 1000.;
	const double WeightX = FMath::SmoothStep(-260., 260., FMath::Abs(X) - FMath::Abs(Y));
	const FVector Facing = FVector(-FMath::Sign(X) * WeightX, -FMath::Sign(Y) * (1. - WeightX), 0.).GetSafeNormal();
	const double Pitch = FMath::SmoothStep(0., 53., P.Z) * FMath::Lerp(.52, .997, FMath::SmoothStep(240., 365., P.Z));
	const FVector Lower = Facing * Pitch + FVector::UpVector * FMath::Sqrt(1. - Pitch * Pitch);
	const double RoofPitch = .54 * FMath::SmoothStep(900., 1420., FMath::Max(FMath::Abs(X), FMath::Abs(Y)));
	const FVector Roof = Facing * RoofPitch - FVector::UpVector * FMath::Sqrt(1. - RoofPitch * RoofPitch);
	const FVector Sculpt = FMath::Lerp(Lower, Roof, FMath::SmoothStep(540., 665., P.Z)).GetSafeNormal();
	const FVector Host = Frame.TransformVectorNoScale(LocalNormal);
	const double Reveal = Fade(215., 355., TrackDistance(P)) * Fade(345., 418., P.Z);
	const FVector Base = FMath::Lerp(Sculpt, Host, FMath::Lerp(.20, 1., Reveal)).GetSafeNormal();
	const FVector Along = AcEnvCellPatch::Along(Base);
	const FVector Rise = FVector::CrossProduct(Base, Along);
	double Cut = 0., Unused = 0.;
	FChamberFloor Floor;
	const FVector Offset = ChamberOffset(P, Cut, Floor);
	// Transform the surface tangents by the same displacement that forms the ledge.
	const auto Bent = [&](const FVector& Tangent)
	{
		FChamberFloor UnusedFloor;
		const FVector Ahead = ChamberOffset(P + Tangent * 6., Unused, UnusedFloor);
		const FVector Behind = ChamberOffset(P - Tangent * 6., Unused, UnusedFloor);
		return Tangent + (Ahead - Behind) / 12.;
	};
	const FVector BedNormal = FVector::CrossProduct(Bent(Along), Bent(Rise)).GetSafeNormal();
	const FVector Normal = FMath::Lerp(Base, BedNormal, .73).GetSafeNormal();
	FProcMeshVertex V;
	V.Position = Local + Frame.InverseTransformVectorNoScale(Offset);
	V.Normal = Frame.InverseTransformVectorNoScale(Normal);
	V.Tangent = FProcMeshTangent(AcEnvCellPatch::Along(V.Normal), false);
	V.Color = FColor(FMath::RoundToInt(255. * Floor.Shale), FMath::RoundToInt(255. * Fade(4., 38., P.Z)),
		FMath::RoundToInt(255. * Floor.Blend), FMath::RoundToInt(255. * Cut));
	V.UV0 = FVector2D(TrackDistance(P) * (1. - .25 * ChamberWear(P)), P.Z) / 100.;
	const FChamberMouth Mouth = FitChamberMouth(P);
	V.UV1 = FVector2D(Mouth.Recess, Mouth.Shoulder);
	return V;
}

// Keep the same edge samples at every LOD, including opposite windings in the next cell.
static void AddChamberPanel(TArray<FProcMeshSection>& Levels, const TArray<FVector>& Points, const FVector& Normal, const FTransform& Frame)
{
	FVector Center = FVector::ZeroVector;
	TArray<FVector> Ring;
	for (int32 I = 0; I < Points.Num(); ++I)
	{
		Center += Points[I];
		const FVector& A = Points[I];
		const FVector& B = Points[(I + 1) % Points.Num()];
		const int32 Count = FMath::Max(1, FMath::RoundToInt(FVector::Dist(A, B) / 24.));
		for (int32 K = 0; K < Count; ++K) { Ring.Add(FMath::Lerp(A, B, static_cast<double>(K) / Count)); }
	}
	Center /= Points.Num();
	double Radius = 0.;
	for (const FVector& P : Points) { Radius = FMath::Max(Radius, FVector::Dist(Center, P)); }
	for (int32 Level = 0; Level < Levels.Num(); ++Level)
	{
		FProcMeshSection& Section = Levels[Level];
		const auto Add = [&](const FVector& P)
		{
			const FProcMeshVertex V = ChamberVertex(P, Normal, Frame);
			Section.SectionLocalBox += V.Position;
			return static_cast<uint32>(Section.ProcVertexBuffer.Add(V));
		};
		const uint32 Middle = Add(Center);
		const double Spacing = Normal.Z > .99 ? 23. : 19.;
		const int32 Rows = FMath::Max(1, FMath::CeilToInt(Radius / (Spacing * (1 << Level))));
		const uint32 Count = Ring.Num();
		for (int32 Row = 1; Row <= Rows; ++Row)
		{
			const uint32 Start = Section.ProcVertexBuffer.Num();
			for (const FVector& P : Ring) { Add(FMath::Lerp(Center, P, static_cast<double>(Row) / Rows)); }
			for (uint32 I = 0; I < Count; ++I)
			{
				const uint32 J = (I + 1) % Count;
				const uint32 Inner = Row == 1 ? Middle : Start - Count + I;
				Section.ProcIndexBuffer.Append({Inner, Start + I, Start + J});
				if (Row > 1) { Section.ProcIndexBuffer.Append({Inner, Start + J, Start - Count + J}); }
			}
		}
	}
}

TArray<FProcMeshSection> AcExcavatedPassageMesh::BuildChamber(const FAcEnvCell& Cell, const FTransform& EntranceFrame)
{
	TArray<FProcMeshSection> Levels;
	Levels.SetNum(3);
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		const FVector Along = AcEnvCellPatch::Along(Patch.Normal);
		const FVector Up = FVector::CrossProduct(Patch.Normal, Along);
		TArray<FVector> Points;
		for (const FVector2D& UV : Patch.Outline)
		{
			Points.Add((Patch.Normal * Patch.Distance + Along * UV.X + Up * UV.Y) * FVector(100., -100., 100.));
		}
		if (Points.Num() < 3) { continue; }
		const FVector Normal = Patch.Normal * FVector(1., -1., 1.);
		AddChamberPanel(Levels, Points, Normal, EntranceFrame);
	}
	return Levels;
}
