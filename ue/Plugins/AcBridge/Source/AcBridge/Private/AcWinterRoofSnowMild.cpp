#include "AcWinterRoofSnowMild.h"

#include "Materials/MaterialInterface.h"
#include "Math/UnrealMathUtility.h"

// Mirrors PATCH_HLSL in ue/Tools/winter_cap_graph.py without the shader's screen-space far-range
// anti-aliasing fade (smoothstep(0.25, 0.8, Footprint * Scale)), which is 0.0 throughout the 0..100 m
// near band where the painted cap shows through mild slab gaps and < 0.017 on pitched roofs at 130 m.
float AcWinterRoofSnowMesh::SampleWinterCapPatches(double WorldXCm, double WorldYCm)
{
	const double QX = WorldXCm * 0.01;
	const double QY = WorldYCm * 0.01;
	float Patches = 0.0f;
	float Weight = 0.65f;
	double Scale = 0.55;
	for (int32 Octave = 0; Octave < 2; ++Octave)
	{
		const double PX = QX * Scale + Octave * 17.31;
		const double PY = QY * Scale + Octave * 17.31;
		const int32 IX = FMath::FloorToInt32(PX);
		const int32 IY = FMath::FloorToInt32(PY);
		float FX = static_cast<float>(PX - IX);
		float FY = static_cast<float>(PY - IY);
		FX = FX * FX * (3.0f - 2.0f * FX);
		FY = FY * FY * (3.0f - 2.0f * FY);
		float Corner[4];
		for (int32 K = 0; K < 4; ++K)
		{
			const uint32 CX = static_cast<uint32>(IX + (K & 1));
			const uint32 CY = static_cast<uint32>(IY + (K >> 1));
			uint32 H = CX * 1664525u + CY * 1013904223u;
			H ^= H >> 16;
			H *= 0x7feb352du;
			H ^= H >> 15;
			H *= 0x846ca68bu;
			H ^= H >> 16;
			Corner[K] = static_cast<float>(H & 0xffffffu) / 16777216.0f;
		}
		const float Value = FMath::Lerp(
			FMath::Lerp(Corner[0], Corner[1], FX),
			FMath::Lerp(Corner[2], Corner[3], FX),
			FY);
		Patches += Value * Weight;
		Weight = 0.35f;
		Scale = 2.1;
	}
	return Patches;
}

namespace AcWinterSnow
{
	bool ReadWinterCapParams(const UMaterialInterface& Finish, FCapProfile& OutProfile)
	{
		float Edge = 0.0f;
		float Amount = 0.0f;
		float SlopeMin = 0.0f;
		float SlopeMax = 0.0f;
		if (!Finish.GetScalarParameterValue(TEXT("WinterCapEdge"), Edge) ||
			!Finish.GetScalarParameterValue(TEXT("WinterCapAmount"), Amount) ||
			!Finish.GetScalarParameterValue(TEXT("WinterCapSlopeMin"), SlopeMin) ||
			!Finish.GetScalarParameterValue(TEXT("WinterCapSlopeMax"), SlopeMax))
		{
			return false;
		}
		OutProfile = {Edge, Amount, FVector2f(SlopeMin, SlopeMax)};
		return true;
	}

	float MildBreakupWeight(const AcWinterRoofSnowMesh::FSettings& Settings)
	{
		return Settings.bMildBreakup ? (1.0f - FMath::SmoothStep(0.45f, 0.60f, Settings.Affinity)) : 0.0f;
	}

	float ComputeMildCover(const FSnowField& Field, int32 Index, float NormalZ, float Above, float Below,
		float Facing, const FVector2f& At, const AcWinterRoofSnowMesh::FSettings& Settings, bool& bOutDropCell)
	{
		bOutDropCell = false;
		const float MildWeight = MildBreakupWeight(Settings);
		if (MildWeight <= 0.0f)
		{
			return 1.0f;
		}
		const FVector WorldPos = Settings.PlacementToWorld.TransformPosition(FVector(At.X, At.Y, Field.Top[Index]));
		const float Patches = AcWinterRoofSnowMesh::SampleWinterCapPatches(WorldPos.X, WorldPos.Y);
		const float CapEdge = Field.CapEdge[Index];
		const float CapAmount = Field.CapAmount[Index];
		const FVector2f& SlopeRange = Field.CapSlope[Index];
		const float CapSlope = FMath::SmoothStep(SlopeRange.X, SlopeRange.Y, NormalZ);
		const float Threshold = CapEdge * (1.0f - Patches);
		const float CapCover = FMath::SmoothStep(Threshold, Threshold + 0.35f, Settings.Affinity * CapSlope) * CapAmount;
		// Non-roof finishes (balcony deck/rails, fascia, bare stone/chimney) stay clear where their cap is bare.
		if (CapAmount < 0.85f && CapCover < 0.45f)
		{
			bOutDropCell = true;
			return 0.0f;
		}
		const bool bThatch = CapEdge < 0.21f;
		const bool bPaintedShingle = CapEdge > 0.26f && CapEdge < 0.30f;
		float PhysicalBias = 0.0f;
		if (CapCover > 0.10f)
		{
			const float ValleyBias = (bThatch ? 0.06f : 0.035f) * FMath::Clamp(Above / 20.0f, 0.0f, 1.0f);
			const float LeeBias = 0.02f * FMath::Clamp(-Facing / 0.6f, 0.0f, 1.0f) -
				0.02f * FMath::Clamp(Facing / 0.6f, 0.0f, 1.0f);
			const float RidgeScour = (bThatch ? -0.06f : -0.02f) * FMath::Clamp(Below / 15.0f, 0.0f, 1.0f);
			const float SteepWear = bThatch ? -0.05f * (1.0f - FMath::SmoothStep(0.45f, 0.72f, NormalZ)) : 0.0f;
			PhysicalBias = FMath::Clamp(ValleyBias + LeeBias + RidgeScour + SteepWear, bThatch ? -0.08f : -0.035f, bThatch ? 0.06f : 0.035f);
		}
		// Wide ramp: thin patch shoulders stay broken/part-transparent over the painted cap,
		// reaching solid white only in the thick middle so 130->104 m handover stays smooth.
		// Thatch holds more cover than shingle while leaving ridge/eave/steepest courses bare.
		// Painted shingle (flat roof plane) keeps the 3D slab on thick drift cores so thin course
		// snow comes cleanly from the course-catching painted cap without dithered grey fog.
		const float PatchCover = bThatch
			? FMath::SmoothStep(0.22f, 0.66f, CapCover + PhysicalBias)
			: (bPaintedShingle
				? FMath::SmoothStep(0.36f, 0.64f, CapCover + PhysicalBias)
				: FMath::SmoothStep(0.28f, 0.74f, CapCover + PhysicalBias));
		const float Cover = FMath::Lerp(1.0f, PatchCover, MildWeight);
		// Skip cells that M_WinterRoofSnow would almost completely discard (Whole < 0.09),
		// avoiding invisible masked triangles and keeping LOD0 triangle count at or below Trial 0.
		if (Cover < 0.09f)
		{
			bOutDropCell = true;
			return 0.0f;
		}
		return Cover;
	}

	void PruneMildSlivers(const FSnowField& Field, TArray<float>& Raw,
		const AcWinterRoofSnowMesh::FSettings& Settings)
	{
		if (MildBreakupWeight(Settings) <= 0.0f)
		{
			return;
		}
		const int32 Cells = Field.NX * Field.NY;
		// Fast 2-pass Chamfer (2, 3) morphological opening at ~28 cm diameter on the same surface label.
		// O(1) work per cell (~8x faster than nested disk loops on large Sho halls) with identical sliver pruning.
		const int32 ErodeThresh = FMath::Max(1, FMath::RoundToInt32(14.0f / Field.Cell)) * 2;
		const int32 DilateThresh = (FMath::Max(1, FMath::RoundToInt32(14.0f / Field.Cell)) + 1) * 2;
		const int32 Inf = 10000;
		TArray<int32> Dist;
		Dist.Init(Inf, Cells);
		for (int32 Y = 0; Y < Field.NY; ++Y)
		{
			for (int32 X = 0; X < Field.NX; ++X)
			{
				const int32 Index = Field.Index(X, Y);
				if (Raw[Index] <= 0.0f) { Dist[Index] = 0; continue; }
				const int32 Label = Field.Surface[Index];
				int32 D = (X == 0 || Y == 0 || X == Field.NX - 1 || Y == Field.NY - 1) ? 2 : Inf;
				auto StepFrom = [&](int32 NX, int32 NY, int32 Cost)
				{
					const int32 Other = Field.Index(NX, NY);
					const int32 Prev = (Raw[Other] > 0.0f && Field.Surface[Other] == Label) ? Dist[Other] : 0;
					D = FMath::Min(D, Prev + Cost);
				};
				if (X > 0) { StepFrom(X - 1, Y, 2); }
				if (Y > 0) { StepFrom(X, Y - 1, 2); }
				if (X > 0 && Y > 0) { StepFrom(X - 1, Y - 1, 3); }
				if (X + 1 < Field.NX && Y > 0) { StepFrom(X + 1, Y - 1, 3); }
				Dist[Index] = D;
			}
		}
		for (int32 Y = Field.NY - 1; Y >= 0; --Y)
		{
			for (int32 X = Field.NX - 1; X >= 0; --X)
			{
				const int32 Index = Field.Index(X, Y);
				if (Raw[Index] <= 0.0f) { continue; }
				const int32 Label = Field.Surface[Index];
				int32 D = Dist[Index];
				auto StepFrom = [&](int32 NX, int32 NY, int32 Cost)
				{
					const int32 Other = Field.Index(NX, NY);
					const int32 Prev = (Raw[Other] > 0.0f && Field.Surface[Other] == Label) ? Dist[Other] : 0;
					D = FMath::Min(D, Prev + Cost);
				};
				if (X + 1 < Field.NX) { StepFrom(X + 1, Y, 2); }
				if (Y + 1 < Field.NY) { StepFrom(X, Y + 1, 2); }
				if (X + 1 < Field.NX && Y + 1 < Field.NY) { StepFrom(X + 1, Y + 1, 3); }
				if (X > 0 && Y + 1 < Field.NY) { StepFrom(X - 1, Y + 1, 3); }
				Dist[Index] = D;
			}
		}
		TArray<int32> DilDist;
		DilDist.Init(Inf, Cells);
		for (int32 Y = 0; Y < Field.NY; ++Y)
		{
			for (int32 X = 0; X < Field.NX; ++X)
			{
				const int32 Index = Field.Index(X, Y);
				if (Raw[Index] <= 0.0f) { continue; }
				if (Dist[Index] > ErodeThresh) { DilDist[Index] = 0; continue; }
				const int32 Label = Field.Surface[Index];
				int32 D = Inf;
				auto StepFrom = [&](int32 NX, int32 NY, int32 Cost)
				{
					const int32 Other = Field.Index(NX, NY);
					if (Raw[Other] > 0.0f && Field.Surface[Other] == Label) { D = FMath::Min(D, DilDist[Other] + Cost); }
				};
				if (X > 0) { StepFrom(X - 1, Y, 2); }
				if (Y > 0) { StepFrom(X, Y - 1, 2); }
				if (X > 0 && Y > 0) { StepFrom(X - 1, Y - 1, 3); }
				if (X + 1 < Field.NX && Y > 0) { StepFrom(X + 1, Y - 1, 3); }
				DilDist[Index] = D;
			}
		}
		TArray<uint8> Kept;
		Kept.SetNumZeroed(Cells);
		for (int32 Y = Field.NY - 1; Y >= 0; --Y)
		{
			for (int32 X = Field.NX - 1; X >= 0; --X)
			{
				const int32 Index = Field.Index(X, Y);
				if (Raw[Index] <= 0.0f) { continue; }
				const int32 Label = Field.Surface[Index];
				int32 D = DilDist[Index];
				auto StepFrom = [&](int32 NX, int32 NY, int32 Cost)
				{
					const int32 Other = Field.Index(NX, NY);
					if (Raw[Other] > 0.0f && Field.Surface[Other] == Label) { D = FMath::Min(D, DilDist[Other] + Cost); }
				};
				if (X + 1 < Field.NX) { StepFrom(X + 1, Y, 2); }
				if (Y + 1 < Field.NY) { StepFrom(X, Y + 1, 2); }
				if (X + 1 < Field.NX && Y + 1 < Field.NY) { StepFrom(X + 1, Y + 1, 3); }
				if (X > 0 && Y + 1 < Field.NY) { StepFrom(X - 1, Y + 1, 3); }
				DilDist[Index] = D;
				if (D <= DilateThresh) { Kept[Index] = 1; }
			}
		}
		// Drop isolated lumps smaller than ~0.45 m^2 (~180 cells at 5 cm).
		const int32 MinAreaCells = FMath::Max(16, FMath::RoundToInt32(4500.0f / (Field.Cell * Field.Cell)));
		TArray<uint8> Visited;
		Visited.SetNumZeroed(Cells);
		TArray<int32> Component;
		for (int32 Start = 0; Start < Cells; ++Start)
		{
			if (Kept[Start] == 0 || Visited[Start] != 0) { continue; }
			Component.Reset();
			Component.Add(Start);
			Visited[Start] = 1;
			for (int32 Cursor = 0; Cursor < Component.Num(); ++Cursor)
			{
				const int32 Cell = Component[Cursor];
				const int32 X = Cell % Field.NX;
				const int32 Y = Cell / Field.NX;
				const int32 Neighbors[4][2] = {{X - 1, Y}, {X + 1, Y}, {X, Y - 1}, {X, Y + 1}};
				for (const int32 (&N)[2] : Neighbors)
				{
					if (!Field.Contains(N[0], N[1])) { continue; }
					const int32 Next = Field.Index(N[0], N[1]);
					if (Kept[Next] != 0 && Visited[Next] == 0)
					{
						Visited[Next] = 1;
						Component.Add(Next);
					}
				}
			}
			if (Component.Num() < MinAreaCells)
			{
				for (const int32 Cell : Component) { Kept[Cell] = 0; }
			}
		}
		for (int32 Index = 0; Index < Cells; ++Index)
		{
			if (Kept[Index] == 0) { Raw[Index] = 0.0f; }
		}
	}

	void ApplyMildThinAndSink(FSnowField& Field, const TArray<float>& Raw,
		const AcWinterRoofSnowMesh::FSettings& Settings)
	{
		const float MildWeight = MildBreakupWeight(Settings);
		if (MildWeight <= 0.0f)
		{
			return;
		}
		const int32 Cells = Field.NX * Field.NY;
		// Compute 2-pass Chamfer (2, 3) distance from every snow cell to the nearest interior bare-roof cell
		// (same roof pitch within 45 cm height, never an outer eave dropoff). Used on thatch and flat painted
		// shingle roofs so ALL sides of every bare patch (upper, side, and lower) fray to Thin=1 (DeckMask=0)
		// before the geometric hole boundary or cornice skirt can draw a knife-cut outline or blue rim (#9688).
		constexpr int32 InfHole = 10000;
		TArray<int32> HoleDist;
		bool bNeedsHoleDist = false;
		for (int32 Index = 0; Index < Cells; ++Index)
		{
			if (Raw[Index] > 0.0f && (Field.CapEdge[Index] < 0.21f || (Field.CapEdge[Index] > 0.26f && Field.CapEdge[Index] < 0.30f)))
			{
				bNeedsHoleDist = true;
				break;
			}
		}
		if (bNeedsHoleDist)
		{
			HoleDist.Init(InfHole, Cells);
			for (int32 Index = 0; Index < Cells; ++Index)
			{
				if (Raw[Index] <= 0.0f && Field.Top[Index] != AcWinterSnow::NoSurface)
				{
					HoleDist[Index] = 0;
				}
			}
			for (int32 Y = 0; Y < Field.NY; ++Y)
			{
				for (int32 X = 0; X < Field.NX; ++X)
				{
					const int32 Index = Field.Index(X, Y);
					if (HoleDist[Index] == 0 || Field.Top[Index] == AcWinterSnow::NoSurface) { continue; }
					const float HereTop = Field.Top[Index];
					int32 D = HoleDist[Index];
					auto StepFrom = [&](int32 NX, int32 NY, int32 Cost)
					{
						const int32 Other = Field.Index(NX, NY);
						if (HoleDist[Other] < InfHole && Field.Top[Other] != AcWinterSnow::NoSurface &&
							FMath::Abs(Field.Top[Other] - HereTop) < 45.0f)
						{
							D = FMath::Min(D, HoleDist[Other] + Cost);
						}
					};
					if (X > 0) { StepFrom(X - 1, Y, 2); }
					if (Y > 0) { StepFrom(X, Y - 1, 2); }
					if (X > 0 && Y > 0) { StepFrom(X - 1, Y - 1, 3); }
					if (X + 1 < Field.NX && Y > 0) { StepFrom(X + 1, Y - 1, 3); }
					HoleDist[Index] = D;
				}
			}
			for (int32 Y = Field.NY - 1; Y >= 0; --Y)
			{
				for (int32 X = Field.NX - 1; X >= 0; --X)
				{
					const int32 Index = Field.Index(X, Y);
					if (HoleDist[Index] == 0 || Field.Top[Index] == AcWinterSnow::NoSurface) { continue; }
					const float HereTop = Field.Top[Index];
					int32 D = HoleDist[Index];
					auto StepFrom = [&](int32 NX, int32 NY, int32 Cost)
					{
						const int32 Other = Field.Index(NX, NY);
						if (HoleDist[Other] < InfHole && Field.Top[Other] != AcWinterSnow::NoSurface &&
							FMath::Abs(Field.Top[Other] - HereTop) < 45.0f)
						{
							D = FMath::Min(D, HoleDist[Other] + Cost);
						}
					};
					if (X + 1 < Field.NX) { StepFrom(X + 1, Y, 2); }
					if (Y + 1 < Field.NY) { StepFrom(X, Y + 1, 2); }
					if (X + 1 < Field.NX && Y + 1 < Field.NY) { StepFrom(X + 1, Y + 1, 3); }
					if (X > 0 && Y + 1 < Field.NY) { StepFrom(X - 1, Y + 1, 3); }
					HoleDist[Index] = D;
				}
			}
		}
		const TArray<float> RawThin = Field.Thin;
		for (int32 Y = 0; Y < Field.NY; ++Y)
		{
			for (int32 X = 0; X < Field.NX; ++X)
			{
				const int32 Index = Field.Index(X, Y);
				if (Raw[Index] <= 0.0f) { continue; }
				const int32 Label = Field.Surface[Index];
				const bool bThatchLike = Field.CapEdge[Index] < 0.21f;
				const bool bPaintedShingle = Field.CapEdge[Index] > 0.26f && Field.CapEdge[Index] < 0.30f;
				const int32 SmoothRadius = bPaintedShingle ? 1 : 2;
				double Sum = 0.0;
				int32 Count = 0;
				for (int32 DY = -SmoothRadius; DY <= SmoothRadius; ++DY)
				{
					for (int32 DX = -SmoothRadius; DX <= SmoothRadius; ++DX)
					{
						if (!Field.Contains(X + DX, Y + DY)) { continue; }
						const int32 Other = Field.Index(X + DX, Y + DY);
						if (Field.Surface[Other] != Label || Raw[Other] <= 0.0f) { continue; }
						Sum += RawThin[Other];
						++Count;
					}
				}
				Field.Thin[Index] = static_cast<float>(Sum / Count);
				if (!Field.IsNarrow(Label))
				{
					const float Slope = FMath::Sqrt(
						FMath::Square(Field.GradientX[Index]) + FMath::Square(Field.GradientY[Index]));
					const float PitchSink = FMath::SmoothStep(0.30f, 0.70f, Slope);
					const float LipOffset = FMath::Max(0.0f, Field.Lips[Index] - Field.Top[Index]);
					const float LocalRelief = Field.Top[Index] - Field.Smooth[Index];
					// On reed/thatch roofs (lower cap edge 0.20), settle thin snow into local hollows
					// (Top < Smooth) and feather ALL sides of interior bare patches + protruding thatch mounds
					// to Thin=1 (DeckMask=0) before the geometric edge or Z-buffer can clip hard curves (#9688).
					if (bThatchLike)
					{
						float MaxNeighborRelief = LocalRelief;
						for (int32 DY = -3; DY <= 3; ++DY)
						{
							for (int32 DX = -3; DX <= 3; ++DX)
							{
								if (!Field.Contains(X + DX, Y + DY)) { continue; }
								const int32 Other = Field.Index(X + DX, Y + DY);
								if (Field.Surface[Other] == Label && Field.Top[Other] != AcWinterSnow::NoSurface)
								{
									MaxNeighborRelief = FMath::Max(MaxNeighborRelief, Field.Top[Other] - Field.Smooth[Other]);
								}
							}
						}
						const int32 HD = !HoleDist.IsEmpty() ? HoleDist[Index] : InfHole;
						// Ramp to full Thin=1.0 within 2 cells (~10 cm) of any interior bare patch, fading over ~45 cm
						// so DeckMask dissolves upper, side, and lower borders cleanly and hides interior cornice skirts.
						const float HoleThin = HD < 20 ? (1.0f - FMath::SmoothStep(4.0f, 20.0f, static_cast<float>(HD))) : 0.0f;
						const float MoundThin = 0.80f * FMath::SmoothStep(1.5f, 6.5f, MaxNeighborRelief);
						float HollowBias = FMath::Clamp(LocalRelief / 4.0f, -0.30f, 0.34f);
						if (HD < 16 || MaxNeighborRelief > 1.5f)
						{
							HollowBias = FMath::Max(0.0f, HollowBias);
						}
						const float EaveBare = 0.22f * (1.0f - FMath::SmoothStep(1.0f, 7.0f, Field.EdgeDistance[Index]));
						Field.Thin[Index] = FMath::Clamp(
							FMath::Max3(Field.Thin[Index] + MildWeight * (HollowBias + EaveBare),
								MildWeight * HoleThin, MildWeight * MoundThin),
							0.0f, 1.0f);
						// Keep the slab slightly proud of protruding thatch flanks inside the DeckMask fray band
						// so the ragged DeckMask alpha dissolves the rim instead of a hard Z-buffer cutout.
						if (HD < 18 || MaxNeighborRelief > 1.5f)
						{
							Field.Smooth[Index] += MildWeight * 0.55f * FMath::Max(0.0f, MaxNeighborRelief - 0.5f);
						}
					}
					else if (bPaintedShingle && !HoleDist.IsEmpty())
					{
						const int32 HD = HoleDist[Index];
						const float HoleThin = HD < 12 ? (1.0f - FMath::SmoothStep(3.0f, 12.0f, static_cast<float>(HD))) : 0.0f;
						Field.Thin[Index] = FMath::Clamp(FMath::Max(Field.Thin[Index], MildWeight * HoleThin), 0.0f, 1.0f);
					}
					const float CourseTelegraph = (bThatchLike ? 0.55f : 0.85f) * PitchSink * (1.0f - Field.Thin[Index]);
					Field.Smooth[Index] += MildWeight * CourseTelegraph * LocalRelief;
					if (Field.Thin[Index] > 0.0f)
					{
						// Keep the bottom eave lip proud of slightly raised eave shingles while sinking uphill rims.
						// On thatch keep the rim flush rather than buried so DeckMask frays a ragged straw edge.
						const float EaveGuard = FMath::SmoothStep(1.0f, 5.0f, Field.EdgeDistance[Index]);
						if (bThatchLike)
						{
							Field.Smooth[Index] -= MildWeight * Field.Thin[Index] * PitchSink * EaveGuard * (0.10f * LipOffset);
						}
						else
						{
							Field.Smooth[Index] -= MildWeight * Field.Thin[Index] * PitchSink * EaveGuard * (LipOffset + 1.5f);
						}
					}
					const FVector2f At = Field.Origin + FVector2f((X + 0.5f) * Field.Cell, (Y + 0.5f) * Field.Cell);
					const FVector WorldPos = Settings.PlacementToWorld.TransformPosition(
						FVector(At.X, At.Y, Field.Top[Index]));
					const float DriftSag = AcWinterRoofSnowMesh::SampleWinterCapPatches(
						WorldPos.X * 1.15 + 193.0, WorldPos.Y * 1.15 - 87.0) - 0.5f;
					const float WindRipple = AcWinterRoofSnowMesh::SampleWinterCapPatches(
						WorldPos.X * 3.1 + 413.0, WorldPos.Y * 3.1 - 271.0) - 0.5f;
					const float Relief = 4.4f * DriftSag + 2.8f * WindRipple;
					const float CoreWeight = 1.0f - Field.Thin[Index];
					const float TargetDepth = Field.Depth[Index] * (bThatchLike ? FMath::Lerp(1.0f, 0.78f, MildWeight) : 1.0f);
					Field.Depth[Index] = FMath::Max(1.6f, TargetDepth + MildWeight * CoreWeight * Relief);
				}
			}
		}
	}

	void MildEaveProfile(uint8 EdgeThin, float MildWeight, float& InOutRadius, float& InOutHang)
	{
		const float EdgeCover = 1.0f - FMath::Clamp(EdgeThin / AcWinterRoofSnowMesh::ThinColor, 0.0f, 1.0f);
		// Preserve the full Mode 0 cornice wherever the eave stays covered (EdgeCover == 1),
		// tapering smoothly toward zero only as the roof itself breaks up at the eave (#9688).
		const float Taper = FMath::Lerp(1.0f, EdgeCover * EdgeCover, FMath::Clamp(MildWeight, 0.0f, 1.0f));
		InOutRadius *= Taper;
		InOutHang *= Taper;
	}

	void FillMildNotches(int32 NodesX, int32 NodesY, float Iso, const TArray<int32>& Count, TArray<float>& Coverage)
	{
		// Promote 1-node and 2-node razor's-edge eave dips (0.30 <= Coverage < Iso flanked on three sides
		// by covered roof) so marching squares draws a continuous eave lip at Step >= 3 (#9688).
		const TArray<float> Source = Coverage;
		auto IsPartial = [&](int32 N) { return Count[N] > 0 && Source[N] < Iso && Source[N] >= 0.30f; };
		for (int32 Y = 1; Y + 1 < NodesY; ++Y)
		{
			for (int32 X = 1; X + 1 < NodesX; ++X)
			{
				const int32 N = Y * NodesX + X;
				if (!IsPartial(N)) { continue; }
				int32 CardinalIn = 0;
				CardinalIn += Source[N - 1] >= Iso ? 1 : 0;
				CardinalIn += Source[N + 1] >= Iso ? 1 : 0;
				CardinalIn += Source[N - NodesX] >= Iso ? 1 : 0;
				CardinalIn += Source[N + NodesX] >= Iso ? 1 : 0;
				if (CardinalIn >= 3)
				{
					Coverage[N] = Iso + 0.02f;
				}
			}
		}
		for (int32 Y = 1; Y + 1 < NodesY; ++Y)
		{
			for (int32 X = 1; X + 2 < NodesX; ++X)
			{
				const int32 N0 = Y * NodesX + X;
				const int32 N1 = N0 + 1;
				if (!IsPartial(N0) || !IsPartial(N1)) { continue; }
				if (Source[N0 - 1] < Iso || Source[N1 + 1] < Iso) { continue; }
				const bool bAbove = Source[N0 - NodesX] >= Iso && Source[N1 - NodesX] >= Iso;
				const bool bBelow = Source[N0 + NodesX] >= Iso && Source[N1 + NodesX] >= Iso;
				if (bAbove || bBelow)
				{
					Coverage[N0] = Iso + 0.02f;
					Coverage[N1] = Iso + 0.02f;
				}
			}
		}
		for (int32 Y = 1; Y + 2 < NodesY; ++Y)
		{
			for (int32 X = 1; X + 1 < NodesX; ++X)
			{
				const int32 N0 = Y * NodesX + X;
				const int32 N1 = N0 + NodesX;
				if (!IsPartial(N0) || !IsPartial(N1)) { continue; }
				if (Source[N0 - NodesX] < Iso || Source[N1 + NodesX] < Iso) { continue; }
				const bool bLeft = Source[N0 - 1] >= Iso && Source[N1 - 1] >= Iso;
				const bool bRight = Source[N0 + 1] >= Iso && Source[N1 + 1] >= Iso;
				if (bLeft || bRight)
				{
					Coverage[N0] = Iso + 0.02f;
					Coverage[N1] = Iso + 0.02f;
				}
			}
		}
	}

	void SmoothMildBoundary(const FSnowField& Field, TArray<FVector3f>& Positions, const TArray<FColor>& Colors,
		const TArray<TPair<int32, int32>>& Boundary, TMap<int32, FVector2f>& Outward,
		const TSet<int32>& StoneEdges, int32 Step, float MildWeight)
	{
		TMap<int32, int32> NextVertex;
		TMap<int32, int32> PrevVertex;
		TSet<int32> NonManifold;
		for (const TPair<int32, int32>& Segment : Boundary)
		{
			if (NextVertex.Contains(Segment.Key)) { NonManifold.Add(Segment.Key); }
			else { NextVertex.Add(Segment.Key, Segment.Value); }
			if (PrevVertex.Contains(Segment.Value)) { NonManifold.Add(Segment.Value); }
			else { PrevVertex.Add(Segment.Value, Segment.Key); }
		}
		const float MaxMoveCm = 0.85f * Step * Field.Cell;
		TArray<TPair<int32, FVector3f>> Updates;
		for (int32 Pass = 0; Pass < 6; ++Pass)
		{
			Updates.Reset();
			for (const TPair<int32, int32>& Pair : NextVertex)
			{
				const int32 V = Pair.Key;
				if (NonManifold.Contains(V) || StoneEdges.Contains(V)) { continue; }
				// Leave fully covered eaves (Colors[V].B == 0) untouched when the roof is not deeply broken up,
				// so Shoushi, Sanctuary, Slate and Green Thatch keep their full-cover outer eave line (#9688).
				// Also skip fully dissolved interior bare-patch holes (Colors[V].B >= 105) so DeckMask handles them.
				if ((Colors[V].B == 0 && MildWeight < 0.75f) || Colors[V].B >= 105) { continue; }
				const int32* Prev = PrevVertex.Find(V);
				if (!Prev) { continue; }
				const FVector3f& Pos = Positions[V];
				const FVector3f& PPrev = Positions[*Prev];
				const FVector3f& PNext = Positions[Pair.Value];
				if (FMath::Abs(PPrev.Z - Pos.Z) > 40.0f || FMath::Abs(PNext.Z - Pos.Z) > 40.0f) { continue; }
				// Smooth in 3D along the boundary polyline so Z follows adjacent eave/pitch vertices
				// directly instead of integrating noisy/edge-attenuated cell gradients.
				FVector3f Delta = 0.48f * (0.5f * (PPrev + PNext) - Pos);
				const float XYDistSq = Delta.X * Delta.X + Delta.Y * Delta.Y;
				if (XYDistSq < 0.02f && FMath::Abs(Delta.Z) < 0.1f) { continue; }
				if (XYDistSq > MaxMoveCm * MaxMoveCm) { Delta *= MaxMoveCm / FMath::Sqrt(XYDistSq); }
				FVector3f NewPos = Pos + Delta;
				const int32 NewCX = FMath::FloorToInt32((NewPos.X - Field.Origin.X) / Field.Cell);
				const int32 NewCY = FMath::FloorToInt32((NewPos.Y - Field.Origin.Y) / Field.Cell);
				if (Field.Contains(NewCX, NewCY))
				{
					const int32 CellIdx = Field.Index(NewCX, NewCY);
					// Only clamp against the same roof surface; never snap a lower step or annex roof
					// vertex up to an overhanging cornice hundreds of cm above (#9688).
					if (Field.Top[CellIdx] != AcWinterSnow::NoSurface && Colors[V].B < 180 &&
						FMath::Abs(Field.Top[CellIdx] - Pos.Z) < 25.0f)
					{
						const float EdgeCover = 1.0f - FMath::Clamp(Colors[V].B / AcWinterRoofSnowMesh::ThinColor, 0.0f, 1.0f);
						NewPos.Z = FMath::Max(NewPos.Z, Field.Top[CellIdx] + 1.0f * EdgeCover);
					}
				}
				Updates.Emplace(V, NewPos);
			}
			for (const TPair<int32, FVector3f>& U : Updates) { Positions[U.Key] = U.Value; }
		}
		Outward.Reset();
		for (const TPair<int32, int32>& Segment : Boundary)
		{
			const FVector3f Along = Positions[Segment.Value] - Positions[Segment.Key];
			const FVector2f Out = FVector2f(Along.Y, -Along.X).GetSafeNormal();
			Outward.FindOrAdd(Segment.Key, FVector2f::ZeroVector) += Out;
			Outward.FindOrAdd(Segment.Value, FVector2f::ZeroVector) += Out;
		}
	}

	static float SampleTopBilinear(const FSnowField& Field, float FX, float FY, int32 Label, bool& bOutValid)
	{
		const int32 IX = FMath::RoundToInt32(FX);
		const int32 IY = FMath::RoundToInt32(FY);
		if (!Field.Contains(IX, IY)) { bOutValid = false; return 0.0f; }
		const int32 Index = Field.Index(IX, IY);
		if (Field.Surface[Index] != Label || Field.Top[Index] == AcWinterSnow::NoSurface)
		{
			bOutValid = false;
			return 0.0f;
		}
		bOutValid = true;
		return Field.Top[Index];
	}

	// Average the along-slope shingle-course residual across an 80 cm span sideways along the course
	// (same roof pitch only) and measure sideways coherence so coherent modelled shingle/tile courses
	// telegraph faintly while lumpy thatch hollows or flat roofs never draw artificial courses (#9688).
	static bool SampleCourseResidual(const FSnowField& Field, float BaseX, float BaseY, float SX, float SY,
		float RefGradLen, int32 Label, float& OutResidual, float& OutCoherence)
	{
		const float CX = -SY;
		const float CY = SX;
		double CourseSum = 0.0;
		double CourseSumSq = 0.0;
		int32 CourseCount = 0;
		for (int32 K = -4; K <= 4; ++K)
		{
			const float PX = BaseX + K * 2.0f * CX;
			const float PY = BaseY + K * 2.0f * CY;
			bool bCenterOk = false;
			const float CenterTop = SampleTopBilinear(Field, PX, PY, Label, bCenterOk);
			if (!bCenterOk) { continue; }
			const int32 CenterIdx = Field.Index(FMath::RoundToInt32(PX), FMath::RoundToInt32(PY));
			// Stay on the same roof pitch; do not average across a ridge or valley.
			const float Align = Field.GradientX[CenterIdx] * SX + Field.GradientY[CenterIdx] * SY;
			if (Align < 0.55f * RefGradLen) { continue; }
			double SlopeSum = 0.0;
			int32 SlopeCount = 0;
			for (int32 M = -3; M <= 3; ++M)
			{
				bool bOk = false;
				const float Sample = SampleTopBilinear(Field, PX + M * SX, PY + M * SY, Label, bOk);
				if (bOk)
				{
					SlopeSum += Sample;
					++SlopeCount;
				}
			}
			if (SlopeCount >= 5)
			{
				const double Value = CenterTop - SlopeSum / SlopeCount;
				CourseSum += Value;
				CourseSumSq += Value * Value;
				++CourseCount;
			}
		}
		if (CourseCount < 4) { return false; }
		const double Mean = CourseSum / CourseCount;
		const double Variance = FMath::Max(0.0, CourseSumSq / CourseCount - Mean * Mean);
		const float AbsMean = static_cast<float>(FMath::Abs(Mean));
		const float StdDev = static_cast<float>(FMath::Sqrt(Variance));
		OutResidual = static_cast<float>(Mean);
		OutCoherence = FMath::SmoothStep(0.30f, 0.72f, AbsMean / FMath::Max(AbsMean + StdDev, 1.0e-3f));
		return true;
	}

	void ApplyMildVertexNormalRelief(const FSnowField& Field, const AcWinterRoofSnowMesh::FSettings& Settings,
		const FVector3f& Position, const FColor& Color, FVector3f& InOutNormal)
	{
		const float MildWeight = MildBreakupWeight(Settings);
		if (MildWeight <= 0.0f || Settings.Coarseness > 1 || Color.G != 0 || Color.A < 128)
		{
			return;
		}
		const float CoreWeight = 1.0f - FMath::Clamp(Color.B / AcWinterRoofSnowMesh::ThinColor, 0.0f, 1.0f);
		if (CoreWeight <= 0.05f)
		{
			return;
		}
		const float FX = (Position.X - Field.Origin.X) / Field.Cell - 0.5f;
		const float FY = (Position.Y - Field.Origin.Y) / Field.Cell - 0.5f;
		const int32 X = FMath::RoundToInt32(FX);
		const int32 Y = FMath::RoundToInt32(FY);
		if (X <= 2 || X + 3 >= Field.NX || Y <= 2 || Y + 3 >= Field.NY)
		{
			return;
		}
		const int32 Center = Field.Index(X, Y);
		const int32 Label = Field.Surface[Center];
		if (Label == INDEX_NONE || Field.IsNarrow(Label))
		{
			return;
		}
		float TiltX = 0.0f;
		float TiltY = 0.0f;
		const float GX = Field.GradientX[Center];
		const float GY = Field.GradientY[Center];
		const float GradLen = FMath::Sqrt(GX * GX + GY * GY);
		const bool bThatchLike = Field.CapEdge[Center] < 0.21f;
		if (GradLen > 0.20f && !bThatchLike)
		{
			const float SX = GX / GradLen;
			const float SY = GY / GradLen;
			float Rp1 = 0.0f, Rm1 = 0.0f, Cp1 = 0.0f, Cm1 = 0.0f;
			float Rp2 = 0.0f, Rm2 = 0.0f, Cp2 = 0.0f, Cm2 = 0.0f;
			const bool bOk1 = SampleCourseResidual(Field, FX + 1.5f * SX, FY + 1.5f * SY, SX, SY, GradLen, Label, Rp1, Cp1)
				&& SampleCourseResidual(Field, FX - 1.5f * SX, FY - 1.5f * SY, SX, SY, GradLen, Label, Rm1, Cm1);
			const bool bOk2 = SampleCourseResidual(Field, FX + 2.5f * SX, FY + 2.5f * SY, SX, SY, GradLen, Label, Rp2, Cp2)
				&& SampleCourseResidual(Field, FX - 2.5f * SX, FY - 2.5f * SY, SX, SY, GradLen, Label, Rm2, Cm2);
			float AlongGrad = 0.0f;
			float Coherence = 0.0f;
			if (bOk1 && bOk2)
			{
				AlongGrad = 0.5f * ((Rp1 - Rm1) / (3.0f * Field.Cell) + (Rp2 - Rm2) / (5.0f * Field.Cell));
				Coherence = 0.25f * (Cp1 + Cm1 + Cp2 + Cm2);
			}
			else if (bOk1)
			{
				AlongGrad = (Rp1 - Rm1) / (3.0f * Field.Cell);
				Coherence = 0.5f * (Cp1 + Cm1);
			}
			// Keep course normal tilt purely along the slope and faint (at or below R2's contrast).
			const float CourseTilt = FMath::Clamp(0.55f * AlongGrad * Coherence, -0.14f, 0.14f);
			TiltX += CourseTilt * SX;
			TiltY += CourseTilt * SY;
		}
		const FVector WorldPos = Settings.PlacementToWorld.TransformPosition(FVector(Position));
		constexpr double StepCm = 8.0;
		const float WXp = AcWinterRoofSnowMesh::SampleWinterCapPatches(
			(WorldPos.X + StepCm) * 3.1 + 413.0, WorldPos.Y * 3.1 - 271.0);
		const float WXm = AcWinterRoofSnowMesh::SampleWinterCapPatches(
			(WorldPos.X - StepCm) * 3.1 + 413.0, WorldPos.Y * 3.1 - 271.0);
		const float WYp = AcWinterRoofSnowMesh::SampleWinterCapPatches(
			WorldPos.X * 3.1 + 413.0, (WorldPos.Y + StepCm) * 3.1 - 271.0);
		const float WYm = AcWinterRoofSnowMesh::SampleWinterCapPatches(
			WorldPos.X * 3.1 + 413.0, (WorldPos.Y - StepCm) * 3.1 - 271.0);
		TiltX += 0.10f * (WXp - WXm);
		TiltY += 0.10f * (WYp - WYm);
		const float Weight = MildWeight * CoreWeight;
		const float ClampedX = FMath::Clamp(TiltX * Weight, -0.16f, 0.16f);
		const float ClampedY = FMath::Clamp(TiltY * Weight, -0.16f, 0.16f);
		InOutNormal = (InOutNormal + FVector3f(-ClampedX, -ClampedY, 0.0f)).GetSafeNormal(UE_SMALL_NUMBER, FVector3f::UpVector);
	}
}
