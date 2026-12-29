// ============================================================================
// Streamed surface response: padded snow control planes, the snow climate/coverage
// gate atlas, and per-texel environment surface sampling.
// ============================================================================

#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "AcBakedTerrainReader.h"
#include "AcAssetLibrary.h"
#include "AcBridgeSubsystem.h"
#include "AcSeasonDomain.h"
#include "AcWaterTerrainGrid.h"
#include "AcWorldStreamerSurfaceUtilities.h"
#include "Util/AcFrameMath.h"
#include "Util/AcSeasonTerrainCover.h"
#include "Util/AcSurfaceMath.h"
#include "Util/AcWinterShelter.h"

#include "AcBridgeLog.h"

/** The season domain while Winter's snow climate holds (#7913), else null: Spring shares Default's climate. */
static const UAcSeasonDomain* FindWinterClimateSeason(const UAcBridgeSubsystem* Subsystem)
{
	const UAcSeasonDomain* Season = Subsystem ? Subsystem->GetDomain<UAcSeasonDomain>() : nullptr;
	return Season && Season->GetSnowClimateSeason() == EAcSeason::Winter ? Season : nullptr;
}

/** The season the live snow gates classify under (an EAcSeason value: Winter or Default). */
static uint8 CurrentGateSeason(const UAcBridgeSubsystem* Subsystem)
{
	const UAcSeasonDomain* Season = Subsystem ? Subsystem->GetDomain<UAcSeasonDomain>() : nullptr;
	return static_cast<uint8>(Season ? Season->GetSnowClimateSeason() : EAcSeason::Default);
}

bool UAcWorldStreamer::BuildPaddedSnowControlPlanes(uint32 Word, TArray<uint8>& IdxPlane,
	TArray<uint8>& WtPlane)
{
	const int32 LbX = static_cast<int32>((Word >> 8) & 0xff);
	const int32 LbY = static_cast<int32>(Word & 0xff);
	// Resolve the complete 3x3 source set before retaining any TMap pointer: a cache insertion can
	// rehash the map. Negative entries remain useful and fall back to the center edge below.
	for (int32 Dy = -1; Dy <= 1; ++Dy)
	{
		for (int32 Dx = -1; Dx <= 1; ++Dx)
		{
			const int32 NbX = LbX + Dx;
			const int32 NbY = LbY + Dy;
			if (NbX >= 0 && NbX <= 255 && NbY >= 0 && NbY <= 255)
			{
				ResolveEnvironmentSurfaceSemanticTile(
					(static_cast<uint32>(NbX) << 8) | static_cast<uint32>(NbY));
			}
		}
	}
	const FAcEnvironmentSurfaceSemanticTile* Center = State().EnvironmentSurfaceSemanticTiles.Find(Word);
	if (!Center || !Center->bValid) { return false; }

	const int32 N = BakedTerrain->GetControlResolution();
	const int32 Bpt = BakedTerrain->GetControlBytesPerTexel();
	const int32 M = N + 2;
	IdxPlane.SetNumUninitialized(M * M * Bpt);
	WtPlane.SetNumUninitialized(M * M * Bpt);
	auto CopyTexel = [&](TArray<uint8>& Dst, const TArray<uint8>& Src,
		int32 Dx, int32 Dy, int32 Sx, int32 Sy)
	{
		FMemory::Memcpy(Dst.GetData() + (static_cast<int64>(Dy) * M + Dx) * Bpt,
			Src.GetData() + (static_cast<int64>(Sy) * N + Sx) * Bpt, Bpt);
	};
	for (int32 Row = 0; Row < N; ++Row)
	{
		FMemory::Memcpy(IdxPlane.GetData() + (static_cast<int64>(Row + 1) * M + 1) * Bpt,
			Center->IndexPlane.GetData() + static_cast<int64>(Row) * N * Bpt,
			static_cast<int64>(N) * Bpt);
		FMemory::Memcpy(WtPlane.GetData() + (static_cast<int64>(Row + 1) * M + 1) * Bpt,
			Center->WeightPlane.GetData() + static_cast<int64>(Row) * N * Bpt,
			static_cast<int64>(N) * Bpt);
	}
	for (int32 Dy = -1; Dy <= 1; ++Dy)
	{
		for (int32 Dx = -1; Dx <= 1; ++Dx)
		{
			if (Dx == 0 && Dy == 0) { continue; }
			const int32 NbX = LbX + Dx;
			const int32 NbY = LbY + Dy;
			const uint32 NbWord = (NbX >= 0 && NbX <= 255 && NbY >= 0 && NbY <= 255)
				? (static_cast<uint32>(NbX) << 8) | static_cast<uint32>(NbY) : MAX_uint32;
			const FAcEnvironmentSurfaceSemanticTile* Neighbor = NbWord != MAX_uint32
				? State().EnvironmentSurfaceSemanticTiles.Find(NbWord) : nullptr;
			const bool bHaveNeighbor = Neighbor && Neighbor->bValid;
			const FAcEnvironmentSurfaceSemanticTile* SourceTile = bHaveNeighbor ? Neighbor : Center;
			const int32 DstX = Dx < 0 ? 0 : (Dx > 0 ? M - 1 : 1);
			const int32 DstY = Dy < 0 ? 0 : (Dy > 0 ? M - 1 : 1);
			const int32 SrcX = bHaveNeighbor ? (Dx < 0 ? N - 1 : 0) : (Dx < 0 ? 0 : N - 1);
			const int32 SrcY = bHaveNeighbor ? (Dy < 0 ? N - 1 : 0) : (Dy < 0 ? 0 : N - 1);
			if (Dx != 0 && Dy != 0)
			{
				CopyTexel(IdxPlane, SourceTile->IndexPlane, DstX, DstY, SrcX, SrcY);
				CopyTexel(WtPlane, SourceTile->WeightPlane, DstX, DstY, SrcX, SrcY);
			}
			else if (Dy == 0)
			{
				for (int32 Row = 0; Row < N; ++Row)
				{
					CopyTexel(IdxPlane, SourceTile->IndexPlane, DstX, Row + 1, SrcX, Row);
					CopyTexel(WtPlane, SourceTile->WeightPlane, DstX, Row + 1, SrcX, Row);
				}
			}
			else
			{
				for (int32 Col = 0; Col < N; ++Col)
				{
					CopyTexel(IdxPlane, SourceTile->IndexPlane, Col + 1, DstY, Col, SrcY);
					CopyTexel(WtPlane, SourceTile->WeightPlane, Col + 1, DstY, Col, SrcY);
				}
			}
		}
	}
	return true;
}

const FAcEnvironmentSurfaceSemanticTile* UAcWorldStreamer::ResolveControlTexel(uint32 Word, int32 X, int32 Y,
	int64& OutIndex)
{
	const int32 N = BakedTerrain->GetControlResolution();
	const int32 NbX = static_cast<int32>((Word >> 8) & 0xff) + (X < 0 ? -1 : (X >= N ? 1 : 0));
	const int32 NbY = static_cast<int32>(Word & 0xff) + (Y < 0 ? -1 : (Y >= N ? 1 : 0));
	int32 LocalX = X < 0 ? X + N : (X >= N ? X - N : X);
	int32 LocalY = Y < 0 ? Y + N : (Y >= N ? Y - N : Y);
	const FAcEnvironmentSurfaceSemanticTile* Tile = nullptr;
	if (NbX >= 0 && NbX <= 255 && NbY >= 0 && NbY <= 255)
	{
		Tile = ResolveEnvironmentSurfaceSemanticTile(
			(static_cast<uint32>(NbX) << 8) | static_cast<uint32>(NbY));
	}
	if (!Tile || !Tile->bValid)
	{
		Tile = ResolveEnvironmentSurfaceSemanticTile(Word);
		LocalX = FMath::Clamp(X, 0, N - 1);
		LocalY = FMath::Clamp(Y, 0, N - 1);
	}
	OutIndex = (static_cast<int64>(LocalY) * N + LocalX) * BakedTerrain->GetControlBytesPerTexel();
	return Tile && Tile->bValid ? Tile : nullptr;
}

bool UAcWorldStreamer::IsWaterPaintedOnTerrain(uint32 LandblockWord, const FVector& AcLocalOrigin, float RoadWeight)
{
	const float Scale = BakedTerrain->GetControlResolution() / AcUtil::AcLandblockMeters;
	const float SourceX = static_cast<float>(AcLocalOrigin.X) * Scale - 0.5f;
	const float SourceY = static_cast<float>(AcLocalOrigin.Y) * Scale - 0.5f;
	const int32 X0 = FMath::FloorToInt(SourceX);
	const int32 Y0 = FMath::FloorToInt(SourceY);
	uint8 Types[4][2] = {};
	float Shares[4] = {};
	for (int32 Texel = 0; Texel < 4; ++Texel)
	{
		int64 Index = 0;
		const FAcEnvironmentSurfaceSemanticTile* Tile =
			ResolveControlTexel(LandblockWord, X0 + (Texel & 1), Y0 + (Texel >> 1), Index);
		if (!Tile || !Tile->IndexPlane.IsValidIndex(Index + 1) || !Tile->WeightPlane.IsValidIndex(Index))
		{
			return false;
		}
		Types[Texel][0] = Tile->IndexPlane[Index];
		Types[Texel][1] = Tile->IndexPlane[Index + 1];
		Shares[Texel] = static_cast<float>(Tile->WeightPlane[Index]) / 255.0f;
	}
	return AcWaterTerrainGrid::IsPaintedWaterVisible(
		AcWaterTerrainGrid::PaintedWaterShare(Types, Shares, SourceX - X0, SourceY - Y0), RoadWeight);
}

float UAcWorldStreamer::SampleBlurredSnowControlWeight(uint32 Word, float SourceX,
	float SourceY, int32 Channel)
{
	auto SampleByte = [&](int32 X, int32 Y)
	{
		int64 Index = 0;
		const FAcEnvironmentSurfaceSemanticTile* Tile = ResolveControlTexel(Word, X, Y, Index);
		return Tile && Tile->WeightPlane.IsValidIndex(Index + Channel)
			? static_cast<float>(Tile->WeightPlane[Index + Channel]) / 255.0f : 0.0f;
	};
	auto Bilinear = [&](float X, float Y)
	{
		const int32 X0 = FMath::FloorToInt(X);
		const int32 Y0 = FMath::FloorToInt(Y);
		return AcSurfaceMath::BilinearControlWeight(
			SampleByte(X0, Y0), SampleByte(X0 + 1, Y0),
			SampleByte(X0, Y0 + 1), SampleByte(X0 + 1, Y0 + 1),
			X - static_cast<float>(X0), Y - static_cast<float>(Y0));
	};
	return 0.25f * (
		Bilinear(SourceX - 0.5f, SourceY - 0.5f) +
		Bilinear(SourceX + 0.5f, SourceY - 0.5f) +
		Bilinear(SourceX - 0.5f, SourceY + 0.5f) +
		Bilinear(SourceX + 0.5f, SourceY + 0.5f));
}

bool UAcWorldStreamer::BuildSnowGate(uint32 CenterWord, int32 Radius, int32 TexelsPerBlock,
	float ClimateOverride, TArray<uint8>& OutGate)
{
	return BuildSnowGateInternal(CenterWord, Radius, TexelsPerBlock, true, CurrentGateSeason(Subsystem),
		ClimateOverride, OutGate);
}

bool UAcWorldStreamer::BuildSeasonSnowGate(uint32 CenterWord, int32 Radius, int32 TexelsPerBlock, uint8 Season,
	float ClimateOverride, TArray<uint8>& OutGate)
{
	return BuildSnowGateInternal(CenterWord, Radius, TexelsPerBlock, true, Season, ClimateOverride, OutGate);
}

bool UAcWorldStreamer::HasSnowGateLandblock(uint32 LandblockWord) const
{
	return BakedTerrain->HasControlRecord(LandblockWord);
}

bool UAcWorldStreamer::BuildSnowClimateGate(uint32 CenterWord, int32 Radius,
	int32 TexelsPerBlock, float ClimateOverride, TArray<uint8>& OutGate)
{
	return BuildSnowGateInternal(CenterWord, Radius, TexelsPerBlock, false, CurrentGateSeason(Subsystem),
		ClimateOverride, OutGate);
}

bool UAcWorldStreamer::BuildSnowGateInternal(uint32 CenterWord, int32 Radius,
	int32 TexelsPerBlock, bool bApplyCoverage, uint8 Season, float ClimateOverride, TArray<uint8>& OutGate)
{
	if (!Assets || !BakedTerrain->IsCoverageWorldValid() || BakedTerrain->GetControlResolution() <= 0 || Radius < 0 || TexelsPerBlock <= 0)
	{
		OutGate.Reset();
		return false;
	}
	const int32 Blocks = Radius * 2 + 1;
	const int32 AtlasRes = Blocks * TexelsPerBlock;
	OutGate.Init(0, AtlasRes * AtlasRes);
	const int32 CenterX = static_cast<int32>((CenterWord >> 8) & 0xff);
	const int32 CenterY = static_cast<int32>(CenterWord & 0xff);
	TArray<uint8> PaddedIdx;
	TArray<uint8> PaddedWt;
	TArray<uint8> Coverage;
	bool bAnyControl = false;
	// Terrain identities are bytes. Resolve the small climate table once per build instead of
	// performing two TMap lookups for every output texel; do not retain it across rendition changes.
	// #7913: the season's table adds Snow over the land it covers; a protected landblock (desert,
	// volcanic, or sheltered from Winter: #8155) keeps the authored one, as the weather's climate does.
	// The season is explicit so a lazy history catch-up can rebuild a past season's gate.
	const bool bSeasonal = Season == static_cast<uint8>(EAcSeason::Winter);
	bool AuthoredSnow[256];
	bool SeasonalSnow[256];
	for (int32 Type = 0; Type < UE_ARRAY_COUNT(AuthoredSnow); ++Type)
	{
		const EAcTerrainClimate Authored = Assets->FindTerrainClimate(static_cast<uint8>(Type));
		AuthoredSnow[Type] = Authored == EAcTerrainClimate::Snow;
		// Only climate-free terrain takes the season's snow, as in the weather: authored dust or ash keeps its own.
		SeasonalSnow[Type] = AcSeasonTerrainCover::IsSeasonalSnowClimate(AuthoredSnow[Type],
			Season == static_cast<uint8>(EAcSeason::Winter) && Authored == EAcTerrainClimate::None
				? AcSeasonTerrainCover::Winter(static_cast<uint8>(Type)) : 0.0f,
			false);
	}
	for (int32 BlockY = 0; BlockY < Blocks; ++BlockY)
	{
		for (int32 BlockX = 0; BlockX < Blocks; ++BlockX)
		{
			const int32 LbX = CenterX - Radius + BlockX;
			const int32 LbY = CenterY - Radius + BlockY;
			if (LbX < 0 || LbX > 255 || LbY < 0 || LbY > 255) { continue; }
			const uint32 Word = (static_cast<uint32>(LbX) << 8) | static_cast<uint32>(LbY);
			if (!BuildPaddedSnowControlPlanes(Word, PaddedIdx, PaddedWt)) { continue; }
			const bool bCoverageExpected = bApplyCoverage && BakedTerrain->HasCoverageRecord(Word);
			// Under Winter the canopy of a bare-crown tree shelters lightly, as in the terrain material (#7962).
			const bool bHaveCoverage = bApplyCoverage &&
				ReadSeasonCoveragePlane(Word, Season == static_cast<uint8>(EAcSeason::Winter), Coverage);
			if (bCoverageExpected && !bHaveCoverage) { continue; }
			bAnyControl = true;
			const bool* IsSnow = bSeasonal && !IsWinterClimateProtected(Word) ? SeasonalSnow : AuthoredSnow;
			for (int32 Y = 0; Y < TexelsPerBlock; ++Y)
			{
				const float SourceY = AcSurfaceMath::CenteredControlCoordinate(
					Y, TexelsPerBlock, BakedTerrain->GetControlResolution()) + 1.0f;
				for (int32 X = 0; X < TexelsPerBlock; ++X)
				{
					const float SourceX = AcSurfaceMath::CenteredControlCoordinate(
						X, TexelsPerBlock, BakedTerrain->GetControlResolution()) + 1.0f;
					const int32 Sx = FMath::Clamp(FMath::FloorToInt(SourceX + 0.5f),
						0, BakedTerrain->GetControlResolution() + 1);
					const int32 Sy = FMath::Clamp(FMath::FloorToInt(SourceY + 0.5f),
						0, BakedTerrain->GetControlResolution() + 1);
					const int32 PaddedRes = BakedTerrain->GetControlResolution() + 2;
					const int64 Source = (static_cast<int64>(Sy) * PaddedRes + Sx) *
						BakedTerrain->GetControlBytesPerTexel();
					const bool bBaseSnow = IsSnow[PaddedIdx[Source]];
					const bool bOverlaySnow = IsSnow[PaddedIdx[Source + 1]];
					// Match the terrain material's four half-texel, bilinear weight taps. The previous
					// nearest lookup quantized cleared snow boundaries to the control grid even though
					// the visible authored road edge underneath was smooth.
					const float Climate = AcWorldStreamerSurfacePrivate::SampleSnowGateClimate(bBaseSnow, bOverlaySnow,
						PaddedWt, PaddedRes, BakedTerrain->GetControlBytesPerTexel(), SourceX, SourceY, ClimateOverride);
					// OutGate starts zero-filled. Input resolution/coverage validation above still runs,
					// so unavailable data remains a retry, not a cached "dry" success.
					if (Climate <= 0.0f) { continue; }
					float SkyExposure = 1.0f;
					if (bHaveCoverage && BakedTerrain->GetCoverageResolution() > 0)
					{
						const int32 Cx = FMath::Min(BakedTerrain->GetCoverageResolution() - 1,
							(X * BakedTerrain->GetCoverageResolution()) / TexelsPerBlock);
						const int32 Cy = FMath::Min(BakedTerrain->GetCoverageResolution() - 1,
							(Y * BakedTerrain->GetCoverageResolution()) / TexelsPerBlock);
						const float RoofSdf = static_cast<float>(Coverage[
							(static_cast<int64>(Cy) * BakedTerrain->GetCoverageResolution() + Cx) * 4]) / 255.0f;
						SkyExposure = 1.0f - FMath::SmoothStep(0.35f, 0.65f, RoofSdf);
					}
					const float Gate = Climate * AcSurfaceMath::Clamp01(SkyExposure);
					const int32 DstX = BlockX * TexelsPerBlock + X;
					const int32 DstY = BlockY * TexelsPerBlock + Y;
					OutGate[DstY * AtlasRes + DstX] = static_cast<uint8>(
						FMath::RoundToInt(FMath::Clamp(Gate, 0.0f, 1.0f) * 255.0f));
				}
			}
		}
	}
	return bAnyControl;
}

int32 UAcWorldStreamer::CopyFlowerTerrain(uint32 LandblockWord, TArray<uint8>& OutTerrain)
{
	OutTerrain.Reset();
	const EAcMusicNamedRegion Region = AcWinterShelter::RegionAt(LandblockWord);
	const bool bMarae = Region == EAcMusicNamedRegion::MaraeLassel;
	if (AcWinterShelter::IsTropicalIsland(Region))
	{
		return 0;
	}
	if (!BakedTerrain->IsCoverageWorldValid())
	{
		return 0;
	}
	const int32 Side = BakedTerrain->GetControlResolution();
	const int32 Stride = BakedTerrain->GetControlBytesPerTexel();
	const FAcEnvironmentSurfaceSemanticTile* Tile = ResolveEnvironmentSurfaceSemanticTile(LandblockWord);
	if (!Tile || !Tile->bValid || Side <= 0 || Stride < 2 ||
		Tile->IndexPlane.Num() / Stride < Side * Side || Tile->WeightPlane.Num() / Stride < Side * Side)
	{
		return 0;
	}
	const FLinearColor Shelter = bMarae ? AcWinterShelter::ShelterCorners(*this, LandblockWord) : FLinearColor::Transparent;
	OutTerrain.Reserve(2 * Side * Side);
	for (int32 Index = 0; Index < Side * Side; ++Index)
	{
		// Only the flower planner reads this copy. It still requires a
		// surviving grass root and keeps the road and wear exclusions.
		const uint8 Type = Tile->IndexPlane[Index * Stride];
		OutTerrain.Add(bMarae ? AcWinterShelter::MaraeDressingType(Type, Shelter,
			(Index % Side + 0.5f) / Side, (Index / Side + 0.5f) / Side) : Type);
		OutTerrain.Add(Tile->WeightPlane[Index * Stride + 1]);
	}
	return Side;
}

bool UAcWorldStreamer::TrySampleEnvironmentSurface(uint32 LandblockWord,
	const FVector& AcLocalOrigin, float ClimateOverride, float& OutSnowClimate, float& OutVisibleSnowCover,
	float& OutSkyExposure, float& OutRoadWeight, uint8& OutTerrainType)
{
	OutSnowClimate = 0.0f;
	OutVisibleSnowCover = 0.0f;
	OutSkyExposure = 0.0f;
	OutRoadWeight = 0.0f;
	OutTerrainType = 0xff;
	if (!Assets || !BakedTerrain->IsCoverageWorldValid() || BakedTerrain->GetControlResolution() <= 0 ||
		AcLocalOrigin.X < 0.0f || AcLocalOrigin.X >= AcUtil::AcLandblockMeters ||
		AcLocalOrigin.Y < 0.0f || AcLocalOrigin.Y >= AcUtil::AcLandblockMeters)
	{
		return false;
	}
	const FAcEnvironmentSurfaceSemanticTile* Tile =
		ResolveEnvironmentSurfaceSemanticTile(LandblockWord);
	if (!Tile || !Tile->bValid)
	{
		return false;
	}
	const int32 X = FMath::Clamp(FMath::FloorToInt(
		AcLocalOrigin.X / AcUtil::AcLandblockMeters * BakedTerrain->GetControlResolution()), 0, BakedTerrain->GetControlResolution() - 1);
	const int32 Y = FMath::Clamp(FMath::FloorToInt(
		AcLocalOrigin.Y / AcUtil::AcLandblockMeters * BakedTerrain->GetControlResolution()), 0, BakedTerrain->GetControlResolution() - 1);
	const int64 Source = (static_cast<int64>(Y) * BakedTerrain->GetControlResolution() + X) *
		BakedTerrain->GetControlBytesPerTexel();
	if (!Tile->IndexPlane.IsValidIndex(Source + 1) ||
		!Tile->WeightPlane.IsValidIndex(Source + 1))
	{
		return false;
	}
	// Copy the type bytes now: the neighbor sampling below may rehash the tile cache.
	const uint8 BaseTerrainType = Tile->IndexPlane[Source];
	const uint8 OverlayTerrainType = Tile->IndexPlane[Source + 1];
	const EAcTerrainClimate BaseAuthored = Assets->FindTerrainClimate(BaseTerrainType);
	const EAcTerrainClimate OverlayAuthored = Assets->FindTerrainClimate(OverlayTerrainType);
	const bool bBaseAuthoredSnow = BaseAuthored == EAcTerrainClimate::Snow;
	const bool bOverlayAuthoredSnow = OverlayAuthored == EAcTerrainClimate::Snow;
	// #7913: the same per-type season classification as the snow gates and the weather's climate.
	const UAcSeasonDomain* Season = FindWinterClimateSeason(Subsystem);
	const bool bSeasonalBlock = Season && !IsWinterClimateProtected(LandblockWord);
	// #8155: the cover thins with the Winter shelter here, as on the terrain and every placement.
	const float Shelter = bSeasonalBlock ? SampleWinterShelter(
		((LandblockWord >> 8) & 0xff) * AcUtil::AcLandblockMeters + AcLocalOrigin.X,
		(LandblockWord & 0xff) * AcUtil::AcLandblockMeters + AcLocalOrigin.Y) : 0.0f;
	// Only climate-free terrain takes the season's cover, as in the weather: authored dust or ash keeps its own.
	const float BaseCover = bSeasonalBlock && BaseAuthored == EAcTerrainClimate::None
		? AcWinterShelter::Apply(Season->GetTerrainCoverAffinity(BaseTerrainType), Shelter) : 0.0f;
	const float OverlayCover = bSeasonalBlock && OverlayAuthored == EAcTerrainClimate::None
		? AcWinterShelter::Apply(Season->GetTerrainCoverAffinity(OverlayTerrainType), Shelter) : 0.0f;
	const bool bBaseSnow = AcSeasonTerrainCover::IsSeasonalSnowClimate(bBaseAuthoredSnow, BaseCover, false);
	const bool bOverlaySnow = AcSeasonTerrainCover::IsSeasonalSnowClimate(bOverlayAuthoredSnow, OverlayCover, false);
	const float WeightSourceX = AcLocalOrigin.X / AcUtil::AcLandblockMeters *
		static_cast<float>(BakedTerrain->GetControlResolution()) - 0.5f;
	const float WeightSourceY = AcLocalOrigin.Y / AcUtil::AcLandblockMeters *
		static_cast<float>(BakedTerrain->GetControlResolution()) - 0.5f;
	const float OverlayWeight = SampleBlurredSnowControlWeight(
		LandblockWord, WeightSourceX, WeightSourceY, 0);
	OutRoadWeight = SampleBlurredSnowControlWeight(
		LandblockWord, WeightSourceX, WeightSourceY, 1);
	OutTerrainType = OverlayWeight > 0.5f ? OverlayTerrainType : BaseTerrainType;
	// Neighbor sampling above can populate and rehash the bounded semantic-tile cache. Reacquire
	// the center before consulting its coverage record rather than retaining a stale TMap pointer.
	Tile = ResolveEnvironmentSurfaceSemanticTile(LandblockWord);
	if (!Tile || !Tile->bValid)
	{
		return false;
	}
	const float AuthoredClimate = AcSurfaceMath::SnowGate(bBaseSnow, bOverlaySnow,
		OverlayWeight, OutRoadWeight, 1.0f);
	OutSnowClimate = ClimateOverride >= 0.0f
		? AcSurfaceMath::Clamp01(ClimateOverride) * (1.0f - AcSurfaceMath::Clamp01(OutRoadWeight))
		: AuthoredClimate;
	// What lies there in clear weather: existing snow terrain, or the season's (possibly broken) cover
	// blended across the two layers, with roads cleared. Default: exactly OutSnowClimate.
	const float SeasonalCover = (BaseCover + (OverlayCover - BaseCover) * AcSurfaceMath::Clamp01(OverlayWeight)) *
		(1.0f - AcSurfaceMath::Clamp01(OutRoadWeight));
	const float AuthoredCover = ClimateOverride >= 0.0f ? OutSnowClimate : AcSurfaceMath::SnowGate(
		bBaseAuthoredSnow, bOverlayAuthoredSnow, OverlayWeight, OutRoadWeight, 1.0f);
	OutVisibleSnowCover = FMath::Max(AuthoredCover, SeasonalCover);

	OutSkyExposure = 1.0f;
	if (Tile->bCoverageRecordPresent)
	{
		const int32 CoverageX = FMath::Clamp(FMath::FloorToInt(
			AcLocalOrigin.X / AcUtil::AcLandblockMeters * BakedTerrain->GetCoverageResolution()), 0,
			BakedTerrain->GetCoverageResolution() - 1);
		const int32 CoverageY = FMath::Clamp(FMath::FloorToInt(
			AcLocalOrigin.Y / AcUtil::AcLandblockMeters * BakedTerrain->GetCoverageResolution()), 0,
			BakedTerrain->GetCoverageResolution() - 1);
		const int64 CoverageIndex =
			(static_cast<int64>(CoverageY) * BakedTerrain->GetCoverageResolution() + CoverageX) * 4;
		if (!Tile->CoveragePlane.IsValidIndex(CoverageIndex))
		{
			return false;
		}
		const float RoofSdf = static_cast<float>(Tile->CoveragePlane[CoverageIndex]) / 255.0f;
		OutSkyExposure = 1.0f - FMath::SmoothStep(0.35f, 0.65f, RoofSdf);
	}
	return true;
}

bool UAcWorldStreamer::TrySampleActorSkyExposure(uint32 LandblockWord, const FVector& AcLocalOrigin,
	float& OutSkyExposure)
{
	OutSkyExposure = 0.0f;
	if (!BakedTerrain || !BakedTerrain->IsCoverageWorldValid() ||
		AcLocalOrigin.X < 0.0f || AcLocalOrigin.X >= AcUtil::AcLandblockMeters ||
		AcLocalOrigin.Y < 0.0f || AcLocalOrigin.Y >= AcUtil::AcLandblockMeters)
	{
		return false;
	}
	if (!BakedTerrain->HasCoverageRecord(LandblockWord))
	{
		OutSkyExposure = 1.0f;
		return true;
	}
	const FAcEnvironmentSurfaceSemanticTile* Tile = ResolveEnvironmentSurfaceSemanticTile(LandblockWord);
	const FAcBakedTerrainReader::FAcCoverageEntry* Entry = BakedTerrain->FindCoverage(LandblockWord);
	const int32 CoverageRes = BakedTerrain->GetCoverageResolution();
	if (!Tile || !Tile->bValid || !Tile->bCoverageRecordPresent || !Entry || CoverageRes <= 0)
	{
		return false;
	}
	const int32 CoverageX = FMath::Clamp(FMath::FloorToInt(
		AcLocalOrigin.X / AcUtil::AcLandblockMeters * CoverageRes), 0, CoverageRes - 1);
	const int32 CoverageY = FMath::Clamp(FMath::FloorToInt(
		AcLocalOrigin.Y / AcUtil::AcLandblockMeters * CoverageRes), 0, CoverageRes - 1);
	const int64 CoverageIndex = (static_cast<int64>(CoverageY) * CoverageRes + CoverageX) * 4;
	if (!Tile->CoveragePlane.IsValidIndex(CoverageIndex + 3))
	{
		return false;
	}
	const float LayerR = static_cast<float>(Tile->CoveragePlane[CoverageIndex]) / 255.0f;
	const float LayerG = static_cast<float>(Tile->CoveragePlane[CoverageIndex + 1]) / 255.0f;
	const float LayerB = static_cast<float>(Tile->CoveragePlane[CoverageIndex + 2]) / 255.0f;
	const float LayerA = static_cast<float>(Tile->CoveragePlane[CoverageIndex + 3]) / 255.0f;
	// Probe at torso/shoulder height (+0.5 m above feet) so low thresholds do not falsely shelter.
	OutSkyExposure = AcSurfaceMath::CoverageSkyExposure(
		LayerR, LayerG, LayerB, LayerA, Entry->RoofBaseM, Entry->RoofRangeM,
		static_cast<float>(AcLocalOrigin.Z) + 0.5f, Entry->bHasHeight);
	return true;
}

const FAcEnvironmentSurfaceSemanticTile*
UAcWorldStreamer::ResolveEnvironmentSurfaceSemanticTile(uint32 LandblockWord)
{
	checkf(State().EnvironmentSurfaceSemanticUseSerial != MAX_uint64,
		TEXT("environment surface semantic cache serial exhausted"));
	if (FAcEnvironmentSurfaceSemanticTile* Existing =
		State().EnvironmentSurfaceSemanticTiles.Find(LandblockWord))
	{
		Existing->LastUseSerial = State().EnvironmentSurfaceSemanticUseSerial++;
		return Existing;
	}
	if (State().EnvironmentSurfaceSemanticTiles.Num() >= MaxEnvironmentSurfaceSemanticTiles)
	{
		uint32 OldestWord = 0;
		uint64 OldestSerial = MAX_uint64;
		for (const TPair<uint32, FAcEnvironmentSurfaceSemanticTile>& Pair :
			State().EnvironmentSurfaceSemanticTiles)
		{
			if (Pair.Value.LastUseSerial < OldestSerial)
			{
				OldestWord = Pair.Key;
				OldestSerial = Pair.Value.LastUseSerial;
			}
		}
		State().EnvironmentSurfaceSemanticTiles.Remove(OldestWord);
	}

	FAcEnvironmentSurfaceSemanticTile Tile;
	Tile.LastUseSerial = State().EnvironmentSurfaceSemanticUseSerial++;
	Tile.bCoverageRecordPresent = BakedTerrain->HasCoverageRecord(LandblockWord);
	Tile.bValid = ReadControlPlanes(LandblockWord, Tile.IndexPlane, Tile.WeightPlane) &&
		(!Tile.bCoverageRecordPresent ||
			ReadCoveragePlane(LandblockWord, Tile.CoveragePlane));
	return &State().EnvironmentSurfaceSemanticTiles.Add(LandblockWord, MoveTemp(Tile));
}
