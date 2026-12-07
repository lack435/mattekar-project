// FAcWaterArtifactPair::Parse: the ACWB/ACWT pair parser and its per-section validators, split
// out of AcWaterArtifacts.cpp. The binary-format helpers it shares with the other water artifact
// parsers are declared in AcWaterArtifactsInternal.h.

#include "AcWaterArtifacts.h"
#include "AcWaterArtifactsInternal.h"

#include <openssl/sha.h>

#include <cmath>
#include <initializer_list>

namespace AcWaterArtifactsPrivate
{
static constexpr uint32 AcwbMagic = 0x42574341u;
static constexpr uint32 AcwtMagic = 0x54574341u;
static constexpr uint32 BodyBytes = 200u;
static constexpr uint32 RegionBytes = 176u;
static constexpr uint32 TileIndexBytes = 152u;
static constexpr uint32 AdjacencyBytes = 104u;
static constexpr uint32 CoverageBytes = 80u;
static constexpr uint32 TileMetaBytes = 184u;
static constexpr uint32 VertexBytes = 32u;
static constexpr uint32 TriangleBytes = 16u;
static constexpr uint32 SeamBytes = 52u;
static constexpr uint32 FlowBytes = 16u;

static int16 ReadI16(const uint8* Data)
{
	return static_cast<int16>(ReadU16(Data));
}

static void HashPart(SHA256_CTX& Context, const uint8* Data, uint32 Count)
{
	uint8 Length[4]{
		static_cast<uint8>(Count), static_cast<uint8>(Count >> 8),
		static_cast<uint8>(Count >> 16), static_cast<uint8>(Count >> 24),
	};
	SHA256_Update(&Context, Length, sizeof(Length));
	SHA256_Update(&Context, Data, Count);
}

static FAcWaterDigest DomainHash(
	const ANSICHAR* Domain, std::initializer_list<TConstArrayView<uint8>> Parts)
{
	FAcWaterDigest Result;
	SHA256_CTX Context;
	SHA256_Init(&Context);
	SHA256_Update(&Context, Domain, FCStringAnsi::Strlen(Domain) + 1);
	for (TConstArrayView<uint8> Part : Parts)
	{
		HashPart(Context, Part.GetData(), static_cast<uint32>(Part.Num()));
	}
	SHA256_Final(Result.Bytes.GetData(), &Context);
	return Result;
}

static TConstArrayView<uint8> DigestView(const FAcWaterDigest& Digest)
{
	return MakeArrayView(Digest.Bytes.GetData(), Digest.Bytes.Num());
}

static int32 RoundHalfAwayFromZero(double Value)
{
	const double Magnitude = std::floor(std::abs(Value) + 0.5);
	return static_cast<int32>(Value < 0.0 ? -Magnitude : Magnitude);
}

static bool IsCanonicalOctahedral(int16 EncodedX, int16 EncodedY)
{
	if (EncodedX == MIN_int16 || EncodedY == MIN_int16)
	{
		return false;
	}
	double X = static_cast<double>(EncodedX) / 32767.0;
	double Y = static_cast<double>(EncodedY) / 32767.0;
	double Z = 1.0 - std::abs(X) - std::abs(Y);
	if (Z < 0.0)
	{
		const double OldX = X;
		X = (1.0 - std::abs(Y)) * (OldX >= 0.0 ? 1.0 : -1.0);
		Y = (1.0 - std::abs(OldX)) * (Y >= 0.0 ? 1.0 : -1.0);
	}
	const double Length = std::sqrt(X * X + Y * Y + Z * Z);
	if (!(Length > 0.0))
	{
		return false;
	}
	X /= Length;
	Y /= Length;
	Z /= Length;
	const double Denominator = std::abs(X) + std::abs(Y) + std::abs(Z);
	double Ox = X / Denominator;
	double Oy = Y / Denominator;
	if (Z < 0.0)
	{
		const double OldOx = Ox;
		Ox = (1.0 - std::abs(Oy)) * (OldOx >= 0.0 ? 1.0 : -1.0);
		Oy = (1.0 - std::abs(OldOx)) * (Oy >= 0.0 ? 1.0 : -1.0);
	}
	const int32 ReencodedX = FMath::Clamp(RoundHalfAwayFromZero(Ox * 32767.0), -32767, 32767);
	const int32 ReencodedY = FMath::Clamp(RoundHalfAwayFromZero(Oy * 32767.0), -32767, 32767);
	return ReencodedX == EncodedX && ReencodedY == EncodedY;
}

// The cross-section working tables FAcWaterArtifactPair::Parse builds from the ACWB body and
// region passes and reads back in the tile, adjacency, and coverage passes.
struct FAcWaterPairParseTables
{
	TSet<FAcWaterDigest> BodyIds;
	TSet<FAcWaterDigest> ClaimedIds;
	TArray<FAcWaterDigest> BodyOrder;
	TArray<uint8> BodyClasses;
	TArray<uint32> RegionOwners;
	TArray<uint64> BodyValidSamples;
	TMap<FAcWaterDigest, uint32> RegionIndices;
	TArray<FAcWaterDigest> RegionIds;
	TArray<FAcWaterOwnershipRegionV1> OwnershipRegions;
	TArray<uint32> TileOwners;
};

static bool ParseAcWaterPairBodies(
	const uint8* Acwb, const FSection (&AcwbSections)[5],
	const FAcWaterArtifactIdentities& AcwbIdentities, FAcWaterPairParseTables& OutTables,
	FString& OutError)
{
	const FSection& BodySection = AcwbSections[0];
	const FSection& RegionSection = AcwbSections[1];
	OutTables.RegionOwners.Init(MAX_uint32, static_cast<int32>(RegionSection.Count));
	OutTables.BodyValidSamples.SetNum(static_cast<int32>(BodySection.Count));
	FAcWaterDigest PriorBody;
	bool bHaveBody = false;
	for (uint32 Index = 0; Index < BodySection.Count; ++Index)
	{
		const uint8* Row = Acwb + BodySection.Offset + Index * BodyBytes;
		const FAcWaterDigest BodyId = ReadDigest(Row);
		const uint8 BodyClass = Row[80];
		const uint8 EvidenceClass = Row[81];
		const uint8 Route = Row[82];
		const uint8 Owner = Row[83];
		const uint32 FirstRegion = ReadU32(Row + 192);
		const uint32 RegionCount = ReadU32(Row + 196);
		uint8 IdentityTail[48];
		FMemory::Memcpy(IdentityTail, Row + 32, 48);
		const FAcWaterDigest Expected = DomainHash(
			"MattekarWaterBodyV1",
			{DigestView(AcwbIdentities.Source), DigestView(AcwbIdentities.Registry),
				DigestView(AcwbIdentities.Classifier), MakeArrayView(IdentityTail + 32, 16),
				MakeArrayView(IdentityTail, 32)});
		if (BodyId.IsZero() || (bHaveBody && !(PriorBody < BodyId)) || !(BodyId == Expected) ||
			BodyClass < 1 || (BodyClass > 7 && BodyClass != 255) ||
			EvidenceClass < 1 || (EvidenceClass > 4 && EvidenceClass != 255) ||
			Route > 1 || Owner > 1 || ((Route == 1) != (Owner == 1)) ||
			ReadU32(Row + 84) != 0 || ReadDigest(Row + 128).IsZero() ||
			ReadDigest(Row + 160).IsZero() || FirstRegion > RegionSection.Count ||
			RegionCount > RegionSection.Count - FirstRegion ||
			(RegionCount == 0 && FirstRegion != RegionSection.Count))
		{
			Fail(OutError, TEXT("ACWB body identity, class, owner, or region span is invalid"));
			return false;
		}
		for (uint32 RegionIndex = FirstRegion; RegionIndex < FirstRegion + RegionCount; ++RegionIndex)
		{
			if (OutTables.RegionOwners[RegionIndex] != MAX_uint32)
			{
				Fail(OutError, TEXT("ACWB body region spans overlap"));
				return false;
			}
			OutTables.RegionOwners[RegionIndex] = Index;
		}
		OutTables.BodyIds.Add(BodyId);
		OutTables.ClaimedIds.Add(BodyId);
		OutTables.BodyOrder.Add(BodyId);
		OutTables.BodyClasses.Add(BodyClass);
		OutTables.BodyValidSamples[Index] = ReadU64(Row + 88);
		PriorBody = BodyId;
		bHaveBody = true;
	}
	if (OutTables.RegionOwners.Contains(MAX_uint32))
	{
		Fail(OutError, TEXT("ACWB body regions are not an exact partition"));
		return false;
	}
	return true;
}

static bool ParseAcWaterPairRegions(
	const uint8* Acwb, const FSection (&AcwbSections)[5],
	const FAcWaterArtifactIdentities& AcwbIdentities, FAcWaterPairParseTables& OutTables,
	FString& OutError)
{
	const FSection& BodySection = AcwbSections[0];
	const FSection& RegionSection = AcwbSections[1];
	const FSection& TileSection = AcwbSections[2];
	OutTables.RegionIds.SetNum(static_cast<int32>(RegionSection.Count));
	OutTables.OwnershipRegions.SetNum(static_cast<int32>(RegionSection.Count));
	OutTables.TileOwners.Init(MAX_uint32, static_cast<int32>(TileSection.Count));
	uint32 TileCursor = 0;
	TArray<uint64> RegionValidSamples;
	RegionValidSamples.SetNum(static_cast<int32>(RegionSection.Count));
	TArray<uint64> BodyRegionSampleTotals;
	BodyRegionSampleTotals.Init(0, static_cast<int32>(BodySection.Count));
	FAcWaterDigest PriorRegionBody;
	FAcWaterDigest PriorRegion;
	bool bHaveRegion = false;
	for (uint32 Index = 0; Index < RegionSection.Count; ++Index)
	{
		const uint8* Row = Acwb + RegionSection.Offset + Index * RegionBytes;
		const FAcWaterDigest RegionId = ReadDigest(Row);
		const FAcWaterDigest BodyId = ReadDigest(Row + 32);
		const int32 RegionX = ReadI32(Row + 64);
		const int32 RegionY = ReadI32(Row + 68);
		const uint32 FirstTile = ReadU32(Row + 80);
		const uint32 TileCount = ReadU32(Row + 84);
		uint8 Coordinates[8];
		FMemory::Memcpy(Coordinates, Row + 64, 8);
		const FAcWaterDigest Expected = DomainHash(
			"MattekarWaterRegionV1",
			{DigestView(BodyId), MakeArrayView(Coordinates, 8),
				DigestView(AcwbIdentities.Mesher), DigestView(AcwbIdentities.Recipe)});
		const bool bSorted = !bHaveRegion || PriorRegionBody < BodyId ||
			(PriorRegionBody == BodyId && PriorRegion < RegionId);
		const uint32 SourceLandblock = ReadU32(Row + 72);
		if (!OutTables.BodyIds.Contains(BodyId) || OutTables.ClaimedIds.Contains(RegionId) ||
			OutTables.RegionOwners[Index] == MAX_uint32 ||
			!(OutTables.BodyOrder[OutTables.RegionOwners[Index]] == BodyId) || !bSorted || !(RegionId == Expected) ||
			SourceLandblock > 0xFEFEu || (SourceLandblock >> 8) > 0xFEu ||
			(SourceLandblock & 0xFFu) > 0xFEu || ReadU32(Row + 76) != 1 ||
			TileCount != 1 || FirstTile != TileCursor ||
			FirstTile >= TileSection.Count || ReadU32(Row + 88) != Index ||
			ReadU32(Row + 92) != 1 ||
			ReadDigest(Row + 112).IsZero() || ReadDigest(Row + 144).IsZero())
		{
			Fail(OutError, TEXT("ACWB region identity, ordering, owner, or tile span is invalid"));
			return false;
		}
		(void)RegionX;
		(void)RegionY;
		OutTables.RegionIndices.Add(RegionId, Index);
		OutTables.ClaimedIds.Add(RegionId);
		OutTables.RegionIds[Index] = RegionId;
		FAcWaterOwnershipRegionV1& OwnershipRegion = OutTables.OwnershipRegions[Index];
		OwnershipRegion.RegionId = RegionId;
		OwnershipRegion.BodyId = BodyId;
		OwnershipRegion.SourceLandblock = SourceLandblock;
		OwnershipRegion.BodyIndex = OutTables.RegionOwners[Index];
		OwnershipRegion.RegionIndex = Index;
		OwnershipRegion.TileIndex = FirstTile;
		OwnershipRegion.BodyClass = OutTables.BodyClasses[OutTables.RegionOwners[Index]];
		RegionValidSamples[Index] = ReadU64(Row + 96);
		const uint32 BodyIndex = OutTables.RegionOwners[Index];
		if (RegionValidSamples[Index] > MAX_uint64 - BodyRegionSampleTotals[BodyIndex])
		{
			Fail(OutError, TEXT("ACWB body sample denominator overflows u64"));
			return false;
		}
		BodyRegionSampleTotals[BodyIndex] += RegionValidSamples[Index];
		OutTables.TileOwners[FirstTile] = Index;
		PriorRegionBody = BodyId;
		PriorRegion = RegionId;
		bHaveRegion = true;
		TileCursor += TileCount;
	}
	if (TileCursor != TileSection.Count)
	{
		Fail(OutError, TEXT("ACWB region tiles are not an exact partition"));
		return false;
	}
	for (uint32 BodyIndex = 0; BodyIndex < BodySection.Count; ++BodyIndex)
	{
		if (BodyRegionSampleTotals[BodyIndex] != OutTables.BodyValidSamples[BodyIndex])
		{
			Fail(OutError, TEXT("ACWB body sample denominator disagrees with its regions"));
			return false;
		}
	}
	return true;
}

static bool ValidateAcWaterPairTileTriangles(
	const uint8* TriangleSpan, uint32 TriangleCount, uint32 FirstVertex, uint32 VertexCount,
	FString& OutError)
{
	uint32 PriorTriangle[3]{};
	bool bHaveTriangle = false;
	for (uint32 TriangleIndex = 0; TriangleIndex < TriangleCount; ++TriangleIndex)
	{
		const uint8* Triangle = TriangleSpan + TriangleIndex * TriangleBytes;
		const uint32 A = ReadU32(Triangle);
		const uint32 B = ReadU32(Triangle + 4);
		const uint32 C = ReadU32(Triangle + 8);
		uint32 SortedTriangle[3]{A, B, C};
		if (SortedTriangle[0] > SortedTriangle[1]) Swap(SortedTriangle[0], SortedTriangle[1]);
		if (SortedTriangle[1] > SortedTriangle[2]) Swap(SortedTriangle[1], SortedTriangle[2]);
		if (SortedTriangle[0] > SortedTriangle[1]) Swap(SortedTriangle[0], SortedTriangle[1]);
		const bool bCanonical = !bHaveTriangle || PriorTriangle[0] < SortedTriangle[0] ||
			(PriorTriangle[0] == SortedTriangle[0] && (PriorTriangle[1] < SortedTriangle[1] ||
				(PriorTriangle[1] == SortedTriangle[1] && PriorTriangle[2] <= SortedTriangle[2])));
		if (A < FirstVertex || A >= FirstVertex + VertexCount ||
			B < FirstVertex || B >= FirstVertex + VertexCount ||
			C < FirstVertex || C >= FirstVertex + VertexCount || !bCanonical)
		{
			Fail(OutError, TEXT("ACWT triangle references a vertex outside its tile or is unsorted"));
			return false;
		}
		FMemory::Memcpy(PriorTriangle, SortedTriangle, sizeof(PriorTriangle));
		bHaveTriangle = true;
	}
	return true;
}

static bool ValidateAcWaterPairTileSeams(
	const uint8* VertexSpan, const uint8* SeamSpan, uint32 VertexCount, uint32 SeamCount,
	const FAcWaterDigest& TileId, FString& OutError)
{
	if (SeamCount != VertexCount)
	{
		Fail(OutError, TEXT("ACWT seam span does not close over tile vertices"));
		return false;
	}
	for (uint32 VertexIndex = 0; VertexIndex < VertexCount; ++VertexIndex)
	{
		const uint8* Vertex = VertexSpan + VertexIndex * VertexBytes;
		const uint8* Seam = SeamSpan + VertexIndex * SeamBytes;
		if (FMemory::Memcmp(Vertex, Seam, 20) != 0 || !(ReadDigest(Seam + 20) == TileId) ||
			!IsCanonicalOctahedral(ReadI16(Vertex + 24), ReadI16(Vertex + 26)) ||
			ReadU32(Vertex + 28) != 0)
		{
			Fail(OutError, TEXT("ACWT seam vertices or vertex flags are invalid"));
			return false;
		}
		if (VertexIndex > 0)
		{
			const uint8* Previous = Seam - SeamBytes;
			const bool bOrdered = ReadU64(Previous) < ReadU64(Seam) ||
				(ReadU64(Previous) == ReadU64(Seam) &&
					(ReadI32(Previous + 8) < ReadI32(Seam + 8) ||
						(ReadI32(Previous + 8) == ReadI32(Seam + 8) &&
							(ReadI32(Previous + 12) < ReadI32(Seam + 12) ||
								(ReadI32(Previous + 12) == ReadI32(Seam + 12) &&
									ReadI32(Previous + 16) <= ReadI32(Seam + 16))))));
			if (!bOrdered)
			{
				Fail(OutError, TEXT("ACWT seam vertices are not canonical within the tile"));
				return false;
			}
		}
	}
	return true;
}

static bool ValidateAcWaterPairTileFlows(
	const uint8* Acwt, const FSection& FlowSection, uint32 FirstFlow, uint32 FlowCount,
	FString& OutError)
{
	for (uint32 FlowIndex = 0; FlowIndex < FlowCount; ++FlowIndex)
	{
		const uint8* Flow = Acwt + FlowSection.Offset +
			static_cast<uint64>(FirstFlow + FlowIndex) * FlowBytes;
		const uint32 Confidence = ReadU32(Flow + 8);
		if (Confidence > 1000000u || ReadU32(Flow + 12) != 0 ||
			(Confidence < 750000u && (ReadI32(Flow) != 0 || ReadI32(Flow + 4) != 0)))
		{
			Fail(OutError, TEXT("ACWT flow confidence or fallback is invalid"));
			return false;
		}
	}
	return true;
}

static bool ParseAcWaterPairTiles(
	const uint8* Acwb, const uint8* Acwt, const FSection (&AcwbSections)[5],
	const FSection (&AcwtSections)[5], const FAcWaterArtifactIdentities& AcwbIdentities,
	FAcWaterPairParseTables& OutTables, TMap<FAcWaterDigest, FAcWaterTilePayload>& OutTiles,
	TArray<FAcWaterOwnershipRegionV1>& OutOwnershipRegions, FString& OutError)
{
	const FSection& RegionSection = AcwbSections[1];
	const FSection& TileSection = AcwbSections[2];
	const FSection& MetaSection = AcwtSections[0];
	const FSection& VertexSection = AcwtSections[1];
	const FSection& TriangleSection = AcwtSections[2];
	const FSection& SeamSection = AcwtSections[3];
	const FSection& FlowSection = AcwtSections[4];
	uint32 VertexCursor = 0;
	uint32 TriangleCursor = 0;
	uint32 SeamCursor = 0;
	uint32 FlowCursor = 0;
	FAcWaterDigest PriorTileBody;
	FAcWaterDigest PriorTileRegion;
	FAcWaterDigest PriorTile;
	bool bHaveTile = false;
	for (uint32 Index = 0; Index < TileSection.Count; ++Index)
	{
		const uint8* Row = Acwb + TileSection.Offset + Index * TileIndexBytes;
		const uint8* Meta = Acwt + MetaSection.Offset + Index * TileMetaBytes;
		const FAcWaterDigest TileId = ReadDigest(Row);
		const FAcWaterDigest RegionId = ReadDigest(Row + 32);
		if (OutTables.TileOwners[Index] == MAX_uint32 || !(OutTables.RegionIds[OutTables.TileOwners[Index]] == RegionId))
		{
			Fail(OutError, TEXT("ACWB tile is outside its owning region span"));
			return false;
		}
		const int32 TileX = ReadI32(Row + 64);
		const int32 TileY = ReadI32(Row + 68);
		uint8 Coordinates[8];
		FMemory::Memcpy(Coordinates, Row + 64, 8);
		const FAcWaterDigest Expected = DomainHash(
			"MattekarWaterTileV1",
			{DigestView(RegionId), MakeArrayView(Coordinates, 8),
				DigestView(AcwbIdentities.Mesher), DigestView(AcwbIdentities.Recipe)});
		const uint32 RegionIndex = OutTables.RegionIndices[RegionId];
		const FAcWaterDigest BodyId = ReadDigest(Acwb + RegionSection.Offset + RegionIndex * RegionBytes + 32);
		const bool bSorted = !bHaveTile || PriorTileBody < BodyId ||
			(PriorTileBody == BodyId && (PriorTileRegion < RegionId ||
				(PriorTileRegion == RegionId && PriorTile < TileId)));
		if (OutTables.ClaimedIds.Contains(TileId) || !bSorted || !(TileId == Expected) ||
			ReadU32(Row + 72) != Index ||
			ReadU32(Row + 76) > 65536u || ReadU32(Row + 80) > 131072u ||
			ReadDigest(Row + 88).IsZero() || ReadDigest(Row + 120).IsZero() ||
			!(ReadDigest(Meta) == TileId) || !(ReadDigest(Meta + 32) == RegionId) ||
			ReadI32(Meta + 64) > ReadI32(Meta + 76) ||
			ReadI32(Meta + 68) > ReadI32(Meta + 80) ||
			ReadI32(Meta + 72) > ReadI32(Meta + 84))
		{
			Fail(OutError, TEXT("ACWB tile identity, ordering, caps, or ACWT metadata link is invalid"));
			return false;
		}
		(void)TileX;
		(void)TileY;
		const uint32 FirstVertex = ReadU32(Meta + 88);
		const uint32 VertexCount = ReadU32(Meta + 92);
		const uint32 FirstTriangle = ReadU32(Meta + 96);
		const uint32 TriangleCount = ReadU32(Meta + 100);
		const uint32 FirstSeam = ReadU32(Meta + 104);
		const uint32 SeamCount = ReadU32(Meta + 108);
		const uint32 FirstFlow = ReadU32(Meta + 112);
		const uint32 FlowCount = ReadU32(Meta + 116);
		if (FirstVertex != VertexCursor || VertexCount != ReadU32(Row + 76) ||
			FirstTriangle != TriangleCursor || TriangleCount != ReadU32(Row + 80) ||
			FirstSeam != SeamCursor || FirstFlow != FlowCursor ||
			FirstVertex > VertexSection.Count || VertexCount > VertexSection.Count - FirstVertex ||
			FirstTriangle > TriangleSection.Count ||
			TriangleCount > TriangleSection.Count - FirstTriangle ||
			FirstSeam > SeamSection.Count || SeamCount > SeamSection.Count - FirstSeam ||
			FirstFlow > FlowSection.Count || FlowCount > FlowSection.Count - FirstFlow)
		{
			Fail(OutError, TEXT("ACWT tile payload spans are invalid or noncanonical"));
			return false;
		}
		const uint8* VertexSpan = Acwt + VertexSection.Offset +
			static_cast<uint64>(FirstVertex) * VertexBytes;
		const uint8* TriangleSpan = Acwt + TriangleSection.Offset +
			static_cast<uint64>(FirstTriangle) * TriangleBytes;
		if (!(ReadDigest(Meta + 120) == HashBytes(VertexSpan, static_cast<uint64>(VertexCount) * VertexBytes)) ||
			!(ReadDigest(Meta + 152) == HashBytes(TriangleSpan, static_cast<uint64>(TriangleCount) * TriangleBytes)))
		{
			Fail(OutError, TEXT("ACWT tile vertex or triangle digest does not reproduce"));
			return false;
		}
		if (!ValidateAcWaterPairTileTriangles(
				TriangleSpan, TriangleCount, FirstVertex, VertexCount, OutError))
		{
			return false;
		}
		const uint8* SeamSpan = Acwt + SeamSection.Offset +
			static_cast<uint64>(FirstSeam) * SeamBytes;
		if (!ValidateAcWaterPairTileSeams(
				VertexSpan, SeamSpan, VertexCount, SeamCount, TileId, OutError) ||
			!ValidateAcWaterPairTileFlows(Acwt, FlowSection, FirstFlow, FlowCount, OutError))
		{
			return false;
		}
		FAcWaterTilePayload Payload;
		Payload.TileId = TileId;
		Payload.RegionId = RegionId;
		Payload.FirstVertex = FirstVertex;
		Payload.VertexCount = VertexCount;
		Payload.FirstTriangle = FirstTriangle;
		Payload.TriangleCount = TriangleCount;
		Payload.VertexOffset = VertexSection.Offset + static_cast<uint64>(FirstVertex) * VertexBytes;
		Payload.VertexBytes = static_cast<uint64>(VertexCount) * VertexBytes;
		Payload.TriangleOffset = TriangleSection.Offset + static_cast<uint64>(FirstTriangle) * TriangleBytes;
		Payload.TriangleBytes = static_cast<uint64>(TriangleCount) * TriangleBytes;
		Payload.SeamOffset = SeamSection.Offset + static_cast<uint64>(FirstSeam) * SeamBytes;
		Payload.SeamBytes = static_cast<uint64>(SeamCount) * SeamBytes;
		Payload.FlowOffset = FlowSection.Offset + static_cast<uint64>(FirstFlow) * FlowBytes;
		Payload.FlowBytes = static_cast<uint64>(FlowCount) * FlowBytes;
		OutTiles.Add(TileId, Payload);
		FAcWaterOwnershipRegionV1& OwnershipRegion =
			OutOwnershipRegions[OutTables.TileOwners[Index]];
		OwnershipRegion.TileId = TileId;
		OwnershipRegion.FirstSample = ReadU32(Row + 84);
		OwnershipRegion.MaskDigest = ReadDigest(Row + 120);
		OutTables.ClaimedIds.Add(TileId);
		VertexCursor += VertexCount;
		TriangleCursor += TriangleCount;
		SeamCursor += SeamCount;
		FlowCursor += FlowCount;
		PriorTileBody = BodyId;
		PriorTileRegion = RegionId;
		PriorTile = TileId;
		bHaveTile = true;
	}
	if (VertexCursor != VertexSection.Count || TriangleCursor != TriangleSection.Count ||
		SeamCursor != SeamSection.Count || FlowCursor != FlowSection.Count)
	{
		Fail(OutError, TEXT("ACWT payload rows are not an exact tile partition"));
		return false;
	}
	return true;
}

static bool ValidateAcWaterPairAdjacency(
	const uint8* Acwb, const FSection (&AcwbSections)[5],
	const FAcWaterPairParseTables& Tables, FString& OutError)
{
	const FSection& RegionSection = AcwbSections[1];
	const FSection& AdjacencySection = AcwbSections[3];
	FAcWaterDigest PriorAdjacencyA;
	FAcWaterDigest PriorAdjacencyB;
	bool bHaveAdjacency = false;
	for (uint32 Index = 0; Index < AdjacencySection.Count; ++Index)
	{
		const uint8* Row = Acwb + AdjacencySection.Offset + Index * AdjacencyBytes;
		const FAcWaterDigest A = ReadDigest(Row);
		const FAcWaterDigest B = ReadDigest(Row + 32);
		const bool bOrderedPair = A < B;
		const bool bSorted = !bHaveAdjacency || PriorAdjacencyA < A ||
			(PriorAdjacencyA == A && PriorAdjacencyB < B);
		if (!bOrderedPair || !bSorted || !Tables.RegionIndices.Contains(A) || !Tables.RegionIndices.Contains(B) ||
			Row[64] < 1 || Row[64] > 2 || Row[65] > 3 || ReadU16(Row + 66) != 0 ||
			ReadU32(Row + 68) != 0 || ReadDigest(Row + 72).IsZero())
		{
			Fail(OutError, TEXT("ACWB adjacency endpoints, order, or seam record is invalid"));
			return false;
		}
		const uint8* RegionA = Acwb + RegionSection.Offset + Tables.RegionIndices[A] * RegionBytes;
		const uint8* RegionB = Acwb + RegionSection.Offset + Tables.RegionIndices[B] * RegionBytes;
		if (!(ReadDigest(RegionA + 32) == ReadDigest(RegionB + 32)))
		{
			Fail(OutError, TEXT("ACWB adjacency crosses water bodies"));
			return false;
		}
		PriorAdjacencyA = A;
		PriorAdjacencyB = B;
		bHaveAdjacency = true;
	}
	return true;
}

static bool ValidateAcWaterPairCoverage(
	const uint8* Acwb, const FSection (&AcwbSections)[5],
	const FAcWaterPairParseTables& Tables, FString& OutError)
{
	const FSection& BodySection = AcwbSections[0];
	const FSection& CoverageSection = AcwbSections[4];
	for (uint32 Index = 0; Index < CoverageSection.Count; ++Index)
	{
		const uint8* Row = Acwb + CoverageSection.Offset + Index * CoverageBytes;
		const uint8* Body = Acwb + BodySection.Offset + Index * BodyBytes;
		const uint32 ManagedRegions = ReadU32(Body + 196);
		if (!(ReadDigest(Row) == Tables.BodyOrder[Index]) || ReadU64(Row + 32) != ReadU64(Body + 88) ||
			ReadU64(Row + 48) != ReadU64(Body + 96) || ReadU64(Row + 56) != ReadU64(Body + 104) ||
			ReadU32(Row + 64) != ManagedRegions || ReadU32(Row + 68) != 0 ||
			ReadU32(Row + 72) != 0 || ReadU32(Row + 76) != 0)
		{
			Fail(OutError, TEXT("ACWB coverage identity or reserved totals are invalid"));
			return false;
		}
	}
	return true;
}
}

TSharedPtr<const FAcWaterArtifactPair, ESPMode::ThreadSafe>
FAcWaterArtifactPair::Parse(
	TConstArrayView<uint8> AcwbBytes, TConstArrayView<uint8> AcwtBytes, FString& OutError)
{
	using namespace AcWaterArtifactsPrivate;
	OutError.Reset();
	if (static_cast<uint64>(AcwbBytes.Num()) + static_cast<uint64>(AcwtBytes.Num()) >
		MaximumFileBytes)
	{
		Fail(OutError, TEXT("paired ACWB/ACWT bytes exceed the staging cap"));
		return nullptr;
	}
	static constexpr uint32 AcwbWidths[5]{
		BodyBytes, RegionBytes, TileIndexBytes, AdjacencyBytes, CoverageBytes,
	};
	static constexpr uint32 AcwtWidths[5]{
		TileMetaBytes, VertexBytes, TriangleBytes, SeamBytes, FlowBytes,
	};
	FSection AcwbSections[5];
	FSection AcwtSections[5];
	FAcWaterArtifactIdentities AcwbIdentities;
	FAcWaterArtifactIdentities AcwtIdentities;
	if (!ParseEnvelope(AcwbBytes, AcwbMagic, AcwbWidths, AcwbSections, AcwbIdentities, OutError) ||
		!ParseEnvelope(AcwtBytes, AcwtMagic, AcwtWidths, AcwtSections, AcwtIdentities, OutError))
	{
		return nullptr;
	}
	if (!(AcwbIdentities == AcwtIdentities))
	{
		Fail(OutError, TEXT("ACWB and ACWT identity headers disagree"));
		return nullptr;
	}
	const uint8* Acwb = AcwbBytes.GetData();
	const uint8* Acwt = AcwtBytes.GetData();
	const FSection& BodySection = AcwbSections[0];
	const FSection& RegionSection = AcwbSections[1];
	const FSection& TileSection = AcwbSections[2];
	const FSection& CoverageSection = AcwbSections[4];
	const FSection& MetaSection = AcwtSections[0];
	if (BodySection.Count > 65536u || RegionSection.Count > 262144u ||
		TileSection.Count > 262144u || MetaSection.Count != TileSection.Count ||
		CoverageSection.Count != BodySection.Count)
	{
		Fail(OutError, TEXT("ACWB/ACWT table counts exceed or disagree with runtime caps"));
		return nullptr;
	}

	FAcWaterPairParseTables Tables;
	if (!ParseAcWaterPairBodies(Acwb, AcwbSections, AcwbIdentities, Tables, OutError) ||
		!ParseAcWaterPairRegions(Acwb, AcwbSections, AcwbIdentities, Tables, OutError))
	{
		return nullptr;
	}

	TSharedRef<FAcWaterArtifactPair, ESPMode::ThreadSafe> Result =
		MakeShareable(new FAcWaterArtifactPair());
	Result->Identities = AcwbIdentities;
	Result->AcwbArtifactIdentity = HashBytes(AcwbBytes.GetData(), AcwbBytes.Num());
	Result->AcwtArtifactIdentity = HashBytes(AcwtBytes.GetData(), AcwtBytes.Num());
	Result->OwnershipRegions = MoveTemp(Tables.OwnershipRegions);
	for (int32 Index = 0; Index < Result->OwnershipRegions.Num(); ++Index)
	{
		Result->OwnershipRegionIndices.Add(Result->OwnershipRegions[Index].RegionId, Index);
	}
	if (!ParseAcWaterPairTiles(Acwb, Acwt, AcwbSections, AcwtSections, AcwbIdentities, Tables,
			Result->Tiles, Result->OwnershipRegions, OutError) ||
		!ValidateAcWaterPairAdjacency(Acwb, AcwbSections, Tables, OutError) ||
		!ValidateAcWaterPairCoverage(Acwb, AcwbSections, Tables, OutError))
	{
		return nullptr;
	}
	return Result;
}
