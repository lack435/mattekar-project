#pragma once

#include "AcCanyonTier.h"
#include "Math/Transform.h"

class UAcWorldStreamer;

/** Retail triangle heights with one cell of surrounding terrain for rocks crossing a block edge. */
class FAcCanyonGround final
{
public:
	bool Load(const UAcWorldStreamer& Streamer, uint32 Word);
	double HeightMeters(double EastMeters, double SouthMeters) const;
	bool Fit(const FAcCanyonPlacement& Placement, FTransform& OutTransform) const;

private:
#if WITH_DEV_AUTOMATION_TESTS
	friend class FAcCanyonReliefTest;
#endif
	int32 BlockX = 0;
	int32 BlockY = 0;
	float Heights[11][11]{};
};

TArray<uint8> AcCanyonGrassExclusion(const FAcCanyonTile& Tile);
