#include "AcWinterRoofSnowMesh.h"

#include "AcWinterRoofSnowMild.h"
#include "AcWinterSnowField.h"
#include "Algo/AllOf.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Math/Box.h"
#include "Math/UnrealMathUtility.h"
#include "ProceduralMeshComponent.h"
#include "Templates/Function.h"

static constexpr int32 MaxDripStrips = 24;

using AcWinterSnow::FSnowField;
using AcWinterSnow::FSnowSurfaceCells;

namespace
{
	struct FDripEdge
	{
		int32 Start = INDEX_NONE;
		int32 End = INDEX_NONE;
		float Scale = 1.0f;
	};

	struct FSnowMeshBuilder
	{
		TArray<FVector3f> Positions;
		TArray<float> Depths;
		TArray<FColor> Colors;
		TArray<int32> Triangles; // wound so cross(B - A, C - A) faces out of the slab
		TArray<FDripEdge> DripEdges;

		int32 Add(const FVector3f& Position, float Depth, bool bRolled)
		{
			Positions.Add(Position);
			Depths.Add(Depth);
			Colors.Emplace(static_cast<uint8>(FMath::Clamp(Depth / AcWinterRoofSnowMesh::DepthColorScaleCm, 0.0f, 255.0f)),
				bRolled ? 255 : 0, 0, 255);
			return Positions.Num() - 1;
		}
		int32 AddIce(const FVector3f& Position, uint8 Frost)
		{
			Positions.Add(Position);
			Depths.Add(0.0f);
			Colors.Emplace(Frost, 255, 255, 255);
			return Positions.Num() - 1;
		}
		void Triangle(int32 A, int32 B, int32 C)
		{
			Triangles.Append({A, B, C});
		}
	};

	struct FSnowPolygonPoint
	{
		int32 Vertex = INDEX_NONE;
		bool bEdge = false;
	};
}

// Stay just off exact half coverage so the contour never lies on a corner of the grid.
static constexpr float SnowIso = 0.49f;

// The cornice's profile across the edge from the slab's top at the roof's edge: outward over the eave in units of
// its radius, and down through the slab and its hang below the roof in units of that whole drop, then tucked back
// under the edge.
static constexpr float SnowRollOut[] = {0.0f, 0.69f, 0.72f, -0.25f};
static constexpr float SnowRollDown[] = {0.0f, 0.18f, 0.74f, 0.98f};
// How far the cornice hangs below the roof's edge, in units of its radius.
static constexpr float SnowRollHang = 0.5f;
static constexpr int32 SnowRollSteps = UE_ARRAY_COUNT(SnowRollOut);
// The lie of the snow: broad drifts and small lumps across a roof, as wavelengths in cm.
static constexpr float SnowDriftCm = 190.0f;
static constexpr float SnowLumpCm = 60.0f;

static float SnowHash(int32 X, int32 Y, uint32 Seed)
{
	uint32 Hash = static_cast<uint32>(X) * 0x8da6b343u ^ static_cast<uint32>(Y) * 0xd8163841u ^ Seed * 0xcb1ab31fu;
	Hash ^= Hash >> 13;
	Hash *= 0x5bd1e995u;
	Hash ^= Hash >> 15;
	return (Hash & 0xffffffu) / static_cast<float>(0x1000000);
}

// Smooth value noise in [0, 1) over a unit lattice.
static float SnowValueNoise(float X, float Y, uint32 Seed)
{
	const int32 X0 = FMath::FloorToInt32(X);
	const int32 Y0 = FMath::FloorToInt32(Y);
	const float FX = FMath::SmoothStep(0.0f, 1.0f, X - X0);
	const float FY = FMath::SmoothStep(0.0f, 1.0f, Y - Y0);
	const float Bottom = FMath::Lerp(SnowHash(X0, Y0, Seed), SnowHash(X0 + 1, Y0, Seed), FX);
	const float Top = FMath::Lerp(SnowHash(X0, Y0 + 1, Seed), SnowHash(X0 + 1, Y0 + 1, Seed), FX);
	return FMath::Lerp(Bottom, Top, FY);
}

static void SnowRasterize(FSnowField& Field, const AcWinterRoofSnowMesh::FTriangle& Triangle, float BareSlope, bool bStone)
{
	const FVector2f A(Triangle.A.X, Triangle.A.Y);
	const FVector2f B(Triangle.B.X, Triangle.B.Y);
	const FVector2f C(Triangle.C.X, Triangle.C.Y);
	const float Area = FVector2f::CrossProduct(B - A, C - A);
	// A wall or a sliver seen edge-on from above covers nothing.
	if (FMath::Abs(Area) < 1.0f) { return; }
	// A steep face can step farther than the connectivity threshold each cell. Its
	// isolated rows then look flat to the height gradient. It still shelters below.
	// Store 2 for snow-supporting triangles, 1 for steep snow-eligible triangles (narrow
	// tile ribs can bridge across a gentle macro roof in SnowBridgeSteepRibs), and 0 for
	// excluded surfaces (e.g. a hot forge crucible).
	const FVector3f Face = FVector3f::CrossProduct(Triangle.B - Triangle.A, Triangle.C - Triangle.A);
	const uint8 Takes = !Triangle.bTakesSnow ? 0 :
		(Area * Area >= FMath::Square(BareSlope) * Face.SizeSquared() ? 2 : 1);
	const float StoneSlope = bStone ? FMath::Abs(Area) * FMath::InvSqrt(Face.SizeSquared()) : 0.0f;
	const float InvArea = 1.0f / Area;
	const float MinX = FMath::Min3(A.X, B.X, C.X);
	const float MaxX = FMath::Max3(A.X, B.X, C.X);
	const float MinY = FMath::Min3(A.Y, B.Y, C.Y);
	const float MaxY = FMath::Max3(A.Y, B.Y, C.Y);
	const int32 X0 = FMath::Max(0, FMath::CeilToInt32((MinX - Field.Origin.X) / Field.Cell - 0.5f));
	const int32 X1 = FMath::Min(Field.NX - 1, FMath::FloorToInt32((MaxX - Field.Origin.X) / Field.Cell - 0.5f));
	const int32 Y0 = FMath::Max(0, FMath::CeilToInt32((MinY - Field.Origin.Y) / Field.Cell - 0.5f));
	const int32 Y1 = FMath::Min(Field.NY - 1, FMath::FloorToInt32((MaxY - Field.Origin.Y) / Field.Cell - 0.5f));
	constexpr float Inside = -1.0e-4f;
	for (int32 Y = Y0; Y <= Y1; ++Y)
	{
		for (int32 X = X0; X <= X1; ++X)
		{
			const FVector2f P = Field.Origin + FVector2f((X + 0.5f) * Field.Cell, (Y + 0.5f) * Field.Cell);
			const float WeightB = FVector2f::CrossProduct(P - A, C - A) * InvArea;
			const float WeightC = FVector2f::CrossProduct(B - A, P - A) * InvArea;
			const float WeightA = 1.0f - WeightB - WeightC;
			if (WeightA < Inside || WeightB < Inside || WeightC < Inside) { continue; }
			const float Z = WeightA * Triangle.A.Z + WeightB * Triangle.B.Z + WeightC * Triangle.C.Z;
			const int32 Index = Field.Index(X, Y);
			if (Z > Field.Top[Index])
			{
				Field.Top[Index] = Z;
				Field.Takes[Index] = Takes;
				Field.StoneSlope[Index] = StoneSlope;
				Field.CapEdge[Index] = Triangle.CapEdge;
				Field.CapAmount[Index] = Triangle.CapAmount;
				Field.CapSlope[Index] = Triangle.CapSlope;
			}
		}
	}
}

// Maximum vertical step between neighbouring cells of one connected surface (about a 67 degree pitch plus a course).
// Connected surfaces: neighbours whose tops differ by no more than a 67 degree pitch and a shingle course.
static int32 SnowLabelSurfaces(FSnowField& Field)
{
	const float StepMax = AcWinterSnow::StepMaxCm(Field.Cell);
	int32 Count = 0;
	TArray<int32> Stack;
	for (int32 Start = 0; Start < Field.Top.Num(); ++Start)
	{
		if (Field.Top[Start] == AcWinterSnow::NoSurface || Field.Surface[Start] != INDEX_NONE) { continue; }
		Field.Surface[Start] = Count;
		Stack.Reset();
		Stack.Add(Start);
		while (!Stack.IsEmpty())
		{
			const int32 Index = Stack.Pop(EAllowShrinking::No);
			const int32 X = Index % Field.NX;
			const int32 Y = Index / Field.NX;
			const int32 Neighbors[4][2] = {{X - 1, Y}, {X + 1, Y}, {X, Y - 1}, {X, Y + 1}};
			for (const int32 (&N)[2] : Neighbors)
			{
				if (!Field.Contains(N[0], N[1])) { continue; }
				const int32 Next = Field.Index(N[0], N[1]);
				if (Field.Surface[Next] != INDEX_NONE || Field.Top[Next] == AcWinterSnow::NoSurface || Field.AreSplit(Index, Next) ||
					FMath::Abs(Field.Top[Next] - Field.Top[Index]) > StepMax) { continue; }
				Field.Surface[Next] = Count;
				Stack.Add(Next);
			}
		}
		++Count;
	}
	return Count;
}

// Each surface's widest inscribed half-width: a chamfer distance from its own edge, its largest value.
static void SnowMeasureWidths(FSnowField& Field, int32 SurfaceCount)
{
	constexpr float Diagonal = 1.41421356f;
	constexpr float StoneRiseCm = 15.0f;
	constexpr float MaxDistance = 1000.0f; // stone with no free edge at all
	TArray<float> Distance;
	Distance.Init(0.0f, Field.Top.Num());
	auto Relax = [&Field, &Distance](int32 X, int32 Y, int32 DX, int32 DY, float Step)
	{
		const int32 Index = Field.Index(X, Y);
		if (!Field.Contains(X + DX, Y + DY)) { Distance[Index] = FMath::Min(Distance[Index], Step); return; }
		const int32 Other = Field.Index(X + DX, Y + DY);
		if (Field.IsStone(Index) && (Field.IsPastJoint(X + DX, Y + DY) || Field.Top[Other] > Field.Top[Index] + StoneRiseCm))
		{
			// The snow runs on into the next section, or up against a wall: neither is an edge.
			return;
		}
		const float Through = Field.Surface[Other] == Field.Surface[Index] ? Distance[Other] + Step : Step;
		Distance[Index] = FMath::Min(Distance[Index], Through);
	};
	for (int32 Index = 0; Index < Field.Top.Num(); ++Index)
	{
		Distance[Index] = Field.Surface[Index] == INDEX_NONE ? 0.0f : TNumericLimits<float>::Max();
	}
	for (int32 Y = 0; Y < Field.NY; ++Y)
	{
		for (int32 X = 0; X < Field.NX; ++X)
		{
			if (Field.Surface[Field.Index(X, Y)] == INDEX_NONE) { continue; }
			Relax(X, Y, -1, 0, 1.0f);
			Relax(X, Y, 0, -1, 1.0f);
			Relax(X, Y, -1, -1, Diagonal);
			Relax(X, Y, 1, -1, Diagonal);
		}
	}
	for (int32 Y = Field.NY - 1; Y >= 0; --Y)
	{
		for (int32 X = Field.NX - 1; X >= 0; --X)
		{
			if (Field.Surface[Field.Index(X, Y)] == INDEX_NONE) { continue; }
			Relax(X, Y, 1, 0, 1.0f);
			Relax(X, Y, 0, 1, 1.0f);
			Relax(X, Y, 1, 1, Diagonal);
			Relax(X, Y, -1, 1, Diagonal);
		}
	}
	Field.HalfWidth.Init(0.0f, SurfaceCount);
	Field.Area.Init(0, SurfaceCount);
	for (int32 Index = 0; Index < Field.Top.Num(); ++Index)
	{
		if (Field.Surface[Index] != INDEX_NONE)
		{
			Distance[Index] = FMath::Min(Distance[Index], MaxDistance);
			Field.HalfWidth[Field.Surface[Index]] = FMath::Max(Field.HalfWidth[Field.Surface[Index]], Distance[Index]);
			++Field.Area[Field.Surface[Index]];
		}
	}
	Field.EdgeDistance = MoveTemp(Distance);
}

// Values averaged over a (2 Radius + 1) square of the same surface, only where Include holds.
static void SnowAverageOnSurface(const FSnowField& Field, const TArray<float>& Source, int32 Radius,
	TFunctionRef<bool(int32)> Include, TArray<float>& Out)
{
	Out = Source;
	for (int32 Y = 0; Y < Field.NY; ++Y)
	{
		for (int32 X = 0; X < Field.NX; ++X)
		{
			const int32 Index = Field.Index(X, Y);
			if (!Include(Index)) { continue; }
			const int32 Label = Field.Surface[Index];
			double Sum = 0.0;
			int32 Count = 0;
			for (int32 DY = -Radius; DY <= Radius; ++DY)
			{
				for (int32 DX = -Radius; DX <= Radius; ++DX)
				{
					if (!Field.Contains(X + DX, Y + DY)) { continue; }
					const int32 Other = Field.Index(X + DX, Y + DY);
					if (Field.Surface[Other] != Label || !Include(Other)) { continue; }
					Sum += Source[Other];
					++Count;
				}
			}
			Out[Index] = static_cast<float>(Sum / Count);
		}
	}
}

static float SnowSlope(const FSnowField& Field, const TArray<float>& Heights, int32 X, int32 Y, int32 DX, int32 DY)
{
	const int32 Label = Field.Surface[Field.Index(X, Y)];
	auto Same = [&Field, Label](int32 PX, int32 PY)
	{
		return Field.Contains(PX, PY) && Field.Surface[Field.Index(PX, PY)] == Label;
	};
	for (const int32 Reach : {2, 1})
	{
		if (Same(X + DX * Reach, Y + DY * Reach) && Same(X - DX * Reach, Y - DY * Reach))
		{
			return (Heights[Field.Index(X + DX * Reach, Y + DY * Reach)] -
				Heights[Field.Index(X - DX * Reach, Y - DY * Reach)]) / (2.0f * Reach * Field.Cell);
		}
	}
	const float Here = Heights[Field.Index(X, Y)];
	if (Same(X + DX, Y + DY)) { return (Heights[Field.Index(X + DX, Y + DY)] - Here) / Field.Cell; }
	if (Same(X - DX, Y - DY)) { return (Here - Heights[Field.Index(X - DX, Y - DY)]) / Field.Cell; }
	return 0.0f;
}

// Narrow steep faces on 3D roof tiles (barrel-tile ribs) fail the per-triangle slope test
// even though the smoothed roof pitch is gentle (#8280). Bridge them non-cascadingly only
// when gentle snow-bearing cells flank them on opposing sides (within 2 cells) on the same
// connected surface, leaving standalone steep panels, attached roof-edge trim, vertical walls
// and excluded surfaces (Takes == 0) untouched.
static void SnowBridgeSteepRibs(FSnowField& Field, float BareSlope)
{
	static constexpr int32 Axes[4][2] = {{1, 0}, {0, 1}, {1, 1}, {1, -1}};
	const TArray<uint8> Source = Field.Takes;
	auto HasGentle = [&Field, &Source](int32 X, int32 Y, int32 Label, int32 DX, int32 DY)
	{
		for (int32 Reach = 1; Reach <= 2; ++Reach)
		{
			const int32 PX = X + DX * Reach;
			const int32 PY = Y + DY * Reach;
			if (!Field.Contains(PX, PY)) { return false; }
			const int32 Other = Field.Index(PX, PY);
			if (Field.Surface[Other] != Label) { return false; }
			if (Source[Other] == 2) { return true; }
		}
		return false;
	};
	for (int32 Y = 0; Y < Field.NY; ++Y)
	{
		for (int32 X = 0; X < Field.NX; ++X)
		{
			const int32 Index = Field.Index(X, Y);
			if (Source[Index] != 1 || Field.IsStone(Index)) { continue; }
			const float GX = Field.GradientX[Index];
			const float GY = Field.GradientY[Index];
			const float NormalZ = FMath::InvSqrt(1.0f + GX * GX + GY * GY);
			if (NormalZ < BareSlope) { continue; }
			const int32 Label = Field.Surface[Index];
			for (const int32 (&Axis)[2] : Axes)
			{
				if (HasGentle(X, Y, Label, Axis[0], Axis[1]) && HasGentle(X, Y, Label, -Axis[0], -Axis[1]))
				{
					Field.Takes[Index] = 2;
					break;
				}
			}
		}
	}
}

// The stone's own slope evened out over the same surface, so that snow on a flat laps a little way down the steep
// face below it instead of ending on the crease.
static float SnowStoneLap(const FSnowField& Field, int32 X, int32 Y)
{
	constexpr float LapCm = 90.0f;
	const int32 Index = Field.Index(X, Y);
	float Sum = Field.StoneSlope[Index];
	int32 Count = 1;
	for (const float Reach : {0.5f * LapCm / Field.Cell, LapCm / Field.Cell})
	{
		for (int32 Direction = 0; Direction < 8; ++Direction)
		{
			static constexpr float Cosine[] = {1, 0.707f, 0, -0.707f, -1, -0.707f, 0, 0.707f};
			const int32 PX = X + FMath::RoundToInt32(Cosine[Direction] * Reach);
			const int32 PY = Y + FMath::RoundToInt32(Cosine[(Direction + 6) % 8] * Reach);
			if (!Field.Contains(PX, PY)) { continue; }
			const int32 Other = Field.Index(PX, PY);
			if (Field.Surface[Other] != Field.Surface[Index] || !Field.IsStone(Other)) { continue; }
			Sum += Field.StoneSlope[Other];
			++Count;
		}
	}
	return Sum / Count;
}

// How much of the full slab bare stone holds at a cell: less on a steeper face and toward a free edge.
static float SnowStoneCover(FSnowField& Field, int32 X, int32 Y, float Swing, const FVector2f& At,
	const AcWinterRoofSnowMesh::FSettings& Settings)
{
	const int32 Index = Field.Index(X, Y);
	const float Own = Field.StoneSlope[Index];
	const float Lap = SnowStoneLap(Field, X, Y);
	const float Ragged = Settings.Variation * SnowValueNoise(At.X / 38.0f, At.Y / 38.0f, Settings.Seed + 29);
	// Loose patches lie only on a face that holds snow. On a steeper one it hangs together with the snow above.
	const float Loose = Own >= Settings.StoneThinSlope ? 1.0f : FMath::Clamp((Lap - Own) / 0.04f, 0.0f, 1.0f);
	const float Slope = Lap + Loose * (0.05f * Settings.Variation * Swing + 0.12f * (Ragged - 0.5f * Settings.Variation));
	const float Pitch = FMath::SmoothStep(Settings.StoneThinSlope, Settings.StoneFullSlope, Slope);
	const float ReachCm = FMath::Min(45.0f, 0.8f * Field.HalfWidth[Field.Surface[Index]] * Field.Cell);
	const float Edge = FMath::SmoothStep(0.0f, 1.0f, Field.EdgeDistance[Index] * Field.Cell / FMath::Max(ReachCm, 1.0f) - 0.6f * Ragged);
	Field.Thin[Index] = 1.0f - Pitch * Edge;
	return Pitch * Edge;
}

static float SnowCellDepth(FSnowField& Field, int32 X, int32 Y, const AcWinterRoofSnowMesh::FSettings& Settings)
{
	const int32 Index = Field.Index(X, Y);
	if (Field.Takes[Index] < 2 || Field.Top[Index] < Settings.MinHeightCm) { return 0.0f; }
	const float GX = Field.GradientX[Index];
	const float GY = Field.GradientY[Index];
	const float NormalZ = FMath::InvSqrt(1.0f + GX * GX + GY * GY);
	const bool bStone = Field.IsStone(Index);
	if (NormalZ < (bStone ? Settings.StoneBareSlope : Settings.BareSlope)) { return 0.0f; }
	if (Field.IsFine() && Field.IsPostHead(Field.Surface[Index]))
	{
		// A small top holds its cap only where a roof would hold the full slab: a bag's flap sheds it.
		// Read the top itself, as the smoothed heights level a flap this short.
		const float TopX = SnowSlope(Field, Field.Top, X, Y, 1, 0);
		const float TopY = SnowSlope(Field, Field.Top, X, Y, 0, 1);
		if (FMath::InvSqrt(1.0f + TopX * TopX + TopY * TopY) < Settings.FullSlope) { return 0.0f; }
	}
	float Depth = Settings.ThicknessCm *
		(0.2f + 0.8f * FMath::SmoothStep(Settings.BareSlope, Settings.FullSlope, NormalZ));
	// The pitch facing the wind is scoured; its lee holds a little more.
	const float Facing = (-GX * Settings.WindFrom.X - GY * Settings.WindFrom.Y) * NormalZ;
	Depth *= 1.0f - Settings.WindScour * FMath::Clamp(Facing / 0.6f, 0.0f, 1.0f) +
		0.12f * FMath::Clamp(-Facing / 0.6f, 0.0f, 1.0f);
	// Against the surface's own tangent plane: whatever rises above it nearby (the far pitch of a
	// valley, a chimney, a wall) drifts snow in, and a ridge falling away on both sides loses some.
	const float Here = Field.Smooth[Index];
	float Above = 0.0f;
	float Below = 0.0f;
	int32 Samples = 0;
	for (const int32 Reach : {4, 9})
	{
		for (int32 Direction = 0; Direction < 12; ++Direction)
		{
			static constexpr float Cosine[] = {1, 0.866f, 0.5f, 0, -0.5f, -0.866f, -1, -0.866f, -0.5f, 0, 0.5f, 0.866f};
			const float Cos = Cosine[Direction];
			const float Sin = Cosine[(Direction + 9) % 12];
			++Samples;
			const int32 PX = X + FMath::RoundToInt32(Cos * Reach);
			const int32 PY = Y + FMath::RoundToInt32(Sin * Reach);
			if (!Field.Contains(PX, PY)) { continue; }
			const float Other = Field.Top[Field.Index(PX, PY)];
			if (Other == AcWinterSnow::NoSurface) { continue; }
			const float Plane = Here + (GX * (PX - X) + GY * (PY - Y)) * Field.Cell;
			Above += FMath::Clamp(Other - Plane, 0.0f, 60.0f);
			Below += FMath::Clamp(Plane - Other, 0.0f, 60.0f);
		}
	}
	Above /= Samples;
	Below /= Samples;
	Depth *= 1.0f - 0.2f * FMath::Clamp(Below / 15.0f, 0.0f, 1.0f);
	// Snow never lies evenly: broad drifts and lumps swell and thin it, so a thin pitch opens in patches
	// where the shingles show through.
	const FVector2f At = Field.Origin + FVector2f((X + 0.5f) * Field.Cell, (Y + 0.5f) * Field.Cell);
	const float Drift = SnowValueNoise(At.X / SnowDriftCm, At.Y / SnowDriftCm, Settings.Seed);
	const float Lump = SnowValueNoise(At.X / SnowLumpCm, At.Y / SnowLumpCm, Settings.Seed + 1);
	// Summed value noise huddles around its middle: stretch it so the full swing is reached. A drift swells the
	// slab further than a hollow thins it, so the cap stays whole on the shallow pitches.
	const float Swing = FMath::Clamp((0.65f * Drift + 0.35f * Lump - 0.5f) * 3.5f, -1.0f, 1.0f);
	const float MildWeight = AcWinterSnow::MildBreakupWeight(Settings);
	bool bDropMildCell = false;
	const float MildCover = AcWinterSnow::ComputeMildCover(Field, Index, NormalZ, Above, Below, Facing, At, Settings, bDropMildCell);
	if (bDropMildCell) { return 0.0f; }
	if (MildWeight > 0.0f) { Field.Thin[Index] = FMath::Max(Field.Thin[Index], 1.0f - MildCover); }
	if (Settings.bStretchedHide)
	{
		// The wind scours a ragged margin, especially on the high strained corners.
		const float Inset = Field.EdgeDistance[Index] * Field.Cell - 19.0f - 14.0f * Swing;
		if (Inset <= 0.0f)
		{
			return 0.0f;
		}
		const float DriftDepth = Depth * (1.0f + 0.34f * Swing) + FMath::Min(Settings.MaxBuildupCm, Above);
		return Settings.Affinity * FMath::Lerp(2.7f, FMath::Max(DriftDepth, 3.0f),
			FMath::SmoothStep(0.0f, 38.0f, Inset));
	}
	if (Field.IsNarrow(Field.Surface[Index]))
	{
		const float WidthCm = 2.0f * Field.HalfWidth[Field.Surface[Index]] * Field.Cell;
		const float Dust = SnowValueNoise(At.X / 36.0f, At.Y / 36.0f, Settings.Seed + 7);
		const float Scoured = FMath::Clamp(1.0f + Settings.Variation * (Dust - 0.55f) * 4.0f, 0.0f, 1.5f);
		// A railing has just a hand's width of top. Keep a rounded pillow along the span. A post
		// head holds what its own width can: the railing's depth on it stands up as a cube (#9210).
		const float Pillow = Field.IsPostHead(Field.Surface[Index]) ? 0.3f * WidthCm :
			(Field.bSmallProp ? FMath::Min(12.0f, 6.0f + 0.22f * WidthCm) : 4.0f + 0.04f * WidthCm);
		return Settings.Affinity * FMath::Min(Depth, Pillow * (Field.bSmallProp ? 0.6f + 0.4f * Scoured : Scoured));
	}
	if (bStone)
	{
		// Leaning stone keeps what lies on its tops and ledges. The cover breaks up as the face steepens and
		// toward a ragged edge where the stone falls away, so it never ends as a cut slab. What drifts against
		// the wall behind a ledge stays.
		const float Cover = SnowStoneCover(Field, X, Y, Swing, At, Settings);
		Depth = Settings.ThicknessCm * (1.0f + 0.5f * Settings.Variation * Swing) + FMath::Min(Settings.MaxBuildupCm, 0.9f * Above);
		Depth = FMath::Min(Depth, 4.0f + 0.8f * Field.HalfWidth[Field.Surface[Index]] * Field.Cell);
		return Cover > 0.0f ? FMath::Max(Depth * Cover, 1.0f) * Settings.Affinity : 0.0f;
	}
	// The short, steep windward faces shed most of their blanket. Let hollow patches
	// sink down between shingle courses, leaving the lips and ridge visible. Concave
	// areas refill; the shallow apron at the foot of each pitch still rolls over.
	const float Steep = 1.0f - FMath::SmoothStep(0.48f, 0.84f, NormalZ);
	const float Scour = Steep * FMath::Clamp(0.9f + Facing * 0.55f, 0.0f, 1.3f);
	// Keep a thin base between the hollows. A purely multiplicative falloff on both
	// slope and exposure would strip the entire windward pitch down to its shingles.
	Depth = FMath::Max(Depth * (1.0f - 0.55f * Scour), Settings.ThicknessCm * (0.36f - 0.08f * Facing));
	Depth *= 1.0f + Settings.Variation * (Swing > 0.0f ? Swing : (0.5f + 1.35f * Steep) * Swing);
	// Long wind ripples cross the broad drifts. Break the lee blanket in a few
	// deeper troughs while leaving the shallow apron and sheltered valleys full.
	if (Steep > 0.0f && Settings.Variation > 0.0f)
	{
		const float Ripple = SnowValueNoise(FVector2f::DotProduct(At, Settings.WindFrom) / 48.0f + Drift,
			FVector2f::CrossProduct(At, Settings.WindFrom) / 130.0f, Settings.Seed + 13);
		const float Trough = 1.0f - FMath::SmoothStep(0.06f, 0.34f, Ripple);
		Depth += Steep * Settings.Variation * (9.0f * (Ripple - 0.5f) - 13.0f * Trough);
		Depth = FMath::Max(Depth, Settings.MinThicknessCm);
	}
	Depth += FMath::Min(Settings.MaxBuildupCm, 0.9f * Above);
	Depth = FMath::Min(Depth, 4.0f + 0.8f * Field.HalfWidth[Field.Surface[Index]] * Field.Cell);
	return Depth * Settings.Affinity * (MildWeight > 0.0f ? FMath::Lerp(1.0f, 0.25f + 0.65f * MildCover, MildWeight) : 1.0f);
}

// Fit a scalloped frozen drip strip inside the lower roll and draw out a few tapered drops.
// Share the slab's section and bounds. Both ends of the strip turn back into the snow.
static void SnowDripStrip(FSnowMeshBuilder& Mesh, int32 Start, int32 End, uint32 Seed, float Scale)
{
	const FVector3f A = Mesh.Positions[Start];
	const FVector3f B = Mesh.Positions[End];
	const FVector3f Out = FVector3f(B.Y - A.Y, A.X - B.X, 0).GetSafeNormal();
	const FVector3f Up = FVector3f::UpVector;
	const int32 X = FMath::RoundToInt32(A.X);
	const int32 Y = FMath::RoundToInt32(A.Y);
	const int32 Count = FMath::Clamp(FMath::RoundToInt32((B - A).Size() / 11.0f), 2, 5);
	const int32 First = Mesh.Positions.Num();
	for (int32 Row = 0; Row <= Count + 1; ++Row)
	{
		const float T = static_cast<float>(Row) / (Count + 1);
		const FVector3f Base = FMath::Lerp(A, B, T);
		const bool bEnd = Row == 0 || Row == Count + 1;
		const float Drop = bEnd ? -2.0f : 5.0f + 5.0f * SnowHash(X, Y, Seed + Row);
		const int32 Back = Mesh.AddIce(Base - 8.0f * Out + 3.0f * Up, 255);
		Mesh.AddIce(Base - 3.0f * Out - Drop * Up, 90);
		Mesh.AddIce(Base - (bEnd ? 3.0f : 0.5f) * Out + 5.0f * Up, 255);
		if (Back > First)
		{
			for (int32 Index = Back; Index < Back + 2; ++Index)
			{
				Mesh.Triangle(Index - 3, Index, Index + 1);
				Mesh.Triangle(Index - 3, Index + 1, Index - 2);
			}
		}
	}
	for (int32 Spike = 0; Spike < Count; ++Spike)
	{
		const float Size = SnowHash(X, Y, Seed + 12 + Spike);
		if (Spike > 0 && Size < 0.26f) { continue; }
		const float T = (Spike + 0.28f + 0.44f * SnowHash(X, Y, Seed + 20 + Spike)) / Count;
		const FVector3f Base = FMath::Lerp(A, B, T) - 5.0f * Out + 2.0f * Up;
		const float Length = (14.0f + Size * Size * 30.0f) * Scale;
		const float Radius = (2.8f + Size * 2.2f) * Scale;
		const int32 Tip = Mesh.AddIce(Base - Length * Up + (Size - 0.5f) * Out, 0);
		constexpr int32 Sides = 5;
		for (int32 Side = 0; Side < Sides; ++Side)
		{
			float Sin = 0.0f;
			float Cos = 0.0f;
			FMath::SinCos(&Sin, &Cos, Side * (UE_TWO_PI / Sides) + T);
			const FVector3f Rim = Radius * FVector3f(Cos, Sin, 0);
			const int32 Root = Mesh.AddIce(Base + Rim, 255);
			Mesh.AddIce(Base + 0.51f * Rim - 0.36f * Length * Up, 40);
			const int32 Next = Tip + 1 + 2 * ((Side + 1) % Sides);
			Mesh.Triangle(Root, Root + 1, Next);
			Mesh.Triangle(Next, Root + 1, Next + 1);
			Mesh.Triangle(Root + 1, Tip, Next + 1);
		}
	}
}

// A short fringe at occasional run-off points. Keep the bases embedded in the lower
// roll. Only a clear drop off a sloping roof can grow one, never rails or internal seams.
static void SnowIcicles(const FSnowField& Field, FSnowMeshBuilder& Mesh, int32 RingA, int32 RingB, uint32 Seed)
{
	const FVector3f A = Mesh.Positions[RingA + 1];
	const FVector3f B = Mesh.Positions[RingB + 1];
	const FVector3f Mid = 0.5f * (A + B);
	const FVector2f Edge(B.X - A.X, B.Y - A.Y);
	if (Edge.SizeSquared() < 14.0f * 14.0f || FMath::Abs(B.Z - A.Z) > 10.0f) { return; }
	const FVector2f Out = FVector2f(Edge.Y, -Edge.X).GetSafeNormal();
	const FVector2f At = (FVector2f(Mid.X, Mid.Y) - Field.Origin) / Field.Cell;
	const int32 X = FMath::FloorToInt32(At.X);
	const int32 Y = FMath::FloorToInt32(At.Y);
	if (Field.Contains(X, Y) && Field.Top[Field.Index(X, Y)] > Mid.Z - 50.0f) { return; }
	if (!Field.DripSites.IsEmpty())
	{
		// The hand-placed runs replace the scattered fringe in their neighbourhood.
		float Nearest = MAX_flt;
		int32 NearestSite = 0;
		for (int32 Index = 0; Index < Field.DripSites.Num(); ++Index)
		{
			const float DistanceSquared = FVector3f::DistSquared(Mid, Field.DripSites[Index].Position);
			if (DistanceSquared < Nearest)
			{
				Nearest = DistanceSquared;
				NearestSite = Index;
			}
		}
		const float Scale = Field.DripSites[NearestSite].Scale;
		if (Nearest < FMath::Square(38.0f * Scale))
		{
			// Reserve one edge per site before spending the remaining budget on longer runs.
			const FDripEdge EdgeFit{RingA + 1, RingB + 1, Scale};
			if (Mesh.DripEdges[NearestSite].Start == INDEX_NONE)
			{
				Mesh.DripEdges[NearestSite] = EdgeFit;
			}
			else if (Mesh.DripEdges.Num() < Field.DripSites.Num() + MaxDripStrips)
			{
				Mesh.DripEdges.Add(EdgeFit);
			}
		}
		if (Nearest < 115.0f * 115.0f) { return; }
	}
	if (Mesh.Depths[RingA] < 9.0f || SnowHash(X, Y, Seed + 25) > 0.18f) { return; }
	const FVector2f Inside = At - Out * ((Mesh.Depths[RingA] + 25.0f) / Field.Cell);
	const int32 IX = FMath::FloorToInt32(Inside.X);
	const int32 IY = FMath::FloorToInt32(Inside.Y);
	if (!Field.Contains(IX, IY)) { return; }
	const int32 Cell = Field.Index(IX, IY);
	if (Out.X * Field.GradientX[Cell] + Out.Y * Field.GradientY[Cell] > -0.28f) { return; }

	for (int32 Spike = 0; Spike < 3; ++Spike)
	{
		const float Size = SnowHash(X, Y, Seed + 26 + Spike);
		const float Length = 13.0f + Size * 26.0f;
		const float Width = 1.8f + Size * 1.6f;
		const FVector3f Base = FMath::Lerp(A, B, 0.16f + Spike * 0.34f) + FVector3f(-Out.X * 3, -Out.Y * 3, 4);
		const int32 Tip = Mesh.AddIce(Base - FVector3f(0, 0, Length), 0);
		constexpr int32 Sides = 5;
		for (int32 Side = 0; Side < Sides; ++Side)
		{
			float Sin = 0.0f;
			float Cos = 0.0f;
			FMath::SinCos(&Sin, &Cos, Side * (UE_TWO_PI / Sides));
			Mesh.AddIce(Base + FVector3f(Cos * Width, Sin * Width, 0), 255);
			Mesh.Triangle(Tip + 1 + Side, Tip, Tip + 1 + (Side + 1) % Sides);
		}
	}
}

// How far a thin top's slab would hang clear of it, summed over the cells at its edge. The slab rests on the
// highest point around each cell, which a rail's flat top nearly matches. A round pole, or a cloth's rings
// around one, leaves it in the air (#9204). A pitch lifts every cell alike and doesn't count.
static float SnowEdgeGap(const FSnowField& Field, const FSnowSurfaceCells& Surface, int32 Label, int32& OutEdgeCells)
{
	float Gap = 0.0f;
	for (const int32 Index : Surface.Cells)
	{
		// The raster's margin leaves at least one empty row on all sides.
		if (Field.Surface[Index - 1] == Label && Field.Surface[Index + 1] == Label &&
			Field.Surface[Index - Field.NX] == Label && Field.Surface[Index + Field.NX] == Label) { continue; }
		Gap += Field.Smooth[Index] - Field.Top[Index] -
			Field.Cell * (FMath::Abs(Field.GradientX[Index]) + FMath::Abs(Field.GradientY[Index]));
		++OutEdgeCells;
	}
	return Gap;
}

// The one patch of a small top's snow worth keeping.
static void SnowTrimPatch(const FSnowField& Field, TArray<int32>& Cells)
{
	TSet<int32> Snow(Cells);
	// Drop the odd cells that stick out, which would square off the edge.
	Cells.RemoveAll([&Field, &Snow](int32 Index)
	{
		int32 Around = 0;
		for (const int32 Row : {-Field.NX, 0, Field.NX})
		{
			for (int32 Column = -1; Column <= 1; ++Column) { Around += Snow.Contains(Index + Row + Column) ? 1 : 0; }
		}
		return Around < 4;
	});
	// A small top wears one cap: scraps on a ledge below it, such as a bag's pocket, look like loose blocks.
	Snow.Reset();
	Snow.Append(Cells);
	TArray<int32> Largest;
	for (const int32 Start : Cells)
	{
		if (Snow.Remove(Start) == 0) { continue; }
		TArray<int32> Patch{Start};
		for (int32 Next = 0; Next < Patch.Num(); ++Next)
		{
			for (const int32 Offset : {-1, 1, -Field.NX, Field.NX})
			{
				const int32 Other = Patch[Next] + Offset;
				if (Snow.Remove(Other) > 0) { Patch.Add(Other); }
			}
		}
		if (Patch.Num() > Largest.Num()) { Largest = MoveTemp(Patch); }
	}
	Cells = MoveTemp(Largest);
}

// Round a post head's cap off toward the edge of its own snow, which can end well inside the head's. Lay a lone
// one on the head itself: raised onto the highest point nearby it would stand clear of a round top.
static void SnowRoundCap(FSnowField& Field, FSnowSurfaceCells& Surface)
{
	if (Field.IsFine()) { SnowTrimPatch(Field, Surface.Cells); }
	const TSet<int32> Snow(Surface.Cells);
	TArray<float> Distances;
	float Widest = 0.0f;
	for (const int32 Index : Surface.Cells)
	{
		// The raster's margin leaves at least one empty row on all sides, so a bare cell is always found.
		float Nearest = MAX_flt;
		for (int32 Reach = 1; Reach < Nearest; ++Reach)
		{
			for (int32 Along = -Reach; Along <= Reach; ++Along)
			{
				for (const int32 Offset : {Along - Reach * Field.NX, Along + Reach * Field.NX, Along * Field.NX - Reach, Along * Field.NX + Reach})
				{
					if (!Snow.Contains(Index + Offset))
					{
						Nearest = FMath::Min(Nearest, FMath::Sqrt(static_cast<float>(Reach * Reach + Along * Along)));
					}
				}
			}
		}
		Distances.Add(Nearest);
		Widest = FMath::Max(Widest, Nearest);
	}
	if (Surface.Cells.IsEmpty()) { return; }
	// The depth so far suits the whole head's width: a narrower cap holds less.
	const float Share = FMath::Sqrt(FMath::Min(Widest / Field.HalfWidth[Field.Surface[Surface.Cells[0]]], 1.0f));
	for (int32 Cell = 0; Cell < Surface.Cells.Num(); ++Cell)
	{
		const int32 Index = Surface.Cells[Cell];
		if (Field.IsFine()) { Field.Smooth[Index] = Field.Top[Index]; }
		const float Inward = 1.0f - FMath::Min((Distances[Cell] - 0.5f) / Widest, 1.0f);
		Field.Depth[Index] *= Share * (1.0f - 0.85f * FMath::Square(Inward));
	}
}

static void SnowApplyDeckWear(const FSnowField& Field, const FSnowSurfaceCells& Surface,
	const AcWinterRoofSnowMesh::FSettings& Settings, int32 FirstVertex, FSnowMeshBuilder& Mesh)
{
	// Carry the through lane across span joints, even where the town map
	// stops at the bank. Side paths can wear the margins too.
	const bool bAlongX = Surface.MaxX - Surface.MinX > Surface.MaxY - Surface.MinY;
	const float Start = bAlongX ? Surface.MinY : Surface.MinX;
	const float End = 1.0f + (bAlongX ? Surface.MaxY : Surface.MaxX);
	const float Length = 1.0f + FMath::Max(Surface.MaxX - Surface.MinX, Surface.MaxY - Surface.MinY);
	const float Through = FMath::SmoothStep(1.5f, 2.4f, Length / (End - Start));
	for (int32 Vertex = FirstVertex; Vertex < Mesh.Positions.Num(); ++Vertex)
	{
		const FVector3f& At = Mesh.Positions[Vertex];
		const float Across = bAlongX ? At.Y - Field.Origin.Y : At.X - Field.Origin.X;
		const float Side = FMath::Abs(2.0f * (Across / Field.Cell - Start) / (End - Start) - 1.0f);
		const float Traffic = Settings.TownWear ? Settings.TownWear(At) : 0.0f;
		const float Lane = 1.0f - FMath::SmoothStep(0.32f, 1.0f, Side);
		const float ModuleWear = 0.71f - 0.10f * FMath::SmoothStep(4.0f, 12.0f, Settings.DockDistanceM);
		const float Worn = FMath::Lerp(ModuleWear, 0.18f + Lane * 0.82f, Through);
		const float Wear = FMath::Clamp(FMath::Max(Traffic, Worn), 0.0f, 1.0f);
		Mesh.Colors[Vertex] = FColor(FMath::RoundToInt32(Wear * 255.0f), 0, 0, 0);
	}
}

static void SnowExtrudeCornice(const FSnowField& Field, FSnowMeshBuilder& Mesh, const TArray<TPair<int32, int32>>& Boundary,
	const TMap<int32, FVector2f>& Outward, const TSet<int32>& StoneEdges, int32 Step, bool bNarrow, bool bPostHead,
	float MildWeight, uint32 Seed)
{
	// The cornice: each edge vertex grows a ring across the edge, the first point the edge vertex itself so
	// the slab's top rounds into it.
	const bool bMildBreakup = MildWeight > 0.0f;
	TMap<int32, int32> Rings; // edge vertex -> index of its ring's second point
	auto Ring = [&](int32 Vertex)
	{
		if (const int32* Found = Rings.Find(Vertex)) { return *Found; }
		const FVector2f Out = Outward.FindRef(Vertex).GetSafeNormal();
		if (bNarrow)
		{
			const float Inset = FMath::Min(0.35f * Field.Cell, Mesh.Depths[Vertex] * 0.6f);
			Mesh.Positions[Vertex] -= FVector3f(Out.X * Inset, Out.Y * Inset, 0);
		}
		if (bPostHead)
		{
			// The edge takes its depth from the node inside it: carry the cap's fall on to the rim.
			Mesh.Depths[Vertex] *= 0.4f;
			Mesh.Positions[Vertex].Z -= 1.5f * Mesh.Depths[Vertex];
		}
		const FVector3f Top = Mesh.Positions[Vertex];
		// Clear the projecting tile ends of the Sho tiers. Keep the top thin,
		// and spend the extra snow on the turned lip visible from the street.
		// On any roof, tuck an edge abutting a rising wall, gable, chimney or upper
		// tier flush against it so the cornice cannot protrude through the wall (#8228).
		float Lip = 0.0f;
		bool bUnderTier = false;
		if (!bNarrow)
		{
			const FVector2f Across = (FVector2f(Top.X, Top.Y) - Field.Origin) / Field.Cell + Out * (Step * 0.5f + 1.0f);
			const int32 X = FMath::FloorToInt32(Across.X);
			const int32 Y = FMath::FloorToInt32(Across.Y);
			const float WallRise = Field.bSweptEaves ? 50.0f : 15.0f;
			bUnderTier = Field.Contains(X, Y) && Field.Top[Field.Index(X, Y)] > Top.Z + WallRise;
			if (Field.bSweptEaves)
			{
				Lip = FMath::Min(Mesh.Depths[Vertex], 12.0f);
			}
		}
		if (StoneEdges.Contains(Vertex) && !bNarrow && !bUnderTier)
		{
			// Run out on to the stone. A cornice here would hang under an arch or a lip as a loose sheet.
			const FVector2f Beyond = (FVector2f(Top.X, Top.Y) - Field.Origin) / Field.Cell + Out * Step;
			// The corner where the edge meets a joint faces both ways: it runs out like the rest of the edge.
			const bool bCorner = FMath::Min(FMath::Abs(Out.X), FMath::Abs(Out.Y)) > 0.25f;
			if (bCorner || !Field.IsPastJoint(FMath::FloorToInt32(Beyond.X), FMath::FloorToInt32(Beyond.Y)))
			{
				Mesh.Positions[Vertex].Z -= 0.7f * Mesh.Depths[Vertex];
				Mesh.Depths[Vertex] *= 0.3f;
				Mesh.Colors[Vertex].B = static_cast<uint8>(FMath::RoundToInt32(AcWinterRoofSnowMesh::ThinColor));
			}
			const FVector3f Edge = Mesh.Positions[Vertex];
			const uint8 EdgeThin = Mesh.Colors[Vertex].B;
			const int32 First = Mesh.Positions.Num();
			for (int32 K = 1; K < SnowRollSteps; ++K)
			{
				const int32 Skirt = Mesh.Add(Edge - FVector3f(0, 0, SnowRollDown[K] * (Mesh.Depths[Vertex] + 1.0f)), Mesh.Depths[Vertex], true);
				Mesh.Colors[Skirt].B = EdgeThin;
			}
			Mesh.Colors[Vertex].G = 255;
			Rings.Add(Vertex, First);
			return First;
		}
		const uint8 EdgeThin = Mesh.Colors[Vertex].B;
		float EaveRadius = FMath::Clamp(1.1f * Mesh.Depths[Vertex] + Lip, 5.0f, 45.0f);
		float Hang = Field.Cell + SnowRollHang * EaveRadius + 0.5f * Lip;
		if (bMildBreakup) { AcWinterSnow::MildEaveProfile(EdgeThin, MildWeight, EaveRadius, Hang); }
		const float NarrowRadius = bPostHead ? 0.0f : (Field.bSmallProp ? 4.0f : 0.9f);
		const float Radius = bUnderTier ? 0.0f : (bNarrow ? NarrowRadius : EaveRadius);
		const float Drop = Mesh.Depths[Vertex] + (bNarrow || bUnderTier ? 1.0f : (bMildBreakup ? FMath::Max(1.0f, Hang) : Hang));
		const int32 First = Mesh.Positions.Num();
		for (int32 K = 1; K < SnowRollSteps; ++K)
		{
			const int32 Skirt = Mesh.Add(Top + FVector3f(Out.X * SnowRollOut[K] * Radius, Out.Y * SnowRollOut[K] * Radius, -SnowRollDown[K] * Drop),
				Mesh.Depths[Vertex], true);
			if (bMildBreakup) { Mesh.Colors[Skirt].B = EdgeThin; }
		}
		Mesh.Colors[Vertex].G = 255;
		Rings.Add(Vertex, First);
		return First;
	};
	for (const TPair<int32, int32>& Segment : Boundary)
	{
		const int32 RingA = Ring(Segment.Key);
		const int32 RingB = Ring(Segment.Value);
		const bool bStone = StoneEdges.Contains(Segment.Key) || StoneEdges.Contains(Segment.Value);
		const bool bMildSkipIce = bMildBreakup && (Mesh.Depths[Segment.Key] < 8.0f || Mesh.Colors[Segment.Key].B > 40 || Mesh.Colors[Segment.Value].B > 40);
		if (!bNarrow && !bStone && !bMildSkipIce && Step >= 4) { SnowIcicles(Field, Mesh, RingA, RingB, Seed); }
		for (int32 K = 0; K + 1 < SnowRollSteps; ++K)
		{
			const int32 A0 = K == 0 ? Segment.Key : RingA + K - 1;
			const int32 B0 = K == 0 ? Segment.Value : RingB + K - 1;
			const int32 A1 = RingA + K;
			const int32 B1 = RingB + K;
			Mesh.Triangle(A0, A1, B0);
			Mesh.Triangle(B0, A1, B1);
		}
	}
}

// Marching squares over the surface's snow coverage, with a cornice only on raised caps.
static void SnowMeshSurface(const FSnowField& Field, const FSnowSurfaceCells& Surface, int32 Step,
	const AcWinterRoofSnowMesh::FSettings& Settings, bool bNarrow, bool bDeck, FSnowMeshBuilder& Mesh)
{
	const uint32 Seed = Settings.Seed;
	const bool bPostHead = Field.IsPostHead(Field.Surface[Surface.Cells[0]]);
	const int32 FirstVertex = Mesh.Positions.Num();
	const int32 NodeX0 = Surface.MinX / Step - 1;
	const int32 NodeY0 = Surface.MinY / Step - 1;
	const int32 NodesX = Surface.MaxX / Step + 3 - NodeX0;
	const int32 NodesY = Surface.MaxY / Step + 3 - NodeY0;
	const int32 NodeCount = NodesX * NodesY;
	TArray<float> Coverage;
	TArray<double> Height;
	TArray<double> Depth;
	TArray<double> Thin;
	TArray<double> SlopeX;
	TArray<double> SlopeY;
	TArray<double> CentreX;
	TArray<double> CentreY;
	TArray<int32> Count;
	TArray<int32> StoneCount;
	TArray<float> MinTop;
	TArray<float> MaxTop;
	CentreX.SetNumZeroed(NodeCount);
	CentreY.SetNumZeroed(NodeCount);
	Coverage.SetNumZeroed(NodeCount);
	Height.SetNumZeroed(NodeCount);
	Depth.SetNumZeroed(NodeCount);
	Thin.SetNumZeroed(NodeCount);
	SlopeX.SetNumZeroed(NodeCount);
	SlopeY.SetNumZeroed(NodeCount);
	Count.SetNumZeroed(NodeCount);
	StoneCount.SetNumZeroed(NodeCount);
	MinTop.Init(MAX_flt, NodeCount);
	MaxTop.Init(-MAX_flt, NodeCount);
	// A far mesh takes every other node of the near one, so it keeps the same gaps, steps and edges. A narrow top would
	// fall between those nodes, so there each one looks over all it stands for.
	const int32 Box = bNarrow ? Step : FMath::Max(1, Step / Settings.Coarseness);
	const float Share = 1.0f / (4.0f * Box * Box);
	auto AccumulateCell = [&](int32 Node, int32 Cell)
	{
		const int32 X = Cell % Field.NX;
		const int32 Y = Cell / Field.NX;
		// A floor that meets its roof's eave (#8156) smooths up the pitch at the join. The film keeps to the tread.
		const bool bTread = !bDeck ||
			FMath::Square(Field.GradientX[Cell]) + FMath::Square(Field.GradientY[Cell]) <= FMath::Square(0.52f);
		Coverage[Node] += Share;
		// A traffic film follows the tread itself. The roof's smoothing
		// raises each cell onto the uphill shingle lip, lifting ramp ends.
		Height[Node] += bDeck ? Field.Top[Cell] + 1.25f : Field.Smooth[Cell] + Field.Depth[Cell];
		Depth[Node] += Field.Depth[Cell];
		Thin[Node] += Field.Thin[Cell];
		SlopeX[Node] += bTread ? Field.GradientX[Cell] : 0.0f;
		SlopeY[Node] += bTread ? Field.GradientY[Cell] : 0.0f;
		CentreX[Node] += Field.Origin.X + (X + 0.5f) * Field.Cell;
		CentreY[Node] += Field.Origin.Y + (Y + 0.5f) * Field.Cell;
		++Count[Node];
		StoneCount[Node] += Field.IsStone(Cell) ? 1 : 0;
		MinTop[Node] = FMath::Min(MinTop[Node], Field.Top[Cell]);
		MaxTop[Node] = FMath::Max(MaxTop[Node], Field.Top[Cell]);
	};
	for (const int32 Cell : Surface.Cells)
	{
		const int32 X = Cell % Field.NX;
		const int32 Y = Cell / Field.NX;
		// A node's box is the 2 Box square of cells centred on its corner: up close each cell falls in four.
		for (int32 NY = Y / Step; NY <= Y / Step + 1; ++NY)
		{
			for (int32 NX = X / Step; NX <= X / Step + 1; ++NX)
			{
				if (FMath::Abs(X + 0.5f - NX * Step) > Box || FMath::Abs(Y + 0.5f - NY * Step) > Box) { continue; }
				AccumulateCell((NY - NodeY0) * NodesX + (NX - NodeX0), Cell);
			}
		}
	}
	const bool bSplitTiers = Settings.Coarseness > 1;
	AcWinterSnow::FSnowSurfaceMask SurfaceMask;
	if (bSplitTiers)
	{
		SurfaceMask.Build(Field, Surface);
		// A node whose box straddles a bare gable strip or vertical step must not sum two separate roof tiers
		// into a phantom covered node floating halfway down the wall (#9918). Do not skip fully occupied boxes:
		// two directly adjoining tiers with no bare strip still fill every cell across the cliff.
		TArray<int32, TInlineAllocator<64>> KeptCells;
		for (int32 Node = 0; Node < NodeCount; ++Node)
		{
			if (Count[Node] == 0 || MaxTop[Node] - MinTop[Node] <= AcWinterSnow::TierStepMinCm) { continue; }
			const int32 NodeCX = (Node % NodesX + NodeX0) * Step;
			const int32 NodeCY = (Node / NodesX + NodeY0) * Step;
			if (!SurfaceMask.FindMainComponent(Field, NodeCX, NodeCY, Box, KeptCells)) { continue; }
			Coverage[Node] = 0.0f;
			Height[Node] = 0.0;
			Depth[Node] = 0.0;
			Thin[Node] = 0.0;
			SlopeX[Node] = 0.0;
			SlopeY[Node] = 0.0;
			CentreX[Node] = 0.0;
			CentreY[Node] = 0.0;
			Count[Node] = 0;
			StoneCount[Node] = 0;
			for (const int32 Kept : KeptCells) { AccumulateCell(Node, Kept); }
		}
	}
	const float NodeCm = Step * Field.Cell;
	auto NodePosition = [&](int32 Node)
	{
		return Field.Origin + FVector2f((Node % NodesX + NodeX0) * NodeCm, (Node / NodesX + NodeY0) * NodeCm);
	};
	// The node's covered cells average to their own centre, which near an edge lies inside of the node.
	auto NodeHeight = [&](int32 Node, const FVector2f& At)
	{
		const double Inverse = 1.0 / Count[Node];
		const double OffsetX = At.X - CentreX[Node] * Inverse;
		const double OffsetY = At.Y - CentreY[Node] * Inverse;
		return static_cast<float>((Height[Node] + SlopeX[Node] * OffsetX + SlopeY[Node] * OffsetY) * Inverse);
	};
	const bool bFineRoof = Settings.Coarseness == 1 && Settings.bBuilding && !bNarrow;
	if (!bDeck && (Settings.Coarseness > 1 || bFineRoof))
	{
		AcWinterSnow::LiftOverRidges(Field, Surface, Step, FIntRect(NodeX0, NodeY0, NodeX0 + NodesX, NodeY0 + NodesY),
			Coverage, SnowIso, bFineRoof,
			[&](int32 Node) { return NodeHeight(Node, NodePosition(Node)); },
			[&](int32 Node, float Lift)
			{
				// The proxy has no raised trim, so a full ridge lift can bury a vent rim.
				// Allow only a light fill above the original skin on that close grid.
				constexpr float ShellLiftLimitCm = 0.75f;
				const float Rise = bFineRoof && Settings.bShellOnly ? FMath::Min(Lift, ShellLiftLimitCm) : Lift;
				Height[Node] += static_cast<double>(Rise) * Count[Node];
			});
	}
	const float MaxEdgeRiseCm = 2.4f * NodeCm + 30.0f;
	auto EdgeReach = [&](int32 FromNode, int32 ToNode, bool& bOutConnected)
	{
		const int32 FromX = (FromNode % NodesX + NodeX0) * Step;
		const int32 FromY = (FromNode / NodesX + NodeY0) * Step;
		const int32 ToX = (ToNode % NodesX + NodeX0) * Step;
		const int32 ToY = (ToNode / NodesX + NodeY0) * Step;
		return SurfaceMask.EdgeReach(Field, FromX, FromY, ToX, ToY, Step,
			NodeHeight(FromNode, NodePosition(FromNode)), NodeHeight(ToNode, NodePosition(ToNode)), bOutConnected);
	};
	TArray<int32> Corners;
	Corners.Init(INDEX_NONE, NodeCount);
	TMap<uint64, int32> Edges;
	TMap<int32, FVector2f> Outward;
	TArray<TPair<int32, int32>> Boundary;
	// Stone and a roof that meets it at one height are one surface. Only a node with nothing but stone in its box
	// breaks up or runs out: its box holds every triangle it touches, so none of that reaches the roof.
	TSet<int32> StoneEdges;
	auto IsStoneNode = [&](int32 Node) { return StoneCount[Node] == Count[Node]; };
	auto SetThin = [&Mesh](int32 Vertex, float Value)
	{
		Mesh.Colors[Vertex].B = static_cast<uint8>(FMath::RoundToInt32(FMath::Clamp(Value, 0.0f, 1.0f) * AcWinterRoofSnowMesh::ThinColor));
	};
	const bool bMildBreakup = AcWinterSnow::MildBreakupWeight(Settings) > 0.0f;
	if (bMildBreakup && !bNarrow && !bDeck && Step >= 3)
	{
		AcWinterSnow::FillMildNotches(NodesX, NodesY, SnowIso, Count, Coverage);
	}
	auto Corner = [&](int32 Node)
	{
		if (Corners[Node] == INDEX_NONE)
		{
			const FVector2f At = NodePosition(Node);
			const float NodeDepth = static_cast<float>(Depth[Node] / Count[Node]);
			Corners[Node] = Mesh.Add(FVector3f(At.X, At.Y, NodeHeight(Node, At)), NodeDepth, false);
			const float NodeThin = static_cast<float>(Thin[Node] / Count[Node]);
			if (IsStoneNode(Node) || (bMildBreakup && NodeThin > 0.0f)) { SetThin(Corners[Node], NodeThin); }
		}
		return Corners[Node];
	};
	auto EdgeAt = [&](int32 In, int32 Out, float T)
	{
		// Directed key: normal edges always pass the covered node first, while a cliff split creates one
		// boundary vertex per side so neither tier shares the other's height.
		const uint64 Key = (static_cast<uint64>(static_cast<uint32>(In)) << 32) | static_cast<uint32>(Out);
		if (const int32* Found = Edges.Find(Key)) { return *Found; }
		const FVector2f At = FMath::Lerp(NodePosition(In), NodePosition(Out), T);
		const float NodeDepth = static_cast<float>(Depth[In] / Count[In]);
		const int32 Vertex = Mesh.Add(FVector3f(At.X, At.Y, NodeHeight(In, At)), NodeDepth, false);
		const float NodeThin = static_cast<float>(Thin[In] / Count[In]);
		if (IsStoneNode(In)) { SetThin(Vertex, NodeThin); StoneEdges.Add(Vertex); }
		else if (bMildBreakup && NodeThin > 0.0f) { SetThin(Vertex, NodeThin); }
		Edges.Add(Key, Vertex);
		return Vertex;
	};
	auto Edge = [&](int32 In, int32 Out)
	{
		const float T = FMath::Clamp((Coverage[In] - SnowIso) / FMath::Max(Coverage[In] - Coverage[Out], 1.0e-4f), 0.0f, 1.0f);
		return EdgeAt(In, Out, T);
	};
	auto SplitEdge = [&](int32 In, int32 Out)
	{
		bool bUnused = false;
		const int32 Reached = EdgeReach(In, Out, bUnused);
		const float T = Reached >= Step ? 0.5f : FMath::Clamp(Reached / static_cast<float>(Step), 0.05f, 0.95f);
		return EdgeAt(In, Out, T);
	};
	TArray<FSnowPolygonPoint, TInlineAllocator<8>> Polygon;
	auto Emit = [&]()
	{
		for (int32 Index = 1; Index + 1 < Polygon.Num(); ++Index)
		{
			Mesh.Triangle(Polygon[0].Vertex, Polygon[Index].Vertex, Polygon[Index + 1].Vertex);
		}
		for (int32 Index = 0; Index < Polygon.Num(); ++Index)
		{
			const FSnowPolygonPoint& From = Polygon[Index];
			const FSnowPolygonPoint& To = Polygon[(Index + 1) % Polygon.Num()];
			if (From.bEdge && To.bEdge && From.Vertex != To.Vertex)
			{
				// The polygon runs counter-clockwise from above, so the snow lies to the left of this edge.
				Boundary.Emplace(From.Vertex, To.Vertex);
				const FVector3f Along = Mesh.Positions[To.Vertex] - Mesh.Positions[From.Vertex];
				const FVector2f Out = FVector2f(Along.Y, -Along.X).GetSafeNormal();
				Outward.FindOrAdd(From.Vertex, FVector2f::ZeroVector) += Out;
				Outward.FindOrAdd(To.Vertex, FVector2f::ZeroVector) += Out;
			}
		}
	};
	for (int32 Y = 0; Y + 1 < NodesY; ++Y)
	{
		for (int32 X = 0; X + 1 < NodesX; ++X)
		{
			const int32 Nodes[4] = {Y * NodesX + X, Y * NodesX + X + 1, (Y + 1) * NodesX + X + 1, (Y + 1) * NodesX + X};
			bool bIn[4];
			int32 Inside = 0;
			for (int32 K = 0; K < 4; ++K)
			{
				bIn[K] = Coverage[Nodes[K]] >= SnowIso;
				Inside += bIn[K] ? 1 : 0;
			}
			if (Inside == 0) { continue; }
			if (bSplitTiers)
			{
				bool bEdgeConnected[4] = {false, false, false, false};
				bool bHasSplitEdge = false;
				for (int32 K = 0; K < 4; ++K)
				{
					const int32 Next = (K + 1) % 4;
					if (bIn[K] && bIn[Next])
					{
						EdgeReach(Nodes[K], Nodes[Next], bEdgeConnected[K]);
						bHasSplitEdge |= !bEdgeConnected[K];
					}
				}
				if (bHasSplitEdge)
				{
					int32 Component[4];
					AcWinterSnow::PartitionQuadCorners(bIn, bEdgeConnected, Component);
					for (int32 Comp = 0; Comp < 4; ++Comp)
					{
						bool bPartIn[4] = {false, false, false, false};
						int32 PartCount = 0;
						for (int32 K = 0; K < 4; ++K)
						{
							if (Component[K] == Comp) { bPartIn[K] = true; ++PartCount; }
						}
						if (PartCount == 0) { continue; }
						Polygon.Reset();
						for (int32 K = 0; K < 4; ++K)
						{
							const int32 Next = (K + 1) % 4;
							if (bPartIn[K]) { Polygon.Add({Corner(Nodes[K]), false}); }
							if (bPartIn[K] != bPartIn[Next])
							{
								const int32 InNode = bPartIn[K] ? Nodes[K] : Nodes[Next];
								const int32 OutNode = bPartIn[K] ? Nodes[Next] : Nodes[K];
								const bool bSplit = bIn[K] && bIn[Next];
								Polygon.Add({bSplit ? SplitEdge(InNode, OutNode) : Edge(InNode, OutNode), true});
							}
						}
						Emit();
					}
					continue;
				}
			}
			const bool bSaddle = Inside == 2 && bIn[0] == bIn[2];
			const float Centre = 0.25f * (Coverage[Nodes[0]] + Coverage[Nodes[1]] + Coverage[Nodes[2]] + Coverage[Nodes[3]]);
			bool bSaddleStep = false;
			if (bSplitTiers && bSaddle && Centre >= SnowIso)
			{
				const int32 A = bIn[0] ? Nodes[0] : Nodes[1];
				const int32 B = bIn[0] ? Nodes[2] : Nodes[3];
				bSaddleStep = FMath::Abs(NodeHeight(A, NodePosition(A)) - NodeHeight(B, NodePosition(B))) > MaxEdgeRiseCm;
			}
			if (bSaddle && (Centre < SnowIso || bSaddleStep))
			{
				// Two separate corners: a triangle each.
				for (int32 K = 0; K < 4; ++K)
				{
					if (!bIn[K]) { continue; }
					const int32 Previous = (K + 3) % 4;
					const int32 Next = (K + 1) % 4;
					Polygon.Reset();
					Polygon.Add({Edge(Nodes[K], Nodes[Previous]), true});
					Polygon.Add({Corner(Nodes[K]), false});
					Polygon.Add({Edge(Nodes[K], Nodes[Next]), true});
					Emit();
				}
				continue;
			}
			Polygon.Reset();
			for (int32 K = 0; K < 4; ++K)
			{
				const int32 Next = (K + 1) % 4;
				if (bIn[K]) { Polygon.Add({Corner(Nodes[K]), false}); }
				if (bIn[K] != bIn[Next])
				{
					Polygon.Add({bIn[K] ? Edge(Nodes[K], Nodes[Next]) : Edge(Nodes[Next], Nodes[K]), true});
				}
			}
			Emit();
		}
	}
	if (bDeck)
	{
		SnowApplyDeckWear(Field, Surface, Settings, FirstVertex, Mesh);
		return; // A film on the paving, with no overhang, side walls or icicles.
	}
	const float MildWeight = AcWinterSnow::MildBreakupWeight(Settings);
	if (bMildBreakup && !bNarrow && !bPostHead && !Boundary.IsEmpty())
	{
		AcWinterSnow::SmoothMildBoundary(Field, Mesh.Positions, Mesh.Colors, Boundary, Outward, StoneEdges, Step, MildWeight);
	}
	SnowExtrudeCornice(Field, Mesh, Boundary, Outward, StoneEdges, Step, bNarrow, bPostHead, MildWeight, Seed);
}

// Whether the building has stone faces that lean like a steep roof, more than a few chamfered corners.
static bool HasLeaningStone(TConstArrayView<AcWinterRoofSnowMesh::FTriangle> Triangles, const AcWinterRoofSnowMesh::FSettings& Settings)
{
	constexpr float LeastAreaCm2 = 20000.0f;
	float Leaning = 0.0f;
	for (const AcWinterRoofSnowMesh::FTriangle& Triangle : Triangles)
	{
		if (!Triangle.bStone) { continue; }
		const FVector3f Face = FVector3f::CrossProduct(Triangle.B - Triangle.A, Triangle.C - Triangle.A);
		const float Size = Face.Size();
		const float NormalZ = FMath::Abs(Face.Z);
		if (NormalZ < Settings.BareSlope * Size || NormalZ >= Settings.StoneBareSlope * Size) { continue; }
		Leaning += 0.5f * Size;
		if (Leaning >= LeastAreaCm2) { return true; }
	}
	return false;
}

bool AcWinterRoofSnowMesh::Build(TConstArrayView<FTriangle> Triangles, const FSettings& Settings,
	FProcMeshSection& OutSection, FStats* OutStats)
{
	OutSection.Reset();
	if (Triangles.IsEmpty() || Settings.Affinity <= 0.0f || Settings.MeshStep < 1 || Settings.Coarseness < 1) { return false; }
	FBox2f Bounds(ForceInit);
	float Top = AcWinterSnow::NoSurface;
	for (const FTriangle& Triangle : Triangles)
	{
		Bounds += FVector2f(Triangle.A.X, Triangle.A.Y);
		Bounds += FVector2f(Triangle.B.X, Triangle.B.Y);
		Bounds += FVector2f(Triangle.C.X, Triangle.C.Y);
		Top = FMath::Max(Top, FMath::Max3(Triangle.A.Z, Triangle.B.Z, Triangle.C.Z));
	}
	const FVector2f Size = Bounds.GetSize();
	FSnowField Field;
	Field.bSmallProp = FMath::Max(Size.X, Size.Y) < 300.0f;
	Field.bSweptEaves = Settings.bSweptEaves;
	Field.DripSites = Settings.DripSites.Left(MaxDripStrips);
	// Long walls and halls are built from sections on the 24 m terrain grid, each centred on its own origin.
	constexpr float SectionHalfCm = 1200.0f;
	auto Joint = [](float Bound) { return FMath::Abs(FMath::Abs(Bound) - SectionHalfCm) < 5.0f ? Bound : MAX_flt; };
	Field.Joints = FBox2f(FVector2f(-FMath::Abs(Joint(Bounds.Min.X)), -FMath::Abs(Joint(Bounds.Min.Y))),
		FVector2f(Joint(Bounds.Max.X), Joint(Bounds.Max.Y)));
	Field.Cell = FMath::Max(Settings.CellCm, FMath::Sqrt(Size.X * Size.Y / FMath::Max(Settings.MaxCells, 1)));
	// Margin enough for the node grid's outside ring.
	const float Margin = Field.Cell * (Settings.MeshStep * Settings.Coarseness * 2 + 2);
	Field.Origin = Bounds.Min - FVector2f(Margin);
	Field.NX = FMath::CeilToInt32((Size.X + 2.0f * Margin) / Field.Cell);
	Field.NY = FMath::CeilToInt32((Size.Y + 2.0f * Margin) / Field.Cell);
	const int32 Cells = Field.NX * Field.NY;
	if (Cells <= 0 || Cells > Settings.MaxCells * 2) { return false; }
	Field.Top.Init(AcWinterSnow::NoSurface, Cells);
	Field.Takes.Init(0, Cells);
	Field.StoneSlope.Init(0.0f, Cells);
	Field.Thin.Init(0.0f, Cells);
	Field.CapEdge.Init(0.24f, Cells);
	Field.CapAmount.Init(1.0f, Cells);
	Field.CapSlope.Init(FVector2f(0.20f, 0.48f), Cells);
	const bool bLeaningStone = HasLeaningStone(Triangles, Settings);
	Field.Surface.Init(INDEX_NONE, Cells);
	for (const FTriangle& Triangle : Triangles)
	{
		const bool bStone = bLeaningStone && Triangle.bStone;
		SnowRasterize(Field, Triangle, bStone ? Settings.StoneBareSlope : Settings.BareSlope, bStone);
	}
	const int32 SurfaceCount = SnowLabelSurfaces(Field);
	SnowMeasureWidths(Field, SurfaceCount);
	// The slab rests on the courses' upper lips, not their mean, so no course edge pokes through a thin slab.
	// Stay within StepMax so a riser cliff inside a connected surface never lifts a lower tread onto the next.
	const float StepMax = AcWinterSnow::StepMaxCm(Field.Cell);
	TArray<float>& Lips = Field.Lips;
	Lips = Field.Top;
	for (int32 Y = 0; Y < Field.NY; ++Y)
	{
		for (int32 X = 0; X < Field.NX; ++X)
		{
			const int32 Index = Field.Index(X, Y);
			if (Field.Top[Index] == AcWinterSnow::NoSurface) { continue; }
			for (int32 DY = -1; DY <= 1; ++DY)
			{
				for (int32 DX = -1; DX <= 1; ++DX)
				{
					if (!Field.Contains(X + DX, Y + DY)) { continue; }
					const int32 Other = Field.Index(X + DX, Y + DY);
					if (Field.Surface[Other] == Field.Surface[Index] &&
						FMath::Abs(Field.Top[Other] - Field.Top[Index]) <= StepMax)
					{
						Lips[Index] = FMath::Max(Lips[Index], Field.Top[Other]);
					}
				}
			}
		}
	}
	SnowAverageOnSurface(Field, Lips, 2, [&Field](int32 Index) { return Field.Top[Index] != AcWinterSnow::NoSurface; }, Field.Smooth);
	AcWinterSnow::MarkBorders(Field, Settings.Borders);
	Field.GradientX.Init(0.0f, Cells);
	Field.GradientY.Init(0.0f, Cells);
	TArray<float> Raw;
	Raw.Init(0.0f, Cells);
	for (int32 Y = 0; Y < Field.NY; ++Y)
	{
		for (int32 X = 0; X < Field.NX; ++X)
		{
			const int32 Index = Field.Index(X, Y);
			if (Field.Top[Index] == AcWinterSnow::NoSurface) { continue; }
			Field.GradientX[Index] = SnowSlope(Field, Field.Smooth, X, Y, 1, 0);
			Field.GradientY[Index] = SnowSlope(Field, Field.Smooth, X, Y, 0, 1);
		}
	}
	SnowBridgeSteepRibs(Field, Settings.BareSlope);
	for (int32 Y = 0; Y < Field.NY; ++Y)
	{
		for (int32 X = 0; X < Field.NX; ++X)
		{
			if (Field.Top[Field.Index(X, Y)] != AcWinterSnow::NoSurface) { Raw[Field.Index(X, Y)] = SnowCellDepth(Field, X, Y, Settings); }
		}
	}
	AcWinterSnow::PruneMildSlivers(Field, Raw, Settings);
	// Soften the depth across each surface so the buildup and scour drift rather than step.
	TArray<float> Softer;
	auto HasSnow = [&Raw](int32 Index) { return Raw[Index] > 0.0f; };
	SnowAverageOnSurface(Field, Raw, 2, HasSnow, Softer);
	SnowAverageOnSurface(Field, Softer, 2, HasSnow, Field.Depth);
	const float MildWeight = AcWinterSnow::MildBreakupWeight(Settings);
	AcWinterSnow::ApplyMildThinAndSink(Field, Raw, Settings);
	TMap<int32, FSnowSurfaceCells> Surfaces;
	int32 SnowCells = 0;
	for (int32 Index = 0; Index < Cells; ++Index)
	{
		if (Raw[Index] <= 0.0f) { continue; }
		const bool bNarrow = Field.IsNarrow(Field.Surface[Index]);
		if (bNarrow)
		{
			if (Field.Depth[Index] < 2.2f * Settings.Affinity) { continue; }
		}
		else
		{
			// A thin patch on a pitch has no free edge. Lower the continuous skin
			// between courses so the shingle lips reveal it naturally. Cutting a hole
			// here would roll a second cornice around the rim of every scoured patch.
			const float Slope = FMath::Sqrt(FMath::Square(Field.GradientX[Index]) + FMath::Square(Field.GradientY[Index]));
			const float Pitch = FMath::SmoothStep(0.8f, 1.4f, Slope);
			const float Thin = 1.0f - FMath::SmoothStep(Settings.MinThicknessCm, 14.0f, Field.Depth[Index]);
			if (Pitch * Thin > 0.0f && Settings.Variation > 0.0f && MildWeight <= 0.0f)
			{
				// Look up and down the pitch for an eave or the opposite face of a ridge.
				// Scour isolated pockets there. Sinking a whole hollow exposes every course
				// in parallel even though the depth varies from one shingle to the next.
				const int32 X = Index % Field.NX;
				const int32 Y = Index / Field.NX;
				const float Reach = 85.0f / (Field.Cell * Slope);
				const int32 DX = FMath::RoundToInt32(Reach * Field.GradientX[Index]);
				const int32 DY = FMath::RoundToInt32(Reach * Field.GradientY[Index]);
				auto IsExposed = [&](int32 PX, int32 PY)
				{
					if (!Field.Contains(PX, PY)) { return true; }
					const int32 Other = Field.Index(PX, PY);
					return Field.Surface[Other] != Field.Surface[Index] ||
						Field.GradientX[Index] * Field.GradientX[Other] + Field.GradientY[Index] * Field.GradientY[Other] < 0.0f;
				};
				const bool bExposed = IsExposed(X + DX, Y + DY) || IsExposed(X - DX, Y - DY);
				const FVector2f At = Field.Origin + FVector2f(X, Y) * Field.Cell;
				const float Patch = 0.65f * SnowValueNoise(At.X / 82.0f, At.Y / 82.0f, Settings.Seed + 17) +
					0.35f * SnowValueNoise(At.X / 29.0f, At.Y / 29.0f, Settings.Seed + 23);
				const float Start = bExposed ? 0.34f : 0.56f;
				const float Pocket = FMath::SmoothStep(Start, Start + 0.32f, Patch);
				Field.Smooth[Index] -= Pitch * Thin * Pocket * (Field.Cell * Slope + 5.0f);
			}
		}
		AcWinterSnow::AddCell(Field, Index, Surfaces.FindOrAdd(Field.Surface[Index]));
		++SnowCells;
	}
	FSnowMeshBuilder Mesh;
	Mesh.DripEdges.SetNum(Field.DripSites.Num());
	int32 Meshed = 0;
	bool bThinTopsOnly = true;
	bool bPole = false;
	float EdgeGap = 0.0f;
	int32 EdgeCells = 0;
	// A banner's arm or a street lamp: slender, reaching out to one side, and well overhead.
	const float ShortSide = FMath::Min(Size.X, Size.Y);
	const float LongSide = FMath::Max(Size.X, Size.Y);
	const bool bPoleShaped = Settings.bFinishWearsSnow && ShortSide <= 75.0f && LongSide >= 1.5f * ShortSide && LongSide <= 400.0f && Top >= 140.0f;
	for (TPair<int32, FSnowSurfaceCells>& Pair : Surfaces)
	{
		// A beam, a wall top or a small hood keeps its shape on a finer grid.
		FSnowSurfaceCells& Surface = Pair.Value;
		const float HalfWidth = Field.HalfWidth[Pair.Key];
		// Small isolated bits of wall trim make a beaded fringe. Keep continuous rails and broad post tops.
		const int32 Span = FMath::Max(Surface.MaxX - Surface.MinX, Surface.MaxY - Surface.MinY) + 1;
		if (Surfaces.Num() > 1 && Span < 8 && Surface.Cells.Num() < 36) { continue; }
		if (MildWeight > 0.0f && Surfaces.Num() > 1 && Surface.Cells.Num() < 220) { continue; }
		const bool bNarrow = Field.IsNarrow(Pair.Key);
		if (!bNarrow && AcWinterSnow::IsSteppedFlight(Field, Surface, Pair.Key)) { continue; }
		const bool bPostHead = Field.IsPostHead(Pair.Key);
		// A ledge's ragged edge takes up more of it than a cornice does. A roof that stone runs into keeps its own grid.
		const bool bAllStone = Algo::AllOf(Surface.Cells, [&Field](int32 Cell) { return Field.IsStone(Cell); });
		const float Fineness = bAllStone ? 0.22f : 0.65f;
		int32 Step = FMath::Clamp(FMath::FloorToInt32(HalfWidth * Fineness), 1, Settings.MeshStep);
		if (MildWeight > 0.0f && Settings.Affinity < 0.42f && Settings.Coarseness == 1 && !bNarrow) { Step = FMath::Min(Step, 3); }
		if (Settings.Coarseness > 1)
		{
			// A top that carries snow up close must not lose it from afar.
			const int32 Coarsest = FMath::FloorToInt32(FMath::Sqrt(0.5f * Surface.Cells.Num()));
			Step = FMath::Max(Step, FMath::Min(FMath::FloorToInt32(FMath::Min<float>(HalfWidth * Fineness, Settings.MeshStep) * Settings.Coarseness), Coarsest));
		}
		// Too small for any node's box to be half covered: a rail top or a sill.
		if (Surface.Cells.Num() < 2 * Step * Step) { continue; }
		if (Field.WidthCm(Pair.Key) > AcWinterSnow::ThinTopCm)
		{
			bThinTopsOnly = false;
		}
		else
		{
			bPole |= !bPostHead;
			EdgeGap += SnowEdgeGap(Field, Surface, Pair.Key, EdgeCells);
		}
		if (bPostHead)
		{
			Step = 1;
			// A lone post's head is four of the usual cells across: too few to round off.
			if (!Field.IsFine() && FMath::Max(Size.X, Size.Y) <= 2.0f * AcWinterSnow::ThinTopCm && 2 * Surface.Cells.Num() > SnowCells)
			{
				FSettings Finer = Settings;
				Finer.CellCm = AcWinterSnow::FineCellCm;
				if (Build(Triangles, Finer, OutSection, OutStats)) { return true; }
			}
			SnowRoundCap(Field, Surface);
			if (Surface.Cells.IsEmpty()) { continue; }
		}
		const bool bDeck = !bNarrow && AcWinterSnow::IsWalkableDeck(Field, Surface, Pair.Key, Settings);
		// Keep short landings square at the joints without subdividing large spans.
		auto DeckStep = [&Field, &Settings, Step](const FSnowSurfaceCells& Deck)
		{
			const int32 DeckSpan = FMath::Max(Deck.MaxX - Deck.MinX, Deck.MaxY - Deck.MinY) + 1;
			return DeckSpan * Field.Cell < 350.0f ? FMath::Min(3 * Settings.Coarseness, Step) : Step;
		};
		if (!bNarrow && !bDeck && Field.bHasBorders)
		{
			TArray<FSnowSurfaceCells> Floors;
			FSnowSurfaceCells Rest;
			AcWinterSnow::SplitRailedFloors(Field, Surface, Pair.Key, Settings, Floors, Rest);
			if (!Floors.IsEmpty())
			{
				for (const FSnowSurfaceCells& Floor : Floors)
				{
					SnowMeshSurface(Field, Floor, DeckStep(Floor), Settings, false, true, Mesh);
					++Meshed;
				}
				if (Rest.Cells.Num() >= 2 * Step * Step)
				{
					SnowMeshSurface(Field, Rest, Step, Settings, false, false, Mesh);
				}
				continue;
			}
		}
		SnowMeshSurface(Field, Surface, bDeck ? DeckStep(Surface) : Step, Settings, bNarrow, bDeck, Mesh);
		++Meshed;
	}
	// A banner post or a street lamp has no top to carry a slab. Its material's own snow whitens it.
	if (bPoleShaped && bThinTopsOnly && bPole && EdgeGap > 2.2f * EdgeCells)
	{
		return false;
	}
	int32 Strips = 0;
	for (const FDripEdge& Edge : Mesh.DripEdges)
	{
		if (Edge.Start == INDEX_NONE) { continue; }
		SnowDripStrip(Mesh, Edge.Start, Edge.End, Settings.Seed, Edge.Scale);
		if (++Strips == MaxDripStrips) { break; }
	}
	if (OutStats)
	{
		OutStats->Cells = Cells;
		OutStats->SnowCells = SnowCells;
		OutStats->Surfaces = Meshed;
		OutStats->Triangles = Mesh.Triangles.Num() / 3;
	}
	if (Mesh.Triangles.IsEmpty()) { return false; }
	TArray<FVector3f> Normals;
	Normals.Init(FVector3f::ZeroVector, Mesh.Positions.Num());
	for (int32 Index = 0; Index + 2 < Mesh.Triangles.Num(); Index += 3)
	{
		const int32 A = Mesh.Triangles[Index];
		const int32 B = Mesh.Triangles[Index + 1];
		const int32 C = Mesh.Triangles[Index + 2];
		const FVector3f Face = FVector3f::CrossProduct(Mesh.Positions[B] - Mesh.Positions[A], Mesh.Positions[C] - Mesh.Positions[A]);
		Normals[A] += Face;
		Normals[B] += Face;
		Normals[C] += Face;
	}
	OutSection.ProcVertexBuffer.Reserve(Mesh.Positions.Num());
	for (int32 Index = 0; Index < Mesh.Positions.Num(); ++Index)
	{
		FProcMeshVertex Vertex;
		FVector3f Normal = Normals[Index].GetSafeNormal(UE_SMALL_NUMBER, FVector3f::UpVector);
		AcWinterSnow::ApplyMildVertexNormalRelief(Field, Settings, Mesh.Positions[Index], Mesh.Colors[Index], Normal);
		const FVector3f Across = FMath::Abs(Normal.X) < 0.9f ? FVector3f::ForwardVector : FVector3f::RightVector;
		Vertex.Position = FVector(Mesh.Positions[Index]);
		Vertex.Normal = FVector(Normal);
		Vertex.Tangent = FProcMeshTangent(FVector((Across - Normal * FVector3f::DotProduct(Normal, Across)).GetSafeNormal()), false);
		Vertex.Color = Mesh.Colors[Index];
		if (Settings.bStretchedHide && Vertex.Color.A == 255)
		{
			// The slab master uses A >= 0.5 for roof and A as the specular
			// facet weight. Subdue resolved grid glints on these low shelters.
			Vertex.Color.A = 140;
		}
		Vertex.UV0 = FVector2D(Mesh.Positions[Index].X / 100.0f, Mesh.Positions[Index].Y / 100.0f);
		OutSection.ProcVertexBuffer.Add(Vertex);
		OutSection.SectionLocalBox += Vertex.Position;
	}
	// The engine draws a triangle's front where cross(B - A, C - A) faces away (as its own box mesh is wound).
	OutSection.ProcIndexBuffer.Reserve(Mesh.Triangles.Num());
	for (int32 Index = 0; Index + 2 < Mesh.Triangles.Num(); Index += 3)
	{
		OutSection.ProcIndexBuffer.Append({static_cast<uint32>(Mesh.Triangles[Index]), static_cast<uint32>(Mesh.Triangles[Index + 2]),
			static_cast<uint32>(Mesh.Triangles[Index + 1])});
	}
	return true;
}
