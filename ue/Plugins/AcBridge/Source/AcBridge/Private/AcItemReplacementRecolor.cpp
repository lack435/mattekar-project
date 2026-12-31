#include "AcItemReplacement.h"

#include "AcBridgeLog.h"
#include "AcItemRecolor.h"
#include "AcCreaturePilotMaterial.h"
#include "AcCreatureRegionMask.h"
#include "AcCreatureVariantTint.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcRuntimeSkeletalAssembly.h"
#include "Algo/Count.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "HAL/CriticalSection.h"
#include "ImageCore.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Tasks/Task.h"
#include "Templates/Function.h"
#include "UObject/ObjectKey.h"
#include "UObject/Package.h"
#include "UObject/WeakObjectPtrTemplates.h"

// Loot-material recolour of a Remastered item (ADR 0045): the region map that finds each payload texel's Classic
// palette index, the tint, and the recoloured materials. Payload and mesh loading live in AcItemReplacement.cpp.

namespace
{
// One Classic triangle for the nearest-surface search: positions, UVs, its section's index buffer and surface.
struct FAcClassicTriangle
{
	FVector A{FVector::ZeroVector};
	FVector B{FVector::ZeroVector};
	FVector C{FVector::ZeroVector};
	FVector2f UvA{FVector2f::ZeroVector};
	FVector2f UvB{FVector2f::ZeroVector};
	FVector2f UvC{FVector2f::ZeroVector};
	const FAcRuntimePaletteIndexMap* Map = nullptr;
	uint32 SurfaceId = 0;
	int32 Section = INDEX_NONE;
};

// A palette index a texel may take instead of its nearest one, with its default colour's AcChroma and AcLogLuminance.
struct FAcIndexCandidate
{
	uint16 Index = 0;
	FVector3f Chroma{FVector3f::ZeroVector};
	float LogLuminance = 0.0f;
};
}

static FLinearColor AcLinearFromArgb(uint32 Argb)
{
	return FLinearColor(FColor(static_cast<uint8>(Argb >> 16), static_cast<uint8>(Argb >> 8), static_cast<uint8>(Argb)));
}

static float AcLogLuminance(const FLinearColor& Color)
{
	return FMath::Loge(Color.GetLuminance() + 0.01f);
}

// How unlike two colours are for picking a palette index, in squared steps: a step is AcItemRecolor::ChromaSigma of hue or a
// factor of two in brightness. Hue counts for more, since the authored base colour is shaded and painted more
// freely in brightness than the retail texture.
static float AcColorDistance(const FVector3f& ChromaA, float LogLuminanceA, const FVector3f& ChromaB,
	float LogLuminanceB)
{
	constexpr float LogLuminanceSigma = 0.69f;
	return FVector3f::DistSquared(ChromaA, ChromaB) / FMath::Square(AcItemRecolor::ChromaSigma) +
		FMath::Square((LogLuminanceA - LogLuminanceB) / LogLuminanceSigma);
}

// The palette index the Classic surface shows nearest to Point, and the section it lies on. The Classic material
// samples its palette texture at (u, 1 - v) (VFlip), so the index buffer row is (1 - v) * height, wrapped.
static uint16 AcNearestClassicIndex(const FVector& Point, TConstArrayView<FAcClassicTriangle> Triangles,
	int32& OutSection)
{
	OutSection = INDEX_NONE;
	double Best = TNumericLimits<double>::Max();
	const FAcClassicTriangle* Nearest = nullptr;
	FVector Closest = FVector::ZeroVector;
	for (const FAcClassicTriangle& Triangle : Triangles)
	{
		const FVector Candidate = FMath::ClosestPointOnTriangleToPoint(Point, Triangle.A, Triangle.B, Triangle.C);
		const double Distance = FVector::DistSquared(Candidate, Point);
		if (Distance < Best)
		{
			Best = Distance;
			Nearest = &Triangle;
			Closest = Candidate;
		}
	}
	if (!Nearest || !Nearest->Map)
	{
		return AcItemReplacement::FRegionMap::NoIndex;
	}
	const FVector Weights = FMath::ComputeBaryCentric2D(Closest, Nearest->A, Nearest->B, Nearest->C);
	const FVector2f Uv = Nearest->UvA * Weights.X + Nearest->UvB * Weights.Y + Nearest->UvC * Weights.Z;
	const FAcRuntimePaletteIndexMap& Map = *Nearest->Map;
	const float U = Uv.X - FMath::FloorToFloat(Uv.X);
	const float V = (1.0f - Uv.Y) - FMath::FloorToFloat(1.0f - Uv.Y);
	const int32 X = FMath::Clamp(FMath::FloorToInt32(U * Map.Width), 0, Map.Width - 1);
	const int32 Y = FMath::Clamp(FMath::FloorToInt32(V * Map.Height), 0, Map.Height - 1);
	OutSection = Nearest->Section;
	return Map.Indices[Y * Map.Width + X];
}

uint32 AcItemReplacement::FindRegionPaletteId(TConstArrayView<const FAcRuntimePaletteIndexMap*> SectionMaps)
{
	for (const FAcRuntimePaletteIndexMap* Map : SectionMaps)
	{
		if (Map && Map->Width > 0 && Map->Height > 0 && Map->Indices.Num() == Map->Width * Map->Height)
		{
			return Map->BasePaletteId;
		}
	}
	return 0;
}

// Move each texel of Map whose authored colour its nearest palette index does not show onto the index of its own
// Classic section (TexelSections, per texel) whose default colour does. The payload need not follow the retail
// texture's layout (the buadren's figures sit where retail paints its zigzag band), and a palette moves each
// colour of the default its own way, so a texel recoloured by a borrowed index takes another colour's change. The
// nearest index is kept unless another is clearly closer: on the few items whose loot palettes recolour index
// ranges from different palette sets, a colour present in two ranges then stays in the one retail puts there.
static void AcMatchRegionColors(AcItemReplacement::FRegionMap& Map, TConstArrayView<int32> TexelSections,
	TConstArrayView<const FAcRuntimePaletteIndexMap*> SectionMaps, const AcItemReplacement::FRegionColors& Colors)
{
	const int32 Size = Map.Size;
	// Per section, the distinct default colours its index buffer shows, each as its first index.
	TArray<TArray<FAcIndexCandidate>> Candidates;
	Candidates.SetNum(SectionMaps.Num());
	for (int32 Section = 0; Section < SectionMaps.Num(); ++Section)
	{
		const FAcRuntimePaletteIndexMap* SectionMap = SectionMaps[Section];
		if (!SectionMap || SectionMap->BasePaletteId != Map.BasePaletteId)
		{
			continue;
		}
		TSet<uint32> Seen;
		TBitArray<> Used(false, Colors.DefaultColors.Num());
		for (const uint16 Index : SectionMap->Indices)
		{
			if (Index < Colors.DefaultColors.Num())
			{
				Used[Index] = true;
			}
		}
		for (TConstSetBitIterator<> It(Used); It; ++It)
		{
			bool bSeen = false;
			Seen.Add(Colors.DefaultColors[It.GetIndex()], &bSeen);
			if (!bSeen)
			{
				const FLinearColor Default = AcLinearFromArgb(Colors.DefaultColors[It.GetIndex()]);
				Candidates[Section].Add({static_cast<uint16>(It.GetIndex()), AcItemRecolor::Chroma(Default), AcLogLuminance(Default)});
			}
		}
	}
	// Per texel, the authored colour it covers (the mean of its base colour pixels).
	TArray<FLinearColor> Authored;
	Authored.Init(FLinearColor::Transparent, Size * Size);
	TArray<int32> Samples;
	Samples.Init(0, Size * Size);
	for (int32 Y = 0; Y < Colors.Height; ++Y)
	{
		const int32 Row = FMath::Min(Y * Size / Colors.Height, Size - 1) * Size;
		for (int32 X = 0; X < Colors.Width; ++X)
		{
			const int32 Texel = Row + FMath::Min(X * Size / Colors.Width, Size - 1);
			Authored[Texel] += FLinearColor(Colors.BaseColor[Y * Colors.Width + X]);
			++Samples[Texel];
		}
	}
	// The closest candidate per section and authored colour (to 5 bits a channel), shared by every texel that
	// shows that colour.
	TMap<uint64, TPair<uint16, float>> Closest;
	constexpr float ClearlyCloser = 2.0f;
	for (int32 Texel = 0; Texel < Size * Size; ++Texel)
	{
		const uint16 Nearest = Map.Indices[Texel];
		const int32 Section = TexelSections[Texel];
		if (Nearest == AcItemReplacement::FRegionMap::NoIndex || Nearest >= Colors.DefaultColors.Num() ||
			!Candidates.IsValidIndex(Section) || Candidates[Section].IsEmpty() || Samples[Texel] == 0)
		{
			continue;
		}
		const FColor Quantized = (Authored[Texel] / static_cast<float>(Samples[Texel])).ToFColor(true);
		const uint32 Key = ((Quantized.R >> 3) << 10) | ((Quantized.G >> 3) << 5) | (Quantized.B >> 3);
		const FLinearColor Color(FColor(static_cast<uint8>(((Key >> 10) << 3) | 4),
			static_cast<uint8>((((Key >> 5) & 31) << 3) | 4), static_cast<uint8>(((Key & 31) << 3) | 4)));
		const FVector3f Chroma = AcItemRecolor::Chroma(Color);
		const float LogLuminance = AcLogLuminance(Color);
		TPair<uint16, float>* Best = Closest.Find(static_cast<uint64>(Section) << 32 | Key);
		if (!Best)
		{
			TPair<uint16, float> Found(AcItemReplacement::FRegionMap::NoIndex, TNumericLimits<float>::Max());
			for (const FAcIndexCandidate& Candidate : Candidates[Section])
			{
				const float Distance = AcColorDistance(Chroma, LogLuminance, Candidate.Chroma, Candidate.LogLuminance);
				if (Distance < Found.Value)
				{
					Found = TPair<uint16, float>(Candidate.Index, Distance);
				}
			}
			Best = &Closest.Add(static_cast<uint64>(Section) << 32 | Key, Found);
		}
		const FLinearColor NearestDefault = AcLinearFromArgb(Colors.DefaultColors[Nearest]);
		const float NearestDistance =
			AcColorDistance(Chroma, LogLuminance, AcItemRecolor::Chroma(NearestDefault), AcLogLuminance(NearestDefault));
		if (Best->Value + ClearlyCloser < NearestDistance)
		{
			Map.Indices[Texel] = Best->Key;
		}
	}
}

static void AcLogAuthoredRegionMapFallbackOnce(const FString& Directory, const FString& Reason)
{
	static FCriticalSection Lock;
	static TSet<FString> Logged;
	FScopeLock Guard(&Lock);
	const FString Key = Directory + TEXT("|") + Reason;
	bool bSeen = false;
	Logged.Add(Key, &bSeen);
	if (!bSeen)
	{
		UE_LOG(LogAcObjectMirror, Warning,
			TEXT("AC_ITEM_REPLACEMENT authored region map fallback for %s (%s); using projected region map"),
			*Directory, *Reason);
	}
}

bool AcItemReplacement::LoadAuthoredRegionMap(const FString& Directory, int32 Lod,
	TConstArrayView<const FAcRuntimePaletteIndexMap*> SectionMaps, int32 Size, const FRegionColors& Colors,
	FRegionMap& OutMap)
{
	OutMap = {};
	if (Directory.IsEmpty())
	{
		return false;
	}
	TOptional<FAcCreaturePilotPalette> Palette;
	FString Error;
	if (!AcLoadCreaturePilotPalette(Directory, Palette, Error))
	{
		AcLogAuthoredRegionMapFallbackOnce(Directory, Error);
		return false;
	}
	if (!Palette.IsSet())
	{
		return false;
	}
	const uint32 BasePaletteId = FindRegionPaletteId(SectionMaps);
	if (BasePaletteId == 0 || Size <= 0 || Colors.Width <= 0 || Colors.Height <= 0 ||
		Colors.BaseColor.Num() != Colors.Width * Colors.Height || Colors.DefaultColors.IsEmpty())
	{
		return false;
	}
	const FString LodDir = LodDirectory(Directory, Lod);
	const FString& MaskDir = AcPayloadMapExists(LodDir, TEXT("regions-skin-cloth-metal.png")) ? LodDir : Directory;
	FImage Mask;
	FIntPoint FullSize{0, 0};
	if (!AcLoadPayloadMapPixels(MaskDir, TEXT("regions-skin-cloth-metal.png"), Mask, Size, &FullSize))
	{
		AcLogAuthoredRegionMapFallbackOnce(Directory, TEXT("cannot decode regions-skin-cloth-metal.png"));
		return false;
	}
	Mask.ChangeFormat(ERawImageFormat::BGRA8, EGammaSpace::Linear);
	if (!AcValidateCreatureRegionMask(Mask, Error))
	{
		AcLogAuthoredRegionMapFallbackOnce(Directory, Error);
		return false;
	}
	if (Mask.SizeX <= 0 || Mask.SizeY <= 0 ||
		static_cast<int64>(Mask.SizeX) * Colors.Height != static_cast<int64>(Mask.SizeY) * Colors.Width)
	{
		AcLogAuthoredRegionMapFallbackOnce(Directory, TEXT("regions-skin-cloth-metal.png aspect/size mismatch"));
		return false;
	}

	TArray<FAcIndexCandidate> Candidates[FAcCreaturePilotPalette::RegionCount];
	for (int32 RegionIdx = 0; RegionIdx < FAcCreaturePilotPalette::RegionCount; ++RegionIdx)
	{
		const FAcCreaturePilotTintRegion& Region = Palette->Regions[RegionIdx];
		if (Region.Reach <= 0.0f || Region.Ranges.IsEmpty())
		{
			continue;
		}
		TSet<uint32> Seen;
		for (const TRange<int32>& Range : Region.Ranges)
		{
			const int32 Start = FMath::Max(0, Range.GetLowerBoundValue());
			const int32 End = FMath::Min(Colors.DefaultColors.Num(), Range.GetUpperBoundValue());
			for (int32 Index = Start; Index < End; ++Index)
			{
				bool bSeen = false;
				Seen.Add(Colors.DefaultColors[Index], &bSeen);
				if (!bSeen)
				{
					const FLinearColor Default = AcLinearFromArgb(Colors.DefaultColors[Index]);
					Candidates[RegionIdx].Add(
						{static_cast<uint16>(Index), AcItemRecolor::Chroma(Default), AcLogLuminance(Default)});
				}
			}
		}
	}

	TArray<FLinearColor> Authored;
	Authored.Init(FLinearColor::Transparent, Size * Size);
	TArray<int32> Samples;
	Samples.Init(0, Size * Size);
	for (int32 Y = 0; Y < Colors.Height; ++Y)
	{
		const int32 Row = FMath::Min(Y * Size / Colors.Height, Size - 1) * Size;
		for (int32 X = 0; X < Colors.Width; ++X)
		{
			const int32 Texel = Row + FMath::Min(X * Size / Colors.Width, Size - 1);
			Authored[Texel] += FLinearColor(Colors.BaseColor[Y * Colors.Width + X]);
			++Samples[Texel];
		}
	}

	OutMap.Size = Size;
	OutMap.BasePaletteId = BasePaletteId;
	OutMap.Indices.Init(FRegionMap::NoIndex, Size * Size);
	const TArrayView64<const FColor> MaskPixels = Mask.AsBGRA8();
	TMap<uint64, uint16> Closest;
	for (int32 Y = 0; Y < Size; ++Y)
	{
		const int32 My = FMath::Clamp((Y * 2 + 1) * static_cast<int32>(Mask.SizeY) / (Size * 2), 0,
			static_cast<int32>(Mask.SizeY) - 1);
		for (int32 X = 0; X < Size; ++X)
		{
			const int32 Mx = FMath::Clamp((X * 2 + 1) * static_cast<int32>(Mask.SizeX) / (Size * 2), 0,
				static_cast<int32>(Mask.SizeX) - 1);
			const FColor& Pixel = MaskPixels[static_cast<int64>(My) * Mask.SizeX + Mx];
			if (Pixel.A < 128)
			{
				continue;
			}
			const int32 Weights[FAcCreaturePilotPalette::RegionCount] = {
				Pixel.R, Pixel.G, Pixel.B,
				FMath::Max(0, 255 - static_cast<int32>(Pixel.R) - Pixel.G - Pixel.B)
			};
			int32 BestCh = 0;
			for (int32 Ch = 1; Ch < FAcCreaturePilotPalette::RegionCount; ++Ch)
			{
				if (Weights[Ch] > Weights[BestCh])
				{
					BestCh = Ch;
				}
			}
			if (Candidates[BestCh].IsEmpty())
			{
				continue;
			}
			const int32 Texel = Y * Size + X;
			if (Samples[Texel] <= 0)
			{
				continue;
			}
			const FColor Quantized = (Authored[Texel] / static_cast<float>(Samples[Texel])).ToFColor(true);
			const uint32 Key = ((Quantized.R >> 3) << 10) | ((Quantized.G >> 3) << 5) | (Quantized.B >> 3);
			const uint64 CacheKey = (static_cast<uint64>(BestCh) << 32) | Key;
			uint16* Cached = Closest.Find(CacheKey);
			if (!Cached)
			{
				const FLinearColor Color(FColor(static_cast<uint8>(((Key >> 10) << 3) | 4),
					static_cast<uint8>((((Key >> 5) & 31) << 3) | 4), static_cast<uint8>(((Key & 31) << 3) | 4)));
				const FVector3f Chroma = AcItemRecolor::Chroma(Color);
				const float LogLuminance = AcLogLuminance(Color);
				uint16 BestIndex = FRegionMap::NoIndex;
				float BestDist = TNumericLimits<float>::Max();
				for (const FAcIndexCandidate& Candidate : Candidates[BestCh])
				{
					const float Distance = AcColorDistance(Chroma, LogLuminance, Candidate.Chroma, Candidate.LogLuminance);
					if (Distance < BestDist)
					{
						BestDist = Distance;
						BestIndex = Candidate.Index;
					}
				}
				Cached = &Closest.Add(CacheKey, BestIndex);
			}
			OutMap.Indices[Texel] = *Cached;
		}
	}
	return true;
}

bool AcItemReplacement::BuildRegionMap(const FAcRuntimeStaticMeshData& Payload,
	const FAcRuntimeStaticMeshData& Classic, TConstArrayView<const FAcRuntimePaletteIndexMap*> SectionMaps,
	TConstArrayView<uint32> TriangleSurfaces, int32 Size, FRegionMap& OutMap, const TMap<uint32, uint32>* SurfaceMap,
	const FRegionColors* Colors)
{
	OutMap = {};
	if (Size <= 0 || SectionMaps.Num() != Classic.Sections.Num() ||
		(!TriangleSurfaces.IsEmpty() && TriangleSurfaces.Num() != Payload.Indices.Num() / 3))
	{
		return false;
	}
	OutMap.BasePaletteId = FindRegionPaletteId(SectionMaps);
	TArray<FAcClassicTriangle> Triangles;
	for (int32 Section = 0; Section < Classic.Sections.Num(); ++Section)
	{
		const FAcRuntimeStaticMeshSection& Range = Classic.Sections[Section];
		const FAcRuntimePaletteIndexMap* Map = SectionMaps[Section];
		if (Map && (Map->Width <= 0 || Map->Height <= 0 || Map->Indices.Num() != Map->Width * Map->Height))
		{
			Map = nullptr;
		}
		// One default ramp tints the whole map; a section from another palette family keeps its
		// authored colour rather than take ratios against the wrong ramp.
		if (Map && Map->BasePaletteId != OutMap.BasePaletteId)
		{
			Map = nullptr;
		}
		for (uint32 Offset = 0; Offset + 2 < Range.IndexCount; Offset += 3)
		{
			const uint32 First = Range.FirstIndex + Offset;
			if (First + 2 >= static_cast<uint32>(Classic.Indices.Num()))
			{
				return false;
			}
			const FAcRuntimeStaticMeshVertex& A = Classic.Vertices[Classic.Indices[First]];
			const FAcRuntimeStaticMeshVertex& B = Classic.Vertices[Classic.Indices[First + 1]];
			const FAcRuntimeStaticMeshVertex& C = Classic.Vertices[Classic.Indices[First + 2]];
			// Keyed by the surface the payload's gems name: an alias's own surface stands for its base's.
			const uint32* BaseSurface = SurfaceMap ? SurfaceMap->Find(Range.SurfaceId) : nullptr;
			Triangles.Add({FVector(A.Position), FVector(B.Position), FVector(C.Position), A.Uv, B.Uv, C.Uv, Map,
				BaseSurface ? *BaseSurface : Range.SurfaceId, Section});
		}
	}
	if (Triangles.IsEmpty() || OutMap.BasePaletteId == 0)
	{
		OutMap = {};
		return false;
	}
	// The Classic triangles each payload triangle may take its index from, by key: a gem's own retail surface
	// (the crystal it replaces), or 0 for an ordinary triangle, which never takes a gem surface's index (an
	// authored collar nearer the retail crystal than the retail metal would otherwise show the crystal's
	// range). A key with no such Classic triangle falls back to all of them.
	TArray<uint32> GemSurfaces;
	for (const uint32 SurfaceId : TriangleSurfaces)
	{
		if (SurfaceId != 0)
		{
			GemSurfaces.AddUnique(SurfaceId);
		}
	}
	TMap<uint32, TArray<FAcClassicTriangle>> Candidates;
	if (!GemSurfaces.IsEmpty())
	{
		Candidates.Add(0, Triangles.FilterByPredicate([&GemSurfaces](const FAcClassicTriangle& Triangle)
		{
			return !GemSurfaces.Contains(Triangle.SurfaceId);
		}));
		for (const uint32 SurfaceId : GemSurfaces)
		{
			Candidates.Add(SurfaceId, Triangles.FilterByPredicate([SurfaceId](const FAcClassicTriangle& Triangle)
			{
				return Triangle.SurfaceId == SurfaceId;
			}));
		}
	}
	OutMap.Size = Size;
	OutMap.Indices.Init(FRegionMap::NoIndex, Size * Size);
	TBitArray<> Covered(false, Size * Size);
	TArray<int32> TexelSections;
	TexelSections.Init(INDEX_NONE, Size * Size);
	// Rasterize every payload triangle in its UV space; each covered texel takes the index of the
	// Classic surface nearest its 3D point.
	for (int32 Corner = 0; Corner + 2 < Payload.Indices.Num(); Corner += 3)
	{
		TConstArrayView<FAcClassicTriangle> Searched = Triangles;
		if (!Candidates.IsEmpty())
		{
			const TArray<FAcClassicTriangle>& Keyed = Candidates[TriangleSurfaces[Corner / 3]];
			if (!Keyed.IsEmpty())
			{
				Searched = Keyed;
			}
		}
		const FAcRuntimeStaticMeshVertex& A = Payload.Vertices[Payload.Indices[Corner]];
		const FAcRuntimeStaticMeshVertex& B = Payload.Vertices[Payload.Indices[Corner + 1]];
		const FAcRuntimeStaticMeshVertex& C = Payload.Vertices[Payload.Indices[Corner + 2]];
		const FVector2f Ta = A.Uv * Size;
		const FVector2f Tb = B.Uv * Size;
		const FVector2f Tc = C.Uv * Size;
		const float Area = (Tb.X - Ta.X) * (Tc.Y - Ta.Y) - (Tc.X - Ta.X) * (Tb.Y - Ta.Y);
		if (FMath::Abs(Area) < 1.0e-8f)
		{
			continue;
		}
		const int32 MinX = FMath::Clamp(FMath::FloorToInt32(FMath::Min3(Ta.X, Tb.X, Tc.X)), 0, Size - 1);
		const int32 MaxX = FMath::Clamp(FMath::CeilToInt32(FMath::Max3(Ta.X, Tb.X, Tc.X)), 0, Size - 1);
		const int32 MinY = FMath::Clamp(FMath::FloorToInt32(FMath::Min3(Ta.Y, Tb.Y, Tc.Y)), 0, Size - 1);
		const int32 MaxY = FMath::Clamp(FMath::CeilToInt32(FMath::Max3(Ta.Y, Tb.Y, Tc.Y)), 0, Size - 1);
		for (int32 Y = MinY; Y <= MaxY; ++Y)
		{
			for (int32 X = MinX; X <= MaxX; ++X)
			{
				const int32 Texel = Y * Size + X;
				if (Covered[Texel])
				{
					continue;
				}
				const FVector2f P(X + 0.5f, Y + 0.5f);
				const float W0 = ((Tb.X - P.X) * (Tc.Y - P.Y) - (Tc.X - P.X) * (Tb.Y - P.Y)) / Area;
				const float W1 = ((Tc.X - P.X) * (Ta.Y - P.Y) - (Ta.X - P.X) * (Tc.Y - P.Y)) / Area;
				const float W2 = 1.0f - W0 - W1;
				if (W0 < -1.0e-4f || W1 < -1.0e-4f || W2 < -1.0e-4f)
				{
					continue;
				}
				const FVector Point = FVector(A.Position) * W0 + FVector(B.Position) * W1 + FVector(C.Position) * W2;
				OutMap.Indices[Texel] = AcNearestClassicIndex(Point, Searched, TexelSections[Texel]);
				Covered[Texel] = true;
			}
		}
	}
	// Grow covered texels into the UV gutters so filtering at island edges finds a region.
	for (int32 Pass = 0; Pass < 4; ++Pass)
	{
		TArray<uint16> Grown = OutMap.Indices;
		TArray<int32> GrownSections = TexelSections;
		TBitArray<> GrownCovered = Covered;
		for (int32 Y = 0; Y < Size; ++Y)
		{
			for (int32 X = 0; X < Size; ++X)
			{
				if (Covered[Y * Size + X])
				{
					continue;
				}
				for (const FIntPoint Step : {FIntPoint(1, 0), FIntPoint(-1, 0), FIntPoint(0, 1), FIntPoint(0, -1)})
				{
					const int32 NeighbourX = X + Step.X;
					const int32 NeighbourY = Y + Step.Y;
					if (NeighbourX >= 0 && NeighbourY >= 0 && NeighbourX < Size && NeighbourY < Size &&
						Covered[NeighbourY * Size + NeighbourX])
					{
						Grown[Y * Size + X] = OutMap.Indices[NeighbourY * Size + NeighbourX];
						GrownSections[Y * Size + X] = TexelSections[NeighbourY * Size + NeighbourX];
						GrownCovered[Y * Size + X] = true;
						break;
					}
				}
			}
		}
		OutMap.Indices = MoveTemp(Grown);
		TexelSections = MoveTemp(GrownSections);
		Covered = MoveTemp(GrownCovered);
	}
	if (Colors && !Colors->DefaultColors.IsEmpty() && Colors->Width > 0 && Colors->Height > 0 &&
		Colors->BaseColor.Num() == Colors->Width * Colors->Height)
	{
		AcMatchRegionColors(OutMap, TexelSections, SectionMaps, *Colors);
	}
	return true;
}

// Each payload LOD's base colour as BGRA8 sRGB, by file path, for the CPU readers that still need its pixels (a worn
// garment's region unification, the item studio's regions view). Each image is on the heap so a pointer handed out
// survives the map growing; one that did not load stays empty, so it is not read again.
static TMap<FString, TUniquePtr<FImage>>& AcPayloadImages()
{
	static TMap<FString, TUniquePtr<FImage>> Images;
	return Images;
}

const FImage* AcItemReplacement::FindPayloadBaseColor(const FString& Directory, int32 Lod)
{
	TMap<FString, TUniquePtr<FImage>>& Images = AcPayloadImages();
	const FString MapDirectory = LodDirectory(Directory, Lod);
	const FString Path = FPaths::Combine(MapDirectory, TEXT("base-color.png"));
	TUniquePtr<FImage>* Image = Images.Find(Path);
	if (!Image)
	{
		Image = &Images.Add(Path, MakeUnique<FImage>());
		// A game build ships the baked .dds alone (#4394): its decoded pixels stand in for the PNG's.
		if (AcLoadPayloadMapPixels(MapDirectory, TEXT("base-color.png"), **Image))
		{
			(*Image)->ChangeFormat(ERawImageFormat::BGRA8, EGammaSpace::sRGB);
		}
		else
		{
			**Image = FImage();
		}
	}
	return (*Image)->SizeX > 0 && (*Image)->SizeY > 0 ? Image->Get() : nullptr;
}

// Pixels, each taken from Source's pixel for it (BuildSurfaceSwap) when Source covers them.
static TArray<FColor> AcSwappedPixels(TConstArrayView<FColor> Pixels, TConstArrayView<int32> Source)
{
	TArray<FColor> Swapped(Pixels.GetData(), Pixels.Num());
	if (Source.Num() == Swapped.Num())
	{
		for (int32 Pixel = 0; Pixel < Swapped.Num(); ++Pixel)
		{
			Swapped[Pixel] = Pixels[Source[Pixel]];
		}
	}
	return Swapped;
}

// An alias's surface tints as it draws under Retarget (texture overrides, old -> new). A mapped surface whose sections
// show an override texture looks like that texture, not its own: the Tumerok-war Assault weapons' clothing base swaps
// their red crystal for one that is blue by default, the base's colour, which their loot palette turns red. Such a
// surface takes its tint from the override's default colours (its palette index buffer through its default palette),
// so a payload already in the override's colours keeps them for the palette to recolour; an override without a
// palette index buffer leaves the surface unshifted.
static TMap<uint32, AcItemReplacement::FSurfaceTint> AcRetargetedTints(uint32 SetupId,
	const FAcRuntimeStaticMeshData& Classic, const FAcRuntimeStaticMeshCompose& Compose,
	const TMap<uint32, uint32>& Retarget, UAcRuntimeContentCacheDomain& Cache)
{
	using AcItemReplacement::FSurfaceTint;
	TMap<uint32, FSurfaceTint> Tints = AcItemReplacement::FindSurfaceTints(SetupId);
	const TMap<uint32, uint32>* SurfaceMap = AcItemReplacement::FindSurfaceMap(SetupId);
	if (!SurfaceMap || Retarget.IsEmpty() || Classic.Sections.Num() != Compose.Slots.Num())
	{
		return Tints;
	}
	// Per base surface, the default colours of every override its sections show; a surface any of whose overrides has
	// no colours to read is unknown.
	TMap<uint32, TArray<FColor>> OverrideTexels;
	TSet<uint32> Unknown;
	for (int32 Section = 0; Section < Compose.Slots.Num(); ++Section)
	{
		const uint32* Override = Retarget.Find(Compose.Slots[Section].Binding.TextureSourceId);
		const uint32* BaseSurface = Override ? SurfaceMap->Find(Classic.Sections[Section].SurfaceId) : nullptr;
		if (!BaseSurface)
		{
			continue;
		}
		// Held at once: the cache may drop the buffer on a later lookup.
		const FAcRuntimePaletteIndexMap* Map = Cache.FindRuntimePaletteIndexMap(*Override);
		const FAcPaletteIndices Indices = Map ? Map->Indices : FAcPaletteIndices();
		const FAcRuntimeDefaultPalette* Palette = Map ? Cache.FindRuntimeDefaultPalette(Map->BasePaletteId) : nullptr;
		if (Indices.IsEmpty() || !Palette || Palette->Colors.IsEmpty())
		{
			Unknown.Add(*BaseSurface);
			continue;
		}
		TArray<FColor>& Texels = OverrideTexels.FindOrAdd(*BaseSurface);
		for (const uint16 Index : Indices)
		{
			if (Index < Palette->Colors.Num())
			{
				const uint32 Argb = Palette->Colors[Index];
				Texels.Emplace(static_cast<uint8>(Argb >> 16), static_cast<uint8>(Argb >> 8), static_cast<uint8>(Argb),
					static_cast<uint8>(Argb >> 24));
			}
		}
	}
	for (const uint32 BaseSurface : Unknown)
	{
		Tints.Remove(BaseSurface);
	}
	for (const TPair<uint32, TArray<FColor>>& Texels : OverrideTexels)
	{
		FSurfaceTint Tint;
		if (!Unknown.Contains(Texels.Key) && AcItemReplacement::FindSurfaceTint(Texels.Key, Texels.Value, Tint))
		{
			Tints.Add(Texels.Key, Tint);
		}
		else
		{
			Tints.Remove(Texels.Key);
		}
	}
	return Tints;
}

// The region maps and their guides are this many texels on an edge; a base colour decodes its smallest mip at least
// this large to guide them.
static constexpr int32 AcRegionSize = 256;

// The palette-independent recolour inputs of one payload LOD (AcPrepareItem).
struct FAcItemLodPrep
{
	/** The base colour's full size, which the hue and swap maps share. */
	FIntPoint Size{0, 0};
	/** BuildSurfaceTintMap's map and table; empty when the LOD shifts no hue. */
	TArray<uint8> HueEntries;
	TArray<AcItemReplacement::FSurfaceTint> HueTable;
	/** BuildSurfaceSwap's source pixels; empty when nothing swaps. */
	TArray<int32> SwapSource;
	/** The palette regions; invalid when the prep has none. */
	AcItemRecolor::FRegions Regions;
};

struct FAcItemPrep
{
	TArray<FAcItemLodPrep> Lods;
	/** A base colour did not load: the item keeps its authored look. */
	bool bFailed = false;
	/** Some LOD has no surface to swap, though the overrides swap surfaces: none swaps. */
	bool bSwapFailed = false;
	/** Some LOD has no palette regions: under a palette the item keeps its authored colours. */
	bool bRegionsFailed = false;
};

// What AcPrepareItem reads, copied so that the game thread's caches may drop theirs while it runs.
struct FAcItemPrepInputs
{
	FString Directory;
	TArray<FAcRuntimeStaticMeshData> Lods;
	/** Per LOD, FindPayloadTriangleSurfaces' (empty when it names none). */
	TArray<TArray<uint32>> TriangleSurfaces;
	FAcRuntimeStaticMeshData Classic;
	TMap<uint32, uint32> Swaps;
	TMap<uint32, AcItemReplacement::FSurfaceTint> Tints;
	TOptional<TMap<uint32, uint32>> SurfaceMap;
	/** Build the palette regions as well, from SectionMaps (per Classic section, its palette index buffer or none) and
	 *  DefaultColors. */
	bool bRegions = false;
	TArray<TOptional<FAcRuntimePaletteIndexMap>> SectionMaps;
	TArray<uint32> DefaultColors;
	bool bMatchAuthoredColors = true;
};

// The recolour inputs of every LOD (#4408), off the game thread: the hue and swap maps at the base colour's size, and
// the palette regions, matched against the base colour as the hues and swaps draw it, at region size. Every LOD swaps,
// and recolours, or none does, so the item never changes look as it changes LOD.
static TSharedPtr<FAcItemPrep> AcPrepareItem(const FAcItemPrepInputs& In)
{
	using namespace AcItemReplacement;
	TSharedPtr<FAcItemPrep> Prep = MakeShared<FAcItemPrep>();
	const TMap<uint32, uint32>* SurfaceMap = In.SurfaceMap.IsSet() ? &In.SurfaceMap.GetValue() : nullptr;
	TArray<FImage> Guides;
	for (int32 Lod = 0; Lod < In.Lods.Num(); ++Lod)
	{
		FAcItemLodPrep& Out = Prep->Lods.AddDefaulted_GetRef();
		FImage& Guide = Guides.AddDefaulted_GetRef();
		// A game build ships the baked .dds alone (#4394): a mip near region size guides, decoded from it.
		if (!AcLoadPayloadMapPixels(LodDirectory(In.Directory, Lod), TEXT("base-color.png"), Guide, AcRegionSize,
			&Out.Size) || Guide.SizeX <= 0 || Guide.SizeY <= 0)
		{
			Prep->bFailed = true;
			return Prep;
		}
		Guide.ChangeFormat(ERawImageFormat::BGRA8, EGammaSpace::sRGB);
		if (!In.Tints.IsEmpty())
		{
			BuildSurfaceTintMap(In.Lods[Lod], In.TriangleSurfaces[Lod], In.Tints, Out.Size.X, Out.Size.Y, Out.HueEntries,
				Out.HueTable);
		}
	}
	if (!In.Swaps.IsEmpty())
	{
		for (int32 Lod = 0; Lod < In.Lods.Num(); ++Lod)
		{
			FAcItemLodPrep& Out = Prep->Lods[Lod];
			if (!BuildSurfaceSwap(In.Lods[Lod], In.TriangleSurfaces[Lod], In.Classic, In.Swaps, Out.Size.X, Out.Size.Y,
				Out.SwapSource, SurfaceMap))
			{
				Prep->bSwapFailed = true;
				for (FAcItemLodPrep& Each : Prep->Lods)
				{
					Each.SwapSource.Reset();
				}
				break;
			}
		}
	}
	if (!In.bRegions)
	{
		return Prep;
	}
	TArray<const FAcRuntimePaletteIndexMap*> SectionMaps;
	for (const TOptional<FAcRuntimePaletteIndexMap>& Map : In.SectionMaps)
	{
		SectionMaps.Add(Map.IsSet() ? &Map.GetValue() : nullptr);
	}
	const bool bSwaps = !Prep->bSwapFailed && !In.Swaps.IsEmpty();
	for (int32 Lod = 0; Lod < In.Lods.Num(); ++Lod)
	{
		// The guide as the hues and swaps draw the LOD, at its own size.
		const int32 Width = static_cast<int32>(Guides[Lod].SizeX);
		const int32 Height = static_cast<int32>(Guides[Lod].SizeY);
		const TArrayView64<FColor> GuidePixels = Guides[Lod].AsBGRA8();
		TArray<FColor> Pixels(GuidePixels.GetData(), static_cast<int32>(GuidePixels.Num()));
		if (!In.Tints.IsEmpty())
		{
			TintSurfaces(Pixels, Width, Height, In.Lods[Lod], In.TriangleSurfaces[Lod], In.Tints);
		}
		TArray<int32> Source;
		if (bSwaps && BuildSurfaceSwap(In.Lods[Lod], In.TriangleSurfaces[Lod], In.Classic, In.Swaps, Width, Height, Source,
			SurfaceMap))
		{
			Pixels = AcSwappedPixels(Pixels, Source);
		}
		FRegionColors Colors;
		Colors.BaseColor = Pixels;
		Colors.Width = Width;
		Colors.Height = Height;
		Colors.DefaultColors = In.DefaultColors;
		FRegionMap Map;
		const bool bBuiltMap = (!Colors.DefaultColors.IsEmpty() &&
			LoadAuthoredRegionMap(In.Directory, Lod, SectionMaps, AcRegionSize, Colors, Map)) ||
			BuildRegionMap(In.Lods[Lod], In.Classic, SectionMaps, In.TriangleSurfaces[Lod], AcRegionSize, Map, SurfaceMap,
				In.bMatchAuthoredColors && !Colors.DefaultColors.IsEmpty() ? &Colors : nullptr);
		if (!bBuiltMap || !AcItemRecolor::BuildRegions(Map, Pixels, Width, Height, Prep->Lods[Lod].Regions))
		{
			Prep->bRegionsFailed = true;
			break;
		}
	}
	return Prep;
}

// A prep as the materials bind it: its textures, made on the game thread once it is done. They are held weakly (the
// materials that draw them hold them), so a prep whose textures were collected is prepared again.
struct FAcItemPrepEntry
{
	UE::Tasks::TTask<TSharedPtr<FAcItemPrep>> Task;
	TSharedPtr<FAcItemPrep> Prep;
	struct FLodTextures
	{
		TWeakObjectPtr<UTexture2D> Hue;
		TWeakObjectPtr<UTexture2D> HueTable;
		TWeakObjectPtr<UTexture2D> Swap;
		TWeakObjectPtr<UTexture2D> Regions;
		float IndexScale = 255.0f;
	};
	TArray<FLodTextures> Textures;
	bool bTexturesBuilt = false;
};

static TMap<FString, FAcItemPrepEntry>& AcItemPreps()
{
	static TMap<FString, FAcItemPrepEntry> Preps;
	return Preps;
}

// Whether every texture Entry made is still alive.
static bool AcPrepTexturesAlive(const FAcItemPrepEntry& Entry)
{
	for (const FAcItemPrepEntry::FLodTextures& Lod : Entry.Textures)
	{
		for (const TWeakObjectPtr<UTexture2D>* Texture : {&Lod.Hue, &Lod.HueTable, &Lod.Swap, &Lod.Regions})
		{
			if (!Texture->IsExplicitlyNull() && !Texture->IsValid())
			{
				return false;
			}
		}
	}
	return true;
}

// The finished prep for Key, started from MakeInputs on first need. Null while it runs (bOutPending) and when it
// failed. Its CPU maps are dropped once their textures are made; the palette entries stay for the palette textures.
static const FAcItemPrepEntry* AcFindItemPrep(const FString& Key, TFunctionRef<FAcItemPrepInputs()> MakeInputs,
	bool& bOutPending)
{
	bOutPending = false;
	TMap<FString, FAcItemPrepEntry>& Preps = AcItemPreps();
	FAcItemPrepEntry* Entry = Preps.Find(Key);
	if (Entry && Entry->bTexturesBuilt && !AcPrepTexturesAlive(*Entry))
	{
		Preps.Remove(Key);
		Entry = nullptr;
	}
	if (!Entry)
	{
		Entry = &Preps.Add(Key);
		Entry->Task = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Inputs = MakeInputs()]()
		{
			return AcPrepareItem(Inputs);
		});
	}
	if (!Entry->Prep)
	{
		if (!Entry->Task.IsCompleted())
		{
			bOutPending = true;
			return nullptr;
		}
		Entry->Prep = Entry->Task.GetResult();
		Entry->Task = {};
	}
	if (!Entry->Prep || Entry->Prep->bFailed)
	{
		return nullptr;
	}
	if (!Entry->bTexturesBuilt)
	{
		Entry->bTexturesBuilt = true;
		for (FAcItemLodPrep& Lod : Entry->Prep->Lods)
		{
			FAcItemPrepEntry::FLodTextures& Textures = Entry->Textures.AddDefaulted_GetRef();
			if (!Lod.HueEntries.IsEmpty())
			{
				Textures.Hue = AcItemRecolor::CreateHueTexture(Lod.HueEntries, Lod.Size.X, Lod.Size.Y);
				Textures.HueTable = AcItemRecolor::CreateHueTableTexture(Lod.HueTable);
			}
			if (!Lod.SwapSource.IsEmpty())
			{
				Textures.Swap = AcItemRecolor::CreateSwapTexture(Lod.SwapSource, Lod.Size.X, Lod.Size.Y);
			}
			if (Lod.Regions.IsValid())
			{
				Textures.Regions = AcItemRecolor::CreateRegionsTexture(Lod.Regions, Textures.IndexScale);
			}
			Lod.HueEntries.Empty();
			Lod.SwapSource.Empty();
			Lod.Regions.Texels.Empty();
		}
	}
	return Entry;
}

// The cache entry of the materials built for Key (payload, Setup and texture overrides; palette hash) in Owner's world,
// one per material slot of the payload's mesh. Weak: the components that show them hold them.
using FAcItemMaterialsByKey = TMap<TPair<FString, uint32>, TArray<TWeakObjectPtr<UMaterialInstanceDynamic>>>;

static TMap<FObjectKey, FAcItemMaterialsByKey>& AcItemMaterialsByWorld()
{
	static TMap<FObjectKey, FAcItemMaterialsByKey> MaterialsByWorld;
	return MaterialsByWorld;
}

static TArray<TWeakObjectPtr<UMaterialInstanceDynamic>>& AcItemMaterialCache(const UObject& Owner,
	const TPair<FString, uint32>& Key)
{
	TMap<FObjectKey, FAcItemMaterialsByKey>& MaterialsByWorld = AcItemMaterialsByWorld();
	const FObjectKey World(Owner.GetWorld());
	if (!MaterialsByWorld.Contains(World))
	{
		for (auto It = MaterialsByWorld.CreateIterator(); It; ++It)
		{
			if (!It.Key().ResolveObjectPtr())
			{
				It.RemoveCurrent();
			}
		}
	}
	return MaterialsByWorld.FindOrAdd(World).FindOrAdd(Key);
}

// A cache entry's materials while every one is alive; empty otherwise.
static TArray<UMaterialInterface*> AcLiveMaterials(const TArray<TWeakObjectPtr<UMaterialInstanceDynamic>>& Cached)
{
	TArray<UMaterialInterface*> Materials;
	for (const TWeakObjectPtr<UMaterialInstanceDynamic>& Material : Cached)
	{
		if (!Material.IsValid())
		{
			return {};
		}
		Materials.Add(Material.Get());
	}
	return Materials;
}

// What a payload's recoloured materials draw: Prep's hues and swaps, and with bPalette (LiveColors over DefaultColors)
// its regions too.
struct FAcItemLook
{
	const FAcItemPrepEntry* Prep = nullptr;
	bool bHue = false;
	bool bSwap = false;
	bool bPalette = false;
	TConstArrayView<uint32> LiveColors;
	TConstArrayView<uint32> DefaultColors;
};

// The payload's materials, one per material slot of FindMesh's mesh, kept in Cached: each slot the authored one with the
// recolour Look draws (Shaders/Private/AcItemRecolor.ush) over the authored maps. Empty when the mesh or one of its
// materials does not load, or a master predates the recolour; empty with bOutPending while the mesh is prepared.
static TArray<UMaterialInterface*> AcBuildItemMaterials(const UObject& Owner, const FString& Directory,
	const FAcItemLook& Look, TArray<TWeakObjectPtr<UMaterialInstanceDynamic>>& Cached, bool& bOutPending)
{
	const TArray<FAcRuntimeStaticMeshData>* Lods = AcItemReplacement::FindPayloadLods(Directory);
	UStaticMesh* Mesh = AcItemReplacement::RequestMesh(Owner, Directory, bOutPending);
	if (!Lods || !Mesh || !Look.Prep || Lods->Num() != Look.Prep->Textures.Num())
	{
		return {};
	}
	int32 SlotCount = 0;
	for (const FAcRuntimeStaticMeshData& Lod : *Lods)
	{
		SlotCount += Lod.Sections.Num();
	}
	if (Mesh->GetStaticMaterials().Num() != SlotCount)
	{
		return {};
	}
	Cached.Reset();
	TArray<UMaterialInterface*> Materials;
	for (int32 Lod = 0; Lod < Lods->Num(); ++Lod)
	{
		const FAcItemPrepEntry::FLodTextures& Textures = Look.Prep->Textures[Lod];
		UTexture2D* Palette = nullptr;
		if (Look.bPalette)
		{
			Palette = AcItemRecolor::CreatePaletteTexture(AcItemRecolor::BuildPaletteTransforms(
				Look.Prep->Prep->Lods[Lod].Regions, Look.LiveColors, Look.DefaultColors));
		}
		// Every slot of the LOD (one per finish) takes the LOD's recolour in its own finish.
		int32 FirstSlot = 0;
		int32 SlotsInLod = 0;
		AcItemReplacement::FindLodSlots(Directory, Lod, FirstSlot, SlotsInLod);
		for (int32 Slot = FirstSlot; Slot < FirstSlot + SlotsInLod; ++Slot)
		{
			UMaterialInstanceDynamic* Authored = Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(Slot));
			if (!Authored || !Authored->Parent)
			{
				return {};
			}
			if (!AcItemRecolor::DrawsRecolor(*Authored->Parent))
			{
				static bool bReported = false;
				UE_CLOG(!bReported, LogAcObjectMirror, Warning, TEXT("AC_ITEM_REPLACEMENT %s predates the GPU recolour "
					"(rebuild it: ue/Tools/build_creature_pilot_material.py, build_item_crystal_material.py); "
					"recoloured items keep their authored look"), *Authored->Parent->GetPathName());
				bReported = true;
				return {};
			}
			UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(Authored->Parent, GetTransientPackage());
			Material->SetFlags(RF_Transient);
			Material->CopyMaterialUniformParameters(Authored);
			AcItemRecolor::SetHue(*Material, Look.bHue ? Textures.Hue.Get() : nullptr,
				Look.bHue ? Textures.HueTable.Get() : nullptr);
			AcItemRecolor::SetSwap(*Material, Look.bSwap ? Textures.Swap.Get() : nullptr);
			AcItemRecolor::SetPalette(*Material, Textures.Regions.Get(), Textures.IndexScale, Palette);
			Materials.Add(Material);
		}
	}
	for (UMaterialInterface* Material : Materials)
	{
		Cached.Add(CastChecked<UMaterialInstanceDynamic>(Material));
	}
	return Materials;
}

// Whether any LOD of Prep made the texture Member names.
static bool AcPrepHas(const FAcItemPrepEntry& Prep, TWeakObjectPtr<UTexture2D> FAcItemPrepEntry::FLodTextures::* Member)
{
	return Prep.Textures.ContainsByPredicate([Member](const FAcItemPrepEntry::FLodTextures& Lod)
	{
		return !(Lod.*Member).IsExplicitlyNull();
	});
}

// The prep inputs every recolour shares: the payload's LODs and triangle surfaces, the Classic mesh (when given) and
// the alias's surface map.
static FAcItemPrepInputs AcPrepInputs(const FString& Directory, const TArray<FAcRuntimeStaticMeshData>& Lods,
	const FAcRuntimeStaticMeshData* Classic, uint32 SetupId)
{
	FAcItemPrepInputs Inputs;
	Inputs.Directory = Directory;
	Inputs.Lods = Lods;
	for (int32 Lod = 0; Lod < Lods.Num(); ++Lod)
	{
		const TArray<uint32>* Surfaces = AcItemReplacement::FindPayloadTriangleSurfaces(Directory, Lod);
		Inputs.TriangleSurfaces.Add(Surfaces ? *Surfaces : TArray<uint32>());
	}
	if (Classic)
	{
		Inputs.Classic = *Classic;
	}
	if (const TMap<uint32, uint32>* SurfaceMap = AcItemReplacement::FindSurfaceMap(SetupId))
	{
		Inputs.SurfaceMap = *SurfaceMap;
	}
	return Inputs;
}

// The cache key of a Setup's materials without a palette: its payload, Setup and texture overrides (RegionKey).
static TPair<FString, uint32> AcUnpalettedKey(const FString& RegionKey)
{
	return TPair<FString, uint32>(RegionKey + TEXT("|no-palette"), 0);
}

// The prep key of the hues and swaps alone (no palette regions).
static FString AcLookPrepKey(const FString& RegionKey)
{
	return RegionKey + TEXT("|look");
}

TArray<UMaterialInterface*> AcItemReplacement::FindVariantMaterials(const UObject& Owner, const FString& Directory,
	uint32 SetupId, bool* bOutPending)
{
	if (bOutPending)
	{
		*bOutPending = false;
	}
	const TMap<uint32, FSurfaceTint>& Tints = FindSurfaceTints(SetupId);
	if (Tints.IsEmpty())
	{
		return {};
	}
	// Read off the game thread on first sight (#4526).
	bool bPayloadPending = false;
	if (!RequestPayload(Directory, bPayloadPending))
	{
		if (bOutPending)
		{
			*bOutPending = bPayloadPending;
		}
		return {};
	}
	const TArray<FAcRuntimeStaticMeshData>* Lods = FindPayloadLods(Directory);
	if (!Lods)
	{
		return {};
	}
	// The entry FindRecoloredMaterials fills for this Setup without texture overrides or a palette.
	const FString RegionKey = FString::Printf(TEXT("%s|%08X"), *Directory, SetupId);
	TArray<TWeakObjectPtr<UMaterialInstanceDynamic>>& Cached = AcItemMaterialCache(Owner, AcUnpalettedKey(RegionKey));
	TArray<UMaterialInterface*> Materials = AcLiveMaterials(Cached);
	if (!Materials.IsEmpty())
	{
		return Materials;
	}
	bool bPending = false;
	const FAcItemPrepEntry* Prep = AcFindItemPrep(AcLookPrepKey(RegionKey), [&]()
	{
		FAcItemPrepInputs Inputs = AcPrepInputs(Directory, *Lods, nullptr, SetupId);
		Inputs.Tints = Tints;
		return Inputs;
	}, bPending);
	if (bOutPending)
	{
		*bOutPending = bPending;
	}
	if (!Prep || !AcPrepHas(*Prep, &FAcItemPrepEntry::FLodTextures::Hue))
	{
		return {};
	}
	FAcItemLook Look;
	Look.Prep = Prep;
	Look.bHue = true;
	bool bMeshPending = false;
	Materials = AcBuildItemMaterials(Owner, Directory, Look, Cached, bMeshPending);
	if (bOutPending)
	{
		*bOutPending = bMeshPending;
	}
	return Materials;
}

void AcItemReplacement::ForgetPayloadMaps(const FString& Directory)
{
	// Maps are keyed by file path, preps and materials by "<directory>|...": both start with the directory.
	// A map handed out is only read within the frame (AcItemReplacement::ForgetPayload): keep this frame's, free older.
	// A prep still running finishes into nothing.
	static TArray<TPair<uint64, TUniquePtr<FImage>>> Retired;
	Retired.RemoveAll([](const TPair<uint64, TUniquePtr<FImage>>& Entry) { return Entry.Key != GFrameCounter; });
	const FString Files = Directory / TEXT("");
	const FString Keys = Directory + TEXT("|");
	for (auto It = AcPayloadImages().CreateIterator(); It; ++It)
	{
		if (It.Key().StartsWith(Files))
		{
			Retired.Emplace(GFrameCounter, MoveTemp(It.Value()));
			It.RemoveCurrent();
		}
	}
	for (auto It = AcItemPreps().CreateIterator(); It; ++It)
	{
		if (It.Key().StartsWith(Keys))
		{
			It.RemoveCurrent();
		}
	}
	for (TPair<FObjectKey, FAcItemMaterialsByKey>& World : AcItemMaterialsByWorld())
	{
		for (auto It = World.Value.CreateIterator(); It; ++It)
		{
			if (It.Key().Key.StartsWith(Keys))
			{
				It.RemoveCurrent();
			}
		}
	}
}

TArray<UMaterialInterface*> AcItemReplacement::FindRecoloredMaterials(const UObject& Owner, const FString& Directory,
	uint32 SetupId, const FAcRuntimeStaticMeshCompose& Compose, const TMap<uint32, uint32>& Retarget,
	TConstArrayView<uint32> LiveColors, uint32 PaletteHash, UAcRuntimeContentCacheDomain& Cache, bool bMatchAuthoredColors,
	bool* bOutPending)
{
	if (bOutPending)
	{
		*bOutPending = false;
	}
	// Per Setup drawing a payload (a base and its aliases each have their own Classic mesh and textures) and per set of
	// texture overrides on that mesh, one prep: the hues, swaps and per LOD (each LOD has its own unwrap) the palette
	// regions. A weenie can re-skin a section (the Morning Star's head), and the client then recolours the override
	// texture's palette indices, not the original's. The payload is read off the game thread on first sight (#4526).
	bool bPayloadPending = false;
	if (!RequestPayload(Directory, bPayloadPending))
	{
		if (bOutPending)
		{
			*bOutPending = bPayloadPending;
		}
		return {};
	}
	const TArray<FAcRuntimeStaticMeshData>* Lods = FindPayloadLods(Directory);
	const FAcRuntimeStaticMeshData* Classic = FindClassicMesh(SetupId);
	if (!Lods || !Classic)
	{
		return {};
	}
	// The compose belongs to whichever variant the mirror bound; its slots match the canonical sections only
	// when the variant re-poses the same surfaces. Otherwise try again with another.
	if (Classic->Sections.Num() != Compose.Slots.Num())
	{
		return {};
	}
	// The Setup and the texture overrides that apply to its sections, written out exactly: they key the preps and the
	// recoloured materials, so two Setups or override sets never share one.
	FString RegionKey = FString::Printf(TEXT("%s|%08X%s"), *Directory, SetupId,
		bMatchAuthoredColors ? TEXT("") : TEXT("|nearest"));
	TArray<uint32> SectionTextures;
	for (const FAcRuntimeSkeletalMaterialSlot& Slot : Compose.Slots)
	{
		SectionTextures.Add(Slot.Binding.TextureSourceId);
		if (const uint32* Override = Retarget.Find(Slot.Binding.TextureSourceId))
		{
			RegionKey += FString::Printf(TEXT("|%08X>%08X"), Slot.Binding.TextureSourceId, *Override);
		}
	}
	const TMap<uint32, uint32>* SurfaceMap = FindSurfaceMap(SetupId);
	// A Setup with materials draws a payload authored for exactly these textures (FindMaterialPayload): nothing to
	// swap or shift, only a palette to apply.
	const bool bMaterials = HasMaterials(SetupId);
	const TMap<uint32, uint32> Swaps =
		bMaterials ? TMap<uint32, uint32>() : FindSurfaceSwaps(*Classic, SectionTextures, Retarget, SurfaceMap);
	// An alias's hue-shifted surfaces come first, so the swaps move, and the palette recolours, the variant's look as
	// these overrides draw it.
	const TMap<uint32, FSurfaceTint> Tints = bMaterials ? TMap<uint32, FSurfaceTint>()
		: AcRetargetedTints(SetupId, *Classic, Compose, Retarget, Cache);
	const TMap<uint32, FSurfaceTint>& OwnTints = FindSurfaceTints(SetupId);
	const bool bOverridesShift = Tints.Num() != OwnTints.Num() || Tints.Num() != Algo::CountIf(Tints,
		[&OwnTints](const TPair<uint32, FSurfaceTint>& Tint)
		{
			const FSurfaceTint* Own = OwnTints.Find(Tint.Key);
			return Own && Own->VariantHue == Tint.Value.VariantHue;
		});
	if (bOverridesShift)
	{
		static TSet<FString> Reported;
		bool bReported = false;
		Reported.Add(RegionKey, &bReported);
		if (!bReported)
		{
			FString Names;
			for (const TPair<uint32, FSurfaceTint>& Tint : Tints)
			{
				Names += FString::Printf(TEXT(" 0x%08X hue %.0f->%.0f"), Tint.Key, Tint.Value.BaseHue, Tint.Value.VariantHue);
			}
			UE_LOG(LogAcObjectMirror, Log, TEXT("AC_ITEM_REPLACEMENT %s: under its texture overrides it shifts%s"),
				*RegionKey, Names.IsEmpty() ? TEXT(" nothing") : *Names);
		}
	}
	// The palette tint, when there is one to apply. Each section's palette index buffer is its current texture's: an
	// override's own buffer, or none when the override texture is unpaletted (the section then keeps its authored
	// colour, as Classic keeps its flat override). Override buffers are copied at once: the cache may drop them on a
	// later lookup.
	TArray<TOptional<FAcRuntimePaletteIndexMap>> SectionMaps;
	const FAcRuntimeDefaultPalette* Default = nullptr;
	if (!LiveColors.IsEmpty())
	{
		SectionMaps.Reserve(Compose.Slots.Num());
		TArray<const FAcRuntimePaletteIndexMap*> MapPointers;
		for (const FAcRuntimeSkeletalMaterialSlot& Slot : Compose.Slots)
		{
			const FAcRuntimePaletteIndexMap* Map = Compose.IndexMaps.IsValidIndex(Slot.PaletteIndexMap)
				? &Compose.IndexMaps[Slot.PaletteIndexMap] : nullptr;
			if (const uint32* Override = Retarget.Find(Slot.Binding.TextureSourceId))
			{
				Map = Cache.FindRuntimePaletteIndexMap(*Override);
			}
			TOptional<FAcRuntimePaletteIndexMap>& Copy = SectionMaps.AddDefaulted_GetRef();
			if (Map)
			{
				Copy = *Map;
			}
			MapPointers.Add(Copy.IsSet() ? &Copy.GetValue() : nullptr);
		}
		// The regions match the authored colours against the default palette, so they wait for it.
		const uint32 PaletteId = FindRegionPaletteId(MapPointers);
		Default = PaletteId != 0 ? Cache.FindRuntimeDefaultPalette(PaletteId) : nullptr;
		if (PaletteId != 0 && (!Default || Default->Colors.IsEmpty()))
		{
			if (bOutPending)
			{
				*bOutPending = true;
			}
			return {};
		}
	}
	const bool bWantsPalette = Default != nullptr;
	if (!bWantsPalette && Swaps.IsEmpty() && Tints.IsEmpty())
	{
		return {};
	}
	// One recoloured material per slot, per world, payload, override set and palette (none, for the tints and swaps
	// alone).
	const TPair<FString, uint32> MaterialKey =
		bWantsPalette ? TPair<FString, uint32>(RegionKey, PaletteHash) : AcUnpalettedKey(RegionKey);
	TArray<TWeakObjectPtr<UMaterialInstanceDynamic>>& Cached = AcItemMaterialCache(Owner, MaterialKey);
	TArray<UMaterialInterface*> Materials = AcLiveMaterials(Cached);
	if (!Materials.IsEmpty())
	{
		return Materials;
	}
	bool bPending = false;
	const FAcItemPrepEntry* Prep = AcFindItemPrep(bWantsPalette ? RegionKey : AcLookPrepKey(RegionKey), [&]()
	{
		FAcItemPrepInputs Inputs = AcPrepInputs(Directory, *Lods, Classic, SetupId);
		Inputs.Swaps = Swaps;
		Inputs.Tints = Tints;
		Inputs.bRegions = bWantsPalette;
		Inputs.bMatchAuthoredColors = bMatchAuthoredColors;
		if (bWantsPalette)
		{
			Inputs.SectionMaps = SectionMaps;
			Inputs.DefaultColors = Default->Colors;
		}
		return Inputs;
	}, bPending);
	if (bOutPending)
	{
		*bOutPending = bPending;
	}
	if (!Prep)
	{
		return {};
	}
	static TSet<FString> Reported;
	bool bReported = false;
	Reported.Add(RegionKey, &bReported);
	if (!bReported && Prep->Prep->bSwapFailed)
	{
		UE_LOG(LogAcObjectMirror, Log, TEXT("AC_ITEM_REPLACEMENT %s: some LOD has no surface to swap; %s keeps its "
			"authored surfaces"), *Directory, *RegionKey);
	}
	if (!bReported && bWantsPalette && Prep->Prep->bRegionsFailed)
	{
		UE_LOG(LogAcObjectMirror, Log, TEXT("AC_ITEM_REPLACEMENT %s keeps its authored colours (no palette regions)"),
			*Directory);
	}
	FAcItemLook Look;
	Look.Prep = Prep;
	Look.bHue = AcPrepHas(*Prep, &FAcItemPrepEntry::FLodTextures::Hue);
	Look.bSwap = AcPrepHas(*Prep, &FAcItemPrepEntry::FLodTextures::Swap);
	Look.bPalette = bWantsPalette && !Prep->Prep->bRegionsFailed;
	if (Look.bPalette)
	{
		Look.LiveColors = LiveColors;
		Look.DefaultColors = Default->Colors;
	}
	if (!Look.bPalette && !Look.bHue && !Look.bSwap)
	{
		return {};
	}
	bool bMeshPending = false;
	Materials = AcBuildItemMaterials(Owner, Directory, Look, Cached, bMeshPending);
	if (bOutPending)
	{
		*bOutPending = bMeshPending;
	}
	return Materials;
}
