#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "AcBridgeLog.h"
#include "AcMusicNamedRegionTable.h"
#include "AcSeasonDomain.h"
#include "Util/AcAutumnGround.h"
#include "Util/AcSpringAridity.h"
#include "Util/AcWinterShelter.h"

// #8155: the Winter shelter field from the render terrain and the shipped named-region table (AcWinterShelter.h),
// joined with tropical palm scenery (#8266) and the desert's Spring aridity (#8138).
// Block values are computed on first use and reset with the Spring aridity's (LoadTerrainWorld, the DAT outdoor cache,
// a changed DAT overlay block).

// The shipped table is immutable. Both the blended shelter and the hard
// tropical boundary need it, including far tiles without a streamer.
EAcMusicNamedRegion AcWinterShelter::RegionAt(uint32 LandblockWord)
{
	static const TArray<EAcMusicNamedRegion> Regions = []
	{
		TArray<EAcMusicNamedRegion> Result;
		FAcMusicNamedRegionTable Table;
		FString Error;
		if (Table.LoadShipped(Error))
		{
			Result.Reserve(65536);
			for (uint32 Word = 0; Word < 65536; ++Word)
			{
				Result.Add(Table.Find(Word));
			}
		}
		else
		{
			UE_LOG(LogAcWorldStream, Warning, TEXT("winter shelter: %s; no region is sheltered"), *Error);
		}
		return Result;
	}();
	return Regions.IsValidIndex(LandblockWord) ? Regions[LandblockWord] : EAcMusicNamedRegion::None;
}

float UAcWorldStreamer::WinterShelterBlock(int32 X, int32 Y) const
{
	using namespace AcSpringAridity;
	if (State().WinterShelterBlocks.Num() != BlocksPerSide * BlocksPerSide)
	{
		State().WinterShelterBlocks.Init(-1.0f, BlocksPerSide * BlocksPerSide);
	}
	const int32 Dimension = State().WorldVertexDim > 1 ? State().WorldVertexDim : 9;
	const auto Ground = [this, Dimension](int32 GroundX, int32 GroundY)
	{
		if (GroundX < 0 || GroundY < 0 || GroundX >= BlocksPerSide || GroundY >= BlocksPerSide)
		{
			return AcWinterShelter::FBlockClimate{};
		}
		const uint32 Word = static_cast<uint32>(GroundX << 8 | GroundY);
		const FAcLandblockTerrain* Terrain = FindRenderTerrain(Word);
		return Terrain
			? AcWinterShelter::CountBlock(Terrain->Terrain, Dimension, AcWinterShelter::RegionAt(Word))
			: AcWinterShelter::FBlockClimate{};
	};
	const int32 Clamped = BlocksPerSide - 1;
	const int32 BlockX = FMath::Clamp(X, 0, Clamped);
	const int32 BlockY = FMath::Clamp(Y, 0, Clamped);
	float& Value = State().WinterShelterBlocks[BlockX * BlocksPerSide + BlockY];
	if (Value < 0.0f)
	{
		// #8138: joined with the desert's Spring aridity, block by block.
		Value = AcWinterShelter::Combine(AcWinterShelter::BlockValue(BlockX, BlockY, Ground),
			SpringAridityBlock(BlockX, BlockY));
	}
	return Value;
}

float UAcWorldStreamer::SampleWinterShelter(double AcXM, double AcYM) const
{
	return AcSpringAridity::Sample(AcXM, AcYM, [this](int32 X, int32 Y) { return WinterShelterBlock(X, Y); });
}

bool UAcWorldStreamer::IsWinterClimateProtected(uint32 LandblockWord) const
{
	const double BlockM = AcSpringAridity::BlockMeters;
	return UAcSeasonDomain::IsClimateProtectedLandblock(LandblockWord) ||
		SampleWinterShelter(((LandblockWord >> 8) & 0xff) * BlockM + 0.5 * BlockM,
			(LandblockWord & 0xff) * BlockM + 0.5 * BlockM) >= AcWinterShelter::ShelteredAt;
}

FLinearColor AcWinterShelter::ShelterCorners(const UAcWorldStreamer& Streamer, uint32 Word)
{
	const int32 X = (Word >> 8) & 0xff;
	const int32 Y = Word & 0xff;
	const double Size = AcSpringAridity::BlockMeters;
	return FLinearColor(
		Streamer.SampleWinterShelter(X * Size, Y * Size),
		Streamer.SampleWinterShelter((X + 1) * Size, Y * Size),
		Streamer.SampleWinterShelter(X * Size, (Y + 1) * Size),
		Streamer.SampleWinterShelter((X + 1) * Size, (Y + 1) * Size));
}
